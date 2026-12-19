#pragma once
// FakeTcpConnection — scripted ITcpConnection for host tests.
//
//   FakeTcpConnection tcp;
//   tcp.response = "HTTP/1.1 200 OK\r\n\r\n[]";
//   tcp.timeoutAfter = 10;   // optional: deadline hits after 10 bytes
//
// Records what the client sent; each connect() rewinds the response.

#include <string.h>

#include <string>

#include "net/bambuddy_http_client.h"

namespace pocket {

class FakeTcpConnection : public ITcpConnection {
 public:
  bool link = true;
  bool connectOk = true;
  bool writeOk = true;
  std::string response;
  /// Bytes delivered before the deadline expires; -1 = never.
  long timeoutAfter = -1;

  // Observations
  std::string sent;
  std::string host;
  uint16_t port = 0;
  uint32_t timeoutMs = 0;
  unsigned connects = 0;
  unsigned stops = 0;
  bool open = false;
  size_t delivered = 0;

  bool linkUp() override { return link; }

  bool connect(const char* h, uint16_t p, uint32_t t) override {
    ++connects;
    host = h;
    port = p;
    timeoutMs = t;
    pos_ = 0;
    delivered = 0;
    timedOut_ = false;
    sent.clear();
    open = connectOk;
    return connectOk;
  }

  bool write(const char* data, size_t length) override {
    if (!writeOk) return false;
    sent.append(data, length);
    return true;
  }

  int read() override {
    if (!open || exhaustedByDeadline() || pos_ >= response.size()) return -1;
    ++delivered;
    return static_cast<unsigned char>(response[pos_++]);
  }

  size_t readBytes(char* buffer, size_t length) override {
    size_t n = 0;
    while (n < length) {
      int c = read();
      if (c < 0) break;
      buffer[n++] = static_cast<char>(c);
    }
    return n;
  }

  bool timedOut() const override { return timedOut_; }

  void stop() override {
    ++stops;
    open = false;
  }

 private:
  bool exhaustedByDeadline() {
    if (timeoutAfter >= 0 && delivered >= static_cast<size_t>(timeoutAfter)) {
      timedOut_ = true;
      return true;
    }
    return false;
  }

  size_t pos_ = 0;
  bool timedOut_ = false;
};

}  // namespace pocket
