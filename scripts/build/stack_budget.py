# Worst-case stack budget of every firmware task from the compiler's own stack data (Python stdlib + the Xtensa
# toolchain of PlatformIO; run from the project root after a build with stack data, docs/architektura.md
# "Stack budget").
#
#   PLATFORMIO_BUILD_FLAGS="-fstack-usage -fcallgraph-info=su" pio run -e waveshare-s3-lcd43-n16r8
#   python3 scripts/build/stack_budget.py --env waveshare-s3-lcd43-n16r8 [--build-dir DIR] [--path-len N]
#                                         [--top-roots N] [--exclude-root REGEX] [--min-margin B]
#
# Inputs:
#   * <build-dir>/**/*.ci – GCC call graph per translation unit with the frame of every function (-fcallgraph-info=su):
#     every project, library and Arduino framework source compiled by PlatformIO;
#   * the precompiled ESP-IDF archives of the framework (flags/ld_libs) and the toolchain C/C++ runtime (libc, libm,
#     libgcc, libstdc++): no .su exists for them, so their frames ("entry a1, N") and direct calls (call8 and the
#     longcall pairs marked by R_XTENSA_ASM_EXPAND) come from `objdump -dr` of the archives – a measured allowance
#     for lwIP, the HTTP server, esp_timer, newlib printf and the rest of the SDK, not a guess;
#   * firmware.elf (nm) – which unresolved names are ROM functions;
#   * the stack sizes from the sources: cfg::kTask* (src/app/app_config.h), the board's stack table (`kStacks` of
#     src/bsp/boards/<board>/board_spec.h), the PSRAM type of the env's variant (board.ini -> board_spec.h), CONFIG_*
#     of the SDK sdkconfig.h.
#
# Per task it prints the stack size, the worst path in bytes, the margin and the worst path itself.  Explicit
# assumptions (each marked on the path):
#   * recursion: a call back into a function already on the path is cut (counted 0); every cut recursion is listed.
#     The known bounded recursions (Lua C calls and the Lua parser, bound LUAI_MAXCCALLS) are evaluated separately:
#     bytes per level and how many levels fit into the task stack;
#   * indirect calls: the dispatch points of Lua, the HTTP server, esp_timer, the MQTT event loop and the SNTP callback
#     are resolved by rules (kIndirectRules, kTasks "via"); any other indirect call is assumed to cost
#     kIndirectAllowance bytes (flag "i");
#   * a callee found nowhere (ROM function, assembly) is assumed to cost kUnknownAllowance bytes (flag "?");
#   * the interrupt stack is separate (CONFIG_FREERTOS_ISR_STACKSIZE): interrupts do not add to task stacks.
# Exit code 1 when a task margin is below --min-margin (default 0) or a required root function is missing.

import argparse
import concurrent.futures
import configparser
import glob
import os
import re
import subprocess
import sys
import threading

# Bytes assumed for an indirect call that no rule resolves (a small callback: std::function, a virtual method).
kIndirectAllowance = 512
# Bytes assumed for a callee with no frame data: a ROM function or hand-written assembly (leaf code).
kUnknownAllowance = 256
# Lowest address and end of the mask ROM of the ESP32 and ESP32-S3 (a symbol here is a ROM function).
kRomStart = 0x40000000
kRomEnd = 0x40070000
# Stack of the Arduino network event task when the build does not set ARDUINO_NETWORK_EVENT_TASK_STACK_SIZE
# (default of libraries/Network/src/NetworkEvents.cpp, read from the framework when found there).
kArduinoEventStackDefault = 4096
# Calls that end the run (assert, abort, stack-check failure, C++ throw/terminate) lead to the panic handler and a reset
# anyway, and the C++ unwinder runs only after a throw (the firmware throws no exceptions, CLAUDE.md §4): they are not
# counted as stack use of the task.
kDeathPath = re.compile(r"^(abort|__assert_func|__assert|__stack_chk_fail|esp_system_abort|_esp_error_check_failed\w*|"
                        r"panic_abort|__cxa_(throw|rethrow|pure_virtual|bad_cast|bad_typeid|allocate_exception)|"
                        r"_ZSt9terminatev|_ZSt\d+__throw_\w+|_ZN10__cxxabiv111__terminate\w*|_Unwind_\w+|"
                        r"__cxa_end_cleanup|__cxa_begin_catch|__cxa_call_unexpected|task_wdt_timeout_abort|"
                        r"xt_unhandled_exception|panic_handler|"
                        r"esp_panic_handler)$")
# Calls that exist in the code but run only on an invalid argument, never on the paths of the firmware (caller, callee):
# esp_cache_get_alignment() logs only for a null output pointer (ESP_RETURN_ON_FALSE), and heap_caps_malloc passes one.
kInfeasible = {("esp_cache_get_alignment", "esp_log_write"), ("esp_cache_get_alignment", "esp_log_timestamp"),
               ("esp_cache_get_alignment", "esp_log_writev")}

# Lua C functions: every C++ function `int f(lua_State*)` and every function of the Lua standard libraries.
kLuaCFunction = {
    "labels": [r"^(static )?int [^(]+\(lua_State\*\)$"],
    "files": [r"lib/vendor/lua/src/(l(base|str|tab|math|utf8|co|os|io|db|aux)lib|loadlib)\.c$"],
}
# Indirect call rules: functions whose name matches `callers` call (indirectly) any function selected by `labels`
# (regex on the demangled label), `names` (exact bare names) or `files` (regex on the source file).
kIndirectRules = [
    {"callers": r"^luaD_precall$", **kLuaCFunction, "why": "Lua calls a C function"},
    {"callers": r"^luaD_throw$", "names": ["panic"], "why": "Lua panic function (lauxlib, set by luaL_newstate)"},
    {"callers": r"^(resume|finishCcall)$", "labels": [r"\(lua_State\*, int, lua_KContext\)$"],
     "why": "Lua continuation function"},
    {"callers": r"^luaD_rawrunprotected$",
     "names": ["growstack", "resume", "unroll", "f_call", "f_parser", "auxsetnode", "f_luaopen", "dothecall"],
     "why": "Lua protected call body (Pfunc)"},
    {"callers": r"^luaD_hook$", "labels": [r"\(lua_State\*, lua_Debug\*\)$"], "why": "Lua debug hook"},
    {"callers": r"^(luaM_realloc_|lua_newstate|close_state|luaH_newkey|resizebox)$",
     "labels": [r"\(void\*, void\*, (std::)?size_t, (std::)?size_t\)$"], "names": ["l_alloc"],
     "why": "Lua allocator"},
    {"callers": r"^luaZ_fill$", "labels": [r"^(static )?const char\* [^(]+\(lua_State\*, void\*, (std::)?size_t\*\)$"],
     "names": ["getF", "getS", "generic_reader"], "why": "Lua chunk reader"},
    {"callers": r"^heap_caps_alloc_failed$",
     "why": "failed-allocation callback: none is registered (no heap_caps_register_failed_alloc_callback)"},
    {"callers": r"^esp_log_(write|writev|va)$", "labels": [r"^int applog::\{anonymous\}::idf_vprintf\("],
     "why": "ESP-IDF log output (esp_log_set_vprintf in src/core/log.cpp)"},
    {"callers": r"^_ZN11json_stream11ChunkWriter5flushEv$", "labels": [r"^static bool web::JsonReply::sink\("],
     "why": "chunk sink of a streamed web reply (web/json_reply.cpp, Z-743)"},
    {"callers": r"^(luaU_dump|DumpFunction|DumpString|DumpBlock)$",
     "labels": [r"\(lua_State\*, const void\*, (std::)?size_t, void\*\)$"], "names": ["writer"],
     "why": "Lua chunk writer"},
]

# Known bounded recursions: anchor function (bare name, source file regex), the bound as a C macro of the Lua sources,
# and optionally the source files one level stays in (the parser levels do not leave the parser; without the limit a
# path through an out-of-memory error, the garbage collector and a __gc metamethod would count as a parser level) and
# the functions it does not pass (both subexpr() and statement() raise the level counter, so each pure nesting is
# measured without the other; a mixed level costs at most the sum and counts twice).
kRecursions = [
    {"name": "Lua C calls (pcall, metamethods, gsub/sort callbacks, require)", "anchor": "luaD_call",
     "file": r"lib/vendor/lua/src/ldo\.c$", "bound": "LUAI_MAXCCALLS"},
    {"name": "Lua parser, nested expressions", "anchor": "subexpr", "file": r"lib/vendor/lua/src/lparser\.c$",
     "bound": "LUAI_MAXCCALLS", "within": r"lib/vendor/lua/src/l(parser|code|lex)\.c$", "exclude": ["statement"]},
    {"name": "Lua parser, nested statements/blocks", "anchor": "statement", "file": r"lib/vendor/lua/src/lparser\.c$",
     "bound": "LUAI_MAXCCALLS", "within": r"lib/vendor/lua/src/l(parser|code|lex)\.c$", "exclude": ["subexpr"]},
]

# Tasks.  stack: ("cfg", kTaskX) = TaskSpec of app_config.h, ("plan", field) = field of the board's kStacks,
# ("sdk", CONFIG_X) = sdkconfig.h, ("arduino_events", None) = Arduino network event task.  roots: regexes on the
# demangled label of the entry functions (or bare SDK names prefixed "sdk:"); via: segments (from, to) of the dispatch
# path in front of the roots, where `to` of one segment calls `from` of the next indirectly and the last `to` calls
# the roots indirectly; a point is a bare SDK name or "ci:<label regex>"; the longest path of every segment is added.
# optional: absent on some boards.
kTasks = [
    {"task": "ui", "stack": ("cfg", "kTaskUi"), "roots": [r"^void ui::\{anonymous\}::task\(void\*\)$"],
     "optional": True},
    {"task": "net", "stack": ("cfg", "kTaskNet"), "roots": [r"^void net::internal::task\(void\*\)$"]},
    {"task": "grenton", "stack": ("cfg", "kTaskGrenton"), "roots": [r"^void grenton::internal::task\(void\*\)$"]},
    {"task": "logcon", "stack": ("cfg", "kTaskLog"),
     "roots": [r"^void applog::\{anonymous\}::console_task\(void\*\)$"]},
    {"task": "cluplug", "stack": ("cfg", "kTaskCluPlug"),
     "roots": [r"^void plugins::\{anonymous\}::task_cluplug\(void\*\)$"]},
    {"task": "cluio", "stack": ("cfg", "kTaskCluIo"),
     "roots": [r"^void plugins::\{anonymous\}::task_cluio\(void\*\)$"]},
    {"task": "tfbus", "stack": ("cfg", "kTaskTfbus"),
     "roots": [r"^void tfbus::internal::\{anonymous\}::task\(void\*\)$"], "optional": True},
    {"task": "portal", "stack": ("cfg", "kTaskPortal"),
     "roots": [r"^void net::startup_portal::\{anonymous\}::task\(void\*\)$"]},
    {"task": "loopTask", "stack": ("plan", "loop_task"), "roots": [r"^void loopTask\(void\*\)$"]},
    {"task": "httpd", "stack": ("plan", "httpd"),
     "roots": [r"^esp_err_t web::.*\(httpd_req_t\*\)$",
               r"^esp_err_t web::\{anonymous\}::on_open\(httpd_handle_t, int\)$",
               r"^void web::\{anonymous\}::on_close\(httpd_handle_t, int\)$"],
     "via": [("httpd_thread", "httpd_sess_enum"), ("httpd_process_session", "httpd_uri")], "per_root": True},
    {"task": "mqtt_task", "stack": ("cfg", "kTaskMqttClient"),
     "roots": [r"^void plugins::mqtt::\{anonymous\}::on_event\(void\*, esp_event_base_t, int32_t, void\*\)$"],
     "via": [("esp_mqtt_task", "esp_event_loop_run")], "optional": True},
    {"task": "esp_timer", "stack": ("sdk", "CONFIG_ESP_TIMER_TASK_STACK_SIZE"),
     "roots": [r"^void supervisor::\{anonymous\}::on_block_timer\(void\*\)$",
               r"^void cpu_load::\{anonymous\}::on_timer\(void\*\)$"],
     "via": [("timer_task", "timer_task")]},
    {"task": "tiT (SNTP callback)", "stack": ("sdk", "CONFIG_LWIP_TCPIP_TASK_STACK_SIZE"),
     "roots": [r"^void net::internal::on_time_sync\(timeval\*\)$"],
     "via": [("tcpip_thread", "tcpip_thread"), ("ethernet_input", "udp_input"), ("sntp_recv", "sntp_sync_time")]},
    {"task": "arduino_events", "stack": ("arduino_events", None),
     "roots": [r"^void net::.*on_eth_event\(.*\)$"],
     "via": [("ci:^void NetworkEvents::_checkForEvent\\(\\)$", "ci:^void NetworkEvents::_checkForEvent\\(\\)$")],
     "optional": True},
    {"task": "sys_evt (IDF handlers)", "stack": ("sdk", "CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE"),
     "roots": ["sdk:" + n for n in ("esp_netif_action_start", "esp_netif_action_stop", "esp_netif_action_connected",
                                    "esp_netif_action_disconnected", "esp_netif_action_got_ip",
                                    "wifi_default_action_sta_start", "wifi_default_action_sta_stop",
                                    "wifi_default_action_sta_connected", "wifi_default_action_sta_disconnected",
                                    "wifi_default_action_sta_got_ip", "wifi_default_action_ap_start",
                                    "wifi_default_action_ap_stop")],
     "via": [("esp_event_loop_run_task", "esp_event_loop_run")], "per_root": True},
    {"task": "ISR (task watchdog)", "stack": ("sdk", "CONFIG_FREERTOS_ISR_STACKSIZE"), "roots": ["sdk:task_wdt_isr"]},
]

_NODE_RE = re.compile(r'^node: \{ title: "([^"]*)" label: "([^"]*)"( shape : ellipse)? \}')
_EDGE_RE = re.compile(r'^edge: \{ sourcename: "([^"]*)" targetname: "([^"]*)"')
_GRAPH_RE = re.compile(r'^graph: \{ title: "([^"]*)"')
_FRAME_RE = re.compile(r"(\d+) bytes \(([a-z,]+)\)")


class Node:
    """One function: demangled label, source file, frame [B], frame qualifier, raw callees, indirect call count."""

    __slots__ = ("id", "name", "label", "file", "frame", "qual", "raw", "edges", "indirect", "ctx", "origin")

    def __init__(self, node_id, label, file, frame, qual, origin, ctx):
        """Node from one .ci node or one disassembled SDK function."""
        self.id = node_id
        self.label = label
        self.name = bare_name(node_id)
        self.file = file
        self.frame = frame
        self.qual = qual
        self.raw = []
        self.edges = []
        self.indirect = 0
        self.ctx = ctx
        self.origin = origin


def platformio_core_dir():
    """PlatformIO core directory: PLATFORMIO_CORE_DIR as PlatformIO reads it, else the default."""
    return os.environ.get("PLATFORMIO_CORE_DIR", os.path.expanduser("~/.platformio"))


def bare_name(node_id):
    """Function name without the "file:" prefix of a local .ci title or the "sdk:archive:object:" prefix."""
    return node_id.rsplit(":", 1)[-1]


def short_label(node):
    """Readable name for the report: the demangled name without return type and parameters."""
    text = node.label
    if text.endswith(")"):
        depth = 0
        for i in range(len(text) - 1, -1, -1):
            depth += {")": 1, "(": -1}.get(text[i], 0)
            if depth == 0:
                text = text[:i]
                break
    depth = 0
    for i in range(len(text) - 1, -1, -1):
        depth += {">": 1, "<": -1}.get(text[i], 0)
        if depth == 0 and text[i] == " ":
            return text[i + 1:]
    return text or node.name


def load_ci(build_dir):
    """Reads every .ci file of the build: returns (nodes by title, global titles, local titles by bare name, chip)."""
    nodes = {}
    chip = None
    memtype = None
    for path in glob.glob(os.path.join(build_dir, "**", "*.ci"), recursive=True):
        graph = ""
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                m = _GRAPH_RE.match(line)
                if m:
                    graph = m.group(1)
                    continue
                m = _NODE_RE.match(line)
                if m:
                    title, label, external = m.group(1), m.group(2), m.group(3)
                    parts = label.split("\\n")
                    if external:
                        if memtype is None:
                            c = re.search(r"framework-arduinoespressif32-libs/(esp32\w*)/(?:(\w+_\w+)/)?", label)
                            if c:
                                chip = c.group(1)
                                memtype = c.group(2)
                        continue
                    fm = _FRAME_RE.search(label)
                    frame = int(fm.group(1)) if fm else 0
                    qual = fm.group(2) if fm else "unknown"
                    file = parts[1].rsplit(":", 2)[0] if len(parts) > 1 else ""
                    old = nodes.get(title)
                    if old is None or frame > old.frame:
                        nodes[title] = Node(title, parts[0], file, frame, qual, "ci", graph)
                    continue
                m = _EDGE_RE.match(line)
                if m:
                    src, dst = m.group(1), m.group(2)
                    node = nodes.get(src)
                    if node is None:
                        continue
                    if dst == "__indirect_call":
                        node.indirect += 1
                    else:
                        node.raw.append(dst)
    globals_ = {}
    locals_ = {}
    for title, node in nodes.items():
        if ":" in title:
            locals_.setdefault(bare_name(title), []).append(title)
        else:
            globals_[title] = title
    return nodes, globals_, locals_, chip, memtype


def fix_labels(chip, nodes):
    """GCC writes ")" as the label of some variadic C++ functions: such labels are replaced by the demangled title."""
    broken = [n for n in nodes.values() if not re.match(r"[A-Za-z_]", n.label) and n.name.startswith("_Z")]
    if not broken:
        return
    filt = os.path.join(os.path.dirname(toolchain(chip)[0]), "xtensa-esp-elf-c++filt")
    out = subprocess.run([filt], input="\n".join(n.name for n in broken), capture_output=True, text=True).stdout
    for node, text in zip(broken, out.splitlines()):
        node.label = text


def toolchain(chip):
    """Paths of objdump, nm and gcc of the Xtensa toolchain for `chip`."""
    base = os.path.join(platformio_core_dir(), "packages/toolchain-xtensa-esp-elf/bin")
    return (os.path.join(base, "xtensa-%s-elf-objdump" % chip), os.path.join(base, "xtensa-esp-elf-nm"),
            os.path.join(base, "xtensa-%s-elf-gcc" % chip))


def sdk_archives(chip, memtype, gcc):
    """The precompiled archives linked into the firmware: flags/ld_libs of the framework (the memory-type directory
    first, it holds its own esp_system, freertos and spi_flash) plus the toolchain runtime."""
    fw = os.path.join(platformio_core_dir(), "packages/framework-arduinoespressif32-libs", chip)
    with open(os.path.join(fw, "flags", "ld_libs"), encoding="utf-8") as f:
        names = re.findall(r"-l(\S+)", f.read())
    with open(os.path.join(fw, "flags", "ld_flags"), encoding="utf-8") as f:
        multilib = ["-fno-rtti"] if "-fno-rtti" in f.read() else []
    out = []
    for name in dict.fromkeys(names + ["c", "m", "gcc", "stdc++"]):
        cand = os.path.join(fw, memtype or "lib", "lib%s.a" % name)
        if not os.path.exists(cand):
            cand = os.path.join(fw, "lib", "lib%s.a" % name)
        if not os.path.exists(cand):
            res = subprocess.run([gcc] + multilib + ["-print-file-name=lib%s.a" % name], capture_output=True, text=True)
            cand = res.stdout.strip()
        if os.path.isabs(cand) and os.path.exists(cand):
            out.append(cand)
    return out


def parse_archive(args):
    """Disassembles one archive (objdump -dr): returns [(object, section, offset, name, frame, calls, indirect)]."""
    objdump, archive = args
    proc = subprocess.run([objdump, "-dr", "--no-show-raw-insn", archive], capture_output=True, text=True,
                          errors="replace")
    funcs = []
    obj = section = None
    cur = None
    pending_call = None
    pending_expand = None
    for line in proc.stdout.splitlines():
        if line.endswith("file format elf32-xtensa-le"):
            obj = line.split(":")[0]
            continue
        if line.startswith("Disassembly of section "):
            section = line[len("Disassembly of section "):].rstrip(":")
            continue
        m = re.match(r"^([0-9a-f]+) <([^>]+)>:$", line)
        if m:
            name = m.group(2)
            cur = None if name.startswith(".") else [obj, section, int(m.group(1), 16), name, 0, [], 0]
            if cur is not None:
                funcs.append(cur)
            pending_call = pending_expand = None
            continue
        if cur is None:
            continue
        m = re.match(r"^\s+([0-9a-f]+):\t(\S+)\s*(.*)$", line)
        if m:
            mnem, ops = m.group(2), m.group(3)
            if mnem == "entry" and cur[4] == 0:
                fm = re.search(r"a1,\s*(0x[0-9a-f]+|\d+)", ops)
                cur[4] = int(fm.group(1), 0) if fm else 0
            elif mnem in ("call0", "call4", "call8", "call12"):
                pending_call = m.group(1)
            elif mnem.startswith("callx"):
                if pending_expand is not None:
                    cur[5].append(pending_expand)
                    pending_expand = None
                else:
                    cur[6] += 1
            continue
        m = re.match(r"^\s+([0-9a-f]+): (R_XTENSA_\w+)\s+(\S+)$", line)
        if m:
            kind, sym = m.group(2), m.group(3)
            if kind == "R_XTENSA_ASM_EXPAND":
                pending_expand = sym
            elif kind == "R_XTENSA_SLOT0_OP" and pending_call == m.group(1):
                cur[5].append(sym)
                pending_call = None
    return archive, funcs


def load_sdk(chip, memtype, nodes):
    """Adds the functions of the precompiled archives to `nodes` (ids "sdk:archive:object:name"); returns the global
    names of the archives (name -> ids) and the per-object section maps used to resolve local calls."""
    objdump, _, gcc = toolchain(chip)
    archives = sdk_archives(chip, memtype, gcc)
    sdk_globals = {}
    with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as pool:
        results = list(pool.map(parse_archive, [(objdump, a) for a in archives]))
    for archive, funcs in results:
        arch = os.path.basename(archive)
        by_obj = {}
        for obj, section, off, name, frame, calls, indirect in funcs:
            by_obj.setdefault(obj, []).append((section, off, name, frame, calls, indirect))
        for obj, items in by_obj.items():
            sections = {}
            names = {}
            for section, off, name, frame, calls, indirect in items:
                nid = "sdk:%s:%s:%s" % (arch, obj, name)
                node = Node(nid, name, arch, frame, "static", "sdk", (arch, obj))
                node.raw = calls
                node.indirect = indirect
                nodes[nid] = node
                sections.setdefault(section, []).append((off, nid))
                names[name] = nid
                sdk_globals.setdefault(name, []).append(nid)
            for section in sections.values():
                section.sort()
            for section, off, name, frame, calls, indirect in items:
                node = nodes["sdk:%s:%s:%s" % (arch, obj, name)]
                node.ctx = (sections, names)
    return sdk_globals


def elf_rom_symbols(chip, elf):
    """Names of ROM functions linked by address (symbols in the mask ROM range)."""
    _, nm, _ = toolchain(chip)
    rom = set()
    if not os.path.exists(elf):
        return rom
    out = subprocess.run([nm, elf], capture_output=True, text=True).stdout
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3:
            try:
                addr = int(parts[0], 16)
            except ValueError:
                continue
            if kRomStart <= addr < kRomEnd:
                rom.add(parts[2])
    return rom


def resolve_edges(nodes, ci_globals, ci_locals, sdk_globals, rom):
    """Turns raw callee names into node ids (same file first, then project globals, inline copies, SDK) or markers
    ("?rom:name", "?unknown:name") for callees without frame data."""
    def pick(ids):
        """The candidate with the largest frame (conservative choice among same-named copies)."""
        return max(ids, key=lambda i: nodes[i].frame)

    def by_name(name):
        """Node id of a callee named `name` outside the calling file, or a "?rom:"/"?unknown:" marker."""
        if name in ci_globals:
            return ci_globals[name]
        if name in ci_locals:
            return pick(ci_locals[name])
        if name in sdk_globals:
            return pick(sdk_globals[name])
        return ("?rom:" if name in rom else "?unknown:") + name

    for node in nodes.values():
        out = []
        for raw in node.raw:
            if node.origin == "ci":
                # A local callee is named "file:name" in the edge already; a global one by its bare name.
                local = node.ctx + ":" + raw
                out.append(raw if raw in nodes else local if local in nodes else by_name(raw))
                continue
            sections, names = node.ctx
            sym, _, off = raw.partition("+")
            if sym.startswith("."):
                funcs = sections.get(sym, [])
                offset = int(off, 16) if off else 0
                target = None
                for start, nid in funcs:
                    if start <= offset:
                        target = nid
                out.append(target if target else "?unknown:" + sym)
            elif sym in names:
                out.append(names[sym])
            else:
                out.append(by_name(sym))
        node.edges = list(dict.fromkeys(out))
        node.raw = []


def rule_targets(nodes):
    """Pre-computes the target ids of every indirect rule; returns [(caller regex, ids, why)]."""
    out = []
    for rule in kIndirectRules:
        labels = [re.compile(r) for r in rule.get("labels", [])]
        files = [re.compile(r) for r in rule.get("files", [])]
        names = set(rule.get("names", []))
        ids = [n.id for n in nodes.values() if n.origin == "ci" and (
            n.name in names or any(r.search(n.label) for r in labels) or any(r.search(n.file) for r in files))]
        out.append((re.compile(rule["callers"]), ids, rule["why"]))
    return out


class Graph:
    """The resolved call graph with the indirect rules applied: children and callers of every node (built once)."""

    def __init__(self, nodes, rules):
        """Resolves the indirect rule of every node with indirect calls (first matching rule wins)."""
        self.nodes = nodes
        self.rule_of = {}
        for nid, node in nodes.items():
            if node.indirect:
                for caller, ids, why in rules:
                    if caller.match(node.name):
                        self.rule_of[nid] = (ids, why)
                        break
        self.adj = {}
        self.rev = None
        self.reach = {}

    def children(self, nid):
        """(kind, target) pairs of a node: ("n", id), ("rom"|"unknown", name), ("indirect", None); calls on a death
        path (kDeathPath) are left out."""
        out = self.adj.get(nid)
        if out is not None:
            return out
        node = self.nodes[nid]
        out = []
        for e in node.edges:
            callee = e.rsplit(":", 1)[-1]
            if kDeathPath.match(callee) or (node.name, callee) in kInfeasible:
                continue
            if e.startswith("?rom:"):
                out.append(("rom", e[5:]))
            elif e.startswith("?unknown:"):
                out.append(("unknown", e[9:]))
            else:
                out.append(("n", e))
        if node.indirect:
            rule = self.rule_of.get(nid)
            if rule:
                out.extend(("n", t) for t in rule[0])
            else:
                out.append(("indirect", None))
        self.adj[nid] = out
        return out

    def reaching(self, dst):
        """Set of nodes from which `dst` can be reached (reverse search over the call edges)."""
        if dst in self.reach:
            return self.reach[dst]
        if self.rev is None:
            self.rev = {}
            for nid in self.nodes:
                for kind, target in self.children(nid):
                    if kind == "n":
                        self.rev.setdefault(target, []).append(nid)
        seen = {dst}
        queue = [dst]
        while queue:
            for caller in self.rev.get(queue.pop(), []):
                if caller not in seen:
                    seen.add(caller)
                    queue.append(caller)
        self.reach[dst] = seen
        return seen


class Analysis:
    """Worst stack paths of one task over the graph; a call back into a function already on the path is cut (0 B)
    and remembered in `cuts`."""

    def __init__(self, graph):
        """Empty per-task state over the shared graph."""
        self.graph = graph
        self.nodes = graph.nodes
        self.memo = {}
        self.onstack = set()
        self.cuts = {}

    def worst(self, nid):
        """Worst stack [B] from entering `nid`; the best child is kept in the memo for path()."""
        if nid in self.memo:
            return self.memo[nid][0]
        if nid in self.onstack:
            self.cuts[nid] = self.cuts.get(nid, 0) + 1
            return 0
        self.onstack.add(nid)
        best, best_child = 0, None
        for kind, target in self.graph.children(nid):
            if kind == "n":
                value = self.worst(target)
            elif kind == "indirect":
                value = kIndirectAllowance
            else:
                value = kUnknownAllowance
            if value > best or best_child is None:
                best, best_child = value, (kind, target)
        self.onstack.discard(nid)
        total = self.nodes[nid].frame + best
        self.memo[nid] = (total, best_child)
        return total

    def path(self, nid):
        """The worst path from `nid` (after worst()): list of [label, frame, flag]."""
        out = []
        seen = set()
        while nid is not None and nid not in seen:
            seen.add(nid)
            node = self.nodes[nid]
            out.append([short_label(node), node.frame, "d" if "dynamic" in node.qual else ""])
            child = self.memo.get(nid, (0, None))[1]
            if child is None:
                break
            kind, target = child
            if kind == "n":
                nid = target
                continue
            if kind == "indirect":
                out.append(["<indirect call>", kIndirectAllowance, "i"])
            else:
                out.append([target + " (" + kind + ")", kUnknownAllowance, "?"])
            break
        return out

    def _longest(self, src, dst, closing, within=None, exclude=()):
        """Longest stack [B] from `src` to `dst` over nodes that reach `dst` (and whose source file matches `within`,
        when given, and whose name is not in `exclude`); `closing` = value of arriving at `dst`.  Cycles are cut.
        Returns (bytes, path labels) or
        (None, []) when no path is left."""
        allowed = self.graph.reaching(dst)
        memo = {}
        onstack = set()

        def ok(nid):
            """True when `nid` may be on the path (reaches `dst`, inside `within`, not excluded)."""
            node = self.nodes[nid]
            return nid in allowed and node.name not in exclude and (within is None or within.search(node.file))

        def walk(nid):
            """Longest stack [B] from `nid` to `dst`; None when no allowed path is left."""
            if nid == dst:
                return closing
            if nid in memo:
                return memo[nid][0]
            if nid in onstack or not ok(nid):
                return None
            onstack.add(nid)
            best, child = None, None
            for kind, target in self.graph.children(nid):
                if kind == "n":
                    v = walk(target)
                    if v is not None and (best is None or v > best):
                        best, child = v, target
            onstack.discard(nid)
            # Every result is kept, also one shortened by a cut: one visit per node keeps the search linear.
            memo[nid] = (None if best is None else self.nodes[nid].frame + best, child)
            return memo[nid][0]

        first = [src]
        if src == dst:
            best, child = None, None
            for kind, target in self.graph.children(src):
                if kind == "n":
                    v = walk(target)
                    if v is not None and (best is None or v > best):
                        best, child = v, target
            total = None if best is None else self.nodes[src].frame + best
            first.append(child)
        else:
            total = walk(src)
        if total is None:
            return None, []
        labels = []
        nid = first[-1]
        if src == dst:
            labels.append([short_label(self.nodes[src]), self.nodes[src].frame])
        while nid is not None and nid != dst and len(labels) < 200:
            labels.append([short_label(self.nodes[nid]), self.nodes[nid].frame])
            nid = memo.get(nid, (None, None))[1]
        return total, labels

    def longest_to(self, src, dst):
        """Longest stack [B] of a path from `src` to `dst`, both frames counted; None when `dst` is not reachable."""
        if src == dst:
            return self.nodes[dst].frame
        return self._longest(src, dst, self.nodes[dst].frame)[0]

    def level_cost(self, anchor, within=None, exclude=()):
        """One recursion level: (bytes, path) of the longest path from `anchor` back to a call of `anchor`."""
        return self._longest(anchor, anchor, 0, within, exclude)


def eval_bytes(expr):
    """Value of a constant byte expression of the sources ("24u * 1024u", "9 * 1024")."""
    expr = re.sub(r"(\d+)u\b", r"\1", expr.strip())
    if not re.fullmatch(r"[0-9\s*+()]+", expr):
        raise ValueError("not a constant: " + expr)
    return int(eval(expr, {"__builtins__": {}}))  # noqa: S307 – digits and * + ( ) only, checked above


def env_variant(root, env):
    """(board directory, variant id, framework memory type directory, Arduino event task stack of the build flags or
    None) of a PlatformIO env from platformio.ini and the board.ini files (memory type:
    board_build.arduino.memory_type, else "<flash_mode>_qspi")."""
    ini = configparser.ConfigParser(interpolation=None, strict=False)
    ini.read([os.path.join(root, "platformio.ini")] + glob.glob(os.path.join(root, "src/bsp/boards/*/board.ini")))
    flags = ""
    memtype = None
    flash_mode = None
    section = "env:" + env
    seen = set()
    while section and section not in seen and ini.has_section(section):
        seen.add(section)
        # Board flags: OPENCLU_BOARD / OPENCLU_VARIANT in build_src_flags, the framework's stack size in build_flags.
        for option in ("build_flags", "build_src_flags"):
            flags += ini.get(section, option, fallback="") + "\n"
        memtype = memtype or ini.get(section, "board_build.arduino.memory_type", fallback=None)
        flash_mode = flash_mode or ini.get(section, "board_build.flash_mode", fallback=None)
        section = ini.get(section, "extends", fallback="").strip()
    board = re.search(r"-DOPENCLU_BOARD=(\w+)", flags)
    variant = re.search(r"-DOPENCLU_VARIANT=(\w+)", flags)
    if not board or not variant:
        raise SystemExit("env %s: OPENCLU_BOARD/OPENCLU_VARIANT not found in its build flags" % env)
    events = re.search(r"-DARDUINO_NETWORK_EVENT_TASK_STACK_SIZE=(\d+)", flags)
    return (board.group(1), variant.group(1), (memtype or "%s_qspi" % (flash_mode or "qio")).strip(),
            int(events.group(1)) if events else None)


def stack_sizes(root, env, chip, nodes):
    """Stack size of every task source: cfg::kTask*, the board's kStacks, sdkconfig.h and the Arduino event task."""
    board, variant, _, events_flag = env_variant(root, env)
    with open(os.path.join(root, "src/bsp/boards", board, "board_spec.h"), encoding="utf-8") as f:
        spec = f.read()
    m = re.search(r"kVariant_%s\{[^;]*?PsramType::(\w+)" % variant, spec)
    has_psram = bool(m) and m.group(1) != "None"
    # The board's stack table: designated initializers ".field = value" of `kStacks{...}` (sizes; the placement bools
    # `psram` and `httpd_psram` are skipped).
    table = re.search(r"StackPlan kStacks\{([^}]*)\}", spec, re.S).group(1)
    plan = {name: eval_bytes(value) for name, value in re.findall(r"\.(\w+)\s*=\s*([^,]+)", table)
            if name not in ("psram", "httpd_psram")}
    with open(os.path.join(root, "src/app/app_config.h"), encoding="utf-8") as f:
        cfg_text = f.read()
    cfg = {}
    for name, expr in re.findall(r"constexpr TaskSpec (kTask\w+)\{\"[^\"]*\",\s*([^,]+),", cfg_text):
        expr = expr.strip()
        cfg[name] = plan[expr.split(".")[1]] if expr.startswith("kStacks.") else eval_bytes(expr)
    fw = os.path.join(platformio_core_dir(), "packages/framework-arduinoespressif32-libs", chip)
    sdk = {}
    for path in sorted(glob.glob(os.path.join(fw, "*", "include", "sdkconfig.h")))[:1]:
        # Every memory-type directory has the same task stack settings; the first one is read.
        with open(path, encoding="utf-8") as f:
            sdk = dict(re.findall(r"#define (CONFIG_\w+) (\d+)\n", f.read()))
    events = kArduinoEventStackDefault
    for node in nodes.values():
        if node.file.endswith("libraries/Network/src/NetworkEvents.cpp"):
            with open(node.file, encoding="utf-8") as f:
                m = re.search(r"#define ARDUINO_NETWORK_EVENT_TASK_STACK_SIZE (\d+)", f.read())
            events = int(m.group(1)) if m else events
            break
    # A board that sets the stack in its build flags (board.ini) overrides the framework default.
    events = events_flag if events_flag is not None else events
    return {"cfg": cfg, "plan": plan, "sdk": {k: int(v) for k, v in sdk.items()}, "arduino_events": events,
            "board": board, "variant": variant, "psram": has_psram}


def find_roots(nodes, patterns, sdk_globals):
    """Node ids of the root patterns (label regex, or "sdk:name")."""
    out = []
    for pat in patterns:
        if pat.startswith("sdk:"):
            out.extend(sdk_globals.get(pat[4:], [])[:1])
            continue
        r = re.compile(pat)
        out.extend(n.id for n in nodes.values() if n.origin == "ci" and r.search(n.label))
    return list(dict.fromkeys(out))


def find_point(nodes, point, sdk_globals):
    """Node id of a dispatch path point: "ci:<label regex>" or a bare SDK function name; None when missing."""
    if point.startswith("ci:"):
        r = re.compile(point[3:])
        hit = [n.id for n in nodes.values() if n.origin == "ci" and r.search(n.label)]
        return hit[0] if hit else None
    ids = sdk_globals.get(point)
    return max(ids, key=lambda i: nodes[i].frame) if ids else None


def lua_bound(root, macro):
    """Value of a numeric macro of the vendored Lua (llimits.h, luaconf.h)."""
    for name in ("llimits.h", "luaconf.h"):
        with open(os.path.join(root, "lib/vendor/lua/src", name), encoding="utf-8") as f:
            m = re.search(r"#define %s\s+(\d+)" % macro, f.read())
        if m:
            return int(m.group(1))
    return None


def report_task(spec, ana, nodes, sizes, sdk_globals, args):
    """Analyses one task and prints its lines; returns (ok, margin or None)."""
    kind, key = spec["stack"]
    if kind == "arduino_events":
        stack = sizes["arduino_events"]
    else:
        stack = sizes[kind].get(key)
    roots = find_roots(nodes, spec["roots"], sdk_globals)
    if args.exclude_root:
        ex = re.compile(args.exclude_root)
        roots = [r for r in roots if not ex.search(nodes[r].label)]
    if not roots:
        if spec.get("optional"):
            print("%-22s not built on this target" % spec["task"])
            return True, None
        print("%-22s ERROR: root function not found (%s)" % (spec["task"], ", ".join(spec["roots"])))
        return False, None
    if stack is None:
        print("%-22s ERROR: stack size %s not found" % (spec["task"], key))
        return False, None
    prefix, prefix_path = 0, []
    for start, end in spec.get("via", []):
        s = find_point(nodes, start, sdk_globals)
        d = find_point(nodes, end, sdk_globals)
        v = ana.longest_to(s, d) if s and d else None
        if v is None:
            print("%-22s ERROR: dispatch path %s -> %s not found" % (spec["task"], start, end))
            return False, None
        prefix += v
        prefix_path.append(["%s .. %s (dispatch)" % (short_label(nodes[s]), short_label(nodes[d])), v, ""])
    ranked = sorted(((ana.worst(r), r) for r in roots), reverse=True)
    worst, top = ranked[0]
    total = prefix + worst
    margin = stack - total
    path = ana.path(top)
    flags = "".join(sorted(set(f for _, _, f in path if f)))
    print("%-22s %6d %6d %7d  %-3s %s" % (spec["task"], stack, total, margin, flags, short_label(nodes[top])))
    if args.verbose:
        steps = prefix_path + path
        for label, frame, flag in steps[: args.path_len]:
            print("      %6d %-2s %s" % (frame, flag, label))
        if len(steps) > args.path_len:
            print("      ... %d more" % (len(steps) - args.path_len))
        if spec.get("per_root"):
            for value, rid in ranked[1: args.top_roots]:
                print("      root %6d  %s" % (prefix + value, short_label(nodes[rid])))
    return margin >= args.min_margin, margin


def report_recursions(ana, nodes, root, stack, task_root, verbose):
    """Prints the bounded Lua recursions of a task: bytes per level, the bytes before the first level and how many
    levels fit into the task stack, against the Lua limit."""
    for rec in kRecursions:
        anchor = [n.id for n in nodes.values() if n.name == rec["anchor"] and re.search(rec["file"], n.file)]
        if not anchor:
            print("      recursion %s: anchor %s not found" % (rec["name"], rec["anchor"]))
            continue
        a = anchor[0]
        within = re.compile(rec["within"]) if "within" in rec else None
        level, steps = ana.level_cost(a, within, tuple(rec.get("exclude", ())))
        reach = ana.longest_to(task_root, a)
        bound = lua_bound(root, rec["bound"])
        if level is None or reach is None:
            print("      recursion %s: not reachable" % rec["name"])
            continue
        before = reach - nodes[a].frame
        fit = max(0, (stack - before) // level)
        verdict = "OVERFLOW before the Lua limit" if bound and fit < bound else "fits"
        print("      recursion %s: %d B/level, %d B before the first level, %d levels fit, %s=%s: %s" %
              (rec["name"], level, before, fit, rec["bound"], bound, verdict))
        if verbose:
            big = [s for s in steps if s[1] >= 256]
            print("        level: %s" % " > ".join("%s(%d)" % (l, f) for l, f in (big or steps[:6])))


def workspace_dir(root):
    """[platformio] workspace_dir of platformio_local.ini, else of platformio.ini, with "~" expanded and a relative
    path taken from the project root; .pio when neither sets it."""
    for name in ("platformio_local.ini", "platformio.ini"):
        ini = configparser.ConfigParser(interpolation=None, strict=False)
        path = os.path.join(root, name)
        if not os.path.exists(path):
            continue
        ini.read(path, encoding="utf-8")
        value = ini.get("platformio", "workspace_dir", fallback="").strip()
        if value:
            return os.path.join(root, os.path.expanduser(value))
    return os.path.join(root, ".pio")


def main():
    """Command line: loads the build data and prints the per-task budget."""
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0] if __doc__ else "")
    p.add_argument("--env", required=True, help="PlatformIO env built with -fstack-usage -fcallgraph-info=su")
    p.add_argument("--build-dir", help="build directory (default <workspace_dir>/build/<env>, workspace_dir of "
                   "platformio_local.ini, else platformio.ini, else .pio)")
    p.add_argument("--path-len", type=int, default=12, help="steps of each worst path to print")
    p.add_argument("--top-roots", type=int, default=8, help="httpd: handlers to list")
    p.add_argument("--exclude-root", help="regex of root labels to leave out (e.g. a handler being fixed)")
    p.add_argument("--min-margin", type=int, default=0, help="exit 1 when a task margin is below this [B]")
    p.add_argument("-q", "--quiet", dest="verbose", action="store_false", help="one line per task")
    args = p.parse_args()
    root = os.getcwd()
    build_dir = args.build_dir or os.path.join(workspace_dir(root), "build", args.env)
    nodes, ci_globals, ci_locals, chip, _ = load_ci(build_dir)
    memtype = env_variant(root, args.env)[2]
    if not nodes or chip is None:
        raise SystemExit("no .ci data in %s: build with PLATFORMIO_BUILD_FLAGS=\"-fstack-usage "
                         "-fcallgraph-info=su\"" % build_dir)
    fix_labels(chip, nodes)
    sdk_globals = load_sdk(chip, memtype, nodes)
    rom = elf_rom_symbols(chip, os.path.join(build_dir, "firmware.elf"))
    resolve_edges(nodes, ci_globals, ci_locals, sdk_globals, rom)
    sizes = stack_sizes(root, args.env, chip, nodes)
    print("%s (%s, board %s, variant %s, PSRAM %s): %d functions" % (
        args.env, chip, sizes["board"], sizes["variant"], "yes" if sizes["psram"] else "no", len(nodes)))
    print("assumed: unresolved indirect call %d B (i), no frame data %d B (?), recursion cut at re-entry; "
          "d = dynamic frame" % (kIndirectAllowance, kUnknownAllowance))
    print("%-22s %6s %6s %7s  %-3s %s" % ("task", "stack", "worst", "margin", "flg", "worst root"))
    graph = Graph(nodes, rule_targets(nodes))
    ok = True
    for spec in kTasks:
        ana = Analysis(graph)
        task_ok, _ = report_task(spec, ana, nodes, sizes, sdk_globals, args)
        ok = ok and task_ok
        if args.verbose and spec["task"] == "grenton":
            roots = find_roots(nodes, spec["roots"], sdk_globals)
            if roots:
                report_recursions(ana, nodes, root, sizes["cfg"]["kTaskGrenton"], roots[0], args.verbose)
        if args.verbose and ana.cuts:
            heads = sorted(ana.cuts, key=lambda n: -nodes[n].frame)[:6]
            print("      recursion cut at: %s%s" % (", ".join("%s(%d)" % (short_label(nodes[h]), nodes[h].frame)
                                                                for h in heads),
                                                     " +%d more" % (len(ana.cuts) - 6) if len(ana.cuts) > 6 else ""))
    return 0 if ok else 1


if __name__ == "__main__":
    # The call graph is deep: run with a large Python stack.
    sys.setrecursionlimit(1000000)
    threading.stack_size(512 * 1024 * 1024)
    result = []

    def run_main():
        """main() in the big-stack thread; a SystemExit (usage error exit 2, a stop message) is kept for the main
        thread, because a thread drops it silently."""
        try:
            result.append(main())
        except SystemExit as exc:
            result.append(exc.code)

    t = threading.Thread(target=run_main)
    t.start()
    t.join()
    sys.exit(result[0] if result else 1)
