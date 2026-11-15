# Integracja z Grentonem – openClu jako CLU z wtyczkami urządzeń

Projekt mechanizmu i etapowy plan wdrożenia. Dokument jest wiążący dla implementacji: każda
wartość protokołu ma tu źródło, każda niewiadoma ma przypisany pomiar, a kod powstaje dopiero
wtedy, gdy wszystko, od czego zależy, jest potwierdzone.

Stan: projekt, wersja 2.2 (2026-10-06) – etap 1 zamknięty dla 2.1 (pomiary w
[grenton-pomiary.md](grenton-pomiary.md), przebiegi 1–6). Próba 2.1 na openClu
(2026-10-07): `om-sim` i Object Manager zaliczone, w OM widać moduł IO 8/8.
Ruch testowy idzie projektem `docs/non-free/grentonProjekt/test.omp` (openClu: `CLU100000002`).
Projekt produkcyjny operatora (`.omp` w `docs/non-free/grentonProjekt/`) to instalacja produkcyjna: tylko nazwy obiektów, bez ramek i bez jej klucza.
openClu jest **zwykłym CLU** (`CLU_ZWAVE_2`), a urządzenia
(moduły, obiekty wirtualne) dochodzą jako **wtyczki**. Wersja 1 (emulacja przekaźnika
`CLU_WIFI_RL`) – odrzucona, rozdz. 12. Uwagi z dwóch niezależnych recenzji (wersji 1 i 2)
są wprowadzone. Firmware bazowy: 0.1.17.

## Spis treści

1. [Cel i zakres](#1-cel-i-zakres)
2. [Źródła i poziomy pewności](#2-źródła-i-poziomy-pewności)
3. [Fakty, na których opiera się projekt](#3-fakty-na-których-opiera-się-projekt)
4. [Decyzje architektoniczne](#4-decyzje-architektoniczne)
5. [Architektura docelowa](#5-architektura-docelowa)
6. [Protokół od strony openClu](#6-protokół-od-strony-panelu)
7. [Środowisko wykonawcze Lua](#7-środowisko-wykonawcze-lua)
8. [Wtyczki](#8-wtyczki)
9. [Etapy wdrożenia](#9-etapy-wdrożenia)
10. [Ryzyka](#10-ryzyka)
11. [Zmiany w zasadach projektu](#11-zmiany-w-zasadach-projektu)
12. [Odrzucone warianty](#12-odrzucone-warianty)

---

## 1. Cel i zakres

**Cel.** Dla Object Managera (OM) i innych CLU w instalacji openClu jest **zwykłym CLU**
(`CLU_ZWAVE_2`, ten sam typ co główne CLU instalacji). OM go wyszukuje, nadaje adres i klucz
projektu, wgrywa skrypty, monitoruje cechy i pobiera diagnostykę. Do openClu „podłączone” są
**urządzenia symulowane – wtyczki**: moduły (dla OM wyglądają jak moduły TF-Bus z katalogu OM)
i klasy obiektów (Timer, Storage, …). Wtyczki dodaje się bez zmian w OM i bez zmian w rdzeniu
integracji. openClu wykonuje wgrany `om.lua`/`user.lua` we własnym interpreterze Lua 5.3.

**W zakresie:**

- wykrywanie i przyjęcie do projektu przez OM 1.13.1 (UDP 1234, AES, TFTP 69),
- rdzeń CLU: obiekt CLU, Storage, cechy użytkownika, skrypty, zdarzenia, pętla `SYSTEM.Loop`,
  wywołania między CLU, `clientRegister`/`clientReport`, odświeżanie modułów i konfiguracji,
  pakiet diagnostyczny,
- mechanizm wtyczek oraz wtyczki obowiązkowe i jedna wzorcowa (8.4),
- powiązanie ekranu z obiektami wtyczek, cechami użytkownika i obiektami na innych CLU,
- konfiguracja i diagnostyka integracji przez WWW.

**Poza zakresem** (uzasadnienie w [12](#12-odrzucone-warianty)):

- aktualizacja firmware CLU i modułów z OM – openClu ma własne OTA,
- obiekty Z-Wave (lista zawsze pusta – D-22), chmura Grentona, aplikacja mobilna,
- MQTT jako integracja z chmurą; komunikat MQTT może być podpięciem portu modułu TF-Bus (D-22),
- konsola telnet CLU, monitor pakietów (`monitor_*`), pomiary (`req_gen_measurements`),
- własne pliki interfejsu XML w OM, emulacja magistrali TF-Bus (RS-485).

---

## 2. Źródła i poziomy pewności

| Skrót | Źródło | Uwagi |
|---|---|---|
| **DISC** | `homeProjects/cluScripts/clu-firmware/reference/discovery-tfbus-wifi.md` (rozdz. 2.5–2.7, 3, 5, 7) | protokół i katalog modułów; układy bajtów brane stąd |
| **AUD** | `clu-firmware/verification/*.md` | werdykty audytów |
| **DUMP** | `non-free/clu-firmware/code/topics/*.c`, `useful-source.c`, `useful-asm.txt`, `dump/dump_CLU_ZWAVE_2-19-1-3-5.13.02-2419` (`dump:N`) | firmware **`CLU_ZWAVE_2`** 5.13.02 – ten sam typ, który emuluje openClu |
| **OMX** | `cluScripts/OM/OM-1.13.1/configuration/com.grenton.om/device-interfaces/*.xml` | interfejsy CLU, modułów i obiektów |
| **OMJ** | `cluScripts/OM/OM-1.13.1/plugins/com.grenton.om_1.13.1.262202.jar` oraz zagnieżdżony `lib/object-manager-fx-1.0.0.jar` (widok firmware i diagnostyki) | skompilowany OM (źródeł Javy brak; napisy i nazwy klas) |
| **SNAP** | `cluScripts/OM/OM-1.13.1/workspace/<projekt>/diagnostics/<SN>/` | pliki zapisane do urządzeń (`_W_`) i odczytane (`_R_`); 220000001 = główne CLU, 521000634 = Gate_HTTP, 370000846 = przekaźnik Wi-Fi |
| **CB** | `homeProjects/cluBridge/src/grenton/` | klient CLU w Node.js, produkcyjny – fakty [S] |
| **PANEL** | ten projekt | stan 0.1.17 |
| **CAP** | `docs/tf-bus/seria1/c0000NN.bin` + `docs/tf-bus/README.md` | capture of the house TF-Bus, 2026-10-23 19:57–20:19 UTC (t = s from file 1), sniffer 0.5.18 |

Poziomy: **[P]** potwierdzone w kodzie albo snapshotcie, **[S]** potwierdzone na sprzęcie (CB, CAP),
**[N]** niepewne – ma pomiar `P-xx` i blokuje tylko to, co od niego zależy.

Kopia analizy oryginalnego sterownika leży w tym repozytorium:
`docs/clu-firmware/` (odzyskane źródła, ASM, indeks). Zanim implementujemy
zachowanie CLU, najpierw sprawdzamy tam, jak robi to oryginał. Kodu z analizy nie przenosimy
do firmware openClu — piszemy własny, który zachowuje się tak samo.

GATE MODBUS (CLU_GATE_MODBUS, hwType 0x12, fwApiVer 0x578): its firmware is encrypted (Z-521), so its behaviour is
taken from the OM XML and the user manual only, in `docs/gate-modbus/` (`modbus.md`: identity, the GATE CLU object,
Timer v2, the Modbus RTU/TCP master and slave objects, each statement with its XML or manual source; open points
Z-531…Z-539). Read it before any GATE mode work.

---

## 3. Fakty, na których opiera się projekt

Bajty ramek: DISC 3.3–3.11 (opisane z perspektywy urządzenia Wi-Fi, ale wyprowadzone z firmware
`CLU_ZWAVE_2` – protokół UDP jest wspólny).

### 3.1 Tożsamość, moduły, parowanie

| Id | Fakt | Źródło |
|---|---|---|
| F-01 | OM przyjmuje CLU, gdy `fwType/fwApiVer/hwType/hwVer` dokładnie pasują do `<CLU>` w XML. Główne CLU instalacji: `CLU_ZWAVE_2`, `3 / 0x203 / 0x13 / 1`, firmware `5.15.24-2635` (operator 2026-10-25: production runs 5.15.24; OM `FirmwareVersion` `05.15.24-2635` read 2026-10-08, P-19b; the SNAP of 2026-07 had `5.15.12-2607`); `fv203` to najnowsza wersja `CLU_ZWAVE_2` w OM 1.13.1 (XML `fv1f8`…`fv203`) | SNAP `220000001/config.txt`, `config.json`; P-19b; OMX `clu_ZWAVE_2_ft00000003_fv203_ht00000013_hv00000001.xml` [P] |
| F-02 | XML `CLU_ZWAVE_2 fv203`: bez `className` (klasa CLU), `cipher=true`, `accept_tftp/udp=true`, `accept_tcp=false`, `maxObjects=400`, `maxTfBusModules=48`, `maxZwaveModules=231`, `maxIOMs=64`; **aktywnych** (poza komentarzami XML) 31 cech, 10 metod, 7 zdarzeń; obiekty wirtualne: Timer, Calendar, Scheduler, PIDcontroller, Thermostat, Push, SunriseSunsetCalendar, PresenceSensor, EventScheduler, MultiFanACThermostat, Statistics, StatisticsPulse; sekcja `<modulesVersionConstraints>` (DIN 421, DOUT 500, DIMM 500, MODULE 500) – znaczenie [N → P-20] | OMX jw. [P] |
| F-03 | `config.txt` CLU: 7 linii nagłówka (`00000000`, SN `%08x`, MAC z dwukropkami, fwType, fwApiVer, hwType, hwVer – hex8), potem linie urządzeń: TF-Bus `<SN>:<hwType>:<fwType>:<fwApiVer>` (bit 7 `hwType`/`fwType` wyzerowany), 1-Wire `<SN>:ff:28:03`, Z-Wave `<SN>:<12 hex>:0:ff`; separator `\r\n`. openClu generuje tylko linie TF-Bus | SNAP `220000001/config.txt` (43 linie), DISC 2.5, `_verify/01-firmware.md:220` [P] |
| F-04 | OM przy wykrywaniu czyta `a:\config.txt`; moduł dopasowuje do `module_*.xml` po `hwType` (`typeId`) i parze `fwType/fwApiVer`; brak dopasowania = moduł nieobsługiwany. Obiekty `mm_<SN>` w `om.lua` odpowiadają 1:1 liniom modułów `config.txt` (36 ↔ 36) | DISC 2.5, 2.6; SNAP `220000001` [P] |
| F-05 | OM nie wgrywa `config.txt`/`config.json`; urządzenie je generuje | DISC 3.8, AUD 9 [P] |
| F-06 | Parowanie: OM prosi o **„Secret Key” z etykiety** (komunikat `message_errorLength` przy złej długości; 8 znaków wg AUD 4 – dekompilacja `dialogs/N`), zapamiętuje go per SN (`key.properties`); z niego i `m.cR` powstaje klucz prywatny, którym OM wysyła klucz projektu | OMJ `object-manager_pl.properties`, AUD 4, DISC 3.2, 3.12 [P] |
| F-07 | Stałe fabryczne: trzy `byte[16]` w `com.grenton.om.m` (`cP`, `cQ`, `cR`), identyczne z firmware CLU (`cR` = `key_init`, `dump:251983`; `cP`/`cQ` w obrazie flash 0xeff86/0xeff96 = dane startowe `aes_key_Grenton`/`aes_iv_Grenton`) | OMJ, DUMP; porównanie skryptem bez wypisywania wartości [P] |
| F-08 | `config.json` CLU: `sn, mac, hwType, hwVer, fwType, fwApiVer, fwVer, status, tfbusDevices[{sn, hwType, hwVer, fwType, fwApiVer, fwVer, status}], zwaveDevices`; prawdziwy IO_MODULE_DIN_8 raportuje `hwVer 1`, `fwVer "2.0.2"` | SNAP `220000001/config.json`, DISC 2.5 [P] |
| F-09 | Diagnostyka: OM wysyła `req_diagnostic_refresh`, CLU generuje plik i odpowiada `resp_diagnostic_refresh:<sesja %08x>:SUCCESS` / `…:ERROR:1` / `…:ERROR:2` (bez IP; żądanie `req_diagnostic_refresh:<IP OM>:<sesja>` bez `\r\n`, OM czeka 5 s), OM pobiera TFTP **`m:\DIAGNOSTIC_PACK.JSON`**. Plik: `sn, status, ipAddress, cloudConn, voltage, hwType, hwVer, fwType, fwApiVer, fwVer, tfbusDiagnostic[{sn, status, voltage, fails, banned, hwType, hwVer, fwType, fwApiVer, fwVer}], zwaveDiagnostic[]` | OMJ fx (`GetTFTPDiagnosticDtoRequest`, `TftpConstants`), DUMP `diagnosticPackRefresh` (`useful-source.c:13716-13750`), SNAP [P] |
| F-09a | Odświeżenie konfiguracji: OM (widok firmware) wysyła `req_refresh_config`, CLU generuje `CONFIG.JSON` i odpowiada `resp_refresh_config:…`, OM pobiera TFTP `a:\CONFIG.JSON` i porównuje `fwVer` (wzorzec `\d+[.]\d+[.]\d+…`) | OMJ fx (`GetDevicesStructureTask`, `RefreshConfigRequest`, `CluConfigDto`, `TfBusConfigDto`, `FwVersion`), DUMP `useful-source.c:11251-11255` [P]; skutek porównania dla openClu – [N → P-20] |
| F-09b | Odświeżenie modułów: odpowiedź `resp_refresh_modules` wysyłana z pętli po `create_config_file` po `100 × (ms % 100) + 1` ms (jak discovery, F-13; odliczanie stoi, dopóki czeka odpowiedź discovery – `else if` w `Udp_TimerEvent`), **rozgłoszeniem** 255.255.255.255 na port źródłowy żądania, sesja 0; przy innej podsieci CLU zmienia IP (openClu nie – D-06) | DUMP `useful-source.c:11444-11460`, `13189-13192`, `13820-13826`, `11129-11140` [P] |
| F-68 | Odpowiedź na `req_set_clu_ip` (handler `PROT_SET_IP_REQ`): CLU **zawsze** odpowiada `resp_set_clu_ip:<SN>:<IP>`, gdzie `<IP>` to adres, który faktycznie ma po próbie przyjęcia (`UDPS_MYIPADDR`). Gdy przypięcie nowego adresu się nie uda, CLU przypina adres domyślny (`MYNET_IPADDR`) i nim odpowiada. Gdy SN się nie zgadza – brak odpowiedzi. Odpowiedź idzie na adres i port nadawcy. | DUMP `useful-source.c:11150–11180` (obsługa), `:11480–11492` (`UDPs_SendSetIpResponse`, dump 361254–361330) [P] |
| F-69 | Progi zdarzeń DIN: `OnShortPress` – naciśnięcie 500–2000 ms, `OnLongPress` – dłuższe niż 2000 ms, `OnClick` – krótsze niż 500 ms. Źródło to wyłącznie opisy zdarzeń w pliku interfejsu modułu; w odtworzonym kodzie CLU stałych `LDIN_SHORT_PRESS_TIME` i `LDIN_LONG_PRESS_TIME` nie ma. Opis `OnClick` rozmija się z kodem CLU (Z-20) | OMX `module_2_0_IO_MODULE_DIN_8_fv02_02.xml` (opisy zdarzeń 3, 4, 6), DUMP `objects-io-automation.c` (`lDinClass_SendOnChangeEvents`) [P] |
| F-70 | `OnHold` DIN (callback timera `on_timer`, krok `LUATIMER_DELAY` = 100 ms): gdy `Value` > 0, licznik rośnie o 100 ms; od licznika ≥ `ROUND_INT_TO(HoldDelay, 100)` zdarzenie idzie, gdy `(licznik − zaokrąglone HoldDelay) % ROUND_INT_TO(HoldInterval, 100) == 0`, czyli pierwszy raz po `HoldDelay`, potem co `HoldInterval`. `ROUND_INT_TO(v, t) = (v + t/2) − ((v + t/2) % t)`, zaokrąglenie połowy w górę. Wartości startowe: `HoldDelay` 1000, `HoldInterval` 500 (`lDinClass_Init`). `HoldInterval` zaokrąglony do 0 daje dzielenie przez 0, wynik reszty na tym procesorze to dzielna, więc zdarzenie pada tylko raz | DUMP `objects-io-automation.c:585-597` (`on_timer`), `lDinClass_Init`, `useful-asm.txt:20197-20243` i `ROUND_INT_TO` w `dump_CLU_ZWAVE_2-19-1-3-5.13.02-2419:276478-276492` [P; skutek dzielenia przez 0 – [N]] |
| F-108 | (capture 2026-10-23) The house TF-Bus runs at 115200 baud 8N1: 0 XOR errors, no framing / parity flag in 1365 s | CAP c000001–c000015 [S] |
| F-109 | (capture) Steady polling: only STATUS `AA addr 04 XOR` round robin 1 → 24, one request in flight; poll period 131 ms per address (24 modules); slot to the next STATUS in whole ms (3 ms SmartPanel ACK, 4 ms touch panel / LED / ANALOG_DIN / IO_FM / FM modules, 6 ms IO8 and dimmer, 7 ms roller); 15.3–15.9 ms pause after address 24; no FORCE_GET_STATUS, PING, SEEK, broadcast or Distributed Logic frame in 1105 s; no unsolicited module frame | CAP c000001–c000012, README §4 [S] |
| F-110 | (capture) No reply → the same STATUS again 21 ms later, further retries 33 ms apart (up to 3 seen), then the next address; a corrupted reply is retried the same way; no module was detached | CAP c000001 t = 28.126, 93.057; README §4 [S] |
| F-111 | (capture) CLU 5.15.24 (operator 2026-10-25: production runs 5.15.24) sends every module command as a 0xF0 record frame (SET_OUT_ON/OFF 08/09, SET_ROLLER_POSITION 0x16, SET_RGB 05 / SET_RAMP 06, SET_VALUE 0x0D, start-up configuration), one ACK per frame also with 2–4 records; a command burst goes right after the current STATUS transaction (2–15 ms), frames 3–4 ms apart, then polling continues with the next address; an input change seen in a status reply produces its command 3 ms after that reply; an output already off is switched off again (Lua timer every 60 s) | CAP c000001 t = 4.814, 23.069–23.072, 47.494–47.628; c000008 t = 694.754, 700.604 [S] |
| F-112 | (capture) STATUS replies per module type: IO8 DI + DO (+ supply when changed); DIMMER_MOSFET_DIN hw 1 only DO bit_nr 16 = target ‰; ROLLER_SH_DIN_3 9 of 10 relay mask + 3 × `16 03 00 ch % slat°`, every 10th supply (+ `05` power); LED_RGBW_DIN supply only when no `04 02 08 ch val` channel record; touch panels `06` key mask always + `02`/`07`/`08` on change; ANALOG_IN_DIN one record per poll (7 × u16 every third poll, 1-Wire value) or ACK; SmartPanel ACK or one 13-byte block; DIGITAL_INPUT_MINI_FM / LED_RGBW_FM DI (+ 1-Wire, supply, RGBW) | CAP c000001–c000008, README §3 [S] |
| F-113 | (capture) PowerSupplyVoltage of the real modules 23.56–24.97 V, each module its own value, u16 in 1/100 V (F-81) | CAP c000001–c000008, README §4 [S] |
| F-114 | (capture) SmartPanel 6.1.8 (fwApiVer 6) thermostat page: one object request per poll (block type 3: `[0]` 1 get / 2 set, `[2]` page, `[3]` object, `[4..5]` feature, `[6..9]` value), single gets 8, 14, 6, 12 every 3.3 s, no group get; the CLU answers a get with PANEL_31 `13 <block 0..5> value LE32 02 0…` in the same slot, a set gets none | CAP c000001 t = 37.29–46.56, README §4.2 [S] |
| F-115 | (capture) Bus address = slot of the CLU module list: SETLOCADDR SN → address is the same at every start-up and discovery and goes out in address order whatever the SEEK reply order; the house map (README §2) equals the config.txt order of 2026-10-04 for 1–22, 23/24 swapped (Z-807) | CAP c000013 t = 1141.136, c000014 t = 1226.749 [S] |
| F-116 | (capture) Restart of a configured CLU: polling stops 0.66 s before `AA FF 07 52`; 4.06 s silence; FORCEASK `AA FF 2A 7F` (all modules ACK at once, repeated 20 ms later until one clean ACK); SETLOCADDR × 24 from the stored list without SEEK (9 ms apart, ACK or MODULE_HUB record from hubs); one STATUS round; 1WIRE_DISC per hub until an all-zero ROM; REQ_2_0 configuration of every module; GET_VER × 24; SmartPanel configuration (SETKEYBOARDMODE × 16, PANEL_30 Label / IconA / IconB per key, PANEL_31 settings, page fields, DL groups, SETSENSITIVITY) twice; 131 ms polling 11.1–11.4 s after RESET | CAP c000013 t = 1137.066–1148.457, c000015 t = 1310.933–1321.998, README §8.1 [S] |
| F-117 | (capture) OM discovery: RESET, 230 ms, SEEK, 1016 ms collect, SETLOCADDR to the modules heard (3 ms apart, missing addresses skipped), SEEK again 13 ms later; 3 SEEK rounds in all (the last without a reply), then 1WIRE_DISC, GET_VER × 24, polling without the module configuration until the next restart; SEEK replies collide without handling (lost ones answer the next round); LED_RGBW_FM adds hwVer to its SEEK reply | CAP c000014 t = 1225.502–1230.108, README §8.2 [S] |

### 3.2 Transport i klucze

| Id | Fakt | Źródło |
|---|---|---|
| F-10 | AES-128-CBC/PKCS5; pary klucz/IV: fabryczna (`cP`/`cQ`), prywatna (`mix(cR, Secret Key)` + IV urządzenia), projektu | DISC 3.2 [P] |
| F-11 | Odbiór: odszyfrowanie bieżącym kluczem; gdy typ nieczytelny, a bieżący nie jest fabryczny – drugie podejście fabrycznym, wtedy tylko `req_discovery_clu`. Brak trybu jawnego | DUMP `UDPs_NewMessage_unsafe` (`dump:359269`), AUD [P] |
| F-12 | Typ ramki po nazwie pierwszego segmentu (< 40 znaków); przesunięcie o 50 B tylko przy `[32]==':' && [49]==':' && [50]=='r'`; znak spoza 32..126 (poza `\r\n`) przed separatorem = odrzucenie | DUMP `Prot_ReadFrameType`, `Prot_MessageIsEncrypted` [P] |
| F-13 | Odpowiedź na discovery po `100 × (ms % 100) + 1` ms (1…9901 ms, odliczanie co 10 ms), z pętli Lua, po wygenerowaniu `config.txt`; jedna oczekująca odpowiedź. OM nasłuchuje 30 s | DUMP (`useful-asm.txt:44742-44756`, `55770-55800`), DISC 3.4 [P] |
| F-13a | CLU nie sprawdza fazy: obsługuje każdy typ odszyfrowany bieżącym kluczem; po discovery przełącza się na klucz prywatny i do `set_key` albo restartu jest „głuche” na klucz projektu. **Każde rozgłoszone discovery działa tak na wszystkie CLU w sieci** – dla SN obecnych w projekcie OM sam kończy przebieg (DISC 3.3), dla pozostałych – nie | DUMP (`protocol-transport.c:533-700`, `useful-source.c:11425-11441`), DISC 3.3 [P] |
| F-14 | CLU z innej podsieci niż OM nadaje sobie losowy adres w podsieci OM | DUMP [P] – openClu tego nie robi (D-06) |
| F-15 | Discovery → klucz prywatny + IV urządzenia; `set_key` → projektu (od odpowiedzi); zapis trwały przy `req_start_ftp` | DISC 3.4–3.7, AUD [P] |
| F-16 | Ramki wychodzące: sesja `%08x`, bez `\r\n`, `resp:OK` dokładnie; bez IP w nagłówku: `resp_discovery_clu`, `resp_set_clu_ip`, odpowiedź `set_key`/`start_ftp`, `resp_check_alive:<sesja>`, odpowiedzi diagnostyczne. Numery typów w enum firmware różnią się od DISC 3.13 – tylko nazwy | AUD 6, `useful-asm.txt:14401`, `14616-14626`, `useful-source.c:10992-11008` [P] |
| F-17 | Wejście: sesja OM 6 znaków hex, CLU czyta `%8x`; OM dokleja `\r\n`; CB wysyła 8 cyfr dziesiętnych i `;` – CLU 5.x przyjmuje | AUD 6, CB `protocol.js` [S] |
| F-18 | `req_tftp_stop` → odpowiedź jak `start_ftp`. Stała OM `req_stop_ftp` jest martwa (bez wywołań) | DUMP, DISC 3.13 [P] |
| F-19 | Kopie `_W_` w OM mają LF, odczyty `_R_` z urządzeń CRLF (+1 zakończenie linii) – przekaźnik i główne CLU. Przyczyna [N → P-08] | SNAP `370000846`, `220000001` |
| F-20 | „Pobierz paczkę diagnostyczną”: `CLU<SN>:execute(6, "debug")` (DumpDebug), potem TFTP `main.lua`, `user.lua`, `om.lua`, `config.txt`, `CONFIG.JSON`, `debug.bin`; błąd pliku tylko logowany. `cloud-public.crt` czyta wysyłka konfiguracji (P-13), `diagnostic_pack.json` – widok diagnostyki (F-09) | SNAP `220000001/*`, OMJ `transferconfig.n`, pomiary przebieg 5 [P] |
| F-71 | TFTP CLU (`req_start_ftp` → `TFTPSRV_init`) zamyka menedżer `tftpd_manager_process` po `TFTPD_SERVER_TIMEOUT` = 120 000 ms liczonych **od uruchomienia** serwera (nie od ostatniego pakietu; porównanie `>`); kolejne `req_start_ftp` przy działającym serwerze („already running") nie odnawia licznika; gdy plik jest otwarty (`TFTPSRV_check_is_file_open`), zamknięcie czeka, aż się zamknie (`SERVER_CLOSE_TIMEOUT` 1000 ms) | DUMP `tftpd_manager_process` (`dump_CLU_ZWAVE_2-19-1-3-5.13.02-2419:259620-259700`, stała 0x1d4c0 pod 0x91408), `tickstamp_is_timeout` (0x3dea0), obsługa `PROT_START_FTP_REQ` (`useful-asm.txt`, 0xbd372–0xbd3ca) [P]; dokładny rytm sprawdzania po 1000 ms – [N] |
| F-72 | Event handler argument types (`EVENT_ARGS_*`): `NONE` – handler receives only sender (light userdata); `INT` – handler also receives table `{1=int_value}` (one 4-byte element); `FLOAT` – four bytes interpreted as `float`; `STRING` – one text under key `1`.  The sender is a light userdata pointing to the Lua full-userdata block of the object, so `tostring(sender) == tostring(global_object)`.  DIN and DOUT OnChange use `EVENT_ARGS_INT` with the new value.  Dimmer float argument is corrupted (AGENT 8.3); openClu does not implement Dimmer. | DUMP `push_event_args` (`dump:385598–385658`); `useful-source.c:4837, 4962`; AGENT 8.2, 8.3, 13.4 [P] |
| F-73 | Changed in 5.15.24 (0.1.276): the handler numbering has 38 frame types, 36 `req_get_measurementkey` and 37 `resp_get_measurementkey` (new since 5.15.01; loop bound 0x26 in Prot_ReadFrameType N:101703); the request carries the session in field 3 (`%8x`, N:101830 branch 0x24) and is answered `resp_get_measurementkey:<%08x session>:<MeasurementKey or nil>` (FUN_000c2606 N:144308; Prot_CreateFrame N:101553 adds no IP for type 0x25); table in DISC 3.13. 5.13.02 text: `req_reload_scripts` is **not** in the CLU frame type table (DISC 3.13, 36 entries, indices 0–35; absent from `cProt_Text_*` strings at `dump:0x2a3e0`).  It exists only as a dead constant on the OM side (`v.java` dead branch, DISC 3.9 and 3.13 note).  OM always sends `req_reset` in practice.  openClu ignores `req_reload_scripts` (D-11). | DISC 3.9, 3.13; `grenton_frames.cpp:45` [P] |
| F-74 | After a `load_scripts()` failure the CLU calls `LuaRunEmergency()` (dump:445532–445583): tries to open `a:\emergncy.lua` for reading; if absent, writes the built-in script there and loads it. Built-in text (dump:445543): `SYSTEM.Init()\r\nfunction checkAlive()\r\n     return "emergency"\r\nend\r\n\r\nrepeat\r\n        SYSTEM.Loop()\r\nuntil 1==2\r\n`.  The CLU `State` feature (index 2) becomes 3 (`l_local_clu_emergency` called before the emergency script runs).  OM traffic (`req:`, TFTP, discovery) continues normally.  `checkAlive()` returns `"emergency"` instead of the SN. | DUMP `dump:445532–445583` (`LuaRunEmergency`); `useful-source.c:16531–16563`; `reference/overview.md` row `EMERGNCY.LUA` [P] |
| F-75 | The CLU keeps at most 64 Timers: `lTimerClass_Create` takes a slot of a pool of 64 (5.15.24 N:114156, `0x3f < i` → NULL) and `l_base_class_create` answers `nil` for a NULL device (us:4273-4284), so the 65th `OBJECT:new(6)` is `nil`; `on_timer` walks the pool (`CMP R7, #64`, `useful-asm.txt:0x9b81e`), so every created Timer is ticked.  The same pool rule holds for every virtual class except Storage (R-1 of the 0.2.27 virtual-class work).  Corrected 2026-10-14 (0.2.27): the earlier text "the 65th and beyond are silently skipped" was wrong. | DUMP `useful-asm.txt 0x9b81e`; 5.15.24 N:114156 [P] |
| F-76 | `lBaseClass_restoreBaseValueAfter` (`useful-source.c:5007–5016`) schedules a one-shot OS timer directly on the `L_BASE_ITEM` struct field `LDOUT_TIMER`.  There is no shared pool: each DOUT item has its own timer slot.  Calling `SwitchOn(timeout)` on any number of DOUTs simultaneously works without limit. | `useful-source.c:5007–5016` [P] |
| F-77 | Correction (0.1.276): the counter is set to 10 after each check and decremented while non-zero, so the check runs every 11 ticks = 1.1 s (5.15.24 img:0x9774e–0x97782; 5.13.02 the same). Original text: The CLU checks every 1 s (`time_changed_timer` 10 × `LUATIMER_DELAY` = 100 ms; `on_timer` in `useful-source.c:4660–4664`) whether local time jumped by more than 60 s: `abs(local_timestamp − clu_ctx.local_timestamp) > 60` (assembly: `CMP R0, #61; BLT.N @98f5a`).  On first call `clu_ctx.local_timestamp == 0` → no event (guard `CMP R0, #0; BEQ.N @98f5a`).  When the condition is true: raises `L_LOCALCLU_EVENT_VECTOR_ON_TIME_CHANGE` (XML `OnTimeChange`, address 13) and always updates `clu_ctx.local_timestamp`. | DUMP `dump:275966–276005` (`is_time_changed`); `useful-source.c:4657–4664` [P] |
| F-78 | PANEL_BUTTON (`SMART_PANEL_FM_4`) – timing and initial values: `on_timer` fires every 100 ms; when `Value > 0`, `COUNTER += 100`; `OnHold` fires when `COUNTER >= roundedHoldDelay` and `(COUNTER − roundedHoldDelay) % roundedHoldInterval == 0` (same `ROUND_INT_TO` as DIN, F-70).  On release: `COUNTER > 2000` → `OnLongPress`; `COUNTER > 500` → `OnShortPress`; else → `OnClick` (CLU `lButtClass_SendOnChangeEvents`, `dump:282721–282734`).  Initial values (CLU `lButtClass_Init`, `dump:282598–282601`): `Mode = 0` (monostable), `Value = 0`, `HoldDelay = 1000 ms`, `HoldInterval = 100 ms` (PANEL_BUTTON uses 100 ms; DIN uses 500 ms).  LED execute methods (CLU `lButtClass_Methods_panel`, `dump:31393`): indices 0, 1, 2 all map to `lButtClass_Show`; indices 3, 4, 5 to `set_text`, `set_icon_a`, `set_icon_b`.  Mode = locked (2) clears Value to 0 on write (`lButtClass_Mode`, `dump:282168`). | DUMP `docs/non-free/clu-firmware/code/objects/smartpanel.c`, `dump:282582–283000`; `docs/non-free/clu-firmware/dump/useful-asm.txt:0x9bee4` [P] |
| F-79 | PANEL_BUTTON LED methods: OM writes `execute(<index>, <set>)` with the `set` attribute of the method in the module XML: `ShowOK` = `execute(0, 0)`, `ShowError` = `execute(0, 1)`, `LedSwitchOn` = `execute(1, 2)`, `RedLedSwitchOn` = `execute(2, 16)`, `LedSwitchOff` = `execute(2, 4)`. Production uses `PAN…:execute(0, 1)`. The generated tables (`lib/clu/clu_xml_tables/src/`) do not carry `set` yet. Bistable mode (`Mode` 1): the value toggles on each press – module behaviour per the manual (ch. XII), the CLU only reads the value the module reports (`lButtClass_Value`, `dump:282142`). | OMX `module_SMART_PANEL_FM_4_fv07_03.xml` (methods, `set=`), PROD `user.lua`, PODR `smart-panel.txt` [P] |
| F-81 | Lua class numbers of the value objects: `OBJECT:new(12, …)` is always `lAnalogINClass` (AnalogIN of ANALOG_DIN and every `PowerSupplyVoltage`), 13 `lAnalogOUTClass`, 23 `l1WireClass` (`ONEW_SENSOR`). AnalogIN (`lAnalogINClass_Init`): curr 0, prev 0, scale 1, min 0, max 24, sensitivity 0.01 V, so `Value` reads 0 before the first report. Module report (vector 2, value in 1/100 V, TF-Bus 2.0 branch): the same value changes nothing; `curr` takes it; only a change from `prev` larger than the sensitivity (strict) raises `OnValueChange` with the scaled value (`EVENT_ARGS_FLOAT`), `OnValueRise`/`OnValueLower`, `OnOutOfRange` outside min/scale…max/scale, `OnSwitchOn`/`OnSwitchOff` when crossing min/scale, `OnInRange` when coming back, then `prev = curr`. `Value` = curr·scale, `Value%` = curr·100/(max/scale), `RawValue` = curr; `MinValue` only below max, `MaxValue` only above min. Methods 0–4 of the CLU table: SetScale, SetSensitivity, SetInertia, SetMin, SetMax. AnalogOUT (`lAnalogOUTClass_Init`): value 0, max 4000, min 0 (DAC steps of 1/400 V), scale 1000; `Value` set: `(uint32)(v·400)`, `OnOutOfRange` and clamping outside min…max, then `accept_new_value` (TF-Bus 2.0): `OnValueChange` (no argument), rise/lower, `OnSwitchOn` when leaving min or 0 (and HOLDVAL = 1, so the next HoldValue steps down), `OnSwitchOff` when reaching min or 0 from above min (and HOLDVAL = 0, next HoldValue steps up) (asm 0xa35ee, 0xa360a; openClu since 0.5.22, Z-830 closed); `HoldValue` steps up while HOLDVAL is 0, down otherwise, and the hold end (300 ms after the last call) flips HOLDVAL before its events; methods 0–5 = setters of features 0–5, 6–9 Hold/Switch/SwitchOn/SwitchOff | DUMP `dump:269960-270020` (class switch), `dump:297964-298665` (`lAnalogINClass_*`, Isr asm 0xa2aba-0xa2cae), `dump:298743-299292` and `dump:299854-299984` (`lAnalogOUTClass_*`, `accept_new_value` asm 0xa35a0-0xa366c), `dump:30987-31026` (method and property tables) [P] |
| F-82 | `l1WireClass`: `l1WireClass_Init` sets value and prev to `UNREACHABLE_STATE` −2550, threshold 10 (1.0 °C), min 0, max 1000, status 0 (DISCONNECTED). −2550 passes `one_wire_is_temperatur_valid` (only 850 and 0x7fff are invalid), so `Value` reads −255.0 before the first reading; `Status` 0, `HubSerialNumber` / `SensorSerialNumber` 0 until the bus reports the identity (vector 7). Reading (vectors 1, 2, tenths of a degree): invalid or equal value changes nothing; `OnOutOfRange` outside min…max; when it moved at least `threshold` from prev: `OnValueChange(value/10)` (`EVENT_ARGS_FLOAT`), `OnValueRise`/`OnValueLower`, prev = value; then `OnConnect` if not connected. Vector 6 connect, 5 disconnect, 9 status byte. Identity (vector 7, 16 bytes): sent by `TFBus_2_0_Action_one_wire_value` only on the sensor's first response, before the reading: `hub_sn` (uint32) = `ident.uaddr` of the TF-Bus hub module, `sensor_sn` (int64) = `serial[i] << (i*8)` for i 0..5 computed in a 32-bit register (shifts of 32 and 40 give 0) and sign-extended (ASRS #31), i.e. the low 32 bits of the ROM serial, negative when bit 31 is set; `SensorSerialNumber` pushes it with `lua_pushinteger` (64 bits), `HubSerialNumber` the zero-extended uint32. The CLU holds 160 1-Wire sensors in one table (`OWR_MODULES_COUNT`) with no per-hub limit; a sensor's address is the low 32 bits of its ROM serial | DUMP `dump:312505-313106` (`l1WireClass_*`, Init asm 0xa9140-0xa9176, Isr asm 0xa9184-0xa931a), `dump:374510-374698` (`one_wire_*`, `CMP #160`), `dump:351654-351760` (`TFBus_2_0_HandleOneWireDiscovery`), `dump:378700-378780` (`TFBus_2_0_Action_one_wire_value`, asm 0xc4f08-0xc4f62), asm 0xa90f0-0xa913e (`l1WireClass_Hub`, `_Sensor_sn`) [P] |
| F-83 | `config.txt` lists the 1-Wire sensors after all TF-Bus modules, with the bytes unmasked (`035f8451:ff:28:03`); CONFIG.JSON lists TF-Bus devices only (24 entries, the 3 sensors are absent). CONFIG.JSON of the production modules: ANALOG_DIN 100000005 hwType 25, hwVer 2, fw 2/1, `1.2.13`; DIGITAL_INPUT_MINI_FM 100000006 hwType 55, hwVer 2, fw 2/1, `1.1.10`. `om.lua`: `mm_56591441 = OBJECT:new(2, 0x035f8451, 0xff, …)`, `ONE2270 = OBJECT:new(23, mm_56591441, 0, …)`; init values are written with `:set()` after the objects | PROD `diagnostics/220000001/config.txt` (2026-10-04), `config.json`, `om.lua:122-141, 517-742, 2843-2847` [P] |
| F-84 | PowerSupplyVoltage of the real DIGITAL_INPUT_MINI_FM 100000006: 23.88 V (last value read by OM). openClu reports this reading, because the CLU treats 0 V as a failure (as P-19 for IO_MODULE_DIN_8) | PROD `system-gm.json`, object `POW6532`, feature `Value` [P] |
| F-85 | Telnet 23 session start: `_io_telnet_open` sends IAC WILL SGA, IAC DO SGA (0xcc282, 0xcc29a); the log child sets the ECHO flag, which sends IAC WILL ECHO, IAC WILL BINARY, IAC DO BINARY (`_io_telnet_ioctl` 0xcc50c); answers: WILL/DO BINARY and SGA accepted once, ECHO accepted unless the other side echoes, other options refused (DONT/WONT), WONT/DONT turn an active option off (`_io_telnet_process_char` 0xcc674); echo only after DO ECHO, backspace as `\b \b`; IAC AYT → `\nRTCS Telnet server online.\n` | DUMP CLU 5.13.02 (`_io_telnet_*`) |
| F-86 | Telnet 23 output (`_io_telnet_write` 0xcc34c): LF → CR LF, CR → CR NUL, CR LF kept; with the client in BINARY (IAC WILL BINARY) 0xFF is doubled and 8-bit bytes pass; without it 0xFF and every byte ≥ 0x80 are dropped | DUMP CLU 5.13.02 (`_io_telnet_write`) |
| F-87 | Telnet 23 input: the log shell (`Shell`, SHELL_MODE_OUTPUT_ONLY, 0xdd7d8) reads lines (`_io_fgetline`: LF or CR or 79 characters); after each line the session ends when telnet logging is off, with `\n\n` + `Terminating shell.\n`; CR followed by a byte other than NUL/LF fails the read (a partial line counts as a line, an empty one ends the session) | DUMP CLU 5.13.02 (`Shell`, `_io_fgetline`, `_io_telnet_process_char`) |
| F-88 | Telnet logging flag (`telnsrv dbg_enabled`): every level write recomputes it (off when both levels OFF, on otherwise); emergency mode sets it on at start (`useful-source.c:16158`); CLU feature 32 `TelnetLogLevelDev` (index 32 of `lLocalCluClass_Properties`, `dump:33048`; not in the OM XML) gets/sets the developer level 0–4 with the line `[CLU] Developer logging level changed to: <NAME>\n` | DUMP CLU 5.13.02 (`telnet_log_set_level`, `lLocalCluClass_TelnetLogLevelDev`) |
| F-89 | 1-Wire sensor loss and return. `l1WireClass_Isr` dispatches vectors 1 and 2 (reading), 5 (disconnect), 6 (connect), 7 (identity), 9 (status byte) (asm 0xa91ba–0xa91d0). Reading: an invalid value or one equal to the stored value branches to the end before the OnConnect check (asm 0xa91e0, 0xa91e8 `BEQ @a9296`), so a sensor that comes back with its old value gets no OnConnect from the reading; only a changed value raises OnConnect after its value events (0xa9282–0xa9294). Vector 5: OnDisconnect and status 0 only when the status is CONNECTED (0xa92ae–0xa92c2); the value is not touched, so `Value` keeps the last reading; a sensor never connected gets nothing. Vector 6: OnConnect and status 1 when not connected (0xa9298–0xa92ac). Vector 9: the same byte changes nothing; leaving CONNECTED raises OnDisconnect; otherwise a 16-bit parameter equal to 1 raises OnConnect; the byte is stored as the status (0xa92d8–0xa9316). Sources: TF-Bus 1.0 (`TFBus_Action1Wire`): status bit 7 of `resp[2]` → vector 5 („1-Wire Sensor %d disconnected”); a reading of 850 (the sensor's power-on value) → vector 6 („!Reconnected!”, no value; 0xb9210–0xb921c); any other reading → vector 2; a report for a known sensor with a Lua object clears its timeout (`one_wire_clear_timeout`); a report for an unknown sensor or one without `isr` returns before that (asm 0xb9190, 0xb91a6); a thermocouple type gives vector 2 through `thermocouple_convert`. TF-Bus 2.0: `ONE_WIRE_VALUE` → `TFBus_2_0_Action_one_wire_value` (identity on the first response, then vector 2, turned into 1 `D_EV_FIRST_UPDATE` for the first response by `one_wire_run_isr`, 0xc3294–0xc329c); `STATE_REPORT` → `TFBus_2_0_Action_state_report` → vector 9 with the state byte the hub module sends (0xc4fa2–0xc4fc4); which byte a hub sends for a lost or returned sensor, and whether the state report comes before the value in a frame, is decided by the module firmware (not in the dump, Z-180). A hub that stops answering: `set_state_one_wire_slaves(module, HUB_IS_UNREACHABLE)` = vector 9 with 3 to each of its sensors (0xba116, 0xc32b6–0xc32f0). `one_wire_process` every 60 s (`CFG_ONE_WIRE_CHECK_TIMEOUT` 60000): a sensor without a report for `CFG_ONE_WIRE_READOUT_TIMEOUT` (0x1d4c0 = 120 000 ms) only sets `force_retrive_status` of its hub (asks the hub for its state again); the CLU raises no disconnect by itself on a timeout | DUMP `dump:312872-313106` (`l1WireClass_Isr`, asm 0xa9184-0xa931a), `dump:350686-350862` (`TFBus_Action1Wire`), `dump:378690-378830` (`TFBus_2_0_Action_one_wire_value`, `TFBus_2_0_Action_state_report`), `dump:379458-379466` (dispatch by `hw_obj_type_id`), `dump:374531-374829` (`one_wire_clear_timeout`, `one_wire_process`, `one_wire_run_isr`, `set_state_one_wire_slaves`), `dump:352790-352830` [P] |
| F-107 | IP fragments and the UDP receive queue (dump 5.13.02 assembly). `IPLOCAL_send` (0xcca66, dump:394526-394594) reads the fragment field of the IP header (`LDRSH [R4,#6]` at 0xccad0, dump:394571, then `LSLS #18`, which keeps MF and the offset) and frees the packet with error 0x1124 when either is set: a fragment never reaches `IPLOCAL_service`, and the image has no IP reassembly (no `IPREASM_*`/`IP_reasm` symbol), so a UDP datagram larger than one Ethernet frame is lost on the CLU (Z-725). `UDP_process` (0xedb4e, dump:468086-468157) hands a datagram to a waiting receive, otherwise queues it on the socket while the queue holds fewer than `_UDP_max_queue_size` (0x700004cc, initialised data; the value is not in the listing) and frees it beyond; the UDP server task reads one datagram per `recvfrom` and serves it before the next (dump:388183) (Z-727). |

### 3.3 Lua i klienci

| Id | Fakt | Źródło |
|---|---|---|
| F-30 | Lua 5.3 (`lua_stringtonumber`, `lua_isyieldable`, 3-argumentowe `lua_resume`); szerokość `lua_Integer` – P-10 | DUMP [P] |
| F-31 | `req:` → `return <treść>` w nowej korutynie; wynik przez `luaHlp_ReadableResult`; brak wyników → `nil`; **kilka wyników → tylko ostatni** (po pięciu `lua_remove` stos to same wyniki, do `ReadableResult` idzie indeks wierzchołka); brak wolnej korutyny → `error`; błąd kompilacji → brak odpowiedzi; błąd wykonania → brak odpowiedzi (`coroutine_man_process` woła zakończenie tylko przy `LUA_OK`) | DUMP `handle_udp_call`, `udp_call_complete` (`useful-asm.txt`, 0xc4146–0xc41ca), `coroutine_man_process` (0x8cbe8–0x8cbfa) [P] |
| F-32 | `ReadableResult`: `f = lua_tonumber`; wartość całkowita (integral value: `floor(f) == f`, also a float such as `2.0`, `1e15`, ±inf; not the Lua integer subtype) → `%lld` of the saturating `__aeabi_d2lz` (≥ 2^63 and +inf → INT64_MAX, ≤ -2^63 and -inf → INT64_MIN), inna (also NaN) → `%.2f`; `true`/`false`; `nil`; tekst bez zmian; inne → `"<typ>: <wskaźnik>"` with the pointer as bare lower-case hex (`table: 701eb5f0`, real CLU 2026-10-18, Z-589); bufor odpowiedzi 2048 B: tekst o `strlen` do 2047 idzie cały, dłuższy – jako pusta wartość (`resp:<IP>:<sesja>:`). CLU czyta datagram do 2047 B (`UDPS_MAX_MESSAGE_SIZE`) | DUMP; bufor: `luaHlp_ReadableResult` (`useful-asm.txt` 0x3cd8c–0x3cda6), datagram: `Udp_Task` (0xc9586) [P] |
| F-33 | `CLUx:execute(0, "<lua>")` – `req:` z wewnętrznym Lua; w korutynie czeka na odpowiedź (`false`/`true`/`nil`/liczba/tekst; brak → `OnNoResponse` i błąd); **poza korutyną wysyła i zwraca `nil`**. openClu wysyła zapytanie aż do rozmiaru ramki UDP (`UDPs_SendReq` przydziela ramkę, `useful-source.c:11538-11570`) i przekazuje do Lua całą odpowiedź `resp:` (`l_remote_clu_call_cont` kopiuje ją do `global_ctx.buffer`, najwyżej 2048 B, `useful-source.c:4736-4760`) | DUMP `l_remote_clu_call(_cont)` (`useful-source.c:4762-4780`) [P] |
| F-34 | `SYSTEM:clientRegister(ip, port, id, {{OBIEKT,cecha},…})` zwraca pierwszy raport (OM oczekuje tekstu `clientReport:<id>:{w1,w2,…}`, inaczej „błąd odświeżania cech”; usunięcie: `SYSTEM:clientDestroy(ip, port, id)` – OMJ `OMLCommand`, `ClientReport`, pomiary przebieg 3); dalej raport co takt tylko przy zmianie tekstu; życie 60 taktów; ponowna rejestracja zastępuje klienta; `error:8` gdy 4. argument nie jest tabelą (istniejący klient o tym adresie i id jest wtedy już usunięty – usunięcie idzie przed sprawdzeniem tabeli); argumenty liczone od wierzchołka stosu; `clientDestroy` zwraca swój ostatni argument (`return 1` bez odłożenia wartości, `useful-asm.txt` 0xcbadc); `SYSTEM:fetchValues({…})` → `values:{…}` bez limitu długości (`strBuilder`, `useful-source.c:14334-14350`); `clientRegister(0,0` → tekstowe podstawienie adresu źródła | DUMP (`useful-source.c:14230-14280`) [P], CB [S] |
| F-35 | Obiekty w `_G` są typu `userdata` | CB `expressions.js` [S] |
| F-36 | `om.lua` CLU: `CLUx = OBJECT:new(0, ip, nazwa)`, `OBJECT:new(1, ip, nazwa)` (inne CLU), `STO99999 = OBJECT:new(44, "STO99999")` (Storage – w każdym `om.lua` klasy CLU, nie w GATE; nazwa wpisana na stałe w generatorze OM), obiekty wirtualne `OBJECT:new(<klasa>, nazwa)`, moduły `mm_<SN> = OBJECT:new(2, 0x<SN>, 0x<hwType>, "<snhex>")`, elementy `OBJECT:new(<klasa>, mm_<SN>, <indeks>, nazwa)`, funkcje zdarzeń + `obj:add_event` **na najwyższym poziomie pliku** (159×), `OnInit` z ok. 1800 wywołań `set`, rejestracje Storage na końcu pliku (23× `STO99999:execute(4\|2, "<cecha>")`). 37 różnych klas, 379 `OBJECT:new` | SNAP `220000001/om.lua` (np. 824, 1645–3463, 3467–3489), OMJ `configurations/i.class` [P] |
| F-37 | `<klasa>` elementu modułu = atrybut `class` w `<object>` XML modułu (IO_MODULE_DIN_8 02/02: class 3 ×8 in, class 4 ×8 out, class 12 ×1 in = PowerSupplyVoltage) – sprawdzone na modułach 0x1E, 0x2A, 0x03, 0x18, 0x1F | OMX `module_2_0_IO_MODULE_DIN_8_fv02_02.xml`, DISC 5.1, SNAP `om.lua:150-182` [P] |
| F-38 | Cechy użytkownika (`x = 0 -- number`, `_type["x"]`) oraz `setVar`/`getVar`/`toboolean` są w **`om.lua`** (główne CLU: 23 cechy), skrypty w `user.lua` (57 funkcji, 92 KB) | SNAP `220000001/om.lua:737-817`, `user.lua` [P] |
| F-39 | `main.lua` CLU: `require "user"`, `require "om"`, `checkAlive()` zwraca SN jako `%08x` (małe litery), `SYSTEM.Init()`, potem `repeat SYSTEM.Loop() until 1==2` | SNAP `220000001/main.lua` [P] |
| F-40 | `SYSTEM.Loop` w jednym obiegu: polecenia Lua, oczekujące `req:`, opóźnione odpowiedzi discovery / `refresh_modules` (z `create_config_file`), `config.json`, GC, korutyny, timery | DUMP `l_system_loop` (`useful-source.c:13181-13209`) [P] |
| F-41 | `OBJECT:new` z nieznanym **numerem klasy** → ostrzeżenie i `nil`; moduł z `OBJECT:new(2, …)` tworzony bez sprawdzania obecności na magistrali | DUMP `lBaseClass_New`, `lBaseClass_createModule` → `TFBus_CreateModule` [P] |
| F-42 | `get/set/execute` z indeksem spoza zakresu → `nil`; `add_event(n, fn)` | DUMP `lBaseClass_*` [P] |
| F-43 | CLU pomija `req:`, dopóki nie jest gotowe (po potwierdzeniu `OnInit`, `dump:275425`); `SYSTEM.Wait` w korutynie zawiesza ją, **poza korutyną blokuje** (`_time_delay`); in emergency mode `req:` is taken only more than 3000 ms after the emergency start, whatever OnInit did (`l_local_clu_is_ready` dump 273402-273420, strict `tickstamp_is_timeout` asm 0x3deac; `l_local_clu_emergency` dump 275920-275932) | DUMP `useful-source.c:13100`, `13166-13178` [P] |
| F-44 | `req_check_alive` → `resp_check_alive:<sesja>` (OM 1.13.1 go nie wysyła). OM sprawdza życie CLU przez `req:<IP>:<sesja>:checkAlive()` co 10 s (odpowiedź: SN `%08x`, F-39), widok firmware – `req:/<IP>:<sesja 8 hex>:checkAlive()` (adres jako `InetAddress.toString()`, bez `\r\n`; OM przyjmuje każde `resp:`) | DUMP, OMJ `CheckAliveLuaRequest`, pomiary P-11 [P] |
| F-45 | Komentarze `-- NAME_CLU`, `-- NAME_IO`, `-- NAME_PERIPHERY` niosą nazwy z OM | SNAP [P] |
| F-46 | (5.15.24, 0.2.26) Storage like `lStorage_*` N:125096-125440 and the store N:151048-151400: user storage in GFS flash, every Set written through; a key is any bytes up to `strlen` ≤ 100 (-3 above), a value has one CLU type byte (0 bool, 1 number, 2 string, 3 integer) and at most 1000 bytes; Set with a key that is not a string or a value that is not bool / number / string → `nil` without an event; result ≥ 0 → OnChange, -1 (GFS write failure) → OnNotStored; RegisterFeature: non-string → `nil`; a global of another type than bool / number / string registers nothing; a stored value is written back to a non-nil global; id = smallest free id from 1; the call returns 0 results; the poll on every CLU poll tick stores at most 25 features in rotating groups and reports a store failure once per episode with the CLU line `[CLU] Storage memory overflow! ...` while telnet logging is on and `[SYS_DEBUG] Storage memory overflow status removed` (developer level 4) after a good round; Erase = GFS format, OnChange and one poll round. Earlier text (5.13): Storage (klasa 44) nie ma XML w OM. Metody (`lStorage_Methods`): 0 `Set`, 1 `Get`, 2 `Delete`, 3 `Erase`, 4 `RegisterFeature`, 5 `RegisterObjectFeature`; firmware utrwala zarejestrowane cechy w takcie zapisu. Odczyt tych cech co 1000 ms (`CLIENTS_POLL_INTERVAL`, `useful-source.c:4621`, `4692-4697`); `Erase` odczytuje od razu (`useful-source.c:8611-8624`). Zdarzenia: 0 `OnChange` po `Set` (także tej samej wartości), po `Delete` usuniętego klucza i po `Erase` z argumentem ≠ 0; 1 `OnNotStored`, gdy `Set` nie mieści się w pamięci (`useful-source.c:8518-8625`, `useful-asm.txt` 0xa86c2, 0xa86d2) | DUMP (`dump:34481`, `useful-source.c:8793-8827`) [P] |
| F-47 | Zdarzenia obiektów działają w korutynach (`lua_cmd_handler_system_event` → `coroutine_man_run`); brak wolnej korutyny → zdarzenie przepada („failed to run event coroutine”). `OnInit` także w korutynie (`on_lua_timer_init`) | DUMP (`dump:385696`) [P] |
| F-90 | (0.2.26, 5.15.24) `loadedlibs` (IMG 0x2637c) opens `_G`, `package`, `coroutine`, `table`, `string`, `math`, `utf8`, `SYSTEM`, `OBJECT`, `log` (= `_G`, `luaopen_llogging` dump:433701-433721) and `global` with `luaL_requiref(..., 1)`; no `os`, `io`, `debug`; `searcher_Lua` loads `a:\<name>.lua` with the chunk `@a:\<name>.lua` and the file name as the loader's second value; `luaL_loadfilex` (N:30903-30930) reads the CLU volumes with the chunk `@<name>`, no BOM or `#` line skip, `cannot open <name>: <strerror>` on an open failure, the console (`=stdin`) without a name. Lua environment of the CLU. `_lua_predefine_constants` pushes the integer 255 as global `ff` before `luaL_openlibs` (dump:445403, 0xe3474). `OBJECT` = `luaL_newlib(lbase_libs)` with six functions: `new`, `add_event`, `set`, `get`, `execute`, `equal` (dump:31324, `luaopen_lbase` dump:271813); through the table the object is argument 1. `lBaseClass_Equal` reads `lua_touserdata(L, 1)` twice, so the answer is always `true` (dump:271773-271810, asm 0x972ea/0x972f4 both `MOVS R1,#1`). `lBaseClass_AddEventHandler`: argument 3 not a function → `nil`, nothing kept (0x970e4 `CMP.W R9,#6`); vector = `(uint_8)luaL_checkinteger(L, 2)`, a vector ≥ 16 → `nil` (0x970fe `CMP R4,#16`); per vector an array of 6 references allocated on first use (0x97126 `MOVS R0,#24`), a seventh callback is dropped (0x9713e `CMP.W R8,#6`); the call always returns `nil` (dump:271466-271560). `require`: stock Lua 5.3 searchers (preload, `searcher_Lua` dump:438074, C, Croot); `LUA_PATH_DEFAULT` = `a:\?.lua;a:\?/init.lua;a:\?.lua;a:\?/init.lua;./?.lua;./?/init.lua` (dump:40115, 0x26710), `LUA_CPATH_DEFAULT` = `a:\?.so;a:\loadall.so;./?.so` (dump:40145); 5.15.24 (0.1.276): `loadedlibs` ends with the library `global` (IMG 0x2637c, opened at IMG 0xc0e78), which puts `getMeasurementKey()` into `_G` (IMG 0xc0e4c: the MeasurementKey text, `nil` when empty) and is `_G` itself in `package.loaded.global` / `global`, `LUA_DIRSEP` "/" (`package.config` dump:40155); not found → `module '%s' not found:%s` (dump:40082) with the stock `\n\tno field package.preload[...]` and `\n\tno file '...'` lines; a found file with a syntax error → `error loading module '%s' from file '%s':\n\t%s` (`checkload`, dump:40042) | DUMP |
| F-91 | Module object (`OBJECT:new(2, SN, hwType, name)`, `lModuleClass_New` → `l_base_class_create`, dump:276353, dump:270415): `lBaseClass_createModule` (dump:270213) picks a pool by the 64-bit hardware type – 0xFF → `OneWire_CreateModule` (pool `OWR_MODULES_COUNT` 160, `one_wire_find_first_free` 0xc31f4), 0x28 → `create_dali_gear_module` (pool `DALI_OBJECT_NR` 128, 0x960a6), a Z-Wave node with that SN → Z-Wave module, otherwise `TFBus_CreateModule` (dump:355062): the first slot of 66 with `enabled == FALSE` (`TFB_MODULES_COUNT`, 0xbb14e `CMP.W R9,#66`), filled with SN, type, ISR and name and enabled. None of them asks the bus or checks the SN for duplicates: a module that is not on the bus gets a full object. Only a full pool gives `NULL` → „OOPS! Unexpected NULL device pointer” → `nil`. The class has no methods (`lModuleClass_Methods` empty) and one feature, index 0 `lModuleClass_Connected` (dump:33310-33314): `set` → `nil`; `get` → `lua_pushboolean(TFBus_Alive())` = `enabled && hasLocalAddress` (dump:276370, dump:349760), so `false` for a module that never answered | DUMP |
| F-92 | DIN `Inertion` (feature 1). `lDinClass_Inertion` (dump:276592-276640): set → `value = (uint_32)luaL_checknumber(L, 3)` (`__aeabi_d2uiz`, 0x99380), `_lDinClass_SetInertion`, result `nil`; get → the stored value. `_lDinClass_SetInertion` (dump:276535-276590): stores the value (`STR R5,[R4,#0x18]`), then sends `(uint8_t)(value / 10)` to the module – TF-Bus 2.0: object `SET_INERTIA` {DI_MASK, channel, byte} in a `TFB_REQ_2_0` request (0x99318-0x99344); older modules: `TFBus_SendReqItem(TFB_REQ_SETINERT, value / 10)` (0x9934a-0x99354). No range check on the CLU side (the XML range 20-500 is OM's). `lDinClass_Isr` sends it again on `D_EV_RECONNECTED` (dump:277045). `lDinClass_Init` starts it at 0 (dump:276853). The filtering itself runs in the module firmware, which is not in the dump (module analysis: IO_MODULE_DIN_8 2.0.2 window ⌊byte/5⌋ samples of 5 ms, DIGITAL_IN_FM 1.1.4 window `(uint8)(byte·10)` ms ≤ 100 (0 → 50) in 2 ms samples, `docs/module-firmware/reference/io-module-din-8.md`, `digital-in-fm.md`). Repeated levels are dropped by `TFBus_2_0_ActionDIN` before `lDinClass_Isr` (5.15.24 N:151679, stored masked bit `item+0x18`) | DUMP |
| F-93 | Bad `main.lua`. `Lua_Task` (dump:445584-445754): RTC time before and after `Lua_Execute(main.lua)`; when `end.seconds − start.seconds < 5` and `a:\main.lua` opens, an existing `a:\bad_m.lua` is deleted, `main.lua` is renamed to `bad_m.lua` and `sys_cpu_reset()`; otherwise (no `main.lua`, or 5 s or more) `LuaRunEmergency()`. `Lua_Execute` (dump:445419-445530) returns after a load error (`luaL_loadfile`) or a run error (`lua_pcall`) of `main.lua`, both saved to the error file; a missing `main.lua` is a load error, so the next start goes straight to emergency mode and stays there until a new `main.lua` (no restart loop). The same rename and reset is in `lSystem_ReadConfigTxt` when `a:\config.txt` is missing (dump:374869-374960) | DUMP |
| F-94 | `a:\WATCHDOG.LOG`. `os_watchdog_expired` stores the expired task and posts a semaphore; `watchdog_monitor_task` (dump:432872-432950) opens `CFG_WATCHDOG_LOG_FILE` with `"a+"`, writes `"[%d-%02d-%02d %02d:%02d:%02d] OS watchdog expired for task [%p] %s\n"` with the local RTC time (`localtime` + `tz_time`), the task descriptor pointer and `TASK_TEMPLATE_PTR->TASK_NAME`, closes the file and calls `sys_cpu_reset()`. MQX `%p` (`_io_doprint` 0x433b2 → `_io_doprint_prt` 0x4397a with 8 digits, flags 0 from 0x42f6e): lowercase hex, leading zeros dropped, no `0x`. The file is never trimmed or removed by the CLU (no size check before the write) | DUMP |
| F-95 | Telnet 24 login (`Shell`, SHELL_MODE_INPUT_OUTPUT from `Telnetd_shell_fn` 0xdd19a; `Shell` 0xdd83e–0xdd9ce): `Login:` (no line break) until a line equals the login, no retry limit, a wrong or empty line prints `Login:` again; then echo off (IO_SERIAL_ECHO cleared, 0xdd8de) and `\nPassword:` until a line equals the password, a wrong one asks for the password again (not the login); the first password check runs on the login line still in CMD_LINE (0xdd91a), so a login equal to the password skips the prompt; after it `\n`, echo on, `\n`. End of input during login prints `\n` at the read and `\n` `\n` after it, then `Terminating shell.\n`. The login and password values are not recorded here | DUMP CLU 5.13.02 (`Shell`) |
| F-96 | Telnet 24 command loop (`Shell` 0xdd9d2–0xddb38): the line still in CMD_LINE after login (the password) runs once as a command line, so `Invalid command.` follows a good login (also `reference/overview.md`); lines starting with `#` are skipped; `!` (or 0xE0 `H`) repeats the previous line, every other line becomes the previous line; words are runs of `isgraph` characters (`Shell_parse_command_line`, dump:268529), the first is lowered (0xdda6e); unknown → `Invalid command.  Type 'help' for a list of commands.\n` (0xddaaa); prompt `a:\> ` (`%s%s> `, 0xddac0); a line ends on CR or LF or after 79 characters and backspace removes the last character when the file has the echo flag (`_io_fgetline` 0xd21b0–0xd21f4); `exit` of the loop prints `Terminating shell.\n`. `help` (`Shell_help`, dump:457252): `Available commands:\n` and each command's short help after three spaces; `help <cmd>` gives its usage, an unknown name prints `Error, command "help" not registered.\n` (ARGV rewritten in place); a help request is exactly `<cmd> help <x>`, short when `<x>` = `short` (`Shell_check_help_request`, dump:268749); `?` (`Shell_command_list`, dump:455978) prints the names `%-8s ` eight per row | DUMP CLU 5.13.02 (`Shell`, `Shell_help`, recovered C in `useful-source.c`) |
| F-97 | The CLU 5.13.02 command table `Shell_commands` (dump line 50024) has no `exit`/`logout` entry: there the shell ends only when the input ends (client disconnect) | DUMP CLU 5.13.02 (`Shell_commands`) |
| F-98 | Telnet 24 read-only commands (texts from the assembly; `puts` is `_io_fputs`, no line break added). Table order (`Shell_commands`, dump line 50024): `?`, `help`, `ipconfig`, `netstat`, `sendto`, `tftpd`, `cd`, `copy`, `del`, `dir`, `format`, `mkdir`, `read`, `ren`, `rmdir`, `boot`, `cls`, `reset`, `version`, `ver`, `mem`, `hexdump`, `mount`, `lsmod`, `testcr`, `set_key`, `setsn`, `getsn`, `test`, `gen_cert`, `update`, `tfbus_ver`, `msg_debug`, `diagnostic_pack`, `force_ask`, `reset_tfbus`, `killme`, Z-Wave, `restore_nvm` (no `reg`: it is only the short help of `version`/`ver`, dump:460273). `cls` prints form feed 0x0C. `version`/`ver`: `%s \n` of `5.13.02-2419-0-gf5b96e5a`. `getsn`: `Aktualny Nr SN: %d\n` (dump:461402). `mem` (dump:460105): `\tSystem allocator:`, `\nAllocator size %d B`, `\nMax allocated: %d B -> %d %%`, `\nCurrent usage: %d B -> %d %%`, a dashes line, then after an SPI test and `fopen("a:\\test","w")` `\t FLASH disk:` `\nDisk free space: %lld B`. `lsmod` (dump:460343): `TFBus modules:`, per module `(%d) @%08x: luac_type %02x, owner %08x (type: %02x) ` + `mclass: %02x, mtype: %02x, firmware: %02x, uaddr: %08x\n`, `TFBus items:`, `1wire modules:` with the `…,\n\t\tsensor type: %02x, tfb_index: %x02, …` line; the config.txt line `<uaddr>:<mclass>:<mtype>:<firmware>` (lSystem_ReadConfigTxt dump:374869). `ipconfig` (dump:458200, 457406): optional device number (only 0), subcommands init/task/dns/staticip/dhcp/autoip/unbind/phyinfo, else `Unknown ipconfig command!`; status lines `Eth#: %d`, `Link: on/off`, `Bind: <ipcfg state>` (init, unbound, busy, staticip, dhcpnoauto, autoip, dhcp, boot – dump 0x83cdc), `MAC : %02x:…`, `IP  :`, `MASK:`, `GATE:`, `DNS1:` (`%d.%d.%d.%d`), `Link status task running/stopped`; in the init state `Ethernet device %d not yet initialized.`; usage after an error. `netstat` prints nothing. `cd` (dump:455791): one argument, `Device "%s" not available`, `Error changing directory %s`, CURRENT_DIR = path after the device, prompt `%s%s> `. `dir` (dump:456510, `_io_mfs_dir_read` 0xe884c): default `*.*` mode `m`; line type starts at 1 and `u`/`m`/`f` set 1/2/3; type 2 `%-12.12s %8lu %02lu-%02lu-%04lu %02lu:%02lu:%02lu %c%c%c%c%c%c ` (8.3 name, size, month-day-year, time, R H S V D A) then `%s\r\n` (long name); type 1 `%cr%c-r%c-r%c-   1 ftp      ftp    %10lu %3s %02d  %4d %s\r\n`; type 3 only the name. `read` (dump:459010): `<file> <bytes> [begin\|end\|current <offset>]`, decimal numbers (`Shell_parse_uint_32`/`int_32`), errors `invalid number of parameters`, `invalid length`, `invalid seek type`, `invalid seek value`, `unable to open file %s.`, `unable to seek file %s.`; output `Reading from %s:\n`, the bytes, `\nDone.\n`; 0 bytes = to the end. `hexdump` (dump:460518): `fopen(argv[1],"rb")`, `Nie mozna otworzyc pliku: %s\n`; per line `%08x  `, `%02x ` with a space before the 9th, then a space, `   ` per missing byte, characters 0x20–0x7e else `.`, `\n`; a full line continues, so a multiple of 16 ends with a blank offset line. `diagnostic_pack` (dump:461614): `\n %s \n` of `cJSON_Print` of the diagnostic body (diagnosticPackPrint dump:387226). Each handler's short/full help text is in the same functions | DUMP CLU 5.13.02 (assembly at the lines named) |
| F-99 | `a:\error_lua.txt` life cycle. Written only by `logging_save_lua_error_file` (dump:433789-433852), called from `Lua_Execute` (dump:445419-445530) after a `luaL_loadfile` error and after a `lua_pcall` error of the script. Removed only by `logging_delete_lua_error_file` (dump:433894-433995: `fopen(LOG_LUA_ERROR_PATH, "r")`, when it opens `fclose` and `IO_IOCTL_DELETE_FILE`), called once per start from `Init_Task` (dump:431923-432339): `tLuaTaskId = _task_create(0, LUA_TASK, 0)`, `_time_delay(1000)` (0xdd676), then `if (l_local_clu_is_emergency())` start `LOGGING_EMERGENCY_TASK` and `telnsrv_set_dbg_enabled(TRUE)`, else `logging_delete_lua_error_file()` (0xdd67e-0xdd698). No other function of the dump writes or removes the file (it is only read, by `logging_read_lua_error_file` dump:433853-433893 for the save and the emergency line; `Lua_Task`, dump:445584-445754, writes only through `Lua_Execute`; calls 0xe34f4 and 0xe353a). So the history survives a start in emergency mode and is removed by a start that is not in emergency mode 1 s after the Lua start; a load that fails later than that check finds the file already removed and starts a new history | DUMP |
| F-100 | Telnet 24 on the production CLU (session captured by the operator 2026-10-13, 10.77.12.100, file `build/telnet24-real-clu.txt`, not in the repository; the capture lost the trailing spaces of every line). After the password the CLU prints `\n`, `\n`, `Invalid command.  Type 'help' for a list of commands.` (the password line runs as a command, F-96) and `a:\> `. `?` lists 46 names in this order: the 5.13.02 table of F-98 with `stat_debug` after `msg_debug` (not in the 5.13.02 dump); rows of eight `%-8s ` cells. `help`: `Available commands:` and three spaces + the short help of each command; `reg` twice (version, ver: `puts("reg\n")`, dump:460273); an empty line for `gen_cert` (`printf("%s\n")` without an argument, dump:461824); `dir [<filespec>] [<attr>]]` with the extra `]` (dump:456510); `stat_debug [on/off]`; nothing at all for `restore_nvm` (no help check, dump:463279), so its three spaces stay before the next prompt. `exit` → `Invalid command.` (F-97). `ipconfig` ends with `Link status task stopped` (`ipcfg_task_status()`, the link task runs only after `ipconfig task start`, dump:457406). `lsmod`: modules `luac_type 0b`, owner type `02`; items `luac_type 01`, owner type = Lua class (DIN 03 / lua_type 00, DOUT 04 / 01, analog in 0c / 08 – the `TFB_ITYPE` of the constructor switch, dump:270500–270860, code 0x96a3c–0x96f64), `parent_module` = the module's `@`; 1-Wire `luac_type 0d`, `sensor type: 28` (`md->rom.family`, dump:351793), `tfb_index: 002` (`%x02` of index 0 = `local_id` of the hub, dump:351802), `parent_module` = its own address (dump:351807), `tfb_parent` = the hub module (dump:351805). `mem` starts with `0` glued to `\tSystem allocator:`: `spidisk_test_spi` prints `DEBUG_PRINTF("%d", dev_ptr->COM_DEVICE->ERROR)` first (dump 0xcfd3a); a failed SPI test prints `SPI FLASH ERROR\n\r` (`spidisk_error_message`, dump 0xcfd2e) and stops; size = `CFG_SYS_ALLOCATOR_SIZE + heap_pools_bytes` (`sys_get_size_of_memory_pools`, 0x3ff7a), max/used = TLSF `max_size`/`used_size` (0x47a8a, 0x47a8e) printed `%d` with `(x * 100) / size` in 32-bit unsigned arithmetic: `-8 B -> 93 %` and `-5880032 B -> 80 %` of 45918912 B. `getsn` `Aktualny Nr SN: 220000001`; `netstat` prints nothing | CLU capture 2026-10-13 + DUMP CLU 5.13.02 (lines named) |
| F-101 | Telnet 24 session on the production CLU (operator observation 2026-10-13): the password is echoed while typed; failed logins have no limit and no lockout; a session has no idle timeout; a second telnet client is accepted at TCP level but gets no output at all until the first session ends, then it gets `Login:` (served in order). Dump 5.13.02: `TELNETSRV_task` sets on the listening socket OPT_SEND_TIMEOUT (3) = 5000 ms, keepalive 1, OPT_CONNECT_TIMEOUT 1000, OPT_TIMEWAIT_TIMEOUT 1000 (`dump:382290-382470`, 0xc67ba..0xc686a); the listen backlog depth is not in the analysis | operator, `build/telnet24-real-clu.txt`; DUMP `TELNETSRV_task` [P] |
| F-102 | Telnet 24 commands and CLU-written files (dump 5.13.02): `Shell_ipconfig` (0xe9388) takes an optional device number, then `init`, `task`, `dns`, `staticip`, `dhcp`, `autoip`, `unbind`, `phyinfo` or `Unknown ipconfig command!`; any non-success return prints the full usage. `Shell_parse_ip_address` (0xe973c): digits and dots, at most 16 characters and 4 parts, another character fails, an address only after exactly three dots with parts up to 255, otherwise 0.0.0.0 and success. `Shell_parse_enet_address`: 17 characters, hex pairs separated by `:`. `staticip` needs address and mask, gateway optional (uninitialised when missing); `dhcp` with a fallback address requires address, mask and gateway (text `Error dhcp command, invalid gateway!`); `autoip` prints its text without a line end and succeeds; the CLU keeps one DNS server (`LWDNS_server_ipaddr`): `add` replaces it, `del` clears only the same address; `ipcfg_task_create` fails with 37 when the task runs; `ipcfg_init_device` on the running interface gives 0xa419; `ipcfg_unbind`/`bind_staticip` give 0x1d01..0x1d03; `Shell_ipconfig_staticip` writes no IParams (binding until restart). `Shell_TFTPd`: `TFTPSRV_init` (0 → `TFTP Server Started.` and the 120 s manager, 0x1140 while running), `TFTPSRV_stop` (0x1141 when not running, else prints `\nTFTP stop!` without a line end, then `TFTP Server Stopped.`). `Crypt_genSecretKey` (0x8d824) fails unless `strlen == 8` and prints `  stary klucz: \n` and `  NOWY klucz: \n` (`Crypt_DBG_PrintKey` is empty). `stat_debug` (operator capture): `Usage: stat_debug [on/off]`, `on`/`off` print nothing, another word `ERROR` without a line end. Files: `create_config_json` runs 1 s after `handle_config_generate` (first `l_system_loop`, `req_refresh_config`: `dump:377399`, `dump:360332`); `create_config_file` (CONFIG.JSON + CONFIG.TXT) before a discovery or refresh_modules answer (`dump:377417`, `dump:377433`); `diagnosticPackRefresh` writes `DIAGNOSTIC_PACK.JSON` (`ERROR:1` RAM disk, `ERROR:2` file, `dump:387256`); `diagnosticPackPrint` (shell) prints a fresh JSON, not the file. `format`: `MFS_Expand_dotfile` (0x959f8) stores the label as 8+3 characters, a..z upper-cased, space-padded; `IO_IOCTL_GET_VOLUME` returns the 11 bytes; `_io_mfs_dir_open` (0xe8780) attribute letters `*` 0x80, `a` 0x20, `d` 0x10, `v` 0x08, `s` 0x04, `h` 0x02, `r` 0x01; `MFS_Attribute_match` (0x95c2c) accepts a volume entry for search 0, 8, `*` and a search with bit 8; `_io_mfs_dir_read` prints the MS-DOS attributes in the order A D V S H R | DUMP [P] |
| F-103 | `ipcfg` bindings and the refresh config delay (dump 5.13.02 assembly). `ipcfg_unbind` (0x8353c): device ≠ 0 → 0x1d02; interface not initialised (state byte `ipcfg_data+0x6c` = 0) → 0x1d03; ipcfg lock busy (`_lwsem_poll`) → 0x1d01; else `ipcfg_unbind_internal_actual` (0x834cc: `DHCPCLNT_release` or `RTCS_if_unbind`, `RTCS_gate_remove`, clears `LWDNS_server_ipaddr` only when it is the DNS server the lease gave) and state 1 `unbound`, result 0 (`Unbind successful.`). `ipcfg_bind_staticip` (0x83618): 0x1d02 / 0x1d03 / 0x1d01 in that order, then unbind, `RTCS_if_probe_and_bind` (fails → 0x1d04, the interface stays unbound), `RTCS_gate_add` only for a gateway ≠ 0, state 3 `staticip`. `ipcfg_bind_dhcp_wait` (0x838e8): device ≠ 0 → 0x1d02; a loop that waits `_time_delay(200)` while the lock is busy and checks the init state (0x1d03) each pass; `ipcfg_bind_dhcp_internal` (0x837a2: unbind, `RTCS_if_bind_DHCP` with option list 1, 6, 3, 66, 67; a failed start → 0x1d04 without a fallback address, with one the fallback path); then every 200 ms `ipcfg_poll_dhcp_internal` (0x8384a) until the DHCP client signals a lease (`ipcfg_bind_dhcp_func`) or a failure (`ipcfg_dhcp_fail_func`); no time limit of its own; a busy lock while polling returns 2. Lease: the lease DNS server replaces `LWDNS_server_ipaddr`, state 6 `dhcp` with a fallback address, 4 `dhcpnoauto` without. Failure: with a fallback address `ipcfg_bind_autoip_internal_actual` (0x83640: probe and bind, on a conflict the next host address, up to 256 tries; state 6), else 0x1d04. Probe (`RTCS_if_probe_and_bind` 0x8519e): `IPIF_bind` with the probe flag (0xef7f6: a non-contiguous mask → 0x1506, a host part of all zeros or all ones → 0x1505 – so a /32 never binds; else one `ARP_request` for the address), `_time_delay(500)`, `IPIF_bind_finish` (0xef840: `ARP_is_complete` for the address → 0x1633, else the direct routes); any failure makes the caller's bind fail. Fallback sequence (0x836a0..0x836bc): the next address is `(ip & mask) | ((ip + 1) & ~mask)` (host part + 1, wrapping inside the network), written back to the fallback address; 256 addresses in all, the given one first; with mask 255.255.255.255 and an odd address the inner loop never ends. The RTCS DHCP client (`DHCPCLNT_send` 0xee168) resends DISCOVER after 4 s doubling up to 64 s (±1 s random) and calls its failure callback only from its state 8 after the 64 s step (0xee200–0xee210); when that state is reached is not resolved (hypothesis: a request for a known address). None of the three writes IParams (F-102). `ipcfg_add_dns_ip`/`del_dns_ip` (0x83474, 0x8348e) fail only before the interface is initialised. Refresh config: `handle_config_generate(true)` (0xc453c) sends `TFBus_ver_request`, sets the CONFIG.JSON request and calls `_time_delay(1500)` in the UDP receive task, then `UDPs_SendRefreshConfigResponse` (0xbd504) reads the CLU address (`IParams_All`) and sends the answer; CONFIG.JSON follows 1 s after the request in `l_system_loop` (F-102) | DUMP `dump:228945-229530` (ipcfg), `dump:468792-468900` (DHCPCLNT_send), `dump:360325-360345` and `handle_config_generate` (0xc453c) |
| F-104 | Telnet 24 paths and the Z-186 questions the dump answers (5.13.02 assembly). `_io_get_dev_for_path` (0x8ae48): a device is a run of printable non-space characters ending with `:` that `\` or `/` follows (`m:\X`); `m:` or `m:X` name no device, the current device is used and the whole text is the path. `_io_get_fs_by_name` (0x8acc0) compares with `strcmp` (case-sensitive). `_io_rel2abs` (0x8aeec): a path without a leading separator starts after `CURRENT_DIR`; empty names are skipped, a name starting with `..` removes the last one and fails at the root (error 12), any other name starting with `.` is skipped; `Shell_cd` (0xe810c) checks the result with `IO_IOCTL_CHECK_DIR_EXIST` and keeps it as typed. `MFS_Parse_Out_Device_Name` (0x8f91e) drops everything up to the first `:`; `Shell_dir` (0xe861c) lists the current file system after `IO_IOCTL_CHANGE_CURRENT_DIR` to `CURRENT_DIR` (`Error, directory does not exist.`); MFS paths accept `\` and `/` (`MFS_Parse_next_filename` 0x95c78); `MFS_Create_subdir` writes `.` and `..` first; `_io_mfs_dir_read` prints `D` / `d` for a directory. `MFS_Delete_file` (0x935a8) refuses attribute 0x19 (read-only, volume, directory); `MFS_Remove_subdir` refuses the MFS current directory (cluster compare 0x92836); `Shell_rmdir` sets that directory to `CURRENT_DIR` first. `_io_fopen` (0x14244) opens through the device whose name is a prefix of the text (case-sensitive), so `hexdump` needs `a:`/`m:` and MFS takes the rest after its current directory. `_io_fseek` (0x42dc6) fails only before the start; `MFS_Move_file_pointer` (0x917a4) moves a position past the end back to the end and sets EOF; `MFS_Read` sets EOF only on a short read, so `Shell_read` prints the EOF of the last `fgetc` as a byte 0xFF when the file ends before the count (or the count is 0). `Shell_mem` opens `a:\test` with `"w"` (an empty file). `TFBus_CreateModule`, `TFBus_AddItem`, `OneWire_CreateModule` take the first free slot and are called only from the Lua object constructors (`lBaseClass_createModule` dump:270211), so the `lsmod` index is the creation order of the objects of `om.lua`. `Shell_crypttest` (0xea6dc) calls no cipher: the "decrypted" buffer is uninitialised heap. `Shell_setSN` copies `CLU_Pwd` from the address equal to the second hex character of the key text (`LDRB [SP,#9]`, 0xeaa68). `diagnosticPackPrint` uses `cJSON_Print`. `TFTPSRV_open_device` (0x90bc6) reads with `RTCS_io_open` (fopen of the name) and writes into a 5 MB RAM buffer under the name | DUMP (addresses named) |
| F-105 | Telnet 24 stage B answers of the dump (5.13.02 assembly; 5.15.24 image for `stat_debug`). `MFS_Rename_file` (0x9369a): both paths parsed (`MFS_Parse_pathname`, a missing directory 0x3003), a name starting with `.` 0x3057, the new name existing 0x3050, the old one missing 0x3002, a volume entry 0x301d; same parent cluster → plain rename; another parent → the names must be equal (`MFS_strcmp` 0x95ccc, case-sensitive on the typed text) else **0x3098** (0x9385c), a read-only entry 0x3005, then the entry moves. `MFS_Find_first_file` (0x92aaa): an empty name 0x3057 (`dir m:` prints nothing); `MFS_Parse_pathname` takes the component before one trailing separator as the name and the search text after it is empty, so `MFS_Find_next_slave` compares only the 8.3 key (`MFS_Check_search_string_for_8dot3("")` true, `MFS_Expand_wildcard` 0x9597c: 8+3 bytes, `*` → `?` not consumed, `.`/end → space, a..z upper case; `MFS_Wildcard_match`); an empty name is 11 spaces and matches nothing. `MFS_Find_directory` (0x94d3e): at the root `.` returns the root and ignores the rest of the path, `..` fails; below it `.`/`..` are the real entries, any other name must be a directory. TFTP write: `TFTPSRV_open_device` (0x90bc6) only keeps the name and a 5 MB buffer for a WRQ; after the last DATA (< 512 B) the file is opened (`RTCS_io_open` 0x90e1c), written and closed; a failed open or short write answers `_tftp_error_srv` instead of the last ACK and closes the transaction (0x90e5a..0x90e8e). `TFBus_ver_request` (0xba4e6): GET_VER (0xF9) to the enabled modules that are TF-Bus 2.0 (`check_tfbus_version`: mclass 9, or mtype 2 with mclass ≥ 10) or a SmartPanel (mclass 3) with firmware 5..8, never mclass 9; the answer prints `Module: %d, Version v%d.%d.%d\n` (uaddr, dump:352516) from the TF-Bus task; `Module: %d, in Bootloader\n` for modules in boot. The local address is the pool index + 1 (`create_master_set_local_addr`, dump:352706); `force_ask`/`reset_tfbus` pass `(uint8)` of the number (255 = broadcast) to `TFBus_ForceGetStusReq` (0x0B) / `TFBus_ResetReq` (0x07). `update`: `tfbus_update_request` opens `a:\\TFBUS_UPDATE.FW`, `tfbus_check_file` reads 46 ASCII hex bytes (class, type, hw 2 chars each, length 8, MD5 32 at 14; `strtoul(16)` per field) and the MD5 of the rest; a valid file starts mode 4 of the TF-Bus task (boot set, 1 s, start, 1 s, erase, 2 s, one `%x - %x - %x - %x\n` of the first 4 bytes per 16-byte write, jump ×2, `update_manager_reboot_system`); `Shell_update` prints nothing itself. `msg_debug`: `UDPs_debug`/`mqtt_use_debug`; received `MSG rcv <- \n` `%s \n` `-------\n` (decrypted buffer, dump:359327), sent `MSG send -> \n` … (UDPs_WrapCryptedSend, dump:360809). `sendto` (dump:459717): `Sending to %s [%ld.%ld.%ld.%ld]:\n`, buffer + socket (`Error, unable to allocate resources for this command`), bind port 0 (`Error, unable to bind socket`), `\n`, per datagram `Sending  packet # %d\r` + `sendto` to `(uint16)port`, `\n`; payload byte i = i & 0xff; defaults 64 B × 1. `mount`: `ramdisk_create` answers true when a disc whose identifiers start with the given names exists (`find_disc_with_part_name`, strncmp over the given length, dump:254001) → `created`. `boot`: writes boot mode `telnet; tftps;` and prints `CPU goes to Boot after reset.` (`Error!` on a write failure). `gen_cert`: deletes the key, CSR, root and cert files of a:, generates an EC key and a CSR (mbedtls), `OK` / `Fault during generation`. `stat_debug` (5.15.24 handler 0xf0d1c): `on`/`off` set byte +0x55 of the measure globals; the measure task (0xc1966) prints, every 900 s aligned to the RTC and only while byte +0x54 is set (FUN_000c1cfa, called only from a Lua C function at 0x975b0), `MeasTs %d\n` and per Statistics record `EP: %s - %d - %d - %d` + ` - %f\n` / ` - %d\n` / `\n` | DUMP CLU 5.13.02 (lines named), image 5.15.24 |
| F-106 | Object settings of `a:\SETTINGS.USR` (Calendar and the other objects with a stored record): `l_module_settings_init` only reads the file into a list at boot (load); `lCalendarClass_Create` leaves the rule empty; on the object's **first update** after the load `set_new_rule` copies the new rule, then `save_or_restore_calendar_data` → `l_module_store_or_restore_data`: when the MD5 of the new rule equals the stored hash, the stored data (rule, state) replace the rule just set; otherwise the new rule is stored with its new hash. Later updates of the same session are stored as set. So the first `set()` after a load can read back a rule stored by an earlier session (Z-586) | DUMP 5.13.02 :367350-367421, `docs/non-free/clu-firmware/code/objects/object-settings.c`:94-107; openClu `calendar.cpp`, `settings_usr.cpp`; native `test_calendar_first_update_restores_record_of_same_hash` [P] |

### 3.4 openClu

| Id | Fakt | Źródło |
|---|---|---|
| F-50 | Partycja `storage` (LittleFS, 3,9 MB) wolna, przewidziana na konfigurację Grentona | PANEL `platform/partitions/16mb_ota_assets.csv` [P] |
| F-51 | Wi-Fi modem sleep (`WIFI_PS_MIN_MODEM`) only while the screen is off and the configuration AP is off; otherwise no power save (`WIFI_PS_NONE`, operator decision 2026-10-12) | PANEL `net/power_save.cpp`, `power_policy.h` `wifi_ps_mode` [P] |
| F-52 | Bity `kInhibitDeepSleepOnly` blokują tylko głęboki sen | PANEL `power_policy.h:49-61` [P] |
| F-53 | Brak wyprowadzonych izolowanych DI/DO; wolne: ADC GPIO6, RS485, CAN | PANEL `HARDWARE.md` [P] |
| F-54 | `secrets.h` poza repozytorium, firmware kompiluje się bez niego | PANEL [P] |
| F-55 | `net` nie obsługuje dziś stałego IP | PANEL `net.cpp` [P] |
| F-56 | Watchdog zadań 10 s | PANEL `app_config.h:45` [P] |
| F-57 | Port 23 is the CLU log stream (output-only log shell, no password, no banner); option offers and encoding – F-85, F-86 | DUMP CLU 5.13.02 (`lLocalCluClass_*`, kolejka telnet), OMJ 1.14 [P] |
| F-58 | One client at a time; the listener stays open with both levels OFF; a new client is aborted (RTCS_shutdown flag 0x10) when a client exists or telnet logging is off (`TELNETSRV_child` 0xc6994–0xc69bc, `TELNETSRV_task` 0xc693a); a session that exists stays when the levels go OFF and keeps getting CLU entries | DUMP CLU 5.13.02 (`lLocalCluClass_*`, kolejka telnet), OMJ 1.14 [P] |
| F-59 | Typy wpisów: DEV=0, USER=1, CLU=2; poziomy: OFF=0, ERROR=1, WARNING=2, INFO=3, DEBUG=4; wpisy CLU mają poziom −1 | DUMP CLU 5.13.02 (`lLocalCluClass_*`, kolejka telnet), OMJ 1.14 [P] |
| F-60 | Kolejka 10 000 B; wpis max 1000 B; po przepełnieniu 1000 ms okna ignorowania | DUMP CLU 5.13.02 (`lLocalCluClass_*`, kolejka telnet), OMJ 1.14 [P] |
| F-61 | Klient nieaktywny przez 1500 ms: kolejka czyszczona, połączenie zrywane | DUMP CLU 5.13.02 (`lLocalCluClass_*`, kolejka telnet), OMJ 1.14 [P] |
| F-62 | Cecha 31 `TelnetLogLevel` (get/set): 0–4 zmienia poziom użytkownika; zmiana dodaje wpis CLU `[CLU] User logging level changed to: <NAZWA>\n` | DUMP CLU 5.13.02 (`lLocalCluClass_*`, kolejka telnet), OMJ 1.14 [P] |
| F-63 | `AddToLog` (metoda 0) dopisuje tekst i `\r\n` do `a:\log.txt` tylko przy istniejącym `a:\logs.on`; `ClearLog` (metoda 1) zamyka i otwiera plik w trybie `a` (nie kasuje) | DUMP CLU 5.13.02 (`lLocalCluClass_*`, kolejka telnet), OMJ 1.14 [P] |
| F-64 | Cecha 1 `Log`: treść pliku `a:\log.txt` jako tekst; brak pliku = nil | DUMP CLU 5.13.02 (`lLocalCluClass_*`, kolejka telnet), OMJ 1.14 [P] |
| F-65 | Cecha 2 `State` = 2 („Telnet logging mode”), gdy poziom użytkownika ≠ 0 | DUMP CLU 5.13.02 (`lLocalCluClass_*`, kolejka telnet), OMJ 1.14 [P] |
| F-66 | `logError/logWarning/logInfo/logDebug/print`: typ USER, każdy argument przez `luaL_checkstring`; jeden argument → `[POZIOM] tekst\n` z datą; kilka → pierwszy z datą i `\t`, środkowe `tekst\t`, ostatni `tekst\n`; `print` = DEBUG i dodatkowo konsola; wynik `nil` | DUMP CLU 5.13.02 (`lLocalCluClass_*`, kolejka telnet), OMJ 1.14 [P] |
| F-67 | Entry date: local time `%04d-%02d-%02d %02d:%02d:%02d ` (`?_6` at 0x357cc) from the RTC through `localtime`, printed also when the clock was never set; an entry cut to 1000 B has `\n` at index 998; new entries are dropped while `now − overflow time ≤ 1000 ms` (`tickstamp_is_timeout`: `>`), the overflow time starts at 0, so also during the first 1000 ms after start | DUMP CLU 5.13.02 (`lLocalCluClass_*`, kolejka telnet), OMJ 1.14 [P] |

---

## 4. Decyzje architektoniczne

**D-01. Tożsamość: `CLU_ZWAVE_2`, `fwType 3`, `fwApiVer 0x203`, `hwType 0x13`, `hwVer 1`.**
Ten sam typ i wersja co główne CLU (F-01): pełna obsługa w OM standardowym XML, a DUMP jest
firmware tego typu. `FirmwareVersion` (cecha 17, `get(17)`), `fwVer` w `config.json` i
`diagnostic_pack.json` – jedna stała `cfg::kGrentonFwVer` w postaci CLU, domyślnie
`05.15.24-2635` (P-19b: `CLU220000001->FirmwareVersion`, ze zerem z przodu), **nie** wersja panelu. Powód (P-20, przebiegi 5–6): przed
wysyłką konfiguracji OM czyta `get(17)` i odrzuca wersję z samych liczb mniejszą niż `4.05.30`
(OMJ `transferconfig.r`), a widok firmware i diagnostyki pokazują ją wprost. Skutek: OM proponuje
aktualizację do nowszej wersji z katalogu – openClu ignoruje ramki aktualizacji (D-11), WWW to
opisuje. Wersja openClu – w WWW, `/api/status` i dzienniku.
Note (0.3.11, operator M-A 2026-10-14): a second identity, `CLU_GATE_MODBUS` fv578 (fwType 1, fwApiVer 0x578,
hwType 0x12, hwVer 2, firmware `1.4.1-2334`), chosen by the setting `grenton_identity` `gate-modbus` (restart). In it
openClu registers only the GATE classes (GATE CLU object, GATE Timer v2; Modbus classes in later stages), keeps the
module list dormant and does not run the Modbus channels; `docs/gate-modbus/modbus.md`, deviations A-64–A-66.
Note (0.5.0): each identity has its own volumes, as each real device has its own file system: the live `a:`/`m:`
(and their `format` labels) belong to the identity named in `/volumes_owner`; at a boot with the other identity they
are moved to `/identity/<name>/` and that identity's kept volumes come back (`lib/clu/clu_volume_owner`). Before,
the GATE ran the CLU project's MAIN.LUA, which ended at once and was renamed BAD_M.LUA (acceptance run 2026-10-18).
Note (0.3.13): class 203 `ModbusRTU` (`object_modbus_rtu_v1.xml`) is registered in GATE mode
(`lib/clu/gate_objects/src/modbus_rtu/`); its transactions go to the first enabled RS485 bus, one at a time, and the
GATE object's `ModbusMasterFrameSpace` adds characters of silence after each frame; an object with float 16/48 bits
starts emergency mode after the load like the GATE (M:6304). Open points: Z-531…Z-537, Z-551.
Z-Wave: lista pusta, bez obiektów tej magistrali (D-22). 1-Wire: czujniki `ONEW_SENSOR` na module-hubie (D-22).

**D-02. Lua 5.3.6 wbudowane.** Oficjalne źródła w `lib/vendor/lua/` bez modyfikacji; `double`;
szerokość `lua_Integer` 64 bity (P-10, 2026-10-08: `math.maxinteger` = 9223372036854775807). Alokator w PSRAM z limitem `cfg::kGrentonLuaHeapBytes`
(wyjątek od zakazu alokacji w pętli pracy – rozdz. 11). Biblioteki: `base`, `coroutine`,
`table`, `string`, `math`, `utf8`; bez `io`, `debug` i `os` (0.2.26: `os` removed like `loadedlibs` of 5.15.24,
IMG 0x2637c; `log` = `_G` through `luaopen_llogging`, `SYSTEM`, `OBJECT`, `log` and `global` in `package.loaded` by
`luaL_requiref` in the CLU order; `loadfile` / `dofile` read the CLU volumes like the CLU `luaL_loadfilex`).
Błędy Lua to `longjmp`: w `lua_CFunction` w chwili `lua_error`/`luaL_*check*` nie żyje żaden obiekt
RAII – najpierw sprawdzenie argumentów, potem blokady, błąd po ich zwolnieniu.

**D-03. Jedno zadanie `grenton` (rdzeń 0, priorytet 2).** UDP 1234, TFTP 69, port klienta
zdalnego – nieblokujące, jedna pętla `select()`; gniazdo UDP z `SO_BROADCAST` (F-09b). Lua
wyłącznie w tym zadaniu. Rdzeń 0 (rdzeń 1: ekran RGB i `ui`), priorytet poniżej `net` i `httpd`.

**D-04. Pętla `SYSTEM.Loop` i oddawanie sterowania.** `main.lua` działa jako korutyna. Since 0.2.26 (P-20) the
openClu runs `a:\MAIN.LUA` itself like `Lua_Task` / `Lua_Execute` (N:180729-180850): the file is the main job, its
`require "user"` / `require "om"` load the project files and its `SYSTEM.Init()` starts the CLU; `checkAlive` comes
from `main.lua`. `coroutine.isyieldable()` and `coroutine.running()` answer for the main job what the CLU main thread
answers (operator NEW-9). Events of all objects go through one FIFO queue run after every Lua call, poll step and
100 ms tick (`lua_cmd_system_event`, A-45 withdrawn). Zasady:
- funkcja C, która może czekać (`SYSTEM.Loop`, `SYSTEM.Wait`, wywołanie zdalne), sprawdza
  `lua_isyieldable` i zachowuje się jak CLU, gdy nie może oddać sterowania (F-33, F-43);
- `SYSTEM.Loop` w korutynie `main.lua` wykonuje jeden obieg F-40 i oddaje sterowanie zadaniu
  (`lua_yield` ze znacznikiem „Loop”); poza nią – jeden obieg bez oddania;
- `SYSTEM.Wait` outside a coroutine blocks like the CLU, at most `cfg::kGrentonWaitNoYieldMaxMs`
  (30 000 ms since 0.1.258, D-30; the host sleeps in 100 ms steps and feeds the task watchdog before
  each) – a longer request is cut and reported in the status;
- zadanie rozróżnia przyczynę oddania sterowania (Loop / oczekiwanie na odpowiedź / Wait)
  i wznawia korutynę dopiero, gdy jej warunek jest spełniony;
- najwyższy poziom plików ładowanych przez `require` nie może oddać sterowania (Lua 5.3) –
  dotyczy to tylko konstrukcji obiektów, `add_event` i rejestracji Storage (F-36), które nie czekają.

**D-05. Pliki: LittleFS w `storage`, woluminy `a:` (skrypty, konfiguracja) i `m:` (diagnostyka,
F-09).** Nazwy wielkimi literami, wyszukiwanie bez rozróżniania wielkości liter, `require` przez
własny `package.searchers`. Bajty bez konwersji (F-19; P-08). Zapis atomowy `.tmp` → `rename`.
Przeładowanie Lua po `req_reset` i przy starcie.

**D-06. Adres IP nadaje OM.** `req_set_clu_ip` (F-68); maska z dzierżawy DHCP, brama z ramki albo
dzierżawy. openClu nie ma adresu domyślnego, więc przy nieudanym zapisie lub odrzuceniu adresu odpowiada
bieżącym adresem openClu (a gdy nie ma żadnego adresu – nie wysyła odpowiedzi). openClu nie zmienia adresu
przy discovery ani `refresh_modules` (F-14, F-09b). Adres z `OBJECT:new(0, ip, …)` porównywany –
różnica zgłaszana, nie stosowana.

**Decyzje operatora (2026-10-09):**

**A. Address mode has two values (operator 2026-10-16, replaces the three-value rule of 2026-10-09):**
`grenton` and `static` (web and screen: „Grenton”, „Stały”). The mode `dhcp` is removed; a stored or posted `dhcp`
becomes `grenton` with the OM address cleared.
- `static` – the address the operator typed in the web page; OM's `req_set_clu_ip` is answered with the current
  address (A-25).
- `grenton` – DHCP until OM sets an address with `req_set_clu_ip`; from then openClu keeps it, also after a
  restart. Default. The OM address is cleared (back to DHCP) on a Wi-Fi network change, on a project loss
  (`POST /api/grenton/forget`) and on a settings erase; choosing „Grenton” on the service screen clears it too.

**B. Przełącznik trybu jest też na ekranie panelu.** Ratunek, gdy OM nada adres, pod którym openClu
jest nieosiągalny. Zmiana trybu wymaga potwierdzenia.

**D-07. Zasilanie.** Bit `power::kInhibitGrenton` w masce `kInhibitDeepSleepOnly` (F-52; test
`test_power_policy`), ustawiany przez `power_manager::set_grenton_inhibit(bool)`. Wygaszanie
ekranu działa, głęboki sen nie.

**D-08. Read and send like the CLU** (rewritten 2026-10-14, operator; the tolerant input of the earlier text is
withdrawn). Input: the C-string rules of the CLU (`UDPs_NewMessage_unsafe`, `FUN_0008e47c`, `FUN_0008e622`, 5.15.24):
the frame is decrypted into a zero-extended buffer of `len + 55` bytes and read up to its first NUL (a bad pad keeps
the decrypted bytes), nothing is trimmed (`\r\n` and `;` stay in a `req:` body), sessions are `%8x` from field 3,
control frames accept any suffix. Output: F-16.

**D-09. Bez trybu jawnego** (F-11, `cipher=true`); P-02 sprawdza, czy OM go wysyła.

**D-10. Ochrona przed skryptem – dwa limity.**
- *Praca:* hak licznika instrukcji przerywa korutynę pracującą dłużej niż
  `cfg::kGrentonLuaSliceMs` bez oddania sterowania; błąd w dzienniku i statusie. The slice is
  10 000 ms since 0.1.258 (D-31; 5000 ms from the operator decision of 2026-10-12, 2000 ms before); the
  hook feeds the task watchdog and blocks one tick every `cfg::kGrentonLuaPaceMs` (100 ms, D-31). Since 0.1.244 it applies to every resume: req:, events, OnInit and coroutines
  resumed after `SYSTEM.Wait`; inside an eval or a load the outer limit stays. The CLU has no such
  limit (`coroutine_man_process`, dump:250454, plain `lua_resume`, no `lua_sethook` in the dump).
- *Wczytywanie* (`require "user"`, `require "om"`, `OnInit`): kompilacja ponad 200 KB kodu
  i ok. 1800 `set` nie dzieli się na odcinki (D-04). Hak w tej fazie wywołuje
  `supervisor::feed()` i `mark(Stage::GrentonLuaLoad)` – to podział długiej operacji na kroki
  z karmieniem (CLAUDE.md §3) – i przerywa wczytywanie po `cfg::kGrentonLuaLoadMaxMs`
  (5000 ms since 0.1.258, D-31; before: 1409 ms = 2 × 704 ms z P-22, 2026-10-08). A host sleep of
  `SYSTEM.Wait` outside a coroutine does not count against the load budget, the slice or a `req:` budget. Po przerwaniu: stan „błąd wczytywania”, openClu działa bez Lua.
- Since 0.3.40 the load budget also covers the first run of the emergency script (EMERGNCY.LUA); the CLU has no
  limit there (deviation A-78, code review RT-4).
- Brak pamięci Lua = błąd Lua, nie awaria panelu.

**D-11. Polecenia nieobsługiwane** (6.4) – `LOGW` (raz na typ i nadawcę na minutę), bez odpowiedzi.

**D-12. Klucze i Secret Key.**
- Stałe fabryczne `SECRET_GRENTON_FACTORY_KEY/_IV/_MIX` w `src/app/grenton_secrets.h` (w repozytorium –
  decyzja operatora 2026-10-13; wcześniej `secrets.h` poza repozytorium), z `node tools/grenton-sim/extract-constants.js <jar OM>` (F-07). Brak → integracja
  wyłączona, `/health/ready` = `degraded`.
- Klucz i IV projektu – NVS `grenton`, zapis przy `req_start_ftp`; przy starcie: jest → faza
  projektu, brak → fabryczna. Nigdy w API, kopii ustawień ani dzienniku.
- Secret Key (F-06): `grenton_pass`, dokładnie 8 znaków ASCII 0x21–0x7E, **wymagany** do
  włączenia; domyślnego `%08X` SN openClu nie używa. W API flaga `grenton_pass_set`; sam klucz
  tylko dla zalogowanego `GET /api/config` (0.3.43); w kopii ustawień jak inne sekrety. Ekran stanu pokazuje go tylko w fazie fabrycznej – „etykieta”.

**D-13. Faza fabryczna tylko przyjmuje do projektu:** discovery, `set_clu_ip`, `set_key`;
reszta dopiero w fazie projektu (F-13a: CLU fabryczne wykonuje Lua każdemu, kto ma stałe OM).

**D-14. Withdrawn 2026-10-14 (operator).** The panel keeps one current key and one current IV like the CLU (F-13a,
`Crypt_*` 5.15.24 N:100964-101420, 6.1); the former separate project pair and admission session are gone (0.2.23).

**D-15. Wtyczki zamiast stałego zestawu obiektów** (rozdz. 8): moduły z katalogu OM (F-04,
F-37) i klasy obiektów. Zero zmian w OM.

**D-16. Indeksy, typy i zakresy z XML OM** (`tools/grenton-sim/xml2tables.js` → nagłówki
w `lib/clu/clu_xml_tables/src/` z nazwą pliku i wersją OM; elementy w komentarzach XML pomijane).
**Wyjątek:** klasy bez XML (Storage, F-46) – tabele z DUMP, z odwołaniem `dump:N` w komentarzu
i testem natywnym. Żadnych indeksów wpisanych „z głowy”.

**D-17. Semantyka obiektów symulowanych** (czasy zdarzeń DIN, wyłączenia czasowe DOUT,
liczniki) jest **definicją openClu** według `<hint lang="pl">` z XML, sprawdzaną odczytami
prawdziwych modułów instalacji (P-19), opisaną i pokrytą testami natywnymi.

**D-18. Obiekt bez wtyczki = zaślepka, nie `nil`.** `om.lua` woła metody obiektów od razu przy
wczytywaniu (F-36), więc `nil` przerwałby `require "om"` i openClu nigdy nie byłby gotowy.
Dla klasy bez wtyczki openClu tworzy obiekt-zaślepkę (`userdata`) – since 0.1.258 no longer for a module
off the module list, which is a full object like on the CLU (F-91, D-28): `get/set/execute` zwracają `nil`, `add_event` przyjmuje
funkcję i jej nie wywołuje; każde użycie jest liczone, a status pokazuje „brak wtyczki: klasa N
(nazwa z XML), obiekt X, użycia”. `nil` – tylko dla numeru klasy, którego nie zna ani CLU
(F-41, zachowanie zgodne).

**D-19. Narzędzia w Node.js** (`tools/grenton-sim/`, Node.js 24+, moduły wbudowane): ekstraktor
stałych, `xml2tables`, symulator urządzenia (OM łączy się z nim bezpośrednio), sonda odczytów,
symulator OM, wektory testowe na syntetycznych kluczach.

**D-20. Ekran powiązany z Grentonem bez własnego XML** (etap 3): widżety wiążą się z obiektami
wtyczek, cechami użytkownika openClu i obiektami innych CLU (subskrypcja `clientRegister`). Wycofana
decyzją operatora 2026-10-11 razem z etapem 3 (rozdz. 9).

**D-21. Pomiary bez wpływu na produkcję.** Każde rozgłoszone discovery „ogłusza” CLU w sieci
(F-13a). Dlatego: pomiary z OM i `device-sim` – w **odizolowanej sieci** (osobny router/AP bez
urządzeń Grentona; OM na laptopie podłączonym tylko do niej); `om-sim` wysyła discovery
**na adres** testowanego urządzenia, nigdy rozgłoszeniem; `probe` na produkcji – bez discovery.

**D-22. Tylko moduły TF-Bus. Żadnych obiektów Z-Wave.** (2026-10-08, zmiana 2026-10-11.) Panel nie dostaje
obiektów Z-Wave: ta lista zostaje pusta, a metody włączania i wyłączania Z-Wave na obiekcie CLU nie są
implementowane. 1-Wire (decyzja operatora 2026-10-11, potwierdzona 2026-10-12): czujniki temperatury
`ONEW_SENSOR` jak w CLU, na module-hubie TF-Bus (`ANALOG_DIN` albo `DIGITAL_INPUT_MINI_FM`), z wartościami
z wtyczek (1-Wire na pinie ESP32, MQTT); plan w etapie 4. Jednostką dodawaną do
instalacji jest moduł TF-Bus z katalogu OM (rozdz. 8), z własnym SN.

W WWW, w sekcji Grenton (etap 2.3), operator dodaje taki moduł: typ z katalogu wtyczek
i SN (unikalny, różny od SN openClu – 8.3). Pod elementy modułu (wejścia i wyjścia z XML)
podpinamy źródło albo cel na openClu: pin sterownika, komunikat MQTT albo inny mechanizm.
Moduł w Object Managerze nadal wygląda jak moduł TF-Bus. MQTT nie jest tu chmurą Grentona,
tylko jednym z podpięć portu (8.2).

**D-23. Strefa i NTP wspólne z Object Managerem.** (2026-10-08.) Cechy CLU 22 `NTPServer`
i 23 `TimeZone` są tymi samymi ustawieniami co `ntp_server` i `time_zone` w WWW (NVS).
OM jest źródłem prawdy przy wczytaniu skryptów (`OnInit` w `om.lua` ustawia cechy), WWW
między wczytaniami; zmiana z jednej strony jest widoczna po drugiej. Zachowanie jak CLU
(dump:273593, 275219): numer strefy spoza tablicy – set bez zmian, wynik nil. Correction
(0.1.276): `SERVER_URL_SIZE` is in the dump – the NTPServer buffer has 100 bytes, a text of 100
characters or more is refused (5.13.02 dump:273600–273620 `CMP R0,#100`; 5.15.24 N:111648
`99 < strlen`) and that set returns no value at all (not nil); the panel limit is 99 characters.
Lista 28 stref z opisu klasy CLU w OM zastępuje w WWW dowolną regułę POSIX. Reguły
POSIX dobrano z bazy IANA, bo treści `timezone_lut` w dumpie nie ma – to hipoteza; różnice
możliwe np. dla stref, które zmieniły zasady czasu letniego. Tabela: `lib/core/time_zones`,
`docs/api.md`.

**D-25. Montowanie LittleFS w `core/fs`.** (0.1.87; opis poprawiony w 0.1.108.)
- Usługa `src/core/fs/` montuje LittleFS z partycji `storage` raz, w `setup()`, przed startem
  zadań `grenton` i `cluplug`. Bez przeniesienia `cluPlugins` zależałby od pliku wewnętrznego
  `grenton/files/file_store`, co naruszałoby §1 CLAUDE.md (zależności tylko w dół).
  `grenton::FileStore::mount()` sprawdza `core_fs::is_mounted()` zamiast montować samodzielnie.
- System plików jest zamontowany w VFS pod `/grenton`. Katalogi `/a` i `/m` (woluminy `a:`
  i `m:`, D-05), pliki `/devices.json` i `/user-storage.txt` oraz katalog `/plugins`
  (konfiguracja wtyczek, `/plugins/board.json`) leżą w korzeniu systemu plików – w VFS to
  `/grenton/a`, `/grenton/plugins` itd. Ścieżki plików Grentona bez zmian względem 0.1.86.
- **Formatowanie przy nieudanym montowaniu.** Gdy montowanie się nie uda, partycja jest
  formatowana i montowana ponownie. Tak było też przed 0.1.87 w `file_store` – to wniosek, nie
  odczyt starego kodu (historii sprzed 0.1.87 nie ma w repozytorium): partycja `storage` była
  pusta (F-50), a pustej partycji LittleFS nie da się zamontować bez formatowania, mimo to pliki
  Grentona działają na płytce od 0.1.21. Formatowanie kasuje skrypty z woluminów `a:` i `m:`,
  `devices.json`, `user-storage.txt`, dziennik CLU i `/plugins/`. Klucz projektu jest w NVS
  i zostaje. Formatowanie jest błędem w dzienniku i nieprawidłowością na pulpicie
  (`grenton.fs_formatted`, docs/api.md).

**D-24. Telnet i dziennik CLU.** (0.1.79.)
- Port 23 w zadaniu `grenton`, obok UDP 1234 i TFTP 69. Bez portu 24 (powłoka CLU, poza zakresem).
- 0.1.260: the port 24 service shell is added (operator decision 2026-10-12 in Z-14): login and command framework (F-95–F-97), commands of part 2 in Z-186.
- 0.1.272 (operator 2026-10-13: everything like the CLU, stubs for missing commands without own texts, `exit` removed, file commands like the
  CLU, `setsn`/`set_key` write the web settings, `reset` restarts openClu): the full table of F-100; what stays different is listed in Z-186.
- Jeden klient naraz; bez banera i negocjacji opcji (hipoteza: CLU ich nie wysyła).
- 0.1.253: the hypothesis above is withdrawn – the dump shows the option offers and the NVT rules (F-85–F-88);
  openClu follows them.
- (until 0.2.25) `AddToLog` zapisuje zawsze (decyzja operatora: bez pliku `a:\logs.on`).
- (until 0.2.25) `ClearLog` kasuje treść, plik zostaje z 0 B (decyzja operatora: odstępstwo od CLU, które nie kasuje).
- Plik dziennika na openClu: `/a/LOG.TXT` w LittleFS (wolumin `a:`, wielkie litery jak przy TFTP).
- (until 0.2.25) Limit pliku dziennika: 16 KB (`cfg::kGrentonCluLogMaxBytes`).
- 0.2.26 (P-17, like CLU 5.15.24 IMG 0x971b0-0x97286): the log is on only when `a:\LOGS.ON` exists when the CLU
  object is created; `AddToLog` then appends the text and CRLF, otherwise it prints `Log PRINT ONLY: [text]` on the
  console; `ClearLog` reopens the file in append mode, so the content stays (operator NEW-1); `Log` is `true` / `nil`
  by that flag; no openClu size limit (a write over the store limits is lost silently).

**D-28. Lua environment exactly like the CLU** (operator decisions 2026-10-12, 0.1.258). The panel follows F-90
and F-91 without own variants: the global `ff` = 255; `OBJECT.get/set/execute/add_event` also through the
`OBJECT` table; `OBJECT.equal` and `obj:equal` with the CLU's bug (always `true`); 16 event vectors per object,
a vector ≥ 16 (low byte of the integer) → `nil`, a non-function → `nil` without an error; a module object for a
module that is not on openClu's module list is made exactly like the CLU makes it for a module that is not on
the bus („ma być dokładnie jak w CLU; OM robi obiekty na podstawie wykrycia”): a full object with `Connected` =
`false`, `nil` only when the CLU pool of its hardware type is full. On openClu the modules on its module list
are the ones that answer, so their `Connected` is `true`. Such modules are counted on the dashboard
(„moduły spoza listy N”).

**D-29. `require` on the panel volumes** (operator decision 2026-10-12, 0.1.258). Modules are searched among the
files of `a:` and then `m:` like the CLU's Lua searcher on `a:` (F-90). `package.path` is the CLU path with
`m:\?.lua;m:\?/init.lua` after the `a:` entries, so the not-found text has two more `no file` lines than on
the CLU. File names map to the store as TFTP keeps them (upper case, one directory per volume); a name with a
directory never matches. `package.cpath` is the CLU's.

**D-30. `SYSTEM.Wait` outside a coroutine up to 30 s** (operator decision 2026-10-12, 0.1.258). It blocks up to
`cfg::kGrentonWaitNoYieldMaxMs` = 30 000 ms (was 2000 ms, D-04), the host sleeping in 100 ms steps and calling
`supervisor::feed()` before each; no watchdog limit changes. The sleep moves the running limits on (load budget,
slice, `req:` budget).

**D-31. Script time limits** (operator decision 2026-10-12, 0.1.258). Coroutine slice 10 000 ms (was 5000 ms),
script load budget 5000 ms (was 1409 ms). The Lua hook calls the host about every `cfg::kGrentonLuaPaceMs`
(100 ms) of running time: `supervisor::feed()` for the grenton task and `vTaskDelay(1)`, so the 10 s task
watchdog and the idle task of core 0 are never starved. Lua memory (2 MB, 2026-10-08), the coroutine time and the
load time count as full compliance by this decision.

**D-32. MQTT binary output as JSON boolean** (operator decision 2026-10-12, 0.1.257). An output with a JSON field
path publishes a binary value as JSON `true`/`false` (docs/clu-plugins.md 12.4).

**D-33. MQTT 1-Wire sensor without a ROM** (operator decision 2026-10-12, 0.1.257). An MQTT input bound as a
1-Wire sensor gets nothing derived when its topic or field does not end with a ROM: „Podepnij” asks for the
ROM (CRC checked) or the SN (docs/clu-plugins.md 13.7).

**D-34. Pause of a bound MQTT input = loss of the sensor** (operator decision 2026-10-12, 0.1.257). Pausing an
MQTT input bound to a 1-Wire sensor raises OnDisconnect once and sets Status 0 like a sensor the bus stops
answering; the next valid message after the resume connects it again.

**D-35. Default "no data" time of an MQTT temperature input: 240 s** (operator decision 2026-10-12, 0.1.257,
`cfg::kMqttSensorTimeoutS`); 0 = never lost, shown as a warning. Replaced by D-41 (0.1.262): one time in the
settings, default 240 s.

**D-36. DIN `Inertion` filters every DIN source** (replaced 2026-10-14, 0.2.22: pins bound to a DIN are sampled on
the module grid and filtered like IO_MODULE_DIN_8 2.0.2 / DIGITAL_IN_FM 1.1.4, `lib/modules/din_module_filter`; MQTT
inputs are not filtered, A-41; windows the module cannot use, A-42 and I-12; Z-184 and Z-500 closed.  The text
below is the old decision of 2026-10-12, 0.1.259.) The CLU sends
`(uint8_t)(value / 10)` to the module and the module filters (F-92). openClu has no module, so every report of
an ESP pin, an MQTT binary input or another port input passes a filter before the DIN object: window =
`(uint8_t)(value / 10) × 10` ms like the byte the CLU sends (500 → 500 ms, 2560 → 0); a new level is reported after
it stayed for the whole window, a level that returns earlier is dropped; window 0 passes every report. How the real
module filters is a hypothesis until a test on a module (Z-184).

**D-37. `StatisticState` and `Load` (DIN, DOUT) are compliant as stored values** (operator decision 2026-10-12,
0.1.259): the statistics go to the Grenton cloud, which is out of scope.

**D-38. Every module reports 24 V** (operator decision 2026-10-12, 0.1.259): one constant 24.0 V for every module
type, in the diagnostic JSON (`voltage`) and as `PowerSupplyVoltage->Value`; compliant. Closes Z-171 and Z-173.

**D-39. Script load failure like `Lua_Task`** (operator decision 2026-10-12, 0.1.259). A script load that fails
in under 5 s while `a:\MAIN.LUA` exists renames it to `a:\BAD_M.LUA` (an old one removed first) and restarts the
board through the supervisor (restart reason `lua_script`), as F-93. A start with `BAD_M.LUA` and no `MAIN.LUA`
goes straight to emergency mode and stays there until a new `MAIN.LUA` arrives (upload, then reload or reset).
openClu specifics until 0.2.25: openClu ran `user.lua` and `om.lua` itself (`MAIN.LUA` only stored), so a start
without both files loaded them. Since 0.2.26 (P-20, operator NEW-16 2026-10-14): `a:\MAIN.LUA` is executed like the
CLU; a start without `MAIN.LUA` (also a fresh openClu before the first OM upload) goes to emergency mode; a quick end
of the running main job counts like a quick load failure; the first `SYSTEM.Init` without `a:\CONFIG.TXT` while
`MAIN.LUA` exists renames it and restarts like `lSystem_ReadConfigTxt` (N:141668-141716). A failed rename gives
emergency mode without a restart (no loop); a load that fails after 5 s or more (the load budget, D-31) gives
emergency mode without a restart, as `Lua_Task`. The same holds for the GATE MODBUS identity (Z-587): no GATE source
exists (only encrypted images), but the user manual says a GATE without configuration is in emergency mode
(`docs/non-free/manual/grenton2-user-manual-en.md:6548`, also :5573, :7935, :1199); openClu goes there for every
identity, and `/api/status` then shows `lua_loaded` true (the emergency script is loaded) with `lua_emergency` true.

**D-40. `a:\WATCHDOG.LOG` like the CLU** (operator decision 2026-10-12, 0.1.259). After a restart caused by the
task watchdog the line of F-94 is appended once through the file store: the supervisor keeps the task handle
(the `[%p]`), the time of the watchdog interrupt and the last wall-clock sample in RTC memory; the task name is the
supervisor task name (`grenton`, `ui`, ...). With a clock set before the expiry the line has the local expiry time
and is written once the clock is set in the new run; with a clock never set it is written at once with the time
since start from 1970-01-01. The file keeps the limits of the store (512 KB per file, 2 MB in all); a line that does
not fit is dropped and logged. Until 0.2.25 a task watchdog reset without a known task (idle task, HTTP request)
wrote nothing (Z-185). Since 0.2.26 (P-16) the watchdog interrupt keeps the name of the first task the ESP-IDF
watchdog reports (`esp_task_wdt_print_triggered_tasks`, hypothesis Z-220) in RTC memory: the line names it with its
IDF name (`Lua_Task` for the grenton task, A-11), an idle task with its pointer, an HTTP request watchdog user with
its guard name and the pointer of the task that created it (operator NEW-19).

**D-41. MQTT channels: one QoS, no retain, one "no data" time** (operator decision 2026-10-13, 0.1.262). Every
channel subscribes and publishes with QoS 0 (the default of a channel before), an output never sets retain, and the
"no data" time is one value of the MQTT settings, `mqtt_timeout_s` (default 240 s, 0 = never, at most 86400), for
every input including the ones bound to 1-Wire sensors (their loss, 13.7 of docs/clu-plugins.md). The per-channel
`qos`, `retain` and `timeout_s` are gone: an older channel file still loads (the fields are ignored) and the next
save drops them. Replaces D-35 (the 240 s is now the settings default). Closes the open layout questions of Z-178.

**D-42. 1-Wire bus plugin: 60 s cycle, average of 3 readings** (operator decision 2026-10-13, 0.1.262). A read cycle
every 60 s; a sensor is lost after 3 failed read cycles in a row (180 s); 1 retry per scratchpad read. The value
reported to the sensor object is the average of the last 3 valid readings: the first reading after a start or a
loss alone, then the average of the readings available; the loss clears them. The lost / connect reports of
0.1.257 are unchanged.

**D-43. `a:\ERROR_LUA.TXT` removed after a good start like the CLU** (operator decision 2026-10-13, 0.1.262). As
F-99: openClu removes the file when a script load ends without emergency mode (openClu reloads where the CLU
restarts, so every load counts as a start); a load that fails 1000 ms or more after its start first removes the
old history (the CLU check at 1 s found no emergency mode yet), then saves its error; an earlier failure keeps the
history.

**D-44. Client report above the panel bound of 16 KB: current behaviour accepted** (operator decision 2026-10-13,
0.1.262): `clientRegister` raises a Lua error, a changed report in the poll is not sent; both counted in
`client_reports_dropped`. Closes Z-162.

**D-45. Datagrams longer than a Wi-Fi frame: deferred, no own SDK build** (operator decision 2026-10-13, 0.1.262).
Z-48 stays open as deferred.  The "no own SDK build" part is superseded by op. 2026-10-29 (Z-877): since 0.5.46 the
firmware uses an own package (`esp32-3.3.8-h-panel.1` since 0.5.62, Z-921) with 48 lwIP sockets; the datagram
question itself is unchanged.

**D-46. Topic too long: the message stays „temat za długi (max N znaków)”** (operator decision 2026-10-13, 0.1.262),
although the limit counts bytes; no change.

**D-47. Hi-res OLED fonts and skin JPEGs in a flash partition `assets`** (operator decision 2026-10-13, 0.1.265,
Z-187). The SDK „high_perf” copies the whole `.flash.rodata` to PSRAM (XIP); the hi-res fonts (558 524 B) and the
skin JPEGs (503 719 B) left rodata and are entries of the asset image `assets.bin` of the build set (`scripts/build/build_assets.py`
from `assets/gen/`, written by `scripts/gen/smartpanel_oled_fonts.py` and `scripts/gen/smartpanel_skins.py`): header with magic `PGAS`,
format version 1 and an entry table (name, offset, size, CRC32). The firmware maps the partition once at start
(`esp_partition_mmap`, data stays in flash and is read through the cache), checks magic, version, table and every
entry CRC (`lib/assets/asset_image`), and reports the result on the dashboard and the memory page. Without a usable image
openClu works: OLED text with the low-res font upscaled 3×, skins with their plain colour. Partition table: app0
and app1 shrink from 6 MB to 5 MB, `assets` 2 MB at 0xA10000 (data subtype 0x40); `nvs`, `otadata`, `storage` and
`coredump` keep their offsets and sizes, so a USB flash without erase keeps the settings and the user files. The
table and `assets.bin` are flashed over USB (`FLASH_USB.txt` of the set, `platform/scripts/flash/flash_mac.sh`); OTA changes neither.

**D-48. Log ring 1000 entries** (operator decision 2026-10-13, 0.1.265, Z-187): `cfg::kLogSlots` 2000 → 1000,
−216 000 B PSRAM; the web log keeps the same count.

---

## 5. Architektura docelowa

### 5.1 Moduły

```
 app ──► grenton ──► net (request_static_ip, status)    power (set_grenton_inhibit)
   │        │   └──► core (log, supervisor, config_store)
   │        ▼
   │     src/grenton/plugins/*  ──►  lib/grenton_plugins (logika wtyczek)
   │     lib/grenton_runtime ──► lib/lua (Lua 5.3.6)
   │     lib/grenton_proto, lib/tftp_server, lib/grenton_devices
   │
 ui  ──► grenton::io_snapshot() / grenton::post_input()     (atomiki, migawki)
 web ──► grenton::status(), devices(), request(Request::Forget | Reload)
```

| Ścieżka | Odpowiedzialność | Zależy od |
|---|---|---|
| `lib/proto/grenton_proto/` | `mix`, `mangle` (Java `byte`), PKCS5, interfejs `AesCbc`, ramki (typy po nazwach), klucz bieżący jak CLU (6.1), `config.txt`, `config.json`, `diagnostic_pack.json` | std C++, ArduinoJson |
| `lib/proto/tftp_server/` | serwer TFTP like RTCS TFTPSRV (one transaction, CLU timer and error packets), opcje RFC 2347 ignorowane, woluminy `a:`/`m:`; I/O przez wywołania zwrotne | std C++ |
| `lib/vendor/lua/` | Lua 5.3.6 bez zmian + `LICENSE` + `library.json` | libc |
| `lib/clu/grenton_runtime/` | gospodarz Lua: `OBJECT`, `SYSTEM` (`Init`, `Loop`, `Wait`, `clientRegister/Destroy`, `fetchValues`), klasy 0/1/2, zaślepki (D-18), menedżer korutyn, zdarzenia, klienci, `ReadableResult`, rejestr klas, tabele `gen/` | std C++, `lib/vendor/lua` |
| `lib/clu/clu_objects/` | logika wtyczek: klasy (Storage 44, Timer 6, DIN 3, DOUT 4, PowerSupplyVoltage 12, …) i definicje modułów | `lib/clu/grenton_runtime` |
| `lib/modules/grenton_devices/` | konfiguracja urządzeń openClu (instancje modułów; walidacja, JSON) | std C++, ArduinoJson |
| `src/core/fs/` | montowanie LittleFS pod `/grenton` (D-25), katalogi `/a`, `/m`, `/plugins` | ESP-IDF, LittleFS |
| `src/grenton/grenton.{h,cpp}` | zadanie, cykl życia, migawka stanu, API dla `ui`/`web` | core, net, power, lib |
| `src/grenton/proto/udp/`, `proto/crypto/aes_mbedtls`, `clu/files/file_store`, `proto/keys/keys_nvs`, `internal/runtime` | gniazda, AES sprzętowe, LittleFS (via core/fs), NVS, adaptery | ESP-IDF, lib |
| `src/grenton/plugins/<nazwa>/` | porty wtyczki (ekran, w przyszłości GPIO/RS485/CAN) | grenton, lib |
| `src/ui/service/grenton*.cpp` | ekran stanu i modułów; (etap 3) układ widżetów | ui, grenton (API) |
| `src/web/api_grenton.cpp` | trasy `/api/grenton*` | grenton (API) |
| `tools/grenton-sim/` | narzędzia (D-19) | Node.js |

AES w `lib/` to interfejs; testy natywne – implementacja referencyjna w `test/native/support/`
(wektory FIPS-197), firmware – mbedTLS; obie zgodne z wektorami z `node:crypto`.

### 5.2 Zadanie `grenton`

- `cfg::kTaskGrenton{"grenton", <stos>, 2, 0}`; stos startowo 16 KB, ostatecznie z pomiaru
  `uxTaskGetStackHighWaterMark` (7.6), zapas ≥ 4 KB.
- `supervisor::Task::Grenton`; `Stage::GrentonNet`, `GrentonLua`, `GrentonLuaLoad`,
  `GrentonTftp`, `GrentonStore` – dopisane na końcu `enum Stage`.
- Obieg: `select()` (limit = najbliższy termin, maks. `cfg::kGrentonLoopMaxMs`) → odbiór →
  wejścia z UI → wznowienie korutyn, których warunek jest spełniony (D-04) → `feed()`.
- Wejścia z UI: kolejka bez blokad (`std::atomic`). Wyjścia do UI: migawka pod muteksem
  z limitem czasu. Zapis do flash tylko z tego zadania, nigdy z korutyny Lua.

### 5.3 Ustawienia (`lib/core/settings_model`, grupa `config_store::kChangedGrenton`)

| Pole | Typ | Zakres | Domyślnie |
|---|---|---|---|
| `grenton_sn` | uint32 | 1…0x7FFFFFFF | 4 ostatnie bajty MAC STA, bit 31 = 0 |
| `grenton_pass` | string, sekret | pusty albo 8 znaków 0x21–0x7E | generated at start when empty (0.3.22) |

MAC (Z-869, 0.5.43): the serial number default and the derived Secret Key are seeded by the Wi-Fi STA MAC on every
board (so they do not change on Ethernet boards); only the MAC reported in discovery, CONFIG.JSON and CONFIG.TXT
follows the active interface (uplink MAC of `ipconfig`, Ethernet MAC on Ethernet boards before the link is up).

Since 0.3.22 the integration is always on, like a real CLU: it runs whenever the factory constants are present and the Secret Key is valid; the crash escalation may still stop it. An empty key (factory state, settings erase or reset) is replaced at start by 8 random characters (hardware RNG, saved); when a stored record exists but cannot be read, the record is kept and the key is derived from the MAC and the factory constants (same charset, memory only, stable across restarts) until the settings are saved. Charset: 0x21–0x7E without quotes, backtick, backslash and O 0 I l 1; it is shown in the web settings after login (0.3.43) and on the service screen Grenton tab for adding openClu in OM.
| `ip_mode` | enum | `dhcp` / `static` | `dhcp` |
| `ip_addr`, `ip_mask`, `ip_gw`, `ip_dns1`, `ip_dns2` | IPv4 | poprawny adres; maska ciągła | puste |

Pola sieci w grupie `kChangedNetwork`. SN musi być unikalny w projekcie (OM identyfikuje CLU po
SN). Granica 0x7FFFFFFF to zawężenie zakresu wartości domyślnych – OM obsługuje też większe SN
(`mm_3986508003` w SNAP), więc nie ogranicza zgodności. Urządzenia (wtyczki) – 8.3.

### 5.4 API (`docs/api.md`)

| Metoda | Ścieżka | Opis |
|---|---|---|
| GET | `/api/status` → `grenton` | stan: faza kluczy, `project_key_set`, SN, ostatni kontakt OM, pliki, stan Lua (+ komunikat, czasy wczytywania), liczniki, klienci, zaślepki (D-18), różnice adresu; zamiast osobnej trasy `/api/grenton` (decyzja wykonawcy 2026-10-10, Z-39) |
| POST 🔒 | `/api/grenton/forget` | usunięcie klucza projektu, plików, danych Storage i stałego IP nadanego przez OM; zostają ustawienia openClu i `devices.json` |
| POST 🔒 | `/api/grenton/restart` | przeładowanie Lua |
| GET | `/api/grenton/devices` | instancje urządzeń + katalog wtyczek |
| PUT 🔒 | `/api/grenton/devices` | zmiana listy urządzeń (8.3) |
| GET | `/api/grenton/symbols` | usunięta w 0.1.202 (etap 3 wycofany); w 0.1.136–0.1.201: obiekty, klasy z cechami, inne CLU, cechy użytkownika, funkcje globalne |
| GET / PUT 🔒 | `/api/panel/layout` | usunięta w 0.1.203 (etap 3 wycofany); układ ekranu w 0.1.136–0.1.202 |

Trasy: dziś 16; po etapie 2 – 21; po etapie 3 – 24. `cfg::kHttpMaxUriHandlers` w etapie 2:
24 → 32 (zapas, CLAUDE.md §7). Stan 0.1.132: 29 rejestracji (z trasami płytki, wtyczek
i obrazu ekranu); etap 3 dokłada trzy (`/api/grenton/symbols`, `GET`/`PUT /api/panel/layout`).
Stan 0.1.136: 32 rejestracje, `cfg::kHttpMaxUriHandlers` = 40. Stan 0.1.203: trasy etapu 3 usunięte.

---

## 6. Protokół od strony openClu

### 6.1 Klucze i obsługa ramek

Since 0.2.23 (D-14 withdrawn) openClu copies the CLU key state: keys Grenton (factory), private (Secret Key) and the
project buffer; one current key and one current IV (Grenton IV or the IV buffer). Boot and `req_reset` (A-1):
`Crypt_Init` – a stored project key that is not blank (CLU test of `Crypt_SetCurrentKey`, asm img:0x8d560) is current
with its stored IV, else the Grenton key and IV. Every frame is opened with the current key and IV; a frame of no known
type is tried once with the Grenton key and IV, and from that try only `req_discovery_clu` goes on. Every answer is
sealed with the current key and IV at send time. Gate D-13 (A-21): without a project key only the first three rows.

| Ramka | Akcja | Odpowiedź |
|---|---|---|
| `req_discovery_clu` (any suffix and layout) | IV buffer ← bytes 33..48 (current IV); OM's block decrypted with the project buffer (zeros when never set), proof over 16..31 bytes (else 31), new discovery IV; the sender becomes the control target | after 1…9901 ms (F-13) to the control target, Grenton key + current IV, `config.txt` written first; then the private key (unless blank) and the discovery IV are current, also when the send failed |
| `req_set_clu_ip` (parsed like `FUN_0008e622`: `%x` SN, `%ld` octets with carry, optional gateway; I-18) | the sender becomes the control target (also for another SN); own SN → D-06 (A-25 gate); since 0.2.24 bound first like `ipcfg_bind_staticip` (ARP probe, current mask, frame gateway or x.y.z.1), UDP frames wait for the bind (at most 4 s), settings saved after a successful bind only; a failed bind binds the old address again | `resp_set_clu_ip:<SN>:<IP>` to the control target after the bind: the bound address, or the current one after a rejection, a failed or a late bind |
| `req_set_key` (any suffix) | IV buffer ← bytes 33..48, project buffer ← bytes 62..77 (zeros past the frame, I-17); the project key becomes current unless blank | always `resp:OK`, sealed after the change |
| `req_start_ftp` (any suffix) | project key current → pair (project buffer, current IV) to NVS when it differs; a failed write is logged and shown (`key_store_failed`); start TFTP | always `resp:OK` |
| `req_tftp_stop` (any suffix) | stop TFTP | `resp:OK`, or `resp:ERROR` when TFTP was not running |
| `req_reset` (any suffix) | stop TFTP, keys back to the boot state, reload Lua (A-1) | `resp_reset:<IP>` to the packet source |
| `req_refresh_modules` (any suffix) | `config.txt` from the device list (8.3); the sender becomes the control target | from the loop after 1…9901 ms, broadcast 255.255.255.255 to the port of the control target, session 0 (F-09b); no copy to the sender since 0.2.23 |
| `req_refresh_config` (any suffix) | `config.json` | `resp_refresh_config:<IP>:00000000` 1500 ms later (P-20, F-102) |
| `req_diagnostic_refresh:<any>:<session>` | `m:\DIAGNOSTIC_PACK.JSON` | `resp_diagnostic_refresh:<session>:SUCCESS` / `…:ERROR:2`, no IP (F-09); session `%8x` from field 3, frame without it dropped |
| `req:<any>:<session>:<body>` (F-44) | body rewrites mqttRegister / clientRegister / clientDestroy / mqttDestroy (F-34), 7.2 (skipped until ready – F-43) | `resp:<IP>:<session %08x>:<result>`; not to openClu's own address |
| `resp:` | the same rewrites; answer to a remote call of openClu or a subscription report (stage 3) | – |
| `req_check_alive:<any>:<session>` | – | `resp_check_alive:<session>`; session `%8x` from field 3 |
| others (6.4) | D-11 | – |

A `req:` or `resp:` frame openClu would send to its own current address is neither sent nor executed. The CLU
does not send it either (`UDPs_SendReq` dump 361609-361615, N:145179): it hands the unencrypted frame to its own
receiver (`UDPs_NewMessage`, dump 361652-361674), which decrypts it like a received datagram and drops the
unreadable result (dump 359313-359393); a remote call there ends by session life (OnNoResponse, "error").

### 6.2 Discovery bez klucza projektu

openClu fabryczny nie odtworzy `rand`: błąd długości → cisza; błąd dopełnienia → `mangle` po 31 B
(DISC 3.4) → OM: `NONE`. Użytkownik wpisuje w OM Secret Key z ekranu openClu, OM wykonuje
`set_clu_ip` + do 6× `set_key` (DISC 3.12). Pełny przebieg włączenia nowego SN – P-18.

### 6.3 TFTP

Port 69, bez AES, tylko po `req_start_ftp`; wyłączany przez `req_tftp_stop`, `req_reset`
i 120 s po uruchomieniu, gdy nie trwa transfer (F-71); `req_tftp_stop` while TFTP is off answers `resp:ERROR` (0.2.23).
Since 0.2.24 the server works like RTCS TFTPSRV of CLU 5.15.24 (N:155935-156740): one transaction at a time (another
peer gets „Invalid TID” and the transfer continues; a new RRQ/WRQ of the same peer ends it with „Illegal Operation”),
options ignored (no OACK, blocks of 512 B), mode `netascii`/`octet` compared case-sensitively (else „Access
Violation”), retransmission timer of `TFTP_timeout_*` (100 ms, Karn/Jacobson, doubled up to 1000 ms, after 20
resends „Excessive Retransmissions”), a finished write stays one timeout to re-ACK a repeated last block (since 0.5.59 an RRQ/WRQ of another peer ends that
wait and is handled as a new request; the CLU answers „Invalid TID”, A-81, Z-888), error packets
of 29 bytes with the CLU texts (codes of „Server Busy” and „Excessive Retransmissions”: hipoteza 0, Z-215); the
openClu's 60 s idle abort is gone. `netascii` i `octet` jak `octet` (F-19, P-08).
Read: stored files only. Since 0.1.273 `a:\CONFIG.TXT`, `a:\CONFIG.JSON` and `m:\DIAGNOSTIC_PACK.JSON` are written
when the CLU writes them (F-102: CONFIG.JSON 1 s after the start and after `req_refresh_config`, both config files
before a discovery or refresh_modules answer, the diagnostic file on `req_diagnostic_refresh`) and can be overwritten,
deleted or renamed like other files; `m:\DEBUG.BIN` and `a:\CLOUD-PUBLIC.CRT` are written once after the start when
missing (docs/odstepstwa.md P-25); `a:\DEBUG.BIN` – 0 B; `a:\CLOUD-PUBLIC.CRT` i inne nieistniejące → błąd TFTP 1
(wyjątek – P-13, [grenton-pomiary.md](grenton-pomiary.md): `a:\CLOUD-PUBLIC.CRT` openClu udostępnia
zawsze – samopodpisany certyfikat `CN=Cert,O=mbed TLS,C=UK` generowany raz i trzymany w `storage`;
OM uznaje wtedy chmurę za skonfigurowaną i nie łączy się z nią; `CLOUD-PUBLIC.CSR` – nigdy). Zapis: wolumin `a:` do `cfg::kGrentonFileMaxBytes`
i łącznie `cfg::kGrentonStoreMaxBytes`; przekroczenie → błąd TFTP 3.

### 6.4 Typy ramek

Rozpoznawanie po nazwie (F-12; C string of the decrypted buffer, D-08). Obsługiwane: `req`, `resp`, `req_discovery_clu`,
`req_set_clu_ip`, `req_set_key`, `req_start_ftp`, `req_tftp_stop`, `req_reset`,
`req_check_alive`, `req_refresh_modules`, `req_refresh_config`, `req_diagnostic_refresh`, `req_get_measurementkey`,
and since 0.2.25 `req_diagnostic_pack` (answered only on a TCP 2001 connection, empty body like the CLU).
Nieobsługiwane (D-11): `req_cert_gen`, `monitor_req_control`, `req_start_fw_upgrade`,
`req_fw_upgrade`, `req_fw_upgrade_status`, `req_gen_measurements` (A-21, also over TCP).

Since 0.2.25 the same frames also come over the TCP channel 2001 (one read = one frame, the answer on the same
connection, the sender 0.0.0.0:0 like the CLU) and a remote call goes over the outgoing QoS link (port 2017 → 2001)
while the CLU feature 24 `QoS` is 1 (`docs/odstepstwa.md` I-21..I-24, Z-218).

### 6.5 Pliki opisowe

- `config.txt` (F-03): `00000000`, SN, MAC, `00000003`, `00000203`, `00000013`, `00000001`, linie
  TF-Bus instancji modułów (8.3); `\r\n`.
- `config.json` (F-08): `tfbusDevices` z instancji – `hwVer`/`fwVer` z definicji wtyczki (wartości
  prawdziwego modułu tego typu, np. IO_MODULE_DIN_8: `1`, `"2.0.2"`), `status: "OK"` (wtyczka
  w błędzie – `"DETACHED"`); `zwaveDevices: []`; `fwVer` CLU wg D-01.
- `diagnostic_pack.json` (F-09): `tfbusDiagnostic` z instancji (`fails`/`banned` = 0),
  `zwaveDiagnostic: []`, `voltage` CLU i modułów – wartość ustalona w P-19b (openClu nie mierzy
  napięcia magistrali).

---

## 7. Środowisko wykonawcze Lua

### 7.1 Rdzeń (zawsze obecny)

| Obiekt | Konstruktor | Zachowanie |
|---|---|---|
| to CLU (klasa 0) | `OBJECT:new(0, ip, nazwa)` | 31 cech, 10 metod, 7 zdarzeń z XML `fv203` (tabele D-16), m.in. `Uptime`, `Log`, `State`, data i czas, `LocalTime`, `UnixTime`, `TimeZone`, `FirmwareVersion`, `NTPServer`, DNS; metody `AddToLog`, `ClearLog`, `SetDateTime`, `SetPrimaryDNS`, `SetSecondaryDNS`. Cechy funkcji, których openClu nie ma (chmura, napięcie): wartości z P-19b. Zdarzenie `OnInit` po `SYSTEM.Init()` |
| inne CLU (klasa 1) | `OBJECT:new(1, ip, nazwa)` | `execute(0, lua)` wg F-33 i D-04; session 410 ms for a body with `:get(`/`getVar(`, else 10 ms (P-14, 0.2.1); `OnNoResponse` |
| moduł (klasa 2) | `OBJECT:new(2, sn, hwType, snHex)` | instancja wtyczki o tym SN i typie (8.3); brak → zaślepka (D-18) |
| Storage (klasa 44) | `OBJECT:new(44, "STO99999")` | wtyczka obowiązkowa (8.4, F-46): rejestracja cech, utrwalanie ich wartości w LittleFS w takcie zapisu, odtworzenie po starcie |
| elementy modułów, obiekty wirtualne | `OBJECT:new(<klasa>, …)` | rejestr klas wtyczek (8.1); brak → zaślepka (D-18) |

Metody `get/set/execute/add_event` wg F-42; limit funkcji na zdarzenie – P-15.

### 7.2 Wywołanie z sieci

`req:<ip>:<sesja>:<lua>` → `return <lua>` → korutyna (F-31) → `ReadableResult` (F-32) → `resp`
na adres i port źródłowy. `checkAlive()` z `main.lua` zwraca SN `%08x` (F-39). Brak wolnej
korutyny → `error`; kilka wyników → ostatni; błąd kompilacji lub wykonania → brak odpowiedzi (F-31).

### 7.3 `main.lua`, wczytywanie i `SYSTEM.Loop`

Wczytywanie (`require "user"`, `require "om"`, `SYSTEM.Init()` → `OnInit`) pod limitem D-10
dla wczytywania; potem pętla `SYSTEM.Loop` wg D-04 i F-40. Gotowość (przyjmowanie `req:`) po
zakończeniu `OnInit` (F-43). `SYSTEM.Wait(ms)` wg D-04.

### 7.4 Zdarzenia i korutyny

Zdarzenia, `OnInit` i wywołania z sieci w korutynach menedżera (F-47), limit
`cfg::kGrentonMaxCoroutines` (wartość z P-15); brak wolnej korutyny – zdarzenie przepada jak
w CLU, licznik w statusie.

### 7.5 Klienci i raporty

`SYSTEM:clientRegister/clientDestroy` wg F-34 (OM: port 4344). Takt raportów z P-07, format
wartości z P-10b, limit klientów i kolejność usuwania z P-15. Przed wykonaniem `req:` openClu,
jak CLU, zamienia `clientRegister(0,0,` i `clientDestroy(0,0,` na adres i port nadawcy ramki
(`lib/proto/grenton_proto/src/client_source.h`, asembler `0xbd5d2`–`0xbd682`); tekst przed wzorcem odpada.
Since 0.2.23 all four CLU rewrites run in the CLU order on `req:` and `resp:` (`mqttRegister(`, `clientRegister(0,0`,
`clientDestroy(0,0`, `mqttDestroy(`; 5.15.24 N:144700-144760) with the CLU buffer caps (ciphertext length + 65 / + 80,
the text is cut, never rejected). `SYSTEM:mqttRegister` / `mqttDestroy` register MQTT clients (36-character UUID,
report id 1); their reports go to the cloud on the CLU, openClu only counts them (A-21). Registration never limits;
the oldest clients go at the end of a poll tick while more than 100 are registered (`clientGarbageCollector`).

### 7.6 Testy natywne

- `main.lua` i `om.lua` głównego CLU ze SNAP po **anonimizacji** (SN, IP, nazwy) jako fikstury:
  wczytanie kończy się sukcesem przy **niepełnym** zestawie wtyczek (zaślepki D-18), `OnInit`
  wykonane, `SYSTEM.Loop` oddaje sterowanie, rejestracje Storage przyjęte.
- Syntetyczny `user.lua` 100 KB (generator w `tools/grenton-sim`) – pamięć Lua i stos.
- Przypadki P-10 jako testy `ReadableResult`; pętla nieskończona przerwana; przerwane
  wczytywanie (D-10); błędy argumentów w każdej `lua_CFunction` (D-02);
  `SYSTEM.Wait` i wywołanie zdalne poza korutyną (D-04).

---

## 8. Wtyczki

### 8.1 Rodzaje i rejestr

| Rodzaj | Co emuluje | Jak widzi to OM | Przykłady |
|---|---|---|---|
| **moduł** | moduł z katalogu OM (DISC 5) | linia w `config.txt`, obiekty z XML modułu (F-04, F-37) | IO_MODULE_DIN_8, RELAY_DIN_4, DIGITAL_IN_DIN, LED_RGBW_DIN, TOUCH_PANEL_FM_8 |
| **klasa obiektu** | klasa Lua używana przez moduły lub obiekty wirtualne | `OBJECT:new(<klasa>, …)` | DIN (3), DOUT (4), Timer (6), PowerSupplyVoltage (12), Calendar (15), Thermostat (18), Storage (44) |

- Rejestr w czasie kompilacji (`lib/clu/clu_registry/src/clu_registry.cpp`); ESP32 nie ładuje kodu
  w locie. „Dodanie wtyczki” = nowy katalog + jeden wpis w rejestrze.
- Moduł składa się z klas (IO_MODULE_DIN_8 = 8 × DIN + 8 × DOUT + 1 × PowerSupplyVoltage);
  klasa implementowana raz.
- Interfejs klasy (w `lib/clu/grenton_runtime`): fabryka obiektu, `get(i)`, `set(i, v)`,
  `execute(i, args)`, takt czasu, źródło zdarzeń, opis do statusu. Tabele z XML (D-16).
- Interfejs modułu: identyfikacja (`hwType`, `fwType`, `fwApiVer`, `hwVer`, `fwVer`, nazwa –
  z XML i z prawdziwego modułu tego typu), lista elementów (z XML), porty, wpis do
  `diagnostic_pack.json`.
- Wtyczka emuluje tylko typ, dla którego OM ma XML (F-04).

### 8.2 Porty wtyczek

Wtyczka nie zna LVGL ani sterowników; dostaje `InputPort` (zdarzenia wejścia z czasem),
`OutputPort` (stan do pokazania lub wysterowania), `ValuePort` (wartość liczbowa/tekstowa).
Cel portu to pin sterownika, komunikat MQTT albo inny mechanizm openClu (D-22). Wtyczka
dostaje już zdarzenie albo wartość i nie zna sposobu podpięcia.
Implementacje w `src/grenton/plugins/<nazwa>/` (ekran przez `ui::` API – atomiki i migawki).
Logika wtyczki ma testy natywne, sprzęt podłącza się osobno.

**Most portów (docs/clu-plugins.md 4.5, 0.1.90):** zadanie wtyczki (cluplug) przekazuje
zdarzenia wejść do `grenton::post_port_input()` (kolejka FreeRTOS w SRAM, rozmiar
`cfg::kGrentonPortQueueLen`) i pobiera aktualny stan wyjść przez `grenton::copy_port_outputs()`
(migawka w PSRAM pod muteksem, atomowy `seq` zmienia się przy każdej zmianie wyjścia).

**Powiązanie obiektu z portem (0.1.95–0.1.98):**
- SN modułu element (DIN, DOUT) bierze z **obiektu modułu**. W `om.lua` trzeci argument
  `OBJECT:new(<klasa>, mm_<SN>, <numer>, "<nazwa>")` to obiekt klasy 2, a nie liczba (F-36);
  czwarty to numer elementu w jego klasie (DIN 0–7, DOUT 0–7). Element, którego trzeci argument
  nie jest obiektem modułu, nie ma SN i nie jest łączony z portami.
- Numeracje są dwie. W skrypcie DIN i DOUT mają numery 0–7 w swojej klasie. Na liście modułów
  (`ports`, 8.3) i w kolejce mostu pozycje portów są wspólne: wyjścia zajmują pozycje 0–7,
  wejścia 8–15. Przeliczenie w obie strony robią `object_of_port()` i `port_of_object()`
  w `lib/modules/grenton_devices`. Kolejka mostu niesie numer DIN w jego klasie.
- Powiązanie (SN, numer) leży w slocie interpretera i znika z ponownym wczytaniem skryptu,
  razem z licznikami długości naciśnięcia i zegarami samoczynnego wyłączania wyjść.
- Zmiana listy modułów zachowuje wartości wyjść modułów, które zostały na liście (dopasowanie
  po SN i numerze wyjścia). Wyjście bez wartości ze skryptu ma 0.
- Zdarzenie wejścia, którego nie da się wstawić do kolejki, zostaje w stanie scalania kanału
  i jest ponawiane w następnym obiegu; kolejne zmiany scalają się z nim (ostatnia wartość,
  liczba zboczy). Wejście odtwarza zgubione zbocza jak `lDinClass_Isr`: ta sama wartość 1 daje
  zdarzenia zwolnienia i naciśnięcia, ta sama wartość 0 przy co najmniej dwóch zboczach – pełne
  naciśnięcie o czasie 0. Zdarzenia DIN opisują F-69 i F-70.

### 8.3 Konfiguracja urządzeń

`lib/modules/grenton_devices`: wyłącznie instancje modułów TF-Bus (D-22) – typ wtyczki, SN
(unikalny w projekcie; domyślnie z SN openClu i numeru gniazda, edytowalny), nazwa robocza,
przypisanie portów. W WWW operator dodaje moduł (typ i SN) i podpina wejścia oraz wyjścia
pod pin sterownika, komunikat MQTT albo inny mechanizm. Zapis
`/grenton/devices.json` w `storage`, edycja w WWW. Po zmianie: nowy `config.txt`/`config.json`;
OM widzi zmianę po „Odśwież moduły" (F-09b) albo wyszukaniu. Moduł usunięty z openClu, a obecny
w `om.lua` – zaślepka (D-18) do ponownej wysyłki z OM. Limit: `maxTfBusModules=48` (F-02).

JSON listy (`schema` 1, tablica `modules`, pole `rev`): `type`, `sn` (1…0x7FFFFFFF, różny od SN
openClu i od innych modułów), `name` (1–32 znaki), opcjonalny obiekt `ports` (id portu → cel
na openClu, np. `button0`, `led.3`, `esp32/gpio6`; pusty albo brak = indeks portu). Domyślny SN:
`(SN panelu + gniazdo) & 0x7FFFFFFF`, gniazdo od 1, jak `moduleSerial` w `device.js`.
Typ etapu 2: `IO_MODULE_DIN_8`, porty `dout0`…`dout7`, `din0`…`din7`, `voltage`.
Plan step 4.2 (0.1.249) adds `ANALOG_DIN` (ports `ain0`…`ain6` value, `aout0`…`aout3` value_out),
`DIGITAL_INPUT_MINI_FM` (`din0`, `din1`, `voltage`) and the 1-Wire sensor `ONE_WIRE` (`temp`). A sensor
has the field `hub` = SN of its hub module on the list (`DIGITAL_INPUT_MINI_FM` or `ANALOG_DIN`), at
most 20 sensors per hub (operator request of plan step 4.2; the CLU itself has one table of 160
sensors, F-82), and an SN up to 0xFFFFFFFF (low 32 bits of the ROM serial). `config.txt` gets the
TF-Bus lines first, then `<SN>:ff:28:03` for every sensor; CONFIG.JSON and the diagnostic JSON list
TF-Bus devices only (F-83). Numeric ports carry a value channel (kind `analog_in`, `analog_out`,
`temperature`, `voltage`, `light`; unit; range) and a "no data" state until a data source reports;
the sources are the MQTT plugin (0.1.250) and the 1-Wire bus plugin (0.1.251, docs/clu-plugins.md 13). Definition tables:
`scripts/gen/clu_tables.py` from the operator's OM project (`.omp`).
Pozycja portu na liście (`dout0`…`dout7` = pozycje 0–7, `din0`…`din7` = pozycje 8–15) to nie numer
obiektu w skrypcie: `dinN` odpowiada obiektowi DIN o numerze N w swojej klasie, `doutN` obiektowi
DOUT o numerze N (przeliczenie – 8.2). Moduł w skrypcie wskazuje trzeci argument `OBJECT:new`
elementu, czyli obiekt klasy 2 z tym SN.
Nieznane klucze są pomijane. Plik zapisuje później `file_store`; biblioteka tylko
sprawdza i składa JSON.

Pole `target` portu (0.1.90): do 33 znaków `[A-Za-z0-9_\-.\/]`. Format kanału wtyczki:
`<wtyczka>/<kanał>` (np. `esp32/gpio6`). `GET /api/grenton/devices` zwraca pole `rev`;
`PUT` z polem `rev` niezgodnym z bieżącym zwraca 409 z komunikatem „Lista modułów
zmieniła się – odśwież". Znaczenie pola `target` opisuje docs/clu-plugins.md 4.4.

### 8.4 Wtyczki etapu 2

| Wtyczka | Dlaczego |
|---|---|
| klasa Storage (44) | w każdym `om.lua` CLU, rejestracje na najwyższym poziomie pliku i utrwalanie cech użytkownika (F-36, F-46) |
| klasa Timer (6) | najczęstszy obiekt wirtualny (8 w głównym CLU) |
| klasa Calendar (15) | obiekt wirtualny Kalendarza: reguły CRON (5 pól), czas do/od wykonania, sterowanie stanem i pomijanie wystąpień; trwałość modyfikowanych ustawień w `a:\SETTINGS.USR` (first-update rule F-106) |
| klasa Thermostat (18) | obiekt wirtualny Termostatu: 15 cech, 21 metod, 7 zdarzeń, harmonogram tygodniowy Base90 (15 min/30 min/1 h), histereza grzania/chłodzenia (cyfrowa i analogowa), odczyt czujnika, sterowanie siłownikiem, trwałość ustawień w `/object-settings.txt` |
| klasy DIN (3), DOUT (4), PowerSupplyVoltage (12) | elementy modułu wzorcowego |
| moduł **IO_MODULE_DIN_8** (`0x1E`, `02/02`) | wzorzec mechanizmu: 8 wejść (z wtyczek; do 0.1.183 także przyciski na ekranie), 8 wyjść; 5 takich modułów w instalacji – sprawdzona ścieżka OM i prawdziwe egzemplarze do odczytów (P-19) |
| klasy AnalogIN (12, wariant na ANALOG_DIN), AnalogOUT (13), ONEW_SENSOR (23) | plan step 4.2: `value_io`, field logic `lib/modules/value_events` (F-81, F-82) |
| moduły **ANALOG_DIN** (`0x19`, `02/01`), **DIGITAL_INPUT_MINI_FM** (`0x37`, `02/01`), czujnik **ONE_WIRE** (`ff`, `28/03`) | plan step 4.2; production has one of each hub and 3 sensors (F-83) |

Kolejne wtyczki – osobne, małe zmiany po etapie 2, każda z testem natywnym i wpisem w `CHANGELOG.md`.

---

## 9. Etapy wdrożenia – historia

Stage 1 (Node.js tool `tools/grenton-sim`, measurements `docs/grenton-pomiary.md`, gate 1) and stage 2 (openClu as a CLU
with the plugin mechanism, 2.1–2.3) were delivered in 0.1.x; the stage-2 installation trial 2.4 (`docs/testy.md` 13)
was never closed formally and is part of the board acceptance checklist 0.5 (AC-3). Stage 3 (screen bound to Grenton,
own subscriptions to other CLUs) was withdrawn by the operator on 2026-10-11 and removed in 0.1.200–0.1.203 (last full
code `717b1ad`, 0.1.202). Stage 4 (SmartPanel simulation and CLU compatibility): steps 4.1–4.6 shipped in
0.1.249–0.2.27 (web navigation, module catalogue, MQTT, 1-Wire, all virtual classes, SmartPanel stages 1–14); its gate
trial 4.7 is the board acceptance checklist 0.5. Then: multi-board port (0.2.29–0.3.0), PSRAM required and the
KC868-A8 dropped (0.3.37), port 24 console stages A/B (0.3.32, 0.3.38), code review batches B1–B5 (0.3.39–0.3.43).

Next: board acceptance 0.5, the KC868-A2v3 target, TF-Bus modules by weight (`docs/zgodnosc.md` ch. 4). Full plans:
`docs/archiwum/plany-etapow.md`; details per version: `CHANGELOG.md`.

---

## 10. Ryzyka

| Ryzyko | Skutek | Ograniczenie |
|---|---|---|
| Wiele klas obiektów (12 wirtualnych w XML CLU, 37 klas w `om.lua` głównego CLU) | obiekt bez wtyczki | zaślepki D-18 (openClu działa, status pokazuje braki), wtyczki dokładane osobno |
| Rozgłoszone discovery ogłusza CLU w sieci (F-13a) | przerwa w pracy produkcyjnych CLU | D-21: odizolowana sieć, discovery na adres, `probe` bez discovery |
| Widok firmware OM porównuje `fwVer` (F-09a) | openClu oznaczony jako przestarzały; próba aktualizacji kończy się błędem (D-11) | P-20, decyzja D-01 po pomiarze, opis w WWW openClu |
| Czas wczytania dużych `om.lua`/`user.lua` | przekroczenie watchdoga, przerwane wczytywanie | P-22 przed implementacją, limit wczytywania D-10 |
| SN modułu wtyczki koliduje z prawdziwym modułem | OM myli obiekty (`mm_<SN>`) | SN edytowalny, ostrzeżenie w WWW |
| Firmware 5.15 różni się od 5.13 (DUMP) | szczegóły semantyki | `probe` na głównym CLU 5.15; tolerancyjne wejście |
| Brak składania fragmentów IP | duże `req:` nie docierają | P-17; limit opisany; `sdkconfig` – osobna decyzja |
| Zapis flash przy pracy ekranu | chwilowe zakłócenie | jak przy OTA |
| Klucz projektu w NVS bez szyfrowania flash | fizyczny odczyt ujawnia klucz | opis; szyfrowanie flash – osobna decyzja |
| Stałe fabryczne w każdej kopii OM | przejęcie urządzenia w fazie fabrycznej | D-12, D-13, D-14 |
| `longjmp` Lua omija destruktory C++ | zablokowany muteks | D-02, testy błędów argumentów |
| Aktualizacja OM | zmiana protokołu, stałych lub XML | `extract-constants` (skróty SHA-256), `xml2tables` (różnice tabel), przebieg z `device-sim` |

---

## 11. Zmiany w zasadach projektu

Do `CLAUDE.md` z pierwszym kodem etapu 2:

- tabela podziału: `lib/vendor/lua/` (biblioteka zewnętrzna bez zmian); `lib/clu/grenton_runtime`
  i `lib/clu/clu_objects` mogą zależeć od `lib/vendor/lua`; wiersz `tools/` (Node.js, moduły wbudowane,
  `node --test`); wtyczka = katalog w `lib/clu/clu_objects/` (+ porty w `src/grenton/plugins/`)
  i wpis w rejestrze;
- zadanie `grenton` w `cfg::kTask*` i w `docs/architektura.md`;
- wyjątek od „brak `new`/`malloc` w pętlach pracy”: alokator Lua w PSRAM z limitem
  `cfg::kGrentonLuaHeapBytes` (D-02);
- sekrety `SECRET_GRENTON_FACTORY_*` tylko w `grenton_secrets.h` (operator 2026-10-13), z
  `extract-constants.js`; zakaz umieszczania ich w kodzie, dokumentach, wektorach testowych i dzienniku;
- „Lua wyłącznie z zadania `grenton`”; w `lua_CFunction` brak obiektów RAII żywych w chwili błędu;
  funkcje czekające sprawdzają `lua_isyieldable` (D-04);
- wyjątki zależności: `grenton` → `net::request_static_ip()`, `power_manager::set_grenton_inhibit()`;
- tabele indeksów Grentona tylko z `xml2tables` (wyjątek: klasy bez XML – z DUMP, D-16);
  nowe `supervisor::Stage` na końcu enum;
- pomiary i testy z discovery tylko w odizolowanej sieci albo na adres (D-21).

---

## 12. Odrzucone warianty

| Wariant | Powód |
|---|---|
| Emulacja przekaźnika `CLU_WIFI_RL` (wersja 1 planu) | zamknięty zestaw obiektów (2 DIN + 2 DOUT, jedyny obiekt wirtualny Timer, `maxTfBusModules=0`); rozszerzenie wymagałoby własnego XML; firmware przekaźnika niedostępny, DUMP jest z `CLU_ZWAVE_2` |
| Własne `clu_*.xml`/`module_*.xml` | aktualizacja OM nadpisuje `device-interfaces/`; ingerencja w każdą instalację OM; wtyczki na katalogu OM dają to samo |
| openClu jako zdalny klient CLU (DISC 6.2) | nie jest CLU; zostaje jako źródło danych w etapie 3 |
| Gate_HTTP (DISC 6.3) | dodatkowy przeskok, brak obiektów w OM |
| Emulacja magistrali TF-Bus (RS-485) | niezmierzona prędkość, openClu nie jest modułem; wtyczki dają moduły bez magistrali |
| Starsza wersja `CLU_ZWAVE_2` (fwApiVer < 0x203) | brak korzyści, mniejszy zestaw funkcji |
| `nil` dla obiektu bez wtyczki | przerywa wczytywanie `om.lua` (D-18) |
| Tryb jawny discovery, zmiana IP przy discovery/`refresh_modules`, aktualizacje firmware z OM | D-09, D-06, rozdz. 1 |
| Dynamiczne ładowanie wtyczek | ESP32 bez ładowania kodu w locie; rejestr w czasie kompilacji prostszy i testowalny |
| Obiekty Z-Wave | tylko moduły TF-Bus (1-Wire: czujniki `ONEW_SENSOR` na module-hubie, D-22), dodawane w WWW z SN; wejścia i wyjścia pod pin sterownika, komunikat MQTT albo inny mechanizm (D-22) |
