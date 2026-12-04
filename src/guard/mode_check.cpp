// Defines the one link-time mode guard function that config.hpp references, for example
// poolguard_mode_checked1_asan0(). A program compiled with other modes fails to link.
#include <poolguard/config.hpp>

#define POOLGUARD_MODE_FN_(c, a) poolguard_mode_checked##c##_asan##a
#define POOLGUARD_MODE_FN(c, a) POOLGUARD_MODE_FN_(c, a)

extern "C" int POOLGUARD_MODE_FN(POOLGUARD_CHECKED, POOLGUARD_ASAN)(void) { return 0; }
