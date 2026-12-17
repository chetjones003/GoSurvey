#include "CrashBuildInfo.hpp"

#include "BuildCommit.hpp"

namespace crashReporter {

// Alone in its own file and library: it is compiled from source every build, even when the code that
// calls it comes from a prebuilt library (issue #1832).
const char* BuildCommit() { return GOSURVEY_GIT_COMMIT; }

}  // namespace crashReporter
