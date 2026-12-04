#pragma once
#include <poolguard/config.hpp>

namespace poolguard {

// A sink receives finished report text (one or more lines, ending in '\n'). It must not throw.
using ReportSink = void (*)(const char* text, void* user);

// nullptr restores the default sink, which writes to stderr with std::fputs and flushes.
void set_report_sink(ReportSink sink, void* user) noexcept;

}  // namespace poolguard
