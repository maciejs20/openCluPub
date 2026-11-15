# Design System – openClu web page

Since 0.13.0 (op. 2026-11-07, Z-935) the look of the page is the shared one of espPlatform: tokens, base element
rules, page shell (header, tab bar below 960 px, side navigation from 960 px, bottom sheet, session lock, hash
routing) and shared components are recorded in **`platform/web/design.md`** and implemented in
`platform/web/platform.css` and `platform/web/js/shell.js` (contract `platform/docs/contract.md` §12, design
`platform/docs/mobile-ui.md`). Dark is the default, light and auto are options. This file keeps only the patterns
of openClu's own pages that the shared record lacks; they live in `web/style.css`, read only the shared tokens and
hold no colour literal (`test/web/style_tokens`). The full history of the former light-first record is in git
(this file before 0.13.0).

## Sections (op. 2026-11-07)

| Section | Hash | Place | Shown | Session |
|---|---|---|---|---|
| Przegląd | `#status` | tab | always | no |
| Moduły | `#modules` | tab | feature `clu` | yes |
| Źródła | `#plugins` | tab | feature `clu` | yes |
| Ustawienia | `#settings` | tab | always | yes |
| Płytka | `#board` | Więcej | feature `clu` | yes |
| Ekran | `#screen` | Więcej | feature `display` | yes |
| Pamięć | `#memory` | Więcej | always | no |
| Serwis | `#system` | Więcej | always | yes |

A class without the CLU emulation (tfbus) shows Przegląd, Ustawienia and „Więcej”. The table is `OPENCLU_SECTIONS`
in `web/js/openclu_page.js`; `shown()` hides a section of an absent board feature (G1-G6).

## Session lock (one mode, op. 2026-11-07)

Change controls stay enabled; a tap inside `.needs-auth` without a session opens the shell's login sheet and runs
after the login. The settings form (`#cfg-form`, `#g-screen`) and the dynamic change controls carry `.needs-auth`;
`.everyday` marks controls that never ask (Wi-Fi scan, screen wake, the „i” disclosures). No „zaloguj się, aby
zmienić” hints, no disabled-with-reason controls.

## Header

The shell header holds openClu's brand mark (the screen lights amber while the panel is busy), the host with the
connection line (`.conn`: LED + „Łączenie…” / address, „Ponów teraz” after a lost connection) and the status pills
(network, OM, MQTT; from 960 px, compact from 960 to 1199 px: an ok pill shows only its LED, its text stays
for screen readers; off on the phone layout). On a narrow phone the version is hidden and the host line takes at most 35 %.

## Product patterns

- **Status LED and badges** (`.led`, `.chips li`, `.tag`): 8 px LED (ok green, warn amber, fault red with a ring, off
  grey); a badge differs by fill and weight, not only colour (ok = LED + quiet text, warn = amber wash, err = solid
  fault plate). A badge in a card head carries a short word (≤ 20 characters, e.g. „brak czujników”) and the full
  sentence goes into the card body; the head wraps (`flex-wrap`) so the badge never pushes the switch out at 360 px
  (0.14.8). `.tag.restart` „po restarcie” marks a setting that applies after a restart.
- **Overview** („Przegląd”): the state block (`.ov-state`, 4 px LED edge, the headline is the focal point) leads; the
  attention groups follow (`.attention`, faults first, fault rows with the fault wash and edge); quick navigation chips
  (`.jump`) with live counts scroll to a panel without touching the address.
- **Settings groups** (`fieldset.group`, `.srow`): one housing per group, label and one-line hint left, the control
  right at the group's control width (`--ctl-w` component variable, 19 rem default); a group with unsaved changes has
  a signal dot in the outline (`.toc`). openClu's own save bar keeps counts and the changed field names until stage 7
  moves it to the shared `.savebar`.
- **Module rows** („Moduły”, `details.mrow`): one module = one dense row (name, type and „SN …” as mono `.sym`,
  „podpięte N z M”); unfolds into the fact line (`.mfacts`), the fields and the port rows (`.prow`: port as OM names it,
  live value `.pval`, OM tree name, range, binding). Ports without a source are dashed chips (`.pfree`, `button.chip`,
  28 px, 44 px hit area on touch). The hub table „Czujniki 1-Wire” of a locked board follows the MQTT row pattern.
- **Moduł wbudowany** (`modules_fixed.js`, `.mfixed`, op. 2026-11-09, Z-936): a built-in module of a locked set
  (KC868-A8 both, KC868-A2v3 the first) is a read-only row: name mono, `.tag` „wbudowany” with the lock icon,
  „<type> · SN …”, „N porty płytki”; unfolded, the note block `.mfixed` comes first (one housing on `--well`, 3 px
  `--signal` edge, no new colour): heading „Moduł wbudowany płytki”, the reason, on an open set the call to add a
  module with a secondary „Dodaj moduł” (`.needs-auth`, 44 px on touch, full width below 560 px, inline at the end of
  the note above), on a closed set the closed-set sentence; then only the bound port rows and one muted line counting
  the unbound ports. The „Podłącz” dialog never lists their ports and ends with a line linking to „Moduły”.
- **Terminal and channel tables** („Źródła”, `.tlines`, `.tline`, `.pline`, `.mq-row`): one fixed-height line per
  terminal or channel (40 px from a 640 px container, a stacked card below), no control except the row action; an
  expander is a group line; free terminals fold into one `details`. The „Podłącz” dialog (`dialog.conn-dlg`) is a
  bottom sheet below 560 px.
- **Pin strip** („Płytka”, `.strip`): one cell per GPIO in order (number in mono, legend, state word for screen
  readers); free, used (signal wash and edge), reserved (dashed), warn and conflict (solid fault). Capacity rows
  (`.cap`): name, „31 z 40”, the 6 px meter (warn from 85 %, fault at 100 %), foot.
- **SmartPanel preview** (`.screen`, `.device`): the real panel image on a canvas inside a console-coloured bezel
  (`--console`, dark in both themes) with a 5:3 glass; a note covers the glass when there is no image; touch on the
  canvas only with a session.

## Decisions

- op. 2026-11-07: the shared espPlatform look replaces the light-first „installation plate” record; dark default with
  light and auto; phone tab bar Przegląd, Moduły, Źródła, Ustawienia + „Więcej” (Płytka, SmartPanel, Pamięć, Serwis);
  session lock in one mode (tap opens the login sheet).
- op. 2026-11-07 (GUI audit, 0.13.1): section „SmartPanel” is „Ekran” in both views (SmartPanel stays the mode name);
  page heads have no eyebrow, the h1 is the navigation label; overview jump chips carry the heading of the pane they
  scroll to („Sterownik”, „RAM i PSRAM”, „Stan źródeł”, „Sprzęt i zadania”), never a section name; panes that
  summarise a section end with a „Szczegóły … →” link; every save bar button reads „Zapisz zmiany”; module rows stay
  `details` rows, on the phone layout the summary is at least 52 px and one row is open at a time; header pills from
  960 px (compact to 1199 px); „Pamięć” → „Zasoby” on the desktop waits for a per-view label in the espPlatform
  shell.
- op. 2026-11-09 (Z-936): built-in board modules are locked per module, not per page: on an open set (KC868-A2v3) the
  user's modules after the built-in one stay editable; the explanation („Moduł wbudowany płytki”) is the focal point
  of the opened built-in row, before the ports; empty ports are counted, not drawn.
