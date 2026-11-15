#pragma once

// Purpose: EventScheduler (class 43 = lAlarmClockClass) plugin of CLU 5.15.24 (wrappers N:138142-138400 + img
// 0xba5a0-0xbaaf8, Lua tables img 0x1f994 methods / 0x1f9c0 properties): methods Start, Stop, AddRule, DeleteRule,
// GetRule, EnableRule, DisableRule, GetRules, GetNextRule and 9 DeleteAllRules (not in the XML); features RuleList,
// CurrentRule, NextRule, RuleCount, RuleAvailableCount, State; events OnStart, OnStop, OnEvent, OnRuleAdd,
// OnRuleDelete; the 1000 ms object timer (OnEvent at most once per minute of the local CLU time); the pool of 64 (the
// 65th OBJECT:new(43) is nil); the rules kept in a:\SETTINGS.USR like the CLU (type EVENT_SCHEDULER 0x2b, key
// pool index << 16 | sub-record, l_module_store_or_restore_event_scheduler dump:367465; N-4, 2026-10-14): restored
// at OBJECT:new before om.lua sets anything, the state is not kept (starts STOPPED).
// Grenton task only.  Invariants: memory per object at OBJECT:new and per rule when it is added, freed at reload.

#include <cstddef>

namespace clu_objects::event_scheduler
{

// alarm_clocks pool of the CLU (lAlarmClockClass_Create, MAX_ALARM_CLOCKS 64).
inline constexpr std::size_t kPoolSize = 64;

// Registers class 43 with its tick and reset.
bool register_plugin();

} // namespace clu_objects::event_scheduler
