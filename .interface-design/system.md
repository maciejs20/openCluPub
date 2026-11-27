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
| Moduły | `#modules` | tab | feature `clu`, not `gate_alarm` | yes |
| Źródła | `#plugins` | tab | feature `clu`, not `gate_alarm` | yes |
| Ustawienia | `#settings` | tab | always | yes |
| Płytka | `#board` | Więcej | feature `clu` | yes |
| Alarm | `#alarm` | Więcej | feature `gate_alarm` (1.20.0; the shell takes four tab entries) | yes |
| Powiadomienia | `#notify` | Więcej | feature `notify` (1.24.0; shared espPlatform page, not on LITE) | yes |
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

The shell header holds openClu's brand logo (the green cluBridge icon `web/clu.ico`, 42 px, 32 px below 560 px), the host with the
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

- **Powiadomienia** (1.24.0): the cards come from the shared espPlatform page (`notify_view.js`,
  `notify_page.js`); openClu adds only the page head and the field help (`notify_help.js`): an "i" button after the
  label or heading toggles a `.notify-more` block with the `.more` left rule. Notifier warnings reach the overview as
  one `warn` attention item with a link to the page and as the nav badge from `/api/status` `notifyWarnings`.
- **Alarm** (`gate_alarm.js`, 1.20.0): the connection pane is a `.facts` list (State with its reason, LastError
  with its meaning, hub, times as „… temu”) with one counter line; zones, scenes, inputs, outputs and problems reuse
  the `.pin-tbl` table (Nr as the row head in mono, the number the installer copies into OM); a missing entry is a
  warn badge „brakuje” with a quiet „Zapomnij” (`.needs-auth`). The page head carries the OM hint and the line of
  enabled controls. No new colour or token.

## AI slop: definition and checklist (op. 2026-11-21)

Slop is what lands on the page by default instead of being decided for the installer at the wall or during
commissioning: words, shapes or colour that tell nothing new about the state of the device, or that contradict the
page's own vocabulary and tokens. A healthy device should read quiet, a fault should lead, and every sentence should
carry a fact the user needs. The checklist below is applied to every page change (`web/`); a finding in the shared
shell (`platform/`) goes to espPlatform as a request, a removal of an element goes to the operator.

Copy:

- C1 Table-of-contents sentence: a page lead or group description that only lists the titles of what follows.
- C2 Mechanics narration: text explaining how the page works (save bar, „i” buttons) that the control already shows.
- C3 Duplicated help: a hint and its „i” text, or two places of one view, say the same sentence; or contradict.
- C4 Overlong helper: a row hint above one line, a group description above one sentence; details go behind „i”.
- C5 Stale reference: a button, page or state named in a text that the page does not have (the save button reads
  „Zapisz” since the shared save bar, espPlatform 0.10.2).
- C6 Vocabulary drift: two words for one thing. One set: openClu (never „panel”), 1-Wire (never „OW”), dziennik
  (never „log”), a section is a page referred to as „na stronie „Płytka””, a place inside it as „Ustawienia” › „CLU”;
  status words działa / nie działa / nie wystartowała / wyłączona, no slang („wstał”); no English leftovers.
- C7 Case and punctuation drift: sentence case for labels and column heads, a sentence ends with a period, ranges
  with an en dash, Polish quotes „…”.
- C8 Numbers: unit with every number (non-breaking space), `pl-PL` grouping (3600, 86 400), the minus sign „−” for
  negative values (−50 dBm), tabular figures for live values.
- C9 Placeholder leftover: a static text the script replaces that shows a sample value while the field is empty.
- C10 Question or chatty label (a column „Podpięty?”), hedging where the device knows the fact.

Visual:

- V1 Decoration without meaning: gradient, glow, blur (glass), resting shadow, colour that marks no state or action.
- V2 One housing for everything: card in card, cards with nothing to say, a coloured edge on a healthy block, a wall
  of identical green state chips where nothing leads.
- V3 Values outside the tokens: radius, size or weight literals where a token exists (999 px pills, 11 px text).
- V4 Spaced capitals and heavy weights used as decoration.
- V5 Ornamental icons or emoji, one icon for two meanings.
- V6 One word repeated as title, eyebrow and jump chip of one view.
- V7 Dead, duplicated or generic controls (a button reading „OK” where the action has a name).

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
- op. 2026-11-21 (slop audit): openClu's own column heads, legends and strip cell words read `--th-case`, its tags
  and pills `--r-tag`, the sticky settings outline `--head-blur` (espPlatform 0.36.0 tokens), each with the present
  value as fallback, so nothing changes on espPlatform 0.23.1 and the calm look, once the operator opts in, reaches
  the product's own rules too; the pin filter chips use `--r-chip` instead of 999 px, the strip cell words
  `--fs-legend` instead of 11 px. Copy follows checklist C1-C10 above; section references, status words and number
  formats as listed in C6 and C8.
- op. 2026-11-21: C1 table-of-contents sentences are removed: the page leads of „Płytka”, „Serwis” and „Ekran” and
  the group descriptions of Sieć, Zasilanie and Tryb ekranu; a page head may be the h1 alone, a group may start with
  its first row.
- op. 2026-11-21: overview state groups (CLU chips, „Stan źródeł”, „Sprzęt i zadania”) fold the ok chips into one
  summary line per area („Wszystkie 15 źródeł działa”, Polish plural forms; switched-off items counted apart as
  „wyłączone: N”, never as working). Warn and bad chips are never folded: they stay visible and lead, bad first, and
  the summary then counts only the rest („9 elementów CLU działa”). The folded chips stay reachable in a native
  `details.states-more` („Pokaż listę”) right under the list. The plan is the pure `stateGroupPlan()` of
  `web/js/status.js` (page test `test/web/state_groups`); the TF-Bus card keeps its two chips.
- op. 2026-11-21 (accepted exception): the screen preview keeps the viewer line „Klikanie w podgląd wymaga
  zalogowania.” (`index.html`, `.touch-hint[data-auth-only="viewer"]`) although the session lock has no „log in to
  change” hints: a tap on the canvas sends a touch to the device, so the line says why nothing happens. Audits do not
  flag it.
- 2026-11-21 (merge of espPlatform 0.36.0): the page sets `data-look="calm"`, so the `--th-case`, `--r-tag` and
  `--head-blur` reads of the slop audit now take the calm values; the calm rule for the settings outline only makes
  its fill opaque.
- op. 2026-11-21: the board plate has no legend; its jump chip on „Płytka” reads „Wariant” (the plate shows the board,
  its variant, image, chip and memory), so „Płytka” is no longer h1, chip and eyebrow at once.
- op. 2026-11-21: a secret field says „Bez zmian…” once, as its placeholder; the row hint does not repeat it.
- op. 2026-11-21: no protocol or build-tree names in labels: the CLU card row is „Ostatnie nadanie adresu przez OM”
  (result of the last address OM assigned, `om_ip_result`), the firmware drop line is the shared „Plik firmware (.bin)
  tego urządzenia”.
- op. 2026-11-26: the header brand mark is the cluBridge icon recoloured green (`web/clu.ico`, PNG in an ICO
  container, the embedded type espPlatform serves), like espCluBridge's header; the drawn screen mark and its amber
  busy state are gone; the favicon is unchanged.
- op. 2026-11-26 (1.29.0, after the KC868-A2v3 test): „Sprzęt i zadania” is an always-open list (faults first, no
  summary line, no „Pokaż listę”); the other state groups keep their fold. Module cards show no supply voltage; a
  built-in module has one fact line „Moduł wbudowany, bez możliwości modyfikacji.” and no add hint (the add button
  is in the page header); „Edytuj nazwę i numer” of a user module is a link on the row's header bar, its click
  never folds the row. The CLU section is „Widoczność sterownika w Object Manager” without a subtitle. The CLU
  serial number has a „Ustaw sam z MAC” switch (the switch pattern of „Sieć otwarta”) that greys the field. Duration
  hints show one unit. No TLS controls on the page; a stored `mqtts://` address gets a warning hint under the
  address field. Removed as noise: the sleep-inhibit sentence, the port refresh line, the restart tag of „Łącze
  sieciowe”, the CPU clock hint.
- op. 2026-11-26 (1.30.0): the settings groups are real sub-tabs (the platform `.chips` row, WAI-ARIA tabs, address
  `#settings/<group>`), one group shown at a time inside the one form; the changed-group dot sits on the tab; the
  sticky anchor chips and their scroll-spy are gone. The CLU serial number is one field with the segmented choice
  „Z adresu MAC” | „Własny” (the `.seg` pattern of „Łącze sieciowe”); the MAC number is plain text, the input exists
  only in „Własny” mode.
