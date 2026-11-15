/* Text forms of the CLU Lua build (Z-589).  Force-included into every Lua source by lib/vendor/lua/library.json
 * (-include), so the Lua sources stay unchanged (D-02).  Lua writes a pointer (tostring, print, the "%p" of
 * lua_pushfstring) through lua_pointer2str = l_sprintf = snprintf(buff, sz, "%p", p) (luaconf.h); newlib prints
 * "0x3c553488", the CLU "701eb5f0" (bare lower-case hex, no leading zeros).  So snprintf in the Lua sources is
 * clu_lua_snprintf, which writes exactly that one format as "%lx" and passes every other one to vsnprintf.
 * <stdio.h> comes first, so its declaration of snprintf keeps its name.  Any thread (no state). */

#ifndef LUA_COMPAT_C_H
#define LUA_COMPAT_C_H

#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* snprintf of the Lua sources: the format exactly "%p" with one pointer argument -> the pointer as "%lx" of its
 * address; any other format -> vsnprintf.  Returns what snprintf returns. */
int clu_lua_snprintf(char *buf, size_t size, const char *format, ...);

#ifdef __cplusplus
}
#endif

#define snprintf clu_lua_snprintf

#endif
