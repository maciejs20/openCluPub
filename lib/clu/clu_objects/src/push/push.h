#pragma once

// Purpose: Push (class 31) plugin of CLU 5.15.24 (lPushClass_Create N:129933, construct N:129956, setters
// N:129980-130080, method_push N:130110, on_sent N:130245, timer img 0xb0688; Lua tables img 0x220d8 / 0x220f4):
// methods SetMessage, ClearMessage, SetTitle, ClearTitle, Send, SetInterval; features Message, Title, LastSendTime,
// Interval; events OnSend and OnOverflow; the queue of 10 notifications; the pool of 64 (the 65th OBJECT:new(31) is
// nil).  The panel is a CLU without a cloud connection (A-21, N-6 2026-10-14): the queue fills, every Send beyond 10
// raises OnOverflow, OnSend never fires and LastSendTime stays nil; the encrypted cloud payload and the send timer
// (which only waits for the connection) are not built.  No persistence.
// Grenton task only.  Invariants: memory per object at OBJECT:new, the texts while they are set; freed at reload.

#include <cstddef>

namespace clu_objects::push
{

// Push pool of the CLU (lPushClass_Create).
inline constexpr std::size_t kPoolSize = 64;

// Registers class 31 and its reset.
bool register_plugin();

} // namespace clu_objects::push
