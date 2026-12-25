#pragma once

#include "common.h"

namespace Watchdog {

// Runs the lightweight guardian process:
// - Enforces single instance (if already running, brings existing Settings window to front)
// - Launches worker child process ("--worker")
// - Automatically restarts worker ("--worker --minimized --recovered") on any non-zero exit / crash
// - Exits cleanly (code 0) when user clicks Exit (worker returns 0) or Windows shuts down
int RunGuardian(bool startMinimized);

} // namespace Watchdog
