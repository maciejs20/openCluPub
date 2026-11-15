# CLU_GATE_MODBUS analysis

What the GATE MODBUS controller (hwType 0x12, hwVer 2, fwType 1, fwApiVer 0x578, firmware 1.4.1-2334) does, taken
from the published OM interface files and the Grenton user manual. The firmware images are encrypted and are not
analysed (Z-521). openClu's GATE mode (multi-board stages 28-31) is built from [modbus.md](modbus.md).

## Sources

OM XML files live outside the repository in
an OM 1.13.1 installation, `configuration/com.grenton.om/device-interfaces/`; the same rows,
flattened, are in `docs/non-free/clu-firmware/api/clu-api-full.csv`. The manual is
`docs/non-free/manual/grenton2-user-manual-en.md` (chapter XIV, lines 5790-7278; chapters XIII and XV only for the
CLU object and the Timer shared by every GATE). Both are not free texts: `modbus.md` paraphrases them and copies no
sentence or table.

| Tag | Source |
|---|---|
| `G578` | `clu_GATE_MODBUS_ft00000001_fv00000578_ht00000012_hv00000002.xml` (current) |
| `G3e8`, `G44c`, `G456` | the same file for fwApiVer 0x3e8, 0x44c, 0x456 (history) |
| `TMR2` | `object_gate_timer_v2.xml` (GATE Timer, class 6) |
| `RTU` | `object_modbus_rtu_v1.xml` (ModbusRTU, class 203) |
| `SCFG` | `object_modbus_config_v1.xml` (ModbusSlaveConfigRTU, class 202) |
| `SRTU` | `object_modbus_slave_rtu_v1.xml` (ModbusSlaveRTU, class 204) |
| `CLI` | `object_modbus_client_v1.xml` (ModbusClient, class 205) |
| `SRV` | `object_modbus_server_v1.xml` (ModbusServer, class 206) |
| `MB1`, `MB2` | `object_modbus_v1.xml`, `object_modbus_v2.xml` (Modbus, class 200, deprecated) |
| `MBV` | `object_modbus_val_v1.xml` (ModbusValue, class 201, deprecated) |
| `csv:N` | line N of `clu-api-full.csv` (used for the CLU Timer v1 rows) |
| `M:N` | line N of the user manual |

Our own CLU knowledge used for comparison: `docs/clu-firmware/reference/discovery-tfbus-wifi.md` (discovery,
`config.txt`), `docs/grenton.md` (F-xx facts), `lib/proto/modbus_rtu`, `src/plugins/rs485/`, `docs/odstepstwa.md`.

## How to read `modbus.md`

- A citation `[RTU:ResponseTimeout/6]` is the element `ResponseTimeout` with index 6 in the file tagged `RTU`
  (feature index; `setN` / `execN` = method of kind set / execute with index N; `evN` = event address N).
  `[G578:options]`, `[RTU:features]` name a whole XML section. `[M:5855]` is a manual line.
- A statement without *hypothesis* is what a source says. *Hypothesis* marks our reading. **Not stated** means
  neither source has it; the sentence names the backlog entry with the probe on a real GATE.
- Section 2 marks every element of the GATE CLU object as **can** or **cannot** for openClu; the **cannot** rows
  are the item list of the deviation "GATE identity: features openClu cannot have".
- Section 11 lists all 31 questions with their state: 9 answered, 17 partly, 5 open.

## Open questions (backlog, `docs/zaleglosci.md`)

All need a probe on a real CLU_GATE_MODBUS 1.4.1-2334 (a Modbus slave simulator on RS-485, a logic analyser or a
serial sniffer, a Modbus TCP client/server on the LAN, OM for configuration). Owner: operator.

| Entry | Topic |
|---|---|
| Z-531 | ResponseTimeout and RefreshInterval: 25 ms / 5 ms resolution, rounding, out-of-range values from Lua |
| Z-532 | Poll order, priority of writes, retries, ModbusMasterFrameSpace base and character length |
| Z-533 | ModbusRTU objects with different serial settings on one bus |
| Z-534 | ErrorCode details (CRC, -6, -7 on RTU), when OnError fires, IsValueValid, writes to read-only types |
| Z-535 | WriteValue blocking, wait limits, OnValueChange / OnValueRead / OnValueWritten on errors and at start |
| Z-536 | RawValue stage, Divisor string, bit-field writes and corrections, coil Value encoding, FC for wide writes |
| Z-537 | InitialValueAccess / InitialValue: time of the first read or write, events, repeats |
| Z-538 | Slave RTU and Server maps, unit ids, unmapped registers; Client / Server connection handling |
| Z-539 | Identity details (config.txt, FirmwareVersion, ResetReason, bus log texts, old objects) and panel limit |
