#pragma once
// Hardened release mode: catches double free, foreign free and interior free on every call, in
// fast (release) builds, with C++26-contracts-style enforce/observe behaviour.
#include <cstdint>
#include <poolguard/config.hpp>

namespace poolguard {

// kEnforce: report one line, then trap (the default). kObserve: report, count, drop the bad free.
enum class HardeningMode : std::uint8_t { kEnforce, kObserve };
enum class Violation : std::uint8_t { kDoubleFree, kNotOwned, kInteriorPointer };

struct ViolationInfo {
  Violation kind;
  const void* ptr;
  const char* pool_name;
};

// Must not throw. Called while the pool is in a consistent state; it may log, count or trap.
using ViolationHandler = void (*)(const ViolationInfo&) noexcept;

void set_hardening_mode(HardeningMode mode) noexcept;  // process-wide; default kEnforce
void set_violation_handler(
    ViolationHandler handler) noexcept;         // nullptr = built-in one-line message
std::uint64_t hardening_violations() noexcept;  // how many so far (useful in observe)

namespace detail {
// Counts the violation, calls the handler, and traps when the mode is kEnforce.
void hardening_violate(Violation kind, const void* ptr, const char* pool_name) noexcept;
}  // namespace detail

}  // namespace poolguard
