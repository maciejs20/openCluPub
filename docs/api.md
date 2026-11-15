# API HTTP openClu

Adres: `http://<ip>/` (no mDNS since 0.3.12; the hostname is the DHCP name). W trybie konfiguracji (AP
„openClu-XXXX”, 0.12.0; before „Panel-XXXX”) – `http://192.168.4.1/`.

**Portal konfiguracyjny (tryb AP):** DHCP podaje adres strony (opcja 114, RFC 8910), a DNS
openClu odpowiada adresem AP na każde pytanie. Zapytanie `GET` o zasób, które przyszło przez AP (adres
lokalny połączenia = adres AP; od 0.9.12), z nagłówkiem `Host` innym niż adres AP, adres w sieci klienta,
`<hostname>`, `<hostname>.local` i nazwa nadana przez startupPortal (np. sondy
`generate_204`, `hotspot-detect.html`, `connecttest.txt`) dostaje `302` na `http://<adres AP>/`
– system po podłączeniu do AP sam otwiera stronę panelu. Zapytanie z sieci domowej nie jest przekierowywane,
także gdy AP jeszcze działa. Poza trybem AP przekierowań nie ma.

AP konfiguracyjny startuje, gdy nie ma ustawionej sieci albo openClu nie ma połączenia z siecią
klienta przez 5 min (od startu, zmiany ustawień albo utraty sieci); klient nadal próbuje
się łączyć w tle (wstrzymane, gdy ktoś jest podłączony do AP).
On openClu with a screen and `screen_mode` `smartpanel`, the screen switches to the service view after 60 s without
the uplink (`cfg::kNoNetworkServiceViewMs`, 0.3.6) or at once when the AP runs, or after a 10 s touch hold started within 20 s of the start (0.3.21): the Wi-Fi card shows the missing
network, when the AP starts, and then the AP name, „otwarta” (the AP has no password since 0.9.14), and the page address. The
screen wakes once on that switch; the SmartPanel view returns as soon as the uplink has an address.

**Authentication (0.11.0, Z-915; shared espPlatform login v0.9.30, contract section 4.1):** one admin, the password
only (no user name). `POST /api/login {"password"}` sets the session cookie `panelSession` (`Path=/; Max-Age=345600;
HttpOnly; SameSite=Strict`); sessions live in RAM with a key drawn at every start, so a restart ends them. Every
state-changing request needs the header `X-Requested-With: fetch` (CSRF check, also for scripts and curl; a present
`Origin` must name the Host and a present `Sec-Fetch-Site` must be `same-origin` or `none`), else
`403 {"error": "zapytanie z innej strony odrzucone"}`. Every 🔒 request also needs a valid session, else
`401 {"error": "wymagane logowanie"}`. Reading needs no session. HTTP Basic is gone (0.11.0): a script logs in first,
keeps the cookie and sends the header (example in section OTA; `platform/scripts/flash/*` do it with `--password` or
`OPENCLU_ADMIN_PASSWORD`).
**Setup gate:** before the first password every `/api/` route except `GET /api/auth`, `POST /api/setup`, `/health/*`
and the page files answers `401 {"error": "najpierw ustaw hasło administratora"}`; the first screen of the page sets
the password (`POST /api/setup`). While the stored password cannot be read (also while a clear password of firmware up
to 0.10.x waits for its migration to a hash at start) they answer `503 {"error": "zapisane hasło jest nieczytelne,
spróbuj ponownie"}` – never the setup state. Password rule: at least 8 characters, a digit and a special character
(400, `field: password`). Stored only as a PBKDF2-HMAC-SHA256 hash (10 000 iterations, 16-byte salt) in the settings
record (`admin_hash`); a clear password stored by an older firmware is hashed once at the first start of 0.11.0 without
the rule check, so it keeps working.
**Lockout:** 5 wrong passwords from one source IPv4 lock its logins for 5 minutes
(`429 {"error": "za dużo prób, spróbuj za kilka minut"}`, `web.auth_locked`), logged once per lockout; 8 sources are
remembered. Since 0.14.9 (shared platform 0.10.5, R03-01) a locked source is never forgotten before its lockout ends,
and once all 8 slots are locked every further source shares one lockout counter, so rotating addresses does not
bypass it. Refusals are logged at most once a minute per kind (`auth: <kind> <uri> (n)`).
A missing password is reported in `/health/ready` and on the page.
Since 0.10.3 (shared platform 0.9.26, DNS rebinding) every request on every route, page file and the status
WebSocket, with or without a password, must name openClu by one of its own names (its uplink or link IP address,
the AP address, the hostname or `<hostname>.local`, plus the startupPortal vhost); a foreign Host gets
`403 {"error": "nieznana nazwa urządzenia w adresie"}` (on the configuration AP a redirect to the setup page; the
WebSocket is closed). `/health/*` is exempt (startupPortal probes). Error replies of the web server itself (unknown
route, timeout, headers too large) carry the security headers too.
Exception to "reading needs no password" (0.3.43, operator 2026-10-17): `GET /api/config` returns the Grenton Secret
Key (`clu_pass`) only with a session; otherwise only `clu_pass_set`.
**Reply headers (0.9.1, espPlatform v0.9.1):** every reply of the shared code carries `X-Content-Type-Options: nosniff`:
JSON replies (`/api/*` built with the JSON reply functions, also errors and the fixed 500), redirects, page files (200 and
304) and the core dump download. JSON replies also carry `X-Frame-Options: DENY`. Bodies, status codes and the other headers
are unchanged. Since 0.10.4 openClu's own raw replies carry both as well: the screen frames `/api/screen*` (200 and 304)
(Z-933). Since 0.9.12 (espPlatform v0.9.14) the redirects and the core dump download also carry
`X-Frame-Options: DENY`.

Since 0.3.43 every page file is sent with `X-Frame-Options: DENY` and `Content-Security-Policy: frame-ancestors
'none'`, so another site cannot show the page in a frame.

**Błędy:** zawsze JSON `{"error": "opis", "field": "pole"}` (`field` opcjonalne) z kodem
400/401/403/404/409/411/413/500/503.

**Request bodies (0.5.36, Z-861):** a JSON body is read into a buffer of its declared `Content-Length` (not the route
limit); an empty body gets `400` „niepoprawny JSON” before anything is allocated.  Every body must arrive within
10 s plus its size at 1 KB/s (`cfg::kHttpBodyDeadlineBaseMs`, `cfg::kHttpBodyMinBytesPerS`; a 6 KB body: 16 s), and
since 0.9.4 (Z-236) a body that stops arriving ends about 5 s after its last data, one receive timeout, before the
request watchdog; either way it gets `400` „przekroczony czas odbioru danych”, so one slow client cannot hold the web
server.

**Streamed JSON replies (0.5.4, Z-743):** a JSON reply is written through a chunk buffer of the board spec
(`http_chunk_bytes`: 1 024 B on the KC868-A8, 4 096 B on the S3 boards).  A reply that fits in one chunk goes out as
before with `Content-Length`; a longer one as `Transfer-Encoding: chunked`, one chunk at a time, so openClu never
holds its whole text.  `/api/status`, `/api/memory`, `/api/clu/devices`, `/api/plugins/state`, `/api/board/pins`,
`/api/plugins/onewire/sensors` and `/api/config/backup` are also built a section (or a list element) at a time; the
bytes are those of the whole document built before 0.5.4 (native test on the 0.5.3 replies of the KC868-A8, remote
row LITE-15.1).  A reply that runs out of memory before its first chunk answers `500` as before
(`{"error":"za mało pamięci na odpowiedź"}`, counted in `/api/status` `web.json_overflow`); one that fails after a
chunk is cut: the connection closes without the final chunk (also counted).

Names since 0.10.0 (op. 2026-11-05, Z-931; MINOR, the old names are gone): routes `/api/grenton/*` → `/api/clu/*`,
`/api/status` section and `/health/ready` check `grenton` → `clu`, settings `grenton_sn`, `grenton_pass`,
`grenton_pass_set`, `grenton_identity` → `clu_sn`, `clu_pass`, `clu_pass_set`, `clu_identity`, address mode `grenton` →
`clu`, task name `grenton` → `clu`, socket services `grenton_udp`/`grenton_tcp` → `clu_udp`/`clu_tcp`, safe-mode part
`grenton` → `clu`.  A stored record and a backup with the old setting names are renamed on load and on
`POST /api/config`.

**Everyday operation (no login, `web-auth.md` §Model; op. 2026-11-06, W-07):** exactly these state-changing routes
work without a session, still behind the CSRF check (`X-Requested-With: fetch`); every other state-changing route needs a login:

- `POST /api/screen/wake` – wakes the screen like a touch (op. 2026-10-13);
- `POST /api/wifi/scan` – asks for a new Wi-Fi scan (Z-919, op. 2026-11-05).

`POST /api/power` (`wake`, `screen_off`, `deep_sleep`) stays behind the login.

**Reads behind the login (op. 2026-11-06, W-09):** `GET /api/coredump` (raw RAM image, may hold secrets) needs
a session although it only reads; every other `GET`
route is open.

| Metoda | Ścieżka | Opis |
|---|---|---|
| GET | `/` | strona WWW (gzip, ETag, `Cache-Control: no-cache`); CSS and JS references carry `?v=<hash>` (0.9.5) |
| GET | `/api/status` | pełny stan openClu, w tym `clu` (diagnostyka modułu) i `display` (ekran) |
| GET | `/api/screen` | obraz, który ekran openClu pokazuje teraz (piksele spakowane kodem długości serii, ETag); wakes a sleeping screen first (0.1.267); without a login the Secret Key line of the service screen is painted black (0.9.22, Z-916) |
| POST | `/api/screen/wake` | wakes the screen like a touch (no login, operator decision 2026-10-13); `{"result", "state", "frame"}` |
| POST 🔒 | `/api/screen/touch` | touch gesture drawn on the preview, replayed by openClu as a touch (0.1.277); `{"points", "duration_ms"}` |

| GET | `/api/memory` | memory page: SRAM and PSRAM heaps with their named blocks, XIP copy, flash partitions, NVS (0.1.264) |
| GET | `/api/memory/heap?from=<address>` | 0.5.4 (Z-742): one page of the used internal heap blocks from an address on |
| GET | `/api/auth` | 0.11.0 (shared login): `{"passwordSet": bool, "loggedIn": bool}`; `loggedIn` = the request carries a valid session cookie |
| POST | `/api/setup` | 0.11.0: `{"password"}` – only while no password is set (else `409`); sets the password and logs in (cookie); rule refusal `400` `field: password` |
| POST | `/api/login` | 0.11.0: `{"password"}` → `200` + session cookie; wrong password `401`, lockout `429` |
| POST | `/api/logout` | 0.11.0: ends this session on openClu |
| POST 🔒 | `/api/password` | 0.11.0: `{"current", "password"}` – ends every session and starts a new one (cookie); wrong current password `400` `field: current` |
| GET | `/api/config` | settings without passwords (`wifi_pass_set`, `admin_pass_set`, `clu_pass_set`, `mqtt_pass_set`, `portal_token_set` in a private build with the portal); `clu_pass` only with a session (0.3.43); `limits.config_body` = largest POST body (0.3.43) |
| POST 🔒 | `/api/config` | częściowa zmiana ustawień (JSON) albo przywrócenie kopii; a password field outside a backup → `400` `field: admin_pass` (0.11.0) |
| GET 🔒 | `/api/config/backup` | kopia ustawień z sekretami (hasło administratora tylko jako skrót `admin_hash`, 0.11.0) i plikami wtyczek (plik `openclu-config.json` since 0.12.0, before `panel-config.json`; the restore accepts any file name) |
| POST 🔒 | `/api/config/reset` | ustawienia fabryczne + restart |
| GET | `/api/wifi/scan` | dostępne sieci Wi-Fi z ostatniego skanu (jedna pozycja na SSID); only on a board with Wi-Fi (op. 2026-10-23) |
| POST | `/api/wifi/scan[?refresh=1]` | zleca skan sieci Wi-Fi (everyday operation: no session, CSRF header); odpowiedź jak `GET` |
| POST 🔒 | `/api/power` | `{"action": "screen_off" \| "wake" \| "deep_sleep"}` |
| POST 🔒 | `/api/reboot` | restart po wysłaniu odpowiedzi (also in Rescue of the crash escalation: the user's reboot is never refused) |
| POST 🔒 | `/api/clu/restart` | przeładowanie skryptów Lua modułu Grenton |
| POST 🔒 | `/api/clu/forget` | zapomnienie projektu Grenton (klucz, pliki, Storage, adres z OM) |
| POST 🔒 | `/api/clu/storage/release` | 0.5.43: release of blocked Storage saves (body `{}` or `{"overwrite": true}`) |
| GET | `/api/clu/devices` | moduły TF-Bus i katalog typów |
| GET | `/api/clu/ports` | bieżący stan portów modułów (0.5.13) |
| PUT 🔒 | `/api/clu/devices` | wymiana listy modułów |
| GET | `/api/board/pins` | tabela pinów płytki, funkcje płytki z trybem, stan pliku konfiguracji |
| PUT 🔒 | `/api/board/pins` | zapis trybów funkcji płytki + restart po udanym zapisie |
| GET | `/api/board/i2c` | wynik ostatniego skanu magistrali I2C płytki |
| POST 🔒 | `/api/board/i2c/scan` | żądanie ponownego skanu I2C |
| GET | `/api/plugins` | built-in plugins (ESP32, MQTT, 1-Wire, Modbus on a board with it), plugin files with a problem, types |
| GET | `/api/plugins/config?id=esp32` | konfiguracja wtyczki z opisem pól (`FieldSpec`) |
| PUT 🔒 | `/api/plugins/config?id=esp32` | zapis konfiguracji wtyczki (działa bez restartu) |
| GET | `/api/plugins/state` | kanały wtyczki ESP32 z wartościami i nieprawidłowości podpięć; RS485 buses (`rs485[]`, 0.2.53) |
| PUT 🔒 | `/api/board/buses` | RS485, own I2C and expander lists of the board (applied without a restart) |
| POST 🔒 | `/api/plugins/onewire/scan` | 1-Wire bus scan request |
| GET | `/api/plugins/onewire/sensors` | 1-Wire sensors found on the buses, with the board `limits` |
| GET | `/api/plugins/onewire/check?id=<rom>` | check of one 1-Wire sensor ROM |
| GET | `/api/plugins/onewire/calibration` | 0.5.7: 1-Wire thermometer correction – switch state, table and ranges |
| PUT 🔒 | `/api/plugins/onewire/calibration` | 0.5.7: new correction table (`/plugins/onewire-cal.json`) |
| PUT 🔒 | `/api/plugins/mqtt/ca` | MQTT broker CA certificate (only on a board with `mqtt_tls`) |
| POST 🔒 | `/api/plugins/mqtt/listen` | 0.3.31: start or stop the listen session of the MQTT field picker |
| GET | `/api/logs?since=<id>` | dziennik przyrostowo; since 0.14.12 (espPlatform 0.12.0, `platform/docs/contract.md` 7.3) the reply also has `epoch` (Unix time now, 0 while the clock is not set) and `uptime_ms` (the entries' `t` base at the start of second `epoch`), and the log view shows each entry's date and time |
| POST 🔒 | `/api/time/sync` | 0.14.12: shared espPlatform route (0.12.0) asking SNTP for the time at once; not registered in openClu, which has no time card on its page (404 here) |
| POST 🔒 | `/api/selftest` | autotest |
| POST 🔒 | `/api/ota[?force=1]` | aktualizacja firmware (ciało = `firmware.bin`); only on a variant with OTA (0.2.35) |
| POST 🔒 | `/api/ota/assets` | assets partition upload (body = `assets.bin`, 0.3.26); only on a variant with OTA and the `assets` feature |
| GET 🔒 | `/api/coredump` | zrzut pamięci (surowy obraz) |
| DELETE 🔒 | `/api/coredump` | usunięcie zrzutu |
| GET | `/api/tfbus` | 0.5.20, tfbus image only: full status of the TF-Bus module (module, UART, link, counters, latency, guard, last frame, anomalies) |
| POST 🔒 | `/api/tfbus/reset_guard` | 0.5.20, tfbus image only: clears a tripped transmit guard (A-119) |
| GET | `/api/ws` | 0.9.7, boards with the `ws_push` feature only: WebSocket push of the `/api/status` document (section „WebSocket status push”) |
| GET | `/health/live` | `200 {"status":"ok"}`, no login and no data in the body (0.5.23: `version` removed; the startupPortal health probe) |
| GET | `/health/ready` | `200 ready/degraded` albo `503 not-ready` + `reason` |

Routes that depend on the board (`web/routes.h`, counted constexpr, `static_assert` keeps `kHttpUriSpare` of the `kHttpMaxUriHandlers` URI slots free):
the three `/api/screen*` routes only with the display feature (0.2.33), `/api/ota` only on a variant with OTA
(0.2.35), `POST /api/ota/assets` only on a variant with OTA and the `assets` feature (`board.features`, 0.3.26),
`PUT /api/plugins/mqtt/ca` only with `mqtt_tls` (`POST /api/plugins/mqtt/listen` on every board, 0.3.31), the two
`/api/tfbus*` routes only in the tfbus image (`board.features` `tfbus_slave`, 0.5.20), `GET /api/ws` only with the
`ws_push` feature (full and tfbus images, 0.9.7; those boards have 53 URI slots, the others 52). Without
them a path answers 404 like any unknown path.
Route count at 0.2.57 (including `GET /*`): Waveshare 39, DevKitC 36; 0.3.26:
Waveshare 40; 0.5.7: Waveshare 44 (GET and PUT `/api/plugins/onewire/calibration`); 0.5.10: the KC868-A8 has OTA
slots (`board.ota` true, `fs_bytes` 131072), so it registers `POST /api/ota` too.

## Ustawienia (`/api/config`)

Field groups of a board feature (0.5.19, operator 2026-10-23, G6 refined): the Grenton fields (`clu_sn`,
`clu_identity`, `clu_pass` / `clu_pass_set`) exist only in an image with the CLU emulation (`board.features`
`clu`), the MQTT fields (`mqtt_*`, `mqtt_pass` / `mqtt_pass_set`) only with `mqtt`, the TF-Bus module fields
(`tfbus_module`, `tfbus_sn`, `tfbus_baud`, 0.5.20; `tfbus_temp_c`, `tfbus_light`, 0.5.21) only with `tfbus_slave`.
An image without the feature leaves the keys out of `GET /api/config`, the backup and the stored record and ignores
them in a `POST /api/config` (also in a restored backup of another image); the page hides their rows.

| Pole | Typ | Zakres / format |
|---|---|---|
| `hostname` | string | 1–32 znaki, litery/cyfry/`-`; factory `openclu` (0.12.0; before `panel`). A stored name equal to `panel` or starting with `panel-` (any case) is renamed `openclu…` at the first start of 0.12.0 and saved at once (Z-934); a name merely starting with `panel` (e.g. `panelka`) or whose new form would exceed 32 characters stays |
| `wifi_ssid` | string | ≤ 32 znaki; puste = tylko AP |
| `wifi_pass` | string | puste (otwarta), 8–63 znaki albo 64 hex; brak pola = bez zmian |
| `net_uplink` | string | `auto` \| `eth` \| `wifi`: the uplink (the interface that carries openClu). `auto` = Ethernet when its link comes within 5 s of boot, else Wi-Fi, decided once at boot. Default `eth` on a board with Ethernet, `wifi` otherwise. Checked against the board's `board.net.uplinks`: error „niedostępne na tej płytce”. At 0.2.57 no board offers both links (`net_offer`: Wi-Fi only without Ethernet), so `auto` is always refused; the `auto` branch is kept for a future board with both (the KC868-A2v3 is Ethernet only,
operator 2026-10-23). A change restarts openClu (`restart: net_uplink`) |
| `ap_mode` | string | `fallback` \| `service` \| `off`: `fallback` = configuration AP after 5 min without the uplink (at once without a Wi-Fi network); `service` (Ethernet boards) = service mode only at boot with factory settings and no Ethernet address 60 s after start (AP on, Grenton, plugins and MQTT not started); `off` = no AP. With `fallback` or `service` the service screen (no uplink) also has a button „Uruchom punkt dostępowy” that starts the configuration AP at once; it goes off 120 s after the uplink came back like the fallback AP. The configuration AP is open (no password, 0.9.14, op. 2026-11-02); with `fallback` and no admin password set it runs at once and stays on, also while the uplink is up, and goes off 120 s after both the admin password is set and the uplink is up, since 0.14.9 (shared platform 0.10.5, R02-06) also while a client is associated (`cfg::kApShutdownGraceMs`). Default `service` on a board with Ethernet, `fallback` otherwise. Checked against `board.net.ap_modes` („niedostępne na tej płytce”). A change restarts the panel |
| `ip_mode` | string | `clu` \| `static` (default `clu`, label „CLU (adres z Object Managera)” / „Stały”). `clu` = DHCP until OM sets an address (`req_set_clu_ip`), then that address (`om_ip_*`). The OM address is cleared (back to DHCP) on a Wi-Fi network change, on `POST /api/clu/forget` and on a settings erase. The removed value `dhcp` (stored before 0.3.24 or posted) is taken as `clu` with the OM address cleared |
| `ip_addr` | string | adres IPv4 przy `static`; puste przy `clu` |
| `ip_mask` | string | ciągła maska IPv4 (np. `255.255.255.0`) przy `static`; puste przy pozostałych |
| `ip_gw` | string | brama domyślna IPv4 (opcjonalna przy `static`) |
| `ip_dns1`, `ip_dns2` | string | serwery DNS IPv4 (opcjonalne przy `static`) |
| `om_ip_addr` | string | adres nadany przez OM (tryb `clu`); tylko do odczytu (POST /api/config pomija ten klucz) |
| `om_ip_mask`, `om_ip_gw` | string | maska i brama z OM; tylko do odczytu (POST /api/config pomija te klucze) |
| `om_ip_dns1`, `om_ip_dns2` | string | DNS z OM; tylko do odczytu (POST /api/config pomija te klucze) |
| `admin_pass_set` | bool, GET only | 0.11.0 (Z-915): an admin password is set (a hash, or a clear password of firmware up to 0.10.x not yet migrated). The password itself is not a setting any more: it is set by `POST /api/setup`, changed by `POST /api/password`, and only a backup restore carries it (below); `admin_pass` or `admin_hash` in any other `POST /api/config` body → `400 {"error": "hasło zmienia się w Ustawienia → Dostęp", "field": "admin_pass"}` |
| `time_zone` | uint | 0–27, numer strefy z tabeli niżej (domyślnie 0 = Europe/Warsaw); to samo co cecha CLU 23 `TimeZone` |
| `ntp_server` | string | nazwa hosta lub IPv4, ≤ 99 znaków; to samo co cecha CLU 22 `NTPServer` |
| `screen_off_s` | uint | 0 (nigdy) albo 10–86400 |
| `deep_sleep_auto` | bool | automatyczny głęboki sen |
| `deep_sleep_s` | uint | 0 albo 30–604800 – czas od wygaszenia ekranu |
| `wake_interval_s` | uint | 0 (tylko dotyk) albo 60–604800 |
| `clu_sn` | uint | zapis: 0 (z MAC) albo 1–2147483647. GET `/api/config` przy 0 zwraca numer wyliczony z MAC, żeby dało się go odczytać i zmienić |
| `clu_pass` | string | dokładnie 8 znaków ASCII 0x21–0x7E albo puste; since 0.3.43 GET returns the text only with valid credentials (the settings field after login), otherwise `clu_pass_set` (bool). Puste przy zapisie = bez zmian. Since 0.3.22 the integration is always on (no integration switch; the one stored or posted by older firmware is ignored) and an empty key is replaced at start (when the stored settings loaded or there are none, and by a settings reset) with a generated, saved one – with unreadable stored settings a key derived from the MAC instead (`device.config_unreadable`): 8 characters of 0x21–0x7E without quotes, backtick, backslash and O 0 I l 1, from the hardware RNG |
| `clu_identity` | string | `clu` (default) \| `gate-modbus`: the identity openClu takes in Object Manager (CLU_ZWAVE_2 with TF-Bus modules, or CLU_GATE_MODBUS with Modbus objects, 0.3.11). `gate-modbus` only on a board listing it in `board.identities`, else „bramka Modbus niedostępna na tej płytce”; another text „tożsamość w Object Managerze: clu albo gate-modbus”. A change restarts openClu (`restart: identity`); in GATE mode `devices.json` stays on flash unread and `PUT /api/clu/devices` is refused („openClu działa jako bramka Modbus: lista modułów niedostępna”) |
| `screen_mode` | string | `smartpanel` (domyślnie) \| `service`; tryb ekranu na panelu. `smartpanel` = interfejs SmartPanel sterowany przez CLU; `service` = ekran serwisowy firmware. Ignorowane na obrazach bez wyświetlacza |
| `smartpanel_skin` | string | id wyglądu SmartPanel: `leather` (domyślnie), `dark-wood`, `carbon`, `concrete`, `titanium`, `black`, `white` (od 0.3.3; zapisany `light-wood` wczytuje się jako `leather`). Ignorowane gdy `screen_mode` ≠ `smartpanel` lub brak wyświetlacza |
| `mqtt_enabled` | bool | MQTT plugin on (0.1.250); `true` only with `mqtt_url` set |
| `mqtt_url` | string | `mqtt://host:port` or `mqtts://host:port` (port 1–65535 required, host letters/digits/`-`/`.` ≤ 63); empty only while disabled. On a board without `mqtt_tls` in `board.features` (none of the current boards: `waveshare_s3_lcd43` and `esp32s3_devkit` both have it; rule since 0.2.48) `mqtts://` is refused with 400 „TLS niedostępny na tej płytce” (field `mqtt_url`) |
| `mqtt_user` | string | ≤ 48 printable ASCII; empty = connect without user and password |
| `mqtt_pass` | string | secret: GET returns only `mqtt_pass_set`; empty or missing on save = unchanged; ≤ 64 printable ASCII |
| `mqtt_prefix` | string | the one topic prefix (0.5.8, operator 2026-10-19) of the mirrors, the temperatures, the status and the default channel topics: ≤ 64 printable ASCII, no space, `+`, `#` or empty level inside (`a//b`, `//a`), not `/` alone and no NUL; a leading `/` is allowed (`/kc868`), one trailing `/` is dropped on save (`/kc868/` → `/kc868`); empty = `/cluBridge/<hostname>` (0.10.0, op. 2026-11-05; before: `grenton/<hostname>`). Error „prefiks tematów MQTT: znaki ASCII bez spacji, '+', '#' i pustych poziomów ('//'), nie sam '/'” |
| `mqtt_client_id` | string | ≤ 32 of letters, digits, `-`, `_`; empty = the host name |
| `mqtt_keepalive_s` | uint | 10–3600 (default 60) |
| `mqtt_mirror_outputs` | bool | „Lustro wyjść”: DOUT and AnalogOUT on `<prefix>/out/<port>` (0.5.8; before `<prefix>/<SN>/<port>/state`), QoS 0, no retain; `<port>` = the bound channel upper-case (`K1`, `DI1`, `GPIO13`), else `<SN>_<PORT ID>` (docs/clu-plugins.md 12.7). Default false |
| `mqtt_mirror_inputs` | bool | „Lustro wejść”: DIN, AnalogIN and the supply voltage on `<prefix>/in/<port>` the same way; 1-Wire sensors only through `mqtt_temps_enabled` (0.5.8). Default false |
| `mqtt_temps_enabled` | bool | „Lustro temperatur”: 1-Wire temperatures in the kc868-v3 format `<prefix>/temp/<rom>` `{"temp":21.7}`, retained (0.5.8; before `<mqtt_temps_base>/temps/<rom>`). Default false |
| `mqtt_temps_base` | – | removed in 0.5.8 (one prefix). Read only from stored settings, a backup or a patch for a one-time migration: with `mqtt_temps_enabled` true a valid base (after dropping one trailing `/`) becomes `mqtt_prefix`, otherwise `mqtt_prefix` stays; not in GET any more |
| `mqtt_temps_period_s` | uint | 0.2.52: period of the temperature rounds, 10–3600 (default 60). Error „co ile temperatury MQTT: 10-3600 s” |
| `ow_calibration` | bool | 0.5.7 (operator 2026-10-19, docs/odstepstwa.md A-109): „Korekta wskazań termometrów OW” – the per-sensor correction y = a · x + b of `/plugins/onewire-cal.json` is applied to the 1-Wire thermometers (module objects, MQTT temperatures, web page). Default false. The same key on every board; the page shows it only on a board with the `onewire` feature (`board.features`). Changed group `kChangedOneWire` |
| `mqtt_timeout_s` | uint | 0.1.262: "no data" time of every MQTT input channel, 0–86400 (default 240, 0 = never); for an input bound to a 1-Wire sensor also its loss (D-41). Error „czas braku danych MQTT: 0-86400 s” |
| `mqtt_tls_verify` | string | certificate check of `mqtts://`: `bundle` (ESP-IDF bundle, default), `ca` (own CA, `PUT /api/plugins/mqtt/ca`), `none` (not checked; warning on the dashboard) |
| `tfbus_module` | string | 0.5.20, tfbus image only: the TF-Bus module openClu imitates, `smartpanel` (SMART_PANEL_FM_4) \| `io_din8` (IO_MODULE_DIN_8) \| `din_mini` (DIGITAL_INPUT_MINI_FM). Default: the first type of `board.tfbus_modules` (order `io_din8`, `din_mini`, `smartpanel`). A type the board does not offer: „ten moduł TF-Bus jest niedostępny na tej płytce”; another text „moduł TF-Bus: smartpanel, io_din8 albo din_mini”; a stored type of another board loads as the default type. A change restarts openClu (`restart: settings`, changed group `kChangedTfbus`) |
| `tfbus_sn` | uint | 0.5.20, tfbus image only: serial number of the imitated module, 1–4294967294 („numer seryjny modułu TF-Bus: 1-4294967294”). Default: the low 32 bits of the station MAC (bytes 2–5). openClu cannot know the serial numbers of the real modules on the bus: the operator checks the number the dashboard shows against them. A change restarts openClu |
| `tfbus_baud` | uint | 0.5.20, tfbus image only: TF-Bus line rate in bit/s, 9600–250000, default 115200 (the rate of the Grenton bus, docs/odstepstwa.md A-121; „prędkość TF-Bus: 9600-250000 bit/s”). A change restarts openClu |
| `tfbus_temp_c` | int | 0.5.21, tfbus image only: the temperature the SmartPanel module reports, in 0.1 °C, −200–500, default 210 (21.0 °C); the model samples it like its sensor (averaging window, report threshold, Calibration, negative values reported as 0; docs/odstepstwa.md A-116; „temperatura SmartPanelu: -200..500 (0,1 °C)”). Applied live, no restart; the page shows it with one decimal only while `tfbus_module` is `smartpanel` |
| `tfbus_light` | uint | 0.5.21, tfbus image only: the light level the SmartPanel module reports, in 0.1 %, 0–1000, default 0 (A-116; „jasność SmartPanelu: 0..1000 (0,1 %)”). Applied live, no restart; shown like `tfbus_temp_c` |
| `portal_enabled` | bool | 0.5.23, only in a private build with `PLATFORM_STARTUP_PORTAL` (0.16.0: absent from public images, with `portal_url` and `portal_token`): openClu registers itself at startupPortal (rule "startup-portal.md", ESP32 devices; section „startupPortal” below). Default true. Changed group `kChangedPortal` (applied by the net task without a restart) |
| `portal_url` | string | 0.5.23: registry address `http://host[:port]` (host letters/digits/`.`/`-` ≤ 63, port 1–65535, default 8098, one trailing `/` allowed, no path, query or user; ≤ 96 characters); empty (default) = discovery: `GET /api/register/ping` at the address and port of a one-shot mDNS answer for `_startup-portal._tcp.local` (0.9.17; 0.9.15–0.9.16 first a fixed host name; before: the host of `mqtt_url`). Error „adres portalu: http://host[:port] bez ścieżki albo puste (wyszukiwanie)” |
| `portal_token` | string | 0.5.23: optional Bearer token, secret: GET returns only `portal_token_set`; empty or missing on save = unchanged, `"-"` = removed; ≤ 64 characters 0x21–0x7E. Error „token portalu: do 64 znaków ASCII bez spacji” |
| `limits` | object, GET only | 0.3.43: `{"config_body": n}` – the largest `POST /api/config` body of this board in bytes (`cfg::kHttpMaxConfigBody`, 36864 on the current boards); a board fact, not a setting (ignored on POST, not in the backup) |

### Kopia ustawień i przywracanie

`GET /api/config/backup` 🔒 zwraca ustawienia z sekretami i obiekt `plugins` z plikami wtyczek
(decyzja 8, 2026-10-09): `{"…ustawienia…", "plugins": {"board": <treść /plugins/board.json>,
"esp32": <treść /plugins/esp32.json>}}`. Since 0.1.250 also `"mqtt"`, since 0.1.251 `"onewire"`
(`/plugins/onewire.json`; a restore whose bus pin is also an ESP32 channel of the backup, or of the saved
configuration when the backup has none, is refused with `field` `plugins.onewire.gpio`; since 0.2.41
`plugins.onewire.buses[<i>].gpio`). Since 0.2.39 also `"buses"` (`{"rs485":[…],"i2c":[…],"expanders":[…]}` in the
format of `PUT /api/board/buses`); a restore checks them with the same resource rules, with the ESP32 and 1-Wire
configurations of the backup (or the saved ones), and refuses with `field` `plugins.buses.<list>[<i>].<field>`. Since
0.2.56 also `"modbus"` (`/plugins/modbus.json`, boards with the `rs485` and `modbus` features): a restore checks it
like `PUT /api/plugins/config?id=modbus`, every bus against the RS485 list of the backup (or the saved one), and refuses
with `field` `plugins.modbus.channels[<i>]` or `plugins.modbus.board`. Since 0.5.10 also `"onewire_cal"`: the
1-Wire thermometer correction file `/plugins/onewire-cal.json` in its own format (`{"type":"onewire-cal","schema":1,
"items":[…]}`), present when the file exists and is valid, read through the plugin task also while `ow_calibration`
is off; a restore checks it like `PUT /api/plugins/onewire/calibration` (`field` `plugins.onewire_cal.items[<i>].a`
…), writes it when it differs from the saved file and the plugin reads it again. Treść pochodzi z zapisanej konfiguracji (także gdy pliku
jeszcze nie ma – wtedy wartości domyślne).

Przywracanie = `POST /api/config` z treścią kopii. Część `plugins` jest sprawdzana przed zapisem
czegokolwiek, tą samą logiką co zapis z WWW: `board` przez `PUT /api/board/pins`, `esp32` przez
`PUT /api/plugins/config` (z trybami funkcji płytki z kopii). Błędy 400: `kopia z innej płytki`
(`field` = `plugins.board.board` albo `plugins.esp32.board`), `błędna konfiguracja płytki w kopii`
(`plugins.board`), błędy konfiguracji wtyczki z przedrostkiem `plugins.esp32.` (np.
`plugins.esp32.channels.gpio6.mode`). Po zapisie ustawień zadanie `cluplug` zapisuje tylko zmienione
pliki. Odpowiedź ma wtedy `plugins_changed` (since 0.3.43 true when any plugin file – board, ESP32, MQTT, 1-Wire,
buses, Modbus – changed) i `restart_required`; zmiana trybów funkcji płytki
uruchamia openClu ponownie (przyczyna `board_function`). Błąd zapisu pliku po zapisanych ustawieniach:
`500 ustawienia przywrócone, pliki wtyczek nie: <powód>`.
The web page (0.3.43) checks the body it sends against `limits.config_body` of `GET /api/config` and lists every
plugin file of the backup in the restore summary.

Admin password in the backup (0.11.0, Z-915, op. 2026-11-06 decision 2): the backup carries `"backup_format": 1` and
the hash `"admin_hash": {"iterations": n, "salt": "<32 hex>", "hash": "<64 hex>"}` (never the clear password).
A restore applies a valid `admin_hash` (iterations ≥ 10 000, exact hex lengths, else `400` „hasło administratora:
nieprawidłowy zapis skrótu hasła”, `field: admin_hash`); a backup of firmware up to 0.10.x with a clear `admin_pass`
(it has no `backup_format`: a client restoring it adds `"backup_format": 1`) has it hashed without the password rule; a backup with neither leaves the
password unchanged. After the settings are stored the password is replaced: every other session ends and the reply
carries a new session cookie; a failed write answers `500` „ustawienia przywrócone, hasło z kopii nie zostało
zapisane”, `field: admin_pass`. A password field in a body without `backup_format` is refused (above).

### Strefa czasowa i serwer NTP

`time_zone` i `ntp_server` mają jedno źródło prawdy wspólne z Object Managerem (D-23 w
`docs/grenton.md`). Zapis cechy CLU 22/23 z Lua (zwykle `OnInit` w `om.lua` przy każdym
wczytaniu skryptów) zmienia ustawienia openClu; zmiana w WWW jest widoczna w OM przy
odczycie cechy. Jak w CLU: numer strefy spoza 0–27 albo NTP dłuższy niż 63 znaki jest
pomijany bez zmian. Gdy wartość się nie zmieniła, openClu nie zapisuje NVS.

Ustawienia sprzed 0.1.78 miały tekstowe pole `tz` (reguła POSIX). Przy odczycie NVS
i kopii zapasowej, jeśli brak `time_zone`, reguła dokładnie równa jednej z tabeli daje jej
numer, każda inna – 0.

Nazwy stref są z opisu klasy CLU w OM. Treści tablicy `timezone_lut` CLU nie ma w dumpie,
więc reguły POSIX dobrano z bazy IANA (założenie, nie fakt z CLU).

| Nr | Strefa | Reguła POSIX |
|---|---|---|
| 0 | Europe/Warsaw | `CET-1CEST,M3.5.0,M10.5.0/3` |
| 1 | Europe/London | `GMT0BST,M3.5.0/1,M10.5.0` |
| 2 | Europe/Moscow | `MSK-3` |
| 3 | Europe/Istanbul | `TRT-3` |
| 4 | Europe/Athens | `EET-2EEST,M3.5.0/3,M10.5.0/4` |
| 5 | Asia/Dubai | `GST-4` |
| 6 | Asia/Jakarta | `WIB-7` |
| 7 | Asia/HongKong | `HKT-8` |
| 8 | Australia/Sydney | `AEST-10AEDT,M10.1.0,M4.1.0/3` |
| 9 | Australia/Perth | `AWST-8` |
| 10 | Australia/Brisbane | `AEST-10` |
| 11 | NewZeland/Auckland | `NZST-12NZDT,M9.5.0,M4.1.0/3` |
| 12 | USA/Hawaii | `HST10` |
| 13 | USA/Alaska | `AKST9AKDT,M3.2.0,M11.1.0` |
| 14 | USA/CentralTime | `CST6CDT,M3.2.0,M11.1.0` |
| 15 | USA/EasternTime | `EST5EDT,M3.2.0,M11.1.0` |
| 16 | USA/AtlanticTime | `AST4ADT,M3.2.0,M11.1.0` |
| 17 | America/Brazil | `BRT3` |
| 18 | America/Colombia | `COT5` |
| 19 | America/Argentina | `ART3` |
| 20 | America/CentralAmerica | `CST6` |
| 21 | Pacific Time | `PST8PDT,M3.2.0,M11.1.0` |
| 22 | UTC | `UTC0` |
| 23 | Asia/Kolkata | `IST-5:30` |
| 24 | Asia/Tehran | `IRST-3:30` |
| 25 | Asia/Riyadh | `AST-3` |
| 26 | Africa/Lagos | `WAT-1` |
| 27 | Africa/Johannesburg | `SAST-2` |

## Diagnostyka Grenton (`/api/status` → `clu`)

An image without the CLU emulation (`board.firmware` `"tfbus"`, feature `clu` off, 0.5.19) leaves out the sections
`clu`, `board_resources`, `plugins`, `mqtt`, `onewire`, `rs485` and `modbus` of `/api/status`, the checks
`plugins`, `mqtt`, `onewire`, `rs485` and `clu` and the object `script` of `/health/ready`, the routes
`/api/clu/*`, `/api/board/*`, `/api/plugins*` and the plugin files of `/api/config/backup` (the `plugins` part of a
restored backup is not read); `board.limits` then reports the CLU limits with `used` 0.  The settings are the same on
every image.

Pulpit pokazuje te pola i każdą nieprawidłowość. `lua_loaded` jest prawdą po wczytaniu
`user.lua` i `om.lua` oraz `SYSTEM.Init()`. Wcześniej `lua` ma `bez skryptów` albo powód
odrzucenia. Po wczytaniu `lua` może być `zaślepki N` – obiekty bez wtyczki – and/or
`moduły spoza listy M` – module objects of `om.lua` whose module is not on openClu's module list (0.1.258,
F-91, D-28; both together as `zaślepki N, spoza listy M`); the dashboard shows a warning for each.
Gdy `SYSTEM.Wait` poza korutyną dostało więcej niż 30 s (`cfg::kGrentonWaitNoYieldMaxMs`, D-30), dopisek to
`Wait skrócone`.

| Pole | Znaczenie |
|---|---|
| `running` | zadanie Grenton wystartowało |
| `workspace` | obszar roboczy w PSRAM powstał |
| `factory` | stałe fabryczne są w `grenton_secrets.h` |
| `enabled` | integration running: factory constants present and the Secret Key valid (0.3.22: no on/off setting) |
| `secret_key_set` | 0.3.22: a Secret Key is stored (generated at start when missing) |
| `project_key_set` | klucz projektu zapisany |
| `files` | LittleFS modułu wstał |
| `fs_formatted` | `true`, gdy przy tym starcie nie dało się zamontować LittleFS i partycja została sformatowana – pliki Grentona i `/plugins/` przepadły (D-25); pulpit pokazuje błąd |
| `devices` | lista modułów jest niepusta |
| `devices_file_rejected` | 0.3.43: `devices.json` exists but was not valid JSON or was refused at start; openClu runs the default list and the dashboard shows the error „Lista modułów z pliku odrzucona” (the next save on the Moduły tab overwrites the file) |
| `devices_file_read_error` | 0.5.61: `devices.json` exists but could not be read at start (open failed, short read, too large, no memory): openClu runs the default list, the file stays and `PUT` of the module list is refused with HTTP 500 and a Polish message until a restart reads it; the dashboard shows the error „Nie odczytano zapisanej listy modułów” |
| `devices_file_reason` | 0.3.43: Polish reason of the refusal („niepoprawny JSON” or the validation message), 0.5.61 also „błąd odczytu pliku”; only when `devices_file_rejected` or `devices_file_read_error` |
| `sensors_dropped` | 0.3.43: 1-Wire sensors without a hub module removed from `devices.json` at start (no hub had room); the dashboard shows a warning |
| `bindings_dropped` | 0.14.0 (Z-936): port sources removed from the built-in modules of a locked set at start (stored target other than the board table; saturating 255, 0 after a save); the dashboard shows the warning „Po aktualizacji odpięto {n} źródeł od modułu wbudowanego – podłącz je do nowego modułu” |
| `outputs_refresh_skipped` | 0.3.43: the port output snapshot could not be rebuilt for lack of memory (old outputs kept); the dashboard shows a warning |
| `object_alloc_failed` | 0.3.43: the state of `IO_MODULE_DIN_8` objects (timed switching, press timing) or of analog / 1-Wire objects could not be allocated; the dashboard shows a warning |
| `udp`, `tftp_listen` | port 1234 open; port 69: false only while the TFTP window is open and its socket could not open (the socket exists only during the window since 0.3.2) |
| `tcp_listen` | 0.2.25: the TCP frame channel 2001 listens; like the CLU it stays closed after a failed open until the next restart; the dashboard shows the error „Kanał TCP 2001 zamknięty” |
| `tcp_clients` | 0.2.25: clients connected to TCP 2001 (at most `cfg::kGrentonTcpConnMax` together with the QoS link: 30 on the ESP32-S3 boards since 0.5.49, 2 on the KC868-A8, I-21) |
| `qos_link` | 0.2.25: the outgoing QoS link (port 2017 → 2001 of another CLU, `CLU:set(24, 1)` before `OBJECT:new(1, …)`) is connected |
| `tcp_dropped` | 0.2.25: TCP frames and answers dropped since start, saturating at 255: an answer the client socket did not take at once (I-22), a frame without memory for its buffers, a client that could not be taken; the dashboard shows the warning „Odrzucone ramki TCP” |
| `tftp` | transfer TFTP jest właśnie aktywny |
| `lua_loaded`, `lua` | czy skrypty się wczytały; `zaślepki N` = tyle obiektów bez wtyczki; `moduły spoza listy M` = tyle obiektów modułów spoza listy modułów openClu |
| `lua_emergency` | `true` gdy VM uruchamia awaryjny skrypt po błędzie wczytywania (`checkAlive()` = `"emergency"`, `State` = 3, dump:445532, F-74) |
| `lua_emergency_cause` | `"none"`, `"load_error"` (project load failed), `"gate_modbus_float"` (GATE identity: a ModbusRTU object with DataType float and DataWidth 16 or 48, M:6304; the object's symbol is in `lua`) or `"read_error"` (a stored project file existed but could not be read: no rename to BAD_M.LUA, no a:\ERROR_LUA.TXT entry, one load retry 2 s later, A-128) (0.3.13; 0.3.15: also a ModbusSlaveRTU, ModbusClient or ModbusServer object; 0.5.52: `read_error`, Z-881) |
| `loop` | object \| null | 0.5.1 (Z-104), loop diagnostics of the grenton task over the last finished window (null before the first): `window_ms` (about 10000), `passes`, `passes_per_s`, `sleep_avg_ms` (average delay the loop chose), `sleep_cause` (input that decided most passes: `"max"` = the 100 ms maximum, `"discovery"`, `"refresh_modules"`, `"module_outputs"` (a DOUT deadline), `"aout_ramp"` (an AnalogOUT ramp), `"gate_modbus"`, `"tftp"`, `"refresh_config"`), `sleep_cause_passes`, `early_wakes` (waits that ended at least 2 ms early: a socket woke the loop), `more_waiting` (passes that skipped the wait: more datagrams queued), `top_step` and `top_step_us` (the step with the most time, the sleep not counted), `steps_us` (microseconds per step: `configs`, `devices`, `discovery`, `set_clu_ip`, `tftp_socket`, `drain`, `config_json`, `telnet`, `watchdog_log`, `port_io`, `gate`, `lua_panel`, `client_reports`, `persist`, `tftp_tick`, `logs`, `publish`, `sleep`). Read-only, not shown on the dashboard |
| `gate_tcp_map_failed` | 0.3.15, GATE identity: `true` when the register map of the ModbusServer objects could not be built (no memory; their Modbus TCP requests stay unanswered, retried every loop pass); always `false` in the CLU identity; the dashboard shows the error „ModbusServer nie odpowiada” |
| `events_dropped` | ile zdarzeń odpadło, bo nie było wolnej korutyny albo pamięci na wpis kolejki zdarzeń (0.2.26: every event and Thermostat recalculation goes through the common event queue) |
| `event_pass_limits` | 0.14.2: runs of the Lua event queue stopped at the per-pass bound (128 events or 2000 ms) with events still queued, i.e. an event loop of the project (handlers raising each other); the rest runs in the next loop pass; saturates at 65535 |
| `events_no_memory` | 0.3.16 (Z-543): event handlers refused because the Lua heap (2 MB budget) had no room for their coroutine or their event arguments, since start, saturating at 255; the preparation runs under a protected call, so openClu no longer aborts; above 0 the dashboard shows „Zdarzenie bez pamięci Lua” |
| `therm_no_scheduler` | `true` when a Thermostat found the Scheduler pool (64) full, so it has no hidden Scheduler and its Data / Min / Max answer nil (A-36), since the last script load (0.2.20); the dashboard shows a warning |
| `lua_slice_timeouts` | how many event/OnInit coroutines were aborted after `cfg::kGrentonLuaSliceMs` (10 000 ms since 0.1.258, D-31) without yielding, since the current project start (D-10); the dashboard shows a warning |
| `lua_host_errors` | 0.3.40: openClu host steps run outside a script job (object tick, client report, internal event handler or observer) that ended with a Lua error and were skipped, since the current project start; openClu no longer restarts on them; above 0 the dashboard shows „Błąd Lua poza skryptem” (details in the log) |
| `lua_errors` | 0.5.50 (Z-880), Lua engine only (absent on LITE): event handlers (also OnInit) and coroutines resumed after SYSTEM.Wait or a remote call that ended with a Lua error, since the current project start; not counted here: req: errors (their log line), main.lua load/end (`lua`, emergency), slice timeouts (`lua_slice_timeouts`), host steps (`lua_host_errors`).  The CLU drops these coroutines without output (dump:250454); openClu logs each source through a limit (`cfg::kGrentonLuaErrorLog*`).  Left out with `lua_last_error` when the status lock is busy |
| `lua_last_error` | 0.5.50 (Z-880), Lua engine only: `null` while `lua_errors` is 0, else `{"object", "text", "age_s"}` – the Lua symbol of the event's object (`"-"` without one), the Lua error text (`file:line: message`, at most 159 bytes, start and end kept) and its age in seconds; above 0 the dashboard shows „Błąd skryptu Lua” with this error |
| `lua_heap_used` | bajty sterty Lua zajęte teraz |
| `lua_heap_peak` | najwyższe zajęcie sterty Lua od startu |
| `lua_heap_limit` | limit sterty Lua w bajtach (2 MB) |
| `lua_heap_denied` | ile razy Lua nie dostała pamięci, bo limit został przekroczony |
| `lua_heap_failed` | how many Lua allocations were refused because PSRAM had no block while the limit allowed them (0.1.263, Z-187); the dashboard shows „Brak PSRAM dla Lua (odmowy: N, szczyt: X KB, wolne PSRAM: Y KB)” |
| `file_buffer_no_memory` | how many times a per-operation file buffer could not be allocated (0.5.2, Z-718: a built CLU file such as CONFIG.JSON or DIAGNOSTIC_PACK.JSON – then `... was not written` is logged –, the port 24 shell copy block, the old Object Settings or Storage text read for a migration); the dashboard shows the error „Brak pamięci na plik” when > 0 (saturates at 65535) |
| `frame_no_memory` | 0.3.33 (Z-515): how many frames were dropped or not sent because their buffer block (taken only while that frame is handled) could not be allocated: a received UDP frame, a `resp:` answer, an `execute` to another CLU (saturates at 65535); the first of a burst and the recovery are logged once; the dashboard shows the error „Brak pamięci na ramkę” |
| `remote_too_long` | ile razy `execute` do innego CLU nie wyszło, bo nie mieściło się w ramce UDP |
| `udp_send_failed` | 0.2.7: Grenton UDP datagrams (replies, reports, remote calls to another CLU) the socket refused since start (`sendto` error, e.g. errno 12 ENOMEM when Wi-Fi had no transmit memory); the first failure of a burst is logged with errno and the free internal RAM, the end of the burst once as "recovered after N failures"; the dashboard shows the warning „Nie wysłano ramek UDP” |
| `client_reports_dropped` | client reports (`clientRegister`) not sent: longer than `cfg::kGrentonClientReportMaxBytes` (16 KB) or no memory (Z-13); the CLU has no such limit; the dashboard shows a warning |
| `client_reports_cloud` | 0.2.23: changed reports of MQTT clients (`SYSTEM:mqttRegister`) since the Lua machine was opened; the CLU publishes them to the Grenton cloud, which openClu does not emulate (A-21), so they are not sent anywhere; the dashboard shows an information note |
| `key_store_failed` | 0.2.23: `true` when the last `req_start_ftp` could not write the project key to NVS; like the CLU openClu still starts TFTP and answers `resp:OK`, but after a restart the previous key would return; the dashboard shows an error |
| `storage_save_failed` | `true` while the last write of the user Storage file failed; openClu retries after `cfg::kGrentonStorageRetryMs` (Z-154); the dashboard shows an error |
| `storage_load_failed` | 0.5.39 (Z-864): `true` for this run when the user Storage file existed but could not be read at start (damaged, short, no memory): the boxes start empty and the unreadable file is kept as `/user-storage.bad` (only the last one); the dashboard shows an error |
| `storage_save_blocked` | 0.5.39 (Z-864): `true` when the unreadable Storage file could not be kept aside either: Storage saves wait for this run, so the only copy is not replaced; the dashboard says so |
| `key_derived` | 0.14.3: `true` while the Secret Key in use is the fallback derived from the MAC, the factory constants and a random device seed stored in NVS (stored settings unreadable or stored key invalid); the dashboard asks to enter the key in Settings and in Object Manager |
| `key_seed_volatile` | 0.14.3: `true` when the device seed of the derived key could not be stored, so the derived key differs after a restart |
| `object_settings_failed` | 0.5.39 (Z-864): `true` when `a:\SETTINGS.USR` was not fully restored at the last script start or its last write failed, until a write succeeds; the dashboard shows an error |
| `frames_not_opened` | 0.5.39 (Z-864): frames no key opened since start (e.g. an Object Manager with another project), saturating at 65535; with `frames_rejected` above 0 the dashboard shows a warning |
| `frames_rejected` | 0.5.39 (Z-864): opened frames the key phase forbids (factory phase) since start, saturating at 65535 |
| `frames_refused_from` | 0.5.39 (Z-864): IPv4 address of the sender of the last frame counted in `frames_not_opened` or `frames_rejected`; `""` when none |
| `req_queue_full` | 0.5.39 (Z-864): `req:` answers lost since start because all `cfg::kGrentonDeferredReqMax` (32) deferred slots were used; `lua_req` then shows „kolejka odpowiedzi pełna”; the dashboard shows a warning |
| `smartpanel_input_dropped` | SmartPanel screen touch inputs (press, gesture, touch presence) lost because the input queue of the Grenton task was full, since start (Z-155); a button release is kept and posted again on the next ui loop, so it is counted only when the retry list is full; the dashboard shows a warning |
| `smartpanel_key_undelivered` | 0.3.8: SmartPanel button presses the Grenton task could not deliver (no open Lua, or no `PANEL_BUTTON` with that number in the script), since start; each also shows the red error frame of the SmartPanel view (own addition, `docs/odstepstwa.md`); the dashboard shows a warning |
| `smartpanel_key_handler_errors` | 0.3.8: Lua handlers of `PANEL_BUTTON` events that ended with a Lua error or could not start (no free coroutine), since start; each also shows the red error frame; the dashboard shows a warning |
| `smartpanel_key_remote_failed` | 0.3.8: remote calls to another CLU (`CLUx:execute`, remote object method, also the form outside a coroutine) made by `PANEL_BUTTON` handlers that could not be sent (no network, UDP send error) or got no answer in the remote session time, since start; the Lua result stays as on the CLU; each also shows the red error frame; the dashboard shows a warning |
| `smartpanel_therm_ids_refused` | 0.2.0: SmartPanel thermostat page objects whose `Object_X_Id` gives no call (empty, over 23 characters, or "CLU" without "->") or whose `Object_X_Id` set was refused because the id names no Thermostat (0.2.1), since the last script load; logged once per object with the reason; the dashboard shows a warning |
| `smartpanel_therm_req_dropped` | 0.2.0: thermostat page requests dropped because the request ring of 15 was full (CLU "BUFFER IS OVERFLOWING"), since the last script load; the dashboard shows a warning |
| `tree_names` | liczba elementów modułów nazwanych z komentarzy `-- NAME_IO` wczytanego `om.lua` (F-45) |
| `value_ports_no_data` | number of numeric input ports (AnalogIN of `ANALOG_DIN`, 1-Wire sensors) that no data source (an MQTT channel, the 1-Wire bus) reported since the module list was built, or whose source timed out or lost the sensor; the supply voltage is a constant reading and never counts, and AnalogIN7 of `ANALOG_DIN` without a source carries the fixed 24.0 V (A-4) and is not counted (0.3.43); since 0.1.257 a port whose source is paused (an MQTT input with „Wstrzymaj”) does not count either (Z-178). Absent when the snapshot lock is busy |
| `value_ports` | the first 16 (`cfg::kGrentonValueIssuesMax`) of those ports: `{"sn", "type", "port", "state": "no_data"}`; the dashboard shows a warning "Brak danych na portach pomiarowych" and the chip "Porty pomiarowe" |
| `tree_name_issues` | nazwy pominięte: błędny wiersz `-- NAME_IO`, symbol z dwiema różnymi nazwami, pełna tablica (128); pulpit pokazuje ostrzeżenie |
| `port_input_overflow` | liczba zdarzeń wejściowych z wtyczek, które zostały odrzucone z powodu pełnej kolejki portów (docs/clu-plugins.md 4.5) |
| `port_updates_lost` | 0.10.4 (Z-933): port-output updates (DOUT/AOUT values, DIN states, Inertion bytes) lost because the queue of updates waiting for the busy port lock (`cfg::kGrentonPendingUpdatesMax`, 16) was full; above 0 the dashboard warns "Utracone zmiany wyjść modułów" |
| `port_updates_deferred` | 0.10.4 (Z-933): times the port lock was busy and updates waited for the next pass of the CLU task (applied then, nothing lost) |
| `identity` | active Object Manager identity: `"clu"` (CLU_ZWAVE_2 with TF-Bus modules, 0.2.35) or `"gate-modbus"` (CLU_GATE_MODBUS, 0.3.11: no module list, Modbus channels not run); the `clu_identity` setting takes effect after the restart its change causes |
| `limit_overflow` | `null`, or (0.2.35) `{"kind","max","name","count"}`: the first object refused on a script load because a board limit was reached – that `OBJECT:new` returns `nil` like a full class pool (F-75). Since 0.2.49 the kind is `object_slots` (the board's object slots, `board.limits`): `max` = the limit, `name` = the first refused object (its name argument), `count` = objects refused in that load; module and sensor limits refuse the module list instead (`PUT /api/clu/devices`, `TooManyModules`) |
| `pool_full` | Number (0–255) of `OBJECT:new` calls of the last script load answered `nil` because the pool of 64 objects of a virtual class (Timer, Calendar, Scheduler, Thermostat/MultiFanACThermostat, PIDcontroller, Push, SunriseSunsetCalendar, PresenceSensor, EventScheduler, Statistics/StatisticsPulse) was full – like the CLU (R-1, F-75) |
| `freedraw_overflow` | `true`, gdy w pamięci graficznej FreeDraw przepełniła się lista poleceń rysowania (`kDrawCmdCapacity = 512`); pulpit pokazuje ostrzeżenie |
| `lua_req` | powód ostatniego odrzuconego `req:`; pusty, gdy ostatnie się udało |
| `phase` | `off`, `factory` albo `project` |
| `sn`, `ip` | numer seryjny i adres, jakim CLU się przedstawia |
| `ip_mode` | current address mode from the settings: `clu` or `static` (the dashboard shows „CLU – DHCP” / „CLU – adres z OM” / „Stały”) |
| `om_ip_addr` | adres IP nadany przez OM (puste, gdy brak) |
| `clu_ip` | adres z `OBJECT:new(0, ip, …)` w om.lua (puste, gdy brak) |
| `ip_mismatch` | `true`, gdy adres z om.lua różni się od adresu openClu; `false`, gdy openClu nie ma jeszcze adresu (`0.0.0.0`) |
| `ip_mismatch_reason` | kod rozbieżności: 0 = brak, 1 = timeout po req_set_clu_ip, 2 = timeout bez adresu z sieci |
| `om_ip_result` | wynik ostatniego req_set_clu_ip: 0=przyjęty, 1=pominięty (tryb static), 2=brak dzierżawy, 3=zły adres, 4=błąd zapisu, 5=adres nieprzypisany (bind failed: address in use, refused or not done within 4 s; the old address stays, nothing saved – 0.2.24); 255 = jeszcze nie było żądania |
| `om_req_ip` | adres IPv4 żądany przez Object Managera w ostatnim `req_set_clu_ip` |
| `om_ip_pending` | `true`, gdy openClu czeka na potwierdzenie nowego adresu z sieci |
| `telnet_level` | bieżący poziom logowania telnetu (0 = OFF, 1–4 = ERROR/WARNING/INFO/DEBUG) |
| `telnet_listen` | `true`, gdy port 23 nasłuchuje |
| `telnet_client` | `true`, gdy klient jest podłączony |
| `telnet_dropped` | suma wpisów odrzuconych przez kolejkę i połączeń zerwanych przez timeout |
| `telnet_shell_listen` | `true` when port 24 (service shell) is listening (every board) |
| `telnet_shell_client` | `true` when a client is connected to port 24 |
| `telnet_shell_credentials` | `true` when `SECRET_TELNET_SHELL_LOGIN` and `SECRET_TELNET_SHELL_PASSWORD` are set in `src/app/grenton_secrets.h`; `false` = every port 24 login is refused |
| `clu_log_bytes` | rozmiar pliku `a:\LOG.TXT` w bajtach (0 = brak pliku) |

### Project engine (`/api/status` → `clu.script`, 0.5.2, LITE stage 10; slots and variables 2026-10-19)

The project engine: the static engine on a board without Lua (LITE, A-100) or the Lua engine. The keys are the same on
every board. The same object is `script` of `/health/ready`.

On a board with the Lua engine (0.5.60, Z-889) `engine` is `"lua"` and these fields report the true state:

| Field | On the Lua engine |
|---|---|
| `loaded` | equal to `lua_loaded`: the scripts or the CLU emergency script run |
| `emergency` | equal to `lua_emergency` |
| `ready` | `req:` frames are answered: OnInit ran, in emergency mode more than 3000 ms after its start (F-43), as on the static engine |
| `load_error` | `no_files`; 0.5.61: `no_interpreter` (the interpreter could not be created at start, nothing can load); in emergency mode its cause `read_error`, `load_error` or `gate_modbus_float` (as `lua_emergency_cause`); 0.5.61: `emergency_failed` (the project failed and the emergency script did not start either); else `none` |
| `objects` | `used`: declared objects of the running scripts; `max`: the board's object slots |

Not filled on the Lua engine (they have no source there and say nothing about the project): `events`, `actions`,
`variables`, `memory`, `anomaly_total`, `anomalies_dropped`, `anomalies`, `req`, `clients`, `events_dropped`,
`action_errors`, `remote_failed`, `reports_dropped`, `text_cut` stay `""`, 0 or empty; use the `lua_*` fields of
`clu` for them.  `load_error` values `no_memory`, `missing_main`, `missing_user`, `missing_om` come only from the
static engine.

```json
{"engine": "static", "loaded": true, "emergency": false, "ready": true, "load_error": "none",
 "objects": {"used": 66, "max": 80}, "events": 8, "actions": 40, "variables": 2,
 "memory": {"names": 3784, "pool": 2280, "objects": 5832, "texts": 0},
 "anomaly_total": 5, "anomalies_dropped": 0,
 "anomalies": [{"kind": "user_call", "file": "om", "line": 187}],
 "req": {"answered": 214, "refused": 2, "unanswered": 0,
         "last_refused": "if DIN2201:get(0) == 1 then return 1 end", "last_kind": "unsupported"},
 "clients": 1, "events_dropped": 0, "action_errors": 0, "remote_failed": 3, "reports_dropped": 0, "text_cut": 0}
```

| Key | Meaning |
|---|---|
| `engine` | `static` (the static engine runs the project) or `lua` (every other key empty or 0) |
| `loaded` | the project runs, or the CLU emergency state after a failed start |
| `emergency` | the CLU emergency state: no objects; `checkAlive()` answers `emergency` while a:\EMERGNCY.LUA is the CLU's default text |
| `ready` | OnInit ran: `req:` frames are answered (before it they are dropped like on the CLU, F-43) |
| `load_error` | why the last start failed: `none`, `no_files` (no file store), `no_memory` (a block of the project could not be allocated, or its records pass 64 KB), `missing_main`, `missing_user` (main.lua requires user.lua and it is missing: the CLU's `require` fails), `missing_om`, `read_error` (0.5.52, Z-881: a stored project file existed but could not be read; emergency mode, one retry 2 s later) |
| `objects` | declared objects of the last load and the board limit `object_slots` |
| `events`, `actions`, `variables` | bound object events, action records (event bodies and the load list of om.lua's top level) and user variables of the last load |
| `memory` | bytes of the project's blocks (`names`: objects and variables, `pool`: event slots, action records, variable texts, anomaly list, event queue and waiting bodies, `objects`: the feature cells, `texts`: blocks taken since the load: variable and waiting-body texts grown in 64 B steps and globals a setVar created, P-45, P-46); all 0 without a project |
| `anomaly_total` | every line of the last load the static engine does not run (also those not kept in the list) |
| `anomalies_dropped` | anomalies not kept in the list (`static_anomalies` of the board) |
| `anomalies[]` | the list needs the project's blocks: after a failed start it is empty and only `anomaly_total` counts. `kind`: `user_call`, `unsupported`, `line_too_long`, `table_full`, `unknown_object`, `user_variable` (an object or a CLU global used as a user variable, or a `_type` entry of no declared variable), `virtual_object`, `name_too_long`, `missing` (main.lua without a part of its shape), `user_script` (user.lua holds statements, A-101), `missing_file`, `module_type` (an element of a module the board does not run, A-105); `file`: `om`, `main`, `user`; `line`: 1-based, 0 = the whole file. The page shows the Polish text |
| `req` | `answered`, `refused` (bodies outside the static grammar, A-104: no answer), `unanswered` (accepted bodies whose call failed: no answer, F-31), `last_refused` (the first 63 characters of the last refused body), `last_kind` (its anomaly kind, `""` before the first) |
| `clients` | registered clients (`SYSTEM:clientRegister`) |
| `events_dropped` | events dropped (a full event queue, or no waiting place for a body with a remote call); also `clu.events_dropped` |
| `action_errors` | event bodies that stopped at an action the CLU answers with a Lua error (a wrong argument type) |
| `remote_failed` | remote CLU calls not sent or without a reply within the session life (OnNoResponse) |
| `reports_dropped` | client reports over `client_report_bytes` or without memory |
| `text_cut` | string values cut at the board's text bound (`static_text_max`) or after a growth without memory, of a user variable or of a body waiting for a remote reply (P-45) |

## Urządzenie (`/api/status` → `device`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `hostname` | string | nazwa hosta openClu z ustawień |
| `version` | string | wersja firmware, np. `"0.1.139"` |
| `build_time` | string | data i czas kompilacji, np. `"2026-10-10 06:57 +0200"` |
| `git` | string | skrót rewizji git, np. `"c81b6ef-dirty"`; `"nogit"` – brak informacji git |
| `uptime_s` | uint | czas od uruchomienia [s] (licznik monotoniczny – nie jest datą) |
| `reset_reason` | string | przyczyna ostatniego restartu, np. `"power-on"`, `"task watchdog (ui/ui_render)"`, `"restart: user"`, `"restart: lua_script"` (script load failed, `MAIN.LUA` renamed to `BAD_M.LUA`, D-39), `"restart: telnet"` (port 24 `reset` or `killme`), `"restart: net_uplink"` (`net_uplink` or `ap_mode` changed), `"restart: identity"` (`clu_identity` changed), `"restart: lua_panic"` (0.3.16: a Lua error outside any protected call, Z-543), `"other watchdog (restart user/after_handlers)"` (0.5.0, Z-581: a crash reset while a planned restart was under way – its reason, then `in_handlers` = the ESP-IDF shutdown handlers had not all returned, `after_handlers` = they had, the reset came during the chip restart; 0.5.1: `in_handlers/display_stopped` and `after_handlers/display_stopped` = the ui shutdown handler had stopped the RGB panel before, e.g. `"other watchdog (restart user/after_handlers/display_stopped)"`) |
| `safe_mode` | object | 0.3.16 (was a bool): crash-loop escalation of this boot (Z-542, section "Crash-loop escalation" below); `safe_mode.active` has the meaning of the former boolean (anything left out after repeated crashes) |
| `ota_pending` | bool | `true` – zainstalowana aktualizacja czeka na potwierdzenie poprawnej pracy |
| `config_from_nvs` | bool | `true` – ustawienia wczytano z NVS; `false` – użyto wartości domyślnych (nie czytany przez stronę) |
| `config_unreadable` | bool | 0.3.22: a stored record exists but could not be used (corrupt, or settings of a newer firmware): defaults run in RAM, the record is never overwritten by openClu itself until a user save (web form, screen, port 24 shell, settings reset); Lua/OM changes stay in RAM meanwhile (0.3.39), the Secret Key is derived from the MAC and the factory constants (memory only, stable across restarts); the dashboard asks to save the settings |
| `storage_mounted` | bool | 0.5.39 (Z-864): the LittleFS storage partition is mounted; `false` – no Grenton files, plugin files or Storage values (`/health/ready` `storage` degraded); the dashboard shows an error |
| `storage_fault` | string | 0.5.43 (Z-870): why the storage is not mounted: `none` (mounted), `no_memory`, `invalid_state` (already mounted or encrypted), `not_found` (no partition, or beyond the flash), `kept_data` (mount failed on a partition with littlefs data – a newer format or an internal error; not formatted, files kept), `read_failed` (the flash could not be read to check it), `format_failed` (a blank or corrupt partition could not be formatted), `other`. Only a blank or corrupt partition (no littlefs name in blocks 0 and 1) is formatted; the dashboard names the cause |
| `fs_open_failures` | number | 0.5.52 (Z-881): existing files that did not open since boot (the stored-file readers of the Grenton store) |
| `fs_fd_exhausted` | number | 0.5.52 (Z-881): of those, the ones that failed with a full file descriptor table (EMFILE/ENFILE); the first one logs the VFS descriptor table once; above 0 the dashboard shows an error |
| `fs_open_errno` | number | 0.5.52 (Z-881): errno of the last failed open (0: none) |
| `prev_log_lines` | number | 0.5.52 (Z-881): log lines of the previous run kept across its software restart and replayed at this boot as `previous boot:` lines (log, `/api/logs`); 0 after a power-on, a panic or a watchdog reset |
| `prev_log_reason` | string or null | 0.5.52 (Z-881): restart reason that wrote that tail (the names of `safe_mode`/restart reasons: `user`, `ota`, `settings`, `heap_low`, `ota_rollback`, `board_function`, `lua_script`, `telnet`, `net_uplink`, `identity`, `lua_panic`, since 0.14.9 `crash_retry`); null without a tail |

### Crash-loop escalation (`/api/status` → `device.safe_mode`, 0.3.16)

The supervisor names the task of every crash (task watchdog name, or the task of a new core dump; a dump whose
checksum was read at an earlier boot is stale), counts crashes per part in RTC memory and decides at boot what this
boot leaves out (`lib/core/crash_escalation`, docs/stack-audit.md section 3; thresholds `cfg::kCrash*`, operator
2026-10-16).  The counters are cleared by new firmware, the reset button, power on and 10 minutes of stable run after
start (the decision of the running boot stays until the next restart).

```json
{"active": true, "level": "limited", "disabled": ["clu"], "web": "full", "net": "normal",
 "settings": "stored", "culprit_task": "clu", "culprit": "clu", "crash_streak": 2, "sw_restart_streak": 0,
 "crash_by": {"clu": 2, "plugins": 0, "ui": 0, "web": 0, "net": 0, "boot": 0, "unknown": 0},
 "restarts_refused": 0, "restart_refused_reason": "", "retry_in_s": 1740}
```

| Field | Type | Meaning |
|---|---|---|
| `active` | bool | anything left out on this boot (`level` other than `normal`); the former `device.safe_mode` boolean |
| `level` | string | `normal`, `limited` (some parts off), `rescue` (crash streak ≥ 8 or fault restarts in a row ≥ 6: Grenton, plugins and screen off, web `minimal`, net `factory_ap`, the firmware's own restarts refused) |
| `disabled` | string[] | parts not started: `clu` (2 crashes or Lua panics in a row), `plugins` (plugins and MQTT, 2), `ui` (screen, 2 of its own or any 4 crashes in a row – the safe mode of earlier versions) |
| `web` | string | `full`; `minimal` (2 web server crashes: only `/api/status`, `/health/live`, `/health/ready`, `/api/logs`, `/api/coredump`, `/api/ota`, `/api/reboot`, `/api/auth`, since 0.11.0 also `/api/setup`, `/api/login`, `/api/logout`, and the page files; other API routes answer 404); `off` (4 crashes: no web server, net `ap_only`) |
| `net` | string | `normal`; `factory_ap` (2 net crashes: the stored network settings – host name, Wi-Fi, addresses, `net_uplink`, `ap_mode` – are ignored, the firmware defaults are used and the access point starts at once); `ap_only` (web `off`: no Ethernet, no Wi-Fi station, only the access point) |
| `settings` | string | `stored`; `defaults` (2 crashes of loopTask during start: settings from the firmware defaults, NVS not read and left as it is; a save in this state writes the defaults plus the change) |
| `culprit_task` | string | task named for the last crash (`""` = none or unknown) |
| `culprit` | string | its part: `clu`, `plugins`, `ui`, `web`, `net`, `boot`, `unknown`; after a fault restart `clu` (Lua panic) or `unknown` (internal memory shortage); `""` = the previous run did not end in a counted crash |
| `crash_streak` | uint | crashes (panic, watchdog) in a row; cleared as above |
| `sw_restart_streak` | uint | fault restarts in a row (`restart: heap_low`, `restart: lua_panic`) |
| `crash_by` | object | crashes and fault restarts per part, as counted now (cleared after a stable run) |
| `restarts_refused` | uint | restarts refused in Rescue since start (a refused memory restart repeats on every memory check) |
| `restart_refused_reason` | string | restart reason of the last refusal (`""` = none) |
| `retry_in_s` | uint | 0.14.9 (shared platform 0.10.5, R01-01): whole seconds until the device restarts by itself (restart reason `crash_retry`) to retry the parts left out, after 30 min of stable run at every level, Rescue included; 0 = none pending. The dashboard shows „Ponowna próba za N min” |

## Diagnostyka sieci (`/api/status` → `net`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `uplink` | string | the uplink: `"wifi_sta"`, `"eth"`; `"none"` until it is decided (`net_uplink` `auto` waits up to 5 s for Ethernet) |
| `uplink_up` | bool | the uplink has an address (Wi-Fi boards: the station is connected) |
| `service_mode` | bool | `ap_mode` `service` entered at boot (factory settings, no Ethernet address after 60 s); the dashboard shows „Tryb serwisowy sieci” |
| `links` | array | one entry per link of the board, `{link, state, has_ip, ip, mac, rssi, speed_mbps, full_duplex, clients, fault}` (Ethernet also `link_downs`, `leases`, `phy_unstable`): `link` `"wifi_sta"` / `"wifi_ap"` / `"eth"`; `state` `"unused"` (Wi-Fi off, Ethernet driver not started yet), `"down"` (station without a network, AP off, Ethernet without a cable or PHY link, or Ethernet whose driver failed), `"connecting"`, `"no_ip"` (associated / Ethernet link without an address: DHCP not answering), `"up"`; `rssi` station only [dBm], `speed_mbps` (10 / 100) / `full_duplex` Ethernet only while it has a link, `ip` / `mac` of the link (Ethernet: its own MAC) – Settings › Sieć shows the `mac` of each link as „Adres MAC (…)” (0.5.12; the access point only while it runs with a MAC other than the station's), `clients` stations on the AP (0 elsewhere); `fault` `"none"` or `"phy_not_found"` (Ethernet: the driver did not start, no PHY answer on MDIO; dashboard „Ethernet: brak układu PHY”). Waveshare and devkit: `wifi_sta` and `wifi_ap`; an Ethernet board lists `eth` (no current board has Ethernet). `link_downs` / `leases` (Ethernet entry only, 0.3.34): PHY link losses and DHCP leases received since boot, counted on every event so a flapping link shows; the page adds „zaniki łącza: N · dzierżawy DHCP: M” to the Ethernet line once a loss happened. `phy_unstable` (Ethernet entry only, 0.5.10, Z-747): true once 3 link losses with a signal on the cable and a rising PHY symbol error counter fell within 60 s (the KC868-A8 after an EN reset: USB flash or the RST button), kept until the next boot; the dashboard shows the fault „Ethernet: łącze niestabilne – wyłącz i włącz zasilanie płyty” (only a power cycle of the board helps, `docs/boards/kc868_a8.md`). With an Ethernet uplink that has an address, `net.ip` / `mask` / `gw` / `dns1` / `dns2` / `mac` are the Ethernet interface's |
| `mode` | string | tryb sieci: `"off"` – Wi-Fi wyłączone, `"connecting"` – próba połączenia z klientem (przy łączu Ethernet: Ethernet bez adresu IP), `"sta"` – połączono jako klient, `"ap"` – tryb AP (albo AP + próba klienta w tle), `"eth"` (0.5.9) – łącze Ethernet z adresem IP. The mode follows the uplink (`net_uplink::net_mode`): a board whose uplink is Ethernet (KC868-A8, `board.net.uplinks` `["eth"]`) never reports `"sta"`; its `ssid` is `""` and `rssi` 0 (same fields on every board) |
| `ssid` | string | nazwa sieci klienta albo nazwa AP; pusty przy `"off"` |
| `ip` | string | adres IP klienta (tryb `"sta"`) albo adres AP; pusty przy `"off"` i `"connecting"` |
| `mac` | string | adres MAC karty Wi-Fi, np. `"A4:CB:8F:C0:15:A8"` |
| `rssi` | int | poziom sygnału klienta [dBm]; 0 przy `"off"`, `"connecting"` i `"ap"` |
| `ap_active` | bool | AP jest aktywny (niezależnie od trybu klienta; nie czytany przez stronę) |
| `ap_clients` | uint | liczba urządzeń podłączonych do AP; 0 gdy AP nie działa |
| `connected_for_s` | uint | czas od ostatniego połączenia z siecią klienta [s]; 0 gdy nie połączono |
| `ip_config_error` | uint | kod błędu zastosowania adresu IP (`WiFi.config()`): 0 = brak błędu, 1 = błąd konfiguracji, 2 = nieprawidłowy adres |
| `power_save` | bool | Wi-Fi modem sleep applied by the net task: true only while the screen is off and the configuration AP is off; false while Wi-Fi is off |
| `console_bind` | string | address binding from the port 24 console (`ipconfig`), in force until a restart: `"none"` – the saved settings apply, `"unbound"` – `ipconfig unbind` (also while `dhcp` waits for a lease or an ARP probe runs), `"static"` – `ipconfig staticip`, `"dhcp"` / `"dhcpnoauto"` – `ipconfig dhcp` with / without a fallback address; `"none"` while Wi-Fi is off |
| `sockets` | object | lwIP socket use (limit `CONFIG_LWIP_MAX_SOCKETS`: 48 in the own SDK package since 0.5.46, Z-877, 16 before; budget in `docs/odstepstwa.md` I-21): `used` – sockets in use now, `max` – the lwIP limit, `tftp_borrow` – true while the TFTP window holds a socket borrowed from the web server (web clients limited to 5 on the ESP32-S3 boards since 0.5.49, 2 on the KC868-A8), `services` – array of `{name, used, max, failures}` in this order: `"http"` (listener, control, clients; `max` 8, 7 during the TFTP window on the ESP32-S3 boards since 0.5.49; 5 and 4 on the KC868-A8), `"clu_udp"`, `"tftp"` (only during its window), `"telnet_log"` (port 23, only while logging is on), `"telnet_shell"` (port 24), `"mqtt"`, `"clu_tcp"` (2001: listener, clients, QoS link; `max` 31 on the ESP32-S3 boards since 0.5.49, 3 on the KC868-A8), `"modbus_tcp"` (GATE Modbus TCP objects since 0.3.15: ModbusServer listeners and connections, ModbusClient connections, `max` 4; `failures` also counts a ModbusServer port that could not be opened, e.g. already taken, and a client left waiting without a free socket, Z-538), `"portal"` (0.5.23: the startupPortal client, since 0.5.26 in the portal task, one HTTP connection at a time borrowed from the Modbus TCP reserve, `max` 1; `failures` counts an exchange skipped because the reserve had no free socket); `failures` – attempts of the service to get a socket that failed since start (dashboard attention item „Brak wolnego gniazda sieciowego” when > 0) |

## startupPortal (`/api/status` → `portal*`, 0.5.23)

Since 0.16.0 only a private build with `-DPLATFORM_STARTUP_PORTAL=1` has the registration (platform contract section
21, Z-932; `docs/targets.md` „Private build flags”). A public image has no portal code, no `portal_*` settings in
`GET/POST /api/config`, no `portal*` fields below in `/api/status`, no startupPortal vhost and no portal parts on the
page or the screen.

The panel registers itself at startupPortal (rule "startup-portal.md", section "ESP32 devices", op. 2026-10-25) with the
contract of the Node portalAgent: `POST <registry>/api/register` with `{slug, name, description, group, icon,
target{scheme,host,port}, health{mode,path}, link, route, meta{version,container}}` – slug and name = `hostname`,
description „openClu – sterownik ESP32”, group `Dom`, icon `home`, target `http://<own uplink address>:80`, health `http`
`/health/live`, `link` and `route` true, `meta.version` = firmware version, `meta.container` `""`; Bearer token when
`portal_token` is set, sent only to the configured `portal_url`, never to a registry found by discovery (0.14.9,
shared platform 0.10.5, R02-04). 200 or 409 = registered. Registry: `portal_url`, or, when empty, the portal that answers `GET
/api/register/ping` with `{"service":"startupPortal"}` at the address
and port named by the answer to one mDNS query for `_startup-portal._tcp.local` (SRV port, A address, RFC 1918 only;
since 0.9.17; 0.9.15–0.9.16 first a fixed host name, before: the host of `mqtt_url`). Schedule: first attempt about 2 s after the uplink has an address,
heartbeat 300 s ±10 %, after a failure 5 s · 2^(n−1) up to 300 s (±10 %); 400, 401, 403, 503 wait the full 300 s; a
discovered registry is searched again after every 3rd failure; a new own address registers at once; a settings change
(portal fields, `hostname`, network settings) starts anew. No registration without the uplink address, in AP-only,
service or factory AP mode, and no `DELETE` on restart (the entry expires by the portal TTL). Every exchange runs with
one deadline: ping 1.5 s, registration 3 s, mDNS answers 1.5 s, a host name resolved first (at most 2 s); since 0.5.26
in the `portal` task, so the net task (and a bind or setting it applies) never waits for it (Z-853).

The keys are at the root of `/api/status` (names of the rule):

| Pole | Typ | Znaczenie |
|---|---|---|
| `portalEnabled` | bool | `portal_enabled` |
| `portalUrl` | string | `portal_url` (empty = discovery) |
| `portalTokenSet` | bool | a token is stored (the token is never shown) |
| `portalState` | string | `disabled`, `waiting` (no uplink address, AP or service mode), `bad_slug` (`hostname` does not fit `^[a-z0-9][a-z0-9-]{0,30}$`: no registration), `bad_address` (own address neither loopback nor 10/8, 172.16/12, 192.168/16), `searching` (first attempt pending, or the portal found and the registration follows), `not_found` (no `portal_url`, and no portal found through mDNS), `registered`, `rejected` (last answer 400/401/403/503), `error` (another answer or a transport error), `unknown` (the net snapshot was busy) |
| `portalHostname` | string | the vhost the portal gave the tile (`hostname` of its answer, e.g. `openclu.example.lan`); empty outside `registered` or when the answer did not carry it |
| `portalHttp` | int | last registration result: the HTTP status, 0 = none yet, or a transport value: −1 no free socket, −2 no memory, −3 registry host not resolved, −4 no connection, −5 deadline passed, −6 unreadable answer, −7 request body did not fit |
| `portalRegistry` | string | registry in use `http://host:port` (configured or discovered); empty while unknown |

The dashboard shows the state in the network pane („Portal”) and as an attention item for `rejected`, `error`,
`bad_slug`, `bad_address` (warnings) and `not_found` (information); the service screen shows it in the System tab.

## Czas (`/api/status` → `time`)

Since 0.14.12 the object is the shared time status of espPlatform (`web::fill_time_status()`); the route
`POST /api/time/sync` of the platform is not registered in openClu (no time card on its page).

| Pole | Typ | Znaczenie |
|---|---|---|
| `synced` | bool | `true` – the system clock holds a valid time (≥ 2023-11-14; from SNTP, the board RTC or `SetDateTime`) |
| `local` | string | bieżący czas lokalny, np. `"2026-10-10 07:03:55"` (format `%Y-%m-%d %H:%M:%S`); pole nieobecne, gdy `synced` jest `false` |
| `source` | string | 0.5.14, every board: the last source that set the clock – `"none"` (not set yet), `"rtc"` (board RTC at start, `rtc` feature, A-110), `"ntp"` (SNTP sync), `"set"` (CLU `SetDateTime`), `"kept"` (0.5.16: the clock was already valid at start without an RTC restore – kept by ESP-IDF across a software restart; the setter before the restart is not known) |
| `epoch` | number | 0.14.12 (espPlatform 0.12.0): Unix time now, 0 while `synced` is `false` |
| `last_sync_epoch` | number | 0.14.12 (espPlatform 0.12.0): Unix time of the last SNTP answer since start, 0 = none yet |

## Zasilanie (`/api/status` → `power`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `state` | string | bieżący stan zasilania: `"active"` – ekran włączony, `"screen_off"` – ekran wygaszony, `"deep_sleep"` – głęboki sen (krótko przed restartem) |
| `next_transition_s` | uint \| null | czas do następnej zmiany stanu [s] (zaokrąglony w górę); `null` – brak zaplanowanej zmiany (usypianie wstrzymane albo głęboki sen wyłączony) |
| `inhibit` | uint | maska blokad usypiania: bit 0 = OTA w toku, bit 1 = blokada UI (np. test dotyku), bit 2 = blokada zewnętrzna (API), bit 3 = weryfikacja OTA (`deep_sleep` wstrzymany), bit 4 = Grenton (`deep_sleep` wstrzymany) |
| `backlight_external` | bool | `true` – podświetlenie sterowane przez kanał `backlight` wtyczki ESP32 (Grenton), a nie przez politykę zasilania |
| `wake_cause` | string | przyczyna ostatniego przebudzenia: `"power-on/reset"` – włączenie zasilania lub zewnętrzny reset, `"touch"` – dotyk ekranu (wybudzenie z głębokiego snu), `"timer"` – wybudzenie przez timer, `"other"` – inne źródło wybudzenia, `"?"` – wartość spoza listy (błąd firmware) |
| `cpu_mhz` | uint | CPU clock of this moment [MHz] (`getCpuFrequencyMhz()`): 240 with the screen on; under `auto` (screen off on a display board, op. 2026-11-01) 80 or 240 |
| `cpu_mode` | string | CPU clock mode in effect: `"80"`, `"160"`, `"240"`, `"auto"`, `"?"` when the state could not be read (since 0.9.3) |

### `POST /api/power` 🔒

Ciało: `{"action": "screen_off" | "wake" | "deep_sleep"}`. Odpowiedź: `{"result": "<wynik>"}`.

| Wartość `result` | Znaczenie |
|---|---|
| `"accepted"` | żądanie przyjęte; zmiana stanu nastąpi natychmiast |
| `"already"` | openClu jest już w żądanym stanie |
| `"inhibited"` | zmiana wstrzymana przez aktywną blokadę (patrz `power.inhibit`) |
| `"invalid"` | akcja niedozwolona w bieżącym stanie (np. żądanie po wejściu w głęboki sen) |

`deep_sleep` on a board without the deep_sleep feature (e.g. `esp32s3-devkit-n16r8`): `409` + `field: "action"`,
„Głęboki sen jest niedostępny na tej płytce” (0.2.34); the deep-sleep settings stay valid there.

## Pamięć (`/api/status` → `memory`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `internal_free` | uint | wolna pamięć wewnętrzna (SRAM) teraz [B] |
| `internal_min` | uint | minimalna wolna pamięć wewnętrzna od startu [B] (najgorszy moment) |
| `internal_largest` | uint | największy wolny ciągły blok SRAM [B]; 0.5.2 (Z-726): the supervisor's heap walk every `cfg::kHeapBlockCheckPeriodMs` (5 s, esp_timer task), not a walk per request (a live walk only before the first measurement); the same in `/api/memory` and `/health/ready` |
| `internal_min_free` | uint | 0.5.2 (LITE 4c): the same figure as `internal_min`, under the name shared with `/api/memory` and `/health/ready` [B] |
| `internal_free_limit` / `internal_largest_limit` | uint | 0.5.2: thresholds of the board spec (`heap_min_free_internal`, `heap_min_block_internal`) [B]; below either one for `cfg::kHeapCheckPeriodMs` = `heap_low` (log line `internal memory low` / `back to normal` on each state change, restart after 5 min) |
| `stack_limit` | uint | 0.5.2: board spec `stack_min_free` (512 B on every board): a task with less free stack is `stack_low` (log line `task X stack low` once per state change) |
| `heap_low` | bool | 0.5.2: the internal memory shortage state (same as `diag.heap_low`) |
| `stack_low` | bool | 0.5.2: any task of `tasks[]` has `stack_low` |
| `psram_free` | uint | wolna pamięć PSRAM teraz [B] |
| `psram_total` | uint | całkowity rozmiar sterty PSRAM [B] (mniejszy niż układ: SDK mapuje XIP) |
| `psram_largest` | uint | largest free PSRAM block now [B] (0.1.263) |
| `psram_low` | bool | free PSRAM below `psram_low_threshold` (`cfg::kPsramLowFreeBytes`); the dashboard shows „Mało wolnej pamięci PSRAM” and the screen counts it as a Grenton issue (Z-187) |
| `psram_low_threshold` | uint | the threshold of `psram_low` [B] (256 KB) |

The keys are the same on every board (G6). A board without PSRAM (`board.features.psram` false, e.g. KC868-A8)
sends `psram_free`, `psram_total`, `psram_largest` = 0 and `psram_low` = false (the dashboard shows „PSRAM: brak
(płytka)”); the PSRAM keys are never left out. `/api/memory` follows the same rule (`psram` object with 0 figures and
no blocks).

## Assets partition (`/api/status` → `assets`, 0.1.265)

Start check of the `assets` flash partition (D-47: hi-res OLED fonts and skin JPEGs read in place, not copied to
PSRAM). Set at start and again by an upload (`POST /api/ota/assets`, 0.3.26); any state other than `ok` gives the dashboard warning „Brak czcionek i skórek
SmartPanela” (openClu works with the low-res OLED font and plain backgrounds). 0.2.33: the whole `assets` object
is absent on a board without the assets feature (no partition), and the hi-res fonts are required (`incomplete`
when missing) only on a board with SmartPanel.

| Field | Type | Meaning |
|---|---|---|
| `state` | string | `ok`, `no_partition` (old partition table), `map_failed`, `invalid` (no or another image; also after a failed upload), `damaged` (entries with a bad CRC, not used), `incomplete` (a hi-res font missing or of another size), `updating` (0.3.26: an upload rewrites the partition, nothing of it in use), `not_checked` |
| `error` | string | image check: `ok`, `too_small`, `bad_magic` (e.g. not flashed: erased 0xFF; an interrupted upload), `bad_version`, `bad_count`, `bad_header`, `bad_image_size`, `bad_table_crc`, `bad_entry`, `bad_entry_crc` (only after a refused upload; at start it is reported through `damaged`), `too_large`, `size_mismatch` (upload checks, 0.3.26) |
| `version` / `version_expected` | uint | format version found in the image (0 without a magic match) and the one the firmware expects |
| `checksum` | string | 0.3.26: content identity of the image in use – CRC32 of its entry table as 8 lowercase hex digits (u32 at offset 16 of `assets.bin`, covers every entry CRC); empty when no image is in use. `flash.py --ota` compares it with the set |
| `fonts` | uint | hi-res font sizes in use (0–3) |
| `skins` | uint | usable skin images |
| `bad_entries` | uint | entries with a bad CRC |
| `first_bad` | string | name of the first bad, missing or refused entry (e.g. `font/hires2`), empty when none |

## Skin background (`/api/status` → `skin_bg`, 0.2.6, Z-201)

Load state of the SmartPanel skin background. An image skin is copied from the `assets` partition through the flash
driver, checked against its CRC and decoded; a failed attempt is retried every 2 s, at most 3 attempts per skin
request, and a failed load is never shown (the screen keeps a black background). The dashboard shows „Tło skórki
SmartPanela nie wczytało się” when the loader gave up and „Ponowne wczytywanie tła skórki” while it retries.

Boards without the SmartPanel feature (0.2.32): `skin_bg` and the `clu` keys `smartpanel_input_dropped`,
`smartpanel_key_undelivered`, `smartpanel_key_handler_errors`, `smartpanel_key_remote_failed`,
`smartpanel_therm_ids_refused` and
`smartpanel_therm_req_dropped` are absent; the page treats a missing key as „no SmartPanel” and shows none of their
entries.

| Field | Type | Meaning |
|---|---|---|
| `skin` | string | requested skin id; empty on the service screen (no background requested) |
| `ready` | bool | the background of this request is loaded and shown |
| `failed` | bool | the loader gave up on this request (no more attempts until the skin is selected again) |
| `attempts` | uint | load attempts of this request (0 before the first) |
| `error` | string | cause of the last failed attempt: `none`, `no_memory` (PSRAM for the background, the decoder or the JPEG copy), `read_failed` (flash read failed or the copy did not match the entry CRC), `decode_failed` (JPEG decoder refused the image or its size is not 800 × 480) |

## Memory page (`GET /api/memory`, 0.1.264)

Read-only, no login (like `/api/status`). The web page „Pamięć” polls it every 5 s while it is shown. Blocks come
from the firmware memory registry: every named long-lived allocation (`psram::allocate` with an owner, listed until
it is freed), fixed buffers the owner reports (LCD frame and bounce buffers, log ring), the LVGL pool (`lvgl pool`, 0.2.14: reserved bytes, peak and limit), the Lua heap
and the Lua object tables (published by their task once per second). „Unattributed” is the heap in use that no row
covers (SDK, Wi-Fi/lwIP, short-lived and small blocks); it is never negative.

| Field | Type | Meaning |
|---|---|---|
| `sram`, `psram` | object | one heap each: internal RAM (`MALLOC_CAP_INTERNAL`) and PSRAM (`MALLOC_CAP_SPIRAM`) |
| `….total` / `free` / `largest` / `min_free` | uint | heap size, free now, largest free block, least free since boot [B] |
| `….used` | uint | `total − free` [B] |
| `….listed` | uint | sum of `blocks[].bytes` [B] |
| `….unattributed` | uint | `used − listed`, 0 when the list covers more [B] |
| `….blocks[]` | array | rows of this memory, largest first (equal sizes by name) |
| `….blocks[].name` / `owner` | string | block name and owner module (its log tag, e.g. `clu`, `mqtt`, `plugins` for the Lua object tables, `bsp`, `ui`) |
| `….blocks[].bytes` / `count` | uint | bytes and number of blocks or objects (0 for a heap use without blocks) |
| `….blocks[].item_bytes` | uint, optional | size of one object when all blocks of the row are equal (count × item) |
| `….blocks[].max_count` | uint, optional | maximum object count of an object table |
| `….blocks[].peak` / `limit` | uint, optional | peak and limit of a heap with a budget (`lua heap`, `lvgl pool`) [B] |
| `psram.lvgl` | object, optional | 0.2.14: LVGL own PSRAM pool (reserved at start, grown in chunks; missing while the screen is not running and on a board without a display) |
| `psram.lvgl.total` / `used` / `peak` / `free_biggest` | uint | pool size with the added chunks, bytes in use, peak use since start, largest free block [B] |
| `psram.lvgl.frag_pct` | uint | free-space fragmentation, `100 − 100 × free_biggest / free` [%] |
| `psram.lvgl.chunks` / `max_chunks` | uint | chunks added so far / allowed (`cfg::kLvglPoolMaxChunks`) |
| `psram.lvgl.at_limit` / `chunk_failed` | bool | free fell below the low-water mark with all chunks added / a chunk allocation failed (no growth after it) |
| `psram.xip` | object | code and constants of the image; with XIP from PSRAM (SDK high_perf) both are copied to PSRAM at boot, outside the heap |
| `psram.xip.text_bytes` / `rodata_bytes` | uint | `.flash.text` and `.flash.rodata` (linker ranges `_instruction_reserved_*`, `_rodata_reserved_*`) [B] |
| `psram.xip.text_in_psram` / `rodata_in_psram` | bool | `CONFIG_SPIRAM_FETCH_INSTRUCTIONS` / `CONFIG_SPIRAM_RODATA` |
| `psram.xip.text_pages` / `rodata_pages` / `page_bytes` / `bytes` | uint | 64 KB pages each section takes (0 when not copied), the page size, all pages in bytes |
| `psram.xip.assets_moved_bytes` | uint | 0.1.265: bytes of fonts and skins read from the `assets` partition instead of rodata (sum of its entry sizes; 0 when the image is not in use or the board has no assets feature) |
| `psram.xip.rodata_pages_before` / `rodata_pages_saved` / `saved_bytes` | uint | 0.1.265: pages rodata would take with that data inside, pages saved (`before − rodata_pages`) and the PSRAM they are [B] (D-47) |
| `flash.chip_bytes` | uint | flash chip size [B] (missing when the read failed) |
| `flash.partitions[]` | array | partition table order: `label`, `type` (`app`, `data`, …), `subtype` (`ota_0`, `nvs`, `spiffs`, … or `0x..`), `offset`, `size` |
| `flash.partitions[].running` | bool | app slots only: the image running now |
| `flash.partitions[].image_bytes` | uint, optional | app slots: image length from its header (read once per run; missing for an empty slot) |
| `flash.partitions[].fs_used` / `fs_total` / `fs_age_s` | uint, optional | the LittleFS partition while mounted [B]; 0.5.10 (Z-752): `fs_used` is the figure of the last walk of the file system and `fs_age_s` its age in seconds – the reply no longer walks the file system, the app loop walks it again when a reply asked for it and it is at least 30 s old (`cfg::kFsUsageMaxAgeMs`), so a figure is at most about 30 s plus one poll old; the card adds „stan sprzed N s” |
| `flash.partitions[].assets_used` | uint, optional | 0.1.265: the `assets` partition: size of the accepted asset image, 0 when none [B] |
| `flash.assets` | object, optional | absent on a board without the assets feature (0.2.33). 0.1.265: start check of the `assets` partition (D-47): `state`, `error` (as `/api/status` `assets`), `partition_size`, `image_bytes`, `data_bytes`, `entries`, `bad_entries`, `fonts` (hi-res sizes in use, of 3), `skins` |
| `flash.nvs` | object, optional | default NVS: `used_entries`, `free_entries`, `total_entries`, `namespaces` (missing when `nvs_get_stats` failed) |
| `registry.ready` / `in_psram` | bool | registry tables allocated / in PSRAM |
| `registry.tracked` | uint | blocks tracked now |
| `registry.dropped` / `missed` | uint | updates lost to a full table / to a lock timeout, since start; those bytes fall into `unattributed`; the page shows a note. 0.5.0: a snapshot row (object table, Lua heap, fixed buffer) refused at every refresh is counted once until it fits again (before, every once-a-second refresh counted it again) |
| `registry.rows_left_out` | uint | 0.5.0: snapshot rows left out of the full row table now (at most 16; refused or evicted at their last update); the page shows it in the note |
| `objects.bytes` | uint | 0.2.38: per-object state of the Grenton script: feature cells and texts, event lists and the object tables (value objects, thermostats, …), as of the last memory publish (once per second) [B] |
| `objects.internal_bytes` | uint | 0.2.38: the part of the per-object blocks that fell back to internal RAM (0 when PSRAM took every block) [B] |
| `stacks[]` | array | 0.2.7: task stacks of the firmware (`ui`, `net`, `clu`, `logcon`, `cluplug`, `cluio`, `httpd`, `loopTask`, `mqtt_task`; 0.2.22–0.5.4 also `dinsamp`; 0.5.26 `portal`, `running` from the first startupPortal exchange); 0.5.10 (Z-766): only the tasks the board's firmware has – no `ui` row on a board without a display; card „Stosy zadań” |
| `stacks[].name` / `bytes` | string / uint | task name and configured stack size [B] |
| `stacks[].running` | bool | the task exists (`mqtt_task` only while MQTT is configured) |
| `stacks[].psram` | bool | the stack is in PSRAM (`clu`, `httpd`, `cluio`, `cluplug`, `logcon` since 0.2.7, operator decision 2026-10-14); `false` = internal RAM |
| `stacks[].min_free` | uint | least free stack since the task started [B] (0 when not running) |
| `stacks[].stack_free` / `stack_low` | uint / bool | 0.5.2 (LITE 4c): `min_free` under the name of `/api/status` `tasks[]`, and whether it is below the board `stack_limit` (the card shows the figure in warn ink with „poniżej progu”); 0.5.10 (Z-766): always `false` while `running` is false |
| `internal_free`, `internal_min_free`, `internal_largest`, `internal_free_limit`, `internal_largest_limit`, `stack_limit`, `heap_low`, `stack_low` | – | 0.5.2: top level, the same keys and meaning as `/api/status` `memory` |
| `boot_steps[]` | array | 0.3.33 (Z-515): boot memory breakdown – one row per start step in the order the steps ended, the first measurement of each step only (a step that runs again later keeps its row); card „Pamięć zajęta przy starcie”. Figures of the whole internal heap: a task that allocates during another task's step adds to that step |
| `boot_steps[].name` / `owner` | string | step name (`log ring`, `supervisor`, `log console`, `settings`, `power and board`, `littlefs`, `network start`, `web server`; `ethernet driver`; `cluplug task`, `cluio task`, `plugin files`, `esp32 plugin`, `pcf857x plugin`, `mqtt plugin`, `1-wire plugin`, `rs485 and modbus`, `mqtt state`, `mqtt client`; `class catalogue`, `task`, `workspace`, `file store`, `module list`, `tree names`, `lua state`, `storage`, `scripts`, `sockets`) and owner module log tag (`app`, `net`, `cluplug`, `cluio`, `mqtt`, `clu`) |
| `boot_steps[].bytes` | int | internal RAM the step took: free before − free after [B]; negative when it freed more than it took |
| `boot_steps[].free_after` | uint | free internal RAM right after the step [B] |
| `boot_steps[].largest_after` | uint | 0.5.2 (LITE 4c): largest free internal block right after the step [B], on every board (a board without PSRAM also logs each row `step <owner>/<name> took N B, free N B, largest N B`) |
| `boot_steps_dropped` | uint | steps lost to a full table (40 rows) or a lock timeout |
| `web_replies[]` | array | 0.5.4 (Z-743): every route that answered since boot, in registration order: `method` (`GET`, `POST`, …), `uri` (the registered path, `/*` for the page files) and `peak`, the largest drop of the internal free RAM during one of its requests [B] (free at the start of the request minus the lowest free RAM sampled before and after every chunk sent, after every section written and at the end; it includes what lwIP still holds of the data sent).  Routes without a request are left out |

Errors: 503 `{"error": "Brak pamięci na odpowiedź"}` when the work block cannot be allocated.

### `GET /api/memory/heap?from=<address>` (0.5.4, Z-742)

Read-only, no login.  One page of the used blocks of the internal heap (`MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT`) at or
above `from` (decimal; 0 or missing = from the start), the lowest 128 addresses (`cfg::kHeapPageBlocks`), from one
walk of the heap under its lock (a few ms).  Two full walks (before and after an MQTT session) list the blocks the
session left allocated (remote row LITE-14.1).  The walk's own page buffer and the blocks of the request itself
(chunk buffer, section document, lwIP buffers) are in the list too.

```json
{"from": 0, "blocks": [[1073421320, 96], [1073421424, 32]], "bytes": 199720, "next": 1073421425}
```

| Field | Type | Meaning |
|---|---|---|
| `from` | uint | the address asked for |
| `blocks[]` | array | `[address, size]` of each used block at or above `from`, in address order; size as the heap walk reports it [B] |
| `bytes` | uint | sum of the sizes of every used block at or above `from`, also of those past this page [B] |
| `next` | uint | `from` of the next page (one past the last listed address); 0 on the last page |

Errors: 503 `{"error": "Brak pamięci na odpowiedź"}` when the page buffer (1 KB) cannot be allocated.

## Sprzęt (`/api/status` → `hw`)

0.2.33: a key of a part the board does not have is absent (absent, not failed): `i2c` and `i2c_errors` without a
board I2C bus in the spec, `expander`, `display` and `ui` without the display feature, `touch` and `touch_id`
without the touch feature (ESP32-S3 DevKitC-1: `hw` is `{"chip_rev": …, "devices": []}`); `expander` follows the board's
I/O expander (`has_expander`), not the display feature. The page shows only the keys present.

| Pole | Typ | Znaczenie |
|---|---|---|
| `i2c` | bool | magistrala I2C płytki wstała |
| `expander` | bool | ekspander portów CH422G jest dostępny na I2C (0.14.7: live, `true` again once a retry after a failed start succeeds) |
| `display` | bool | sterownik wyświetlacza zainicjowany |
| `touch` | bool | panel dotykowy GT911 zainicjowany (0.14.7: `false` while 3 or more reads in a row failed) |
| `ui` | bool | zadanie `ui` działa |
| `ui_memory_low` | bool | 0.14.7, only with the display feature: the LVGL pool of the screen could not grow (the last chunk allocation failed, retried every 10 s) or all its chunks are used below the low-water mark; a new screen view may fail to build. Dashboard warning „Brak pamięci na ekran” |
| `i2c_errors` | uint | liczba błędów magistrali I2C od startu |
| `rtc` | bool | 0.5.14, only on a board with the `rtc` feature: the board RTC (PCF85063; DS3231 on the KC868-A2v3, 0.5.17) answered at the last access (boot read, then every write after SNTP / `SetDateTime`); since 0.5.16 a working chip without a valid time is `true` (Z-786) |
| `rtc_time_valid` | bool | 0.5.16, only with the `rtc` feature: the RTC holds a valid time (restored at boot or written after SNTP / `SetDateTime`); `false` with `rtc` true is a dashboard warning, not a fault (operator 2026-10-23, Z-786) |
| `touch_id` | string | identyfikator produktu GT911, np. `"911"` (obecne tylko gdy `touch` jest `true`; nie czytane przez stronę) |
| `chip_rev` | uint | chip revision (0.2.35): `esp_chip_info` revision, major × 100 + minor (e.g. `2` = v0.2) |
| `devices[]` | array | (0.2.35) `{"id","title","ok"}`: the I2C devices of the board spec (`ok` false – no driver yet), then the bsp chips the board has: `ch422g` „Ekspander CH422G” (when the expander is present), `gt911` „Dotyk GT911” (touch feature), `lcd` „Ekran RGB 800×480” (display feature), `pcf85063` „Zegar RTC PCF85063” (0.5.14, `rtc` feature) or, by the chip of the board spec, `ds3231` „Zegar RTC DS3231” (0.5.17, KC868-A2v3), `ssd1306` „Wyświetlacz OLED SSD1306” (0.5.28, `oled_service` feature, KC868-A2v3: `ok` false when openClu did not answer at boot or its last transfer failed; Z-793). Devkit: `[]` |

`expander`, `display` and `touch` are still sent next to `devices[]`: the page reads `devices[]` for the chip list and
`touch` for the screen wake setting.

## Płytka – stan (`/api/status` → `board`, 0.2.35)

```json
"board": {"id": "waveshare-s3-lcd43", "title": "Waveshare ESP32-S3-Touch-LCD-4.3", "variant": "n16r8",
  "chip": "esp32s3", "env": "waveshare-s3-lcd43-n16r8", "flash": {"build": 16777216, "chip": 16777216},
  "psram": {"build": 8388608, "found": 8388608}, "ota": true, "fs_bytes": 4063232,
  "features": ["display", "touch", "smartpanel", "assets", "deep_sleep", "backlight_channel", "wifi", "mqtt_tls",
               "onewire", "rs485", "modbus", "i2c_expander", "adc_value", "lua", "psram"],
  "identities": ["clu", "gate-modbus"], "module_set": {"fixed": false, "locked": false, "open": false},
  "net": {"uplinks": ["wifi"], "ap_modes": ["fallback", "off"]}, "devices": [], "checks": [],
  "limits": {"modules": {"max": 48, "used": 1}, "sensors": {"max": 160, "used": 0},
             "object_slots": {"max": 400, "used": 37, "peak": 37},
             "lua_heap": {"max": 2097152, "used": 180000, "peak": 210000},
             "coroutines": {"max": 256, "used": 2, "peak": 5}, "mqtt_channels": {"max": 16, "used": 0},
             "modbus_channels": {"max": 32, "used": 0}, "uart": {"max": 2, "used": 0},
             "onewire": {"max": 1, "used": 0}, "i2c": {"max": 1, "used": 0},
             "devices_json": {"max": 65536, "used": 120}}}
```

| Field | Meaning |
|---|---|
| `id`, `title`, `variant`, `chip` | board spec id and name, module variant id, chip family (`esp32`, `esp32s3`, `esp32p4`) |
| `firmware` | (0.5.19) firmware class of the image, from its variant: `"full"` (CLU emulation with the Lua engine), `"lite"` (CLU emulation with the static engine) or `"tfbus"` (openClu as one TF-Bus module, no CLU emulation; docs/tfbus-spec.md 1.3) |
| `env` | PlatformIO env the image was built with (`OPENCLU_ENV`, e.g. `"waveshare-s3-lcd43-n16r8"`) |
| `flash.build` / `flash.chip` | flash size of the variant / physical flash found on the chip [B] (0 = not read) |
| `psram.build` / `psram.found` | PSRAM of the variant / PSRAM found [B] (0 unless the PSRAM initialized at boot) |
| `ota`, `fs_bytes` | the variant has OTA slots; size of its LittleFS partition [B] |
| `features` | snake-case names of the board features that are on (0.3.33–0.3.36 also `service_console`; since 0.3.37 the port 24 console is on every board; since 0.5.2 `lua` = Lua engine, `psram` = PSRAM on every variant; since 0.5.14 `rtc` = board RTC chip, e.g. Waveshare ESP32-S3-RS485-CAN, which lists `"lua", "psram", "rtc"`; since 0.5.19 the class facts `clu` = CLU emulation (full and lite images), `tfbus_slave` = openClu as one TF-Bus module (tfbus image), `mqtt` = MQTT plugin; since 0.5.17 `eth_spi` = the Ethernet chip is a W5500 on SPI instead of the RMII EMAC, KC868-A2v3, which lists `"ethernet", "mqtt_tls", "onewire", "rs485", "modbus", "i2c_expander", "adc_value", "lua", "psram", "rtc", "eth_spi"`; since 0.5.27 `usb_console` = the log console is the native USB-Serial-JTAG port instead of UART0, KC868-A2v3 only; since 0.5.28 `oled_service` = the SSD1306 service OLED, KC868-A2v3 only; since 0.9.7 `ws_push` = the WebSocket status push `GET /api/ws`, every full and tfbus class, never lite) |
| `tfbus_modules` | 0.5.20, tfbus class only (no key elsewhere): the TF-Bus module types the board offers as `tfbus_module` values, in the order `io_din8`, `din_mini`, `smartpanel` (Waveshare RS485-CAN: `["din_mini"]`) |
| `identities` | identities the board can take: `["clu"]`, plus `"gate-modbus"` on a board with the `rs485` and `modbus` features (0.3.11); `[]` in a tfbus image (0.5.19) |
| `module_set.fixed`, `module_set.locked` | (0.5.9) from the board spec's module set: `fixed` = the module list is the board's own set (no add, remove, type or SN change), `locked` = names, port bindings and bound 1-Wire sensors cannot change either; the server refuses such writes (`/api/clu/devices` errors `FixedModules`, `FixedBinding`, `FixedSensor`), the page shows the modules and the board read-only. KC868-A8: both `true`; every other board: both `false`. `module_set.open` (0.5.17, Z-794): further modules may follow the fixed ones (the fixed ones still cannot be removed or change type or SN); KC868-A2v3: `fixed` true, `locked` false, `open` true; every other board `false`. Same values as `fixed`/`locked`/`open` of `GET /api/clu/devices` |
| `net.uplinks`, `net.ap_modes` | Ethernet boards (KC868-A8, KC868-A2v3) `["eth"]` / `["service"]` (boards without the feature `wifi`: `service` = service mode without an AP), others `["wifi"]` / `["fallback","off"]` (`"auto"` only for a future board with both links; none at 0.2.57); the allowed values of `net_uplink` / `ap_mode` |
| `devices[]` | I2C devices of the spec `{"id","title","state"}`; `state` is the PCF857x plugin state (`ok`, `no_ack`, `pin_conflict`, `addr_conflict`, `off`), `"no_driver"` on a board without the `i2c_expander` feature |
| `checks[]` | boot check results `{"id","level","suggest_env"}`, empty on an exact match: `chip_mismatch` (error), `flash_smaller_than_variant` (error; partitions beyond the chip – LittleFS, core dump – are not mounted), `flash_larger_than_variant` (warn), `partition_beyond_flash` (error), `psram_missing` (error, 0.3.37: the chip has no PSRAM although its variant has; `psram_unexpected` before); `suggest_env` = env of the same board whose variant matches the chip (flash size and PSRAM presence), `null` when none |
| `limits` | every limit `{"max","used"}`, plus `peak` (most since start) for `object_slots`, `lua_heap`, `coroutines`. `modules`/`sensors`: TF-Bus modules and 1-Wire sensors of the module list; `object_slots`: objects of the last script load; `lua_heap`: the Lua allocator; `coroutines`: Lua jobs; `mqtt_channels`; `modbus_channels` (channels of `/plugins/modbus.json`, 0.2.55); `uart`/`onewire`/`i2c`: `max` = most plugin buses of the kind, `used` = configured buses of the kind (enabled or not; `uart` counts the board's own RS485 UART, which holds UART1 on the Waveshare); `devices_json`: size of the module list JSON [B] |

## Zasoby płytki (`/api/status` → `board_resources`, 0.2.39)

```json
"board_resources": {"rev": 3, "conflicts": [{"gpio": 6, "owners": ["esp32:gpio6", "onewire:ow1"]}],
  "warnings": [{"gpio": 3, "code": "strapping_input", "owner": "esp32:gpio3"}]}
```

`conflicts` – pins two saved configurations claim (written by hand or restored); at start both claimants lose the
pin (docs/clu-plugins.md 4.3); the dashboard shows a fault per pin. `warnings` – `strapping_input` (boot pin used as
an input), `no_pull` (input without an internal pull-up); the dashboard shows them as information. `busy: true` when
a configuration could not be read.

## Zadania (`/api/status` → `tasks[]`)

Tablica obiektów. Jeden wpis na każde zadanie FreeRTOS projektu plus `httpd`. 0.5.26: `portal` (startupPortal exchange, Z-853) appears from the first exchange on (the task starts then).

| Pole | Typ | Znaczenie |
|---|---|---|
| `name` | string | nazwa zadania FreeRTOS, np. `"ui"`, `"net"`, `"clu"`, `"httpd"` |
| `core` | int \| string | numer rdzenia przypisania (0 albo 1); `"any"` – bez przypisania |
| `stack_free` | uint | wolny zapas stosu zadania [B] (minimum od startu); 0.5.2 (Z-726): from the supervisor's stack check every `cfg::kHeapCheckPeriodMs` (5 s, app loop), live only before the task's first check; `stack_low` here, in `memory` and in `/health/ready` uses the same figure |
| `stack_low` | bool | 0.5.2 (LITE 4c): `stack_free` below the board `memory.stack_limit`; the dashboard shows the warning „Mało wolnego stosu zadania” and the lowest stack in „Pamięć” → „Najmniej stosu” |

## Diagnostyka systemu (`/api/status` → `diag`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `crash_streak` | uint | liczba kolejnych restartów awaryjnych; 0 = żadnego od ostatniego udanego uruchomienia |
| `heap_low` | bool | `true` – wolna pamięć wewnętrzna spadła poniżej progu bezpieczeństwa; pulpit pokazuje ostrzeżenie |
| `prev` | object | obecne tylko po restarcie awaryjnym (`reset_reason` zawiera `"watchdog"` lub `"panic"`): dane watchdoga z poprzedniego uruchomienia; może zawierać `task` (string), `stage` (string), `feed_age_ms` (uint) – dane winowajcy, oraz `tasks[]` – stan wszystkich zadań |
| `log_lost` | uint | liczba wpisów dziennika utraconych przez pełny bufor od startu (nie czytane przez stronę) |
| `log_uart_dropped` | uint | 0.2.7: log lines the log console never printed because the log ring overwrote them before the 1 KB transmit buffer had room, since start; since 0.5.27 on the KC868-A2v3 (log console on the native USB port, Z-792) also the lines skipped while no USB host was connected (the lines stay in the web log while the ring holds them; not read by the page) |
| `log_idf_raw` | uint | 0.3.9: ESP-IDF log lines stored as their raw format text (not formatted) because the logging task had less than 2560 B of free stack (1536 B in 0.3.9 before the merge review) (Z-546), since start; above 0 the dashboard shows a warning |
| `reset_reason` | string | taka sama wartość jak `device.reset_reason` (nie czytane przez stronę) |
| `safe_mode` | bool | same value as `device.safe_mode.active` (stays a bool; not read by the page) |
| `ota_pending` | bool | taka sama wartość jak `device.ota_pending` (nie czytane przez stronę) |

## Uwierzytelnianie (`/api/status` → `auth`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `enabled` | bool | `true` – hasło administratora jest ustawione (since 0.11.0 also a clear password of an older firmware waiting for its migration); `false` – no password yet: the setup gate refuses every API route except setting it (the page shows the form „Ustaw hasło administratora”) |

## Login check (`GET /api/auth`)

0.11.0 (Z-915, shared login): no session needed, always `200`, also before the first password. The page calls it on
start and after a login, setup, logout or password change.

| Field | Type | Meaning |
|---|---|---|
| `passwordSet` | bool | an admin password is set; `false` – openClu accepts only `POST /api/setup` |
| `loggedIn` | bool | the request carries a valid session cookie; always `false` without a password |

## Web server: refused JSON responses, load (`/api/status` → `web`, 0.3.7, 0.5.2)

| Field | Type | Meaning |
|---|---|---|
| `json_overflow` | number | responses refused since start because their JSON document ran out of memory while it was built (fields would be missing); each such request got `500` `{"error":"za mało pamięci na odpowiedź"}` and one log line `http: json overflow (out of memory) in <uri> - 500`; above 0 the dashboard shows an attention item |
| `json_nomem` | number | 0.5.36 (Z-861): request bodies refused since start because parsing their JSON ran out of memory; each such request got `503` `{"error":"brak pamięci na przetworzenie zapytania"}` (before 0.5.36: `400` „niepoprawny JSON”) and one log line `http: json parse out of memory in <uri> - 503`; above 0 the dashboard shows an attention item |
| `auth_refused` | number | 0.5.36 (Z-861): refusals the login sent since start; since 0.11.0 (shared login, Z-915) every refusal of the login module (cross-site `403`, setup gate `401`, missing session `401`, unreadable store `503`, lockout `429`); logged at most once a minute per kind with their number in brackets, e.g. `auth: login required /api/config (5)`; above 0 the dashboard shows an information item |
| `auth_failed` | number | 0.5.43 (Z-872): wrong passwords since start; since 0.11.0 at `POST /api/login` and as the current password of `POST /api/password`; above 0 the dashboard shows an item |
| `auth_locked` | number | 0.11.0 (Z-915, replaces `auth_throttled`): logins answered `429 {"error":"za dużo prób, spróbuj za kilka minut"}` since start: 5 wrong passwords from one source IPv4 lock its logins for 5 minutes, 8 sources remembered; one log line per lockout; above 0 the dashboard warns |
| `paced` | number | 0.5.2 (Z-726): requests since start after which the web server paused because the idle task of its core (core 0) got less than the board's floor (`board_spec` `http_idle_min_permille`, 250 ‰ on every board) over the last 50 ms window (`cfg::kHttpPaceWindowMs`); each pause at most 100 ms (`cfg::kHttpPaceMaxPauseMs`); a request after a quiet time of more than 200 ms is never paused. Grows only under back-to-back clients |
| `status_build_us` | number | 0.5.2 (Z-726): duration of the last build of this reply (sections, JSON and its serialisation) [µs]; since 0.5.4 the reply is sent while it is built (Z-743), so the figure covers the build and the send; 0 before the first build is finished (the reply that carries it was built after it) |
| `status_cached` | number | 0.5.2 (Z-726): `/api/status` replies sent from the reply cache since start: a request within 250 ms (`cfg::kStatusCacheMs`) of the last build, with no request of another method than GET in between, gets the same reply (the same bytes, so also the same `uptime_s` and `cpu`); the kept reply is freed one period after its build (app loop).  0.5.4 (Z-743): only on a board whose spec gives the cache room (`status_cache_bytes`: 32 KB of PSRAM on the S3 boards, a longer reply is not kept); the KC868-A8 keeps no copy (0 KB), so there the figure stays 0 and every request builds a new reply |

## Stored settings (`/api/status` → `config`, 0.5.43)

| Pole | Typ | Znaczenie |
|---|---|---|
| `fields_reset` | array of string | 0.5.43 (Z-870): names of stored settings fields that failed validation at start and run on their default value (at most 8, `settings::kStoredFieldResetMax`; more bad fields make the whole record unreadable, `device.config_unreadable`); the other stored fields are kept, each replaced name is logged once (`config: stored <name> invalid - default used`); the record in NVS is not rewritten until the user saves (then the list is empty; automatic saves of Lua/OM stay in RAM meanwhile); a reset `clu_pass` is never generated and saved: the Secret Key is derived from the MAC in memory only, like with `config_unreadable`; the dashboard names the fields |
| `nvs_erased` | bool | 0.5.43 (Z-870): the NVS was erased under existing files at this start (the marker key in the NVS namespace `panel_boot` is gone while the marker file `/boot.mark` on the storage survived): settings, Secret Key and keys of this openClu were lost; `/health/ready` `nvs` degraded; the dashboard and the device System tab show it. A first start (no markers, also the first start of 0.5.43) is not reported |
| `nvs_low` | bool | 0.5.43 (Z-870): fewer than 96 free NVS entries (`cfg::kNvsFreeEntriesWarn`: a rewrite of the settings record needs about 80); the self-test `nvs` line warns below the same figure; absent when NVS gives no figure; the dashboard warns |

## Zrzut pamięci – stan (`/api/status` → `coredump`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `present` | bool | `true` – w partycji `coredump` jest zapisany zrzut pamięci |
| `size` | uint | rozmiar zrzutu [B]; pole nieobecne gdy `present` jest `false` |

## Autotest (`POST /api/selftest`) 🔒

Nie ma ciała. Uruchamia jednorazowy test sprzętu i konfiguracji systemu (trwa < 1 s; kilka ms bez ekranu, kilkadziesiąt ms z pomiarem PSRAM ekranu). Odpowiedź:

```json
{"overall": "pass", "duration_ms": 54,
 "results": [{"name": "psram", "status": "pass", "detail": "8192 KB, sterta 6336 KB, test 64 KB: 0 błędów"}]}
```

| Pole | Typ | Znaczenie |
|---|---|---|
| `overall` | string | najgorszy wynik ze wszystkich sprawdzeń: `"pass"`, `"warn"`, `"fail"` |
| `duration_ms` | uint | czas trwania autotestu [ms]; strona opisuje go jako „ułamek sekundy” |
| `results[]` | array | tablica wyników poszczególnych sprawdzeń |
| `results[].name` | string | nazwa sprawdzenia, np. `"psram"`, `"flash"`, `"partycje"`, `"rollback"`, `"nvs"`, `"ram"`, `"ch422g"`, `"gt911"`, `"i2c"`, `"lcd"`, `"lcd_psram"`, `"wifi"`, `"ethernet"`, `"czas"`. Per board (0.5.5, Z-750): the list follows the board features and network interfaces at build time, so every item maps to a feature the board has: `psram` only on a variant with PSRAM; `lcd`, `lcd_psram`, `ch422g`, `gt911` only with the display; `i2c` only with a board I2C bus; `wifi` only with the `wifi` feature and a Wi-Fi interface (Wi-Fi mode, network, RSSI; while the Ethernet uplink runs, net mode `eth` of 0.5.9, pass „nieużywane (łącze Ethernet)”); `ethernet` only with the `ethernet` feature and the interface of its driver (RMII, or a W5500 with `eth_spi`, 0.5.17) (detail: `<ip>, 100 Mb/s full` or `brak łącza` / `łącze bez adresu IP` / `łączenie` / `PHY nie odpowiada`, then `, zaniki łącza: <n>` and, when the PHY registers were read, `, PHY: <stan>`; `fail` when the PHY does not answer, `warn` without a link, without an address or after at least one link loss); flash compared with the built variant; `partycje` passes „bez OTA” on a variant without OTA. Items per board: Waveshare S3 LCD 4.3 – psram, flash, partycje, rollback, nvs, ram, ch422g, gt911, i2c, lcd, lcd_psram, wifi, czas; ESP32-S3 DevKit – psram, flash, partycje, rollback, nvs, ram, (i2c), wifi, czas; KC868-A8 – flash, partycje, nvs, ram, i2c, ethernet, czas |
| `results[].status` | string | wynik sprawdzenia: `"pass"` – w porządku, `"warn"` – ostrzeżenie, `"fail"` – błąd |
| `results[].detail` | string | opis wyniku po polsku, np. wartości zmierzone lub przyczyna błędu |

Odpowiedź POST: `{"ok":true,"changed":<bity>,"network_restart":bool}`. Nieznane pola są
ignorowane, więc kopię zapasową przywraca się, wysyłając jej treść na `POST /api/config`.

## Akcje modułu Grenton (`/api/clu/restart`, `/api/clu/forget`, `/api/clu/storage/release`)

Trasy `restart` i `forget` wymagają logowania, nie mają ciała i odpowiadają `200 {"ok": true}`, gdy zadanie
`clu` przyjęło żądanie; samą pracę wykonuje ono w najbliższym obiegu (wynik w dzienniku
i w `/api/status` → `clu`). `503 {"error": "emulacja CLU nie działa"}`, gdy zadanie nie
działa (integracja wyłączona albo start się nie udał).

- `POST /api/clu/restart` – wczytuje od nowa `om.lua` i `user.lua` z woluminu `a:`
  (jak po wysłaniu projektu z OM). Obiekty wracają do stanu początkowego, Storage zostaje.
- `POST /api/clu/forget` – openClu wraca do fazy fabrycznej, jakby nigdy nie był w projekcie:
  kasuje klucz projektu (RAM i NVS), pliki woluminów `a:` i `m:` (w tym dziennik CLU),
  `/user-storage.txt` i wartości Storage, adres nadany przez OM (`om_ip_*`) i wynik ostatniego
  `req_set_clu_ip`. Zostają ustawienia openClu (SN, Secret Key, sieć) i lista modułów
  `devices.json`. Skrypty wczytują się ponownie i nie znajdują plików (`lua.state` = `idle`).
  Gdy żądanie `forget` i `restart` przyjdą w jednym obiegu, wykonuje się tylko `forget`.
- `POST /api/clu/storage/release` (0.5.43, Z-874 A3-03) – only while `clu.storage_save_blocked` is true:
  body `{}` retries keeping the unreadable Storage file aside as `/user-storage.bad`; `{"overwrite": true}` does the
  same and, when that fails again, lets the next save replace the unreadable file (the dashboard button
  „Zwolnij zapis” sends this after a confirmation).  `200 {"ok": true}` when the grenton task took the request (the
  result shows in `clu.storage_save_blocked` and the log), `400 overwrite musi być true albo false`
  (`field: overwrite`), `409 zapis Storage nie jest zablokowany`, `503 emulacja CLU jest zajęta – spróbuj
  ponownie` (status lock busy), `503 emulacja CLU nie działa`.  Unlike the two routes above it has a JSON body.

Osobnej trasy `GET /api/clu` nie ma: ten sam stan jest w `/api/status` → `clu`
(strona czyta jedno zapytanie zamiast dwóch).

## Moduły TF-Bus (`/api/clu/devices`)

Moduły TF-Bus i czujniki 1-Wire (D-22). GET nie wymaga logowania. PUT wymienia całą listę.
Limit ciała PUT to 65536 B (0.2.26, was 8192 B). Since 0.2.26 (P-11) the list holds at most 48 TF-Bus modules and
160 1-Wire sensors like the CLU, counted apart: 400 „za dużo pozycji: najwyżej 48 modułów TF-Bus i 160 czujników
1-Wire” with `field` `modules` (49th module) or `sensors` (161st sensor).

```json
{"schema": 1, "rev": 4, "panel_sn": 100000002,
 "types": [{"name": "IO_MODULE_DIN_8", "ports": [{"id": "dout0", "kind": "out"}]}],
 "modules": [{"type": "IO_MODULE_DIN_8", "sn": 100000003, "name": "IO_MODULE_DIN_8",
              "ports": {"din0": "esp32/gpio6", "dout1": "esp32/backlight"},
              "names": {"din0": "x100000003_DIN_01", "dout1": "x100000003_DOUT_02"}}]}
```

`names` (tylko w GET) – nazwy portów z drzewa projektu w Object Managerze, wzięte z komentarzy
`-- NAME_IO <nazwa>=<symbol>` wczytanego `om.lua` (F-45). Port bez nazwy nie występuje; bez wczytanych
skryptów moduł nie ma `names`. PUT pomija to pole.
GET errors: 503 „lista modułów jeszcze niegotowa” (no list published yet, or the lock wait ran out), 500 „lista
modułów jest uszkodzona”.  Since 0.5.4 (Z-743) the reply is streamed: the stored list is read one module at a time
and the names one port at a time; when the list is replaced by a save while it is sent, the reply is cut (503
„lista modułów zmieniona w trakcie odczytu” when nothing was sent yet), and a port whose name lookup finds the lock
busy is left out of `names`.

Types (0.1.249): `IO_MODULE_DIN_8`, `SMART_PANEL_FM_4`, `ANALOG_DIN`, `DIGITAL_INPUT_MINI_FM`, `ONE_WIRE`.
Every type has `one_wire` (a 1-Wire sensor), `hub` (may carry 1-Wire sensors) and `sn_max` (2147483647,
4294967295 for `ONE_WIRE`). A numeric port has `value` (`voltage`, `analog_in`, `analog_out`,
`temperature`, `light`), `unit` (`V`, `°C`, `%`) and `min` / `max` (range of the CLU feature), e.g.
`{"id": "ain0", "kind": "value", "value": "analog_in", "unit": "V", "min": 0, "max": 10}`.
Since 0.1.250 `SMART_PANEL_FM_4` has the value ports `temp` (PANELSENSTEMP, 0–45 °C) and `light`
(PANELSENSLIGHT, 0–100 %), so an MQTT input channel can feed them.
Since 0.10.4 `SMART_PANEL_FM_4` identifies itself to the CLU (config.txt, CONFIG.JSON, DIAGNOSTIC_PACK) with
hwVer 1, fwVer 7.0.3, fwApiVer 7 and diagnostic voltage 0.0 V (P-3).
A `ONE_WIRE` module has `"hub": <SN of a DIGITAL_INPUT_MINI_FM or ANALOG_DIN of the list>`, at most 20
sensors per hub; other modules have no `hub`. Errors 400 (`field` = `modules[i].hub`): „czujnik 1-Wire:
wybierz moduł, do którego jest podłączony”, „czujnik 1-Wire: moduł nadrzędny musi być na liście
(DIGITAL_INPUT_MINI_FM albo ANALOG_DIN)”, „czujnik 1-Wire: najwyżej 20 czujników na jednym module”,
„moduł nadrzędny podaje się tylko dla czujnika 1-Wire”. `schema` stays 1: a file without `hub` loads
as before.
Since 0.2.30 `types` lists only the module types the board offers (every type on the Waveshare board;
`SMART_PANEL_FM_4` only on a board with the SmartPanel feature). A PUT with a type the board does not offer gets
400 `ModuleTypeNotOnBoard` „Typ modułu {typ} jest niedostępny na tej płytce” (`{typ}` = the type name, `field` =
`modules[i]`, that module); a `devices.json` with such a module is refused at start like any invalid file (since
0.10.4 an empty list on a board without a fixed module set, P-8; before: one default `IO_MODULE_DIN_8`); since 0.3.43 the refusal is shown on the dashboard (`clu.devices_file_rejected`,
`devices_file_reason`).
Since 0.2.49 the list follows the board limits (`board.limits`; the CLU's 48 TF-Bus modules, 160 sensors, 20 per hub
on the S3 boards). More TF-Bus modules than the board limit (but at most 48) gives 400 `TooManyModules` „Limit tej
płytki: {n} moduły TF-Bus” (`field` = `modules[i]`, the first extra TF-Bus module); the sensor messages name the
board numbers („za dużo pozycji: najwyżej {n} modułów TF-Bus i {m} czujników 1-Wire”, „czujnik 1-Wire: najwyżej {k}
czujników na jednym module”). `GET /api/plugins/onewire/sensors` `limits` gives the board numbers.

`kind` to `in`, `out`, `value` albo `value_out` (analog output). `ports` przypisuje portowi podpięcie (`target`, najwyżej 33 znaki):
`<wtyczka>/<kanał>` (np. `esp32/gpio6`, docs/clu-plugins.md 4.4; since 0.2.55 also `modbus/<id>`, a Modbus channel,
docs/clu-plugins.md 16). Port bez podpięcia nie występuje
w `ports`. Podpięcie do kanału, którego nie ma, który jest wyłączony albo ma niezgodny rodzaj, nie
jest błędem zapisu – pokazuje je `GET /api/plugins/state` (`binding_issues`). Numer seryjny modułu
jest z zakresu 1…2147483647 (czujnik 1-Wire 1…4294967295), unikalny i różny od `panel_sn`. Po zapisie Object Manager widzi zmianę
po „Odśwież moduły”. Zakładka strony to „Moduły”.

`rev` rośnie przy każdym zapisie. PUT z polem `rev` innym niż bieżące dostaje
`409 Lista modułów zmieniła się – odśwież` (`field` = `rev`); PUT bez `rev` nie jest sprawdzany.
Since 0.5.11 (Z-772) the PUT body streams into the parser through a 256 B buffer (`cfg::kHttpStreamChunkBytes`):
the whole body is never held, and only the members the list needs are kept (`schema`, `rev`, `modules` and of
each module `type`, `sn`, `hub`, `name`, `ports`; `types`, `names` and every other member of a GET reply sent back
are dropped while parsing).  Once `schema` 1 and a stale `rev` (plain digits) are read, the request is answered
with the 409 at once and the rest of the body is not read (a broken rest of that body is then not reported).  The
body limit is the board's `devices_json_bytes` (6 144 B on the KC868-A8, 65 536 B on the S3 boards); a body at or
above it gets 413.  Internal RAM of a save on the KC868-A8 (11 modules, body 5 098 B): route peak 2.9–4.3 KB (0.5.10: 14 276 B), a
stale-rev refusal 0.8 KB (0.5.10: 13 148 B).

Fixed module set (0.3.35, board spec `module_set`, operator 2026-10-16; no board of 0.3.37 has one). GET has
`fixed` (true: the
board always has exactly the modules of its spec, in that order, with the serial numbers openClu gives them;
no add or remove) and `locked` (true: their names and port bindings are those of the board table too); both are
`false` on a board whose list is configured on the page (Waveshare, DevKitC). A PUT that adds, removes or changes
such a module (type, SN; with `locked` also the name) gets 400 `FixedModules` „zestaw modułów tej płytki jest stały
– nie można dodać, usunąć ani zmienić modułu” (`field` = `modules[i]`, `modules[i].name` or `modules` for a missing
one); with `locked` a changed binding gets 400 `FixedBinding` „podpięcia portów tej płytki są stałe – nie można ich
zmienić” (`field` = `modules[i].ports.<id>`), and a removed 1-Wire sensor or one with another hub or source gets 400
`FixedSensor` „czujnik 1-Wire tej płytki nie może zostać odpięty ani przeniesiony” (`field` = `modules[i]`, its
index in the stored list). New sensors may be bound (the hub is the board's `DIGITAL_INPUT_MINI_FM`). At start a
`devices.json` is brought to the set (other modules dropped, their sensors moved to the hub); a missing file gives the
set with its table bindings.

Open set and locked bindings (0.5.17, KC868-A2v3, operator 2026-10-23, Z-794). GET also has `open` (true: further
modules may follow the fixed ones; the fixed ones keep their position, type and SN), `fixed_count` (the first
`fixed_count` TF-Bus modules of the list are the fixed ones; 0 without a set) and `locked_bindings` – the ports wired
on the board, `[{"module": n, "port": "dout0", "target": "esp32/gpio40"}, …]` (`module` = position of the fixed
module among the TF-Bus modules), `[]` on a board without them; every key on every board. A PUT that changes or
removes a locked binding gets 400 `FixedBinding` „podpięcia portów tej płytki są stałe – nie można ich zmienić”
(`field` `modules[i].ports.<id>`) also on a set that is not locked; at start a `devices.json` that differs is brought
back to the board targets. KC868-A2v3: `open` true, `locked` false, `fixed_count` 1, four locked bindings (`dout0`
→ `esp32/gpio40`, `dout1` → `esp32/gpio39`, `din0` → `esp32/gpio16`, `din1` → `esp32/gpio17`); the page shows them
read-only („stałe podpięcie płytki”) and offers „Dodaj moduł” after the fixed module.

Built-in modules (0.14.0, op. 2026-11-09, Z-936). `locked` now means: the fixed modules of the set are locked (name
and every port, an unlisted port empty) and, with `open`, the modules after them stay fully configurable. Every
binding of a locked set is locked, so `locked_bindings` lists all of them (KC868-A8: 18 entries, also the mini inputs
`esp32/gpio13` and `esp32/gpio32`, whose ESP32 channels keep the din mode). The names come from the board table:
`INTERNAL_IO_MODULE_DIN_8`, `INTERNAL_DIGITAL_INPUT_MINI_FM`; another name gets 400 `FixedModules` (`field`
`modules[i].name`). A source on any port of a built-in module that differs from the table, also on a port the table
does not list, gets 400 `FixedBinding` „moduł wbudowany ma stałe podłączenia do wejść i wyjść płytki – nie można ich
zmienić” (`field` `modules[i].ports.<id>`; the same text replaces the old one above). `FixedSensor` applies only to
1-Wire sensors whose hub is a built-in module. KC868-A2v3 now: `locked` true, `open` true, `fixed_count` 1. At the
first start after an update a stored file is brought to the table; each removed source and each rename is logged
(`devices.json: fixed module <name> port <id>: binding <target> removed (Z-936)`) and counted in `/api/status`
`clu.bindings_dropped`.

## Stan portów modułów (`GET /api/clu/ports`, 0.5.13)

The current value of every port of every TF-Bus module and 1-Wire sensor of the list, as the emulated modules hold it
(the port snapshot the plugins and the MQTT mirror read). Read only: nothing is sent on TF-Bus and nothing changes in
Lua. GET needs no login. Identical JSON on every board.

```json
{"schema": 1,
 "modules": [{"sn": 1215045469, "v": [0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 24]},
             {"sn": 1215045470, "v": [0, 1, 24]},
             {"sn": 2990262196, "v": [21.563]},
             {"sn": 100000005, "v": [null, 3.52, null, null, null, null, 24, 2.5, 0, 0, 0]}]}
```

- `modules[]` in the order of the module list (`GET /api/clu/devices` `modules`); match by `sn`.
- `v[i]` is the port at position `i` of the module type's port list (`types[].ports` of `GET /api/clu/devices`):
  - DOUT and DIN: `0` / `1` (the output value Lua set, the last state given to the DIN object);
  - AnalogOUT: the value Lua set in volts (`0` is the CLU start value);
  - supply voltage (`voltage` of IO_MODULE_DIN_8 and DIGITAL_INPUT_MINI_FM, and `ain6` of an ANALOG_DIN without a
    binding): the fixed module reading 24.0 V (A-4);
  - every other numeric input (AnalogIN, 1-Wire `temp` in °C, SmartPanel `temp` / `light`): the last value a data
    source gave, or `null` while no source reported one (also after the source timed out);
  - numbers are rounded to 0.001; a value that is not a finite number is `null`.
- Cost: one module at a time is copied under the module's lock (microseconds each) and written into the streamed
  reply; about 390 B for the KC868-A8 set of 11 modules (IO_MODULE_DIN_8, DIGITAL_INPUT_MINI_FM, 9 sensors; 386 B in the
  `kc868-n4` web fixture), one plain reply under the 1 024 B chunk.
- Errors: 503 „stan portów chwilowo niedostępny” (no port snapshot yet, or the lock wait ran out before the first
  module; a later one cuts the reply).

## Płytka (`/api/board/*`)

### `GET /api/board/pins`

```json
{"board": "waveshare-s3-lcd43", "config": "ok",
 "pins": [{"gpio": 11, "role": "sd_spi", "caps": 3, "strapping": false, "available": true,
           "connector": "microSD (gniazdo)", "reason": "microSD MOSI; podciąganie 10 kΩ na płytce"}],
 "functions": [{"id": "sd", "title": "microSD", "modes": ["gpio", "sd"], "mode": "gpio",
                "active_mode": "gpio", "note": "…"}]}
```

- `pins` – tabela z pliku płytki (`HARDWARE.md` rozdz. 3). `role` to `none`, `lcd_data`, `lcd_hsync`,
  `lcd_vsync`, `lcd_pclk`, `lcd_de`, `touch_int`, `i2c_sda`, `i2c_scl`, `uart0_tx`, `uart0_rx`, `sd_spi`,
  `rs485_tx`, `rs485_rx`, `usb_can`, `button`, `strap`, `usb_jtag`, `psram`, `eth` (0.3.37: one role
  for every line of the Ethernet chip; `eth_rmii`, `eth_mdc`, `eth_mdio`, `eth_clk` before), `expander_int`, `rf433`,
  `rs485_de`, `rtc_int` (0.5.14; DE/RE of the board RS485 transceiver, interrupt of the board RTC chip)
  (not every role exists on every board). `caps` – maska: 1 DIN, 2 DOUT, 4 AIN, 8 1-Wire, 16 UART TX, 32 UART RX, 64 I2C, 128 no pull-up (flag; bits 16–128 only on other boards), 256 active low (flag, 0.5.17: the input reads low when active – the optocoupler inputs DI1/DI2 of the KC868-A2v3; the page shows „aktywne niskim”, the factory ESP32 configuration starts such a fixed input inverted); a board
  function pin reports the function's capabilities while the function runs in mode `gpio` (Waveshare GPIO11–13: 3),
  its table value otherwise. `available` –
  pin może być wejściem cyfrowym wtyczki przy trybach, które działają od startu (piny funkcji
  płytki tylko w trybie `gpio`).
- `functions[].mode` – tryb zapisany w `/plugins/board.json`; `active_mode` – tryb, z którym
  openClu wystartował. Różnią się tylko między zapisem a restartem.
- Resources (0.2.39, docs/clu-plugins.md 4.3). Top level: `rev` – revision of the board configuration (RAM only,
  starts at 1, changes with every save of the board, 1-Wire or bus files); `busy: true` when a saved configuration
  could not be read (owners and lists then show the board defaults). Per pin: `no_pull` (caps bit 128),
  `ain_full_scale_mv` (input voltage at full ADC scale, 0 = none), `owner` – `{"plugin","use","label"}` of the first
  active claim (`plugin` e.g. `esp32`, `onewire`, `rs485-1`; `use` `din`, `dout`, `ain`, `onewire`, `tx`, `rx`, `de`,
  `sda`, `scl`, `int`; `label` the channel or bus id or `null`) or `null`; `conflict` – owner texts
  (`"esp32:gpio6"`, `"onewire:ow1"`) of every claimant when two plugins claim the pin (empty otherwise); `warning`
  – `null`, `strapping_input` or `no_pull`.
- `buses` – `{"onewire":[{"id","enabled","gpio"}], "rs485":[{"id","name","enabled","uart","tx","rx","de","baud",
  "parity","stop"}], "i2c":[{"id","enabled","sda","scl","hz"}], "expanders":[{"id","name","chip","bus","addr",
  "int"}], "board_bus":{"sda","scl","hz","reserved":[{"first","last","owner"}]} | null, "uart_units":[free units],
  "max":{"uart","onewire","i2c"}}`. `max` is the most buses of each kind this build accepts: `onewire` =
  `bus_max.onewire` of the board since 0.2.41 (Waveshare 1, DevKitC 4; 1 before), `uart` =
  `bus_max.uart` of the board since 0.2.53 (Waveshare 2, DevKitC 2; boards with the `rs485` and `modbus`
  features; 0 before),
  `i2c` = `bus_max.i2c_own` since 0.2.43 (0 before); the page offers nothing beyond it. A list without a file shows the
  default buses of the board (Waveshare: `ow1` on GPIO6, off).

### `PUT /api/board/buses` 🔒 (0.2.39)

Body: the `buses` lists without `board_bus`, `uart_units` and `max`, optionally `rev`:
`{"rev": 7, "onewire": [{"id": "ow1", "enabled": true, "gpio": 6}]}`. Every list present replaces the saved one;
a list left out stays. RS485 entries take their id from the position (`rs485-1`), expanders too (`pcf1`).

- `rev` different from the current one: `409 Konfiguracja płytki zmieniła się – odśwież` (`field` `rev`).
- A malformed list: `400` with `field` (`rs485[0].baud`) and the text: „prędkość: 1200–115200 b/s”, „nieznana
  parzystość”, „nieznana liczba bitów stopu”, „lista musi być tablicą”, „wpis musi być obiektem JSON”, „za dużo
  wpisów”, „brak albo powtórzony identyfikator”, „pole „enabled” musi być true albo false”, „błędny numer GPIO”,
  „UART: numer albo „board””, „nazwa: 1–32 znaki”, „częstotliwość I2C: 1000–1000000 Hz”, „nieznany układ
  ekspandera”, „nieznana magistrala I2C”, „adres I2C: 0x08–0x77”.
- GATE identity (`clu.identity` `gate-modbus`, since 0.3.18, Z-551): a body that leaves `rs485-1` missing or
  disabled: `400 W trybie bramki Modbus magistrala RS485 musi być włączona` (`field` `rs485[0].enabled`); a settings
  restore refuses it with the same text (`field` `plugins.buses.rs485[0].enabled`). At start a stored `rs485-1.json`
  with `"enabled": false` is enabled in memory with the board default pins and settings (logged; the file changes
  with the next save); `GET` shows the enabled bus.
- Then one resource check over the ESP32 channels (existing owners) and all buses (rules of docs/clu-plugins.md
  4.3): `400` with `field` (`onewire[0].gpio`, `rs485[0].tx`, `expanders[0].addr`) and the rule text, e.g. „GPIO6
  nie może być linią TX”, „GPIO8 jest zajęty przez płytkę: magistrala I2C – SDA”, „najwyżej 0 magistral RS485 na
  tej płytce”; `409` „GPIO6 jest kanałem wtyczki ESP32 – najpierw ustaw ten kanał na „wyłączony”” when an ESP32
  channel owns the pin.
- Unchanged: `200 {"ok": true, "changed": false}` without a write.
- Changed: the cluplug task writes the changed files (1-Wire file first, then `rs485-<n>.json`, `i2c.json`,
  `pcf<n>.json`; a file past the new list is removed) and the 1-Wire bus restarts at once (an RS485 bus whose
  switch, UART, pins or DE changed too, since 0.2.53):
  `200 {"ok": true, "changed": true, "rev": 8}`. Write errors as `PUT /api/board/pins` (503/500).

### Bus files (0.2.39)

- `/plugins/onewire.json` schema 2: `{"type":"onewire","name":"1-Wire","schema":2,"board":"…","buses":[{"id":"ow1",
  "enabled":true,"gpio":6}]}`; since 0.2.41 the plugin runs every bus of the list, at most `bus_max.onewire`
  (more, a missing/long/repeated id or two buses on one pin → invalid; 0.2.39–0.2.40 ran one bus). Schema 1 (`enabled`/`gpio` at the top
  level) is still read as bus `ow1`; the file becomes schema 2 on its next save.
- `/plugins/rs485-<n>.json`: `{"type":"rs485","schema":1,"board":"…","name":"RS485","enabled":false,"uart":1,
  "tx":17,"rx":18,"de":16,"baud":9600,"parity":"none","stop":1}`; `uart` is a number or `"board"` (the board's own
  transceiver: `tx`, `rx`, `de` `null`); `de` `null` = none; `parity` `none`/`odd`/`even`, `stop` 1/1.5/2.
- `/plugins/i2c.json`: `{"type":"i2c","schema":1,"board":"…","buses":[{"id":"i2c1","enabled":false,"sda":8,
  "scl":9,"hz":100000}]}`.
- `/plugins/pcf<n>.json`: `{"type":"pcf","schema":1,"board":"…","name":"…","chip":"pcf8574","bus":"board",
  "addr":32,"int":null}`; `chip` `pcf8574`/`pcf8574a`/`pcf8575`, `bus` `"board"` or an own bus id (channels come
  with the expander plugin).
- A missing file gives the default buses of the board spec. The settings backup has the lists under
  `plugins.buses` (`rs485`, `i2c`, `expanders`, body format); a restore checks them like the PUT.
- `config` (to samo pole jest w `/api/status` → `plugins.board_config`, pulpit pokazuje ostrzeżenie)
  – jak przy starcie odczytano `/plugins/board.json`: `missing` (brak pliku, tryby domyślne –
  to nie błąd), `ok`, `invalid` (zły JSON, nieznana funkcja albo tryb), `other_board` (plik z innej
  płytki albo bez `board`), `read_error`, `no_files` (LittleFS niedostępny). Przy każdym stanie
  innym niż `ok` i `missing` działają tryby domyślne, a zakładka Wtyczki pokazuje ostrzeżenie.

### `PUT /api/board/pins` 🔒

Ciało: `{"functions": {"sd": "sd"}}`. Funkcje pominięte zachowują zapisany tryb.

- Błędy 400: `brak obiektu functions` (`field` = `functions`), `nieznana funkcja płytki`
  (`functions`), `tryb musi być tekstem` / `nieznany tryb funkcji płytki` (`functions.<id>`).
  Odrzucone ciało niczego nie zmienia.
- Tryby bez zmian: `200 {"ok": true, "restart_required": false}`, bez zapisu i restartu.
- 0.5.43 (Z-874 A4-03): a mode that puts a pin claimed by an enabled plugin (own I2C bus, 1-Wire, RS485, expander
  INT pin) on a board function outside mode "gpio" is refused: `409 {"error": "GPIO<n> używa „<group>” – wyłącz albo
  przenieś tę magistralę, zanim zmienisz funkcję płytki", "field": "<claim field, e.g. i2c[0].sda>"}`, nothing saved;
  `503 konfiguracja wtyczek jest zajęta – spróbuj ponownie` while the plugin configuration is busy, `500 brak
  pamięci`.
- Zmiana: zadanie `cluplug` zapisuje `/plugins/board.json` (`{"board": "...", "functions": {...}}`,
  zapis przez plik `.tmp`). Po udanym zapisie `200 {"ok": true, "restart_required": true}`
  i restart po wysłaniu odpowiedzi (przyczyna `board_function`). Nowy tryb działa od restartu.
- Błąd zapisu: `503 poprzedni zapis pliku jeszcze trwa` albo `503 zapis pliku nie zdążył` (limit 3 s;
  zapis może jeszcze się wykonać), `500 pamięć plików niedostępna`, `500 zadanie wtyczek nie działa`,
  `500 brak pamięci na zapis pliku` (0.3.33: the copy of the file is taken only for the write, Z-515),
  `500 zapis pliku nieudany`. Bez restartu.

### `GET /api/board/i2c`

```json
{"bus": "board", "seq": 3, "started_ms": 125034, "now_ms": 131500, "duration_ms": 41, "complete": true,
 "addresses": [{"addr": 32, "owner": "CH422G (ekspander płytki)", "owner_type": "board"}]}
```

`seq` rośnie z każdym skanem (`0` – skanu jeszcze nie było); `started_ms` to `millis()` przy starcie
skanu, `now_ms` – `millis()` w chwili odpowiedzi (wiek skanu = `now_ms − started_ms`, strona pokazuje
„N s temu”). `complete: false` –
skan przerwany błędem magistrali innym niż brak odpowiedzi. `owner_type`: `board` (układ
płytki), `plugin`, `unknown` (`owner` = `null`, kandydat do podpięcia).

Since 0.2.43: `?bus=<id>` names an own I2C bus of `/plugins/i2c.json` (no `bus` or `bus=board` = the board bus;
an unknown id answers `404` „nie ma takiej magistrali I2C”, field `bus`). The answer of an own bus has the same fields
plus `running`; `owner` is the saved expander at the address (`owner_type` `plugin`) or `null` (`unknown`).

### `POST /api/board/i2c/scan` 🔒

Since 0.2.43 with `?bus=<id>` like `GET`: the cluplug task scans the own bus (same `queued` / `seq` answer).


Ustawia żądanie skanu i od razu odpowiada `{"queued": true, "seq": 3}`: `seq` to numer ostatniego
zakończonego skanu sprzed żądania. Skan wykonuje pętla aplikacji, nigdy obsługa HTTP; nowy wynik ma
większe `seq`, więc strona czeka na `seq` większe od tego z odpowiedzi. Żądanie w trakcie skanu nie uruchamia drugiego.

## Wtyczki (`/api/plugins*`)

Wtyczka `esp32` jest wbudowana (docs/clu-plugins.md 4.2). Jej kanały to wolne piny płytki
(`gpio6`, a przy funkcji microSD w trybie `gpio` także `gpio11`–`gpio13`) i kanał `backlight`.
Konfiguracja jest w `/plugins/esp32.json`; bez pliku wszystkie kanały pinów są wyłączone.

### Plik `/plugins/esp32.json`

```json
{"type": "esp32", "name": "ESP32", "schema": 1, "board": "waveshare-s3-lcd43", "debounce_default_ms": 0,
 "channels": {"gpio6": {"mode": "din", "invert": false, "pullup": true, "debounce_ms": 0},
              "gpio11": {"mode": "dout"},
              "gpio12": {"mode": "ain", "low": 1000, "high": 3000},
              "gpio13": {"mode": "off"}}}
```

Opcje kanału (opis pól w `GET /api/plugins/config` → `fields`; plik zawiera tylko pola widoczne
w danym trybie):

| Pole | Typ | Zakres / wartości | Domyślnie | Widoczne przy |
|---|---|---|---|---|
| `mode` | tekst | `off`, `din`, `dout`, `ain` (tylko tryby, na które pozwala pin) | `off` | zawsze |
| `invert` | bool | – | `false` | `din` |
| `pullup` | bool | podciąganie do 3,3 V | `true` | `din` |
| `debounce_ms` | liczba | 0–1000 | 0 (0.2.22; before 20) | `din` |
| `low`, `high` | liczba | 0–4095 (surowy ADC), `low` < `high` | 1000, 3000 | `ain` |

The option `safe` (output value before Lua) was removed in 0.2.37: a file that still has it is read without error
and the key is dropped on the next save (`docs/clu-plugins.md` 4.6).

`ain` podpięty pod wejście modułu daje 1 od `high` w górę i 0 poniżej `low` (histereza).

Since 0.2.22 `debounce_ms` 0 is a pass-through (every sample counts; the module filter of the DIN stands in for the
module, 42.1 of `docs/testy.md`). `debounce_default_ms` (always 0, written by the firmware) marks a file written
with this default; a file without it was written when the default was 20 ms: at start every channel with exactly
20 gets 0, the file is saved once with the marker and the log says so (one-time migration, operator 2026-10-14).
A channel bound to a DIN of `IO_MODULE_DIN_8` or `DIGITAL_INPUT_MINI_FM` is sampled every 5 / 2 ms and filtered
with the `Inertion` the CLU sent to that DIN.
Pin zajęty przez funkcję płytki (np. `gpio11` przy microSD w trybie `sd`) zostaje w pliku, ale
kanał jest niedostępny (`available: false`) i pulpit pokazuje ostrzeżenie.

### `GET /api/plugins`

```json
{"plugins": [{"id": "esp32", "type": "esp32", "name": "ESP32", "title": "ESP32 – piny sterownika",
              "builtin": true, "enabled": true, "config": "ok", "channels": 5, "channels_enabled": 2,
              "channels_unavailable": 0, "binding_issues": 1}],
 "files": [{"id": "pcf1", "issue": "unknown_type"}],
 "types": [{"type": "esp32", "title": "ESP32 – piny sterownika", "builtin": true, "max_instances": 1,
            "instances": 1, "can_add": false, "reason": "wtyczka wbudowana"}]}
```

- `config` – jak przy starcie odczytano `/plugins/esp32.json` (wartości jak w `GET /api/board/pins`).
  Przy `invalid`, `other_board`, `read_error` kanały są wyłączone.
- `files` – pliki `/plugins/<id>.json` (poza `board.json` i `esp32.json`), które nie są działającą
  wtyczką: `unknown_type` (typ, którego ten firmware nie ma), `invalid`, `not_json`, `other_board`,
  `bad_schema`. Plik zostaje na dysku (najwyżej 4 pozycje; reszta tylko w dzienniku).

### `GET /api/plugins/config?id=esp32`

```json
{"id": "esp32", "type": "esp32", "name": "ESP32", "board": "waveshare-s3-lcd43", "config": "ok",
 "fields": [{"id": "mode", "label": "Tryb", "type": "enum", "default": "off",
             "values": ["off", "din", "dout", "ain"],
             "labels": ["wyłączony", "wejście cyfrowe", "wyjście cyfrowe", "wejście analogowe"]},
            {"id": "debounce_ms", "label": "Czas odbić styku [ms]", "type": "int", "min": 0, "max": 1000,
             "default": 0, "visible_when": {"field": "mode", "value": "din"}}],
 "channels": [{"id": "gpio6", "gpio": 6, "connector": "Sensor (HY2.0 3P)", "strapping": false,
               "modes": ["off", "din", "dout", "ain"], "options": {"mode": "din", "invert": false,
               "pullup": true, "debounce_ms": 0}}]}
```

Since 0.2.42: mode `ain` has the option `value` (bool): `false` = threshold (`low`, `high`, as before), `true` =
voltage channel for an ANALOG_DIN AnalogIN with `scale_mv` (0–30000, terminal mV at 3300 mV on the pin, 0 = the pin
itself), e.g. `{"mode":"ain","value":true,"scale_mv":5000}`; the options of the other variant are hidden (a field's
`visible_when` holds only while the field it names is visible; a bool condition is a JSON boolean). A channel on an
ADC pin has `scale_mv_default` (the pin's `ain_full_scale_mv`). Mode label `ain`: „wejście analogowe – próg”.

Since 0.2.57: every channel has `no_pull` (bool, the pin has no internal pull resistors, e.g. an input-only GPIO); the
page then shows `pullup` off and locked, and the firmware leaves such an input floating whatever `pullup` says.

`modes` – tryby, na które pozwala pin przy zapisanych trybach funkcji płytki. Accepted `id`: `esp32`, `mqtt`,
`onewire`, `modbus` (board with RS485 and Modbus) and the expander ids (board with the `i2c_expander` feature); any
other `id`: `404 nie ma takiej wtyczki`; brak `id`: `400 brak identyfikatora wtyczki`.

### `PUT /api/plugins/config?id=esp32` 🔒

Ciało: `{"name": "ESP32", "channels": {"gpio6": {"mode": "dout"}}}`. `name` opcjonalne
(1–32 znaki). Kanały zastępują konfigurację: kanał pominięty jest wyłączony. Walidacja tą samą
logiką co odczyt pliku, z zapisanymi trybami funkcji płytki.

- Błędy 400 (`field` wskazuje miejsce, np. `channels.gpio6.debounce_ms`): `wartość poza zakresem`,
  `zły typ wartości`, `nieznana wartość`, `nieznane pole`, `nieznany kanał`, `kanał musi być
  obiektem`, `pin nie obsługuje tego trybu`, `pin rozruchowy nie może być wyjściem`, `pin zajęty
  przez funkcję płytki` (`channels.<id>.mode`), `próg dolny musi być mniejszy od górnego`
  (`channels.<id>.low`), `nazwa wtyczki: od 1 do 32 znaków` (`name`), `kanał jest na stałe podpięty do modułu płytki
  – nie można zmienić jego ustawień` (0.5.17, text since 0.14.5; `channels.<id>.mode`, `.invert`, `.pullup` or
  `.debounce_ms`: a channel of a locked board binding, `GET /api/clu/devices` `locked_bindings`, with another mode or
  invert than the board wiring, or since 0.14.5 another pull-up or debounce than the factory values (`pullup` true,
  `debounce_ms` 0); KC868-A2v3: `gpio40`/`gpio39` `dout` not inverted, `gpio16`/`gpio17` `din` inverted; the same refusal in a
  settings backup restore, `field` `plugins.esp32.channels.<id>.<option>`). Odrzucone ciało niczego
  nie zmienia.
- Bez zmian: `200 {"ok": true, "changed": false}`, bez zapisu.
- Zmiana: zadanie `cluplug` zapisuje plik (jak przy `PUT /api/board/pins`), potem
  `200 {"ok": true, "changed": true}`. Nowa konfiguracja działa bez restartu: a changed output channel starts off,
  an unchanged one keeps its level (0.2.37, like IO_MODULE_DIN_8), piny zmienionych kanałów są ustawiane od nowa,
  potem wyjścia znowu idą za Lua. Błędy zapisu jak przy `PUT /api/board/pins` (503/500); `500 konfiguracja zapisana,
  zadziała po ponownym uruchomieniu`, gdy plik zapisano, ale zadanie wtyczek nie przejęło zmiany.

### `GET /api/plugins/config?id=<expander>` / `PUT` 🔒 (0.2.43)

`id` = a board device id (built-in, e.g. `din`) or a saved `pcf<n>`. `GET`:
`{"id":"pcf1","type":"pcf857x","builtin":false,"name":"Wejścia","chip":"pcf8574","bus":"i2c1","addr":32,"int":null,
"config":"ok","rev":7,"channels":{"p0":{"mode":"din","invert":false},…}}` (a board device has `active_low` and its
fixed channels, no `config`/`rev`). `PUT` body `{"rev"?: 7, "channels": {"p0": {"mode": "din"|"dout"|"off",
"invert"?: bool}}}` – only the channels change (a channel left out is `off`; the bus fields belong to
`PUT /api/board/buses`); the cluplug task writes `/plugins/pcf<n>.json` with the saved bus fields and the plugin
applies it live (changed expander: outputs off, then restarted). Answers: `{"ok":true,"changed":bool,"rev"}`, `400`
with `field` `channels.<id>[.mode|.invert]` („ekspander nie ma takiego kanału”, „tryb musi być off, din albo dout”,
„invert musi być true albo false”), `400` „brak obiektu kanałów”, `409` `rev`, `409` „wbudowany ekspander płytki –
kanały ustala płytka” for a board device, `503`/`500` as the bus PUT. The expander file now carries
`"channels"` next to the bus fields (missing = every channel off). `GET /api/plugins` lists every instance
(`type` `pcf857x`, `builtin`, `state`, `channels`) and the type entry `pcf857x` (`can_add` false: expanders are added
in the bus lists).

### `GET /api/plugins/state`

```json
{"now_ms": 523400, "lua_ready": true,
 "channels": [{"id": "gpio6", "label": "GPIO6", "kind": "dout", "mode": "dout", "enabled": true,
               "available": true, "value": 1, "gpio": 6, "lua_value": 1, "connector": "Sensor (HY2.0 3P)"},
              {"id": "backlight", "label": "Podświetlenie", "kind": "dout", "mode": "dout", "enabled": true,
               "available": true, "value": 0}],
 "binding_issue_count": 1,
 "binding_issues": [{"sn": 100000003, "port": "din1", "target": "esp32/gpio99", "issue": "unknown_channel"}]}
```

- `kind`: `din`, `dout`, `ain`, `aout`; `mode`: tryb z konfiguracji (`off` = kanał wyłączony).
  `value`: wejście 0/1 albo surowy ADC (0–4095), wyjście – poziom na pinie. `lua_value` (tylko gdy
  port DOUT wskazuje kanał i Lua jest wczytana) – wartość zadana przez Lua; różni się od `value`
  tylko chwilowo.
- `binding_issues` – podpięcia portów (`target` w liście modułów) z nieprawidłowością:
  `unknown_channel`, `channel_disabled` (kanał wyłączony albo niedostępny), `kind_mismatch`
  (np. kanał wejściowy pod portem wyjścia), `unknown_plugin`, `bad_target`. Najwyżej 8 pozycji,
  `binding_issue_count` liczy wszystkie. Takie podpięcie nie jest błędem zapisu listy modułów.
- Since 0.2.42: `kind` `value` = voltage channel (mode `ain` with `value`); `value` is the raw ADC, `volts` the
  voltage with two decimals (the value of the bound AnalogIN on the module grid, the terminal voltage while unbound;
  absent when the ADC calibration failed; then `"adc_error": true` and nothing goes to the AnalogIN). `/api/status`
  `plugins` has `adc_errors` (voltage channels with `adc_error`, each one irregularity in `issue_count`; dashboard
  „Kalibracja ADC nie powiodła się”) and `level` (`err` a plugin did not start, `warn` any other irregularity,
  `ok`); the esp32 entry of `GET /api/plugins` has the same `adc_errors` and `level`. Every channel on an ADC pin has `range_mv` (terminal full scale of the
  saved `scale_mv`, 3300 for 0) and `ports`: `[{"id":"ain0".."ain5","range_v":10|5,"fit":bool}]` – the ANALOG_DIN
  inputs a voltage channel may feed and whether its range fits. Issue `range_mismatch` (also in `/api/status`
  `plugins.binding_issues`): a voltage channel whose range R does not fit the AnalogIN full scale F (R > F or
  2·R < F; F = 10.05 V for AIN1–4, 5.05 V for AIN5–6), with `port_range` (V, 10 or 5), `channel_range` (V) and
  `fit` (port ids the channel fits). A voltage channel on any other port is `kind_mismatch`.
- Since 0.2.43: `expanders` – every PCF857x instance `{"id","name","builtin","state","bus","addr","channels":[{"id",
  "kind":"din"|"dout"|"off","invert","value":0|1,"bound","sn"?,"port"?}]}`; `name` of a built-in device = its full board spec title (`board.devices[].title`, up to
  48 B UTF-8, never cut; 0.5.44, Z-761), of an operator expander its name (≤ 32 B); `state` `ok`, `no_ack` (the chip does not
  answer, retried once per second, inputs keep their last value), `pin_conflict` (its INT pin is taken), `addr_conflict`
  (its address is taken on its bus), `off` (its own bus is off or did not start). `/api/status` `plugins` has
  `expanders` (`{"id","name","builtin","state"}` of every instance), `expanders_no_memory` (since 0.2.57: true while
  the plugin state, an instance or the published view could not be allocated – such an expander is missing from
  `expanders`; dashboard „Ekspandery bez pamięci”) and `i2c_buses` (`{"id","enabled","running",
  "failed"}`); every expander in `no_ack` / `pin_conflict` / `addr_conflict` and every bus with `failed` is one
  irregularity in `issue_count` (dashboard „Ekspander … nie działa”, „Magistrala I2C … nie wystartowała”; an
  expander in `off` is shown there too, not counted); the binding issues of expander channels are appended
  to `plugins.binding_issues` (`binding_issue_count` counts them).
  `board.devices[].state` and `hw.devices[].ok` come from the plugin (`no_driver` only on a board without the
  `i2c_expander` feature); `GET /api/board/pins` `buses.max.i2c` = `bus_max.i2c_own` (Waveshare 1, DevKitC 2) and
  `PUT /api/board/buses` accepts up to 8 expanders.
- Since 0.1.251: a channel whose pin is the 1-Wire bus has `"taken_by": "onewire"` (and `available`
  false); the answer has `onewire` (see the 1-Wire plugin below). `PUT /api/plugins/config?id=esp32`
  with a channel on the bus pin in a mode other than `off` answers `409` „ten pin jest magistralą 1-Wire –
  wybierz inny pin 1-Wire albo wyłącz wtyczkę 1-Wire” (`field` `channels.<id>`).

### Kanał `backlight`

Port DOUT z `target` = `esp32/backlight` przejmuje podświetlenie (decyzja 2026-10-10): 1 zapala
ekran, 0 go gasi, a wartość jest stosowana od razu po przypisaniu i po wczytaniu Lua. Dopóki
przypisanie trwa, wygaszanie po czasie i dotyk nie zmieniają ekranu, a `POST /api/power`
z `screen_off` albo `wake` odpowiada `inhibited`. `/api/status` → `power.backlight_external` =
`true`. Usunięcie przypisania oddaje ekran openClu (ekran się zapala, wygaszanie liczy od nowa).
Kanał nie jest podtrzymywany w głębokim śnie. On a board without a display (`display.state` `none`) kanał nie istnieje: `channel_count()` nie liczy go, `GET /api/plugins/state`
go nie zwraca, a podpięcie zapisane w pliku wtyczki jest ignorowane z jedną linią dziennika.

### MQTT plugin (0.1.250, docs/clu-plugins.md 12)

The broker is in the settings (`mqtt_*` above); the channels are in `/plugins/mqtt.json`:

```json
{"type": "mqtt", "name": "MQTT", "schema": 1, "board": "waveshare-s3-lcd43",
 "channels": [{"id": "temp-salon", "name": "Czujnik w salonie", "dir": "in", "type": "temperature",
               "topic": "czujniki/salon", "field": "temp"},
              {"id": "lampa", "dir": "out", "topic": "", "field": "relay.state",
               "paused": true}]}
```

| Field | Meaning |
|---|---|
| `id` | 1–16 of `a-z`, `0-9`, `-`, unique; a module port binds it with `target` `mqtt/<id>`. Optional in a PUT: a channel without `id` gets one made from its `name` (0.1.255; lower case, Polish letters as base letters, other characters as one `-`, at most 16, `kanal` when nothing is left; a taken id gets `-2`, `-3`, …). Renaming never changes the id |
| `name` | 0.1.255, optional: display name, any text without control characters, ≤ 32 **bytes** (`limits.name`); empty or absent = the page shows the id |
| `dir` | `in` (broker → module input) or `out` (module output → broker) |
| `type` | 0.1.255, optional: input `auto`, `binary` (DIN), `temperature` (ONEW_SENSOR, SmartPanel `temp`), `light` (SmartPanel `light`), `analog` (AnalogIN); output `auto`, `binary` (DOUT), `number` (AnalogOUT). Absent = `auto` (whatever the bound port is, the behaviour before 0.1.255). A type of the other direction is refused; a port that does not fit the type is a binding issue `kind_mismatch` and the channel does not work |
| `topic` | own exact topic (≤ 96, no wildcards); empty = `<prefix>/<module SN>/<port>/set` (in) or `.../state` (out) |
| `field` | JSON field path (`temp`, `sensor.temp`, ≤ 32). Input: the value is read from it; empty = the whole payload is the value. Output (0.1.255): the value is published under it as JSON – `state` → `{"state":true}`, `relay.state` → `{"relay":{"state":true}}`; a binary output is a JSON boolean, a number output a JSON number (at most two decimals); empty or absent = the plain payload as before (`0`/`1`, the number) |
| `qos`, `retain`, `timeout_s` | removed in 0.1.262 (D-41): every channel uses QoS 0, an output never sets retain, the "no data" time is the setting `mqtt_timeout_s`. An older file or body with them is accepted and the fields are ignored (any value); the next save leaves them out |
| `paused` | 0.1.255, optional (absent = `false`): input – its messages are ignored, it never goes to "no data" and is not counted in `no_data`; after a resume the timeout counts from the resume; after a Lua load its last valid value is handed to the port again. Output – nothing is published while paused (the subscriptions of the other channels stay); after a resume the current value is published once |

The file stays schema 1: the fields of 0.1.255 are written only when they differ from their default, so
a file of an older firmware loads unchanged and is written back byte for byte, and a file without paused,
typed or named channels is still read by an older firmware. The file and the body of the PUT are at most
8192 B (`kMqttFileMaxBytes`; 16 channels at every maximum take about 7.2 KB).

Limits: 16 channels. Input values: a DIN port takes `0`/`1`/`false`/`true` (text, JSON bool, JSON number
0/1); a value port (AnalogIN 0–10 V, ONEW_SENSOR −55–125 °C, SmartPanel `temp` 0–45 °C, `light` 0–100 %)
takes a number in its range. Anything else is rejected and counted; the port does not change. Payloads
longer than 256 B are rejected. An output publishes `0`/`1` (DOUT) or the volts with at most two decimals
(AnalogOUT) on every change, and all outputs again after a connection or a Lua load. Availability:
`<prefix>/status` retained `online` after the connection, `offline` as the last will and before a stop.

- `GET /api/plugins/config?id=mqtt` – `name`, `config` (load state as for esp32), `ca_present`, `prefix`
  (in effect), `limits` (`channels`, `topic`, `field`, `payload`, `ca_bytes`, `name` – 0.1.255; `timeout_max_s`
  and `sensor_timeout_s` removed in 0.1.262, D-41),
  `channels`.
- Channel topic (`topic`, own topic of an input or output; empty = default topic): one exact topic by
  MQTT 3.1.1 (1.5.3, 4.7) – 1..`limits.topic` (96) **bytes** of well-formed UTF-8. Allowed: leading or
  trailing `/`, empty levels (`a//b`), a lone `/`, spaces, any non-control character (e.g.
  `/kc868/temps/28b4c73bb222074a`). Refused, with the message: empty – „temat jest pusty”; too long –
  „temat za długi (max 96 znaków)”; `+` or `#` – „temat nie może zawierać „+” ani „#””; U+0000, C0
  controls, 0x7F, C1 controls (U+0080–U+009F) – „temat zawiera znak sterujący”; malformed UTF-8 (overlong,
  surrogate, truncated, above U+10FFFF) – „temat nie jest poprawnym UTF-8”; not a string – „temat musi być
  tekstem”. A topic starting with `$` is accepted; the page warns that brokers reserve it. The settings
  prefix `mqtt_prefix` keeps its stricter rule (Ustawienia).
- `PUT /api/plugins/config?id=mqtt` 🔒 – body `{"name"?, "channels": [...]}` (≤ 8192 B); 400 with `field`
  `channels[<n>]` and a Polish message; `changed: false` without a write; otherwise the file is written
  and applied by channel id (0.1.255): an unchanged channel keeps its state (value, timeout, last
  publish), one where only `name` or `paused` changed too; a changed, new or removed channel starts from
  scratch and its topic is (un)subscribed. The client keeps its connection; only a changed connection
  parameter of the settings (URL, user, password, client id, prefix/status topic, keepalive, TLS mode) and
  the CA restart it – since 0.1.263 not the „Brak danych po” time and not a settings save that changes
  none of them. The page deletes a bound channel in two steps, first `PUT /api/clu/devices`
  (with `rev`) without the port's `mqtt/<id>` target, then this PUT – there is no save across both files,
  and this order never leaves a port naming a channel that is gone.
- `PUT /api/plugins/mqtt/ca` 🔒 – body: PEM text (`text/plain`, ≤ 4096 B, starting with
  `-----BEGIN CERTIFICATE-----`); empty body removes `/plugins/mqtt-ca.pem`. Answer `{"ok", "ca_present"}`.
  The CA file is not part of the settings backup.  Not registered on a board without TLS (`board.features` without
  `mqtt_tls`, 0.2.48): the route answers 404 there and the route count is one lower.
- `GET /api/plugins` lists `mqtt` (`enabled`, `config`, `channels`, `binding_issues`, `level`) and its type.
- `GET /api/plugins/state` → `mqtt`: `channels[]` (`id`, `dir`, `bound` (a port names the channel and fits
  its direction and type – the channel works), `linked` (0.1.255: a port names the channel, fitting or
  not), `paused` (0.1.255), `topic` subscribed (0.1.263: every input that is not paused, bound or not – the
  port topic when bound, else the channel's own topic, empty without one or for an output), with `linked` also `sn`, `port`
  (the port that names it), `issue` (0.1.255: `none` or `kind_mismatch` – the port does not fit the
  direction or the type) and `unit` (0.1.255: `°C`, `%`, `V` or empty, by the port's value), for an input
  bound to the temperature port of a ONE_WIRE sensor (0.1.257) `sensor` true, `sensor_connected` (the object got
  the connect report) and `sensor_lost` (the messages stopped for longer than `mqtt_timeout_s`), `has_value`,
  `value` (last valid input / the plain value last published, without the JSON around it), `age_s`
  (seconds since that value), `errors`, `last_error`), `binding_issue_count`, `binding_issues[]` (as for
  esp32). Since 0.1.263 an unbound input also takes its messages and shows the last value; only a bound one
  drives its module port and counts for „brak danych”. While MQTT is off (settings) the plugin holds no
  working state: `channels[]` is empty, the status reports off (or `last_error` `no_memory` when it is on but
  its state could not be allocated, `low_memory` when it is on but the internal free RAM was below the board's
  session start threshold, 0.5.3, Z-742: checked again every 5 s; since 0.5.4 a check never runs while a web request
  is in flight, it waits for the request to end; threshold 50 KB on the KC868-A8, 32 KB on the S3 boards). The page shows an input's „ostatnia wartość” as `value` with `unit` and its age („21,4 °C ·
  12 s temu”), „brak danych” without a value, „wstrzymany” while paused.
- 0.3.31 (field picker, docs/clu-plugins.md 12.9): every channel also has `name`, `field` (its JSON key) and
  `rejected` (an input's last message was rejected; `last_error` is its cause). An input with a received message has
  `message` `{"text", "truncated", "age_s"}` (the last message, valid or not, cut to the board's
  `mqtt_last_payload_bytes` on a UTF-8 boundary, other bytes as `?`), `fields[]` (dot paths of its values when it is
  a JSON object: values reached through object names only, arrays and names with `.` skipped, paths longer than the
  field limit left out, at most 16) with `fields_more`, and while `rejected` with `field_missing` also `field_hint`
  („W ostatniej wiadomości nie ma pola „temp” – dostępne: temperature, humidity”; without values „… – wiadomość nie ma
  pól z wartością”; a list that does not fit ends with „, …”). `mqtt.listen`: `max_topics`, `payload_bytes`, `min_s`,
  `max_s`, `active`, `no_memory` (the last start found no memory); while active also `topic` (the filter),
  `subscribed`, `shared` (an input channel has the same subscription), `remaining_s`, `dropped` (messages on new
  topics after the store was full) and `topics[]` `{"topic", "payload", "truncated", "age_s", "count"}` in the order
  first seen.
- `POST /api/plugins/mqtt/listen` 🔒 (0.3.31) – body `{"topic": "zigbee2mqtt/+", "duration_s": 120}` starts the
  session (a running one is replaced), `{"stop": true}` ends it. Answer `{"ok": true}`; the cluio task applies it in
  its next loop. 400 with `field` `topic`: „wpisz temat”, „temat za długi” (> 96 B), „+ i # muszą być całym
  poziomem tematu, # tylko na końcu”, „pierwszy poziom tematu musi być nazwą (np. zigbee2mqtt/#)”; `duration_s`
  outside 60–300: „czas podsłuchu: od 1 do 5 minut”; 409 „MQTT jest wyłączone”; 503 „openClu zajęty – spróbuj za
  chwilę”. Registered on every board (one more route in the MQTT group).
- Backup: `/api/config/backup` → `plugins.mqtt` (the file), restored with the same validation. Since 0.1.255
  `POST /api/config` takes a body up to 24576 B (`kHttpMaxConfigBody`), so a backup with the largest MQTT file
  restores; before, every body was limited to 4096 B. Since 0.2.56 36864 B on every board (the largest Modbus
  file too). Since 0.3.43 the current limit is in `GET /api/config` → `limits.config_body` (the page checks it).

### 1-Wire plugin (0.1.251, docs/clu-plugins.md 13)

File `/plugins/onewire.json` (schema 2 since 0.2.39; schema 1 below is still read, see "Bus files"):

```json
{"type": "onewire", "name": "1-Wire", "schema": 1, "board": "waveshare-s3-lcd43", "enabled": true, "gpio": 6}
```

`enabled` (bool, required) switches the bus on; `gpio` (0–254) is required while on and must be a pin of the
board table with the 1-Wire capability (today GPIO6, Sensor connector; never a boot pin). A sensor is bound by
the port `temp` of a `ONE_WIRE` module with `target` `onewire/<rom>`: the 16 lower-case hex digits of the ROM
in bus order (family first, CRC last), e.g. `onewire/2851a3f20b0000c4`.

- `GET /api/plugins/config?id=onewire` – `name`, `config` (load state as for esp32), `buses[]` (0.2.41:
  `{"id","enabled","gpio"?}` of every bus), `enabled`, `gpio` (of the first bus; deprecated since 0.2.41, removed
  in a later release; absent when none), `pins[]` (`gpio`, `connector`, `esp32_in_use` – an ESP32 channel uses the pin now),
  `limits` (`sensors` 20, `period_s` 10, `lost_after_reads` 3).
- `PUT /api/plugins/config?id=onewire` 🔒 – body `{"name"?, "enabled", "gpio"?}` for the first bus (since 0.2.41
  the other buses are kept; the bus list is edited with `PUT /api/board/buses`). 400 (`field` `gpio` for the
  pin): „pole „enabled” musi być true albo false”, „wybierz pin magistrali 1-Wire”, „ten pin nie może być
  magistralą 1-Wire”, „ten pin ma już inna magistrala 1-Wire”; 409 „ten pin jest kanałem wtyczki ESP32 – najpierw ustaw ten kanał na „wyłączony””
  (`field` `gpio`); `changed: false` without a write; otherwise the file is written (errors as for esp32) and
  the bus restarts on the pin at once.
- `POST /api/plugins/onewire/scan` 🔒 – no body; `200 {"ok": true, "queued": true}`; `409` „wtyczka 1-Wire jest
  wyłączona” (no bus on). Since 0.2.41 every enabled bus scans, each after its read cycle in progress (the buses
  take turns, one operation each); the result is in `/api/plugins/state` and `/api/status` (`onewire.buses[]`,
  `onewire.last_scan_*` = the newest finished scan of any bus).
- Since 0.1.263 the plugin holds its working state only while the bus is on in `/plugins/onewire.json`: while it
  is off the state lists no sensors and no binding issues, `enabled` false and `config` the load state; when it is
  on but the state could not be allocated, `state` is `driver_error` (the log names the missing memory).
- `GET /api/plugins/onewire/sensors` (0.1.257) – candidates of the table „Czujniki 1-Wire” of a hub module on
  "Moduły" (docs/clu-plugins.md 13.6), read only:

  ```json
  {"limits": {"per_hub": 20, "total": 160},
   "bus": {"enabled": true, "state": "ok", "scanning": false, "scanned": true, "last_scan_age_s": 95},
   "buses": [{"id": "ow1", "gpio": 6, "state": "ok", "sensors": 2, "present": 2, "lost": 0, "crc_errors": 0,
              "scanning": false, "too_many": false, "duplicate_roms": 0}],
   "mqtt_enabled": true,
   "candidates": [
     {"rom": "28b4c73bb222074a", "sn": 2990262196, "family": "ds18b20", "name": "1W 28b4c73bb222074a",
      "duplicate": false,
      "sources": [{"kind": "bus", "target": "onewire/28b4c73bb222074a", "bus": "ow1", "gpio": 6, "found": true,
                   "present": true,
                   "lost": false, "has_value": true, "temp": 21.5, "age_s": 4},
                  {"kind": "mqtt", "target": "mqtt/kc-temps-1", "id": "kc-temps-1",
                   "topic": "/kc868/temps/28b4c73bb222074a", "paused": false, "timeout_s": 240, "lost": false,
                   "has_value": true, "value": "21.4", "age_s": 9}]},
     {"duplicate": false, "sources": [{"kind": "mqtt", "target": "mqtt/salon-temp", "id": "salon-temp",
      "topic": "czujniki/salon/temperatura", "paused": false, "timeout_s": 240, "lost": false, "has_value": false}]}]}
  ```

  `buses[]` (0.2.41) – every configured bus in the form of `/api/status` `onewire.buses[]`; `bus` is deprecated
  (totals of all buses with the worst state, kept for one release). `limits.per_hub` – sensors on one hub module
  (20, A-30); `limits.total` – 1-Wire sensors on the controller (160
  like the CLU since 0.2.26; until 0.2.25 the 48 entries of the whole list). Since 0.2.49 both are the board limits
(`board.limits`).
  One candidate per thermometer ROM: the thermometers of the bus table (another family is left out) first, then
  the MQTT input channels of type `temperature`; a channel whose topic (last level) or field path (last name)
  is a thermometer ROM (16 hex digits, CRC, family 0x28 / 0x10 / 0x22) joins the bus candidate with that ROM as
  its second source. `rom`, `sn` (the SN the CLU gives the sensor: low 32 bits of the ROM, F-82), `family` and
  `name` (the devices.json name the page gives the device, `1W <rom>`) only with a ROM; a candidate without
  them is an MQTT channel naming no ROM (the page asks for the ROM or the SN). `duplicate` – a second MQTT channel
  with a ROM already listed. Source `bus`: `bus`, `gpio` (0.2.41: the bus whose table holds it), `found` (seen by a scan), `present`, `lost` (3 failed read cycles, 60 s each since 0.1.262),
  `temp` / `age_s` with `has_value`. Source `mqtt`: `topic` (in effect when bound, else the channel's own topic,
  "" without one), `paused`, `timeout_s` (the "no data" time of the settings `mqtt_timeout_s`, the same for every channel since 0.1.262; 0 = the sensor is never lost), `lost` (bound to a sensor
  and its messages stopped for longer than `timeout_s`), `value` (text) / `age_s` with `has_value`. `limits`:
  sensors per hub, entries of the module list with the sensors (Z-172); `sensor_timeout_s` removed in 0.1.262 (D-41).
- `GET /api/plugins/onewire/check?id=<text>` (0.1.257) – check of a thermometer id typed by hand: 16 hex digits =
  a ROM (CRC and thermometer family checked), digits = an SN (1–4294967295, not `panel_sn`); spaces at the ends
  are ignored. 200 `{"ok": true, "kind": "rom"|"sn", "sn": 2990262196, "rom": "28b4c73bb222074a",
  "name": "1W 28b4c73bb222074a"}` (`rom` only for a ROM; `name` `1W <sn>` for an SN). 400 (`field` `id`):
  „wpisz ROM termometru (16 znaków szesnastkowych) albo jego numer seryjny”, „to nie jest ROM (16 znaków
  szesnastkowych) ani numer seryjny (same cyfry)”, „ROM ma złą sumę kontrolną (CRC) – sprawdź, czy nie ma
  literówki”, „ten ROM nie jest termometrem DS18B20, DS18S20 ani DS1822”, „numer seryjny nie może być 0”,
  „numer seryjny musi być z zakresu 1…4294967295”, „to numer seryjny tego sterownika (CLU)”. Whether the SN is
  taken by another device is checked by the page against the list it edits and by `PUT /api/clu/devices`.
- `GET /api/plugins/onewire/calibration` (0.5.7, operator 2026-10-19, A-109) – the thermometer correction:
  `{"enabled": true, "active": true, "pending": false, "no_memory": false, "file": "ok", "count": 10, "applied": 10,
  "max": 20, "a_min": 0.5, "a_max": 1.5, "b_min": -10, "b_max": 10, "items": [{"id": "2865f502612206c6",
  "a": 0.984573, "b": 1.093883, "enabled": true}]}`. `enabled` = the setting `ow_calibration` as the plugin took it;
  `active` = the table is in memory and applied (only while `enabled`; nothing is allocated while off); `pending` =
  a setting change or a save waits for the plugin (read again shortly); since 0.5.44 (Z-767) it stays true until the
  new table is in use, so a GET right after a `200` PUT shows `pending` true or already the new `count`/`applied`; `no_memory` = the table could not be
  allocated; `file` (only with `active`) = how `/plugins/onewire-cal.json` was read: `missing` (no file: empty table),
  `ok`, `invalid` (not JSON or not valid: empty table), `read_error`, `no_files`; `count` / `applied` = entries / of
  them switched on; `max` = entries the table holds (the board's sensor limit: KC868-A8 20, S3 boards 160); `items`
  only while `active`. The value a sensor reports is `a · t + b` (t = the averaged reading in °C) rounded to 0.01 °C
  for the module object and to 0.1 °C for the page and MQTT; a sensor not listed, or whose entry is off, passes
  through unchanged.
- `PUT /api/plugins/onewire/calibration` 🔒 (0.5.7) – body `{"items": [{"id", "a", "b", "enabled"}]}` (at most
  `max` entries; body at most 128 + 100 · `max` bytes): `id` the thermometer ROM (16 hex digits, either case, valid
  CRC, family 0x28, 0x22 or 0x10), `a` 0.5–1.5, `b` −10…10 (°C), both bounds accepted, `enabled` bool, no `id`
  twice. The whole table is replaced; it is written as `/plugins/onewire-cal.json`
  (`{"type": "onewire-cal", "schema": 1, "items": [...]}`, coefficients with six decimals) atomically through the
  plugin file writer and read again by the plugin in its next loop. Accepted also while `ow_calibration` is off (it
  applies once the setting is on). `200 {"ok": true, "count": n, "enabled": bool}`; `400` with the Polish reason and
  `field` (`items`, `items[2].id`, `items[2].a`, …): „współczynnik a musi być liczbą od 0,5 do 1,5”, „przesunięcie b
  musi być liczbą od -10 do 10 °C”, „błędny ROM termometru (16 cyfr szesnastkowych z poprawną sumą CRC)”, „ten
  czujnik jest już na liście”, „pole „enabled” musi być true albo false”, „za dużo czujników – płytka obsługuje
  mniej”, „brak listy „items””, „wpis korekty musi być obiektem”; `503` while the file writer is busy; `500`
  „brak pamięci” / „zapis pliku nieudany”.
- `GET /api/plugins` lists `onewire` (`enabled`, `config`, `channels` = sensors in the table,
  `binding_issues`, `level`) and its type.
- `GET /api/plugins/state` → `onewire`: `buses[]` (0.2.41, as in `/api/status`), `sensors[]` (`rom`, `family`
  `ds18b20`/`ds18s20`/`other`, `bus` and `gpio` (0.2.41: its bus), `clu_sn` – the
  SN the CLU gives the sensor (low 32 bits of the serial), `found` (seen by a scan), `bound`, `sn` (bound
  ONE_WIRE module), `present` (last read cycle gave a temperature), `lost` (0.1.257: a thermometer that failed 3
  read cycles in a row), `has_value`, `temp` (°C, one decimal; since 0.1.262 the value reported to the object:
  average of the last 3 valid readings, D-42), `bits`,
  `age_s` (the last three with `has_value`), 0.5.7 `corrected` (with `has_value`: a switched-on entry of the
  thermometer correction applies; `temp` is then the corrected value) and `raw_temp` (only with `corrected`: the same
  reading before the correction), `errors`, `last_error` `ok`/`no_response`/`all_zero`/`crc`/
  `unsupported`), `binding_issue_count`, `binding_issues[]` (as for esp32: `bad_target` for a ROM text that is
  not a valid code, `kind_mismatch` for a port other than the temperature of a ONE_WIRE module,
  `channel_disabled` while the plugin is off).

### Modbus plugin (0.2.55, docs/clu-plugins.md 16)

`/plugins/modbus.json` (boards with the `rs485` and `modbus` features):

```json
{"type": "modbus", "schema": 1, "name": "Modbus", "board": "waveshare-s3-lcd43",
 "channels": [{"id": "temp-zasilania", "name": "Temperatura zasilania", "bus": "rs485-1", "dev": 2,
               "reg_type": "holding", "reg": 32, "data": "float", "width": 32, "endian": "le_be",
               "bit_width": 0, "bit_pos": 0, "divisor": "10", "period_ms": 1000, "paused": false}]}
```

| Field | Meaning |
|---|---|
| `id` | binding key `modbus/<id>`, 1–16 characters `[a-z0-9-]`; left out: made from `name` like an MQTT id |
| `name` | display name, at most 32 bytes, no control characters (default `""`) |
| `bus` | `rs485-1` or `rs485-2`; on a save it must be in the bus list and switched on |
| `dev` | unit address 1–247 |
| `reg_type` | `coil`, `discrete`, `holding`, `input` |
| `reg` | protocol address 0–65535 (0-based; a device manual numbering from 1 means its number − 1); the value's registers must end at 65535 |
| `data`, `width` | `unsigned` (default), `signed`, `float`; 16 (default), 32, 48, 64 bits (float only 32 / 64) |
| `endian` | words × bytes: `be_be` (0), `le_be` (1, default, OM default), `be_le` (2), `le_le` (3); `le_be` = low word first |
| `bit_width`, `bit_pos` | bit field 0–64 (0 = whole value) and its position 0–63 (no float with a field) |
| `divisor` | decimal text other than 0 (default `"1"`): value = raw / divisor, written raw = value × divisor |
| `period_ms` | 0 or 100–3600000 (default 1000): input read period (0 = as often as the bus allows); output: 0 = write on change only, > 0 also rewrite every period |
| `paused` | `true`: not read / not written; an input never times out |

`GET /api/plugins/config?id=modbus` → `{"id", "type", "name", "board", "config", "limits": {"channels", "name",
"period_min_ms", "period_max_ms"}, "buses": [{"id", "name", "enabled"}], "channels": [...]}` (every channel field).
`PUT /api/plugins/config?id=modbus` 🔒 body `{"name"?, "channels": [...]}` (at most 12288 B): 400 with `field`
`channels[i]` and the Polish rule text (e.g. „za dużo kanałów Modbus: najwyżej {n} na tej płytce”, „magistrala RS485
jest wyłączona – włącz ją na stronie „Płytka””, „nie ma takiej magistrali RS485 – dodaj ją na stronie „Płytka””), 503
while the bus list is busy, `{"ok": true, "changed": false}` without a change, else written and applied live
(`changed` true). `GET /api/plugins` lists `modbus` (`enabled` = it has channels, `channels`, `binding_issues`).

`GET /api/plugins/state` → `modbus`:

```json
{"channels": [{"id": "temp-zasilania", "bound": true, "linked": true, "sn": 100000004, "port": "ain0",
               "issue": "none", "output": false, "paused": false, "has_value": true, "value": 4.5, "age_s": 1,
               "errors": 0, "last_error": "none", "last_exception": 0}],
 "no_data": 0, "binding_issue_count": 0, "binding_issues": []}
```

`linked` – a port names the channel; `bound` – and its register type fits it (`issue` `kind_mismatch` otherwise);
`output` – bound to a DOUT / AnalogOUT (written); `value` – input: the last valid value in port units (DIN 0/1,
AnalogIN volts), output: the last value written; `has_value` false after „no data” (max(3 × period, 10 s)) or before
the first answer; `last_error` `none`, `timeout`, `crc`, `frame`, `exception` (code in `last_exception`), `aborted`,
`queue_full`, `bus_off`, `out_of_range`; `binding_issues` as the ESP32 ones (`modbus/...` targets).

## Modbus on the dashboard (`/api/status` → `modbus`, 0.2.55)

`{"channels", "bound", "no_data", "failing", "binding_issues", "errors", "no_memory", "config"}`: channels of the file;
bound ones; bound inputs without data (paused ones not counted); bound channels whose last request or value failed;
`modbus/...` bindings with an issue; failed requests and refused values since the start; channels configured but no
memory for their state; load state of `/plugins/modbus.json`.  Dashboard items (area „Wtyczki”): „Kanały Modbus nie
działają” (file not used, warning; no memory, error), „Modbus: kanały bez odpowiedzi” („{n} z {m} kanałów nie mają
wartości: {names}”, names from `/api/plugins/state`, 0.2.56), „Błędy kanałów Modbus”, „Błędne
podpięcia kanałów Modbus” (warnings).

## 1-Wire on the dashboard (`/api/status` → `onewire`)

| Field | Meaning |
|---|---|
| `enabled`, `gpio` | configuration in effect: a bus on; the pin of the first bus (absent when none; deprecated since 0.2.41) |
| `level` | `off`, `ok`, `warn` (lost sensors, CRC errors, binding issues, too many devices, a ROM on two buses), `err` (a bus state not `ok`) |
| `buses` | 0.2.41: one entry per configured bus `{"id", "gpio"?, "state", "sensors", "present", "lost", "crc_errors", "scanning", "too_many", "duplicate_roms"}`; `state` has the values of `bus`; `duplicate_roms` = ROMs its last scan found that another bus already reads (kept there). The dashboard shows each bus' faults as „1-Wire ow2 (GPIO13): …” |
| `duplicate_roms` | 0.2.41: sum of the buses' `duplicate_roms` |
| `bus` | the worst state of the enabled buses (deprecated since 0.2.41, kept one release; order driver_error, pin_conflict, no_pin, bus_error, no_devices, ok): `off`, `no_pin`, `pin_conflict` (the pin is an ESP32 channel too: neither uses it), `driver_error` (RMT did not start; retried every 30 s), `no_devices` (no presence pulse: nothing connected or the 4.7 kΩ pull-up missing), `bus_error`, `ok` |
| `sensors`, `present`, `lost`, `bound`, `unsupported` | table entries; answering now; thermometers that failed 3 read cycles in a row; bound by a port; devices of another family |
| `crc_errors`, `read_errors` | wrong CRC (scratchpad or ROM); reads without an answer – since the start |
| `scanning`, `scanned` | a scan waits or runs; a scan finished since the start |
| `last_scan_age_s`, `last_scan_found`, `last_scan_result` | with `scanned`: seconds since it, devices found, `done`/`no_devices`/`bus_error`/`crc_error`/`found` (step limit) |
| `too_many` | a last scan found more than 20 devices on its bus (or the board's sensor limit was reached) |
| `binding_issues`, `config` | `onewire/...` bindings with an issue; load state of `/plugins/onewire.json` |
| `calibration` | 0.5.7: thermometer correction `{"enabled", "active", "pending", "no_memory", "file"?, "count", "applied", "max"}` as in `GET /api/plugins/onewire/calibration`. The dashboard warns „Korekta termometrów 1-Wire nie działa” while `enabled` and not `pending` with `no_memory` or `file` `invalid`/`read_error`/`no_files` (the readings then pass through unchanged) |
| `lost_sensors` | 0.1.257: bound sensors that are lost, from both sources: `{"sn", "source": "bus", "rom", "bus"}` (the bus stopped answering) and `{"sn", "source": "mqtt", "topic"}` (an MQTT input bound to the sensor got no valid message for longer than its "no data" time); `sn` = the ONE_WIRE device. The dashboard shows them as „Zgubione czujniki 1-Wire” also while the bus is off |

## RS485 buses (`/api/status` → `rs485`, `GET /api/plugins/state` → `rs485`, 0.2.53)

One entry per configured bus (`/plugins/rs485-<n>.json`, docs/clu-plugins.md 15), the same array in both answers:

```json
[{"id": "rs485-1", "state": "ok", "tx_frames": 120, "rx_frames": 118, "timeouts": 2, "crc_errors": 0,
  "frame_errors": 0, "exceptions": 0, "last_error": "timeout", "last_error_age_s": 35, "last_device": 7,
  "slave": false, "slave_map_failed": false}]
```

| Field | Meaning |
|---|---|
| `id` | `rs485-<n>` (list position + 1) |
| `state` | `off` (disabled in its file), `ok` (UART driver installed), `driver_error` (an ESP-IDF UART call failed: install retried every 30 s, a failure during a transaction aborts the bus' jobs), `pin_conflict` (its pins or UART unit collide with another plugin's claims: the bus stays off) |
| `tx_frames`, `rx_frames` | request frames sent; complete responses with a valid CRC (normal or exception) – since the driver start |
| `timeouts`, `crc_errors`, `frame_errors`, `exceptions` | transactions without a (complete) response in time; a wrong CRC; a wrong unit, function, byte count or echoed field; a Modbus exception response |
| `last_error` | `none`, `timeout`, `crc`, `frame`, `exception` – the last failed transaction (an aborted one is not counted) |
| `last_error_age_s`, `last_device` | seconds since that error and the unit address of its device; `null` while `last_error` is `none` |
| `slave` | 0.3.14: `true` while the bus is in the GATE slave role (a ModbusSlaveConfigRTU object, docs/gate-modbus/modbus.md 8): the counters then count the master's requests – `rx_frames` requests with a valid CRC for an answered unit or a broadcast (0.3.42: frames of other units – another slave's traffic – are not counted), `tx_frames` replies, `crc_errors` / `frame_errors` broken requests, `exceptions` exception replies (`last_device` = the addressed unit) |
| `slave_map_failed` | 0.3.14: `true` when the last GATE slave register map could not be stored (no memory; retried) |

The counters start at 0 with each driver start (enable, re-route, restart).  The dashboard (0.2.54) shows a bus that
does not work as an error „RS485 rs485-1 nie działa” („Sterownik UART nie wystartował.” / „pin w konflikcie”, action
„Płytka”); `timeouts` that grew since the previous status as a warning „RS485 rs485-1: brak odpowiedzi” („{n} zapytań
bez odpowiedzi, ostatnie {age} temu (urządzenie {dev}).”, action „Płytka”); otherwise the transmission errors as
„RS485 rs485-1: błędy transmisji” (a warning while the last error is younger than 10 minutes, information
afterwards).  The „Płytka” RS485 card shows `tx_frames`, `timeouts`, `crc_errors` and the age of the last error.
With `slave_map_failed` the dashboard shows the error „RS485 {id}: mapa rejestrów slave nie zapisana” („Brak pamięci
na mapę rejestrów obiektów ModbusSlaveRTU – master Modbus ich nie odczyta.”, action „Płytka”, 0.3.14).

## MQTT on the dashboard (`/api/status` → `mqtt`)

| Field | Meaning |
|---|---|
| `enabled`, `settings_valid`, `running`, `connected` | settings on; URL and prefix valid and, in mode `ca`, a CA present; client started; connected |
| `level` | `off`, `ok`, `warn` (connected with an irregularity), `err` (on but not connected or settings invalid) |
| `tls`, `tls_insecure`, `ca_present` | `mqtts://`; `mqtts://` with `none` (dashboard warning); CA file present |
| `last_error`, `last_error_age_s` | `none`, `transport` (another transport failure: connection reset or lost), `tls`, `refused`, `auth`, `subscribe`, `config`, `ca_missing`, `no_memory`, `tls_unsupported` (0.2.57), `dns` (0.3.31: broker name not resolved), `port_refused` (0.3.31: connection refused on the port), `no_answer` (0.3.31: no answer within the connect timeout), `low_memory` (0.5.3, Z-742: the session was not started, internal free RAM below the board's start threshold or no block for the session's largest block; the page shows „za mało wolnej pamięci RAM – MQTT nie wystartował (ponowna próba co 5 s)”); seconds since it |
| `rx_per_s`, `tx_per_s` | messages received / published in the last whole second (header pill) |
| `rx_per_min`, `tx_per_min` | 0.3.31: the same in the last whole minute (the pill and chip show them while both per-second rates are 0) |
| `rx_total`, `tx_total`, `connects` | counters since the start |
| `flapping` | 0.3.31: at least 4 connections within 5 min (the broker keeps dropping openClu, e.g. a duplicate client id); level `warn`, attention item „Broker rozłącza openClu” |
| `decode_errors`, `last_decode_error` | rejected payloads: `empty`, `too_long`, `not_json`, `field_missing`, `not_binary`, `not_number`, `out_of_range` |
| `last_decode_error_age_s`, `decode_errors_recent` | 0.3.31: seconds since the last rejection (only with `decode_errors` > 0); the last one is younger than 10 min (only then level `warn` and the attention item) |
| `publish_failed`, `publish_failed_recent`, `events_dropped` | messages the client refused; 0.3.31: the last refusal is younger than 10 min (level and attention item); received events lost on a full queue |
| `field_missing[]` | 0.3.31: input channels whose last message lacked the key: `{"id", "name", "field", "fields", "fields_more", "field_hint"}` as in `/api/plugins/state`; the dashboard offers each field as a choice |
| `channels`, `no_data`, `binding_issues` | channel count; bound inputs without data (paused inputs not counted, 0.1.255); `mqtt/...` bindings with an issue (also a port that does not fit the channel type) |
| `mirror_ports`, `mirror_no_memory` | 0.2.52: mirrored ports (0 while both mirror switches are off); a mirror switch is on but its memory could not be allocated (dashboard error „Lustro: brak pamięci”) |
| `temps_sensors`, `temps_period_s` | 0.2.52: valid sensors published in the last temperature round; the period (both 0 while the temperatures are off) |
| `config`, `prefix` | load state of `/plugins/mqtt.json`; topic prefix in effect |

## Wtyczki na pulpicie (`/api/status` → `plugins`)

| Pole | Znaczenie |
|---|---|
| `channel_count` | liczba kanałów wtyczki ESP32 (piny, i `backlight` gdy obraz ma ekran) |
| `channels_enabled` | kanały pinów w użyciu (tryb inny niż `off`, pin dostępny) |
| `channels_unavailable` | kanały skonfigurowane, których pin zajmuje funkcja płytki |
| `lua_ready` | Lua wczytana – wyjścia idą za portami DOUT (bez Lua zachowują stan, 0.2.37) |
| `board_config` | jak przy starcie odczytano `/plugins/board.json` (wartości jak `config` w `GET /api/board/pins`) |
| `config` | jak przy starcie odczytano `/plugins/esp32.json` (te same wartości) |
| `not_started` | wtyczka nie wystartowała: `config` to `invalid`, `other_board`, `read_error` albo `no_files`, albo w `/plugins/` leży plik wtyczki, której openClu nie uruchomił (`files`) |
| `outputs_safe` | removed in 0.2.37 (outputs behave like IO_MODULE_DIN_8 and have no safe state, `docs/clu-plugins.md` 4.6) |
| `issue_count` | liczba nieprawidłowości wtyczek na pulpicie |
| `level` | worst plugin state for the dashboard (`ok`, `warn`, `err`) |
| `adc_errors` | 0.2.42: ESP32 analog value channels whose ADC calibration failed (dashboard item) |
| `expanders_no_memory`, `expanders[]`, `i2c_buses[]` | only with `i2c_expander`: an expander could not get memory (0.2.57, „Ekspandery bez pamięci”); expanders `{"id","name","builtin","state"}` (state as in `GET /api/plugins/state`); own I2C buses `{"id","enabled","running","failed","pin_conflict"}` (`pin_conflict` 0.5.43, Z-874 A4-03: not started because its pins conflict with a board pin, a board function outside mode "gpio" or another plugin; `failed` is then true too) |
| `binding_issue_count`, `binding_issues` | podpięcia portów z nieprawidłowością, jak w `GET /api/plugins/state` (najwyżej 8 pozycji) |
| `files` | pliki `/plugins/<id>.json`, które nie są działającą wtyczką: `id`, `issue` (`unknown_type`, `other_board`, `bad_schema`, `not_json`, `invalid`) |
| `sampler` | 0.5.6 (Z-752): pin sampling of the cluplug task: `period_ms` (pin sample period of the board spec, 10 ms on every board since 0.5.10, before 20 ms), `missed` (0.5.10, Z-770: sample gaps since start in which a cluplug pass read the pins more than `tolerance_ms` after the due sample, i.e. more than `period_ms` + `tolerance_ms` = 40 ms between two reads; one per gap, not per sample – an irregularity, shown in the attention list „Pominięte próbki wejść pinów”; 0.5.6–0.5.9: pin samples skipped by a pass late by a period or more), 0.5.10: `tolerance_ms` (late-pass tolerance, 3 periods = 30 ms), `last_late_ms` (how late the last counted gap was read [ms], 0 = none), `pass_max_us` (longest cluplug pass at its high priority since start [µs]; passes with long work at the low priority are not counted; 0.5.11, Z-771: the own work of the pass – the smaller of its wall time from its start to its delay call and its CPU time from the FreeRTOS run-time counter of the task – so the time of higher-priority tasks that preempted it, e.g. the 5 ms task list walk of the CPU load sample, no longer counts; 0.5.10 gave the wall time, 4–6.4 ms on the KC868-A8; a span of two passes after a pass that ended late is not counted, the late pass shows in `missed`; KC868-A8 2026-10-21: about 0.32 ms on average, 1.2–1.4 ms for a pass that applies a DOUT change to the expander or takes a project reload, about 2.3 ms for the first pass with the module list after boot, Z-773 accepted 2026-10-21; test limit < 5 000 µs, half the 10 ms sample period). Replaces the 0.2.22–0.5.4 fields `base_ms`, `drops` and `core0_percent` of the `dinsamp` task |

Pulpit pokazuje sekcję „Wtyczki” i każdą z tych nieprawidłowości, a także przepełnienie kolejki
wejść (`clu.port_input_overflow`).

## Układ ekranu (usunięty w 0.1.203)

Układ ekranu powiązany z Grentonem (etap 3, `/api/status` → `layout`, `GET`/`PUT /api/panel/layout`,
`clu.remote`) usunięto decyzją operatora 2026-10-11. Plik `/panel/layout.json` (i ewentualny
`layout.json.tmp`) zostawiony na openClu przez wcześniejszy firmware nie jest czytany ani kasowany;
zajmuje miejsce na partycji `storage`, dopóki partycja nie zostanie sformatowana.

## WebSocket status push (`GET /api/ws`, 0.9.7)

Operator decision 2026-11-02; shared code espPlatform 0.9.7 (`platform/docs/contract.md` section 16). Only on a board
with `ws_push` in `board.features` (every full and tfbus image); in a lite image the route does not exist (404) and the
page never opens it.

- Auth: none, an open read like `GET /api/status`. Origin rule: the handshake must carry `Origin` equal to
  `http://<Host>` or `https://<Host>` of the same request (case-insensitive) and no `Sec-Fetch-Site` of `cross-site`
  or `same-site`; a missing or `null` Origin is refused (a browser always sends it with a WebSocket), so another site
  cannot read the state. Host itself is not compared with openClu's names, as for `GET /api/status`.
- Handshake: the server always answers `101 Switching Protocols` (the SDK has no hook before it); a refused client then
  gets a close frame and the connection ends: `1008` foreign or missing Origin, `1013` both places taken (at most
  `cfg::kWsMaxClients` = 2 pages at once), `1001` push switched off (openClu has no setting for it, so never today).
- Server frames: one text frame every `cfg::kWsPushIntervalMs` (2 s) and at once after a page connects, holding exactly
  the `GET /api/status` document (same builder, at most `cfg::kStatusCacheBytes` = 32 KB; a larger one is not pushed
  and logged once); nothing is built while no page is connected. A ping when the page sent nothing for
  `cfg::kWsPingMs` (20 s); the page is closed when it sent nothing for `cfg::kWsClientTimeoutMs` (60 s), and dropped
  without a close frame when it cannot take a frame within `cfg::kHttpSendTimeoutS` (5 s) or still has the previous
  one in its send buffer.
- Client frames: a ping is answered with a pong, a close with a close; text, binary and pong frames change nothing.
  A frame above 125 bytes closes the connection with `1009`. Nothing over the socket changes openClu's state.
- Page: `js/push.js` (shared) and `js/status_push.js` (embedded only with `ws_push`). After a successful status
  request the page opens the socket; while it delivers, the page does not request `/api/status` and takes every pushed
  document like a requested one; a request still on its way is dropped. When the socket fails, is refused, closes or
  stays silent for 10 s, the page requests again at once and tries a new socket after 5 s, doubling up to 60 s.
- Log: each kind of refused or dropped page (`ws` tag) once; refusals again after a page was admitted, drops again
  after a push reached every page; nothing per push.
- Sessions: a push connection counts among the web client sockets but is never closed as idle or to make room for
  another client (`docs/architektura.md`).

## Gotowość (`/health/ready`)

```json
{"status": "degraded", "reason": "plugins: wtyczka nie wystartowała – konfiguracja odrzucona",
 "checks": {"display": true, "touch": true, "safe_mode": true, "memory": true, "auth": true,
            "firmware_confirmed": true, "plugins": false, "mqtt": true, "onewire": true, "rs485": true,
            "clu": true, "board": true, "rtc": true},
 "version": "0.1.113", "build": "abc1234", "uptime_s": 42,
 "memory": {"internal_free": 61200, "internal_min_free": 48800, "internal_largest": 28672,
            "internal_free_limit": 12288, "internal_largest_limit": 4096, "stack_limit": 512,
            "heap_low": false, "stack_low": false},
 "tasks": [{"name": "net", "core": 0, "stack_free": 2867, "stack_low": false}]}
```

0.5.2 (LITE 4c): `memory` has the keys of `/api/status` `memory` without the PSRAM ones, `tasks[]` the rows of
`/api/status` `tasks[]`; both on every board.  0.5.2 (LITE stage 10): `script` is the object of `/api/status`
`clu.script` (the project state of either engine; the anomaly list and counts only of the static engine, 0.5.60: true
`loaded`, `emergency`, `ready`, `load_error`, `objects` on a Lua board); it adds no check (an emergency start already degrades `clu`).

`status`: `ready` (200), `degraded` (200, openClu działa w ograniczonym zakresie) albo `not-ready`
(503). `reason` – przyczyna pierwszego sprawdzenia o najgorszej wadze. Sprawdzenia (`checks`,
`true` = w porządku):

| Sprawdzenie | Waga przy błędzie | Kiedy błąd |
|---|---|---|
| `display` | not-ready | wyświetlacz nie wstał (poza obrazem bez ekranu i bootem, w którym eskalacja awarii wyłączyła ekran) |
| `touch` | not-ready | panel dotykowy nie odpowiada (poza obrazem bez ekranu i bootem, w którym eskalacja awarii wyłączyła ekran); 0.14.7: also while the GT911 fails 3 reads in a row (it is then polled once per second until it answers) |
| `i2c` | degraded | 0.14.7, only where the board has an I2C bus (`hw.i2c` present): the board I2C bus did not start (reason "i2c: magistrala I2C płytki nie działa") |
| `expander` | degraded | 0.14.7, only where the board has the CH422G (`hw.expander` present): the expander does not answer; the firmware retries it once per second and starts the touch controller after it answers (reason "expander: ekspander CH422G nie odpowiada") |
| `safe_mode` | degraded | 0.3.16: the crash escalation left anything out of this boot (`device.safe_mode.active`); reason "safe_mode: tryb awaryjny po serii awarii – część funkcji wyłączona" |
| `memory` | degraded | mało wolnej pamięci wewnętrznej |
| `stack` | degraded | 0.5.2: a task has less free stack than `memory.stack_limit` (reason "stack: zadanie ma mało wolnego stosu") |
| `auth` | degraded | brak hasła administratora |
| `firmware_confirmed` | degraded | nowa wersja czeka na potwierdzenie |
| `mqtt` | degraded | MQTT on but not connected or its settings invalid (`mqtt.level` = `err`; reason "mqtt: brak połączenia z brokerem") |
| `onewire` | degraded | 1-Wire on but its bus does not work (`onewire.level` = `err`; reason "onewire: magistrala 1-Wire nie działa") |
| `rs485` | degraded | 0.2.53: an enabled RS485 bus in state `driver_error` or `pin_conflict` (`rs485[]`; reason "rs485: magistrala RS485 nie działa") |
| `board` | degraded | a boot check result has level error (`/api/status` → `board.checks`; reason "board: obraz nie pasuje do płytki (pamięć flash, partycje albo układ)"), 0.2.35 |
| `rtc` | degraded | 0.5.14, every board (`true` without the `rtc` feature): the board RTC (PCF85063) did not answer – at the boot read or the last write after SNTP / `SetDateTime` (`hw.rtc`; reason "rtc: zegar RTC płytki nie odpowiada"; Z-776, A-110). Since 0.5.16 a working chip without a valid time does not degrade readiness (`hw.rtc_time_valid`, Z-786) |
| `oled` | degraded | 0.5.28, every board (`true` without the `oled_service` feature): the SSD1306 service OLED did not answer at boot or its last transfer (a frame, the final off) failed (`hw.devices[]` `ssd1306`; reason "oled: wyświetlacz OLED nie odpowiada"; Z-793); 0.5.39 (Z-864): also when openClu answered but the service screen got no work memory – openClu is switched off for this boot (reason "oled: ekran serwisowy wyłączony – brak pamięci") |
| `nvs` | degraded | 0.5.43 (Z-870), every board: the NVS was erased under existing files at this start (`config.nvs_erased`; reason "nvs: ustawienia skasowane przy starcie") |
| `storage` | degraded | 0.5.39 (Z-864), every board: the LittleFS storage partition is not mounted (`device.storage_mounted` false; reason "storage: pamięć plików niedostępna (<device.storage_fault>)" since 0.5.43): no Grenton files, plugin files or Storage values |
| `plugins` | degraded | wtyczka nie wystartowała (`plugins.not_started`); since 0.2.37 Lua not loaded does not lower this check (`outputs_safe` removed; since 0.5.61 the `clu` check reports it) |
| `tfbus` | degraded | 0.5.20, tfbus image only: the TF-Bus UART did not start (reason „TF-Bus: UART nie wystartował”) or the transmit guard tripped („TF-Bus: zadziałało zabezpieczenie nadawania”); 0.5.21: the module model got no memory („TF-Bus: brak pamięci na model modułu”), the SmartPanel screen got no snapshot from the model within 5 s of the start („TF-Bus: model nie podał obrazu ekranu SmartPanel”); 0.5.39 (Z-864, checked first): the module never started („TF-Bus: moduł nie wystartował (…)” with the cause: linia nie przełączona na odbiór, wyłączony po serii awarii, brak pamięci, nie utworzono zadania) or its status block got no memory („TF-Bus: brak pamięci na stan modułu”) |
| `clu` | degraded | 0.3.43 (D-12): the first that applies – integration off („clu: integracja wyłączona – brak stałych fabrycznych albo Secret Key”), the Grenton task not running („clu: zadanie emulacji CLU nie działa”; also briefly before its first status after boot), the CLU emergency script („clu: skrypt awaryjny CLU (błąd ładowania)”), 0.5.61: nothing runs although a project was uploaded or a load failed („clu: żaden projekt ani skrypt awaryjny nie działa”; an openClu device in the factory phase with no failed load is not a fault; also briefly during a load), the UDP socket of the CLU protocol is not open („clu: gniazdo UDP protokołu CLU nie działa”), the project key not stored („clu: zapis klucza projektu nieudany”). A new openClu without a project runs the emergency script like the CLU (no a:\\MAIN.LUA, NEW-16), so it reads `degraded` with the emergency reason, as since 0.3.43; every reason of this check is `degraded`, never 503 |

## Sieci Wi-Fi (`/api/wifi/scan`)

Registered only on a board with Wi-Fi (`board.features.wifi`); elsewhere the routes do not exist (404) and their code
is not built (op. 2026-10-23).

```json
{"scanning": false, "failed": false, "age_s": 4,
 "networks": [{"ssid": "Dom", "rssi": -52, "bars": 4, "secure": true}]}
```

- Jedna pozycja na SSID, niezależnie od liczby rozgłaszających go punktów dostępowych (mesh,
  repeatery, pasma) – z najsilniejszym sygnałem i zabezpieczeniem tego punktu. Sieci ukryte
  pominięte, najwyżej 20 pozycji (najsilniejsze), malejąco po `rssi` [dBm]; `bars` 0–4.
- Wynik jest w pamięci podręcznej. `GET` tylko go czyta. `POST` zleca nowy skan, gdy wynik jest
  starszy niż 30 s (albo z `?refresh=1`) – odpowiedź ma wtedy `"scanning": true`; strona odpytuje
  `GET`, aż `false`.
  Skany nie częściej niż co 10 s. `age_s: null` = jeszcze nie było udanego skanu;
  `failed: true` = ostatni skan nieudany (lista z poprzedniego).
- Board without the feature `wifi`: same routes and JSON shape; every `POST` answers at once
  with `"scanning": false, "failed": true` and an empty list (no radio).  The settings `wifi_ssid` / `wifi_pass` /
  `ap_mode` stay on every board (rule G6); `ap_mode` there offers only `service` (service mode without an AP).
- Bez logowania. `POST` z innej strony niż openClu dostaje `403` (jak każda zmiana stanu), bo skan
  przełącza kanały – klient AP może na ok. 2 s stracić
  łączność; trwająca próba łączenia z siecią klienta jest przerywana i ponawiana później.

## Ekran (`/api/status` → `display`)

```json
"display": {"state": "ok", "frame": 1234, "bounce_lines": 20, "pclk_hz": 15000000, "frames": 1200, "full_frames": 3,
            "switch_late": 0, "render_us_last": 2100, "render_us_max": 48000, "area_px_last": 6400,
            "area_px_max": 384000}
```
`state`: `none` – board without the display feature (`state` is the only key); stan normalny, strona nie pokazuje
podglądu ekranu. `ok` – ekran działa. `failed` – openClu powinien mieć ekran, a sterownik ekranu
albo zadanie `ui` nie działa (też w trybie awaryjnym); nieprawidłowość na pulpicie. `frame` (brak
przy `none`) – numer klatki pokazanej teraz: rośnie tylko wtedy, gdy zadanie `ui` pokaże nową
klatkę, a po restarcie zaczyna od 0. Strona pobiera `/api/screen` dopiero, gdy `frame` się
zmieni.
`bounce_lines` (0.2.9; absent with `none`) – build configuration of the screen: LCD bounce-buffer lines
(`cfg::kLcdBounceLines`: 20 since 0.2.11, 10 in 0.2.9–0.2.10). The field `render_variant` (0.2.9–0.2.16, `"partial"`
or `"direct"`) was removed in 0.2.17 with the DIRECT variant: PARTIAL is the only render path.
`pclk_hz` (only when the panel driver runs; absent with `none` and when the driver failed) – the LCD
pixel clock last accepted by the driver [Hz]: 15000000 with the screen on, 4300000 while the screen is
off. The driver switches at the next VSYNC, so for at most one frame the stream may still run at the
previous clock. The dashboard shows `Procesor 80 MHz, zegar ekranu 4,3 MHz (oszczędzanie).` (from
`power.cpu_mhz` and `display.pclk_hz`) only while `power.state` is `screen_off`.

Frame statistics (0.2.4, Z-200; only while the `ui` task runs, absent with `none`, with `failed` and when
the statistics lock stayed busy for this answer), all counted since the start, uint32:
- `frames` – LVGL renders that drew something (one per shown frame).
- `full_frames` – renders whose drawn area reached the whole screen (384000 px): screen change, wake.
- `switch_late` – frame switches not confirmed in time; only the DIRECT variant (removed in 0.2.17) switched frames,
  so since 0.2.17 it is always 0.
- `render_us_last`, `render_us_max` – render time of the last frame / the longest one [µs]: layout, drawing and
  copying the areas into the panel frame.
- `area_px_last`, `area_px_max` – drawn pixels of the last frame / the largest one (sum of its areas).

In the PARTIAL render (0.2.5; the only render path since 0.2.17) a frame is one LVGL refresh (its areas copied
into the single panel frame) and `area_px_*` sum the flushed chunks of 24 lines.

The dashboard shows the warning „Ekran: spóźnione przełączenia klatek” only when `switch_late` > 0, with
the render time and area maxima. The IDF 5.4 RGB driver has no event for a bounce-buffer underrun or a
missed VSYNC, so they are not counted (`docs/zaleglosci.md` Z-200).

## Obraz ekranu (`GET /api/screen`)

The frame the screen shows at the time of the request, at half size (Z-160, operator decision
2026-10-12): 400 × 240 for the 800 × 480 screen, each pixel the rounded mean of a 2 × 2 block of the
frame per channel (a one-pixel line stays visible). The firmware sends a 16-byte header and the
pixels packed with a lossless run-length code (`application/octet-stream`,
`Transfer-Encoding: chunked`). The raw preview is 192 000 B; even the worst case (noise) packs to at
most 192 870 B and fits the snapshot buffer of 196 086 B allocated once in PSRAM. A flat LVGL screen
packs to a few KB. The browser scales the image up 2× and makes the PNG (800 × 480). Strona pobiera obraz tylko na
żądanie użytkownika (przyciski „Pokaż ekran”/„Odśwież obraz” i „Zapisz PNG” na „Przeglądzie”)
and, since 0.1.267, every 30 s while the SmartPanel tab is open and visible.

| Bajty | Pole | Wartość |
|---|---|---|
| 0–3 | znacznik | `PSCR` |
| 4 | wersja nagłówka | 1 |
| 5 | format pikseli | 1 = RGB565: słowa 16-bitowe little-endian, bity 15–11 czerwony, 10–5 zielony, 4–0 niebieski |
| 6–7 | szerokość [px] | uint16 LE (400: half of the screen width) |
| 8–9 | wysokość [px] | uint16 LE (240: half of the screen height) |
| 10 | kodowanie pikseli | 0 = surowe, 1 = kod długości serii (firmware wysyła zawsze 1) |
| 11 | zarezerwowane | 0 |
| 12–15 | numer klatki | uint32 LE, ten sam co `display.frame` w `/api/status` |

Piksele to `szerokość × wysokość` słów RGB565, wiersze od góry, bez wypełnienia. Przy kodowaniu 0
leżą wprost po nagłówku. Przy kodowaniu 1 po nagłówku idą żetony, aż do końca odpowiedzi:

| Pierwszy bajt | Dalej | Znaczenie |
|---|---|---|
| `0LLLLLLL` | `L + 1` pikseli po 2 B | piksele wprost, 1–128 |
| `10LLLLLL` | 1 piksel | ten piksel `L + 2` razy (2–65) |
| `11LLLLLL` | 1 bajt `M`, 1 piksel | ten piksel `(L << 8 \| M) + 66` razy (66–16 449) |

Kod musi dać dokładnie `szerokość × wysokość` pikseli; inaczej obraz jest uszkodzony. Runs do not
cross the slices of 2 screen rows (1 preview row, 0.2.8; 8 rows before) in which the firmware downscales and
packs the frame.

- `ETag: "<identyfikator uruchomienia, 8 cyfr hex>-<numer klatki>"`, `Cache-Control: no-cache`.
  Zapytanie z `If-None-Match` wskazującym klatkę pokazaną teraz dostaje `304` bez treści.
  Identyfikator uruchomienia jest losowy po każdym starcie, więc ETag sprzed restartu nie pasuje.
- Jeden transfer naraz. Błędy (JSON jak wyżej): `404` „openClu nie ma ekranu” (`display.state`
  `none`), `503` „ekran nie działa” (`failed`), `503` „obraz ekranu pobiera już inna przeglądarka
  – spróbuj za chwilę”, `503` „ekran nie pokazał jeszcze żadnej klatki”, `503` „ekran nie oddał
  klatki na czas – spróbuj ponownie”, `503` „brak pamięci na obraz ekranu”, `503` „ekran zmienił
  się w czasie kopiowania – spróbuj ponownie”.
- Since 0.2.8 the frame is read in paced slices of 2 rows with a 1 ms block after each (at least 240 ms per image,
  the time logged once per new maximum as `image capture new max`), so the capture does not take the PSRAM bandwidth
  the LCD needs (Z-200). DIRECT: the frame stays pinned for the whole packing; a new screen frame that would be drawn
  into it waits, at most 3 s (`cfg::kUiFrameHoldMaxMs`), then openClu answers `503` „ekran zmienił się w czasie
  kopiowania – spróbuj ponownie”, never with an image of two frames. PARTIAL (the board variant): only one slice
  at a time is protected; the screen keeps drawing between slices, so **one image may combine two consecutive screen
  states** (no slice is torn). The header frame number and the ETag are those of the frame shown when the capture
  began; a later state in the image is fetched again on the next request, because the frame number has moved on.
  When the screen draws without a pause for a slice for 500 ms (`cfg::kScreenPinWaitMs`) the answer is `503`
  „ekran nie oddał klatki na czas – spróbuj ponownie”. Wysyłka migawki nie trzyma ramki, więc wolne łącze nie
  wstrzymuje ekranu. Wysyłka ma limit 15 s (`cfg::kScreenSendMaxMs`); po nim openClu zamyka
  połączenie przed końcem obrazu i przeglądarka dostaje błąd sieci.
- No password (operator decisions 2026-10-10 and 2026-10-13). Since 0.1.267 (operator decision
  2026-10-13, variant B) a request while the screen is off (`power.state` `screen_off`) first wakes it
  exactly like a touch – the screen-off timer starts again, so it goes dark after the normal timeout –
  and waits up to 1500 ms (`cfg::kScreenWakeWaitMs`) until the ui task renders and shows a new frame;
  then the preview is taken as above. Errors of the wake: `409` „ekranu nie można teraz obudzić –
  steruje nim wyjście modułu albo trwa zmiana stanu” (the backlight channel is bound to a module output,
  the power lock was busy, or deep sleep) and `503` „Ekran nie obudził się na czas”. Waking is a state
  change done without login: an explicit operator exception to the rule „change = login”, because it
  only turns the screen on, as any touch does. The page refreshes the preview every 30 s while the
  SmartPanel tab is open and visible, so openClu screen does not sleep then (operator's choice).

### `POST /api/screen/wake` (0.1.267)

Wakes the screen the same way (no body, no login – operator decision 2026-10-13, see above) and waits
for the first new frame (at most `cfg::kScreenWakeWaitMs`). An awake screen only restarts its screen-off
timer and answers at once. `200 {"result": "accepted"|"already", "state": "active", "frame": 123}`
(`result` as in `POST /api/power`, `frame` = `display.frame` now). Errors: `404` „openClu nie ma ekranu”,
`503` „ekran nie działa”, `409` and `503` as for the preview wake above; a request from another site gets `403`
(same-origin check, 0.5.0).

### `POST /api/screen/touch` 🔒 (0.1.277)

A touch gesture drawn on the preview (operator decision 2026-10-13). Login required (`require_auth`).
Body:

```json
{"points": [{"x": 120, "y": 300, "t": 0}, {"x": 180, "y": 302, "t": 40}, {"x": 400, "y": 310, "t": 260}]}
```

`x`, `y` – panel pixels of the full screen (0–799, 0–479); `t` – milliseconds since the press. The first point
is the press (`t` = 0), the last one the release; times never go back. 2 to 128 points
(`cfg::kScreenTouchMaxPoints`), release at most 10 000 ms after the press (`cfg::kScreenTouchMaxMs`), body at
most 6144 B (`cfg::kScreenTouchMaxBody`). The trace is copied into the single trace slot of the `ui` module and the
answer comes at once: `200 {"points": 3, "duration_ms": 260}`. The `ui` task then replays it as touch input
with the same timing (position interpolated between the points) through the same input as the touch
controller: press, hold, long press, release and swipes work on the SmartPanel screen and on the service
screen like a finger, and every replayed reading counts as user activity. A sleeping screen is woken by the
replay exactly like by a finger, and the waking gesture does not reach the screen until its release. A real
finger on the panel during the replay wins: the replay stops at once. Nothing else differs from a real touch
(A-33).

Errors: `401`/`403` (login), `404` „openClu nie ma ekranu”, `503` „ekran nie działa”, `503` „brak pamięci na
dotyk”, `409` „poprzedni dotyk jest jeszcze odtwarzany na ekranie – spróbuj za chwilę” (the previous trace
is still being replayed), `400` with `"field": "points"`: „brak listy punktów dotyku”, „dotyk musi mieć co
najmniej punkt naciśnięcia i puszczenia”, „za dużo punktów dotyku”, „punkt dotyku musi mieć liczby całkowite x,
y i t”, „punkt dotyku poza ekranem”, „pierwszy punkt dotyku musi mieć czas 0”, „czasy punktów dotyku nie mogą
się cofać”, „dotyk trwa za długo”; `400`/`413` of the JSON body as for every request.

Web page (SmartPanel tab): logged in, the preview takes the mouse or a finger (pointer events, crosshair
cursor, no page scroll while a finger is on it); a ring marks the pressed point. The page keeps a move only
20 ms or more after the last kept point and 4 px or more away from it, ends a gesture at the limits above,
sends it after the release, refreshes the preview when the replay should have ended (plus 300 ms) and once
more 1 s later, then the 30 s automatic refresh goes on. Not logged in, the preview stays read-only (view and
wake) with the hint „Klikanie w podgląd wymaga zalogowania.”.

Sposób kopiowania ramki i współpraca zadań `ui` i `httpd`: `docs/architektura.md`, „Obraz
ekranu dla strony WWW”.

## Obciążenie procesora (`/api/status` → `cpu`)

```json
"cpu": {"window_ms": 2000, "cores_permille": [87, 412],
        "cores": [{"core": 0, "label": "Rdzeń 0 – sieć", "permille": 87},
                  {"core": 1, "label": "Rdzeń 1 – ekran", "permille": 412}],
        "tasks": [{"name": "ui", "core": 1, "prio": 4, "permille": 301},
                  {"name": "IDLE0", "core": 0, "prio": 0, "permille": 913}]}
```
Średnia z ostatniego okna (liczniki czasu zadań FreeRTOS); 1000 promili = cały rdzeń,
`core` = rdzeń przypięcia (-1 – dowolny), najwyżej 12 zadań malejąco. Pusty obiekt `cpu` –
pierwsze okno pomiaru jeszcze trwa.
`busy` (0.5.44, Z-165): `{"busy": true}` alone = the result was locked (the lock wait ran out), not a zero load; the
page keeps the previous values.
`tasks[].prio` (0.5.10, Z-770): the FreeRTOS priority of the task at the sample (`uxCurrentPriority` of the same
`uxTaskGetSystemState()` walk, so a task that holds a mutex a higher one waits for shows the inherited priority); the
card „Procesor” shows each task as „p5 · r0” (priority, core; „dowolny” without affinity).
`cores[]` (0.2.35): the same load per core with a label from the task layout – „Rdzeń 0 – sieć”, core 1
„Rdzeń 1 – ekran” on a board with a display, „Rdzeń 1 – CLU” otherwise (0.10.0).
Since 0.2.6 (Z-200) the load is sampled only while `/api/status` was requested within the last 10 s
(`cfg::kCpuLoadViewWindowMs`): the sample walks the task lists under the kernel lock (about 2 ms). Since 0.5.11 (Z-771) the full walk (`uxTaskGetSystemState()`, which also measures the free stack of every task inside the kernel lock: about 5 ms on the KC868-A8 at 160 MHz with 56 KB of free stack in 18 tasks) runs only on the first sample of a viewing and when the task count changes or a task is gone; the other samples read the cached tasks one by one by name without the stack scan (about 0.17 ms for 18 tasks, preemptible between tasks). The `cpu` object is
therefore empty on the first request after a pause and filled from a request about two sample periods (4 s) later;
the dashboard polling keeps it filled. Czas przerwań wlicza się do przerwanego zadania, więc
koszt przerwania ekranu na rdzeniu 1 mierzy ręczny pomiar „Koszt ekranu” (Diagnostyka na
ekranie). Autotest (`lcd_psram`) podaje, jaką część przepustowości PSRAM bierze ekran.

## Dziennik (`/api/logs`)

```json
{"next": 152, "dropped": 0, "entries": [{"id": 151, "t": 12345, "lvl": 3, "msg": "net: connected ..."}]}
```
Klient pamięta `next` i wysyła je jako `since`. `lvl`: 1 błąd, 2 ostrzeżenie, 3 info, 4 debug.
`dropped` > 0 – część wpisów wypadła z bufora. Po restarcie openClu stare `since` jest
rozpoznawane i klient dostaje cały bufor.

## OTA

```
curl -c /tmp/panel.cookie -H "X-Requested-With: fetch" -H "Content-Type: application/json" \
     -d '{"password":"<hasło>"}' http://<ip>/api/login
curl -b /tmp/panel.cookie -H "X-Requested-With: fetch" -H "Content-Type: application/octet-stream" \
     --data-binary @bin/<lite|full>/<env>/<version>/firmware.bin http://<ip>/api/ota
```
(0.11.0: log in once, then send the cookie and the CSRF header with every change.)
albo `python platform/scripts/flash/ota_upload.py --host <ip> --password <hasło> bin/<lite|full>/<env>/<version>/firmware.bin`.

Kontrole: rozmiar ≤ slot (5 MB on every OTA variant), nagłówek obrazu ESP32-S3 (only ESP32-S3 images exist; the
header check accepts only them), opis aplikacji, znacznik
projektu (`?force=1` go pomija), suma kontrolna.
Since 0.3.6 the marker is `#FW:TOUCH-PANEL:board=<id>;variant=<v>;chip=<c>#`; images 0.2.35–0.3.5 carry
`#FW:GRENTON-PANEL:board=…` and are accepted the same way (the legacy
`#FW:GRENTON-PANEL:WS-ESP32S3-LCD43#` of older images counts as `board=waveshare-s3-lcd43;variant=n16r8;chip=esp32s3`).
A marker of another board or variant is always refused (409, `force` does not skip it). A 0.2.34 or older openClu
looks for the old marker only, so updating it to 0.2.35 by OTA needs `?force=1` once. The route exists only on a
variant with OTA (`board.ota`). Po restarcie nowy firmware jest
potwierdzany po 60 s poprawnej pracy; awaria lub reset przed potwierdzeniem przywraca
poprzednią wersję.

### Odpowiedzi `POST /api/ota`

| Kod | Treść |
|---|---|
| `200` | `{"ok": true, "bytes": <odebrane bajty>, "partition": "<etykieta slotu, np. app1>"}`; restart po wysłaniu odpowiedzi |
| `400` + `field: "force"` | „obraz nie jest firmware openClu (brak znacznika; ?force=1 aby wymusić)” – jedyny błąd, który `?force=1` pomija; strona pokazuje wtedy „Wgraj mimo to” (z potwierdzeniem) |
| `400` | „plik za krótki”, „to nie jest obraz firmware ESP (zły nagłówek)”, „obraz dla innego układu niż ESP32-S3” (the chip of the running build: „…niż ESP32” on a classic ESP32 board, „…niż ESP32-P4”; 0.2.58), „brak opisu aplikacji w obrazie”, „uszkodzony obraz (suma kontrolna)”, „obraz odrzucony przy sprawdzaniu (<błąd ESP-IDF>)”, „przekroczony czas odbioru danych” |
| `409` + `field: "board"` | „Obraz dla innej płytki ({board} {variant}) – ta płytka: {board} {variant}” – the image marker names another board or variant; `?force=1` does not skip it (0.2.35) |
| `409` | „aktualizacja już trwa” |
| `411` | „brak Content-Length” |
| `413` | „obraz większy niż slot OTA” |
| `500` | „brak partycji OTA”, „brak pamięci”, „nie udało się przygotować slotu OTA (<błąd ESP-IDF>)”, „zapis obrazu do pamięci flash nieudany (<błąd ESP-IDF>)”, „nie udało się ustawić nowego obrazu do startu (<błąd ESP-IDF>)” |

Zerwane połączenie w trakcie wysyłania nie dostaje odpowiedzi; działający firmware zostaje bez zmian.

## Assets upload (`POST /api/ota/assets`, 0.3.26)

```
curl -b /tmp/panel.cookie -H "X-Requested-With: fetch" -H "Content-Type: application/octet-stream" \
     --data-binary @bin/<lite|full>/<env>/<version>/assets.bin http://<ip>/api/ota/assets
```
(the cookie of a `POST /api/login` as in section OTA)
or `python3 platform/scripts/flash/flash.py <env> --ota <ip>` (uploads it when openClu's `assets.version` / `assets.checksum`
differ from the set). Only on a variant with OTA and the `assets` feature (else 404). One upload at a time together
with `POST /api/ota`. Steps:

1. The first chunk (4 KB) is checked before anything is erased: header `PGAS`, format version of this firmware, the
   whole entry table (table CRC, every entry inside the image), image size of the header = `Content-Length` and
   ≤ partition. A refusal leaves the partition and the running assets unchanged.
2. 0.14.7: the whole body is received into one PSRAM buffer of `Content-Length` bytes (no such block: `503`, nothing
   changed) and verified completely: header, table and the CRC of every entry. A cut connection or a refused image
   frees the buffer; the partition and the running assets stay unchanged.
3. Every reader of the mapped partition is stopped (Z-188): the hi-res OLED fonts are cleared (low-res text), the
   reader gate is closed and the upload waits up to 2 s until no reader (OLED render, skin copy) is inside; then the
   mapping is released and `assets.state` is `updating`. The partition is erased and written sector by sector, the
   first sector last.
4. The written image passes the start check (header, table, every entry CRC through the mapping). An accepted image
   (`ok`, or `incomplete` – fonts of another build) is put into use without a restart: fonts registered, the skin
   reloaded, the OLED re-rendered. A refused one gets its first sector erased again: `assets.state` `invalid`, openClu
   runs with the low-res font and plain backgrounds until the next upload.

| Kod | Treść |
|---|---|
| `200` | `{"ok": true, "bytes": <bytes>, "version": <format>, "checksum": "<8 hex>", "state": "ok"|"incomplete"}`; no restart |
| `400` | „plik za krótki – to nie jest obraz assets”, „to nie jest obraz assets (brak nagłówka PGAS)”, „obraz assets w wersji {v}, firmware oczekuje wersji {w} – użyj assets.bin z tej samej kompilacji”, „uszkodzony nagłówek albo tabela obrazu assets”, „rozmiar pliku nie zgadza się z nagłówkiem obrazu assets”, „zapisany obraz assets ma błędną sumę kontrolną” (0.14.7: found in the received buffer, nothing changed; after the write: partition left invalid), „przekroczony czas odbioru danych” (0.14.7: nothing changed), „obraz assets dłuższy niż zapowiedziany (<błąd ESP-IDF>)” (nothing changed) |
| `409` | „aktualizacja już trwa”; „tablica partycji nie ma partycji assets – wgraj komplet przez USB” |
| `411` | „brak Content-Length” |
| `413` | „obraz assets większy niż partycja assets” |
| `500` | „brak pamięci” (chunk buffer, nothing changed), „zapis obrazu assets do pamięci flash nieudany (<błąd ESP-IDF>)” (erase or write failed: partition left invalid) |
| `503` | „grafika jest właśnie używana – spróbuj ponownie za chwilę” (a reader did not leave within 2 s; nothing changed); 0.14.7: „brak pamięci na cały obraz assets – obecna grafika bez zmian” |

0.14.7: a connection lost while the body is received gets no answer and changes nothing: the old image stays in use.

## Zrzut pamięci – stan (`/api/status` → `coredump`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `present` | bool | `true` – w partycji `coredump` jest zapisany zrzut pamięci |
| `size` | uint | rozmiar zrzutu [B]; pole nieobecne gdy `present` jest `false` |

## Autotest (`POST /api/selftest`) 🔒

Nie ma ciała. Uruchamia jednorazowy test sprzętu i konfiguracji systemu (trwa < 1 s; kilka ms bez ekranu, kilkadziesiąt ms z pomiarem PSRAM ekranu). Odpowiedź:

```json
{"overall": "pass", "duration_ms": 54,
 "results": [{"name": "psram", "status": "pass", "detail": "8192 KB, sterta 6336 KB, test 64 KB: 0 błędów"}]}
```

| Pole | Typ | Znaczenie |
|---|---|---|
| `overall` | string | najgorszy wynik ze wszystkich sprawdzeń: `"pass"`, `"warn"`, `"fail"` |
| `duration_ms` | uint | czas trwania autotestu [ms]; strona opisuje go jako „ułamek sekundy” |
| `results[]` | array | tablica wyników poszczególnych sprawdzeń |
| `results[].name` | string | nazwa sprawdzenia, np. `"psram"`, `"flash"`, `"partycje"`, `"rollback"`, `"nvs"`, `"ram"`, `"ch422g"`, `"gt911"`, `"i2c"`, `"lcd"`, `"lcd_psram"`, `"wifi"`, `"ethernet"`, `"czas"`. Per board (0.5.5, Z-750): the list follows the board features and network interfaces at build time, so every item maps to a feature the board has: `psram` only on a variant with PSRAM; `lcd`, `lcd_psram`, `ch422g`, `gt911` only with the display; `i2c` only with a board I2C bus; `wifi` only with the `wifi` feature and a Wi-Fi interface (Wi-Fi mode, network, RSSI; while the Ethernet uplink runs, net mode `eth` of 0.5.9, pass „nieużywane (łącze Ethernet)”); `ethernet` only with the `ethernet` feature and the interface of its driver (RMII, or a W5500 with `eth_spi`, 0.5.17) (detail: `<ip>, 100 Mb/s full` or `brak łącza` / `łącze bez adresu IP` / `łączenie` / `PHY nie odpowiada`, then `, zaniki łącza: <n>` and, when the PHY registers were read, `, PHY: <stan>`; `fail` when the PHY does not answer, `warn` without a link, without an address or after at least one link loss); flash compared with the built variant; `partycje` passes „bez OTA” on a variant without OTA. Items per board: Waveshare S3 LCD 4.3 – psram, flash, partycje, rollback, nvs, ram, ch422g, gt911, i2c, lcd, lcd_psram, wifi, czas; ESP32-S3 DevKit – psram, flash, partycje, rollback, nvs, ram, (i2c), wifi, czas; KC868-A8 – flash, partycje, nvs, ram, i2c, ethernet, czas |
| `results[].status` | string | wynik sprawdzenia: `"pass"` – w porządku, `"warn"` – ostrzeżenie, `"fail"` – błąd |
| `results[].detail` | string | opis wyniku po polsku, np. wartości zmierzone lub przyczyna błędu |

Odpowiedź POST: `{"ok":true,"changed":<bity>,"network_restart":bool}`. Nieznane pola są
ignorowane, więc kopię zapasową przywraca się, wysyłając jej treść na `POST /api/config`.

## Akcje modułu Grenton (`/api/clu/restart`, `/api/clu/forget`, `/api/clu/storage/release`)

Trasy `restart` i `forget` wymagają logowania, nie mają ciała i odpowiadają `200 {"ok": true}`, gdy zadanie
`clu` przyjęło żądanie; samą pracę wykonuje ono w najbliższym obiegu (wynik w dzienniku
i w `/api/status` → `clu`). `503 {"error": "emulacja CLU nie działa"}`, gdy zadanie nie
działa (integracja wyłączona albo start się nie udał).

- `POST /api/clu/restart` – wczytuje od nowa `om.lua` i `user.lua` z woluminu `a:`
  (jak po wysłaniu projektu z OM). Obiekty wracają do stanu początkowego, Storage zostaje.
- `POST /api/clu/forget` – openClu wraca do fazy fabrycznej, jakby nigdy nie był w projekcie:
  kasuje klucz projektu (RAM i NVS), pliki woluminów `a:` i `m:` (w tym dziennik CLU),
  `/user-storage.txt` i wartości Storage, adres nadany przez OM (`om_ip_*`) i wynik ostatniego
  `req_set_clu_ip`. Zostają ustawienia openClu (SN, Secret Key, sieć) i lista modułów
  `devices.json`. Skrypty wczytują się ponownie i nie znajdują plików (`lua.state` = `idle`).
  Gdy żądanie `forget` i `restart` przyjdą w jednym obiegu, wykonuje się tylko `forget`.
- `POST /api/clu/storage/release` (0.5.43, Z-874 A3-03) – only while `clu.storage_save_blocked` is true:
  body `{}` retries keeping the unreadable Storage file aside as `/user-storage.bad`; `{"overwrite": true}` does the
  same and, when that fails again, lets the next save replace the unreadable file (the dashboard button
  „Zwolnij zapis” sends this after a confirmation).  `200 {"ok": true}` when the grenton task took the request (the
  result shows in `clu.storage_save_blocked` and the log), `400 overwrite musi być true albo false`
  (`field: overwrite`), `409 zapis Storage nie jest zablokowany`, `503 emulacja CLU jest zajęta – spróbuj
  ponownie` (status lock busy), `503 emulacja CLU nie działa`.  Unlike the two routes above it has a JSON body.

Osobnej trasy `GET /api/clu` nie ma: ten sam stan jest w `/api/status` → `clu`
(strona czyta jedno zapytanie zamiast dwóch).

## Moduły TF-Bus (`/api/clu/devices`)

Moduły TF-Bus i czujniki 1-Wire (D-22). GET nie wymaga logowania. PUT wymienia całą listę.
Limit ciała PUT to 65536 B (0.2.26, was 8192 B). Since 0.2.26 (P-11) the list holds at most 48 TF-Bus modules and
160 1-Wire sensors like the CLU, counted apart: 400 „za dużo pozycji: najwyżej 48 modułów TF-Bus i 160 czujników
1-Wire” with `field` `modules` (49th module) or `sensors` (161st sensor).

```json
{"schema": 1, "rev": 4, "panel_sn": 100000002,
 "types": [{"name": "IO_MODULE_DIN_8", "ports": [{"id": "dout0", "kind": "out"}]}],
 "modules": [{"type": "IO_MODULE_DIN_8", "sn": 100000003, "name": "IO_MODULE_DIN_8",
              "ports": {"din0": "esp32/gpio6", "dout1": "esp32/backlight"},
              "names": {"din0": "x100000003_DIN_01", "dout1": "x100000003_DOUT_02"}}]}
```

`names` (tylko w GET) – nazwy portów z drzewa projektu w Object Managerze, wzięte z komentarzy
`-- NAME_IO <nazwa>=<symbol>` wczytanego `om.lua` (F-45). Port bez nazwy nie występuje; bez wczytanych
skryptów moduł nie ma `names`. PUT pomija to pole.
GET errors: 503 „lista modułów jeszcze niegotowa” (no list published yet, or the lock wait ran out), 500 „lista
modułów jest uszkodzona”.  Since 0.5.4 (Z-743) the reply is streamed: the stored list is read one module at a time
and the names one port at a time; when the list is replaced by a save while it is sent, the reply is cut (503
„lista modułów zmieniona w trakcie odczytu” when nothing was sent yet), and a port whose name lookup finds the lock
busy is left out of `names`.

Types (0.1.249): `IO_MODULE_DIN_8`, `SMART_PANEL_FM_4`, `ANALOG_DIN`, `DIGITAL_INPUT_MINI_FM`, `ONE_WIRE`.
Every type has `one_wire` (a 1-Wire sensor), `hub` (may carry 1-Wire sensors) and `sn_max` (2147483647,
4294967295 for `ONE_WIRE`). A numeric port has `value` (`voltage`, `analog_in`, `analog_out`,
`temperature`, `light`), `unit` (`V`, `°C`, `%`) and `min` / `max` (range of the CLU feature), e.g.
`{"id": "ain0", "kind": "value", "value": "analog_in", "unit": "V", "min": 0, "max": 10}`.
Since 0.1.250 `SMART_PANEL_FM_4` has the value ports `temp` (PANELSENSTEMP, 0–45 °C) and `light`
(PANELSENSLIGHT, 0–100 %), so an MQTT input channel can feed them.
Since 0.10.4 `SMART_PANEL_FM_4` identifies itself to the CLU (config.txt, CONFIG.JSON, DIAGNOSTIC_PACK) with
hwVer 1, fwVer 7.0.3, fwApiVer 7 and diagnostic voltage 0.0 V (P-3).
A `ONE_WIRE` module has `"hub": <SN of a DIGITAL_INPUT_MINI_FM or ANALOG_DIN of the list>`, at most 20
sensors per hub; other modules have no `hub`. Errors 400 (`field` = `modules[i].hub`): „czujnik 1-Wire:
wybierz moduł, do którego jest podłączony”, „czujnik 1-Wire: moduł nadrzędny musi być na liście
(DIGITAL_INPUT_MINI_FM albo ANALOG_DIN)”, „czujnik 1-Wire: najwyżej 20 czujników na jednym module”,
„moduł nadrzędny podaje się tylko dla czujnika 1-Wire”. `schema` stays 1: a file without `hub` loads
as before.
Since 0.2.30 `types` lists only the module types the board offers (every type on the Waveshare board;
`SMART_PANEL_FM_4` only on a board with the SmartPanel feature). A PUT with a type the board does not offer gets
400 `ModuleTypeNotOnBoard` „Typ modułu {typ} jest niedostępny na tej płytce” (`{typ}` = the type name, `field` =
`modules[i]`, that module); a `devices.json` with such a module is refused at start like any invalid file (since
0.10.4 an empty list on a board without a fixed module set, P-8; before: one default `IO_MODULE_DIN_8`); since 0.3.43 the refusal is shown on the dashboard (`clu.devices_file_rejected`,
`devices_file_reason`).
Since 0.2.49 the list follows the board limits (`board.limits`; the CLU's 48 TF-Bus modules, 160 sensors, 20 per hub
on the S3 boards). More TF-Bus modules than the board limit (but at most 48) gives 400 `TooManyModules` „Limit tej
płytki: {n} moduły TF-Bus” (`field` = `modules[i]`, the first extra TF-Bus module); the sensor messages name the
board numbers („za dużo pozycji: najwyżej {n} modułów TF-Bus i {m} czujników 1-Wire”, „czujnik 1-Wire: najwyżej {k}
czujników na jednym module”). `GET /api/plugins/onewire/sensors` `limits` gives the board numbers.

`kind` to `in`, `out`, `value` albo `value_out` (analog output). `ports` przypisuje portowi podpięcie (`target`, najwyżej 33 znaki):
`<wtyczka>/<kanał>` (np. `esp32/gpio6`, docs/clu-plugins.md 4.4; since 0.2.55 also `modbus/<id>`, a Modbus channel,
docs/clu-plugins.md 16). Port bez podpięcia nie występuje
w `ports`. Podpięcie do kanału, którego nie ma, który jest wyłączony albo ma niezgodny rodzaj, nie
jest błędem zapisu – pokazuje je `GET /api/plugins/state` (`binding_issues`). Numer seryjny modułu
jest z zakresu 1…2147483647 (czujnik 1-Wire 1…4294967295), unikalny i różny od `panel_sn`. Po zapisie Object Manager widzi zmianę
po „Odśwież moduły”. Zakładka strony to „Moduły”.

`rev` rośnie przy każdym zapisie. PUT z polem `rev` innym niż bieżące dostaje
`409 Lista modułów zmieniła się – odśwież` (`field` = `rev`); PUT bez `rev` nie jest sprawdzany.
Since 0.5.11 (Z-772) the PUT body streams into the parser through a 256 B buffer (`cfg::kHttpStreamChunkBytes`):
the whole body is never held, and only the members the list needs are kept (`schema`, `rev`, `modules` and of
each module `type`, `sn`, `hub`, `name`, `ports`; `types`, `names` and every other member of a GET reply sent back
are dropped while parsing).  Once `schema` 1 and a stale `rev` (plain digits) are read, the request is answered
with the 409 at once and the rest of the body is not read (a broken rest of that body is then not reported).  The
body limit is the board's `devices_json_bytes` (6 144 B on the KC868-A8, 65 536 B on the S3 boards); a body at or
above it gets 413.  Internal RAM of a save on the KC868-A8 (11 modules, body 5 098 B): route peak 2.9–4.3 KB (0.5.10: 14 276 B), a
stale-rev refusal 0.8 KB (0.5.10: 13 148 B).

Fixed module set (0.3.35, board spec `module_set`, operator 2026-10-16; no board of 0.3.37 has one). GET has
`fixed` (true: the
board always has exactly the modules of its spec, in that order, with the serial numbers openClu gives them;
no add or remove) and `locked` (true: their names and port bindings are those of the board table too); both are
`false` on a board whose list is configured on the page (Waveshare, DevKitC). A PUT that adds, removes or changes
such a module (type, SN; with `locked` also the name) gets 400 `FixedModules` „zestaw modułów tej płytki jest stały
– nie można dodać, usunąć ani zmienić modułu” (`field` = `modules[i]`, `modules[i].name` or `modules` for a missing
one); with `locked` a changed binding gets 400 `FixedBinding` „podpięcia portów tej płytki są stałe – nie można ich
zmienić” (`field` = `modules[i].ports.<id>`), and a removed 1-Wire sensor or one with another hub or source gets 400
`FixedSensor` „czujnik 1-Wire tej płytki nie może zostać odpięty ani przeniesiony” (`field` = `modules[i]`, its
index in the stored list). New sensors may be bound (the hub is the board's `DIGITAL_INPUT_MINI_FM`). At start a
`devices.json` is brought to the set (other modules dropped, their sensors moved to the hub); a missing file gives the
set with its table bindings.

Open set and locked bindings (0.5.17, KC868-A2v3, operator 2026-10-23, Z-794). GET also has `open` (true: further
modules may follow the fixed ones; the fixed ones keep their position, type and SN), `fixed_count` (the first
`fixed_count` TF-Bus modules of the list are the fixed ones; 0 without a set) and `locked_bindings` – the ports wired
on the board, `[{"module": n, "port": "dout0", "target": "esp32/gpio40"}, …]` (`module` = position of the fixed
module among the TF-Bus modules), `[]` on a board without them; every key on every board. A PUT that changes or
removes a locked binding gets 400 `FixedBinding` „podpięcia portów tej płytki są stałe – nie można ich zmienić”
(`field` `modules[i].ports.<id>`) also on a set that is not locked; at start a `devices.json` that differs is brought
back to the board targets. KC868-A2v3: `open` true, `locked` false, `fixed_count` 1, four locked bindings (`dout0`
→ `esp32/gpio40`, `dout1` → `esp32/gpio39`, `din0` → `esp32/gpio16`, `din1` → `esp32/gpio17`); the page shows them
read-only („stałe podpięcie płytki”) and offers „Dodaj moduł” after the fixed module.

Built-in modules (0.14.0, op. 2026-11-09, Z-936). `locked` now means: the fixed modules of the set are locked (name
and every port, an unlisted port empty) and, with `open`, the modules after them stay fully configurable. Every
binding of a locked set is locked, so `locked_bindings` lists all of them (KC868-A8: 18 entries, also the mini inputs
`esp32/gpio13` and `esp32/gpio32`, whose ESP32 channels keep the din mode). The names come from the board table:
`INTERNAL_IO_MODULE_DIN_8`, `INTERNAL_DIGITAL_INPUT_MINI_FM`; another name gets 400 `FixedModules` (`field`
`modules[i].name`). A source on any port of a built-in module that differs from the table, also on a port the table
does not list, gets 400 `FixedBinding` „moduł wbudowany ma stałe podłączenia do wejść i wyjść płytki – nie można ich
zmienić” (`field` `modules[i].ports.<id>`; the same text replaces the old one above). `FixedSensor` applies only to
1-Wire sensors whose hub is a built-in module. KC868-A2v3 now: `locked` true, `open` true, `fixed_count` 1. At the
first start after an update a stored file is brought to the table; each removed source and each rename is logged
(`devices.json: fixed module <name> port <id>: binding <target> removed (Z-936)`) and counted in `/api/status`
`clu.bindings_dropped`.

## Stan portów modułów (`GET /api/clu/ports`, 0.5.13)

The current value of every port of every TF-Bus module and 1-Wire sensor of the list, as the emulated modules hold it
(the port snapshot the plugins and the MQTT mirror read). Read only: nothing is sent on TF-Bus and nothing changes in
Lua. GET needs no login. Identical JSON on every board.

```json
{"schema": 1,
 "modules": [{"sn": 1215045469, "v": [0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 24]},
             {"sn": 1215045470, "v": [0, 1, 24]},
             {"sn": 2990262196, "v": [21.563]},
             {"sn": 100000005, "v": [null, 3.52, null, null, null, null, 24, 2.5, 0, 0, 0]}]}
```

- `modules[]` in the order of the module list (`GET /api/clu/devices` `modules`); match by `sn`.
- `v[i]` is the port at position `i` of the module type's port list (`types[].ports` of `GET /api/clu/devices`):
  - DOUT and DIN: `0` / `1` (the output value Lua set, the last state given to the DIN object);
  - AnalogOUT: the value Lua set in volts (`0` is the CLU start value);
  - supply voltage (`voltage` of IO_MODULE_DIN_8 and DIGITAL_INPUT_MINI_FM, and `ain6` of an ANALOG_DIN without a
    binding): the fixed module reading 24.0 V (A-4);
  - every other numeric input (AnalogIN, 1-Wire `temp` in °C, SmartPanel `temp` / `light`): the last value a data
    source gave, or `null` while no source reported one (also after the source timed out);
  - numbers are rounded to 0.001; a value that is not a finite number is `null`.
- Cost: one module at a time is copied under the module's lock (microseconds each) and written into the streamed
  reply; about 390 B for the KC868-A8 set of 11 modules (IO_MODULE_DIN_8, DIGITAL_INPUT_MINI_FM, 9 sensors; 386 B in the
  `kc868-n4` web fixture), one plain reply under the 1 024 B chunk.
- Errors: 503 „stan portów chwilowo niedostępny” (no port snapshot yet, or the lock wait ran out before the first
  module; a later one cuts the reply).

## Płytka (`/api/board/*`)

### `GET /api/board/pins`

```json
{"board": "waveshare-s3-lcd43", "config": "ok",
 "pins": [{"gpio": 11, "role": "sd_spi", "caps": 3, "strapping": false, "available": true,
           "connector": "microSD (gniazdo)", "reason": "microSD MOSI; podciąganie 10 kΩ na płytce"}],
 "functions": [{"id": "sd", "title": "microSD", "modes": ["gpio", "sd"], "mode": "gpio",
                "active_mode": "gpio", "note": "…"}]}
```

- `pins` – tabela z pliku płytki (`HARDWARE.md` rozdz. 3). `role` to `none`, `lcd_data`, `lcd_hsync`,
  `lcd_vsync`, `lcd_pclk`, `lcd_de`, `touch_int`, `i2c_sda`, `i2c_scl`, `uart0_tx`, `uart0_rx`, `sd_spi`,
  `rs485_tx`, `rs485_rx`, `usb_can`, `button`, `strap`, `usb_jtag`, `psram`, `eth` (0.3.37: one role
  for every line of the Ethernet chip; `eth_rmii`, `eth_mdc`, `eth_mdio`, `eth_clk` before), `expander_int`, `rf433`,
  `rs485_de`, `rtc_int` (0.5.14; DE/RE of the board RS485 transceiver, interrupt of the board RTC chip)
  (not every role exists on every board). `caps` – maska: 1 DIN, 2 DOUT, 4 AIN, 8 1-Wire, 16 UART TX, 32 UART RX, 64 I2C, 128 no pull-up (flag; bits 16–128 only on other boards), 256 active low (flag, 0.5.17: the input reads low when active – the optocoupler inputs DI1/DI2 of the KC868-A2v3; the page shows „aktywne niskim”, the factory ESP32 configuration starts such a fixed input inverted); a board
  function pin reports the function's capabilities while the function runs in mode `gpio` (Waveshare GPIO11–13: 3),
  its table value otherwise. `available` –
  pin może być wejściem cyfrowym wtyczki przy trybach, które działają od startu (piny funkcji
  płytki tylko w trybie `gpio`).
- `functions[].mode` – tryb zapisany w `/plugins/board.json`; `active_mode` – tryb, z którym
  openClu wystartował. Różnią się tylko między zapisem a restartem.
- Resources (0.2.39, docs/clu-plugins.md 4.3). Top level: `rev` – revision of the board configuration (RAM only,
  starts at 1, changes with every save of the board, 1-Wire or bus files); `busy: true` when a saved configuration
  could not be read (owners and lists then show the board defaults). Per pin: `no_pull` (caps bit 128),
  `ain_full_scale_mv` (input voltage at full ADC scale, 0 = none), `owner` – `{"plugin","use","label"}` of the first
  active claim (`plugin` e.g. `esp32`, `onewire`, `rs485-1`; `use` `din`, `dout`, `ain`, `onewire`, `tx`, `rx`, `de`,
  `sda`, `scl`, `int`; `label` the channel or bus id or `null`) or `null`; `conflict` – owner texts
  (`"esp32:gpio6"`, `"onewire:ow1"`) of every claimant when two plugins claim the pin (empty otherwise); `warning`
  – `null`, `strapping_input` or `no_pull`.
- `buses` – `{"onewire":[{"id","enabled","gpio"}], "rs485":[{"id","name","enabled","uart","tx","rx","de","baud",
  "parity","stop"}], "i2c":[{"id","enabled","sda","scl","hz"}], "expanders":[{"id","name","chip","bus","addr",
  "int"}], "board_bus":{"sda","scl","hz","reserved":[{"first","last","owner"}]} | null, "uart_units":[free units],
  "max":{"uart","onewire","i2c"}}`. `max` is the most buses of each kind this build accepts: `onewire` =
  `bus_max.onewire` of the board since 0.2.41 (Waveshare 1, DevKitC 4; 1 before), `uart` =
  `bus_max.uart` of the board since 0.2.53 (Waveshare 2, DevKitC 2; boards with the `rs485` and `modbus`
  features; 0 before),
  `i2c` = `bus_max.i2c_own` since 0.2.43 (0 before); the page offers nothing beyond it. A list without a file shows the
  default buses of the board (Waveshare: `ow1` on GPIO6, off).

### `PUT /api/board/buses` 🔒 (0.2.39)

Body: the `buses` lists without `board_bus`, `uart_units` and `max`, optionally `rev`:
`{"rev": 7, "onewire": [{"id": "ow1", "enabled": true, "gpio": 6}]}`. Every list present replaces the saved one;
a list left out stays. RS485 entries take their id from the position (`rs485-1`), expanders too (`pcf1`).

- `rev` different from the current one: `409 Konfiguracja płytki zmieniła się – odśwież` (`field` `rev`).
- A malformed list: `400` with `field` (`rs485[0].baud`) and the text: „prędkość: 1200–115200 b/s”, „nieznana
  parzystość”, „nieznana liczba bitów stopu”, „lista musi być tablicą”, „wpis musi być obiektem JSON”, „za dużo
  wpisów”, „brak albo powtórzony identyfikator”, „pole „enabled” musi być true albo false”, „błędny numer GPIO”,
  „UART: numer albo „board””, „nazwa: 1–32 znaki”, „częstotliwość I2C: 1000–1000000 Hz”, „nieznany układ
  ekspandera”, „nieznana magistrala I2C”, „adres I2C: 0x08–0x77”.
- GATE identity (`clu.identity` `gate-modbus`, since 0.3.18, Z-551): a body that leaves `rs485-1` missing or
  disabled: `400 W trybie bramki Modbus magistrala RS485 musi być włączona` (`field` `rs485[0].enabled`); a settings
  restore refuses it with the same text (`field` `plugins.buses.rs485[0].enabled`). At start a stored `rs485-1.json`
  with `"enabled": false` is enabled in memory with the board default pins and settings (logged; the file changes
  with the next save); `GET` shows the enabled bus.
- Then one resource check over the ESP32 channels (existing owners) and all buses (rules of docs/clu-plugins.md
  4.3): `400` with `field` (`onewire[0].gpio`, `rs485[0].tx`, `expanders[0].addr`) and the rule text, e.g. „GPIO6
  nie może być linią TX”, „GPIO8 jest zajęty przez płytkę: magistrala I2C – SDA”, „najwyżej 0 magistral RS485 na
  tej płytce”; `409` „GPIO6 jest kanałem wtyczki ESP32 – najpierw ustaw ten kanał na „wyłączony”” when an ESP32
  channel owns the pin.
- Unchanged: `200 {"ok": true, "changed": false}` without a write.
- Changed: the cluplug task writes the changed files (1-Wire file first, then `rs485-<n>.json`, `i2c.json`,
  `pcf<n>.json`; a file past the new list is removed) and the 1-Wire bus restarts at once (an RS485 bus whose
  switch, UART, pins or DE changed too, since 0.2.53):
  `200 {"ok": true, "changed": true, "rev": 8}`. Write errors as `PUT /api/board/pins` (503/500).

### Bus files (0.2.39)

- `/plugins/onewire.json` schema 2: `{"type":"onewire","name":"1-Wire","schema":2,"board":"…","buses":[{"id":"ow1",
  "enabled":true,"gpio":6}]}`; since 0.2.41 the plugin runs every bus of the list, at most `bus_max.onewire`
  (more, a missing/long/repeated id or two buses on one pin → invalid; 0.2.39–0.2.40 ran one bus). Schema 1 (`enabled`/`gpio` at the top
  level) is still read as bus `ow1`; the file becomes schema 2 on its next save.
- `/plugins/rs485-<n>.json`: `{"type":"rs485","schema":1,"board":"…","name":"RS485","enabled":false,"uart":1,
  "tx":17,"rx":18,"de":16,"baud":9600,"parity":"none","stop":1}`; `uart` is a number or `"board"` (the board's own
  transceiver: `tx`, `rx`, `de` `null`); `de` `null` = none; `parity` `none`/`odd`/`even`, `stop` 1/1.5/2.
- `/plugins/i2c.json`: `{"type":"i2c","schema":1,"board":"…","buses":[{"id":"i2c1","enabled":false,"sda":8,
  "scl":9,"hz":100000}]}`.
- `/plugins/pcf<n>.json`: `{"type":"pcf","schema":1,"board":"…","name":"…","chip":"pcf8574","bus":"board",
  "addr":32,"int":null}`; `chip` `pcf8574`/`pcf8574a`/`pcf8575`, `bus` `"board"` or an own bus id (channels come
  with the expander plugin).
- A missing file gives the default buses of the board spec. The settings backup has the lists under
  `plugins.buses` (`rs485`, `i2c`, `expanders`, body format); a restore checks them like the PUT.
- `config` (to samo pole jest w `/api/status` → `plugins.board_config`, pulpit pokazuje ostrzeżenie)
  – jak przy starcie odczytano `/plugins/board.json`: `missing` (brak pliku, tryby domyślne –
  to nie błąd), `ok`, `invalid` (zły JSON, nieznana funkcja albo tryb), `other_board` (plik z innej
  płytki albo bez `board`), `read_error`, `no_files` (LittleFS niedostępny). Przy każdym stanie
  innym niż `ok` i `missing` działają tryby domyślne, a zakładka Wtyczki pokazuje ostrzeżenie.

### `PUT /api/board/pins` 🔒

Ciało: `{"functions": {"sd": "sd"}}`. Funkcje pominięte zachowują zapisany tryb.

- Błędy 400: `brak obiektu functions` (`field` = `functions`), `nieznana funkcja płytki`
  (`functions`), `tryb musi być tekstem` / `nieznany tryb funkcji płytki` (`functions.<id>`).
  Odrzucone ciało niczego nie zmienia.
- Tryby bez zmian: `200 {"ok": true, "restart_required": false}`, bez zapisu i restartu.
- 0.5.43 (Z-874 A4-03): a mode that puts a pin claimed by an enabled plugin (own I2C bus, 1-Wire, RS485, expander
  INT pin) on a board function outside mode "gpio" is refused: `409 {"error": "GPIO<n> używa „<group>” – wyłącz albo
  przenieś tę magistralę, zanim zmienisz funkcję płytki", "field": "<claim field, e.g. i2c[0].sda>"}`, nothing saved;
  `503 konfiguracja wtyczek jest zajęta – spróbuj ponownie` while the plugin configuration is busy, `500 brak
  pamięci`.
- Zmiana: zadanie `cluplug` zapisuje `/plugins/board.json` (`{"board": "...", "functions": {...}}`,
  zapis przez plik `.tmp`). Po udanym zapisie `200 {"ok": true, "restart_required": true}`
  i restart po wysłaniu odpowiedzi (przyczyna `board_function`). Nowy tryb działa od restartu.
- Błąd zapisu: `503 poprzedni zapis pliku jeszcze trwa` albo `503 zapis pliku nie zdążył` (limit 3 s;
  zapis może jeszcze się wykonać), `500 pamięć plików niedostępna`, `500 zadanie wtyczek nie działa`,
  `500 brak pamięci na zapis pliku` (0.3.33: the copy of the file is taken only for the write, Z-515),
  `500 zapis pliku nieudany`. Bez restartu.

### `GET /api/board/i2c`

```json
{"bus": "board", "seq": 3, "started_ms": 125034, "now_ms": 131500, "duration_ms": 41, "complete": true,
 "addresses": [{"addr": 32, "owner": "CH422G (ekspander płytki)", "owner_type": "board"}]}
```

`seq` rośnie z każdym skanem (`0` – skanu jeszcze nie było); `started_ms` to `millis()` przy starcie
skanu, `now_ms` – `millis()` w chwili odpowiedzi (wiek skanu = `now_ms − started_ms`, strona pokazuje
„N s temu”). `complete: false` –
skan przerwany błędem magistrali innym niż brak odpowiedzi. `owner_type`: `board` (układ
płytki), `plugin`, `unknown` (`owner` = `null`, kandydat do podpięcia).

Since 0.2.43: `?bus=<id>` names an own I2C bus of `/plugins/i2c.json` (no `bus` or `bus=board` = the board bus;
an unknown id answers `404` „nie ma takiej magistrali I2C”, field `bus`). The answer of an own bus has the same fields
plus `running`; `owner` is the saved expander at the address (`owner_type` `plugin`) or `null` (`unknown`).

### `POST /api/board/i2c/scan` 🔒

Since 0.2.43 with `?bus=<id>` like `GET`: the cluplug task scans the own bus (same `queued` / `seq` answer).


Ustawia żądanie skanu i od razu odpowiada `{"queued": true, "seq": 3}`: `seq` to numer ostatniego
zakończonego skanu sprzed żądania. Skan wykonuje pętla aplikacji, nigdy obsługa HTTP; nowy wynik ma
większe `seq`, więc strona czeka na `seq` większe od tego z odpowiedzi. Żądanie w trakcie skanu nie uruchamia drugiego.

## Wtyczki (`/api/plugins*`)

Wtyczka `esp32` jest wbudowana (docs/clu-plugins.md 4.2). Jej kanały to wolne piny płytki
(`gpio6`, a przy funkcji microSD w trybie `gpio` także `gpio11`–`gpio13`) i kanał `backlight`.
Konfiguracja jest w `/plugins/esp32.json`; bez pliku wszystkie kanały pinów są wyłączone.

### Plik `/plugins/esp32.json`

```json
{"type": "esp32", "name": "ESP32", "schema": 1, "board": "waveshare-s3-lcd43", "debounce_default_ms": 0,
 "channels": {"gpio6": {"mode": "din", "invert": false, "pullup": true, "debounce_ms": 0},
              "gpio11": {"mode": "dout"},
              "gpio12": {"mode": "ain", "low": 1000, "high": 3000},
              "gpio13": {"mode": "off"}}}
```

Opcje kanału (opis pól w `GET /api/plugins/config` → `fields`; plik zawiera tylko pola widoczne
w danym trybie):

| Pole | Typ | Zakres / wartości | Domyślnie | Widoczne przy |
|---|---|---|---|---|
| `mode` | tekst | `off`, `din`, `dout`, `ain` (tylko tryby, na które pozwala pin) | `off` | zawsze |
| `invert` | bool | – | `false` | `din` |
| `pullup` | bool | podciąganie do 3,3 V | `true` | `din` |
| `debounce_ms` | liczba | 0–1000 | 0 (0.2.22; before 20) | `din` |
| `low`, `high` | liczba | 0–4095 (surowy ADC), `low` < `high` | 1000, 3000 | `ain` |

The option `safe` (output value before Lua) was removed in 0.2.37: a file that still has it is read without error
and the key is dropped on the next save (`docs/clu-plugins.md` 4.6).

`ain` podpięty pod wejście modułu daje 1 od `high` w górę i 0 poniżej `low` (histereza).

Since 0.2.22 `debounce_ms` 0 is a pass-through (every sample counts; the module filter of the DIN stands in for the
module, 42.1 of `docs/testy.md`). `debounce_default_ms` (always 0, written by the firmware) marks a file written
with this default; a file without it was written when the default was 20 ms: at start every channel with exactly
20 gets 0, the file is saved once with the marker and the log says so (one-time migration, operator 2026-10-14).
A channel bound to a DIN of `IO_MODULE_DIN_8` or `DIGITAL_INPUT_MINI_FM` is sampled every 5 / 2 ms and filtered
with the `Inertion` the CLU sent to that DIN.
Pin zajęty przez funkcję płytki (np. `gpio11` przy microSD w trybie `sd`) zostaje w pliku, ale
kanał jest niedostępny (`available: false`) i pulpit pokazuje ostrzeżenie.

### `GET /api/plugins`

```json
{"plugins": [{"id": "esp32", "type": "esp32", "name": "ESP32", "title": "ESP32 – piny sterownika",
              "builtin": true, "enabled": true, "config": "ok", "channels": 5, "channels_enabled": 2,
              "channels_unavailable": 0, "binding_issues": 1}],
 "files": [{"id": "pcf1", "issue": "unknown_type"}],
 "types": [{"type": "esp32", "title": "ESP32 – piny sterownika", "builtin": true, "max_instances": 1,
            "instances": 1, "can_add": false, "reason": "wtyczka wbudowana"}]}
```

- `config` – jak przy starcie odczytano `/plugins/esp32.json` (wartości jak w `GET /api/board/pins`).
  Przy `invalid`, `other_board`, `read_error` kanały są wyłączone.
- `files` – pliki `/plugins/<id>.json` (poza `board.json` i `esp32.json`), które nie są działającą
  wtyczką: `unknown_type` (typ, którego ten firmware nie ma), `invalid`, `not_json`, `other_board`,
  `bad_schema`. Plik zostaje na dysku (najwyżej 4 pozycje; reszta tylko w dzienniku).

### `GET /api/plugins/config?id=esp32`

```json
{"id": "esp32", "type": "esp32", "name": "ESP32", "board": "waveshare-s3-lcd43", "config": "ok",
 "fields": [{"id": "mode", "label": "Tryb", "type": "enum", "default": "off",
             "values": ["off", "din", "dout", "ain"],
             "labels": ["wyłączony", "wejście cyfrowe", "wyjście cyfrowe", "wejście analogowe"]},
            {"id": "debounce_ms", "label": "Czas odbić styku [ms]", "type": "int", "min": 0, "max": 1000,
             "default": 0, "visible_when": {"field": "mode", "value": "din"}}],
 "channels": [{"id": "gpio6", "gpio": 6, "connector": "Sensor (HY2.0 3P)", "strapping": false,
               "modes": ["off", "din", "dout", "ain"], "options": {"mode": "din", "invert": false,
               "pullup": true, "debounce_ms": 0}}]}
```

Since 0.2.42: mode `ain` has the option `value` (bool): `false` = threshold (`low`, `high`, as before), `true` =
voltage channel for an ANALOG_DIN AnalogIN with `scale_mv` (0–30000, terminal mV at 3300 mV on the pin, 0 = the pin
itself), e.g. `{"mode":"ain","value":true,"scale_mv":5000}`; the options of the other variant are hidden (a field's
`visible_when` holds only while the field it names is visible; a bool condition is a JSON boolean). A channel on an
ADC pin has `scale_mv_default` (the pin's `ain_full_scale_mv`). Mode label `ain`: „wejście analogowe – próg”.

Since 0.2.57: every channel has `no_pull` (bool, the pin has no internal pull resistors, e.g. an input-only GPIO); the
page then shows `pullup` off and locked, and the firmware leaves such an input floating whatever `pullup` says.

`modes` – tryby, na które pozwala pin przy zapisanych trybach funkcji płytki. Accepted `id`: `esp32`, `mqtt`,
`onewire`, `modbus` (board with RS485 and Modbus) and the expander ids (board with the `i2c_expander` feature); any
other `id`: `404 nie ma takiej wtyczki`; brak `id`: `400 brak identyfikatora wtyczki`.

### `PUT /api/plugins/config?id=esp32` 🔒

Ciało: `{"name": "ESP32", "channels": {"gpio6": {"mode": "dout"}}}`. `name` opcjonalne
(1–32 znaki). Kanały zastępują konfigurację: kanał pominięty jest wyłączony. Walidacja tą samą
logiką co odczyt pliku, z zapisanymi trybami funkcji płytki.

- Błędy 400 (`field` wskazuje miejsce, np. `channels.gpio6.debounce_ms`): `wartość poza zakresem`,
  `zły typ wartości`, `nieznana wartość`, `nieznane pole`, `nieznany kanał`, `kanał musi być
  obiektem`, `pin nie obsługuje tego trybu`, `pin rozruchowy nie może być wyjściem`, `pin zajęty
  przez funkcję płytki` (`channels.<id>.mode`), `próg dolny musi być mniejszy od górnego`
  (`channels.<id>.low`), `nazwa wtyczki: od 1 do 32 znaków` (`name`), `kanał jest na stałe podpięty do modułu płytki
  – nie można zmienić jego ustawień` (0.5.17, text since 0.14.5; `channels.<id>.mode`, `.invert`, `.pullup` or
  `.debounce_ms`: a channel of a locked board binding, `GET /api/clu/devices` `locked_bindings`, with another mode or
  invert than the board wiring, or since 0.14.5 another pull-up or debounce than the factory values (`pullup` true,
  `debounce_ms` 0); KC868-A2v3: `gpio40`/`gpio39` `dout` not inverted, `gpio16`/`gpio17` `din` inverted; the same refusal in a
  settings backup restore, `field` `plugins.esp32.channels.<id>.<option>`). Odrzucone ciało niczego
  nie zmienia.
- Bez zmian: `200 {"ok": true, "changed": false}`, bez zapisu.
- Zmiana: zadanie `cluplug` zapisuje plik (jak przy `PUT /api/board/pins`), potem
  `200 {"ok": true, "changed": true}`. Nowa konfiguracja działa bez restartu: a changed output channel starts off,
  an unchanged one keeps its level (0.2.37, like IO_MODULE_DIN_8), piny zmienionych kanałów są ustawiane od nowa,
  potem wyjścia znowu idą za Lua. Błędy zapisu jak przy `PUT /api/board/pins` (503/500); `500 konfiguracja zapisana,
  zadziała po ponownym uruchomieniu`, gdy plik zapisano, ale zadanie wtyczek nie przejęło zmiany.

### `GET /api/plugins/config?id=<expander>` / `PUT` 🔒 (0.2.43)

`id` = a board device id (built-in, e.g. `din`) or a saved `pcf<n>`. `GET`:
`{"id":"pcf1","type":"pcf857x","builtin":false,"name":"Wejścia","chip":"pcf8574","bus":"i2c1","addr":32,"int":null,
"config":"ok","rev":7,"channels":{"p0":{"mode":"din","invert":false},…}}` (a board device has `active_low` and its
fixed channels, no `config`/`rev`). `PUT` body `{"rev"?: 7, "channels": {"p0": {"mode": "din"|"dout"|"off",
"invert"?: bool}}}` – only the channels change (a channel left out is `off`; the bus fields belong to
`PUT /api/board/buses`); the cluplug task writes `/plugins/pcf<n>.json` with the saved bus fields and the plugin
applies it live (changed expander: outputs off, then restarted). Answers: `{"ok":true,"changed":bool,"rev"}`, `400`
with `field` `channels.<id>[.mode|.invert]` („ekspander nie ma takiego kanału”, „tryb musi być off, din albo dout”,
„invert musi być true albo false”), `400` „brak obiektu kanałów”, `409` `rev`, `409` „wbudowany ekspander płytki –
kanały ustala płytka” for a board device, `503`/`500` as the bus PUT. The expander file now carries
`"channels"` next to the bus fields (missing = every channel off). `GET /api/plugins` lists every instance
(`type` `pcf857x`, `builtin`, `state`, `channels`) and the type entry `pcf857x` (`can_add` false: expanders are added
in the bus lists).

### `GET /api/plugins/state`

```json
{"now_ms": 523400, "lua_ready": true,
 "channels": [{"id": "gpio6", "label": "GPIO6", "kind": "dout", "mode": "dout", "enabled": true,
               "available": true, "value": 1, "gpio": 6, "lua_value": 1, "connector": "Sensor (HY2.0 3P)"},
              {"id": "backlight", "label": "Podświetlenie", "kind": "dout", "mode": "dout", "enabled": true,
               "available": true, "value": 0}],
 "binding_issue_count": 1,
 "binding_issues": [{"sn": 100000003, "port": "din1", "target": "esp32/gpio99", "issue": "unknown_channel"}]}
```

- `kind`: `din`, `dout`, `ain`, `aout`; `mode`: tryb z konfiguracji (`off` = kanał wyłączony).
  `value`: wejście 0/1 albo surowy ADC (0–4095), wyjście – poziom na pinie. `lua_value` (tylko gdy
  port DOUT wskazuje kanał i Lua jest wczytana) – wartość zadana przez Lua; różni się od `value`
  tylko chwilowo.
- `binding_issues` – podpięcia portów (`target` w liście modułów) z nieprawidłowością:
  `unknown_channel`, `channel_disabled` (kanał wyłączony albo niedostępny), `kind_mismatch`
  (np. kanał wejściowy pod portem wyjścia), `unknown_plugin`, `bad_target`. Najwyżej 8 pozycji,
  `binding_issue_count` liczy wszystkie. Takie podpięcie nie jest błędem zapisu listy modułów.
- Since 0.2.42: `kind` `value` = voltage channel (mode `ain` with `value`); `value` is the raw ADC, `volts` the
  voltage with two decimals (the value of the bound AnalogIN on the module grid, the terminal voltage while unbound;
  absent when the ADC calibration failed; then `"adc_error": true` and nothing goes to the AnalogIN). `/api/status`
  `plugins` has `adc_errors` (voltage channels with `adc_error`, each one irregularity in `issue_count`; dashboard
  „Kalibracja ADC nie powiodła się”) and `level` (`err` a plugin did not start, `warn` any other irregularity,
  `ok`); the esp32 entry of `GET /api/plugins` has the same `adc_errors` and `level`. Every channel on an ADC pin has `range_mv` (terminal full scale of the
  saved `scale_mv`, 3300 for 0) and `ports`: `[{"id":"ain0".."ain5","range_v":10|5,"fit":bool}]` – the ANALOG_DIN
  inputs a voltage channel may feed and whether its range fits. Issue `range_mismatch` (also in `/api/status`
  `plugins.binding_issues`): a voltage channel whose range R does not fit the AnalogIN full scale F (R > F or
  2·R < F; F = 10.05 V for AIN1–4, 5.05 V for AIN5–6), with `port_range` (V, 10 or 5), `channel_range` (V) and
  `fit` (port ids the channel fits). A voltage channel on any other port is `kind_mismatch`.
- Since 0.2.43: `expanders` – every PCF857x instance `{"id","name","builtin","state","bus","addr","channels":[{"id",
  "kind":"din"|"dout"|"off","invert","value":0|1,"bound","sn"?,"port"?}]}`; `name` of a built-in device = its full board spec title (`board.devices[].title`, up to
  48 B UTF-8, never cut; 0.5.44, Z-761), of an operator expander its name (≤ 32 B); `state` `ok`, `no_ack` (the chip does not
  answer, retried once per second, inputs keep their last value), `pin_conflict` (its INT pin is taken), `addr_conflict`
  (its address is taken on its bus), `off` (its own bus is off or did not start). `/api/status` `plugins` has
  `expanders` (`{"id","name","builtin","state"}` of every instance), `expanders_no_memory` (since 0.2.57: true while
  the plugin state, an instance or the published view could not be allocated – such an expander is missing from
  `expanders`; dashboard „Ekspandery bez pamięci”) and `i2c_buses` (`{"id","enabled","running",
  "failed"}`); every expander in `no_ack` / `pin_conflict` / `addr_conflict` and every bus with `failed` is one
  irregularity in `issue_count` (dashboard „Ekspander … nie działa”, „Magistrala I2C … nie wystartowała”; an
  expander in `off` is shown there too, not counted); the binding issues of expander channels are appended
  to `plugins.binding_issues` (`binding_issue_count` counts them).
  `board.devices[].state` and `hw.devices[].ok` come from the plugin (`no_driver` only on a board without the
  `i2c_expander` feature); `GET /api/board/pins` `buses.max.i2c` = `bus_max.i2c_own` (Waveshare 1, DevKitC 2) and
  `PUT /api/board/buses` accepts up to 8 expanders.
- Since 0.1.251: a channel whose pin is the 1-Wire bus has `"taken_by": "onewire"` (and `available`
  false); the answer has `onewire` (see the 1-Wire plugin below). `PUT /api/plugins/config?id=esp32`
  with a channel on the bus pin in a mode other than `off` answers `409` „ten pin jest magistralą 1-Wire –
  wybierz inny pin 1-Wire albo wyłącz wtyczkę 1-Wire” (`field` `channels.<id>`).

### Kanał `backlight`

Port DOUT z `target` = `esp32/backlight` przejmuje podświetlenie (decyzja 2026-10-10): 1 zapala
ekran, 0 go gasi, a wartość jest stosowana od razu po przypisaniu i po wczytaniu Lua. Dopóki
przypisanie trwa, wygaszanie po czasie i dotyk nie zmieniają ekranu, a `POST /api/power`
z `screen_off` albo `wake` odpowiada `inhibited`. `/api/status` → `power.backlight_external` =
`true`. Usunięcie przypisania oddaje ekran openClu (ekran się zapala, wygaszanie liczy od nowa).
Kanał nie jest podtrzymywany w głębokim śnie. On a board without a display (`display.state` `none`) kanał nie istnieje: `channel_count()` nie liczy go, `GET /api/plugins/state`
go nie zwraca, a podpięcie zapisane w pliku wtyczki jest ignorowane z jedną linią dziennika.

### MQTT plugin (0.1.250, docs/clu-plugins.md 12)

The broker is in the settings (`mqtt_*` above); the channels are in `/plugins/mqtt.json`:

```json
{"type": "mqtt", "name": "MQTT", "schema": 1, "board": "waveshare-s3-lcd43",
 "channels": [{"id": "temp-salon", "name": "Czujnik w salonie", "dir": "in", "type": "temperature",
               "topic": "czujniki/salon", "field": "temp"},
              {"id": "lampa", "dir": "out", "topic": "", "field": "relay.state",
               "paused": true}]}
```

| Field | Meaning |
|---|---|
| `id` | 1–16 of `a-z`, `0-9`, `-`, unique; a module port binds it with `target` `mqtt/<id>`. Optional in a PUT: a channel without `id` gets one made from its `name` (0.1.255; lower case, Polish letters as base letters, other characters as one `-`, at most 16, `kanal` when nothing is left; a taken id gets `-2`, `-3`, …). Renaming never changes the id |
| `name` | 0.1.255, optional: display name, any text without control characters, ≤ 32 **bytes** (`limits.name`); empty or absent = the page shows the id |
| `dir` | `in` (broker → module input) or `out` (module output → broker) |
| `type` | 0.1.255, optional: input `auto`, `binary` (DIN), `temperature` (ONEW_SENSOR, SmartPanel `temp`), `light` (SmartPanel `light`), `analog` (AnalogIN); output `auto`, `binary` (DOUT), `number` (AnalogOUT). Absent = `auto` (whatever the bound port is, the behaviour before 0.1.255). A type of the other direction is refused; a port that does not fit the type is a binding issue `kind_mismatch` and the channel does not work |
| `topic` | own exact topic (≤ 96, no wildcards); empty = `<prefix>/<module SN>/<port>/set` (in) or `.../state` (out) |
| `field` | JSON field path (`temp`, `sensor.temp`, ≤ 32). Input: the value is read from it; empty = the whole payload is the value. Output (0.1.255): the value is published under it as JSON – `state` → `{"state":true}`, `relay.state` → `{"relay":{"state":true}}`; a binary output is a JSON boolean, a number output a JSON number (at most two decimals); empty or absent = the plain payload as before (`0`/`1`, the number) |
| `qos`, `retain`, `timeout_s` | removed in 0.1.262 (D-41): every channel uses QoS 0, an output never sets retain, the "no data" time is the setting `mqtt_timeout_s`. An older file or body with them is accepted and the fields are ignored (any value); the next save leaves them out |
| `paused` | 0.1.255, optional (absent = `false`): input – its messages are ignored, it never goes to "no data" and is not counted in `no_data`; after a resume the timeout counts from the resume; after a Lua load its last valid value is handed to the port again. Output – nothing is published while paused (the subscriptions of the other channels stay); after a resume the current value is published once |

The file stays schema 1: the fields of 0.1.255 are written only when they differ from their default, so
a file of an older firmware loads unchanged and is written back byte for byte, and a file without paused,
typed or named channels is still read by an older firmware. The file and the body of the PUT are at most
8192 B (`kMqttFileMaxBytes`; 16 channels at every maximum take about 7.2 KB).

Limits: 16 channels. Input values: a DIN port takes `0`/`1`/`false`/`true` (text, JSON bool, JSON number
0/1); a value port (AnalogIN 0–10 V, ONEW_SENSOR −55–125 °C, SmartPanel `temp` 0–45 °C, `light` 0–100 %)
takes a number in its range. Anything else is rejected and counted; the port does not change. Payloads
longer than 256 B are rejected. An output publishes `0`/`1` (DOUT) or the volts with at most two decimals
(AnalogOUT) on every change, and all outputs again after a connection or a Lua load. Availability:
`<prefix>/status` retained `online` after the connection, `offline` as the last will and before a stop.

- `GET /api/plugins/config?id=mqtt` – `name`, `config` (load state as for esp32), `ca_present`, `prefix`
  (in effect), `limits` (`channels`, `topic`, `field`, `payload`, `ca_bytes`, `name` – 0.1.255; `timeout_max_s`
  and `sensor_timeout_s` removed in 0.1.262, D-41),
  `channels`.
- Channel topic (`topic`, own topic of an input or output; empty = default topic): one exact topic by
  MQTT 3.1.1 (1.5.3, 4.7) – 1..`limits.topic` (96) **bytes** of well-formed UTF-8. Allowed: leading or
  trailing `/`, empty levels (`a//b`), a lone `/`, spaces, any non-control character (e.g.
  `/kc868/temps/28b4c73bb222074a`). Refused, with the message: empty – „temat jest pusty”; too long –
  „temat za długi (max 96 znaków)”; `+` or `#` – „temat nie może zawierać „+” ani „#””; U+0000, C0
  controls, 0x7F, C1 controls (U+0080–U+009F) – „temat zawiera znak sterujący”; malformed UTF-8 (overlong,
  surrogate, truncated, above U+10FFFF) – „temat nie jest poprawnym UTF-8”; not a string – „temat musi być
  tekstem”. A topic starting with `$` is accepted; the page warns that brokers reserve it. The settings
  prefix `mqtt_prefix` keeps its stricter rule (Ustawienia).
- `PUT /api/plugins/config?id=mqtt` 🔒 – body `{"name"?, "channels": [...]}` (≤ 8192 B); 400 with `field`
  `channels[<n>]` and a Polish message; `changed: false` without a write; otherwise the file is written
  and applied by channel id (0.1.255): an unchanged channel keeps its state (value, timeout, last
  publish), one where only `name` or `paused` changed too; a changed, new or removed channel starts from
  scratch and its topic is (un)subscribed. The client keeps its connection; only a changed connection
  parameter of the settings (URL, user, password, client id, prefix/status topic, keepalive, TLS mode) and
  the CA restart it – since 0.1.263 not the „Brak danych po” time and not a settings save that changes
  none of them. The page deletes a bound channel in two steps, first `PUT /api/clu/devices`
  (with `rev`) without the port's `mqtt/<id>` target, then this PUT – there is no save across both files,
  and this order never leaves a port naming a channel that is gone.
- `PUT /api/plugins/mqtt/ca` 🔒 – body: PEM text (`text/plain`, ≤ 4096 B, starting with
  `-----BEGIN CERTIFICATE-----`); empty body removes `/plugins/mqtt-ca.pem`. Answer `{"ok", "ca_present"}`.
  The CA file is not part of the settings backup.  Not registered on a board without TLS (`board.features` without
  `mqtt_tls`, 0.2.48): the route answers 404 there and the route count is one lower.
- `GET /api/plugins` lists `mqtt` (`enabled`, `config`, `channels`, `binding_issues`, `level`) and its type.
- `GET /api/plugins/state` → `mqtt`: `channels[]` (`id`, `dir`, `bound` (a port names the channel and fits
  its direction and type – the channel works), `linked` (0.1.255: a port names the channel, fitting or
  not), `paused` (0.1.255), `topic` subscribed (0.1.263: every input that is not paused, bound or not – the
  port topic when bound, else the channel's own topic, empty without one or for an output), with `linked` also `sn`, `port`
  (the port that names it), `issue` (0.1.255: `none` or `kind_mismatch` – the port does not fit the
  direction or the type) and `unit` (0.1.255: `°C`, `%`, `V` or empty, by the port's value), for an input
  bound to the temperature port of a ONE_WIRE sensor (0.1.257) `sensor` true, `sensor_connected` (the object got
  the connect report) and `sensor_lost` (the messages stopped for longer than `mqtt_timeout_s`), `has_value`,
  `value` (last valid input / the plain value last published, without the JSON around it), `age_s`
  (seconds since that value), `errors`, `last_error`), `binding_issue_count`, `binding_issues[]` (as for
  esp32). Since 0.1.263 an unbound input also takes its messages and shows the last value; only a bound one
  drives its module port and counts for „brak danych”. While MQTT is off (settings) the plugin holds no
  working state: `channels[]` is empty, the status reports off (or `last_error` `no_memory` when it is on but
  its state could not be allocated, `low_memory` when it is on but the internal free RAM was below the board's
  session start threshold, 0.5.3, Z-742: checked again every 5 s; since 0.5.4 a check never runs while a web request
  is in flight, it waits for the request to end; threshold 50 KB on the KC868-A8, 32 KB on the S3 boards). The page shows an input's „ostatnia wartość” as `value` with `unit` and its age („21,4 °C ·
  12 s temu”), „brak danych” without a value, „wstrzymany” while paused.
- 0.3.31 (field picker, docs/clu-plugins.md 12.9): every channel also has `name`, `field` (its JSON key) and
  `rejected` (an input's last message was rejected; `last_error` is its cause). An input with a received message has
  `message` `{"text", "truncated", "age_s"}` (the last message, valid or not, cut to the board's
  `mqtt_last_payload_bytes` on a UTF-8 boundary, other bytes as `?`), `fields[]` (dot paths of its values when it is
  a JSON object: values reached through object names only, arrays and names with `.` skipped, paths longer than the
  field limit left out, at most 16) with `fields_more`, and while `rejected` with `field_missing` also `field_hint`
  („W ostatniej wiadomości nie ma pola „temp” – dostępne: temperature, humidity”; without values „… – wiadomość nie ma
  pól z wartością”; a list that does not fit ends with „, …”). `mqtt.listen`: `max_topics`, `payload_bytes`, `min_s`,
  `max_s`, `active`, `no_memory` (the last start found no memory); while active also `topic` (the filter),
  `subscribed`, `shared` (an input channel has the same subscription), `remaining_s`, `dropped` (messages on new
  topics after the store was full) and `topics[]` `{"topic", "payload", "truncated", "age_s", "count"}` in the order
  first seen.
- `POST /api/plugins/mqtt/listen` 🔒 (0.3.31) – body `{"topic": "zigbee2mqtt/+", "duration_s": 120}` starts the
  session (a running one is replaced), `{"stop": true}` ends it. Answer `{"ok": true}`; the cluio task applies it in
  its next loop. 400 with `field` `topic`: „wpisz temat”, „temat za długi” (> 96 B), „+ i # muszą być całym
  poziomem tematu, # tylko na końcu”, „pierwszy poziom tematu musi być nazwą (np. zigbee2mqtt/#)”; `duration_s`
  outside 60–300: „czas podsłuchu: od 1 do 5 minut”; 409 „MQTT jest wyłączone”; 503 „openClu zajęty – spróbuj za
  chwilę”. Registered on every board (one more route in the MQTT group).
- Backup: `/api/config/backup` → `plugins.mqtt` (the file), restored with the same validation. Since 0.1.255
  `POST /api/config` takes a body up to 24576 B (`kHttpMaxConfigBody`), so a backup with the largest MQTT file
  restores; before, every body was limited to 4096 B. Since 0.2.56 36864 B on every board (the largest Modbus
  file too). Since 0.3.43 the current limit is in `GET /api/config` → `limits.config_body` (the page checks it).

### 1-Wire plugin (0.1.251, docs/clu-plugins.md 13)

File `/plugins/onewire.json` (schema 2 since 0.2.39; schema 1 below is still read, see "Bus files"):

```json
{"type": "onewire", "name": "1-Wire", "schema": 1, "board": "waveshare-s3-lcd43", "enabled": true, "gpio": 6}
```

`enabled` (bool, required) switches the bus on; `gpio` (0–254) is required while on and must be a pin of the
board table with the 1-Wire capability (today GPIO6, Sensor connector; never a boot pin). A sensor is bound by
the port `temp` of a `ONE_WIRE` module with `target` `onewire/<rom>`: the 16 lower-case hex digits of the ROM
in bus order (family first, CRC last), e.g. `onewire/2851a3f20b0000c4`.

- `GET /api/plugins/config?id=onewire` – `name`, `config` (load state as for esp32), `buses[]` (0.2.41:
  `{"id","enabled","gpio"?}` of every bus), `enabled`, `gpio` (of the first bus; deprecated since 0.2.41, removed
  in a later release; absent when none), `pins[]` (`gpio`, `connector`, `esp32_in_use` – an ESP32 channel uses the pin now),
  `limits` (`sensors` 20, `period_s` 10, `lost_after_reads` 3).
- `PUT /api/plugins/config?id=onewire` 🔒 – body `{"name"?, "enabled", "gpio"?}` for the first bus (since 0.2.41
  the other buses are kept; the bus list is edited with `PUT /api/board/buses`). 400 (`field` `gpio` for the
  pin): „pole „enabled” musi być true albo false”, „wybierz pin magistrali 1-Wire”, „ten pin nie może być
  magistralą 1-Wire”, „ten pin ma już inna magistrala 1-Wire”; 409 „ten pin jest kanałem wtyczki ESP32 – najpierw ustaw ten kanał na „wyłączony””
  (`field` `gpio`); `changed: false` without a write; otherwise the file is written (errors as for esp32) and
  the bus restarts on the pin at once.
- `POST /api/plugins/onewire/scan` 🔒 – no body; `200 {"ok": true, "queued": true}`; `409` „wtyczka 1-Wire jest
  wyłączona” (no bus on). Since 0.2.41 every enabled bus scans, each after its read cycle in progress (the buses
  take turns, one operation each); the result is in `/api/plugins/state` and `/api/status` (`onewire.buses[]`,
  `onewire.last_scan_*` = the newest finished scan of any bus).
- Since 0.1.263 the plugin holds its working state only while the bus is on in `/plugins/onewire.json`: while it
  is off the state lists no sensors and no binding issues, `enabled` false and `config` the load state; when it is
  on but the state could not be allocated, `state` is `driver_error` (the log names the missing memory).
- `GET /api/plugins/onewire/sensors` (0.1.257) – candidates of the table „Czujniki 1-Wire” of a hub module on
  "Moduły" (docs/clu-plugins.md 13.6), read only:

  ```json
  {"limits": {"per_hub": 20, "total": 160},
   "bus": {"enabled": true, "state": "ok", "scanning": false, "scanned": true, "last_scan_age_s": 95},
   "buses": [{"id": "ow1", "gpio": 6, "state": "ok", "sensors": 2, "present": 2, "lost": 0, "crc_errors": 0,
              "scanning": false, "too_many": false, "duplicate_roms": 0}],
   "mqtt_enabled": true,
   "candidates": [
     {"rom": "28b4c73bb222074a", "sn": 2990262196, "family": "ds18b20", "name": "1W 28b4c73bb222074a",
      "duplicate": false,
      "sources": [{"kind": "bus", "target": "onewire/28b4c73bb222074a", "bus": "ow1", "gpio": 6, "found": true,
                   "present": true,
                   "lost": false, "has_value": true, "temp": 21.5, "age_s": 4},
                  {"kind": "mqtt", "target": "mqtt/kc-temps-1", "id": "kc-temps-1",
                   "topic": "/kc868/temps/28b4c73bb222074a", "paused": false, "timeout_s": 240, "lost": false,
                   "has_value": true, "value": "21.4", "age_s": 9}]},
     {"duplicate": false, "sources": [{"kind": "mqtt", "target": "mqtt/salon-temp", "id": "salon-temp",
      "topic": "czujniki/salon/temperatura", "paused": false, "timeout_s": 240, "lost": false, "has_value": false}]}]}
  ```

  `buses[]` (0.2.41) – every configured bus in the form of `/api/status` `onewire.buses[]`; `bus` is deprecated
  (totals of all buses with the worst state, kept for one release). `limits.per_hub` – sensors on one hub module
  (20, A-30); `limits.total` – 1-Wire sensors on the controller (160
  like the CLU since 0.2.26; until 0.2.25 the 48 entries of the whole list). Since 0.2.49 both are the board limits
(`board.limits`).
  One candidate per thermometer ROM: the thermometers of the bus table (another family is left out) first, then
  the MQTT input channels of type `temperature`; a channel whose topic (last level) or field path (last name)
  is a thermometer ROM (16 hex digits, CRC, family 0x28 / 0x10 / 0x22) joins the bus candidate with that ROM as
  its second source. `rom`, `sn` (the SN the CLU gives the sensor: low 32 bits of the ROM, F-82), `family` and
  `name` (the devices.json name the page gives the device, `1W <rom>`) only with a ROM; a candidate without
  them is an MQTT channel naming no ROM (the page asks for the ROM or the SN). `duplicate` – a second MQTT channel
  with a ROM already listed. Source `bus`: `bus`, `gpio` (0.2.41: the bus whose table holds it), `found` (seen by a scan), `present`, `lost` (3 failed read cycles, 60 s each since 0.1.262),
  `temp` / `age_s` with `has_value`. Source `mqtt`: `topic` (in effect when bound, else the channel's own topic,
  "" without one), `paused`, `timeout_s` (the "no data" time of the settings `mqtt_timeout_s`, the same for every channel since 0.1.262; 0 = the sensor is never lost), `lost` (bound to a sensor
  and its messages stopped for longer than `timeout_s`), `value` (text) / `age_s` with `has_value`. `limits`:
  sensors per hub, entries of the module list with the sensors (Z-172); `sensor_timeout_s` removed in 0.1.262 (D-41).
- `GET /api/plugins/onewire/check?id=<text>` (0.1.257) – check of a thermometer id typed by hand: 16 hex digits =
  a ROM (CRC and thermometer family checked), digits = an SN (1–4294967295, not `panel_sn`); spaces at the ends
  are ignored. 200 `{"ok": true, "kind": "rom"|"sn", "sn": 2990262196, "rom": "28b4c73bb222074a",
  "name": "1W 28b4c73bb222074a"}` (`rom` only for a ROM; `name` `1W <sn>` for an SN). 400 (`field` `id`):
  „wpisz ROM termometru (16 znaków szesnastkowych) albo jego numer seryjny”, „to nie jest ROM (16 znaków
  szesnastkowych) ani numer seryjny (same cyfry)”, „ROM ma złą sumę kontrolną (CRC) – sprawdź, czy nie ma
  literówki”, „ten ROM nie jest termometrem DS18B20, DS18S20 ani DS1822”, „numer seryjny nie może być 0”,
  „numer seryjny musi być z zakresu 1…4294967295”, „to numer seryjny tego sterownika (CLU)”. Whether the SN is
  taken by another device is checked by the page against the list it edits and by `PUT /api/clu/devices`.
- `GET /api/plugins/onewire/calibration` (0.5.7, operator 2026-10-19, A-109) – the thermometer correction:
  `{"enabled": true, "active": true, "pending": false, "no_memory": false, "file": "ok", "count": 10, "applied": 10,
  "max": 20, "a_min": 0.5, "a_max": 1.5, "b_min": -10, "b_max": 10, "items": [{"id": "2865f502612206c6",
  "a": 0.984573, "b": 1.093883, "enabled": true}]}`. `enabled` = the setting `ow_calibration` as the plugin took it;
  `active` = the table is in memory and applied (only while `enabled`; nothing is allocated while off); `pending` =
  a setting change or a save waits for the plugin (read again shortly); since 0.5.44 (Z-767) it stays true until the
  new table is in use, so a GET right after a `200` PUT shows `pending` true or already the new `count`/`applied`; `no_memory` = the table could not be
  allocated; `file` (only with `active`) = how `/plugins/onewire-cal.json` was read: `missing` (no file: empty table),
  `ok`, `invalid` (not JSON or not valid: empty table), `read_error`, `no_files`; `count` / `applied` = entries / of
  them switched on; `max` = entries the table holds (the board's sensor limit: KC868-A8 20, S3 boards 160); `items`
  only while `active`. The value a sensor reports is `a · t + b` (t = the averaged reading in °C) rounded to 0.01 °C
  for the module object and to 0.1 °C for the page and MQTT; a sensor not listed, or whose entry is off, passes
  through unchanged.
- `PUT /api/plugins/onewire/calibration` 🔒 (0.5.7) – body `{"items": [{"id", "a", "b", "enabled"}]}` (at most
  `max` entries; body at most 128 + 100 · `max` bytes): `id` the thermometer ROM (16 hex digits, either case, valid
  CRC, family 0x28, 0x22 or 0x10), `a` 0.5–1.5, `b` −10…10 (°C), both bounds accepted, `enabled` bool, no `id`
  twice. The whole table is replaced; it is written as `/plugins/onewire-cal.json`
  (`{"type": "onewire-cal", "schema": 1, "items": [...]}`, coefficients with six decimals) atomically through the
  plugin file writer and read again by the plugin in its next loop. Accepted also while `ow_calibration` is off (it
  applies once the setting is on). `200 {"ok": true, "count": n, "enabled": bool}`; `400` with the Polish reason and
  `field` (`items`, `items[2].id`, `items[2].a`, …): „współczynnik a musi być liczbą od 0,5 do 1,5”, „przesunięcie b
  musi być liczbą od -10 do 10 °C”, „błędny ROM termometru (16 cyfr szesnastkowych z poprawną sumą CRC)”, „ten
  czujnik jest już na liście”, „pole „enabled” musi być true albo false”, „za dużo czujników – płytka obsługuje
  mniej”, „brak listy „items””, „wpis korekty musi być obiektem”; `503` while the file writer is busy; `500`
  „brak pamięci” / „zapis pliku nieudany”.
- `GET /api/plugins` lists `onewire` (`enabled`, `config`, `channels` = sensors in the table,
  `binding_issues`, `level`) and its type.
- `GET /api/plugins/state` → `onewire`: `buses[]` (0.2.41, as in `/api/status`), `sensors[]` (`rom`, `family`
  `ds18b20`/`ds18s20`/`other`, `bus` and `gpio` (0.2.41: its bus), `clu_sn` – the
  SN the CLU gives the sensor (low 32 bits of the serial), `found` (seen by a scan), `bound`, `sn` (bound
  ONE_WIRE module), `present` (last read cycle gave a temperature), `lost` (0.1.257: a thermometer that failed 3
  read cycles in a row), `has_value`, `temp` (°C, one decimal; since 0.1.262 the value reported to the object:
  average of the last 3 valid readings, D-42), `bits`,
  `age_s` (the last three with `has_value`), 0.5.7 `corrected` (with `has_value`: a switched-on entry of the
  thermometer correction applies; `temp` is then the corrected value) and `raw_temp` (only with `corrected`: the same
  reading before the correction), `errors`, `last_error` `ok`/`no_response`/`all_zero`/`crc`/
  `unsupported`), `binding_issue_count`, `binding_issues[]` (as for esp32: `bad_target` for a ROM text that is
  not a valid code, `kind_mismatch` for a port other than the temperature of a ONE_WIRE module,
  `channel_disabled` while the plugin is off).

### Modbus plugin (0.2.55, docs/clu-plugins.md 16)

`/plugins/modbus.json` (boards with the `rs485` and `modbus` features):

```json
{"type": "modbus", "schema": 1, "name": "Modbus", "board": "waveshare-s3-lcd43",
 "channels": [{"id": "temp-zasilania", "name": "Temperatura zasilania", "bus": "rs485-1", "dev": 2,
               "reg_type": "holding", "reg": 32, "data": "float", "width": 32, "endian": "le_be",
               "bit_width": 0, "bit_pos": 0, "divisor": "10", "period_ms": 1000, "paused": false}]}
```

| Field | Meaning |
|---|---|
| `id` | binding key `modbus/<id>`, 1–16 characters `[a-z0-9-]`; left out: made from `name` like an MQTT id |
| `name` | display name, at most 32 bytes, no control characters (default `""`) |
| `bus` | `rs485-1` or `rs485-2`; on a save it must be in the bus list and switched on |
| `dev` | unit address 1–247 |
| `reg_type` | `coil`, `discrete`, `holding`, `input` |
| `reg` | protocol address 0–65535 (0-based; a device manual numbering from 1 means its number − 1); the value's registers must end at 65535 |
| `data`, `width` | `unsigned` (default), `signed`, `float`; 16 (default), 32, 48, 64 bits (float only 32 / 64) |
| `endian` | words × bytes: `be_be` (0), `le_be` (1, default, OM default), `be_le` (2), `le_le` (3); `le_be` = low word first |
| `bit_width`, `bit_pos` | bit field 0–64 (0 = whole value) and its position 0–63 (no float with a field) |
| `divisor` | decimal text other than 0 (default `"1"`): value = raw / divisor, written raw = value × divisor |
| `period_ms` | 0 or 100–3600000 (default 1000): input read period (0 = as often as the bus allows); output: 0 = write on change only, > 0 also rewrite every period |
| `paused` | `true`: not read / not written; an input never times out |

`GET /api/plugins/config?id=modbus` → `{"id", "type", "name", "board", "config", "limits": {"channels", "name",
"period_min_ms", "period_max_ms"}, "buses": [{"id", "name", "enabled"}], "channels": [...]}` (every channel field).
`PUT /api/plugins/config?id=modbus` 🔒 body `{"name"?, "channels": [...]}` (at most 12288 B): 400 with `field`
`channels[i]` and the Polish rule text (e.g. „za dużo kanałów Modbus: najwyżej {n} na tej płytce”, „magistrala RS485
jest wyłączona – włącz ją na stronie „Płytka””, „nie ma takiej magistrali RS485 – dodaj ją na stronie „Płytka””), 503
while the bus list is busy, `{"ok": true, "changed": false}` without a change, else written and applied live
(`changed` true). `GET /api/plugins` lists `modbus` (`enabled` = it has channels, `channels`, `binding_issues`).

`GET /api/plugins/state` → `modbus`:

```json
{"channels": [{"id": "temp-zasilania", "bound": true, "linked": true, "sn": 100000004, "port": "ain0",
               "issue": "none", "output": false, "paused": false, "has_value": true, "value": 4.5, "age_s": 1,
               "errors": 0, "last_error": "none", "last_exception": 0}],
 "no_data": 0, "binding_issue_count": 0, "binding_issues": []}
```

`linked` – a port names the channel; `bound` – and its register type fits it (`issue` `kind_mismatch` otherwise);
`output` – bound to a DOUT / AnalogOUT (written); `value` – input: the last valid value in port units (DIN 0/1,
AnalogIN volts), output: the last value written; `has_value` false after „no data” (max(3 × period, 10 s)) or before
the first answer; `last_error` `none`, `timeout`, `crc`, `frame`, `exception` (code in `last_exception`), `aborted`,
`queue_full`, `bus_off`, `out_of_range`; `binding_issues` as the ESP32 ones (`modbus/...` targets).

## Modbus on the dashboard (`/api/status` → `modbus`, 0.2.55)

`{"channels", "bound", "no_data", "failing", "binding_issues", "errors", "no_memory", "config"}`: channels of the file;
bound ones; bound inputs without data (paused ones not counted); bound channels whose last request or value failed;
`modbus/...` bindings with an issue; failed requests and refused values since the start; channels configured but no
memory for their state; load state of `/plugins/modbus.json`.  Dashboard items (area „Wtyczki”): „Kanały Modbus nie
działają” (file not used, warning; no memory, error), „Modbus: kanały bez odpowiedzi” („{n} z {m} kanałów nie mają
wartości: {names}”, names from `/api/plugins/state`, 0.2.56), „Błędy kanałów Modbus”, „Błędne
podpięcia kanałów Modbus” (warnings).

## 1-Wire on the dashboard (`/api/status` → `onewire`)

| Field | Meaning |
|---|---|
| `enabled`, `gpio` | configuration in effect: a bus on; the pin of the first bus (absent when none; deprecated since 0.2.41) |
| `level` | `off`, `ok`, `warn` (lost sensors, CRC errors, binding issues, too many devices, a ROM on two buses), `err` (a bus state not `ok`) |
| `buses` | 0.2.41: one entry per configured bus `{"id", "gpio"?, "state", "sensors", "present", "lost", "crc_errors", "scanning", "too_many", "duplicate_roms"}`; `state` has the values of `bus`; `duplicate_roms` = ROMs its last scan found that another bus already reads (kept there). The dashboard shows each bus' faults as „1-Wire ow2 (GPIO13): …” |
| `duplicate_roms` | 0.2.41: sum of the buses' `duplicate_roms` |
| `bus` | the worst state of the enabled buses (deprecated since 0.2.41, kept one release; order driver_error, pin_conflict, no_pin, bus_error, no_devices, ok): `off`, `no_pin`, `pin_conflict` (the pin is an ESP32 channel too: neither uses it), `driver_error` (RMT did not start; retried every 30 s), `no_devices` (no presence pulse: nothing connected or the 4.7 kΩ pull-up missing), `bus_error`, `ok` |
| `sensors`, `present`, `lost`, `bound`, `unsupported` | table entries; answering now; thermometers that failed 3 read cycles in a row; bound by a port; devices of another family |
| `crc_errors`, `read_errors` | wrong CRC (scratchpad or ROM); reads without an answer – since the start |
| `scanning`, `scanned` | a scan waits or runs; a scan finished since the start |
| `last_scan_age_s`, `last_scan_found`, `last_scan_result` | with `scanned`: seconds since it, devices found, `done`/`no_devices`/`bus_error`/`crc_error`/`found` (step limit) |
| `too_many` | a last scan found more than 20 devices on its bus (or the board's sensor limit was reached) |
| `binding_issues`, `config` | `onewire/...` bindings with an issue; load state of `/plugins/onewire.json` |
| `calibration` | 0.5.7: thermometer correction `{"enabled", "active", "pending", "no_memory", "file"?, "count", "applied", "max"}` as in `GET /api/plugins/onewire/calibration`. The dashboard warns „Korekta termometrów 1-Wire nie działa” while `enabled` and not `pending` with `no_memory` or `file` `invalid`/`read_error`/`no_files` (the readings then pass through unchanged) |
| `lost_sensors` | 0.1.257: bound sensors that are lost, from both sources: `{"sn", "source": "bus", "rom", "bus"}` (the bus stopped answering) and `{"sn", "source": "mqtt", "topic"}` (an MQTT input bound to the sensor got no valid message for longer than its "no data" time); `sn` = the ONE_WIRE device. The dashboard shows them as „Zgubione czujniki 1-Wire” also while the bus is off |

## RS485 buses (`/api/status` → `rs485`, `GET /api/plugins/state` → `rs485`, 0.2.53)

One entry per configured bus (`/plugins/rs485-<n>.json`, docs/clu-plugins.md 15), the same array in both answers:

```json
[{"id": "rs485-1", "state": "ok", "tx_frames": 120, "rx_frames": 118, "timeouts": 2, "crc_errors": 0,
  "frame_errors": 0, "exceptions": 0, "last_error": "timeout", "last_error_age_s": 35, "last_device": 7,
  "slave": false, "slave_map_failed": false}]
```

| Field | Meaning |
|---|---|
| `id` | `rs485-<n>` (list position + 1) |
| `state` | `off` (disabled in its file), `ok` (UART driver installed), `driver_error` (an ESP-IDF UART call failed: install retried every 30 s, a failure during a transaction aborts the bus' jobs), `pin_conflict` (its pins or UART unit collide with another plugin's claims: the bus stays off) |
| `tx_frames`, `rx_frames` | request frames sent; complete responses with a valid CRC (normal or exception) – since the driver start |
| `timeouts`, `crc_errors`, `frame_errors`, `exceptions` | transactions without a (complete) response in time; a wrong CRC; a wrong unit, function, byte count or echoed field; a Modbus exception response |
| `last_error` | `none`, `timeout`, `crc`, `frame`, `exception` – the last failed transaction (an aborted one is not counted) |
| `last_error_age_s`, `last_device` | seconds since that error and the unit address of its device; `null` while `last_error` is `none` |
| `slave` | 0.3.14: `true` while the bus is in the GATE slave role (a ModbusSlaveConfigRTU object, docs/gate-modbus/modbus.md 8): the counters then count the master's requests – `rx_frames` requests with a valid CRC for an answered unit or a broadcast (0.3.42: frames of other units – another slave's traffic – are not counted), `tx_frames` replies, `crc_errors` / `frame_errors` broken requests, `exceptions` exception replies (`last_device` = the addressed unit) |
| `slave_map_failed` | 0.3.14: `true` when the last GATE slave register map could not be stored (no memory; retried) |

The counters start at 0 with each driver start (enable, re-route, restart).  The dashboard (0.2.54) shows a bus that
does not work as an error „RS485 rs485-1 nie działa” („Sterownik UART nie wystartował.” / „pin w konflikcie”, action
„Płytka”); `timeouts` that grew since the previous status as a warning „RS485 rs485-1: brak odpowiedzi” („{n} zapytań
bez odpowiedzi, ostatnie {age} temu (urządzenie {dev}).”, action „Płytka”); otherwise the transmission errors as
„RS485 rs485-1: błędy transmisji” (a warning while the last error is younger than 10 minutes, information
afterwards).  The „Płytka” RS485 card shows `tx_frames`, `timeouts`, `crc_errors` and the age of the last error.
With `slave_map_failed` the dashboard shows the error „RS485 {id}: mapa rejestrów slave nie zapisana” („Brak pamięci
na mapę rejestrów obiektów ModbusSlaveRTU – master Modbus ich nie odczyta.”, action „Płytka”, 0.3.14).

## MQTT on the dashboard (`/api/status` → `mqtt`)

| Field | Meaning |
|---|---|
| `enabled`, `settings_valid`, `running`, `connected` | settings on; URL and prefix valid and, in mode `ca`, a CA present; client started; connected |
| `level` | `off`, `ok`, `warn` (connected with an irregularity), `err` (on but not connected or settings invalid) |
| `tls`, `tls_insecure`, `ca_present` | `mqtts://`; `mqtts://` with `none` (dashboard warning); CA file present |
| `last_error`, `last_error_age_s` | `none`, `transport` (another transport failure: connection reset or lost), `tls`, `refused`, `auth`, `subscribe`, `config`, `ca_missing`, `no_memory`, `tls_unsupported` (0.2.57), `dns` (0.3.31: broker name not resolved), `port_refused` (0.3.31: connection refused on the port), `no_answer` (0.3.31: no answer within the connect timeout), `low_memory` (0.5.3, Z-742: the session was not started, internal free RAM below the board's start threshold or no block for the session's largest block; the page shows „za mało wolnej pamięci RAM – MQTT nie wystartował (ponowna próba co 5 s)”); seconds since it |
| `rx_per_s`, `tx_per_s` | messages received / published in the last whole second (header pill) |
| `rx_per_min`, `tx_per_min` | 0.3.31: the same in the last whole minute (the pill and chip show them while both per-second rates are 0) |
| `rx_total`, `tx_total`, `connects` | counters since the start |
| `flapping` | 0.3.31: at least 4 connections within 5 min (the broker keeps dropping openClu, e.g. a duplicate client id); level `warn`, attention item „Broker rozłącza openClu” |
| `decode_errors`, `last_decode_error` | rejected payloads: `empty`, `too_long`, `not_json`, `field_missing`, `not_binary`, `not_number`, `out_of_range` |
| `last_decode_error_age_s`, `decode_errors_recent` | 0.3.31: seconds since the last rejection (only with `decode_errors` > 0); the last one is younger than 10 min (only then level `warn` and the attention item) |
| `publish_failed`, `publish_failed_recent`, `events_dropped` | messages the client refused; 0.3.31: the last refusal is younger than 10 min (level and attention item); received events lost on a full queue |
| `field_missing[]` | 0.3.31: input channels whose last message lacked the key: `{"id", "name", "field", "fields", "fields_more", "field_hint"}` as in `/api/plugins/state`; the dashboard offers each field as a choice |
| `channels`, `no_data`, `binding_issues` | channel count; bound inputs without data (paused inputs not counted, 0.1.255); `mqtt/...` bindings with an issue (also a port that does not fit the channel type) |
| `mirror_ports`, `mirror_no_memory` | 0.2.52: mirrored ports (0 while both mirror switches are off); a mirror switch is on but its memory could not be allocated (dashboard error „Lustro: brak pamięci”) |
| `temps_sensors`, `temps_period_s` | 0.2.52: valid sensors published in the last temperature round; the period (both 0 while the temperatures are off) |
| `config`, `prefix` | load state of `/plugins/mqtt.json`; topic prefix in effect |

## Wtyczki na pulpicie (`/api/status` → `plugins`)

| Pole | Znaczenie |
|---|---|
| `channel_count` | liczba kanałów wtyczki ESP32 (piny, i `backlight` gdy obraz ma ekran) |
| `channels_enabled` | kanały pinów w użyciu (tryb inny niż `off`, pin dostępny) |
| `channels_unavailable` | kanały skonfigurowane, których pin zajmuje funkcja płytki |
| `lua_ready` | Lua wczytana – wyjścia idą za portami DOUT (bez Lua zachowują stan, 0.2.37) |
| `board_config` | jak przy starcie odczytano `/plugins/board.json` (wartości jak `config` w `GET /api/board/pins`) |
| `config` | jak przy starcie odczytano `/plugins/esp32.json` (te same wartości) |
| `not_started` | wtyczka nie wystartowała: `config` to `invalid`, `other_board`, `read_error` albo `no_files`, albo w `/plugins/` leży plik wtyczki, której openClu nie uruchomił (`files`) |
| `outputs_safe` | removed in 0.2.37 (outputs behave like IO_MODULE_DIN_8 and have no safe state, `docs/clu-plugins.md` 4.6) |
| `issue_count` | liczba nieprawidłowości wtyczek na pulpicie |
| `level` | worst plugin state for the dashboard (`ok`, `warn`, `err`) |
| `adc_errors` | 0.2.42: ESP32 analog value channels whose ADC calibration failed (dashboard item) |
| `expanders_no_memory`, `expanders[]`, `i2c_buses[]` | only with `i2c_expander`: an expander could not get memory (0.2.57, „Ekspandery bez pamięci”); expanders `{"id","name","builtin","state"}` (state as in `GET /api/plugins/state`); own I2C buses `{"id","enabled","running","failed","pin_conflict"}` (`pin_conflict` 0.5.43, Z-874 A4-03: not started because its pins conflict with a board pin, a board function outside mode "gpio" or another plugin; `failed` is then true too) |
| `binding_issue_count`, `binding_issues` | podpięcia portów z nieprawidłowością, jak w `GET /api/plugins/state` (najwyżej 8 pozycji) |
| `files` | pliki `/plugins/<id>.json`, które nie są działającą wtyczką: `id`, `issue` (`unknown_type`, `other_board`, `bad_schema`, `not_json`, `invalid`) |
| `sampler` | 0.5.6 (Z-752): pin sampling of the cluplug task: `period_ms` (pin sample period of the board spec, 10 ms on every board since 0.5.10, before 20 ms), `missed` (0.5.10, Z-770: sample gaps since start in which a cluplug pass read the pins more than `tolerance_ms` after the due sample, i.e. more than `period_ms` + `tolerance_ms` = 40 ms between two reads; one per gap, not per sample – an irregularity, shown in the attention list „Pominięte próbki wejść pinów”; 0.5.6–0.5.9: pin samples skipped by a pass late by a period or more), 0.5.10: `tolerance_ms` (late-pass tolerance, 3 periods = 30 ms), `last_late_ms` (how late the last counted gap was read [ms], 0 = none), `pass_max_us` (longest cluplug pass at its high priority since start [µs]; passes with long work at the low priority are not counted; 0.5.11, Z-771: the own work of the pass – the smaller of its wall time from its start to its delay call and its CPU time from the FreeRTOS run-time counter of the task – so the time of higher-priority tasks that preempted it, e.g. the 5 ms task list walk of the CPU load sample, no longer counts; 0.5.10 gave the wall time, 4–6.4 ms on the KC868-A8; a span of two passes after a pass that ended late is not counted, the late pass shows in `missed`; KC868-A8 2026-10-21: about 0.32 ms on average, 1.2–1.4 ms for a pass that applies a DOUT change to the expander or takes a project reload, about 2.3 ms for the first pass with the module list after boot, Z-773 accepted 2026-10-21; test limit < 5 000 µs, half the 10 ms sample period). Replaces the 0.2.22–0.5.4 fields `base_ms`, `drops` and `core0_percent` of the `dinsamp` task |

Pulpit pokazuje sekcję „Wtyczki” i każdą z tych nieprawidłowości, a także przepełnienie kolejki
wejść (`clu.port_input_overflow`).

## Układ ekranu (usunięty w 0.1.203)

Układ ekranu powiązany z Grentonem (etap 3, `/api/status` → `layout`, `GET`/`PUT /api/panel/layout`,
`clu.remote`) usunięto decyzją operatora 2026-10-11. Plik `/panel/layout.json` (i ewentualny
`layout.json.tmp`) zostawiony na openClu przez wcześniejszy firmware nie jest czytany ani kasowany;
zajmuje miejsce na partycji `storage`, dopóki partycja nie zostanie sformatowana.

## WebSocket status push (`GET /api/ws`, 0.9.7)

Operator decision 2026-11-02; shared code espPlatform 0.9.7 (`platform/docs/contract.md` section 16). Only on a board
with `ws_push` in `board.features` (every full and tfbus image); in a lite image the route does not exist (404) and the
page never opens it.

- Auth: none, an open read like `GET /api/status`. Origin rule: the handshake must carry `Origin` equal to
  `http://<Host>` or `https://<Host>` of the same request (case-insensitive) and no `Sec-Fetch-Site` of `cross-site`
  or `same-site`; a missing or `null` Origin is refused (a browser always sends it with a WebSocket), so another site
  cannot read the state. Host itself is not compared with openClu's names, as for `GET /api/status`.
- Handshake: the server always answers `101 Switching Protocols` (the SDK has no hook before it); a refused client then
  gets a close frame and the connection ends: `1008` foreign or missing Origin, `1013` both places taken (at most
  `cfg::kWsMaxClients` = 2 pages at once), `1001` push switched off (openClu has no setting for it, so never today).
- Server frames: one text frame every `cfg::kWsPushIntervalMs` (2 s) and at once after a page connects, holding exactly
  the `GET /api/status` document (same builder, at most `cfg::kStatusCacheBytes` = 32 KB; a larger one is not pushed
  and logged once); nothing is built while no page is connected. A ping when the page sent nothing for
  `cfg::kWsPingMs` (20 s); the page is closed when it sent nothing for `cfg::kWsClientTimeoutMs` (60 s), and dropped
  without a close frame when it cannot take a frame within `cfg::kHttpSendTimeoutS` (5 s) or still has the previous
  one in its send buffer.
- Client frames: a ping is answered with a pong, a close with a close; text, binary and pong frames change nothing.
  A frame above 125 bytes closes the connection with `1009`. Nothing over the socket changes openClu's state.
- Page: `js/push.js` (shared) and `js/status_push.js` (embedded only with `ws_push`). After a successful status
  request the page opens the socket; while it delivers, the page does not request `/api/status` and takes every pushed
  document like a requested one; a request still on its way is dropped. When the socket fails, is refused, closes or
  stays silent for 10 s, the page requests again at once and tries a new socket after 5 s, doubling up to 60 s.
- Log: each kind of refused or dropped page (`ws` tag) once; refusals again after a page was admitted, drops again
  after a push reached every page; nothing per push.
- Sessions: a push connection counts among the web client sockets but is never closed as idle or to make room for
  another client (`docs/architektura.md`).

## Gotowość (`/health/ready`)

```json
{"status": "degraded", "reason": "plugins: wtyczka nie wystartowała – konfiguracja odrzucona",
 "checks": {"display": true, "touch": true, "safe_mode": true, "memory": true, "auth": true,
            "firmware_confirmed": true, "plugins": false, "mqtt": true, "onewire": true, "rs485": true,
            "clu": true, "board": true, "rtc": true},
 "version": "0.1.113", "build": "abc1234", "uptime_s": 42,
 "memory": {"internal_free": 61200, "internal_min_free": 48800, "internal_largest": 28672,
            "internal_free_limit": 12288, "internal_largest_limit": 4096, "stack_limit": 512,
            "heap_low": false, "stack_low": false},
 "tasks": [{"name": "net", "core": 0, "stack_free": 2867, "stack_low": false}]}
```

0.5.2 (LITE 4c): `memory` has the keys of `/api/status` `memory` without the PSRAM ones, `tasks[]` the rows of
`/api/status` `tasks[]`; both on every board.  0.5.2 (LITE stage 10): `script` is the object of `/api/status`
`clu.script` (the project state of either engine; the anomaly list and counts only of the static engine, 0.5.60: true
`loaded`, `emergency`, `ready`, `load_error`, `objects` on a Lua board); it adds no check (an emergency start already degrades `clu`).

`status`: `ready` (200), `degraded` (200, openClu działa w ograniczonym zakresie) albo `not-ready`
(503). `reason` – przyczyna pierwszego sprawdzenia o najgorszej wadze. Sprawdzenia (`checks`,
`true` = w porządku):

| Sprawdzenie | Waga przy błędzie | Kiedy błąd |
|---|---|---|
| `display` | not-ready | wyświetlacz nie wstał (poza obrazem bez ekranu i bootem, w którym eskalacja awarii wyłączyła ekran) |
| `touch` | not-ready | panel dotykowy nie odpowiada (poza obrazem bez ekranu i bootem, w którym eskalacja awarii wyłączyła ekran); 0.14.7: also while the GT911 fails 3 reads in a row (it is then polled once per second until it answers) |
| `i2c` | degraded | 0.14.7, only where the board has an I2C bus (`hw.i2c` present): the board I2C bus did not start (reason "i2c: magistrala I2C płytki nie działa") |
| `expander` | degraded | 0.14.7, only where the board has the CH422G (`hw.expander` present): the expander does not answer; the firmware retries it once per second and starts the touch controller after it answers (reason "expander: ekspander CH422G nie odpowiada") |
| `safe_mode` | degraded | 0.3.16: the crash escalation left anything out of this boot (`device.safe_mode.active`); reason "safe_mode: tryb awaryjny po serii awarii – część funkcji wyłączona" |
| `memory` | degraded | mało wolnej pamięci wewnętrznej |
| `stack` | degraded | 0.5.2: a task has less free stack than `memory.stack_limit` (reason "stack: zadanie ma mało wolnego stosu") |
| `auth` | degraded | brak hasła administratora |
| `firmware_confirmed` | degraded | nowa wersja czeka na potwierdzenie |
| `mqtt` | degraded | MQTT on but not connected or its settings invalid (`mqtt.level` = `err`; reason "mqtt: brak połączenia z brokerem") |
| `onewire` | degraded | 1-Wire on but its bus does not work (`onewire.level` = `err`; reason "onewire: magistrala 1-Wire nie działa") |
| `rs485` | degraded | 0.2.53: an enabled RS485 bus in state `driver_error` or `pin_conflict` (`rs485[]`; reason "rs485: magistrala RS485 nie działa") |
| `board` | degraded | a boot check result has level error (`/api/status` → `board.checks`; reason "board: obraz nie pasuje do płytki (pamięć flash, partycje albo układ)"), 0.2.35 |
| `rtc` | degraded | 0.5.14, every board (`true` without the `rtc` feature): the board RTC (PCF85063) did not answer – at the boot read or the last write after SNTP / `SetDateTime` (`hw.rtc`; reason "rtc: zegar RTC płytki nie odpowiada"; Z-776, A-110). Since 0.5.16 a working chip without a valid time does not degrade readiness (`hw.rtc_time_valid`, Z-786) |
| `oled` | degraded | 0.5.28, every board (`true` without the `oled_service` feature): the SSD1306 service OLED did not answer at boot or its last transfer (a frame, the final off) failed (`hw.devices[]` `ssd1306`; reason "oled: wyświetlacz OLED nie odpowiada"; Z-793); 0.5.39 (Z-864): also when openClu answered but the service screen got no work memory – openClu is switched off for this boot (reason "oled: ekran serwisowy wyłączony – brak pamięci") |
| `nvs` | degraded | 0.5.43 (Z-870), every board: the NVS was erased under existing files at this start (`config.nvs_erased`; reason "nvs: ustawienia skasowane przy starcie") |
| `storage` | degraded | 0.5.39 (Z-864), every board: the LittleFS storage partition is not mounted (`device.storage_mounted` false; reason "storage: pamięć plików niedostępna (<device.storage_fault>)" since 0.5.43): no Grenton files, plugin files or Storage values |
| `plugins` | degraded | wtyczka nie wystartowała (`plugins.not_started`); since 0.2.37 Lua not loaded does not lower this check (`outputs_safe` removed; since 0.5.61 the `clu` check reports it) |
| `tfbus` | degraded | 0.5.20, tfbus image only: the TF-Bus UART did not start (reason „TF-Bus: UART nie wystartował”) or the transmit guard tripped („TF-Bus: zadziałało zabezpieczenie nadawania”); 0.5.21: the module model got no memory („TF-Bus: brak pamięci na model modułu”), the SmartPanel screen got no snapshot from the model within 5 s of the start („TF-Bus: model nie podał obrazu ekranu SmartPanel”); 0.5.39 (Z-864, checked first): the module never started („TF-Bus: moduł nie wystartował (…)” with the cause: linia nie przełączona na odbiór, wyłączony po serii awarii, brak pamięci, nie utworzono zadania) or its status block got no memory („TF-Bus: brak pamięci na stan modułu”) |
| `clu` | degraded | 0.3.43 (D-12): the first that applies – integration off („clu: integracja wyłączona – brak stałych fabrycznych albo Secret Key”), the Grenton task not running („clu: zadanie emulacji CLU nie działa”; also briefly before its first status after boot), the CLU emergency script („clu: skrypt awaryjny CLU (błąd ładowania)”), 0.5.61: nothing runs although a project was uploaded or a load failed („clu: żaden projekt ani skrypt awaryjny nie działa”; an openClu device in the factory phase with no failed load is not a fault; also briefly during a load), the UDP socket of the CLU protocol is not open („clu: gniazdo UDP protokołu CLU nie działa”), the project key not stored („clu: zapis klucza projektu nieudany”). A new openClu without a project runs the emergency script like the CLU (no a:\\MAIN.LUA, NEW-16), so it reads `degraded` with the emergency reason, as since 0.3.43; every reason of this check is `degraded`, never 503 |

## Sieci Wi-Fi (`/api/wifi/scan`)

Registered only on a board with Wi-Fi (`board.features.wifi`); elsewhere the routes do not exist (404) and their code
is not built (op. 2026-10-23).

```json
{"scanning": false, "failed": false, "age_s": 4,
 "networks": [{"ssid": "Dom", "rssi": -52, "bars": 4, "secure": true}]}
```

- Jedna pozycja na SSID, niezależnie od liczby rozgłaszających go punktów dostępowych (mesh,
  repeatery, pasma) – z najsilniejszym sygnałem i zabezpieczeniem tego punktu. Sieci ukryte
  pominięte, najwyżej 20 pozycji (najsilniejsze), malejąco po `rssi` [dBm]; `bars` 0–4.
- Wynik jest w pamięci podręcznej. `GET` tylko go czyta. `POST` zleca nowy skan, gdy wynik jest
  starszy niż 30 s (albo z `?refresh=1`) – odpowiedź ma wtedy `"scanning": true`; strona odpytuje
  `GET`, aż `false`.
  Skany nie częściej niż co 10 s. `age_s: null` = jeszcze nie było udanego skanu;
  `failed: true` = ostatni skan nieudany (lista z poprzedniego).
- Board without the feature `wifi`: same routes and JSON shape; every `POST` answers at once
  with `"scanning": false, "failed": true` and an empty list (no radio).  The settings `wifi_ssid` / `wifi_pass` /
  `ap_mode` stay on every board (rule G6); `ap_mode` there offers only `service` (service mode without an AP).
- Bez logowania. `POST` z innej strony niż openClu dostaje `403` (jak każda zmiana stanu), bo skan
  przełącza kanały – klient AP może na ok. 2 s stracić
  łączność; trwająca próba łączenia z siecią klienta jest przerywana i ponawiana później.

## Ekran (`/api/status` → `display`)

```json
"display": {"state": "ok", "frame": 1234, "bounce_lines": 20, "pclk_hz": 15000000, "frames": 1200, "full_frames": 3,
            "switch_late": 0, "render_us_last": 2100, "render_us_max": 48000, "area_px_last": 6400,
            "area_px_max": 384000}
```
`state`: `none` – board without the display feature (`state` is the only key); stan normalny, strona nie pokazuje
podglądu ekranu. `ok` – ekran działa. `failed` – openClu powinien mieć ekran, a sterownik ekranu
albo zadanie `ui` nie działa (też w trybie awaryjnym); nieprawidłowość na pulpicie. `frame` (brak
przy `none`) – numer klatki pokazanej teraz: rośnie tylko wtedy, gdy zadanie `ui` pokaże nową
klatkę, a po restarcie zaczyna od 0. Strona pobiera `/api/screen` dopiero, gdy `frame` się
zmieni.
`bounce_lines` (0.2.9; absent with `none`) – build configuration of the screen: LCD bounce-buffer lines
(`cfg::kLcdBounceLines`: 20 since 0.2.11, 10 in 0.2.9–0.2.10). The field `render_variant` (0.2.9–0.2.16, `"partial"`
or `"direct"`) was removed in 0.2.17 with the DIRECT variant: PARTIAL is the only render path.
`pclk_hz` (only when the panel driver runs; absent with `none` and when the driver failed) – the LCD
pixel clock last accepted by the driver [Hz]: 15000000 with the screen on, 4300000 while the screen is
off. The driver switches at the next VSYNC, so for at most one frame the stream may still run at the
previous clock. The dashboard shows `Procesor 80 MHz, zegar ekranu 4,3 MHz (oszczędzanie).` (from
`power.cpu_mhz` and `display.pclk_hz`) only while `power.state` is `screen_off`.

Frame statistics (0.2.4, Z-200; only while the `ui` task runs, absent with `none`, with `failed` and when
the statistics lock stayed busy for this answer), all counted since the start, uint32:
- `frames` – LVGL renders that drew something (one per shown frame).
- `full_frames` – renders whose drawn area reached the whole screen (384000 px): screen change, wake.
- `switch_late` – frame switches not confirmed in time; only the DIRECT variant (removed in 0.2.17) switched frames,
  so since 0.2.17 it is always 0.
- `render_us_last`, `render_us_max` – render time of the last frame / the longest one [µs]: layout, drawing and
  copying the areas into the panel frame.
- `area_px_last`, `area_px_max` – drawn pixels of the last frame / the largest one (sum of its areas).

In the PARTIAL render (0.2.5; the only render path since 0.2.17) a frame is one LVGL refresh (its areas copied
into the single panel frame) and `area_px_*` sum the flushed chunks of 24 lines.

The dashboard shows the warning „Ekran: spóźnione przełączenia klatek” only when `switch_late` > 0, with
the render time and area maxima. The IDF 5.4 RGB driver has no event for a bounce-buffer underrun or a
missed VSYNC, so they are not counted (`docs/zaleglosci.md` Z-200).

## Obraz ekranu (`GET /api/screen`)

The frame the screen shows at the time of the request, at half size (Z-160, operator decision
2026-10-12): 400 × 240 for the 800 × 480 screen, each pixel the rounded mean of a 2 × 2 block of the
frame per channel (a one-pixel line stays visible). The firmware sends a 16-byte header and the
pixels packed with a lossless run-length code (`application/octet-stream`,
`Transfer-Encoding: chunked`). The raw preview is 192 000 B; even the worst case (noise) packs to at
most 192 870 B and fits the snapshot buffer of 196 086 B allocated once in PSRAM. A flat LVGL screen
packs to a few KB. The browser scales the image up 2× and makes the PNG (800 × 480). Strona pobiera obraz tylko na
żądanie użytkownika (przyciski „Pokaż ekran”/„Odśwież obraz” i „Zapisz PNG” na „Przeglądzie”)
and, since 0.1.267, every 30 s while the SmartPanel tab is open and visible.

| Bajty | Pole | Wartość |
|---|---|---|
| 0–3 | znacznik | `PSCR` |
| 4 | wersja nagłówka | 1 |
| 5 | format pikseli | 1 = RGB565: słowa 16-bitowe little-endian, bity 15–11 czerwony, 10–5 zielony, 4–0 niebieski |
| 6–7 | szerokość [px] | uint16 LE (400: half of the screen width) |
| 8–9 | wysokość [px] | uint16 LE (240: half of the screen height) |
| 10 | kodowanie pikseli | 0 = surowe, 1 = kod długości serii (firmware wysyła zawsze 1) |
| 11 | zarezerwowane | 0 |
| 12–15 | numer klatki | uint32 LE, ten sam co `display.frame` w `/api/status` |

Piksele to `szerokość × wysokość` słów RGB565, wiersze od góry, bez wypełnienia. Przy kodowaniu 0
leżą wprost po nagłówku. Przy kodowaniu 1 po nagłówku idą żetony, aż do końca odpowiedzi:

| Pierwszy bajt | Dalej | Znaczenie |
|---|---|---|
| `0LLLLLLL` | `L + 1` pikseli po 2 B | piksele wprost, 1–128 |
| `10LLLLLL` | 1 piksel | ten piksel `L + 2` razy (2–65) |
| `11LLLLLL` | 1 bajt `M`, 1 piksel | ten piksel `(L << 8 \| M) + 66` razy (66–16 449) |

Kod musi dać dokładnie `szerokość × wysokość` pikseli; inaczej obraz jest uszkodzony. Runs do not
cross the slices of 2 screen rows (1 preview row, 0.2.8; 8 rows before) in which the firmware downscales and
packs the frame.

- `ETag: "<identyfikator uruchomienia, 8 cyfr hex>-<numer klatki>"`, `Cache-Control: no-cache`.
  Zapytanie z `If-None-Match` wskazującym klatkę pokazaną teraz dostaje `304` bez treści.
  Identyfikator uruchomienia jest losowy po każdym starcie, więc ETag sprzed restartu nie pasuje.
- Jeden transfer naraz. Błędy (JSON jak wyżej): `404` „openClu nie ma ekranu” (`display.state`
  `none`), `503` „ekran nie działa” (`failed`), `503` „obraz ekranu pobiera już inna przeglądarka
  – spróbuj za chwilę”, `503` „ekran nie pokazał jeszcze żadnej klatki”, `503` „ekran nie oddał
  klatki na czas – spróbuj ponownie”, `503` „brak pamięci na obraz ekranu”, `503` „ekran zmienił
  się w czasie kopiowania – spróbuj ponownie”.
- Since 0.2.8 the frame is read in paced slices of 2 rows with a 1 ms block after each (at least 240 ms per image,
  the time logged once per new maximum as `image capture new max`), so the capture does not take the PSRAM bandwidth
  the LCD needs (Z-200). DIRECT: the frame stays pinned for the whole packing; a new screen frame that would be drawn
  into it waits, at most 3 s (`cfg::kUiFrameHoldMaxMs`), then openClu answers `503` „ekran zmienił się w czasie
  kopiowania – spróbuj ponownie”, never with an image of two frames. PARTIAL (the board variant): only one slice
  at a time is protected; the screen keeps drawing between slices, so **one image may combine two consecutive screen
  states** (no slice is torn). The header frame number and the ETag are those of the frame shown when the capture
  began; a later state in the image is fetched again on the next request, because the frame number has moved on.
  When the screen draws without a pause for a slice for 500 ms (`cfg::kScreenPinWaitMs`) the answer is `503`
  „ekran nie oddał klatki na czas – spróbuj ponownie”. Wysyłka migawki nie trzyma ramki, więc wolne łącze nie
  wstrzymuje ekranu. Wysyłka ma limit 15 s (`cfg::kScreenSendMaxMs`); po nim openClu zamyka
  połączenie przed końcem obrazu i przeglądarka dostaje błąd sieci.
- No password (operator decisions 2026-10-10 and 2026-10-13). Since 0.1.267 (operator decision
  2026-10-13, variant B) a request while the screen is off (`power.state` `screen_off`) first wakes it
  exactly like a touch – the screen-off timer starts again, so it goes dark after the normal timeout –
  and waits up to 1500 ms (`cfg::kScreenWakeWaitMs`) until the ui task renders and shows a new frame;
  then the preview is taken as above. Errors of the wake: `409` „ekranu nie można teraz obudzić –
  steruje nim wyjście modułu albo trwa zmiana stanu” (the backlight channel is bound to a module output,
  the power lock was busy, or deep sleep) and `503` „Ekran nie obudził się na czas”. Waking is a state
  change done without login: an explicit operator exception to the rule „change = login”, because it
  only turns the screen on, as any touch does. The page refreshes the preview every 30 s while the
  SmartPanel tab is open and visible, so openClu screen does not sleep then (operator's choice).

### `POST /api/screen/wake` (0.1.267)

Wakes the screen the same way (no body, no login – operator decision 2026-10-13, see above) and waits
for the first new frame (at most `cfg::kScreenWakeWaitMs`). An awake screen only restarts its screen-off
timer and answers at once. `200 {"result": "accepted"|"already", "state": "active", "frame": 123}`
(`result` as in `POST /api/power`, `frame` = `display.frame` now). Errors: `404` „openClu nie ma ekranu”,
`503` „ekran nie działa”, `409` and `503` as for the preview wake above; a request from another site gets `403`
(same-origin check, 0.5.0).

### `POST /api/screen/touch` 🔒 (0.1.277)

A touch gesture drawn on the preview (operator decision 2026-10-13). Login required (`require_auth`).
Body:

```json
{"points": [{"x": 120, "y": 300, "t": 0}, {"x": 180, "y": 302, "t": 40}, {"x": 400, "y": 310, "t": 260}]}
```

`x`, `y` – panel pixels of the full screen (0–799, 0–479); `t` – milliseconds since the press. The first point
is the press (`t` = 0), the last one the release; times never go back. 2 to 128 points
(`cfg::kScreenTouchMaxPoints`), release at most 10 000 ms after the press (`cfg::kScreenTouchMaxMs`), body at
most 6144 B (`cfg::kScreenTouchMaxBody`). The trace is copied into the single trace slot of the `ui` module and the
answer comes at once: `200 {"points": 3, "duration_ms": 260}`. The `ui` task then replays it as touch input
with the same timing (position interpolated between the points) through the same input as the touch
controller: press, hold, long press, release and swipes work on the SmartPanel screen and on the service
screen like a finger, and every replayed reading counts as user activity. A sleeping screen is woken by the
replay exactly like by a finger, and the waking gesture does not reach the screen until its release. A real
finger on the panel during the replay wins: the replay stops at once. Nothing else differs from a real touch
(A-33).

Errors: `401`/`403` (login), `404` „openClu nie ma ekranu”, `503` „ekran nie działa”, `503` „brak pamięci na
dotyk”, `409` „poprzedni dotyk jest jeszcze odtwarzany na ekranie – spróbuj za chwilę” (the previous trace
is still being replayed), `400` with `"field": "points"`: „brak listy punktów dotyku”, „dotyk musi mieć co
najmniej punkt naciśnięcia i puszczenia”, „za dużo punktów dotyku”, „punkt dotyku musi mieć liczby całkowite x,
y i t”, „punkt dotyku poza ekranem”, „pierwszy punkt dotyku musi mieć czas 0”, „czasy punktów dotyku nie mogą
się cofać”, „dotyk trwa za długo”; `400`/`413` of the JSON body as for every request.

Web page (SmartPanel tab): logged in, the preview takes the mouse or a finger (pointer events, crosshair
cursor, no page scroll while a finger is on it); a ring marks the pressed point. The page keeps a move only
20 ms or more after the last kept point and 4 px or more away from it, ends a gesture at the limits above,
sends it after the release, refreshes the preview when the replay should have ended (plus 300 ms) and once
more 1 s later, then the 30 s automatic refresh goes on. Not logged in, the preview stays read-only (view and
wake) with the hint „Klikanie w podgląd wymaga zalogowania.”.

Sposób kopiowania ramki i współpraca zadań `ui` i `httpd`: `docs/architektura.md`, „Obraz
ekranu dla strony WWW”.

## Obciążenie procesora (`/api/status` → `cpu`)

```json
"cpu": {"window_ms": 2000, "cores_permille": [87, 412],
        "cores": [{"core": 0, "label": "Rdzeń 0 – sieć", "permille": 87},
                  {"core": 1, "label": "Rdzeń 1 – ekran", "permille": 412}],
        "tasks": [{"name": "ui", "core": 1, "prio": 4, "permille": 301},
                  {"name": "IDLE0", "core": 0, "prio": 0, "permille": 913}]}
```
Średnia z ostatniego okna (liczniki czasu zadań FreeRTOS); 1000 promili = cały rdzeń,
`core` = rdzeń przypięcia (-1 – dowolny), najwyżej 12 zadań malejąco. Pusty obiekt `cpu` –
pierwsze okno pomiaru jeszcze trwa.
`busy` (0.5.44, Z-165): `{"busy": true}` alone = the result was locked (the lock wait ran out), not a zero load; the
page keeps the previous values.
`tasks[].prio` (0.5.10, Z-770): the FreeRTOS priority of the task at the sample (`uxCurrentPriority` of the same
`uxTaskGetSystemState()` walk, so a task that holds a mutex a higher one waits for shows the inherited priority); the
card „Procesor” shows each task as „p5 · r0” (priority, core; „dowolny” without affinity).
`cores[]` (0.2.35): the same load per core with a label from the task layout – „Rdzeń 0 – sieć”, core 1
„Rdzeń 1 – ekran” on a board with a display, „Rdzeń 1 – CLU” otherwise (0.10.0).
Since 0.2.6 (Z-200) the load is sampled only while `/api/status` was requested within the last 10 s
(`cfg::kCpuLoadViewWindowMs`): the sample walks the task lists under the kernel lock (about 2 ms). Since 0.5.11 (Z-771) the full walk (`uxTaskGetSystemState()`, which also measures the free stack of every task inside the kernel lock: about 5 ms on the KC868-A8 at 160 MHz with 56 KB of free stack in 18 tasks) runs only on the first sample of a viewing and when the task count changes or a task is gone; the other samples read the cached tasks one by one by name without the stack scan (about 0.17 ms for 18 tasks, preemptible between tasks). The `cpu` object is
therefore empty on the first request after a pause and filled from a request about two sample periods (4 s) later;
the dashboard polling keeps it filled. Czas przerwań wlicza się do przerwanego zadania, więc
koszt przerwania ekranu na rdzeniu 1 mierzy ręczny pomiar „Koszt ekranu” (Diagnostyka na
ekranie). Autotest (`lcd_psram`) podaje, jaką część przepustowości PSRAM bierze ekran.

## Dziennik (`/api/logs`)

```json
{"next": 152, "dropped": 0, "entries": [{"id": 151, "t": 12345, "lvl": 3, "msg": "net: connected ..."}]}
```
Klient pamięta `next` i wysyła je jako `since`. `lvl`: 1 błąd, 2 ostrzeżenie, 3 info, 4 debug.
`dropped` > 0 – część wpisów wypadła z bufora. Po restarcie openClu stare `since` jest
rozpoznawane i klient dostaje cały bufor.

## OTA

```
curl -c /tmp/panel.cookie -H "X-Requested-With: fetch" -H "Content-Type: application/json" \
     -d '{"password":"<hasło>"}' http://<ip>/api/login
curl -b /tmp/panel.cookie -H "X-Requested-With: fetch" -H "Content-Type: application/octet-stream" \
     --data-binary @bin/<lite|full>/<env>/<version>/firmware.bin http://<ip>/api/ota
```
(0.11.0: log in once, then send the cookie and the CSRF header with every change.)
albo `python platform/scripts/flash/ota_upload.py --host <ip> --password <hasło> bin/<lite|full>/<env>/<version>/firmware.bin`.

Kontrole: rozmiar ≤ slot (5 MB on every OTA variant), nagłówek obrazu ESP32-S3 (only ESP32-S3 images exist; the
header check accepts only them), opis aplikacji, znacznik
projektu (`?force=1` go pomija), suma kontrolna.
Since 0.3.6 the marker is `#FW:TOUCH-PANEL:board=<id>;variant=<v>;chip=<c>#`; images 0.2.35–0.3.5 carry
`#FW:GRENTON-PANEL:board=…` and are accepted the same way (the legacy
`#FW:GRENTON-PANEL:WS-ESP32S3-LCD43#` of older images counts as `board=waveshare-s3-lcd43;variant=n16r8;chip=esp32s3`).
A marker of another board or variant is always refused (409, `force` does not skip it). A 0.2.34 or older openClu
looks for the old marker only, so updating it to 0.2.35 by OTA needs `?force=1` once. The route exists only on a
variant with OTA (`board.ota`). Po restarcie nowy firmware jest
potwierdzany po 60 s poprawnej pracy; awaria lub reset przed potwierdzeniem przywraca
poprzednią wersję.

### Odpowiedzi `POST /api/ota`

| Kod | Treść |
|---|---|
| `200` | `{"ok": true, "bytes": <odebrane bajty>, "partition": "<etykieta slotu, np. app1>"}`; restart po wysłaniu odpowiedzi |
| `400` + `field: "force"` | „obraz nie jest firmware openClu (brak znacznika; ?force=1 aby wymusić)” – jedyny błąd, który `?force=1` pomija; strona pokazuje wtedy „Wgraj mimo to” (z potwierdzeniem) |
| `400` | „plik za krótki”, „to nie jest obraz firmware ESP (zły nagłówek)”, „obraz dla innego układu niż ESP32-S3” (the chip of the running build: „…niż ESP32” on a classic ESP32 board, „…niż ESP32-P4”; 0.2.58), „brak opisu aplikacji w obrazie”, „uszkodzony obraz (suma kontrolna)”, „obraz odrzucony przy sprawdzaniu (<błąd ESP-IDF>)”, „przekroczony czas odbioru danych” |
| `409` + `field: "board"` | „Obraz dla innej płytki ({board} {variant}) – ta płytka: {board} {variant}” – the image marker names another board or variant; `?force=1` does not skip it (0.2.35) |
| `409` | „aktualizacja już trwa” |
| `411` | „brak Content-Length” |
| `413` | „obraz większy niż slot OTA” |
| `500` | „brak partycji OTA”, „brak pamięci”, „nie udało się przygotować slotu OTA (<błąd ESP-IDF>)”, „zapis obrazu do pamięci flash nieudany (<błąd ESP-IDF>)”, „nie udało się ustawić nowego obrazu do startu (<błąd ESP-IDF>)” |

Zerwane połączenie w trakcie wysyłania nie dostaje odpowiedzi; działający firmware zostaje bez zmian.

## Assets upload (`POST /api/ota/assets`, 0.3.26)

```
curl -b /tmp/panel.cookie -H "X-Requested-With: fetch" -H "Content-Type: application/octet-stream" \
     --data-binary @bin/<lite|full>/<env>/<version>/assets.bin http://<ip>/api/ota/assets
```
(the cookie of a `POST /api/login` as in section OTA)
or `python3 platform/scripts/flash/flash.py <env> --ota <ip>` (uploads it when openClu's `assets.version` / `assets.checksum`
differ from the set). Only on a variant with OTA and the `assets` feature (else 404). One upload at a time together
with `POST /api/ota`. Steps:

1. The first chunk (4 KB) is checked before anything is erased: header `PGAS`, format version of this firmware, the
   whole entry table (table CRC, every entry inside the image), image size of the header = `Content-Length` and
   ≤ partition. A refusal leaves the partition and the running assets unchanged.
2. Every reader of the mapped partition is stopped (Z-188): the hi-res OLED fonts are cleared (low-res text), the
   reader gate is closed and the upload waits up to 2 s until no reader (OLED render, skin copy) is inside; then the
   mapping is released and `assets.state` is `updating`. The first sector is erased at once, so an interrupted upload
   leaves no valid header.
3. Each 4 KB sector is erased right before its chunk is written; the first chunk is written last.
4. The written image passes the start check (header, table, every entry CRC through the mapping). An accepted image
   (`ok`, or `incomplete` – fonts of another build) is put into use without a restart: fonts registered, the skin
   reloaded, the OLED re-rendered. A refused one gets its first sector erased again: `assets.state` `invalid`, openClu
   runs with the low-res font and plain backgrounds until the next upload.

| Kod | Treść |
|---|---|
| `200` | `{"ok": true, "bytes": <bytes>, "version": <format>, "checksum": "<8 hex>", "state": "ok"|"incomplete"}`; no restart |
| `400` | „plik za krótki – to nie jest obraz assets”, „to nie jest obraz assets (brak nagłówka PGAS)”, „obraz assets w wersji {v}, firmware oczekuje wersji {w} – użyj assets.bin z tej samej kompilacji”, „uszkodzony nagłówek albo tabela obrazu assets”, „rozmiar pliku nie zgadza się z nagłówkiem obrazu assets”, „zapisany obraz assets ma błędną sumę kontrolną” (after the write: partition left invalid), „przekroczony czas odbioru danych” (partition left invalid) |
| `409` | „aktualizacja już trwa”; „tablica partycji nie ma partycji assets – wgraj komplet przez USB” |
| `411` | „brak Content-Length” |
| `413` | „obraz assets większy niż partycja assets” |
| `500` | „brak pamięci”, „nie udało się skasować partycji assets (<błąd ESP-IDF>)”, „zapis obrazu assets do pamięci flash nieudany (<błąd ESP-IDF>)”, „zapis nagłówka obrazu assets nieudany (<błąd ESP-IDF>)” (partition left invalid) |
| `503` | „grafika jest właśnie używana – spróbuj ponownie za chwilę” (a reader did not leave within 2 s; nothing changed) |

A connection lost after step 2 gets no answer; the partition is left invalid (`assets.state` `invalid`, error
`bad_magic`) and the next upload fixes it.

## Zrzut pamięci

```
esp-coredump info_corefile --core coredump.bin --core-format raw bin/<lite|full>/<env>/<version>/firmware.elf
```
`bin/<lite|full>/<env>/<version>/firmware.elf` musi pochodzić z tej samej kompilacji co działający firmware.

## Moduł TF-Bus (tfbus image only, 0.5.20)

Only in an image with the `tfbus_slave` feature (`docs/tfbus-spec.md`); every other firmware has neither the routes
(404) nor the `tfbus` object of `/api/status`. The tfbus task publishes a snapshot every 250 ms into a double
buffer; the handlers copy the stable half and never wait for the task. Until a type model exists (stage 1d,
operator 2026-10-24) the module only listens: `mode` is `listen` and nothing is transmitted (every frame the link
rules would send is counted in `sends_refused`).

### `/api/status` → `tfbus`

```json
{"type": "din_mini", "sn": 575056320, "uart": "up", "mode": "listen", "address": null, "clu_seen_ms": null,
 "frames": 120, "xor_errors": 2, "broadcast_replies": 0, "stale_requests": 0, "latency_max_us": 0,
 "loop_busy_max_us": 0, "guard_tripped": false,
 "anomalies": []}
```

Before the first snapshot only `{"uart": "starting"}`; 0.5.39 (Z-864): when the module never started, instead
`{"uart": "not_started", "start_error": "<cause>", "anomalies": ["not_started"]}` with the cause `hold_failed` (the
line could not be held receive-only), `disabled` (left out by the crash escalation), `no_memory` (settings copy or
task state), `task_failed` (the task could not be created) or `status_no_memory` (the task runs but its status block
got no memory); `/health/ready` `tfbus` is then degraded with the matching reason.

| Field | Meaning |
|---|---|
| `type` | `tfbus_module` of the settings taken at start (`smartpanel`, `io_din8`, `din_mini`) |
| `sn` | `tfbus_sn` taken at start (default: low 32 bits of the station MAC) |
| `uart` | `starting`, `not_started` (0.5.39: no snapshot because the start failed, see above), `up`, `failed` (the UART install failed: nothing is received), `no_memory` (the module model of the type got no memory: the UART is not started) |
| `mode` | `listen` (no type model: receive only), `unaddressed`, `addressed`, `no_clu` (SmartPanel: NO CLU, no CLU contact for more than 5 s; the next CLU frame restarts the module, A-113) |
| `address` | own TF-Bus address (1–66) or `null` |
| `clu_seen_ms` | ms since the last CLU contact (a frame to the own address or a SEEK), `null` before the first |
| `frames` | complete master frames received |
| `xor_errors` | frames dropped for a wrong XOR (a reply of another module whose data holds `AA` can count too) |
| `broadcast_replies` | replies to a broadcast request (FORCEASK: all modules answer at once, a collision by design; informative, not an error) |
| `stale_requests` | complete requests dropped without being applied or answered because further bus bytes were already received (the task was late; the CLU has moved on, A-119, Z-837); 0 in normal use |
| `latency_max_us` | longest reply start after the request's arrival (µs; an event already queued when the task asked for it counts from the start of the task's previous loop pass, Z-838) |
| `loop_busy_max_us` | longest busy pass of the tfbus task between two event waits (µs, Z-838): an event arriving meanwhile waits at most this long |
| `guard_tripped` | the transmit guard is latched (A-119) |
| `config_received`, `page` | SmartPanel only (0.5.21): all four page types came from the CLU; the shown page 1–4 (0 = none) |
| `anomalies` | codes for the dashboard, in this order: `uart_failed`, `no_clu` (addressed and no CLU contact for more than 5 s, or the SmartPanel in NO CLU), `address_lost` (the address was lost at least once since start), `xor_rising` (a new XOR error within the last 60 s), `guard_tripped`, `latency_high` (a reply started 15 ms or later), `no_memory` (the module model got no memory, the UART is off), `copy_write_failed` (the last SmartPanel flash-copy write to NVS failed), `config_missing` (SmartPanel: the configuration wait of the module ended without a configuration from the CLU; it runs on its flash copy), `input_dropped` (SmartPanel screen, 0.5.21: the touch input queue to the module model was full at least once), `screen_no_snapshot` (SmartPanel screen, 0.5.21: the model published no snapshot within 5 s of the start; the screen shows the service view), `uart_errors` (0.10.4: `counters.uart_errors` above 0), and since 0.14.4 `replies_late`, `stale_requests`, `line_errors`, `fifo_overflows` (each while its counter rose within the last 60 s). The page shows the Polish texts |

### `GET /api/tfbus`

No login (reading).

```json
{"module": {"type": "din_mini", "name": "DIGITAL_INPUT_MINI_FM", "hw_type": 55, "fw_type": 2, "fw_api_ver": 1,
            "fw_ver": "1.1.10", "sn": 575056320},
 "uart": "up",
 "link": {"mode": "listen", "address": null, "clu_seen_ms": null, "baud": 115200, "address_losses": 0},
 "counters": {"frames_received": 120, "frames_for_us": 0, "replies_sent": 0, "xor_errors": 2,
              "broadcast_replies": 0, "guard_trips": 0, "sends_refused": 0, "fifo_overflows": 0,
              "line_errors": 0, "resets": 0, "stale_requests": 0, "uart_errors": 0,
              "replies_late": 0, "tx_wait_timeouts": 0},
 "latency_us": {"count": 0, "min": 0, "avg": 0, "max": 0, "p999": 0}, "loop_busy_max_us": 0,
 "guard": {"tripped": false, "last_tx_us": 0},
 "last_frame": {"hex": "AA0B04A5", "age_ms": 100},
 "flash_copy": {"stored": false, "bytes": 0, "writes": 0, "write_failed": false},
 "anomalies": []}
```

- `module`: the identity the link uses (SEEK `hw_type`/`fw_type`/`fw_api_ver`, GET_VER `fw_ver`).
- `counters`: `frames_for_us` = frames to the own address or broadcast; `replies_sent` = frames written to the UART;
  `sends_refused` = frames the transmit guard did not let out (listen only, outside the 15 ms reply window, longer
  than 32 B, during a transmission, after a trip); `fifo_overflows` = UART FIFO overflow or driver buffer full (the
  input is dropped); `line_errors` = framing, parity and break events; `resets` = reset requests: RESET 0x07 and the
  SmartPanel restart when the CLU returns after NO CLU (a protocol reset of the link and the module model, no chip
  restart, A-113); `stale_requests` = as in the summary; `uart_errors` (0.10.4, Z-933) = reply frames the UART refused
  or took only in part, and failed flushes of the own echo from the receive buffer; `replies_late` (0.14.4) = replies
  refused because the 15 ms reply window had closed (also counted in `sends_refused`; their latency is recorded in
  `latency_us`); `tx_wait_timeouts` (0.14.4) = transmissions whose end wait (the transmission limit at the configured
  line rate, rounded up to ms plus 1 ms) failed without passing the limit; the transmission is closed so the module
  keeps receiving and sending.
- `latency_us`: reply start after the request's arrival (as `latency_max_us` of the summary), µs; `p999` = the 99.9th percentile as
  the upper bound of its histogram bucket (25 µs buckets up to 5 ms, 1 ms up to 20 ms), never above `max`.
- `loop_busy_max_us`: as in the summary.
- `guard.last_tx_us`: duration of the last transmission.
- `last_frame`: the last complete frame (hex, at most 32 B) and its age; `null` before the first.
- `smartpanel` (0.5.21; SmartPanel type only, absent otherwise): `no_clu` (NO CLU), `config_received` (all four page
  types received), `config_wait_over` (the module's configuration wait ended: with the configuration, or after
  11 × 1000 ms with the flash copy), `page` (shown page 1–4, 0 = none), `page_types` (types of pages 1–4; 4 = not
  received), `pending` (`a`, `b`, `c`: status blocks waiting for the next STATUS), `output_mask` (0x11/0x12 outputs,
  stored only, I-35), `main_loop_blocked` (the cleaning mode stops the module's main loop, Z-820), `input_dropped`
  (touch inputs of the SmartPanel screen the queue to the model refused since start; anomaly `input_dropped`),
  `screen_no_snapshot` (the screen got no snapshot from the model within 5 s of the start and shows the service view;
  anomaly `screen_no_snapshot`).
- `flash_copy` (0.5.21; SmartPanel type only, all `false`/0 for another type): the module's flash copy in NVS
  (A-118, 452 B: button names, page types, names, objects and DL groups; not a user setting, read-only):
  `stored` (a copy of the expected size is in NVS), `bytes` (its size, 0 when none), `writes` (copies written since
  start; the model writes one only when its packed image differs from the stored one), `write_failed` (the last
  write failed: anomaly `copy_write_failed`).
- Before the first snapshot only `{"uart": "starting"}`, or the `not_started` object of a module that never started (0.5.39, see `GET /api/tfbus`).

### `POST /api/tfbus/reset_guard` 🔒

Clears a tripped transmit guard (A-119); the tfbus task takes the request within 100 ms and logs it. `200 {"ok":true}`;
409 „zabezpieczenie nadawania nie zadziałało” when the guard is not tripped. A restart clears it too.

## Komunikaty błędów – uzupełnienie (przegląd 0.1.180)

Teksty `error`, które zwracają trasy, a których opisy tras wyżej nie wymieniają. Format zawsze
`{"error": "…", "field": "…"}` (`field` tylko tam, gdzie podano). Komunikaty walidacji ustawień
(`POST /api/config`, 400 z `field` = nazwa pola) pochodzą z `settings::error_message`
(`lib/core/settings_model`), np. „nazwa hosta: 1-32 znaki, litery/cyfry/'-', bez '-' na brzegach”.

| Trasa | Kod | `error` |
|---|---|---|
| każda 🔒 | `401` | „wymagane logowanie” (0.11.0, bez nagłówka `WWW-Authenticate`) |
| każda zmiana | `403` | „zapytanie z innej strony odrzucone” (0.11.0: brak `X-Requested-With: fetch` albo obcy `Origin`) |
| każda `/api/` (przed pierwszym hasłem) | `401` | „najpierw ustaw hasło administratora” |
| każda `/api/` | `503` | „zapisane hasło jest nieczytelne, spróbuj ponownie” |
| `POST /api/login` | `429` | „za dużo prób, spróbuj za kilka minut” |
| `POST /api/config` | `400` | „hasło zmienia się w Ustawienia → Dostęp” (`field: admin_pass`, 0.11.0) |
| każda z ciałem JSON | `400` | „niepoprawny JSON”, „oczekiwany obiekt JSON”, „przekroczony czas odbioru danych” |
| każda z ciałem JSON | `413` | „zbyt duże zapytanie” |
| każda z ciałem JSON | `503` | „brak pamięci na przetworzenie zapytania” (0.5.36, Z-861: the parse ran out of memory; counted in `web.json_nomem`) |
| każda | `500` | „brak pamięci” |
| `GET` ścieżki bez trasy i bez pliku strony | `404` | „nie znaleziono” |
| `POST /api/config` | `503` | „ustawienia zajęte, spróbuj ponownie” |
| `POST /api/config` | `500` | „zapis w pamięci nieudany – ustawienia bez zmian” |
| `POST /api/config/reset` | `500` | „przywrócenie ustawień nieudane” |
| `POST /api/power` | `400` + `field: "action"` | „nieznana akcja (screen_off, wake, deep_sleep)” |
| `POST /api/power` | `409` + `field: "action"` | „Głęboki sen jest niedostępny na tej płytce” (`deep_sleep` on a board without the deep_sleep feature, 0.2.34) |
| `GET /api/coredump` | `404` | „brak zrzutu pamięci” |
| `DELETE /api/coredump` | `500` | „usunięcie zrzutu nieudane” |
| `PUT /api/plugins/config` | `400` | „konfiguracja musi być obiektem JSON” |
| `GET /api/clu/devices` | `503` / `500` | „lista modułów jeszcze niegotowa” / „lista modułów jest uszkodzona” |
| `GET /api/clu/ports` | `503` | „stan portów chwilowo niedostępny” |
| `PUT /api/clu/devices` | `503` | „poprzedni zapis modułów jeszcze trwa”, „zapis modułów nie zdążył” |
| `PUT /api/clu/devices` | `413` | „zbyt duże zapytanie” (body at or above the board's `devices_json_bytes`: 65536 B on the S3 boards, 6144 B on the KC868-A8) |

Odpowiedź `POST /api/config` (`{"ok": true, "changed": <bity>, "network_restart": bool}`) opisuje
akapit na końcu rozdziału „Autotest” wyżej; dotyczy on ustawień, nie autotestu. Strona WWW po
`network_restart` = `true` nie zgłasza błędu, gdy ponowny odczyt ustawień się nie uda (0.1.172).

## Ustawienia SmartPanel (`/api/config`)

Settings specific to the SmartPanel screen mode; ignored on boards without a display.

| Pole | Typ | Opis |
|---|---|---|
| `screen_mode` | string | `smartpanel` (default) – openClu shows the CLU-driven SmartPanel widget; `service` – firmware service screen. |
| `smartpanel_skin` | string | Visual skin for the SmartPanel: `leather` (default), `dark-wood`, `carbon`, `concrete`, `titanium`, `black`, `white` (since 0.3.3; a stored `light-wood` loads as `leather`). Applies the OLED frame colour, LED colours and background image. |

The SmartPanel display state (`OnDisplayOn` / `OnDisplayOff`, `display_on`) and the button LED
state (`ButtonsLEDMode`, `LedState`) are Grenton CLU object features; they are not exposed through
`/api/status` and can only be read or written by OM scripts or CLU events.  The LCD on/off state is
managed by `power_manager`; `SwitchOnDisplay` (`execute(0)`) on the PANEL object wakes it through
`power_manager::request(Wake)`. The module has no "switch off" method.

