#pragma once

// Grenton volumes a: and m: kept per Object Manager identity (lib/clu/clu_volume_owner): at boot the live volumes
// are swapped with the stash of the identity this boot runs, so a CLU project is never run by the GATE MODBUS
// identity (and the other way round) and comes back unchanged after a switch back.
// Grenton task only (Grenton files belong to that task), before the file store counts or serves anything.

namespace grenton
{

// Makes the live volumes those of `identity` (settings::kIdentityClu or kIdentityGateModbus): keeps them, claims
// them on the first boot with this version, or swaps them with the stash and rewrites the marker.  False (logged)
// when a rename or the marker write failed; the next boot finishes the swap.
bool apply_volume_owner(const char *identity);

} // namespace grenton
