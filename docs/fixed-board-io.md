# Fixed board I/O modules

Status: implemented in 0.14.0 (2026-11-09; native and page tests, preview screenshots; not built, not on hardware,
`docs/testy.md` 226). Target version: 0.14.0 (MINOR: new behaviour; highest version on every ref
and in `bin/` is 0.13.2). Backlog: Z-936. Rule: `CLAUDE.md` §7 "Fixed board I/O (op. 2026-11-09)".

## 1. Operator decision (op. 2026-11-09)

On controllers with physical inputs and outputs (KC868, not the generic ESP32-S3 boards) the first IO8 module and the
digital-input IO mini of the 1-Wire hub have a fixed configuration: their ports are mapped to the board I/O, no other
source (MQTT, Modbus, another pin) can be bound to them, the whole configuration is locked, empty ports are not shown,
unused ports always read 0, the module name becomes e.g. `INTERNAL_IO_MODULE_DIN_8`. A new source needs a new module.
The web page says this plainly.

## 2. State before (0.13.2)

- The board spec already carries a fixed module set: `board_model::ModuleSet` (`lib/core/board_spec/src/board_types.h`)
  with `modules`, `count`, `locked` (names and every binding fixed to the table), `factory_inputs`, `open` (further
  modules may follow the fixed ones, Z-794); `FixedModule {type, bindings, binding_count}`, `FixedBinding {port,
  target, locked}`. Rules: `lib/modules/grenton_devices/src/module_set.cpp` (`check_module_set`, `build_module_set`,
  `check_sensors_kept`); web: `web/js/modules.js` (`modulesLocked()`, `isLockedPort()`), read-only card
  `web/js/modules_fixed.js`, plugin side `web/js/plugins.js` (`plugBindingsLocked()`, `plugChannelLocked()`).
- `kc868_a8` (LITE): locked, closed set: `IO_MODULE_DIN_8` (16 ports on relays K1-K8 and inputs DI1-DI8) and
  `DIGITAL_INPUT_MINI_FM` (hub of every 1-Wire sensor; din0 GPIO13, din1 GPIO32). Already read-only on the page.
- `kc868_a2v3` (full): open set, not locked: one `IO_MODULE_DIN_8` with four locked bindings (dout0 GPIO40 = K1, dout1
  GPIO39 = K2, din0 GPIO16 = DI1, din1 GPIO17 = DI2); its other 12 ports can be bound to any source today. No fixed
  hub: its 1-Wire buses (ow1 GPIO18, ow2 GPIO8) are factory-disabled, a hub is a module the user adds.
- `esp32s3_devkit`, `waveshare_s3_lcd43`, `waveshare_s3_rs485can`: `ModuleSet{nullptr, 0, …}`: no fixed module.
- The module name (`Module::name`, at most 32 characters, any printable text) is a label of openClu only: the CLU
  frames, CONFIG.JSON and the OM module list carry type and SN; OM port names come from `om.lua` (`NAME_IO`, F-45).
  The LITE engine matches module tables by type, not by name.

## 3. Decisions

- D1 Which boards: every board whose class has a fixed module set with `locked` true. No board-name branching
  (`esp32-cpp.md` §Single sources): the board spec says it. `kc868_a8`: locked, closed (unchanged flags).
  `kc868_a2v3`: `locked` becomes true, `open` stays true. Generic boards keep no fixed set.
- D2 Meaning of `ModuleSet::locked` (widened): the fixed modules of the set are locked (name, every port = the table,
  empty for a port the table does not list); with `open` the user's further modules stay fully configurable. Every
  binding of a locked fixed module counts as locked (`FixedBinding::locked` implied), so its ESP32 channel keeps the
  mode and factory invert (A8 mini inputs GPIO13 and GPIO32 become mode-locked like the A2v3 pins); pull-up and
  debounce are locked too (op. 2026-11-10, CLAUDE.md §7), at their factory values.
- D3 Which modules and ports: exactly the modules the board table lists. A8: IO8 (16 bound ports) and the mini (din0,
  din1). A2v3: IO8 (4 bound ports); no fixed hub is added (see open question).
- D4 Name: new field `FixedModule::name`, `INTERNAL_` + type: `INTERNAL_IO_MODULE_DIN_8` (24 chars),
  `INTERNAL_DIGITAL_INPUT_MINI_FM` (30 chars), both within `grenton::devices::kNameMax` 32 and the printable charset
  of `name_ok()`. The board validator checks length 1..32. The name is not visible to OM or Lua (section 2), so
  there is no CLU deviation and no `docs/odstepstwa.md` entry.
- D5 Server enforcement (existing path, `PUT /api/clu/devices`): a locked fixed module with another name gets 400
  `FixedModules` (`field` `modules[i].name`); any port target other than the table (also a new target on an unlisted
  port) gets 400 `FixedBinding` with the new text „moduł wbudowany ma stałe podłączenia do wejść i wyjść płytki – nie
  można ich zmienić” (`field` `modules[i].ports.<id>`). Bindings live only in `devices.json`, so the MQTT, Modbus
  and 1-Wire bind dialogs go through the same check. `check_sensors_kept` (sensors cannot be removed or moved) applies
  only to sensors whose hub is a fixed module, so sensors on a hub the user added to an open set stay free.
- D6 Migration at the first start of 0.14.0 (updates keep user data): `build_module_set` already rebuilds locked fixed
  modules from the table. It now also reports what differed in the stored file: each port whose stored target is
  replaced or removed, and a changed name. `catalog.cpp` logs one `LOGW` line per dropped binding (module, port, old
  target) and one per rename; the count goes to the status (`bindings_dropped`, beside `sensors_dropped`) and the
  overview shows a warning until the next restart: „Po aktualizacji odpięto {n} źródeł od modułu wbudowanego –
  podłącz je do nowego modułu”. Channel definitions (MQTT topics, Modbus registers) stay in the plugin files,
  unbound, ready to bind to a new module. No module is added automatically: a new module has a new SN the user's OM
  project does not know. The corrected list is written by the next save (as the 1-Wire orphan fix).
- D7 Unused ports: an input port of a locked fixed module without a table binding has no source and reads 0 (DIN 0);
  this is now guaranteed because nothing can be bound. Output ports keep the CLU behaviour (the value Lua set, which
  drives nothing), the supply voltage keeps 24.0 V (A-4; `CLAUDE.md` §7: never a filler the CLU reads as failure).
- D8 Web: empty ports of a locked fixed module are not drawn; one quiet line counts them. The card states why it is
  locked and how to add a source (section 4). Desktop and phone (the operator did not limit the view).
- D9 LITE: the change is a few bytes of table and one string on A8; the page gains about 1 KB gzip. Budget: kc868a8-n4
  has 212 448 B free in 0.13.2.

## 4. Web design (Moduły, Źródła)

Intent: an installer at the wall with a phone wants to wire an MQTT sensor and must understand at once that the built-in
module is the board's own wiring, not a slot to use. Focal point of the opened card: the explanation, before the ports.

- Locked fixed module card (`modules_fixed.js`, reused on A8 and A2v3): summary = name `INTERNAL_IO_MODULE_DIN_8`
  (mono, `translate=no`), the tag „wbudowany” with the lock icon, „IO_MODULE_DIN_8 · SN …”, count „4 porty płytki”.
- Body, first: a note block `.mfixed` (one housing, info edge from the shared tokens, no new colour):
  - heading „Moduł wbudowany płytki”;
  - text „Porty tego modułu są na stałe połączone z wejściami i wyjściami płytki. Tej konfiguracji nie można zmienić
    ani podłączyć do niej innych źródeł. Nieużywane porty zawsze wskazują 0.”;
  - open set (A2v3): „Aby podłączyć MQTT, Modbus lub inne źródło, dodaj nowy moduł.” and a secondary button „Dodaj
    moduł” (runs the page's add-module action, `.needs-auth`, 44 px on touch, full width below 560 px);
  - closed set (A8): „Ta płytka ma stały zestaw modułów – innych źródeł nie można podłączyć.” without a button.
- Then the bound ports only (`fixedPortRow`: port as OM names it, live value, OM tree name, source „Przekaźnik K1” /
  „Wejście DI1” / „ESP32 GPIO13”); then one muted line „Pozostałe porty ({n}) nie są podłączone i wskazują 0.” (none
  when every port is bound). The fact line (supply 24 V) and the hub's 1-Wire table stay as today.
- A2v3 page: the fixed card first, the user's modules after it, editable; „Dodaj moduł” in the header stays.
- Źródła: ports of locked fixed modules are not offered in the „Podłącz” dialog; the dialog shows one line under the
  list „Porty modułu wbudowanego są stałe – aby podłączyć źródło, dodaj nowy moduł w zakładce Moduły.” with a link
  to `#modules` (only on a board with a locked set). ESP32 terminal rows of the board pins keep the lock icon and
  „stałe podpięcie płytki”.
- Phone: the note stacks above the ports, button under the text; desktop: the same order, button inline at the end
  of the note. Checked at 360, 390, 820 and 1280 px with the mock fixtures `kc868-n4` and `kc868-a2v3`.

## 5. Open question (decided)

Whether `kc868_a2v3` gets a fixed `DIGITAL_INPUT_MINI_FM` as the 1-Wire hub (it has none today; adding it puts a new
module into the CLU list that OM must refresh).

- op. 2026-11-09: no fixed 1-Wire hub on the KC868-A2v3 (option a): the user adds a hub as a normal editable module
  after the built-in IO8. The operator confirmed the whole design the same day.
