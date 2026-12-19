#pragma once
// Host-test helper: loads a fixture file from test/fixtures/.
//
// FIXTURE_DIR is defined by the `native` env in platformio.ini as the absolute
// path of test/fixtures. A missing or unreadable fixture fails the current
// Unity test (and returns an empty string).

#include <stdio.h>
#include <unity.h>

#include <string>

#ifndef FIXTURE_DIR
#error "FIXTURE_DIR must be defined (see [env:native] in platformio.ini)"
#endif

/// Reads FIXTURE_DIR "/" relPath, e.g. loadFixture("bambuddy-1.4.0/printers.json").
inline std::string loadFixture(const char* relPath) {
  std::string path = std::string(FIXTURE_DIR) + "/" + relPath;
  std::string data;
  FILE* f = fopen(path.c_str(), "rb");
  if (f == nullptr) {
    std::string msg = "fixture not found: " + path;
    TEST_FAIL_MESSAGE(msg.c_str());
    return data;
  }
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) data.append(buf, n);
  fclose(f);
  return data;
}
