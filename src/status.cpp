#include <poolguard/status.hpp>

namespace poolguard {

const char* to_string(Status s) noexcept {
  switch (s) {
    case Status::kOk:
      return "ok";
    case Status::kOutOfMemory:
      return "out of memory";
    case Status::kInvalidArgument:
      return "invalid argument";
    case Status::kNotOwned:
      return "not owned";
    case Status::kInternal:
      return "internal error";
  }
  return "unknown status";
}

}  // namespace poolguard
