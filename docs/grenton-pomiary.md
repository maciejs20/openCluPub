# Pomiary integracji z Grentonem (etap 1)

Wyniki pomiarów P-xx z [grenton.md](grenton.md) rozdz. 9. Każdy wpis: data, układ, źródło (log
`device-sim`), wynik, wniosek dla projektu. Pomiar z jednego przebiegu oznaczony jako wstępny.

## Przebieg 1 – 2026-10-06, OM 1.13.1 ↔ device-sim (wstępny)

Układ: OM i `device-sim` na tym samym komputerze z Linuksem (10.77.11.196), SN `00989681`,
jeden IO_MODULE_DIN_8. OM: wyszukanie, Secret Key, adres IP pozostawiony bez zmian
(10.77.11.196), wysyłka konfiguracji. Wynik: OM przerwał wysyłkę błędem konfiguracji dostępu
do chmury (szczegóły – P-13).

### P-03 – `set_clu_ip` / `set_key`

- `req_set_clu_ip:<SN %08x>:<IP>:<brama>\r\n` – kluczem sesji (prywatny + IV urządzenia); brama
  obecna (10.77.11.254).
- `req_set_key` po **ok. 1,0 s** od odpowiedzi `resp_set_clu_ip`, z nowego portu źródłowego,
  kluczem sesji, **na nowy adres z `set_clu_ip`**. W pierwszej próbie (adres 10.77.11.100 inny niż
  urządzenia) `set_key` nie dotarł i OM zgłosił błąd potwierdzenia nowego klucza – urządzenie musi
  przyjąć nowy adres przed `set_key` (zgodne z D-06: panel przechodzi na adres z ramki).
- Każda ramka OM z nowego portu źródłowego UDP.

### P-04 – postać `req_start_ftp`

`req_start_ftp` **bez `\r\n`** (sam typ). OM wysyła je **przed każdym transferem TFTP**, z jednego
stałego portu źródłowego w ramach wysyłki; odpowiedź `resp:OK` kluczem projektu przyjęta.

### P-08 – TFTP (częściowo)

- Tryb `netascii`, bez opcji (bez `blksize` – bloki 512 B), nazwy plików małymi literami
  (`a:\config.txt`, `a:\om.lua`).
- Kolejność wysyłki konfiguracji: RRQ `config.txt` → RRQ `om.lua` (brak → błąd 1, OM kontynuuje;
  drugi raz po ok. 8 s) → WRQ `SETTINGS.USR` (0 B) → WRQ `MAIN.LUA` → WRQ `OM.LUA` → WRQ `USER.LUA`
  (0 B) → RRQ `CLOUD-PUBLIC.CRT` → RRQ `CLOUD-PUBLIC.CSR`.
- Zapisy w netascii przychodzą z **CRLF** (MAIN.LUA: 20 CRLF, 0 samotnych LF; OM.LUA 4868 B:
  198 CRLF, 0 LF). Kopie `_W_` w projekcie OM mają LF (F-19) – OM zamienia końce linii przy
  wysyłce, a CLU zapisuje bajty bez zmian.
- Nowy plik spoza planu: **`a:\SETTINGS.USR`** (0 B przy pustym projekcie) – do opisu w 6.3.
- Czas oczekiwania OM na `resp_reset` – niezmierzony (OM nie doszedł do `req_reset`).

### P-11 – jak OM sprawdza życie CLU

Po wysyłce OM co **10,0 s** (odstępy 10 003–10 053 ms) wysyła `req:<IP OM>:<sesja 6 hex>:checkAlive()\r\n`,
za każdym razem z nowego portu źródłowego i z nową sesją. `req_check_alive` nie wystąpiło.
Oczekiwana odpowiedź to wynik `checkAlive()` z `main.lua` – SN `%08x` (F-39); `device-sim`
odpowiadał `nil` (poprawione – odpowiada SN). Skutek odpowiedzi `nil` w OM – niezmierzony.

### P-13 – pliki chmury

**Log (przebieg 1):** OM przy wysyłce konfiguracji czyta `a:\CLOUD-PUBLIC.CRT`, a po błędzie 1 –
`a:\CLOUD-PUBLIC.CSR`; błąd 1 na obu → komunikat o nieudanej konfiguracji chmury, bez `req_reset`.
CLU mimo to pojawia się w OM jako aktywne.

**OMJ** (dekompilacja `com.grenton.om.configurations.a` i `commands.clu.transferconfig.n`; nazwy
plików, adresy i komunikaty zaszyfrowane AES kluczem z `EncryptUtil`, odszyfrowane lokalnie):

1. Po wysłaniu plików (`FilesGeneratorFacade`) OM wywołuje konfigurację chmury **tylko gdy cecha
   CLU `UseCloud` (XML `fv203`: index 18, `default="1"`) ma wartość początkową `"1"`**.
2. Odczyt `a:\CLOUD-PUBLIC.CRT`: **dowolna niepusta treść** = „certyfikat istnieje” – koniec, sukces.
   Treść nie jest sprawdzana. Błąd TFTP albo pusty plik = brak certyfikatu.
3. Brak certyfikatu: odczyt `a:\CLOUD-PUBLIC.CSR` (pusty/brak → błąd), wysłanie CSR do API Grentona
   w AWS (`POST v1/certificate`, parametry `thingName` = nazwa CLU, `thingType` = `CLU`,
   `serialNumber`), pobranie certyfikatu głównego (`GET v1/certificate/root`), zapis na CLU
   `CLOUD-PUBLIC.CRT` i `CLOUD-ROOT.PEM` przez TFTP.
4. Dowolny błąd w 3 (brak internetu, brak CSR, odpowiedź API ≠ 200) → okno „konfiguracja chmury
   nie powiodła się”, CLU oznaczone jako aktywne, ale **`req_reset` nie jest wysyłany** (CLU nie
   przeładowuje skryptów) i obiekty projektu **pozostają oznaczone jako niewysłane** – następne
   „Wyślij” powtórzy całość.
5. `req_reset` (`commands.clu.v`): do 3 prób, czekanie na `resp_reset` 15 s każda; wariant
   `req_reload_scripts` zamiast `req_reset` (flaga w OM) – typ ramki spoza listy 6.4.

Wniosek: bez internetu OM działa z CLU, które ma już CRT (prawdziwe CLU po pierwszej konfiguracji)
albo ma `UseCloud = 0`. Nowe CLU z `UseCloud = 1` bez internetu kończy wysyłkę błędem jak w logu.

Źródła po stronie CLU (DUMP `regenerate_certificates`, `dump:243396`, `mqtt_task`):
- CLU przy starcie sprawdza certyfikaty (`validate_certs`), przy błędzie tworzy klucz
  `a:\CLOUD-PRIVATE.PEM` i żądanie `a:\CLOUD-PUBLIC.CSR` (podmiot `CN=Cert,O=mbed TLS,C=UK`) oraz
  usuwa `a:\CLOUD-ROOT.PEM` i `a:\CLOUD-PUBLIC.CRT`; to samo na `req_cert_gen`;
- certyfikaty w SNAP (4 CLU): podmiot `CN=Cert, O=mbed TLS, C=UK`, wystawca Amazon Web Services
  (AWS IoT), ważne do 2049, PEM 986 B z CRLF.

Decyzja dla panelu (do wpisania w 6.3): panel **nie udostępnia CSR** (OM zarejestrowałby
nieistniejące CLU w chmurze Grentona) i udostępnia niepusty `CLOUD-PUBLIC.CRT` (samopodpisany,
generowany raz) – wtedy OM pomija chmurę niezależnie od `UseCloud` i dostępu do internetu.
Potwierdzone w przebiegu 2.

## Przebieg 2 – 2026-10-06, OM 1.13.1 ↔ device-sim z `--cloud-crt` (wstępny)

Układ jak w przebiegu 1, SN `10000001`, `device-sim --cloud-crt` z samopodpisanym certyfikatem
(`CN=Cert,O=mbed TLS,C=UK`, 1208 B po zamianie na CRLF). OM: wyszukanie, Secret Key, adres bez
zmian, wysyłka. **Wynik: wysyłka bez uwag, CLU aktywne.**

- **P-13 – potwierdzone:** RRQ `CLOUD-PUBLIC.CRT` (1208 B, 3 bloki) → OM nie czyta CSR i nie
  łączy się z chmurą; 3 ms później `req_reset`.
- **P-05 – potwierdzone:** OM przyjmuje `resp:OK` (na `set_key`, `req_start_ftp`) i
  `resp_reset:<IP>` w formacie CLU. `resp_reset` wysłany od razu (bez czekania na Lua) – przyjęty.
- **`req_reset` dwa razy:** `req_reset:<IP OM>\r\n` o 17:03:47.944 i ponownie po 636 ms, z innego
  portu; oba z odpowiedzią. Przyczyna po stronie OM – nieustalona (jedna próba z `commands.clu.v`
  kończy pętlę po `resp_reset`). Panel musi znosić powtórzony `req_reset` (drugie przeładowanie Lua
  zaraz po pierwszym) – do decyzji w 2.2.
- **P-11:** `checkAlive()` co 10,0 s; odpowiedź SN `%08x` (`10000001`) – OM bez uwag.
- **P-08:** kolejność i postać transferów jak w przebiegu 1 (OM.LUA 4922 B, 198 CRLF).
- **P-04:** jak w przebiegu 1 – `req_start_ftp` bez `\r\n` przed każdym transferem, z jednego portu.

## Przebieg 3 – 2026-10-06, ten sam device-sim: podgląd cech i ponowna wysyłka (wstępny)

**Podgląd cech modułu** (otwarcie obiektu w OM): `req:<IP OM>:<sesja>:SYSTEM:clientRegister("<IP OM>",4344,<id>,{{DIN1459,1},{DIN1459,2},…})\r\n`
– id klienta losowe (31640, 61623), lista `{obiekt,indeks cechy}` w kolejności z OM; po zamknięciu
`SYSTEM:clientDestroy("<IP OM>",4344,<id>)` (**trzy argumenty**, nie samo id). Odpowiedź `nil`
z `device-sim` → OM: błąd odświeżania cech – oczekiwany na tym etapie.

Format odpowiedzi według OMJ (`utils.c`, `model.ClientReport`): wynik `req:` musi mieć postać
`clientReport:<id>:{w1,w2,…}` (odpowiedź dzielona po `:` – co najmniej 6 pól; wartości rozdzielone
przecinkami poza cudzysłowami i nawiasami `{}`); `error:<kod>` → kod błędu w OM. Raporty
asynchroniczne na port 4344 mają tę samą postać (`resp:<IP>:<sesja>:clientReport:<id>:{…}`).
Odczyt jednorazowy (`fetchValues`) – odpowiedź z `:values:`. Zapis samych wartości (liczby, teksty,
`nil`) – nadal P-10b.

Przy kliknięciu CLU (cechy wbudowane) w logu nie ma żadnej ramki poza `checkAlive()` – OM zgłosił
błąd bez zapytania; przyczyna nieustalona.

**Ponowna wysyłka** (zmieniony projekt): `req_start_ftp` + WRQ `MAIN.LUA`, `OM.LUA` (5024 B, 203 CRLF),
`USER.LUA`, RRQ `CLOUD-PUBLIC.CRT`, **jeden** `req_reset`. Bez odczytu `config.txt`/`om.lua` i bez
`SETTINGS.USR` – te są tylko przy pierwszej wysyłce do nowego CLU. Podwójny `req_reset` z przebiegu 2
wystąpił więc tylko przy pierwszej wysyłce.

## Przebieg 4 – 2026-10-06, raporty z wartościami 0 (wstępny)

`device-sim` odpowiada na `clientRegister` tekstem `clientReport:<id>:{0,…}` (po jednej wartości na
pozycję). **OM przyjmuje raport i pokazuje „0”** – format F-34 potwierdzony; zapis wartości innych
typów nadal P-10b.

- Cechy CLU: `clientRegister` z `{CLU268435457,<i>}` – nazwa obiektu CLU w `om.lua` to `CLU` + SN
  **dziesiętnie** (0x10000001 = 268435457); 31 pozycji, indeksy 0–3, 5–13, 17–31, 33–35 (31 aktywnych
  cech XML `fv203`, F-02).
- Moduł: `{DIN4184,<i>}` – 7 cech DIN w kolejności 1, 2, 3, 0, 6, 4, 5.
- Odczyt jednorazowy: `SYSTEM:fetchValues({{STO99999,1}})` (Storage, F-36) – OM oczekuje `values:{…}`
  (OMJ `FetchValues`); `device-sim` odpowiada teraz `values:{0,…}`.
- Pierwsza wysyłka do nowego CLU znów z **dwoma `req_reset`** (odstęp 621 ms) – powtarzalne
  (przebiegi 2 i 4), ponowna wysyłka – jeden (przebieg 3).

## P-17 – składanie fragmentów IPv4 w SDK panelu (2026-10-06)

Źródło: `framework-arduinoespressif32-libs` z `esp32-3.2.0-h` (SDK „high_perf”, potwierdzone
`CONFIG_SPIRAM_XIP_FROM_PSRAM`), `esp32s3/qio_opi/include/sdkconfig.h`:
`CONFIG_LWIP_IP4_FRAG 1` (wysyłanie fragmentów), **`CONFIG_LWIP_IP4_REASSEMBLY` – brak (wyłączone)**,
`CONFIG_LWIP_UDP_RECVMBOX_SIZE 6`.

Wniosek: panel nie odbierze datagramu UDP większego niż jedna ramka (MTU 1500 → 1472 B danych UDP).
OM sam dzieli `clientRegister`/`fetchValues` po przekroczeniu 1300 znaków treści
(OMJ `OMLCommand.buildRegisterCommandFromValues`, `n4 = 1300`), więc ramki OM mieszczą się w jednym
datagramie także po AES (+ do 16 B). SDK zostaje bez zmian (biblioteki prekompilowane); większe
`req:` od innych CLU – odrzucane przez stos, limit opisany w statusie i `docs/api.md` w 2.1.
Kolejka UDP 6 pakietów – do sprawdzenia przy serii ramek OM w 2.4.

## Przebieg 5 – 2026-10-06: ponowne wyszukanie, widok firmware, diagnostyka (wstępny)

**P-02 / P-18 – ponowne wyszukanie:** discovery dotarło już przy znanym kluczu projektu (proof
liczony z klucza projektu); OM przyjął CLU i **ponownie** wysłał `set_clu_ip` i po 6 ms `set_key`
(kluczem sesji), potem odczyt `config.txt` (2×), `om.lua` (istniejący – 4922 B), wysyłkę i dwa
`req_reset`. Do ustalenia: czy OM pytał ponownie o Secret Key (gdy nie – klasyfikacja PROJECT_KEY).

**P-12 – „Odśwież moduły”:** w OM 1.13.1 nie ma tej funkcji w menu. `req_refresh_modules` wysyła tylko
„Wyczyść CLU” i tylko dla CLU z `getSupportWiFi()` (OMJ `commands.clu.s`, `commands.clu.w`, limit 30 s,
odpowiedź `resp_refresh_modules…`). Dla `CLU_ZWAVE_2` listę modułów OM bierze z odczytu `config.txt`
(`GrabCLUInputsOutputsAction`) – obsługa `req_refresh_modules` w panelu niepotrzebna do zgodności
z OM; zostaje jak w DUMP (tania).

**P-20 – widok firmware:** OM wysłał `CLU268435457:get(17)` (cecha FirmwareVersion) i
`req:/10.77.11.196:0000f46b:checkAlive()` – **adres w postaci `InetAddress.toString()` z ukośnikiem,
bez `\r\n`** (OMJ `CheckAliveLuaRequest`; OM przyjmuje każdą odpowiedź zaczynającą się od `resp:`).
`device-sim` odrzucał tę ramkę (pole IP nie było adresem) → status **DISCONNECTED**; `get(17)` → `nil`
→ „Bieżący Firmware: nil”. Poprawione: pole adresu w `req:` nie jest sprawdzane (odpowiedź idzie na
adres źródłowy – D-08), `get(17)` zwraca wersję.
`req_refresh_config` i odczyt `CONFIG.JSON` (OMJ `GetDevicesStructureTask`) nie wystąpiły – do
powtórzenia po poprawce.

**Wersja w FirmwareVersion – wpływ na D-01** (OMJ `commands.clu.transferconfig.r`, `utils.b.d`):
przed wysyłką konfiguracji (CLU bez Wi-Fi) OM czyta `get(17)`; brak/`timeout` → błąd; wartość
pasująca do `[0-9]+(\.[0-9]+)*` i mniejsza niż `4.05.30` → błąd „nieprawidłowy firmware”; wartość
z przyrostkiem (prawdziwe CLU: `5.15.12-2607`, SNAP `config.json`) nie przechodzi wzorca – wyjątek
jest logowany, sprawdzenie pominięte. **Panel nie może więc podawać gołej wersji `0.1.x`.**
Do decyzji w D-01: postać jak prawdziwe CLU (`<x.y.z>-<build>`), wartość potwierdzić `probe` (P-19b).

**P-21 – diagnostyka:** `req_diagnostic_refresh:<IP OM>:<sesja 8 hex>` (bez `\r\n`), OM czeka 5 s na
**`resp_diagnostic_refresh:<sesja>:`** + kod (`ERROR:1`/`ERROR:2` = błąd, reszta = sukces) – OMJ
`GetTFTPDiagnosticDtoRequest`, zgodne z DUMP `diagnosticPackRefresh` (typ odpowiedzi, sesja z żądania,
bez IP). `device-sim` odpowiadał samym `SUCCESS` → OM po 5 s pominął pobranie pakietu i pokazał
„DIAGNOSTICS OFF” z danymi z projektu (FwVersion z `get(17)`). Poprawione na
`resp_diagnostic_refresh:<sesja>:SUCCESS`. Diagnostyka działa tylko dla `hwType 19` z
`fwApiVer ≥ 507` (dla `hwType 18` – `≥ 1400`).

### „Pobierz paczkę diagnostyczną” (przebieg 5)

Przebieg zgodny z OMJ `transferconfig.n.a(CLU)`: `req:` `CLU<SN>:execute(6, "debug")` (metoda
**DumpDebug**, XML `fv203` index 6, parametr `Name` 3–8 znaków – CLU zapisuje zrzut do
`a:\debug.bin`), potem bez czekania na wynik `req_start_ftp` + RRQ kolejno `main.lua`, `user.lua`,
`om.lua`, `config.txt`, `CONFIG.JSON`, `debug.bin` (małe litery poza `CONFIG.JSON`). Błąd pobrania
pliku jest tylko logowany w OM (bez przerwania). `cloud-public.crt` i `diagnostic_pack.json` w SNAP
pochodzą z innych ścieżek (wysyłka konfiguracji – P-13, widok diagnostyki – P-21), nie z tej funkcji.
Wynik: wszystkie pliki pobrane, `debug.bin` 0 B przyjęty – zgodnie z 6.3 (`a:\DEBUG.BIN` – 0 B).
Panel: `DumpDebug` może zwracać `nil` i nic nie zapisywać (0 B wystarcza OM).

## Przebieg 6 – 2026-10-06: po poprawkach, `--fw-ver 5.15.12-2607` (wstępny)

Pełny przebieg bez błędów w OM: wyszukanie, Secret Key, wysyłka, widok firmware, widok diagnostyki,
paczka diagnostyczna, ponowna wysyłka.

- **P-20 – widok firmware: OK.** Kolejność: `CLU<SN>:get(17)` → `5.15.12-2607`; `req:/<IP>:<sesja>:checkAlive()`
  (odpowiedź przyjęta); `req_refresh_config` (bez `\r\n`) → `resp_refresh_config:<IP>:00000000`
  przyjęte; `req_start_ftp` + RRQ `a:\CONFIG.JSON` (366 B). OM pokazał CLU „Bieżący 5.15.12-2607,
  docelowy 5.15.24-2635, Status OK” i moduł IO_MODULE_DIN_8 (30-1-2) „2.0.2 / docelowy 2.0.2-2438A,
  OK” – `fwVer` z `config.json` modułu (F-08) przyjęty. Wniosek dla D-01: z wersją CLU starszą od
  katalogu OM proponuje aktualizację – panel ignoruje ramki aktualizacji (D-11), więc próba
  aktualizacji z OM skończy się błędem; opis w WWW panelu (ryzyko w rozdz. 10).
- **P-21 – widok diagnostyki: OK.** `req_diagnostic_refresh:<IP>:<sesja>` → `resp_diagnostic_refresh:<sesja>:SUCCESS`,
  zaraz `req_start_ftp` + RRQ `m:\DIAGNOSTIC_PACK.JSON` (464 B). OM: Status OK, chmura „Niepołączony”
  (`cloudConn: 0`), napięcie 0.0 V (`voltage: 0` – P-19b), FwVersion z pakietu.
- **Ponowna wysyłka:** jeden `req_reset` (jak w przebiegu 3). Podwójny `req_reset` – tylko przy
  pierwszej wysyłce do nowego CLU (przebiegi 2, 4, 6).
- **Paczka diagnostyczna:** jak w przebiegu 5.

## P-14, P-15 – stałe z DUMP (2026-10-06)

Źródło: `dump_CLU_ZWAVE_2-19-1-3-5.13.02-2419` (firmware 5.13.02), wartości natychmiastowe w ASM.

| Stała | Wartość | Miejsce (`dump:N`) | Znaczenie |
|---|---|---|---|
| `CFG_L_SYSTEM_MAX_COROUTINES` | 256 | 376541 (`MOV.W R0,#256` przed `coroutine_man_create`) | limit korutyn menedżera (zdarzenia, `req:`, `OnInit`) |
| `L_BASE_REFS_FOR_EVENT` | 6 | 269630 (`_mem_alloc_zero(24)` = 6 × `int32`) | funkcji podpiętych do jednego zdarzenia obiektu |
| `CLU_MAX_CLIENTS` | 100 | 392402 (`CMP R0,#101; BCC`) | klientów `clientRegister`; przy 101. `clientGarbageCollector` usuwa **pierwszego z listy** |
| `UDPS_MAX_MESSAGE_SIZE` | 2047 | 388167 (`MOVW R0,#2047`) | bufor odbioru UDP (panel: i tak ≤1472 B – P-17) |
| `UDPS_SESSION_TIMEOUT` | 40 | 361567 (`MOVS R0,#40`), 362128 (`CMP R3,#41`) | życie sesji wywołania zdalnego (P-14) – w cyklach GC |
| `UDP_TIMER_TICK_MS` | 10 | 388170 | takt licznika `my_msec` zadania UDP |

**P-14 – remote call time limit (corrected 2026-10-13, 0.2.1):** the earlier reading (counter grows per
garbage-collector pass, so the time depends on traffic; panel limit 5000 ms) was wrong. 5.15.24 code
(`build/audit-3.1-protocol.md` row 2): `UDPs_SendReq` (`FUN_000c382e`, N:145179) creates the session with counter
40, or 0 when the body contains `:get(` or `getVar(`; `UDPs_SessionRefresh_unsafe` (`FUN_000c3c2e`, N:145458),
called from `Udp_TimerEvent` every 10 ms tick, adds 1 and kills the session above 40. So a read call lives
≈ 410 ms and any other call ≈ 10 ms (10–20 ms with the tick phase); then `l_remote_clu_call_cont` raises
`OnNoResponse` and returns `"error"`. The panel does the same since 0.2.1 (`clu_env::remote_session_ms`, operator
decision 2026-10-13 "as in the dump"); `cfg::kGrentonRemoteCallMs` is removed. Not measured on two real CLUs yet.

**P-15:** wartości jak w tabeli; kolejność usuwania klientów – pierwszy na liście (kolejność dodawania
– `list_add` vs `list_add_tail` – nieustalona; panel: najstarszy).

## P-22 – wczytanie Lua na ESP32-S3 (2026-10-08)

Obraz `bin/lua-p22` (prototype removed in 0.2.15), wgrany z Maca (`platform/scripts/flash/flash_mac.sh --dir bin/lua-p22`). Fikstury
syntetyczne: `user.lua` 92 KB, `om.lua` 112 KB, `OnInit` woła `set` 1800 razy. Lua 5.3.6,
alokator w PSRAM, `lua_Integer` 8 B. Szerokość potwierdzona potem w P-10. Test Unity:
1 zaliczony, 0 błędów.

| Faza | Czas |
|---|---|
| `user.lua` | 346 929 µs |
| `om.lua` | 352 952 µs |
| `OnInit` | 4 448 µs |
| suma | 704 329 µs |

Szczyt sterty Lua: 1 901 216 B. Po wczytaniu zostaje 1 862 716 B (zdefiniowane funkcje).
`cfg::kGrentonLuaLoadMaxMs` = 1409 (sufit z 2 × 704,329 ms).

Przy starcie tego obrazu nadzór zgłosił stary zrzut pamięci w flash (13 348 B). Sam pomiar
przeszedł.

## P-10 – typy wartości na CLU220000001 (2026-10-08)

Skrypt `tools/grenton-sim/fixtures/p10.lua` wgrany na główne CLU. Wynik w dzienniku przez
`logInfo`, nie przez `return`. Lua 5.3. `math.maxinteger` = 9223372036854775807,
`math.mininteger` = -9223372036854775808. `lua_Integer` ma 64 bity, tak jak prototyp P-22.
Pomiaru P-22 nie powtarzamy.

| Wyrażenie | math.type | tostring |
|---|---|---|
| `1` | integer | 1 |
| `1.5` | float | 1.5 |
| `-0.004` | float | -0.004 |
| `2^53` | float | 9.007199254741e+15 |
| `0x7fffffff+1` | integer | 2147483648 |
| `7//2` | integer | 3 |
| `3/2` | float | 1.5 |
| `a:b` | string | a:b |
| `true` | boolean | true |
| `nil` | nil | nil |
| `{}` | table | table: 702fb570 |
| `1,2` | dwa wyniki, oba integer | 1 i 2 |

Błąd składni `)`: `[string ")"]:1: unexpected symbol near ')'`.
`error("x")`: `a:\user.lua:4146: x`.
`checkAlive()` zwraca tekst `0d1cef01` (SN `%08x`, 220000001).
`CLU220000001->Uptime` = 46 (integer, sekundy). `Date` = `2026-10-08` (string).
`State` = 2 (integer). `UnixTime` na tym CLU nie istnieje; czas lokalny to cecha `LocalTime`.
`DOUT:get(0)` ten przebieg nie obejmował.

To są typy w interpreterze (`tostring`, `math.type`). Zapis liczby w ramce `resp:` zostaje
przy F-32: całkowita `%lld`, inna `%.2f`.

## P-19b – chmura, napięcie i wersja na CLU220000001 (2026-10-08)

Skrypt `tools/grenton-sim/fixtures/p19b.lua`, dziennik `logInfo`.

| Cecha | Typ | Wartość |
|---|---|---|
| `UseCloud` | boolean | true |
| `CloudConnection` | boolean | false |
| `BusVoltage` | float | 24.719 |
| `VoltageFrequency` | integer | 50 |
| `DefaultVoltageValue` | integer | 230 |
| `LocalTime` | integer | 1791448131 (sekundy, znacznik czasu) |
| `FirmwareVersion` | string | `05.15.24-2635` |

Panel nie mierzy napięcia magistrali. Zero CLU sygnalizuje jako awarię, więc w diagnostyce
podaje odczyt z P-19b: 24.719. `cloudConn` zostaje 0, bo `CloudConnection` było false. Tekst wersji w protokole to
`cfg::kGrentonFwVer` = `05.15.24-2635`, ze zerem z przodu, nie wersja panelu.

## P-19 – wejście, wyjście i napięcie modułu IO1 (2026-10-08)

Skrypt `tools/grenton-sim/fixtures/p19.lua` na CLU220000001. Nazwy z
projektu OM instalacji operatora (`docs/non-free/grentonProjekt/`).

| Obiekt | Cecha | Typ | Wartość |
|---|---|---|---|
| `I_IO1_I1_PK200_L42led_sypWej` | `Value` | integer | 0 |
| `O_IO1_O1_ogrzSalon_CH1` | `Value` | integer | 1 |
| `IO1_PowerSupplyVoltage_01` | `Value` | float | 24.35 |

Wejście w spoczynku jest 0, załączone wyjście jest 1. Napięcie modułu to float, inne niż
`BusVoltage` CLU (24.719). Panel w diagnostyce modułu podaje 24.35.

## Telnet 23 i dziennik CLU na panelu 0.1.80 (2026-10-09)

Firmware 0.1.80 (build 2026-10-09 11:38), `10.77.11.46`, projekt `test.omp`, OM z `10.77.11.196`.
Operator przeszedł punkty 21–26 z `docs/testy.md` – wszystkie zaliczone:

- port 23 przy poziomie OFF odmawia połączenia;
- OM → Diagnostyka → Logi łączy się, a pulpit pokazuje chip telnetu;
- `logInfo(...)` z `req:` i ze skryptu daje w OM wiersz z datą i `[INFO]`;
- drugi klient `nc` przy otwartym OM jest od razu zamykany;
- po `AddToLog` cecha `Log` zwraca tekst (sonda: `CLU100000002:get(1)` → `tets`), a po
  `ClearLog` jest pusta;
- `USER.LUA` z `logInfo` wczytuje się bez błędu.

`AddToLog` nie pojawia się w oknie logów OM. Prawdziwe CLU robi tak samo: `lLocalCluClass_AddToLog`
pisze tylko do pliku i na konsolę `DEBUG_PRINTF`, nie do kolejki telnetu.
Przed testem OM przestał odszyfrowywać odpowiedzi panelu (Z-15). Pomógł restart OM.

## Cechy IO na panelu 0.1.53 (2026-10-08)

Firmware 0.1.53, `10.77.11.46`, projekt `test.omp`. Start bez paniki, `lua scripts loaded, stubs 3`,
stos wolny 9212 B z 24 KB. Pulpit: Lua wczytana, `zaślepki 3` (zostaje po `checkAlive()`).

| Wyrażenie | Odpowiedź |
|---|---|
| `DOU8676:get(0)` | `resp:…:0` |
| `DIN1314:get(0)` | `resp:…:0` |
| `POW7118:get(0)` | `resp:…:24.35` |
| `POW7118:get(3)` | `resp:…:0.50` (czułość ustawiona w `OnInit` skryptu) |

## req: na panelu, projekt testowy (2026-10-08)

Firmware 0.1.50, panel `10.77.11.46`, klucz z `docs/non-free/grentonProjekt/test.omp`
(nie z produkcji). Sonda z `10.77.11.196`.

| Wyrażenie | Odpowiedź |
|---|---|
| `1` | `resp:10.77.11.46:00000001:1` |
| `1.5` | `resp:10.77.11.46:00000002:1.50` |
| `checkAlive()` | `resp:10.77.11.46:00000003:05f5e102` |
| `)` | brak ramki; dziennik: `błąd składni req:` |
| `1, 2` | brak ramki; dziennik: `kilka wyników req:, zapis nieznany` |

`GET /api/status`: `lua_loaded` false, `lua` = `bez skryptów`, faza `project`,
SN 100000002. Napis o błędzie znika po następnym udanym `checkAlive()` (OM pyta
co około 10 s, ramka 38 B). Wcześniej w tym samym biegu OM wysłał większe `req:`
(625 B i 73 B); dziennik: `błąd wykonania req:` – interpreter nie ma jeszcze obiektów.

## Próba panelu – 2026-10-07, om-sim i Object Manager

Firmware panelu (etap 2.1, bez Lua). Adres po `set_clu_ip`: `10.77.11.46`. Nadawca ramek:
`10.77.11.196:43653`.

**`om-sim` na panelu – zaliczone.** Dziennik panelu ma pełny przebieg akceptacyjny narzędzia
(kolejność jak `runAcceptance`): discovery (odpowiedź po 1901 ms), `set_clu_ip` → `10.77.11.46`,
`set_key`, `start_ftp` z zapisem klucza (`start_ftp key stored`), zapis i odczyt `a:\USER.LUA`,
odczyt `a:\CONFIG.TXT` (pakiet DATA 102 B), `resp_reset:10.77.11.46`, drugie discovery (odpowiedź
po 9401 ms) i kolejne `start_ftp` z `key already stored` – bez ponownego `set_key`. Dalej
`refresh_modules`, `refresh_config`, dwa odczyty `a:\CONFIG.JSON` (DATA 253 B), diagnostyka,
`m:\DIAGNOSTIC_PACK.JSON` (DATA 318 B), `a:\DEBUG.BIN` (DATA 4 B, plik pusty),
`a:\CLOUD-PUBLIC.CRT` (trzy bloki danych 512+512+184 = 1208 B), `a:\CLOUD-PUBLIC.CSR` (TFTP op 5,
błąd), `req_check_alive` i dwa `req:` (38 B i 36 B – `checkAlive()` oraz `CLU:get(0)`).
W tym dzienniku nie ma restartu płytki między `resp_reset` a drugim discovery: klucz został
w NVS, a proces panelu działał dalej.

**Object Manager – zaliczone** (obserwacja przy panelu, bez osobnego dziennika ramek w tym
wpisie). Sterownik został dodany bez błędów. W OM widać obsługiwany przez panel moduł IO 8/8.
