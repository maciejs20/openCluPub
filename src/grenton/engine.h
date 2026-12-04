#pragma once

// Engine facade of the grenton module: the one interface through which the always-built Grenton code (the task loop
// in task.cpp, grenton::start(), the frame handlers of src/grenton/proto/, the status snapshot, forget) reaches the
// engine that runs the project of Object Manager: the Lua engine of src/grenton/script/ (board::kFeatures.lua,
// scripts/build/features.py).  This header includes no engine library, so it compiles on every board; the callers call
// it unconditionally.
//
// Threads: prepare() from grenton::start() (app task, before the grenton task runs); every other function from the
// grenton task only (the engine state, the project files and the sockets belong to it).

#include <sys/select.h>

#include <cstddef>
#include <cstdint>

#include "grenton/grenton.h"
#include "task_loop.h"

namespace grenton::internal
{
struct FrameContext;
}

namespace grenton::engine
{

// Longest value of a req: answer (F-32): the answer buffers of the workspace and the resp: frame are sized by it.
constexpr std::size_t kReqResultCap = 2048;

// --- start (in this order) ---

// Before the grenton task starts: the allocators of the per-object state, the class catalogue of the identity (CLU or
// GATE) and the SmartPanel queues where the board has them.  App task, from grenton::start().
void prepare();
// First step of the grenton task (before its workspace): binds the engine to the task stack.
void attach_task();
// After the module list: the hooks the engine's objects call into openClu (port snapshot, tree-name table,
// SmartPanel snapshot).  Grenton task, at start.
void install_hooks();
// Opens the engine and loads the project (with the persistent object state: Storage, SETTINGS.USR); on failure the
// dashboard note says why and the engine stays closed.  Grenton task, at start.
void open();

// --- project ---

// Loads the project again (after an upload, req_reset, forget, the operator's reload) and publishes the status; true
// when it started.  A closed engine opens again.  Grenton task.
bool reload();
// Forget (docs/grenton.md 5.4): drops the persistent object state of the project and closes the engine; the reload
// that follows finds no project.  Grenton task, from forget_project().
void forget();
// Applies the settings the engine mirrors (CLU features 22/23, D-23) after a settings change.  Grenton task, every
// loop pass.
void apply_settings();

// True when the open project has a ONEW_SENSOR object (class 23, number 0) with serial number `sn`; false without an
// open engine.  Grenton task (the 1-Wire automatic binding, A-131).
bool onewire_object(std::uint32_t sn);

// --- loop pass (in this order) ---

// Port inputs and values of the data sources to the module objects, the module-side output timing and the SmartPanel
// input of the emulated module `module_sn`.  Grenton task.
void step_port_io(std::uint32_t now, std::uint32_t module_sn);
// Bus objects of the identity (GATE Modbus) before the project runs.  Grenton task.
void step_gate(std::uint32_t now);
// The project: timers, events, deferred req: answers, the SmartPanel page.  Grenton task.
void step(std::uint32_t now);
// Client reports of the registered clients (clientRegister) sent on `fd`.  Grenton task.
void send_client_reports(int fd, std::uint32_t now);
// Saves of the persistent object state when due (Storage, SETTINGS.USR).  Grenton task.
void step_persist(std::uint32_t now);
// Logs of the engine counters (heap refusals, aborted slices, failed host steps), one line per rise.  Grenton task.
void step_logs();
// The engine's part of the loop delay: the next module output deadline and its source.  Grenton task.
void fill_loop_delay(task_loop::LoopDelayInput &in, std::uint32_t now);
// Sockets of the engine's objects the loop also waits on (GATE Modbus TCP).  Grenton task.
void add_wait_fds(fd_set &set, int &max_fd);

// --- frames (handlers of src/grenton/proto/udp/dispatch.cpp) ---

// req: runs the body and answers now, later or never (F-31).  Grenton task.
void handle_req(const internal::FrameContext &ctx);
// resp: hands the answer of a remote call to the call waiting on its session.  Grenton task.
void handle_resp(const internal::FrameContext &ctx);
// MeasurementKey of the CLU object (CLU:set(34, ...)); "" while it has none (valid until the next load).  Grenton
// task.
const char *measurement_key();
// QoS peers of the project (RemoteClu objects with QoS 1): their count and the address (host order) of entry `index`
// (0 past the end).  Grenton task.
std::size_t qos_peer_count();
std::uint32_t qos_peer(std::size_t index);
// TCP client `slot` left: its deferred req: answers are dropped.  Grenton task.
void forget_client(std::int8_t slot);

// --- status ---

// The engine's fields of the status snapshot `next` (counters, limits, heap, port 24, SmartPanel), and the suffix of
// its `lua` text; called last, after the module fields.  Grenton task (publish_status).
void fill_status(Snapshot &next);
// Rows of the engine on the memory page (core/mem_registry).  Grenton task, with publish_status.
void publish_memory();

} // namespace grenton::engine
