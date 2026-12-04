# API HTTP openClu

Adres: `http://<ip>/`. openClu nie ogłasza się przez mDNS; nazwa hosta jest nazwą zgłaszaną w DHCP. W trybie
konfiguracji (punkt dostępowy „openClu-XXXX”) adres to `http://192.168.4.1/`.

## Tryb konfiguracji (punkt dostępowy)

Punkt dostępowy konfiguracji startuje, gdy nie ma ustawionej sieci albo openClu nie ma połączenia z siecią przez
5 min (od startu, zmiany ustawień albo utraty sieci). Klient Wi-Fi nadal próbuje się łączyć w tle; próby są
wstrzymane, gdy ktoś jest podłączony do punktu dostępowego.

DHCP punktu dostępowego podaje adres strony (opcja 114, RFC 8910), a DNS openClu odpowiada adresem punktu
dostępowego na każde pytanie. Zapytanie `GET`, które przyszło przez punkt dostępowy (adres lokalny połączenia to
adres punktu dostępowego) z nagłówkiem `Host` innym niż własne nazwy openClu, dostaje `302` na
`http://<adres AP>/`. Dotyczy to między innymi sond `generate_204`, `hotspot-detect.html` i `connecttest.txt`,
więc system po podłączeniu do punktu dostępowego sam otwiera stronę openClu. Zapytanie z sieci domowej nie jest
przekierowywane, także gdy punkt dostępowy jeszcze działa. Poza trybem konfiguracji przekierowań nie ma.

Przed startem punktu dostępowego openClu skanuje wszystkie kanały (około 1,6 s) i wybiera najmniej zajęty z kanałów
1, 6 i 11 (domyślny 6); na płytce z PSRAM ten skan zapisuje też mapę punktów dostępowych w zasięgu (do 32), z której
w czasie pracy punktu dostępowego odpowiada `/api/wifi/scan` – bez nowego skanu, który przerywał połączenie klienta.
Bez mapy (nieudany skan) skan w czasie pracy punktu dostępowego kończy się `failed`.

### Kreator sieci (`/api/wifi/setup`, od 1.17.0)

Na płytce z Wi-Fi strona otwarta przez punkt dostępowy konfiguracji (`apSetup` w `GET /api/auth`) pokazuje na
stronie Przegląd kartę „Połącz openClu z siecią Wi-Fi”: listę sieci, nazwę, hasło i przycisk „Połącz”. openClu łączy
się z podaną siecią przy działającym punkcie dostępowym, zapisuje ją (z trybem adresu `clu`, czyli DHCP, dopóki Object
Manager nie nada adresu) dopiero po uzyskaniu adresu i uruchamia się w niej ponownie. Złe hasło, brak sieci, brak
adresu i przekroczenie czasu są zgłaszane osobno; poprzednie ustawienia zostają. Obie trasy działają tylko dla zapytań,
które przyszły przez punkt dostępowy (`403` `kreator sieci działa tylko w sieci konfiguracyjnej urządzenia`).

- `POST /api/wifi/setup` 🔒 `{"ssid", "password"}`: `400` `field: ssid` (1–32 bajty, bez znaków sterujących),
  `400` `field: password` (puste albo 8–63 znaki lub 64 cyfry szesnastkowe), `409` `próba połączenia już trwa`,
  `409` `urządzenie jest już połączone z siecią`; po starcie `202` z ciałem jak `GET`.
- `GET /api/wifi/setup`: `state` (`idle connecting saving restarting failed`), `reason` (`""`, `wrongPassword`,
  `notFound`, `noAddress`, `timeout`, `saveFailed`), `stage` (`""`, `join`, `address`, `save`, `restart`),
  `remainingMs` (czas pozostały etapu), `ssid`, `ip` (adres z DHCP próby), `bssid`, `channel` (0 = nieznany),
  `hostname`, `apSsid` (nazwa punktu dostępowego), `restartInMs` i `restartInS` (odliczanie do restartu). Odczyt w
  stanie `restarting` oznacza, że strona widziała wynik: restart 10 s później, najpóźniej 45 s po zapisie.

Na płytce z ekranem i z `screen_mode` równym `smartpanel` ekran przechodzi na widok serwisowy:

- po 60 s bez sieci (`cfg::kNoNetworkServiceViewMs`),
- od razu, gdy działa punkt dostępowy,
- po przytrzymaniu palca przez 10 s, jeśli dotyk zaczął się w ciągu 20 s od startu.

Karta Wi-Fi pokazuje wtedy brak sieci i czas startu punktu dostępowego, a potem jego nazwę, napis „otwarta”
(punkt dostępowy nie ma hasła) i adres strony. Przy tym przejściu ekran wybudza się raz. Widok SmartPanel wraca,
gdy tylko łącze dostanie adres.

## Logowanie i zabezpieczenia

**Logowanie.** Jest jeden administrator i samo hasło, bez nazwy użytkownika. `POST /api/login {"password"}`
ustawia ciasteczko sesji `panelSession` (`Path=/; Max-Age=345600; HttpOnly; SameSite=Strict`). Zasady sesji:

- sesja trwa najwyżej 4 dni i kończy się po 24 h bez użycia,
- jednocześnie istnieje najwyżej 8 sesji; dziewiąta zastępuje najstarszą,
- sesje są w pamięci RAM, a ich klucz jest losowany przy każdym starcie, więc restart kończy wszystkie.

HTTP Basic nie jest obsługiwane. Skrypt najpierw się loguje, zachowuje ciasteczko i wysyła nagłówek opisany niżej
(przykład w sekcji OTA). Skrypty `platform/scripts/flash/*` robią to same, z hasłem z opcji `--password` albo ze
zmiennej `OPENCLU_ADMIN_PASSWORD`.

**Ochrona przed zapytaniami z innych stron (CSRF).** Każde zapytanie zmieniające stan musi mieć nagłówek
`X-Requested-With: fetch`, także ze skryptu i z curl. Jeśli zapytanie ma nagłówek `Origin`, musi on wskazywać ten
sam host co `Host`, a obecny `Sec-Fetch-Site` musi mieć wartość `same-origin` albo `none`. W przeciwnym razie
odpowiedź to `403 {"error": "zapytanie z innej strony odrzucone"}`.

**Trasy oznaczone 🔒** wymagają dodatkowo ważnej sesji, inaczej `401 {"error": "wymagane logowanie"}`.

**Odczyt** nie wymaga sesji, z dwoma wyjątkami:

- `GET /api/coredump` (surowy obraz pamięci, może zawierać sekrety) wymaga sesji,
- `GET /api/config` zwraca Secret Key Grentona (`clu_pass`) tylko z sesją; bez niej tylko `clu_pass_set`.

**Trasy zmieniające stan, które działają bez logowania** (nadal z nagłówkiem `X-Requested-With: fetch`):

- `POST /api/screen/wake` – wybudza ekran tak jak dotyk,
- `POST /api/wifi/scan` – zleca nowy skan sieci Wi-Fi.

`POST /api/power` (`wake`, `screen_off`, `deep_sleep`) wymaga logowania.

**Pierwsze hasło.** Dopóki hasło administratora nie jest ustawione, każda trasa `/api/` poza `GET /api/auth`,
`POST /api/setup` i `/health/*` oraz poza plikami strony odpowiada
`401 {"error": "najpierw ustaw hasło administratora"}`. Pierwszy ekran strony ustawia hasło
(`POST /api/setup`). Gdy zapisanego hasła nie da się odczytać, trasy te odpowiadają
`503 {"error": "zapisane hasło jest nieczytelne, spróbuj ponownie"}` i nigdy nie przechodzą w stan pierwszego
ustawienia. Brak hasła jest zgłaszany w `/health/ready` i na stronie.

Hasło musi mieć co najmniej 8 znaków, cyfrę i znak specjalny (inaczej 400, `field: password`). Jest zapisane tylko
jako skrót PBKDF2-HMAC-SHA256 (10 000 iteracji, sól 16 bajtów) w rekordzie ustawień (`admin_hash`).

**Blokada logowania.** 5 błędnych haseł z jednego adresu IPv4 blokuje logowanie z tego adresu na 5 minut:
`429 {"error": "za dużo prób, spróbuj za kilka minut"}` z nagłówkiem `Retry-After`. Blokada jest widoczna w
`/api/status` jako `web.auth_locked` i zapisywana w dzienniku raz na blokadę. openClu pamięta 8 adresów.
Zablokowany adres nie jest zapominany przed końcem blokady. Gdy wszystkie 8 miejsc jest zablokowanych, każdy
kolejny adres dzieli jeden wspólny licznik, więc zmienianie adresów nie omija blokady. Odmowy są zapisywane w
dzienniku najwyżej raz na minutę dla każdego rodzaju (`auth: <rodzaj> <uri> (n)`).

**Nazwa urządzenia w adresie (ochrona przed DNS rebinding).** Każde zapytanie na każdej trasie, o plik strony
i na WebSocket stanu musi wskazywać openClu jedną z jego własnych nazw: adresem IP łącza, adresem punktu
dostępowego, nazwą hosta albo `<hostname>.local`. Obcy `Host` dostaje
`403 {"error": "nieznana nazwa urządzenia w adresie"}`; na punkcie dostępowym konfiguracji jest to przekierowanie
na stronę konfiguracji, a WebSocket jest zamykany. Trasy `/health/*` są z tej reguły wyłączone.

**Nagłówki odpowiedzi.**

- `X-Content-Type-Options: nosniff` mają wszystkie odpowiedzi: JSON (także błędy i stałe 500), przekierowania,
  pliki strony (200 i 304), pobranie zrzutu pamięci i klatki ekranu `/api/screen*` (200 i 304).
- `X-Frame-Options: DENY` mają odpowiedzi JSON, przekierowania, pobranie zrzutu pamięci, klatki ekranu i pliki
  strony.
- Pliki strony mają też `Content-Security-Policy: frame-ancestors 'none'`, więc inna strona nie pokaże strony
  openClu w ramce.
- Odpowiedzi błędów samego serwera WWW (nieznana trasa, przekroczony czas, za duże nagłówki) też mają te nagłówki.

## Zasady wspólne

**Błędy** to zawsze JSON `{"error": "opis", "field": "pole"}` (`field` jest opcjonalne) z kodem
400, 401, 403, 404, 409, 411, 413, 429, 500 albo 503.

**Ciała zapytań.** Ciało JSON jest czytane do bufora o rozmiarze z nagłówka `Content-Length`, nie o rozmiarze
limitu trasy. Puste ciało dostaje `400` „niepoprawny JSON”, zanim cokolwiek zostanie przydzielone. Każde ciało
musi dotrzeć w ciągu 10 s plus czas wynikający z rozmiaru przy 1 KB/s (`cfg::kHttpBodyDeadlineBaseMs`,
`cfg::kHttpBodyMinBytesPerS`; ciało 6 KB: 16 s). Ciało, które przestaje napływać, jest porzucane po około 5 s od
ostatnich danych. W obu przypadkach odpowiedź to `400` „przekroczony czas odbioru danych”, więc jeden wolny
klient nie zablokuje serwera WWW.

**Odpowiedzi JSON wysyłane we fragmentach.** Odpowiedź JSON jest zapisywana przez bufor fragmentu o rozmiarze
z opisu płytki (`http_chunk_bytes`: 1 024 B na KC868-A8, 4 096 B na płytkach S3). Odpowiedź, która mieści się
w jednym fragmencie, ma `Content-Length`. Dłuższa jest wysyłana jako `Transfer-Encoding: chunked`, po jednym
fragmencie, więc openClu nigdy nie trzyma całego tekstu w pamięci. `/api/status`, `/api/memory`,
`/api/clu/devices`, `/api/plugins/state`, `/api/board/pins`, `/api/plugins/onewire/sensors`
i `/api/config/backup` są też budowane po jednej sekcji albo po jednym elemencie listy.

Gdy pamięci zabraknie przed pierwszym fragmentem, odpowiedź to `500 {"error":"za mało pamięci na odpowiedź"}`.
Gdy zabraknie jej później, odpowiedź jest ucięta: połączenie zamyka się bez końcowego fragmentu. Oba przypadki
liczy `web.json_overflow` w `/api/status`.

**Stare nazwy ustawień.** Zapisany rekord i kopia ustawień ze starymi nazwami (`grenton_sn`, `grenton_pass`,
`grenton_identity`, tryb adresu `grenton`) są przy wczytaniu i przy `POST /api/config` zamieniane na `clu_sn`,
`clu_pass`, `clu_identity` i tryb `clu`.

## Lista tras

🔒 oznacza trasę wymagającą logowania. Kolumna „Tylko gdy” podaje funkcję płytki (`board.features`
w `/api/status`), od której zależy rejestracja trasy. Bez niej ścieżka odpowiada 404 jak każda nieznana.

| Metoda | Ścieżka | Opis | Tylko gdy |
|---|---|---|---|
| GET | `/*` | strona WWW (gzip, ETag, `Cache-Control: no-cache`); odwołania do CSS i JS mają `?v=<skrót>` | |
| GET | `/api/status` | pełny stan openClu, w tym `clu` (emulacja CLU) i `display` (ekran) | |
| GET | `/api/screen` | obraz, który ekran pokazuje teraz (piksele spakowane kodem długości serii, ETag); najpierw wybudza uśpiony ekran; bez logowania linia z Secret Key na ekranie serwisowym jest zaczerniona | ekran |
| POST | `/api/screen/wake` | wybudza ekran tak jak dotyk; `{"result", "state", "frame"}` | ekran |
| POST 🔒 | `/api/screen/touch` | gest narysowany na podglądzie, odtwarzany przez openClu jako dotyk; `{"points", "duration_ms"}` | ekran |
| GET | `/api/memory` | strona pamięci: sterty SRAM i PSRAM z nazwanymi blokami, kopia XIP, partycje flash, NVS | |
| GET | `/api/memory/heap?from=<adres>` | jedna strona zajętych bloków sterty wewnętrznej, od podanego adresu | |
| GET | `/api/auth` | `{"passwordSet": bool, "loggedIn": bool}`; `loggedIn` = zapytanie ma ważne ciasteczko sesji | |
| POST | `/api/setup` | `{"password"}` – tylko gdy hasło nie jest ustawione (inaczej `409`); ustawia hasło i loguje; odmowa reguły hasła: `400`, `field: password` | |
| POST | `/api/login` | `{"password"}` → `200` i ciasteczko sesji; złe hasło `401`, blokada `429` | |
| POST | `/api/logout` | kończy tę sesję | |
| POST 🔒 | `/api/password` | `{"current", "password"}` – kończy wszystkie sesje i zaczyna nową; złe obecne hasło: `400`, `field: current` | |
| GET | `/api/config` | ustawienia bez haseł (`wifi_pass_set`, `admin_pass_set`, `clu_pass_set`, `mqtt_pass_set`); `clu_pass` tylko z sesją; `limits.config_body` = największe ciało POST | |
| POST 🔒 | `/api/config` | częściowa zmiana ustawień (JSON) albo przywrócenie kopii; pole hasła poza kopią → `400`, `field: admin_pass` | |
| GET 🔒 | `/api/config/backup` | kopia ustawień z sekretami (hasło administratora tylko jako skrót `admin_hash`) i plikami wtyczek; plik `openclu-config.json` | |
| POST 🔒 | `/api/config/reset` | ustawienia fabryczne i restart | |
| GET | `/api/wifi/scan` | sieci Wi-Fi z ostatniego skanu, jedna pozycja na SSID | Wi-Fi |
| POST | `/api/wifi/scan[?refresh=1]` | zleca skan sieci Wi-Fi (bez sesji, z nagłówkiem CSRF); odpowiedź jak `GET` | Wi-Fi |
| GET | `/api/wifi/setup` | stan próby kreatora sieci (tylko w sieci konfiguracyjnej, inaczej `403`); od 1.17.0 | Wi-Fi |
| POST 🔒 | `/api/wifi/setup` | `{"ssid", "password"}` – próba połączenia kreatora sieci, `202` ze stanem jak `GET`; od 1.17.0 | Wi-Fi |
| POST 🔒 | `/api/power` | `{"action": "screen_off" \| "wake" \| "deep_sleep"}` | |
| POST 🔒 | `/api/reboot` | restart po wysłaniu odpowiedzi; działa także w trybie ratunkowym po serii awarii | |
| POST 🔒 | `/api/clu/restart` | ponowne wczytanie skryptów Lua | |
| POST 🔒 | `/api/clu/forget` | zapomnienie projektu Grenton (klucz, pliki, Storage, adres z OM) | |
| POST 🔒 | `/api/clu/storage/release` | odblokowanie wstrzymanych zapisów Storage (ciało `{}` albo `{"overwrite": true}`) | |
| GET | `/api/clu/devices` | moduły TF-Bus i katalog typów | |
| GET | `/api/clu/ports` | bieżący stan portów modułów | |
| PUT 🔒 | `/api/clu/devices` | wymiana listy modułów | |
| GET | `/api/board/pins` | tabela pinów płytki, funkcje płytki z trybem, stan pliku konfiguracji | |
| PUT 🔒 | `/api/board/pins` | zapis trybów funkcji płytki i restart po udanym zapisie | |
| GET | `/api/board/i2c` | wynik ostatniego skanu magistrali I2C płytki | |
| POST 🔒 | `/api/board/i2c/scan` | zlecenie ponownego skanu I2C | |
| GET | `/api/plugins` | wbudowane wtyczki (ESP32, MQTT, 1-Wire, Modbus na płytce, która go ma), pliki wtyczek z problemem, typy | |
| GET | `/api/plugins/config?id=esp32` | konfiguracja wtyczki z opisem pól (`FieldSpec`) | |
| PUT 🔒 | `/api/plugins/config?id=esp32` | zapis konfiguracji wtyczki (działa bez restartu) | |
| GET | `/api/plugins/state` | kanały wtyczki ESP32 z wartościami, nieprawidłowości powiązań, magistrale RS485 (`rs485[]`) | |
| PUT 🔒 | `/api/board/buses` | listy RS485, własnych magistral I2C i ekspanderów płytki (działa bez restartu) | |
| POST 🔒 | `/api/plugins/onewire/scan` | zlecenie skanu magistral 1-Wire | |
| GET | `/api/plugins/onewire/sensors` | czujniki 1-Wire znalezione na magistralach, z limitami płytki (`limits`) | |
| GET | `/api/plugins/onewire/check?id=<rom>` | sprawdzenie numeru ROM jednego czujnika 1-Wire | |
| GET | `/api/plugins/onewire/calibration` | korekta termometrów 1-Wire: stan przełącznika, tablica i zakresy | |
| PUT 🔒 | `/api/plugins/onewire/calibration` | nowa tablica korekty (`/plugins/onewire-cal.json`) | |
| PUT 🔒 | `/api/plugins/mqtt/ca` | certyfikat CA brokera MQTT | `mqtt_tls` |
| POST 🔒 | `/api/plugins/mqtt/listen` | start albo stop sesji nasłuchu przy wybieraniu pola MQTT | `clu` i `mqtt` |
| GET | `/api/logs?since=<id>` | dziennik przyrostowo, najwyżej 100 wpisów w odpowiedzi; odpowiedź ma też `epoch` (czas Unix teraz, 0 gdy zegar nie jest ustawiony) i `uptime_ms` (wartość `t` wpisów na początku sekundy `epoch`) | |
| POST 🔒 | `/api/time/sync` | synchronizacja czasu z serwerem NTP od razu; trasa wspólnej platformy, openClu jej nie rejestruje (odpowiedź 404), bo czas ustawia OM (opis w „Czas”) | – |
| POST 🔒 | `/api/selftest` | autotest | |
| POST 🔒 | `/api/hwtest` | start of the full hardware test (2.0.0) | |
| GET | `/api/hwtest` | state, progress and results of the full hardware test (2.0.0) | |
| POST 🔒 | `/api/ota[?force=1]` | aktualizacja firmware (ciało = `firmware.bin`) | OTA |
| POST 🔒 | `/api/ota/assets` | wgranie partycji z grafiką (ciało = `assets.bin`) | OTA i `assets` |
| GET 🔒 | `/api/coredump` | zrzut pamięci (surowy obraz) | |
| DELETE 🔒 | `/api/coredump` | usunięcie zrzutu | |
| GET | `/api/tfbus` | pełny stan modułu TF-Bus (moduł, UART, łącze, liczniki, opóźnienia, blokada nadawania, ostatnia ramka, anomalie) | `tfbus_slave` |
| POST 🔒 | `/api/tfbus/reset_guard` | zdejmuje blokadę nadawania (A-119) | `tfbus_slave` |
| GET | `/api/gate-alarm` | GATE ALARM table: connection, counters, zones, scenes, inputs, outputs, problems (from 1.20.0; section „Bramka alarmowa”) | `gate_alarm` |
| POST 🔒 | `/api/gate-alarm/forget` | forgets a missing zone, scene or device and frees its number (from 1.20.0) | `gate_alarm` |
| POST 🔒 | `/api/gate-alarm/hub` | confirms the beWave hub now seen (D11, from 1.20.0) | `gate_alarm` |
| GET | `/api/ws` | WebSocket wysyłający dokument `/api/status` | `ws_push` |
| GET | `/health/live` | `200 {"status":"ok"}`, bez logowania i bez danych w ciele | |
| GET | `/health/ready` | `200` `ready` albo `degraded`, albo `503` `not-ready` z polem `reason` | |
| GET | `/api/faults/catalog` | fault catalogue of this image: code, text, severity, source kind, selectable (from 1.21.0; section „Faults”) | |
| GET | `/api/notify` | fault notifier: page facts, settings and state (from 1.23.0; section „Fault notifier”) | `notify` |
| GET | `/api/notify/catalog` | fault codes with notification choice (from 1.23.0; section „Fault notifier”) | `notify` |
| POST 🔒 | `/api/notify/settings` | notifier settings patch (from 1.23.0; section „Fault notifier”) | `notify` |
| POST 🔒 | `/api/notify/test` | test notification (from 1.23.0; section „Fault notifier”) | `notify` |

Trasy zależne od płytki:

- trzy trasy `/api/screen*` są tylko na płytce z ekranem,
- dwie trasy `/api/wifi/scan` i dwie trasy `/api/wifi/setup` są tylko na płytce z Wi-Fi,
- cztery trasy `/api/notify*` are only on boards with the `notify` feature (from 1.23.0),
- `/api/ota` jest tylko w wariancie z OTA, a `POST /api/ota/assets` dodatkowo wymaga funkcji `assets`,
- `PUT /api/plugins/mqtt/ca` wymaga `mqtt_tls` (ma ją każda płytka z emulacją CLU; nie ma jej obraz bramki
  alarmowej i modułu TF-Bus),
- `POST /api/plugins/mqtt/listen` jest tylko w obrazach z funkcjami `clu` i `mqtt`, czyli nie w obrazie modułu
  TF-Bus,
- dwie trasy `/api/tfbus*` są tylko w obrazie modułu TF-Bus (`tfbus_slave`),
- the three `/api/gate-alarm*` routes exist only in the GATE ALARM image (`gate_alarm`, from 1.20.0),
- `GET /api/ws` wymaga `ws_push` (obrazy pełne i modułu TF-Bus).

Serwer ma 57 miejsc na trasy na płytce z `ws_push` i 56 na pozostałych (`cfg::kHttpMaxUriHandlers`). Kompilacja
pilnuje, żeby 6 z nich (`cfg::kHttpUriSpare`) zostało wolnych; lista tras jest w `platform/src/web/routes.h`
i `src/web/routes_product.cpp`.

## Ustawienia (`/api/config`)

Część pól istnieje tylko w obrazie z odpowiednią funkcją płytki (`board.features`):

- pola Grentona (`clu_sn`, `clu_identity`, `clu_pass` / `clu_pass_set`) tylko z emulacją CLU (`clu`); obraz bramki
  alarmowej (`gate_alarm`, od 1.20.0) nie ma `clu_identity`, bo jego tożsamość jest stała (klucz pominięty w
  odpowiedzi, a w zapisie i przywracaniu ignorowany),
- pola MQTT (`mqtt_*`, `mqtt_pass` / `mqtt_pass_set`) tylko z `mqtt`,
- pola modułu TF-Bus (`tfbus_module`, `tfbus_sn`, `tfbus_baud`, `tfbus_temp_c`, `tfbus_light`) tylko
  z `tfbus_slave`.

Obraz bez danej funkcji pomija te klucze w `GET /api/config`, w kopii ustawień i w zapisanym rekordzie oraz
ignoruje je w `POST /api/config`, także w przywracanej kopii z innego obrazu. Strona ukrywa ich wiersze.

| Pole | Typ | Zakres / format |
|---|---|---|
| `hostname` | string | 1–32 znaki, litery, cyfry i `-`; fabrycznie `openclu-xy` (xy = ostatni bajt MAC, hex; od 2.0.0, wcześniej `openclu`, zmieniane raz) |
| `wifi_ssid` | string | ≤ 32 znaki; puste = tylko punkt dostępowy |
| `wifi_pass` | string | puste (sieć otwarta), 8–63 znaki albo 64 cyfry szesnastkowe; brak pola = bez zmian |
| `net_uplink` | string | `auto` \| `eth` \| `wifi`: łącze, przez które działa openClu. Opis pod tabelą |
| `ap_mode` | string | `fallback` \| `service` \| `off`: tryb punktu dostępowego konfiguracji. Opis pod tabelą |
| `ip_mode` | string | `clu` (domyślnie, etykieta „CLU (adres z Object Managera)”) \| `static` („Stały”). Opis pod tabelą |
| `ip_addr` | string | adres IPv4 przy `static`; puste przy `clu` |
| `ip_mask` | string | ciągła maska IPv4 (np. `255.255.255.0`) przy `static`; puste przy `clu` |
| `ip_gw` | string | brama domyślna IPv4 (opcjonalna przy `static`) |
| `ip_dns1`, `ip_dns2` | string | serwery DNS IPv4 (opcjonalne przy `static`) |
| `om_ip_addr` | string | adres nadany przez OM (tryb `clu`); tylko do odczytu, `POST /api/config` pomija ten klucz |
| `om_ip_mask`, `om_ip_gw` | string | maska i brama z OM; tylko do odczytu |
| `om_ip_dns1`, `om_ip_dns2` | string | DNS z OM; tylko do odczytu |
| `admin_pass_set` | bool, tylko GET | hasło administratora jest ustawione. Opis pod tabelą |
| `time_zone` | uint | 0–27, numer strefy z tabeli niżej (domyślnie 0 = Europe/Warsaw); to samo co cecha CLU 23 `TimeZone` |
| `ntp_server` | string | nazwa hosta albo IPv4, ≤ 99 znaków; to samo co cecha CLU 22 `NTPServer` |
| `screen_off_s` | uint | 0 (nigdy) albo 10–86400 |
| `deep_sleep_auto` | bool | automatyczny głęboki sen |
| `deep_sleep_s` | uint | 0 albo 30–604800 – czas od wygaszenia ekranu |
| `wake_interval_s` | uint | 0 (tylko dotyk) albo 60–604800 |
| `wifi_roaming` | bool | od 2.0.0, tylko płytki z Wi-Fi: przechodzenie między punktami dostępu jednej sieci z 802.11r tam, gdzie sieć je oferuje (domyślnie `false`); działa od razu |
| `light_sleep` | bool | od 2.0.0, tylko płytki z Wi-Fi bez Ethernetu: automatyczny light sleep przy bezczynności (domyślnie `false`); działa od razu; odmowę płytki pokazuje `power.light_sleep_refused` w `/api/status` |
| `cpu_clock` | string | `80` \| `160` \| `240` \| `auto` (domyślnie od 2.0.0; 80–240 MHz zależnie od obciążenia; wcześniej zapisane `240` przechodzi raz na `auto`): taktowanie procesora przy włączonym ekranie, na każdej płytce. Przy wygaszonym ekranie obowiązuje oszczędniejsze z dwóch: to ustawienie albo `auto` (`80` zostaje 80). Zmiana działa od razu, bez restartu; skrypt też ładuje się z tym taktowaniem. Dozwolone wartości płytki podaje `board.cpu_clocks` w `/api/status`. Płytka bez automatycznego obniżania taktowania (KC868-A8, od 2.0.2) nie ma `auto`: domyślnie `240`, zapisane `auto` przechodzi przy wczytaniu na `240`, a wysłane `auto` daje 400 „taktowanie auto niedostępne na tej płytce: 80, 160 albo 240” (pole `cpu_clock`). Inna wartość: 400 „taktowanie procesora: 80, 160, 240 albo auto” (pole `cpu_clock`) |
| `clu_sn` | uint | zapis: 0 (z adresu MAC) albo 1–2147483647. Przy 0 `GET /api/config` zwraca numer wyliczony z MAC, żeby dało się go odczytać i zmienić. Inna wartość: 400 „numer seryjny CLU: 0 (z MAC) albo 1-2147483647” (pole `clu_sn`). Strona wysyła 0 tylko wyborem „Z adresu MAC” (1.30.0) |
| `clu_sn_auto` | bool | tylko w odpowiedzi `GET /api/config` (1.29.0): `true`, gdy zapisany `clu_sn` to 0 i podany numer jest wyliczony z MAC; `POST` pomija to pole |
| `clu_sn_mac` | uint | tylko w odpowiedzi `GET /api/config` (1.30.0): numer wyliczony z MAC, zawsze (także przy własnym numerze); ta sama funkcja daje `clu_sn` przy zapisanym 0; `POST` pomija to pole |
| `clu_pass` | string | Secret Key: dokładnie 8 znaków ASCII 0x21–0x7E albo puste. Puste przy zapisie = bez zmian. Inna długość lub znak: 400 „Secret Key: puste albo dokładnie 8 znaków drukowalnych ASCII” (pole `clu_pass`); strona sprawdza to samo przed wysłaniem. Opis pod tabelą |
| `clu_identity` | string | `clu` (domyślnie) \| `gate-modbus` (tylko obraz eksperymentalny): tożsamość openClu w Object Managerze. Opis pod tabelą |
| `screen_mode` | string | `smartpanel` (domyślnie) \| `service`: tryb ekranu. `smartpanel` = interfejs SmartPanel sterowany przez CLU, `service` = ekran serwisowy. Ignorowane w obrazach bez ekranu |
| `smartpanel_skin` | string | wygląd SmartPanelu: `leather` (domyślnie), `dark-wood`, `carbon`, `concrete`, `titanium`, `black`, `white`. Ignorowane, gdy `screen_mode` ≠ `smartpanel` albo nie ma ekranu |
| `mqtt_enabled` | bool | wtyczka MQTT włączona; `true` tylko z ustawionym `mqtt_url` |
| `mqtt_url` | string | `mqtt://host:port` albo `mqtts://host:port` (port 1–65535 wymagany; host: litery, cyfry, `-`, `.`, ≤ 63 znaki); puste tylko przy wyłączonej wtyczce. Na obrazie bez `mqtt_tls` (bramka alarmowa, moduł TF-Bus) `mqtts://` jest odrzucane: 400 „TLS niedostępny na tej płytce”. Strona ustawień od 1.29.0 nie oferuje TLS: przyjmuje tylko `mqtt://`, zapisany `mqtts://` pokazuje jako `mqtt://` z ostrzeżeniem, a zapis formularza wyłącza TLS; firmware nadal obsługuje `mqtts://` przez API |
| `mqtt_user` | string | ≤ 48 drukowalnych znaków ASCII; puste = połączenie bez użytkownika i hasła |
| `mqtt_pass` | string | sekret: GET zwraca tylko `mqtt_pass_set`; puste albo brak przy zapisie = bez zmian; ≤ 64 drukowalne znaki ASCII |
| `mqtt_prefix` | string | wspólny przedrostek tematów luster, temperatur, stanu i domyślnych tematów kanałów. Opis pod tabelą |
| `mqtt_client_id` | string | ≤ 32 znaki: litery, cyfry, `-`, `_`; puste = nazwa hosta |
| `mqtt_keepalive_s` | uint | 10–3600 (domyślnie 60) |
| `mqtt_mirror_outputs` | bool | „Lustro wyjść”: DOUT i AnalogOUT na `<prefiks>/out/<port>`, QoS 0, bez retain. Domyślnie false |
| `mqtt_mirror_inputs` | bool | „Lustro wejść”: DIN, AnalogIN i napięcie zasilania na `<prefiks>/in/<port>`; czujniki 1-Wire tylko przez `mqtt_temps_enabled`. Domyślnie false |
| `mqtt_temps_enabled` | bool | „Lustro temperatur”: temperatury 1-Wire na `<prefiks>/temp/<rom>` jako `{"temp":21.7}`, z retain. Domyślnie false |
| `mqtt_temps_period_s` | uint | okres wysyłania temperatur, 10–3600 (domyślnie 60). Błąd „co ile temperatury MQTT: 10-3600 s” |
| `ow_calibration` | bool | „Korekta wskazań termometrów 1-Wire”: korekta y = a · x + b z pliku `/plugins/onewire-cal.json`, osobno dla każdego termometru 1-Wire (obiekty modułów, temperatury MQTT, strona WWW). Domyślnie false. Odstępstwo A-109 w [odstepstwa.md](odstepstwa.md). Klucz jest na każdej płytce; strona pokazuje go tylko na płytce z funkcją `onewire` |
| `mqtt_timeout_s` | uint | czas „braku danych” każdego kanału wejściowego MQTT, 0–86400 (domyślnie 240, 0 = nigdy); dla wejścia powiązanego z czujnikiem 1-Wire także czas jego utraty (D-41). Błąd „czas braku danych MQTT: 0-86400 s” |
| `mqtt_tls_verify` | string | sprawdzanie certyfikatu przy `mqtts://`: `bundle` (zestaw ESP-IDF, domyślnie), `ca` (własny CA, `PUT /api/plugins/mqtt/ca`), `none` (bez sprawdzania; ostrzeżenie na stronie Przegląd). Strona ustawień nie pokazuje tego pola od 1.29.0 (bez TLS w interfejsie) |
| `gate_alarm_pub_prefix` | string | (1.20.0, GATE ALARM image only) hub publish prefix `<P>`: empty = gateway not configured; otherwise the `mqtt_prefix` rule (at most 64 printable ASCII characters, no space, `+`, `#` or empty levels, one trailing `/` removed). Error „prefiks bramki alarmowej: do 64 znaków ASCII bez spacji, '+', '#' i pustych poziomów, albo puste” |
| `gate_alarm_sub_prefix` | string | (1.20.0, GATE ALARM image only) hub subscribe prefix `<S>`, the same rule; commands go below it (stage 7) |
| `gate_alarm_arm` | bool | (1.20.0, GATE ALARM image only) ArmZone allowed. Default false |
| `gate_alarm_disarm` | bool | (1.20.0, GATE ALARM image only) DisarmZone allowed. Default false |
| `gate_alarm_outputs` | bool | (1.20.0, GATE ALARM image only) SwitchOn/SwitchOff of device and scene outputs allowed. Default false |
| `gate_alarm_scenes` | bool | (1.20.0, GATE ALARM image only) scenes exposed as SatelOutput; on: the gateway also subscribes `<P>/scenes/#`. Default false |
| `gate_alarm_code` | string | (1.20.0, GATE ALARM image only) secret local code, 1–5 digits: GET returns only `gate_alarm_code_set`; empty or missing on save = unchanged, `"-"` removes it. Error „kod bramki alarmowej: 1-5 cyfr” |
| `tfbus_module` | string | moduł TF-Bus, który udaje openClu: `smartpanel` (SMART_PANEL_FM_4) \| `io_din8` (IO_MODULE_DIN_8) \| `din_mini` (DIGITAL_INPUT_MINI_FM). Opis pod tabelą |
| `tfbus_sn` | uint | numer seryjny udawanego modułu, 1–4294967294 („numer seryjny modułu TF-Bus: 1-4294967294”). Domyślnie dolne 32 bity adresu MAC (bajty 2–5). Zmiana uruchamia openClu ponownie |
| `tfbus_baud` | uint | prędkość linii TF-Bus w bit/s, 9600–250000, domyślnie 115200, czyli prędkość magistrali Grentona (A-121; „prędkość TF-Bus: 9600-250000 bit/s”). Zmiana uruchamia openClu ponownie |
| `tfbus_temp_c` | int | temperatura zgłaszana przez moduł SmartPanel, w 0,1 °C, od −200 do 500, domyślnie 210 (21,0 °C). Opis pod tabelą |
| `tfbus_light` | uint | jasność zgłaszana przez moduł SmartPanel, w 0,1 %, 0–1000, domyślnie 0 (A-116; „jasność SmartPanelu: 0..1000 (0,1 %)”). Działa od razu, bez restartu |
| `limits` | object, tylko GET | `{"config_body": n}` – największe ciało `POST /api/config` tej płytki w bajtach (`cfg::kHttpMaxConfigBody`): 36864 na płytkach S3, 6144 na KC868-A8. To cecha płytki, nie ustawienie: POST ją ignoruje i nie ma jej w kopii |

**`net_uplink`.** `auto` oznacza Ethernet, jeśli jego łącze pojawi się w ciągu 5 s od startu, a w przeciwnym razie
Wi-Fi; decyzja zapada raz, przy starcie. Wartość domyślna to `eth` na płytce z Ethernetem i `wifi` na pozostałych.
Wartość jest sprawdzana z listą `board.net.uplinks` płytki (błąd „niedostępne na tej płytce”). Żadna obecna
płytka nie ma obu łączy, więc `auto` jest zawsze odrzucane. Zmiana uruchamia openClu ponownie
(`restart: net_uplink`).

**`ap_mode`.**

- `fallback` – punkt dostępowy konfiguracji po 5 min bez łącza, a bez ustawionej sieci Wi-Fi od razu.
- `service` (płytki z Ethernetem) – tryb serwisowy tylko przy starcie z ustawieniami fabrycznymi, gdy 60 s po
  starcie nie ma adresu z Ethernetu. Emulacja CLU, wtyczki i MQTT wtedy nie startują.
- `off` – bez punktu dostępowego.

Przy `fallback` i `service` ekran serwisowy (brak łącza) ma też przycisk „Uruchom punkt dostępowy”, który
uruchamia punkt dostępowy od razu. Punkt dostępowy wyłącza się 120 s po powrocie łącza
(`cfg::kApShutdownGraceMs`). Jest otwarty, bez hasła. Przy `fallback` i bez ustawionego hasła administratora
działa od razu i stale, także gdy łącze działa; wyłącza się 120 s po tym, jak hasło jest ustawione i łącze
działa, także gdy ktoś jest do niego podłączony. Wartość domyślna to `service` na płytce
z Ethernetem i `fallback` na pozostałych. Wartość jest sprawdzana z listą `board.net.ap_modes` („niedostępne na
tej płytce”). Zmiana uruchamia openClu ponownie.

**`ip_mode`.** `clu` oznacza DHCP do chwili, gdy Object Manager nada adres (`req_set_clu_ip`), a potem ten adres
(`om_ip_*`). Adres z OM jest kasowany (powrót do DHCP) przy zmianie sieci Wi-Fi, przy `POST /api/clu/forget`
i przy kasowaniu ustawień.

**`admin_pass_set`.** Hasło nie jest ustawieniem: ustawia je `POST /api/setup`, zmienia `POST /api/password`,
a przenosi tylko przywrócenie kopii (niżej). Pole `admin_pass` albo `admin_hash` w każdym innym ciele
`POST /api/config` daje `400 {"error": "hasło zmienia się w Ustawienia → Dostęp", "field": "admin_pass"}`.

**`clu_pass`.** GET zwraca tekst tylko z ważną sesją, bez niej tylko `clu_pass_set` (bool). Emulacja CLU jest
zawsze włączona. Pusty klucz jest przy starcie (gdy zapisane ustawienia się wczytały albo ich nie ma) i przy
kasowaniu ustawień zastępowany wygenerowanym i zapisanym: 8 znaków z zakresu 0x21–0x7E bez cudzysłowów,
odwrotnego apostrofu, ukośnika wstecznego oraz znaków O, 0, I, l, 1, ze sprzętowego generatora losowego. Gdy
zapisanych ustawień nie da się odczytać (`device.config_unreadable`), klucz jest wyliczany z adresu MAC.

**`clu_identity`.** `clu` to CLU_ZWAVE_2 z modułami TF-Bus, `gate-modbus` to CLU_GATE_MODBUS z obiektami Modbus.
`gate-modbus` istnieje tylko w obrazie eksperymentalnym (flaga `OPENCLU_EXPERIMENTAL_BUILD`, od 1.34.0). Obraz
bez tej flagi przy starcie zamienia zapisane `gate-modbus` na `clu`, dopisuje `clu_identity` do
`config.fields_reset` w `/api/status` i działa jako CLU_ZWAVE_2; zapis ustawień utrwala `clu`.
`gate-modbus` jest dostępne tylko na płytce, która ma je na liście `board.identities`; inaczej błąd „bramka
Modbus niedostępna na tej płytce”. Inna wartość: „tożsamość w Object Managerze: clu albo gate-modbus”. Zmiana
uruchamia openClu ponownie (`restart: identity`). W trybie bramki plik `devices.json` zostaje we flashu
nieczytany, a `PUT /api/clu/devices` jest odrzucane („openClu działa jako bramka Modbus: lista modułów
niedostępna”).

**`mqtt_prefix`.** ≤ 64 drukowalne znaki ASCII, bez spacji, `+`, `#` i pustych poziomów (`a//b`, `//a`), nie sam
`/` i bez znaku NUL. Początkowy `/` jest dozwolony (`/kc868`), jeden końcowy `/` jest usuwany przy zapisie
(`/kc868/` → `/kc868`). Puste = `/cluBridge/<hostname>`. Błąd „prefiks tematów MQTT: znaki ASCII bez spacji,
'+', '#' i pustych poziomów ('//'), nie sam '/'”. W tematach luster `<port>` to nazwa powiązanego kanału
wielkimi literami (`K1`, `DI1`, `GPIO13`), a bez powiązania `<SN>_<ID PORTU>`; szczegóły w
[clu-plugins.md](clu-plugins.md).

**`tfbus_module`.** Wartość domyślna to pierwszy typ z listy `board.tfbus_modules` (kolejność `io_din8`,
`din_mini`, `smartpanel`). Typ, którego płytka nie oferuje: „ten moduł TF-Bus jest niedostępny na tej płytce”.
Inna wartość: „moduł TF-Bus: smartpanel, io_din8 albo din_mini”. Zapisany typ z innej płytki wczytuje się jako
typ domyślny. Zmiana uruchamia openClu ponownie (`restart: settings`). openClu nie zna numerów seryjnych
prawdziwych modułów na magistrali, więc numer `tfbus_sn` pokazany na stronie Przegląd trzeba samemu porównać
z nimi.

**`tfbus_temp_c`.** Model modułu próbkuje tę wartość tak jak własny czujnik: okno uśredniania, próg zgłaszania,
`Calibration`, wartości ujemne zgłaszane jako 0 (A-116). Błąd „temperatura SmartPanelu: -200..500 (0,1 °C)”.
Zmiana działa od razu, bez restartu. Strona pokazuje pole z jednym miejscem po przecinku i tylko wtedy, gdy
`tfbus_module` to `smartpanel`.

**MQTT alarm gateway (1.20.0).** The `gate_alarm_*` fields exist only in the GATE ALARM image (`board.firmware`
`"gatealarm"`); other images neither read, check, store nor return them (G6). In the GATE ALARM image the MQTT
channel fields `mqtt_timeout_s`, `mqtt_mirror_outputs`, `mqtt_mirror_inputs`, `mqtt_temps_enabled` and
`mqtt_temps_period_s` do not exist (the image has no module channels); the broker fields stay and the gateway uses
them. None of `gate_alarm_pub_prefix`, `gate_alarm_sub_prefix` and the effective `mqtt_prefix` (empty =
`/cluBridge/<hostname>`) may be equal to another or a topic-level prefix of it (`a/b` and `a/b/c` overlap, `a/b` and
`a/bc` do not): error „prefiksy bramki alarmowej i prefiks MQTT nie mogą się pokrywać (żaden nie może zaczynać
drugiego)” with `field` `gate_alarm_pub_prefix` (overlap with `mqtt_prefix`) or `gate_alarm_sub_prefix`. Changes
apply without a restart (changed bit `1 << 12`): a prefix or scenes change subscribes anew and starts a new snapshot.

**startupPortal.** Pola `portal_enabled`, `portal_url` i `portal_token` oraz sekcje `portal*` w `/api/status`
istnieją tylko w obrazie zbudowanym z flagą `-DPLATFORM_STARTUP_PORTAL=1` (rejestracja urządzenia w zewnętrznym
rejestrze). Obrazy budowane z tego repozytorium bez zmian jej nie mają.

### Odpowiedź `POST /api/config`

`{"ok":true,"changed":<bity>,"network_restart":bool}`. `changed` to maska bitowa zmienionych grup ustawień,
a `network_restart` jest prawdą, gdy zmieniła się grupa sieci. Przy przywracaniu kopii odpowiedź ma też
`plugins_changed` i `restart_required`. Nieznane pola w ciele są ignorowane, więc kopię ustawień przywraca się,
wysyłając jej treść na `POST /api/config`.

### Kopia ustawień i przywracanie

`GET /api/config/backup` 🔒 zwraca ustawienia z sekretami i obiekt `plugins` z plikami wtyczek:

| Klucz w `plugins` | Zawartość |
|---|---|
| `board` | treść `/plugins/board.json` |
| `esp32` | treść `/plugins/esp32.json` |
| `mqtt` | treść `/plugins/mqtt.json` (obraz z funkcją `mqtt`) |
| `onewire` | treść `/plugins/onewire.json` (obraz z funkcją `onewire`) |
| `buses` | `{"rs485":[…],"i2c":[…],"expanders":[…]}` w formacie `PUT /api/board/buses` |
| `modbus` | treść `/plugins/modbus.json` (płytki z funkcjami `rs485` i `modbus`) |
| `onewire_cal` | tablica korekty termometrów `/plugins/onewire-cal.json` (`{"type":"onewire-cal","schema":1,"items":[…]}`); obecna, gdy plik istnieje i jest poprawny, także przy wyłączonym `ow_calibration`; tylko z funkcją `onewire` |

Obraz bez funkcji `mqtt` albo `onewire` (np. bramka alarmowa 1.20.0) nie zapisuje tych części w kopii, a przy
przywracaniu je pomija.

Obraz bramki alarmowej (klasa `gatealarm`, od 1.20.0, D12) nie ma części `plugins`; dodaje za to klucz główny
`gate_alarm_map` z treścią zapisanej tabeli numerów `/gate-alarm/map.json` (format v1, design notes
3.3: `v`, `hub`, `zones`, `scenes`, `devices`). Klucza nie ma, dopóki tabela nie została zapisana. Przywracanie
w tym obrazie sprawdza go przed zapisem czegokolwiek (te same reguły co odczyt pliku, limity płytki, najwyżej
48 KB): błąd 400 `tabela numerów alarmu w kopii jest uszkodzona lub za duża` (`field` = `gate_alarm_map`). Po
zapisie ustawień zadanie Grenton zapisuje plik i wczytuje tabelę; odpowiedź ma wtedy `gate_alarm_map_restored: true`,
a nieudany zapis daje 500 `ustawienia przywrócone, tabela numerów alarmu nie: <powód>` (`zapis nie zdążył – spróbuj
ponownie`, `mostek alarmu nie działa (brak pamięci)`, `zapis pliku nieudany`). Gdy przywrócone pliki wtyczek
zmieniły tryby funkcji płytki, openClu uruchamia się ponownie także po tym błędzie (od 1.32.3). Inne obrazy klucza nie
zapisują i przy przywracaniu go pomijają.

Treść pochodzi z zapisanej konfiguracji, a gdy pliku jeszcze nie ma, z wartości domyślnych.

Przywracanie to `POST /api/config` z treścią kopii. Część `plugins` jest sprawdzana przed zapisem czegokolwiek,
tą samą logiką co zapis ze strony WWW:

- `board` jak `PUT /api/board/pins`, `esp32` jak `PUT /api/plugins/config` (z trybami funkcji płytki z kopii).
  Błędy 400: `kopia z innej płytki` (`field` = `plugins.board.board` albo `plugins.esp32.board`),
  `błędna konfiguracja płytki w kopii` (`plugins.board`), błędy konfiguracji wtyczki z przedrostkiem
  `plugins.esp32.` (np. `plugins.esp32.channels.gpio6.mode`).
- `onewire`: kopia, w której pin magistrali jest też kanałem ESP32 z kopii (albo z zapisanej konfiguracji, gdy
  kopia jej nie ma), jest odrzucana z `field` `plugins.onewire.buses[<i>].gpio`.
- `buses`: te same reguły zasobów co `PUT /api/board/buses`, z konfiguracją ESP32 i 1-Wire z kopii (albo
  zapisaną); odmowa z `field` `plugins.buses.<lista>[<i>].<pole>`.
- `modbus` jak `PUT /api/plugins/config?id=modbus`, każda magistrala względem listy RS485 z kopii (albo
  zapisanej); odmowa z `field` `plugins.modbus.channels[<i>]` albo `plugins.modbus.board`.
- `onewire_cal` jak `PUT /api/plugins/onewire/calibration` (`field` `plugins.onewire_cal.items[<i>].a` itd.).
  Plik jest zapisywany, gdy różni się od zapisanego, a wtyczka czyta go ponownie.

Po zapisie ustawień zadanie `cluplug` zapisuje tylko zmienione pliki. Odpowiedź ma wtedy `plugins_changed`
(true, gdy zmienił się którykolwiek plik wtyczek) i `restart_required`. Zmiana trybów funkcji płytki uruchamia
openClu ponownie (przyczyna `board_function`). Błąd zapisu pliku po zapisanych ustawieniach:
`500 ustawienia przywrócone, pliki wtyczek nie: <powód>`.

Strona WWW sprawdza wysyłane ciało z `limits.config_body` z `GET /api/config` i w podsumowaniu przywracania
wymienia każdy plik wtyczki z kopii.

**Hasło administratora w kopii.** Kopia ma `"backup_format": 1` i skrót
`"admin_hash": {"iterations": n, "salt": "<32 cyfry hex>", "hash": "<64 cyfry hex>"}`, nigdy jawne hasło.
Przywrócenie stosuje poprawny `admin_hash` (iteracje ≥ 10 000, dokładne długości; inaczej `400` „hasło
administratora: nieprawidłowy zapis skrótu hasła”, `field: admin_hash`). Kopia bez skrótu zostawia hasło bez
zmian. Po zapisie ustawień hasło jest zastępowane: każda inna sesja się kończy, a odpowiedź niesie nowe
ciasteczko sesji. Nieudany zapis daje `500` „ustawienia przywrócone, hasło z kopii nie zostało zapisane”,
`field: admin_pass`. Pole hasła w ciele bez `backup_format` jest odrzucane (wyżej).

### Strefa czasowa i serwer NTP

`time_zone` i `ntp_server` są wspólne z Object Managerem (D-23 w [grenton.md](grenton.md)). Zapis cechy CLU 22
albo 23 z Lua (zwykle `OnInit` w `om.lua` przy każdym wczytaniu skryptów) zmienia ustawienia openClu, a zmiana na
stronie WWW jest widoczna w OM przy odczycie cechy. Tak jak w CLU numer strefy spoza 0–27 albo nazwa serwera NTP
dłuższa niż 63 znaki są pomijane bez zmian. Gdy wartość się nie zmieniła, openClu nie zapisuje NVS.

Nazwy stref pochodzą z opisu klasy CLU w OM. Reguły POSIX dobrano z bazy IANA, bo tablica stref CLU nie jest
znana.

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

## Emulacja CLU (`/api/status` → `clu`)

Obraz bez emulacji CLU (`board.firmware` równe `"tfbus"`, funkcja `clu` wyłączona) nie ma:

- sekcji `clu`, `board_resources`, `plugins`, `mqtt`, `onewire`, `rs485` i `modbus` w `/api/status`,
- kontroli `plugins`, `mqtt`, `onewire`, `rs485` i `clu` oraz obiektu `script` w `/health/ready`,
- tras `/api/clu/*`, `/api/board/*`, `/api/plugins*`,
- plików wtyczek w `/api/config/backup` (część `plugins` przywracanej kopii nie jest czytana).

`board.limits` podaje wtedy limity CLU z `used` równym 0. Ustawienia są takie same w każdym obrazie.

Obraz z emulacją CLU, ale bez wtyczki MQTT (`mqtt`) albo 1-Wire (`onewire`), nie ma sekcji `mqtt` ani `onewire`
w `/api/status` i `/api/plugins/state`, kontroli `mqtt` ani `onewire` w `/health/ready`, wpisów tych wtyczek
w `GET /api/plugins` ani tras `/api/plugins/onewire/*`; `id` `mqtt` i `onewire` dają wtedy `404 nie ma takiej
wtyczki`.

The GATE ALARM image (`board.firmware` `"gatealarm"`, 1.20.0) has the MQTT broker session for its alarm gateway but
no MQTT channel plugin: the `mqtt` check of `/health/ready` reports the gateway's broker connection; there is no
`mqtt` section in `/api/status` or `/api/plugins/state`, no `mqtt` entry in `GET /api/plugins`, no
`/api/plugins/mqtt/*` route, and `id` `mqtt` gives `404 nie ma takiej wtyczki`. Its 1-Wire is absent as above.

Strona Status pokazuje te pola i każdą nieprawidłowość. `lua_loaded` jest prawdą po wczytaniu `user.lua`
i `om.lua` oraz po `SYSTEM.Init()`. Wcześniej `lua` ma wartość `bez skryptów` albo powód odrzucenia. Po wczytaniu
`lua` może mieć dopiski, a strona Przegląd pokazuje ostrzeżenie dla każdego z nich:

- `zaślepki N` – obiekty bez wtyczki,
- `moduły spoza listy M` – obiekty modułów z `om.lua`, których modułu nie ma na liście modułów openClu (F-91,
  D-28); oba razem jako `zaślepki N, spoza listy M`,
- `Wait skrócone` – `SYSTEM.Wait` poza korutyną dostało więcej niż 30 s (`cfg::kGrentonWaitNoYieldMaxMs`, D-30).

| Pole | Znaczenie |
|---|---|
| `running` | zadanie emulacji CLU wystartowało |
| `workspace` | obszar roboczy w PSRAM powstał |
| `factory` | stałe fabryczne są w `grenton_secrets.h` |
| `enabled` | emulacja działa: stałe fabryczne są obecne, a Secret Key jest poprawny |
| `secret_key_set` | Secret Key jest zapisany (przy braku jest generowany przy starcie) |
| `project_key_set` | klucz projektu jest zapisany |
| `files` | system plików LittleFS emulacji działa |
| `fs_formatted` | `true`, gdy przy tym starcie nie dało się zamontować LittleFS i partycja została sformatowana; pliki Grentona i `/plugins/` przepadły (D-25); strona Przegląd pokazuje błąd |
| `devices` | lista modułów jest niepusta |
| `devices_file_rejected` | `devices.json` istnieje, ale nie był poprawnym JSON-em albo został odrzucony przy starcie; openClu działa z listą domyślną, a strona Przegląd pokazuje błąd „Lista modułów z pliku odrzucona” (następny zapis w zakładce Moduły nadpisuje plik) |
| `devices_file_read_error` | `devices.json` istnieje, ale nie dało się go odczytać przy starcie (nieudane otwarcie, krótki odczyt, za duży, brak pamięci); openClu działa z listą domyślną, plik zostaje, a `PUT` listy modułów jest odrzucany z HTTP 500 do restartu, który plik odczyta; strona Przegląd pokazuje błąd „Nie odczytano zapisanej listy modułów” |
| `devices_file_reason` | powód odmowy („niepoprawny JSON”, komunikat walidacji albo „błąd odczytu pliku”); tylko przy `devices_file_rejected` albo `devices_file_read_error` |
| `sensors_dropped` | czujniki 1-Wire bez modułu-huba usunięte z `devices.json` przy starcie (żaden hub nie miał miejsca); strona Przegląd pokazuje ostrzeżenie |
| `bindings_dropped` | źródła portów usunięte przy starcie z modułów wbudowanych zablokowanego zestawu (zapisany cel inny niż w tabeli płytki; licznik do 255, 0 po zapisie); strona Przegląd pokazuje ostrzeżenie „Po aktualizacji odpięto {n} źródeł od modułu wbudowanego – podłącz je do nowego modułu” |
| `outputs_refresh_skipped` | z braku pamięci nie udało się odbudować obrazu wyjść portów (zostały stare wyjścia); strona Przegląd pokazuje ostrzeżenie |
| `object_alloc_failed` | nie udało się przydzielić pamięci na stan obiektów `IO_MODULE_DIN_8` (przełączanie czasowe, czasy naciśnięć) albo obiektów analogowych i 1-Wire; strona Przegląd pokazuje ostrzeżenie |
| `udp`, `tftp_listen` | port 1234 jest otwarty; port 69: false tylko wtedy, gdy okno TFTP jest otwarte, a jego gniazda nie dało się otworzyć (gniazdo istnieje tylko w czasie okna) |
| `tcp_listen` | kanał ramek TCP 2001 nasłuchuje; tak jak w CLU po nieudanym otwarciu zostaje zamknięty do restartu; strona Przegląd pokazuje błąd „Kanał TCP 2001 zamknięty” |
| `tcp_clients` | klienci podłączeni do TCP 2001 (razem z łączem QoS najwyżej `cfg::kGrentonTcpConnMax`: 30 na płytkach ESP32-S3, 2 na KC868-A8, I-21) |
| `qos_link` | wychodzące łącze QoS (port 2017 → 2001 innego CLU, `CLU:set(24, 1)` przed `OBJECT:new(1, …)`) jest połączone |
| `tcp_dropped` | ramki i odpowiedzi TCP odrzucone od startu, licznik do 255: odpowiedź, której gniazdo klienta nie przyjęło od razu (I-22), ramka bez pamięci na bufory, klient, którego nie dało się przyjąć; strona Przegląd pokazuje ostrzeżenie „Odrzucone ramki TCP” |
| `tftp` | transfer TFTP właśnie trwa |
| `lua_loaded`, `lua` | czy skrypty się wczytały; dopiski opisane wyżej |
| `lua_emergency` | `true`, gdy maszyna Lua wykonuje skrypt awaryjny po błędzie wczytywania (`checkAlive()` = `"emergency"`, `State` = 3, F-74) |
| `lua_emergency_cause` | `"none"`, `"load_error"` (wczytanie projektu się nie udało), `"gate_modbus_float"` (tożsamość bramki: obiekt ModbusRTU, ModbusSlaveRTU, ModbusClient albo ModbusServer z DataType float i DataWidth 16 albo 48; symbol obiektu jest w `lua`) albo `"read_error"` (zapisany plik projektu istniał, ale nie dało się go odczytać: bez zmiany nazwy na BAD_M.LUA, bez wpisu w a:\ERROR_LUA.TXT, jedna ponowna próba po 2 s, A-128) albo `"no_project"` (od 1.36.1: przy starcie nie było a:\MAIN.LUA; CLU uruchamia wtedy skrypt awaryjny) |
| `awaiting_project` | od 1.36.1: `true`, gdy openClu czeka na pierwszy projekt z Object Managera (brak a:\MAIN.LUA i brak klucza projektu). Stan informacyjny strony, nie usterka: bez `clu.emergency` i `clu.noProjectKey`, `/health/ready` bez powodu `clu:`. Odpowiedzi dla OM (checkAlive, State) bez zmian, jak w CLU (A-130) |
| `loop` | obiekt albo null: diagnostyka pętli zadania emulacji z ostatniego zakończonego okna. Opis pod tabelą. Tylko do odczytu, strona Przegląd jej nie pokazuje |
| `gate_tcp_map_failed` | tożsamość bramki: `true`, gdy nie udało się zbudować mapy rejestrów obiektów ModbusServer (brak pamięci; zapytania Modbus TCP zostają bez odpowiedzi, ponowna próba w każdym obiegu pętli); w tożsamości CLU zawsze `false`; strona Przegląd pokazuje błąd „ModbusServer nie odpowiada” |
| `events_dropped` | ile zdarzeń odpadło, bo nie było wolnej korutyny albo pamięci na wpis kolejki zdarzeń (każde zdarzenie i przeliczenie termostatu idzie przez wspólną kolejkę zdarzeń) |
| `event_pass_limits` | ile razy przetwarzanie kolejki zdarzeń Lua zatrzymało się na limicie jednego obiegu (128 zdarzeń albo 2000 ms) z niepustą kolejką, czyli przy pętli zdarzeń w projekcie (procedury wywołujące się nawzajem); reszta wykonuje się w następnym obiegu; licznik do 65535 |
| `events_no_memory` | procedury zdarzeń odrzucone od startu, bo sterta Lua (budżet 2 MB) nie miała miejsca na ich korutynę albo argumenty, licznik do 255; powyżej 0 strona Przegląd pokazuje „Zdarzenie bez pamięci Lua” |
| `therm_no_scheduler` | `true`, gdy od ostatniego wczytania skryptów termostat zastał pełną pulę obiektów Scheduler (64), więc nie ma ukrytego Schedulera, a jego Data / Min / Max zwracają nil (A-36); strona Przegląd pokazuje ostrzeżenie |
| `lua_slice_timeouts` | ile korutyn zdarzeń i OnInit zostało od startu bieżącego projektu przerwanych po `cfg::kGrentonLuaSliceMs` (10 000 ms, D-31) bez oddania sterowania (D-10); strona Przegląd pokazuje ostrzeżenie |
| `lua_host_errors` | kroki openClu wykonywane poza zadaniem skryptu (takt obiektu, raport klienta, wewnętrzna procedura zdarzenia albo obserwator), które od startu bieżącego projektu skończyły się błędem Lua i zostały pominięte; powyżej 0 strona Przegląd pokazuje „Błąd Lua poza skryptem” (szczegóły w dzienniku) |
| `lua_errors` | silnik Lua: procedury zdarzeń (także OnInit) i korutyny wznowione po SYSTEM.Wait albo po wywołaniu zdalnym, które od startu bieżącego projektu skończyły się błędem Lua. Nie są tu liczone: błędy `req:` (mają swój wpis w dzienniku), wczytanie i koniec main.lua (`lua`, tryb awaryjny), przekroczenia czasu (`lua_slice_timeouts`), kroki openClu (`lua_host_errors`). CLU porzuca takie korutyny bez śladu; openClu zapisuje każde źródło w dzienniku, z limitem (`cfg::kGrentonLuaErrorLog*`). Pola nie ma razem z `lua_last_error`, gdy blokada stanu jest zajęta |
| `lua_last_error` | tylko silnik Lua: `null`, gdy `lua_errors` to 0, inaczej `{"object", "text", "age_s"}` – symbol Lua obiektu zdarzenia (`"-"`, gdy go nie ma), tekst błędu Lua (`plik:linia: komunikat`, najwyżej 159 bajtów, zachowany początek i koniec) i jego wiek w sekundach; strona Przegląd pokazuje „Błąd skryptu Lua” z tym błędem |
| `lua_heap_used` | bajty sterty Lua zajęte teraz |
| `lua_heap_peak` | najwyższe zajęcie sterty Lua od startu |
| `lua_heap_limit` | limit sterty Lua w bajtach (2 MB) |
| `lua_heap_denied` | ile razy Lua nie dostała pamięci, bo limit został przekroczony |
| `lua_heap_failed` | ile przydziałów Lua zostało odrzuconych, bo PSRAM nie miał bloku, choć limit na to pozwalał; strona Przegląd pokazuje „Brak PSRAM dla Lua (odmowy: N, szczyt: X KB, wolne PSRAM: Y KB)” |
| `file_buffer_no_memory` | ile razy nie udało się przydzielić bufora pliku na jedną operację: budowany plik CLU, np. CONFIG.JSON albo DIAGNOSTIC_PACK.JSON (w dzienniku jest wtedy `... was not written`), blok kopiowania w konsoli na porcie 24; powyżej 0 strona Przegląd pokazuje błąd „Brak pamięci na plik” (licznik do 65535) |
| `frame_no_memory` | ile ramek odrzucono albo nie wysłano, bo nie udało się przydzielić ich bufora (branego tylko na czas obsługi ramki): odebrana ramka UDP, odpowiedź `resp:`, `execute` do innego CLU (licznik do 65535); pierwsza z serii i powrót do normy są zapisywane w dzienniku raz; strona Przegląd pokazuje błąd „Brak pamięci na ramkę” |
| `remote_too_long` | ile razy `execute` do innego CLU nie wyszło, bo nie mieściło się w ramce UDP |
| `udp_send_failed` | datagramy UDP Grentona (odpowiedzi, raporty, wywołania zdalne do innego CLU), których gniazdo od startu nie przyjęło (błąd `sendto`, np. errno 12 ENOMEM, gdy Wi-Fi nie miało pamięci nadawczej); pierwszy błąd serii jest zapisywany z errno i wolną pamięcią wewnętrzną, koniec serii raz; strona Przegląd pokazuje ostrzeżenie „Nie wysłano ramek UDP” |
| `client_reports_dropped` | raporty klientów (`clientRegister`) niewysłane: dłuższe niż `cfg::kGrentonClientReportMaxBytes` (16 KB) albo bez pamięci; CLU nie ma takiego limitu; strona Przegląd pokazuje ostrzeżenie |
| `client_reports_cloud` | zmienione raporty klientów MQTT (`SYSTEM:mqttRegister`) od otwarcia maszyny Lua; CLU wysyła je do chmury Grentona, której openClu nie emuluje (A-21), więc nie trafiają nigdzie; strona Przegląd pokazuje informację |
| `key_store_failed` | `true`, gdy ostatnie `req_start_ftp` nie zapisało klucza projektu w NVS; tak jak CLU openClu mimo to uruchamia TFTP i odpowiada `resp:OK`, ale po restarcie wróciłby poprzedni klucz; strona Przegląd pokazuje błąd |
| `storage_save_failed` | `true`, dopóki ostatni zapis pliku Storage użytkownika jest nieudany; openClu ponawia po `cfg::kGrentonStorageRetryMs`; strona Przegląd pokazuje błąd |
| `storage_load_failed` | `true` w tym uruchomieniu, gdy plik Storage użytkownika istniał, ale nie dało się go odczytać przy starcie (uszkodzony, krótki, brak pamięci): pola zaczynają puste, a nieczytelny plik zostaje jako `/user-storage.bad` (tylko ostatni); strona Przegląd pokazuje błąd |
| `storage_save_blocked` | `true`, gdy nieczytelnego pliku Storage nie dało się też odłożyć na bok: zapisy Storage czekają do końca tego uruchomienia, żeby nie zastąpić jedynej kopii; strona Przegląd o tym informuje |
| `key_derived` | `true`, dopóki używany Secret Key jest kluczem zastępczym wyliczonym z adresu MAC, stałych fabrycznych i losowego ziarna urządzenia zapisanego w NVS (zapisane ustawienia nieczytelne albo zapisany klucz niepoprawny); strona Przegląd prosi o wpisanie klucza w Ustawieniach i w Object Managerze |
| `key_seed_volatile` | `true`, gdy ziarna klucza zastępczego nie udało się zapisać, więc po restarcie klucz będzie inny |
| `object_settings_failed` | `true`, gdy `a:\SETTINGS.USR` nie został w pełni odtworzony przy ostatnim starcie skryptów albo jego ostatni zapis się nie udał; do pierwszego udanego zapisu; strona Przegląd pokazuje błąd |
| `frames_not_opened` | ramki, których od startu nie otworzył żaden klucz (np. Object Manager z innym projektem), licznik do 65535; przy `frames_rejected` powyżej 0 strona Przegląd pokazuje ostrzeżenie |
| `frames_rejected` | otwarte ramki, których od startu zabrania faza klucza (faza fabryczna), licznik do 65535 |
| `frames_refused_from` | adres IPv4 nadawcy ostatniej ramki policzonej w `frames_not_opened` albo `frames_rejected`; `""`, gdy żadnej nie było |
| `req_queue_full` | odpowiedzi `req:` utracone od startu, bo wszystkie `cfg::kGrentonDeferredReqMax` (32) miejsca odroczonych odpowiedzi były zajęte; `lua_req` pokazuje wtedy „kolejka odpowiedzi pełna”; strona Przegląd pokazuje ostrzeżenie |
| `smartpanel_input_dropped` | dotknięcia ekranu SmartPanel (naciśnięcie, gest, obecność dotyku) utracone od startu, bo kolejka wejściowa zadania emulacji była pełna; puszczenie przycisku jest zachowywane i wysyłane ponownie w następnym obiegu zadania ekranu, więc jest liczone tylko przy pełnej liście ponowień; strona Przegląd pokazuje ostrzeżenie |
| `smartpanel_key_undelivered` | naciśnięcia przycisków SmartPanelu, których od startu nie dało się dostarczyć (brak otwartej maszyny Lua albo brak `PANEL_BUTTON` o tym numerze w skrypcie); każde pokazuje też czerwoną ramkę błędu na widoku SmartPanel (własny dodatek, [odstepstwa.md](odstepstwa.md)); strona Przegląd pokazuje ostrzeżenie |
| `smartpanel_key_handler_errors` | procedury Lua zdarzeń `PANEL_BUTTON`, które od startu skończyły się błędem Lua albo nie mogły wystartować (brak wolnej korutyny); każda pokazuje też czerwoną ramkę błędu; strona Przegląd pokazuje ostrzeżenie |
| `smartpanel_key_remote_failed` | wywołania zdalne do innego CLU (`CLUx:execute`, zdalna metoda obiektu, także poza korutyną) z procedur `PANEL_BUTTON`, których od startu nie dało się wysłać (brak sieci, błąd wysyłania UDP) albo które nie dostały odpowiedzi w czasie sesji zdalnej; wynik w Lua jest taki jak w CLU; każde pokazuje też czerwoną ramkę błędu; strona Przegląd pokazuje ostrzeżenie |
| `smartpanel_therm_ids_refused` | obiekty strony termostatu SmartPanelu, których `Object_X_Id` nie daje wywołania (puste, ponad 23 znaki albo „CLU” bez „->”) albo których `Object_X_Id` zostało odrzucone, bo nie wskazuje termostatu; od ostatniego wczytania skryptów; w dzienniku raz na obiekt, z powodem; strona Przegląd pokazuje ostrzeżenie |
| `smartpanel_therm_req_dropped` | żądania strony termostatu odrzucone od ostatniego wczytania skryptów, bo bufor 15 żądań był pełny (w CLU „BUFFER IS OVERFLOWING”); strona Przegląd pokazuje ostrzeżenie |
| `tree_names` | liczba elementów modułów nazwanych z komentarzy `-- NAME_IO` wczytanego `om.lua` (F-45) |
| `value_ports_no_data` | liczba liczbowych portów wejściowych (AnalogIN modułu `ANALOG_DIN`, czujniki 1-Wire), dla których żadne źródło danych nie podało wartości od zbudowania listy modułów albo których źródło przekroczyło czas lub zgubiło czujnik. Opis pod tabelą |
| `value_ports` | pierwsze 16 (`cfg::kGrentonValueIssuesMax`) z tych portów: `{"sn", "type", "port", "state": "no_data"}`; strona Przegląd pokazuje ostrzeżenie „Brak danych na portach pomiarowych” i znacznik „Porty pomiarowe” |
| `tree_name_issues` | nazwy pominięte: błędny wiersz `-- NAME_IO`, symbol z dwiema różnymi nazwami, pełna tablica (128); strona Przegląd pokazuje ostrzeżenie |
| `port_input_overflow` | liczba zdarzeń wejściowych z wtyczek odrzuconych z powodu pełnej kolejki portów ([clu-plugins.md](clu-plugins.md)) |
| `port_updates_lost` | zmiany wyjść portów (wartości DOUT/AOUT, stany DIN, bajty Inertion) utracone, bo kolejka zmian czekających na zajętą blokadę portów (`cfg::kGrentonPendingUpdatesMax`, 16) była pełna; powyżej 0 strona Przegląd ostrzega „Utracone zmiany wyjść modułów” |
| `port_updates_deferred` | ile razy blokada portów była zajęta, a zmiany poczekały do następnego obiegu zadania emulacji (zostały wtedy zastosowane, nic nie przepadło) |
| `identity` | czynna tożsamość w Object Managerze: `"clu"` (CLU_ZWAVE_2 z modułami TF-Bus) albo `"gate-modbus"` (CLU_GATE_MODBUS: bez listy modułów, kanały Modbus nie działają); ustawienie `clu_identity` zaczyna działać po restarcie, który wywołuje jego zmiana; `"gate-alarm"` w obrazie bramki alarmowej (CLU_GATE_ALARM, od 1.20.0; tożsamość stała, bez ustawienia `clu_identity`) |
| `limit_overflow` | `null` albo `{"kind","max","name","count"}`: pierwszy obiekt odrzucony przy wczytaniu skryptów z powodu limitu płytki. Opis pod tabelą |
| `pool_full` | liczba (0–255) wywołań `OBJECT:new` z ostatniego wczytania skryptów, które zwróciły `nil`, bo pula 64 obiektów klasy wirtualnej (Timer, Calendar, Scheduler, Thermostat/MultiFanACThermostat, PIDcontroller, Push, SunriseSunsetCalendar, PresenceSensor, EventScheduler, Statistics/StatisticsPulse) była pełna – tak jak w CLU (R-1, F-75) |
| `freedraw_overflow` | `true`, gdy w pamięci graficznej FreeDraw przepełniła się lista poleceń rysowania (`kDrawCmdCapacity = 512`); strona Przegląd pokazuje ostrzeżenie |
| `lua_req` | powód ostatniego odrzuconego `req:`; pusty, gdy ostatnie się udało |
| `lua_stubs` | (1.22.0) objects of the loaded Lua scripts without an openClu plugin (stubs); 0 while no scripts run; fault `clu.stubObjects` |
| `lua_missing_modules` | (1.22.0) module objects of the loaded Lua scripts whose module is not on the module list; 0 while no scripts run; fault `clu.modulesMissing` |
| `phase` | `off`, `factory` albo `project` |
| `sn`, `ip` | numer seryjny i adres, którymi CLU się przedstawia |
| `ip_mode` | bieżący tryb adresu z ustawień: `clu` albo `static` (strona Przegląd pokazuje „CLU – DHCP”, „CLU – adres z OM” albo „Stały”) |
| `om_ip_addr` | adres IP nadany przez OM (pusty, gdy go nie ma) |
| `clu_ip` | adres z `OBJECT:new(0, ip, …)` w om.lua (pusty, gdy go nie ma) |
| `ip_mismatch` | `true`, gdy adres z om.lua różni się od adresu openClu; `false`, gdy openClu nie ma jeszcze adresu (`0.0.0.0`) |
| `ip_mismatch_reason` | kod rozbieżności: 0 = brak, 1 = przekroczony czas po `req_set_clu_ip`, 2 = przekroczony czas bez adresu z sieci |
| `om_ip_result` | wynik ostatniego `req_set_clu_ip`: 0 = przyjęty, 1 = pominięty (tryb `static`), 2 = brak dzierżawy, 3 = zły adres, 4 = błąd zapisu, 5 = adres nieprzypisany (adres zajęty, odrzucony albo nieprzypisany w ciągu 4 s; zostaje stary adres, nic nie jest zapisywane), 255 = jeszcze nie było żądania |
| `om_req_ip` | adres IPv4 żądany przez Object Managera w ostatnim `req_set_clu_ip` |
| `om_ip_pending` | `true`, gdy openClu czeka na potwierdzenie nowego adresu z sieci |
| `telnet_level` | bieżący poziom logowania telnetu (0 = OFF, 1–4 = ERROR/WARNING/INFO/DEBUG) |
| `telnet_listen` | `true`, gdy port 23 nasłuchuje |
| `telnet_client` | `true`, gdy klient jest podłączony |
| `telnet_dropped` | suma wpisów odrzuconych przez kolejkę i połączeń zerwanych po przekroczeniu czasu |
| `telnet_shell_listen` | `true`, gdy port 24 (konsola serwisowa) nasłuchuje |
| `telnet_shell_client` | `true`, gdy klient jest podłączony do portu 24 |
| `telnet_shell_credentials` | `true`, gdy `SECRET_TELNET_SHELL_LOGIN` i `SECRET_TELNET_SHELL_PASSWORD` są ustawione w `src/app/grenton_secrets.h`; `false` = każde logowanie na porcie 24 jest odrzucane |
| `clu_log_bytes` | rozmiar pliku `a:\LOG.TXT` w bajtach (0 = brak pliku) |

**`loop`.** Wartość `null` przed pierwszym oknem. Pola:

- `window_ms` (około 10000), `passes`, `passes_per_s`,
- `sleep_avg_ms` – średnie opóźnienie wybrane przez pętlę,
- `sleep_cause` – co zdecydowało o większości obiegów: `"max"` (maksimum 100 ms), `"discovery"`,
  `"refresh_modules"`, `"module_outputs"` (termin wyjścia DOUT), `"aout_ramp"` (rampa AnalogOUT),
  `"gate_modbus"`, `"tftp"`, `"refresh_config"`; `sleep_cause_passes` – liczba tych obiegów,
- `early_wakes` – oczekiwania zakończone co najmniej 2 ms wcześniej, bo gniazdo obudziło pętlę,
- `more_waiting` – obiegi bez oczekiwania, bo w kolejce były kolejne datagramy,
- `top_step` i `top_step_us` – krok, który zajął najwięcej czasu (bez snu),
- `steps_us` – mikrosekundy na krok: `configs`, `devices`, `discovery`, `set_clu_ip`, `tftp_socket`, `drain`,
  `config_json`, `telnet`, `watchdog_log`, `port_io`, `gate`, `lua_panel`, `client_reports`, `persist`,
  `tftp_tick`, `logs`, `publish`, `sleep`.

**`value_ports_no_data`.** Napięcie zasilania jest stałym odczytem i nigdy się nie liczy. AnalogIN7 modułu
`ANALOG_DIN` bez źródła ma stałe 24,0 V (A-4) i też się nie liczy. Nie liczy się także port, którego źródło jest
wstrzymane (wejście MQTT z „Wstrzymaj”). Pola nie ma, gdy blokada obrazu stanu jest zajęta.

**`limit_overflow`.** Odrzucone `OBJECT:new` zwraca `nil`, tak jak przy pełnej puli klasy (F-75). `kind` to
`object_slots` (miejsca na obiekty płytki, `board.limits`), `max` to limit, `name` to pierwszy odrzucony obiekt
(jego argument z nazwą), `count` to liczba obiektów odrzuconych w tym wczytaniu. Limity modułów i czujników
odrzucają zamiast tego listę modułów (`PUT /api/clu/devices`, `TooManyModules`).

### Silnik projektu (`/api/status` → `clu.script`)

Projekt wykonuje silnik Lua. Ten sam obiekt jest polem `script` w `/health/ready`. Od 1.36.0 obiekt ma tylko pola
silnika Lua: liczniki i lista anomalii silnika statycznego zniknęły razem z obrazem LITE.

```json
{"engine": "lua", "loaded": true, "emergency": false, "ready": true, "load_error": "none",
 "objects": {"used": 66, "max": 400}}
```

| Klucz | Znaczenie |
|---|---|
| `engine` | zawsze `lua` |
| `loaded` | równe `lua_loaded`: działają skrypty albo skrypt awaryjny CLU |
| `emergency` | równe `lua_emergency` |
| `ready` | ramki `req:` dostają odpowiedź: OnInit się wykonał, a w trybie awaryjnym minęło ponad 3000 ms od jego startu (F-43) |
| `load_error` | `none`; `no_files`; `no_interpreter` (interpretera nie dało się utworzyć przy starcie, nic się nie wczyta); w trybie awaryjnym jego przyczyna `read_error`, `no_project` (od 1.36.1), `load_error` albo `gate_modbus_float` (jak `lua_emergency_cause`); `emergency_failed` (projekt się nie wczytał i skrypt awaryjny też nie wystartował) |
| `objects` | `used`: obiekty zadeklarowane w działających skryptach; `max`: miejsca na obiekty płytki (`object_slots`) |

## Urządzenie (`/api/status` → `device`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `hostname` | string | nazwa hosta openClu z ustawień |
| `version` | string | wersja firmware, np. `"1.9.0"` |
| `build_time` | string | data i czas kompilacji, np. `"2026-11-15 06:57 +0100"` |
| `git` | string | skrót rewizji git, np. `"c81b6ef-dirty"`; `"nogit"` – brak informacji git |
| `uptime_s` | uint | czas od uruchomienia w sekundach (licznik monotoniczny, nie data) |
| `reset_reason` | string | przyczyna ostatniego restartu. Opis pod tabelą |
| `safe_mode` | object | stopniowe wyłączanie części po serii awarii w tym uruchomieniu (sekcja niżej); `safe_mode.active` = coś zostało pominięte po powtarzających się awariach |
| `ota_pending` | bool | `true` – zainstalowana aktualizacja czeka na potwierdzenie poprawnej pracy |
| `config_from_nvs` | bool | `true` – ustawienia wczytano z NVS; `false` – użyto wartości domyślnych (strona tego nie czyta) |
| `config_unreadable` | bool | zapisany rekord istnieje, ale nie dało się go użyć (uszkodzony albo z nowszego firmware). Opis pod tabelą |
| `storage_mounted` | bool | partycja LittleFS jest zamontowana; `false` – nie ma plików Grentona, plików wtyczek ani wartości Storage (`/health/ready`: `storage` degraded); strona Przegląd pokazuje błąd |
| `storage_fault` | string | dlaczego magazyn nie jest zamontowany. Opis pod tabelą |
| `fs_open_failures` | number | istniejące pliki, których od startu nie dało się otworzyć (czytniki zapisanych plików magazynu Grentona) |
| `fs_fd_exhausted` | number | te z nich, które nie otworzyły się przez pełną tablicę deskryptorów plików (EMFILE/ENFILE); pierwszy taki przypadek zapisuje raz w dzienniku tablicę deskryptorów VFS; powyżej 0 strona Przegląd pokazuje błąd |
| `fs_open_errno` | number | errno ostatniego nieudanego otwarcia (0: nie było) |
| `prev_log_lines` | number | linie dziennika poprzedniego uruchomienia zachowane przez restart programowy i odtworzone przy tym starcie jako linie `previous boot:` (dziennik, `/api/logs`); 0 po włączeniu zasilania, błędzie krytycznym albo resecie watchdoga |
| `prev_log_reason` | string albo null | przyczyna restartu, który zapisał te linie: `user`, `ota`, `settings`, `heap_low`, `ota_rollback`, `board_function`, `lua_script`, `telnet`, `net_uplink`, `identity`, `lua_panic`, `flash_io` (od 2.0.1), `crash_retry`, `wifi_lost` (w openClu wyłączona); null, gdy linii nie ma |

**`reset_reason`.** Przykłady:

- `"power-on"`, `"task watchdog (ui/ui_render)"`, `"restart: user"`,
- `"restart: lua_script"` – wczytanie skryptu się nie udało, `MAIN.LUA` dostał nazwę `BAD_M.LUA` (D-39),
- `"restart: telnet"` – polecenie `reset` albo `killme` na porcie 24,
- `"restart: net_uplink"` – zmiana `net_uplink` albo `ap_mode`,
- `"restart: identity"` – zmiana `clu_identity`,
- `"restart: lua_panic"` – błąd Lua poza wywołaniem chronionym,
- `"restart: flash_io"` – wywołanie flash przekazane zadaniu `flash_io` nie skończyło się w 2 s (KC868-A8, od 2.0.1),
- `"other watchdog (restart user/after_handlers)"` – reset awaryjny w trakcie planowanego restartu. W nawiasie
  jest przyczyna tego restartu, a po niej `in_handlers` (procedury zamykania ESP-IDF jeszcze nie skończyły) albo
  `after_handlers` (skończyły, reset przyszedł podczas restartu układu). Dopisek `/display_stopped` oznacza, że
  procedura zamykania ekranu zatrzymała wcześniej panel RGB.

**`config_unreadable`.** openClu działa wtedy z wartościami domyślnymi w pamięci RAM i sam nigdy nie nadpisuje
rekordu, dopóki użytkownik nie zapisze ustawień (formularz WWW, ekran, konsola na porcie 24, kasowanie
ustawień). Zmiany z Lua i OM zostają w tym czasie w RAM. Secret Key jest wyliczany z adresu MAC i stałych
fabrycznych. Strona Status prosi o zapisanie ustawień.

**`storage_fault`.** Wartości: `none` (zamontowany), `no_memory`, `invalid_state` (już zamontowany albo
zaszyfrowany), `not_found` (brak partycji albo partycja poza pamięcią flash), `kept_data` (montowanie nie udało
się na partycji z danymi littlefs – nowszy format albo błąd wewnętrzny; partycja nie jest formatowana, pliki
zostają), `read_failed` (nie dało się odczytać pamięci flash, żeby to sprawdzić), `format_failed` (pustej albo
uszkodzonej partycji nie dało się sformatować), `other`. Formatowana jest tylko pusta albo uszkodzona partycja
(bez nazwy littlefs w blokach 0 i 1). Strona Status podaje przyczynę.

### Wyłączanie części po serii awarii (`/api/status` → `device.safe_mode`)

Nadzorca ustala zadanie odpowiedzialne za każdą awarię (nazwa z watchdoga zadań albo zadanie z nowego zrzutu
pamięci), liczy awarie każdej części w pamięci RTC i przy starcie decyduje, co w tym uruchomieniu pominąć
(`platform/lib/core/crash_escalation`, progi `cfg::kCrash*`; także [stack-audit.md](stack-audit.md)). Liczniki
kasuje nowy firmware, przycisk reset, włączenie zasilania i 10 minut stabilnej pracy po starcie. Decyzja
bieżącego uruchomienia obowiązuje do następnego restartu.

```json
{"active": true, "level": "limited", "disabled": ["clu"], "web": "full", "net": "normal",
 "settings": "stored", "culprit_task": "clu", "culprit": "clu", "crash_streak": 2, "sw_restart_streak": 0,
 "crash_by": {"clu": 2, "plugins": 0, "ui": 0, "web": 0, "net": 0, "boot": 0, "unknown": 0},
 "restarts_refused": 0, "restart_refused_reason": "", "retry_in_s": 1740}
```

| Pole | Typ | Znaczenie |
|---|---|---|
| `active` | bool | w tym uruchomieniu coś zostało pominięte (`level` inne niż `normal`) |
| `level` | string | `normal`, `limited` (część wyłączona), `rescue` (tryb ratunkowy: 8 awarii z rzędu albo 6 restartów z powodu błędu z rzędu; emulacja CLU, wtyczki i ekran wyłączone, `web` = `minimal`, `net` = `factory_ap`, firmware odmawia własnych restartów) |
| `disabled` | string[] | części nieuruchomione: `clu` (2 awarie albo błędy krytyczne Lua z rzędu), `plugins` (wtyczki i MQTT, 2), `ui` (ekran: 2 własne awarie albo dowolne 4 z rzędu) |
| `web` | string | `full`; `minimal` (2 awarie serwera WWW); `off` (4 awarie: bez serwera WWW, `net` = `ap_only`). Opis pod tabelą |
| `net` | string | `normal`; `factory_ap` (2 awarie sieci: zapisane ustawienia sieci – nazwa hosta, Wi-Fi, adresy, `net_uplink`, `ap_mode` – są pomijane, działają wartości domyślne firmware, a punkt dostępowy startuje od razu); `ap_only` (przy `web` = `off`: bez Ethernetu i bez klienta Wi-Fi, tylko punkt dostępowy) |
| `settings` | string | `stored`; `defaults` (2 awarie głównego zadania podczas startu: ustawienia z wartości domyślnych firmware, NVS nie jest czytany i zostaje bez zmian; zapis w tym stanie zapisuje wartości domyślne ze zmianą) |
| `culprit_task` | string | zadanie wskazane dla ostatniej awarii (`""` = brak albo nieznane) |
| `culprit` | string | jego część: `clu`, `plugins`, `ui`, `web`, `net`, `boot`, `unknown`; po restarcie z powodu błędu `clu` (błąd krytyczny Lua) albo `unknown` (brak pamięci wewnętrznej); `""` = poprzednie uruchomienie nie skończyło się liczoną awarią |
| `crash_streak` | uint | awarie (błąd krytyczny, watchdog) z rzędu |
| `sw_restart_streak` | uint | restarty z powodu błędu z rzędu (`restart: heap_low`, `restart: lua_panic`) |
| `crash_by` | object | awarie i restarty z powodu błędu dla każdej części, liczone teraz (kasowane po stabilnej pracy) |
| `restarts_refused` | uint | restarty odrzucone w trybie ratunkowym od startu (odrzucony restart z braku pamięci powtarza się przy każdym sprawdzeniu pamięci) |
| `restart_refused_reason` | string | przyczyna ostatniego odrzuconego restartu (`""` = nie było) |
| `retry_in_s` | uint | pełne sekundy do samoczynnego restartu (przyczyna `crash_retry`), którym urządzenie ponawia próbę uruchomienia pominiętych części: po 30 min stabilnej pracy na każdym poziomie, także w trybie ratunkowym; 0 = nie jest planowany. Strona Status pokazuje „Ponowna próba za N min” |

**`web` = `minimal`.** Działają tylko `/api/status`, `/health/live`, `/health/ready`, `/api/logs`,
`/api/coredump`, `/api/ota`, `/api/reboot`, `/api/auth`, `/api/setup`, `/api/login`, `/api/logout` i pliki
strony. Pozostałe trasy API odpowiadają 404.

## Faults (`/api/status` → `faults`, `faults_more`; `GET /api/faults/catalog`, from 1.21.0)

The firmware evaluates every fault of the catalogue once per second in the app loop (`docs/architektura.md`,
„Fault model (1.21.0)”) and keeps one snapshot; `/api/status`, `/health/ready` and the overview page read it.
An instance is code + source. Both `/api/status` members are always present: empty arrays before the first
evaluation pass or when the copy got no memory.

`faults[]` – the active instances, in catalogue order, at most `fault_instances` per code and `fault_entries` in
total (board limits, `board_spec.h`):

| Field | Type | Meaning |
|---|---|---|
| `code` | string | fault code `<area>.<name>` (catalogue) |
| `source` | string | what the instance belongs to (e.g. `eth`, a task name, a limit key, a check id, the storage fault name), at most 23 characters |
| `severity` | string | catalogue severity: `critical`, `error` or `warning` |
| `since` | uint | uptime [s] of the first evaluation pass that saw this instance in its current occurrence |

`faults_more[]` – codes with instances the limits left out: `code` (string), `count` (uint, instances of the last
pass not listed in `faults`).

Areas listed in `faults[]` from 1.21.0: `sys`, `storage`, `net`, `portal`, `display`, `board`; from 1.22.0 also
`clu` (every code of the CLU emulation; the overview builds its CLU items only from these entries, and the screen's
Grenton tab and the OLED service screen show the count of the `clu` and `gate` instances plus their `faults_more`
counts), and the plugin areas `plugin`, `mqtt`, `onewire`, `rs485` and `modbus` (the overview builds its plugin
items only from these entries; sources: the binding `<sn>:<port>`, `GPIO<n>`, expander, bus or channel id, a 1-Wire
ROM or MQTT topic, cut to 23 bytes; `rs485.noReply` = the timeouts of the bus rose within the last 5 s,
`rs485.txErrors` = its last error is younger than 600 s, an older error stays an information item of the page;
`plugin.bindingInvalid` instances beyond the list are its `faults_more` count), and the areas `tfbus` (one code
per anomaly of `tfbus.anomalies`, source `tfbus`; `not_started` is `tfbus.notStarted`, a status block without
memory is `tfbus.statusNoMemory`) and `gate` (`gate.modbusNoRs485` source `rs485-1`, `gate.modbusServerNoMemory`
source `clu`, `gate.floatEmergency` source the object's Lua name, the `gate.alarm*` codes source `gate_alarm` from
the `gate_alarm` section). From 1.22.0 every area is in `faults[]` and the overview builds every fault item only
from it; `tfbus.anomalies` and the `gate_alarm` section stay for the module card and the Alarm page.

`GET /api/faults/catalog` (open read, no login): `{"catalog":[{code, text, severity, source, selectable}]}` – every
code of this image's catalogue (board features; portal codes only in an image with the startupPortal
registration), in catalogue order. `text` is the Polish ASCII text (at most 40 characters) the page shows as the
item title; `source` is the source kind (`subsystem`, `device`, `channel`, ...); `selectable` is `false` for codes
that cannot be chosen for notifications (`sys.noAdminPassword`). The full table is in `docs/architektura.md`.

## Fault notifier (`/api/notify*`, `/api/status` → `notifyWarnings`, from 1.23.0)

The shared espPlatform notifier (`platform/docs/contract.md` §31, `sms-alerts.md`): generic MQTT contract (topic
`<prefix>/notify`, no recovery messages, no HTTPS channel), catalogue = the image fault catalogue above, one
allowed-hours window per severity (from 1.26.0; four before), one recipient for every message (from 1.26.0), length budget shown. Every board (feature `notify`
off, operator 2026-11-25): there none of these routes, keys or files exists. Settings file `/notify_settings.json`,
state file `/notify_state.json`; log size, faults per message and delivery queue are the board limits
`notify_log_entries` (100), `notify_faults_max` (20) and `notify_outbox` (16).

- `GET /api/notify` (open read): `{"page":{…},"settings":{…},` then the state members (`path`, `warnings`, `today`,
  `queue`, `log`), shapes per §31; `503` before the first notifier pass. `page` as openClu sends it (1.26.0):
  `{"windows":1,"budget":true,"recipientRequired":false,"logEntries":100,"channels":false,"keys":{"enabled":
  "notifyEnabled","prefix":"notifyPrefix","name":"notifyName","dailyCap":"notifyDailyCap","segments":
  "notifySegments","severities":"notifySeverities","codes":"notifyCodes","awaitAnswer":"notifyAwaitAnswer","recipient":"notifyRecipient"},
  "routes":{"status":"/api/notify","catalog":"/api/notify/catalog","settings":"/api/notify/settings","test":
  "/api/notify/test"}}` (no `check` route: no HTTPS channels). A private build (from 1.32.2) adds
  `"mqttFormat":"notifyMqttFormat"` to `keys` and `"mqttFormats":[["generic","Ogólny (<prefix>/notify)"],["zte",
  "zteBridge (<prefix>/sms/send)"]]` to `page`, and `notifyMqttFormat` to `settings`; a public build has none of
  them.
- Update from 1.24.0/1.25.0: a stored severity keeps its first window (windows 2-4 dropped), and `notifyRecipient`
  becomes the first non-empty valid severity recipient in the order critical, error, warning; the next save writes
  the new form.
- `GET /api/notify/catalog` (open read): `{"catalog":[{code, text, source, severity, chosen, enabled, defaultEnabled,
  selectable}]}` (`defaultEnabled` from 1.27.0). The settings save sends in `notifyCodes` only codes that differ from
  their catalogue default (`{}` resets all); the route accepts a body sized for every selectable code changed.
- `POST /api/notify/settings` (login): a patch of the keys `notifyEnabled` (bool), `notifyPrefix` (1-47 characters
  `A-Z a-z 0-9 / _ -`, "" = `openclu`), `notifyName` (1-20, default `openClu`), `notifyDailyCap` (0-100),
  `notifySegments` (1-5), `notifySeverities` (`critical`/`error`/`warning` objects `{enabled, window, gatherS,
  repeatS, dailyCap}`, `window` `"HH:MM-HH:MM"`), `notifyCodes` (changed codes `{enabled, severity}`),
  `notifyAwaitAnswer` (bool), `notifyRecipient` (string, "" or 1-32 characters `a-z 0-9 _ -`; the recipient of
  every severity and the test, from 1.26.0), `notifyMqttFormat` (from 1.28.0, only in a private build from 1.32.2:
  `generic` = `<prefix>/notify`, `zte` = zteBridge order `{to, text, ref}` on `<prefix>/sms/send` with the answer on
  `<prefix>/sms/sent`, which needs a `notifyRecipient`; default `generic`, also for settings stored before 1.28.0; a
  public build refuses the key as unknown, ignores a stored value with one log line `/notify_settings.json:
  stored notifyMqttFormat refused, default in use` and always sends `generic`);
  `200 {ok, message}`, `400` with `field` and a Polish `error` text, `503` file unread or lock busy, `500` write
  failed. From 1.32.3 (espPlatform 0.52.0) a save stored while a notifier lock stayed busy answers `200` with the
  message „Zapisano ustawienia powiadomień; zaczną działać po ponownym uruchomieniu urządzenia.”
- `POST /api/notify/test` (login) `{}` (from 1.26.0; the message goes to `notifyRecipient`, "" allowed): `200 {"ok":true,
  "message":"Wysłano powiadomienie: Test openClu: powiadomienia dzialaja, 14:05","id":"<log entry id>"}` queued
  (the page follows the log entry `id`), `400` recipient, cap or not
  configured, `409` clock not set, `503` busy. From 1.32.3 (espPlatform 0.52.0) the notifier task claims the request
  before it queues the test: a request not claimed within 1 s (`cfg::kNotifyTestWaitMs`) is dropped with `503` and
  never sent; a claimed one waits another second for its answer, and a new test request gets `503` until it ends.
- `/api/status` → `notifyWarnings` (uint): number of notifier warnings now (badge of the notifications page); a
  warning is a health warning only, never a fault: `/health/ready` adds the check `notify` (false with warnings) and
  `notify_warnings` (the warning items), and a ready verdict becomes `degraded` with the reason
  `notify: ostrzezenia powiadomien (<n>)`; a critical or degraded verdict keeps its reason.

## Sieć (`/api/status` → `net`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `uplink` | string | łącze: `"wifi_sta"`, `"eth"`; `"none"`, dopóki nie jest wybrane (`net_uplink` równe `auto` czeka do 5 s na Ethernet) |
| `uplink_up` | bool | łącze ma adres (płytki z Wi-Fi: klient jest połączony) |
| `service_mode` | bool | przy starcie włączył się tryb serwisowy `ap_mode` = `service` (ustawienia fabryczne, brak adresu z Ethernetu po 60 s); strona Przegląd pokazuje „Tryb serwisowy sieci” |
| `links` | array | jeden wpis na każde łącze płytki. Opis pod tabelą |
| `mode` | string | tryb sieci: `"off"` – Wi-Fi wyłączone; `"connecting"` – próba połączenia jako klient (przy łączu Ethernet: Ethernet bez adresu IP); `"sta"` – połączono jako klient; `"ap"` – punkt dostępowy (także z próbą połączenia klienta w tle); `"eth"` – łącze Ethernet z adresem IP. Płytka z łączem Ethernet (`board.net.uplinks` = `["eth"]`) nigdy nie zgłasza `"sta"`; jej `ssid` to `""`, a `rssi` to 0 |
| `ssid` | string | nazwa sieci klienta albo nazwa punktu dostępowego; puste przy `"off"` |
| `ip` | string | adres IP klienta (tryb `"sta"`) albo adres punktu dostępowego; pusty przy `"off"` i `"connecting"` |
| `mac` | string | adres MAC interfejsu Wi-Fi, np. `"A4:CB:8F:C0:15:A8"` |
| `rssi` | int | poziom sygnału klienta w dBm; 0 przy `"off"`, `"connecting"` i `"ap"` |
| `ap_active` | bool | punkt dostępowy działa (niezależnie od trybu klienta; strona tego nie czyta) |
| `ap_clients` | uint | liczba urządzeń podłączonych do punktu dostępowego; 0, gdy nie działa |
| `connected_for_s` | uint | czas od ostatniego połączenia z siecią w sekundach; 0, gdy nie połączono |
| `ip_config_error` | uint | kod błędu zastosowania adresu IP (`WiFi.config()`): 0 = brak błędu, 1 = błąd konfiguracji, 2 = nieprawidłowy adres |
| `power_save` | bool | oszczędzanie energii modemu Wi-Fi: true tylko wtedy, gdy ekran jest wygaszony, a punkt dostępowy konfiguracji nie działa; false przy wyłączonym Wi-Fi |
| `console_bind` | string | powiązanie adresu ustawione z konsoli na porcie 24 (`ipconfig`), ważne do restartu: `"none"` – obowiązują zapisane ustawienia; `"unbound"` – `ipconfig unbind` (także gdy `dhcp` czeka na dzierżawę albo trwa sonda ARP); `"static"` – `ipconfig staticip`; `"dhcp"` / `"dhcpnoauto"` – `ipconfig dhcp` z adresem zastępczym albo bez; `"none"` przy wyłączonym Wi-Fi |
| `sockets` | object | użycie gniazd lwIP. Opis pod tabelą |

**`links[]`.** Wpis ma postać `{link, state, has_ip, ip, mac, rssi, speed_mbps, full_duplex, clients, fault}`,
a dla Ethernetu także `link_downs`, `leases`, `phy_unstable`. Płytki z Wi-Fi mają wpisy `wifi_sta` i `wifi_ap`,
płytki z Ethernetem wpis `eth`.

- `link`: `"wifi_sta"`, `"wifi_ap"` albo `"eth"`.
- `state`: `"unused"` (Wi-Fi wyłączone, sterownik Ethernetu jeszcze nie wystartował), `"down"` (klient bez sieci,
  punkt dostępowy wyłączony, Ethernet bez kabla albo bez łącza PHY, albo sterownik Ethernetu nie wystartował),
  `"connecting"`, `"no_ip"` (połączone bez adresu: DHCP nie odpowiada), `"up"`.
- `rssi` tylko dla klienta Wi-Fi, w dBm. `speed_mbps` (10 albo 100) i `full_duplex` tylko dla Ethernetu
  z łączem.
- `ip` i `mac` łącza (Ethernet ma własny adres MAC). Ustawienia › Sieć pokazują `mac` każdego łącza jako „Adres
  MAC (…)”; punkt dostępowy tylko wtedy, gdy działa z innym adresem MAC niż klient.
- `clients`: urządzenia podłączone do punktu dostępowego (w innych wpisach 0).
- `fault`: `"none"` albo `"phy_not_found"` (Ethernet: sterownik nie wystartował, układ PHY nie odpowiada na
  MDIO; strona Przegląd pokazuje „Ethernet: brak układu PHY”).
- `link_downs` i `leases`: utraty łącza PHY i dzierżawy DHCP otrzymane od startu. Są liczone przy każdym
  zdarzeniu, więc widać niestabilne łącze. Po pierwszej utracie strona dopisuje w wierszu Ethernetu „zaniki
  łącza: N · dzierżawy DHCP: M”.
- `phy_unstable`: true, gdy w ciągu 60 s wystąpiły 3 utraty łącza przy sygnale na kablu i rosnącym liczniku
  błędów symboli PHY. Zdarza się to na KC868-A8 po resecie przez linię EN (wgranie przez USB albo przycisk RST).
  Wartość zostaje do następnego startu. Strona Status pokazuje „Ethernet: łącze niestabilne – wyłącz i włącz
  zasilanie płyty”; pomaga tylko wyłączenie zasilania ([boards/kc868_a8.md](boards/kc868_a8.md)).

Gdy łączem jest Ethernet z adresem, pola `net.ip`, `mask`, `gw`, `dns1`, `dns2` i `mac` dotyczą interfejsu
Ethernet.

**`sockets`.** Limit gniazd lwIP to `CONFIG_LWIP_MAX_SOCKETS` = 48; budżet opisuje I-21 w
[odstepstwa.md](odstepstwa.md). Pola:

- `used` – gniazda zajęte teraz, `max` – limit lwIP,
- `tftp_borrow` – true, gdy okno TFTP trzyma gniazdo pożyczone od serwera WWW (klienci WWW są wtedy ograniczeni
  do 5 na płytkach ESP32-S3 i do 2 na KC868-A8),
- `services` – tablica `{name, used, max, failures}` w tej kolejności:

| `name` | Zawartość | `max` |
|---|---|---|
| `http` | nasłuch, sterowanie, klienci | 8 (7 w czasie okna TFTP) na ESP32-S3; 5 (4) na KC868-A8 |
| `clu_udp` | UDP Grentona | |
| `tftp` | tylko w czasie okna TFTP | |
| `telnet_log` | port 23, tylko przy włączonym logowaniu | |
| `telnet_shell` | port 24 | |
| `mqtt` | klient MQTT | |
| `clu_tcp` | port 2001: nasłuch, klienci, łącze QoS | 31 na ESP32-S3, 3 na KC868-A8 |
| `modbus_tcp` | obiekty Modbus TCP bramki: nasłuchy i połączenia ModbusServer, połączenia ModbusClient | 4 |

`failures` to nieudane od startu próby uzyskania gniazda przez usługę. Dla `modbus_tcp` licznik obejmuje też port
ModbusServer, którego nie dało się otworzyć (np. zajęty), i klienta czekającego bez wolnego gniazda. Powyżej 0
strona Przegląd pokazuje „Brak wolnego gniazda sieciowego”.

## Czas (`/api/status` → `time`)

Obiekt to wspólny stan zegara platformy espPlatform. Platforma ma też trasę `POST /api/time/sync` (natychmiastowa
synchronizacja z serwerem NTP: bez ciała, z logowaniem; 200 `{"ok": true}` po przyjęciu żądania, 409 bez adresu
w sieci). openClu tej trasy nie rejestruje i odpowiada na nią 404: strefę czasową i serwer NTP ustawia projekt OM,
a strona openClu nie ma karty czasu. Synchronizację widać po zmianie `last_sync_epoch`.

| Pole | Typ | Znaczenie |
|---|---|---|
| `synced` | bool | `true` – zegar systemowy ma poprawny czas (≥ 2023-11-14; z SNTP, z zegara RTC płytki albo z `SetDateTime`) |
| `local` | string | bieżący czas lokalny, np. `"2026-10-10 07:03:55"` (format `%Y-%m-%d %H:%M:%S`); pola nie ma, gdy `synced` to `false` |
| `source` | string | ostatnie źródło, które ustawiło zegar: `"none"` (jeszcze nie ustawiony), `"rtc"` (zegar RTC płytki przy starcie, funkcja `rtc`, A-110), `"ntp"` (synchronizacja SNTP), `"set"` (`SetDateTime` z CLU), `"kept"` (zegar był poprawny już przy starcie bez odtwarzania z RTC – ESP-IDF zachował go przez restart programowy) |
| `epoch` | number | czas Unix teraz; 0, gdy `synced` to `false` |
| `last_sync_epoch` | number | czas Unix ostatniej odpowiedzi SNTP od startu; 0 = jeszcze nie było |

## Zasilanie (`/api/status` → `power`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `state` | string | bieżący stan zasilania: `"active"` – ekran włączony, `"screen_off"` – ekran wygaszony, `"deep_sleep"` – głęboki sen (krótko przed restartem) |
| `next_transition_s` | uint \| null | czas do następnej zmiany stanu w sekundach (zaokrąglony w górę); `null` – zmiana nie jest planowana (usypianie wstrzymane albo głęboki sen wyłączony) |
| `inhibit` | uint | maska blokad usypiania: bit 0 = OTA w toku, bit 1 = blokada ekranu (np. test dotyku), bit 2 = blokada zewnętrzna (API), bit 3 = weryfikacja OTA (`deep_sleep` wstrzymany), bit 4 = emulacja CLU (`deep_sleep` wstrzymany) |
| `backlight_external` | bool | `true` – podświetleniem steruje kanał `backlight` wtyczki ESP32 (czyli CLU), a nie polityka zasilania |
| `wake_cause` | string | przyczyna ostatniego przebudzenia: `"power-on/reset"` – włączenie zasilania albo zewnętrzny reset, `"touch"` – dotyk ekranu (wybudzenie z głębokiego snu), `"timer"` – zegar, `"other"` – inne źródło, `"?"` – wartość spoza listy (błąd firmware) |
| `cpu_mhz` | uint | częstotliwość zegara procesora w tej chwili w MHz: przy włączonym ekranie wartość ustawienia `cpu_clock` (domyślnie `auto`); w trybie `auto` (ustawienie `auto` albo wygaszony ekran na płytce z ekranem) 80 albo 240 |
| `light_sleep` | bool | od 2.0.0, tylko płytki z polem ustawień `light_sleep`: automatyczny light sleep jest włączony |
| `light_sleep_refused` | bool | od 2.0.0, jak wyżej: ustawienie `light_sleep` jest włączone, a płytka go odmówiła |
| `cpu_mode` | string | obowiązujący tryb zegara procesora: `"80"`, `"160"`, `"240"`, `"auto"`; `"?"`, gdy stanu nie dało się odczytać. Przy włączonym ekranie wynika z ustawienia `cpu_clock`, przy wygaszonym to oszczędniejsze z dwóch: ustawienie albo `auto` |

### `POST /api/power` 🔒

Ciało: `{"action": "screen_off" | "wake" | "deep_sleep"}`. Odpowiedź: `{"result": "<wynik>"}`.

| Wartość `result` | Znaczenie |
|---|---|
| `"accepted"` | żądanie przyjęte; zmiana stanu następuje od razu |
| `"already"` | openClu jest już w żądanym stanie |
| `"inhibited"` | zmiana wstrzymana przez czynną blokadę (patrz `power.inhibit`) |
| `"invalid"` | akcja niedozwolona w bieżącym stanie (np. żądanie po wejściu w głęboki sen) |

`deep_sleep` na płytce bez funkcji głębokiego snu (np. `esp32s3-devkit-n16r8`) daje `409` z `field: "action"`
i tekstem „Głęboki sen jest niedostępny na tej płytce”. Ustawienia głębokiego snu są tam nadal przyjmowane.

## Pamięć (`/api/status` → `memory`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `internal_free` | uint | wolna pamięć wewnętrzna (SRAM) teraz [B] |
| `internal_min` | uint | najmniejsza wolna pamięć wewnętrzna od startu [B] |
| `internal_largest` | uint | największy wolny ciągły blok SRAM [B]. Nadzorca mierzy go co `cfg::kHeapBlockCheckPeriodMs` (5 s), a nie przy każdym zapytaniu; ta sama wartość jest w `/api/memory` i `/health/ready` |
| `internal_min_free` | uint | to samo co `internal_min`, pod nazwą wspólną z `/api/memory` i `/health/ready` [B] |
| `internal_min_by_hwtest` | bool | `true`, gdy od startu działał krok pamięci wewnętrznej testu sprzętu: `internal_min` pokazuje wtedy test, nie oprogramowanie, a licznika SDK nie da się wyzerować (2.0.3) |
| `internal_free_limit` / `internal_largest_limit` | uint | progi z opisu płytki (`heap_min_free_internal`, `heap_min_block_internal`) [B]; wartość poniżej któregokolwiek przez `cfg::kHeapCheckPeriodMs` to stan `heap_low` (wpis w dzienniku `internal memory low` / `back to normal` przy każdej zmianie stanu, restart po 5 min) |
| `stack_limit` | uint | `stack_min_free` z opisu płytki (512 B na każdej płytce): zadanie z mniejszym wolnym stosem ma `stack_low` (wpis `task X stack low` raz na zmianę stanu) |
| `heap_low` | bool | stan braku pamięci wewnętrznej (to samo co `diag.heap_low`) |
| `stack_low` | bool | którekolwiek zadanie z `tasks[]` ma `stack_low` |
| `psram_free` | uint | wolna pamięć PSRAM teraz [B] |
| `psram_total` | uint | rozmiar sterty PSRAM [B] (na ESP32-S3 mniejszy niż układ, bo część zajmuje kopia kodu XIP; na KC868-A8 z modułem N16R2 prawie cały układ 2 MB) |
| `psram_largest` | uint | największy wolny blok PSRAM teraz [B] |
| `psram_low` | bool | wolnego PSRAM jest mniej niż `psram_low_threshold` (`cfg::kPsramLowFreeBytes`); strona Przegląd pokazuje „Mało wolnej pamięci PSRAM”, a ekran liczy to jako problem emulacji CLU |
| `psram_low_threshold` | uint | próg `psram_low` [B] (256 KB) |

Klucze są takie same na każdej płytce. Płytka bez PSRAM (`board.features.psram` równe false; od 1.36.0 żadna)
wysyła `psram_free`, `psram_total`, `psram_largest` równe 0 i `psram_low` równe false; strona Przegląd pokazuje
„PSRAM: brak (płytka)”. `/api/memory` stosuje tę samą regułę (obiekt `psram` z zerami i bez bloków).

## Partycja z grafiką (`/api/status` → `assets`)

Wynik sprawdzenia partycji flash `assets` (D-47: czcionki OLED w wysokiej rozdzielczości i obrazy JPEG wyglądów
SmartPanelu są czytane z niej bezpośrednio, bez kopiowania do PSRAM). Jest ustawiany przy starcie i ponownie po
wgraniu (`POST /api/ota/assets`). Każdy stan inny niż `ok` daje na stronie Przegląd ostrzeżenie „Brak czcionek
i skórek SmartPanela”; openClu działa wtedy z czcionką OLED w niskiej rozdzielczości i jednolitym tłem. Na płytce
bez funkcji `assets` (bez partycji) całego obiektu `assets` nie ma. Czcionki w wysokiej rozdzielczości są
wymagane (stan `incomplete` przy ich braku) tylko na płytce ze SmartPanelem.

| Pole | Typ | Znaczenie |
|---|---|---|
| `state` | string | `ok`, `no_partition` (tablica partycji bez `assets`), `map_failed`, `invalid` (brak obrazu albo inny obraz; także po nieudanym wgraniu), `damaged` (wpisy ze złą sumą CRC, nieużywane), `incomplete` (brak czcionki w wysokiej rozdzielczości albo inny jej rozmiar), `updating` (wgrywanie zapisuje partycję, nic z niej nie jest używane), `not_checked` |
| `error` | string | wynik sprawdzenia obrazu: `ok`, `too_small`, `bad_magic` (np. partycja niewgrana, skasowana do 0xFF, albo przerwane wgrywanie), `bad_version`, `bad_count`, `bad_header`, `bad_image_size`, `bad_table_crc`, `bad_entry`, `bad_entry_crc` (tylko po odrzuconym wgraniu; przy starcie zgłaszane jako `damaged`), `too_large`, `size_mismatch` (kontrole przy wgrywaniu) |
| `version` / `version_expected` | uint | wersja formatu znaleziona w obrazie (0 bez zgodnego znacznika) i wersja oczekiwana przez firmware |
| `checksum` | string | identyfikator treści używanego obrazu: CRC32 jego tablicy wpisów jako 8 małych cyfr szesnastkowych (u32 pod przesunięciem 16 w `assets.bin`, obejmuje CRC każdego wpisu); pusty, gdy żaden obraz nie jest używany. `flash.py --ota` porównuje go z zestawem plików |
| `fonts` | uint | używane rozmiary czcionek w wysokiej rozdzielczości (0–3) |
| `skins` | uint | używalne obrazy wyglądów |
| `bad_entries` | uint | wpisy ze złą sumą CRC |
| `first_bad` | string | nazwa pierwszego złego, brakującego albo odrzuconego wpisu (np. `font/hires2`); pusta, gdy nie ma |

## Tło wyglądu SmartPanelu (`/api/status` → `skin_bg`)

Stan wczytywania tła wyglądu SmartPanelu. Obraz jest kopiowany z partycji `assets`, sprawdzany z sumą CRC
i dekodowany. Nieudana próba jest ponawiana co 2 s, najwyżej 3 próby na jedno żądanie wyglądu. Nieudane tło nie
jest pokazywane; ekran zostaje z czarnym tłem. Strona Status pokazuje „Tło skórki SmartPanela nie wczytało się”,
gdy próby się skończyły, i „Ponowne wczytywanie tła skórki” w trakcie ponawiania.

Na płytce bez funkcji SmartPanel nie ma `skin_bg` ani kluczy `clu`: `smartpanel_input_dropped`,
`smartpanel_key_undelivered`, `smartpanel_key_handler_errors`, `smartpanel_key_remote_failed`,
`smartpanel_therm_ids_refused` i `smartpanel_therm_req_dropped`. Strona traktuje brak klucza jako brak SmartPanelu
i nie pokazuje żadnego z tych wpisów.

| Pole | Typ | Znaczenie |
|---|---|---|
| `skin` | string | identyfikator żądanego wyglądu; pusty na ekranie serwisowym (tło nie jest żądane) |
| `ready` | bool | tło tego żądania jest wczytane i pokazane |
| `failed` | bool | próby dla tego żądania się skończyły (kolejnych nie będzie do ponownego wybrania wyglądu) |
| `attempts` | uint | liczba prób wczytania dla tego żądania (0 przed pierwszą) |
| `error` | string | przyczyna ostatniej nieudanej próby: `none`, `no_memory` (PSRAM na tło, dekoder albo kopię JPEG), `read_failed` (nieudany odczyt flash albo kopia niezgodna z CRC wpisu), `decode_failed` (dekoder JPEG odrzucił obraz albo jego rozmiar nie jest 800 × 480) |

## Strona pamięci (`GET /api/memory`)

Tylko odczyt, bez logowania (jak `/api/status`). Strona WWW „Pamięć” odpytuje tę trasę co 5 s, gdy jest
otwarta. Bloki pochodzą z rejestru pamięci firmware. Rejestr obejmuje:

- każdy nazwany, długo żyjący przydział (`psram::allocate` z właścicielem, widoczny do zwolnienia),
- stałe bufory zgłaszane przez właściciela (bufory klatki i pośrednie LCD, pierścień dziennika),
- pulę LVGL (`lvgl pool`: bajty zarezerwowane, szczyt i limit),
- stertę Lua i tablice obiektów Lua (publikowane przez ich zadanie raz na sekundę).

„Nieprzypisane” to zajęta część sterty, której nie obejmuje żaden wiersz (SDK, Wi-Fi/lwIP, krótko żyjące i małe
bloki). Wartość nigdy nie jest ujemna.

| Pole | Typ | Znaczenie |
|---|---|---|
| `sram`, `psram` | object | po jednej stercie: pamięć wewnętrzna (`MALLOC_CAP_INTERNAL`) i PSRAM (`MALLOC_CAP_SPIRAM`) |
| `….total` / `free` / `largest` / `min_free` | uint | rozmiar sterty, wolne teraz, największy wolny blok, najmniej wolnego od startu [B] |
| `….used` | uint | `total − free` [B] |
| `….listed` | uint | suma `blocks[].bytes` [B] |
| `….unattributed` | uint | `used − listed`; 0, gdy lista obejmuje więcej [B] |
| `….blocks[]` | array | wiersze tej pamięci, od największego (równe rozmiary według nazwy) |
| `….blocks[].name` / `owner` | string | nazwa bloku i moduł-właściciel (jego znacznik w dzienniku, np. `clu`, `mqtt`, `plugins` dla tablic obiektów Lua, `bsp`, `ui`) |
| `….blocks[].bytes` / `count` | uint | bajty i liczba bloków albo obiektów (0 dla użycia sterty bez bloków) |
| `….blocks[].item_bytes` | uint, opcjonalne | rozmiar jednego obiektu, gdy wszystkie bloki wiersza są równe (liczba × rozmiar) |
| `….blocks[].max_count` | uint, opcjonalne | największa liczba obiektów w tablicy obiektów |
| `….blocks[].peak` / `limit` | uint, opcjonalne | szczyt i limit sterty z budżetem (`lua heap`, `lvgl pool`) [B] |
| `psram.internal_min_by_hwtest` | bool | to samo co `internal_min_by_hwtest` w `/api/status` `memory`; pole sekcji produktu, która stoi w obiekcie `psram` (2.0.3) |
| `psram.lvgl` | object, opcjonalne | własna pula PSRAM biblioteki LVGL (rezerwowana przy starcie, powiększana kawałkami); nie ma jej, gdy ekran nie działa, i na płytce bez ekranu |
| `psram.lvgl.total` / `used` / `peak` / `free_biggest` | uint | rozmiar puli z dodanymi kawałkami, bajty zajęte, szczyt od startu, największy wolny blok [B] |
| `psram.lvgl.frag_pct` | uint | fragmentacja wolnego miejsca, `100 − 100 × free_biggest / free` [%] |
| `psram.lvgl.chunks` / `max_chunks` | uint | kawałki dodane dotąd / dozwolone (`cfg::kLvglPoolMaxChunks`) |
| `psram.lvgl.at_limit` / `chunk_failed` | bool | wolne miejsce spadło poniżej progu przy wszystkich dodanych kawałkach / przydział kawałka się nie udał (pula już nie rośnie) |
| `psram.xip` | object | kod i stałe obrazu; przy wykonywaniu z PSRAM (XIP) oba są kopiowane do PSRAM przy starcie, poza stertą |
| `psram.xip.text_bytes` / `rodata_bytes` | uint | sekcje `.flash.text` i `.flash.rodata` (zakresy linkera `_instruction_reserved_*`, `_rodata_reserved_*`) [B] |
| `psram.xip.text_in_psram` / `rodata_in_psram` | bool | `CONFIG_SPIRAM_FETCH_INSTRUCTIONS` / `CONFIG_SPIRAM_RODATA` |
| `psram.xip.text_pages` / `rodata_pages` / `page_bytes` / `bytes` | uint | strony 64 KB zajęte przez każdą sekcję (0, gdy nie jest kopiowana), rozmiar strony, wszystkie strony w bajtach |
| `psram.xip.assets_moved_bytes` | uint | bajty czcionek i wyglądów czytanych z partycji `assets` zamiast z rodata (suma rozmiarów wpisów; 0, gdy obraz nie jest używany albo płytka nie ma funkcji `assets`) |
| `psram.xip.rodata_pages_before` / `rodata_pages_saved` / `saved_bytes` | uint | strony, które rodata zajęłaby z tymi danymi w środku, strony zaoszczędzone (`before − rodata_pages`) i odpowiadający im PSRAM [B] (D-47) |
| `flash.chip_bytes` | uint | rozmiar układu flash [B] (brak, gdy odczyt się nie udał) |
| `flash.partitions[]` | array | w kolejności tablicy partycji: `label`, `type` (`app`, `data`, …), `subtype` (`ota_0`, `nvs`, `spiffs`, … albo `0x..`), `offset`, `size` |
| `flash.partitions[].running` | bool | tylko partycje aplikacji: obraz działający teraz |
| `flash.partitions[].image_bytes` | uint, opcjonalne | partycje aplikacji: długość obrazu z jego nagłówka (czytana raz na uruchomienie; brak dla pustej partycji) |
| `flash.partitions[].fs_used` / `fs_total` / `fs_age_s` | uint, opcjonalne | zamontowana partycja LittleFS [B]. `fs_used` pochodzi z ostatniego przejścia po systemie plików, a `fs_age_s` to jego wiek w sekundach. Odpowiedź sama nie przechodzi po systemie plików: robi to pętla aplikacji, gdy odpowiedź o to poprosiła, a wynik ma co najmniej 30 s (`cfg::kFsUsageMaxAgeMs`). Karta dopisuje „stan sprzed N s” |
| `flash.partitions[].assets_used` | uint, opcjonalne | partycja `assets`: rozmiar przyjętego obrazu z grafiką; 0, gdy go nie ma [B] |
| `flash.assets` | object, opcjonalne | wynik sprawdzenia partycji `assets` (D-47): `state`, `error` (jak `assets` w `/api/status`), `partition_size`, `image_bytes`, `data_bytes`, `entries`, `bad_entries`, `fonts` (używane rozmiary w wysokiej rozdzielczości, z 3), `skins`; brak na płytce bez funkcji `assets` |
| `flash.nvs` | object, opcjonalne | domyślny NVS: `used_entries`, `free_entries`, `total_entries`, `namespaces` (brak, gdy `nvs_get_stats` się nie udało) |
| `registry.ready` / `in_psram` | bool | tablice rejestru są przydzielone / są w PSRAM |
| `registry.tracked` | uint | bloki śledzone teraz |
| `registry.dropped` / `missed` | uint | aktualizacje utracone od startu przez pełną tablicę / przez przekroczony czas blokady; te bajty trafiają do `unattributed`, a strona pokazuje uwagę. Wiersz odrzucany przy każdym odświeżeniu jest liczony raz, dopóki znów się nie zmieści |
| `registry.rows_left_out` | uint | wiersze pominięte teraz w pełnej tablicy wierszy (najwyżej 16; odrzucone albo usunięte przy ostatniej aktualizacji); strona pokazuje je w uwadze |
| `objects.bytes` | uint | stan obiektów skryptu Grentona: komórki cech i teksty, listy zdarzeń i tablice obiektów (obiekty wartości, termostaty itd.), z ostatniej publikacji pamięci (raz na sekundę) [B] |
| `objects.internal_bytes` | uint | część bloków obiektów, która trafiła do pamięci wewnętrznej (0, gdy PSRAM przyjął każdy blok) [B] |
| `stacks[]` | array | stosy zadań firmware (`ui`, `net`, `clu`, `logcon`, `cluplug`, `cluio`, `httpd`, `loopTask`, `mqtt_task`); tylko zadania, które ma firmware tej płytki, więc bez wiersza `ui` na płytce bez ekranu; karta „Stosy zadań” |
| `stacks[].name` / `bytes` | string / uint | nazwa zadania i skonfigurowany rozmiar stosu [B] |
| `stacks[].running` | bool | zadanie istnieje (`mqtt_task` tylko przy skonfigurowanym MQTT) |
| `stacks[].psram` | bool | stos jest w PSRAM (`clu`, `httpd`, `cluio`, `cluplug`, `logcon`); `false` = pamięć wewnętrzna |
| `stacks[].min_free` | uint | najmniej wolnego stosu od startu zadania [B] (0, gdy nie działa) |
| `stacks[].stack_free` / `stack_low` | uint / bool | `min_free` pod nazwą z `tasks[]` w `/api/status` oraz to, czy jest poniżej `stack_limit` płytki (karta pokazuje wtedy liczbę kolorem ostrzeżenia z dopiskiem „poniżej progu”); zawsze `false`, gdy `running` to false |
| `internal_free`, `internal_min_free`, `internal_largest`, `internal_free_limit`, `internal_largest_limit`, `stack_limit`, `heap_low`, `stack_low` | – | na głównym poziomie: te same klucze i znaczenie co w `memory` w `/api/status` |
| `boot_steps[]` | array | pamięć zajęta przy starcie: jeden wiersz na krok startu, w kolejności zakończenia kroków, tylko pierwszy pomiar każdego kroku; karta „Pamięć zajęta przy starcie”. Liczby dotyczą całej sterty wewnętrznej, więc zadanie, które przydziela pamięć w czasie kroku innego zadania, powiększa ten krok |
| `boot_steps[].name` / `owner` | string | nazwa kroku i znacznik modułu-właściciela. Lista pod tabelą |
| `boot_steps[].bytes` | int | pamięć wewnętrzna zajęta przez krok: wolne przed − wolne po [B]; ujemna, gdy krok zwolnił więcej, niż zajął |
| `boot_steps[].free_after` | uint | wolna pamięć wewnętrzna zaraz po kroku [B] |
| `boot_steps[].largest_after` | uint | największy wolny blok wewnętrzny zaraz po kroku [B] |
| `boot_steps_dropped` | uint | kroki utracone przez pełną tablicę (40 wierszy) albo przekroczony czas blokady |
| `web_replies[]` | array | każda trasa, która odpowiedziała od startu, w kolejności rejestracji: `method`, `uri` (zarejestrowana ścieżka, `/*` dla plików strony) i `peak`. Opis pod tabelą |

**`boot_steps[].name`.** Kroki: `log ring`, `supervisor`, `log console`, `settings`, `power and board`,
`littlefs`, `network start`, `web server`, `ethernet driver`, `cluplug task`, `cluio task`, `plugin files`,
`esp32 plugin`, `pcf857x plugin`, `mqtt plugin`, `1-wire plugin`, `rs485 and modbus`, `mqtt state`,
`mqtt client`, `class catalogue`, `task`, `workspace`, `file store`, `module list`, `tree names`, `lua state`,
`storage`, `scripts`, `sockets`. Właściciele: `app`, `net`, `cluplug`, `cluio`, `mqtt`, `clu`.

**`web_replies[].peak`.** Największy spadek wolnej pamięci wewnętrznej w czasie jednego zapytania tej trasy [B]:
wolne na początku zapytania minus najniższa wartość zmierzona przed każdym wysłanym fragmentem i po nim, po
każdej zapisanej sekcji i na końcu. Obejmuje to, co lwIP jeszcze trzyma z wysłanych danych. Trasy bez zapytań są
pomijane.

Błąd: 503 `{"error": "Brak pamięci na odpowiedź"}`, gdy nie da się przydzielić bloku roboczego.

### `GET /api/memory/heap?from=<adres>`

Tylko odczyt, bez logowania. Zwraca jedną stronę zajętych bloków sterty wewnętrznej
(`MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT`) o adresach od `from` wzwyż (liczba dziesiętna; 0 albo brak = od
początku): 128 najniższych adresów (`cfg::kHeapPageBlocks`) z jednego przejścia po stercie pod jej blokadą (kilka
ms). Dwa pełne przejścia, przed sesją MQTT i po niej, pokazują bloki, które sesja zostawiła przydzielone. Na
liście są też bufor strony samego przejścia i bloki samego zapytania (bufor fragmentu, dokument sekcji, bufory
lwIP).

```json
{"from": 0, "blocks": [[1073421320, 96], [1073421424, 32]], "bytes": 199720, "next": 1073421425}
```

| Pole | Typ | Znaczenie |
|---|---|---|
| `from` | uint | adres z zapytania |
| `blocks[]` | array | `[adres, rozmiar]` każdego zajętego bloku od `from` wzwyż, w kolejności adresów; rozmiar taki, jaki podaje przejście po stercie [B] |
| `bytes` | uint | suma rozmiarów wszystkich zajętych bloków od `from` wzwyż, także spoza tej strony [B] |
| `next` | uint | `from` następnej strony (adres o jeden większy od ostatniego na liście); 0 na ostatniej stronie |

Błąd: 503 `{"error": "Brak pamięci na odpowiedź"}`, gdy nie da się przydzielić bufora strony (1 KB).

## Sprzęt (`/api/status` → `hw`)

Klucza części, której płytka nie ma, w odpowiedzi nie ma (brak nie oznacza awarii): `i2c` i `i2c_errors` bez
magistrali I2C płytki, `expander`, `display` i `ui` bez ekranu, `touch` i `touch_id` bez dotyku. Na
ESP32-S3-DevKitC-1 `hw` to `{"chip_rev": …, "devices": []}`. `expander` zależy od ekspandera płytki
(`has_expander`), nie od ekranu. Strona pokazuje tylko obecne klucze.

| Pole | Typ | Znaczenie |
|---|---|---|
| `i2c` | bool | magistrala I2C płytki działa |
| `expander` | bool | ekspander portów CH422G odpowiada na I2C (stan bieżący: wraca do `true`, gdy ponowna próba po nieudanym starcie się powiedzie) |
| `display` | bool | sterownik ekranu jest zainicjowany |
| `touch` | bool | panel dotykowy GT911 jest zainicjowany (`false`, gdy 3 albo więcej odczytów z rzędu się nie udały) |
| `ui` | bool | zadanie `ui` działa |
| `ui_memory_low` | bool | tylko z ekranem: pula LVGL ekranu nie mogła urosnąć (ostatni przydział kawałka się nie udał, ponawiany co 10 s) albo wszystkie kawałki są zajęte poniżej progu; nowy widok ekranu może się nie zbudować. Strona Status ostrzega „Brak pamięci na ekran” |
| `i2c_errors` | uint | liczba błędów magistrali I2C od startu |
| `rtc` | bool | tylko na płytce z funkcją `rtc`: zegar RTC płytki (PCF85063; DS3231 na KC868-A2v3) odpowiedział przy ostatnim dostępie (odczyt przy starcie, potem każdy zapis po SNTP albo `SetDateTime`); działający układ bez poprawnego czasu też daje `true` |
| `rtc_time_valid` | bool | tylko z funkcją `rtc`: zegar RTC ma poprawny czas (odtworzony przy starcie albo zapisany po SNTP / `SetDateTime`); `false` przy `rtc` równym true to ostrzeżenie na stronie Przegląd, nie awaria |
| `touch_id` | string | identyfikator produktu GT911, np. `"911"` (tylko gdy `touch` to `true`; strona tego nie czyta) |
| `chip_rev` | uint | rewizja układu z `esp_chip_info`: główna × 100 + poboczna (np. `2` = v0.2) |
| `devices[]` | array | `{"id","title","ok"}`: urządzenia I2C z opisu płytki (`ok` równe false – brak sterownika), a po nich układy, które płytka ma. Lista pod tabelą |

Układy w `devices[]`:

- `ch422g` „Ekspander CH422G” (gdy płytka ma ekspander),
- `gt911` „Dotyk GT911” (dotyk),
- `lcd` „Ekran RGB 800×480” (ekran),
- `pcf85063` „Zegar RTC PCF85063” albo `ds3231` „Zegar RTC DS3231” (funkcja `rtc`, zależnie od układu płytki),
- `ssd1306` „Wyświetlacz OLED SSD1306” (funkcja `oled_service`, KC868-A2v3; `ok` równe false, gdy wyświetlacz
  nie odpowiedział przy starcie albo jego ostatnia transmisja się nie udała).

Na DevKitC lista jest pusta. `expander`, `display` i `touch` są wysyłane obok `devices[]`: strona czyta
`devices[]` dla listy układów, a `touch` dla ustawienia wybudzania ekranu.

## Płytka (`/api/status` → `board`)

```json
"board": {"id": "waveshare-s3-lcd43", "title": "Waveshare ESP32-S3-Touch-LCD-4.3", "variant": "n16r8",
  "chip": "esp32s3", "env": "waveshare-s3-lcd43-n16r8", "flash": {"build": 16777216, "chip": 16777216},
  "psram": {"build": 8388608, "found": 8388608}, "ota": true, "fs_bytes": 4063232,
  "features": ["display", "touch", "smartpanel", "assets", "deep_sleep", "backlight_channel", "wifi", "mqtt_tls",
               "onewire", "rs485", "modbus", "i2c_expander", "adc_value", "lua", "psram"],
  "identities": ["clu", "gate-modbus"], "cpu_clocks": ["80", "160", "240", "auto"], "module_set": {"fixed": false, "locked": false, "open": false},
  "fixed_outputs": "none",
  "net": {"uplinks": ["wifi"], "ap_modes": ["fallback", "off"]}, "devices": [], "checks": [],
  "limits": {"modules": {"max": 48, "used": 1}, "sensors": {"max": 160, "used": 0},
             "object_slots": {"max": 400, "used": 37, "peak": 37},
             "lua_heap": {"max": 2097152, "used": 180000, "peak": 210000},
             "coroutines": {"max": 256, "used": 2, "peak": 5}, "mqtt_channels": {"max": 16, "used": 0},
             "modbus_channels": {"max": 32, "used": 0}, "uart": {"max": 2, "used": 0},
             "onewire": {"max": 1, "used": 0}, "i2c": {"max": 1, "used": 0},
             "devices_json": {"max": 65536, "used": 120}}}
```

| Pole | Znaczenie |
|---|---|
| `id`, `title`, `variant`, `chip` | identyfikator i nazwa płytki z jej opisu, identyfikator wariantu modułu, rodzina układu (`esp32`, `esp32s3`, `esp32p4`) |
| `firmware` | klasa obrazu: `"full"` (emulacja CLU z silnikiem Lua), `"gatealarm"` (bramka alarmowa) albo `"tfbus"` (openClu jako jeden moduł TF-Bus, bez emulacji CLU) |
| `env` | środowisko PlatformIO, w którym zbudowano obraz (`OPENCLU_ENV`, np. `"waveshare-s3-lcd43-n16r8"`) |
| `flash.build` / `flash.chip` | rozmiar pamięci flash wariantu / fizyczna pamięć flash znaleziona w układzie [B] (0 = nie odczytano) |
| `psram.build` / `psram.found` | PSRAM wariantu / PSRAM znaleziony [B] (0, jeśli PSRAM nie zainicjował się przy starcie) |
| `ota`, `fs_bytes` | wariant ma partycje OTA; rozmiar jego partycji LittleFS [B] |
| `features` | nazwy włączonych funkcji płytki. Lista pod tabelą |
| `tfbus_modules` | tylko obraz modułu TF-Bus: typy modułów TF-Bus, które płytka oferuje jako wartości `tfbus_module`, w kolejności `io_din8`, `din_mini`, `smartpanel` (Waveshare RS485-CAN: `["din_mini"]`, Waveshare POE-ETH-8DI-8DO: `["io_din8"]`) |
| `identities` | tożsamości, które płytka może przyjąć: `["clu"]`, a na płytce z funkcjami `rs485` i `modbus` także `"gate-modbus"`; `[]` w obrazie modułu TF-Bus; `["gate-alarm"]` w obrazie bramki alarmowej (od 1.20.0) |
| `cpu_clocks` | wartości ustawienia `cpu_clock`, które płytka przyjmuje (od 2.0.2): `["80","160","240","auto"]`; na płytce, której sterownik Ethernet RMII trzyma stale maksymalną częstotliwość szyny APB (KC868-A8), bez `"auto"`. Strona ustawień pokazuje tylko te wartości |
| `module_set.fixed`, `locked`, `open` | zestaw modułów z opisu płytki. Opis pod tabelą |
| `fixed_outputs` | co przełączają stałe wyjścia płytki (od 1.35.0): `"relay"` – przekaźniki (KC868-A8, KC868-A2v3; strona pisze „Przekaźnik K1”), `"transistor"` – klucze tranzystorowe obciążeń prądu stałego (Waveshare ESP32-S3-POE-ETH-8DI-8DO; strona pisze „Wyjście DO1”), `"none"` – płytka bez stałych wyjść |
| `net.uplinks`, `net.ap_modes` | dozwolone wartości `net_uplink` i `ap_mode`: płytki z Ethernetem (KC868-A8, KC868-A2v3, Waveshare ESP32-S3-POE-ETH-8DI-8DO) mają `["eth"]` i `["service"]` (bez funkcji `wifi` tryb `service` to tryb serwisowy bez punktu dostępowego), pozostałe `["wifi"]` i `["fallback","off"]` |
| `devices[]` | urządzenia I2C z opisu płytki `{"id","title","state"}`; `state` to stan wtyczki PCF857x (`ok`, `no_ack`, `pin_conflict`, `addr_conflict`, `off`), a na płytce bez funkcji `i2c_expander` wartość `"no_driver"` |
| `checks[]` | wyniki kontroli przy starcie `{"id","level","suggest_env"}`; puste przy pełnej zgodności. Opis pod tabelą |
| `limits` | każdy limit jako `{"max","used"}`, a dla `object_slots`, `lua_heap` i `coroutines` także `peak` (najwięcej od startu). Opis pod tabelą |

**`features`.** Nazwy włączonych funkcji płytki, między innymi:

- `lua` – silnik Lua, `psram` – PSRAM, `clu` – emulacja CLU (obrazy pełny i bramki alarmowej), `tfbus_slave` – openClu jako
  jeden moduł TF-Bus, `mqtt` – sesja z brokerem MQTT (z `clu` wtyczka MQTT; w obrazie modułu TF-Bus od 1.23.0
  tylko dla powiadomień),
- `mqtt_channels` – nazwa pochodna, nie pole `kFeatures` (od 1.23.0): kanały MQTT, lustro i temperatury (`mqtt` z
  `clu`, bez `gate_alarm`); strona pokazuje według niej pola kanałów w grupie MQTT ustawień,
- `rtc` – zegar RTC na płytce (Waveshare ESP32-S3-RS485-CAN, Waveshare ESP32-S3-POE-ETH-8DI-8DO, KC868-A2v3),
- `ethernet`, `eth_spi` – Ethernet; `eth_spi` oznacza układ W5500 na SPI zamiast RMII (KC868-A2v3, Waveshare
  ESP32-S3-POE-ETH-8DI-8DO),
- `usb_console` – konsola dziennika na natywnym porcie USB zamiast UART0 (tylko KC868-A2v3),
- `oled_service` – serwisowy wyświetlacz OLED SSD1306 (tylko KC868-A2v3),
- `ws_push` – WebSocket stanu `GET /api/ws` (obrazy pełne i modułu TF-Bus),
- `gate_alarm` – obraz klasy GATE ALARM (zestaw obiektów GATE ALARM zamiast klas CLU; od 1.20.0 żadna płytka go
  nie ma).

Konsola na porcie 24 jest na każdej płytce.

**`module_set`.**

- `fixed` – lista modułów jest własnym zestawem płytki: nie można dodawać ani usuwać modułów, zmieniać typu ani
  numeru seryjnego.
- `locked` – nie można też zmieniać nazw, powiązań portów ani powiązanych czujników 1-Wire.
- `open` – po modułach stałych można dodać kolejne (stałych nadal nie da się usunąć ani zmienić ich typu
  i numeru).

Serwer odrzuca niedozwolone zapisy (błędy `FixedModules`, `FixedBinding`, `FixedSensor` w `/api/clu/devices`),
a strona pokazuje takie moduły tylko do odczytu. KC868-A8: `fixed` i `locked` równe true, `open` równe false.
KC868-A2v3 i Waveshare ESP32-S3-POE-ETH-8DI-8DO: wszystkie trzy równe true. Pozostałe płytki: wszystkie false.
Te same wartości zwraca `GET /api/clu/devices`.

**`checks[]`.** `chip_mismatch` (błąd), `flash_smaller_than_variant` (błąd; partycje poza układem – LittleFS,
zrzut pamięci – nie są montowane), `flash_larger_than_variant` (ostrzeżenie), `partition_beyond_flash` (błąd),
`psram_missing` (błąd: układ nie ma PSRAM, choć jego wariant go ma). `suggest_env` to środowisko tej samej
płytki, którego wariant pasuje do układu (rozmiar flash i obecność PSRAM), albo `null`.

**`limits`.** `modules` i `sensors` to moduły TF-Bus i czujniki 1-Wire z listy modułów. `object_slots` to obiekty
z ostatniego wczytania skryptów, `lua_heap` to alokator Lua, `coroutines` to zadania Lua. `mqtt_channels`
i `modbus_channels` to kanały wtyczek (Modbus: kanały z `/plugins/modbus.json`). Dla `uart`, `onewire` i `i2c`
`max` to największa liczba magistral danego rodzaju dla wtyczek, a `used` to magistrale skonfigurowane, włączone
albo nie (`uart` liczy też własny UART RS485 płytki, który na Waveshare zajmuje UART1). `devices_json` to rozmiar
JSON-u listy modułów [B].

## Zasoby płytki (`/api/status` → `board_resources`)

```json
"board_resources": {"rev": 3, "conflicts": [{"gpio": 6, "owners": ["esp32:gpio6", "onewire:ow1"]}],
  "warnings": [{"gpio": 3, "code": "strapping_input", "owner": "esp32:gpio3"}]}
```

- `conflicts` – piny, do których roszczą sobie prawo dwie zapisane konfiguracje (wpisane ręcznie albo
  przywrócone z kopii). Przy starcie obie tracą pin ([clu-plugins.md](clu-plugins.md)); strona Przegląd pokazuje
  błąd dla każdego pinu.
- `warnings` – `strapping_input` (pin startowy użyty jako wejście), `no_pull` (wejście bez wewnętrznego
  podciągania); strona Przegląd pokazuje je jako informację.
- `busy: true`, gdy którejś konfiguracji nie dało się odczytać.

## Zadania (`/api/status` → `tasks[]`)

Tablica obiektów: jeden wpis na każde zadanie FreeRTOS projektu oraz `httpd`.

| Pole | Typ | Znaczenie |
|---|---|---|
| `name` | string | nazwa zadania FreeRTOS, np. `"ui"`, `"net"`, `"clu"`, `"httpd"` |
| `core` | int \| string | numer rdzenia, do którego zadanie jest przypisane (0 albo 1); `"any"` – bez przypisania |
| `stack_free` | uint | wolny zapas stosu zadania [B] (minimum od startu), z kontroli stosów nadzorcy co `cfg::kHeapCheckPeriodMs` (5 s); `stack_low` tutaj, w `memory` i w `/health/ready` korzysta z tej samej liczby |
| `stack_low` | bool | `stack_free` poniżej `memory.stack_limit` płytki; strona Przegląd pokazuje ostrzeżenie „Mało wolnego stosu zadania”, a najmniejszy stos jest w „Pamięć” → „Najmniej stosu” |

## Diagnostyka systemu (`/api/status` → `diag`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `crash_streak` | uint | liczba kolejnych restartów awaryjnych; 0 = żadnego od ostatniego udanego uruchomienia |
| `heap_low` | bool | `true` – wolna pamięć wewnętrzna spadła poniżej progu bezpieczeństwa; strona Przegląd pokazuje ostrzeżenie |
| `prev` | object | tylko po restarcie awaryjnym (`reset_reason` zawiera `"watchdog"` albo `"panic"`): dane watchdoga z poprzedniego uruchomienia; może zawierać `task` (string), `stage` (string), `feed_age_ms` (uint) – dane winnego zadania – oraz `tasks[]` – stan wszystkich zadań |
| `log_lost` | uint | liczba wpisów dziennika utraconych od startu przez pełny bufor (strona tego nie czyta) |
| `log_uart_dropped` | uint | linie dziennika, których konsola nie wypisała od startu, bo pierścień dziennika nadpisał je, zanim bufor nadawczy 1 KB miał miejsce; na KC868-A2v3 (konsola na natywnym porcie USB) także linie pominięte, gdy nie był podłączony komputer. Linie zostają w dzienniku WWW, dopóki pierścień je trzyma (strona tego nie czyta) |
| `log_idf_raw` | uint | linie dziennika ESP-IDF zapisane od startu jako surowy tekst formatu (bez formatowania), bo zadanie logujące miało mniej niż 2560 B wolnego stosu; powyżej 0 strona Przegląd pokazuje ostrzeżenie |
| `reset_reason` | string | ta sama wartość co `device.reset_reason` (strona tego nie czyta) |
| `safe_mode` | bool | ta sama wartość co `device.safe_mode.active` (strona tego nie czyta) |
| `ota_pending` | bool | ta sama wartość co `device.ota_pending` (strona tego nie czyta) |

## Hasło administratora (`/api/status` → `auth`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `enabled` | bool | `true` – hasło administratora jest ustawione; `false` – hasła jeszcze nie ma: każda trasa API poza jego ustawieniem jest odrzucana, a strona pokazuje formularz „Ustaw hasło administratora” |

## Stan logowania (`GET /api/auth`)

Nie wymaga sesji i zawsze odpowiada `200`, także przed ustawieniem pierwszego hasła. Strona wywołuje tę trasę
przy starcie oraz po logowaniu, ustawieniu hasła, wylogowaniu i zmianie hasła.

| Pole | Typ | Znaczenie |
|---|---|---|
| `passwordSet` | bool | hasło administratora jest ustawione; `false` – openClu przyjmuje tylko `POST /api/setup` |
| `loggedIn` | bool | zapytanie ma ważne ciasteczko sesji; bez hasła zawsze `false` |
| `apSetup` | bool | tylko na płytce z Wi-Fi (od 1.17.0): `true`, gdy zapytanie przyszło przez punkt dostępowy konfiguracji, stacja Wi-Fi może być łączem, a łącze nie ma adresu albo trwa próba kreatora sieci; strona pokazuje wtedy kreator sieci |

## Serwer WWW: odrzucone odpowiedzi i obciążenie (`/api/status` → `web`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `json_overflow` | number | odpowiedzi odrzucone od startu, bo przy budowaniu ich dokumentu JSON zabrakło pamięci (brakowałoby pól); każde takie zapytanie dostało `500` `{"error":"za mało pamięci na odpowiedź"}` i wpis w dzienniku `http: json overflow (out of memory) in <uri> - 500`; powyżej 0 strona Przegląd pokazuje pozycję wymagającą uwagi |
| `json_nomem` | number | ciała zapytań odrzucone od startu, bo przy analizie ich JSON-u zabrakło pamięci; każde takie zapytanie dostało `503` `{"error":"brak pamięci na przetworzenie zapytania"}` i wpis `http: json parse out of memory in <uri> - 503`; powyżej 0 strona Przegląd pokazuje pozycję wymagającą uwagi |
| `auth_refused` | number | odmowy modułu logowania od startu (`403` dla zapytania z innej strony, `401` przed ustawieniem hasła, `401` bez sesji, `503` przy nieczytelnym haśle, `429` przy blokadzie); zapisywane w dzienniku najwyżej raz na minutę dla każdego rodzaju, z liczbą w nawiasie, np. `auth: login required /api/config (5)`; powyżej 0 strona Przegląd pokazuje informację |
| `auth_failed` | number | błędne hasła od startu: w `POST /api/login` i jako obecne hasło w `POST /api/password`; powyżej 0 strona Przegląd pokazuje pozycję |
| `auth_locked` | number | logowania odrzucone od startu z `429 {"error":"za dużo prób, spróbuj za kilka minut"}`; jeden wpis w dzienniku na blokadę; powyżej 0 strona Przegląd ostrzega |
| `paced` | number | zapytania od startu, po których serwer WWW zrobił przerwę, bo zadanie bezczynności jego rdzenia (rdzeń 0) dostało w ostatnim oknie 50 ms (`cfg::kHttpPaceWindowMs`) mniej niż próg płytki (`http_idle_min_permille`, 250 ‰ na każdej płytce). Każda przerwa trwa najwyżej 100 ms (`cfg::kHttpPaceMaxPauseMs`). Zapytanie po ponad 200 ms ciszy nigdy nie jest wstrzymywane. Licznik rośnie tylko przy klientach wysyłających zapytania jedno za drugim |
| `status_build_us` | number | czas ostatniego budowania tej odpowiedzi (sekcje, JSON, serializacja i wysłanie) w µs; 0, zanim skończy się pierwsze budowanie |
| `status_cached` | number | odpowiedzi `/api/status` wysłane od startu z pamięci podręcznej. Opis pod tabelą |

**`status_cached`.** Zapytanie w ciągu 250 ms (`cfg::kStatusCacheMs`) od ostatniego budowania, bez zapytania inną
metodą niż GET pomiędzy, dostaje tę samą odpowiedź (te same bajty, więc także to samo `uptime_s` i `cpu`).
Zachowana odpowiedź jest zwalniana jeden okres po zbudowaniu. Pamięć podręczna działa tylko na płytce, której
opis daje na nią miejsce (`status_cache_bytes`: 32 KB PSRAM na płytkach S3; dłuższa odpowiedź nie jest
zachowywana). KC868-A8 nie trzyma kopii, więc licznik zostaje tam równy 0, a każde zapytanie buduje nową
odpowiedź.

## Zapisane ustawienia (`/api/status` → `config`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `fields_reset` | array of string | nazwy zapisanych pól ustawień, które przy starcie nie przeszły walidacji i działają z wartością domyślną. Opis pod tabelą |
| `nvs_erased` | bool | NVS został przy tym starcie skasowany pod istniejącymi plikami (znacznik w przestrzeni NVS `panel_boot` zniknął, a plik znacznika `/boot.mark` w magazynie przetrwał): ustawienia, Secret Key i klucze tego openClu przepadły; `/health/ready`: `nvs` degraded; pokazują to strona Przegląd i zakładka System na ekranie urządzenia. Pierwszy start (bez znaczników) nie jest zgłaszany |
| `nvs_low` | bool | mniej niż 96 wolnych wpisów NVS (`cfg::kNvsFreeEntriesWarn`; przepisanie rekordu ustawień wymaga około 80); linia `nvs` autotestu ostrzega przy tej samej liczbie; pola nie ma, gdy NVS nie podaje liczby; strona Przegląd ostrzega |

**`fields_reset`.** Najwyżej 8 nazw (`settings::kStoredFieldResetMax`); więcej błędnych pól czyni cały rekord
nieczytelnym (`device.config_unreadable`). Pozostałe zapisane pola zostają. Każda zastąpiona nazwa jest
zapisywana w dzienniku raz (`config: stored <name> invalid - default used`). Rekord w NVS nie jest przepisywany,
dopóki użytkownik nie zapisze ustawień (wtedy lista jest pusta; automatyczne zapisy z Lua i OM zostają do tego
czasu w RAM). Zresetowany `clu_pass` nigdy nie jest generowany i zapisywany: Secret Key jest wtedy wyliczany
z adresu MAC tylko w pamięci, tak jak przy `config_unreadable`. Strona Status wymienia te pola.

## Zrzut pamięci – stan (`/api/status` → `coredump`)

| Pole | Typ | Znaczenie |
|---|---|---|
| `present` | bool | `true` – w partycji `coredump` jest zapisany zrzut pamięci |
| `size` | uint | rozmiar zrzutu [B]; pola nie ma, gdy `present` jest `false` |
| `foreign` | bool | `true` – zrzut jest spoza 4 ostatnich obrazów openClu tego urządzenia (od 1.37.0) |

Zrzut z `foreign` równym `true` (np. program fabryczny płytki albo inny produkt) nie jest usterką `sys.coredump`.
Strona pokazuje go jako „Zrzut z innego oprogramowania” z przyciskami Pobierz i Usuń.

## Autotest (`POST /api/selftest`) 🔒

Żądanie nie ma ciała. Uruchamia jednorazowy test sprzętu i konfiguracji systemu. Test trwa poniżej 1 s: kilka ms
bez ekranu, kilkadziesiąt ms z pomiarem PSRAM ekranu. Odpowiedź:

```json
{"overall": "pass", "duration_ms": 54,
 "results": [{"name": "psram", "status": "pass", "detail": "8192 KB, sterta 6336 KB, test 64 KB: 0 błędów"}]}
```

| Pole | Typ | Znaczenie |
|---|---|---|
| `overall` | string | najgorszy wynik ze wszystkich sprawdzeń: `"pass"`, `"warn"`, `"fail"` |
| `duration_ms` | uint | czas trwania autotestu [ms]; strona opisuje go jako „ułamek sekundy” |
| `results[]` | array | wyniki poszczególnych sprawdzeń |
| `results[].name` | string | nazwa sprawdzenia (lista niżej) |
| `results[].status` | string | `"pass"` – w porządku, `"warn"` – ostrzeżenie, `"fail"` – błąd |
| `results[].detail` | string | opis wyniku po polsku, np. zmierzone wartości albo przyczyna błędu |

Lista sprawdzeń zależy od funkcji płytki i interfejsów sieciowych obrazu. Każda pozycja odpowiada czemuś, co
płytka ma:

| Sprawdzenie | Kiedy występuje |
|---|---|
| `psram` | wariant z PSRAM |
| `flash` | zawsze; rozmiar jest porównywany z wariantem, dla którego zbudowano obraz |
| `partycje` | zawsze; na wariancie bez OTA wynik to `pass` z opisem „bez OTA” |
| `rollback` | wariant z OTA |
| `nvs`, `ram`, `czas` | zawsze |
| `lcd`, `lcd_psram`, `ch422g`, `gt911` | płytka z ekranem |
| `i2c` | płytka z własną magistralą I2C |
| `wifi` | funkcja `wifi` i interfejs Wi-Fi: tryb Wi-Fi, sieć, RSSI. Gdy działa łącze Ethernet, wynik to `pass` z opisem „nieużywane (łącze Ethernet)” |
| `ethernet` | funkcja `ethernet` i interfejs jej sterownika (RMII albo W5500 na SPI) |

Opis sprawdzenia `ethernet` to `<ip>, 100 Mb/s full` albo `brak łącza`, `łącze bez adresu IP`, `łączenie`,
`PHY nie odpowiada`. Po nim jest `, zaniki łącza: <n>`, a gdy udało się odczytać rejestry PHY, także
`, PHY: <stan>`. Wynik to `fail`, gdy PHY nie odpowiada, i `warn`, gdy nie ma łącza, nie ma adresu albo łącze
zanikło co najmniej raz.

Sprawdzenia na płytkach:

- Waveshare ESP32-S3-Touch-LCD-4.3: `psram`, `flash`, `partycje`, `rollback`, `nvs`, `ram`, `ch422g`, `gt911`,
  `i2c`, `lcd`, `lcd_psram`, `wifi`, `czas`.
- ESP32-S3-DevKitC-1: `psram`, `flash`, `partycje`, `rollback`, `nvs`, `ram`, `wifi`, `czas` oraz `i2c`, gdy
  płytka ma magistralę I2C.
- KC868-A8: `flash`, `partycje`, `rollback`, `nvs`, `ram`, `i2c`, `ethernet`, `czas`.

## Full hardware test (`/api/hwtest`, from 2.0.0)

`POST /api/hwtest` 🔒 has no body. It starts the full hardware test and answers `202` with the state below.
A test that already runs gives `409` `{"error": "Test sprzętu już trwa"}`; no memory for the test state gives `500`.
The test runs in the application loop in slices of 200 ms, never in the HTTP request, and takes tens of seconds.

For its whole duration the CLU emulation is paused: Object Manager and other CLUs get no answer, the project does
not run, the pin sampling and the watchdog keep running. Input changes from pins, MQTT and 1-Wire are not queued
for the pause: only the latest value of each port is kept. When the test ends, each port whose latest value differs
from the one the project last got reaches the project once, as a value change; no edge from the pause is replayed
and a full input queue during the pause is not a fault. The emulation goes on where it stopped when the test ends.
The test writes no flash and switches no output.

`GET /api/hwtest` (open) gives the state; the page polls it while the test runs. `503` when the state stays locked.

```json
{"state": "running", "step": "flash", "progress": 41,
 "results": [{"name": "ram", "status": "pass", "detail": "przetestowano 212 KB, błędy: 0"}]}
```

| Field | Type | Meaning |
|---|---|---|
| `state` | string | `"idle"` (no test since the start), `"running"`, `"done"` |
| `step` | string | only while running: the current step (names below; `clu_pause` = waiting for the CLU pause) |
| `progress` | uint | 0–100; 100 only when done |
| `results[]` | array | one row per finished step: `name`, `status` (`"pass"`, `"warn"`, `"fail"`), `detail` (Polish) |
| `overall` | string | only when done: the worst status of all rows |
| `duration_ms` | uint | only when done: duration of the test [ms] |

Steps in their order (each step is present only when the board has the part):

| Step | What it checks |
|---|---|
| `clu_pause` | row only when the emulation did not pause within 3 s (`fail`) |
| `ram` | every free internal RAM block down to the board's low-memory level, patterns 0x55, 0xAA and the address |
| `psram` | the same on PSRAM down to 512 KB free, and the chip size against the variant |
| `flash` | reads the whole chip sector by sector; `fail` on any read error |
| `app_image` | the running app image: structure and SHA-256 |
| `partitions` | every partition lies inside the chip and its first sector reads |
| `i2c` | a fresh scan of the board I2C bus: `fail` on a bus error, `warn` when no address answers |
| `rtc` | the board RTC answers (`fail`) and holds a valid time (`warn`) |
| `ethernet_phy` | the Ethernet PHY registers read (BMCR and BMSR shown) |
| `onewire` | the last reset and presence result of every enabled 1-Wire bus; `warn` when a bus has no presence |

## Bramka alarmowa (`/api/gate-alarm`, `/api/status` → `gate_alarm`, from 1.20.0)

Only in the GATE ALARM image (`board.firmware` `"gatealarm"`, feature `gate_alarm`; design notes
3.6, 5.3). The grenton task owns the beWave table and publishes a read-only view after every change; the routes
read that view and post the two change requests to the task (answer within 2 s, `cfg::kGateAlarmRequestWaitMs`).

### `GET /api/gate-alarm`

Open, no login (D10, op. 2026-11-22: arming and detector states are readable by anyone in the network). Sent in
chunks. `503` „tabela bramki jeszcze niegotowa – spróbuj za chwilę” before the first view (start, no memory).
No code ever appears. Shape (every list may be empty):

```json
{"state":1,"last_error":0,
 "hub":{"name":"Hub","fw":"1.2","mac":"AA","stored":"AA","confirmed":true,"other":false},
 "live_at":4,"snapshot_at":3,"snapshot_complete":true,"scenes_on":true,
 "counters":{"messages":11,"coalesced":0,"oversize":2,"unknown":1,"unknown_topics":0,"over_capacity":0,
             "sent":0,"refused":0,"dropped":0,"unconfirmed":0},
 "controls":{"arm":true,"disarm":false,"outputs":true,"scenes":true,"code_set":true},
 "zones":[{"nr":1,"name":"Night zo","arming":"ARMED","value":1,"unknown":false,"default":true,"missing":false,
           "stale":["Old"]}],
 "scenes":[{"nr":201,"name":"All off","missing":false}],
 "inputs":[{"nr":3,"name":"Door","type":"INT_E","src":"violation","value":1,"unknown":false,"battery":90,
            "signal":4,"temperature":21.5,"alarm_detected":0,"missing":false}],
 "outputs":[{"nr":30,"name":"Light","type":"ASW","value":1,"unknown":false,"missing":false}],
 "problems":[{"kind":"outside_range","of":"device","nr":300,"name":"Far","missing":false}],
 "unsupported":["JABLOTRON_1"]}
```

| Field | Meaning |
|---|---|
| `state`, `last_error` | State and LastError of the Satel object (codes below) |
| `hub.name`, `hub.fw` | name and `fw_version` of the last `<P>/system/tx` that carried them; `null` before one |
| `hub.mac` | MAC of the last system message (the hub now seen); `hub.stored` the stored hub (D11); `null` when none |
| `hub.confirmed` | a hub is stored and no other hub is seen; `hub.other` another hub than the stored one is seen |
| `live_at`, `snapshot_at` | seconds since start (as `device.uptime_s`) of the last live system message of the stored hub and of the last completed snapshot; `null` before the first |
| `snapshot_complete` | the retained snapshot after the last subscription has ended (quiet time) |
| `scenes_on` | switch `gate_alarm_scenes`; off: no `scenes` key and Nr 201–256 are ordinary outputs |
| `counters` | `messages` received, `coalesced` commands merged in the queue, `oversize` messages dropped before parsing, `unknown` unknown field values (once per object until a known value returns), `unknown_topics` topics or payloads outside the known kinds, `over_capacity` objects refused by a full table, `sent`, `refused`, `dropped` (State 0) and `unconfirmed` commands |
| `controls` | the switches `gate_alarm_arm`, `_disarm`, `_outputs`, `_scenes` and whether a local code is set |
| `zones[]` | numbered profiles: `nr` 1–32, display `name`, raw `arming` text (`null` before one), `value` (SatelZone Value, `null` before the first known value), `unknown` (the last value was unknown), `default` (`is_default`, `null` when never sent), `missing`, `stale` (other topics with the same `sn`) |
| `scenes[]` | numbered scenes (Nr 201–256), only with `scenes_on` |
| `inputs[]` | devices offered as SatelInput (id 1–256 with `violation` or `input_state`): `src` `violation` or `input_state`, `value`, `unknown`, `battery`, `signal`, `temperature`, `alarm_detected` (`null` when the hub never sent the field), `missing` |
| `outputs[]` | devices offered as SatelOutput (with `on_off`, id 1–256, not a scene number while scenes are on) |
| `problems[]` | `kind`: `outside_range` (device id above 256), `no_free_nr` (more than 32 profiles or 56 scenes; `nr` `null`), `used_by_scenes` (output id 201–256 while scenes are on), `name_too_long` (command topic over 255 bytes), `not_publishable` (`+` or `#` in the name), `no_sn` (profile or scene message without `sn`); `of` `device`, `zone` or `scene` |
| `unsupported` | om.lua names of the Jablotron objects of the loaded script (at most 16, `cfg::kGateAlarmUnsupportedMax`; refreshed with the next view, at the latest with the next live message of the hub) |

### `POST /api/gate-alarm/forget` 🔒

Body `{"kind":"zone"|"scene"|"device","nr":n}`; zone 1–32, scene 201–256, device 1–65535. Session and CSRF.
Answer `{"ok":true}`. Errors: `400` „rodzaj musi być zone, scene albo device” (`field` `kind`), `400` „numer poza
zakresem (strefa 1–32, scena 201–256, urządzenie 1–65535)” (`field` `nr`), `404` „nie ma wpisu o tym numerze” or
„wpis nie jest brakujący – zapomnieć można tylko brakujący” (`field` `nr`), `503` „bramka zajęta – spróbuj
ponownie”, „bramka nie odpowiedziała na czas – sprawdź wynik za chwilę” or „bramka alarmowa nie działa (brak
pamięci przy starcie)”.

### `POST /api/gate-alarm/hub` 🔒

Body `{"mac":"…"}` (1–31 characters). Session and CSRF. Confirms the hub now seen as the stored hub (D11); mapping
resumes and State follows the next live message. Answer `{"ok":true}`. Errors: `400` „podaj adres MAC centrali
(1–31 znaków)” (`field` `mac`), `409` „to nie jest centrala widoczna teraz” (`field` `mac`), `503` as above.

### `/api/status` → `gate_alarm`

Also in the WebSocket status push. `{"running":false}` while the runtime has no memory or before its first status;
otherwise:

| Field | Meaning |
|---|---|
| `running` | the runtime runs |
| `state`, `last_error` | State and LastError of the Satel object |
| `reason` | why State is 0: `mqtt_off`, `no_prefix`, `other_hub`, `broker`, `no_live_message`; `null` while State is 1 |
| `snapshot_complete`, `hub_confirmed`, `hub_seen`, `other_hub` | snapshot and hub flags |
| `map_damaged` | the map file was damaged at start and renamed to `/gate-alarm/map.bad`; an event of that start, set until the next restart also after a restore or a save (zone and scene numbers may have changed at that start) |
| `map_save_failed` | the last map save failed (too large or file error); the save is tried again every 10 s (since 1.32.3) and the flag clears when the file matches the table |
| `jablotron_in_use` | the loaded script creates Jablotron objects (stubs) |
| `counters` | as in `GET /api/gate-alarm` |

The dashboard shows one item per anomaly: State 0 with its reason, damaged map, failed save, unknown values,
refused, dropped and unconfirmed commands, oversize messages, a full table and Jablotron stubs in use.

### LastError codes

| Code | Meaning | Clears when |
|---|---|---|
| 0 | no error | – |
| 1 | effective code does not match the local code, or no local code (documented Satel meaning) | next accepted command |
| 2 | broker unreachable or refused, MQTT switched off or a prefix empty | session up |
| 3 | no live system message from the confirmed hub within 93 s, or another hub (D11) | live message |
| 4 | command dropped while State is 0 | next command sent |
| 5 | command refused: switch off, command queue full | next command sent |
| 6 | Nr without a source (missing, outside range, name not publishable) | the object's source returns |

Codes 2–6 are openClu's own (deviation A-88); only 0 and 1 are documented for Satel.

## Akcje emulacji CLU (`/api/clu/restart`, `/api/clu/forget`, `/api/clu/storage/release`)

Trasy `restart` i `forget` wymagają logowania i nie mają ciała. Odpowiadają `200 {"ok": true}`, gdy zadanie
`clu` przyjęło żądanie. Samą pracę wykonuje ono w najbliższym obiegu, a wynik widać w dzienniku
i w `/api/status` → `clu`. Gdy zadanie nie działa (emulacja wyłączona albo start się nie udał), odpowiedź to
`503 {"error": "emulacja CLU nie działa"}`.

- `POST /api/clu/restart` wczytuje od nowa `om.lua` i `user.lua` z woluminu `a:`, tak jak po wysłaniu projektu
  z Object Managera. Obiekty wracają do stanu początkowego, Storage zostaje.
- `POST /api/clu/forget` przywraca openClu do fazy fabrycznej, jakby nigdy nie był w projekcie. Kasuje klucz
  projektu (RAM i NVS), pliki woluminów `a:` i `m:` (w tym dziennik CLU), `/user-storage.txt` i wartości Storage,
  adres nadany przez Object Managera (`om_ip_*`) oraz wynik ostatniego `req_set_clu_ip`. Zostają ustawienia
  openClu (SN, Secret Key, sieć) i lista modułów `devices.json`. Skrypty wczytują się ponownie i nie znajdują
  plików (`lua.state` = `idle`). Gdy `forget` i `restart` przyjdą w jednym obiegu, wykonuje się tylko `forget`.
- `POST /api/clu/storage/release` działa tylko wtedy, gdy `clu.storage_save_blocked` jest `true`. W odróżnieniu
  od dwóch poprzednich tras ma ciało JSON:
  - `{}` – ponawia odłożenie nieczytelnego pliku Storage jako `/user-storage.bad`,
  - `{"overwrite": true}` – robi to samo, a gdy znów się nie uda, pozwala następnemu zapisowi nadpisać
    nieczytelny plik. To wysyła przycisk „Zwolnij zapis” na stronie Przegląd, po potwierdzeniu.

  Odpowiedzi: `200 {"ok": true}`, gdy zadanie emulacji przyjęło żądanie (wynik widać w
  `clu.storage_save_blocked` i w dzienniku); `400 overwrite musi być true albo false` (`field: overwrite`);
  `409 zapis Storage nie jest zablokowany`; `503 emulacja CLU jest zajęta – spróbuj ponownie`;
  `503 emulacja CLU nie działa`.

Osobnej trasy `GET /api/clu` nie ma. Ten sam stan jest w `/api/status` → `clu`, więc strona wysyła jedno
zapytanie zamiast dwóch.

## Moduły TF-Bus (`/api/clu/devices`)

Lista modułów TF-Bus i czujników 1-Wire (D-22). GET nie wymaga logowania. PUT wymienia całą listę. Na stronie
WWW jest to zakładka „Moduły”.

```json
{"schema": 1, "rev": 4, "panel_sn": 100000002,
 "types": [{"name": "IO_MODULE_DIN_8", "ports": [{"id": "dout0", "kind": "out"}]}],
 "modules": [{"type": "IO_MODULE_DIN_8", "sn": 100000003, "name": "IO_MODULE_DIN_8",
              "ports": {"din0": "esp32/gpio6", "dout1": "esp32/backlight"},
              "names": {"din0": "x100000003_DIN_01", "dout1": "x100000003_DOUT_02"}}]}
```

### Limity

Lista mieści najwyżej tyle modułów i czujników, ile wynosi limit płytki (`board.limits`). Na płytkach z ESP32-S3
są to limity CLU: 48 modułów TF-Bus, 160 czujników 1-Wire i 25 czujników na jednym hubie (P-11, A-30). Moduły i czujniki
są liczone osobno. Limity płytki podaje też `GET /api/plugins/onewire/sensors` w polu `limits`.

| Przekroczenie | Odpowiedź 400 | `field` |
|---|---|---|
| więcej modułów TF-Bus, niż pozwala płytka (ale najwyżej 48) | `TooManyModules` „Limit tej płytki: {n} moduły TF-Bus” | `modules[i]` – pierwszy nadmiarowy moduł |
| więcej niż 48 modułów albo 160 czujników | „za dużo pozycji: najwyżej {n} modułów TF-Bus i {m} czujników 1-Wire” | `modules` albo `sensors` |
| za dużo czujników na hubie | „czujnik 1-Wire: najwyżej {k} czujników na jednym module” | `modules[i].hub` |

Limit ciała PUT to `devices_json_bytes` płytki: 65 536 B na płytkach z ESP32-S3, 6 144 B na KC868-A8. Ciało tej
wielkości albo większe dostaje 413.

### Typy modułów i porty

Typy: `IO_MODULE_DIN_8`, `SMART_PANEL_FM_4`, `ANALOG_DIN`, `DIGITAL_INPUT_MINI_FM`, `ONE_WIRE`. Pole `types`
wymienia tylko typy, które oferuje płytka. `SMART_PANEL_FM_4` jest dostępny tylko na płytce z funkcją SmartPanel.

Każdy typ ma pola `one_wire` (typ jest czujnikiem 1-Wire), `hub` (może mieć czujniki 1-Wire) i `sn_max`
(2147483647; dla `ONE_WIRE` 4294967295).

`kind` portu to `in`, `out`, `value` albo `value_out` (wyjście analogowe). Port liczbowy ma dodatkowo `value`
(`voltage`, `analog_in`, `analog_out`, `temperature`, `light`), `unit` (`V`, `°C`, `%`) oraz `min` i `max`, czyli
zakres cechy CLU, np.:

```json
{"id": "ain0", "kind": "value", "value": "analog_in", "unit": "V", "min": 0, "max": 10}
```

`SMART_PANEL_FM_4` ma porty liczbowe `temp` (PANELSENSTEMP, 0–45 °C) i `light` (PANELSENSLIGHT, 0–100 %), więc
może je zasilać kanał wejściowy MQTT. Wobec CLU (config.txt, CONFIG.JSON, DIAGNOSTIC_PACK) przedstawia się jako
hwVer 1, fwVer 7.0.3, fwApiVer 7, z napięciem diagnostycznym 0,0 V.

Typ, którego płytka nie oferuje, daje w PUT 400 `ModuleTypeNotOnBoard` „Typ modułu {typ} jest niedostępny na tej
płytce” (`field` = `modules[i]`). Plik `devices.json` z takim modułem jest przy starcie odrzucany jak każdy błędny
plik. Na płytce bez stałego zestawu modułów lista jest wtedy pusta. Odrzucenie pokazuje strona Przegląd
(`clu.devices_file_rejected`, `devices_file_reason`).

### Czujniki 1-Wire

Moduł `ONE_WIRE` ma pole `"hub": <SN>` wskazujące moduł `DIGITAL_INPUT_MINI_FM` albo `ANALOG_DIN` z listy. Inne
moduły nie mają `hub`. Plik bez `hub` wczytuje się poprawnie, `schema` pozostaje 1.

Błędy 400 (`field` = `modules[i].hub`):

- „czujnik 1-Wire: wybierz moduł, do którego jest podłączony”,
- „czujnik 1-Wire: moduł nadrzędny musi być na liście (DIGITAL_INPUT_MINI_FM albo ANALOG_DIN)”,
- „czujnik 1-Wire: najwyżej 25 czujników na jednym module”,
- „termometr 1-Wire <ROM> odpowiada: odłącz go przed usunięciem” (od 1.39.0, op. 2026-12-02): zapis usuwa
  termometr z magistrali (źródło `onewire/<rom>`) albo jego hub, a termometr odpowiada. Bez `field`: wpisu nie ma
  już w wysłanej liście, więc żaden jej indeks go nie wskazuje; ROM jest w komunikacie. Zgubiony termometr można
  usunąć,
- „moduł nadrzędny podaje się tylko dla czujnika 1-Wire”.

### Powiązania portów

`ports` przypisuje portowi źródło (`target`, najwyżej 33 znaki) w postaci `<wtyczka>/<kanał>`, np. `esp32/gpio6`
albo `modbus/<id>` dla kanału Modbus. Opis wtyczek i kanałów: [clu-plugins.md](clu-plugins.md). Port bez
powiązania nie występuje w `ports`.

Powiązanie z kanałem, którego nie ma, który jest wyłączony albo ma niezgodny rodzaj, nie jest błędem zapisu.
Pokazuje je `GET /api/plugins/state` (`binding_issues`).

Numer seryjny modułu jest z zakresu 1…2147483647 (czujnik 1-Wire: 1…4294967295), unikalny i różny od `panel_sn`.
Po zapisie Object Manager widzi zmianę po „Odśwież moduły”.

`names` (tylko w GET) to nazwy portów z drzewa projektu w Object Managerze, wzięte z komentarzy
`-- NAME_IO <nazwa>=<symbol>` wczytanego `om.lua` (F-45). Port bez nazwy nie występuje. Bez wczytanych skryptów
moduł nie ma `names`. PUT pomija to pole.

### Odczyt i zapis

Odpowiedź GET jest wysyłana strumieniowo: zapisana lista jest czytana po jednym module, a nazwy po jednym porcie.
Port, przy którego nazwie blokada była zajęta, nie trafia do `names`. Jeśli zapis wymieni listę w trakcie
wysyłania, odpowiedź jest ucinana.

Błędy GET:

- 503 „lista modułów jeszcze niegotowa” – lista nie została jeszcze opublikowana albo minął czas oczekiwania na
  blokadę,
- 503 „lista modułów zmieniona w trakcie odczytu” – zapis wymienił listę, zanim cokolwiek wysłano,
- 500 „lista modułów jest uszkodzona”.

`rev` rośnie przy każdym zapisie. PUT z polem `rev` innym niż bieżące dostaje
`409 Lista modułów zmieniła się – odśwież` (`field` = `rev`). PUT bez `rev` nie jest sprawdzany.

Ciało PUT trafia do parsera strumieniowo przez bufor 256 B (`cfg::kHttpStreamChunkBytes`), więc nigdy nie jest
trzymane w całości. Zostają tylko pola potrzebne liście: `schema`, `rev`, `modules`, a z każdego modułu `type`,
`sn`, `hub`, `name` i `ports`. Pola `types`, `names` i każde inne pole odpowiedzi GET odesłane w PUT są pomijane.
Po odczytaniu `schema` 1 i nieaktualnego `rev` żądanie od razu dostaje 409, a reszta ciała nie jest czytana, więc
błąd w tej reszcie nie jest zgłaszany.

Zapis na KC868-A8 (11 modułów, ciało 5 098 B) zajmuje szczytowo 2,9–4,3 KB wewnętrznego RAM, a odmowa z powodu
nieaktualnego `rev` 0,8 KB.

### Stały zestaw modułów

Płytka może mieć zestaw modułów zapisany w swojej specyfikacji (`module_set`). GET opisuje go polami, które
występują na każdej płytce:

| Pole | Znaczenie |
|---|---|
| `fixed` | `true` – płytka ma stały zestaw modułów: zawsze te same moduły, w tej samej kolejności, z numerami seryjnymi nadanymi przez openClu |
| `fixed_count` | liczba modułów stałych; są to pierwsze moduły TF-Bus listy. 0 bez zestawu |
| `locked` | `true` – moduły stałe są wbudowane: ich nazwy i wszystkie porty wynikają z tabeli płytki, a port, którego tabela nie wymienia, pozostaje pusty |
| `open` | `true` – po modułach stałych można dodawać kolejne, w pełni konfigurowalne. Moduły stałe zachowują pozycję, typ i SN |
| `locked_bindings` | powiązania ustalone przez płytkę: `[{"module": n, "port": "dout0", "target": "esp32/gpio40"}, …]`, gdzie `module` to pozycja modułu stałego wśród modułów TF-Bus. `[]` na płytce bez takich powiązań |

| Płytka | `fixed` | `locked` | `open` | `fixed_count` |
|---|---|---|---|---|
| Waveshare (obie), DevKitC | `false` | `false` | `false` | 0 |
| KC868-A8 | `true` | `true` | `false` | 2 |
| KC868-A2v3 | `true` | `true` | `true` | 1 |

Na płytkach bez zestawu całą listę konfiguruje się na stronie WWW.

Nazwy modułów wbudowanych pochodzą z tabeli płytki: `INTERNAL_IO_MODULE_DIN_8`,
`INTERNAL_DIGITAL_INPUT_MINI_FM`. Przy zestawie `locked` pole `locked_bindings` wymienia wszystkie powiązania
zestawu. Na KC868-A8 jest ich 18, w tym wejścia `esp32/gpio13` i `esp32/gpio32` modułu
`INTERNAL_DIGITAL_INPUT_MINI_FM`; ich kanały ESP32 mają na stałe tryb `din`. Na KC868-A2v3 są cztery: `dout0` →
`esp32/gpio40`, `dout1` → `esp32/gpio39`, `din0` → `esp32/gpio16`, `din1` → `esp32/gpio17`. Strona pokazuje je
tylko do odczytu i na płytce z `open` oferuje „Dodaj moduł” po module stałym.

Odmowy PUT (400):

| Kod | Kiedy | Tekst | `field` |
|---|---|---|---|
| `FixedModules` | dodanie, usunięcie albo zmiana modułu stałego (typ, SN, a przy `locked` także nazwa) | „zestaw modułów tej płytki jest stały – nie można dodać, usunąć ani zmienić modułu” | `modules[i]`, `modules[i].name` albo `modules`, gdy modułu brakuje |
| `FixedBinding` | źródło na dowolnym porcie modułu wbudowanego inne niż w tabeli płytki, także na porcie, którego tabela nie wymienia | „moduł wbudowany ma stałe podłączenia do wejść i wyjść płytki – nie można ich zmienić” | `modules[i].ports.<id>` |
| `FixedSensor` | usunięcie czujnika 1-Wire, którego hubem jest moduł wbudowany, albo zmiana jego huba lub źródła | „czujnik 1-Wire tej płytki nie może zostać odpięty ani przeniesiony” | `modules[i]` – pozycja na zapisanej liście |

Nowe czujniki 1-Wire można dodawać. Na płytce ze stałym zestawem ich hubem jest wbudowany
`DIGITAL_INPUT_MINI_FM`.

Przy starcie zapisany `devices.json` jest doprowadzany do zestawu płytki: moduły spoza zestawu znikają (chyba że
zestaw jest `open`), ich czujniki przechodzą do huba płytki, a powiązania modułów wbudowanych wracają do tabeli
płytki. Brak pliku daje zestaw z powiązaniami z tabeli. Każde usunięte źródło i każda zmiana nazwy trafia do
dziennika (`devices.json: fixed module <name> port <id>: binding <target> removed`) i do licznika
`clu.bindings_dropped` w `/api/status`.

## Stan portów modułów (`GET /api/clu/ports`)

Bieżąca wartość każdego portu każdego modułu TF-Bus i czujnika 1-Wire z listy, tak jak ją trzymają emulowane
moduły. Tę samą migawkę portów czytają wtyczki i lustro MQTT. Trasa tylko czyta: nic nie jest wysyłane na TF-Bus
i nic się nie zmienia w Lua. GET nie wymaga logowania. JSON jest taki sam na każdej płytce.

```json
{"schema": 1,
 "modules": [{"sn": 1215045469, "v": [0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 24]},
             {"sn": 1215045470, "v": [0, 1, 24]},
             {"sn": 2990262196, "v": [21.563]},
             {"sn": 100000005, "v": [null, 3.52, null, null, null, null, 24, 2.5, 0, 0, 0]}]}
```

- `modules[]` jest w kolejności listy modułów (`modules` z `GET /api/clu/devices`). Moduły dopasowuje się po `sn`.
- `v[i]` to port na pozycji `i` listy portów typu modułu (`types[].ports` z `GET /api/clu/devices`):
  - DOUT i DIN: `0` albo `1` (wartość wyjścia ustawiona przez Lua, ostatni stan przekazany obiektowi DIN),
  - AnalogOUT: wartość ustawiona przez Lua w woltach (`0` to wartość startowa CLU),
  - napięcie zasilania (`voltage` modułów IO_MODULE_DIN_8 i DIGITAL_INPUT_MINI_FM oraz `ain6` modułu ANALOG_DIN
    bez powiązania): stały odczyt 24,0 V (A-4),
  - każde inne wejście liczbowe (AnalogIN, `temp` czujnika 1-Wire w °C, `temp` i `light` SmartPanelu): ostatnia
    wartość podana przez źródło albo `null`, dopóki żadne źródło jej nie podało i po przekroczeniu czasu źródła,
  - liczby są zaokrąglane do 0,001; wartość, która nie jest liczbą skończoną, to `null`.
- Koszt: moduły są kopiowane pojedynczo pod blokadą modułu (mikrosekundy na moduł) i zapisywane do odpowiedzi
  strumieniowej. Dla zestawu 11 modułów KC868-A8 (IO_MODULE_DIN_8, DIGITAL_INPUT_MINI_FM, 9 czujników) odpowiedź
  ma około 390 B.
- Błąd: 503 „stan portów chwilowo niedostępny” – nie ma jeszcze migawki portów albo minął czas oczekiwania na
  blokadę przed pierwszym modułem. Gdy blokada zawiedzie przy późniejszym module, odpowiedź jest ucinana.

## Płytka (`/api/board/*`)

### `GET /api/board/pins`

```json
{"board": "waveshare-s3-lcd43", "config": "ok",
 "pins": [{"gpio": 11, "role": "sd_spi", "caps": 3, "strapping": false, "available": true,
           "connector": "microSD (gniazdo)", "reason": "microSD MOSI; podciąganie 10 kΩ na płytce"}],
 "functions": [{"id": "sd", "title": "microSD", "modes": ["gpio", "sd"], "mode": "gpio",
                "active_mode": "gpio", "note": "…"}]}
```

Piny:

- `pins` – tabela z pliku płytki (opis: [HARDWARE.md](../HARDWARE.md)).
- `role` – jedna z: `none`, `lcd_data`, `lcd_hsync`, `lcd_vsync`, `lcd_pclk`, `lcd_de`, `touch_int`, `i2c_sda`,
  `i2c_scl`, `uart0_tx`, `uart0_rx`, `sd_spi`, `rs485_tx`, `rs485_rx`, `rs485_de` (DE/RE nadajnika RS485 płytki),
  `usb_can`, `button`, `strap`, `usb_jtag`, `psram`, `eth` (każda linia układu Ethernet), `expander_int`, `rf433`,
  `rtc_int` (przerwanie układu RTC płytki). Nie każda rola występuje na każdej płytce.
- `caps` – maska możliwości pinu:

  | Bit | Znaczenie |
  |---|---|
  | 1 | DIN |
  | 2 | DOUT |
  | 4 | AIN |
  | 8 | 1-Wire |
  | 16 | UART TX |
  | 32 | UART RX |
  | 64 | I2C |
  | 128 | brak podciągania (flaga) |
  | 256 | aktywny stanem niskim (flaga): wejście czyta stan niski, gdy jest aktywne, jak wejścia transoptorowe DI1/DI2 na KC868-A2v3. Strona pokazuje „aktywne niskim”, a fabryczna konfiguracja ESP32 uruchamia takie stałe wejście z odwróceniem |

  Pin funkcji płytki podaje możliwości funkcji, gdy funkcja działa w trybie `gpio` (Waveshare GPIO11–13: 3),
  a w innym trybie wartość ze swojej tabeli.
- `available` – pin może być wejściem cyfrowym wtyczki przy trybach, które działają od startu. Piny funkcji płytki
  są dostępne tylko w trybie `gpio`.
- `no_pull` – bit 128 z `caps`.
- `ain_full_scale_mv` – napięcie wejściowe przy pełnej skali ADC; 0, gdy pin nie ma ADC.
- `owner` – `{"plugin","use","label"}` pierwszego aktywnego użytkownika pinu albo `null`. `plugin` to np.
  `esp32`, `onewire`, `rs485-1`; `use` to `din`, `dout`, `ain`, `onewire`, `tx`, `rx`, `de`, `sda`, `scl`, `int`;
  `label` to identyfikator kanału albo magistrali, albo `null`.
- `conflict` – gdy pin chcą zająć dwie wtyczki, teksty wszystkich użytkowników (`"esp32:gpio6"`,
  `"onewire:ow1"`); w innym razie pusta lista.
- `warning` – `null`, `strapping_input` albo `no_pull`.

Funkcje płytki:

- `functions[].mode` – tryb zapisany w `/plugins/board.json`.
- `functions[].active_mode` – tryb, z którym openClu wystartował. Różni się od `mode` tylko między zapisem
  a restartem.

Pola główne:

- `rev` – numer wersji konfiguracji płytki. Jest trzymany tylko w RAM, zaczyna od 1 i zmienia się przy każdym
  zapisie plików płytki, 1-Wire albo magistral.
- `busy: true` – zapisanej konfiguracji nie udało się odczytać; użytkownicy pinów i listy pokazują wtedy wartości
  domyślne płytki.
- `config` – wynik odczytu `/plugins/board.json` przy starcie. To samo pole jest w `/api/status` →
  `plugins.board_config`.

  | Wartość | Znaczenie |
  |---|---|
  | `missing` | brak pliku, działają tryby domyślne; to nie błąd |
  | `ok` | plik odczytany |
  | `invalid` | zły JSON, nieznana funkcja albo tryb |
  | `other_board` | plik z innej płytki albo bez pola `board` |
  | `read_error` | błąd odczytu |
  | `no_files` | LittleFS niedostępny |

  Przy każdym stanie innym niż `ok` i `missing` działają tryby domyślne, a strona Przegląd i zakładka Źródła
  pokazują ostrzeżenie.

Magistrale (`buses`):

```json
{"onewire": [{"id", "enabled", "gpio"}],
 "rs485": [{"id", "name", "enabled", "uart", "tx", "rx", "de", "baud", "parity", "stop"}],
 "i2c": [{"id", "enabled", "sda", "scl", "hz"}],
 "expanders": [{"id", "name", "chip", "bus", "addr", "int"}],
 "board_bus": {"sda", "scl", "hz", "reserved": [{"first", "last", "owner"}]},
 "uart_units": [],
 "max": {"uart", "onewire", "i2c", "expanders"}}
```

`board_bus` to `null` na płytce bez własnej magistrali I2C. `uart_units` wymienia wolne jednostki UART. `max` to
największa liczba magistral każdego rodzaju, jaką przyjmuje ten obraz: `onewire` = `bus_max.onewire` płytki
(Waveshare 1, DevKitC 4), `uart` = `bus_max.uart` (Waveshare 2, DevKitC 2; płytki z funkcjami `rs485` i `modbus`),
`i2c` = `bus_max.i2c_own`, `expanders` (liczba, od 1.20.1) = największa liczba ekspanderów, jaką przyjmuje zapis
magistral (8 na płytkach ESP32-S3, 1 na KC868-A8). Strona nie oferuje niczego ponad te liczby. Lista bez pliku
pokazuje domyślne
magistrale płytki (Waveshare: `ow1` na GPIO6, wyłączona).

### `PUT /api/board/buses` 🔒

Ciało to listy z `buses` bez `board_bus`, `uart_units` i `max`, opcjonalnie z `rev`:

```json
{"rev": 7, "onewire": [{"id": "ow1", "enabled": true, "gpio": 6}]}
```

Każda podana lista zastępuje zapisaną. Lista pominięta zostaje bez zmian. Wpisy RS485 dostają identyfikator
z pozycji (`rs485-1`), ekspandery też (`pcf1`).

Kolejność sprawdzeń i odpowiedzi:

1. `rev` inny niż bieżący: `409 Konfiguracja płytki zmieniła się – odśwież` (`field` `rev`).
2. Błędna lista: `400` z `field` (np. `rs485[0].baud`) i tekstem: „prędkość: 1200–115200 b/s”, „nieznana
   parzystość”, „nieznana liczba bitów stopu”, „lista musi być tablicą”, „wpis musi być obiektem JSON”, „za dużo
   wpisów”, „brak albo powtórzony identyfikator”, „pole „enabled” musi być true albo false”, „błędny numer GPIO”,
   „UART: numer albo „board””, „nazwa: 1–32 znaki”, „częstotliwość I2C: 1000–1000000 Hz”, „nieznany układ
   ekspandera”, „nieznana magistrala I2C”, „adres I2C: 0x08–0x77”.
3. Tożsamość bramki Modbus (`clu.identity` = `gate-modbus`): ciało, w którym `rs485-1` brakuje albo jest
   wyłączona, dostaje `400 W trybie bramki Modbus magistrala RS485 musi być włączona`
   (`field` `rs485[0].enabled`).
4. Kontrola zasobów obejmująca kanały ESP32 i wszystkie magistrale (reguły: [clu-plugins.md](clu-plugins.md)):
   `400` z `field` (`onewire[0].gpio`, `rs485[0].tx`, `expanders[0].addr`) i tekstem reguły, np. „GPIO6 nie może
   być linią TX”, „GPIO8 jest zajęty przez płytkę: magistrala I2C – SDA”, „najwyżej 0 magistral RS485 na tej
   płytce”. Gdy pin jest kanałem wtyczki ESP32: `409` „GPIO6 jest kanałem wtyczki ESP32 – najpierw ustaw ten
   kanał na „wyłączony””.
5. Bez zmian: `200 {"ok": true, "changed": false}`, bez zapisu.
6. Zmiana: zadanie `cluplug` zapisuje zmienione pliki (najpierw plik 1-Wire, potem `rs485-<n>.json`, `i2c.json`,
   `pcf<n>.json`; plik wykraczający poza nową listę jest usuwany). Magistrala 1-Wire uruchamia się od razu
   ponownie, a magistrala RS485 wtedy, gdy zmienił się jej włącznik, UART, piny albo DE. Odpowiedź:
   `200 {"ok": true, "changed": true, "rev": 8}`. Błędy zapisu są takie jak w `PUT /api/board/pins` (503/500).

W trybie bramki Modbus przywracanie kopii ustawień odrzuca wyłączoną `rs485-1` tym samym tekstem
(`field` `plugins.buses.rs485[0].enabled`). Zapisany `rs485-1.json` z `"enabled": false` jest przy starcie
włączany w pamięci z domyślnymi pinami i ustawieniami płytki. Trafia to do dziennika, plik zmienia się przy
następnym zapisie, a GET pokazuje magistralę włączoną.

### Pliki magistral

- `/plugins/onewire.json`, schemat 2:
  ```json
  {"type": "onewire", "name": "1-Wire", "schema": 2, "board": "…",
   "buses": [{"id": "ow1", "enabled": true, "gpio": 6}]}
  ```
  Wtyczka obsługuje każdą magistralę z listy, najwyżej `bus_max.onewire`. Plik jest błędny, gdy magistral jest
  więcej, identyfikatora brakuje, jest za długi albo się powtarza, albo dwie magistrale są na jednym pinie.
  Schemat 1 (`enabled` i `gpio` na najwyższym poziomie) jest czytany jako magistrala `ow1`; przy następnym
  zapisie plik dostaje schemat 2.
- `/plugins/rs485-<n>.json`:
  ```json
  {"type": "rs485", "schema": 1, "board": "…", "name": "RS485", "enabled": false, "uart": 1,
   "tx": 17, "rx": 18, "de": 16, "baud": 9600, "parity": "none", "stop": 1}
  ```
  `uart` to numer albo `"board"` (nadajnik płytki; wtedy `tx`, `rx` i `de` to `null`). `de` równe `null` oznacza
  brak linii DE. `parity`: `none`, `odd`, `even`; `stop`: 1, 1.5, 2.
- `/plugins/i2c.json`:
  ```json
  {"type": "i2c", "schema": 1, "board": "…",
   "buses": [{"id": "i2c1", "enabled": false, "sda": 8, "scl": 9, "hz": 100000}]}
  ```
- `/plugins/pcf<n>.json`:
  ```json
  {"type": "pcf", "schema": 1, "board": "…", "name": "…", "chip": "pcf8574", "bus": "board",
   "addr": 32, "int": null}
  ```
  `chip`: `pcf8574`, `pcf8574a`, `pcf8575`. `bus`: `"board"` albo identyfikator własnej magistrali. Kanały
  ekspandera należą do wtyczki ekspandera.

Brak pliku daje domyślne magistrale ze specyfikacji płytki. Kopia ustawień ma listy w `plugins.buses` (`rs485`,
`i2c`, `expanders`, w formacie ciała PUT). Przywracanie sprawdza je tak jak PUT.

### `PUT /api/board/pins` 🔒

Ciało: `{"functions": {"sd": "sd"}}`. Funkcje pominięte zachowują zapisany tryb.

- Błędy 400: `brak obiektu functions` (`field` = `functions`), `nieznana funkcja płytki` (`functions`),
  `tryb musi być tekstem` albo `nieznany tryb funkcji płytki` (`functions.<id>`). Odrzucone ciało niczego nie
  zmienia.
- Tryby bez zmian: `200 {"ok": true, "restart_required": false}`, bez zapisu i restartu.
- Tryb, który oddaje funkcji płytki (poza trybem `gpio`) pin zajęty przez włączoną wtyczkę (własna magistrala
  I2C, 1-Wire, RS485, pin INT ekspandera), jest odrzucany i nic nie jest zapisywane:
  `409 {"error": "GPIO<n> używa „<grupa>” – wyłącz albo przenieś tę magistralę, zanim zmienisz funkcję płytki",
  "field": "<pole, np. i2c[0].sda>"}`. Gdy konfiguracja wtyczek jest zajęta:
  `503 konfiguracja wtyczek jest zajęta – spróbuj ponownie`. Przy braku pamięci: `500 brak pamięci`.
- Zmiana: zadanie `cluplug` zapisuje `/plugins/board.json` (`{"board": "...", "functions": {...}}`, przez plik
  `.tmp`). Po udanym zapisie odpowiedź to `200 {"ok": true, "restart_required": true}`, a po jej wysłaniu
  następuje restart (przyczyna `board_function`). Nowy tryb działa od restartu.
- Błąd zapisu (bez restartu): `503 poprzedni zapis pliku jeszcze trwa`, `503 zapis pliku nie zdążył` (limit 3 s;
  zapis może się jeszcze wykonać), `500 pamięć plików niedostępna`, `500 zadanie wtyczek nie działa`,
  `500 brak pamięci na zapis pliku`, `500 zapis pliku nieudany`.

### `GET /api/board/i2c`

```json
{"bus": "board", "seq": 3, "started_ms": 125034, "now_ms": 131500, "duration_ms": 41, "complete": true,
 "addresses": [{"addr": 32, "owner": "CH422G (ekspander płytki)", "owner_type": "board"}]}
```

- `seq` rośnie z każdym skanem; `0` oznacza, że skanu jeszcze nie było.
- `started_ms` to `millis()` przy starcie skanu, `now_ms` to `millis()` w chwili odpowiedzi. Wiek skanu to
  `now_ms − started_ms`; strona pokazuje „N s temu”.
- `complete: false` – skan przerwał błąd magistrali inny niż brak odpowiedzi.
- `owner_type`: `board` (układ płytki), `plugin`, `unknown` (`owner` = `null`, adres do wykorzystania).

Parametr `?bus=<id>` wskazuje własną magistralę I2C z `/plugins/i2c.json`. Bez `bus` albo z `bus=board` trasa
dotyczy magistrali płytki. Nieznany identyfikator daje `404` „nie ma takiej magistrali I2C” (`field` `bus`).
Odpowiedź dla własnej magistrali ma te same pola i dodatkowo `running`. `owner` to zapisany ekspander pod danym
adresem (`owner_type` `plugin`) albo `null` (`unknown`).

### `POST /api/board/i2c/scan` 🔒

Ustawia żądanie skanu i od razu odpowiada `{"queued": true, "seq": 3}`, gdzie `seq` to numer ostatniego skanu
zakończonego przed żądaniem. Nowy wynik ma większe `seq`, więc strona czeka na `seq` większe od tego
z odpowiedzi. Skan wykonuje pętla aplikacji, nigdy obsługa HTTP. Żądanie w trakcie skanu nie uruchamia drugiego.

Z parametrem `?bus=<id>`, tak jak w GET, własną magistralę skanuje zadanie `cluplug`. Odpowiedź jest taka sama.

## Wtyczki (`/api/plugins*`)

Wtyczka `esp32` jest wbudowana. Jej kanały to wolne piny płytki (na Waveshare `gpio6`, a przy funkcji microSD
w trybie `gpio` także `gpio11`–`gpio13`) oraz kanał `backlight`. Konfiguracja jest w `/plugins/esp32.json`. Bez
pliku wszystkie kanały pinów są wyłączone. Opis wtyczek: [clu-plugins.md](clu-plugins.md).

### Plik `/plugins/esp32.json`

```json
{"type": "esp32", "name": "ESP32", "schema": 1, "board": "waveshare-s3-lcd43", "debounce_default_ms": 0,
 "channels": {"gpio6": {"mode": "din", "invert": false, "pullup": true, "debounce_ms": 0},
              "gpio11": {"mode": "dout"},
              "gpio12": {"mode": "ain", "low": 1000, "high": 3000},
              "gpio13": {"mode": "off"}}}
```

Opcje kanału. Plik zawiera tylko pola widoczne w danym trybie, a ich opis podaje `GET /api/plugins/config`
w polu `fields`.

| Pole | Typ | Zakres / wartości | Domyślnie | Widoczne przy |
|---|---|---|---|---|
| `mode` | tekst | `off`, `din`, `dout`, `ain` (tylko tryby, na które pozwala pin) | `off` | zawsze |
| `invert` | bool | – | `false` | `din` |
| `pullup` | bool | podciąganie do 3,3 V | `true` | `din` |
| `debounce_ms` | liczba | 0–1000 | 0 | `din` |
| `value` | bool | `false` – próg, `true` – kanał napięciowy | `false` | `ain` |
| `low`, `high` | liczba | 0–4095 (surowy ADC), `low` < `high` | 1000, 3000 | `ain` z `value` = `false` |
| `scale_mv` | liczba | 0–30000: napięcie na zacisku [mV] przy 3300 mV na pinie; 0 = sam pin | – | `ain` z `value` = `true` |

- Kanał `ain` w trybie progu, powiązany z wejściem modułu, daje 1 od `high` w górę i 0 poniżej `low` (histereza).
- Kanał `ain` z `value` = `true` jest kanałem napięciowym dla wejścia AnalogIN modułu ANALOG_DIN, np.
  `{"mode": "ain", "value": true, "scale_mv": 5000}`.
- `debounce_ms` równe 0 przepuszcza każdą próbkę. Kanał powiązany z wejściem DIN modułu `IO_MODULE_DIN_8` albo
  `DIGITAL_INPUT_MINI_FM` jest próbkowany co 5 albo 2 ms i filtrowany wartością `Inertion`, którą CLU wysłało do
  tego wejścia.
- `debounce_default_ms` (zawsze 0, zapisuje je firmware) oznacza plik zapisany z obecną wartością domyślną. Plik
  bez tego pola pochodzi z czasu, gdy domyślne było 20 ms: przy starcie każdy kanał z wartością dokładnie 20
  dostaje 0, a plik jest raz zapisywany ze znacznikiem, z wpisem w dzienniku.
- Plik, który ma jeszcze dawną opcję `safe`, wczytuje się bez błędu, a klucz znika przy następnym zapisie.
- Pin zajęty przez funkcję płytki (np. `gpio11` przy microSD w trybie `sd`) zostaje w pliku, ale kanał jest
  niedostępny (`available: false`), a strona Przegląd pokazuje ostrzeżenie.

### `GET /api/plugins`

```json
{"plugins": [{"id": "esp32", "type": "esp32", "name": "ESP32", "title": "ESP32 – piny sterownika",
              "builtin": true, "enabled": true, "config": "ok", "channels": 5, "channels_enabled": 2,
              "channels_unavailable": 0, "binding_issues": 1}],
 "files": [{"id": "pcf1", "issue": "unknown_type"}],
 "types": [{"type": "esp32", "title": "ESP32 – piny sterownika", "builtin": true, "max_instances": 1,
            "instances": 1, "can_add": false, "reason": "wtyczka wbudowana"}]}
```

- `config` – wynik odczytu `/plugins/esp32.json` przy starcie (wartości jak w `GET /api/board/pins`). Przy
  `invalid`, `other_board` i `read_error` kanały są wyłączone.
- `files` – pliki `/plugins/<id>.json` (poza `board.json` i `esp32.json`), które nie są działającą wtyczką:
  `unknown_type` (typ, którego ten firmware nie ma), `invalid`, `not_json`, `other_board`, `bad_schema`. Plik
  zostaje na dysku. Lista ma najwyżej 4 pozycje, reszta jest tylko w dzienniku.
- Wpis `esp32` ma też `adc_errors` i `level` (opis przy `GET /api/plugins/state`).
- Lista zawiera także wtyczkę `mqtt` (`enabled`, `config`, `channels`, `binding_issues`, `level`) z jej typem
  oraz każdy ekspander (`type` `pcf857x`, `builtin`, `state`, `channels`) z wpisem typu `pcf857x`. Ten typ ma
  `can_add` równe `false`, bo ekspandery dodaje się na listach magistral.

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

- `modes` – tryby, na które pozwala pin przy zapisanych trybach funkcji płytki.
- `visible_when` – warunek widoczności pola. Obowiązuje tylko wtedy, gdy pole, które wskazuje, samo jest
  widoczne. Warunek dla pola typu bool jest wartością logiczną JSON. Dzięki temu przy `ain` widać albo opcje
  progu, albo opcje kanału napięciowego. Etykieta trybu `ain` w wariancie progu to „wejście analogowe – próg”.
- `scale_mv_default` – na kanale z pinem ADC: wartość `ain_full_scale_mv` pinu.
- `no_pull` (bool, na każdym kanale) – pin nie ma wewnętrznych rezystorów podciągających, np. GPIO tylko
  wejściowe. Strona pokazuje wtedy `pullup` wyłączone i zablokowane, a firmware zostawia takie wejście bez
  podciągania niezależnie od `pullup`.

Przyjmowane wartości `id`: `esp32`, `mqtt` (obraz z `mqtt`), `onewire` (obraz z `onewire`), `modbus` (płytka z RS485
i Modbus) oraz identyfikatory
ekspanderów (płytka z funkcją `i2c_expander`). Każde inne `id` daje `404 nie ma takiej wtyczki`, a brak `id`
`400 brak identyfikatora wtyczki`.

### `PUT /api/plugins/config?id=esp32` 🔒

Ciało: `{"name": "ESP32", "channels": {"gpio6": {"mode": "dout"}}}`. `name` jest opcjonalne (1–32 znaki). Kanały
zastępują konfigurację: kanał pominięty jest wyłączony. Ciało jest sprawdzane tak samo jak plik przy odczycie,
z zapisanymi trybami funkcji płytki. Odrzucone ciało niczego nie zmienia.

Błędy 400 (`field` wskazuje miejsce, np. `channels.gpio6.debounce_ms`):

| Tekst | `field` |
|---|---|
| `wartość poza zakresem`, `zły typ wartości`, `nieznana wartość`, `nieznane pole` | pole kanału |
| `nieznany kanał`, `kanał musi być obiektem` | `channels.<id>` |
| `pin nie obsługuje tego trybu`, `pin rozruchowy nie może być wyjściem`, `pin zajęty przez funkcję płytki` | `channels.<id>.mode` |
| `próg dolny musi być mniejszy od górnego` | `channels.<id>.low` |
| `nazwa wtyczki: od 1 do 32 znaków` | `name` |
| `kanał jest na stałe podpięty do modułu płytki – nie można zmienić jego ustawień` | `channels.<id>.mode`, `.invert`, `.pullup` albo `.debounce_ms` |

Ostatni błąd dotyczy kanału, który jest powiązaniem ustalonym przez płytkę (`locked_bindings` z
`GET /api/clu/devices`). Taki kanał musi mieć tryb i odwrócenie zgodne z okablowaniem płytki oraz fabryczne
`pullup` = `true` i `debounce_ms` = 0. Na KC868-A2v3: `gpio40` i `gpio39` to `dout` bez odwrócenia, `gpio16`
i `gpio17` to `din` z odwróceniem. Tak samo odmawia przywracanie kopii ustawień
(`field` `plugins.esp32.channels.<id>.<opcja>`).

Kanał na pinie, który jest magistralą 1-Wire, w trybie innym niż `off` daje `409` „ten pin jest magistralą
1-Wire – wybierz inny pin 1-Wire albo wyłącz wtyczkę 1-Wire” (`field` `channels.<id>`).

Pozostałe odpowiedzi:

- Bez zmian: `200 {"ok": true, "changed": false}`, bez zapisu.
- Zmiana: zadanie `cluplug` zapisuje plik (jak w `PUT /api/board/pins`) i odpowiada
  `200 {"ok": true, "changed": true}`. Nowa konfiguracja działa bez restartu. Zmieniony kanał wyjściowy startuje
  wyłączony, niezmieniony zachowuje poziom (jak IO_MODULE_DIN_8). Piny zmienionych kanałów są ustawiane od nowa,
  a potem wyjścia znów idą za Lua.
- Błędy zapisu są takie jak w `PUT /api/board/pins` (503/500). Dodatkowo
  `500 konfiguracja zapisana, zadziała po ponownym uruchomieniu`, gdy plik zapisano, ale zadanie wtyczek nie
  przejęło zmiany.

### Ekspandery: `GET` i `PUT /api/plugins/config?id=<ekspander>` 🔒

`id` to identyfikator układu płytki (ekspander wbudowany, np. `din`) albo zapisanego ekspandera `pcf<n>`.

Odpowiedź GET:

```json
{"id": "pcf1", "type": "pcf857x", "builtin": false, "name": "Wejścia", "chip": "pcf8574", "bus": "i2c1",
 "addr": 32, "int": null, "config": "ok", "rev": 7,
 "channels": {"p0": {"mode": "din", "invert": false}}}
```

Układ płytki ma `active_low` i swoje stałe kanały, a nie ma `config` ani `rev`. Jego `chip` pochodzi ze
specyfikacji płytki: `pcf8574`, `pcf8575` albo `tca9554` (od 1.35.0).

Ciało PUT: `{"rev": 7, "channels": {"p0": {"mode": "din", "invert": false}}}`. `rev` i `invert` są opcjonalne,
`mode` to `din`, `dout` albo `off`. Zmieniają się tylko kanały: kanał pominięty dostaje `off`, a pola magistrali
należą do `PUT /api/board/buses`. Zadanie `cluplug` zapisuje `/plugins/pcf<n>.json` z zapisanymi polami magistrali
i polem `channels` (brak pola = wszystkie kanały wyłączone). Wtyczka stosuje zmianę od razu: wyjścia zmienionego
ekspandera są wyłączane, po czym ekspander uruchamia się ponownie.

Odpowiedzi:

- `200 {"ok": true, "changed": bool, "rev"}`,
- `400` z `field` `channels.<id>`, `channels.<id>.mode` albo `channels.<id>.invert`: „ekspander nie ma takiego
  kanału”, „tryb musi być off, din albo dout”, „invert musi być true albo false”,
- `400` „brak obiektu kanałów”,
- `409` przy nieaktualnym `rev`,
- `409` „wbudowany ekspander płytki – kanały ustala płytka” dla układu płytki,
- `503` i `500` jak w `PUT /api/board/buses`.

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

Kanały wtyczki ESP32:

- `kind`: `din`, `dout`, `ain`, `aout` albo `value` (kanał napięciowy, czyli tryb `ain` z `value`).
- `mode`: tryb z konfiguracji; `off` oznacza kanał wyłączony.
- `value`: dla wejścia 0/1 albo surowy ADC (0–4095), dla wyjścia poziom na pinie.
- `lua_value`: wartość zadana przez Lua. Pole jest tylko wtedy, gdy port DOUT wskazuje kanał i Lua jest wczytana.
  Od `value` różni się tylko chwilowo.
- `taken_by: "onewire"` i `available: false`: pin kanału jest magistralą 1-Wire.
- Kanał napięciowy ma `volts`, czyli napięcie z dwoma miejscami po przecinku: wartość powiązanego AnalogIN
  w skali modułu, a bez powiązania napięcie na zacisku. Gdy kalibracja ADC się nie powiodła, pola `volts` nie ma,
  jest `"adc_error": true` i nic nie trafia do AnalogIN.
- Każdy kanał na pinie ADC ma `range_mv` (pełna skala na zacisku dla zapisanego `scale_mv`; 3300 dla 0) oraz
  `ports`: `[{"id": "ain0".."ain5", "range_v": 10|5, "fit": bool}]`, czyli wejścia ANALOG_DIN, które kanał
  napięciowy może zasilać, i informację, czy jego zakres do nich pasuje.

Nieprawidłowe powiązania (`binding_issues`) to powiązania portów (`target` na liście modułów), z którymi jest
problem. Lista ma najwyżej 8 pozycji, `binding_issue_count` liczy wszystkie. Takie powiązanie nie jest błędem
zapisu listy modułów.

| `issue` | Znaczenie |
|---|---|
| `unknown_channel` | kanału nie ma |
| `channel_disabled` | kanał wyłączony albo niedostępny |
| `kind_mismatch` | niezgodny rodzaj, np. kanał wejściowy pod portem wyjścia albo kanał napięciowy pod portem innym niż AnalogIN |
| `unknown_plugin` | nie ma takiej wtyczki |
| `bad_target` | błędny zapis `target` |
| `range_mismatch` | zakres R kanału napięciowego nie pasuje do pełnej skali F wejścia AnalogIN: R > F albo 2·R < F. F = 10,05 V dla AIN1–4 i 5,05 V dla AIN5–6. Pozycja ma `port_range` (V, 10 albo 5), `channel_range` (V) i `fit` (porty, do których kanał pasuje) |

Odpowiedź ma też pole `onewire` (opis przy wtyczce 1-Wire) i `expanders`, czyli listę wszystkich ekspanderów
(PCF857x i TCA9554 płytki):

```json
{"id", "name", "builtin", "state", "bus", "addr", "chip",
 "channels": [{"id", "kind": "din"|"dout"|"off", "invert", "value": 0|1, "bound", "sn", "port"}]}
```

`sn` i `port` są tylko przy kanale powiązanym. `chip` (od 1.35.0) ma tylko ekspander wbudowany: układ ze
specyfikacji płytki, `pcf8574`, `pcf8575` albo `tca9554` (Waveshare ESP32-S3-POE-ETH-8DI-8DO, wyjścia DO1–DO8).
TCA9554 ma rejestry: wtyczka zapisuje rejestr wyjść, potem rejestr konfiguracji, a co sekundę sprawdza rejestr
konfiguracji i po krótkim zaniku zasilania układu zapisuje oba ponownie. `name` ekspandera wbudowanego to pełny
tytuł ze specyfikacji płytki (`board.devices[].title`, do 48 B UTF-8, nigdy nie jest ucinany), a ekspandera
dodanego przez użytkownika jego nazwa (do 32 B).

| `state` | Znaczenie |
|---|---|
| `ok` | działa |
| `no_ack` | układ nie odpowiada; próba jest ponawiana co sekundę, wejścia zachowują ostatnią wartość |
| `pin_conflict` | pin INT jest zajęty |
| `addr_conflict` | adres jest zajęty na tej magistrali |
| `off` | własna magistrala ekspandera jest wyłączona albo nie wystartowała |

Powiązane pola w `/api/status` → `plugins`:

- `adc_errors` – liczba kanałów napięciowych z `adc_error`. Każdy jest jedną nieprawidłowością w `issue_count`,
  a strona Przegląd pokazuje „Kalibracja ADC nie powiodła się”.
- `level` – `err` (wtyczka nie wystartowała), `warn` (każda inna nieprawidłowość), `ok`.
- `expanders` – `{"id", "name", "builtin", "state"}` każdego ekspandera.
- `expanders_no_memory` – `true`, gdy nie udało się przydzielić pamięci na stan wtyczki, ekspander albo
  publikowany widok. Takiego ekspandera nie ma w `expanders`, a strona Przegląd pokazuje „Ekspandery bez pamięci”.
- `i2c_buses` – `{"id", "enabled", "running", "failed"}` każdej własnej magistrali I2C.
- Każdy ekspander w stanie `no_ack`, `pin_conflict` albo `addr_conflict` i każda magistrala z `failed` to jedna
  nieprawidłowość w `issue_count` (strona Przegląd: „Ekspander … nie działa”, „Magistrala I2C … nie wystartowała”).
  Ekspander w stanie `off` jest tam pokazywany, ale nie liczony.
- Nieprawidłowe powiązania kanałów ekspanderów są dopisywane do `plugins.binding_issues` i liczone
  w `binding_issue_count`.

`board.devices[].state` i `hw.devices[].ok` pochodzą z wtyczki; `no_driver` występuje tylko na płytce bez funkcji
`i2c_expander`. `buses.max.i2c` z `GET /api/board/pins` to `bus_max.i2c_own` (Waveshare 1, DevKitC 2),
a `PUT /api/board/buses` przyjmuje do 8 ekspanderów.

### Kanał `backlight`

Port DOUT z `target` = `esp32/backlight` przejmuje podświetlenie ekranu: 1 zapala ekran, 0 go gasi. Wartość jest
stosowana od razu po przypisaniu i po wczytaniu Lua. Dopóki przypisanie trwa:

- wygaszanie po czasie i dotyk nie zmieniają ekranu,
- `POST /api/power` z `screen_off` albo `wake` odpowiada `inhibited`,
- `/api/status` → `power.backlight_external` = `true`.

Usunięcie przypisania oddaje ekran openClu: ekran się zapala, a czas do wygaszenia liczy się od nowa. Kanał nie
jest podtrzymywany w głębokim śnie.

Na płytce bez ekranu (`display.state` = `none`) kanału nie ma: `channel_count()` go nie liczy,
`GET /api/plugins/state` go nie zwraca, a powiązanie zapisane w pliku wtyczki jest pomijane z jednym wpisem
w dzienniku.

### Wtyczka MQTT

Broker ustawia się w ustawieniach (pola `mqtt_*`). Kanały są w `/plugins/mqtt.json`:

```json
{"type": "mqtt", "name": "MQTT", "schema": 1, "board": "waveshare-s3-lcd43",
 "channels": [{"id": "temp-salon", "name": "Czujnik w salonie", "dir": "in", "type": "temperature",
               "topic": "czujniki/salon", "field": "temp"},
              {"id": "lampa", "dir": "out", "topic": "", "field": "relay.state",
               "paused": true}]}
```

| Pole | Znaczenie |
|---|---|
| `id` | 1–16 znaków `a-z`, `0-9`, `-`, unikalny. Port modułu wskazuje kanał przez `target` = `mqtt/<id>`. W PUT opcjonalny: kanał bez `id` dostaje identyfikator utworzony z `name`. Zmiana nazwy nigdy nie zmienia identyfikatora |
| `name` | opcjonalna nazwa wyświetlana: dowolny tekst bez znaków sterujących, do 32 **bajtów** (`limits.name`). Pusta albo pominięta: strona pokazuje `id` |
| `dir` | `in` (broker → wejście modułu) albo `out` (wyjście modułu → broker) |
| `type` | opcjonalny. Wejście: `auto`, `binary` (DIN), `temperature` (ONEW_SENSOR, `temp` SmartPanelu), `light` (`light` SmartPanelu), `analog` (AnalogIN). Wyjście: `auto`, `binary` (DOUT), `number` (AnalogOUT). Brak = `auto`, czyli zgodnie z powiązanym portem |
| `topic` | własny, dokładny temat (do 96 bajtów, bez symboli wieloznacznych). Pusty = `<prefiks>/<SN modułu>/<port>/set` dla wejścia albo `…/state` dla wyjścia |
| `field` | ścieżka pola JSON (`temp`, `sensor.temp`, do 32 znaków). Wejście: wartość jest czytana z tego pola; puste = wartością jest cała wiadomość. Wyjście: wartość jest publikowana pod tym polem jako JSON; puste = sama wartość |
| `paused` | opcjonalne, domyślnie `false`; kanał wstrzymany |

Uzupełnienia do tabeli:

- Identyfikator tworzony z `name`: małe litery, polskie litery zamieniane na podstawowe, każdy inny znak na `-`,
  najwyżej 16 znaków, `kanal`, gdy nic nie zostaje. Zajęty identyfikator dostaje końcówkę `-2`, `-3` itd.
- Typ z przeciwnego kierunku jest odrzucany. Port, który nie pasuje do typu, daje nieprawidłowe powiązanie
  `kind_mismatch` i kanał nie działa.
- Publikacja z `field`: `state` daje `{"state":true}`, `relay.state` daje `{"relay":{"state":true}}`. Wyjście
  binarne jest wartością logiczną JSON, wyjście liczbowe liczbą JSON z najwyżej dwoma miejscami po przecinku.
- Kanał wstrzymany, wejście: wiadomości są pomijane, kanał nigdy nie przechodzi w „brak danych” i nie jest
  liczony w `no_data`. Po wznowieniu czas braku danych liczy się od wznowienia. Po wczytaniu Lua port dostaje
  ponownie ostatnią poprawną wartość.
- Kanał wstrzymany, wyjście: nic nie jest publikowane (subskrypcje innych kanałów zostają). Po wznowieniu
  bieżąca wartość jest publikowana raz.
- Każdy kanał używa QoS 0, wyjście nigdy nie ustawia flagi retain, a czas „brak danych” to ustawienie
  `mqtt_timeout_s` (D-41). Plik albo ciało z polami `qos`, `retain`, `timeout_s` jest przyjmowane, pola są
  pomijane, a następny zapis ich nie zawiera.

Plik ma schemat 1. Pola `name`, `type` i `paused` są zapisywane tylko wtedy, gdy różnią się od wartości
domyślnych. Plik i ciało PUT mają najwyżej `mqtt_file_bytes` płytki (`kMqttFileMaxBytes`): 8192 B na płytkach
z ESP32-S3, 2048 B na KC868-A8. 16 kanałów z polami maksymalnej długości zajmuje około 7,2 KB.

Limit kanałów podaje `limits.channels`: 16 na płytkach z ESP32-S3, 4 na KC868-A8.

Wartości:

- Port DIN przyjmuje `0`, `1`, `false`, `true` (tekst, wartość logiczna JSON albo liczba JSON 0/1).
- Wejście powiązane z wejściem binarnym (DIN, przycisk SmartPanelu) przyjmuje też gest naciśnięcia (od 1.33.0).
  openClu naciska wejście i zwalnia je własnym zegarem, więc opóźnienia sieci i brokera nie zmieniają zdarzenia,
  które widzi moduł. Wartość to dokładnie te małe litery ASCII, sama, jako tekst JSON albo w polu `field`:

  | Wartość | Czas naciśnięcia | Zdarzenie DIN |
  |---|---|---|
  | `click` | 200 ms (`cfg::kMqttGestureClickMs`) | OnClick |
  | `short` | 1200 ms (`cfg::kMqttGestureShortMs`) | OnShortPress |
  | `long` | 2600 ms (`cfg::kMqttGestureLongMs`) | OnLongPress |
  | `hold:<s>` | `<s>` sekund, liczba całkowita 1–600 bez zera na początku (`cfg::kMqttGestureHoldMaxS`) | jak przycisk trzymany tyle czasu: OnHold po HoldDelay i co HoldInterval, potem zdarzenie zwolnienia dla tego czasu |

  Po każdym naciśnięciu następuje zwolnienie; moduł widzi tylko te dwa zbocza, jak od prawdziwego przycisku. Każda
  inna wartość (`Click`, `hold:0`, `hold:601`, `hold:`, `hold:5x`) jest odrzucana jako `not_binary` i liczona.
  Gest na porcie trzymanym w stanie 1 (po wiadomości `1`) zaczyna się od naciśnięcia na już naciśnięty port: moduł
  najpierw zgłasza zdarzenia zwolnienia tamtego naciśnięcia (np. OnLongPress), a potem gest, jak prawdziwy przycisk,
  którego zwolnienia nie zauważono.
- Nakładanie: gest, który przychodzi w trakcie innego gestu tego kanału, czeka; czekają najwyżej 2
  (`cfg::kMqttGestureQueue`), następny jest odrzucany i liczony jako `gesture_busy`. Wiadomość stanu (`0`, `1`,
  `false`, `true`) przerywa trwający gest i czekające i ustawia stan. Wstrzymanie kanału, rozłączenie z brokerem
  i zmiana pliku kanałów od razu zwalniają naciśnięte wejście i usuwają czekające gesty. Po zmianie pliku kanałów
  albo powiązania portu zwolnienie trafia do starego portu także wtedy, gdy kanał zmieniono, usunięto albo
  powiązano z innym portem; dotyczy to też wejścia ustawionego wiadomością `1`. Gdy kolejka wejść jest pełna,
  zwolnienie jest ponawiane w każdej pętli, a port do tego czasu nie przyjmuje nic nowego. Po wczytaniu Lua nowe
  obiekty startują zwolnione: zwolnienie nie jest wysyłane, a zaległe zwolnienia są usuwane, także te dla modułów,
  których już nie ma na liście. Czas „brak danych” (`mqtt_timeout_s`) nigdy nie przerywa trwającego gestu.
- Port liczbowy przyjmuje liczbę ze swojego zakresu: AnalogIN 0–10 V, ONEW_SENSOR −55–125 °C, `temp` SmartPanelu
  0–45 °C, `light` 0–100 %.
- Wszystko inne jest odrzucane i liczone, a port się nie zmienia. Wiadomości dłuższe niż 256 B są odrzucane.
- Wyjście publikuje `0`/`1` (DOUT) albo wolty z najwyżej dwoma miejscami po przecinku (AnalogOUT) przy każdej
  zmianie, a wszystkie wyjścia ponownie po połączeniu i po wczytaniu Lua.
- Dostępność: `<prefiks>/status` z flagą retain ma wartość `online` po połączeniu i `offline` jako ostatnia wola
  oraz przed zatrzymaniem.

#### `GET /api/plugins/config?id=mqtt`

Zwraca `name`, `config` (stan wczytania, jak dla `esp32`), `ca_present`, `prefix` (obowiązujący), `limits`
(`channels`, `topic`, `field`, `payload`, `ca_bytes`, `name`) i `channels`.

#### Temat kanału

`topic` to jeden dokładny temat według MQTT 3.1.1 (punkty 1.5.3 i 4.7): od 1 do `limits.topic` (96) **bajtów**
poprawnego UTF-8. Pusty oznacza temat domyślny. Dozwolone są: `/` na początku i na końcu, puste poziomy (`a//b`),
samo `/`, spacje i każdy znak niesterujący, np. `/kc868/temps/28b4c73bb222074a`. Temat zaczynający się od `$` jest
przyjmowany, a strona ostrzega, że brokery go rezerwują. Prefiks z ustawień (`mqtt_prefix`) ma własną, ostrzejszą
regułę.

| Odrzucone | Komunikat |
|---|---|
| pusty | „temat jest pusty” |
| za długi | „temat za długi (max 96 znaków)” |
| `+` albo `#` | „temat nie może zawierać „+” ani „#”” |
| U+0000, znaki sterujące C0, 0x7F, znaki sterujące C1 (U+0080–U+009F) | „temat zawiera znak sterujący” |
| błędny UTF-8 (nadmiarowe kodowanie, surogat, ucięty znak, powyżej U+10FFFF) | „temat nie jest poprawnym UTF-8” |
| nie tekst | „temat musi być tekstem” |

#### `PUT /api/plugins/config?id=mqtt` 🔒

Ciało: `{"name": "…", "channels": [...]}`, `name` opcjonalne, najwyżej `mqtt_file_bytes` płytki. Błąd to 400
z `field` `channels[<n>]` i polskim komunikatem. Bez zmian: `changed: false`, bez zapisu.

Przy zmianie plik jest zapisywany i stosowany według identyfikatorów kanałów:

- kanał niezmieniony zachowuje stan (wartość, czas braku danych, ostatnią publikację), tak samo kanał, w którym
  zmieniło się tylko `name` albo `paused`,
- kanał zmieniony, nowy albo usunięty zaczyna od zera, a jego temat jest subskrybowany albo zwalniany.

Klient zachowuje połączenie. Połączenie restartuje tylko zmiana parametru połączenia w ustawieniach (URL,
użytkownik, hasło, identyfikator klienta, prefiks i temat statusu, keepalive, tryb TLS) albo zmiana CA. Nie
restartuje go zmiana czasu „Brak danych po” ani zapis ustawień, który żadnego z tych parametrów nie zmienia.

Strona usuwa powiązany kanał w dwóch krokach: najpierw `PUT /api/clu/devices` (z `rev`) bez `target` =
`mqtt/<id>` tego portu, potem ten PUT. Nie ma zapisu obejmującego oba pliki, a taka kolejność nigdy nie zostawia
portu wskazującego kanał, którego już nie ma.

#### `PUT /api/plugins/mqtt/ca` 🔒

Ciało: tekst PEM (`text/plain`, do 4096 B, zaczynający się od `-----BEGIN CERTIFICATE-----`). Puste ciało usuwa
`/plugins/mqtt-ca.pem`. Odpowiedź: `{"ok", "ca_present"}`. Plik CA nie jest częścią kopii ustawień.

Trasa nie jest rejestrowana w obrazie bez TLS (`board.features` bez `mqtt_tls`: bramka alarmowa, moduł TF-Bus).
Odpowiada tam 404.

#### Stan: `GET /api/plugins/state` → `mqtt`

Pola kanału w `channels[]`:

| Pole | Znaczenie |
|---|---|
| `id`, `dir`, `name`, `field`, `paused` | jak w konfiguracji |
| `linked` | port wskazuje kanał, niezależnie od tego, czy do niego pasuje |
| `bound` | port wskazuje kanał i pasuje do jego kierunku i typu; kanał działa |
| `sn`, `port` | przy `linked`: port, który wskazuje kanał |
| `issue` | przy `linked`: `none` albo `kind_mismatch` (port nie pasuje do kierunku albo typu) |
| `unit` | przy `linked`: `°C`, `%`, `V` albo puste, według wartości portu |
| `gestures` | `true` dla wejścia powiązanego z wejściem binarnym (DIN, przycisk SmartPanelu): przyjmuje też gesty naciśnięcia (Wartości wyżej) |
| `topic` | subskrybowany temat każdego niewstrzymanego wejścia: temat portu przy powiązaniu, w innym razie własny temat kanału. Puste, gdy kanał nie ma tematu, i dla wyjścia |
| `sensor`, `sensor_connected`, `sensor_lost` | dla wejścia powiązanego z portem temperatury czujnika ONE_WIRE: `sensor` = `true`; obiekt dostał zgłoszenie podłączenia; wiadomości nie przychodzą dłużej niż `mqtt_timeout_s` |
| `has_value`, `value` | ostatnia poprawna wartość wejścia albo ostatnio opublikowana wartość wyjścia (bez otaczającego JSON) |
| `age_s` | sekundy od tej wartości |
| `errors`, `last_error` | licznik i przyczyna ostatniego błędu |
| `rejected` | ostatnia wiadomość wejścia została odrzucona; przyczyna jest w `last_error` |

Obok `channels[]` są `binding_issue_count` i `binding_issues[]`, jak dla `esp32`.

Wejście bez powiązania też odbiera wiadomości i pokazuje ostatnią wartość. Tylko wejście powiązane steruje portem
modułu i liczy się do „brak danych”. Strona pokazuje „ostatnią wartość” wejścia jako `value` z `unit` i wiekiem
(„21,4 °C · 12 s temu”), „brak danych”, gdy wartości nie ma, i „wstrzymany” dla kanału wstrzymanego.

Gdy MQTT jest wyłączone w ustawieniach, wtyczka nie trzyma stanu roboczego: `channels[]` jest puste, a status
podaje wyłączenie. Gdy MQTT jest włączone, ale nie działa z powodu pamięci, `last_error` to:

- `no_memory` – nie udało się przydzielić stanu wtyczki,
- `low_memory` – wolny wewnętrzny RAM był poniżej progu startu sesji płytki (50 KB na KC868-A8, 32 KB na płytkach
  z ESP32-S3). Sprawdzenie jest powtarzane co 5 s i nigdy nie biegnie w trakcie żądania WWW, tylko czeka na jego
  koniec.

Wejście, które odebrało wiadomość, ma dodatkowo pola wyboru pola JSON:

- `message` – `{"text", "truncated", "age_s"}`: ostatnia wiadomość, poprawna albo nie, ucięta do
  `mqtt_last_payload_bytes` płytki na granicy znaku UTF-8; bajty spoza tekstu są zastąpione znakiem `?`,
- `fields[]` – gdy wiadomość jest obiektem JSON: ścieżki z kropkami do jej wartości, najwyżej 16. Uwzględniane są
  tylko wartości dostępne przez nazwy obiektów; tablice, nazwy z kropką i ścieżki dłuższe niż limit pola są
  pomijane. `fields_more` informuje, że ścieżek było więcej,
- `field_hint` – przy `rejected` z przyczyną `field_missing`: „W ostatniej wiadomości nie ma pola „temp” –
  dostępne: temperature, humidity”, a gdy wartości nie ma: „… – wiadomość nie ma pól z wartością”. Lista, która
  się nie mieści, kończy się na „, …”.

`mqtt.listen` opisuje podsłuch tematów: `max_topics`, `payload_bytes`, `min_s`, `max_s`, `active`, `no_memory`
(ostatni start nie znalazł pamięci). W trakcie podsłuchu są też `topic` (filtr), `subscribed`, `shared` (kanał
wejściowy ma tę samą subskrypcję), `remaining_s`, `dropped` (wiadomości na nowych tematach po zapełnieniu listy)
i `topics[]` – `{"topic", "payload", "truncated", "age_s", "count"}` w kolejności pierwszego pojawienia się.

#### `POST /api/plugins/mqtt/listen` 🔒

Trasa jest rejestrowana tylko w obrazach z funkcjami `clu` i `mqtt`, więc nie ma jej w obrazie modułu TF-Bus.

Ciało `{"topic": "zigbee2mqtt/+", "duration_s": 120}` uruchamia podsłuch i zastępuje trwający. `{"stop": true}`
go kończy. Odpowiedź: `{"ok": true}`; zadanie `cluio` stosuje żądanie w najbliższym obiegu.

Błędy:

- 400 z `field` `topic`: „wpisz temat”, „temat za długi” (ponad 96 B), „+ i # muszą być całym poziomem tematu,
  # tylko na końcu”, „pierwszy poziom tematu musi być nazwą (np. zigbee2mqtt/#)”,
- 400 dla `duration_s` spoza 60–300: „czas podsłuchu: od 1 do 5 minut”,
- 409 „MQTT jest wyłączone”,
- 503 „openClu zajęty – spróbuj za chwilę”.

#### Kopia ustawień

`/api/config/backup` zawiera plik wtyczki w `plugins.mqtt`. Przywracanie sprawdza go tak samo jak PUT. Limit
ciała `POST /api/config` podaje `GET /api/config` → `limits.config_body` (36 864 B na płytkach z ESP32-S3,
6 144 B na KC868-A8); mieści on kopię z największym plikiem MQTT i Modbus. Strona sprawdza ten limit przed
wysłaniem.

### Wtyczka 1-Wire

Plik `/plugins/onewire.json` ma schemat 2 (opis w części „Pliki magistral”). Nadal czytany jest też schemat 1:

```json
{"type": "onewire", "name": "1-Wire", "schema": 1, "board": "waveshare-s3-lcd43", "enabled": true, "gpio": 6}
```

`enabled` (bool, wymagane) włącza magistralę. `gpio` (0–254) jest wymagane przy włączonej magistrali i musi być
pinem z tabeli płytki z możliwością 1-Wire, nigdy pinem rozruchowym.

Czujnik wiąże się przez port `temp` modułu `ONE_WIRE` z `target` = `onewire/<rom>`. `<rom>` to 16 małych cyfr
szesnastkowych numeru ROM w kolejności z magistrali (najpierw rodzina, na końcu CRC), np.
`onewire/2851a3f20b0000c4`.

Wtyczka trzyma stan roboczy tylko wtedy, gdy magistrala jest włączona w pliku. Przy wyłączonej stan nie wymienia
czujników ani nieprawidłowych powiązań, `enabled` jest `false`, a `config` podaje stan wczytania pliku. Gdy
magistrala jest włączona, ale nie udało się przydzielić pamięci na stan, `state` to `driver_error`, a dziennik
podaje brak pamięci.

`GET /api/plugins` wymienia `onewire` (`enabled`, `config`, `channels` = liczba czujników w tabeli,
`binding_issues`, `level`) i jego typ.

#### `GET /api/plugins/config?id=onewire`

Zwraca:

- `name`, `config` (stan wczytania, jak dla `esp32`),
- `buses[]` – `{"id", "enabled", "gpio"}` każdej magistrali (`gpio` tylko wtedy, gdy jest ustawione),
- `enabled`, `gpio` – dane pierwszej magistrali; pola przestarzałe, zachowane dla zgodności (`gpio` nie ma, gdy
  magistrali brak),
- `pins[]` – `gpio`, `connector`, `esp32_in_use` (pinu używa teraz kanał ESP32),
- `limits` – `sensors` 20, `period_s` 10, `lost_after_reads` 3.

#### `PUT /api/plugins/config?id=onewire` 🔒

Ciało `{"name": "…", "enabled": true, "gpio": 6}` dotyczy pierwszej magistrali; `name` i `gpio` są opcjonalne.
Pozostałe magistrale zostają bez zmian, a listę magistral zmienia `PUT /api/board/buses`.

- 400: „pole „enabled” musi być true albo false”; dla pinu (`field` `gpio`): „wybierz pin magistrali 1-Wire”,
  „ten pin nie może być magistralą 1-Wire”, „ten pin ma już inna magistrala 1-Wire”.
- 409 (`field` `gpio`): „ten pin jest kanałem wtyczki ESP32 – najpierw ustaw ten kanał na „wyłączony””.
- Bez zmian: `changed: false`, bez zapisu.
- Zmiana: plik jest zapisywany (błędy jak dla `esp32`), a magistrala od razu uruchamia się ponownie na
  wskazanym pinie.

#### `POST /api/plugins/onewire/scan` 🔒

Bez ciała. Odpowiedź: `200 {"ok": true, "queued": true}` albo `409` „wtyczka 1-Wire jest wyłączona”, gdy żadna
magistrala nie jest włączona. Skanuje każda włączona magistrala, po zakończeniu trwającego cyklu odczytu.
Magistrale pracują na zmianę, po jednej operacji. Od 1.39.0 każda magistrala skanuje się też sama co 60 s
(A-131), więc to żądanie jest potrzebne tylko, gdy wynik ma być od razu. Wynik jest w `/api/plugins/state`
i w `/api/status` (`onewire.buses[]`; `onewire.last_scan_*` opisuje najnowszy zakończony skan dowolnej magistrali).

#### `GET /api/plugins/onewire/sensors`

Kandydaci do tabeli „Czujniki 1-Wire” modułu-huba w zakładce „Moduły”. Tylko odczyt.

```json
{"limits": {"per_hub": 25, "total": 160},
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

- `limits.per_hub` – liczba czujników na jednym module-hubie (25, A-30; do 1.38.1: 20). `limits.total` – liczba
  czujników 1-Wire na sterowniku (160, jak w CLU). Oba to limity płytki (`board.limits`).
- `buses[]` – każda skonfigurowana magistrala w postaci z `/api/status` → `onewire.buses[]`. `bus` to pole
  przestarzałe: sumy ze wszystkich magistral z najgorszym stanem.
- `candidates[]` – jeden kandydat na numer ROM termometru. Najpierw termometry z tabeli magistrali (układy innej
  rodziny są pomijane), potem kanały wejściowe MQTT typu `temperature`. Kanał, którego temat (ostatni poziom) albo
  ścieżka pola (ostatnia nazwa) jest numerem ROM termometru (16 cyfr szesnastkowych, poprawne CRC, rodzina 0x28,
  0x10 albo 0x22), dołącza do kandydata z magistrali o tym samym ROM jako jego drugie źródło.
- `rom`, `sn`, `family`, `name` są tylko przy kandydacie z numerem ROM. `sn` to numer, który CLU nadaje
  czujnikowi: młodsze 32 bity ROM (F-82). `name` to nazwa, którą strona nadaje urządzeniu w `devices.json`:
  `1W <rom>`. Kandydat bez tych pól to kanał MQTT, który nie wskazuje ROM; strona pyta wtedy o ROM albo SN.
- `duplicate` – drugi kanał MQTT z numerem ROM, który już jest na liście.

Źródło `bus`:

- `bus`, `gpio` – magistrala, w której tabeli jest czujnik,
- `found` – czujnik znaleziony przez skan,
- `present`, `lost` – `lost` po 3 nieudanych cyklach odczytu, po 60 s każdy,
- `temp`, `age_s` – przy `has_value`.

Źródło `mqtt`:

- `topic` – temat obowiązujący przy powiązaniu, w innym razie własny temat kanału; pusty, gdy tematu nie ma,
- `paused`,
- `timeout_s` – czas „brak danych” z ustawienia `mqtt_timeout_s`, wspólny dla wszystkich kanałów; 0 oznacza, że
  czujnik nigdy nie jest uznawany za zgubiony,
- `lost` – kanał jest powiązany z czujnikiem, a wiadomości nie przychodzą dłużej niż `timeout_s`,
- `value` (tekst), `age_s` – przy `has_value`.

#### `GET /api/plugins/onewire/check?id=<tekst>`

Sprawdza identyfikator termometru wpisany ręcznie. 16 cyfr szesnastkowych to ROM (sprawdzane są CRC i rodzina
termometru), same cyfry to SN (1–4294967295, różny od `panel_sn`). Spacje na końcach są pomijane.

Odpowiedź 200:

```json
{"ok": true, "kind": "rom", "sn": 2990262196, "rom": "28b4c73bb222074a", "name": "1W 28b4c73bb222074a"}
```

`kind` to `rom` albo `sn`. `rom` jest tylko dla ROM. Dla SN `name` to `1W <sn>`.

Błędy 400 (`field` `id`):

- „wpisz ROM termometru (16 znaków szesnastkowych) albo jego numer seryjny”,
- „to nie jest ROM (16 znaków szesnastkowych) ani numer seryjny (same cyfry)”,
- „ROM ma złą sumę kontrolną (CRC) – sprawdź, czy nie ma literówki”,
- „ten ROM nie jest termometrem DS18B20, DS18S20 ani DS1822”,
- „numer seryjny nie może być 0”,
- „numer seryjny musi być z zakresu 1…4294967295”,
- „to numer seryjny tego sterownika (CLU)”.

To, czy SN jest zajęty przez inne urządzenie, sprawdza strona na liście, którą edytuje, oraz
`PUT /api/clu/devices`.

#### `GET /api/plugins/onewire/calibration`

Korekta wskazań termometrów (A-109). Wartość, którą podaje czujnik, to `a · t + b`, gdzie `t` jest uśrednionym
odczytem w °C. Wynik jest zaokrąglany do 0,01 °C dla obiektu modułu i do 0,1 °C dla strony i MQTT. Czujnik,
którego nie ma w tabeli albo którego wpis jest wyłączony, podaje odczyt bez zmian.

```json
{"enabled": true, "active": true, "pending": false, "no_memory": false, "file": "ok", "count": 10,
 "applied": 10, "max": 20, "a_min": 0.5, "a_max": 1.5, "b_min": -10, "b_max": 10,
 "items": [{"id": "2865f502612206c6", "a": 0.984573, "b": 1.093883, "enabled": true}]}
```

| Pole | Znaczenie |
|---|---|
| `enabled` | ustawienie `ow_calibration` w postaci, w jakiej przyjęła je wtyczka |
| `active` | tabela jest w pamięci i jest stosowana. Tylko przy `enabled`; przy wyłączonej korekcie nic nie jest przydzielane |
| `pending` | zmiana ustawienia albo zapis czeka na wtyczkę; trzeba odczytać ponownie za chwilę. Pole jest `true`, dopóki nowa tabela nie zacznie działać, więc GET zaraz po udanym PUT pokazuje `pending` = `true` albo już nowe `count` i `applied` |
| `no_memory` | nie udało się przydzielić pamięci na tabelę |
| `file` | tylko przy `active`: wynik odczytu `/plugins/onewire-cal.json`: `missing` (brak pliku, pusta tabela), `ok`, `invalid` (nie JSON albo błędna treść, pusta tabela), `read_error`, `no_files` |
| `count`, `applied` | liczba wpisów i liczba wpisów włączonych |
| `max` | pojemność tabeli, czyli limit czujników płytki: 20 na KC868-A8, 160 na płytkach z ESP32-S3 |
| `a_min`, `a_max`, `b_min`, `b_max` | dopuszczalne zakresy współczynników |
| `items` | tylko przy `active` |

#### `PUT /api/plugins/onewire/calibration` 🔒

Ciało: `{"items": [{"id", "a", "b", "enabled"}]}`, najwyżej `max` wpisów i najwyżej 128 + 100 · `max` bajtów.

- `id` – ROM termometru: 16 cyfr szesnastkowych (wielkość liter dowolna), poprawne CRC, rodzina 0x28, 0x22 albo
  0x10. Ten sam `id` nie może wystąpić dwa razy.
- `a` – od 0,5 do 1,5; `b` – od −10 do 10 °C. Wartości graniczne są przyjmowane.
- `enabled` – bool.

Cała tabela jest zastępowana. Zapis do `/plugins/onewire-cal.json`
(`{"type": "onewire-cal", "schema": 1, "items": [...]}`, współczynniki z sześcioma miejscami po przecinku) jest
atomowy, a wtyczka czyta plik ponownie w najbliższym obiegu. Tabela jest przyjmowana także przy wyłączonym
`ow_calibration` i zaczyna działać po włączeniu ustawienia.

Odpowiedzi:

- `200 {"ok": true, "count": n, "enabled": bool}`,
- `400` z `field` (`items`, `items[2].id`, `items[2].a` itd.): „współczynnik a musi być liczbą od 0,5 do 1,5”,
  „przesunięcie b musi być liczbą od -10 do 10 °C”, „błędny ROM termometru (16 cyfr szesnastkowych z poprawną
  sumą CRC)”, „ten czujnik jest już na liście”, „pole „enabled” musi być true albo false”, „za dużo czujników –
  płytka obsługuje mniej”, „brak listy „items””, „wpis korekty musi być obiektem”,
- `503`, gdy zapis plików jest zajęty,
- `500` „brak pamięci” albo „zapis pliku nieudany”.

#### Stan: `GET /api/plugins/state` → `onewire`

- `buses[]` – jak w `/api/status`.
- `awaiting_sensors` – od 1.39.0, jak w `/api/status`: zakładka „Źródła” pokazuje wtedy pustą magistralę jako
  „brak czujników” ze zgaszoną diodą, nie jako ostrzeżenie.
- `sensors[]`:

  | Pole | Znaczenie |
  |---|---|
  | `rom`, `family` | numer ROM i rodzina: `ds18b20`, `ds18s20`, `other` |
  | `bus`, `gpio` | magistrala czujnika |
  | `clu_sn` | SN, który CLU nadaje czujnikowi (młodsze 32 bity numeru) |
  | `found` | znaleziony przez skan |
  | `bound`, `sn` | powiązany; SN powiązanego modułu ONE_WIRE |
  | `present` | ostatni cykl odczytu dał temperaturę |
  | `lost` | termometr nie odpowiedział w 3 cyklach odczytu z rzędu |
  | `has_value`, `temp`, `bits`, `age_s` | `temp` w °C z jednym miejscem po przecinku: wartość zgłaszana obiektowi, czyli średnia z 3 ostatnich poprawnych odczytów (D-42). `temp`, `bits` i `age_s` są tylko przy `has_value` |
  | `corrected` | przy `has_value`: działa włączony wpis korekty; `temp` jest wtedy wartością skorygowaną |
  | `raw_temp` | tylko przy `corrected`: ten sam odczyt przed korektą |
  | `errors`, `last_error` | licznik błędów; `ok`, `no_response`, `all_zero`, `crc`, `unsupported` |

- `binding_issue_count`, `binding_issues[]` – jak dla `esp32`: `bad_target` dla tekstu ROM, który nie jest
  poprawnym numerem, `kind_mismatch` dla portu innego niż temperatura modułu ONE_WIRE, `channel_disabled` przy
  wyłączonej wtyczce.

### Wtyczka Modbus

Tylko obraz eksperymentalny (flaga kompilacji `OPENCLU_EXPERIMENTAL_BUILD`, od 1.34.0): w obrazie publicznym
funkcje `rs485` i `modbus` są wyłączone, tej sekcji i jej tras nie ma (jak na płytce bez tych funkcji).

Plik `/plugins/modbus.json` (płytki z funkcjami `rs485` i `modbus`):

```json
{"type": "modbus", "schema": 1, "name": "Modbus", "board": "waveshare-s3-lcd43",
 "channels": [{"id": "temp-zasilania", "name": "Temperatura zasilania", "bus": "rs485-1", "dev": 2,
               "reg_type": "holding", "reg": 32, "data": "float", "width": 32, "endian": "le_be",
               "bit_width": 0, "bit_pos": 0, "divisor": "10", "period_ms": 1000, "paused": false}]}
```

| Pole | Znaczenie |
|---|---|
| `id` | klucz powiązania `modbus/<id>`, 1–16 znaków `[a-z0-9-]`; pominięty jest tworzony z `name` tak jak identyfikator MQTT |
| `name` | nazwa wyświetlana, najwyżej 32 bajty, bez znaków sterujących (domyślnie `""`) |
| `bus` | `rs485-1` albo `rs485-2`; przy zapisie magistrala musi być na liście magistral i być włączona |
| `dev` | adres urządzenia 1–247 |
| `reg_type` | `coil`, `discrete`, `holding`, `input` |
| `reg` | adres protokołu 0–65535, liczony od 0. Jeśli instrukcja urządzenia numeruje rejestry od 1, trzeba podać numer − 1. Rejestry wartości muszą się kończyć najpóźniej na 65535 |
| `data`, `width` | `unsigned` (domyślnie), `signed`, `float`; 16 (domyślnie), 32, 48, 64 bity (`float` tylko 32 i 64) |
| `endian` | kolejność słów × bajtów: `be_be` (0), `le_be` (1, domyślnie, tak jak w Object Managerze), `be_le` (2), `le_le` (3). `le_be` oznacza młodsze słowo jako pierwsze |
| `bit_width`, `bit_pos` | pole bitowe 0–64 (0 = cała wartość) i jego pozycja 0–63. Pola bitowego nie łączy się z `float` |
| `divisor` | tekst dziesiętny różny od 0 (domyślnie `"1"`): wartość = surowa / dzielnik, zapisywana surowa = wartość × dzielnik |
| `period_ms` | 0 albo 100–3600000 (domyślnie 1000). Wejście: okres odczytu; 0 = tak często, jak pozwala magistrala. Wyjście: 0 = zapis tylko przy zmianie, wartość większa od 0 = także ponowny zapis co okres |
| `paused` | `true`: kanał nie jest czytany ani zapisywany; wejście nigdy nie przechodzi w „brak danych” |

`GET /api/plugins/config?id=modbus` zwraca:

```json
{"id", "type", "name", "board", "config",
 "limits": {"channels", "name", "period_min_ms", "period_max_ms"},
 "buses": [{"id", "name", "enabled"}],
 "channels": [...]}
```

`channels` zawiera wszystkie pola kanałów.

`PUT /api/plugins/config?id=modbus` 🔒 – ciało `{"name": "…", "channels": [...]}`, `name` opcjonalne, najwyżej
12288 B:

- 400 z `field` `channels[i]` i tekstem reguły, np. „za dużo kanałów Modbus: najwyżej {n} na tej płytce”,
  „magistrala RS485 jest wyłączona – włącz ją na stronie „Płytka””, „nie ma takiej magistrali RS485 – dodaj ją na
  stronie „Płytka””,
- 503, gdy lista magistral jest zajęta,
- `{"ok": true, "changed": false}` bez zmian,
- w innym razie plik jest zapisywany i stosowany od razu (`changed` = `true`).

`GET /api/plugins` wymienia `modbus` (`enabled` = wtyczka ma kanały, `channels`, `binding_issues`).

`GET /api/plugins/state` → `modbus`:

```json
{"channels": [{"id": "temp-zasilania", "bound": true, "linked": true, "sn": 100000004, "port": "ain0",
               "issue": "none", "output": false, "paused": false, "has_value": true, "value": 4.5, "age_s": 1,
               "errors": 0, "last_error": "none", "last_exception": 0}],
 "no_data": 0, "binding_issue_count": 0, "binding_issues": []}
```

| Pole | Znaczenie |
|---|---|
| `linked` | port wskazuje kanał |
| `bound` | port wskazuje kanał i typ rejestru do niego pasuje; w innym razie `issue` = `kind_mismatch` |
| `output` | kanał powiązany z DOUT albo AnalogOUT (zapisywany) |
| `value` | wejście: ostatnia poprawna wartość w jednostkach portu (DIN 0/1, AnalogIN w woltach); wyjście: ostatnia zapisana wartość |
| `has_value` | `false` przed pierwszą odpowiedzią i po czasie „brak danych”, czyli po max(3 × okres, 10 s) |
| `last_error` | `none`, `timeout`, `crc`, `frame`, `exception` (kod w `last_exception`), `aborted`, `queue_full`, `bus_off`, `out_of_range` |

`binding_issues` są takie jak dla ESP32, z `target` = `modbus/...`.

## Modbus na stronie Przegląd (`/api/status` → `modbus`)

Tylko obraz eksperymentalny (flaga kompilacji `OPENCLU_EXPERIMENTAL_BUILD`, od 1.34.0): w obrazie publicznym
funkcje `rs485` i `modbus` są wyłączone, tej sekcji i jej tras nie ma (jak na płytce bez tych funkcji).

| Pole | Znaczenie |
|---|---|
| `channels` | kanały z pliku |
| `bound` | kanały powiązane |
| `no_data` | powiązane wejścia bez danych (wstrzymane nie są liczone) |
| `failing` | powiązane kanały, których ostatnie zapytanie albo wartość się nie powiodły |
| `binding_issues` | powiązania `modbus/...` z nieprawidłowością |
| `errors` | nieudane zapytania i odrzucone wartości od startu |
| `no_memory` | kanały są skonfigurowane, ale zabrakło pamięci na ich stan |
| `config` | stan wczytania `/plugins/modbus.json` |

Pozycje na stronie Przegląd (obszar „Wtyczki”):

- „Kanały Modbus nie działają” – plik nie jest używany (ostrzeżenie) albo brak pamięci (błąd),
- „Modbus: kanały bez odpowiedzi” – „{n} z {m} kanałów nie mają wartości: {nazwy}”; nazwy pochodzą
  z `/api/plugins/state`,
- „Błędy kanałów Modbus” i „Błędne podpięcia kanałów Modbus” – ostrzeżenia.

## 1-Wire na stronie Przegląd (`/api/status` → `onewire`)

| Pole | Znaczenie |
|---|---|
| `enabled`, `gpio` | obowiązująca konfiguracja: włączona magistrala i pin pierwszej magistrali. `gpio` nie ma, gdy magistrali brak; pole przestarzałe |
| `level` | `off`, `ok`, `warn` (zgubione czujniki, błędy CRC, nieprawidłowe powiązania, za dużo urządzeń, ROM na dwóch magistralach), `err` (stan magistrali inny niż `ok`) |
| `buses` | jeden wpis na skonfigurowaną magistralę: `{"id", "gpio", "state", "sensors", "present", "lost", "crc_errors", "scanning", "too_many", "duplicate_roms"}`. `state` ma wartości pola `bus`. `duplicate_roms` to numery ROM z ostatniego skanu, które czyta już inna magistrala (zostają przy tamtej). Strona Status pokazuje usterki każdej magistrali jako „1-Wire ow2 (GPIO13): …” |
| `duplicate_roms` | suma `duplicate_roms` wszystkich magistral |
| `bus` | najgorszy stan włączonych magistral; pole przestarzałe. Wartości opisane niżej |
| `sensors`, `present`, `lost`, `bound`, `unsupported` | wpisy w tabeli; odpowiadające teraz; termometry, które nie odpowiedziały w 3 cyklach z rzędu; powiązane z portem; urządzenia innej rodziny |
| `crc_errors`, `read_errors` | błędne CRC (scratchpad albo ROM); odczyty bez odpowiedzi. Oba liczone od startu |
| `scanning`, `scanned` | skan czeka albo trwa; od startu zakończył się co najmniej jeden skan |
| `last_scan_age_s`, `last_scan_found`, `last_scan_result` | przy `scanned`: sekundy od skanu, liczba znalezionych urządzeń, wynik: `done`, `no_devices`, `bus_error`, `crc_error`, `found` (osiągnięto limit kroków) |
| `too_many` | ostatni skan znalazł na magistrali więcej niż 25 urządzeń (do 1.38.1: 20) albo osiągnięto limit czujników płytki |
| `binding_issues`, `config` | powiązania `onewire/...` z nieprawidłowością; stan wczytania `/plugins/onewire.json` |
| `awaiting_sensors` | od 1.36.1: `true`, gdy od startu nie znaleziono żadnego czujnika i żaden nie jest skonfigurowany ani powiązany (brak pliku `/plugins/onewire.json`, `config` `missing`, `sensors` 0). Pusta magistrala (`no_devices`) jest wtedy informacją „brak czujników”: `level` `ok`, bez usterki `onewire.busDead`, bez powiadomienia, `/health/ready` bez powodu `onewire:`. Tabela czujników jest w RAM: po restarcie magistrala, której czujniki były tylko znalezione skanem (nie ma ich w pliku ani w powiązaniach), pokazuje „brak czujników”, dopóki skan ich nie znajdzie. Gdy czujnik jest skonfigurowany, powiązany albo był widziany od startu, pusta magistrala jest usterką |
| `calibration` | korekta termometrów: `{"enabled", "active", "pending", "no_memory", "file", "count", "applied", "max"}`, jak w `GET /api/plugins/onewire/calibration` |
| `lost_sensors` | powiązane czujniki, które są zgubione, z obu źródeł: `{"sn", "source": "bus", "rom", "bus"}` (magistrala przestała odpowiadać) i `{"sn", "source": "mqtt", "topic"}` (wejście MQTT powiązane z czujnikiem nie dostało poprawnej wiadomości dłużej niż czas „brak danych”). `sn` to urządzenie ONE_WIRE |
| `new_sensors` | od 1.39.0 (A-131): termometry powiązane w openClu (wpis `ONE_WIRE` ze źródłem `onewire/<rom>`), dla których wczytany projekt nie ma obiektu `ONEW_SENSOR` o tym numerze seryjnym: `{"rom", "hub_sn"}` (`hub_sn` = numer seryjny modułu-huba). Najwyżej 25; strona pokazuje dla każdego ostrzeżenie „Nowy termometr <ROM> podłączony – wykonaj discovery w projekcie Grenton (Object Manager)”, które znika, gdy OM wyśle projekt z tym czujnikiem. Sprawdzane co 5 s; to nie usterka i nie idzie do powiadomień. Pusta tablica, gdy widok jest niedostępny |
| `new_hubs` | od 1.39.0: numery seryjne modułów `DIGITAL_INPUT_MINI_FM`, które dodało wiązanie automatyczne (gdy lista nie miała huba, op. 2026-12-02) i które niosą jeszcze nowy termometr; strona pokazuje „Nowy moduł 1-Wire <SN> dodany – wykonaj discovery w projekcie Grenton (Object Manager)”. Pamiętane tylko do restartu |
| `new_sensors_total` | od 1.39.0: liczba wszystkich takich termometrów (także ponad 25 z `new_sensors`) |
| `unbound_new` | od 1.39.0 (A-131): termometry z ostatniego skanu, których wiązanie automatyczne nie dopisało do listy modułów: `{"rom", "reason"}`, `reason`: `no_hub` (brak huba, a nowego nie wolno dodać: stały zestaw modułów płytki), `hub_full` (każdy hub ma 25 czujników, A-30), `list_full` (160 czujników, pełna lista albo limit modułów płytki), `no_memory` (brak pamięci na wpis), `save_failed` (lista nie przeszła kontroli albo zapisu; ponowna próba przy następnym skanie). Najwyżej 25; lista jest zastępowana po każdym pełnym skanie |

Stany magistrali (`bus`, `buses[].state`), od najgorszego: `driver_error`, `pin_conflict`, `no_pin`, `bus_error`,
`no_devices`, `ok`:

| Stan | Znaczenie |
|---|---|
| `off` | magistrala wyłączona |
| `no_pin` | nie ustawiono pinu |
| `pin_conflict` | pin jest też kanałem ESP32; żadna ze stron go nie używa |
| `driver_error` | RMT nie wystartował; próba jest ponawiana co 30 s |
| `no_devices` | brak impulsu obecności: nic nie jest podłączone albo brakuje rezystora podciągającego 4,7 kΩ |
| `bus_error` | magistrala nie odpowiada poprawnie |
| `ok` | działa |

Strona Status ostrzega „Korekta termometrów 1-Wire nie działa”, gdy korekta jest włączona (`enabled`), nie czeka
(`pending` = `false`) i ma `no_memory` albo `file` równe `invalid`, `read_error` lub `no_files`. Odczyty
przechodzą wtedy bez korekty. Zgubione czujniki strona pokazuje jako „Zgubione czujniki 1-Wire”, także przy
wyłączonej magistrali.

## Magistrale RS485 (`/api/status` → `rs485`, `GET /api/plugins/state` → `rs485`)

Tylko obraz eksperymentalny (flaga kompilacji `OPENCLU_EXPERIMENTAL_BUILD`, od 1.34.0): w obrazie publicznym
funkcje `rs485` i `modbus` są wyłączone, tej sekcji i jej tras nie ma (jak na płytce bez tych funkcji).

Jeden wpis na skonfigurowaną magistralę (`/plugins/rs485-<n>.json`). Obie odpowiedzi zawierają tę samą tablicę:

```json
[{"id": "rs485-1", "state": "ok", "tx_frames": 120, "rx_frames": 118, "timeouts": 2, "crc_errors": 0,
  "frame_errors": 0, "exceptions": 0, "last_error": "timeout", "last_error_age_s": 35, "last_device": 7,
  "slave": false, "slave_map_failed": false}]
```

| Pole | Znaczenie |
|---|---|
| `id` | `rs485-<n>` (pozycja na liście + 1) |
| `state` | `off` (wyłączona w pliku), `ok` (sterownik UART zainstalowany), `driver_error` (wywołanie UART z ESP-IDF się nie powiodło; instalacja jest ponawiana co 30 s, a błąd w trakcie transakcji przerywa zadania magistrali), `pin_conflict` (piny albo jednostka UART kolidują z inną wtyczką; magistrala pozostaje wyłączona) |
| `tx_frames`, `rx_frames` | wysłane ramki zapytań; pełne odpowiedzi z poprawnym CRC (zwykłe i wyjątki). Liczone od startu sterownika |
| `timeouts` | transakcje bez pełnej odpowiedzi w czasie |
| `crc_errors` | błędne CRC |
| `frame_errors` | błędny adres urządzenia, funkcja, liczba bajtów albo powtórzone pole |
| `exceptions` | odpowiedzi wyjątku Modbus |
| `last_error` | `none`, `timeout`, `crc`, `frame`, `exception` – ostatnia nieudana transakcja (przerwana nie jest liczona) |
| `last_error_age_s`, `last_device` | sekundy od tego błędu i adres urządzenia, którego dotyczył; `null`, gdy `last_error` to `none` |
| `slave` | `true`, gdy magistrala pracuje w roli slave bramki Modbus (obiekt ModbusSlaveConfigRTU, opis: wewnętrzna specyfikacja GATE MODBUS, poza kopią publiczną) |
| `slave_map_failed` | `true`, gdy ostatniej mapy rejestrów slave nie udało się zapisać z braku pamięci; próba jest ponawiana |

W roli slave liczniki liczą zapytania mastera: `rx_frames` to zapytania z poprawnym CRC do obsługiwanego adresu
albo rozgłoszeniowe (ramki do innych adresów, czyli ruch innego urządzenia slave, nie są liczone), `tx_frames`
to odpowiedzi, `crc_errors` i `frame_errors` to uszkodzone zapytania, `exceptions` to odpowiedzi wyjątku,
a `last_device` to adres, do którego skierowano zapytanie.

Liczniki zaczynają od 0 przy każdym starcie sterownika (włączenie, zmiana pinów, restart).

Strona Status pokazuje:

- magistralę, która nie działa, jako błąd „RS485 rs485-1 nie działa” („Sterownik UART nie wystartował.” albo
  „pin w konflikcie”, akcja „Płytka”),
- wzrost `timeouts` od poprzedniego statusu jako ostrzeżenie „RS485 rs485-1: brak odpowiedzi” („{n} zapytań bez
  odpowiedzi, ostatnie {wiek} temu (urządzenie {adres}).”, akcja „Płytka”),
- w pozostałych przypadkach błędy transmisji jako „RS485 rs485-1: błędy transmisji”: ostrzeżenie, gdy ostatni
  błąd jest młodszy niż 10 minut, potem informacja,
- przy `slave_map_failed` błąd „RS485 {id}: mapa rejestrów slave nie zapisana” („Brak pamięci na mapę rejestrów
  obiektów ModbusSlaveRTU – master Modbus ich nie odczyta.”, akcja „Płytka”).

Karta RS485 w zakładce „Płytka” pokazuje `tx_frames`, `timeouts`, `crc_errors` i wiek ostatniego błędu.

## MQTT na stronie Przegląd (`/api/status` → `mqtt`)

| Pole | Znaczenie |
|---|---|
| `enabled`, `settings_valid`, `running`, `connected` | MQTT włączone w ustawieniach; URL i prefiks są poprawne, a w trybie `ca` jest plik CA; klient uruchomiony; połączony |
| `level` | `off`, `ok`, `warn` (połączony, ale z nieprawidłowością), `err` (włączony, ale niepołączony, albo błędne ustawienia) |
| `tls`, `tls_insecure`, `ca_present` | adres `mqtts://`; `mqtts://` z trybem `none` (ostrzeżenie na stronie Przegląd); plik CA jest obecny |
| `last_error`, `last_error_age_s` | przyczyna ostatniego błędu (lista niżej) i sekundy od niego |
| `rx_per_s`, `tx_per_s` | wiadomości odebrane i opublikowane w ostatniej pełnej sekundzie (znacznik w nagłówku strony) |
| `rx_per_min`, `tx_per_min` | to samo dla ostatniej pełnej minuty; strona pokazuje te wartości, gdy obie wartości sekundowe są równe 0 |
| `rx_total`, `tx_total`, `connects` | liczniki od startu |
| `flapping` | co najmniej 4 połączenia w ciągu 5 minut: broker rozłącza openClu, np. przez zdublowany identyfikator klienta. Poziom `warn`, pozycja „Broker rozłącza openClu” |
| `decode_errors`, `last_decode_error` | odrzucone wiadomości i przyczyna ostatniej: `empty`, `too_long`, `not_json`, `field_missing`, `not_binary`, `not_number`, `out_of_range`, `gesture_busy` |
| `last_decode_error_age_s`, `decode_errors_recent` | sekundy od ostatniego odrzucenia (tylko przy `decode_errors` > 0); ostatnie odrzucenie jest młodsze niż 10 minut (tylko wtedy poziom `warn` i pozycja na stronie Przegląd) |
| `publish_failed`, `publish_failed_recent` | wiadomości odrzucone przez klienta; ostatnia odmowa jest młodsza niż 10 minut (poziom i pozycja na stronie Przegląd) |
| `events_dropped` | odebrane zdarzenia utracone przez pełną kolejkę |
| `field_missing[]` | kanały wejściowe, których ostatnia wiadomość nie miała wskazanego pola: `{"id", "name", "field", "fields", "fields_more", "field_hint"}`, jak w `/api/plugins/state`. Strona Status proponuje każde z pól do wyboru |
| `channels`, `no_data`, `binding_issues` | liczba kanałów; powiązane wejścia bez danych (wstrzymane nie są liczone); powiązania `mqtt/...` z nieprawidłowością, także port niepasujący do typu kanału |
| `mirror_ports`, `mirror_no_memory` | liczba portów w lustrze (0, gdy oba przełączniki lustra są wyłączone); przełącznik lustra jest włączony, ale zabrakło pamięci (błąd „Lustro: brak pamięci”) |
| `temps_sensors`, `temps_period_s` | poprawne czujniki opublikowane w ostatniej rundzie temperatur i okres publikacji; oba 0 przy wyłączonych temperaturach |
| `config`, `prefix` | stan wczytania `/plugins/mqtt.json`; obowiązujący prefiks tematów |

W obrazie modułu TF-Bus (od 1.23.0) sekcja `mqtt` opisuje sesję z brokerem używaną tylko do powiadomień i ma tylko
pola `enabled`, `level`, `settings_valid`, `running`, `connected`, `last_error`, `last_error_age_s`, `rx_total`,
`tx_total`, `connects`, `flapping`, `events_dropped` i `prefix` (bez kanałów, lustra, temperatur i TLS).

Wartości `last_error`:

| Wartość | Znaczenie |
|---|---|
| `none` | brak błędu |
| `transport` | inny błąd transportu: połączenie zresetowane albo utracone |
| `tls` | błąd TLS |
| `refused`, `auth` | broker odrzucił połączenie; błąd uwierzytelnienia |
| `subscribe` | błąd subskrypcji |
| `config`, `ca_missing` | błędne ustawienia; brak pliku CA |
| `no_memory` | brak pamięci na stan |
| `tls_unsupported` | obraz nie obsługuje TLS |
| `dns` | nazwy brokera nie udało się rozwiązać |
| `port_refused` | połączenie odrzucone na porcie |
| `no_answer` | brak odpowiedzi w czasie przewidzianym na połączenie |
| `low_memory` | sesja nie wystartowała: wolny wewnętrzny RAM poniżej progu startu płytki albo brak ciągłego bloku na największy bufor sesji. Strona pokazuje „za mało wolnej pamięci RAM – MQTT nie wystartował (ponowna próba co 5 s)” |

## Wtyczki na stronie Przegląd (`/api/status` → `plugins`)

| Pole | Znaczenie |
|---|---|
| `channel_count` | liczba kanałów wtyczki ESP32 (piny oraz `backlight`, gdy obraz ma ekran) |
| `channels_enabled` | kanały pinów w użyciu (tryb inny niż `off`, pin dostępny) |
| `channels_unavailable` | kanały skonfigurowane, których pin zajmuje funkcja płytki |
| `lua_ready` | Lua jest wczytana i wyjścia idą za portami DOUT; bez Lua zachowują stan |
| `board_config` | wynik odczytu `/plugins/board.json` przy starcie (wartości jak `config` w `GET /api/board/pins`) |
| `config` | wynik odczytu `/plugins/esp32.json` przy starcie (te same wartości) |
| `not_started` | wtyczka nie wystartowała: `config` to `invalid`, `other_board`, `read_error` albo `no_files`, albo w `/plugins/` leży plik wtyczki, której openClu nie uruchomił (`files`) |
| `issue_count` | liczba nieprawidłowości wtyczek na stronie Przegląd |
| `level` | najgorszy stan wtyczek: `ok`, `warn`, `err` |
| `adc_errors` | kanały napięciowe ESP32, których kalibracja ADC się nie powiodła |
| `expanders_no_memory`, `expanders[]`, `i2c_buses[]` | tylko z funkcją `i2c_expander`: zabrakło pamięci dla ekspandera („Ekspandery bez pamięci”); ekspandery `{"id", "name", "builtin", "state"}` (stany jak w `GET /api/plugins/state`); własne magistrale I2C `{"id", "enabled", "running", "failed", "pin_conflict"}` |
| `binding_issue_count`, `binding_issues` | powiązania portów z nieprawidłowością, jak w `GET /api/plugins/state` (najwyżej 8 pozycji) |
| `files` | pliki `/plugins/<id>.json`, które nie są działającą wtyczką: `id`, `issue` (`unknown_type`, `other_board`, `bad_schema`, `not_json`, `invalid`) |
| `sampler` | próbkowanie pinów przez zadanie `cluplug` (opis niżej) |

`i2c_buses[].pin_conflict` oznacza, że magistrala nie wystartowała, bo jej piny kolidują z pinem płytki, funkcją
płytki poza trybem `gpio` albo inną wtyczką. `failed` jest wtedy także `true`.

Pola `sampler`:

| Pole | Znaczenie |
|---|---|
| `period_ms` | okres próbkowania pinów ze specyfikacji płytki; 10 ms na każdej płytce |
| `tolerance_ms` | dopuszczalne opóźnienie obiegu: 3 okresy, czyli 30 ms |
| `missed` | liczba przerw w próbkowaniu od startu, czyli sytuacji, w których obieg `cluplug` odczytał piny ponad `tolerance_ms` po terminie próbki (ponad 40 ms między dwoma odczytami). Liczona jest przerwa, a nie pojedyncze próbki. To nieprawidłowość, pokazywana na stronie Przegląd jako „Pominięte próbki wejść pinów” |
| `last_late_ms` | opóźnienie odczytu po ostatniej policzonej przerwie [ms]; 0, gdy przerwy nie było |

Przerwy przed startem emulacji CLU (start czeka na sieć, więc obejmuje łączenie z Wi-Fi) nie są liczone w `missed`
ani `last_late_ms` i nie dają ostrzeżenia. Po starcie emulacji dziennik dostaje jedną linię informacyjną
`pin samples late before the CLU start: N gap(s), worst X ms (not counted)`, o ile takie przerwy były.
| `pass_max_us` | najdłuższy obieg `cluplug` na wysokim priorytecie od startu [µs] |

`pass_max_us` mierzy własną pracę obiegu: mniejszą z dwóch wartości, czasu zegarowego od startu obiegu do jego
wywołania opóźnienia i czasu CPU zadania z licznika FreeRTOS. Czas zadań o wyższym priorytecie, które wywłaszczyły
obieg, nie jest więc liczony. Nie są liczone obiegi z długą pracą na niskim priorytecie ani okres obejmujący dwa
obiegi po obiegu, który skończył się z opóźnieniem (ten widać w `missed`). Na KC868-A8 obieg trwa średnio około
0,32 ms, 1,2–1,4 ms, gdy przenosi zmianę DOUT na ekspander albo przyjmuje przeładowanie projektu, i około 2,3 ms
dla pierwszego obiegu z listą modułów po starcie. Limit w testach to 5 000 µs, czyli połowa okresu próbkowania.

Strona Status pokazuje sekcję „Wtyczki” i każdą z tych nieprawidłowości, a także przepełnienie kolejki wejść
(`clu.port_input_overflow`).

## Wysyłanie statusu przez WebSocket (`GET /api/ws`)

Trasa istnieje tylko na płytce z funkcją `ws_push` w `board.features`, czyli w każdym obrazie pełnym i w obrazie
modułu TF-Bus. W obrazie bez tej funkcji trasy nie ma (404), a strona jej nie otwiera.

- **Dostęp.** Bez logowania, tak jak `GET /api/status`. Połączenie jest odrzucane, dopóki nie ustawiono hasła
  administratora, oraz gdy nagłówek `Host` nie jest jedną z nazw albo adresów openClu.
- **Reguła Origin.** Żądanie musi mieć nagłówek `Origin` równy `http://<Host>` albo `https://<Host>` tego samego
  żądania (bez rozróżniania wielkości liter) i nie może mieć `Sec-Fetch-Site` o wartości `cross-site` ani
  `same-site`. Brak `Origin` albo wartość `null` oznacza odmowę; przeglądarka zawsze wysyła ten nagłówek przy
  WebSocket. Dzięki temu inna strona nie odczyta stanu.
- **Nawiązanie połączenia.** Serwer zawsze odpowiada `101 Switching Protocols`. Klient, któremu odmówiono, dostaje
  potem ramkę zamknięcia i połączenie się kończy:

  | Kod | Przyczyna |
  |---|---|
  | `1008` | brak hasła administratora, obcy `Host`, obcy albo brakujący `Origin` |
  | `1013` | oba miejsca zajęte; jednocześnie mogą być połączone najwyżej `cfg::kWsMaxClients` = 2 strony |
  | `1001` | wysyłanie wyłączone; openClu nie ma takiego ustawienia, więc ten kod nie występuje |

- **Ramki serwera.** Jedna ramka tekstowa co `cfg::kWsPushIntervalMs` (2 s) oraz od razu po połączeniu strony.
  Zawiera dokładnie dokument `GET /api/status`, najwyżej `cfg::kStatusCacheBytes` (32 KB). Większy dokument nie
  jest wysyłany, co trafia raz do dziennika. Gdy żadna strona nie jest połączona, dokument nie jest budowany.
- **Kontrola połączenia.** Strona, która nic nie wysłała przez `cfg::kWsPingMs` (20 s), dostaje ping. Po
  `cfg::kWsClientTimeoutMs` (60 s) ciszy połączenie jest zamykane. Strona, która nie przyjmie ramki w ciągu
  `cfg::kHttpSendTimeoutS` (5 s) albo ma jeszcze poprzednią ramkę w buforze wysyłania, jest odłączana bez ramki
  zamknięcia.
- **Ramki klienta.** Na ping serwer odpowiada pongiem, na zamknięcie zamknięciem. Ramki tekstowe, binarne i pong
  niczego nie zmieniają. Ramka większa niż 125 bajtów zamyka połączenie z kodem `1009`. Nic, co przychodzi przez
  to gniazdo, nie zmienia stanu openClu.
- **Strona WWW.** Obsługę zawierają `js/push.js` i `js/status_push.js` (ten drugi jest wbudowany tylko z funkcją
  `ws_push`). Po udanym zapytaniu o status strona otwiera gniazdo. Dopóki gniazdo dostarcza dane, strona nie pyta
  o `/api/status` i traktuje każdy przysłany dokument jak odpowiedź na zapytanie; zapytanie będące w drodze jest
  porzucane. Gdy gniazdo zawiedzie, zostanie odrzucone, zamknięte albo milczy przez 10 s, strona od razu wraca
  do zapytań i próbuje otworzyć nowe gniazdo po 5 s, podwajając odstęp do 60 s.
- **Dziennik.** Każdy rodzaj odmowy albo odłączenia strony (znacznik `ws`) jest zapisywany raz. Odmowy są
  zapisywane ponownie po przyjęciu jakiejś strony, a odłączenia po wysyłce, która dotarła do wszystkich stron.
  Pojedyncze wysyłki nie są zapisywane.
- **Sesje.** Połączenie WebSocket liczy się do gniazd klientów WWW, ale nigdy nie jest zamykane jako bezczynne
  ani po to, żeby zrobić miejsce innemu klientowi.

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

- `status`: `ready` (200), `degraded` (200, openClu działa w ograniczonym zakresie) albo `not-ready` (503).
- `reason`: przyczyna pierwszego sprawdzenia o najgorszej wadze.
- Source (from 1.21.0): the verdict is read from the fault snapshot, which the firmware evaluates once per second
  (one pass of the fault model in the app loop, operator 2026-11-25 D1/D3); the reply copies it. Severity rule
  unchanged: `not-ready` only for the `display` and `touch` checks, `degraded` for every other failed check; the
  reasons, keys, order and HTTP codes are those of 1.20.1. Without the snapshot memory (allocation failed at start)
  the reply is `degraded` with the reason „faults: stan usterek nieznany”.
- `memory`: pola z `/api/status` → `memory` bez pól PSRAM. `tasks[]`: wiersze z `/api/status` → `tasks[]`. Oba
  są na każdej płytce.
- `script`: obiekt z `/api/status` → `clu.script`, czyli stan projektu. Ma `engine`, `loaded`, `emergency`,
  `ready`, `load_error` i `objects`. Pole nie dodaje
  sprawdzenia, bo start awaryjny i tak obniża `clu`.

Sprawdzenia (`checks`, `true` = w porządku):

| Sprawdzenie | Waga przy błędzie | Kiedy błąd |
|---|---|---|
| `display` | not-ready | wyświetlacz nie wystartował. Nie dotyczy obrazu bez ekranu i uruchomienia, w którym ekran wyłączono po serii awarii |
| `touch` | not-ready | panel dotykowy nie odpowiada, także gdy GT911 zawiedzie w 3 odczytach z rzędu (jest wtedy odpytywany raz na sekundę, aż odpowie). Wyjątki jak dla `display` |
| `i2c` | degraded | tylko na płytce z magistralą I2C (`hw.i2c`): magistrala I2C płytki nie wystartowała („i2c: magistrala I2C płytki nie działa”) |
| `expander` | degraded | tylko na płytce z CH422G (`hw.expander`): ekspander nie odpowiada („expander: ekspander CH422G nie odpowiada”). Firmware ponawia próbę raz na sekundę i uruchamia kontroler dotyku, gdy ekspander odpowie |
| `safe_mode` | degraded | po serii awarii część funkcji została w tym uruchomieniu pominięta (`device.safe_mode.active`; „safe_mode: tryb awaryjny po serii awarii – część funkcji wyłączona”) |
| `memory` | degraded | mało wolnej pamięci wewnętrznej |
| `stack` | degraded | zadanie ma mniej wolnego stosu niż `memory.stack_limit` („stack: zadanie ma mało wolnego stosu”) |
| `auth` | degraded | brak hasła administratora |
| `firmware_confirmed` | degraded | nowa wersja czeka na potwierdzenie |
| `mqtt` | degraded | MQTT jest włączone, ale niepołączone albo ma błędne ustawienia (`mqtt.level` = `err`; „mqtt: brak połączenia z brokerem”) |
| `onewire` | degraded | 1-Wire jest włączone, ale magistrala nie działa (`onewire.level` = `err`; „onewire: magistrala 1-Wire nie działa”) |
| `rs485` | degraded | włączona magistrala RS485 jest w stanie `driver_error` albo `pin_conflict` („rs485: magistrala RS485 nie działa”) |
| `board` | degraded | wynik kontroli startowej ma poziom błędu (`/api/status` → `board.checks`; „board: obraz nie pasuje do płytki (pamięć flash, partycje albo układ)”) |
| `rtc` | degraded | układ RTC płytki nie odpowiedział przy odczycie startowym albo przy ostatnim zapisie po SNTP lub `SetDateTime` (`hw.rtc`; „rtc: zegar RTC płytki nie odpowiada”; A-110). Działający układ bez poprawnego czasu nie obniża gotowości (`hw.rtc_time_valid`). `true` na płytce bez funkcji `rtc` |
| `oled` | degraded | serwisowy OLED SSD1306 nie odpowiedział przy starcie albo jego ostatni transfer się nie powiódł (`hw.devices[]` `ssd1306`; „oled: wyświetlacz OLED nie odpowiada”), albo odpowiedział, ale ekran serwisowy nie dostał pamięci i jest wyłączony do restartu („oled: ekran serwisowy wyłączony – brak pamięci”). `true` na płytce bez funkcji `oled_service` |
| `nvs` | degraded | przy tym starcie NVS został skasowany, mimo że istniały pliki (`config.nvs_erased`; „nvs: ustawienia skasowane przy starcie”) |
| `storage` | degraded | partycja plików LittleFS nie jest zamontowana (`device.storage_mounted` = `false`; „storage: pamięć plików niedostępna (<device.storage_fault>)”). Nie ma wtedy plików Grentona, plików wtyczek ani wartości Storage |
| `plugins` | degraded | wtyczka nie wystartowała (`plugins.not_started`). Niewczytana Lua nie obniża tego sprawdzenia; zgłasza ją `clu` |
| `tfbus` | degraded | tylko obraz modułu TF-Bus; przyczyny niżej |
| `clu` | degraded | emulacja CLU nie działa poprawnie; przyczyny niżej (D-12) |

Przyczyny `tfbus`, sprawdzane w tej kolejności:

1. Moduł nie wystartował: „TF-Bus: moduł nie wystartował (…)” z przyczyną (linia nie przełączona na odbiór,
   wyłączony po serii awarii, brak pamięci, nie utworzono zadania) albo „TF-Bus: brak pamięci na stan modułu”.
2. „TF-Bus: UART nie wystartował”.
3. „TF-Bus: zadziałało zabezpieczenie nadawania”.
4. „TF-Bus: brak pamięci na model modułu”.
5. „TF-Bus: model nie podał obrazu ekranu SmartPanel” – ekran SmartPanel nie dostał migawki z modelu w ciągu 5 s
   od startu.

Przyczyny `clu`; zgłaszana jest pierwsza, która zachodzi:

1. „clu: integracja wyłączona – brak stałych fabrycznych albo Secret Key”.
2. „clu: zadanie emulacji CLU nie działa” – także przez chwilę po starcie, przed pierwszym statusem zadania.
3. „clu: skrypt awaryjny CLU (błąd ładowania)”.
4. „clu: żaden projekt ani skrypt awaryjny nie działa” – nic nie działa, choć projekt został wysłany albo
   ładowanie się nie powiodło; także przez chwilę w trakcie ładowania. openClu w fazie fabrycznej bez nieudanego
   ładowania nie jest usterką.
5. „clu: gniazdo UDP protokołu CLU nie działa”.
6. „clu: zapis klucza projektu nieudany”.

Nowy openClu bez projektu uruchamia skrypt awaryjny tak jak CLU (nie ma `a:\MAIN.LUA`, NEW-16), więc zgłasza
`degraded` z przyczyną skryptu awaryjnego. Każda przyczyna tego sprawdzenia daje `degraded`, nigdy 503.

## Sieci Wi-Fi (`/api/wifi/scan`)

Trasy `GET` i `POST` są rejestrowane tylko na płytce z Wi-Fi (`board.features.wifi`). Na płytce bez Wi-Fi nie
istnieją (404), a ich kod nie jest kompilowany.

```json
{"scanning": false, "failed": false, "age_s": 4,
 "networks": [{"ssid": "Dom", "rssi": -52, "bars": 4, "secure": true}]}
```

- Lista ma jedną pozycję na SSID, niezależnie od liczby punktów dostępowych, które go rozgłaszają (mesh,
  repeatery, pasma). Pozycja opisuje punkt o najsilniejszym sygnale i jego zabezpieczenie. Sieci ukryte są
  pomijane. Lista ma najwyżej 20 pozycji, najsilniejszych, malejąco według `rssi` [dBm]; `bars` to 0–4.
- Wynik jest w pamięci podręcznej. `GET` tylko go czyta. `POST` zleca nowy skan, gdy wynik jest starszy niż 30 s
  albo podano `?refresh=1`. Odpowiedź ma wtedy `"scanning": true`, a strona odpytuje `GET`, aż pole zmieni się
  na `false`. Skany nie są wykonywane częściej niż co 10 s.
- `age_s: null` oznacza, że nie było jeszcze udanego skanu. `failed: true` oznacza, że ostatni skan się nie udał,
  a lista pochodzi z poprzedniego.
- Trasy nie wymagają logowania. `POST` z innej strony niż openClu dostaje `403`, jak każda zmiana stanu, bo skan
  przełącza kanały: klient punktu dostępowego może na około 2 s stracić łączność, a trwająca próba połączenia
  z siecią jest przerywana i ponawiana później.

## Ekran (`/api/status` → `display`)

```json
"display": {"state": "ok", "frame": 1234, "bounce_lines": 20, "pclk_hz": 15000000, "frames": 1200, "full_frames": 3,
            "switch_late": 0, "render_us_last": 2100, "render_us_max": 48000, "area_px_last": 6400,
            "area_px_max": 384000}
```

| Pole | Znaczenie |
|---|---|
| `state` | `none` – płytka bez ekranu; to stan normalny, `state` jest wtedy jedynym polem, a strona nie pokazuje podglądu. `ok` – ekran działa. `failed` – openClu powinien mieć ekran, ale sterownik ekranu albo zadanie `ui` nie działa (także w trybie awaryjnym); to nieprawidłowość na stronie Przegląd |
| `frame` | numer klatki pokazywanej teraz. Rośnie tylko wtedy, gdy zadanie `ui` pokaże nową klatkę, a po restarcie zaczyna od 0. Strona pobiera `/api/screen` dopiero, gdy `frame` się zmieni |
| `bounce_lines` | konfiguracja obrazu: liczba linii bufora pośredniego LCD (`cfg::kLcdBounceLines`, 20) |
| `pclk_hz` | zegar pikseli LCD ostatnio przyjęty przez sterownik [Hz]: 15000000 przy włączonym ekranie, 4300000 przy wyłączonym. Pole jest tylko wtedy, gdy sterownik panelu działa |

Sterownik zmienia zegar przy najbliższym VSYNC, więc przez najwyżej jedną klatkę obraz może jeszcze iść z
poprzednim zegarem. Strona Status pokazuje „Procesor 80 MHz, zegar ekranu 4,3 MHz (oszczędzanie).” (z
`power.cpu_mhz` i `display.pclk_hz`) tylko wtedy, gdy `power.state` to `screen_off`.

Statystyki klatek są liczone od startu (uint32). Występują tylko wtedy, gdy działa zadanie `ui`; nie ma ich przy
`none`, przy `failed` ani wtedy, gdy blokada statystyk była zajęta w chwili odpowiedzi.

| Pole | Znaczenie |
|---|---|
| `frames` | renderowania LVGL, które coś narysowały (jedno na pokazaną klatkę) |
| `full_frames` | renderowania, w których narysowany obszar objął cały ekran (384000 px): zmiana ekranu, wybudzenie |
| `switch_late` | zawsze 0; pole zachowane dla zgodności |
| `render_us_last`, `render_us_max` | czas renderowania ostatniej i najdłuższej klatki [µs]: układ, rysowanie i kopiowanie obszarów do ramki panelu |
| `area_px_last`, `area_px_max` | narysowane piksele ostatniej i największej klatki (suma obszarów) |

Klatka to jedno odświeżenie LVGL, którego obszary są kopiowane do jedynej ramki panelu. `area_px_*` sumują
przekazywane fragmenty po 24 linie. Sterownik RGB nie zgłasza niedopełnienia bufora pośredniego ani pominiętego
VSYNC, więc nie są one liczone.

## Obraz ekranu (`GET /api/screen`)

Klatka pokazywana na ekranie w chwili zapytania, pomniejszona o połowę: 400 × 240 dla ekranu 800 × 480. Każdy
piksel jest zaokrągloną średnią bloku 2 × 2 dla każdego kanału, więc linia o szerokości jednego piksela pozostaje
widoczna. Firmware wysyła 16-bajtowy nagłówek i piksele spakowane bezstratnym kodem długości serii
(`application/octet-stream`, `Transfer-Encoding: chunked`).

Surowy podgląd ma 192 000 B. Nawet w najgorszym przypadku (szum) pakuje się do najwyżej 192 870 B i mieści się
w buforze migawki o rozmiarze 196 086 B, przydzielanym raz w PSRAM. Zwykły ekran LVGL pakuje się do kilku KB.
Przeglądarka powiększa obraz dwukrotnie i tworzy PNG 800 × 480.

Strona pobiera obraz na żądanie użytkownika (przyciski „Pokaż ekran”, „Odśwież obraz” i „Zapisz PNG”) oraz co
30 s, gdy zakładka SmartPanel jest otwarta i widoczna.

| Bajty | Pole | Wartość |
|---|---|---|
| 0–3 | znacznik | `PSCR` |
| 4 | wersja nagłówka | 1 |
| 5 | format pikseli | 1 = RGB565: słowa 16-bitowe little-endian, bity 15–11 czerwony, 10–5 zielony, 4–0 niebieski |
| 6–7 | szerokość [px] | uint16 LE (400, połowa szerokości ekranu) |
| 8–9 | wysokość [px] | uint16 LE (240, połowa wysokości ekranu) |
| 10 | kodowanie pikseli | 0 = surowe, 1 = kod długości serii (firmware wysyła zawsze 1) |
| 11 | zarezerwowane | 0 |
| 12–15 | numer klatki | uint32 LE, ten sam co `display.frame` w `/api/status` |

Piksele to `szerokość × wysokość` słów RGB565, wiersze od góry, bez wypełnienia. Przy kodowaniu 0 leżą zaraz po
nagłówku. Przy kodowaniu 1 po nagłówku idą żetony, aż do końca odpowiedzi:

| Pierwszy bajt | Dalej | Znaczenie |
|---|---|---|
| `0LLLLLLL` | `L + 1` pikseli po 2 B | piksele wprost, 1–128 |
| `10LLLLLL` | 1 piksel | ten piksel `L + 2` razy (2–65) |
| `11LLLLLL` | 1 bajt `M`, 1 piksel | ten piksel `(L << 8 \| M) + 66` razy (66–16 449) |

Kod musi dać dokładnie `szerokość × wysokość` pikseli; w innym razie obraz jest uszkodzony. Serie nie przekraczają
granic pasów po 2 wiersze ekranu (1 wiersz podglądu), w których firmware pomniejsza i pakuje klatkę.

Nagłówki i pamięć podręczna:

- `ETag: "<identyfikator uruchomienia, 8 cyfr hex>-<numer klatki>"`, `Cache-Control: no-cache`.
- Zapytanie z `If-None-Match` wskazującym klatkę pokazywaną teraz dostaje `304` bez treści.
- Identyfikator uruchomienia jest losowy po każdym starcie, więc ETag sprzed restartu nie pasuje.

Kopiowanie klatki:

- Klatka jest czytana pasami po 2 wiersze, z przerwą 1 ms po każdym pasie (co najmniej 240 ms na obraz). Dzięki
  temu kopiowanie nie zabiera przepustowości PSRAM, której potrzebuje LCD. Czas kopiowania trafia do dziennika
  przy każdym nowym maksimum (`image capture new max`).
- Chroniony jest tylko jeden pas naraz, a ekran rysuje między pasami. **Jeden obraz może więc łączyć dwa kolejne
  stany ekranu**; żaden pas nie jest rozdarty. Numer klatki w nagłówku i ETag odpowiadają klatce pokazywanej na
  początku kopiowania. Późniejszy stan zostanie pobrany przy następnym zapytaniu, bo numer klatki zdążył się
  zmienić.
- Gdy ekran rysuje bez przerwy i nie da się skopiować pasa przez 500 ms (`cfg::kScreenPinWaitMs`), odpowiedź to
  `503` „ekran nie oddał klatki na czas – spróbuj ponownie”.
- Wysyłka migawki nie blokuje ramki, więc wolne łącze nie wstrzymuje ekranu. Wysyłka ma limit 15 s
  (`cfg::kScreenSendMaxMs`). Po nim openClu zamyka połączenie przed końcem obrazu i przeglądarka dostaje błąd
  sieci.
- Obsługiwany jest jeden transfer naraz.

Trasa nie wymaga logowania. Zapytanie przy wyłączonym ekranie (`power.state` = `screen_off`) najpierw go budzi,
dokładnie tak jak dotyk: czas do wygaszenia liczy się od nowa. Potem trasa czeka do 1500 ms
(`cfg::kScreenWakeWaitMs`), aż zadanie `ui` wyrenderuje i pokaże nową klatkę, i dopiero wtedy kopiuje podgląd.
Wybudzenie jest zmianą stanu wykonywaną bez logowania. To świadomy wyjątek od reguły „zmiana = logowanie”, bo
wybudzenie tylko włącza ekran, tak jak każdy dotyk. Skutek: dopóki zakładka SmartPanel jest otwarta i widoczna,
odświeżanie co 30 s nie pozwala ekranowi zasnąć.

Błędy (JSON jak w pozostałych trasach):

| Kod | Tekst |
|---|---|
| `404` | „openClu nie ma ekranu” (`display.state` = `none`) |
| `409` | „ekranu nie można teraz obudzić – steruje nim wyjście modułu albo trwa zmiana stanu” (kanał `backlight` jest powiązany z wyjściem modułu, blokada zasilania była zajęta albo trwa głęboki sen) |
| `503` | „ekran nie działa” (`failed`) |
| `503` | „Ekran nie obudził się na czas” |
| `503` | „obraz ekranu pobiera już inna przeglądarka – spróbuj za chwilę” |
| `503` | „ekran nie pokazał jeszcze żadnej klatki” |
| `503` | „ekran nie oddał klatki na czas – spróbuj ponownie” |
| `503` | „brak pamięci na obraz ekranu” |
| `503` | „ekran zmienił się w czasie kopiowania – spróbuj ponownie” |

Sposób kopiowania ramki i współpracę zadań `ui` i `httpd` opisuje [architektura.md](architektura.md).

### `POST /api/screen/wake`

Budzi ekran w ten sam sposób, bez ciała i bez logowania, i czeka na pierwszą nową klatkę (najwyżej
`cfg::kScreenWakeWaitMs`). Przy włączonym ekranie tylko zeruje czas do wygaszenia i odpowiada od razu.

Odpowiedź: `200 {"result": "accepted"|"already", "state": "active", "frame": 123}`. `result` ma wartości jak
w `POST /api/power`, `frame` to bieżące `display.frame`.

Błędy: `404` „openClu nie ma ekranu”, `503` „ekran nie działa”, `409` i `503` jak przy wybudzeniu dla podglądu.
Żądanie z innej strony dostaje `403`.

### `POST /api/screen/touch` 🔒

Gest dotyku narysowany na podglądzie. Wymaga logowania. Ciało:

```json
{"points": [{"x": 120, "y": 300, "t": 0}, {"x": 180, "y": 302, "t": 40}, {"x": 400, "y": 310, "t": 260}]}
```

- `x`, `y` – piksele pełnego ekranu (0–799, 0–479); `t` – milisekundy od naciśnięcia.
- Pierwszy punkt to naciśnięcie (`t` = 0), ostatni to puszczenie. Czasy nie mogą się cofać.
- Od 2 do 128 punktów (`cfg::kScreenTouchMaxPoints`), puszczenie najpóźniej 10 000 ms po naciśnięciu
  (`cfg::kScreenTouchMaxMs`), ciało najwyżej 6144 B (`cfg::kScreenTouchMaxBody`).

Ślad jest kopiowany do jedynego miejsca na ślad w module `ui`, a odpowiedź przychodzi od razu:
`200 {"points": 3, "duration_ms": 260}`. Zadanie `ui` odtwarza potem ślad jako dotyk, z tym samym rozkładem
w czasie (pozycja między punktami jest interpolowana), przez to samo wejście co kontroler dotyku. Naciśnięcie,
przytrzymanie, długie naciśnięcie, puszczenie i przesunięcia działają na ekranie SmartPanel i na ekranie
serwisowym tak jak palec, a każdy odtworzony odczyt liczy się jako aktywność użytkownika. Uśpiony ekran budzi
się tak jak od palca, a gest, który go obudził, nie dociera do ekranu aż do puszczenia. Prawdziwy palec na
panelu ma pierwszeństwo: odtwarzanie od razu się kończy. Poza tym odtwarzanie nie różni się od prawdziwego
dotyku (A-33).

Błędy:

- `401`, `403` – logowanie,
- `404` „openClu nie ma ekranu”, `503` „ekran nie działa”, `503` „brak pamięci na dotyk”,
- `409` „poprzedni dotyk jest jeszcze odtwarzany na ekranie – spróbuj za chwilę”,
- `400` z `"field": "points"`: „brak listy punktów dotyku”, „dotyk musi mieć co najmniej punkt naciśnięcia
  i puszczenia”, „za dużo punktów dotyku”, „punkt dotyku musi mieć liczby całkowite x, y i t”, „punkt dotyku poza
  ekranem”, „pierwszy punkt dotyku musi mieć czas 0”, „czasy punktów dotyku nie mogą się cofać”, „dotyk trwa za
  długo”,
- `400`, `413` – błędy ciała JSON, jak w każdym żądaniu.

Na stronie WWW (zakładka SmartPanel) po zalogowaniu podgląd przyjmuje mysz albo palec, a pierścień oznacza
naciśnięty punkt. Strona zapisuje kolejny punkt ruchu dopiero 20 ms po poprzednim zapisanym i co najmniej 4 px od
niego, kończy gest na limitach podanych wyżej i wysyła go po puszczeniu. Podgląd odświeża wtedy, gdy odtwarzanie
powinno się skończyć (plus 300 ms), i jeszcze raz sekundę później; potem wraca odświeżanie co 30 s. Bez
logowania podgląd jest tylko do odczytu (podgląd i wybudzenie), z podpowiedzią „Klikanie w podgląd wymaga
zalogowania.”.

## Obciążenie procesora (`/api/status` → `cpu`)

```json
"cpu": {"window_ms": 2000, "cores_permille": [87, 412],
        "cores": [{"core": 0, "label": "Rdzeń 0 – sieć", "permille": 87},
                  {"core": 1, "label": "Rdzeń 1 – ekran", "permille": 412}],
        "tasks": [{"name": "ui", "core": 1, "prio": 4, "permille": 301},
                  {"name": "IDLE0", "core": 0, "prio": 0, "permille": 913}]}
```

Średnia z ostatniego okna, liczona z liczników czasu zadań FreeRTOS. 1000 promili to cały rdzeń.

- `tasks[]` – najwyżej 12 zadań, malejąco. `core` to rdzeń przypięcia (-1 = dowolny). `prio` to priorytet
  FreeRTOS zadania w chwili próbki; zadanie trzymające mutex, na który czeka zadanie o wyższym priorytecie,
  pokazuje priorytet odziedziczony. Karta „Procesor” pokazuje każde zadanie jako „p5 · r0” (priorytet, rdzeń;
  „dowolny” bez przypięcia).
- `cores[]` – to samo obciążenie na rdzeń, z etykietą wynikającą z układu zadań: „Rdzeń 0 – sieć”, a dla rdzenia
  1 „Rdzeń 1 – ekran” na płytce z ekranem i „Rdzeń 1 – CLU” na pozostałych.
- `clock` – czas pracy procesora z każdym taktowaniem od startu, tylko w obrazach dla ESP32-S3 (pola nie ma na
  ESP32 i wtedy, gdy nie udało się odczytać danych zarządzania energią). Może wystąpić przy pustym `cpu` albo
  obok `{"busy": true}`. `since_ms` to objęty czas, `modes[]` to `{"mode", "mhz", "ms", "permille"}` dla trybów
  `APB_MIN`, `APB_MAX` i `CPU_MAX` (wiersze z 0 ms zostają), np.
  `"clock": {"since_ms": 1790122, "modes": [{"mode": "APB_MIN", "mhz": 80, "ms": 1234567, "permille": 689}]}`.
  Karta „Procesor” pokazuje to w części „Taktowanie od startu”: jeden wiersz na taktowanie w MHz (tryby o tym
  samym MHz są sumowane), udział w procentach i czas.
- `clock.locks` (od 1.32.0, espPlatform 0.50.0) – blokady zarządzania energią w kolejności ESP-IDF (najnowsza
  pierwsza), każda `{"name", "type", "count", "taken", "held_ms", "permille"}`: nazwa blokady (do 15 znaków,
  `lock@0x…` bez nazwy), typ `CPU_FREQ_MAX`, `APB_FREQ_MAX` albo `NO_LIGHT_SLEEP`, `count` > 0 = trzymana teraz,
  `taken` – ile razy wzięta od startu, `held_ms` – czas trzymania od startu, `permille` – jego udział w czasie od
  startu. Pusta tabela daje `[]`; pola nie ma, gdy tabeli blokad nie udało się odczytać (reszta `clock` zostaje), np.
  `"locks": [{"name": "rtos0", "type": "CPU_FREQ_MAX", "count": 1, "taken": 90577, "held_ms": 95231,
  "permille": 90}]`. Przy taktowaniu „auto” trzymana blokada `CPU_FREQ_MAX` trzyma procesor na 240 MHz. Od 1.32.1
  strona tego pola nie pokazuje; odczyt tylko przez to API.
- Pusty obiekt `cpu` – pierwsze okno pomiaru jeszcze trwa.
- `{"busy": true}` jako jedyna zawartość – wynik był zablokowany (minął czas oczekiwania na blokadę). To nie jest
  zerowe obciążenie; strona zachowuje poprzednie wartości.

Obciążenie jest próbkowane tylko wtedy, gdy o `/api/status` pytano w ciągu ostatnich 10 s
(`cfg::kCpuLoadViewWindowMs`), bo próbka przechodzi listy zadań pod blokadą jądra. Pełne przejście
(`uxTaskGetSystemState()`, które mierzy też wolny stos każdego zadania; około 5 ms na KC868-A8 przy 160 MHz
i 18 zadaniach) jest wykonywane tylko przy pierwszej próbce po przerwie oraz gdy zmieni się liczba zadań albo
zadanie zniknie. Pozostałe próbki czytają zapamiętane zadania pojedynczo, po nazwie, bez pomiaru stosu (około
0,17 ms dla 18 zadań). Dlatego przy pierwszym zapytaniu po przerwie obiekt `cpu` jest pusty, a wypełnia się
około dwóch okresów próbkowania (4 s) później. Odpytywanie przez stronę Przegląd utrzymuje go wypełnionym.

Czas przerwań wlicza się do przerwanego zadania. Koszt przerwania ekranu na rdzeniu 1 mierzy więc ręczny pomiar
„Koszt ekranu” (Diagnostyka na ekranie). Autotest (`lcd_psram`) podaje, jaką część przepustowości PSRAM zajmuje
ekran.

## Zapisy na flash (`/api/status` → `flash_writes`)

Licznik zapisów na flash od startu, z podziałem na źródła. Służy do oceny zużycia pamięci flash i do powiązania
zapisów z chwilowymi zatrzymaniami pracy.

```json
"flash_writes": {"total_bytes": 0, "total_ops": 0,
                 "writers": [{"name": "settings", "ops": 0, "bytes": 0, "last_ms": 0}],
                 "full": false, "lost": 0}
```

- `ops` (uint32) i `bytes` (uint64) zatrzymują się na wartości maksymalnej, nie przewijają się.
- `last_ms` – czas od startu (`millis()`) ostatniego zapisu danego źródła.
- `writers[]` – w kolejności pierwszego zapisu, najwyżej 12. Kolejne źródła są liczone jako `"other"` i ustawiają
  `full`.
- `lost` – zapisy niepoliczone, bo blokada licznika była zajęta. Zapis nigdy nie czeka na licznik.
- Gdy blokada jest zajęta przy odczycie, odpowiedź to samo `{"busy": true, "lost": n}`.
- Jedna operacja to jeden udany zapis NVS, zapis pliku (plik tymczasowy i zmiana nazwy), dopisanie, zmiana
  nazwy, usunięcie albo zmiana katalogu. `bytes` to zapisane bajty (0 dla usunięcia, zmiany nazwy i kasowania).

| Źródło | Co zapisuje |
|---|---|
| `settings` | ustawienia JSON w NVS (`config`) |
| `clu_files` | pliki CLU: wysłane przez TFTP, generowane i projektu, `devices.json`, `user-storage.txt`, każda linia `LOG.TXT`, etykiety woluminów, usunięcia i zmiany nazw, znacznik właściciela woluminu |
| `keys` | para kluczy projektu i ziarno urządzenia w NVS (`clu_keys`), ich usunięcie, kasowanie starej przestrzeni nazw |
| `plugin_files` | pliki konfiguracji wtyczek (`/plugins/`), zapis i usunięcie |
| `shell` | konsola na porcie 24: kopiowanie i zmiana nazwy pliku, pusty plik, tworzenie i usuwanie katalogu |
| `tfbus_store` | kopia modułu TF-Bus w NVS (`tfbus`, obraz modułu TF-Bus) |
| `boot_marker`, `product_switch`, `fs_format` | zapisy kodu wspólnej platformy |

Strona Przegląd pokazuje w karcie „RAM i PSRAM” wiersz „Zapisy na flash: N op., X kB od startu” i po jednym
wierszu na źródło.

Po ostrzeżeniu `pin samples missed (cluplug late): read N ms after due, tolerance 30 ms` zadanie `cluplug` dopisuje
do dziennika linię `late pin gap: <zapis>; <cpu>`:

- `<zapis>` to `flash write <źródło> <n> ms before` (ostatni policzony zapis skończył się w tej przerwie) albo
  `no flash write`,
- `<cpu>` to `core 0 busiest: <zadanie> <p>% of <okno> ms` (najbardziej obciążone zadanie rdzenia 0 w ostatnim
  oknie pomiaru), `no core 0 task in <okno> ms` albo `no cpu window` (obciążenie jest próbkowane tylko wtedy, gdy
  ktoś pyta o `/api/status`).

## Dziennik (`/api/logs`)

```json
{"next": 152, "dropped": 0, "entries": [{"id": 151, "t": 12345, "lvl": 3, "msg": "net: connected ..."}]}
```

Klient zapamiętuje `next` i wysyła je jako `since`. `lvl`: 1 błąd, 2 ostrzeżenie, 3 informacja, 4 debug.
`dropped` większe od 0 oznacza, że część wpisów wypadła z bufora. Po restarcie openClu stare `since` jest
rozpoznawane i klient dostaje cały bufor. Jedna odpowiedź ma najwyżej 100 wpisów.

## OTA

Najpierw trzeba się zalogować, a potem z każdą zmianą wysyłać ciasteczko sesji i nagłówek CSRF:

```
curl -c /tmp/openclu.cookie -H "X-Requested-With: fetch" -H "Content-Type: application/json" \
     -d '{"password":"<hasło>"}' http://<ip>/api/login
curl -b /tmp/openclu.cookie -H "X-Requested-With: fetch" -H "Content-Type: application/octet-stream" \
     --data-binary @bin/<full|tfbus|gatealarm>/<env>/<wersja>/firmware.bin http://<ip>/api/ota
```

To samo robi skrypt:

```
python platform/scripts/flash/ota_upload.py --host <ip> --password <hasło> bin/<full|tfbus|gatealarm>/<env>/<wersja>/firmware.bin
```

Trasa istnieje tylko na wariancie z OTA (`board.ota`). Kontrole obrazu:

- rozmiar nie większy niż slot OTA. Rozmiar slotu wynika z tablicy partycji: 5 MB na płytkach z 16 MB flash,
  0x1E0000 B (około 1,9 MB) na KC868-A8,
- nagłówek obrazu ESP dla układu, na którym działa bieżący obraz (ESP32-S3 albo ESP32),
- opis aplikacji,
- znacznik projektu `#FW:TOUCH-PANEL:board=<id>;variant=<v>;chip=<c>#`. Brak znacznika można pominąć parametrem
  `?force=1`. Znacznik innej płytki albo wariantu jest zawsze odrzucany (409) i `force` tego nie zmienia,
- suma kontrolna.

Po restarcie nowy firmware jest potwierdzany po 60 s poprawnej pracy. Awaria albo reset przed potwierdzeniem
przywraca poprzednią wersję.

### Odpowiedzi `POST /api/ota`

| Kod | Treść |
|---|---|
| `200` | `{"ok": true, "bytes": <odebrane bajty>, "partition": "<etykieta slotu, np. app1>"}`; restart po wysłaniu odpowiedzi |
| `400` + `field: "force"` | „obraz nie jest firmware openClu (brak znacznika; ?force=1 aby wymusić)” – jedyny błąd, który `?force=1` pomija; strona pokazuje wtedy „Wgraj mimo to” (z potwierdzeniem) |
| `400` | „plik za krótki”, „to nie jest obraz firmware ESP (zły nagłówek)”, „obraz dla innego układu niż ESP32-S3” (nazwa układu bieżącego obrazu; na KC868-A8 „…niż ESP32”), „brak opisu aplikacji w obrazie”, „uszkodzony obraz (suma kontrolna)”, „obraz odrzucony przy sprawdzaniu (<błąd ESP-IDF>)”, „przekroczony czas odbioru danych” |
| `409` + `field: "board"` | „Obraz dla innej płytki ({board} {variant}) – ta płytka: {board} {variant}” – znacznik obrazu wskazuje inną płytkę albo wariant; `?force=1` tego nie pomija |
| `409` | „aktualizacja już trwa” |
| `411` | „brak Content-Length” |
| `413` | „obraz większy niż slot OTA” |
| `500` | „brak partycji OTA”, „brak pamięci”, „nie udało się przygotować slotu OTA (<błąd ESP-IDF>)”, „zapis obrazu do pamięci flash nieudany (<błąd ESP-IDF>)”, „nie udało się ustawić nowego obrazu do startu (<błąd ESP-IDF>)” |

Zerwane połączenie w trakcie wysyłania nie dostaje odpowiedzi. Działający firmware zostaje bez zmian.

## Wgrywanie grafiki i czcionek (`POST /api/ota/assets`)

```
curl -b /tmp/openclu.cookie -H "X-Requested-With: fetch" -H "Content-Type: application/octet-stream" \
     --data-binary @bin/<full|tfbus|gatealarm>/<env>/<wersja>/assets.bin http://<ip>/api/ota/assets
```

Ciasteczko pochodzi z `POST /api/login`, jak w części OTA. To samo robi
`python3 platform/scripts/flash/flash.py <env> --ota <ip>`: wysyła `assets.bin`, gdy `assets.version` albo
`assets.checksum` urządzenia różnią się od kompletu.

Trasa istnieje tylko na wariancie z OTA i funkcją `assets` (w innym razie 404). Razem z `POST /api/ota` może
trwać jedno wgrywanie naraz. Kroki:

1. Pierwszy fragment (4 KB) jest sprawdzany, zanim cokolwiek zostanie skasowane: nagłówek `PGAS`, wersja formatu
   zgodna z firmware, cała tabela wpisów (CRC tabeli, każdy wpis wewnątrz obrazu), rozmiar obrazu z nagłówka
   równy `Content-Length` i nie większy niż partycja. Odmowa zostawia partycję i używaną grafikę bez zmian.
2. Całe ciało jest odbierane do jednego bufora w PSRAM o rozmiarze `Content-Length` i sprawdzane w całości:
   nagłówek, tabela i CRC każdego wpisu. Gdy nie ma takiego bloku pamięci, odpowiedź to `503` i nic się nie
   zmienia. Zerwane połączenie albo odrzucony obraz zwalnia bufor; partycja i używana grafika zostają bez zmian.
3. Zatrzymywani są wszyscy czytelnicy zmapowanej partycji: czcionki OLED o wysokiej rozdzielczości są usuwane
   (zostaje tekst o niskiej rozdzielczości), a wgrywanie czeka do 2 s, aż żaden czytelnik (renderowanie OLED,
   kopiowanie skórki) nie będzie w trakcie pracy. Potem mapowanie jest zwalniane, a `assets.state` to
   `updating`. Partycja jest kasowana i zapisywana sektor po sektorze, pierwszy sektor na końcu.
4. Zapisany obraz przechodzi kontrolę startową (nagłówek, tabela, CRC każdego wpisu przez mapowanie). Obraz
   przyjęty (`ok` albo `incomplete`, czyli z czcionkami z innej kompilacji) zaczyna działać bez restartu:
   czcionki są rejestrowane, skórka wczytywana ponownie, a OLED renderowany od nowa. Obraz odrzucony ma ponownie
   kasowany pierwszy sektor: `assets.state` to `invalid`, a openClu działa z czcionką o niskiej rozdzielczości
   i jednolitymi tłami do następnego wgrania.

| Kod | Treść |
|---|---|
| `200` | `{"ok": true, "bytes": <bajty>, "version": <format>, "checksum": "<8 hex>", "state": "<stan>"}`, gdzie stan to `ok` albo `incomplete`; bez restartu |
| `400` | „plik za krótki – to nie jest obraz assets”, „to nie jest obraz assets (brak nagłówka PGAS)”, „obraz assets w wersji {v}, firmware oczekuje wersji {w} – użyj assets.bin z tej samej kompilacji”, „uszkodzony nagłówek albo tabela obrazu assets”, „rozmiar pliku nie zgadza się z nagłówkiem obrazu assets”, „zapisany obraz assets ma błędną sumę kontrolną”, „przekroczony czas odbioru danych”, „obraz assets dłuższy niż zapowiedziany (<błąd ESP-IDF>)” |
| `409` | „aktualizacja już trwa”; „tablica partycji nie ma partycji assets – wgraj komplet przez USB” |
| `411` | „brak Content-Length” |
| `413` | „obraz assets większy niż partycja assets” |
| `500` | „brak pamięci” (bufor fragmentu; nic się nie zmienia), „zapis obrazu assets do pamięci flash nieudany (<błąd ESP-IDF>)” (kasowanie albo zapis się nie powiodły; partycja zostaje nieważna) |
| `503` | „grafika jest właśnie używana – spróbuj ponownie za chwilę” (czytelnik nie skończył w ciągu 2 s; nic się nie zmienia), „brak pamięci na cały obraz assets – obecna grafika bez zmian” |

Błędna suma kontrolna wykryta w odebranym buforze niczego nie zmienia. Wykryta po zapisie zostawia partycję
nieważną. Przekroczenie czasu odbioru i zbyt długie ciało niczego nie zmieniają. Połączenie zerwane w trakcie
odbioru ciała nie dostaje odpowiedzi i także niczego nie zmienia: stary obraz pozostaje w użyciu.

## Zrzut pamięci

```
esp-coredump info_corefile --core coredump.bin --core-format raw bin/<full|tfbus|gatealarm>/<env>/<wersja>/firmware.elf
```

Plik `firmware.elf` musi pochodzić z tej samej kompilacji co działający firmware.

## Moduł TF-Bus

Dotyczy tylko obrazu modułu TF-Bus (funkcja `tfbus_slave`). Każdy inny obraz nie
ma ani tych tras (404), ani obiektu `tfbus` w `/api/status`. Zadanie `tfbus` publikuje obraz stanu co 250 ms do
podwójnego bufora; procedury tras kopiują jego stabilną połowę i nigdy nie czekają na zadanie. Typ modułu,
którego modelu nie ma w obrazie, tylko nasłuchuje: `mode` ma wartość `listen` i nic nie jest nadawane, a każda
ramka, którą wysłałyby reguły łącza, jest liczona w `sends_refused`.

### `/api/status` → `tfbus`

```json
{"type": "din_mini", "sn": 575056320, "uart": "up", "mode": "listen", "address": null, "clu_seen_ms": null,
 "frames": 120, "xor_errors": 2, "broadcast_replies": 0, "stale_requests": 0, "latency_max_us": 0,
 "loop_busy_max_us": 0, "guard_tripped": false,
 "anomalies": []}
```

Przed pierwszym obrazem stanu odpowiedź to tylko `{"uart": "starting"}`. Gdy moduł w ogóle nie wystartował,
odpowiedź to `{"uart": "not_started", "start_error": "<przyczyna>", "anomalies": ["not_started"]}`, a kontrola
`tfbus` w `/health/ready` jest wtedy `degraded` z tą samą przyczyną. Przyczyny:

- `hold_failed` – linii nie dało się utrzymać w trybie samego odbioru,
- `disabled` – moduł pominięty po serii awarii,
- `no_memory` – brak pamięci na kopię ustawień albo stan zadania,
- `task_failed` – zadania nie dało się utworzyć,
- `status_no_memory` – zadanie działa, ale jego blok stanu nie dostał pamięci.

| Pole | Znaczenie |
|---|---|
| `type` | ustawienie `tfbus_module` wzięte przy starcie (`smartpanel`, `io_din8`, `din_mini`) |
| `sn` | ustawienie `tfbus_sn` wzięte przy starcie (domyślnie dolne 32 bity adresu MAC) |
| `uart` | `starting`, `not_started` (start się nie udał, opis wyżej), `up`, `failed` (instalacja UART się nie udała: nic nie jest odbierane), `no_memory` (model modułu tego typu nie dostał pamięci: UART nie startuje) |
| `mode` | `listen` (bez modelu typu: sam odbiór), `unaddressed`, `addressed`, `no_clu` (SmartPanel: stan NO CLU, brak kontaktu z CLU przez ponad 5 s; następna ramka CLU restartuje moduł, A-113) |
| `address` | własny adres TF-Bus (1–66) albo `null` |
| `clu_seen_ms` | milisekundy od ostatniego kontaktu z CLU (ramka na własny adres albo SEEK); `null` przed pierwszym |
| `frames` | odebrane kompletne ramki mastera |
| `xor_errors` | ramki odrzucone z powodu złej sumy XOR (może się tu policzyć także odpowiedź innego modułu, której dane zawierają `AA`) |
| `broadcast_replies` | odpowiedzi na zapytanie rozgłoszeniowe (FORCEASK: wszystkie moduły odpowiadają naraz, kolizja jest zamierzona; informacja, nie błąd) |
| `stale_requests` | kompletne zapytania porzucone bez zastosowania i bez odpowiedzi, bo odebrano już kolejne bajty z magistrali (zadanie się spóźniło, a CLU poszło dalej, A-119); 0 przy normalnej pracy |
| `latency_max_us` | najdłuższy czas od nadejścia zapytania do początku odpowiedzi w µs (zdarzenie, które było już w kolejce, gdy zadanie o nie zapytało, liczy się od początku poprzedniego obiegu pętli zadania) |
| `loop_busy_max_us` | najdłuższy zajęty obieg zadania `tfbus` między dwoma oczekiwaniami na zdarzenie w µs: zdarzenie, które w tym czasie nadejdzie, czeka najwyżej tyle |
| `guard_tripped` | blokada nadawania jest zatrzaśnięta (A-119) |
| `config_received`, `page` | tylko SmartPanel: wszystkie cztery typy stron przyszły z CLU; pokazywana strona 1–4 (0 = żadna) |
| `din`, `dout`, `dl_active` | tylko IO_MODULE_DIN_8 (od 2.0.0): wejścia po filtrze i zadane wyjścia (bit n = kanał n+1), tryb logiki rozproszonej |
| `anomalies` | kody dla strony Przegląd. Lista pod tabelą |

Kody `anomalies`, w tej kolejności (strona pokazuje polskie teksty):

- `uart_failed`,
- `no_clu` – moduł zaadresowany i bez kontaktu z CLU przez ponad 5 s albo SmartPanel w stanie NO CLU,
- `address_lost` – adres został od startu utracony co najmniej raz,
- `xor_rising` – nowy błąd XOR w ciągu ostatnich 60 s,
- `guard_tripped`,
- `latency_high` – odpowiedź zaczęła się po 15 ms albo później,
- `no_memory` – model modułu nie dostał pamięci, UART jest wyłączony,
- `copy_write_failed` – ostatni zapis kopii flash SmartPanelu albo grup DL modelu IO_MODULE_DIN_8 do NVS się nie
  udał,
- `config_missing` – SmartPanel: oczekiwanie na konfigurację skończyło się bez konfiguracji z CLU; moduł działa
  na swojej kopii flash,
- `input_dropped` – ekran SmartPanel: kolejka wejść dotykowych do modelu modułu była co najmniej raz pełna,
- `screen_no_snapshot` – ekran SmartPanel: model nie opublikował obrazu stanu w ciągu 5 s od startu; ekran
  pokazuje widok serwisowy,
- `uart_errors` – `counters.uart_errors` powyżej 0,
- `replies_late`, `stale_requests`, `line_errors`, `fifo_overflows` – każdy, gdy jego licznik wzrósł w ciągu
  ostatnich 60 s,
- `outputs_failed` – IO_MODULE_DIN_8: ostatni zapis wyjść do ekspandera płytki się nie udał (od 2.0.0).

### `GET /api/tfbus`

Odczyt, bez logowania.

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

Przed pierwszym obrazem stanu odpowiedź to tylko `{"uart": "starting"}` albo obiekt `not_started` modułu, który
nie wystartował (opis wyżej).

**`module`** – tożsamość, której używa łącze (SEEK: `hw_type`, `fw_type`, `fw_api_ver`; GET_VER: `fw_ver`).

**`counters`:**

| Licznik | Znaczenie |
|---|---|
| `frames_for_us` | ramki na własny adres albo rozgłoszeniowe |
| `replies_sent` | ramki zapisane do UART |
| `sends_refused` | ramki, których blokada nadawania nie wypuściła: sam nasłuch, poza oknem odpowiedzi 15 ms, dłuższe niż 32 B, w czasie nadawania, po zatrzaśnięciu blokady |
| `fifo_overflows` | przepełnienie kolejki FIFO UART albo pełny bufor sterownika (dane wejściowe są porzucane) |
| `line_errors` | błędy ramki, parzystości i zdarzenia break |
| `resets` | żądania resetu: RESET 0x07 i restart SmartPanelu, gdy CLU wraca po stanie NO CLU (reset protokołu łącza i modelu modułu, bez restartu układu, A-113) |
| `stale_requests` | jak w podsumowaniu w `/api/status` |
| `uart_errors` | ramki odpowiedzi, których UART nie przyjął albo przyjął tylko w części, oraz nieudane usunięcia własnego echa z bufora odbiorczego |
| `replies_late` | odpowiedzi odrzucone, bo okno odpowiedzi 15 ms już się zamknęło (liczone też w `sends_refused`; ich opóźnienie jest w `latency_us`) |
| `tx_wait_timeouts` | transmisje, przy których oczekiwanie na koniec nadawania (limit transmisji przy ustawionej prędkości linii, zaokrąglony w górę do ms, plus 1 ms) skończyło się błędem bez przekroczenia limitu; transmisja jest zamykana, więc moduł dalej odbiera i nadaje |

**`latency_us`** – czas od nadejścia zapytania do początku odpowiedzi w µs (jak `latency_max_us`). `p999` to
percentyl 99,9 podany jako górna granica przedziału histogramu (przedziały 25 µs do 5 ms, 1 ms do 20 ms), nigdy
powyżej `max`.

**`guard.last_tx_us`** – czas trwania ostatniej transmisji.

**`last_frame`** – ostatnia kompletna ramka (hex, najwyżej 32 B) i jej wiek; `null` przed pierwszą.

**`smartpanel`** – tylko typ SmartPanel, w innych typach pola nie ma:

- `no_clu` – stan NO CLU,
- `config_received` – odebrano wszystkie cztery typy stron,
- `config_wait_over` – oczekiwanie modułu na konfigurację się skończyło: z konfiguracją albo po 11 × 1000 ms
  z kopią flash,
- `page` – pokazywana strona 1–4 (0 = żadna), `page_types` – typy stron 1–4 (4 = nie odebrano),
- `pending` (`a`, `b`, `c`) – bloki stanu czekające na następne STATUS,
- `output_mask` – wyjścia 0x11/0x12, tylko zapamiętywane (I-35),
- `main_loop_blocked` – tryb czyszczenia zatrzymuje główną pętlę modułu,
- `input_dropped` – wejścia dotykowe ekranu SmartPanel, których kolejka do modelu od startu nie przyjęła
  (anomalia `input_dropped`),
- `screen_no_snapshot` – ekran nie dostał obrazu stanu od modelu w ciągu 5 s od startu i pokazuje widok
  serwisowy (anomalia `screen_no_snapshot`).

**`io8`** – tylko typ IO_MODULE_DIN_8 (od 2.0.0), w innych typach pola nie ma:

- `inputs` – wejścia DIN1–DIN8 po filtrze `Inertion` (bit n = DIN n+1),
- `reported` – maska, którą zgłasza odpowiedź na STATUS (zatrzask),
- `outputs` – zadane wyjścia DOUT1–DOUT8,
- `dl_active` – tryb logiki rozproszonej (brak kontaktu z CLU ponad 5 s),
- `direct`, `mains_hz` – wartości `SET_VOLTAGE_TYPE` i `SET_FREQUENCY`, zapisane bez skutku (A-133),
- `outputs_failed` – ostatni zapis wyjść do płytki się nie udał (anomalia `outputs_failed`),
- `output_writes`, `output_failures` – zapisy wyjść do płytki od startu i nieudane spośród nich.

**`flash_copy`** – typ SmartPanel: kopia flash modułu w NVS (A-118, 452 B: nazwy przycisków, typy stron, nazwy,
obiekty i grupy DL); typ IO_MODULE_DIN_8: grupy DL wejść i wyjść (A-132, 32 B); w innych typach same `false` i 0.
Nie jest ustawieniem użytkownika, tylko do odczytu.

- `stored` – w NVS jest kopia o oczekiwanym rozmiarze,
- `bytes` – jej rozmiar (0, gdy jej nie ma),
- `writes` – kopie zapisane od startu; model zapisuje kopię tylko wtedy, gdy jego spakowany obraz różni się od
  zapisanego,
- `write_failed` – ostatni zapis się nie udał (anomalia `copy_write_failed`).

### `POST /api/tfbus/reset_guard` 🔒

Zdejmuje zatrzaśniętą blokadę nadawania (A-119). Zadanie `tfbus` przyjmuje żądanie w ciągu 100 ms i zapisuje je
w dzienniku. Odpowiedź: `200 {"ok":true}` albo 409 „zabezpieczenie nadawania nie zadziałało”, gdy blokada nie
jest zatrzaśnięta. Blokadę zdejmuje też restart.

## Komunikaty błędów – uzupełnienie

Teksty `error` zwracane przez trasy, których opisy tras wyżej nie wymieniają. Format to zawsze
`{"error": "…", "field": "…"}` (`field` tylko tam, gdzie je podano). Komunikaty walidacji ustawień
(`POST /api/config`, 400 z `field` = nazwa pola) pochodzą z `settings::error_message`
(`lib/core/settings_model`), np. „nazwa hosta: 1-32 znaki, litery/cyfry/'-', bez '-' na brzegach”.

| Trasa | Kod | `error` |
|---|---|---|
| każda 🔒 | `401` | „wymagane logowanie” (bez nagłówka `WWW-Authenticate`) |
| każda zmieniająca stan | `403` | „zapytanie z innej strony odrzucone” (brak `X-Requested-With: fetch` albo obcy `Origin`) |
| każda `/api/` przed pierwszym hasłem | `401` | „najpierw ustaw hasło administratora” |
| każda `/api/` | `503` | „zapisane hasło jest nieczytelne, spróbuj ponownie” |
| `POST /api/login` | `429` | „za dużo prób, spróbuj za kilka minut” |
| `POST /api/config` | `400` | „hasło zmienia się w Ustawienia → Dostęp” (`field: admin_pass`) |
| każda z ciałem JSON | `400` | „niepoprawny JSON”, „oczekiwany obiekt JSON”, „przekroczony czas odbioru danych” |
| każda z ciałem JSON | `413` | „zbyt duże zapytanie” |
| każda z ciałem JSON | `503` | „brak pamięci na przetworzenie zapytania” (przy analizie JSON-u zabrakło pamięci; liczone w `web.json_nomem`) |
| każda | `500` | „brak pamięci” |
| `GET` ścieżki bez trasy i bez pliku strony | `404` | „nie znaleziono” |
| `POST /api/config` | `503` | „ustawienia zajęte, spróbuj ponownie” |
| `POST /api/config` | `500` | „zapis w pamięci nieudany – ustawienia bez zmian” |
| `POST /api/config/reset` | `500` | „przywrócenie ustawień nieudane” |
| `POST /api/power` | `400` + `field: "action"` | „nieznana akcja (screen_off, wake, deep_sleep)” |
| `POST /api/power` | `409` + `field: "action"` | „Głęboki sen jest niedostępny na tej płytce” (`deep_sleep` na płytce bez funkcji głębokiego snu) |
| `GET /api/coredump` | `404` | „brak zrzutu pamięci” |
| `DELETE /api/coredump` | `500` | „usunięcie zrzutu nieudane” |
| `PUT /api/plugins/config` | `400` | „konfiguracja musi być obiektem JSON” |
| `GET /api/clu/devices` | `503` / `500` | „lista modułów jeszcze niegotowa” / „lista modułów jest uszkodzona” |
| `GET /api/clu/ports` | `503` | „stan portów chwilowo niedostępny” |
| `PUT /api/clu/devices` | `503` | „poprzedni zapis modułów jeszcze trwa”, „zapis modułów nie zdążył” |
| `PUT /api/clu/devices` | `413` | „zbyt duże zapytanie” (ciało o rozmiarze `devices_json_bytes` płytki albo większe: 65536 B na płytkach S3, 6144 B na KC868-A8) |

Odpowiedź `POST /api/config` jest opisana w rozdziale „Ustawienia”. Gdy `network_restart` ma wartość `true`,
strona WWW nie zgłasza błędu, jeśli ponowny odczyt ustawień się nie uda.

## Stan ekranu i diod SmartPanelu

Stan wyświetlacza SmartPanelu (`OnDisplayOn` / `OnDisplayOff`, `display_on`) i stan diod przycisków
(`ButtonsLEDMode`, `LedState`) to cechy obiektu Grentona. `/api/status` ich nie udostępnia; czytać i zmieniać
mogą je tylko skrypty OM i zdarzenia CLU. Włączeniem i wyłączeniem ekranu LCD zarządza `power_manager`. Metoda
`SwitchOnDisplay` (`execute(0)`) obiektu PANEL wybudza go przez `power_manager::request(Wake)`. Moduł nie ma
metody wyłączającej ekran.
