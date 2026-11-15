# Crash-loop audit (2026-10-15, base 0.3.7)

Goal (operator, 2026-10-15): the panel must never reset in a loop. This audit looks for every place that can crash
the firmware the way Z-540 did (a stack overflow in an always-on task) and for the other ways a crash repeats on every
boot. It changes no firmware code; the fixes below are proposals.

What was checked and how:

- **Measured (static, from the compiler):** worst stack path of every task on `waveshare-s3-lcd43-n16r8` and
  `kc868a8-n4`, base 0.3.7 (18ea897), with `scripts/build/stack_budget.py` (docs/architektura.md, "Stack budget").
  These are compile-time numbers, not board measurements. Nothing was flashed or run on a board.
- **Read:** supervisor start-up and safe mode, the Lua runtime around protected calls, allocation checks, recursion,
  watchdog guards, ISR code and buffer arithmetic of the HTTP and TFTP input paths (grep + reading, file:line below).

## 1. Stack budget per task

### 1.0 After the fixes (2026-10-15, 0.3.9: Z-541, Z-544, Z-546, Z-547)

Same method and envs; before = the 0.3.7 table below. The IDF log free-stack check of Z-546 is a run-time branch the
static analysis cannot see: paths that end in `idf_vprintf` still count the formatting branch (open in Z-548).

| Task | S3 stack | S3 worst | S3 margin (0.3.7) | KC868 stack | KC868 worst | KC868 margin (0.3.7) | Worst path (short) |
|---|---|---|---|---|---|---|---|
| ui | 9216 | 5984 | 3232 (3264) | – | – | – | unchanged |
| net | 6144 | 4224 | 1920 (−912) | 6144 | 4304 | 1840 (−1040) | AP start; largest `net::` frame 800 B |
| grenton | 24576 | 14912 | 9664 (9664) | 20480 | 14112 | 6368 (6368) | unchanged |
| logcon | 4096 | 3168 | 928 (1008) | 3072 | 3264 | **−192** (−112) | `begin_uart` → IDF error log → hook (Z-548) |
| cluplug | 6144 | 4528 | 1616 (1616) | 6144 | 4800 | 1344 (400) | KC868 stack 5 → 6 KB |
| cluio | 6144 | 3760 | 2384 (2464) | 6144 | 3808 | 2336 (2416) | unchanged |
| dinsamp | 3072 | 2592 | 480 (560) | 3072 | 2640 | 432 (512) | IDF log hook (Z-548) |
| loopTask | 8192 | 6144 | 2048 (1840) | 4096 | 4224 | **−128** (−2208) | KC868: first-boot LittleFS format → IDF log (Z-548); `config_store::` frames ≤ 144 B |
| httpd | 8192 | 5696 | 2496 (2544) | 8192 | 5840 | 2352 (2400) | `handle_backup` → `admit` |
| mqtt_task | 6144 | 1344 | 4800 (4800) | 6144 | 1376 | 4768 (4768) | unchanged |
| esp_timer | 8192 | 3280 | 4912 (4960) | 8192 | 3360 | 4832 (4880) | unchanged |
| tiT (SNTP callback) | 4096 | 384 | 3712 (3712) | 4096 | 400 | 3696 (3696) | unchanged |
| arduino_events | – | – | – | 4096 | 288 | 3808 (3808) | unchanged |
| sys_evt | 2048 | 2688 | **−640** (−560) | 2048 | 2752 | **−704** (−624) | static count of the formatting branch; raw path about 600 B (Z-546, Z-548) |
| ISR (task watchdog) | 2096 | 624 | 1472 (1472) | 2096 | 624 | 1472 (1472) | unchanged |

`stack` = configured stack [B]; `worst` = deepest call path found [B]; `margin` = stack − worst. Flags: `i` = the path
ends in an unresolved indirect call (assumed 512 B), `?` = in a callee without frame data (ROM, assumed 256 B).

| Task | S3 stack | S3 worst | S3 margin | KC868 stack | KC868 worst | KC868 margin | Worst path (short) |
|---|---|---|---|---|---|---|---|
| ui | 9216 | 5952 i | 3264 | – | – | – | `service_refresh` 2704 → LVGL label refresh → `lv_log_add` 896 |
| net | 6144 | 7056 ? | **−912** | 6144 | 7184 ? | **−1040** | task 976 → `step` 1088 → `apply_settings` 976 → softAP → `wifiLowLevelInit` 416 → IDF log via `idf_vprintf` → `_svfprintf_r` 800 |
| grenton | 24576 | 14912 ? | 9664 | 20480 | 14112 ? | 6368 | task 496 → `Vm::eval` 512 → parser → … `searchpath` 4160 → `luaL_gsub` 4176 (recursion counted once, see 1.2) |
| logcon | 4096 | 3088 ? | 1008 | 3072 | 3184 ? | **−112** | `begin_uart` → IDF error log → `idf_vprintf` → printf |
| cluplug | 6144 | 4528 ? | 1616 | 5120 | 4720 ? | 400 | task 768 → `buses_defaults` 1008 → `snprintf` → printf; KC868: I2C driver error log |
| cluio | 6144 | 3680 ? | 2464 | 6144 | 3728 ? | 2416 | `load_broker` 1056 → log → printf |
| dinsamp | 3072 | 2512 ? | 560 | 3072 | 2560 ? | 512 | `register_task` → `esp_task_wdt_add` error log → `idf_vprintf` → printf |
| loopTask | 8192 | 6352 ? | 1840 | 4096 | 6304 ? | **−2208** | `setup` → `config_store::init` 3936 (3920 on KC868) → log → printf |
| httpd | 8192 | 5648 ? | 2544 | 8192 | 5792 ? | 2400 | SDK dispatch 464 → `handle_backup` 1056 → `admit` 976 → log → printf |
| mqtt_task | 6144 | 1344 ? | 4800 | 6144 | 1376 ? | 4768 | `on_event` 400 |
| esp_timer | 8192 | 3232 ? | 4960 | 8192 | 3312 ? | 4880 | `cpu_load` `on_timer` 336 → log → printf |
| tiT (SNTP callback) | 4096 | 384 | 3712 | 4096 | 400 | 3696 | lwIP input → `sntp_recv` → `on_time_sync` 32 |
| arduino_events | – | – | – | 4096 | 288 | 3808 | `_checkForEvent` → `on_eth_event` |
| sys_evt (IDF event loop) | 2048 | 2608 ? | **−560** | 2048 | 2672 ? | **−624** | `esp_netif_action_connected` / `wifi_default_action_*` → IDF log → `idf_vprintf` 288 → `snprintf` 192 → `_svfprintf_r` 800 |
| ISR (task watchdog) | 2096 | 624 i | 1472 | 2096 | 624 i | 1472 | `task_wdt_isr` → `esp_task_wdt_isr_user_handler` |

httpd handlers, worst first (S3): `handle_backup` 5648, `handle_ota` 5536, `handle_reset` 5536, `handle_memory` 5376,
`handle_board_buses_put` 5136, `handle_board_pins_put` 5072, `handle_asset` 5056, `handle_devices_put` 4960.
`handle_status` (fixed in 0.3.7) is no longer in the top list.

### 1.1 How far to trust the numbers

- The analysis is conservative on error paths: a path counts even when its log line only fires on an invalid argument.
  Several worst paths end in "IDF logs an error → our `idf_vprintf` hook → `snprintf` → newlib `_svfprintf_r` (800 B)
  → lazy creation of the newlib lock". Where the log call is reachable only with a programming error, the margin is
  pessimistic; where it fires in normal operation (Wi-Fi start, IP events, I2C errors) it is real.
- It is optimistic where the code dispatches through function pointers that no rule resolves (LVGL draw and event
  callbacks, `std::function`, virtual methods): each such call is counted as 512 B. Calibration against the board
  (docs/zaleglosci.md Z-05/Z-06, 0.1.74 `stack_free`): `ui` used 6 400 B on the board, static 5 952 B; `grenton` used
  about 15 800 B, static 14 912 B (Lua recursion is counted once, see below); `httpd` used 5 096 B, static 5 648 B;
  `net` used 3 352 B (before the settings copies grew the net frames). So: `ui` and `grenton` need board measurements;
  for the others the static figure is an upper bound.
- Death paths (`abort`, `assert`, stack-check failure, C++ unwinding, the panic handler) are not counted: they reset
  anyway.

### 1.2 Lua recursion against the stack

The recursion bound of Lua 5.3 is `LUAI_MAXCCALLS` = 200 (llimits.h): nested C calls and parser nesting levels.
Measured cost of one level and the levels that fit into the grenton stack:

| Recursion | S3 B/level | S3 levels that fit | KC868 B/level | KC868 levels that fit | One level |
|---|---|---|---|---|---|
| Lua C calls (pcall, metamethods, gsub/sort callbacks, require) | 7120 | 2 | 10064 | 0–1 | `str_gsub` 4512 (S3); `searchpath` 4176 + `luaL_gsub` 4176 (KC868) – the 4 KB `luaL_Buffer` on the C stack |
| Parser, nested expressions | 416 | 52 | 416 | 44 | `subexpr` → `suffixedexp` → `funcargs` → `constructor` → `recfield` |
| Parser, nested statements/blocks | 240 | 92 | 256 | 74 | `statement` → `forbody` → `block` |

Every bound is far below 200: a script with deeply nested expressions or blocks, or a few nested `string.gsub`
callbacks, overflows the grenton stack instead of getting the Lua error "C stack overflow" / "too many C levels".

## 2. Findings ranked by crash-loop risk

Effort: S = under a day, M = a few days, L = more.

### R1 – KC868: `config_store::init` overflows the 4 KB loopTask at every boot (stack, high)

- Evidence: `kStacksNoPsram.loop_task` = 4096 (lib/core/board_spec/src/board_memory.h:37). `config_store::init` has a
  3920 B frame on KC868 (3936 B on S3): `load()` is inlined into `init()` (src/core/config_store.cpp:314-338) and
  holds three `settings::Settings` objects (`loaded` in init:320, `defaults` and `loaded` in load:155-156) plus the
  `make_defaults()` temporary. `loopTask` + `setup` + `app::setup` + this frame = 4032 B before any callee; the first
  `LOGI` adds `applog::write` 288 B and the printf chain. Static worst 6304 B, margin −2208 B.
- Crash loop: runs in `setup()` on every boot; safe mode cannot help (config_store runs before and independently of
  the safe-mode decision: src/app/app.cpp:227 runs it before the safe-mode branch at :233).
- Whether it already crashes on the KC868 is not known: no KC868 boot of 0.3.x is recorded (CHANGELOG, now `docs/archiwum/changelog-0.1-0.3.md`: "KC868 limits
  pending the operator's measurement"). Writes below the stack end corrupt the heap block below the stack; the
  watchpoint covers only the last 32 B, so the symptom may be a later, unrelated crash.
- Fix: `[[gnu::noinline]]` on `load()`, and the three `Settings` temporaries on the heap (`psram::make_unique` falls
  back to internal RAM on KC868) or one `Settings` written in place (`apply_stored_json` into the output, defaults
  built into it first). Target frame < 512 B. Add `config_store::` to the frame check of
  `platform/scripts/build/check_stack_frames.py`. Effort S.

### R2 – Safe mode does not stop a crash outside the screen (protection, high)

- Evidence: safe mode only skips the LCD/UI (src/app/app.cpp:233-246). Grenton, the plugins and MQTT start from
  `step_services_start()` (src/app/app.cpp:49-72) whatever the crash streak; network and web always start. So a crash in
  the grenton task (Lua script at boot, R3/R5), in the plugins, in `net` (R4) or in `httpd` (Z-540) repeats on every
  boot forever; the streak just counts up (to 1000, src/core/supervisor/boot.cpp:263).
- Also not counted: software restarts that repeat (`RestartReason::HeapLow` after 5 min of low internal memory,
  src/core/supervisor/heap.cpp:117; `LuaScript` is protected by the BAD_M.LUA rename, src/grenton/clu/emergency/
  bad_main.cpp:31). A heap leak in an always-on part gives a reset every few minutes with streak 0.
- Fix: the escalation in section 3. Effort M.

### R3 – Lua out of memory outside a protected call calls `abort()` (Lua, high)

- Evidence: the Lua state is created with `lua_newstate(alloc, ud)` (lib/clu/grenton_runtime/src/req_eval.cpp:95)
  and no `lua_atpanic`; the allocator refuses growth past the 2 MB budget (lib/clu/grenton_runtime/src/
  lua_budget.cpp:35-39). The job code calls allocating API functions outside any `lua_pcall`/`lua_resume`:
  `lua_newthread` + `luaL_ref` (lib/clu/grenton_runtime/src/script_jobs.cpp:186-193; the `co == nullptr` check never
  sees a failure, Lua throws instead), `lua_newtable` + `lua_rawseti` for the event arguments (script_jobs.cpp:357-364).
  With no error handler `luaD_throw` ends in `abort()` (lib/vendor/lua/src/ldo.c, `luaD_throw`).
- Crash loop: a script that holds memory (a growing table) fills the budget; the next event dispatched from C++
  aborts; after the reboot the same script fills the budget again. Not stopped by safe mode (R2).
- Fix: run the C-side preparation of a job inside a protected call (a static C function called with `lua_pcall`, the
  job data as light userdata), or check the budget headroom before spawning (`LuaBudget` free bytes < a reserve of a
  few KB → the event is refused and counted on the dashboard). Add `lua_atpanic` with a handler that logs the
  message and calls `supervisor::restart_now(RestartReason::LuaPanic)` (new reason, counted by the escalation, so a
  repeating panic disables Grenton – section 3). Effort M.

### R4 – `net` task over its 6 KB stack on the AP start path (stack, high)

- Evidence: static worst 7056 B (S3) / 7184 B (KC868) on `apply_settings()` → `ap_start()` → Arduino `softAP` →
  `wifiLowLevelInit` → IDF event registration log → `idf_vprintf` → printf. Our own frames are 3040 B before
  Arduino is entered: `net::internal::task` 976 B, `step` 1088 B (KC868 1136 B), `apply_settings` 976 B. Each holds a
  `settings::Settings` temporary from `s_ctx.cfg = config_store::get()` (src/net/link/wifi_sta.cpp:40,
  src/net/net.cpp:83/94/114/570; net.cpp:643 in start() too): `get()` returns by value
  (src/core/config_store.h:40), and assigning to an existing
  object cannot use copy elision.
- Crash loop: the AP starts on factory settings and as the fallback without network (0.3.6), i.e. at every boot of a
  panel without a working network. `net` is never disabled by safe mode (R2). The 0.1.74 board figure (3 352 B used)
  predates the larger frames and did not include the AP start.
- Fix: `config_store::get_into(settings::Settings &dst)` copying under the mutex straight into `s_ctx.cfg` (no stack
  temporary), use it in the five net call sites; `[[gnu::noinline]]` on `step_requests`, `step_link`, `step_uplink`,
  `step_retry` so their locals do not add up in `step`. Expected net worst about 4.3 KB. Board check: `/api/status`
  `tasks[].stack_free` of `net` after an AP start. Effort S.

### R5 – Lua recursion can overflow the grenton stack before Lua's own limit (Lua, medium-high)

- Evidence: section 1.2. Parser: 52 (S3) / 44 (KC868) levels of nested expressions fit, Lua allows 200. C calls:
  one level through `string.gsub`/`require`/`string.format`/`table.concat`/`string.rep` costs 7–10 KB because of the
  4 KB `luaL_Buffer` on the C stack (`LUAL_BUFFERSIZE` = 0x80 × sizeof(void*) × sizeof(lua_Integer) = 4096,
  lib/vendor/lua/src/luaconf.h:761).
- Crash loop: scripts are parsed and run at boot; a script (OM upload over TFTP, user code) that nests deeply crashes
  the grenton task at every boot (not stopped by safe mode, R2; BAD_M.LUA only handles a quick Lua error, not a
  panic).
- Fix, without changing the Lua sources (D-02):
  1. `-DLUAI_MAXCCALLS=40` in the build flags of `lib/vendor/lua/library.json` (llimits.h:152 has `#if !defined`):
     parser 40 × 416 B + 2.8 KB = 19.5 KB < 24 KB (KC868: 18.5 KB < 20 KB). Behaviour change against the original
     CLU (a script nested deeper than 40 levels, or a multiple assignment with more than about 40 targets –
     lparser.c:1157 – fails to load): needs the operator's decision and an entry in docs/odstepstwa.md.
  2. C-stack guard: `-Dlua_lock(L)=panel_lua_stack_check(L)` (llimits.h `#if !defined(lua_lock)`): every API entry
     (`lua_callk`, `lua_pcallk`, `lua_pushstring`…) compares the stack pointer with the task stack start and raises
     `luaL_error("C stack overflow")` below a reserve (8 KB: one gsub level plus the error path). Catches the C-call
     recursion of R5 that `LUAI_MAXCCALLS` cannot. The check function lives in `src/grenton` (task stack bounds),
     injected like `HostClock`. Effort M.
  3. Optional, deviation from D-02 (source change): `LUAL_BUFFERSIZE` 512 in luaconf.h cuts every buffer function
     frame by about 3.5 KB.

### R6 – IDF logs through `idf_vprintf` on small system stacks (stack, medium)

- Evidence: `esp_log_set_vprintf(idf_vprintf)` (src/core/log.cpp:311) makes every ESP-IDF log line format on the
  stack of the task that logs: `idf_vprintf` 288 B + `emit`/`write_uart` + `snprintf` 192 B + `_svfprintf_r` 800 B,
  about 1.4 KB. On `sys_evt` (2048 B, `CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE`, fixed by the precompiled SDK) the
  esp_netif/Wi-Fi default handlers log on connect, start and got-IP: static worst 2608 B (S3) / 2672 B (KC868), margin
  −560 / −624 B (about 400 B of that is the one-time lazy creation of a newlib lock, so the steady-state margin is
  close to zero). The same chain decides the worst path of `logcon`, `dinsamp`, `cluplug`, `cluio`, `esp_timer`.
- The panel runs, so the real depth fits today; the margin is the problem (one more argument, a longer line, a
  float in a format).
- Fix: in `idf_vprintf`, measure the free stack of the calling task (stack pointer against `pxTaskGetStackStart()`,
  O(1)) and below 1.5 KB store the raw format text without formatting (and count it); format in the log ring only for
  tasks with room. Alternatively raise the IDF level of the chatty tags that log from `sys_evt`
  (`esp_netif_handlers`, `wifi`) to WARN. Effort S.

### R7 – Margins under 600 B (stack, medium)

- `dinsamp` 560 B (S3) / 512 B (KC868), `cluplug` 400 B (KC868 5 KB), `logcon` −112 B (KC868 3 KB). All three paths
  run an IDF log through `idf_vprintf` (R6); `cluplug` on KC868 reaches it from an I2C driver error
  (`i2c_master_multi_buffer_transmit`, a NACK or a timeout on a missing expander – a normal fault).
- Fix: R6 first; then `cluplug` on KC868 to 6 KB (internal RAM, +1 KB) or its 768 B task frame split. Effort S.

### R8 – Large frames that are not a problem today (stack, low)

- `ui::service::service_refresh` 2704 B, `ui::smartpanel::smartpanel_screen_refresh` 1328 B: ui margin 3.2 KB static,
  but the static figure is below the board figure (1.1); measure after any ui change.
- `web::{anonymous}::handle_backup` 1056 B + `admit` 976 B (`admit` copies the settings for the auth check):
  httpd margin 2.5 KB. Same `get_into()` fix as R4 would give about 900 B back.
- `clu_objects::storage` `push_keys` 4208 B, `Vm::system_fetch_values` 4176 B, `clu_log_push_cb` 4160 B:
  `luaL_Buffer` users on the 24 KB grenton stack; covered by the C-stack guard of R5.

### Other crash sources checked (no defect found)

- Allocation results: every `malloc`/`heap_caps_*`/`new (std::nothrow)`/`psram::make_array` in `src/` and `lib/`
  (87 sites) is checked before use (spot list: src/web/ota.cpp:334, src/web/api_system.cpp:155,
  src/web/api_status.cpp:505, src/grenton/modules/catalog.cpp:300). No throwing `new`; standard containers are
  limited to `std::string_view`/`std::optional`.
- ArduinoJson: request bodies are bounded (`read_body`, src/web/http_util.cpp:276-305, `content_len >= max` → 413);
  parse nesting uses the ArduinoJson default limit (10); 0.3.7 refuses an overflowed response document.
- Recursion in project code (call-graph cycles inside `src/` and `lib/` without `lib/vendor`): only
  `grenton::proto::print_value` (bounded by `kCjsonMaxDepth`, lib/proto/grenton_proto/src/cjson_print.cpp:179),
  `settings::parse_ipv4` ↔ `ipv4_valid` and `fan_process_speed` (bounded, non-recursive in practice).
- `assert()` in project code (src/grenton/task.cpp:169, src/grenton/clu/files/settings_usr_file.cpp:68,
  src/grenton/modules/catalog.cpp:299) is compiled out (`-DNDEBUG` in the framework defines).
- Watchdog: long HTTP handlers use `WdtRequestGuard` (backup, OTA, coredump, plugins, memory, scans); a hang in a
  handler without a guard is not a crash (httpd is not subscribed).
- PSRAM stacks and flash writes: safe on S3 because of XIP from PSRAM (`CONFIG_SPIRAM_XIP_FROM_PSRAM`, the cache stays
  on); KC868 has no PSRAM stacks.
- ISR: `esp_task_wdt_isr_user_handler` and `catch_piece` are IRAM; `NameCatcher::piece` is in flash, which on KC868
  (no XIP) would fault if the watchdog fires during a flash write – the board is panicking at that moment anyway
  (task watchdog panic), so only the reset reason changes.
- Buffer arithmetic: HTTP body (above), TFTP append against `over_limit()` (lib/proto/tftp_server/src/
  tftp_server.cpp:417). Not checked exhaustively.

## 3. Crash-loop protection: escalation proposal

Today: crash streak (panic and watchdog resets) ≥ 4 → safe mode = no LCD/UI. Cleared by new firmware, the reset
button and 10 min of stable run (cfg::kCrashStreakResetAfterMs).

### 3.1 Which subsystem crashed

At boot, after a crash reset, the supervisor names the crashed task:

1. Task watchdog: the name the watchdog interrupt caught (`s_prev.wdt_name`, already stored,
   src/core/supervisor/boot.cpp:97).
2. Panic (stack overflow, exception, abort): the core dump in flash (`CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH`, ELF):
   `esp_core_dump_get_summary()` gives `exc_task` (the task name) and `exc_pc`. A stale dump (from an older crash
   not yet downloaded) is told apart by its checksum: the supervisor keeps the checksum of the last dump it read in
   the RTC header; the same checksum = no new dump = task unknown.
3. Map the task name to a subsystem:

| Task | Subsystem |
|---|---|
| `grenton` | Grenton |
| `cluplug`, `cluio`, `mqtt_task` (0.2.22–0.5.4 also `dinsamp`) | Plugins |
| `ui` | Ui |
| `httpd` | Web |
| `net`, `portal` (0.5.26, Z-853), `tiT`, `sys_evt`, `wifi`, `arduino_events` | Net |
| `loopTask` before `setup_done()` | Boot (stage of Task::App says where) |
| `loopTask` after, `esp_timer`, `IDLE*`, unknown | Unknown |

### 3.2 RTC state (header, CRC protected; `kVersion` 8)

`uint8_t crash_by[Subsystem::Count]` – crashes in a row attributed to each subsystem; `uint32_t last_dump_crc`;
`uint8_t level` – the escalation level of this boot; `uint8_t sw_restart_streak` – planned restarts in a row with a
fault reason (HeapLow, LuaPanic). All cleared like `crash_streak` (new firmware SHA, reset button, power on, and
10 min of stable run since `setup_done()`).

### 3.3 Boot logic (in `supervisor::early_init()`, before anything that can crash)

```
if crash reset:
    crash_streak += 1
    s = subsystem_of(culprit())            # 3.1
    crash_by[s] += 1
elif planned restart with reason HeapLow or LuaPanic:
    sw_restart_streak += 1
    crash_by[subsystem_of_reason] += 1     # HeapLow -> Unknown, LuaPanic -> Grenton
disabled = {}
for s in (Grenton, Plugins, Ui):
    if crash_by[s] >= 2: disabled += s     # the same part twice in a row: switch it off
if crash_streak >= 4:      disabled += Ui                      # today's safe mode, unchanged
if crash_by[Web] >= 2:     web_mode = Minimal                  # status, logs, coredump, OTA, reboot, assets only
if crash_by[Web] >= 4:     web_mode = Off;   net_mode = ApOnly
if crash_by[Net] >= 2:     net_mode = FactoryAp                # stored network settings ignored, AP with factory data
if crash_by[Boot] >= 2:    settings = Defaults                 # config_store::init skips NVS (corrupt blob, R1)
if crash_streak >= 8 or sw_restart_streak >= 6:
    level = Rescue: disabled = all of Grenton, Plugins, Ui; web_mode = Minimal; net_mode = FactoryAp;
    restarts by the firmware itself are refused (restart_later/restart_now log and do nothing, except OTA and the
    user's reboot request); the panel stays up until power off, reset button or new firmware.
```

- `app::setup()` and `step_services_start()` read `supervisor::disabled(Subsystem)`, `web_mode()`, `net_mode()`
  instead of `safe_mode()` alone; each skipped part is shown on the dashboard (`/api/status` `safe_mode` becomes an
  object: level, disabled list, culprit task, crash counts) and on the service screen.
- The decision is a pure function of (reset reason, culprit task, RTC counters) → `lib/core/` with native tests
  (each threshold below, at and above; stale dump; cleared counters).
- Every number above is a proposal for the operator (thresholds 2/4/8/6).
- What it does not cover: a crash before `supervisor::early_init()` (mem_registry, applog, board_status init in
  `setup()`, static constructors). Those parts must stay trivial; `early_init()` could move first because it only
  needs RTC memory and the reset reason.

## 4. Proposed order

1. R1 and R4 (S, the same `config_store` change: no `Settings` temporaries on stacks), board check of `loopTask` on
   KC868 and `net` after an AP start.
2. R2/section 3 escalation (M), with R3's `LuaPanic` reason.
3. R3 protected job preparation (M).
4. R5 C-stack guard (M) and the `LUAI_MAXCCALLS` decision (operator).
5. R6 log path on small stacks (S), then R7.

Run `scripts/build/stack_budget.py` for both targets after each step; the margins in section 1 are the baseline.
