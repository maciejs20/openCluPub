/* lua_lock/lua_unlock of the Lua build and the C declaration of the C-stack guard hook (Z-545).  Force-included into
 * every Lua source by lib/vendor/lua/library.json (-include), so the Lua sources stay unchanged (D-02): llimits.h keeps
 * these definitions (`#if !defined(lua_lock)`).  Every Lua API entry then checks the C stack; lua_unlock stays a no-op
 * (no real lock).  Any thread; implementation and rules in lua_stack_guard.h. */

#ifndef LUA_STACK_GUARD_C_H
#define LUA_STACK_GUARD_C_H

#ifdef __cplusplus
extern "C" {
#endif

struct lua_State;

/* Checks the stack pointer against the guarded stack; raises the Lua error "C stack overflow" below the reserve. */
void panel_lua_stack_check(struct lua_State *L);

#ifdef __cplusplus
}
#endif

#define lua_lock(L) panel_lua_stack_check(L)
#define lua_unlock(L) ((void)0)

#endif
