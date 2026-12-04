#include "guard/report.hpp"

#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <poolguard/report.hpp>

namespace poolguard {
namespace {

void default_sink(const char* text, void* /*user*/) {
  (void)std::fputs(text, stderr);
  (void)std::fflush(stderr);
}

struct SinkState {
  std::mutex mu;
  ReportSink sink = &default_sink;
  void* user = nullptr;
};

SinkState& sink_state() {
  static auto* s = new SinkState;  // never deleted, on purpose (no global destructors)
  return *s;
}

}  // namespace

void set_report_sink(ReportSink sink, void* user) noexcept {
  SinkState& s = sink_state();
  const std::lock_guard<std::mutex> g(s.mu);
  s.sink = (sink != nullptr) ? sink : &default_sink;
  s.user = (sink != nullptr) ? user : nullptr;
}

namespace detail {

void emit_report(const char* text) noexcept {
  SinkState& s = sink_state();
  const std::lock_guard<std::mutex> g(s.mu);
  s.sink(text, s.user);
}

void check_failed(const char* expr, const char* file, int line) noexcept {
  char buf[512];
  (void)std::snprintf(buf, sizeof buf, "poolguard: internal check failed: %s at %s:%d\n", expr,
                      file, line);
  emit_report(buf);
  std::abort();
}

}  // namespace detail
}  // namespace poolguard
