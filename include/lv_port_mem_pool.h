/* Initial LVGL pool allocation (LV_MEM_POOL_INCLUDE of include/lv_conf.h), included by LVGL's C sources.
 * Implemented in src/ui/lv_port_mem.cpp; called once by lv_mem_init() inside lv_init(), ui start only. */
#ifndef LV_PORT_MEM_POOL_H
#define LV_PORT_MEM_POOL_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Returns the block reserved by ui::lv_port_mem::reserve() for `bytes` (must be LV_MEM_SIZE). */
void *lv_port_mem_pool_alloc(size_t bytes);

#ifdef __cplusplus
}
#endif

#endif /* LV_PORT_MEM_POOL_H */
