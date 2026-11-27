# CLU_GATE_ALARM fed from beWave MQTT – specification

Status: decided by the operator (op. 2026-11-22), implemented in 1.20.0 (native tests and builds only; not checked with OM or a hub). Written 2026-11-22, revised after review and
after the operator's decisions the same day. Scope: a separate openClu firmware image presents itself to Object
Manager (OM) as a GATE ALARM gateway. Like every GATE it is a CLU: it runs Lua (user scripts, events, GATE Timer)
and has user features. It offers the Satel objects, fed from a beWave alarm hub in MQTT mode instead of a Satel
panel behind an ETHM-1 module; the Jablotron objects exist as stubs. Every statement about the gateway points to an
OM interface XML, to the manual or to the firmware metadata file; statements about the hub point to the live
observation `[BW]`. Where no source settles a point the text says **undetermined** and gives the openClu behaviour;
*hypothesis* marks our interpretation. All descriptions are our own wording.

How to read references, the source list and the summary of open questions: [README.md](README.md).

## Contents

1. Identity, discovery, Lua
2. Object mapping
3. Auto-discovery and the persisted mapping
4. Commands and security
5. States and events
6. MQTT transport
7. Settings
8. Deviations
9. Implementation outline
10. Operator decisions
11. Open questions

## 1. Identity, discovery, Lua

### 1.1 Identity

| Field | GATE ALARM | GATE MODBUS (existing openClu mode) |
|---|---|---|
| class and type name in OM | `GATE` / `CLU_GATE_ALARM` [A578:2] | `GATE` / `CLU_GATE_MODBUS` |
| hwType | 0x12 [A578:2-3] [FWJ] | 0x12 |
| hwVer | 2 [A578:2-3] [FWJ] | 2 |
| fwType | 2 [A578:2-3] [FWJ] | 1 |
| fwApiVer | 0x578 (1400) [A578:2-3] | 0x578 |
| first line of `config.txt` | **undetermined** | 1 (from a real capture) |
| firmware version | 1.4.2-2346 [FWJ]; manual: this or newer [M] | 1.4.1-2334 or newer |

- The identity is fixed by the firmware image (D8): the GATE ALARM image always reports it; there is no run-time
  `clu_identity` value for it, and full images never contain it.
- OM picks an interface file only when all four numbers match exactly (`GM` 1.1), so openClu reports all four
  gateway values. The identity descriptor `TypeIdentity` in `lib/proto/grenton_proto/src/grenton_descriptors.h`
  (lines 48–61) also holds `first_line`, the first line of `config.txt`; GATE MODBUS uses 1, taken from a captured
  gateway. For GATE ALARM no capture exists. openClu uses 1 as well (*hypothesis:* every GATE writes 1); the
  constant is `kGateAlarmType{1, 0x2, 0x578, 0x12, 2}`.
- `FirmwareVersion` of the gateway CLU object reports `1.4.2-2346` (D9), the version in the metadata file `[FWJ]`
  (`docs/non-free/all-firmware/CLU_GATE_ALARM-18-2-2-1.4.2-2346.json`, which also names hwType 18, hwVer 2,
  fwType 2) and the minimum named by the manual. The exact text a real gateway returns is **undetermined** (as for
  GATE MODBUS, `GM` 2.1, `lib/clu/gate_objects/src/gate_model.h`).
- Older interface files list the same object set [A3e8/A44c/A456/A514:objects]. The hwVer 2 files at fv 0x3e8,
  0x44c, 0x456 and 0x514 carry `maxObjects` 400; the hwVer 1 file at fv 0x3e8 carries `maxObjects` 64. All carry
  `maxTfBusModules` 0 and `maxZwaveModules` 0, which fv 0x578 drops [A578:options]. openClu reports only fv 0x578.

### 1.2 Discovery, `config.txt`, options

- Options are those of GATE MODBUS: `cipher`, `accept_udp`, `accept_tftp` true; `accept_tcp`, `accept_wifi` false;
  `maxIOMs` 64; time read through `LocalTime` and set through `SetDateTime` [A578:options]. OM therefore handles
  the gateway like a CLU: UDP discovery, `config.txt` over TFTP, upload of the generated `om.lua`.
- openClu reuses the GATE discovery path of GATE MODBUS (`src/grenton/script/gate/gate_identity.cpp`): the same
  `config.txt` layout with fwType 2 instead of 1, no module lines, no Storage object `STO99999`. The real GATE
  ALARM UDP answers and `config.txt` were never captured: **undetermined**, the reference is GATE MODBUS behaviour,
  itself checked only against CLU frames.
- `identity_is_gate()` (`lib/core/settings_model/src/settings_model.h:408`) today means "the setting selects GATE
  MODBUS". The code every GATE shares (no modules, gateway CLU object, discovery path) gets one test "this run is a
  GATE" that is true for GATE MODBUS by setting and for the GATE ALARM image at compile time; what is specific
  (RS-485 forced on for GATE MODBUS, MQTT mapping for GATE ALARM) stays in its own image or identity.

### 1.3 Lua, scripts and user features

- A GATE is a CLU without modules: OM generates `om.lua` for it, the user adds scripts and events, and the gateway
  runs them (op. 2026-11-22). The GATE ALARM image therefore keeps exactly what GATE MODBUS mode keeps today: the
  Lua engine and the Grenton runtime (`src/grenton/script/`, feature `lua` in `scripts/build/features.py`), loading
  of `main.lua`, `user.lua` and `om.lua`, events and their queue, remote calls to and from other CLUs, the port 24
  console, the GATE CLU object (1.4) and the GATE Timer.
- User features (the manual's name for CLU user variables, defined per device in OM) are Lua globals declared by
  the generated `om.lua`; neither GATE interface file has a section for them [A578] (the CLU interface does not
  either: OM defines them per project). openClu handles them in the GATE ALARM image exactly as in GATE MODBUS
  mode, with the same Lua engine and loader; nothing GATE-ALARM-specific is added.
- Persistent user features: in a CLU `om.lua` they are registered with the Storage object `STO99999`, which OM
  does not put into a GATE `om.lua` (F-36 in [grenton.md](../grenton.md)). How a real gateway keeps persistent user
  features across a restart is **undetermined** (11); openClu does what GATE MODBUS mode does.
- What the image leaves out is what GATE MODBUS mode does not register either: the CLU_ZWAVE_2 classes, TF-Bus
  module classes, SmartPanel, 1-Wire and the other CLU-only virtual classes (`clu_registry::register_all`
  registers its built-in classes only for `Identity::Clu`, `lib/clu/clu_registry/src/clu_registry.cpp:93`). In the
  separate image these are also not linked (9.1).

### 1.4 Gateway CLU object

The GATE ALARM CLU object has 17 features, 5 methods and the event `OnInit` (address 1) [A578:interface]. It equals
the GATE MODBUS object minus `TelnetBusLogLevel` (24, with its set method) and `ModbusMasterFrameSpace` (27); every
other index is identical. Some elements (`BuildTime`, `StartConsole`, `StartConsoleOnReboot`, `FactoryReset`, an
`OnInit` at address 0) are present only inside an XML comment and do not exist for OM [A578:interface]. openClu
reuses the GATE MODBUS CLU object class (`lib/clu/gate_objects/src/gate_clu.cpp`) with the two elements left out,
driven by a generated table of `A578`; the meanings and the elements openClu lacks (cloud, overload detection,
deviation A-64) are those of `GM` 2.

### 1.5 Objects and limits

| Object (class) | maxInstances [A578:objects] | openClu |
|---|---|---|
| Timer v2 (6) | −1 | yes, the existing GATE Timer (`lib/clu/gate_objects/src/gate_timer.cpp`, `GM` 3) |
| Satel v1 (103) | 1 | yes, the hub connection (2.1) |
| SatelZone v1 (100) | −1 | yes, one beWave arming profile (2.2) |
| SatelInput v1 (101) | −1 | yes, one beWave device input (2.3) |
| SatelOutput v1 (102) | −1 | yes, one beWave device output or scene (2.4, 2.5) |
| Jablotron v1 (150) | 1 | stub (2.6, D4) |
| JablotronSection, JablotronOutput, JablotronDevice v1 (151–153) | −1 | stubs (2.6, D4) |

- The manual says the number of virtual objects is limited only by memory, except the one Satel object [M].
  openClu uses the board object pool (`board::kLimits.object_slots`, 400 on ESP32-S3 boards), as A-65 for
  GATE MODBUS.
- Several objects may carry the same `Nr`; each reads the same source and each sends commands to it. *Hypothesis:*
  the real gateway allows this too (no XML or manual rule forbids it).

## 2. Object mapping

`<P>` is the hub publish prefix and `<S>` the hub subscribe prefix (7.2). All topics below are relative to them.
Key rules from `[BW]`: a device is keyed by the numeric id in its topic (`devices/<id>`); `sn` is not a device key,
because the channels of one expander share it. A profile is keyed by its `sn` (3.2): it stays the same when the
profile is renamed (test 2026-11-22), although the 64-bit value is already rounded by JSON doubles in the hub's
output. Names may hold spaces and Polish letters.

### 2.1 Satel (103): the hub connection

| Idx | Element [SAT] | Meaning on Satel | openClu source |
|---|---|---|---|
| 0 | State (read, 0/1) | connected to the panel [M] | 1 = a live (not retained) `<P>/system/tx` arrived (5.1) |
| 1 | LastError (read) | 0 ok, 1 wrong password [SAT:LastError/1] [M] | 1 = code mismatch; from 2 openClu's own (5.3) |
| 2 | IP (read/write, `0.0.0.0`) | ETHM-1 address | stored and read back, no effect |
| 3 | Port (read/write, 1–65535, 7094) | ETHM-1 integration port | stored and read back, no effect |
| 4 | AdminPassword (read/write, `1111`) | panel administrator code | code of `_` objects (4.2), never logged |
| 5 | UpdateTime (r/w, 1000–20000 ms, 1000) | panel state update period [M] | stored, no effect (MQTT pushes) |
| 6 | EncryptionEnabled (read/write, 0/1) | integration encryption | stored and read back, no effect |
| 7 | EncryptionKey (read/write, `satel`) | integration key | stored and read back, no effect, never logged |
| set2–set7 | SetIP … SetEncryptionKey | setters of 2–7 | store the value, range checked as the XML |
| ev0 | OnConnected | link to the panel up | State 0 → 1 (5.1) |
| ev1 | OnDisconnected | link to the panel down | State 1 → 0 (5.1) |
| ev2 | OnError | an error occurred | LastError changes to a non-zero value (5.3) |

The broker connection comes from the openClu settings (7), never from IP/Port: an ETHM-1 address in `om.lua` has no
meaning for MQTT. Deviation G-2 (8).

### 2.2 SatelZone (100): a beWave arming profile

| Idx | Element [SZ] | Meaning on Satel | openClu source or command |
|---|---|---|---|
| 0 | Value (read) | −1 no link, 0 disarmed, 1 armed [M] | `arming_status` of the profile's current topic (3.2) |
| 1 | Nr (read/write, 1–32) | Integra partition number | zone number assigned to the profile `sn` by openClu (3.2) |
| 2 | UserPassword (r/w, `_`) | user code; `_` = AdminPassword [SZ] [M] | effective code checked locally (4.2) |
| set1, set2 | SetNr, SetUserPassword | setters | store; a new Nr takes effect at once |
| exec0 | ArmZone | arm the partition | publish `<S>/alarms/<current name>/rx` `{"action":"ARM"}` (4) |
| exec1 | DisarmZone | disarm the partition | publish `<S>/alarms/<current name>/rx` `{"action":"DISARM"}` (4) |
| ev0, ev1, ev2 | OnChange, OnArm, OnDisarm | state change, armed, disarmed | 5.2 |

Zone Value (D2, op. 2026-11-22): `ARMED` → 1, `PARTIALLY_ARMED` → 1, `DISARMED` → 0; −1 while State is 0 or the
profile is missing (3.4). Any other `arming_status` (not seen; *hypothesis:* a transitional text during exit time
may exist) keeps the previous Value, is counted as unknown, shown as text on the web page and on the dashboard (once
per profile until a known value returns).

A beWave profile is not an independent partition `[BW]`: the hub has one arming state and every profile shows it
from its own point of view (while a partial profile was armed, the default full profile read `PARTIALLY_ARMED`).
With D2 both of them then read 1: Value says "the system is armed", not "this profile is the active one"; the web
page shows the exact text per profile. Only DISARM on the active profile was tested. *Hypothesis:* `DisarmZone` on a
profile that is not the active one also disarms the whole system, and `ArmZone` on a second profile switches the
system to that profile; both need a test before implementation (11). The profile fields `alarm_status`,
`entry_time`, `exit_time`, `exit_time_counting`, `is_default` and `arm_with_bypasses` have no SatelZone element and
are shown only on the web page (D6 gives a way to bring an alarm to Lua). Deviation G-3 (8).

### 2.3 SatelInput (101): a device input

| Idx | Element [SI] | Meaning on Satel | openClu source |
|---|---|---|---|
| 0 | Value (read, 0 Normal / 1 Violated) | −1 no link [M] | `violation`, else `input_state`, of `<P>/devices/<Nr>/tx` |
| 1 | Nr (read/write, 1–256) | Integra input number | beWave device id (3.2) |
| set1 | SetNr | setter | store; the new Nr takes effect at once |
| ev0, ev1, ev2 | OnChange, OnSwitchOn, OnSwitchOff | change, 0 → 1, 1 → 0 | 5.2 |

- Source: the field `violation` (0/1, also accepted as false/true) is the primary source. Only when a device has no
  `violation` field the text `input_state` is used: `NORMAL` → 0, `VIOLATION` → 1. In `[BW]` the detectors
  `APD_200`, `APMD_250`, `AXD_200`, `ADD_200` and `TSG2` carry only `violation`, and only 45 of the 77 device ids
  carry `input_state`.
- −1 while State is 0 or the device is missing (3.4).
- A device qualifies as an input when its JSON has `violation` or `input_state` (not the repeater `ARU_200`, which
  has neither). The source used is stored per device (`"in":"violation"` or `"in":"input_state"`, 3.3).
- An `input_state` other than `NORMAL` or `VIOLATION`, or a `violation` other than 0/1, was not seen:
  **undetermined**. openClu keeps the previous Value, counts the value as unknown and shows it on the dashboard
  (once per device until it recovers).
- The XML enumerates only 0 and 1 for Value [SI:Value/0]; the manual states −1 without a connection for inputs as
  well [M]. openClu follows the manual.
- Other device fields (`alarm_detected`, `warning_alarm`, `battery`, `signal`, `temperature`, `motion`, `power`,
  `energy`, `block_unblock`) have no Satel element; they are shown on the web page only (D6).

### 2.4 SatelOutput (102): a device output

| Idx | Element [SO] | Meaning on Satel | openClu source or command |
|---|---|---|---|
| 0 | Value (read, 0 Off / 1 On) | output state; −1 no link [M] | `on_off` of `<P>/devices/<Nr>/tx` |
| 1 | Nr (read/write, 1–256) | Integra output number | beWave device id (3.2); 201–256 scenes when enabled (2.5) |
| 2 | UserPassword (r/w, 0–99999, `_`) | user code; `_` = AdminPassword [SO] [M] | checked locally (4.2) |
| set1, set2 | SetNr, SetUserPassword | setters | store |
| exec0 | SwitchOn | switch on | publish `<S>/devices/<Nr>/rx` `{"on_off":1}` (4) |
| exec1 | SwitchOff | switch off | publish `<S>/devices/<Nr>/rx` `{"on_off":0}` (4) |
| ev0, ev1, ev2 | OnChange, OnSwitchOn, OnSwitchOff | change, 0 → 1, 1 → 0 | 5.2 |

- Value: `on_off` 0/1 (also accepted as false/true); −1 while State is 0 or the device is missing (3.4).
- A device qualifies as an output when its JSON has `on_off`: switches (`ASW_220`), hub outputs (`MAIN_BOARD`),
  virtual outputs (`VIRTUAL_OUTPUT_DEVICE`) in `[BW]`.
- A device with both an input field and `on_off` appears in both lists under the same number; Satel numbers
  inputs and outputs separately too, so a SatelInput and a SatelOutput with the same Nr do not clash.
- Value changes only when the hub confirms on `tx` (seen within milliseconds `[BW]`), never optimistically.

### 2.5 Scenes as SatelOutput (D5, op. 2026-11-22)

beWave scenes have no Satel counterpart; exposing them is logic of our own beyond the gateway, decided by the
operator (CLAUDE.md §7, deviation G-9). It is behind its own switch `gate_alarm_scenes`, default off.

- Source: `<P>/scenes/<name>/tx` `{name, sn, state}`. A scene is keyed like a profile (3.2): by `sn` compared as
  the raw digit string, with the same duplicate-topic rule; for scenes that `sn` survives a rename is a
  *hypothesis* (tested only for profiles).
- Nr: 201–256, assigned like zone numbers (lowest free, persisted). At most 56 scenes; further scenes get no number
  and are listed on the page as "no free scene number". While the switch is on, SatelOutput Nr 201–256 belong to
  scenes only: a device with `on_off` and an id of 201 or more is then not offered as an output and is listed as
  "number used by scenes" (the highest id seen in `[BW]` is 107).
- SwitchOn: publish `<S>/scenes/<current name>/rx` `{"action":"START"}`; verified for button scenes `[BW]`.
- SwitchOff: nothing is sent. `STOP` exists in the vendor client's list but is untested; it is not used.
- Value: always 0 (−1 while State is 0 or the scene is missing). The scene `state` stays `IDLE` after START `[BW]`,
  so there is no state to show; OnSwitchOn, OnSwitchOff and OnChange never fire on a scene output.
- Button and condition scenes cannot be told apart in the `tx` fields known so far (**undetermined**); every scene
  is listed, and START on a condition scene did nothing in `[BW]`. The page marks this.
- Commands to scenes need `gate_alarm_scenes` **and** `gate_alarm_outputs` and pass the code check of 4.2.

### 2.6 Jablotron stubs (D4, op. 2026-11-22)

The four Jablotron classes are registered so that an `om.lua` containing them loads, but they never connect to
anything (deviation G-1). Interfaces from `object_jablotron_v1.xml`, `object_jablotron_section_v1.xml`,
`object_jablotron_output_v1.xml`, `object_jablotron_device_v1.xml` [JAB].

| Object (class) | Features | Behaviour |
|---|---|---|
| Jablotron (150) | AdminCode (0, default `1*1234`), UpdatePeriod (1, 1000) | stored and read back, no effect |
| JablotronSection (151) | State (0), Nr (1, 1–15), AccessCode (2, `*`) | State always −1 (the XML's "no connection") |
| JablotronOutput (152) | State (0), Nr (1, 1–128), AccessCode (2, `*`) | State always −1 |
| JablotronDevice (153) | Value (0), Nr (1, 1–230) | Value always −1 |

- Setters store and range check as the XML; execute methods (Arm, ArmPartially, Disarm, SwitchOn, SwitchOff) are
  accepted and do nothing; no event ever fires.
- The web page and the dashboard list each Jablotron object present in `om.lua` as "not supported, no connection",
  so a stub is never mistaken for a working object.
- Cost: four generated XML tables and one small stub class family in `lib/clu/gate_objects/`, linked only in the
  GATE ALARM image.

## 3. Auto-discovery and the persisted mapping

### 3.1 What auto-discovery can and cannot do

- Every state topic of the hub is retained `[BW]`, so subscribing gives a full snapshot: about 103 messages,
  34 885 B in total, delivered within about 3 ms: one system message, one message per device id (77 ids between
  1 and 107, with gaps), one per profile, one per scene. This snapshot is the discovery.
- openClu cannot create objects in OM: OM owns the project and generates `om.lua`. "Automatic configuration"
  therefore means a persisted table "beWave object → Nr" plus a web page that shows it; the user creates the
  SatelZone, SatelInput and SatelOutput objects in OM and types the Nr from the page.

### 3.2 Nr rules

| Object | Key | Nr | Stored |
|---|---|---|---|
| SatelInput, SatelOutput (device) | topic id | the device id itself, 1–256 | name, type, sources per id |
| SatelZone | profile `sn` | assigned by openClu, 1–32 | Nr, `sn`, current name |
| SatelOutput (scene, 2.5) | scene `sn` | assigned by openClu, 201–256 | Nr, `sn`, current name |

- Devices need no assignment: the id is stable in the hub as long as the device stays enrolled, and every id seen
  fits 1–256. A device id above 256 cannot be mapped; it is listed on the page as "outside the Satel range" and
  counted on the dashboard. Id stability after re-enrolment is **undetermined** (11). Device names may change
  freely: the key is the id, the stored name only follows.
- Profiles and scenes (D3, settled by test 2026-11-22): a renamed profile published the same `sn`, so `sn` is the
  key. It is taken as the digit string from the raw payload and compared as text, never converted to a number:
  the hub already sends the value rounded (the last digits come out like `…364992`, `…836800`), but the rounded
  value stays the same across renames. The default profile cannot be renamed in the hub app.
- The hub does not clear the old retained topic after a rename `[BW]`: `<P>/alarms/<old>/tx` and
  `<P>/alarms/<new>/tx` both stay retained with the same `sn`. Rule: all topics with one `sn` are one profile. Its
  name and state come from the topic that last delivered a live (not retained) message; before any live message,
  from the retained topic received last (*hypothesis* that this is the newer one: retained messages carry no time
  and the broker's delivery order is **undetermined**). The other topics are stale duplicates: they are ignored for
  state and listed on the web page, so the user can clear them on the broker. Commands go to the current name.
- A new `sn` gets the lowest free number of its range and keeps it for good, also across restarts, broker outages
  and renames. More than 32 profiles (or 56 scenes): the extra ones get no number and are listed as "no free
  number". A message without `sn` is keyed by its name and marked on the page.
- Numbers are never moved by hand: a rename keeps the number, so the former manual move is dropped. A profile or
  scene removed from the hub keeps its number as missing until the user presses "Forget" (3.4).

### 3.3 Store

- File `/gate-alarm/map.json` on LittleFS, written by temp file and rename, path in one constant; a leftover temp
  file is recovered at start (`esp32-cpp.md` §Memory). Written only when the content changes (a new object, a
  rename, a number freed), never for state changes.
- Format, version 1 (`in`: input source or `null`; `out`: device has `on_off`; `hub`: MAC of the hub that the
  table was built from, D11; `sn` as text; neutral example values):

```json
{"v":1, "hub":"00:11:22:33:44:55",
 "zones":[{"nr":1,"sn":"1000000000000000000","name":"Night"},{"nr":2,"sn":"1000000000000000256","name":"Full"}],
 "scenes":[{"nr":201,"sn":"1000000000000000512","name":"All off"}],
 "devices":[{"id":12,"name":"Hall detector","type":"APD_200","in":"violation","out":false},
            {"id":30,"name":"Garden light","type":"ASW_220","in":"input_state","out":true}]}
```

- Names are stored as UTF-8 up to a length from the board spec (`board::kLimits`), longer names are cut at a
  character boundary for display; the topic name used for commands is always the full name kept from the last
  message. Table sizes (devices, zones, scenes) are board limits as well.
- A damaged file is renamed aside, logged once and shown on the dashboard; discovery starts from an empty table, so
  zone and scene numbers may change. This is the only case where a number is reassigned without the user.
- Settings backup and restore include the table (D12, op. 2026-11-22): zone and scene numbers are configuration,
  `om.lua` depends on them.

### 3.4 Missing and removed objects

- The snapshot has no end marker `[BW]`. openClu treats it as complete when no retained message arrived for a quiet
  time after the subscription (`cfg`, *hypothesis* that the broker sends all retained messages in one burst; the
  observed burst lasted about 3 ms).
- A stored id or `sn` not seen in a complete snapshot is **missing**: its Nr stays reserved, objects using it read
  −1, the page lists it as missing with its last known name. It comes back by itself when it reappears.
- A missing entry is removed only by the user ("Forget" on the page, login required), which frees its number.
- An empty retained message on a state topic (the usual MQTT way to delete a retained message) removes that topic;
  an object left with no topic is missing at once. The hub itself leaves old topics in place after a rename (3.2);
  whether it clears topics of removed devices is **undetermined**.

### 3.5 Names with MQTT special characters

- openClu subscribes to `<P>/alarms/#` (and `<P>/scenes/#` with scenes on) and takes as the name everything
  between `alarms/` (or `scenes/`) and the final `/tx`, so a name with `/` is still seen.
- A name with `+` or `#` cannot be used in a publish topic (MQTT forbids wildcards there): the object is shown with
  a warning, commands to it are refused (LastError 6, 5.3).
- A name with `/` is published as it is; whether the hub accepts such a command topic is **undetermined** (11).
- A topic longer than the topic limit (6.2) is counted as oversize and the object is listed as "name too long".

### 3.6 Web page

A section "Bramka alarmowa" (Polish UI) with:

- connection: broker state, State of the Satel object, hub name, firmware and MAC from `<P>/system/tx`, time of the
  last live system message and of the last snapshot, counters (messages, coalesced, oversize, unknown values,
  refused and unconfirmed commands); a "Confirm this hub" button when the MAC differs (D11);
- zones: Nr, profile name, arming state as text, Value, flags default/missing, stale duplicate topics; action
  "Forget" for missing ones, behind login;
- scenes (when enabled): Nr, name, missing flag, the note that button and condition scenes look alike;
- inputs and outputs: Nr, name, type, input source, current state, battery, signal, temperature, `alarm_detected`,
  missing flag; filter by text;
- Jablotron stubs present in `om.lua`, as "not supported";
- a hint stating that objects are created in OM and the Nr is copied from this table, and whether arm, disarm,
  output and scene control are enabled (7.3).

Reads are open, as `web-auth.md` requires (D10, op. 2026-11-22: the operator confirmed this knowing that arming
and detector states reveal whether someone is at home). Changes go through separate routes (full chain, core §1):

| Method, path | Auth | Body / answer |
|---|---|---|
| `GET /api/gate-alarm` | open (D10) | connection, counters, zones, scenes, inputs, outputs (shape below); chunked |
| `POST /api/gate-alarm/forget` | session | `{"kind","nr"}`, kind `zone`, `scene` or `device`; 404 if not missing |
| `POST /api/gate-alarm/hub` | session | `{"mac":"…"}` confirms the hub now seen (D11); 409 if it is not the one seen |

Shape of `GET /api/gate-alarm` (implemented in 1.20.0; every key snake_case, the full field table in
`docs/api.md` „Bramka alarmowa”):

```json
{"state":1, "last_error":0, "hub":{"name":"…","fw":"…","mac":"…","stored":"…","confirmed":true,"other":false},
 "live_at":4, "snapshot_at":3, "snapshot_complete":true, "scenes_on":true, "counters":{"…":0},
 "controls":{"arm":false,"disarm":false,"outputs":false,"scenes":false,"code_set":false},
 "zones":[{"nr":1,"name":"Night","arming":"ARMED","value":1,"unknown":false,"default":false,"missing":false,
           "stale":["…"]}],
 "scenes":[{"nr":201,"name":"…","missing":false}],
 "inputs":[{"nr":12,"name":"…","type":"APD_200","src":"violation","value":0,"unknown":false,"battery":100,
            "signal":5,"temperature":null,"alarm_detected":null,"missing":false}],
 "outputs":[{"nr":30,"name":"…","type":"ASW_220","value":1,"unknown":false,"missing":false}],
 "problems":[{"kind":"outside_range","of":"device","nr":300,"name":"…","missing":false}],
 "unsupported":["…"]}
```

- With up to 256 devices the reply exceeds one buffer, so it is sent in chunks (`esp32-cpp.md` §Embedded web page).
- The three routes are registered before `register_assets`; `kHttpMaxUriHandlers` keeps its spare slots
  (`http_server.cpp` asserts `kRouteCount + kHttpUriSpare <= kHttpMaxUriHandlers`), raised if needed.
- `/api/status` gets a section `gate_alarm` with `state`, `last_error`, `reason`, `snapshot_complete`,
  `hub_confirmed`, `map_damaged`, `jablotron_in_use` and the counters; the dashboard shows every anomaly (no broker, no live system message, damaged map file, other hub,
  unknown values, refused or unconfirmed commands, oversize messages, Jablotron stubs in use).

## 4. Commands and security

### 4.1 Command path

- Lua calls (`ArmZone`, `DisarmZone`, `SwitchOn`, `SwitchOff`) never block: the gate object posts a request into a
  bounded command queue, and the task that owns the MQTT client publishes it (QoS 1, no retain).
- D13 (op. 2026-11-22): queue depth 16 from the board spec; a newer command for the same target (profile, device or
  scene) replaces a pending one, so a script that toggles an output in a loop sends only the last state; at most
  2 commands per target per second leave openClu (`cfg`), the rest is coalesced. A full queue refuses the command
  (LastError 5, counter).
- Before queueing, the command passes the switches (7.3) and the code check (4.2); a refused command sends nothing.
- While State is 0 the request is dropped, LastError 4 is set (5.3) and the counter grows.
- Payloads are exactly the ones verified in `[BW]`: `{"on_off":1}`, `{"on_off":0}`, `{"action":"ARM"}`,
  `{"action":"DISARM"}`, `{"action":"START"}`. `{"state":…}` payloads did nothing on the hub.
- beWave has no known acknowledgement or error topic: success shows only as the changed `tx` state. openClu counts a
  command as unconfirmed when the state has not changed within a timeout (`cfg`) and shows it on the dashboard; it
  does not repeat the command. A scene START cannot be confirmed (its state stays `IDLE`) and is not counted.
- `ARM` arms at once, without a code and without exit time `[BW]`. Arming with bypasses has no known payload
  (**undetermined**).
- The hub has its own switches for arm, disarm, scene control and device control; with one of them off the hub
  ignores the command and openClu sees it only as unconfirmed.

### 4.2 Passwords (D1, op. 2026-11-22)

- On Satel the zone and output objects carry a user code which the panel checks; a wrong code gives LastError 1
  [SAT:LastError/1] [M]. `UserPassword` `_` (the default) means "use the AdminPassword of the Satel object"
  [SZ:UserPassword/2] [SO:UserPassword/2] [M].
- beWave does not check anything: a command on `<S>` is executed by anyone who may publish there. openClu cannot add
  security the broker does not have; the broker's access rules for `<S>` are the real protection, and the page and
  docs say so.
- Arm, disarm, output control and scene control are each off by default and enabled by their own switch (7.2).
- Effective code of an object: its `UserPassword`, or the Satel `AdminPassword` when `UserPassword` is `_`. Every
  zone, output or scene command runs only when the effective code equals the local code stored in the openClu
  settings (`gate_alarm_code`, API shows only `gate_alarm_code_set`). A mismatch sends nothing and sets
  LastError 1, as a wrong code does on Satel. With no local code stored, every command is refused with LastError 1
  and the page says that a code must be set.
- Codes live in clear text in `om.lua` (like on the real gateway) and are never logged or returned by the API.
- Hub outputs may drive gates, sirens or locks (*hypothesis* about typical installations; `MAIN_BOARD` outputs and
  switches exist in `[BW]`), which is why output control is off by default as well.

## 5. States and events

### 5.1 Connection

The retained `<P>/system/tx` is the last message the hub left on the broker and may be old (the hub may be off).
State therefore follows only live system messages: a `<P>/system/tx` received without the MQTT retain flag. The hub
sends one about every 31 s `[BW]` (its "system message interval" setting).

| From → to | Condition | Satel | SatelZone, SatelInput, SatelOutput |
|---|---|---|---|
| start → 0 | after start | State 0, no event | Value −1, no event |
| 0 → 1 | a live `<P>/system/tx` from the confirmed hub | State 1, OnConnected | Value from the stored state, OnChange |
| 1 → 0 | no live `<P>/system/tx` for the timeout, or another hub (D11) | State 0, OnDisconnected | Value −1, OnChange |
| 1 → 1 | broker session lost and back within the timeout | no event | values kept; changes as in 5.2 |

- Timeout: a multiple of the observed interval (`cfg`, about 3 × 31 s, why-comment with the `[BW]` measurement);
  the retained snapshot alone (no live message yet) keeps State 0, but fills the stored state and the web page.
- A short broker outage produces no OnDisconnected/OnConnected pair; after the reconnect the re-sent retained
  snapshot changes a Value only when it really differs.
- Another hub (D11, op. 2026-11-22): when `<P>/system/tx` carries a MAC other than the one stored with the table,
  mapping stops: State 0, LastError 3, no state taken from that hub and no command sent, until the user confirms the
  new hub on the page (login). The first hub seen with an empty table is stored without asking.
- Whether the real gateway fires `OnChange` on the step to and from −1 is **undetermined**. openClu fires
  `OnChange` on every change of Value, including −1, and fires OnArm/OnDisarm and OnSwitchOn/OnSwitchOff only on
  real 0 ↔ 1 steps, so a script never sees a fake arm or disarm when the hub drops.

### 5.2 Value events

- Value is updated only when the mapped field really changes; the full device JSON is republished about 600 times a
  minute for signal or battery noise `[BW]`, and those messages raise no event.
- SatelZone: OnArm on 0 → 1, OnDisarm on 1 → 0, OnChange on any change. With D2 a switch between a full and a
  partial profile keeps every zone at 1 and raises no event. Whether OnArm fires on an arm made outside the gateway
  (keypad, app) is **undetermined**; openClu fires it whatever the cause, because it sees only the state.
- SatelInput and device SatelOutput: OnSwitchOn on 0 → 1, OnSwitchOff on 1 → 0, OnChange on any change. Scene
  outputs raise no event (2.5).
- An object whose Nr changes takes the new source's value at once and fires OnChange if the value differs.

### 5.3 LastError and OnError

Documented codes: 0 ok, 1 wrong password [SAT:LastError/1] [M]. openClu uses 1 for a code mismatch (4.2) and
defines its own codes from 2, listed in `docs/api.md` with the implementation:

| Code | Meaning | Clears when |
|---|---|---|
| 0 | no error | – |
| 1 | effective code does not match the local code, or no local code (documented meaning) | next accepted command |
| 2 | broker unreachable or refused, or MQTT switched off | session up |
| 3 | no live system message from the confirmed hub within the timeout, or another hub (D11) | live message |
| 4 | command dropped while State is 0 | next command sent |
| 5 | command refused: switch off, command queue full | next command sent |
| 6 | Nr without a source (missing, outside range, name not publishable) | the object's source returns |

Code 2 is set once when the broker problem starts (since 1.32.3); a code 1, 5 or 6 set by a command while the problem
lasts stays until its own clear rule. OnError fires when LastError changes to a non-zero value. Which real codes
exist beyond 0 and 1 is
**undetermined**. Deviation G-5.

## 6. MQTT transport

### 6.1 Why the existing receive path is not enough

The MQTT plugin's client (`src/plugins/mqtt/mqtt_client.cpp:95-103`) marks every message longer than
`cfg::kMqttPayloadMax` = 256 B (`src/app/app_config.h:153`) as oversize, and its event queue holds at most
`cfg::kMqttEventQueueMax` = 16 events (`app_config.h:180`, about 360 B each). beWave device payloads reach 545 B
(average 445 B) and the hub delivers about 103 retained messages within about 3 ms `[BW]`: with the current path
almost every device message would be dropped as oversize and the snapshot would overflow the queue.

### 6.2 Receive path in the GATE ALARM image

- Latest-state slots instead of a FIFO: one slot per topic (system message, device id, profile or scene topic),
  filled by the esp-mqtt event handler; a new message for the same topic overwrites the slot (counted as
  coalesced, not lost: only the newest state matters). The owning task drains dirty slots, parses them with the
  field filter (6.3) and updates the mapper. The handler only copies bytes, the retain flag and a dirty flag under a
  short lock, never parses.
- Payload limit per slot: `cfg::kGateAlarmPayloadMax` = 1024 B (about twice the largest seen); esp-mqtt's receive
  buffer is set at least as large, so a message is never delivered in fragments. Larger messages are counted as
  oversize, logged once and shown on the dashboard.
- Topic limit: `cfg::kGateAlarmTopicMax` = 64 (prefix) + 8 (`/alarms/`) + name limit + 3 (`/tx`) + 1; with a name
  limit of 96 bytes that is 172 B. `cfg::kMqttTopicMax` = 96 of the plugin is too short and is not used here.
- Memory (PSRAM, allocated at start of the image): slot = payload 1024 B + topic key and flags ≈ 1.1 KB. Slots are
  allocated on demand up to `board::kLimits` (proposal: 128 devices + 32 profiles + 56 scenes + 16 stale duplicate
  topics + 1 system = 233 slots ≈ 256 KB worst case; the observed hub needs about 85 slots ≈ 94 KB). The persisted
  table and names add about 20 KB. All limits are `cfg` or board constants with why-comments.

### 6.3 Parsing

- openClu subscribes only to `<P>/system/tx`, `<P>/devices/+/tx`, `<P>/alarms/#` and, with scenes on,
  `<P>/scenes/#`.
- Each message is parsed with a field filter (only `name`, `type`, `sn`, `violation`, `input_state`, `on_off`,
  `arming_status`, `alarm_status`, `battery`, `signal`, `temperature`, `alarm_detected`, `fw_version`, `mac`),
  compared with the stored state and dropped when unchanged. `sn` is copied as the raw digit string (3.2).

### 6.4 Relation to the MQTT plugin (D7, op. 2026-11-22)

- The GATE ALARM image uses the MQTT plugin's esp-mqtt session and its connection settings, with the slot receive
  path of 6.2 in place of the plugin's event queue.
- The image requires `mqtt_enabled` and `mqtt_url`; with MQTT off, Satel State stays 0, LastError is 2 and the
  dashboard says why. The settings page says that the gateway uses the MQTT connection.
- The plugin's module channels, mirrors (`<mqtt_prefix>/in`, `/out`, `/temp`) and temperatures need modules, which
  the image does not have, so their code is not linked (CLAUDE.md §4). The availability topic `<mqtt_prefix>/status`
  (`online`, last will `offline`) stays.
- `<P>`, `<S>` and `<mqtt_prefix>` must not overlap (none may be a topic-level prefix of another); the settings model
  refuses such a combination.

## 7. Settings

### 7.1 Broker

The broker, user, password (`mqtt_pass_set`), client id, keepalive and TLS come from the MQTT plugin settings
(`mqtt_url`, `mqtt_user`, `mqtt_pass`, `mqtt_client_id`, `mqtt_keepalive_s`, `mqtt_tls_verify`, `docs/api.md`).

### 7.2 New fields

Same style as the MQTT plugin fields: one settings model (default, validation, JSON, native test), a settings change
group, `docs/api.md`, web form, all in one change (`esp32-cpp.md` §Single sources).

| Field | Type | Default | Meaning |
|---|---|---|---|
| `gate_alarm_pub_prefix` | string | empty | `<P>`, the hub publish prefix; required |
| `gate_alarm_sub_prefix` | string | empty | `<S>`, the hub subscribe prefix; required |
| `gate_alarm_arm` | bool | false | ArmZone allowed |
| `gate_alarm_disarm` | bool | false | DisarmZone allowed |
| `gate_alarm_outputs` | bool | false | SwitchOn/SwitchOff of device and scene outputs allowed |
| `gate_alarm_scenes` | bool | false | scenes exposed as SatelOutput 201–256 (2.5) |
| `gate_alarm_code` | string, secret | empty | local code of 4.2; GET returns only `gate_alarm_code_set` |

- Prefixes use the validator of `mqtt_prefix` (`mqtt_text` `prefix_valid`: at most 64 printable ASCII characters,
  no space, `+`, `#` or empty levels, one trailing `/` removed) plus the overlap rule of 6.4.
- The local code: 1–5 digits, as the Satel code range 0–99999 [SO:UserPassword/2] (*hypothesis* that OM projects
  hold digits only).
- G6 (CLAUDE.md §2): the `gate_alarm_*` fields exist only in the GATE ALARM image. Full, LITE and TF-Bus images
  neither read, check, store as JSON nor show them, and their code is not linked there. In the GATE ALARM image the
  settings of absent features (`clu_identity`, TF-Bus module, SmartPanel, Modbus, MQTT mirrors) are likewise
  absent; the CLU settings a GATE uses (CLU key, time zone, NTP, telnet) stay.
- No default value carries a name of a real installation (CLAUDE.md "No operator environment").

### 7.3 Behaviour of the switches

A disabled switch keeps the object readable; a command is refused (LastError 5, counter, page hint). Changing a
switch, the code or a prefix applies without restart; a prefix change starts a new subscription and a new snapshot.
Turning scenes on subscribes to `<P>/scenes/#`; turning them off keeps their numbers in the table.

## 8. Deviations

Entered in `docs/odstepstwa.md` 1.6 (accepted op. 2026-11-22): G-1 = A-84, G-2 = A-85, G-3 = A-86, G-4 = A-87,
G-5 = A-88, G-6 = A-89, G-7 = A-90, G-8 = A-91, G-9 = A-92.

| # | What differs | Why |
|---|---|---|
| G-1 | Jablotron objects (150–153) are stubs: values −1 or stored, methods ignored, no events (2.6, D4) | no source |
| G-2 | Satel elements 2, 3, 5–7 stored and read back without effect; broker from openClu settings | no ETHM-1 |
| G-3 | SatelZone = arming profile of one hub state, not a partition; PARTIALLY_ARMED reads 1 (D2) | one state |
| G-4 | The hub checks no code; openClu checks the effective code locally; controls off by default (D1) | – |
| G-5 | LastError codes from 2 are openClu's own (5.3) | only 0 and 1 documented |
| G-6 | Nr from beWave ids and from openClu's number tables, not from an Integra configuration | no Integra panel |
| G-7 | Arming is immediate, without exit time; bypass arming is not possible | hub behaviour of `{"action":"ARM"}` |
| G-8 | The gateway CLU object deviations of GATE MODBUS apply (A-64, A-65) | same object class |
| G-9 | beWave scenes as SatelOutput 201–256, START only, Value 0 (2.5): own logic beyond the gateway | op. 2026-11-22 |

## 9. Implementation outline

### 9.1 Firmware class (D8, op. 2026-11-22)

- A new firmware class `gatealarm` next to `full`, `lite` and `tfbus`: `board_spec::Firmware` gains `GateAlarm`
  (`lib/core/board_spec/src/board_types.h:229`), and a board offering it gets a `ClassSpec` for it plus a variant
  selected by `OPENCLU_VARIANT` (e.g. `n16r8_gatealarm`), env `<board>-n<flash>r<psram>-gatealarm` like the
  existing `waveshare-s3-rs485can-n16r8-tfbus`. Only boards with PSRAM and a network get it.
- What the class keeps (a GATE is a CLU, 1.3): the Grenton module of feature `clu` (protocol, discovery, TFTP,
  telnet, file store, Storage of user features), the Lua engine of feature `lua` with `grenton_runtime`,
  `clu_registry`, `gate_objects` and the GATE glue in `src/grenton/script/gate/`, and the MQTT client of
  `src/plugins/mqtt/`. This is what GATE MODBUS mode runs today, minus its Modbus parts.
- What it leaves out, at build time: the CLU_ZWAVE_2 class set and module classes (`clu_objects` CLU-only classes,
  `modules_objects`, `module_logic`), SmartPanel (`smartpanel_*`), the static engine, 1-Wire, RS-485, Modbus,
  I2C expanders and the MQTT channel/mirror code. Today the feature `lua` lists `smartpanel_objects` and
  `modules_objects` together with `gate_objects` (`scripts/build/features.py`), and `clu` lists all plugins; the
  entries are split so the class can drop them (unused code never on a board, CLAUDE.md §4). No run-time identity
  switch exists in this image.
- Images go to `bin/gatealarm/<env>/<version>/`. The class names are known to espPlatform's
  `platform/scripts/build/bin_layout.py` ("full", "lite", "tfbus"): the new class is a change agreed in espPlatform
  and imported by tag, never a local workaround.
- `check_targets.py` and `docs/targets.md` learn the class; CLAUDE.md §4 "Firmware classes" needs the new class
  recorded (agent instruction file, supervisor's change).

### 9.2 Layers

- `lib/clu/clu_bewave_map/` (new, hardware-free, native tests): topic parsing (`<P>/devices/<id>/tx`,
  `<P>/alarms/<name>/tx`, `<P>/scenes/<name>/tx`, `<P>/system/tx`, names with special characters), filtered JSON
  parsing into a small state record, raw `sn` extraction, value mapping (violation, input_state, on_off,
  arming_status → Value), the number tables keyed by `sn` (assign, keep, rename, duplicate topics, missing,
  forget, scene range and overflow), snapshot completion, live versus retained system message, hub MAC check, store
  format round trip, command payload and topic builder, command queue with coalescing and rate limit, effective
  code check, State and LastError state machine. Every decision of chapters 2–6 lives here.
- `lib/clu/gate_objects/`: classes Satel, SatelZone, SatelInput, SatelOutput reading the mapper through an
  injected getter and posting commands through an injected function; the Jablotron stub family; the gateway CLU
  object reused without elements 24 and 27; GATE Timer unchanged.
- `lib/clu/clu_xml_tables/src/`: generated tables of `A578`, `SAT`, `SZ`, `SI`, `SO` and the four `JAB` files
  (same generator as the GATE MODBUS tables); `clu_registry::Identity` gains `GateAlarm`
  (`lib/clu/clu_registry/src/clu_registry.h:21-24`), registered like `GateModbus` (no built-in CLU classes).
- `lib/proto/grenton_proto`: `kGateAlarmType` (1.1). `lib/core/settings_model`: the new fields (7.2) and the GATE
  test of 1.2.
- `src/plugins/mqtt/`: the slot receive path (6.2), linked only in this image.
- `src/grenton/script/gate/`: identity start for this image, glue to the MQTT session (subscriptions, slot
  draining, publish requests) in the task that owns it.
- `src/web/`: route registration, page section; `docs/api.md`, `docs/architektura.md`, `docs/clu-plugins.md`,
  `docs/targets.md`, `HARDWARE.md` (new image per board).

### 9.3 Tests

- Native: a transition table for State and LastError (every transition of 5.1 and 5.3 one test, including the
  1 → 1 reconnect, retained-only start and another hub); value mapping with boundaries and unknown values;
  PARTIALLY_ARMED → 1; `sn` tables (assign, 33rd profile, 57th scene, rename with both topics retained, live
  message picks the name, forget, damaged file); scene numbers against device ids ≥ 201; coalescing and rate
  limit; effective code with `_`, mismatch and no local code; Jablotron stubs (values, ignored methods, no
  events); parsing on sanitised captured fixtures (no real names), including a 545 B payload and a 1025 B one.
- Contract: every `gate_alarm_*` field and route listed in `docs/api.md` and present in the code; G6 test that
  other images neither read nor write the fields; a symbol check that the image links no module or SmartPanel
  class.
- Lua: an `om.lua` with user features, events, a GATE Timer and Satel objects loads and runs as in GATE MODBUS
  mode.

### 9.4 Stages

1. Mapper library with native tests, store format.
2. Firmware class, board specs, feature split, generated XML tables, gate classes and Jablotron stubs; OM discovery
   and `om.lua` load (with user features and scripts) checked with OM.
3. MQTT slot receive path, glue, settings, `/api/gate-alarm`, `/api/status` section, dashboard anomalies.
4. Web page section; settings form.
5. Hardware test steps (hub snapshot, input change, output switch, scene START, arm and disarm
   of each profile under each armed profile, each switch state, wrong and missing code, broker loss shorter and
   longer than the timeout, hub off, another hub, profile rename, forget, user features after a restart) and the
   deviations entered in `docs/odstepstwa.md`.

## 10. Operator decisions

All decided by the operator on 2026-11-22. The options not taken are kept in one line for the record.

D1. **Command security.** Chosen (op. 2026-11-22): arm, disarm and output control off by default, each behind a
settings switch, plus a local check of the effective code (UserPassword, `_` = AdminPassword) against the stored
code; a mismatch sends nothing and sets LastError 1 (4.2). Not taken: no check (broker rules only).

D2. **PARTIALLY_ARMED on a zone.** Chosen (op. 2026-11-22): Value 1 (armed), without a hub test (2.2). Not taken:
Value 0 (only the active profile reads 1).

D3. **Profile key.** Settled by a test (2026-11-22): a renamed profile keeps its `sn`, so profiles are keyed by `sn`
as the raw digit string; old retained topics with the same `sn` are stale duplicates (3.2). Manual moving of numbers
is dropped; "Forget" frees the number of a removed profile. Scenes follow the same rule as a *hypothesis*. Not
taken: keying by name.

D4. **Jablotron objects.** Chosen (op. 2026-11-22): registered as stubs from the OM interfaces: features readable
with defaults or −1, methods accepted and ignored, no events (2.6, G-1). Not taken: not registered.

D5. **beWave scenes.** Chosen (op. 2026-11-22): exposed as SatelOutput Nr 201–256, keyed by `sn`, SwitchOn = START,
SwitchOff sends nothing, Value 0; own switch, default off; subject to the output switch and the code check (2.5,
G-9). Not taken: not exposed.

D6. **Extra device data and alarms.** Chosen (op. 2026-11-22): temperature, battery, signal, `alarm_status` and the
profile timers only on the web page; nothing of it is written to Lua or user features. To signal an alarm to Lua
the user sets up in the hub a virtual output (`VIRTUAL_OUTPUT_DEVICE`) that a hub rule switches on during an alarm,
and reads it in OM as a SatelOutput (*hypothesis* that the hub's rules can do this; to be checked). Not taken:
extra SatelInput numbers; writing temperatures into user features (proposed and withdrawn the same day).

D7. **Broker connection.** Chosen (op. 2026-11-22): the MQTT plugin's session and settings, with the slot receive
path (6.4). Not taken: a second session.

D8. **Build scope.** Chosen (op. 2026-11-22): a separate firmware class `gatealarm` per env via `OPENCLU_VARIANT`,
no run-time identity switch. It keeps the CLU core a GATE needs (Lua, scripts, user features, GATE CLU object, GATE
Timer, protocol) and leaves out the module, SmartPanel and other CLU_ZWAVE_2-only classes, as GATE MODBUS mode
does (1.3, 9.1). Not taken: a `clu_identity` value in full images.

D9. **FirmwareVersion text.** Chosen (op. 2026-11-22): `1.4.2-2346` (1.1). Not taken: the openClu version.

D10. **Read access.** Chosen (op. 2026-11-22): reads stay open as `web-auth.md` says; the operator knows that arming
and detector states reveal occupancy (3.6). Not taken: states only with a session.

D11. **Another hub on the same prefix.** Chosen (op. 2026-11-22): the table stores the hub MAC; a different MAC stops
mapping until the user confirms the new hub (5.1). Not taken: warning only.

D12. **Map file in backup and restore.** Chosen (op. 2026-11-22): included (3.3). Not taken: rebuilt by discovery.

D13. **Command queueing.** Chosen (op. 2026-11-22): depth 16 from the board spec, coalescing per target, at most
2 commands per target per second (4.1). Not taken: strict FIFO without coalescing.

## 11. Open questions

| # | Question | State | Where |
|---|---|---|---|
| 1 | UDP answers, first line and layout of `config.txt` of a real GATE ALARM | undetermined | 1.1, 1.2 |
| 2 | exact checks OM makes before it accepts a GATE ALARM (version text, object list) | undetermined | 1.1 |
| 3 | LastError codes of the real gateway beyond 0 and 1 | undetermined | 5.3 |
| 4 | OnArm / OnDisarm on an arm or disarm made outside the gateway | undetermined | 5.2 |
| 5 | OnChange on the step to and from −1 | undetermined | 5.1 |
| 6 | beWave device ids after removal and re-enrolment | undetermined | 3.2 |
| 7 | beWave acknowledgement or error topic for commands | undetermined | 4.1 |
| 8 | beWave payload for arming with bypasses; STOP, PAUSE, RESUME for scenes untested | undetermined | 4.1, 2.5 |
| 9 | end of the retained snapshot; does the hub clear retained topics of removed devices | undetermined | 3.4 |
| 10 | other `input_state`, `violation`, `arming_status` values (tamper, blocked, exit time) | undetermined | 2.2, 2.3 |
| 11 | longest profile and device name in the hub; does it accept command topics with `/` | undetermined | 3.3, 3.5 |
| 12 | DISARM on a profile that is not active; ARM on a second profile while one is armed | hypothesis | 2.2 |
| 13 | profile `sn` after a rename | settled 2026-11-22: kept | 3.2 |
| 14 | scene `sn` after a rename | hypothesis: kept | 2.5 |
| 15 | delivery order of retained duplicates (which stale topic is newer before a live message) | undetermined | 3.2 |
| 16 | telling button scenes from condition scenes in the `tx` fields | undetermined | 2.5 |
| 17 | can a hub rule switch a virtual output on an alarm | hypothesis | D6 |
| 18 | how a real GATE keeps persistent user features without the Storage object `STO99999` | undetermined | 1.3 |
