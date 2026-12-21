#pragma once
// Fakes for the phone setup server (app/phone_setup.h): a scripted TCP
// listener, a scripted random source and a Wi-Fi with a LAN address.

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <deque>
#include <string>
#include <vector>

#include "fake_platform.h"
#include "platform/platform.h"

namespace pocket {

/// Connections arrive from a script; every write is recorded.
class FakeListener : public ITcpListener {
 public:
  struct Peer {
    std::string in;
    size_t chunk = 4096;      ///< bytes per read()
    bool closeAfter = false;  ///< read() -1 once `in` is used up
  };
  bool openOk = true;
  bool opened = false;
  uint16_t port = 0;
  unsigned opens = 0;
  std::deque<Peer> waiting;
  bool connected = false;
  Peer peer;
  size_t pos = 0;
  std::string out;                 ///< current connection's output
  std::vector<std::string> closed; ///< output of every dropped connection
  size_t writeCap = 1 << 20;       ///< bytes taken per write()
  bool writeFull = false;          ///< write() takes nothing
  bool holdReads = false;          ///< read() has nothing yet

  bool open(uint16_t p) override {
    ++opens;
    port = p;
    opened = openOk;
    return openOk;
  }
  void close() override {
    if (connected) drop();
    opened = false;
  }
  void stopListening() override { opened = false; }
  bool accept() override {
    if (!opened || connected || waiting.empty()) return false;
    peer = waiting.front();
    waiting.pop_front();
    pos = 0;
    out.clear();
    connected = true;
    return true;
  }
  int read(void* buf, size_t size) override {
    if (!connected) return -1;
    if (holdReads) return 0;
    if (pos >= peer.in.size()) return peer.closeAfter ? -1 : 0;
    size_t n = peer.in.size() - pos;
    if (n > size) n = size;
    if (n > peer.chunk) n = peer.chunk;
    memcpy(buf, peer.in.data() + pos, n);
    pos += n;
    return static_cast<int>(n);
  }
  int write(const void* data, size_t size) override {
    if (!connected) return -1;
    if (writeFull) return 0;
    const size_t n = size < writeCap ? size : writeCap;
    out.append(static_cast<const char*>(data), n);
    return static_cast<int>(n);
  }
  void drop() override {
    if (!connected) return;
    closed.push_back(out);
    out.clear();
    connected = false;
  }
  void push(const std::string& in, size_t chunk = 4096) {
    Peer p;
    p.in = in;
    p.chunk = chunk;
    waiting.push_back(p);
  }
};

class FakeRandom : public IRandom {
 public:
  std::deque<uint32_t> values;
  bool ok = true;
  bool fill(void* buf, size_t size) override {
    if (!ok || size != sizeof(uint32_t)) return false;
    uint32_t v = 4242;
    if (!values.empty()) {
      v = values.front();
      values.pop_front();
    }
    memcpy(buf, &v, sizeof v);
    return true;
  }
};

class LanWifi : public FakeWifi {
 public:
  const char* ip = "192.168.1.50";
  bool localIp(char* buf, size_t size) override {
    snprintf(buf, size, "%s", connected ? ip : "");
    return connected;
  }
};

}  // namespace pocket
