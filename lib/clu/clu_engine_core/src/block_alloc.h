#pragma once

// Purpose: the block allocator type of clu_engine_core.  Every growing block of the core (event ring, text builder,
// client table and report copies) comes from one function of this type with its user pointer, set by the engine
// that owns the blocks: the Lua engine passes the allocator of its Lua state (lua_getallocf, the same signature and
// contract as lua_Alloc, so the blocks count in the Lua heap budget); the static engine passes its own.
//
// Contract (that of lua_Alloc): alloc(ud, nullptr, 0, n) allocates n bytes; alloc(ud, p, old, n) with n > 0 resizes
// p (old = its size) keeping the contents; alloc(ud, p, old, 0) frees p and returns nullptr; nullptr = no memory
// (the old block stays).  Threads: the owner engine's task only.

#include <cstddef>

namespace grenton::runtime
{

// Allocator of the core blocks (lua_Alloc signature).
using BlockAlloc = void *(*)(void *ud, void *ptr, std::size_t old_size, std::size_t new_size);

} // namespace grenton::runtime
