#pragma once
// Shared helpers for the poolguard tests.
#include <gtest/gtest.h>

#include <poolguard/config.hpp>
#include <poolguard/report.hpp>
#include <string>

namespace pgtest {

// Captures report text while alive; restores the default sink when destroyed.
class CaptureReports {
 public:
  CaptureReports() {
    poolguard::set_report_sink(
        [](const char* t, void* u) { static_cast<std::string*>(u)->append(t); }, &text_);
  }
  ~CaptureReports() { poolguard::set_report_sink(nullptr, nullptr); }
  CaptureReports(const CaptureReports&) = delete;
  CaptureReports& operator=(const CaptureReports&) = delete;
  CaptureReports(CaptureReports&&) = delete;
  CaptureReports& operator=(CaptureReports&&) = delete;
  const std::string& text() const { return text_; }

 private:
  std::string text_;
};

}  // namespace pgtest

// Mode guards ("Mode" column of the spec's test tables).
#define PG_ONLY_CHECKED() \
  if (!POOLGUARD_CHECKED) GTEST_SKIP() << "checked mode only"
#define PG_ONLY_FAST() \
  if (POOLGUARD_CHECKED) GTEST_SKIP() << "fast mode only"
#define PG_ONLY_ASAN() \
  if (!POOLGUARD_ASAN) GTEST_SKIP() << "asan preset only"
