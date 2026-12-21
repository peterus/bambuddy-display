// Wi-Fi station, SNTP and TCP of the Zephyr platform layer
// (zephyr_platform.h): net_mgmt Wi-Fi API, DHCPv4, the SNTP client and BSD
// sockets. Without CONFIG_WIFI (native_sim demo) the classes compile to
// "no network".

#include "zephyr_platform.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/dhcpv4.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/socket.h>
#include <zephyr/random/random.h>
#include <zephyr/sys/fdtable.h>

#include "core/model.h"
#ifdef CONFIG_SNTP
#include <zephyr/net/sntp.h>
#endif
#ifdef CONFIG_WIFI
#include <zephyr/net/wifi_mgmt.h>
#endif

LOG_MODULE_REGISTER(pocket_net, LOG_LEVEL_INF);

namespace pocket {
namespace zp {

namespace {

/// Pause before an SNTP retry (ZephyrTimeSync::sync()).
constexpr int32_t kNtpRetryPauseMs = 300;

#ifdef CONFIG_SNTP
/// The longest sntp_simple() timeout within `budgetMs` that it keeps: it
/// queries with a backoff of 100, 200, 400, 800, 1600, 1600, ... ms and
/// checks its deadline only between queries, so a timeout ends on the next
/// sum of these (100, 300, 700, 1500, 3100, ...). At least 100 ms.
uint32_t sntpTryMs(uint32_t budgetMs) {
  uint32_t step = 100;
  uint32_t sum = step;
  while (sum + (step < 1000 ? step * 2 : step) <= budgetMs) {
    if (step < 1000) step *= 2;
    sum += step;
  }
  return sum;
}
#endif

[[maybe_unused]] bool hasIpv4(struct net_if* iface) {
#ifdef CONFIG_NET_IPV4
  return iface != nullptr &&
         net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED) != nullptr;
#else
  ARG_UNUSED(iface);
  return false;
#endif
}

#ifdef CONFIG_WIFI
struct net_if* wifiIface() { return net_if_get_wifi_sta(); }

// Result of the last connect request, from the net_mgmt event thread.
K_SEM_DEFINE(g_connectDone, 0, 1);
atomic_t g_connectStatus = ATOMIC_INIT(0);
struct net_mgmt_event_callback g_wifiCb;
bool g_wifiCbAdded = false;

void onWifiEvent(struct net_mgmt_event_callback* cb, uint64_t event, struct net_if* /*iface*/) {
  if (event != NET_EVENT_WIFI_CONNECT_RESULT) return;
  const auto* status = static_cast<const struct wifi_status*>(cb->info);
  atomic_set(&g_connectStatus, status != nullptr ? status->status : -1);
  k_sem_give(&g_connectDone);
}

bool ifaceStatus(struct wifi_iface_status& st) {
  struct net_if* iface = wifiIface();
  return iface != nullptr &&
         net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, iface, &st, sizeof st) == 0;
}
#endif

}  // namespace

// --- Wi-Fi -------------------------------------------------------------------

void ZephyrWifi::setCredentials(const char* ssid, const char* password) {
  copyString(ssid_, ssid != nullptr ? ssid : "");
  copyString(password_, password != nullptr ? password : "");
}

WifiResult ZephyrWifi::join(const WifiAp* hint, uint32_t timeoutMs) {
#ifdef CONFIG_WIFI
  struct net_if* iface = wifiIface();
  if (iface == nullptr) return WifiResult::NoModule;
  if (isConnected()) return WifiResult::Connected;
  if (ssid_[0] == '\0') return WifiResult::NotConfigured;
  if (!g_wifiCbAdded) {
    net_mgmt_init_event_callback(&g_wifiCb, onWifiEvent, NET_EVENT_WIFI_CONNECT_RESULT);
    net_mgmt_add_event_callback(&g_wifiCb);
    g_wifiCbAdded = true;
  }
  struct wifi_connect_req_params p = {};
  p.ssid = reinterpret_cast<const uint8_t*>(ssid_);
  p.ssid_length = static_cast<uint8_t>(strlen(ssid_));
  p.psk = reinterpret_cast<const uint8_t*>(password_);
  p.psk_length = static_cast<uint8_t>(strlen(password_));
  p.security = p.psk_length > 0 ? WIFI_SECURITY_TYPE_PSK : WIFI_SECURITY_TYPE_NONE;
  p.band = WIFI_FREQ_BAND_2_4_GHZ;
  p.channel = hint != nullptr && hint->channel != 0 ? hint->channel : WIFI_CHANNEL_ANY;
  p.mfp = WIFI_MFP_OPTIONAL;
  p.timeout = static_cast<int>(timeoutMs / 1000);
  k_sem_reset(&g_connectDone);
  const uint32_t t0 = k_uptime_get_32();
  const int rc = net_mgmt(NET_REQUEST_WIFI_CONNECT, iface, &p, sizeof p);
  if (rc == -EALREADY || rc == -EBUSY) {
    // The previous attempt is still winding down in the driver.
    LOG_WRN("Wi-Fi busy (%d), retrying later", rc);
    return WifiResult::Timeout;
  }
  if (rc != 0) {
    LOG_WRN("Wi-Fi connect request failed (%d)", rc);
    return WifiResult::NoModule;
  }
  if (k_sem_take(&g_connectDone, K_MSEC(timeoutMs)) != 0) {
    LOG_WRN("Wi-Fi: no connect result within %u ms", static_cast<unsigned>(timeoutMs));
    return WifiResult::Timeout;
  }
  // The SSID and the password never go to the log.
  LOG_INF("Wi-Fi connect result %d (channel hint %u)", static_cast<int>(atomic_get(&g_connectStatus)),
          static_cast<unsigned>(p.channel == WIFI_CHANNEL_ANY ? 0 : p.channel));
  switch (atomic_get(&g_connectStatus)) {
    case WIFI_STATUS_CONN_SUCCESS:
      break;
    case WIFI_STATUS_CONN_WRONG_PASSWORD:
    case WIFI_STATUS_CONN_AUTH_REJECT:
      return WifiResult::AuthFailed;
    case WIFI_STATUS_CONN_AP_NOT_FOUND:
      return WifiResult::NoSsid;
    default:
      return WifiResult::Timeout;
  }
  // Associated: wait for the DHCP lease in the rest of the time budget.
  // With CONFIG_WIFI_STA_AUTO_DHCPV4 the driver runs DHCP itself (and
  // reports success only once bound); restarting it would drop the lease.
#if defined(CONFIG_NET_DHCPV4) && !defined(CONFIG_WIFI_STA_AUTO_DHCPV4)
  if (!hasIpv4(iface)) net_dhcpv4_start(iface);
#endif
  while (!hasIpv4(iface)) {
    if (k_uptime_get_32() - t0 >= timeoutMs) return WifiResult::Timeout;
    k_msleep(50);
  }
  {
    char ip[NET_IPV4_ADDR_LEN];
    if (localIp(ip, sizeof ip)) {
      LOG_INF("Wi-Fi up, IPv4 %s after %u ms", ip,
              static_cast<unsigned>(k_uptime_get_32() - t0));
    }
    // The access point joined: with several of one network (mesh), the
    // driver picks the strongest (CONFIG_ESP32_WIFI_STA_SCAN_ALL).
    struct wifi_iface_status st = {};
    if (ifaceStatus(st)) {
      // Only the end of the BSSID: enough to tell the APs of a mesh apart,
      // not to look the access point up in a Wi-Fi location database.
      LOG_INF("Wi-Fi AP xx:xx:xx:%02x:%02x:%02x channel %d rssi %d dBm", st.bssid[3], st.bssid[4],
              st.bssid[5], st.channel, st.rssi);
    }
  }
  return WifiResult::Connected;
#else
  ARG_UNUSED(hint);
  ARG_UNUSED(timeoutMs);
  return WifiResult::NoModule;
#endif
}

void ZephyrWifi::disconnect() {
#ifdef CONFIG_WIFI
  struct net_if* iface = wifiIface();
  if (iface == nullptr) return;
  (void)net_mgmt(NET_REQUEST_WIFI_DISCONNECT, iface, nullptr, 0);
  // The driver finishes the disconnect on its event thread. Wait (bounded)
  // until it is idle, so the next join() is not refused with -EALREADY and
  // a late result of the abandoned attempt cannot answer the next one.
  for (int i = 0; i < 40; ++i) {
    struct wifi_iface_status st = {};
    if (!ifaceStatus(st) || st.state <= WIFI_STATE_INACTIVE) break;
    k_msleep(50);
  }
  k_sem_reset(&g_connectDone);
#endif
}

bool ZephyrWifi::currentAp(WifiAp& out) {
#ifdef CONFIG_WIFI
  struct wifi_iface_status st = {};
  if (!ifaceStatus(st) || st.state < WIFI_STATE_ASSOCIATED) return false;
  out.channel = static_cast<uint8_t>(st.channel);
  return true;
#else
  ARG_UNUSED(out);
  return false;
#endif
}

bool ZephyrWifi::isConnected() {
#ifdef CONFIG_WIFI
  struct wifi_iface_status st = {};
  return ifaceStatus(st) && st.state == WIFI_STATE_COMPLETED && hasIpv4(wifiIface());
#else
  return false;
#endif
}

int16_t ZephyrWifi::rssi() {
#ifdef CONFIG_WIFI
  struct wifi_iface_status st = {};
  if (!ifaceStatus(st) || st.state != WIFI_STATE_COMPLETED) return 0;
  return static_cast<int16_t>(st.rssi);
#else
  return 0;
#endif
}

#ifdef CONFIG_WIFI
namespace {

// Scan results arrive on the net_mgmt event thread; ZephyrWifi::scan()
// waits for them on the app thread. g_scanOut is only set while it waits.
K_SEM_DEFINE(g_scanDone, 0, 1);
K_MUTEX_DEFINE(g_scanLock);
WifiScanList* g_scanOut = nullptr;
struct net_mgmt_event_callback g_scanCb;
bool g_scanCbAdded = false;

WifiSecurity securityOf(enum wifi_security_type t) {
  switch (t) {
    case WIFI_SECURITY_TYPE_NONE:
      return WifiSecurity::Open;
    case WIFI_SECURITY_TYPE_WEP:
      return WifiSecurity::Wep;
    case WIFI_SECURITY_TYPE_PSK:
    case WIFI_SECURITY_TYPE_PSK_SHA256:
    case WIFI_SECURITY_TYPE_WPA_PSK:
    case WIFI_SECURITY_TYPE_FT_PSK:
      return WifiSecurity::WpaPsk;
    case WIFI_SECURITY_TYPE_SAE_HNP:
    case WIFI_SECURITY_TYPE_SAE_H2E:
    case WIFI_SECURITY_TYPE_SAE_AUTO:
    case WIFI_SECURITY_TYPE_WPA_AUTO_PERSONAL:
    case WIFI_SECURITY_TYPE_FT_SAE:
      return WifiSecurity::Wpa3Sae;
    case WIFI_SECURITY_TYPE_EAP:
    case WIFI_SECURITY_TYPE_EAP_PEAP_MSCHAPV2:
    case WIFI_SECURITY_TYPE_EAP_PEAP_GTC:
    case WIFI_SECURITY_TYPE_EAP_TTLS_MSCHAPV2:
    case WIFI_SECURITY_TYPE_EAP_PEAP_TLS:
      return WifiSecurity::Enterprise;
    default:
      break;
  }
  return WifiSecurity::Other;
}

void onScanEvent(struct net_mgmt_event_callback* cb, uint64_t event, struct net_if* /*iface*/) {
  if (event == NET_EVENT_WIFI_SCAN_DONE) {
    k_sem_give(&g_scanDone);
    return;
  }
  if (event != NET_EVENT_WIFI_SCAN_RESULT) return;
  const auto* r = static_cast<const struct wifi_scan_result*>(cb->info);
  if (r == nullptr) return;
  WifiScanEntry e;
  const size_t n = r->ssid_length < sizeof e.ssid - 1 ? r->ssid_length : sizeof e.ssid - 1;
  memcpy(e.ssid, r->ssid, n);
  e.ssid[n] = '\0';
  e.rssi = r->rssi;
  e.channel = r->channel;
  e.security = securityOf(r->security);
  k_mutex_lock(&g_scanLock, K_FOREVER);
  if (g_scanOut != nullptr) g_scanOut->add(e);
  k_mutex_unlock(&g_scanLock);
}

}  // namespace
#endif

bool ZephyrWifi::scan(WifiScanList& out, uint32_t timeoutMs) {
  out = WifiScanList{};
#ifdef CONFIG_WIFI
  struct net_if* iface = wifiIface();
  if (iface == nullptr) return false;
  if (!g_scanCbAdded) {
    net_mgmt_init_event_callback(&g_scanCb, onScanEvent,
                                 NET_EVENT_WIFI_SCAN_RESULT | NET_EVENT_WIFI_SCAN_DONE);
    net_mgmt_add_event_callback(&g_scanCb);
    g_scanCbAdded = true;
  }
  k_mutex_lock(&g_scanLock, K_FOREVER);
  g_scanOut = &out;
  k_mutex_unlock(&g_scanLock);
  k_sem_reset(&g_scanDone);
  const int rc = net_mgmt(NET_REQUEST_WIFI_SCAN, iface, nullptr, 0);
  bool ok = rc == 0;
  if (!ok) {
    LOG_WRN("Wi-Fi scan request failed (%d)", rc);
  } else if (k_sem_take(&g_scanDone, K_MSEC(timeoutMs)) != 0) {
    // No SCAN_DONE (late or dropped event): a failure, not "no networks".
    LOG_WRN("Wi-Fi scan: no end within %u ms", static_cast<unsigned>(timeoutMs));
    ok = false;
  }
  k_mutex_lock(&g_scanLock, K_FOREVER);
  g_scanOut = nullptr;
  k_mutex_unlock(&g_scanLock);
  if (ok) LOG_INF("Wi-Fi scan: %u networks", static_cast<unsigned>(out.count));
  return ok;
#else
  ARG_UNUSED(timeoutMs);
  return false;
#endif
}

void ZephyrWifi::powerOff() {
  disconnect();
  // The ESP32 Wi-Fi driver has no separate radio power-down call; the
  // radio sleeps once disconnected (and is off in deep sleep).
}

bool ZephyrWifi::localIp(char* buf, size_t size) {
  if (size > 0) buf[0] = '\0';
#if defined(CONFIG_WIFI) && defined(CONFIG_NET_IPV4)
  struct net_if* iface = wifiIface();
  if (iface == nullptr) return false;
  struct in_addr* addr = net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED);
  return addr != nullptr && net_addr_ntop(AF_INET, addr, buf, size) != nullptr;
#else
  return false;
#endif
}

// --- SNTP --------------------------------------------------------------------

void ZephyrTimeSync::setServer(const char* host) {
  copyString(server_, host != nullptr ? host : "");
}

bool ZephyrTimeSync::sync(uint32_t timeoutMs, int64_t& epochOut) {
#ifdef CONFIG_SNTP
  // Right after the DHCP lease the first request may go unanswered (seen as
  // -ETIMEDOUT on the CrowPanel while DNS/ARP settle): retry once after a
  // pause, then ask a second server. The queries stay within `timeoutMs`, at
  // most a third of it per try (DNS lookups come on top); a reply on the LAN
  // takes far less.
  const char* const servers[] = {server_, server_, CONFIG_POCKET_NTP_FALLBACK_SERVER};
  const uint32_t t0 = k_uptime_get_32();
  const uint32_t share = timeoutMs / 3;
  for (size_t i = 0; i < ARRAY_SIZE(servers); ++i) {
    if (servers[i][0] == '\0') continue;
    if (i > 0) k_msleep(kNtpRetryPauseMs);
    const uint32_t used = k_uptime_get_32() - t0;
    if (used >= timeoutMs) break;
    const uint32_t left = timeoutMs - used;
    struct sntp_time t = {};
    const uint32_t budget = left < share ? left : share;
    if (budget < 100) break;
    const int rc = sntp_simple(servers[i], sntpTryMs(budget), &t);
    if (rc == 0) {
      if (i > 0) LOG_INF("SNTP %s answered (try %u)", servers[i], static_cast<unsigned>(i + 1));
      epochOut = static_cast<int64_t>(t.seconds);
      return true;
    }
    LOG_WRN("SNTP %s failed (%d)", servers[i], rc);
  }
  return false;
#else
  ARG_UNUSED(timeoutMs);
  ARG_UNUSED(epochOut);
  return false;
#endif
}

// --- TCP ---------------------------------------------------------------------

bool ZephyrTcpConnection::linkUp() {
#ifdef CONFIG_WIFI
  return hasIpv4(wifiIface());
#elif defined(CONFIG_NETWORKING)
  return hasIpv4(net_if_get_default());
#else
  return false;  // native_sim without a network stack
#endif
}

#ifdef CONFIG_NET_SOCKETS
/// Waits until `events` are ready or the deadline passes (then sets
/// timedOut_).
bool ZephyrTcpConnection::waitFor(short events) {
  const int64_t remaining = deadline_ - k_uptime_get();
  if (remaining <= 0) {
    timedOut_ = true;
    return false;
  }
  struct zsock_pollfd pfd = {};
  pfd.fd = fd_;
  pfd.events = events;
  const int rc = zsock_poll(&pfd, 1, static_cast<int>(remaining));
  if (rc == 0) timedOut_ = true;
  return rc == 1 && (pfd.revents & events) != 0;
}
#endif

bool ZephyrTcpConnection::connect(const char* host, uint16_t port, uint32_t timeoutMs) {
  stop();
  timedOut_ = false;
  deadline_ = k_uptime_get() + timeoutMs;
#ifdef CONFIG_NET_SOCKETS
  char portStr[6];
  snprintf(portStr, sizeof portStr, "%u", static_cast<unsigned>(port));
  struct zsock_addrinfo hints = {};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  struct zsock_addrinfo* res = nullptr;
  if (zsock_getaddrinfo(host, portStr, &hints, &res) != 0 || res == nullptr) {
    LOG_WRN("DNS %s failed", host);
    return false;
  }
  fd_ = zsock_socket(res->ai_family, res->ai_socktype, res->ai_protocol);
  if (fd_ < 0) {
    zsock_freeaddrinfo(res);
    return false;
  }
  // Non-blocking throughout: every wait is bounded by the deadline.
  zsock_fcntl(fd_, ZVFS_F_SETFL, zsock_fcntl(fd_, ZVFS_F_GETFL, 0) | ZVFS_O_NONBLOCK);
  int rc = zsock_connect(fd_, res->ai_addr, res->ai_addrlen);
  zsock_freeaddrinfo(res);
  if (rc != 0 && errno == EINPROGRESS && waitFor(ZSOCK_POLLOUT)) {
    int err = 0;
    socklen_t len = sizeof err;
    rc = zsock_getsockopt(fd_, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0 ? 0 : -1;
  }
  if (rc != 0) {
    stop();
    return false;
  }
  return true;
#else
  ARG_UNUSED(host);
  ARG_UNUSED(port);
  return false;
#endif
}

bool ZephyrTcpConnection::write(const char* data, size_t length) {
#ifdef CONFIG_NET_SOCKETS
  while (fd_ >= 0 && length > 0) {
    if (!waitFor(ZSOCK_POLLOUT)) return false;
    const ssize_t n = zsock_send(fd_, data, length, 0);
    if (n < 0 && errno == EAGAIN) continue;
    if (n <= 0) return false;
    data += n;
    length -= static_cast<size_t>(n);
  }
  return fd_ >= 0;
#else
  ARG_UNUSED(data);
  ARG_UNUSED(length);
  return false;
#endif
}

void ZephyrTcpConnection::stop() {
#ifdef CONFIG_NET_SOCKETS
  if (fd_ >= 0) zsock_close(fd_);
#endif
  fd_ = -1;
  len_ = pos_ = 0;
}

bool ZephyrTcpConnection::fill() {
#ifdef CONFIG_NET_SOCKETS
  while (fd_ >= 0) {
    if (!waitFor(ZSOCK_POLLIN | ZSOCK_POLLHUP)) return false;
    const ssize_t n = zsock_recv(fd_, buf_, sizeof buf_, 0);
    if (n < 0 && errno == EAGAIN) continue;
    if (n <= 0) return false;  // end of stream or error
    len_ = static_cast<size_t>(n);
    pos_ = 0;
    return true;
  }
#endif
  return false;
}

int ZephyrTcpConnection::read() {
  if (pos_ >= len_ && !fill()) return -1;
  return buf_[pos_++];
}

size_t ZephyrTcpConnection::readBytes(char* buffer, size_t length) {
  size_t done = 0;
  while (done < length) {
    if (pos_ >= len_ && !fill()) break;
    const size_t n = MIN(length - done, len_ - pos_);
    memcpy(buffer + done, buf_ + pos_, n);
    pos_ += n;
    done += n;
  }
  return done;
}

// --- Phone setup server ----------------------------------------------------------

bool ZephyrTcpListener::open(uint16_t port) {
  close();
#ifdef CONFIG_NET_SOCKETS
  listenFd_ = zsock_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (listenFd_ < 0) {
    LOG_WRN("setup server: no socket (%d)", errno);
    return false;
  }
  int one = 1;
  zsock_setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in addr = {};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  // Non-blocking, or accept() would stall the app's loop.
  const int flags = zsock_fcntl(listenFd_, ZVFS_F_GETFL, 0);
  if (flags < 0 || zsock_fcntl(listenFd_, ZVFS_F_SETFL, flags | ZVFS_O_NONBLOCK) < 0) {
    LOG_WRN("setup server: cannot make the socket non-blocking (%d)", errno);
    close();
    return false;
  }
  // Backlog 2: the phone's real request may queue behind a pre-connect.
  if (zsock_bind(listenFd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof addr) != 0 ||
      zsock_listen(listenFd_, 2) != 0) {
    LOG_WRN("setup server: cannot listen on port %u (%d)", port, errno);
    close();
    return false;
  }
  return true;
#else
  ARG_UNUSED(port);
  return false;
#endif
}

void ZephyrTcpListener::close() {
  drop();
  stopListening();
}

void ZephyrTcpListener::stopListening() {
#ifdef CONFIG_NET_SOCKETS
  if (listenFd_ >= 0) zsock_close(listenFd_);
#endif
  listenFd_ = -1;
}

bool ZephyrTcpListener::accept() {
#ifdef CONFIG_NET_SOCKETS
  if (listenFd_ < 0 || connFd_ >= 0) return false;
  const int fd = zsock_accept(listenFd_, nullptr, nullptr);
  if (fd < 0) return false;  // EAGAIN: nobody waits
  // recv() / send() pass ZSOCK_MSG_DONTWAIT anyway.
  connFd_ = fd;
  return true;
#else
  return false;
#endif
}

int ZephyrTcpListener::read(void* buf, size_t size) {
#ifdef CONFIG_NET_SOCKETS
  if (connFd_ < 0) return -1;
  const ssize_t n = zsock_recv(connFd_, buf, size, ZSOCK_MSG_DONTWAIT);
  if (n > 0) return static_cast<int>(n);
  if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return 0;
  return -1;  // closed by the peer, or an error
#else
  ARG_UNUSED(buf);
  ARG_UNUSED(size);
  return -1;
#endif
}

int ZephyrTcpListener::write(const void* data, size_t size) {
#ifdef CONFIG_NET_SOCKETS
  if (connFd_ < 0) return -1;
  const ssize_t n = zsock_send(connFd_, data, size, ZSOCK_MSG_DONTWAIT);
  if (n >= 0) return static_cast<int>(n);
  if (errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOBUFS) return 0;
  return -1;
#else
  ARG_UNUSED(data);
  ARG_UNUSED(size);
  return -1;
#endif
}

void ZephyrTcpListener::drop() {
#ifdef CONFIG_NET_SOCKETS
  // Zephyr's TCP sends what is queued before the FIN.
  if (connFd_ >= 0) zsock_close(connFd_);
#endif
  connFd_ = -1;
}

bool ZephyrRandom::fill(void* buf, size_t size) {
#ifdef CONFIG_CSPRNG_ENABLED
  return sys_csrand_get(buf, size) == 0;
#else
  ARG_UNUSED(buf);
  ARG_UNUSED(size);
  return false;
#endif
}

}  // namespace zp
}  // namespace pocket
