// Evaluation of the CLU emulation area (fault_eval.h evaluate_clu, O0 catalogue §1 clu, §3): the 70 clu.* codes in
// catalogue order, the former Grenton rules of the overview page (D14) in firmware. Where the 1.21.0 /health/ready
// issue and the page condition differ, a code is active when either holds and is emitted once. Pure: any task.

#include <cstdint>

#include "fault_catalog.h"
#include "fault_emit.h"
#include "fault_eval.h"

namespace faults
{

namespace
{

using detail::emit;
using grenton::task_loop::ReadyIssue;

// Results of the address set by Object Manager that are faults (grenton_ip::OmIpResult 2-5; 1 "skipped" is an
// information item of the page, 0 is success).
constexpr uint8_t kOmIpRejected = 2;
constexpr uint8_t kOmIpInvalid = 3;
constexpr uint8_t kOmIpSaveFailed = 4;
constexpr uint8_t kOmIpUnassigned = 5;
// Reasons of an address mismatch after an Object Manager address (grenton_ip::IpMismatch).
constexpr uint8_t kMismatchTimeout = 1;
constexpr uint8_t kMismatchNoLink = 2;

// Setup: workspace, factory constants, Secret Key, project key, module list (not on a GATE identity).
void eval_setup(const CluInputs &c, Sink &sink)
{
  emit(sink, !c.workspace, code("clu.noMemory"), "clu");
  const bool off = c.issue == ReadyIssue::Off;
  emit(sink, !c.factory, code("clu.noFactory"), "clu");
  emit(sink, c.factory && (!c.enabled || off), code("clu.noSecretKey"), "clu");
  emit(sink, c.key_derived, code("clu.keyDerived"), "clu");
  emit(sink, c.enabled && !c.project_key_set, code("clu.noProjectKey"), "clu");
  emit(sink, c.key_store_failed || c.issue == ReadyIssue::KeyStore, code("clu.keyStoreFailed"), "clu");
  emit(sink, !c.devices && !c.gate_identity, code("clu.noModules"), "clu");
}

// Module list (MD-1) and the board's object slots.
void eval_devices(const CluInputs &c, Sink &sink)
{
  emit(sink, c.devices_file_rejected, code("clu.devicesRejected"), "clu");
  emit(sink, c.devices_file_read_error, code("clu.devicesReadError"), "clu");
  emit(sink, c.sensors_dropped, code("clu.sensorsDropped"), "clu");
  emit(sink, c.bindings_dropped, code("clu.bindingsDropped"), "clu");
  emit(sink, c.outputs_refresh_skipped, code("clu.outputsStale"), "clu");
  emit(sink, c.object_alloc_failed, code("clu.objectNoMemory"), "clu");
  emit(sink, c.overflow_name != nullptr, code("clu.objectLimit"), c.overflow_name);
}

// Listening ports: UDP 1234 (with the health issue NoUdp), TFTP 69 and TCP 2001 once the workspace exists.
void eval_listen(const CluInputs &c, Sink &sink)
{
  const uint8_t not_listening = code("clu.notListening");
  emit(sink, (c.workspace && !c.udp) || c.issue == ReadyIssue::NoUdp, not_listening, "udp1234");
  emit(sink, c.workspace && !c.tftp_listen, not_listening, "tftp69");
  emit(sink, c.workspace && !c.tcp_listen, code("clu.tcpClosed"), "tcp2001");
}

// Project state as the page's Lua state: not loaded, read error, emergency (the GATE float cause belongs to the gate
// area), or the stubs and module objects off the list of the loaded scripts.
void eval_project(const CluInputs &c, Sink &sink)
{
  const bool health_emergency = c.issue == ReadyIssue::Emergency;
  if (!c.lua_loaded || c.issue == ReadyIssue::NoProject)
  {
    sink.add(code("clu.noProject"), "clu");
  }
  else if (c.emergency == CluEmergency::ReadError || (health_emergency && c.emergency_read_error))
  {
    sink.add(code("clu.projectReadError"), "clu");
  }
  else if (c.emergency == CluEmergency::GateFloat)
  {
    return;
  }
  else if (c.emergency == CluEmergency::LoadError || health_emergency)
  {
    sink.add(code("clu.emergency"), "clu");
  }
  else
  {
    emit(sink, c.lua_stubs > 0, code("clu.stubObjects"), "clu");
    emit(sink, c.lua_missing_modules > 0, code("clu.modulesMissing"), "clu");
  }
}

// Static engine (LITE) rows, the event rows and the Lua rows (only with the Lua engine).
void eval_engine(const CluInputs &c, Sink &sink)
{
  if (c.static_engine)
  {
    emit(sink, c.lite_load_failed, code("clu.liteLoadFailed"), "clu");
    emit(sink, c.lite_lines_skipped, code("clu.liteLinesSkipped"), "clu");
    emit(sink, c.lite_text_cut, code("clu.liteTextCut"), "clu");
    emit(sink, c.lite_action_errors, code("clu.liteActionErrors"), "clu");
  }
  emit(sink, c.events_dropped, code("clu.eventsDropped"), "clu");
  emit(sink, c.event_loop, code("clu.eventLoop"), "clu");
  if (c.lua)
  {
    emit(sink, c.event_no_memory, code("clu.eventNoMemory"), "lua");
    emit(sink, c.script_timeout, code("clu.scriptTimeout"), "lua");
    emit(sink, c.lua_host_error, code("clu.luaHostError"), "lua");
    emit(sink, c.lua_error, code("clu.luaError"), "lua");
    emit(sink, c.lua_no_memory, code("clu.luaNoMemory"), "lua");
    emit(sink, c.lua_no_psram, code("clu.luaNoPsram"), "lua");
  }
}

// Run time of the module: names, telnet log, memory, calls, pools, reports, Storage, settings, frames, answers.
void eval_run(const CluInputs &c, Sink &sink)
{
  emit(sink, c.tree_names, code("clu.treeNames"), "clu");
  emit(sink, c.telnet_dropped, code("clu.telnetDropped"), "telnet23");
  emit(sink, c.file_no_memory, code("clu.fileNoMemory"), "clu");
  emit(sink, c.frame_no_memory, code("clu.frameNoMemory"), "clu");
  emit(sink, c.call_rejected, code("clu.callRejected"), "clu");
  emit(sink, c.pool_full, code("clu.poolFull"), "clu");
  emit(sink, c.freedraw_overflow, code("clu.freedrawOverflow"), "clu");
  emit(sink, c.client_report_dropped, code("clu.clientReportDropped"), "clu");
  emit(sink, c.therm_no_scheduler, code("clu.thermNoScheduler"), "clu");
  emit(sink, c.storage_load_failed, code("clu.storageLoadFailed"), "clu");
  emit(sink, c.storage_save_failed, code("clu.storageSaveFailed"), "clu");
  emit(sink, c.object_settings_failed, code("clu.objectSettingsFailed"), "clu");
  emit(sink, c.frames_rejected, code("clu.framesRejected"), "clu");
  emit(sink, c.replies_lost, code("clu.repliesLost"), "clu");
}

// SmartPanel emulation counters (only with the feature).
void eval_smartpanel(const CluInputs &c, Sink &sink)
{
  if (!c.smartpanel)
  {
    return;
  }
  emit(sink, c.sp_touch_lost, code("clu.spTouchLost"), "smartpanel");
  emit(sink, c.sp_key_no_script, code("clu.spKeyNoScript"), "smartpanel");
  emit(sink, c.sp_key_errors, code("clu.spKeyErrors"), "smartpanel");
  emit(sink, c.sp_remote_failed, code("clu.spRemoteFailed"), "smartpanel");
  emit(sink, c.sp_therm_ids_refused, code("clu.spThermIdsRefused"), "smartpanel");
  emit(sink, c.sp_therm_queue_full, code("clu.spThermQueueFull"), "smartpanel");
}

// Value ports, remote calls, TCP and UDP frames.
void eval_frames(const CluInputs &c, Sink &sink)
{
  emit(sink, c.value_ports_no_data, code("clu.valuePortsNoData"), "clu");
  emit(sink, c.remote_too_long, code("clu.remoteTooLong"), "clu");
  emit(sink, c.tcp_dropped, code("clu.tcpDropped"), "tcp2001");
  emit(sink, c.udp_send_failed, code("clu.udpSendFailed"), "udp1234");
}

// The address of openClu: om.lua mismatch, the Object Manager address results and mismatch reasons.
void eval_address(const CluInputs &c, Sink &sink)
{
  emit(sink, c.ip_mismatch, code("clu.ipMismatch"), "clu");
  emit(sink, c.om_ip_result == kOmIpRejected, code("clu.omIpRejected"), "clu");
  emit(sink, c.om_ip_result == kOmIpInvalid, code("clu.omIpInvalid"), "clu");
  emit(sink, c.om_ip_result == kOmIpSaveFailed, code("clu.omIpSaveFailed"), "clu");
  emit(sink, c.om_ip_result == kOmIpUnassigned, code("clu.omIpUnassigned"), "clu");
  emit(sink, c.ip_mismatch_reason == kMismatchTimeout, code("clu.ipWaitTimeout"), "clu");
  emit(sink, c.ip_mismatch_reason == kMismatchNoLink, code("clu.ipNoLink"), "clu");
}

// Ports of the plugins, the value queue, the port 24 shell (Lua engine, closed while no client is served) and the
// SmartPanel thermostat page memory.
void eval_ports(const CluInputs &c, Sink &sink)
{
  emit(sink, c.port_input_overflow, code("clu.portInputOverflow"), "clu");
  emit(sink, c.port_updates_lost, code("clu.portUpdatesLost"), "clu");
  emit(sink, c.port_queue_no_memory, code("clu.portQueueNoMemory"), "clu");
  emit(sink, c.lua && c.workspace && !c.shell_listen && !c.shell_client, code("clu.shellClosed"), "telnet24");
  emit(sink, c.smartpanel && c.sp_therm_no_memory, code("clu.spThermNoMemory"), "smartpanel");
}

} // namespace

// See fault_eval.h.
void evaluate_clu(const CluInputs &c, Sink &sink)
{
  if (!c.present)
  {
    return;
  }
  // A task that does not run publishes an empty snapshot: only that code (as the page did).
  if (!c.running || c.issue == ReadyIssue::NotRunning)
  {
    sink.add(code("clu.notRunning"), "clu");
    return;
  }
  eval_setup(c, sink);
  eval_devices(c, sink);
  eval_listen(c, sink);
  eval_project(c, sink);
  eval_engine(c, sink);
  eval_run(c, sink);
  eval_smartpanel(c, sink);
  eval_frames(c, sink);
  eval_address(c, sink);
  eval_ports(c, sink);
}

} // namespace faults
