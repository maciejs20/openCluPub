# openClu jako CLU – protokół, zachowanie i budowa

Dokument zbiera to, co wiadomo o zachowaniu oryginalnego CLU (rozdz. 3), decyzje, jak openClu to odtwarza
(rozdz. 4), oraz budowę tej części firmware (rozdz. 5–8). Pomiary na prawdziwym CLU i w Object Managerze są
w [grenton-pomiary.md](grenton-pomiary.md), stan zgodności w [zgodnosc.md](zgodnosc.md), a różnice
w [odstepstwa.md](odstepstwa.md).

## Spis treści

1. [Cel i zakres](#1-cel-i-zakres)
2. [Źródła i poziomy pewności](#2-źródła-i-poziomy-pewności)
3. [Fakty, na których opiera się projekt](#3-fakty-na-których-opiera-się-projekt)
4. [Decyzje architektoniczne](#4-decyzje-architektoniczne)
5. [Architektura](#5-architektura)
6. [Protokół od strony openClu](#6-protokół-od-strony-openclu)
7. [Środowisko wykonawcze Lua](#7-środowisko-wykonawcze-lua)
8. [Wtyczki](#8-wtyczki)
9. [Etapy wdrożenia](#9-etapy-wdrożenia)
10. [Ryzyka](#10-ryzyka)
11. [Zasady projektu wynikające z integracji](#11-zasady-projektu-wynikające-z-integracji)
12. [Odrzucone warianty](#12-odrzucone-warianty)

---

## 1. Cel i zakres

**Cel.** Dla Object Managera (OM) i innych CLU w instalacji openClu jest zwykłym CLU typu `CLU_ZWAVE_2`, czyli
tego samego typu co główne CLU instalacji. OM go wyszukuje, nadaje mu adres i klucz projektu, wgrywa skrypty,
monitoruje cechy i pobiera diagnostykę. Do openClu „podłączone” są urządzenia symulowane: moduły, które dla OM
wyglądają jak moduły TF-Bus z jego katalogu, oraz klasy obiektów (Timer, Storage i inne). openClu wykonuje wgrane
pliki `om.lua` i `user.lua` we własnym interpreterze Lua 5.3.

**W zakresie:**

- wykrywanie i przyjęcie do projektu przez OM 1.13.1 (UDP 1234, AES, TFTP 69),
- rdzeń CLU: obiekt CLU, Storage, cechy użytkownika, skrypty, zdarzenia, pętla `SYSTEM.Loop`, wywołania między
  CLU, `clientRegister`/`clientReport`, odświeżanie modułów i konfiguracji, pakiet diagnostyczny,
- moduły symulowane i obiekty wirtualne,
- symulacja panelu `SMART_PANEL_FM_4` na ekranie płytki,
- konfiguracja i diagnostyka przez stronę WWW.

**Poza zakresem** (uzasadnienie w rozdziale [12](#12-odrzucone-warianty)):

- aktualizacja firmware CLU i modułów z OM – openClu ma własne OTA,
- obiekty Z-Wave (lista zawsze pusta, D-22), chmura Grentona, aplikacja mobilna,
- MQTT jako integracja z chmurą; komunikat MQTT może być natomiast źródłem dla portu modułu (D-22),
- monitor pakietów (`monitor_*`) i pomiary (`req_gen_measurements`),
- własne pliki interfejsu XML w OM.

Obraz, w którym płytka jest jednym modułem na magistrali TF-Bus prawdziwego CLU, opisuje
specyfikacja protokołu TF-Bus, którą autor trzyma poza publiczną kopią.

---

## 2. Źródła i poziomy pewności

Ustalenia o oryginalnym CLU pochodzą z analizy firmware CLU (`CLU_ZWAVE_2` w wersjach 5.13.02 i 5.15.24)
i modułów, z plików i skompilowanego kodu Object Managera 1.13.1, z przechwyconego ruchu sieciowego i ruchu na
magistrali TF-Bus oraz z pomiarów na prawdziwym CLU ([grenton-pomiary.md](grenton-pomiary.md)). Materiały źródłowe
są objęte prawem autorskim i nie są częścią repozytorium. Kodu z analizy nie przenosimy do firmware openClu:
piszemy własny, który zachowuje się tak samo.

W tabelach kolumna „Podstawa” mówi, skąd fakt pochodzi:

- **firmware** – analiza firmware CLU albo modułu,
- **OM** – pliki interfejsów XML, pliki projektu i skompilowany kod Object Managera,
- **instalacja** – pliki odczytane z urządzeń działającej instalacji (`config.txt`, `om.lua` i podobne),
- **ruch** – przechwycony ruch UDP albo ruch magistrali TF-Bus,
- **pomiar** – próba na prawdziwym CLU albo w OM.

Poziomy pewności: **[P]** potwierdzone w kodzie albo plikach, **[S]** potwierdzone na sprzęcie, **[N]** niepewne.
Fakt niepewny ma przypisany pomiar `P-xx` i wstrzymuje tylko to, co od niego zależy.

Firmware bramki GATE MODBUS (`CLU_GATE_MODBUS`, hwType 0x12, fwApiVer 0x578) jest zaszyfrowany, więc jej
zachowanie znamy tylko z plików XML Object Managera i z instrukcji. Opis jest w wewnętrznej specyfikacji
GATE MODBUS (poza kopią publiczną). RS485, kanały Modbus i tożsamość GATE MODBUS są wkompilowane tylko w obraz
eksperymentalny (flaga `OPENCLU_EXPERIMENTAL_BUILD`, patrz `docs/targets.md`); obraz publiczny ich nie ma.

---

## 3. Fakty, na których opiera się projekt

Protokół UDP jest wspólny dla CLU i urządzeń Wi-Fi Grentona. Układ bajtów ramek pochodzi z firmware
`CLU_ZWAVE_2`.

### 3.1 Tożsamość, moduły, parowanie

| Id | Fakt | Podstawa |
|---|---|---|
| F-01 | OM przyjmuje CLU, gdy `fwType/fwApiVer/hwType/hwVer` dokładnie pasują do `<CLU>` w XML. Główne CLU instalacji: `CLU_ZWAVE_2`, `3 / 0x203 / 0x13 / 1`, firmware `5.15.24-2635` (`FirmwareVersion` w OM: `05.15.24-2635`). `fv203` to najnowsza wersja `CLU_ZWAVE_2` w OM 1.13.1 (XML `fv1f8`…`fv203`) | instalacja, OM [P] |
| F-02 | XML `CLU_ZWAVE_2 fv203`: bez `className` (klasa CLU), `cipher=true`, `accept_tftp/udp=true`, `accept_tcp=false`, `maxObjects=400`, `maxTfBusModules=48`, `maxZwaveModules=231`, `maxIOMs=64`. Aktywnych (poza komentarzami XML) jest 31 cech, 10 metod i 7 zdarzeń. Obiekty wirtualne: Timer, Calendar, Scheduler, PIDcontroller, Thermostat, Push, SunriseSunsetCalendar, PresenceSensor, EventScheduler, MultiFanACThermostat, Statistics, StatisticsPulse. Sekcja `<modulesVersionConstraints>` (DIN 421, DOUT 500, DIMM 500, MODULE 500) – znaczenie [N → P-20] | OM [P] |
| F-03 | `config.txt` CLU: 7 linii nagłówka (`00000000`, SN `%08x`, MAC z dwukropkami, fwType, fwApiVer, hwType, hwVer – hex8), potem linie urządzeń: TF-Bus `<SN>:<hwType>:<fwType>:<fwApiVer>` (bit 7 `hwType`/`fwType` wyzerowany), 1-Wire `<SN>:ff:28:03`, Z-Wave `<SN>:<12 hex>:0:ff`. Separator `\r\n`. openClu generuje linie TF-Bus i 1-Wire | instalacja (`config.txt`, 43 linie) [P] |
| F-04 | OM przy wykrywaniu czyta `a:\config.txt`. Moduł dopasowuje do `module_*.xml` po `hwType` (`typeId`) i parze `fwType/fwApiVer`; brak dopasowania oznacza moduł nieobsługiwany. Obiekty `mm_<SN>` w `om.lua` odpowiadają 1:1 liniom modułów `config.txt` (36 ↔ 36) | instalacja [P] |
| F-05 | OM nie wgrywa `config.txt` ani `config.json`; urządzenie generuje je samo | firmware [P] |
| F-06 | Parowanie: OM prosi o „Secret Key” z etykiety (8 znaków; przy złej długości komunikat `message_errorLength`) i zapamiętuje go dla numeru seryjnego (`key.properties`). Z niego i stałej `cR` powstaje klucz prywatny, którym OM wysyła klucz projektu | OM [P] |
| F-07 | Stałe fabryczne: trzy tablice `byte[16]` w kodzie OM (`cP`, `cQ`, `cR`), identyczne z firmware CLU (`cR` = `key_init`; `cP`/`cQ` = dane startowe `aes_key_Grenton`/`aes_iv_Grenton`). Porównane skryptem bez wypisywania wartości | OM, firmware [P] |
| F-08 | `config.json` CLU: `sn, mac, hwType, hwVer, fwType, fwApiVer, fwVer, status, tfbusDevices[{sn, hwType, hwVer, fwType, fwApiVer, fwVer, status}], zwaveDevices`. Prawdziwy IO_MODULE_DIN_8 raportuje `hwVer 1`, `fwVer "2.0.2"` | instalacja [P] |
| F-09 | Diagnostyka: OM wysyła `req_diagnostic_refresh:<IP OM>:<sesja>` (bez `\r\n`, czeka 5 s). CLU generuje plik i odpowiada `resp_diagnostic_refresh:<sesja %08x>:SUCCESS`, `…:ERROR:1` albo `…:ERROR:2` (bez IP). OM pobiera przez TFTP plik `m:\DIAGNOSTIC_PACK.JSON`. Pola pliku: `sn, status, ipAddress, cloudConn, voltage, hwType, hwVer, fwType, fwApiVer, fwVer, tfbusDiagnostic[{sn, status, voltage, fails, banned, hwType, hwVer, fwType, fwApiVer, fwVer}], zwaveDiagnostic[]` | OM, firmware, instalacja [P] |
| F-09a | Odświeżenie konfiguracji: OM (widok firmware) wysyła `req_refresh_config`, CLU generuje `CONFIG.JSON` i odpowiada `resp_refresh_config:…`, OM pobiera przez TFTP `a:\CONFIG.JSON` i porównuje `fwVer` (wzorzec `\d+[.]\d+[.]\d+…`). Skutek porównania dla openClu – [N → P-20] | OM, firmware [P] |
| F-09b | Odświeżenie modułów: odpowiedź `resp_refresh_modules` wychodzi z pętli po wygenerowaniu pliku konfiguracji, po `100 × (ms % 100) + 1` ms (jak discovery, F-13; odliczanie stoi, dopóki czeka odpowiedź discovery). Idzie rozgłoszeniem 255.255.255.255 na port źródłowy żądania, z sesją 0. Przy innej podsieci CLU zmienia IP (openClu nie – D-06) | firmware [P] |
| F-68 | Odpowiedź na `req_set_clu_ip`: CLU zawsze odpowiada `resp_set_clu_ip:<SN>:<IP>`, gdzie `<IP>` to adres, który faktycznie ma po próbie przyjęcia. Gdy przypięcie nowego adresu się nie uda, CLU przypina adres domyślny i nim odpowiada. Gdy SN się nie zgadza, nie odpowiada. Odpowiedź idzie na adres i port nadawcy | firmware [P] |
| F-69 | Progi zdarzeń DIN: `OnShortPress` – naciśnięcie 500–2000 ms, `OnLongPress` – dłuższe niż 2000 ms, `OnClick` – krótsze niż 500 ms. Źródłem są wyłącznie opisy zdarzeń w pliku interfejsu modułu; w kodzie CLU takich stałych nie ma. Opis `OnClick` rozmija się z kodem CLU | OM (XML modułu IO_MODULE_DIN_8), firmware [P] |
| F-70 | `OnHold` DIN (timer co 100 ms): gdy `Value` > 0, licznik rośnie o 100 ms. Od licznika ≥ `ROUND_INT_TO(HoldDelay, 100)` zdarzenie idzie, gdy `(licznik − zaokrąglone HoldDelay) % ROUND_INT_TO(HoldInterval, 100) == 0`, czyli pierwszy raz po `HoldDelay`, potem co `HoldInterval`. `ROUND_INT_TO(v, t) = (v + t/2) − ((v + t/2) % t)`, zaokrąglenie połowy w górę. Wartości startowe: `HoldDelay` 1000, `HoldInterval` 500. `HoldInterval` zaokrąglony do 0 daje dzielenie przez 0; wynik reszty na tym procesorze to dzielna, więc zdarzenie pada tylko raz | firmware [P; skutek dzielenia przez 0 – N] |
| F-108 | Magistrala TF-Bus instalacji pracuje z prędkością 115200 bodów, 8N1: 0 błędów XOR, żadnego błędu ramki ani parzystości w 1365 s | ruch TF-Bus [S] |
| F-109 | Odpytywanie w stanie ustalonym: tylko STATUS `AA addr 04 XOR` po kolei od 1 do 24, jedno żądanie naraz. Okres odpytywania 131 ms na adres (24 moduły). Odstęp do następnego STATUS w pełnych ms: 3 ms po ACK SmartPanelu, 4 ms po panelu dotykowym, LED, ANALOG_DIN, IO_FM i modułach FM, 6 ms po IO8 i ściemniaczu, 7 ms po rolecie. Po adresie 24 przerwa 15,3–15,9 ms. W 1105 s nie było ramek FORCE_GET_STATUS, PING, SEEK, rozgłoszeń ani Distributed Logic, ani żadnej ramki modułu bez pytania | ruch TF-Bus [S] |
| F-110 | Brak odpowiedzi: ten sam STATUS ponownie po 21 ms, kolejne próby co 33 ms (widziano do 3), potem następny adres. Uszkodzona odpowiedź jest powtarzana tak samo. Żaden moduł nie został odłączony | ruch TF-Bus [S] |
| F-111 | CLU 5.15.24 wysyła każde polecenie do modułu jako ramkę rekordów 0xF0 (SET_OUT_ON/OFF 08/09, SET_ROLLER_POSITION 0x16, SET_RGB 05 / SET_RAMP 06, SET_VALUE 0x0D, konfiguracja startowa); jeden ACK na ramkę, także z 2–4 rekordami. Seria poleceń idzie zaraz po bieżącej transakcji STATUS (2–15 ms), ramki co 3–4 ms, potem odpytywanie wraca do następnego adresu. Zmiana wejścia widziana w odpowiedzi statusu daje polecenie 3 ms po tej odpowiedzi. Wyjście już wyłączone jest wyłączane ponownie (timer Lua co 60 s) | ruch TF-Bus [S] |
| F-112 | Odpowiedzi STATUS według typu modułu: IO8 – DI + DO (+ zasilanie przy zmianie); DIMMER_MOSFET_DIN hw 1 – tylko DO bit_nr 16 = cel w ‰; ROLLER_SH_DIN_3 – w 9 na 10 odpowiedzi maska przekaźników + 3 × `16 03 00 ch % lamela°`, w co dziesiątej zasilanie (+ `05` moc); LED_RGBW_DIN – zasilanie tylko, gdy nie ma rekordu kanału `04 02 08 ch val`; panele dotykowe – zawsze maska klawiszy `06`, a `02`/`07`/`08` przy zmianie; ANALOG_IN_DIN – jeden rekord na odpytanie (7 × u16 co trzecie odpytanie, wartość 1-Wire) albo ACK; SmartPanel – ACK albo jeden blok 13 bajtów; DIGITAL_INPUT_MINI_FM / LED_RGBW_FM – DI (+ 1-Wire, zasilanie, RGBW) | ruch TF-Bus [S] |
| F-113 | PowerSupplyVoltage prawdziwych modułów: 23,56–24,97 V, każdy moduł ma własną wartość, u16 w 1/100 V (F-81) | ruch TF-Bus [S] |
| F-114 | SmartPanel 6.1.8 (fwApiVer 6), strona termostatu: jedno żądanie obiektu na odpytanie (blok typu 3: `[0]` 1 get / 2 set, `[2]` strona, `[3]` obiekt, `[4..5]` cecha, `[6..9]` wartość), pojedyncze odczyty 8, 14, 6, 12 co 3,3 s, bez odczytu grupowego. CLU odpowiada na get ramką PANEL_31 `13 <blok 0..5> wartość LE32 02 0…` w tym samym slocie; set nie dostaje odpowiedzi | ruch TF-Bus [S] |
| F-115 | Adres na magistrali = pozycja na liście modułów CLU: SETLOCADDR SN → adres jest taki sam przy każdym starcie i każdym wykrywaniu i wychodzi w kolejności adresów, niezależnie od kolejności odpowiedzi SEEK | ruch TF-Bus [S] |
| F-116 | Restart skonfigurowanego CLU: odpytywanie ustaje 0,66 s przed `AA FF 07 52`; 4,06 s ciszy; FORCEASK `AA FF 2A 7F` (wszystkie moduły potwierdzają naraz; powtarzane co 20 ms aż do jednego czystego ACK); SETLOCADDR × 24 z zapisanej listy, bez SEEK (co 9 ms, ACK albo rekord MODULE_HUB od hubów); jedna runda STATUS; 1WIRE_DISC dla każdego huba aż do ROM z samych zer; konfiguracja REQ_2_0 każdego modułu; GET_VER × 24; konfiguracja SmartPanelu (SETKEYBOARDMODE × 16, PANEL_30 Label / IconA / IconB dla każdego klawisza, ustawienia PANEL_31, pola stron, grupy DL, SETSENSITIVITY) dwukrotnie; odpytywanie co 131 ms od 11,1–11,4 s po RESET | ruch TF-Bus [S] |
| F-117 | Wykrywanie z OM: RESET, 230 ms, SEEK, 1016 ms zbierania, SETLOCADDR do usłyszanych modułów (co 3 ms, brakujące adresy pominięte), ponowny SEEK po 13 ms. Łącznie 3 rundy SEEK (ostatnia bez odpowiedzi), potem 1WIRE_DISC, GET_VER × 24 i odpytywanie bez konfiguracji modułów aż do następnego restartu. Odpowiedzi SEEK kolidują i nie jest to obsługiwane (zgubione odpowiadają w następnej rundzie). LED_RGBW_FM dodaje do odpowiedzi SEEK hwVer | ruch TF-Bus [S] |

### 3.2 Transport i klucze

| Id | Fakt | Podstawa |
|---|---|---|
| F-10 | AES-128-CBC/PKCS5. Pary klucz/IV: fabryczna (`cP`/`cQ`), prywatna (`mix(cR, Secret Key)` + IV urządzenia), projektu | firmware [P] |
| F-11 | Odbiór: odszyfrowanie bieżącym kluczem. Gdy typ jest nieczytelny, a bieżący klucz nie jest fabryczny – drugie podejście kluczem fabrycznym, wtedy przyjmowane jest tylko `req_discovery_clu`. Nie ma trybu jawnego | firmware [P] |
| F-12 | Typ ramki jest rozpoznawany po nazwie pierwszego segmentu (< 40 znaków). Przesunięcie o 50 B tylko przy `[32]==':' && [49]==':' && [50]=='r'`. Znak spoza 32..126 (poza `\r\n`) przed separatorem oznacza odrzucenie | firmware [P] |
| F-13 | Odpowiedź na discovery po `100 × (ms % 100) + 1` ms (1…9901 ms, odliczanie co 10 ms), z pętli Lua, po wygenerowaniu `config.txt`. Jedna oczekująca odpowiedź. OM nasłuchuje 30 s | firmware [P] |
| F-13a | CLU nie sprawdza fazy: obsługuje każdy typ ramki odszyfrowany bieżącym kluczem. Po discovery przełącza się na klucz prywatny i do `set_key` albo restartu jest „głuche” na klucz projektu. Każde rozgłoszone discovery działa tak na wszystkie CLU w sieci. Dla SN obecnych w projekcie OM sam kończy przebieg, dla pozostałych nie | firmware [P] |
| F-14 | CLU z innej podsieci niż OM nadaje sobie losowy adres w podsieci OM. openClu tego nie robi (D-06) | firmware [P] |
| F-15 | Discovery → klucz prywatny + IV urządzenia; `set_key` → klucz projektu (od odpowiedzi); zapis trwały przy `req_start_ftp` | firmware [P] |
| F-16 | Ramki wychodzące: sesja `%08x`, bez `\r\n`, `resp:OK` dokładnie. Bez IP w nagłówku: `resp_discovery_clu`, `resp_set_clu_ip`, odpowiedź `set_key`/`start_ftp`, `resp_check_alive:<sesja>`, odpowiedzi diagnostyczne. Liczą się nazwy typów, nie ich numery | firmware [P] |
| F-17 | Wejście: sesja OM ma 6 znaków hex, CLU czyta `%8x`. OM dokleja `\r\n`. Klient cluBridge wysyła 8 cyfr dziesiętnych i `;` – CLU 5.x to przyjmuje | firmware, ruch [S] |
| F-18 | `req_tftp_stop` → odpowiedź jak `start_ftp`. Stała OM `req_stop_ftp` jest martwa (nikt jej nie wywołuje) | firmware, OM [P] |
| F-19 | Kopie plików zapisanych przez OM mają LF, a pliki odczytane z urządzeń CRLF (+1 zakończenie linii) – dotyczy przekaźnika Wi-Fi i głównego CLU. Przyczyna [N → P-08] | instalacja |
| F-20 | „Pobierz paczkę diagnostyczną”: `CLU<SN>:execute(6, "debug")` (DumpDebug), potem TFTP `main.lua`, `user.lua`, `om.lua`, `config.txt`, `CONFIG.JSON`, `debug.bin`. Błąd pliku jest tylko logowany. `cloud-public.crt` czyta wysyłka konfiguracji (P-13), `diagnostic_pack.json` – widok diagnostyki (F-09) | instalacja, OM, pomiar [P] |
| F-71 | Serwer TFTP CLU (`req_start_ftp`) zamyka się po `TFTPD_SERVER_TIMEOUT` = 120 000 ms liczonych od uruchomienia serwera, nie od ostatniego pakietu (porównanie `>`). Kolejne `req_start_ftp` przy działającym serwerze nie odnawia licznika. Gdy plik jest otwarty, zamknięcie czeka, aż się zamknie (`SERVER_CLOSE_TIMEOUT` 1000 ms). Dokładny rytm sprawdzania po 1000 ms – [N] | firmware [P] |
| F-72 | Typy argumentów funkcji obsługi zdarzeń (`EVENT_ARGS_*`): `NONE` – funkcja dostaje tylko nadawcę (light userdata); `INT` – dodatkowo tablicę `{1=wartość}` (jeden element 4-bajtowy); `FLOAT` – cztery bajty czytane jako `float`; `STRING` – jeden tekst pod kluczem `1`. Nadawca to light userdata wskazujące blok full userdata obiektu, więc `tostring(sender) == tostring(obiekt_globalny)`. OnChange dla DIN i DOUT używa `EVENT_ARGS_INT` z nową wartością. Argument float ściemniacza jest w CLU uszkodzony; openClu nie ma ściemniacza | firmware [P] |
| F-73 | W 5.15.24 tabela typów ramek ma 38 pozycji; doszły 36 `req_get_measurementkey` i 37 `resp_get_measurementkey`. Żądanie niesie sesję w polu 3 (`%8x`), odpowiedź to `resp_get_measurementkey:<sesja %08x>:<MeasurementKey albo nil>`, bez IP. `req_reload_scripts` nie ma w tabeli typów ramek CLU (w 5.13.02: 36 pozycji, indeksy 0–35); istnieje tylko jako martwa stała po stronie OM. OM w praktyce zawsze wysyła `req_reset`. openClu ignoruje `req_reload_scripts` (D-11) | firmware, OM [P] |
| F-74 | Po nieudanym wczytaniu skryptów CLU przechodzi w tryb awaryjny: próbuje otworzyć `a:\emergncy.lua`; gdy pliku nie ma, zapisuje tam wbudowany skrypt i go wczytuje. Wbudowany tekst: `SYSTEM.Init()\r\nfunction checkAlive()\r\n     return "emergency"\r\nend\r\n\r\nrepeat\r\n        SYSTEM.Loop()\r\nuntil 1==2\r\n`. Cecha CLU `State` (indeks 2) przyjmuje wartość 3, zanim ruszy skrypt awaryjny. Ruch OM (`req:`, TFTP, discovery) działa normalnie. `checkAlive()` zwraca `"emergency"` zamiast SN | firmware [P] |
| F-75 | CLU trzyma najwyżej 64 obiekty Timer: konstruktor bierze miejsce z puli 64, a dla pustego wskaźnika `OBJECT:new` zwraca `nil`, więc 65. `OBJECT:new(6)` daje `nil`. Timer systemowy przechodzi całą pulę, więc każdy utworzony Timer jest obsługiwany. Ta sama zasada puli dotyczy każdej klasy wirtualnej poza Storage | firmware [P] |
| F-76 | Przywracanie wartości po czasie (`SwitchOn(timeout)`) używa jednorazowego timera systemowego w strukturze samego elementu. Nie ma wspólnej puli: każdy DOUT ma własny timer. `SwitchOn(timeout)` na dowolnej liczbie DOUT naraz działa bez limitu | firmware [P] |
| F-77 | CLU sprawdza co 1,1 s (licznik ustawiany na 10 po każdym sprawdzeniu i zmniejszany co 100 ms, więc sprawdzenie co 11 taktów; tak samo w 5.13.02 i 5.15.24), czy czas lokalny skoczył o więcej niż 60 s: `abs(local_timestamp − zapamiętany) > 60`. Przy pierwszym wywołaniu zapamiętany czas to 0 i zdarzenia nie ma. Gdy warunek jest spełniony, CLU zgłasza `OnTimeChange` (adres 13) i zawsze aktualizuje zapamiętany czas | firmware [P] |
| F-78 | PANEL_BUTTON (`SMART_PANEL_FM_4`) – czasy i wartości startowe. Timer co 100 ms: gdy `Value > 0`, `COUNTER += 100`. `OnHold` pada, gdy `COUNTER >= zaokrąglone HoldDelay` i `(COUNTER − zaokrąglone HoldDelay) % zaokrąglone HoldInterval == 0` (to samo `ROUND_INT_TO` co dla DIN, F-70). Przy puszczeniu: `COUNTER > 2000` → `OnLongPress`; `COUNTER > 500` → `OnShortPress`; inaczej `OnClick`. Wartości startowe: `Mode = 0` (monostabilny), `Value = 0`, `HoldDelay = 1000 ms`, `HoldInterval = 100 ms` (PANEL_BUTTON 100 ms, DIN 500 ms). Metody LED: indeksy 0, 1, 2 prowadzą do tej samej funkcji Show; indeksy 3, 4, 5 to ustawienie tekstu, ikony A i ikony B. `Mode` = zablokowany (2) zeruje `Value` przy zapisie | firmware [P] |
| F-79 | Metody LED PANEL_BUTTON: OM zapisuje `execute(<indeks>, <set>)` z atrybutem `set` metody z XML modułu: `ShowOK` = `execute(0, 0)`, `ShowError` = `execute(0, 1)`, `LedSwitchOn` = `execute(1, 2)`, `RedLedSwitchOn` = `execute(2, 16)`, `LedSwitchOff` = `execute(2, 4)`. Działająca instalacja używa `PAN…:execute(0, 1)`. Wygenerowane tabele (`lib/clu/clu_xml_tables/src/`) nie niosą `set`. Tryb bistabilny (`Mode` 1): wartość przełącza się przy każdym naciśnięciu – to zachowanie modułu opisane w instrukcji, CLU tylko czyta wartość zgłoszoną przez moduł | OM (XML `SMART_PANEL_FM_4` fv07_03), instalacja [P] |
| F-81 | Numery klas Lua obiektów wartości: `OBJECT:new(12, …)` to zawsze AnalogIN (AnalogIN modułu ANALOG_DIN i każde `PowerSupplyVoltage`), 13 – AnalogOUT, 23 – `ONEW_SENSOR`. **AnalogIN**, wartości startowe: bieżąca 0, poprzednia 0, skala 1, min 0, max 24, czułość 0,01 V, więc `Value` czyta 0 przed pierwszym raportem. Raport modułu (wektor 2, wartość w 1/100 V, gałąź TF-Bus 2.0): ta sama wartość nic nie zmienia; wartość bieżąca ją przyjmuje; dopiero zmiana względem poprzedniej większa niż czułość (ostro) zgłasza `OnValueChange` z wartością przeskalowaną (`EVENT_ARGS_FLOAT`), `OnValueRise`/`OnValueLower`, `OnOutOfRange` poza min/skala…max/skala, `OnSwitchOn`/`OnSwitchOff` przy przejściu przez min/skala, `OnInRange` przy powrocie, po czym poprzednia = bieżąca. `Value` = bieżąca·skala, `Value%` = bieżąca·100/(max/skala), `RawValue` = bieżąca; `MinValue` przyjmowane tylko poniżej max, `MaxValue` tylko powyżej min. Metody 0–4: SetScale, SetSensitivity, SetInertia, SetMin, SetMax. **AnalogOUT**, wartości startowe: wartość 0, max 4000, min 0 (kroki DAC po 1/400 V), skala 1000. Zapis `Value`: `(uint32)(v·400)`, `OnOutOfRange` i obcięcie poza min…max, potem przyjęcie wartości (TF-Bus 2.0): `OnValueChange` (bez argumentu), rise/lower, `OnSwitchOn` przy wyjściu z min albo 0 (i HOLDVAL = 1, więc następne HoldValue schodzi w dół), `OnSwitchOff` przy dojściu do min albo 0 z góry (i HOLDVAL = 0, następne HoldValue idzie w górę). `HoldValue` idzie w górę, gdy HOLDVAL jest 0, inaczej w dół; koniec przytrzymania (300 ms po ostatnim wywołaniu) odwraca HOLDVAL przed swoimi zdarzeniami. Metody 0–5 to settery cech 0–5, 6–9: Hold/Switch/SwitchOn/SwitchOff | firmware [P] |
| F-82 | Czujnik 1-Wire (`ONEW_SENSOR`), wartości startowe: wartość i poprzednia = −2550 (stan „nieosiągalny”), próg 10 (1,0 °C), min 0, max 1000, status 0 (rozłączony). −2550 przechodzi kontrolę poprawności temperatury (niepoprawne są tylko 850 i 0x7fff), więc `Value` czyta −255,0 przed pierwszym odczytem; `Status` 0, `HubSerialNumber` i `SensorSerialNumber` 0, dopóki magistrala nie zgłosi tożsamości (wektor 7). Odczyt (wektory 1, 2, dziesiąte części stopnia): wartość niepoprawna albo taka sama nic nie zmienia; `OnOutOfRange` poza min…max; gdy odeszła od poprzedniej co najmniej o próg: `OnValueChange(wartość/10)` (`EVENT_ARGS_FLOAT`), `OnValueRise`/`OnValueLower`, poprzednia = wartość; potem `OnConnect`, jeśli czujnik nie był połączony. Wektor 6 – połączenie, 5 – rozłączenie, 9 – bajt statusu. Tożsamość (wektor 7, 16 bajtów) jest wysyłana tylko przy pierwszej odpowiedzi czujnika, przed odczytem: `hub_sn` (uint32) = adres modułu huba TF-Bus, `sensor_sn` = cały 48-bitowy numer czujnika (bajty 1–6 numeru ROM, bajt 1 najmłodszy), bez znaku; poprawione 2026-12-03: prawdziwy CLU pokazuje w OM wartości ponad 32 bity, np. 7845599869994 = 0x0722b2317c2a, więc wcześniejszy odczyt „rejestr 32-bitowy, rozszerzony ze znakiem” był błędny. `SensorSerialNumber` zwraca tę wartość jako liczbę całkowitą, `HubSerialNumber` – uint32 rozszerzone zerami. CLU trzyma 160 czujników 1-Wire w jednej tablicy, bez limitu na hub; adresem czujnika są młodsze 32 bity jego numeru ROM | firmware [P] |
| F-83 | `config.txt` wymienia czujniki 1-Wire po wszystkich modułach TF-Bus, z bajtami bez maskowania (`035f8451:ff:28:03`). CONFIG.JSON wymienia tylko urządzenia TF-Bus (24 pozycje, 3 czujników nie ma). CONFIG.JSON modułów w instalacji: ANALOG_DIN – hwType 25, hwVer 2, fw 2/1, `1.2.13`; DIGITAL_INPUT_MINI_FM – hwType 55, hwVer 2, fw 2/1, `1.1.10`. W `om.lua`: `mm_56591441 = OBJECT:new(2, 0x035f8451, 0xff, …)`, `ONE2270 = OBJECT:new(23, mm_56591441, 0, …)`; wartości początkowe są zapisywane przez `:set()` po utworzeniu obiektów | instalacja [P] |
| F-84 | PowerSupplyVoltage prawdziwego DIGITAL_INPUT_MINI_FM: 23,88 V (ostatnia wartość odczytana przez OM). openClu raportuje ten odczyt, bo CLU traktuje 0 V jako awarię (jak P-19 dla IO_MODULE_DIN_8) | instalacja [P] |
| F-85 | Start sesji telnet 23: serwer wysyła IAC WILL SGA, IAC DO SGA; proces logu ustawia flagę ECHO, co wysyła IAC WILL ECHO, IAC WILL BINARY, IAC DO BINARY. Odpowiedzi: WILL/DO BINARY i SGA przyjmowane raz, ECHO przyjmowane, chyba że druga strona sama robi echo, inne opcje odrzucane (DONT/WONT), WONT/DONT wyłączają aktywną opcję. Echo dopiero po DO ECHO, backspace jako `\b \b`. IAC AYT → `\nRTCS Telnet server online.\n` | firmware 5.13.02 |
| F-86 | Wyjście telnet 23: LF → CR LF, CR → CR NUL, CR LF bez zmian. Gdy klient jest w trybie BINARY (IAC WILL BINARY), 0xFF jest podwajane, a bajty 8-bitowe przechodzą; bez tego trybu 0xFF i każdy bajt ≥ 0x80 są gubione | firmware 5.13.02 |
| F-87 | Wejście telnet 23: powłoka logu (tylko wyjście) czyta linie (LF albo CR albo 79 znaków). Po każdej linii sesja kończy się, gdy logowanie telnet jest wyłączone, tekstem `\n\n` + `Terminating shell.\n`. CR, po którym idzie bajt inny niż NUL/LF, kończy odczyt błędem (częściowa linia liczy się jako linia, pusta kończy sesję) | firmware 5.13.02 |
| F-88 | Flaga logowania telnet: każdy zapis poziomu przelicza ją na nowo (wyłączona, gdy oba poziomy OFF, inaczej włączona). Tryb awaryjny włącza ją przy starcie. Cecha CLU 32 `TelnetLogLevelDev` (nie ma jej w XML OM) czyta i ustawia poziom deweloperski 0–4 z linią `[CLU] Developer logging level changed to: <NAME>\n` | firmware 5.13.02 |
| F-89 | Utrata i powrót czujnika 1-Wire. Obiekt obsługuje wektory 1 i 2 (odczyt), 5 (rozłączenie), 6 (połączenie), 7 (tożsamość), 9 (bajt statusu). **Odczyt:** wartość niepoprawna albo równa zapisanej kończy obsługę przed sprawdzeniem OnConnect, więc czujnik, który wraca ze starą wartością, nie dostaje OnConnect z odczytu; dopiero zmieniona wartość zgłasza OnConnect po zdarzeniach wartości. **Wektor 5:** OnDisconnect i status 0 tylko wtedy, gdy status to CONNECTED; wartość zostaje, więc `Value` trzyma ostatni odczyt; czujnik nigdy niepołączony nie dostaje nic. **Wektor 6:** OnConnect i status 1, gdy nie był połączony. **Wektor 9:** ten sam bajt nic nie zmienia; wyjście ze stanu CONNECTED zgłasza OnDisconnect; w pozostałych przypadkach parametr 16-bitowy równy 1 zgłasza OnConnect; bajt jest zapisywany jako status. **Źródła wektorów, TF-Bus 1.0:** bit 7 statusu w `resp[2]` → wektor 5 („1-Wire Sensor %d disconnected”); odczyt 850 (wartość czujnika po włączeniu zasilania) → wektor 6 („!Reconnected!”, bez wartości); każdy inny odczyt → wektor 2; raport znanego czujnika z obiektem Lua zeruje jego licznik czasu; raport nieznanego czujnika albo czujnika bez obiektu kończy się wcześniej; typ termopary daje wektor 2 po przeliczeniu. **TF-Bus 2.0:** `ONE_WIRE_VALUE` → tożsamość przy pierwszej odpowiedzi, potem wektor 2 (dla pierwszej odpowiedzi zamieniany na 1); `STATE_REPORT` → wektor 9 z bajtem stanu wysłanym przez hub. Który bajt hub wysyła dla zgubionego albo odzyskanego czujnika i czy raport stanu poprzedza w ramce wartość, zależy od firmware modułu (nie wiadomo). Hub, który przestaje odpowiadać: wektor 9 z wartością 3 dla każdego jego czujnika. Co 60 s (`CFG_ONE_WIRE_CHECK_TIMEOUT` 60000) CLU sprawdza czujniki: czujnik bez raportu przez `CFG_ONE_WIRE_READOUT_TIMEOUT` (120 000 ms) tylko wymusza ponowne zapytanie huba o stan; samo CLU nie zgłasza rozłączenia po upływie czasu | firmware [P] |
| F-107 | Fragmenty IP i kolejka odbiorcza UDP (firmware 5.13.02). Stos IP czyta pole fragmentacji nagłówka i zwalnia pakiet z błędem 0x1124, gdy ustawiona jest flaga MF albo przesunięcie: fragment nigdy nie trafia dalej, a obraz nie ma składania fragmentów IP, więc datagram UDP większy niż jedna ramka Ethernet przepada. Odbiór UDP przekazuje datagram czekającemu odbiorcy, a inaczej kolejkuje go na gnieździe, dopóki kolejka ma mniej pozycji niż `_UDP_max_queue_size` (wartość nieznana), i zwalnia go powyżej. Zadanie serwera UDP czyta jeden datagram na `recvfrom` i obsługuje go przed następnym | firmware |

### 3.3 Lua i klienci

| Id | Fakt | Podstawa |
|---|---|---|
| F-30 | Lua 5.3 (`lua_stringtonumber`, `lua_isyieldable`, trzyargumentowe `lua_resume`); szerokość `lua_Integer` – P-10 | firmware [P] |
| F-31 | `req:` → `return <treść>` w nowej korutynie; wynik przez `luaHlp_ReadableResult`. Brak wyników → `nil`; kilka wyników → tylko ostatni; brak wolnej korutyny → `error`; błąd kompilacji → brak odpowiedzi; błąd wykonania → brak odpowiedzi (zakończenie jest wołane tylko przy `LUA_OK`) | firmware [P] |
| F-32 | `ReadableResult`: `f = lua_tonumber`. Wartość całkowita (`floor(f) == f`, także float taki jak `2.0`, `1e15`, ±inf; nie chodzi o podtyp integer Lua) → `%lld` z konwersją nasycającą (≥ 2^63 i +inf → INT64_MAX, ≤ −2^63 i −inf → INT64_MIN); inna (także NaN) → `%.2f`; `true`/`false`; `nil`; tekst bez zmian; inne typy → `"<typ>: <wskaźnik>"` ze wskaźnikiem jako gołe małe hex (`table: 701eb5f0`, sprawdzone na prawdziwym CLU). Bufor odpowiedzi ma 2048 B: tekst o `strlen` do 2047 idzie cały, dłuższy – jako pusta wartość (`resp:<IP>:<sesja>:`). CLU czyta datagram do 2047 B (`UDPS_MAX_MESSAGE_SIZE`) | firmware [P] |
| F-33 | `CLUx:execute(0, "<lua>")` wysyła `req:` z wewnętrznym Lua. W korutynie czeka na odpowiedź (`false`/`true`/`nil`/liczba/tekst; brak → `OnNoResponse` i błąd); poza korutyną wysyła i zwraca `nil`. Zapytanie może mieć rozmiar aż do ramki UDP, a do Lua trafia cała odpowiedź `resp:` (najwyżej 2048 B) | firmware [P] |
| F-34 | `SYSTEM:clientRegister(ip, port, id, {{OBIEKT,cecha},…})` zwraca pierwszy raport (OM oczekuje tekstu `clientReport:<id>:{w1,w2,…}`, inaczej „błąd odświeżania cech”; usunięcie: `SYSTEM:clientDestroy(ip, port, id)`). Dalej raport co takt tylko przy zmianie tekstu; życie 60 taktów; ponowna rejestracja zastępuje klienta. `error:8`, gdy 4. argument nie jest tabelą (istniejący klient o tym adresie i id jest wtedy już usunięty, bo usunięcie idzie przed sprawdzeniem tabeli). Argumenty są liczone od wierzchołka stosu. `clientDestroy` zwraca swój ostatni argument. `SYSTEM:fetchValues({…})` → `values:{…}` bez limitu długości. `clientRegister(0,0` → tekstowe podstawienie adresu źródła | firmware [P], ruch [S] |
| F-35 | Obiekty w `_G` są typu `userdata` | ruch [S] |
| F-36 | `om.lua` CLU: `CLUx = OBJECT:new(0, ip, nazwa)`, `OBJECT:new(1, ip, nazwa)` (inne CLU), `STO99999 = OBJECT:new(44, "STO99999")` (Storage – w każdym `om.lua` klasy CLU, nie w GATE; nazwa wpisana na stałe w generatorze OM), obiekty wirtualne `OBJECT:new(<klasa>, nazwa)`, moduły `mm_<SN> = OBJECT:new(2, 0x<SN>, 0x<hwType>, "<snhex>")`, elementy `OBJECT:new(<klasa>, mm_<SN>, <indeks>, nazwa)`, funkcje zdarzeń + `obj:add_event` na najwyższym poziomie pliku (159×), `OnInit` z ok. 1800 wywołań `set`, rejestracje Storage na końcu pliku (23× `STO99999:execute(4\|2, "<cecha>")`). 37 różnych klas, 379 `OBJECT:new` | instalacja, OM [P] |
| F-37 | `<klasa>` elementu modułu = atrybut `class` w `<object>` XML modułu (IO_MODULE_DIN_8 02/02: klasa 3 ×8 wejść, klasa 4 ×8 wyjść, klasa 12 ×1 wejście = PowerSupplyVoltage). Sprawdzone na modułach 0x1E, 0x2A, 0x03, 0x18, 0x1F | OM, instalacja [P] |
| F-38 | Cechy użytkownika (`x = 0 -- number`, `_type["x"]`) oraz `setVar`/`getVar`/`toboolean` są w `om.lua` (główne CLU: 23 cechy), skrypty w `user.lua` (57 funkcji, 92 KB) | instalacja [P] |
| F-39 | `main.lua` CLU: `require "user"`, `require "om"`, `checkAlive()` zwraca SN jako `%08x` (małe litery), `SYSTEM.Init()`, potem `repeat SYSTEM.Loop() until 1==2` | instalacja [P] |
| F-40 | `SYSTEM.Loop` w jednym obiegu: polecenia Lua, oczekujące `req:`, opóźnione odpowiedzi discovery / `refresh_modules` (z generowaniem pliku konfiguracji), `config.json`, GC, korutyny, timery | firmware [P] |
| F-41 | `OBJECT:new` z nieznanym numerem klasy → ostrzeżenie i `nil`. Moduł z `OBJECT:new(2, …)` jest tworzony bez sprawdzania obecności na magistrali | firmware [P] |
| F-42 | `get/set/execute` z indeksem spoza zakresu → `nil`; `add_event(n, fn)` | firmware [P] |
| F-43 | CLU pomija `req:`, dopóki nie jest gotowe (po potwierdzeniu `OnInit`). `SYSTEM.Wait` w korutynie zawiesza ją, poza korutyną blokuje. W trybie awaryjnym `req:` jest przyjmowane dopiero po ponad 3000 ms od startu trybu awaryjnego, niezależnie od OnInit | firmware [P] |
| F-44 | `req_check_alive` → `resp_check_alive:<sesja>` (OM 1.13.1 go nie wysyła). OM sprawdza życie CLU przez `req:<IP>:<sesja>:checkAlive()` co 10 s (odpowiedź: SN `%08x`, F-39), widok firmware – `req:/<IP>:<sesja 8 hex>:checkAlive()` (adres w postaci `InetAddress.toString()`, bez `\r\n`; OM przyjmuje każde `resp:`) | firmware, OM, pomiar P-11 [P] |
| F-45 | Komentarze `-- NAME_CLU`, `-- NAME_IO`, `-- NAME_PERIPHERY` niosą nazwy z OM | instalacja [P] |
| F-46 | Storage (klasa 44) nie ma XML w OM. Metody: 0 `Set`, 1 `Get`, 2 `Delete`, 3 `Erase`, 4 `RegisterFeature`, 5 `RegisterObjectFeature`. Zdarzenia: 0 `OnChange`, 1 `OnNotStored`. Zachowanie w 5.15.24: dane w pamięci flash, każdy `Set` zapisywany od razu. Kluczem są dowolne bajty o `strlen` ≤ 100 (powyżej wynik −3). Wartość ma jeden bajt typu CLU (0 bool, 1 liczba, 2 tekst, 3 liczba całkowita) i najwyżej 1000 bajtów. `Set` z kluczem, który nie jest tekstem, albo wartością inną niż bool / liczba / tekst → `nil` bez zdarzenia. Wynik ≥ 0 → OnChange, −1 (błąd zapisu) → OnNotStored. `RegisterFeature`: argument niebędący tekstem → `nil`; zmienna globalna innego typu niż bool / liczba / tekst niczego nie rejestruje; zapisana wartość jest wpisywana z powrotem do zmiennej globalnej, która nie jest `nil`; id = najmniejsze wolne od 1; wywołanie zwraca 0 wyników. Co takt odpytywania klientów (1000 ms) CLU zapisuje najwyżej 25 cech w rotujących grupach, a błąd zapisu zgłasza raz na epizod linią `[CLU] Storage memory overflow! ...` (gdy logowanie telnet jest włączone) i `[SYS_DEBUG] Storage memory overflow status removed` (poziom deweloperski 4) po udanej rundzie. `Erase` = formatowanie, OnChange i jedna runda odpytania | firmware [P] |
| F-47 | Zdarzenia obiektów działają w korutynach. Brak wolnej korutyny → zdarzenie przepada („failed to run event coroutine”). `OnInit` także działa w korutynie | firmware [P] |
| F-90 | Środowisko Lua CLU (5.15.24). Otwierane biblioteki: `_G`, `package`, `coroutine`, `table`, `string`, `math`, `utf8`, `SYSTEM`, `OBJECT`, `log` (= `_G`) i `global`; nie ma `os`, `io`, `debug`. Przed otwarciem bibliotek CLU wpisuje liczbę całkowitą 255 jako zmienną globalną `ff`. Biblioteka `global` wstawia `getMeasurementKey()` do `_G` (tekst MeasurementKey, `nil` gdy pusty) i sama jest `_G` w `package.loaded.global` / `global`. `OBJECT` ma sześć funkcji: `new`, `add_event`, `set`, `get`, `execute`, `equal`; przez tablicę obiekt jest argumentem 1. `equal` czyta dwa razy ten sam argument, więc zawsze zwraca `true`. `add_event`: argument 3, który nie jest funkcją → `nil`, nic nie zostaje zapamiętane; wektor = `(uint8)luaL_checkinteger(L, 2)`, wektor ≥ 16 → `nil`; na wektor przypada tablica 6 referencji przydzielana przy pierwszym użyciu, siódma funkcja jest odrzucana; wywołanie zawsze zwraca `nil`. `require`: standardowe wyszukiwarki Lua 5.3 (preload, Lua, C, Croot). Wyszukiwarka Lua wczytuje `a:\<nazwa>.lua` jako fragment `@a:\<nazwa>.lua` i przekazuje nazwę pliku jako drugą wartość. Wczytywanie pliku: fragment `@<nazwa>`, bez pomijania BOM ani linii `#`, przy błędzie otwarcia `cannot open <nazwa>: <strerror>`; konsola (`=stdin`) bez nazwy. `LUA_PATH_DEFAULT` = `a:\?.lua;a:\?/init.lua;a:\?.lua;a:\?/init.lua;./?.lua;./?/init.lua`, `LUA_CPATH_DEFAULT` = `a:\?.so;a:\loadall.so;./?.so`, `LUA_DIRSEP` = "/". Moduł nieznaleziony → `module '%s' not found:%s` ze standardowymi liniami `\n\tno field package.preload[...]` i `\n\tno file '...'`; znaleziony plik z błędem składni → `error loading module '%s' from file '%s':\n\t%s` | firmware |
| F-91 | Obiekt modułu (`OBJECT:new(2, SN, hwType, nazwa)`): pula jest wybierana po typie sprzętu – 0xFF → czujnik 1-Wire (pula 160), 0x28 → urządzenie DALI (pula 128), węzeł Z-Wave o tym SN → moduł Z-Wave, w pozostałych przypadkach moduł TF-Bus: pierwsze wolne z 66 miejsc, wypełniane numerem SN, typem i nazwą. Żadna z tych ścieżek nie pyta magistrali ani nie sprawdza powtórzeń SN: moduł, którego nie ma na magistrali, dostaje pełny obiekt. Tylko pełna pula daje „OOPS! Unexpected NULL device pointer” i `nil`. Klasa nie ma metod i ma jedną cechę, indeks 0 `Connected`: `set` → `nil`; `get` → `true`, gdy moduł jest włączony i ma adres lokalny, więc `false` dla modułu, który nigdy nie odpowiedział | firmware |
| F-92 | DIN `Inertion` (cecha 1). Zapis: `(uint32)luaL_checknumber(L, 3)`, wynik `nil`; odczyt: zapisana wartość. Po zapisaniu CLU wysyła do modułu `(uint8)(wartość / 10)` – w TF-Bus 2.0 jako obiekt `SET_INERTIA` {DI_MASK, kanał, bajt}, do starszych modułów jako `TFB_REQ_SETINERT`. CLU nie sprawdza zakresu (zakres 20–500 z XML pilnuje OM). Po ponownym połączeniu modułu wartość jest wysyłana jeszcze raz. Wartość startowa 0. Samo filtrowanie robi firmware modułu: IO_MODULE_DIN_8 2.0.2 – okno ⌊bajt/5⌋ próbek co 5 ms; DIGITAL_IN_FM 1.1.4 – okno `(uint8)(bajt·10)` ms ≤ 100 (0 → 50) w próbkach co 2 ms. Powtórzone poziomy CLU odrzuca, zanim trafią do obiektu DIN | firmware |
| F-93 | Zły `main.lua`. CLU mierzy czas RTC przed wykonaniem `main.lua` i po nim. Gdy różnica jest mniejsza niż 5 s i `a:\main.lua` da się otworzyć, istniejący `a:\bad_m.lua` jest usuwany, `main.lua` zmienia nazwę na `bad_m.lua` i procesor się restartuje. W pozostałych przypadkach (brak `main.lua` albo 5 s i więcej) CLU wchodzi w tryb awaryjny. Wykonanie kończy się po błędzie wczytania albo błędzie uruchomienia `main.lua`; oba trafiają do pliku błędów. Brak `main.lua` jest błędem wczytania, więc następny start idzie prosto do trybu awaryjnego i zostaje w nim do wgrania nowego `main.lua` (bez pętli restartów). Ta sama zmiana nazwy i restart następuje przy braku `a:\config.txt` | firmware |
| F-94 | `a:\WATCHDOG.LOG`. Gdy watchdog systemu wygaśnie, CLU dopisuje do pliku (tryb `"a+"`) linię `"[%d-%02d-%02d %02d:%02d:%02d] OS watchdog expired for task [%p] %s\n"` z lokalnym czasem RTC, wskaźnikiem deskryptora zadania i nazwą zadania, zamyka plik i restartuje procesor. `%p` daje małe hex bez wiodących zer i bez `0x`. CLU nigdy nie przycina ani nie usuwa tego pliku | firmware |
| F-95 | Logowanie telnet 24: `Login:` (bez końca linii), aż linia będzie równa loginowi, bez limitu prób; zła albo pusta linia drukuje `Login:` ponownie. Potem echo zostaje wyłączone i idzie `\nPassword:`, aż linia będzie równa hasłu; złe hasło powoduje ponowne pytanie o hasło (nie o login). Pierwsze sprawdzenie hasła działa na linii loginu, więc login równy hasłu pomija pytanie. Po haśle `\n`, echo włączone, `\n`. Koniec wejścia podczas logowania drukuje `\n` przy odczycie i `\n` `\n` po nim, potem `Terminating shell.\n` | firmware 5.13.02 |
| F-96 | Pętla poleceń telnet 24: linia, która została w buforze po logowaniu (hasło), wykonuje się raz jako polecenie, więc po poprawnym logowaniu pojawia się `Invalid command.`. Linie zaczynające się od `#` są pomijane. `!` (albo 0xE0 `H`) powtarza poprzednią linię; każda inna linia staje się poprzednią. Słowa to ciągi znaków drukowalnych bez spacji, pierwsze jest zamieniane na małe litery. Nieznane polecenie → `Invalid command.  Type 'help' for a list of commands.\n`. Znak zachęty `a:\> ` (`%s%s> `). Linia kończy się na CR albo LF albo po 79 znakach; backspace usuwa ostatni znak, gdy włączone jest echo. Wyjście z pętli drukuje `Terminating shell.\n`. `help`: `Available commands:\n` i krótka pomoc każdego polecenia po trzech spacjach; `help <polecenie>` daje jego opis użycia, nieznana nazwa drukuje `Error, command "help" not registered.\n`. Prośba o pomoc to dokładnie `<polecenie> help <x>`, krótka przy `<x>` = `short`. `?` drukuje nazwy `%-8s ` po osiem w wierszu | firmware 5.13.02 |
| F-97 | Tabela poleceń CLU 5.13.02 nie ma `exit` ani `logout`: powłoka kończy się tylko wtedy, gdy kończy się wejście (rozłączenie klienta) | firmware 5.13.02 |
| F-98 | Polecenia telnet 24 tylko do odczytu (teksty z firmware; `puts` nie dodaje końca linii). Kolejność w tabeli: `?`, `help`, `ipconfig`, `netstat`, `sendto`, `tftpd`, `cd`, `copy`, `del`, `dir`, `format`, `mkdir`, `read`, `ren`, `rmdir`, `boot`, `cls`, `reset`, `version`, `ver`, `mem`, `hexdump`, `mount`, `lsmod`, `testcr`, `set_key`, `setsn`, `getsn`, `test`, `gen_cert`, `update`, `tfbus_ver`, `msg_debug`, `diagnostic_pack`, `force_ask`, `reset_tfbus`, `killme`, Z-Wave, `restore_nvm` (nie ma `reg`: to tylko krótka pomoc `version`/`ver`). Szczegóły poleceń są pod tabelą | firmware 5.13.02 |
| F-99 | Cykl życia `a:\error_lua.txt`. Plik zapisuje tylko wykonanie skryptu, po błędzie wczytania i po błędzie uruchomienia. Usuwany jest tylko raz na start: zadanie startowe tworzy zadanie Lua, czeka 1000 ms i – jeśli CLU nie jest w trybie awaryjnym – usuwa plik; w trybie awaryjnym zamiast tego uruchamia zadanie logowania awaryjnego i włącza logowanie telnet. Żadna inna funkcja pliku nie zapisuje ani nie usuwa (jest tylko czytany przy zapisie i dla linii trybu awaryjnego). Historia błędów przeżywa więc start w trybie awaryjnym, a usuwa ją start bez trybu awaryjnego, 1 s po uruchomieniu Lua. Wczytanie, które zawiedzie później niż to sprawdzenie, zastaje plik już usunięty i zaczyna nową historię | firmware |
| F-100 | Telnet 24 na prawdziwym CLU (sesja przechwycona na działającej instalacji; zapis zgubił spacje na końcach linii). Szczegóły pod tabelą | ruch + firmware 5.13.02 |
| F-101 | Sesja telnet 24 na prawdziwym CLU (obserwacja): hasło jest widoczne podczas wpisywania; nieudane logowania nie mają limitu ani blokady; sesja nie ma limitu bezczynności; drugi klient telnet jest przyjmowany na poziomie TCP, ale nie dostaje nic, dopóki pierwsza sesja się nie skończy, potem dostaje `Login:` (obsługa po kolei). W firmware 5.13.02 gniazdo nasłuchujące ma: limit czasu wysyłania 5000 ms, keepalive 1, limit czasu połączenia 1000, limit TIME_WAIT 1000. Głębokość kolejki `listen` nie jest znana | pomiar, firmware [P] |
| F-102 | Polecenia telnet 24 i pliki zapisywane przez CLU (firmware 5.13.02). Szczegóły pod tabelą | firmware [P] |
| F-103 | Powiązania `ipcfg` i opóźnienie odświeżenia konfiguracji (firmware 5.13.02). Szczegóły pod tabelą | firmware |
| F-104 | Ścieżki telnet 24 i pozostałe ustalenia o plikach (firmware 5.13.02). Szczegóły pod tabelą | firmware |
| F-105 | Telnet 24, polecenia zmieniające stan (firmware 5.13.02; obraz 5.15.24 dla `stat_debug`). Szczegóły pod tabelą | firmware |
| F-106 | Ustawienia obiektów w `a:\SETTINGS.USR` (Calendar i inne obiekty z zapisywanym rekordem): przy starcie CLU tylko wczytuje plik do listy. Konstruktor Calendar zostawia regułę pustą. Przy **pierwszej aktualizacji** obiektu po wczytaniu nowa reguła jest kopiowana, a potem: gdy MD5 nowej reguły równa się zapisanemu skrótowi, zapisane dane (reguła, stan) zastępują regułę właśnie ustawioną; w przeciwnym razie nowa reguła jest zapisywana z nowym skrótem. Późniejsze aktualizacje w tej samej sesji są zapisywane tak, jak zostały ustawione. Pierwszy `set()` po wczytaniu może więc zwrócić regułę zapisaną w poprzedniej sesji. W openClu: `calendar.cpp`, `settings_usr.cpp`, test `test_calendar_first_update_restores_record_of_same_hash` | firmware 5.13.02 [P] |

Szczegóły faktów F-98, F-100 i F-102–F-105 są na końcu rozdziału, w punkcie
[3.5](#35-szczegóły-poleceń-konsoli-telnet-24).

### 3.4 openClu i strumień logu CLU

| Id | Fakt | Podstawa |
|---|---|---|
| F-50 | Partycja `storage` (LittleFS, 3,9 MB na płytkach 16 MB) trzyma pliki projektu i konfigurację | `platform/partitions/16mb_ota_assets.csv` [P] |
| F-51 | Oszczędzanie energii Wi-Fi (`WIFI_PS_MIN_MODEM`) działa tylko przy wygaszonym ekranie i wyłączonym punkcie dostępowym konfiguracji; w pozostałych sytuacjach jest wyłączone (`WIFI_PS_NONE`) | `platform/src/net/power_save.cpp`, `wifi_ps_mode` w `platform/lib/net/net_wifi_ps` [P] |
| F-52 | Blokady z maski `kInhibitDeepSleepOnly` wstrzymują tylko głęboki sen | `lib/power/power_policy/src/power_policy.h` [P] |
| F-53 | Waveshare Touch-LCD-4.3 nie ma wyprowadzonych izolowanych wejść ani wyjść cyfrowych; wolne są ADC na GPIO6, RS485 i CAN | [HARDWARE.md](../HARDWARE.md) [P] |
| F-54 | Stałe fabryczne są w `src/app/grenton_secrets.h`, który jest w repozytorium | repozytorium [P] |
| F-55 | Moduł `net` obsługuje adres z DHCP, adres nadany przez OM i adres stały (D-06) | `platform/src/net/` [P] |
| F-56 | Watchdog zadań: 10 s (`cfg::kWdtTimeoutMs`) | `src/app/app_config.h` [P] |
| F-57 | Port 23 to strumień logu CLU (powłoka logu tylko z wyjściem, bez hasła i bez powitania); oferty opcji i kodowanie – F-85, F-86 | firmware 5.13.02, OM [P] |
| F-58 | Jeden klient naraz. Gniazdo nasłuchujące zostaje otwarte, gdy oba poziomy są OFF. Nowy klient jest odrzucany, gdy inny klient już jest albo logowanie telnet jest wyłączone. Istniejąca sesja zostaje, gdy poziomy przejdą na OFF, i dalej dostaje wpisy CLU | firmware 5.13.02 [P] |
| F-59 | Typy wpisów: DEV=0, USER=1, CLU=2. Poziomy: OFF=0, ERROR=1, WARNING=2, INFO=3, DEBUG=4. Wpisy CLU mają poziom −1 | firmware 5.13.02 [P] |
| F-60 | Kolejka 10 000 B; wpis najwyżej 1000 B; po przepełnieniu przez 1000 ms nowe wpisy są ignorowane | firmware 5.13.02 [P] |
| F-61 | Klient nieaktywny przez 1500 ms: kolejka jest czyszczona, połączenie zrywane | firmware 5.13.02 [P] |
| F-62 | Cecha 31 `TelnetLogLevel` (get/set): 0–4 zmienia poziom użytkownika; zmiana dodaje wpis CLU `[CLU] User logging level changed to: <NAZWA>\n` | firmware 5.13.02 [P] |
| F-63 | `AddToLog` (metoda 0) dopisuje tekst i `\r\n` do `a:\log.txt` tylko wtedy, gdy istnieje `a:\logs.on`. `ClearLog` (metoda 1) zamyka i otwiera plik w trybie `a` (nie kasuje go) | firmware 5.13.02 [P] |
| F-64 | Cecha 1 `Log`: treść pliku `a:\log.txt` jako tekst; brak pliku = `nil` | firmware 5.13.02 [P] |
| F-65 | Cecha 2 `State` = 2 („Telnet logging mode”), gdy poziom użytkownika ≠ 0 | firmware 5.13.02 [P] |
| F-66 | `logError/logWarning/logInfo/logDebug/print`: typ USER, każdy argument przez `luaL_checkstring`. Jeden argument → `[POZIOM] tekst\n` z datą; kilka → pierwszy z datą i `\t`, środkowe `tekst\t`, ostatni `tekst\n`. `print` = DEBUG i dodatkowo konsola. Wynik `nil` | firmware 5.13.02 [P] |
| F-67 | Data wpisu: czas lokalny `%04d-%02d-%02d %02d:%02d:%02d ` z RTC, drukowany także wtedy, gdy zegar nigdy nie był ustawiony. Wpis obcięty do 1000 B ma `\n` na pozycji 998. Nowe wpisy są odrzucane, dopóki `teraz − czas przepełnienia ≤ 1000 ms`; czas przepełnienia zaczyna od 0, więc dotyczy to także pierwszych 1000 ms po starcie | firmware 5.13.02 [P] |

### 3.5 Szczegóły poleceń konsoli telnet 24

#### F-98: polecenia telnet 24 tylko do odczytu

- `cls` drukuje znak wysunięcia strony 0x0C.
- `version` / `ver`: `%s \n` z tekstem `5.13.02-2419-0-gf5b96e5a`.
- `getsn`: `Aktualny Nr SN: %d\n`.
- `mem`: `\tSystem allocator:`, `\nAllocator size %d B`, `\nMax allocated: %d B -> %d %%`,
  `\nCurrent usage: %d B -> %d %%`, linia kresek, a po teście SPI i `fopen("a:\\test","w")` – `\t FLASH disk:`
  i `\nDisk free space: %lld B`.
- `lsmod`: `TFBus modules:`, dla każdego modułu
  `(%d) @%08x: luac_type %02x, owner %08x (type: %02x) ` + `mclass: %02x, mtype: %02x, firmware: %02x, uaddr: %08x\n`,
  potem `TFBus items:` i `1wire modules:` z linią `…,\n\t\tsensor type: %02x, tfb_index: %x02, …`. Linia
  `config.txt` to `<uaddr>:<mclass>:<mtype>:<firmware>`.
- `ipconfig`: opcjonalny numer urządzenia (tylko 0), podpolecenia `init`, `task`, `dns`, `staticip`, `dhcp`,
  `autoip`, `unbind`, `phyinfo`, w pozostałych przypadkach `Unknown ipconfig command!`. Linie stanu: `Eth#: %d`,
  `Link: on/off`, `Bind: <stan>` (init, unbound, busy, staticip, dhcpnoauto, autoip, dhcp, boot),
  `MAC : %02x:…`, `IP  :`, `MASK:`, `GATE:`, `DNS1:` (`%d.%d.%d.%d`), `Link status task running/stopped`.
  W stanie init: `Ethernet device %d not yet initialized.`. Po błędzie drukowany jest opis użycia.
- `netstat` nie drukuje nic.
- `cd`: jeden argument; komunikaty `Device "%s" not available`, `Error changing directory %s`; katalog bieżący
  to ścieżka po nazwie urządzenia; znak zachęty `%s%s> `.
- `dir`: domyślnie `*.*` w trybie `m`. Typ linii zaczyna się od 1, a litery `u`/`m`/`f` ustawiają 1/2/3.
  Typ 2: `%-12.12s %8lu %02lu-%02lu-%04lu %02lu:%02lu:%02lu %c%c%c%c%c%c ` (nazwa 8.3, rozmiar,
  miesiąc-dzień-rok, czas, atrybuty R H S V D A), potem `%s\r\n` (długa nazwa). Typ 1:
  `%cr%c-r%c-r%c-   1 ftp      ftp    %10lu %3s %02d  %4d %s\r\n`. Typ 3: sama nazwa.
- `read`: `<plik> <bajty> [begin|end|current <przesunięcie>]`, liczby dziesiętne. Błędy:
  `invalid number of parameters`, `invalid length`, `invalid seek type`, `invalid seek value`,
  `unable to open file %s.`, `unable to seek file %s.`. Wyjście: `Reading from %s:\n`, bajty, `\nDone.\n`.
  0 bajtów oznacza czytanie do końca.
- `hexdump`: `fopen(argv[1],"rb")`, przy błędzie `Nie mozna otworzyc pliku: %s\n`. W każdej linii `%08x  `,
  `%02x ` ze spacją przed dziewiątym bajtem, potem spacja, `   ` za każdy brakujący bajt, znaki 0x20–0x7e,
  inne jako `.`, `\n`. Pełna linia przechodzi do następnej, więc plik o długości będącej wielokrotnością 16
  kończy się pustą linią z samym adresem.
- `diagnostic_pack`: `\n %s \n` z tekstem JSON pakietu diagnostycznego.

#### F-100: telnet 24 na prawdziwym CLU

- Po haśle CLU drukuje `\n`, `\n`, `Invalid command.  Type 'help' for a list of commands.` (linia hasła
  wykonuje się jako polecenie, F-96) i `a:\> `.
- `?` wymienia 46 nazw w kolejności tabeli 5.13.02 z F-98, z `stat_debug` po `msg_debug` (w 5.13.02 go nie ma),
  w wierszach po osiem komórek `%-8s `.
- `help`: `Available commands:` i trzy spacje + krótka pomoc każdego polecenia. `reg` pojawia się dwa razy
  (dla `version` i `ver`). Dla `gen_cert` jest pusta linia. `dir [<filespec>] [<attr>]]` ma dodatkowy `]`.
  Jest `stat_debug [on/off]`. Dla `restore_nvm` nie ma nic, więc jego trzy spacje zostają przed następnym
  znakiem zachęty.
- `exit` → `Invalid command.` (F-97).
- `ipconfig` kończy się linią `Link status task stopped` (zadanie łącza działa dopiero po
  `ipconfig task start`).
- `lsmod`: moduły mają `luac_type 0b` i typ właściciela `02`. Elementy mają `luac_type 01`, a typ właściciela
  to klasa Lua (DIN 03 / lua_type 00, DOUT 04 / 01, wejście analogowe 0c / 08); `parent_module` to adres `@`
  modułu. 1-Wire: `luac_type 0d`, `sensor type: 28` (rodzina ROM), `tfb_index: 002` (`%x02` z indeksu 0),
  `parent_module` = własny adres, `tfb_parent` = moduł huba.
- `mem` zaczyna się od `0` sklejonego z `\tSystem allocator:`, bo test SPI najpierw drukuje kod błędu `%d`.
  Nieudany test SPI drukuje `SPI FLASH ERROR\n\r` i kończy polecenie. Rozmiar to rozmiar alokatora plus pule
  sterty; wartości maksymalna i bieżąca są drukowane jako `%d` z procentem `(x * 100) / rozmiar` liczonym
  w 32-bitowej arytmetyce bez znaku, stąd `-8 B -> 93 %` i `-5880032 B -> 80 %` z 45918912 B.
- `getsn`: `Aktualny Nr SN: 220000001`. `netstat` nie drukuje nic.

#### F-102: polecenia telnet 24 zmieniające sieć i pliki zapisywane przez CLU

- `ipconfig` przyjmuje opcjonalny numer urządzenia, potem `init`, `task`, `dns`, `staticip`, `dhcp`, `autoip`,
  `unbind`, `phyinfo` albo drukuje `Unknown ipconfig command!`. Każdy wynik inny niż sukces drukuje pełny opis
  użycia.
- Adres IP w poleceniach: cyfry i kropki, najwyżej 16 znaków i 4 części; inny znak to błąd. Adres powstaje
  tylko po dokładnie trzech kropkach z częściami do 255; w pozostałych przypadkach wynik to 0.0.0.0 i sukces.
- Adres MAC: 17 znaków, pary hex rozdzielone `:`.
- `staticip` wymaga adresu i maski, brama jest opcjonalna (bez niej wartość jest niezainicjowana).
- `dhcp` z adresem zapasowym wymaga adresu, maski i bramy (tekst `Error dhcp command, invalid gateway!`).
- `autoip` drukuje swój tekst bez końca linii i kończy się sukcesem.
- CLU trzyma jeden serwer DNS: `add` go zastępuje, `del` czyści tylko ten sam adres.
- Utworzenie zadania łącza, gdy już działa, kończy się błędem 37. Inicjalizacja działającego interfejsu daje
  0xa419. Odpięcie i przypięcie adresu statycznego dają 0x1d01..0x1d03.
- `staticip` nie zapisuje parametrów trwałych: powiązanie trwa do restartu.
- `tftpd`: start (0 → `TFTP Server Started.` i menedżer na 120 s; 0x1140, gdy już działa), stop (0x1141, gdy
  nie działa; inaczej `\nTFTP stop!` bez końca linii, potem `TFTP Server Stopped.`).
- Generowanie klucza z Secret Key zawodzi, jeśli `strlen` ≠ 8; drukuje `  stary klucz: \n`
  i `  NOWY klucz: \n` (samych kluczy nie drukuje).
- `stat_debug`: `Usage: stat_debug [on/off]`; `on` i `off` nie drukują nic; inne słowo → `ERROR` bez końca
  linii.
- Pliki: `config.json` powstaje 1 s po żądaniu (pierwszy obieg pętli, `req_refresh_config`). CONFIG.JSON
  i CONFIG.TXT powstają przed odpowiedzią na discovery albo `refresh_modules`. Odświeżenie diagnostyki zapisuje
  `DIAGNOSTIC_PACK.JSON` (`ERROR:1` – dysk RAM, `ERROR:2` – plik). Polecenie powłoki `diagnostic_pack` drukuje
  świeży JSON, nie plik.
- `format`: etykieta jest zapisywana jako 8+3 znaki, a..z zamienione na wielkie litery, dopełnione spacjami.
  Odczyt etykiety zwraca 11 bajtów.
- Litery atrybutów przy otwieraniu katalogu: `*` 0x80, `a` 0x20, `d` 0x10, `v` 0x08, `s` 0x04, `h` 0x02,
  `r` 0x01. Wpis woluminu pasuje do wyszukiwania 0, 8, `*` i do wyszukiwania z bitem 8. `dir` drukuje atrybuty
  MS-DOS w kolejności A D V S H R.

#### F-103: powiązania `ipcfg` i opóźnienie odświeżenia konfiguracji

- **Odpięcie (`unbind`):** urządzenie ≠ 0 → 0x1d02; interfejs niezainicjowany → 0x1d03; blokada zajęta →
  0x1d01. W pozostałych przypadkach CLU zwalnia dzierżawę DHCP albo odpina adres, usuwa bramę, czyści serwer DNS
  tylko wtedy, gdy pochodził z dzierżawy, i przechodzi w stan 1 `unbound` z wynikiem 0 (`Unbind successful.`).
- **Adres statyczny:** kody 0x1d02 / 0x1d03 / 0x1d01 w tej kolejności, potem odpięcie, sondowanie
  i przypięcie adresu (niepowodzenie → 0x1d04, interfejs zostaje odpięty), dodanie bramy tylko dla bramy ≠ 0,
  stan 3 `staticip`.
- **DHCP z czekaniem:** urządzenie ≠ 0 → 0x1d02. Pętla czeka po 200 ms, gdy blokada jest zajęta, i w każdym
  obiegu sprawdza stan inicjalizacji (0x1d03). Potem odpięcie i start klienta DHCP z listą opcji 1, 6, 3, 66,
  67. Nieudany start bez adresu zapasowego → 0x1d04, z adresem zapasowym – ścieżka zapasowa. Dalej co 200 ms
  CLU sprawdza, czy klient DHCP zgłosił dzierżawę albo błąd. Własnego limitu czasu nie ma. Zajęta blokada
  podczas sprawdzania zwraca 2.
- **Dzierżawa:** serwer DNS z dzierżawy zastępuje dotychczasowy; stan 6 `dhcp` z adresem zapasowym,
  4 `dhcpnoauto` bez niego.
- **Błąd DHCP:** z adresem zapasowym CLU sonduje go i przypina; przy konflikcie bierze następny adres hosta,
  do 256 prób (stan 6). Bez adresu zapasowego → 0x1d04.
- **Sondowanie:** maska nieciągła → 0x1506; część hosta z samych zer albo samych jedynek → 0x1505 (więc /32
  nigdy się nie przypina); inaczej jedno zapytanie ARP o adres, 500 ms czekania, a gdy ARP dostał odpowiedź →
  0x1633. Każdy błąd powoduje niepowodzenie przypięcia.
- **Kolejne adresy zapasowe:** następny adres to `(ip & maska) | ((ip + 1) & ~maska)`, czyli część hosta + 1
  z zawijaniem wewnątrz sieci, zapisywany z powrotem jako adres zapasowy. Łącznie 256 adresów, podany jako
  pierwszy. Przy masce 255.255.255.255 i nieparzystym adresie pętla wewnętrzna nigdy się nie kończy.
- **Klient DHCP:** ponawia DISCOVER po 4 s, podwajając czas do 64 s (±1 s losowo), i zgłasza błąd dopiero ze
  swojego stanu 8 po kroku 64 s. Kiedy ten stan jest osiągany, nie wiadomo (hipoteza: żądanie znanego adresu).
- Żadna z tych trzech operacji nie zapisuje parametrów trwałych (F-102). Dodanie i usunięcie serwera DNS zawodzi
  tylko przed inicjalizacją interfejsu.
- **Odświeżenie konfiguracji:** CLU wysyła zapytanie o wersje modułów TF-Bus, ustawia żądanie CONFIG.JSON
  i czeka 1500 ms w zadaniu odbioru UDP. Potem czyta swój adres i wysyła odpowiedź. CONFIG.JSON powstaje 1 s po
  żądaniu w pętli systemowej (F-102).

#### F-104: ścieżki w telnet 24 i pliki

- Nazwa urządzenia w ścieżce to ciąg znaków drukowalnych bez spacji zakończony `:`, po którym idzie `\` albo
  `/` (`m:\X`). Samo `m:` albo `m:X` nie nazywa urządzenia: używane jest urządzenie bieżące, a cały tekst jest
  ścieżką. Nazwy urządzeń są porównywane z rozróżnieniem wielkości liter.
- Ścieżka bez separatora na początku zaczyna się po katalogu bieżącym. Puste nazwy są pomijane. Nazwa
  zaczynająca się od `..` usuwa ostatnią część i zawodzi w katalogu głównym (błąd 12). Każda inna nazwa
  zaczynająca się od `.` jest pomijana. `cd` sprawdza, czy katalog istnieje, i zapamiętuje ścieżkę tak, jak
  została wpisana.
- System plików odrzuca wszystko do pierwszego `:`. `dir` listuje bieżący system plików po przejściu do
  katalogu bieżącego (`Error, directory does not exist.`). Ścieżki przyjmują `\` i `/`. Nowy katalog dostaje
  najpierw wpisy `.` i `..`. `dir` drukuje `D` / `d` dla katalogu.
- Usuwanie pliku odmawia dla atrybutów 0x19 (tylko do odczytu, wolumin, katalog). Usuwanie katalogu odmawia
  dla katalogu bieżącego systemu plików; `rmdir` ustawia go najpierw na katalog bieżący powłoki.
- Otwarcie pliku idzie przez urządzenie, którego nazwa jest przedrostkiem tekstu (z rozróżnieniem wielkości
  liter), więc `hexdump` wymaga `a:` albo `m:`, a system plików bierze resztę po swoim katalogu bieżącym.
- Przesunięcie pozycji w pliku zawodzi tylko przed początkiem. Pozycja za końcem wraca na koniec i ustawia
  EOF. Odczyt ustawia EOF tylko przy krótkim odczycie, więc `read` drukuje EOF ostatniego `fgetc` jako bajt
  0xFF, gdy plik kończy się przed zadaną liczbą bajtów (albo liczba to 0).
- `mem` otwiera `a:\test` w trybie `"w"` (powstaje pusty plik).
- Moduły TF-Bus, ich elementy i czujniki 1-Wire biorą pierwsze wolne miejsce i są tworzone tylko przez
  konstruktory obiektów Lua, więc indeks w `lsmod` to kolejność tworzenia obiektów w `om.lua`.
- `testcr` nie wywołuje szyfru: „odszyfrowany” bufor to niezainicjowana pamięć sterty.
- `setsn` kopiuje hasło CLU spod adresu równego drugiemu znakowi hex tekstu klucza (błąd wskaźnika w CLU).
- Zapis TFTP trafia do bufora RAM o rozmiarze 5 MB pod nazwą pliku; odczyt otwiera plik o podanej nazwie.

#### F-105: telnet 24, polecenia zmieniające stan

- **`ren`:** obie ścieżki są rozbierane (brak katalogu → 0x3003). Nazwa zaczynająca się od `.` → 0x3057, nowa
  nazwa istnieje → 0x3050, starej nie ma → 0x3002, wpis woluminu → 0x301d. Ten sam katalog nadrzędny → zwykła
  zmiana nazwy. Inny katalog nadrzędny → nazwy muszą być równe (porównanie wpisanego tekstu z rozróżnieniem
  wielkości liter), inaczej **0x3098**; wpis tylko do odczytu → 0x3005; potem wpis jest przenoszony.
- **Wyszukiwanie plików:** pusta nazwa → 0x3057 (`dir m:` nie drukuje nic). Część ścieżki przed jednym końcowym
  separatorem jest brana jako nazwa, a tekst wyszukiwania po nim jest pusty, więc porównywany jest tylko klucz
  8.3 (8+3 bajty, `*` → `?`, `.` albo koniec → spacja, a..z na wielkie litery). Pusta nazwa to 11 spacji i nie
  pasuje do niczego.
- **Wyszukiwanie katalogu:** w katalogu głównym `.` zwraca katalog główny i ignoruje resztę ścieżki, `..`
  zawodzi. Niżej `.` i `..` to prawdziwe wpisy, a każda inna nazwa musi być katalogiem.
- **Zapis TFTP:** przy żądaniu zapisu CLU zapamiętuje tylko nazwę i bufor 5 MB. Po ostatnim pakiecie DATA
  (< 512 B) plik jest otwierany, zapisywany i zamykany. Nieudane otwarcie albo krótki zapis daje błąd TFTP
  zamiast ostatniego ACK i zamyka transakcję.
- **`tfbus_ver`:** GET_VER (0xF9) idzie do włączonych modułów TF-Bus 2.0 (klasa modułu 9 albo typ 2 z klasą
  ≥ 10) albo do SmartPanelu (klasa 3) z firmware 5..8, nigdy do klasy 9. Odpowiedź drukuje
  `Module: %d, Version v%d.%d.%d\n` z zadania TF-Bus, a `Module: %d, in Bootloader\n` dla modułów
  w bootloaderze.
- Adres lokalny modułu to indeks w puli + 1. `force_ask` i `reset_tfbus` przekazują `(uint8)` podanej liczby
  (255 = rozgłoszenie) do żądań FORCE_GET_STATUS (0x0B) i RESET (0x07).
- **`update`:** CLU otwiera `a:\\TFBUS_UPDATE.FW` i czyta 46 bajtów ASCII hex (klasa, typ, hw po 2 znaki,
  długość 8, MD5 32 od pozycji 14) oraz liczy MD5 reszty. Poprawny plik uruchamia tryb 4 zadania TF-Bus:
  ustawienie trybu boot, 1 s, start, 1 s, kasowanie, 2 s, jedna linia `%x - %x - %x - %x\n` z pierwszych
  4 bajtów na każdy zapis 16 bajtów, skok ×2 i restart systemu. Samo polecenie nic nie drukuje.
- **`msg_debug`:** dla ramek odebranych `MSG rcv <- \n` `%s \n` `-------\n` (bufor odszyfrowany), dla
  wysłanych `MSG send -> \n` ….
- **`sendto`:** `Sending to %s [%ld.%ld.%ld.%ld]:\n`, przydział bufora i gniazda
  (`Error, unable to allocate resources for this command`), przypięcie do portu 0
  (`Error, unable to bind socket`), `\n`, dla każdego datagramu `Sending  packet # %d\r` i wysyłka na
  `(uint16)port`, `\n`. Bajt i ładunku = i & 0xff. Domyślnie 64 B × 1.
- **`mount`:** tworzenie dysku RAM odpowiada „prawda”, gdy istnieje dysk, którego identyfikatory zaczynają się
  od podanych nazw (porównanie na długości podanej nazwy) → `created`.
- **`boot`:** zapisuje tryb startu `telnet; tftps;` i drukuje `CPU goes to Boot after reset.` (`Error!` przy
  błędzie zapisu).
- **`gen_cert`:** usuwa pliki klucza, CSR, certyfikatu głównego i certyfikatu z `a:`, generuje klucz EC i CSR;
  `OK` albo `Fault during generation`.
- **`stat_debug`** (5.15.24): `on`/`off` ustawiają flagę pomiarów. Zadanie pomiarowe drukuje co 900 s
  (wyrównane do RTC) i tylko przy włączonej drugiej fladze, ustawianej z funkcji Lua, `MeasTs %d\n` oraz dla
  każdego rekordu Statistics `EP: %s - %d - %d - %d` + ` - %f\n` / ` - %d\n` / `\n`.

---

## 4. Decyzje architektoniczne

**D-01. Tożsamość: `CLU_ZWAVE_2`, `fwType 3`, `fwApiVer 0x203`, `hwType 0x13`, `hwVer 1`.**
To ten sam typ i wersja co główne CLU (F-01): OM obsługuje go w pełni standardowym plikiem XML, a analizowany
firmware jest firmware tego typu. `FirmwareVersion` (cecha 17, `get(17)`) oraz `fwVer` w `config.json`
i `diagnostic_pack.json` to jedna stała `grenton::clu_version::kFirmware` (`lib/clu/clu_engine_core/src/clu_version.h`) w postaci CLU, `05.15.24-2635` (ze zerem z przodu),
a nie wersja openClu. Powód (P-20): przed wysyłką konfiguracji OM czyta `get(17)` i odrzuca wersję z samych liczb
mniejszą niż `4.05.30`, a widok firmware i diagnostyki pokazują ją wprost. Skutek: OM proponuje aktualizację do
nowszej wersji z katalogu. openClu ignoruje ramki aktualizacji (D-11), a strona WWW to opisuje. Wersję openClu
pokazują strona WWW, `/api/status` i dziennik.

Druga tożsamość to `CLU_GATE_MODBUS` fv578 (fwType 1, fwApiVer 0x578, hwType 0x12, hwVer 2, firmware
`1.4.1-2334`). Wybiera ją ustawienie `clu_identity` = `gate-modbus` (wymaga restartu). W tym trybie openClu
rejestruje tylko klasy bramki (obiekt CLU GATE, Timer v2, obiekty Modbus), nie uruchamia listy modułów ani
kanałów Modbus. Opis: wewnętrzna specyfikacja GATE MODBUS (poza kopią publiczną), odstępstwa A-64–A-66.

Każda tożsamość ma własne woluminy, tak jak każde prawdziwe urządzenie ma własny system plików. Bieżące `a:`
i `m:` (z etykietami `format`) należą do tożsamości zapisanej w `/volumes_owner`. Przy starcie z drugą
tożsamością są przenoszone do `/identity/<nazwa>/`, a woluminy tej tożsamości wracają
(`lib/clu/clu_volume_owner`).

Klasa 203 `ModbusRTU` jest rejestrowana w trybie GATE (`lib/clu/gate_objects/src/modbus_rtu/`). Jej transakcje
idą na pierwszą włączoną magistralę RS485, po jednej naraz, a `ModbusMasterFrameSpace` obiektu GATE dodaje
znaki ciszy po każdej ramce. Obiekt z liczbą zmiennoprzecinkową 16- albo 48-bitową uruchamia po wczytaniu tryb
awaryjny, tak jak w bramce.

Z-Wave: lista pusta, bez obiektów tej magistrali (D-22). 1-Wire: czujniki `ONEW_SENSOR` na module-hubie (D-22).

**D-02. Lua 5.3.6 wbudowane.** Oficjalne źródła w `lib/vendor/lua/` bez modyfikacji; liczby `double`;
`lua_Integer` ma 64 bity (P-10: `math.maxinteger` = 9223372036854775807). Alokator w PSRAM z limitem
`cfg::kGrentonLuaHeapMaxBytes`. Biblioteki: `base`, `coroutine`, `table`, `string`, `math`, `utf8`; bez `io`,
`debug` i `os`, jak w CLU 5.15.24. `log` jest tablicą `_G`; `SYSTEM`, `OBJECT`, `log` i `global` trafiają do
`package.loaded` w kolejności CLU. `loadfile` i `dofile` czytają woluminy CLU tak jak w CLU. Błędy Lua to
`longjmp`: w funkcji C w chwili `lua_error` albo `luaL_*check*` nie może żyć żaden obiekt RAII. Kolejność jest
więc taka: sprawdzenie argumentów, potem blokady, a błąd po ich zwolnieniu.

**D-03. Jedno zadanie `clu` (priorytet 2; rdzeń 0 na płytce z ekranem, rdzeń 1 bez ekranu).** UDP 1234,
TFTP 69 i port klienta zdalnego są nieblokujące i obsługiwane w jednej pętli `select()`. Gniazdo UDP ma
`SO_BROADCAST` (F-09b). Lua działa wyłącznie w tym zadaniu. Na płytce z ekranem rdzeń 1 zajmują ekran RGB
i zadanie `ui`. Priorytet jest niższy niż `net` i `httpd`.

**D-04. Pętla `SYSTEM.Loop` i oddawanie sterowania.** openClu sam uruchamia `a:\MAIN.LUA`, tak jak CLU: plik
jest zadaniem głównym, jego `require "user"` i `require "om"` wczytują pliki projektu, a `SYSTEM.Init()`
uruchamia CLU. `checkAlive` pochodzi z `main.lua`. `coroutine.isyieldable()` i `coroutine.running()` odpowiadają
dla zadania głównego to, co odpowiada główny wątek CLU. Zdarzenia wszystkich obiektów idą przez jedną kolejkę
FIFO, opróżnianą po każdym wywołaniu Lua, kroku odpytywania i takcie 100 ms. Zasady:

- funkcja C, która może czekać (`SYSTEM.Loop`, `SYSTEM.Wait`, wywołanie zdalne), sprawdza `lua_isyieldable`
  i zachowuje się jak CLU, gdy nie może oddać sterowania (F-33, F-43);
- `SYSTEM.Loop` w korutynie `main.lua` wykonuje jeden obieg z F-40 i oddaje sterowanie zadaniu (`lua_yield` ze
  znacznikiem „Loop”); poza nią wykonuje jeden obieg bez oddania;
- `SYSTEM.Wait` poza korutyną blokuje jak w CLU, najwyżej przez `cfg::kGrentonWaitNoYieldMaxMs` (30 000 ms,
  D-30); zadanie śpi w krokach po 100 ms i przed każdym karmi watchdog; dłuższe żądanie jest obcinane
  i zgłaszane w statusie;
- zadanie rozróżnia przyczynę oddania sterowania (Loop, oczekiwanie na odpowiedź, Wait) i wznawia korutynę
  dopiero, gdy jej warunek jest spełniony;
- najwyższy poziom plików ładowanych przez `require` nie może oddać sterowania (Lua 5.3); dotyczy to tylko
  tworzenia obiektów, `add_event` i rejestracji Storage (F-36), które nie czekają.

**D-05. Pliki: LittleFS w partycji `storage`, woluminy `a:` (skrypty, konfiguracja) i `m:` (diagnostyka,
F-09).** Nazwy wielkimi literami, wyszukiwanie bez rozróżniania wielkości liter, `require` przez własny
`package.searchers`. Bajty bez konwersji (F-19, P-08). Zapis atomowy: `.tmp`, potem `rename`. Lua jest
przeładowywane po `req_reset` i przy starcie.

**D-06. Adres IP nadaje OM.** `req_set_clu_ip` (F-68); maska z dzierżawy DHCP, brama z ramki albo dzierżawy.
openClu nie ma adresu domyślnego, więc przy nieudanym zapisie albo odrzuceniu adresu odpowiada swoim bieżącym
adresem (a gdy nie ma żadnego adresu, nie odpowiada). openClu nie zmienia adresu przy discovery ani
`refresh_modules` (F-14, F-09b). Adres z `OBJECT:new(0, ip, …)` jest porównywany; różnica jest zgłaszana, ale
nie stosowana.

Tryb adresu (`ip_mode`) ma dwie wartości, na stronie WWW i na ekranie „CLU (adres z Object Managera)”
i „Stały”:

- `static` – adres wpisany na stronie WWW; na `req_set_clu_ip` openClu odpowiada bieżącym adresem (A-25);
- `clu` – DHCP, dopóki OM nie nada adresu przez `req_set_clu_ip`; od tej chwili openClu trzyma ten adres,
  także po restarcie. To wartość domyślna. Adres z OM jest czyszczony (powrót do DHCP) przy zmianie sieci
  Wi-Fi, przy zapomnieniu projektu (`POST /api/clu/forget`) i przy kasowaniu ustawień. Wybranie tego trybu na
  ekranie serwisowym też go czyści.

Przełącznik trybu jest też na ekranie serwisowym. To ratunek na sytuację, gdy OM nada adres, pod którym openClu
jest nieosiągalny. Zmiana trybu wymaga potwierdzenia.

**D-07. Zasilanie.** Bit `power::kInhibitGrenton` należy do maski `kInhibitDeepSleepOnly` (F-52; test
`test_power_policy`) i jest ustawiany przez `power_manager::set_grenton_inhibit(bool)`. Wygaszanie ekranu
działa, głęboki sen nie.

**D-08. Odczyt i wysyłka jak w CLU.** Wejście stosuje reguły napisów C z CLU 5.15.24: ramka jest odszyfrowywana
do bufora o długości `len + 55` bajtów dopełnionego zerami i czytana do pierwszego NUL (przy złym dopełnieniu
zostają odszyfrowane bajty). Nic nie jest obcinane (`\r\n` i `;` zostają w treści `req:`), sesje to `%8x`
z pola 3, a ramki sterujące przyjmują dowolny przyrostek. Wyjście: F-16.

**D-09. Bez trybu jawnego** (F-11, `cipher=true`). P-02 sprawdza, czy OM go wysyła.

**D-10. Ochrona przed skryptem – dwa limity.**

- *Praca.* Hak licznika instrukcji przerywa korutynę, która pracuje dłużej niż `cfg::kGrentonLuaSliceMs`
  (10 000 ms, D-31) bez oddania sterowania; błąd trafia do dziennika i statusu. Hak karmi watchdog zadania
  i wstrzymuje je na jeden takt co `cfg::kGrentonLuaPaceMs` (100 ms, D-31). Limit dotyczy każdego wznowienia:
  `req:`, zdarzeń, OnInit i korutyn wznawianych po `SYSTEM.Wait`; wewnątrz `eval` albo wczytywania obowiązuje
  limit zewnętrzny. CLU takiego limitu nie ma.
- *Wczytywanie* (`require "user"`, `require "om"`, `OnInit`). Kompilacja ponad 200 KB kodu i ok. 1800 wywołań
  `set` nie dzieli się na odcinki (D-04). Hak w tej fazie karmi watchdog (`supervisor::feed()`,
  `mark(Stage::GrentonLuaLoad)`) i przerywa wczytywanie po `cfg::kGrentonLuaLoadMaxMs` (5000 ms, D-31). Sen
  `SYSTEM.Wait` poza korutyną nie liczy się do budżetu wczytywania, odcinka pracy ani budżetu `req:`. Po
  przerwaniu: stan „błąd wczytywania”, openClu działa bez Lua.
- Budżet wczytywania obejmuje też pierwsze uruchomienie skryptu awaryjnego (EMERGNCY.LUA); CLU nie ma tam
  limitu (odstępstwo A-78).
- Brak pamięci Lua jest błędem Lua, a nie awarią urządzenia.

**D-11. Polecenia nieobsługiwane** (6.4): wpis `LOGW` (raz na typ i nadawcę na minutę), bez odpowiedzi.

**D-12. Klucze i Secret Key.**

- Stałe fabryczne `SECRET_GRENTON_FACTORY_KEY/_IV/_MIX` są w `src/app/grenton_secrets.h` (plik jest
  w repozytorium). Pochodzą z `node tools/grenton-sim/extract-constants.js <jar OM>` (F-07). Bez nich
  integracja jest wyłączona, a `/health/ready` zwraca `degraded`.
- Klucz i IV projektu są w NVS, w przestrzeni `clu_keys`, zapisywane przy `req_start_ftp`. Przy starcie: klucz
  jest → faza projektu, klucza nie ma → faza fabryczna. Klucz nigdy nie trafia do API, kopii ustawień ani
  dziennika.
- Secret Key (F-06): ustawienie `clu_pass`, dokładnie 8 znaków ASCII 0x21–0x7E, wymagane do włączenia.
  Klucz generowany albo wyprowadzany przez openClu (od 2.0.0) to 8 znaków hex 0–9 A–F; zapisany klucz
  zostaje bez zmian. openClu
  nie używa domyślnego `%08X` z numeru seryjnego. W API jest flaga `clu_pass_set`; sam klucz dostaje tylko
  zalogowany `GET /api/config`; w kopii ustawień jest traktowany jak inne sekrety. Ekran stanu pokazuje go
  tylko w fazie fabrycznej, jako „etykietę”.

**D-13. Faza fabryczna tylko przyjmuje do projektu:** discovery, `set_clu_ip`, `set_key`. Reszta działa dopiero
w fazie projektu (F-13a: CLU w fazie fabrycznej wykonuje Lua każdemu, kto ma stałe OM).

**D-14. Wycofana.** openClu trzyma jeden bieżący klucz i jeden bieżący IV, tak jak CLU (F-13a, 6.1). Osobnej
pary kluczy projektu i sesji przyjęcia nie ma.

**D-15. Wtyczki zamiast stałego zestawu obiektów** (rozdz. 8): moduły z katalogu OM (F-04, F-37) i klasy
obiektów. Bez żadnych zmian w OM.

**D-16. Indeksy, typy i zakresy z XML OM.** `tools/grenton-sim/xml2tables.js` generuje nagłówki
w `lib/clu/clu_xml_tables/src/` z nazwą pliku i wersją OM; elementy w komentarzach XML są pomijane. Wyjątek:
klasy bez XML (Storage, F-46) mają tabele odtworzone z firmware CLU, z testem natywnym. Żaden indeks nie jest
wpisany z pamięci.

**D-17. Semantyka obiektów symulowanych** (czasy zdarzeń DIN, wyłączenia czasowe DOUT, liczniki) jest definicją
openClu według `<hint lang="pl">` z XML, sprawdzaną odczytami prawdziwych modułów instalacji (P-19), opisaną
i pokrytą testami natywnymi.

**D-18. Obiekt bez wtyczki to zaślepka, nie `nil`.** `om.lua` woła metody obiektów od razu przy wczytywaniu
(F-36), więc `nil` przerwałby `require "om"` i openClu nigdy nie byłby gotowy. Dla klasy bez wtyczki openClu
tworzy obiekt-zaślepkę (`userdata`): `get/set/execute` zwracają `nil`, `add_event` przyjmuje funkcję i jej nie
wywołuje. Każde użycie jest liczone, a status pokazuje „brak wtyczki: klasa N (nazwa z XML), obiekt X, użycia”.
Moduł spoza listy modułów openClu nie jest zaślepką, tylko pełnym obiektem, tak jak w CLU (F-91, D-28). `nil`
jest zwracane tylko dla numeru klasy, którego nie zna też CLU (F-41).

**D-19. Narzędzia w Node.js** (`tools/grenton-sim/`, Node.js 24+, tylko moduły wbudowane): ekstraktor stałych,
`xml2tables`, symulator urządzenia (OM łączy się z nim bezpośrednio), sonda odczytów, symulator OM, wektory
testowe na syntetycznych kluczach.

**D-20. Wycofana.** Dotyczyła wiązania widżetów ekranu z obiektami wtyczek, cechami użytkownika i obiektami
innych CLU bez własnego XML (etap 3, rozdz. 9).

**D-21. Pomiary bez wpływu na działającą instalację.** Każde rozgłoszone discovery „ogłusza” CLU w sieci
(F-13a). Dlatego pomiary z OM i `device-sim` robi się w odizolowanej sieci (osobny router albo punkt dostępowy
bez urządzeń Grentona, OM na laptopie podłączonym tylko do niej). `om-sim` wysyła discovery na adres
testowanego urządzenia, nigdy rozgłoszeniem. `probe` na działającej instalacji pracuje bez discovery.

**D-22. Tylko moduły TF-Bus, żadnych obiektów Z-Wave.** openClu nie dostaje obiektów Z-Wave: ta lista zostaje
pusta, a metody włączania i wyłączania Z-Wave na obiekcie CLU nie są zaimplementowane. 1-Wire: czujniki
temperatury `ONEW_SENSOR` jak w CLU, na module-hubie TF-Bus (`ANALOG_DIN` albo `DIGITAL_INPUT_MINI_FM`),
z wartościami z wtyczek (1-Wire na pinie ESP32, MQTT). Jednostką dodawaną do instalacji jest moduł TF-Bus
z katalogu OM (rozdz. 8), z własnym numerem seryjnym.

Na stronie WWW użytkownik dodaje taki moduł: wybiera typ z katalogu i numer seryjny (unikalny, różny od numeru
openClu, 8.3). Pod elementy modułu (wejścia i wyjścia z XML) podpina źródło albo cel na openClu: pin układu,
komunikat MQTT albo inny mechanizm. Moduł w Object Managerze nadal wygląda jak moduł TF-Bus. MQTT nie jest tu
chmurą Grentona, tylko jednym z rodzajów źródła (8.2).

**D-23. Strefa czasowa i NTP wspólne z Object Managerem.** Cechy CLU 22 `NTPServer` i 23 `TimeZone` są tymi
samymi ustawieniami co `ntp_server` i `time_zone` w NVS. Ustawia je OM przy wczytaniu skryptów (`OnInit`
w `om.lua` ustawia cechy). Strona WWW ich nie pokazuje; API `/api/config` nadal je przyjmuje. Zachowanie jak w CLU: numer strefy spoza tablicy – zapis bez zmian, wynik `nil`. Bufor
`NTPServer` w CLU ma 100 bajtów: tekst o długości 100 znaków i więcej jest odrzucany, a taki zapis nie zwraca
żadnej wartości (nawet `nil`); limit w openClu to 99 znaków. Lista 28 stref z opisu klasy CLU w OM zastępuje
dowolną regułę POSIX. Reguły POSIX dobrano z bazy IANA, bo treści tablicy stref CLU nie znamy; to
hipoteza, różnice są możliwe np. dla stref, które zmieniły zasady czasu letniego. Tabela:
`platform/lib/core/time_zones`, [api.md](api.md).

**D-24. Telnet i dziennik CLU.**

- Port 23 (strumień logu, F-57–F-67, F-85–F-88) i port 24 (konsola serwisowa: logowanie i polecenia,
  F-95–F-105) działają w zadaniu `clu`, obok UDP 1234 i TFTP 69. Różnice względem CLU są
  w [odstepstwa.md](odstepstwa.md).
- Na porcie 23 jest jeden klient naraz. openClu wysyła oferty opcji i stosuje reguły NVT tak jak CLU.
- Plik dziennika: `/a/LOG.TXT` w LittleFS (wolumin `a:`, wielkie litery jak przy TFTP).
- Dziennik działa tylko wtedy, gdy przy tworzeniu obiektu CLU istnieje `a:\LOGS.ON`. `AddToLog` dopisuje wtedy
  tekst i CRLF; bez tego pliku drukuje na konsoli `Log PRINT ONLY: [tekst]`. `ClearLog` otwiera plik ponownie
  w trybie dopisywania, więc treść zostaje. Cecha `Log` ma wartość `true` albo `nil` według tej flagi. openClu
  nie ma własnego limitu rozmiaru pliku; zapis ponad limity magazynu plików przepada bez komunikatu.

**D-25. Montowanie LittleFS.**

- Usługa `platform/src/core/fs/` montuje LittleFS z partycji `storage` raz, w `setup()`, przed startem zadań
  `clu` i `cluplug`. Magazyn plików CLU sprawdza `core_fs::is_mounted()` i sam nie montuje.
- System plików jest zamontowany w VFS pod `/fs`. Katalogi `/a` i `/m` (woluminy `a:` i `m:`, D-05), pliki
  `/devices.json` i `/user-storage.txt` oraz katalog `/plugins` (konfiguracja wtyczek, np.
  `/plugins/board.json`) leżą w katalogu głównym systemu plików, czyli w VFS to `/fs/a`, `/fs/plugins` itd.
- Gdy montowanie się nie uda, partycja jest formatowana i montowana ponownie. Formatowanie kasuje skrypty
  z woluminów `a:` i `m:`, `devices.json`, `user-storage.txt`, dziennik CLU i `/plugins/`. Klucz projektu jest
  w NVS i zostaje. Formatowanie jest błędem w dzienniku i nieprawidłowością na stronie Przegląd (pole
  `fs_formatted` sekcji `clu`, [api.md](api.md)).

**D-28. Środowisko Lua dokładnie jak w CLU.** openClu stosuje F-90 i F-91 bez własnych wariantów: zmienna
globalna `ff` = 255; `OBJECT.get/set/execute/add_event` działają także przez tablicę `OBJECT`; `OBJECT.equal`
i `obj:equal` mają błąd CLU (zawsze `true`); 16 wektorów zdarzeń na obiekt, wektor ≥ 16 (młodszy bajt liczby)
→ `nil`, argument niebędący funkcją → `nil` bez błędu. Obiekt modułu, którego nie ma na liście modułów openClu,
powstaje dokładnie tak, jak CLU tworzy obiekt modułu nieobecnego na magistrali: pełny obiekt z `Connected` =
`false`, a `nil` tylko wtedy, gdy pula CLU dla jego typu sprzętu jest pełna. W openClu „odpowiadają” moduły
z listy modułów, więc ich `Connected` to `true`. Moduły spoza listy są liczone na stronie Przegląd („moduły spoza
listy N”).

**D-29. `require` na woluminach openClu.** Moduły są szukane wśród plików `a:`, a potem `m:`, tak jak
wyszukiwarka Lua w CLU szuka na `a:` (F-90). `package.path` to ścieżka CLU z `m:\?.lua;m:\?/init.lua` po
wpisach `a:`, więc komunikat o nieznalezionym module ma o dwie linie `no file` więcej niż w CLU. Nazwy plików
odpowiadają magazynowi tak, jak trzyma je TFTP (wielkie litery, jeden katalog na wolumin); nazwa z katalogiem
nigdy nie pasuje. `package.cpath` jest takie jak w CLU.

**D-30. `SYSTEM.Wait` poza korutyną do 30 s.** Blokuje najwyżej `cfg::kGrentonWaitNoYieldMaxMs` = 30 000 ms;
zadanie śpi w krokach po 100 ms i przed każdym woła `supervisor::feed()`. Limity watchdoga się nie zmieniają.
Sen przesuwa biegnące limity (budżet wczytywania, odcinek pracy, budżet `req:`).

**D-31. Limity czasu skryptu.** Odcinek pracy korutyny 10 000 ms, budżet wczytywania skryptów 5000 ms. Hak Lua
woła zadanie mniej więcej co `cfg::kGrentonLuaPaceMs` (100 ms) czasu pracy: `supervisor::feed()` dla zadania
`clu` i `vTaskDelay(1)`, więc 10-sekundowy watchdog zadania i zadanie bezczynności rdzenia nigdy nie są
zagłodzone. Pamięć Lua (2 MB), czas korutyny i czas wczytywania liczą się jako pełna zgodność.

**D-32. Wyjście binarne MQTT jako wartość logiczna JSON.** Wyjście ze ścieżką pola JSON publikuje wartość
binarną jako JSON `true`/`false` ([clu-plugins.md](clu-plugins.md)).

**D-33. Czujnik 1-Wire z MQTT bez numeru ROM.** Wejście MQTT powiązane jako czujnik 1-Wire nie dostaje żadnego
numeru wyprowadzonego automatycznie, gdy jego temat albo pole nie kończy się numerem ROM: „Podepnij” pyta
o ROM (ze sprawdzeniem CRC) albo numer seryjny ([clu-plugins.md](clu-plugins.md)).

**D-34. Wstrzymanie powiązanego wejścia MQTT to utrata czujnika.** Wstrzymanie wejścia MQTT powiązanego
z czujnikiem 1-Wire zgłasza raz OnDisconnect i ustawia Status 0, tak jak czujnik, który przestał odpowiadać na
magistrali. Pierwszy poprawny komunikat po wznowieniu łączy go ponownie.

**D-35. Zastąpiona przez D-41.** Dotyczyła domyślnego czasu „brak danych” wejścia temperatury MQTT (240 s).

**D-36. `Inertion` filtruje wejścia DIN.** Piny powiązane z DIN są próbkowane w rytmie modułu i filtrowane tak
jak w IO_MODULE_DIN_8 2.0.2 i DIGITAL_IN_FM 1.1.4 (`lib/modules/din_module_filter`, F-92). Wejścia MQTT nie są
filtrowane (A-41). Okna, których moduł nie potrafi zastosować: A-42 i I-12.

**D-37. `StatisticState` i `Load` (DIN, DOUT) są zgodne jako wartości zapamiętane.** Statystyki idą do chmury
Grentona, która jest poza zakresem.

**D-38. Każdy moduł raportuje 24 V.** Jedna stała 24,0 V dla każdego typu modułu, w JSON diagnostyki
(`voltage`) i jako `PowerSupplyVoltage->Value`. Liczy się jako zgodność.

**D-39. Nieudane wczytanie skryptu jak w CLU** (F-93). Wczytanie, które zawiedzie w czasie krótszym niż 5 s,
gdy istnieje `a:\MAIN.LUA`, zmienia jego nazwę na `a:\BAD_M.LUA` (stary jest najpierw usuwany) i restartuje
płytkę przez supervisora (przyczyna restartu `lua_script`). Start z `BAD_M.LUA` i bez `MAIN.LUA` idzie prosto
do trybu awaryjnego i zostaje w nim, aż przyjdzie nowy `MAIN.LUA` (wgranie, potem przeładowanie albo reset).
`a:\MAIN.LUA` jest wykonywany tak jak w CLU. Start bez `MAIN.LUA` (także świeży openClu przed pierwszym
wgraniem z OM) idzie do trybu awaryjnego. Szybkie zakończenie działającego zadania głównego liczy się jak
szybkie niepowodzenie wczytania. Pierwsze `SYSTEM.Init` bez `a:\CONFIG.TXT`, gdy `MAIN.LUA` istnieje, zmienia
jego nazwę i restartuje, tak jak CLU. Nieudana zmiana nazwy daje tryb awaryjny bez restartu (bez pętli).
Wczytanie, które zawiedzie po 5 s albo później (budżet wczytywania, D-31), daje tryb awaryjny bez restartu. To
samo dotyczy tożsamości GATE MODBUS: firmware bramki nie znamy, ale instrukcja mówi, że bramka bez konfiguracji
jest w trybie awaryjnym. openClu przechodzi w ten tryb dla każdej tożsamości, a `/api/status` pokazuje wtedy
`lua_loaded` = true (wczytany jest skrypt awaryjny) i `lua_emergency` = true.

**D-40. `a:\WATCHDOG.LOG` jak w CLU.** Po restarcie spowodowanym przez watchdog zadania linia z F-94 jest
dopisywana raz przez magazyn plików. Supervisor trzyma w pamięci RTC uchwyt zadania (`[%p]`), czas przerwania
watchdoga i ostatnią próbkę zegara. Przerwanie watchdoga zapamiętuje nazwę pierwszego zadania, które zgłasza
watchdog ESP-IDF. Linia podaje nazwę zadania ESP-IDF (`Lua_Task` dla zadania `clu`, A-11), zadanie
bezczynności z jego wskaźnikiem, a strażnika żądania HTTP z jego nazwą i wskaźnikiem zadania, które go
utworzyło. Gdy zegar był ustawiony przed wygaśnięciem, linia ma lokalny czas wygaśnięcia i jest zapisywana po
ustawieniu zegara w nowym uruchomieniu. Gdy zegar nigdy nie był ustawiony, jest zapisywana od razu z czasem od
startu liczonym od 1970-01-01. Plik podlega limitom magazynu (512 KB na plik, 2 MB łącznie); linia, która się
nie mieści, jest odrzucana i logowana.

**D-41. Kanały MQTT: jeden QoS, bez retain, jeden czas „brak danych”.** Każdy kanał subskrybuje i publikuje
z QoS 0, wyjście nigdy nie ustawia retain, a czas „brak danych” to jedna wartość ustawień MQTT,
`mqtt_timeout_s` (domyślnie 240 s, 0 = nigdy, najwyżej 86400), dla każdego wejścia, także powiązanego
z czujnikiem 1-Wire. Pól `qos`, `retain` i `timeout_s` w kanale nie ma: starszy plik kanałów nadal się wczytuje
(pola są ignorowane), a następny zapis je usuwa.

**D-42. Wtyczka magistrali 1-Wire: cykl 60 s, średnia z 3 odczytów.** Cykl odczytu co 60 s. Czujnik jest
uznawany za zgubiony po 3 nieudanych cyklach z rzędu (180 s). Jedno ponowienie na odczyt pamięci czujnika.
Wartość przekazywana do obiektu czujnika to średnia z ostatnich 3 poprawnych odczytów: pierwszy odczyt po
starcie albo po utracie sam, potem średnia z dostępnych; utrata je czyści.

**D-43. `a:\ERROR_LUA.TXT` usuwany po dobrym starcie jak w CLU** (F-99). openClu usuwa plik, gdy wczytanie
skryptu kończy się bez trybu awaryjnego (openClu przeładowuje tam, gdzie CLU się restartuje, więc każde
wczytanie liczy się jako start). Wczytanie, które zawiedzie 1000 ms albo później po swoim starcie, najpierw
usuwa starą historię (sprawdzenie CLU po 1 s nie widzi jeszcze trybu awaryjnego), potem zapisuje swój błąd.
Wcześniejsze niepowodzenie zachowuje historię.

**D-44. Raport klienta ponad limit openClu (16 KB).** `clientRegister` zgłasza błąd Lua, a zmieniony raport
w odpytywaniu nie jest wysyłany; oba przypadki liczy `client_reports_dropped`.

**D-45. Datagramy dłuższe niż ramka Wi-Fi: odłożone.** Firmware używa własnego pakietu SDK z 48 gniazdami lwIP;
sama kwestia długich datagramów pozostaje otwarta.

**D-46. Za długi temat MQTT.** Komunikat brzmi „temat za długi (max N znaków)”, choć limit liczy bajty.

**D-47. Czcionki OLED w wysokiej rozdzielczości i tła skórek w partycji `assets`.** SDK w konfiguracji
„high_perf” kopiuje całą sekcję `.flash.rodata` do PSRAM. Czcionki w wysokiej rozdzielczości (558 524 B)
i pliki JPEG skórek (503 719 B) są więc poza nią, jako wpisy obrazu zasobów `assets.bin` z zestawu kompilacji
(`scripts/build/build_assets.py` z `assets/gen/`, generowane przez `scripts/gen/smartpanel_oled_fonts.py`
i `scripts/gen/smartpanel_skins.py`). Obraz ma nagłówek ze znacznikiem `PGAS`, wersją formatu 1 i tabelą wpisów
(nazwa, przesunięcie, rozmiar, CRC32). Firmware mapuje partycję raz przy starcie (`esp_partition_mmap`; dane
zostają we flash i są czytane przez pamięć podręczną), sprawdza znacznik, wersję, tabelę i CRC każdego wpisu
(`lib/assets/asset_image`) i pokazuje wynik na stronie Przegląd i na stronie Pamięć. Bez poprawnego obrazu
openClu działa: tekst OLED używa czcionki w niskiej rozdzielczości powiększonej 3×, a skórki mają jednolity
kolor. Tablica partycji: `app0` i `app1` po 5 MB, `assets` 2 MB pod 0xA10000 (podtyp danych 0x40); `nvs`,
`otadata`, `storage` i `coredump` mają stałe położenie, więc wgranie przez USB bez kasowania zachowuje
ustawienia i pliki użytkownika. Tablicę partycji wgrywa się tylko przez USB (`FLASH_USB.txt` z zestawu,
`platform/scripts/flash/flash.py`); `assets.bin` można też wysłać przez sieć (`POST /api/ota/assets`).

**D-48. Dziennik: 1000 wpisów.** `cfg::kLogSlots` = 1000; dziennik na stronie WWW trzyma tyle samo.

---

## 5. Architektura

### 5.1 Moduły

```
 app ──► grenton ──► net (status)    power (set_grenton_inhibit)
   │        │   └──► core (log, supervisor, config_store)
   │        ▼
   │     lib/clu/grenton_runtime ──► lib/vendor/lua (Lua 5.3.6)
   │     lib/clu/clu_objects, lib/proto/*, lib/modules/grenton_devices
   │
 ui  ──► grenton::status()                                   (migawka stanu)
 plugins ──► grenton::post_port_input() / post_port_value() / copy_port_outputs()
 web ──► grenton::status(), devices(), request(Request::Forget | Reload)
```

| Ścieżka | Odpowiedzialność | Zależy od |
|---|---|---|
| `lib/proto/grenton_proto/` | `mix`, `mangle` (bajt ze znakiem jak w Javie), PKCS5, interfejs `AesCbc`, ramki (typy po nazwach), klucz bieżący jak w CLU (6.1), `config.txt`, `config.json`, `diagnostic_pack.json` | std C++, ArduinoJson |
| `lib/proto/tftp_server/` | serwer TFTP działający jak serwer CLU (jedna transakcja, timer i pakiety błędów CLU), opcje RFC 2347 ignorowane, woluminy `a:`/`m:`; wejście i wyjście przez wywołania zwrotne | std C++ |
| `lib/vendor/lua/` | Lua 5.3.6 bez zmian, z `LICENSE` i `library.json` | libc |
| `lib/clu/grenton_runtime/` | gospodarz Lua: `OBJECT`, `SYSTEM` (`Init`, `Loop`, `Wait`, `clientRegister/Destroy`, `fetchValues`), klasy 0/1/2, zaślepki (D-18), menedżer korutyn, zdarzenia, klienci, `ReadableResult`, rejestr klas | std C++, `lib/vendor/lua` |
| `lib/clu/clu_xml_tables/` | tabele wygenerowane z XML OM (D-16) | – |
| `lib/clu/clu_objects/` | klasy obiektów (Storage 44, Timer 6, DIN 3, DOUT 4, PowerSupplyVoltage 12 i inne) i definicje modułów | `lib/clu/grenton_runtime` |
| `lib/modules/grenton_devices/` | lista modułów openClu (instancje modułów, walidacja, JSON) | std C++, ArduinoJson |
| `platform/src/core/fs/` | montowanie LittleFS pod `/fs` (D-25), katalogi `/a`, `/m`, `/plugins` | ESP-IDF, LittleFS |
| `src/grenton/grenton.{h,cpp}` | zadanie, cykl życia, migawka stanu, interfejs dla `ui` i `web` | core, net, power, lib |
| `src/grenton/proto/udp/`, `proto/crypto/`, `clu/files/`, `proto/keys/`, `internal/runtime` | gniazda, sprzętowy AES, pliki w LittleFS, NVS, adaptery | ESP-IDF, lib |
| `src/plugins/` | wtyczki źródeł: piny ESP32, PCF857x, 1-Wire, RS485/Modbus, MQTT ([clu-plugins.md](clu-plugins.md)) | grenton, lib |
| `src/ui/service/grenton_status.cpp` | zakładka stanu CLU na ekranie serwisowym | ui, grenton |
| `src/web/api_grenton.cpp` | trasy `/api/clu/*` | grenton |
| `tools/grenton-sim/` | narzędzia (D-19) | Node.js |

AES w `lib/` to interfejs. Testy natywne używają implementacji referencyjnej z `test/native/support/` (wektory
FIPS-197), firmware używa mbedTLS; obie są zgodne z wektorami z `node:crypto`.

### 5.2 Zadanie `clu`

- `cfg::kTaskGrenton{"clu", kStacks.grenton, 2, rdzeń}`: priorytet 2, rdzeń 0 na płytce z ekranem i 1 bez
  ekranu; rozmiar stosu pochodzi z tabeli stosów płytki.
- `supervisor::Task::Grenton`; etapy `Stage::GrentonNet`, `GrentonLua`, `GrentonLuaLoad`, `GrentonTftp`,
  `GrentonStore` (w statusie: `clu_net`, `clu_lua`, `clu_load`, `clu_tftp`, `clu_store`).
- Obieg: `select()` (limit = najbliższy termin, najwyżej `cfg::kGrentonLoopMaxMs`) → odbiór → wejścia z ekranu
  → wznowienie korutyn, których warunek jest spełniony (D-04) → `feed()`.
- Wejścia z ekranu idą kolejką bez blokad (`std::atomic`). Wyjścia do ekranu to migawka pod muteksem z limitem
  czasu. Zapis do pamięci flash robi tylko to zadanie, nigdy korutyna Lua.

### 5.3 Ustawienia (`lib/core/settings_model`, grupa `config_store::kChangedGrenton`)

| Pole | Typ | Zakres | Domyślnie |
|---|---|---|---|
| `clu_sn` | uint32 | 1…0x7FFFFFFF | 4 ostatnie bajty MAC Wi-Fi STA, bit 31 = 0 |
| `clu_pass` | tekst, sekret | pusty albo 8 znaków 0x21–0x7E | generowany przy starcie, gdy pusty |
| `ip_mode` | wyliczenie | `clu` / `static` | `clu` |
| `ip_addr`, `ip_mask`, `ip_gw`, `ip_dns1`, `ip_dns2` | IPv4 | poprawny adres; maska ciągła | puste |

Domyślny numer seryjny i wyprowadzany Secret Key biorą się z adresu MAC Wi-Fi STA na każdej płytce, więc nie
zmieniają się na płytkach z Ethernetem. Tylko MAC podawany w discovery, CONFIG.JSON i CONFIG.TXT jest adresem
aktywnego interfejsu (na płytkach z Ethernetem – MAC Ethernetu, także zanim łącze się podniesie).

Integracja jest zawsze włączona, jak w prawdziwym CLU: działa, gdy są stałe fabryczne i Secret Key jest
poprawny; zatrzymać ją może tylko eskalacja po awariach. Pusty klucz (stan fabryczny, kasowanie ustawień,
reset) jest przy starcie zastępowany 8 losowymi znakami (sprzętowy generator liczb losowych) i zapisywany. Gdy
zapisany rekord ustawień istnieje, ale nie da się go odczytać, rekord zostaje, a klucz jest wyprowadzany z MAC
i stałych fabrycznych (ten sam zestaw znaków, tylko w pamięci, stały między restartami), dopóki ustawienia nie
zostaną zapisane. Zestaw znaków: 0x21–0x7E bez cudzysłowów, odwrotnego apostrofu, ukośnika wstecznego oraz
`O 0 I l 1`. Klucz jest pokazywany w ustawieniach na stronie WWW po zalogowaniu i na ekranie serwisowym,
w zakładce CLU, żeby można było dodać openClu w OM.

Pola sieci należą do grupy `kChangedNetwork`. Numer seryjny musi być unikalny w projekcie (OM rozpoznaje CLU po
numerze seryjnym). Granica 0x7FFFFFFF zawęża tylko zakres wartości domyślnych; OM obsługuje też większe numery,
więc nie ogranicza to zgodności. Lista modułów: 8.3.

### 5.4 API

Pełny opis: [api.md](api.md).

| Metoda | Ścieżka | Opis |
|---|---|---|
| GET | `/api/status` → `clu` | stan: faza kluczy, `project_key_set`, numer seryjny, ostatni kontakt OM, pliki, stan Lua (z komunikatem i czasami wczytywania), liczniki, klienci, zaślepki (D-18), różnice adresu |
| POST 🔒 | `/api/clu/forget` | usunięcie klucza projektu, plików, danych Storage i adresu nadanego przez OM; zostają ustawienia openClu i `devices.json` |
| POST 🔒 | `/api/clu/restart` | przeładowanie Lua |
| GET | `/api/clu/devices` | lista modułów i katalog typów |
| PUT 🔒 | `/api/clu/devices` | zmiana listy modułów (8.3) |
| GET | `/api/clu/ports` | bieżące wartości portów modułów |

---

## 6. Protokół od strony openClu

### 6.1 Klucze i obsługa ramek

openClu odwzorowuje stan kluczy CLU: klucz Grentona (fabryczny), klucz prywatny (z Secret Key) i bufor klucza
projektu; do tego jeden bieżący klucz i jeden bieżący IV (IV Grentona albo bufor IV). Przy starcie i po
`req_reset` (A-1): zapisany klucz projektu, który nie jest pusty, staje się bieżący razem z zapisanym IV;
w przeciwnym razie bieżące są klucz i IV Grentona. Każda ramka jest otwierana bieżącym kluczem i IV. Ramka
nieznanego typu jest próbowana raz kluczem i IV Grentona i z tej próby dalej idzie tylko `req_discovery_clu`.
Każda odpowiedź jest szyfrowana bieżącym kluczem i IV w chwili wysyłki. Bramka D-13 (A-21): bez klucza
projektu działają tylko trzy pierwsze wiersze tabeli.

| Ramka | Akcja | Odpowiedź |
|---|---|---|
| `req_discovery_clu` (dowolny przyrostek i układ) | bufor IV ← bajty 33..48 (bieżący IV); blok OM odszyfrowany buforem projektu (zera, gdy nigdy nie był ustawiony), dowód na 16..31 bajtach (inaczej 31), nowy IV discovery; nadawca staje się celem sterowania | po 1…9901 ms (F-13) do celu sterowania, klucz Grentona + bieżący IV, najpierw zapis `config.txt`; potem bieżące stają się klucz prywatny (o ile nie jest pusty) i IV discovery, także gdy wysyłka się nie udała |
| `req_set_clu_ip` (SN jako `%x`, oktety jako `%ld` z przeniesieniem, opcjonalna brama; I-18) | nadawca staje się celem sterowania (także dla innego SN); własny SN → D-06 (bramka A-25); adres jest najpierw przypinany jak w CLU (sonda ARP, bieżąca maska, brama z ramki albo x.y.z.1); ramki UDP czekają na przypięcie (najwyżej 4 s); ustawienia są zapisywane dopiero po udanym przypięciu; nieudane przypięcie przypina ponownie stary adres | `resp_set_clu_ip:<SN>:<IP>` do celu sterowania po przypięciu: adres przypięty albo bieżący po odrzuceniu, nieudanym albo spóźnionym przypięciu |
| `req_set_key` (dowolny przyrostek) | bufor IV ← bajty 33..48, bufor projektu ← bajty 62..77 (zera poza ramką, I-17); klucz projektu staje się bieżący, o ile nie jest pusty | zawsze `resp:OK`, szyfrowane po zmianie |
| `req_start_ftp` (dowolny przyrostek) | gdy bieżący jest klucz projektu → para (bufor projektu, bieżący IV) do NVS, jeśli się różni; nieudany zapis jest logowany i pokazywany (`key_store_failed`); start TFTP | zawsze `resp:OK` |
| `req_tftp_stop` (dowolny przyrostek) | zatrzymanie TFTP | `resp:OK` albo `resp:ERROR`, gdy TFTP nie działało |
| `req_reset` (dowolny przyrostek) | zatrzymanie TFTP, klucze wracają do stanu ze startu, przeładowanie Lua (A-1) | `resp_reset:<IP>` do źródła pakietu |
| `req_refresh_modules` (dowolny przyrostek) | `config.txt` z listy modułów (8.3); nadawca staje się celem sterowania | z pętli po 1…9901 ms, rozgłoszeniem 255.255.255.255 na port celu sterowania, sesja 0 (F-09b); bez kopii do nadawcy |
| `req_refresh_config` (dowolny przyrostek) | `config.json` | `resp_refresh_config:<IP>:00000000` po 1500 ms (P-20, F-102) |
| `req_diagnostic_refresh:<dowolne>:<sesja>` | `m:\DIAGNOSTIC_PACK.JSON` | `resp_diagnostic_refresh:<sesja>:SUCCESS` albo `…:ERROR:2`, bez IP (F-09); sesja `%8x` z pola 3, ramka bez niej jest odrzucana |
| `req:<dowolne>:<sesja>:<treść>` (F-44) | w treści podmieniane są mqttRegister / clientRegister / clientDestroy / mqttDestroy (F-34), potem 7.2 (pomijane do gotowości – F-43) | `resp:<IP>:<sesja %08x>:<wynik>`; nie na własny adres openClu |
| `resp:` | te same podmiany; odpowiedź na wywołanie zdalne openClu | – |
| `req_check_alive:<dowolne>:<sesja>` | – | `resp_check_alive:<sesja>`; sesja `%8x` z pola 3 |
| pozostałe (6.4) | D-11 | – |

Ramki `req:` albo `resp:`, którą openClu miałby wysłać na własny bieżący adres, nie wysyła ani nie wykonuje.
CLU też jej nie wysyła: przekazuje nieszyfrowaną ramkę własnemu odbiornikowi, który odszyfrowuje ją jak
odebrany datagram i odrzuca nieczytelny wynik. Wywołanie zdalne kończy się tam po upływie życia sesji
(OnNoResponse, „error”).

### 6.2 Discovery bez klucza projektu

openClu w fazie fabrycznej nie odtworzy wartości `rand`: błąd długości → cisza; błąd dopełnienia → `mangle` po
31 B → OM pokazuje `NONE`. Użytkownik wpisuje w OM Secret Key z ekranu openClu, a OM wykonuje `set_clu_ip`
i do 6× `set_key`. Pełny przebieg włączenia nowego numeru seryjnego: P-18.

### 6.3 TFTP

Port 69, bez AES, tylko po `req_start_ftp`. Serwer wyłączają `req_tftp_stop`, `req_reset` i upływ 120 s od
uruchomienia, gdy nie trwa transfer (F-71). `req_tftp_stop` przy wyłączonym TFTP daje `resp:ERROR`.

Serwer działa jak serwer TFTP CLU 5.15.24:

- jedna transakcja naraz: inny nadawca dostaje „Invalid TID” i transfer trwa dalej, a nowe RRQ/WRQ tego samego
  nadawcy kończy go błędem „Illegal Operation”;
- opcje są ignorowane (bez OACK, bloki po 512 B);
- tryb `netascii`/`octet` jest porównywany z rozróżnieniem wielkości liter (inaczej „Access Violation”); oba
  tryby działają jak `octet` (F-19, P-08);
- timer retransmisji 100 ms (Karn/Jacobson, podwajany do 1000 ms), po 20 ponowieniach „Excessive
  Retransmissions”;
- zakończony zapis czeka jeszcze jeden limit czasu, żeby ponownie potwierdzić powtórzony ostatni blok; RRQ/WRQ
  innego nadawcy kończy to czekanie i jest obsługiwane jako nowe żądanie (CLU odpowiada „Invalid TID”, A-81);
- pakiety błędów mają 29 bajtów i teksty CLU (kody „Server Busy” i „Excessive Retransmissions”: hipoteza 0).

Odczyt: tylko zapisane pliki. `a:\CONFIG.TXT`, `a:\CONFIG.JSON` i `m:\DIAGNOSTIC_PACK.JSON` są zapisywane
wtedy, gdy zapisuje je CLU (F-102: CONFIG.JSON 1 s po starcie i po `req_refresh_config`, oba pliki konfiguracji
przed odpowiedzią na discovery albo `refresh_modules`, plik diagnostyczny przy `req_diagnostic_refresh`), i można
je nadpisać, usunąć albo zmienić im nazwę jak innym plikom. `m:\DEBUG.BIN` i `a:\CLOUD-PUBLIC.CRT` są zapisywane
raz po starcie, gdy ich nie ma ([odstepstwa.md](odstepstwa.md)). `a:\DEBUG.BIN` ma 0 B. Nieistniejący plik
daje błąd TFTP 1. `a:\CLOUD-PUBLIC.CRT` openClu udostępnia zawsze (P-13,
[grenton-pomiary.md](grenton-pomiary.md)): to samopodpisany certyfikat `CN=Cert,O=mbed TLS,C=UK`, generowany raz
i trzymany w partycji `storage`. OM uznaje wtedy chmurę za skonfigurowaną i nie łączy się z nią.
`CLOUD-PUBLIC.CSR` nie jest udostępniany nigdy.

Zapis: plik do `cfg::kGrentonFileMaxBytes`, łącznie do `cfg::kGrentonStoreMaxBytes`; przekroczenie daje błąd
TFTP 3.

### 6.4 Typy ramek

Typ jest rozpoznawany po nazwie (F-12; napis C z odszyfrowanego bufora, D-08).

Obsługiwane: `req`, `resp`, `req_discovery_clu`, `req_set_clu_ip`, `req_set_key`, `req_start_ftp`,
`req_tftp_stop`, `req_reset`, `req_check_alive`, `req_refresh_modules`, `req_refresh_config`,
`req_diagnostic_refresh`, `req_get_measurementkey` oraz `req_diagnostic_pack` (odpowiedź tylko na połączeniu
TCP 2001, z pustą treścią jak w CLU).

Nieobsługiwane (D-11): `req_cert_gen`, `monitor_req_control`, `req_start_fw_upgrade`, `req_fw_upgrade`,
`req_fw_upgrade_status`, `req_gen_measurements` (A-21, także przez TCP).

Te same ramki przychodzą też kanałem TCP 2001 (jeden odczyt = jedna ramka, odpowiedź na tym samym połączeniu,
nadawca 0.0.0.0:0 jak w CLU). Wywołanie zdalne idzie wychodzącym łączem QoS (port 2017 → 2001), gdy cecha CLU
24 `QoS` ma wartość 1 ([odstepstwa.md](odstepstwa.md), I-21..I-24).

### 6.5 Pliki opisowe

- `config.txt` (F-03): `00000000`, SN, MAC, `00000003`, `00000203`, `00000013`, `00000001`, potem linie TF-Bus
  modułów z listy (8.3); separator `\r\n`.
- `config.json` (F-08): `tfbusDevices` z listy modułów; `hwVer` i `fwVer` z definicji typu (wartości prawdziwego
  modułu tego typu, np. IO_MODULE_DIN_8: `1`, `"2.0.2"`), `status: "OK"` (moduł w błędzie: `"DETACHED"`);
  `zwaveDevices: []`; `fwVer` CLU według D-01.
- `diagnostic_pack.json` (F-09): `tfbusDiagnostic` z listy modułów (`fails`/`banned` = 0),
  `zwaveDiagnostic: []`, `voltage` CLU i modułów – wartość ustalona w P-19b (openClu nie mierzy napięcia
  magistrali).

---

## 7. Środowisko wykonawcze Lua

### 7.1 Rdzeń (zawsze obecny)

| Obiekt | Konstruktor | Zachowanie |
|---|---|---|
| to CLU (klasa 0) | `OBJECT:new(0, ip, nazwa)` | 31 cech, 10 metod, 7 zdarzeń z XML `fv203` (tabele D-16), m.in. `Uptime`, `Log`, `State`, data i czas, `LocalTime`, `UnixTime`, `TimeZone`, `FirmwareVersion`, `NTPServer`, DNS; metody `AddToLog`, `ClearLog`, `SetDateTime`, `SetPrimaryDNS`, `SetSecondaryDNS`. Cechy funkcji, których openClu nie ma (chmura, napięcie): wartości z P-19b. Zdarzenie `OnInit` po `SYSTEM.Init()` |
| inne CLU (klasa 1) | `OBJECT:new(1, ip, nazwa)` | `execute(0, lua)` według F-33 i D-04; sesja 410 ms dla treści z `:get(` albo `getVar(`, w pozostałych przypadkach 10 ms (P-14); `OnNoResponse` |
| moduł (klasa 2) | `OBJECT:new(2, sn, hwType, snHex)` | moduł z listy o tym SN i typie (8.3); brak → pełny obiekt z `Connected` = `false` (D-28) |
| Storage (klasa 44) | `OBJECT:new(44, "STO99999")` | klasa obowiązkowa (8.4, F-46): rejestracja cech, utrwalanie ich wartości w LittleFS w takcie zapisu, odtworzenie po starcie |
| elementy modułów, obiekty wirtualne | `OBJECT:new(<klasa>, …)` | rejestr klas (8.1); brak → zaślepka (D-18) |

Metody `get/set/execute/add_event` według F-42; limit funkcji na zdarzenie – P-15.

### 7.2 Wywołanie z sieci

`req:<ip>:<sesja>:<lua>` → `return <lua>` → korutyna (F-31) → `ReadableResult` (F-32) → `resp` na adres i port
źródłowy. `checkAlive()` z `main.lua` zwraca SN jako `%08x` (F-39). Brak wolnej korutyny → `error`; kilka
wyników → ostatni; błąd kompilacji albo wykonania → brak odpowiedzi (F-31).

### 7.3 `main.lua`, wczytywanie i `SYSTEM.Loop`

Wczytywanie (`require "user"`, `require "om"`, `SYSTEM.Init()` → `OnInit`) podlega limitowi wczytywania z D-10.
Potem działa pętla `SYSTEM.Loop` według D-04 i F-40. Gotowość, czyli przyjmowanie `req:`, następuje po
zakończeniu `OnInit` (F-43). `SYSTEM.Wait(ms)` według D-04.

### 7.4 Zdarzenia i korutyny

Zdarzenia, `OnInit` i wywołania z sieci działają w korutynach menedżera (F-47), z limitem
`cfg::kGrentonMaxCoroutines` (wartość z P-15). Brak wolnej korutyny oznacza, że zdarzenie przepada jak w CLU;
liczy to licznik w statusie.

### 7.5 Klienci i raporty

`SYSTEM:clientRegister/clientDestroy` według F-34 (OM: port 4344). Takt raportów z pomiaru, format wartości
z P-10b, limit klientów i kolejność usuwania z P-15. Przed wykonaniem `req:` openClu, tak jak CLU, zamienia
`clientRegister(0,0,` i `clientDestroy(0,0,` na adres i port nadawcy ramki
(`lib/proto/grenton_proto/src/client_source.h`); tekst przed wzorcem odpada. Wszystkie cztery podmiany CLU
działają w kolejności CLU na `req:` i `resp:` (`mqttRegister(`, `clientRegister(0,0`, `clientDestroy(0,0`,
`mqttDestroy(`), z limitami bufora CLU (długość szyfrogramu + 65 / + 80; tekst jest obcinany, nigdy
odrzucany). `SYSTEM:mqttRegister` i `mqttDestroy` rejestrują klientów MQTT (UUID o 36 znakach, id raportu 1).
W CLU ich raporty idą do chmury; openClu tylko je liczy (A-21). Rejestracja nigdy nie jest ograniczana:
najstarsi klienci są usuwani na końcu taktu odpytywania, gdy zarejestrowanych jest więcej niż 100.

### 7.6 Testy natywne

- `main.lua` i `om.lua` głównego CLU po anonimizacji (SN, IP, nazwy) jako fikstury: wczytanie kończy się
  sukcesem przy niepełnym zestawie klas (zaślepki D-18), `OnInit` jest wykonane, `SYSTEM.Loop` oddaje
  sterowanie, rejestracje Storage są przyjęte.
- Syntetyczny `user.lua` o rozmiarze 100 KB (generator w `tools/grenton-sim`): pamięć Lua i stos.
- Przypadki P-10 jako testy `ReadableResult`; przerwanie pętli nieskończonej; przerwane wczytywanie (D-10);
  błędy argumentów w każdej funkcji C (D-02); `SYSTEM.Wait` i wywołanie zdalne poza korutyną (D-04).

---

## 8. Wtyczki

W tym rozdziale „wtyczka” oznacza typ modułu albo klasę obiektu, którą openClu potrafi symulować. Wtyczki
źródeł (piny, MQTT, 1-Wire, Modbus), które dostarczają wartości do portów modułów, opisuje
[clu-plugins.md](clu-plugins.md).

### 8.1 Rodzaje i rejestr

| Rodzaj | Co emuluje | Jak widzi to OM | Przykłady |
|---|---|---|---|
| **moduł** | moduł z katalogu OM | linia w `config.txt`, obiekty z XML modułu (F-04, F-37) | IO_MODULE_DIN_8, ANALOG_DIN, DIGITAL_INPUT_MINI_FM, SMART_PANEL_FM_4 |
| **klasa obiektu** | klasa Lua używana przez moduły albo obiekty wirtualne | `OBJECT:new(<klasa>, …)` | DIN (3), DOUT (4), Timer (6), PowerSupplyVoltage (12), Calendar (15), Thermostat (18), Storage (44) |

- Rejestr powstaje w czasie kompilacji (`lib/clu/clu_registry/src/clu_registry.cpp`); ESP32 nie ładuje kodu
  w trakcie pracy. Dodanie wtyczki to nowy katalog i jeden wpis w rejestrze.
- Moduł składa się z klas (IO_MODULE_DIN_8 = 8 × DIN + 8 × DOUT + 1 × PowerSupplyVoltage); klasa jest
  zaimplementowana raz.
- Interfejs klasy (w `lib/clu/grenton_runtime`): fabryka obiektu, `get(i)`, `set(i, v)`, `execute(i, args)`,
  takt czasu, źródło zdarzeń, opis do statusu. Tabele pochodzą z XML (D-16).
- Interfejs modułu: identyfikacja (`hwType`, `fwType`, `fwApiVer`, `hwVer`, `fwVer`, nazwa – z XML
  i z prawdziwego modułu tego typu), lista elementów (z XML), porty, wpis do `diagnostic_pack.json`.
- Wtyczka emuluje tylko typ, dla którego OM ma XML (F-04).

Obsługiwane typy modułów i klasy wymienia [zgodnosc.md](zgodnosc.md).

### 8.2 Porty modułów

Moduł nie zna LVGL ani sterowników. Dostaje zdarzenia wejść z czasem, stan wyjść do wysterowania i wartości
liczbowe. Źródłem albo celem portu jest pin układu, komunikat MQTT albo inny mechanizm openClu (D-22); moduł
dostaje gotowe zdarzenie albo wartość i nie wie, skąd pochodzi. Logika modułów ma testy natywne, a sprzęt
podłącza się osobno, we wtyczkach źródeł (`src/plugins/`).

**Most portów.** Zadanie wtyczek (`cluplug`) przekazuje zdarzenia wejść przez `grenton::post_port_input()`
(kolejka FreeRTOS w SRAM o rozmiarze `cfg::kGrentonPortQueueLen`), wartości przez `grenton::post_port_value()`,
a bieżący stan wyjść pobiera przez `grenton::copy_port_outputs()` (migawka w PSRAM pod muteksem; atomowy licznik
`seq` zmienia się przy każdej zmianie wyjścia).

**Powiązanie obiektu z portem:**

- Numer seryjny modułu element (DIN, DOUT) bierze z obiektu modułu. W `om.lua` trzeci argument
  `OBJECT:new(<klasa>, mm_<SN>, <numer>, "<nazwa>")` to obiekt klasy 2, a nie liczba (F-36); czwarty to numer
  elementu w jego klasie (DIN 0–7, DOUT 0–7). Element, którego trzeci argument nie jest obiektem modułu, nie ma
  numeru seryjnego i nie jest łączony z portami.
- Numeracje są dwie. W skrypcie DIN i DOUT mają numery 0–7 w swojej klasie. Na liście modułów (`ports`, 8.3)
  i w kolejce mostu pozycje portów są wspólne: wyjścia zajmują pozycje 0–7, wejścia 8–15. Przeliczenie w obie
  strony robią `object_of_port()` i `port_of_object()` (`lib/modules/grenton_devices`). Kolejka mostu niesie
  numer DIN w jego klasie.
- Powiązanie (SN, numer) leży w slocie interpretera i znika z ponownym wczytaniem skryptu, razem z licznikami
  długości naciśnięcia i zegarami samoczynnego wyłączania wyjść.
- Zmiana listy modułów zachowuje wartości wyjść modułów, które zostały na liście (dopasowanie po SN i numerze
  wyjścia). Wyjście bez wartości ze skryptu ma 0.
- Zdarzenie wejścia, którego nie da się wstawić do kolejki, zostaje w stanie scalania kanału i jest ponawiane
  w następnym obiegu; kolejne zmiany scalają się z nim (ostatnia wartość, liczba zboczy). Wejście odtwarza
  zgubione zbocza tak jak CLU: ta sama wartość 1 daje zdarzenia zwolnienia i naciśnięcia, a ta sama wartość 0
  przy co najmniej dwóch zboczach – pełne naciśnięcie o czasie 0. Zdarzenia DIN opisują F-69 i F-70.

### 8.3 Lista modułów

`lib/modules/grenton_devices` trzyma wyłącznie instancje modułów TF-Bus (D-22): typ, numer seryjny (unikalny
w projekcie; domyślnie z numeru openClu i numeru gniazda, można go zmienić), nazwę roboczą i przypisanie
portów. Na stronie WWW użytkownik dodaje moduł (typ i numer seryjny) i podpina jego wejścia i wyjścia pod
źródła. Lista jest zapisywana w `/devices.json` w partycji `storage`. Po zmianie powstają nowe `config.txt`
i `config.json`; OM widzi zmianę po „Odśwież moduły” (F-09b) albo po wyszukaniu. Moduł usunięty z openClu,
a obecny w `om.lua`, jest pełnym obiektem z `Connected` = `false` (D-28) do ponownej wysyłki z OM. Limit:
`maxTfBusModules=48` (F-02).

JSON listy (`schema` 1, tablica `modules`, pole `rev`):

- `type` – typ modułu,
- `sn` – 1…0x7FFFFFFF, różny od numeru openClu i od innych modułów,
- `name` – 1–32 znaki,
- `ports` – opcjonalny obiekt: id portu → źródło na openClu w postaci `<wtyczka>/<kanał>`, np. `esp32/gpio6`
  albo `pcf1/p0`; do 33 znaków z zestawu `[a-z0-9-/]`.

Domyślny numer seryjny: `(SN openClu + gniazdo) & 0x7FFFFFFF`, gniazdo liczone od 1.

Typy i ich porty:

| Typ | Porty |
|---|---|
| `IO_MODULE_DIN_8` | `dout0`…`dout7`, `din0`…`din7`, `voltage` |
| `ANALOG_DIN` | `ain0`…`ain6` (wartość), `aout0`…`aout3` (wartość wyjściowa) |
| `DIGITAL_INPUT_MINI_FM` | `din0`, `din1`, `voltage` |
| `ONE_WIRE` (czujnik 1-Wire) | `temp` |

Czujnik ma pole `hub` = numer seryjny jego modułu-huba na liście (`DIGITAL_INPUT_MINI_FM` albo `ANALOG_DIN`),
najwyżej 25 czujników na hub (A-30; samo CLU ma jedną tablicę 160 czujników, F-82), oraz numer seryjny do
0xFFFFFFFF (młodsze 32 bity numeru ROM). Termometr, który znajdzie skan magistrali openClu, a którego nie ma na
liście, openClu dopisuje sam do pierwszego modułu-huba z miejscem i zapisuje listę (od 1.39.0, A-131,
[clu-plugins.md](clu-plugins.md) 12.1); obiekt `ONEW_SENSOR` dostaje dopiero po discovery w Object Managerze
i wysłaniu projektu. `config.txt` dostaje najpierw linie TF-Bus, potem `<SN>:ff:28:03` dla każdego
czujnika; CONFIG.JSON i JSON diagnostyki wymieniają tylko urządzenia TF-Bus (F-83). Porty liczbowe niosą kanał
wartości (rodzaj `analog_in`, `analog_out`, `temperature`, `voltage`, `light`; jednostka; zakres) i mają stan
„brak danych”, dopóki źródło nie zgłosi wartości. Źródłami są wtyczka MQTT i wtyczka magistrali 1-Wire
([clu-plugins.md](clu-plugins.md)). Tabele definicji generuje `scripts/gen/clu_tables.py` z projektu OM
(`.omp`).

Pozycja portu na liście (`dout0`…`dout7` = pozycje 0–7, `din0`…`din7` = pozycje 8–15) to nie numer obiektu
w skrypcie: `dinN` odpowiada obiektowi DIN o numerze N w swojej klasie, a `doutN` obiektowi DOUT o numerze N
(przeliczenie – 8.2). Moduł w skrypcie wskazuje trzeci argument `OBJECT:new` elementu, czyli obiekt klasy 2
z tym numerem seryjnym. Nieznane klucze JSON są pomijane. Biblioteka tylko sprawdza i składa JSON; plik zapisuje
magazyn plików.

`GET /api/clu/devices` zwraca pole `rev`. `PUT` z polem `rev` niezgodnym z bieżącym zwraca 409 z komunikatem
„Lista modułów zmieniła się – odśwież”.

### 8.4 Klasy i moduły podstawowe

| Wtyczka | Dlaczego |
|---|---|
| klasa Storage (44) | jest w każdym `om.lua` CLU; rejestracje na najwyższym poziomie pliku i utrwalanie cech użytkownika (F-36, F-46) |
| klasa Timer (6) | najczęstszy obiekt wirtualny (8 w głównym CLU) |
| klasa Calendar (15) | reguły CRON (5 pól), czas do wykonania i od wykonania, sterowanie stanem i pomijanie wystąpień; zmieniane ustawienia są utrwalane w `a:\SETTINGS.USR` (reguła pierwszej aktualizacji, F-106) |
| klasa Thermostat (18) | 15 cech, 21 metod, 7 zdarzeń, harmonogram tygodniowy Base90 (15 min / 30 min / 1 h), histereza grzania i chłodzenia (cyfrowa i analogowa), odczyt czujnika, sterowanie siłownikiem, ustawienia utrwalane w `/object-settings.txt` |
| klasy DIN (3), DOUT (4), PowerSupplyVoltage (12) | elementy modułu wzorcowego |
| moduł **IO_MODULE_DIN_8** (`0x1E`, `02/02`) | wzorzec mechanizmu: 8 wejść, 8 wyjść; w instalacji autora jest 5 takich modułów, więc ścieżka w OM jest sprawdzona i są prawdziwe egzemplarze do odczytów (P-19) |
| klasy AnalogIN (12, wariant na ANALOG_DIN), AnalogOUT (13), ONEW_SENSOR (23) | wartości liczbowe; logika pól w `lib/modules/value_events` (F-81, F-82) |
| moduły **ANALOG_DIN** (`0x19`, `02/01`), **DIGITAL_INPUT_MINI_FM** (`0x37`, `02/01`), czujnik **ONE_WIRE** (`ff`, `28/03`) | huby czujników 1-Wire i wejścia analogowe; instalacja autora ma po jednym hubie każdego typu i 3 czujniki (F-83) |

---

## 9. Etapy wdrożenia

Projekt powstawał etapami:

1. Narzędzia w Node.js (`tools/grenton-sim`) i pomiary ([grenton-pomiary.md](grenton-pomiary.md)).
2. openClu jako CLU z mechanizmem wtyczek.
3. Ekran powiązany z obiektami Grentona i własne subskrypcje do innych CLU – etap wycofany, kod usunięty.
4. Symulacja SmartPanelu i zgodność z CLU: katalog modułów, MQTT, 1-Wire, wszystkie klasy wirtualne.

Potem doszły kolejne płytki, wariant LITE, konsola na porcie 24 i tożsamość GATE MODBUS. Zmiany w kolejnych
wersjach opisuje [CHANGELOG.md](../CHANGELOG.md), stan zgodności – [zgodnosc.md](zgodnosc.md).

---

## 10. Ryzyka

| Ryzyko | Skutek | Ograniczenie |
|---|---|---|
| Wiele klas obiektów (12 wirtualnych w XML CLU, 37 klas w `om.lua` głównego CLU) | obiekt bez wtyczki | zaślepki D-18 (openClu działa, status pokazuje braki), wtyczki dokładane osobno |
| Rozgłoszone discovery ogłusza CLU w sieci (F-13a) | przerwa w pracy CLU działającej instalacji | D-21: odizolowana sieć, discovery na adres, `probe` bez discovery |
| Widok firmware OM porównuje `fwVer` (F-09a) | openClu oznaczony jako przestarzały; próba aktualizacji kończy się błędem (D-11) | P-20, decyzja D-01, opis na stronie WWW openClu |
| Czas wczytania dużych `om.lua` i `user.lua` | przekroczenie watchdoga, przerwane wczytywanie | P-22, limit wczytywania D-10 |
| Numer seryjny modułu symulowanego koliduje z prawdziwym modułem | OM myli obiekty (`mm_<SN>`) | numer można zmienić, ostrzeżenie na stronie WWW |
| Firmware 5.15 różni się od analizowanego 5.13 | różnice w szczegółach zachowania | `probe` na głównym CLU 5.15 |
| Brak składania fragmentów IP | duże `req:` nie docierają | P-17; limit opisany |
| Zapis do pamięci flash przy pracy ekranu | chwilowe zakłócenie obrazu | jak przy OTA |
| Klucz projektu w NVS bez szyfrowania flash | fizyczny odczyt pamięci ujawnia klucz | opisane; szyfrowanie flash to osobna decyzja |
| Stałe fabryczne są w każdej kopii OM | przejęcie urządzenia w fazie fabrycznej | D-12, D-13 |
| `longjmp` Lua omija destruktory C++ | zablokowany muteks | D-02, testy błędów argumentów |
| Aktualizacja OM | zmiana protokołu, stałych albo XML | `extract-constants` (skróty SHA-256), `xml2tables` (różnice tabel), przebieg z `device-sim` |

---

## 11. Zasady projektu wynikające z integracji

- `lib/vendor/lua/` to biblioteka zewnętrzna bez zmian. `lib/clu/grenton_runtime` i `lib/clu/clu_objects` mogą
  od niej zależeć. Narzędzia w `tools/` są w Node.js, używają tylko modułów wbudowanych i mają testy
  `node --test`. Nowa klasa to katalog w `lib/clu/clu_objects/` i wpis w rejestrze.
- Zadanie `clu` jest opisane w `cfg::kTask*` i w [architektura.md](architektura.md).
- Wyjątek od zasady „bez `new`/`malloc` w pętlach pracy”: alokator Lua w PSRAM z limitem
  `cfg::kGrentonLuaHeapMaxBytes` (D-02).
- Stałe `SECRET_GRENTON_FACTORY_*` są tylko w `grenton_secrets.h`, z `extract-constants.js`. Nie wolno ich
  umieszczać w pozostałym kodzie, dokumentach, wektorach testowych ani dzienniku.
- Lua działa wyłącznie w zadaniu `clu`. W funkcji C nie może żyć obiekt RAII w chwili błędu Lua. Funkcje, które
  czekają, sprawdzają `lua_isyieldable` (D-04).
- Dozwolona zależność w bok: `grenton` → `power_manager::set_grenton_inhibit()`.
- Tabele indeksów Grentona pochodzą tylko z `xml2tables` (wyjątek: klasy bez XML, D-16). Nowe etapy
  `supervisor::Stage` dopisuje się na końcu listy.
- Pomiary i testy z discovery tylko w odizolowanej sieci albo na adres (D-21).

---

## 12. Odrzucone warianty

| Wariant | Powód |
|---|---|
| Emulacja przekaźnika `CLU_WIFI_RL` | zamknięty zestaw obiektów (2 DIN + 2 DOUT, jedyny obiekt wirtualny Timer, `maxTfBusModules=0`); rozszerzenie wymagałoby własnego XML; firmware przekaźnika jest niedostępny, analizowany firmware to `CLU_ZWAVE_2` |
| Własne pliki `clu_*.xml` i `module_*.xml` | aktualizacja OM nadpisuje katalog interfejsów; wymagałoby to ingerencji w każdą instalację OM; moduły z katalogu OM dają to samo |
| openClu jako zdalny klient CLU | nie jest wtedy CLU |
| Gate_HTTP | dodatkowy przeskok, brak obiektów w OM |
| Starsza wersja `CLU_ZWAVE_2` (fwApiVer < 0x203) | brak korzyści, mniejszy zestaw funkcji |
| `nil` dla obiektu bez wtyczki | przerywa wczytywanie `om.lua` (D-18) |
| Tryb jawny discovery, zmiana IP przy discovery albo `refresh_modules`, aktualizacje firmware z OM | D-09, D-06, rozdz. 1 |
| Dynamiczne ładowanie wtyczek | ESP32 nie ładuje kodu w trakcie pracy; rejestr w czasie kompilacji jest prostszy i testowalny |
| Obiekty Z-Wave | openClu ma tylko moduły TF-Bus i czujniki `ONEW_SENSOR` na module-hubie (D-22) |
