#pragma once

// The product's part of the crash-loop escalation (Z-927): the openClu's own subsystems, task names and fault restarts,
// as lists that lib/core/crash_escalation expands by including this header by name.  Another product supplies its own
// library with this name and these lists; crash_escalation.cpp stays compiled once.  Macros only: no code, no state.
//
// Contract of a replacement:
//  - CRASH_PARTS_SUBSYSTEMS names Web, Net, Boot and Unknown (the generic code reads them); numbers are the list order
//    and index crash_by[] in the RTC header, so a new entry goes at the end.
//  - CRASH_PARTS_OPTIONAL and CRASH_PARTS_MINIMAL_ROUTES hold at least one entry; CRASH_PARTS_SAFE_MODE and
//    CRASH_PARTS_FAULT_RESTARTS may be empty.
//  - at most eight subsystems (Decision::disabled_mask is 8 bits).

// X(enumerator, API name): part of the panel a crash is attributed to.  Boot: the setup() of loopTask.
#define CRASH_PARTS_SUBSYSTEMS(X)                                                                                      \
  X(Grenton, "clu")                                                                                                \
  X(Plugins, "plugins")                                                                                                \
  X(Ui, "ui")                                                                                                          \
  X(Web, "web")                                                                                                        \
  X(Net, "net")                                                                                                        \
  X(Boot, "boot")                                                                                                      \
  X(Unknown, "unknown")

// X(ESP-IDF task name, subsystem) (docs/stack-audit.md 3.1); "tfbus" is the TF-Bus module task of the tfbus image (no
// grenton task there): its bus side counts like the CLU emulation, so the escalation leaves the module out
// (tfbus::start) after repeated crashes; "portal" is the startupPortal exchange task (Z-853): network work of the net
// module.
#define CRASH_PARTS_TASKS(X)                                                                                           \
  X("clu", Grenton)                                                                                                \
  X("cluplug", Plugins)                                                                                                \
  X("cluio", Plugins)                                                                                                  \
  X("mqtt_task", Plugins)                                                                                              \
  X("ui", Ui)                                                                                                          \
  X("httpd", Web)                                                                                                      \
  X("net", Net)                                                                                                        \
  X("tiT", Net)                                                                                                        \
  X("sys_evt", Net)                                                                                                    \
  X("wifi", Net)                                                                                                       \
  X("arduino_events", Net)                                                                                             \
  X("tfbus", Grenton)                                                                                                  \
  X("portal", Net)

// X(subsystem): what decide() can leave out; the rest of the panel always starts.
#define CRASH_PARTS_OPTIONAL(X) X(Grenton) X(Plugins) X(Ui)

// X(subsystem): what decide() also leaves out at Thresholds::safe_mode crashes in a row (the safe mode of 0.1.x).
#define CRASH_PARTS_SAFE_MODE(X) X(Ui)

// X(restart class, subsystem): the product's counted fault restarts, placed between HeapLow and Other in the
// crash_escalation::Restart numbering.  LuaPanic: Lua error outside any protected call, counted against Grenton.
#define CRASH_PARTS_FAULT_RESTARTS(X) X(LuaPanic, Grenton)

// X(URI): the routes the web server keeps in WebMode::Minimal, exact strings of the product's route registration
// (Z-927: this product's routes, so the product's list).
#define CRASH_PARTS_MINIMAL_ROUTES(X)                                                                                  \
  X("/api/status") X("/health/live") X("/health/ready") X("/api/logs") X("/api/coredump") X("/api/ota")                \
      X("/api/reboot") X("/api/auth") X("/*")
