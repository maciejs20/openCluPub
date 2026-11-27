# Pomiary zachowania CLU i Object Managera

Wyniki pomiarów oznaczonych `P-xx` w [grenton.md](grenton.md). Pomiary z Object Managerem (OM) robiono na
symulatorze urządzenia `device-sim` z `tools/grenton-sim`, pomiary na CLU – skryptami wgranymi na główne CLU
działającej instalacji. Pomiar z jednego przebiegu jest oznaczony jako wstępny. Ustalenia opisane jako „w kodzie
OM” pochodzą z analizy skompilowanego Object Managera 1.13.1.

## Przebieg 1 – OM 1.13.1 i device-sim (wstępny)

Układ: OM i `device-sim` na tym samym komputerze z Linuksem, SN `00989681`, jeden IO_MODULE_DIN_8. W OM:
wyszukanie, Secret Key, adres IP pozostawiony bez zmian, wysyłka konfiguracji. Wynik: OM przerwał wysyłkę
błędem konfiguracji dostępu do chmury (szczegóły w P-13).

### P-03 – `set_clu_ip` / `set_key`

- `req_set_clu_ip:<SN %08x>:<IP>:<brama>\r\n` jest szyfrowane kluczem sesji (prywatny + IV urządzenia). Brama
  jest obecna.
- `req_set_key` przychodzi ok. 1,0 s po odpowiedzi `resp_set_clu_ip`, z nowego portu źródłowego, szyfrowane
  kluczem sesji, na nowy adres z `set_clu_ip`. W pierwszej próbie (adres inny niż adres urządzenia) `set_key`
  nie dotarł i OM zgłosił błąd potwierdzenia nowego klucza. Urządzenie musi więc przyjąć nowy adres przed
  `set_key` (zgodne z D-06: openClu przechodzi na adres z ramki).
- Każda ramka OM przychodzi z nowego portu źródłowego UDP.

### P-04 – postać `req_start_ftp`

`req_start_ftp` przychodzi bez `\r\n` (sam typ). OM wysyła je przed każdym transferem TFTP, z jednego stałego
portu źródłowego w ramach wysyłki. Odpowiedź `resp:OK` zaszyfrowana kluczem projektu jest przyjmowana.

### P-08 – TFTP (częściowo)

- Tryb `netascii`, bez opcji (bez `blksize`, bloki po 512 B), nazwy plików małymi literami (`a:\config.txt`,
  `a:\om.lua`).
- Kolejność przy wysyłce konfiguracji: RRQ `config.txt` → RRQ `om.lua` (brak → błąd 1, OM kontynuuje; drugi raz
  po ok. 8 s) → WRQ `SETTINGS.USR` (0 B) → WRQ `MAIN.LUA` → WRQ `OM.LUA` → WRQ `USER.LUA` (0 B) → RRQ
  `CLOUD-PUBLIC.CRT` → RRQ `CLOUD-PUBLIC.CSR`.
- Zapisy w `netascii` przychodzą z CRLF (MAIN.LUA: 20 CRLF, 0 samotnych LF; OM.LUA 4868 B: 198 CRLF, 0 LF).
  Kopie plików w projekcie OM mają LF (F-19): OM zamienia końce linii przy wysyłce, a CLU zapisuje bajty bez
  zmian.
- OM zapisuje też plik `a:\SETTINGS.USR` (0 B przy pustym projekcie).
- Czas oczekiwania OM na `resp_reset` nie został w tym przebiegu zmierzony (OM nie doszedł do `req_reset`).

### P-11 – jak OM sprawdza życie CLU

Po wysyłce OM co 10,0 s (odstępy 10 003–10 053 ms) wysyła `req:<IP OM>:<sesja 6 hex>:checkAlive()\r\n`, za
każdym razem z nowego portu źródłowego i z nową sesją. `req_check_alive` nie wystąpiło. Oczekiwana odpowiedź to
wynik `checkAlive()` z `main.lua`, czyli SN jako `%08x` (F-39). Skutek odpowiedzi `nil` w OM nie został
zmierzony.

### P-13 – pliki chmury

**Z dziennika (przebieg 1):** OM przy wysyłce konfiguracji czyta `a:\CLOUD-PUBLIC.CRT`, a po błędzie 1 –
`a:\CLOUD-PUBLIC.CSR`. Błąd 1 na obu plikach daje komunikat o nieudanej konfiguracji chmury, bez `req_reset`.
CLU mimo to pojawia się w OM jako aktywne.

**W kodzie OM:**

1. Po wysłaniu plików OM wywołuje konfigurację chmury tylko wtedy, gdy cecha CLU `UseCloud` (XML `fv203`:
   indeks 18, `default="1"`) ma wartość początkową `"1"`.
2. Odczyt `a:\CLOUD-PUBLIC.CRT`: dowolna niepusta treść oznacza „certyfikat istnieje” i kończy sprawę sukcesem.
   Treść nie jest sprawdzana. Błąd TFTP albo pusty plik oznacza brak certyfikatu.
3. Brak certyfikatu: odczyt `a:\CLOUD-PUBLIC.CSR` (pusty albo brak → błąd), wysłanie CSR do API Grentona w AWS
   (`POST v1/certificate`, parametry `thingName` = nazwa CLU, `thingType` = `CLU`, `serialNumber`), pobranie
   certyfikatu głównego (`GET v1/certificate/root`), zapis na CLU plików `CLOUD-PUBLIC.CRT` i `CLOUD-ROOT.PEM`
   przez TFTP.
4. Dowolny błąd w kroku 3 (brak internetu, brak CSR, odpowiedź API inna niż 200) daje okno „konfiguracja chmury
   nie powiodła się”. CLU jest oznaczone jako aktywne, ale `req_reset` nie jest wysyłany (CLU nie przeładowuje
   skryptów), a obiekty projektu pozostają oznaczone jako niewysłane, więc następne „Wyślij” powtórzy całość.
5. `req_reset`: do 3 prób, na `resp_reset` OM czeka 15 s w każdej. Wariant `req_reload_scripts` zamiast
   `req_reset` (flaga w OM) to typ ramki spoza listy obsługiwanych (rozdz. 6.4 w [grenton.md](grenton.md)).

Wniosek: bez internetu OM działa z CLU, które ma już certyfikat (prawdziwe CLU po pierwszej konfiguracji) albo
ma `UseCloud = 0`. Nowe CLU z `UseCloud = 1` bez internetu kończy wysyłkę błędem jak w dzienniku.

**Po stronie CLU (z firmware):**

- CLU przy starcie sprawdza certyfikaty. Przy błędzie tworzy klucz `a:\CLOUD-PRIVATE.PEM` i żądanie
  `a:\CLOUD-PUBLIC.CSR` (podmiot `CN=Cert,O=mbed TLS,C=UK`) oraz usuwa `a:\CLOUD-ROOT.PEM`
  i `a:\CLOUD-PUBLIC.CRT`. To samo robi na `req_cert_gen`.
- Certyfikaty odczytane z 4 CLU: podmiot `CN=Cert, O=mbed TLS, C=UK`, wystawca Amazon Web Services (AWS IoT),
  ważne do 2049, PEM 986 B z CRLF.

**Decyzja dla openClu:** openClu nie udostępnia CSR (OM zarejestrowałby nieistniejące CLU w chmurze Grentona)
i udostępnia niepusty `CLOUD-PUBLIC.CRT` (samopodpisany, generowany raz). OM pomija wtedy chmurę niezależnie od
`UseCloud` i dostępu do internetu. Potwierdzone w przebiegu 2.

## Przebieg 2 – device-sim z `--cloud-crt` (wstępny)

Układ jak w przebiegu 1, SN `10000001`, `device-sim --cloud-crt` z samopodpisanym certyfikatem
(`CN=Cert,O=mbed TLS,C=UK`, 1208 B po zamianie na CRLF). W OM: wyszukanie, Secret Key, adres bez zmian, wysyłka.
Wynik: wysyłka bez uwag, CLU aktywne.

- **P-13 potwierdzone:** po RRQ `CLOUD-PUBLIC.CRT` (1208 B, 3 bloki) OM nie czyta CSR i nie łączy się z chmurą;
  3 ms później wysyła `req_reset`.
- **P-05 potwierdzone:** OM przyjmuje `resp:OK` (na `set_key`, `req_start_ftp`) i `resp_reset:<IP>` w formacie
  CLU. `resp_reset` wysłany od razu, bez czekania na Lua, został przyjęty.
- **`req_reset` dwa razy:** `req_reset:<IP OM>\r\n` i ponownie po 636 ms, z innego portu; oba z odpowiedzią.
  Przyczyna po stronie OM jest nieustalona (w kodzie OM pętla kończy się po `resp_reset`). openClu musi znosić
  powtórzony `req_reset`, czyli drugie przeładowanie Lua zaraz po pierwszym.
- **P-11:** `checkAlive()` co 10,0 s; odpowiedź SN `%08x` (`10000001`) – OM bez uwag.
- **P-08:** kolejność i postać transferów jak w przebiegu 1 (OM.LUA 4922 B, 198 CRLF).
- **P-04:** jak w przebiegu 1 – `req_start_ftp` bez `\r\n` przed każdym transferem, z jednego portu.

## Przebieg 3 – podgląd cech i ponowna wysyłka (wstępny)

**Podgląd cech modułu** (otwarcie obiektu w OM):
`req:<IP OM>:<sesja>:SYSTEM:clientRegister("<IP OM>",4344,<id>,{{DIN1459,1},{DIN1459,2},…})\r\n`. Id klienta
jest losowe (31640, 61623), lista `{obiekt,indeks cechy}` ma kolejność z OM. Po zamknięciu OM wysyła
`SYSTEM:clientDestroy("<IP OM>",4344,<id>)` – trzy argumenty, nie samo id. Odpowiedź `nil` powoduje w OM błąd
odświeżania cech.

Format odpowiedzi według kodu OM: wynik `req:` musi mieć postać `clientReport:<id>:{w1,w2,…}` (odpowiedź jest
dzielona po `:` i musi mieć co najmniej 6 pól; wartości są rozdzielone przecinkami poza cudzysłowami i nawiasami
`{}`). `error:<kod>` daje kod błędu w OM. Raporty asynchroniczne na port 4344 mają tę samą postać
(`resp:<IP>:<sesja>:clientReport:<id>:{…}`). Odczyt jednorazowy (`fetchValues`) – odpowiedź z `:values:`. Zapis
samych wartości (liczby, teksty, `nil`): P-10.

Przy kliknięciu CLU (cechy wbudowane) w dzienniku nie ma żadnej ramki poza `checkAlive()`: OM zgłosił błąd bez
zapytania. Przyczyna jest nieustalona.

**Ponowna wysyłka** (zmieniony projekt): `req_start_ftp` + WRQ `MAIN.LUA`, `OM.LUA` (5024 B, 203 CRLF),
`USER.LUA`, RRQ `CLOUD-PUBLIC.CRT` i jeden `req_reset`. Bez odczytu `config.txt` i `om.lua` oraz bez
`SETTINGS.USR` – te występują tylko przy pierwszej wysyłce do nowego CLU. Podwójny `req_reset` z przebiegu 2
wystąpił więc tylko przy pierwszej wysyłce.

## Przebieg 4 – raporty z wartościami 0 (wstępny)

`device-sim` odpowiada na `clientRegister` tekstem `clientReport:<id>:{0,…}` (po jednej wartości na pozycję).
OM przyjmuje raport i pokazuje „0”, co potwierdza format z F-34.

- Cechy CLU: `clientRegister` z `{CLU268435457,<i>}`. Nazwa obiektu CLU w `om.lua` to `CLU` + SN dziesiętnie
  (0x10000001 = 268435457). 31 pozycji, indeksy 0–3, 5–13, 17–31, 33–35 (31 aktywnych cech XML `fv203`, F-02).
- Moduł: `{DIN4184,<i>}` – 7 cech DIN w kolejności 1, 2, 3, 0, 6, 4, 5.
- Odczyt jednorazowy: `SYSTEM:fetchValues({{STO99999,1}})` (Storage, F-36); OM oczekuje `values:{…}`.
- Pierwsza wysyłka do nowego CLU znów miała dwa `req_reset` (odstęp 621 ms). To powtarzalne (przebiegi 2 i 4);
  ponowna wysyłka ma jeden (przebieg 3).

## P-17 – składanie fragmentów IPv4 w SDK

W konfiguracji SDK (`sdkconfig`) jest `CONFIG_LWIP_IP4_FRAG 1` (wysyłanie fragmentów), nie ma
`CONFIG_LWIP_IP4_REASSEMBLY` (składanie wyłączone) i jest `CONFIG_LWIP_UDP_RECVMBOX_SIZE 6`.

Wniosek: openClu nie odbierze datagramu UDP większego niż jedna ramka (MTU 1500 → 1472 B danych UDP). OM sam
dzieli `clientRegister` i `fetchValues` po przekroczeniu 1300 znaków treści, więc ramki OM mieszczą się w jednym
datagramie także po szyfrowaniu AES (+ do 16 B). Większe `req:` od innych CLU odrzuca stos sieciowy.

## Przebieg 5 – ponowne wyszukanie, widok firmware, diagnostyka (wstępny)

**P-02 / P-18 – ponowne wyszukanie.** Discovery dotarło przy znanym już kluczu projektu (dowód liczony z klucza
projektu). OM przyjął CLU i ponownie wysłał `set_clu_ip`, a po 6 ms `set_key` (kluczem sesji), potem odczytał
`config.txt` (2×) i `om.lua` (istniejący, 4922 B), wykonał wysyłkę i dwa `req_reset`. Nie ustalono, czy OM pytał
ponownie o Secret Key.

**P-12 – „Odśwież moduły”.** W OM 1.13.1 nie ma tej funkcji w menu. `req_refresh_modules` wysyła tylko „Wyczyść
CLU” i tylko dla CLU z obsługą Wi-Fi (limit 30 s, odpowiedź `resp_refresh_modules…`). Dla `CLU_ZWAVE_2` listę
modułów OM bierze z odczytu `config.txt`. Obsługa `req_refresh_modules` w openClu nie jest więc potrzebna do
zgodności z OM; jest zrobiona tak jak w CLU.

**P-20 – widok firmware.** OM wysłał `CLU268435457:get(17)` (cecha FirmwareVersion)
i `req:/<IP>:0000f46b:checkAlive()` – adres w postaci `InetAddress.toString()` z ukośnikiem, bez `\r\n`. OM
przyjmuje każdą odpowiedź zaczynającą się od `resp:`. Symulator, który odrzucał tę ramkę (pole IP nie było
adresem), dostawał status DISCONNECTED, a `get(17)` → `nil` dawało „Bieżący Firmware: nil”. Wniosek: pole adresu
w `req:` nie może być sprawdzane (odpowiedź idzie na adres źródłowy, D-08), a `get(17)` musi zwracać wersję.

**Wersja w FirmwareVersion – wpływ na D-01.** Przed wysyłką konfiguracji (CLU bez Wi-Fi) OM czyta `get(17)`.
Brak odpowiedzi → błąd. Wartość pasująca do `[0-9]+(\.[0-9]+)*` i mniejsza niż `4.05.30` → błąd „nieprawidłowy
firmware”. Wartość z przyrostkiem (prawdziwe CLU: `5.15.12-2607`) nie pasuje do wzorca: wyjątek jest logowany,
a sprawdzenie pominięte. openClu nie może więc podawać gołej wersji własnego firmware; podaje wersję w postaci
prawdziwego CLU (`<x.y.z>-<build>`, wartość z P-19b).

**P-21 – diagnostyka.** `req_diagnostic_refresh:<IP OM>:<sesja 8 hex>` (bez `\r\n`). OM czeka 5 s na
`resp_diagnostic_refresh:<sesja>:` + kod (`ERROR:1` albo `ERROR:2` = błąd, reszta = sukces), zgodnie z firmware
CLU (typ odpowiedzi, sesja z żądania, bez IP). Na samo `SUCCESS` OM po 5 s pominął pobranie pakietu i pokazał
„DIAGNOSTICS OFF” z danymi z projektu. Poprawna odpowiedź to `resp_diagnostic_refresh:<sesja>:SUCCESS`.
Diagnostyka działa tylko dla `hwType 19` z `fwApiVer ≥ 507` (dla `hwType 18` – `≥ 1400`).

### „Pobierz paczkę diagnostyczną”

OM wysyła `req:` z `CLU<SN>:execute(6, "debug")` (metoda DumpDebug, XML `fv203` indeks 6, parametr `Name` 3–8
znaków; CLU zapisuje zrzut do `a:\debug.bin`), a potem, bez czekania na wynik, `req_start_ftp` i RRQ kolejno
`main.lua`, `user.lua`, `om.lua`, `config.txt`, `CONFIG.JSON`, `debug.bin` (małe litery poza `CONFIG.JSON`).
Błąd pobrania pliku jest w OM tylko logowany, bez przerwania. `cloud-public.crt` i `diagnostic_pack.json`
pochodzą z innych ścieżek (wysyłka konfiguracji – P-13, widok diagnostyki – P-21). Wynik: wszystkie pliki
pobrane, `debug.bin` o rozmiarze 0 B przyjęty. `DumpDebug` w openClu może zwracać `nil` i nic nie zapisywać.

## Przebieg 6 – z wersją `5.15.12-2607` (wstępny)

Pełny przebieg bez błędów w OM: wyszukanie, Secret Key, wysyłka, widok firmware, widok diagnostyki, paczka
diagnostyczna, ponowna wysyłka.

- **P-20 – widok firmware: OK.** Kolejność: `CLU<SN>:get(17)` → `5.15.12-2607`; `req:/<IP>:<sesja>:checkAlive()`
  (odpowiedź przyjęta); `req_refresh_config` (bez `\r\n`) → `resp_refresh_config:<IP>:00000000` przyjęte;
  `req_start_ftp` + RRQ `a:\CONFIG.JSON` (366 B). OM pokazał CLU „Bieżący 5.15.12-2607, docelowy 5.15.24-2635,
  Status OK” i moduł IO_MODULE_DIN_8 (30-1-2) „2.0.2 / docelowy 2.0.2-2438A, OK”: `fwVer` modułu z `config.json`
  (F-08) jest przyjmowany. Wniosek dla D-01: przy wersji CLU starszej niż w katalogu OM proponuje aktualizację.
  openClu ignoruje ramki aktualizacji (D-11), więc próba aktualizacji z OM kończy się błędem.
- **P-21 – widok diagnostyki: OK.** `req_diagnostic_refresh:<IP>:<sesja>` →
  `resp_diagnostic_refresh:<sesja>:SUCCESS`, zaraz potem `req_start_ftp` + RRQ `m:\DIAGNOSTIC_PACK.JSON`
  (464 B). OM: Status OK, chmura „Niepołączony” (`cloudConn: 0`), napięcie 0.0 V (`voltage: 0`), FwVersion
  z pakietu.
- **Ponowna wysyłka:** jeden `req_reset` (jak w przebiegu 3). Podwójny `req_reset` występuje tylko przy
  pierwszej wysyłce do nowego CLU (przebiegi 2, 4, 6).
- **Paczka diagnostyczna:** jak w przebiegu 5.

## P-14, P-15 – stałe z firmware CLU

Wartości z firmware CLU 5.13.02.

| Stała | Wartość | Znaczenie |
|---|---|---|
| `CFG_L_SYSTEM_MAX_COROUTINES` | 256 | limit korutyn menedżera (zdarzenia, `req:`, `OnInit`) |
| `L_BASE_REFS_FOR_EVENT` | 6 | liczba funkcji podpiętych do jednego zdarzenia obiektu |
| `CLU_MAX_CLIENTS` | 100 | liczba klientów `clientRegister`; przy 101. usuwany jest pierwszy z listy |
| `UDPS_MAX_MESSAGE_SIZE` | 2047 | bufor odbioru UDP (openClu i tak odbiera najwyżej 1472 B, P-17) |
| `UDPS_SESSION_TIMEOUT` | 40 | życie sesji wywołania zdalnego (P-14), w taktach po 10 ms |
| `UDP_TIMER_TICK_MS` | 10 | takt licznika czasu zadania UDP |

**P-14 – limit czasu wywołania zdalnego.** W CLU 5.15.24 wysyłka zapytania tworzy sesję z licznikiem 40 albo
0, gdy treść zawiera `:get(` lub `getVar(`. Odświeżanie sesji, wołane co takt 10 ms, dodaje 1 i usuwa sesję
powyżej 40. Wywołanie odczytujące żyje więc ok. 410 ms, a każde inne ok. 10 ms (10–20 ms zależnie od fazy
taktu). Potem CLU zgłasza `OnNoResponse` i zwraca `"error"`. openClu robi to samo
(`clu_env::remote_session_ms`). Nie zmierzono tego jeszcze na dwóch prawdziwych CLU.

**P-15.** Wartości jak w tabeli. Kolejność usuwania klientów: pierwszy na liście; kolejność dodawania do listy
jest nieustalona. openClu usuwa najstarszego.

## P-22 – wczytanie Lua na ESP32-S3

Obraz testowy z samym interpreterem. Fikstury syntetyczne: `user.lua` 92 KB, `om.lua` 112 KB, `OnInit` woła
`set` 1800 razy. Lua 5.3.6, alokator w PSRAM, `lua_Integer` 8 B (szerokość potwierdzona potem w P-10).

| Faza | Czas |
|---|---|
| `user.lua` | 346 929 µs |
| `om.lua` | 352 952 µs |
| `OnInit` | 4 448 µs |
| suma | 704 329 µs |

Szczyt sterty Lua: 1 901 216 B. Po wczytaniu zostaje 1 862 716 B (zdefiniowane funkcje). Limit wczytywania
`cfg::kGrentonLuaLoadMaxMs` wynosi 5000 ms (D-31), czyli ok. 7 razy więcej niż zmierzony czas.

## P-10 – typy wartości na prawdziwym CLU

Skrypt `tools/grenton-sim/fixtures/p10.lua` wgrany na główne CLU (SN 220000001). Wynik w dzienniku przez
`logInfo`, nie przez `return`. Lua 5.3. `math.maxinteger` = 9223372036854775807, `math.mininteger` =
-9223372036854775808. `lua_Integer` ma 64 bity, tak jak w P-22.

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

- Błąd składni `)`: `[string ")"]:1: unexpected symbol near ')'`.
- `error("x")`: `a:\user.lua:4146: x`.
- `checkAlive()` zwraca tekst `0d1cef01` (SN `%08x`, 220000001).
- `CLU220000001->Uptime` = 46 (integer, sekundy). `Date` = tekst w postaci `RRRR-MM-DD`. `State` = 2 (integer).
- `UnixTime` na tym CLU nie istnieje; czas lokalny to cecha `LocalTime`.
- `DOUT:get(0)` nie było objęte tym przebiegiem.

To są typy w interpreterze (`tostring`, `math.type`). Zapis liczby w ramce `resp:` jest taki jak w F-32:
całkowita `%lld`, inna `%.2f`.

## P-19b – chmura, napięcie i wersja na prawdziwym CLU

Skrypt `tools/grenton-sim/fixtures/p19b.lua`, wynik w dzienniku przez `logInfo`.

| Cecha | Typ | Wartość |
|---|---|---|
| `UseCloud` | boolean | true |
| `CloudConnection` | boolean | false |
| `BusVoltage` | float | 24.719 |
| `VoltageFrequency` | integer | 50 |
| `DefaultVoltageValue` | integer | 230 |
| `LocalTime` | integer | 1791448131 (sekundy, znacznik czasu) |
| `FirmwareVersion` | string | `05.15.24-2635` |

openClu nie mierzy napięcia magistrali. CLU sygnalizuje zero jako awarię, więc openClu podaje stałą wartość
24,0 V (odstępstwo A-5). `cloudConn` zostaje 0, bo `CloudConnection` było false. Tekst wersji w protokole to
`grenton::clu_version::kFirmware` = `05.15.24-2635`, ze zerem z przodu, a nie wersja openClu.

## P-19 – wejście, wyjście i napięcie modułu IO

Skrypt `tools/grenton-sim/fixtures/p19.lua` na głównym CLU; obiekty modułu IO_MODULE_DIN_8 z działającej
instalacji.

| Obiekt | Cecha | Typ | Wartość |
|---|---|---|---|
| wejście DIN modułu | `Value` | integer | 0 |
| wyjście DOUT modułu | `Value` | integer | 1 |
| `PowerSupplyVoltage` modułu | `Value` | float | 24.35 |

Wejście w spoczynku ma 0, załączone wyjście ma 1. Napięcie modułu to float, inne niż `BusVoltage` CLU (24.719).
openClu podaje dla każdego modułu stałe 24,0 V (D-38).

## Próby openClu z Object Managerem

**Telnet 23 i dziennik CLU.** Sprawdzone na openClu z projektem testowym:

- OM → Diagnostyka → Logi łączy się, a strona Przegląd pokazuje aktywne połączenie telnet;
- `logInfo(...)` z `req:` i ze skryptu daje w OM wiersz z datą i `[INFO]`;
- drugi klient przy otwartym OM jest od razu zamykany;
- `USER.LUA` z `logInfo` wczytuje się bez błędu;
- `AddToLog` nie pojawia się w oknie logów OM. Prawdziwe CLU robi tak samo: pisze tylko do pliku i na konsolę,
  a nie do kolejki telnetu.

W jednej z prób OM przestał odszyfrowywać odpowiedzi openClu; pomógł restart OM.

**Cechy modułu IO.** Odpowiedzi openClu na `req:` z projektem testowym:

| Wyrażenie | Odpowiedź |
|---|---|
| `DOU8676:get(0)` | `resp:…:0` |
| `DIN1314:get(0)` | `resp:…:0` |
| `POW7118:get(3)` | `resp:…:0.50` (czułość ustawiona w `OnInit` skryptu) |

**Postać odpowiedzi `req:`.**

| Wyrażenie | Odpowiedź |
|---|---|
| `1` | `resp:<IP>:00000001:1` |
| `1.5` | `resp:<IP>:00000002:1.50` |
| `checkAlive()` | `resp:<IP>:00000003:05f5e102` |
| `)` | brak ramki; dziennik: `błąd składni req:` |

OM pyta `checkAlive()` co około 10 s (ramka 38 B).

**Przebieg akceptacyjny `om-sim` – zaliczony.** Dziennik openClu ma pełny przebieg narzędzia: discovery
(odpowiedź po 1901 ms), `set_clu_ip`, `set_key`, `start_ftp` z zapisem klucza, zapis i odczyt `a:\USER.LUA`,
odczyt `a:\CONFIG.TXT` (pakiet DATA 102 B), `resp_reset:<IP>`, drugie discovery (odpowiedź po 9401 ms) i kolejne
`start_ftp` bez ponownego `set_key` (klucz już zapisany). Dalej `refresh_modules`, `refresh_config`, dwa odczyty
`a:\CONFIG.JSON` (DATA 253 B), diagnostyka, `m:\DIAGNOSTIC_PACK.JSON` (DATA 318 B), `a:\DEBUG.BIN` (DATA 4 B,
plik pusty), `a:\CLOUD-PUBLIC.CRT` (trzy bloki danych 512 + 512 + 184 = 1208 B), `a:\CLOUD-PUBLIC.CSR` (błąd
TFTP), `req_check_alive` i dwa `req:` (38 B i 36 B: `checkAlive()` oraz `CLU:get(0)`). Między `resp_reset`
a drugim discovery płytka się nie restartuje: klucz zostaje w NVS, a firmware działa dalej.

**Object Manager – zaliczone.** openClu został dodany w OM bez błędów. W OM widać obsługiwany przez openClu
moduł IO 8/8.
