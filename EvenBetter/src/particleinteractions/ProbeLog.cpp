#include "ProbeLog.hpp"

// Release build: probe logging is compiled out. The functions remain so
// call sites are unchanged, but nothing is written to logcat and no log
// file is created in the launcher's media folder.
namespace particle_interactions {
void probeLog(const char*) noexcept {}
void probeLogOnce(unsigned, const char*) noexcept {}
}
