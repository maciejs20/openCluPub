#pragma once

// RemoteClu class (class id 1): proxy of another CLU; execute(0, lua) sends a req: (F-33).  Besides, the list of QoS
// peers: like FUN_000c44f6 of CLU 5.15.24 every RemoteClu object created while the CLU QoS (feature 24) is 1 adds the
// address of its CLU to the list of outgoing TCP links (duplicates included, creation order); a script load empties
// it.  Firmware reads the list to keep the link (src/grenton/proto/tcp/).  Only from the grenton task, while Lua runs
// or between its passes.

#include <cstddef>
#include <cstdint>

namespace clu_objects::remote
{

// Registers the RemoteClu class (class id 1) and its reset hook with the runtime; true on success.
bool register_plugin();

// Number of QoS peers (RemoteClu objects created with QoS 1) since the last script load.
std::size_t qos_peer_count();
// Address (host order, first octet in the high byte) of QoS peer `index`; 0 past the end.
std::uint32_t qos_peer(std::size_t index);

} // namespace clu_objects::remote
