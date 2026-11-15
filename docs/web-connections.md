# Connection pages of the openClu web page (Moduły, Wtyczki, Płytka, 1-Wire)

Status: stages 1–5 built in 0.5.54–0.5.58 (Z-886), only built, board checks pending.  Target versions 0.5.54–0.5.58.
Decisions D1–D11: op. 2026-10-29 (the operator accepted every recommendation and the five-stage plan below).
Source of the review: the KC868-A2v3 on 0.5.53 (read-only GET answers, preview scenario `kc868-a2v3`), the web page
of `main` 0.5.53 and the design record `.interface-design/system.md`.  Mockup:
`.interface-design/mockups/connections-2026-10-29.html`.

## 1. Problems (0.5.53)

1. Two editors of one binding: an ESP32 pin is bound to a module port on „Moduły” (select at the port) and on
   „Wtyczki” („Podpięty do”); MQTT and Modbus only on „Moduły”, thermometers only in the hub table of „Moduły”.
2. Hidden order of steps: an output port lists no free pin until the pin mode is set to „wyjście cyfrowe” and saved on
   „Wtyczki”; an input port lists a pin that is off, the save passes and the input does not work.
3. A thermometer lives in four places: bus and pin on „Płytka”, sensor list and scan on „Wtyczki” › 1-Wire, the
   binding in the hub table of „Moduły”, the correction switch in „Ustawienia” › Grenton.
4. Two lists of the same pins: „Wtyczki” › ESP32 and „Płytka” › „Piny płytki – szczegóły”.
5. A wall of „— brak —” selects: 12 of 17 rows empty on IO_MODULE_DIN_8, 17 for a new module, two full selects per
   pin on a phone.
6. Port names differ from Object Manager: „dout0” next to `x1164473661_DOUT_01`.
7. The port count „podpięte 4 z 17” counts the supply voltage, which takes no source.
8. Jargon and noise: „Wtyczki”, „kanał”, „hub”, RW/RO at every port, „SN wg CLU”, the ESP32 plugin name field and
   „Wczytaj ponownie” in the header, long help paragraphs always open.
9. False alarm: every answering sensor marked „nie znaleziony w skanie” (firmware anomaly Z-885).
10. A new module has no serial number; the installer has to invent a unique one different from openClu's.
11. The „Wtyczka” link at a port opens „Wtyczki” at the top, not at the pin.
12. An empty „Funkcje pinów” pane on a board without pin functions.
13. After a save nothing repeats that Object Manager sees the change only after „Odśwież moduły”.

## 2. Target flows

- **A. Relay terminal → OM output.** „Moduły” → free port „DOUT 3” → dialog „Podłącz DOUT 3”: tab „Zaciski płytki”,
  „P7 pin 1 (FIO1) · GPIO4 · wolny” (one sentence under the list: the free terminal becomes a digital output) →
  save bar „1 zmiana: DOUT 3 ← P7 pin 1 (FIO1); FIO1 będzie wyjściem cyfrowym” → „Zapisz” → line „Zapisano.
  W Object Managerze kliknij „Odśwież moduły”.”
- **B. The same from the terminal.** „Źródła” › „Zaciski płytki” → row FIO1 → „Podłącz…” → the same dialog listing
  the free ports of the matching kind of every module.
- **C. New thermometer.** „Źródła” › „Termometry” → „Skanuj” → the new sensor on top with „Podepnij” (hub chosen
  automatically when there is one, a choice when more) → „Zapisz” → OM reminder.
- **D. More inputs.** „Moduły” → „Dodaj moduł” → type, name, serial number already suggested → free ports as a chip
  row → continue as A.

## 3. Structure

| Today | Target | Role |
|---|---|---|
| Moduły | Moduły | What Object Manager sees: modules, ports, where each port takes its signal. The only module list. |
| Wtyczki | Źródła sygnałów (menu „Źródła”, D1; `#plugins` stays an alias) with sections Zaciski płytki, Ekspandery, Termometry 1-Wire (D2), MQTT, Modbus | Hardware and signals: pin modes, options, sensors, MQTT/Modbus channels. |
| Płytka | Płytka, same scope; the pin strip links to the terminal row; the pin table folded (D6) | Hardware and buses. |
| Ustawienia › Grenton „Korekta wskazań” | moved to Termometry, a link stays in Ustawienia (D8) | – |

- One „Podłącz” dialog (native `<dialog>`) for both directions; it replaces the selects at the ports and the
  „Podpięty do” select of the ESP32 rows.
- The pin mode follows the port (D4): a free pin chosen for DOUT becomes „wyjście cyfrowe”, for DIN „wejście
  cyfrowe”; an analog pin is offered only where it fits.
- Taken items stay visible with their reason in the text („zajęty: DOUT 1 – stałe podpięcie płytki”).
- Ports named as in OM (D3): „DOUT 1”; the id (`dout0`) only in the title and the JSON.

## 4. Decisions (op. 2026-10-29)

| # | Decision |
|---|---|
| D1 | „Wtyczki” becomes „Źródła sygnałów” (menu „Źródła”); the address `#plugins` keeps working. |
| D2 | Thermometers are a section of that page (plus a quick-navigation chip), not a menu item. |
| D3 | Ports named as in Object Manager („DOUT 1”, not „dout0”). |
| D4 | Choosing a free pin for a port sets the pin's mode (one sentence in the dialog, described in the save bar). |
| D5 | A new module gets the first free serial number „openClu number + n” (n from 1; the board modules hold +1, +2), editable. |
| D6 | „Piny płytki – szczegóły” on „Płytka” is folded into „Możliwości pinów”. |
| D7 | The ESP32 plugin name field and „Wczytaj ponownie” move under „Ustawienia wtyczki” (the field stays in the API). |
| D8 | The thermometer correction switch moves to Termometry; „Ustawienia” keeps a link. |
| D9 | „Odepnij” of a thermometer asks first (its OM object disappears); „Odłącz” of a port does not (the object stays). |
| D10 | No „Dodaj podłączenie” wizard now; stages 2–4 remove the need. |
| D11 | No short terminal name field in the board plan now (the full connector text is shown). |

## 5. Compact layout rules

- One line per object (port, terminal, thermometer): rows of one table have one fixed height – 40 px with a mouse, a
  fixed three-line card on a phone (table from 640 px of container width); one text line per cell, long text ends
  with an ellipsis; no select inside a row (changes go through the row action and the dialog).
- Nothing empty: no disabled selects, no empty panes, no „— brak —” per row.  Empty = a chip row of free items or one
  folded line with the count.
- Long help behind „i” (the pattern of „Ustawienia”); a visible hint is at most one sentence.
- Value and state always visible (LED + word); a fault stays on „Przegląd” (`CLAUDE.md` §8).
- No new tokens.  New patterns when used: `button.chip` with a dashed rule for a free port, a 12 px lock icon for a
  board binding, `.opts` radio list in the dialog with the item state („wolny”, „zajęty: …”) and one sentence under
  it about the mode the terminal gets; the save bar describes the change in words.

## 6. Stages

| Stage | Version | Scope | State |
|---|---|---|---|
| 1. Quick fixes | 0.5.54 | Ports named as in OM (D3), no RW/RO, no voltage row (supply voltage in the module's fact line), port count without it; „nie znaleziony w skanie” only for a sensor that does not answer; „Wtyczka” opens the pin row (scroll and focus); empty „Funkcje pinów” hidden; serial number suggestion (D5); line after a save with „Odśwież moduły”; long help of the ESP32, 1-Wire and MQTT panes behind „i” | built, mock-checked (Z-886) |
| 2. „Podłącz” dialog | 0.5.55 | Shared `<dialog>` both ways; on „Moduły” a port line + a chip row of free ports instead of selects; on ESP32 rows text + „Podłącz…/Zmień”; automatic pin mode (D4) with two saves; the save bar describes the changes; module fields after „Edytuj” | built, mock-checked, only built (Z-886) |
| 3. Źródła › Zaciski | 0.5.56 | Page name (D1); one terminal table (ESP32, board IO, expanders), used on top, free folded; options in one line; plugin name hidden (D7); „Podłącz…” on MQTT and Modbus rows; off expander channels in the dialog | built, mock-checked, only built (Z-886) |
| 4. Termometry | 0.5.57 | One section: buses, scan, correction (D8), sensors with Podepnij/Odepnij (D9), hub choice when more than one; on „Moduły” a hub line with a link; the hub table leaves „Moduły” (a locked board keeps its read-only table) | built, mock-checked, only built (Z-886) |
| 5. Płytka | 0.5.58 | Pin strip cells link to the terminal row; pin table folded (D6) | built, mock-checked, only built (Z-886) |

Every stage: preview scenario `test/web/fixtures/kc868-a2v3/`, `platform/scripts/web/web_shots.py` before/after (390, 820,
1280 px; light, dark), `scripts/web/web_fixed_check.py`, gzip size before/after, `docs/testy.md` steps, CHANGELOG,
`.interface-design/system.md` for the patterns used, a `web-design-guidelines` audit of the changed parts.

## 7. API and data

- Stages 1–5 change no API route, field or stored format; everything comes from the existing GET answers
  (`/api/grenton/devices`, `/api/plugins/state`, `/api/plugins/config`, `/api/board/pins`,
  `/api/plugins/onewire/sensors`, `/api/grenton/ports`).  No settings migration.
- Binding with a mode change (stage 2) = two existing writes in this order: `PUT /api/plugins/config?id=esp32` (mode),
  then `PUT /api/grenton/devices` (binding, with `rev`), the order the „Wtyczki” save already uses.
- D8: `ow_calibration` unchanged; `POST /api/config` takes a partial body (`docs/api.md`), so the switch of Termometry
  sends only that field, with the tab's save bar.
- The firmware anomaly behind problem 9 is Z-885 (a rescan after an empty boot scan, 0.5.54).

## 8. Risks

- Two writes behind one „Zapisz” (stage 2): a network error between them leaves a configured but unbound pin –
  harmless, but the save bar has to show it.
- Flash size of the page: gzip of `web/` 156 080 B before stage 1 (stripped as embedded); every stage reports before
  and after.
- Moving the thermometer bindings to Termometry needs a hub choice per row on boards with several hubs.
- Locked boards (`locked`, KC868-A8) and LITE keep the read-only views (`scripts/web/web_fixed_check.py`).
- Habit: the old page name stays reachable through `#plugins`.
