// Main-thread stack of one full wake (docs/zephyr.md, "Main thread stack"):
// App::begin() on a power-on wake runs Wi-Fi, SNTP, the poll of the real
// HTTP client over the Bambuddy 1.4.0 fixtures (printers, a status with two
// AMS units, queue, today's prints), the alert engine and the view, in a
// thread whose stack is painted first. The peak is the host's (x86-64, -O0,
// sanitizers), not the device's: the budget catches a multi-KB local or
// temporary coming back (`x = PollSnapshot{}` cost 3 KB per frame). The
// device's own worst case is checked on the ESP32-S3 build in CI
// (tools/stack_report.py).

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include <memory>
#include <string>
#include <vector>

#include "app/app.h"
#include "fake_platform.h"
#include "fake_tcp.h"
#include "fixtures.h"
#include "net/bambuddy_http_client.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

constexpr int64_t kDay = 1797328800;  // 2026-12-15T10:00:00Z (the fixtures' day)
/// The host peak of the wake above an empty thread's, in bytes: ~10.8 KB
/// (gcc 14, Debug); 48 KB with the snapshot temporaries.
constexpr size_t kHostBudget = 12 * 1024;
constexpr size_t kStackBytes = 1024 * 1024;
constexpr uint8_t kPaint = 0xA5;

std::string ok200(const std::string& body) {
  return "HTTP/1.1 200 OK\r\ncontent-type: application/json\r\ncontent-length: " +
         std::to_string(body.size()) + "\r\n\r\n" + body;
}

/// Answers each request with the fixture of its route.
class BambuddyTcp : public FakeTcpConnection {
 public:
  bool write(const char* data, size_t length) override {
    const std::string req(data, length);
    const char* fixture = "bambuddy-1.4.0/printers.json";
    if (req.find(" /api/v1/printers/1/status") != std::string::npos) {
      fixture = "bambuddy-1.4.0/derived/status_two_ams.json";
    } else if (req.find(" /api/v1/queue/") != std::string::npos) {
      fixture = "bambuddy-1.4.0/queue_all.json";
    } else if (req.find(" /api/v1/archives/prints") != std::string::npos) {
      fixture = "bambuddy-1.4.0/derived/archives_prints_2026-12-15.json";
    }
    response = ok200(loadFixture(fixture));
    requests.push_back(req.substr(0, req.find('\r')));
    return FakeTcpConnection::write(data, length);
  }
  std::vector<std::string> requests;
};

struct Rig {
  FakeClock clock;
  FakeWifi wifi;
  FakeTimeSync ntp;
  BambuddyTcp tcp;
  BambuddyHttpClient client{tcp, "http://192.0.2.5:8000", "bb_0123456789abcdef", 1000};
  FakePower power;
  alignas(8) uint8_t block[16 * 1024] = {};
  MemoryStateStore store{block, sizeof block};
  FakeTouch touch;
  FakeBuzzer buzzer;
  FakeBattery battery;
  RecordingView view;
  std::unique_ptr<App> app;

  Rig() {
    ntp.epoch = kDay;
    power.clock = &clock;
    power.cause = WakeCause::PowerOn;
  }
};

/// Runs `fn(arg)` on a painted stack; returns the bytes it touched.
size_t stackUse(void* (*fn)(void*), void* arg) {
  std::vector<uint8_t> stack(kStackBytes, kPaint);
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstack(&attr, stack.data(), stack.size());
  pthread_t t;
  TEST_ASSERT_EQUAL(0, pthread_create(&t, &attr, fn, arg));
  pthread_join(t, nullptr);
  pthread_attr_destroy(&attr);
  size_t untouched = 0;
  while (untouched < stack.size() && stack[untouched] == kPaint) ++untouched;
  return stack.size() - untouched;
}

void* idle(void*) { return nullptr; }

void* wake(void* arg) {
  Rig& r = *static_cast<Rig*>(arg);
  AppDeps deps{r.clock, r.wifi, r.ntp, r.client, r.power, r.store, r.touch, r.buzzer, r.battery,
               r.view};
  r.app.reset(new App(deps, AppConfig{}, AppExtras{}));
  r.app->begin();
  return nullptr;
}

}  // namespace

void test_full_wake_with_fixtures_stays_in_stack_budget() {
  Rig r;
  const size_t base = stackUse(idle, nullptr);
  const size_t used = stackUse(wake, &r);
  // The wake really went the whole way: every route, data on screen.
  TEST_ASSERT_EQUAL(4u, r.tcp.requests.size());
  TEST_ASSERT_TRUE(r.app->model().hasData);
  TEST_ASSERT_TRUE(r.app->model().queueValid);
  TEST_ASSERT_EQUAL(1, r.app->model().poll->printerCount);
  const size_t peak = used - base;
  printf("host stack of a full wake: %zu bytes (empty thread %zu)\n", peak, base);
  TEST_ASSERT_LESS_OR_EQUAL_size_t(kHostBudget, peak);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_full_wake_with_fixtures_stays_in_stack_budget);
  return UNITY_END();
}
