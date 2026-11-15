# CLU_GATE_MODBUS – behaviour from the OM XML and the user manual

Scope: what the OM 1.13.1 interface files and the Grenton user manual say about the GATE MODBUS controller
(firmware 1.4.1-2334, fwApiVer 0x578) and its objects. The firmware image is encrypted (Z-521), so nothing here comes
from code: every statement cites the XML or the manual. Where neither source settles a point, the text says
**not stated** and names the probe on a real GATE that would settle it; those points are backlog entries Z-531…Z-539.
Words like *hypothesis* mark our reading, never a fact. Texts are our own paraphrase, nothing is copied.

How to read the citations, the source list and the open-question index: [README.md](README.md).

## Contents

1. [Identity, discovery and object limits](#1-identity-discovery-and-object-limits)
2. [The GATE CLU object](#2-the-gate-clu-object)
3. [GATE Timer v2 compared with CLU Timer v1](#3-gate-timer-v2-compared-with-clu-timer-v1)
4. [ModbusRTU (203) and ModbusClient (205): master objects](#4-modbusrtu-203-and-modbusclient-205-master-objects)
5. [Polling, synchronous calls and timing](#5-polling-synchronous-calls-and-timing)
6. [Value conversion](#6-value-conversion)
7. [Errors and events](#7-errors-and-events)
8. [Slave side: ModbusSlaveConfigRTU (202), ModbusSlaveRTU (204), ModbusServer (206)](#8-slave-side)
9. [Deprecated objects: Modbus (200) and ModbusValue (201)](#9-deprecated-objects)
10. [Comparison with openClu's Modbus code](#10-comparison-with-the-panels-modbus-code)
11. [Question index](#11-question-index)

## 1. Identity, discovery and object limits

### 1.1 Identity

| Field | GATE MODBUS | openClu today (CLU_ZWAVE_2) |
|---|---|---|
| OM class / type name | `GATE` / `CLU_GATE_MODBUS` [G578:2] | `CLU` / `CLU_ZWAVE_2` |
| hwType | 0x12 [G578:2-3] | 0x13 |
| hwVer | 2 [G578:2-3] | 1 |
| fwType | 1 [G578:2-3] | 3 |
| fwApiVer | 0x578 (1400) [G578:2-3] | 0x203 |
| Firmware named by the manual | 1.4.1-2334 or newer [M:5795-5796] | – |

openClu values: `lib/proto/grenton_proto/src/grenton_descriptors.h:23-26`. OM picks the interface file only when all
four numbers (fwType, fwApiVer, hwType, hwVer) match the `<CLU>` attributes exactly
(`docs/clu-firmware/reference/discovery-tfbus-wifi.md:213`), so openClu, to be a GATE, must report all four.

### 1.2 Discovery and `config.txt`

- OM handles a `GATE`-class device like a CLU: UDP discovery, `config.txt` over TFTP, generated `om.lua` uploaded
  (`discovery-tfbus-wifi.md:185`). The XML options agree: `cipher`, `accept_udp` and `accept_tftp` true,
  `accept_tcp` and `accept_wifi` false [G578:options]. The UDP frames themselves are not described in the XML or the
  manual; openClu's CLU frames are the reference until a capture shows a difference.
- `config.txt` layout is the CLU one (`discovery-tfbus-wifi.md:139-150`): a first line OM ignores, then SN, MAC,
  fwType, fwApiVer, hwType, hwVer. For a GATE the first line was `00000001` in the production snapshot (the main CLU:
  `00000000`) (`discovery-tfbus-wifi.md:206`). For a GATE MODBUS the last four of those six lines would carry 1,
  0x578, 0x12 and 2.
- Module lines: the GATE has no TF-Bus. The old interface files said `maxTfBusModules` 0 and `maxZwaveModules` 0
  [G3e8/G44c/G456:options]; fv578 drops both options [G578:options]. *Hypothesis:* `config.txt` of a GATE has no
  module lines. Not stated → Z-539.
- `om.lua` of a GATE gets no `STO99999` Storage object (F-36, `docs/grenton.md`).
- Hard reset (button held at power-on) wipes the configuration and the Lua objects; afterwards OM must run CLU
  discovery again [M:6539-6548]. It is a button procedure; openClu has its own factory reset.

### 1.3 Objects and limits

| Object (class) | maxInstances in fv578 | Note |
|---|---|---|
| Timer v2 (6) | −1 [G578:objects] | section 3 |
| ModbusRTU v1 (203) | −1 | master on RS-485 |
| ModbusSlaveRTU v1 (204) | −1 | slave register |
| ModbusSlaveConfigRTU v1 (202) | 1 | turns the RS-485 port into a slave |
| ModbusClient v1 (205) | −1 | Modbus TCP master |
| ModbusServer v1 (206) | −1 | Modbus TCP slave |
| Modbus v2 (200) | 0 | deprecated, cannot be created |
| ModbusValue v1 (201) | 0 | deprecated, cannot be created |

- −1 means **unlimited per XML**. The manual says the same: there is no fixed object count, the device memory (and
  how much Lua logic the project has) is the only bound [M:5803].
- History: fv3e8, fv44c and fv456 carried `maxObjects` 400 [G3e8/G44c/G456:options] and offered `Modbus` (and from
  fv456 `ModbusValue`) with −1; fv578 removed `maxObjects` and moved the old objects to 0.
- `maxIOMs` 64 is present in every version [G578:options]; its meaning is not stated.
- **Proposal for the panel limit (operator decision, Z-539):** all GATE virtual objects together share the board's
  object-slot budget `board::kLimits.object_slots` (400 on the ESP32-S3 boards, 40 on KC868-A8,
  `src/bsp/boards/*/board_spec.h`), the same pool and the same `nil` beyond it as the CLU virtual classes today. 400
  equals the last `maxObjects` the GATE XML ever stated. Modbus TCP objects are further bounded by the free sockets
  (`cfg::kModbusTcpSocketsMax` = 4 with logging on), see 8.4.

## 2. The GATE CLU object

The fv578 CLU object has 19 features, 6 methods and one event [G578:interface]. The indices are **not** those of
the CLU_ZWAVE_2 object (e.g. PrimaryDNS 2 here, 25 on the CLU; TimeZone 14 here, 23 on the CLU; TelnetLogLevel 23
here, 31 on the CLU) and OnInit is event address 1 here, 0 on the CLU and on older GATE files [G3e8:OnInit].

Column *openClu*: **can** = openClu can provide the element with the GATE meaning; **cannot** = cloud, console or
hardware openClu does not have. The **cannot** rows are the item list of the accepted deviation "GATE identity:
features openClu cannot have" (operator 2026-10-14; same kind as A-3/A-21 in `docs/odstepstwa.md`).

### 2.1 Features

| Idx | Name | Type, access | Range / default | Meaning (our words) | openClu |
|---|---|---|---|---|---|
| 0 | Uptime | num s, get | – | seconds since the last start | can |
| 1 | ClientReportInterval | num ms, get/set | 1000-10000 / 1000 | period of feature-change reports | can |
| 2 | PrimaryDNS | str, get/set | 8.8.8.8 | first DNS server | can (as A-3) |
| 3 | SecondaryDNS | str, get/set | 8.8.4.4 | second DNS server | can (as A-3) |
| 5 | Date | str, get | – | current date | can |
| 6 | Time | str, get | – | current time hh:mm:ss | can |
| 13 | LocalTime | num s, get | – | local timestamp | can |
| 14 | TimeZone | num enum, get/set | 0-22 / 0 | zone from a fixed list (0 Warsaw … 22 UTC) | can |
| 15 | UnixTime | num s, get | – | Unix timestamp | can |
| 17 | FirmwareVersion | str, get | – | GATE firmware version text | can (text: Z-539) |
| 18 | UseCloud | bool, get/set | 1 | connect to the Grenton cloud | **cannot** (cloud) |
| 19 | CloudConnection | bool, get | 0 | cloud link state | **cannot** (cloud) |
| 20 | NTPTimeout | num ms, get/set | 1000-10000 / 5000 | wait for the NTP answer | can |
| 21 | UseNTP | bool, get/set | 1 | take time from NTP | can |
| 23 | TelnetLogLevel | num enum, get/set | 0-4 / 0 | log level on telnet (off…debug) | can |
| 24 | TelnetBusLogLevel | num enum, get/set | 0-4 / 0 | Modbus log level on telnet | can (texts: Z-539) |
| 25 | OverloadDetection | bool, get/set | 0 | show CPU overload on the red LED | **cannot** (no red LED) |
| 26 | ResetReason | num, get | – | 0 power-on, 2 config reload, 3 exception | can (mapping: Z-539) |
| 27 | ModbusMasterFrameSpace | num, get/set | 0-50 / 0 | extra silent gap between frames, in chars | can (5.4) |

Sources: each row is the feature of that index in [G578:features]; the manual repeats the list without new
facts [M:6552-6567]. Extra facts from the manual:

- NTP: time comes from `pool.ntp.org`, the zone includes summer time, NTP needs internet access; setting UseCloud to
  true forces UseNTP to true [M:5811-5819].
- ResetReason has no value 1 in the list [G578:ResetReason/26]; which openClu restart cause maps to which number is
  not stated → Z-539.
- The XML `TimeZone` list grew from 0-21 (fv44c, fv456) to 0-22 (UTC added) in fv578 [G456:TimeZone/14].
- ClientReportInterval default was 10000 in fv3e8 and is 1000 from fv44c [G3e8:ClientReportInterval/1].
- TelnetLogLevel DEBUG lets a telnet client see where a Lua configuration failed (emergency mode); the manual says it
  for GATE HTTP [M:7761-7763]. The content of the Modbus log lines is not stated → Z-539.

### 2.2 Methods and event

| Kind, index | Name | Parameter | openClu |
|---|---|---|---|
| execute 2 | SetDateTime | local timestamp | can |
| set 1 | SetClientReportInterval | num 1000-10000 ms | can |
| set 2 | SetPrimaryDNS | `IP`, declared as num | can |
| set 3 | SetSecondaryDNS | `IP`, declared as num | can |
| set 23 | SetTelnetLogLevel | num | can |
| set 24 | SetTelnetBusLogLevel | num | can |
| event 1 | OnInit | – (once at start) | can |

Sources: [G578:methods], [G578:events], [M:6581-6594]. The DNS setters declare a numeric parameter while the
features are strings [G578:SetPrimaryDNS/set2]; what the GATE accepts is not stated (openClu's CLU object takes
the string form). No `SetUseCloud`, `SetUseNTP`, `SetTimeZone`, `SetNTPTimeout` or setter of feature 25/27 exists:
those are set only through the OM configuration (features with `set="true"`).

Removed since older files (not in fv578, so openClu must **not** offer them): `BuildTime` feature (5 in fv3e8,
16 in fv44c/fv456), methods `StartConsole` (execute 7), `StartConsoleOnReboot` (execute 8), `FactoryReset`
(execute 9) [G3e8/G456:methods]. The CLU-only members (Log, State, bus voltage, Z-Wave, QoS, measurement, the
bus-voltage events) are absent on the GATE and must be absent on an openClu device in GATE mode.

## 3. GATE Timer v2 compared with CLU Timer v1

Both are class 6. Differences only [TMR2] vs [csv:9779-9791]:

| Element | CLU Timer v1 | GATE Timer v2 |
|---|---|---|
| `State` values | 0 stopped, 1 counting, 2 paused | 0 stopped, 1 counting |
| `Value` (3, ms left) | present | absent |
| `Pause` (execute 2) | present | absent |
| `OnPause` (event 3) | present | absent |
| Owner | CLU | `className="GATE"` |

Everything else is the same: `Time` (0, ms), `Mode` (1: 0 count-down, 1 interval), `State` (2), `Start`
(execute 0), `Stop` (execute 1), `SetTime` (set 0), `SetMode` (set 1), events `OnTimer` 0, `OnStart` 1,
`OnStop` 2. The manual's description of the two modes (count-down stops after one OnTimer; interval repeats until
Stop) matches the CLU timer [M:5551-5557, M:5745-5788].

## 4. ModbusRTU (203) and ModbusClient (205): master objects

The manual states that the register features of the RTU and the TCP master are configured the same way; only the
transport differs [M:6039-6042]. Indices differ between the two classes:

| Feature | RTU idx | Client idx | Range / default (RTU; Client where different) |
|---|---|---|---|
| TransmissionSpeed | 0 | – | 1200…115200 / 19200 |
| Parity | 1 | – | 0 none, 1 odd, 2 even / 0 |
| StopBits | 2 | – | 0 = 1, 1 = 1.5, 2 = 2 / 0 |
| SocketAddress | – | 1 | IP text, optional `:port` (default 502) |
| DeviceAddress | 5 | 2 | 0-255 / none; Client 255 |
| ResponseTimeout | 6 | 3 | 25-6400 ms / 300; Client 1500 |
| RefreshInterval | 7 | 4 | 0-300000 ms / 1000 |
| RegisterAddress | 8 | 5 | 0-65535 / 0 |
| RegisterType | 10 | 7 | 0 coils, 1 discrete inputs, 2 holding, 3 input / 2 |
| AlwaysWriteMultiple | 11 | 8 | 0/1 / 0 |
| InputOutputCount | 12 | 9 | 1-64 / 1 |
| DataType | 14 | 11 | 0 unsigned, 1 signed, 2 float / 0 |
| DataWidth | 15 | 12 | 16, 32, 48, 64 / 16 |
| Endianness | 16 | 13 | 0-3 / 1 |
| BitFieldWidth | 17 | 14 | 0-64 / 0 |
| BitFieldPosition | 18 | 15 | 0-63 / 0 |
| Divisor | 19 | 16 | string / "1" |
| InitialValueAccess | 20 | 17 | 0 read, 1 write / 0 |
| InitialValue | 21 | 18 | string, set only (get false) / "0" |
| Value | 22 | 19 | num, get only |
| RawValue | 23 | 20 | num, get only |
| IsValueValid | 24 | 21 | num (bool), get only |
| ErrorCode | 25 | 22 | num, get only (section 7) |

Sources: [RTU:features], [CLI:features], [M:5850, M:5983, M:6001]. Every feature has a setter of the same index
(RTU `SetRefreshPeriod`/7, Client `SetRefreshInterval`/4); `SetInitialValueAccess`, `SetInitialValue` (both
classes) and the Client `SetSocketAddress` are hidden in OM (`visible="false"`) [RTU:SetInitialValue/set21,
CLI:SetSocketAddress/set1]. Execute methods: `ReadValue` 0, `WriteValue(str)` 1. Events: `OnValueChange` 0,
`OnValueRead` 1, `OnValueWritten` 2, `OnError` 3 [RTU:events, CLI:events].

XML quirk: the `SetTransmissionSpeed` parameter carries default 9600 while the feature default is 19200
[RTU:SetTransmissionSpeed/set0]. The OM feature default (19200) is what a new object gets; the method default only
pre-fills the OM method dialog (*hypothesis*, it changes nothing on the device).

### 4.1 Serial parameters per object (one bus)

Each ModbusRTU object carries its own speed, parity and stop bits [RTU:TransmissionSpeed/0, Parity/1, StopBits/2].
The manual warns that objects with different serial settings may make the GATE misbehave and asks for the same
settings on every ModbusRTU object [M:5866-5868]. So the XML allows a mix, the manual does not support it. What the
GATE really does with a mix (re-configure the UART per frame, use the first object's settings, something else) is
not stated → Z-533.

### 4.2 Register type, function codes, InputOutputCount, AlwaysWriteMultiple

| RegisterType | Read FC | Write FC |
|---|---|---|
| 0 coils | 1 | 5 for one coil, 15 for several; 15 always with AlwaysWriteMultiple |
| 1 discrete inputs | 2 | – (read only) |
| 2 holding registers | 3 | 6 for one register, 16 for several; 16 always with AlwaysWriteMultiple |
| 3 input registers | 4 | – (read only) |

Sources: [RTU:RegisterType/10, RTU:AlwaysWriteMultiple/11], [M:6048-6099, M:6447-6516].

- InputOutputCount 1-64 is the number of coils or discrete inputs moved by one request [RTU:InputOutputCount/12].
  Writing one coil uses FC 5, two or more FC 15; FC 15 for a single coil needs AlwaysWriteMultiple = 1
  [M:6476-6515].
- For coils and discrete inputs, DataType, DataWidth, Endianness, the bit field and Divisor have no effect and read
  as 0 [M:6459-6461].
- How Value encodes several coils (bit mask with the first coil in bit 0? something else?) and how 64 coils fit a
  Lua number (2^53) is not stated → Z-536.
- Holding registers wider than 16 bits are written with FC 16 [M:6190-6200]. The manual lists FC 6 for bit-field
  writes in 32- and 64-bit registers and for whole 64-bit integers [M:6253, M:6332, M:6398]; FC 6 moves one
  register only, so these lines are inconsistent with the width. Which FC the GATE uses there is not stated → Z-536.
- What a write to a read-only type (1, 3) does (refused locally, ErrorCode -6?, nothing) is not stated → Z-534.

## 5. Polling, synchronous calls and timing

### 5.1 Units of ResponseTimeout and RefreshInterval

| | ResponseTimeout | RefreshInterval |
|---|---|---|
| XML unit attribute | ms [RTU:ResponseTimeout/6] | ms [RTU:RefreshInterval/7] |
| XML range / default | 25-6400 / 300 (Client 1500) | 0-300000 / 1000 |
| XML hint | value moves in 25 ms steps | minimum period, 5 ms steps, 0 = no auto refresh |
| Manual | 25 ms steps [M:5945, M:6629]; exceeded → ErrorCode -2 [M:5855] | 5 ms steps, 0 disables [M:5946, M:6634] |
| Old Modbus (200) | 10-65535 / 100 ms, no step note [MB2:ResponseTimeout/9] | 0-65535 / 1000 [MB2:RefreshInterval/8] |

Reading: the number is in milliseconds (unit attribute; the range starts at one step, 25). The "steps" are the
resolution of the setting, not its unit: 6400 / 25 = 256 steps (fits one byte) and 300000 / 5 = 60000 steps (fits
16 bits). If the steps were the unit, the defaults would be 7.5 s and 5 s, which nothing in the manual supports.
**Hypothesis**, not a fact: the GATE stores the value divided by 25 (or 5). How a value between steps is rounded
(down, up, nearest) and whether 0 or values below 25 sent from Lua are clamped is not stated → Z-531.

### 5.2 Polling

- RefreshInterval is the **shortest** period between two automatic reads of one object [RTU:RefreshInterval/7];
  with many objects and a short interval the polls cannot keep up, which the manual counters with the frame space
  (5.4) [M:5861]. So the real period can be longer than the setting.
- RefreshInterval 0 turns automatic reading off; the object then reads only on `ReadValue` [RTU:RefreshInterval/7,
  M:6634].
- In which order objects are polled (creation order, address, earliest due), whether a write (WriteValue, a Lua
  set) goes before queued polls, and whether a failed request is retried are **not stated** → Z-532.
- Whether an object with RefreshInterval 0 still does one read at start for InitialValueAccess = 0 is not stated
  → Z-537.

### 5.3 ReadValue and WriteValue, with and without handlers

- `ReadValue` starts a read. When the object has **no** OnValueRead handler, the call waits until the read has ended,
  so the script sees the new Value and ErrorCode on the next line; with a handler the call returns at once and
  OnValueRead runs when the read is done [RTU:ReadValue/exec0, M:6747-6749].
- `WriteValue(value)` sends a new value [RTU:WriteValue/exec1]. For a write followed by reading Value or ErrorCode
  in the same script, the manual asks to leave **both** OnValueChange and OnValueRead without handlers and
  recommends RefreshInterval 0 [M:6045-6046]. *Hypothesis:* WriteValue waits for completion when those handlers are
  empty, and RefreshInterval 0 keeps a poll from changing Value between the write and the read.
- Not stated → Z-535: whether WriteValue waits when only OnValueWritten has a handler; the longest wait (one
  ResponseTimeout, or queue time too); whether a waiting call blocks other Lua events or other objects' polls; what
  `WriteValue` with a value outside the type range does.

### 5.4 ModbusMasterFrameSpace

Feature 27 of the GATE object, 0-50, default 0 [G578:ModbusMasterFrameSpace/27]: an **additional** silent gap
between master frames, counted in character times. The manual adds that it exists from firmware 1.4.1-2334 and is
meant for projects with many ModbusRTU objects and short RefreshInterval, with 1-50 characters as the useful
range [M:5861]. Not stated → Z-532: whether the gap is added to the standard 3.5-character gap or replaces it,
which character length is used (11 bits per character for every format, or start + 8 + parity + stop of the
current object), and whether it also delays ModbusClient (TCP) requests (the manual mentions it only for RTU).

## 6. Value conversion

### 6.1 DataType and DataWidth

- DataType 0 unsigned, 1 signed, 2 float; DataWidth 16/32/48/64 bits = 1 to 4 registers [RTU:DataType/14,
  RTU:DataWidth/15].
- Float is shown with widths 32 and 64 only [M:6270-6300, M:6415-6445]. Float with DataWidth 16 or 48 is a
  configuration error that sends the GATE into emergency mode [M:6304] (answers part of Z-519).
- With float, BitFieldWidth, BitFieldPosition and Divisor are ignored and read as 0 [M:6281-6283, M:6426-6428].

### 6.2 Endianness

| Value | Word order | Byte order in a word | Name in OM |
|---|---|---|---|
| 0 | big (high word first) | big | SwapBytesAndWords |
| 1 (default) | little (low word first) | big | SwapBytes |
| 2 | big | little | SwapWords |
| 3 | little | little | NoSwap |

Source: [RTU:Endianness/16]. The OM names describe the swaps a little-endian CPU needs. For one 16-bit register
the word order does not matter, so 0 and 1 both give the standard Modbus byte order. The manual's examples use the
default for 16-bit and "Big Endian" (0) for 32-bit integers and floats [M:6164-6200, M:6270-6300].

### 6.3 Bit field

- BitFieldWidth 0-64 (0 = the whole DataWidth), BitFieldPosition 0-63 = lowest bit of the field; Width + Position
  must not exceed DataWidth [RTU:BitFieldWidth/17, RTU:BitFieldPosition/18].
- The usable range follows DataWidth: 0-16 / 0-15 for 16 bits, 0-32 / 0-31 for 32, 0-64 / 0-63 for 64
  [M:6120-6126, M:6219-6231, M:6359-6371].
- When Width + Position is too large, Width is cut to DataWidth − Position (examples: 16/16/15 → 1, 32/32/15 → 17,
  64/60/15 → 49) [M:6129, M:6233, M:6373-6377].
- Width 0 forces Position 0; after the configuration is sent, Width 0 reads back as the full DataWidth
  [M:6120, M:6237, M:6380]. Whether OM or the GATE does these corrections, and whether a Lua `set` of Width/Position
  is corrected the same way, is not stated → Z-536.
- Writing a bit field: the manual shows bit-field writes [M:6146-6161]; whether the GATE reads the register first
  and changes only the field bits, and with which FC (see 4.2), is not stated → Z-536.

### 6.4 Divisor, Value, RawValue

- Divisor is a **string**, default "1", described as the scale of the value [RTU:Divisor/19]. In the old Modbus
  object it was a number 1-65535 [MB2:Divisor/10].
- Value: the last value read (after conversion) [RTU:Value/22]. RawValue: the value before scaling ("unscaled" in the
  manual for the older objects) [RTU:RawValue/23, M:7090, M:7218].
- *Hypothesis:* Value = RawValue / Divisor on read and the written register = value × Divisor on write.
  Not stated → Z-536: whether RawValue is taken before or after the bit field and the sign; why Divisor is a string
  (fractions such as "0.1", "1e3"?); what an invalid or "0" divisor does; how a value written with WriteValue is
  scaled and rounded.

### 6.5 IsValueValid

Numeric flag (0/1) saying whether Value can be trusted [RTU:IsValueValid/24]; for ModbusValue the manual words it
as "the value matches the object's state" [M:7220]. When it becomes 0 (before the first read, after a failed read,
after a parameter change) is not stated → Z-534.

### 6.6 InitialValueAccess and InitialValue

- InitialValueAccess 0: the first Value is read from the device; 1: InitialValue is written to the device
  [RTU:InitialValueAccess/20].
- InitialValue is a string that can only be set (no get) and its setter is hidden in OM [RTU:InitialValue/21,
  RTU:SetInitialValue/set21]: it is part of the OM configuration, not of the Lua API.
- With access 1 the GATE sends the write frame after OM has sent the configuration; with access 0 InitialValue is
  ignored [M:5960, M:5985-5990].
- The manual's ModbusValue list gives the opposite meaning of 0 and 1 [M:5955-5958], while its own note and the XML
  agree with the reading above; the XML is taken as the source.
- Not stated → Z-537: when exactly the initial read or write happens (OnInit before or after it), whether it fires
  OnValueChange / OnValueWritten / OnError, and whether it is repeated when the device does not answer.

## 7. Errors and events

### 7.1 ErrorCode

| Code | Meaning (our words) | Source |
|---|---|---|
| 0 | last read or write succeeded | [RTU:ErrorCode/25], [M:5913] |
| 1-8, 10, 11 | Modbus exception code returned by the slave (see below) | [RTU:ErrorCode/25] |
| -1 | old objects only: last register value out of date | [MB2:ErrorCode/13] (note 1) |
| -2 | no answer within ResponseTimeout | [RTU:ErrorCode/25], [M:5855] |
| -3 | answer could not be decoded (frame error) | [RTU:ErrorCode/25] |
| -4 | answer has an unexpected length | [RTU:ErrorCode/25] |
| -5 | answer has an unexpected function code | [RTU:ErrorCode/25] |
| -6 | object is in an invalid state | [RTU:ErrorCode/25] |
| -7 | connection error | [CLI:ErrorCode/22], [M:6721] (note 2) |

- Exception codes are the standard Modbus ones: 1 illegal function, 2 illegal data address, 3 illegal data value,
  4 server device failure, 5 acknowledge, 6 server busy, 7 negative acknowledge, 8 memory parity error, 10 gateway
  path unavailable, 11 gateway target failed to respond [RTU:ErrorCode/25].
- Note 1: -1 also appears in the German hint of RTU, Client and ModbusValue, not in the English or Polish one.
- Note 2: the RTU XML has no -7; the manual lists it in the RTU table too [M:6721].
- Positive codes come from the slave unchanged; their meaning is in the device's documentation [M:6723-6725].
- Not stated → Z-534: whether a CRC error is -3 (*hypothesis*: yes, a frame that fails its check cannot be
  decoded); what makes the state "invalid" (-6: bad configuration such as a bit field outside DataWidth, a write to
  a read-only type, a call while another is running?); whether an RTU object can ever show -7; whether ErrorCode
  keeps the last error until the next success.

### 7.2 Events

| Event | Fires when | Source |
|---|---|---|
| OnValueChange (0) | Value has changed (see the note below) | [RTU:OnValueChange/ev0], [M:6755] |
| OnValueRead (1) | a read started by `ReadValue` has finished, not after polls | [RTU:OnValueRead/ev1], [M:6755-6758] |
| OnValueWritten (2) | a write started by `WriteValue` has finished | [RTU:OnValueWritten/ev2], [M:6760-6763] |
| OnError (3) | the device reported an error (RTU: slave, Client: server) | [RTU/CLI:OnError/ev3], [M:6765] |

Note: for OnValueChange the XML also names a change of the object's parameters, while the manual's RTU table speaks
only of a change over Modbus; the manual's ModbusValue table follows the XML [M:7268-7270].

Not stated → Z-534 / Z-535: whether OnError fires for the negative codes (timeout, frame) or only for exception
replies; whether it fires on every failed request or once per change of ErrorCode; whether OnValueRead and
OnValueWritten also fire when the operation failed; whether OnValueChange fires on the first read after start and
on a parameter `set` from Lua (the XML wording suggests yes for parameters, *hypothesis*).

## 8. Slave side

### 8.1 Master or slave on RS-485

- One GATE is either RTU master or RTU slave: once a ModbusSlaveConfigRTU object exists and the configuration is
  sent, the GATE works only as a slave serving ModbusSlaveRTU objects, and ModbusRTU objects are ignored
  [M:5830-5832, M:5886]. So master and slave share the one RS-485 port and never run together.
- Allowed sets that work at the same time: {ModbusRTU, ModbusClient, ModbusServer} and {ModbusSlaveRTU,
  ModbusClient, ModbusServer} [M:5836-5839]. TCP objects run beside either role.

### 8.2 ModbusSlaveConfigRTU (202)

One instance [G578:objects]. Features TransmissionSpeed (1; default 19200), Parity (2; 0), StopBits (3; 0) – note
the indices start at 1 here, at 0 in ModbusRTU; setters exist but are hidden in OM, no events
[SCFG:features, SCFG:methods], [M:5870-5886].

### 8.3 ModbusSlaveRTU (204) and ModbusServer (206)

| Feature | SlaveRTU idx | Server idx | Range / default |
|---|---|---|---|
| Port | – | 1 | number / 502 |
| DeviceAddress | 2 | 2 | 0-255 / none; Server 255 |
| RegisterAddress | 3 | 3 | 0-65535 / none |
| RegisterType | 4 | 4 | 0-3 / 2 |
| DataType | 6 | 6 | 0-2 / 0 |
| DataWidth | 7 | 7 | 16-64 / 16 |
| Endianness | 8 | 8 | 0-3 / 1 |
| InitialValue | 9 | 9 | string, set only / "0" |
| Value | 10 | 10 | num, get only |
| RawValue | 11 | 11 | num, get only |

Sources: [SRTU:features], [SRV:features], [M:5890-5904, M:6003-6026]. All setters are hidden in OM; the one visible
method is `SetValue(str)` (execute 0); the one event is `OnValueChange` (0), which fires when a Modbus master/client
changed the value [SRTU:OnValueChange/ev0, SRV:OnValueChange/ev0]. There is no Divisor, bit field, IsValueValid or
ErrorCode on the slave side.

- Each object defines one register (or 2-4 registers for wider DataWidth) at its DeviceAddress and RegisterAddress.
  For coils and discrete inputs one object is one bit; the next bit needs the next object [M:6535-6537].
- Values reach Lua through `Value` and `OnValueChange`; Lua publishes a value with `SetValue` [SRTU, SRV].
- Not stated → Z-538: which unit addresses the GATE answers (every DeviceAddress used by an object, or one); the
  reply to an address or register no object defines (exception 1/2, silence); how a master's write to input
  registers or discrete inputs is answered; whether a read of a 32-bit value split across two requests is allowed;
  whether `SetValue` from Lua also fires OnValueChange (the XML wording says "over Modbus", *hypothesis*: no);
  whether InitialValue is applied once at start or after every configuration send; how a slave decodes the value
  written by a master when DataType is float with width 16/48 (see 6.1).

### 8.4 Modbus TCP: ModbusClient (205) and ModbusServer (206)

- Client: SocketAddress is the server's IP; another port is given as `IP:port`, default 502
  [CLI:SocketAddress/1, M:5999-6001]. DeviceAddress (the unit id) defaults to 255 [CLI:DeviceAddress/2].
  ResponseTimeout defaults to 1500 ms [CLI:ResponseTimeout/3]. A failed connection is ErrorCode -7 [CLI:ErrorCode/22].
- Server: listens on `Port` (default 502) and answers as unit `DeviceAddress` (default 255)
  [SRV:Port/1, SRV:DeviceAddress/2].
- Not stated → Z-538: whether Client objects with the same SocketAddress share one TCP connection; when a connection
  is opened (at start, on first request) and closed (idle time, after an error); the reconnect delay; whether
  several Server objects with the same Port share one listener (*hypothesis*: one listener per port, objects as the
  register map); how many TCP clients a server takes at once; the server's idle timeout.
- openClu budget (fact of 0.3.2): `cfg::kModbusTcpSocketsMax` = 4 free sockets with logging on. The answers above
  decide how far 4 sockets go (shared connections per server address vs one per object).

## 9. Deprecated objects

- Modbus (200, v1/v2) and ModbusValue (201) are kept so old projects still load; new ones cannot be created; the
  ModbusRTU object replaces both [M:5846, M:5907, M:5925, M:7047, M:7126]. fv578 sets their maxInstances to 0
  [G578:objects]. What OM or the GATE does with such objects in a project
  sent to a 1.4.1 GATE is not stated → Z-539.
- The old Modbus object differs a lot from ModbusRTU (AccessRights, ValueType 1 number / 2 float / 3 bit,
  BitPosition, BitCount, Endianess 0-3 with other names, `OnChange` on every read, ErrorCode with -1)
  [MB2:features, M:7041-7120]; it is listed for history only.

## 10. Comparison with openClu's Modbus code

`lib/proto/modbus_rtu` (stage 23) and `src/plugins/rs485/` (stage 23/25) are openClu's Modbus RTU master for
plugin channels, not a GATE emulation. Points where the GATE sources matter:

- openClu sends each transaction with its own serial settings and its own timeout (`modbus_bus.h`, `Job`); the
  GATE does the same per object but the manual discourages mixed settings (4.1, Z-533).
- openClu queue is first-in first-out and keeps the standard 3.5-character gap (`modbus_bus.h`); the GATE order and
  the frame space are open (5.2, 5.4, Z-532).
- openClu codec decodes float 32/64 and refuses other float widths (`modbus_codec.h`); the GATE treats float 16/48
  as a configuration error that ends in emergency mode (6.1, Z-519).
- openClu's timeout is a plain millisecond value; the GATE may round to 25 ms (5.1, Z-531).

## 11. Question index

Status: **answered** = the sources settle it; **partly** = the main point is settled, details are open;
**open** = not stated, probe needed.

| # | Question | Status | Where | Backlog |
|---|---|---|---|---|
| 1 | ResponseTimeout unit | partly | 5.1 | Z-531 |
| 2 | RefreshInterval unit | partly | 5.1 | Z-531 |
| 3 | Order in which objects are polled | open | 5.2 | Z-532 |
| 4 | Priority of writes over polls | open | 5.2 | Z-532 |
| 5 | RefreshInterval 0 | answered | 5.2 | – |
| 6 | ReadValue with / without OnValueRead | answered | 5.3 | – |
| 7 | WriteValue with / without handlers | partly | 5.3 | Z-535 |
| 8 | ModbusMasterFrameSpace | partly | 5.4 | Z-532 |
| 9 | Retries | open | 5.2 | Z-532 |
| 10 | Serial parameters per object | partly | 4.1 | Z-533 |
| 11 | ErrorCode values | partly | 7.1 | Z-534 |
| 12 | When OnError fires | open | 7.2 | Z-534 |
| 13 | When OnValueChange fires | partly | 7.2 | Z-535 |
| 14 | When OnValueRead fires | answered | 7.2 | – |
| 15 | When OnValueWritten fires | partly | 7.2 | Z-535 |
| 16 | Value vs RawValue | partly | 6.4 | Z-536 |
| 17 | Divisor as a string | partly | 6.4 | Z-536 |
| 18 | Bit field | partly | 6.3 | Z-536 |
| 19 | Endianness | answered | 6.2 | – |
| 20 | DataType / DataWidth (float 16/48) | answered | 6.1 | – |
| 21 | IsValueValid | open | 6.5 | Z-534 |
| 22 | InputOutputCount for coils / discrete | partly | 4.2 | Z-536 |
| 23 | AlwaysWriteMultiple | answered | 4.2 | – |
| 24 | InitialValueAccess / InitialValue at start | partly | 6.6 | Z-537 |
| 25 | Slave RTU: shared port, address, map, Lua | partly | 8.1-8.3 | Z-538 |
| 26 | Client TCP: port, unit id, connections | partly | 8.4 | Z-538 |
| 27 | Server TCP: port, unit id, clients | partly | 8.4 | Z-538 |
| 28 | GATE CLU object, openClu can / cannot | answered | 2 | Z-539 (details) |
| 29 | GATE Timer v2 vs CLU Timer v1 | answered | 3 | – |
| 30 | Identity / discovery / config.txt | partly | 1.1-1.2 | Z-539 |
| 31 | Object limits and panel limit | answered (proposal) | 1.3 | Z-539 (decision) |

Totals: 9 answered, 17 partly, 5 open (31 questions).
