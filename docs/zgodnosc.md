# Zgodność openClu z CLU Grentona

Stan dla openClu **1.13.2**. Punktem odniesienia jest `CLU_ZWAVE_2` (`fwType 3`, `fwApiVer 0x203`, `hwType 0x13`,
`hwVer 1`) z firmware 5.13.02 i 5.15.24 oraz pliki interfejsu z Object Managera 1.13.1.

Dokument wymienia elementy prawdziwego CLU i mówi, które z nich openClu odtwarza. Świadome różnice opisuje
[odstepstwa.md](odstepstwa.md), a zachowanie CLU, z którego wynikają wiersze, [grenton.md](grenton.md)
i [grenton-pomiary.md](grenton-pomiary.md).

## Współczynnik zgodności

Współczynnik to udział elementów CLU, które openClu odtwarza:

`zgodność = (pełne + 0,5 × częściowe) / elementy w zakresie × 100 %`

Elementy w zakresie to wszystkie elementy bez tych o statusie `poza zakresem`. Statusy `zaślepka` i `brak` liczą
się jako 0.

| Obszar | Zgodność | Elementy w zakresie | Pełne / częściowe | Poza zakresem |
|---|---|---|---|---|
| 3.1 Usługi sieciowe i protokół | 96 % | 45 | 41 / 4 | 12 |
| 3.2 Konsola telnet CLU (port 24) | 71 % | 39 | 19 / 17 | 9 |
| 3.3 Obiekt CLU (klasa 0) | 99 % | 47 | 46 / 1 | 6 |
| 3.4 Środowisko Lua | 98 % | 40 | 38 / 2 | 0 |
| 3.5 Obiekty wirtualne CLU | 83 % | 21 | 14 / 7 | 1 |
| 3.6 Moduły TF-Bus | 13 % | 36 | 2 / 5 | 3 |
| 3.7 Pliki CLU na `a:` i `m:` | 94 % | 17 | 15 / 2 | 3 |
| 3.8 Zachowania i limity | 98 % | 22 | 21 / 1 | 1 |
| **razem** | **81 %** | **267** | **196 / 39** | **35** |

Tabela dotyczy obrazu pełnego, czyli płytek ESP32-S3 ze skryptami Lua. Obraz LITE (KC868-A8, bez PSRAM i bez
Lua) wykonuje projekt z Object Managera w silniku statycznym. To, czego LITE nie robi (interpreter Lua,
`user.lua`, obiekty wirtualne, ramki `req:` spoza gramatyki statycznej, ramki TCP powyżej 2 KB), opisują
odstępstwa A-100…A-107 i nie wchodzi do tej tabeli. Obraz modułu TF-Bus ma osobną tabelę w rozdziale 3.9.

## 1. Jak czytać

Każdy wiersz to jeden element prawdziwego CLU. Kolumny:

- **Element** – co to jest.
- **Oryginał** – skąd znane jest zachowanie CLU: `F-xx` to ustalenia z [grenton.md](grenton.md), `P-xx` to pomiary
  z [grenton-pomiary.md](grenton-pomiary.md), „XML” to pliki interfejsu Object Managera, nazwy funkcji pochodzą
  z analizy firmware CLU.
- **openClu: status** – według skali poniżej.
- **Gdzie** – plik w kodzie openClu (w nawiasie funkcja).
- **Uwagi** – różnice i odwołania: `D-xx` to decyzje projektowe z [grenton.md](grenton.md), `A-xx` i `I-xx` to
  wpisy z [odstepstwa.md](odstepstwa.md). Słowo „hipoteza” oznacza zachowanie CLU, którego nie potwierdzono.

| Status | Znaczenie |
|---|---|
| `pełne` | działa jak w oryginale; różnice niewidoczne dla Object Managera i skryptu są w uwagach |
| `częściowe` | działa, ale część zachowania albo limit różni się od oryginału |
| `zaślepka` | element istnieje i przyjmuje wywołania, ale nic nie robi albo podaje stałą wartość |
| `brak` | openClu tego nie ma |
| `poza zakresem` | świadomie pominięte; w nawiasie decyzja |

Dotyczy całego dokumentu: `OBJECT:new` z numerem klasy, dla której openClu nie ma obsługi, zwraca `nil`, także
gdy CLU taką klasę zna. Wszystkie klasy wirtualne CLU są obsługiwane, więc dotyczy to tylko klas elementów modułów
TF-Bus spoza katalogu openClu (A-34). Plik `om.lua` z obiektem takiej klasy nie wczyta się w całości.

## 2. Podsumowanie

Liczba wierszy z danym statusem w każdym obszarze.

| Obszar | pełne | częściowe | zaślepka | brak | poza zakresem | razem |
|---|---|---|---|---|---|---|
| 3.1 Usługi sieciowe i protokół | 41 | 4 | 0 | 0 | 12 | 57 |
| 3.2 Konsola telnet CLU (port 24) | 19 | 17 | 3 | 0 | 9 | 48 |
| 3.3 Obiekt CLU (klasa 0) | 46 | 1 | 0 | 0 | 6 | 53 |
| 3.4 Środowisko Lua | 38 | 2 | 0 | 0 | 0 | 40 |
| 3.5 Obiekty wirtualne CLU | 14 | 7 | 0 | 0 | 1 | 22 |
| 3.6 Moduły TF-Bus | 2 | 5 | 0 | 29 | 3 | 39 |
| 3.7 Pliki CLU na `a:` i `m:` | 15 | 2 | 0 | 0 | 3 | 20 |
| 3.8 Zachowania i limity | 21 | 1 | 0 | 0 | 1 | 23 |
| **razem** | **196** | **39** | **3** | **29** | **35** | **302** |

## 3. Obszary

### 3.1 Usługi sieciowe i protokół

| Element | Oryginał | openClu: status | Gdzie | Uwagi |
|---|---|---|---|---|
| UDP 1234, jedno gniazdo z rozgłaszaniem | F-09b | pełne | `task.cpp` (`open_sockets`) | D-03; pętla budzi się na przychodzący pakiet UDP, TFTP i TCP |
| Kanał ramek TCP 2001: nasłuch, jedno `recv` to jedna ramka, ta sama koperta AES, odpowiedź na tym samym gnieździe | zadanie TCP, `tcp_send_resp` | częściowe | `src/grenton/proto/tcp/listener.cpp`, `tcp_io.cpp`, `lib/proto/grenton_proto/src/tcp_channel.cpp` | jak CLU: odpowiedzi kierowane na 0.0.0.0 przepadają, `req_reset` zamyka wszystkie połączenia (A-1). Różnice: 30 połączeń jest wspólnych z łączem QoS, na KC868-A8 są 2 (I-21); wysyłanie nie blokuje, a odpowiedź przy pełnym buforze przepada (I-22); ramki czekają na czas wiązania adresu (I-24) |
| QoS: łącze wychodzące 2017 → 2001 i wywołania `execute(0, …)` po TCP | `tcp_conn_handler`, `tcp_send_req` | częściowe | `src/grenton/proto/tcp/qos_link.cpp`, `src/grenton/script/remote.cpp`, `src/grenton/script/vm_host.cpp` (`send_remote_req`) | obiekt innego CLU utworzony z QoS 1 dostaje łącze TCP; wywołanie idzie po TCP, gdy łącze działa, inaczej po UDP. Różnice: ponowienie połączenia raz na przebieg pętli zamiast co 5 ms (I-23); ramka nieprzyjęta od razu przez gniazdo idzie po UDP (I-22); wspólna pula połączeń (I-21) |
| `req_discovery_clu` → `resp_discovery_clu` po 1…9901 ms, odświeżony `config.txt` | F-13, `Crypt_HandleDiscoveryReq` | pełne | `key_frames.cpp`, `deferred_replies.cpp`, `grenton_keys.cpp` | D-13; odpowiedź szyfrowana kluczem Grentona i wektorem z chwili wysyłki |
| Zmiana adresu przy discovery z innej podsieci | F-14 | poza zakresem (D-06) | – | adres nadaje tylko `req_set_clu_ip` (A-24) |
| Po discovery CLU przyjmuje tylko klucz prywatny | F-13a | pełne | `grenton_keys.cpp` | jeden bieżący klucz i wektor jak w CLU |
| Faza fabryczna wykonuje każdą ramkę, także `req:` | F-13a | poza zakresem (D-13) | `dispatch.cpp` | w fazie fabrycznej openClu przyjmuje tylko discovery, `set_clu_ip` i `set_key` |
| `req_set_clu_ip` → `resp_set_clu_ip:<SN>:<IP>` | F-68 | pełne | `set_clu_ip.cpp`, `grenton_ip.cpp`, `src/net/volatile_bind.cpp` | D-06: openClu nie ma adresu domyślnego, przy odrzuceniu odpowiada bieżącym adresem. Adres jest najpierw wiązany (sonda ARP), ustawienia zapisywane dopiero po związaniu; A-25, I-18 |
| `req_set_key` → `resp:OK`, nowa para kluczy | `Crypt_HandleSetKeyReq` | pełne | `key_frames.cpp`, `grenton_keys.cpp` | zawsze `resp:OK`; pusty klucz zostawia bieżący (I-17) |
| Zapis klucza projektu przy `req_start_ftp` | F-15 | pełne | `tftp_frames.cpp`, `keys_nvs.cpp` | D-12: klucz w NVS; nieudany zapis jest w dzienniku i na stronie Przegląd, TFTP startuje mimo to jak w CLU |
| AES-128-CBC/PKCS5, klucze: fabryczny, prywatny, projektu | F-10 | pełne | `grenton_crypto.cpp`, `src/grenton/proto/crypto/aes_mbedtls.cpp` | – |
| Druga próba kluczem fabrycznym tylko dla discovery | F-11 | pełne | `grenton_keys.cpp` | – |
| Brak trybu jawnego | F-11 | pełne | – | D-09 |
| Typ ramki po nazwie, odrzucenie znaków spoza 32..126 | F-12 | pełne | `grenton_frames.cpp` (`identify_frame`) | D-08 |
| Sesja `%08x`, ramki wychodzące bez `\r\n` | F-16, F-17 | pełne | `grenton_frames.cpp` (`parse_req`, `scan_hex8`) | D-08 |
| `req:` → `return <lua>` w korutynie, wynik w formacie `ReadableResult` | F-31, F-32 | pełne | `dispatch.cpp` (`handle_frame`), `script_jobs.cpp` (`Vm::run_req_chunk`), `readable_result.cpp` (`format_readable`) | błąd kompilacji albo wykonania: brak odpowiedzi; liczba całkowita drukowana jak w CLU (`2.0` → `2`) |
| `req:` pomijane do gotowości (`OnInit`) | F-43 | pełne | `udp_dispatch.cpp` (`route_req`), `script_load.cpp` (`Vm::ready`) | w trybie awaryjnym gotowość po 3000 ms |
| Odpowiedź do 2047 B, dłuższa jako pusta wartość | F-32 | pełne | `req_eval.h` (`Vm::kMaxBody`), `script_jobs.cpp` (`drop_reply`) | – |
| Odbiór datagramu do 2047 B | F-32, P-15 | częściowe | `runtime.h` (`kDatagram`) | SDK nie składa fragmentów IP, datagram powyżej ok. 1472 B przepada (I-2) |
| Podstawienie `clientRegister(0,0,` / `clientDestroy(0,0,` | F-34 | pełne | `client_source.cpp`, `req.cpp` | także w `resp:` |
| Podstawienie `mqttRegister(` / `mqttDestroy(` | analiza firmware | pełne | `client_source.cpp` | – |
| `SYSTEM:mqttRegister` / `SYSTEM:mqttDestroy` | `mqttRegister`, `mqttDestroy` | pełne | `script_load.cpp` | raporty w CLU idą do chmury; openClu ich nie wysyła (A-21) |
| `resp:` – odpowiedź innego CLU na wywołanie openClu | F-33 | pełne | `src/grenton/script/remote.cpp`, `src/grenton/proto/udp/dispatch.cpp` | sprawdzone tylko testami na komputerze |
| Serwer klientów: `SYSTEM:clientRegister`, raport przy zmianie, życie 60 taktów, 100 klientów | F-34, P-15 | pełne | `script_load.cpp` (`report_of`, `poll_clients`), `text_builder.cpp` | raport ograniczony do 16 KB (`cfg::kGrentonClientReportMaxBytes`, D-44, A-29) |
| `SYSTEM:clientDestroy` | F-34 | pełne | `script_load.cpp` (`Vm::system_client_destroy`) | – |
| Wywołanie albo odpowiedź na własny adres openClu | `UDPs_SendReq`, `UDPs_SendResp` | pełne | `socket.cpp` (`to_own_address`), `task.cpp` | nie jest wysyłane ani wykonywane; kończy się `OnNoResponse` |
| Wspólny cel odpowiedzi (adres i port discovery) | analiza firmware | pełne | `runtime.h` (`control_peer`) | ustawiany przez discovery, `req_refresh_modules` i `req_set_clu_ip` |
| `CLUx:execute(0, "<lua>")` do innego CLU | F-33 | pełne | `remote.cpp`, `clu_env.cpp` (`remote_session_ms`) | czas sesji jak w CLU: 410 ms dla `:get(` i `getVar(`, 10 ms dla pozostałych, potem `OnNoResponse` |
| `OnNoResponse` innego CLU | F-33 | pełne | `remote.cpp` (`remote_cont`) | – |
| `req_reset` → przeładowanie skryptów, `resp_reset` | analiza protokołu | pełne | `tftp_frames.cpp` | CLU restartuje procesor; openClu przeładowuje tylko skrypty, `Uptime` się nie zeruje (A-1) |
| `req_check_alive` → `resp_check_alive:<sesja>` | F-44 | pełne | `session_frames.cpp` | – |
| `req_get_measurementkey` → `resp_get_measurementkey:<sesja>:<klucz albo nil>` | F-73 | pełne | `session_frames.cpp` (`handle_measurement_key`), `udp_dispatch.cpp` (`format_measurement_key_reply`) | klucz z cechy 34 |
| `checkAlive()` przez `req:` | F-39, F-44 | pełne | `udp_dispatch.cpp` (`req_fallback_result`) | – |
| `req_refresh_modules` (rozgłoszenie) | F-09b | pełne | `key_frames.cpp`, `deferred_replies.cpp` | – |
| `req_refresh_config` | F-09a, F-103 | pełne | `session_frames.cpp`, `task.cpp` | odpowiedź po 1500 ms, ramki UDP czekają (P-34) |
| `req_diagnostic_refresh` | F-09 | pełne | `session_frames.cpp` | `SUCCESS`, a `ERROR:2`, gdy pliku nie da się zapisać |
| `req_start_ftp` / `req_tftp_stop` | F-15, F-18, F-71 | pełne | `tftp_frames.cpp` | – |
| `req_reload_scripts` | F-73 | pełne | `grenton_frames.cpp` (`identify_frame`) | CLU tej ramki nie zna; pomijana jak w CLU |
| `req_cert_gen` | analiza protokołu | poza zakresem (chmura) | `grenton_frames.cpp` (`identify_frame`) | – |
| `monitor_req_control`, `monitor_resp_*` | analiza protokołu | poza zakresem (monitor pakietów) | `grenton_frames.cpp` (`identify_frame`) | – |
| `req_start_fw_upgrade`, `req_fw_upgrade`, `req_fw_upgrade_status`, `resp_fw_upgrade_status` | analiza protokołu | poza zakresem (D-11) | `grenton_frames.cpp` (`identify_frame`) | openClu ma własną aktualizację OTA |
| `req_diagnostic_pack` / `resp_diagnostic_pack` | `diagnosticPackReq` | pełne | `session_frames.cpp` (`handle_diagnostic_pack`), `udp_dispatch.cpp` | odpowiedź tylko na połączeniu TCP 2001, z pustą treścią jak w CLU; po UDP pomijane |
| `req_gen_measurements`, `meas_file_download` | analiza protokołu | poza zakresem (pomiary) | `grenton_frames.cpp` (`identify_frame`) | – |
| `broadcast`, `clu_raport` | analiza protokołu | pełne | `grenton_frames.cpp` (`identify_frame`) | openClu ich nie rozpoznaje; hipoteza: CLU też nie |
| Aplikacja mobilna (`req:hello`, discovery aplikacji) | analiza protokołu | poza zakresem | – | – |
| Serwer TFTP 69 po `req_start_ftp`, koniec po 120 s | F-71 | pełne | `lib/proto/tftp_server`, `task.cpp` | jedna transakcja naraz i retransmisje jak w CLU; nazwy plików według reguł systemu plików CLU (F-104, F-105); A-81 |
| Wolumin `a:` | analiza firmware | pełne | `file_store.cpp` (`FileStore::mount`) | katalog `a` na partycji LittleFS (punkt montowania `/fs`); 512 KB na plik, 2 MB razem (`cfg::kGrentonFileMaxBytes`) |
| Wolumin `m:` | F-09 | pełne | `file_store.cpp` (`FileStore::mount`) | w CLU RAM-dysk 6 MB; w openClu we flash, przetrwa restart (A-2); `DIAGNOSTIC_PACK.JSON` tworzony przy odczycie |
| `netascii` jak `octet`, opcje RRQ/WRQ pomijane, bloki 512 B | F-19, P-08 | pełne | `tftp_server.h` | – |
| Telnet 23 – strumień dziennika (1 klient, poziomy, kolejka 10 000 B) | F-57–F-62, F-85–F-88 | pełne | `telnet_server.cpp`, `lib/proto/telnet_log` | nasłuch tylko przy włączonym logowaniu; drugi klient jest odrzucany (A-18, A-62) |
| Telnet 24 – powłoka serwisowa | F-95–F-97 | częściowe | `telnet_shell_server.cpp`, `lib/proto/telnet_shell` | login z `grenton_secrets.h` (A-7); drugi klient jest odrzucany zamiast czekać w kolejce (A-62); polecenia w rozdz. 3.2 |
| Klient NTP | analiza firmware | pełne | `platform/src/net/net.cpp` (SNTP), `clu.cpp` (`clu_tick`) | serwer z cechy 22 (D-23); skrypt widzi rytm CLU: zegar CLU przyjmuje czas systemowy 600 taktów po utworzeniu obiektu CLU i co 24 h |
| MQTT do AWS IoT (8883, mTLS) | analiza firmware | poza zakresem (chmura) | – | – |
| Tunel `clu/<SN>/inbound` / `outbound` | analiza firmware | poza zakresem (chmura) | – | – |
| Wysyłka powiadomień `push/<SN>/<objectId>` | analiza firmware | poza zakresem (chmura) | – | obiekt Push: rozdz. 3.5 |
| Certyfikaty chmury i ich odnawianie | P-13 | poza zakresem (chmura) | – | `CLOUD-PUBLIC.CRT`: rozdz. 3.7 |
| HTTP | `CLU_ZWAVE_2` nie ma serwera HTTP; klasy 120 i 121 należą do `GATE_HTTP` | poza zakresem | – | strona WWW openClu ([api.md](api.md)) to funkcja openClu, nie CLU |

### 3.2 Konsola telnet CLU (port 24)

Wszystkie polecenia powłoki CLU w kolejności, w jakiej wypisuje je `?` (F-100). Polecenia plikowe działają na
woluminach openClu, a polecenia TF-Bus na modułach symulowanych. Konsolę mają obrazy pełne; KC868-A8 (LITE) jej
nie ma (A-71).

| Element | Oryginał | openClu: status | Gdzie | Uwagi |
|---|---|---|---|---|
| login, hasło, znak zachęty `a:\>`, `Invalid command`, `#`, `!` | F-95, F-96, F-100, F-101 | częściowe | `lib/proto/telnet_shell` (`shell_session.cpp`), `telnet_shell_server.cpp` | bez limitu prób i limitu bezczynności jak w CLU; nieznane: głębokość kolejki oczekujących klientów w CLU (P-29) i działanie Backspace w haśle |
| `?`, `help [<command>]` | F-96, F-100 | pełne | `shell_commands.cpp` | 46 poleceń, tekst zgodny co do bajta |
| `cd <directory>` | F-98, F-104 | pełne | `shell_file_commands.cpp`, `shell_path.cpp`, `file_store_shell.cpp` | prawdziwe katalogi |
| `dir [<filespec>] [<attr>]` | F-98, F-102, F-104, F-105 | częściowe | `shell_file_commands.cpp`, `shell_volume.cpp`, `file_store.cpp` | brak atrybutów plików i aliasów `~1`; kolejność wpisów według LittleFS (I-31) |
| `cls` | F-98 | pełne | `shell_info_commands.cpp` | – |
| `ipconfig [<device>] [<command>]` | F-98, F-100, F-102, F-103 | częściowe | `shell_info_commands.cpp`, `shell_net.cpp`, `shell_provider.cpp`, `volatile_bind.cpp` | wszystkie podpolecenia z tekstami CLU; `staticip`, `dhcp`, `unbind`, `dns` działają do restartu. Różnice: klient DHCP (I-6), brama bez argumentu (I-5), sonda ARP (I-7, P-35), zapis ustawień (P-33) |
| `ipconfig [<device>] phyinfo` | `Shell_ipcfg_phy_registers` | częściowe | `shell_info_commands.cpp`, `net.cpp` | płytki z Ethernetem RMII: rejestry 0–31 w formacie CLU; W5500: jedna linia z rejestrem PHYCFGR; Wi-Fi: „Error reading phy registers!” (I-3) |
| `ipconfig [<device>] init [<MAC>]` | F-102 | częściowe | `shell_info_commands.cpp` | stała odpowiedź `0000a419`; na płytkach Wi-Fi bez urządzenia Ethernet (I-3) |
| `ipconfig [<device>] task [start <priority> <period> \| stop]` | F-102 | częściowe | `shell_info_commands.cpp`, `shell_provider.cpp` | teksty i błędy CLU; stan zmienia tylko linię „Link status task” (I-3) |
| `netstat` | F-98 | pełne | `shell_info_commands.cpp` | nic nie wypisuje |
| `sendto <host> <port> [<length>] [<count>]` | `Shell_sendto`, F-105 | częściowe | `shell_system_commands.cpp`, `shell_sendto.cpp` | prawdziwe datagramy; tylko adres IPv4 w zapisie kropkowym, najwyżej 50 × 1472 B (P-42) |
| `tftpd [start\|stop]` | `Shell_TFTPd`, F-102 | pełne | `shell_system_commands.cpp`, `tftp_frames.cpp` | `start` otwiera serwer TFTP na 120 s |
| `copy <source> <dest>` | `Shell_copy` | pełne | `shell_file_write_commands.cpp`, `file_store_shell.cpp` | limity 512 KB na plik i 2 MB razem (I-19) |
| `del <file>` | `Shell_del` | pełne | jw. | – |
| `mkdir <directory>` | `Shell_mkdir` | pełne | `shell_file_write_commands.cpp`, `file_store_shell.cpp` | – |
| `read <filename> <bytes> [<seek_mode>] [<offset>]` | F-98, F-104 | pełne | `shell_file_commands.cpp` | – |
| `ren <oldname> <newname>` | `Shell_rename`, F-105 | pełne | `shell_file_write_commands.cpp`, `shell_path.cpp`, `file_store_shell.cpp` | pliki i katalogi |
| `rmdir <directory>` | `Shell_rmdir` | pełne | `shell_file_write_commands.cpp`, `file_store_shell.cpp` | – |
| `format <drive:> [<volume label>]` | `Shell_format`, F-102 | częściowe | `shell_file_write_commands.cpp`, `file_store_shell.cpp`, `shell_volume.cpp` | usuwa wszystkie pliki woluminu; kod błędu to hipoteza |
| `mount` | `Shell_mount`, F-105 | częściowe | `shell_system_commands.cpp` | nazwy domyślne wskazują `m:`; nowego RAM-dysku nie da się utworzyć (I-30) |
| `hexdump <file>` | F-98, F-104 | pełne | `shell_file_commands.cpp` | – |
| `reset` | `Shell_reset` | pełne | `shell_system_commands.cpp`, `shell_provider.cpp` | natychmiastowy restart |
| `boot` | `Shell_boot` | zaślepka | `shell_system_commands.cpp` | `Error!` |
| `mem` | F-98, F-100, F-104 | częściowe | `shell_info_commands.cpp`, `shell_provider.cpp` | format CLU, liczby dotyczą sterty openClu; bez testu pamięci flash (A-15) |
| `version` / `ver` | F-98, F-100 | pełne | `shell_info_commands.cpp` | tekst `5.15.24-2635-0-g84d87dde` |
| `lsmod` | F-98, F-100, F-104 | pełne | `shell_info_commands.cpp`, `shell_items.cpp`, `shell_provider.cpp` | tylko moduły z obiektem Lua, w kolejności tworzenia |
| `testcr` | `Shell_crypttest` | pełne | `shell_system_commands.cpp` | CLU drukuje niezainicjowany bufor, openClu pusty (I-29) |
| `set_key <tekst>` | `Shell_setSecretKey`, F-102 | pełne | `shell_system_commands.cpp`, `shell_provider.cpp` | zapisuje ustawienie `clu_pass`, dokładnie 8 znaków |
| `setsn <numer>` | `Shell_setSN` | częściowe | jw. | zapisuje ustawienie `clu_sn`; błąd CLU z zapisem śmieci do hasła nie jest odtwarzany (A-13) |
| `getsn` | F-98 | pełne | `shell_info_commands.cpp` | – |
| `test` (Home ID Z-Wave) | `Shell_test` | poza zakresem | `shell_system_commands.cpp` | tekst CLU `Z-Wave Fail`; Z-Wave poza projektem (D-22) |
| `msg_debug [on/off]` | `Shell_msg_debug`, F-105 | częściowe | `shell_system_commands.cpp`, `shell_msg_debug.cpp`, `telnet_shell_server.cpp` | drukuje ramki w formacie CLU; blok, który się nie mieści, jest pomijany; bez debugowania MQTT (P-42) |
| `stat_debug` | F-100, F-105 | zaślepka | `shell_system_commands.cpp` | teksty CLU; bez wydruku statystyk (P-27) |
| `diagnostic_pack` | F-98, F-104 | częściowe | `shell_info_commands.cpp`, `catalog.cpp` | JSON w układzie CLU; napięcie modułów, liczniki błędów i lista Z-Wave są stałe (I-32) |
| `killme <command>` | `Shell_killme` | częściowe | `shell_system_commands.cpp` | teksty CLU; openClu restartuje się zamiast zawieszać zadanie (A-14) |
| `update [Typ modulu]` | `Shell_update`, F-105 | częściowe | `shell_bus_commands.cpp`, `shell_update.cpp` | sprawdza `a:\TFBUS_UPDATE.FW` i drukuje linie jak CLU; moduły się nie zmieniają |
| `tfbus_ver` | `Shell_tfbus_ver`, F-105 | pełne | `shell_bus_commands.cpp`, `shell_provider.cpp` | odpowiedzi modułów symulowanych drukowane przed znakiem zachęty (A-80) |
| `force_ask [LN modulu]` | `Shell_forceAsk`, F-105 | częściowe | `shell_bus_commands.cpp`, `bus_requests.cpp` | moduł odpowiada jak jego firmware; SmartPanel nie jest obsłużony |
| `reset_tfbus [LN modulu]` | `Shell_forceReset`, F-105 | częściowe | `shell_bus_commands.cpp`, `bus_requests.cpp`, `io_din8.cpp`, `value_io` | moduł przyjmuje reset jak jego firmware; SmartPanel i opóźnienie ponownego połączenia nie są odtwarzane |
| `zwls` | `Shell_zwave_list` | poza zakresem | `shell_bus_commands.cpp` | tekst CLU; Z-Wave poza projektem (D-22) |
| `zw_suc` | analiza firmware | poza zakresem | `shell_bus_commands.cpp` | jw. |
| `zw_replicate` | analiza firmware | poza zakresem | `shell_bus_commands.cpp` | jw. |
| `zw_replicate_stop` | analiza firmware | poza zakresem | `shell_bus_commands.cpp` | jw. |
| `zwrm NODE_ID` | analiza firmware | poza zakresem | `shell_bus_commands.cpp` | jw. |
| `zw_route …` | analiza firmware | poza zakresem | `shell_bus_commands.cpp` | jw. |
| `zws NODE_ID TIMEOUT DATA` | analiza firmware | poza zakresem | `shell_bus_commands.cpp` | jw. |
| `gen_cert` | `Shell_gen_certs` | zaślepka | `shell_system_commands.cpp` | `Generate new certs` i `Fault during generation` |
| `restore_nvm` | `Shell_restore_nvm` | poza zakresem | `shell_bus_commands.cpp` | nic nie wypisuje; pamięć Z-Wave poza projektem |

### 3.3 Obiekt CLU (klasa 0)

Według XML: 31 cech, 10 metod, 7 zdarzeń (F-02). Obsługa: `clu.cpp` i `clu_status.cpp`. Cecha bez własnej obsługi
jest „komórką”: przechowuje wartość z `set` (zwykle z `OnInit` w `om.lua`), a przed `OnInit` ma 0, `false` albo
pusty tekst, nie wartość domyślną z XML.

| Element | Oryginał | openClu: status | Gdzie | Uwagi |
|---|---|---|---|---|
| cecha 0 `Uptime` | XML | pełne | `clu.cpp` (`read_status`) | czas od startu openClu, nie od `req_reset` |
| cecha 1 `Log` | XML, F-64 | pełne | `clu.cpp` | `true`, gdy przy tworzeniu obiektu CLU istniał `a:\LOGS.ON`, inaczej `nil` |
| cecha 2 `State` | XML, F-65, F-74 | pełne | `clu.cpp` (`read_status`), `clu_model.cpp` (`state_value`) | 2 telnet, 3 tryb awaryjny, 4 błąd skryptu awaryjnego, 6 moduł z `om.lua` spoza listy (A-10); wartości 5 i 7–10 nigdy (A-21, A-26) |
| cecha 3 `IsLocalPower` | XML | pełne | `clu.cpp` (`read_status`) | zawsze `true` jak w CLU |
| cecha 5 `Date` | XML | pełne | `clu_status.cpp` (`read_clock`) | zegar CLU: 1970 + czas od startu, a od punktu NTP czas systemowy; nigdy `nil`. Na płytkach z RTC czas jest odtwarzany przy starcie (A-110) |
| cecha 6 `Time` | XML | pełne | `clu_status.cpp` (`read_clock`) | – |
| cecha 7 `Day` | XML | pełne | `clu_status.cpp` (`read_clock`, `calendar_field`) | – |
| cecha 8 `Month` | XML | pełne | `clu_status.cpp` (`read_clock`, `calendar_field`) | – |
| cecha 9 `Year` | XML | pełne | `clu_status.cpp` (`read_clock`, `calendar_field`) | – |
| cecha 10 `DayOfWeek` | XML | pełne | `clu_status.cpp` (`read_clock`, `calendar_field`) | – |
| cecha 11 `Hour` | XML | pełne | `clu_status.cpp` (`read_clock`, `calendar_field`) | – |
| cecha 12 `Minute` | XML | pełne | `clu_status.cpp` (`read_clock`, `calendar_field`) | – |
| cecha 13 `LocalTime` | XML | pełne | `clu_status.cpp` (`read_clock`) | czas lokalny strefy zapisany jak czas uniksowy |
| cecha 14 `DiscoveryMode` (spoza XML) | analiza firmware | pełne | `clu_status.cpp` (`read_model`) | `false`; `set` zwraca `nil` |
| cecha 15 `ClientsPollInterval` (spoza XML) | analiza firmware | pełne | `clu.cpp`, `clu_model.cpp` (`set_poll_interval`, `poll_step`) | domyślnie 1000 ms; steruje taktem klientów, Storage i termostatów |
| cecha 16 `ClientsAliveTime` (spoza XML) | analiza firmware | pełne | `clu.cpp`, `clu_model.cpp` (`set_alive_time`) | domyślnie 60; tylko przechowywana, jak w CLU |
| cecha 17 `FirmwareVersion` | XML, P-19b | pełne | `clu_status.cpp` (`read_text_status`) | stała `05.15.24-2635` (D-01), nie wersja openClu |
| cecha 18 `UseCloud` | XML, P-19b | poza zakresem (chmura) | komórka | wartość z `OnInit`, bez skutku |
| cecha 19 `CloudConnection` | XML, P-19b | poza zakresem (chmura) | `clu_status.cpp` (`read_text_status`) | zawsze `false` |
| cecha 20 `VoltageFrequency` | XML, P-19b | pełne | komórka | CLU wysyła ją do modułów; openClu tylko przechowuje (A-3) |
| cecha 21 `DefaultVoltageValue` | XML, P-19b | pełne | komórka | jw. (A-3) |
| cecha 22 `NTPServer` | XML | pełne | `clu_status.cpp` (`read_text_status`), `clu.cpp` (`write`) | wspólna z ustawieniem `ntp_server` (D-23); limit 99 znaków |
| cecha 23 `TimeZone` | XML | pełne | `clu_status.cpp` (`read_text_status`), `clu.cpp` (`write`) | D-23; reguły POSIX stref to hipoteza |
| cecha 24 `QoS` | XML | pełne | `clu.cpp` (`write_model`), `clu_model.cpp` (`qos_accepts`) | przyjmuje tylko 0 i 1, w pamięci RAM; skutek w wierszu QoS rozdz. 3.1 |
| cecha 25 `PrimaryDNS` | XML | pełne | komórka | CLU stosuje podany adres; openClu przechowuje tekst, a DNS bierze z ustawień sieci (`ip_dns1`) (A-3) |
| cecha 26 `SecondaryDNS` | XML | pełne | komórka | jw. (`ip_dns2`) (A-3) |
| cecha 27 `BusVoltage` | XML, P-19b | pełne | `clu_status.cpp` (`read_model`), `clu.cpp` (`measure`), `clu_model.cpp` | stałe 24,0 V mierzone raz na sekundę (A-5); 0,0 przez pierwszą sekundę po starcie skryptu |
| cecha 28 `BusVoltageSensitivity` | XML | pełne | `clu.cpp`, `clu_model.cpp` | 0,5 od startu |
| cecha 29 `MaxBusVoltage` | XML | pełne | jw. | 25,0 |
| cecha 30 `MinBusVoltage` | XML | pełne | jw. | 23,0 |
| cecha 31 `TelnetLogLevel` | XML, F-62 | pełne | `clu.cpp` (`read_status`, `write`) | – |
| cecha 32 `TelnetLogLevelDev` (spoza XML) | F-88 | pełne | `clu.cpp` (`kTelnetLogLevelDevIndex`) | dostępna tylko jako `CLU:get(32)` / `CLU:set(32, n)` |
| cecha 33 `ZWaveRouting` | XML | pełne | `clu.cpp` (`write_model`), komórka | przyjmuje 0 i 1; bez Z-Wave (D-22) |
| cecha 34 `MeasurementKey` | XML | pełne | `clu_status.cpp` (`read_model`), `clu.cpp` (`write_model`) | do 32 znaków; pusty daje `nil`; kasowany przy wczytaniu skryptu |
| cecha 35 `LastMeasurementSendTime` | XML | pełne | `clu_status.cpp` (`read_model`) | `nil`, bo nic nie jest wysyłane |
| metoda 0 `AddToLog` | XML, F-63 | pełne | `clu.cpp`, `src/grenton/script/clu/clu_log.cpp` | z `LOGS.ON` dopisuje do `a:\LOG.TXT`, bez niego tylko linia na konsoli |
| metoda 1 `ClearLog` | XML, F-63 | pełne | `clu.cpp` | jak w CLU zawartość pliku zostaje |
| metoda 2 `SetDateTime` | XML | pełne | `clu.cpp` (`execute`) | – |
| metoda 3 `StartZWaveInclusion` | XML | poza zakresem (D-22) | `clu.cpp` (`execute`) | zwraca `nil` |
| metoda 4 `StopZWaveInclusion` | XML | poza zakresem (D-22) | `clu.cpp` (`execute`) | jw. |
| metoda 7 `StartZWaveExclusion` | XML | poza zakresem (D-22) | `clu.cpp` (`execute`) | jw. |
| metoda 8 `StopZWaveExclusion` | XML | poza zakresem (D-22) | `clu.cpp` (`execute`) | jw. |
| metoda 25 `SetPrimaryDNS` (`set(25)`) | XML | pełne | komórka | jak cecha 25 |
| metoda 26 `SetSecondaryDNS` (`set(26)`) | XML | pełne | komórka | jak cecha 26 |
| metoda 31 `SetTelnetLogLevel` (`set(31)`) | XML, F-62 | pełne | `clu.cpp` (`write`) | – |
| metoda 6 `DumpDebug` (`execute(6, "debug")`, spoza XML) | F-20 | częściowe | `clu.cpp` (`execute`) | zwraca `nil` jak CLU, ale nie zapisuje `m:\DEBUG.BIN` (I-4) |
| zdarzenie 0 `OnInit` | XML, F-47 | pełne | `script_load.cpp` (`Vm::run_on_init`) | – |
| zdarzenie 8 `OnBusVoltageChange` | XML | pełne | `clu.cpp` (`measure`), `clu_model.cpp` (`measure_bus`) | raz, ok. 1 s po każdym starcie skryptu (0 → 24 V) |
| zdarzenie 9 `OnBusVoltageLower` | XML | pełne | jw. | nigdy przy stałych 24 V |
| zdarzenie 10 `OnBusVoltageRise` | XML | pełne | jw. | razem z `OnBusVoltageChange` po każdym starcie |
| zdarzenie 11 `OnBusVoltageOutOfRange` | XML | pełne | jw. | sprawdzane tylko po zmianie wartości, jak w CLU |
| zdarzenie 12 `OnBusVoltageInRange` | XML | pełne | jw. | jw. |
| zdarzenie 13 `OnTimeChange` | F-77: co 1,1 s, gdy czas lokalny skoczył o ponad 60 s | pełne | `clu.cpp` (`check_time_change`, `clu_tick`) | przejście z zegara 1970 na czas systemowy w punkcie NTP wywołuje zdarzenie |

### 3.4 Środowisko Lua

| Element | Oryginał | openClu: status | Gdzie | Uwagi |
|---|---|---|---|---|
| Lua 5.3, `lua_Integer` 64 bity | F-30, P-10 | pełne | `lib/vendor/lua` (5.3.6) | D-02 |
| biblioteka `base` | `loadedlibs` | pełne | `req_eval.cpp` (`open_clu_libs`) | – |
| biblioteka `package` (`require`) | F-90 | pełne | `script_files.cpp` (`file_searcher`), `clu_env.h` | pliki z `a:`, potem z `m:` (D-29, A-27) |
| biblioteki `coroutine`, `table`, `string`, `math`, `utf8` | `loadedlibs` | pełne | `req_eval.cpp` (`open_clu_libs`) | – |
| brak `io`, `debug` i `os` | `loadedlibs`, D-02 | pełne | `req_eval.cpp` (`open_clu_libs`) | – |
| `log` = `_G`; `SYSTEM`, `OBJECT`, `log` w `package.loaded` | `luaopen_llogging` | pełne | `script_log.cpp` (`open_log_lib`), `script_load.cpp` (`install_script_api`) | – |
| `loadfile` / `dofile` z woluminów CLU | `luaL_loadfilex` | częściowe | `script_files.cpp` (`lua_loadfile`, `lua_dofile`) | tekst błędu otwarcia bez końcówki systemowej CLU (A-53); bez nazwy pliku pusty fragment (I-26) |
| kolejka zdarzeń Lua | F-47 | pełne | `event_queue.cpp` | jedna kolejka FIFO dla wszystkich obiektów |
| brak `bit32` | `loadedlibs` | pełne | `linit.c` (`loadedlibs`) | – |
| zmienna globalna `ff` = 255 | F-90 | pełne | `req_eval.cpp` (`open_clu_libs`) | – |
| `OBJECT:new` | `lbase_libs` | pełne | `script_load.cpp` (`Vm::object_new`) | – |
| metody obiektu `get`, `set`, `execute`, `add_event` | `lbase_libs` | pełne | `script_load.cpp` (`Vm::open_object_lib`, `Vm::install_script_api`) | – |
| `OBJECT.get/set/execute/add_event` wołane z tabeli `OBJECT` | `lbase_libs`, F-90 | pełne | `script_load.cpp` (`install_script_api`) | D-28 |
| `equal` (w CLU wadliwe) | `lBaseClass_Equal`, F-90 | pełne | `script_load.cpp` (`object_equal`) | zawsze `true`, błąd CLU zachowany (D-28) |
| indeks spoza zakresu w `get/set/execute` → `nil` | F-42 | pełne | `script_load.cpp` (`Vm::stub_get`, `Vm::stub_set`) | – |
| nieznany numer klasy → `nil` | F-41 | pełne | `script_load.cpp` (`Vm::object_new`) | – |
| klasa znana CLU, bez obsługi w openClu → obiekt | F-41, D-18 | częściowe | `script_load.cpp` (`Vm::object_new`), `class_catalog.cpp` (`find_class`) | openClu zwraca `nil` tam, gdzie CLU tworzy obiekt; dotyczy tylko klas elementów modułów spoza katalogu (A-34) |
| obiekt modułu (klasa 2) spoza listy urządzeń | F-91 | pełne | `module_obj.cpp`, `script_load.cpp` (`take_module_pool`) | pełny obiekt z `Connected` = false (D-28, A-10); strona Przegląd pokazuje liczbę takich modułów |
| do 6 funkcji na zdarzenie | P-15 | pełne | `script_load.cpp` (`Vm::stub_add_event`) | – |
| liczba różnych zdarzeń na obiekt | 16 wektorów, numer ≥ 16 → `nil` (F-90) | pełne | `script_load.cpp` (`stub_add_event`), `clu_env.cpp` | – |
| argumenty funkcji zdarzenia: `sender` i `event_args` | F-72 | pełne | `script_jobs.cpp`, `class_catalog.h` | `OnChange` wejść i wyjść dostaje tabelę argumentów, pozostałe zdarzenia tylko `sender` |
| zdarzenia i `OnInit` w korutynach; brak wolnej korutyny gubi zdarzenie | F-47 | pełne | `script_jobs.cpp` (`Vm::spawn_fn`) | licznik na stronie Przegląd |
| limit korutyn 256 | P-15 | pełne | `app_config.h` (`cfg::kGrentonMaxCoroutines`) | – |
| `SYSTEM.Init` | `l_system_init` | pełne | `script_load.cpp` (`system_init`) | bez czekania na moduły TF-Bus (I-25) i bez odczytu zwrotnego `CONFIG.TXT` (I-27) |
| `SYSTEM.Loop` | F-40 | pełne | `script_load.cpp` (`Vm::system_loop`) | D-04 |
| `SYSTEM.Wait` | F-43 | pełne | `script_load.cpp` (`system_wait`) | poza korutyną najwyżej 30 000 ms (D-30, A-28) |
| `SYSTEM.clientRegister` | F-34 | pełne | `script_load.cpp` (`system_client_register`) | raport do 16 KB (D-44, A-29) |
| `SYSTEM.clientDestroy` | F-34 | pełne | `script_load.cpp` (`Vm::system_client_destroy`) | – |
| `SYSTEM.fetchValues` | F-34 | pełne | `script_load.cpp` (`Vm::system_fetch_values`) | – |
| `SYSTEM.mqttRegister`, `SYSTEM.mqttDestroy` | `system_funcs` | pełne | `script_load.cpp` (`Vm::system_mqtt_register`, `Vm::system_mqtt_destroy`) | rozdz. 3.1 |
| `logError`, `logWarning`, `logInfo`, `logDebug`, `print` | F-66, F-67 | pełne | `script_log.cpp` (`lua_logError` … `lua_logDebug`) | – |
| `checkAlive()` | F-39 | pełne | `a:\MAIN.LUA` | definiuje ją sam `main.lua`, jak w CLU; skrypt awaryjny ma własną |
| główny wątek `main.lua` (`coroutine.isyieldable`, `coroutine.running`) | `Lua_Execute` | pełne | `script_files.cpp` (`co_isyieldable`, `co_running`), `script_jobs.cpp` | `main.lua` działa jako korutyna (D-04), ale obie funkcje odpowiadają jak dla wątku głównego CLU |
| `setVar`, `getVar`, `toboolean`, `_type` | F-38 | pełne | – | generuje je Object Manager w `om.lua` |
| `_fresk` (źródła termostatu) | analiza firmware | pełne | `lua_value/lua_value.cpp` | – |
| pamięć Lua | bez limitu | pełne | `app_config.h` (`cfg::kGrentonLuaHeapMaxBytes`) | 2 MB w PSRAM (D-31, A-9) |
| czas pracy korutyny bez oddania sterowania | bez limitu | pełne | `app_config.h` (`kGrentonLuaSliceMs`, `kGrentonLuaPaceMs`), `script_jobs.cpp` (`arm_slice`), `req_eval.cpp` (`time_hook`) | 10 000 ms (D-31, A-9); licznik przekroczeń na stronie Przegląd |
| czas wczytania skryptów i `OnInit` | bez limitu (F-43) | pełne | `app_config.h` (`kGrentonLuaLoadMaxMs`) | 5000 ms dla części synchronicznej (D-31, A-9) |
| najwyżej 400 obiektów | F-02 | pełne | `req_eval.h` (`Vm::kMaxStubs`) | – |
| najwyżej 100 klientów | P-15 | pełne | `script_load.cpp` (`kMaxClients`, `Vm::poll_clients`) | usuwany najstarszy |

### 3.5 Obiekty wirtualne CLU

Lista obiektów wirtualnych z XML (F-02) i klasa Storage (bez XML, F-46). Każda klasa ma obsługę w openClu. Pule
obiektów mają po 64 miejsca jak w CLU; kolejny `OBJECT:new` zwraca `nil` (A-56). Klasy 49, 50 i 72 to klasy modułów,
nie obiekty wirtualne, i należą do rozdz. 3.6.

| Element | Oryginał | openClu: status | Gdzie | Uwagi |
|---|---|---|---|---|
| `Timer` (klasa 6) | XML, `lTimerClass_Create` | pełne | `timer/timer.cpp` | 4 cechy, metody `Start/Stop/Pause`, `SetTime/SetMode`, 4 zdarzenia |
| `Storage` (klasa 44) | F-46 | pełne | `storage/storage.cpp` | klucz do 100 B, wartość do 1000 B, budżet 64 KB (A-54); A-51, A-52 |
| `Thermostat` (klasa 18) | XML, `lTermostatClass_*` | pełne | `thermostat/thermostat*.cpp` | 26 cech, ukryty Scheduler, zapis w `a:\SETTINGS.USR`; ścieżki awarii CLU nie są odtwarzane (A-36, A-47) |
| `PresenceSensor` (klasa 40) | XML | pełne | `presence/presence*.cpp` | – |
| `Calendar` (klasa 15) | XML | pełne | `calendar.cpp` | reguły CRON, zapis w `a:\SETTINGS.USR`; A-35, A-76, A-77 |
| `Scheduler` (klasa 16) | XML, `lHarmonogramClass_*` | pełne | `scheduler/scheduler.cpp`, `schedule_rule.cpp` | zapis w `a:\SETTINGS.USR` |
| `SunriseSunsetCalendar` (klasa 39) | XML | pełne | `sunrise/solar.cpp`, `sunrise/sunrise.cpp` | obliczenia z tą samą precyzją co w CLU |
| `PIDcontroller` (klasa 14) | XML | pełne | `pid/pid_core.cpp`, `pid/pid.cpp` | – |
| `EventScheduler` (klasa 43) | XML | pełne | `event_scheduler/alarm_list.cpp`, `event_scheduler/event_scheduler.cpp` | 16 reguł, zapis w `a:\SETTINGS.USR` |
| `MultiFanACThermostat` (klasa 46) | XML | pełne | `thermostat/thermostat.cpp` | klasa Thermostat z numerem 46, wspólna pula |
| `Statistics` (klasa 47) | XML | pełne | `statistics/measure.cpp`, `statistics/statistics.cpp` | bez wysyłki do chmury (A-6, A-21) |
| `StatisticsPulse` (klasa 48) | XML | pełne | `statistics/statistics.cpp` | – |
| `Push` (klasa 31) | XML | pełne | `push/push.cpp` | działa jak CLU bez połączenia z chmurą (A-21) |
| Tożsamość `CLU_GATE_MODBUS` (ustawienie `clu_identity` = `gate-modbus`; ta tożsamość i obiekty Modbus tylko w obrazie eksperymentalnym, `OPENCLU_EXPERIMENTAL_BUILD`, Z-991) | XML GATE; wewnętrzna specyfikacja GATE MODBUS (poza kopią publiczną) | częściowe | `lib/proto/grenton_proto/src/grenton_descriptors.h`, `src/grenton/script/gate/gate_identity.cpp`, `src/grenton/modules/catalog.cpp` | discovery i pliki z numerami GATE; pierwsza linia `config.txt` i dokładny tekst wersji to hipotezy; A-65 |
| Obiekt CLU bramki GATE (klasa 0): 19 cech, 6 metod | XML GATE | częściowe | `lib/clu/gate_objects/src/gate_clu.cpp` | cechy chmury zawsze wyłączone, `OverloadDetection` tylko przechowywana (A-64) |
| `Timer` v2 bramki GATE (klasa 6) | XML GATE | pełne | `lib/clu/gate_objects/src/gate_timer.cpp`, `lib/clu/clu_objects/src/timer/timer_core.cpp` | – |
| `ModbusRTU` (klasa 203): 22 cechy, `ReadValue` / `WriteValue`, 4 zdarzenia | XML GATE | częściowe | `lib/clu/gate_objects/src/modbus_rtu/`, `src/grenton/script/gate/gate_modbus.cpp` | pierwsza włączona magistrala RS485; niepotwierdzone na urządzeniu: kolejność odpytywania, ponowienia, szczegóły błędów i konwersji; A-66 |
| `ModbusSlaveConfigRTU` (klasa 202) | XML GATE | częściowe | `lib/clu/gate_objects/src/modbus_slave/`, `src/plugins/rs485/rs485_slave.cpp` | zamienia magistralę RS485 w urządzenie podrzędne; opóźnienie odpowiedzi do jednego okresu zadania |
| `ModbusSlaveRTU` (klasa 204) | XML GATE | częściowe | `lib/clu/gate_objects/src/modbus_slave/`, `lib/proto/modbus_rtu/src/modbus_slave.cpp`, `src/plugins/rs485/` | funkcje 1–6, 15, 16; reguły dla rejestrów spoza mapy to wybór openClu |
| `ModbusClient` (klasa 205) | XML GATE | częściowe | `lib/clu/gate_objects/src/modbus_tcp/`, `lib/clu/gate_objects/src/modbus_master/`, `lib/proto/modbus_rtu/src/modbus_tcp.cpp`, `src/grenton/script/gate/gate_modbus_tcp.cpp` | logika `ModbusRTU` po Modbus TCP; obsługa połączeń to wybór openClu; najwyżej 4 gniazda (A-69) |
| `ModbusServer` (klasa 206) | XML GATE | częściowe | `lib/clu/gate_objects/src/modbus_tcp/`, `lib/proto/modbus_rtu/src/modbus_slave.cpp`, `src/grenton/script/gate/gate_modbus_tcp.cpp` | jeden nasłuch na port; najwyżej 4 gniazda (A-69) |
| Obiekty bramek i integracji: `HttpListener`, `HttpRequest`, `Satel…`, `Jablotron…`, `Sonos`, `MusicCast`, `HEOS`, `DenonMarantzAVR`, `CoolMasterNet`, `CoolMaster` | XML | poza zakresem | – | należą do innych bramek, nie do `CLU_ZWAVE_2` (F-02) |

### 3.6 Moduły TF-Bus

Typy z plików `module_*.xml` Object Managera. Katalog openClu: `grenton_devices.cpp` (`kTypes`). W uwagach podano
liczbę modułów danego typu w instalacji autora, bo to ona wyznacza kolejność uzupełniania braków.

| Element | Oryginał (obiekty) | openClu: status | Gdzie | Uwagi |
|---|---|---|---|---|
| 0x1E `IO_MODULE_DIN_8` 02/02 | DIN×8, DOUT×8, PowerSupplyVoltage (F-37) | częściowe | `grenton_devices.cpp`, `io_din8.cpp`, `value_io/analog_in.cpp` | wejścia i wyjścia z pinów ESP32 albo ekspanderów PCF857x, filtr `Inertion` jak w module; przekaźniki bez synchronizacji z zerem sieci (A-58); szczegóły w rozdz. 3.8; u autora 5 |
| 0x1E `IO_MODULE_DIN_8` 02/01 | jw. | poza zakresem (A-34) | – | firmware 1.4.x, nie jest oferowany |
| najwyżej 48 modułów | F-02 | pełne | `grenton_devices.h` (`kMaxBusModules`) | czujniki 1-Wire nie są tu liczone |
| najwyżej 160 czujników 1-Wire | F-91 | pełne | `grenton_devices.h` (`kMaxSensors`) | 20 na hub (A-30) |
| 0x14 `DIGITAL_IN_DIN` 01 | DIN×9, PowerSupplyVoltage | brak | – | – |
| 0x15 `RELAY_DIN_4` 01, 02 | DOUT×4, PowerSupplyVoltage | brak | – | – |
| 0x16 `RELAY_DIN_2` 01, 02 | DOUT×2, PowerSupplyVoltage | brak | – | – |
| 0x17 `ROLLER_SH_DIN` 01–03 | ROLLER_SHUTTER×1, PowerSupplyVoltage | brak | – | – |
| 0x18 `LED_RGBW_DIN` 01, 03, 04 | LEDRGB, LED_CHANNEL×4, LED_CCT×2, PowerSupplyVoltage | brak | – | u autora 3 |
| 0x19 `ANALOG_DIN` 01 | AnalogIN×7, AnalogOUT×4 | częściowe | `grenton_devices.cpp` (`kAnalogDinPorts`), `value_io/analog_in.cpp`, `value_io/analog_out.cpp`, `value_events/` | wejścia z kanału ADC ESP32 (A-57) albo z MQTT, wyjścia jako wartość publikowana przez wtyczkę; rampa wyjścia jak w module, bez kalibracji przetwornika (A-49); hub 1-Wire; u autora 1 |
| 0x1A `DIMMER_MOSFET_DIN` 01, 02 | DIMM×1 | brak | – | u autora 3 |
| 0x1B `TOUCH_PANEL_FM_8` 01 | BUTTON×8, PANEL, PANELSENSLIGHT, PANELSENSTEMP, PowerSupplyVoltage | brak | – | u autora 1 |
| 0x1C `TOUCH_PANEL_FM_4` 01 | BUTTON×4, PANEL, PANELSENSLIGHT, PANELSENSTEMP, PowerSupplyVoltage | brak | – | u autora 1 |
| 0x1D `LED_RGBW_FM` 01–03 | LEDRGB(W), LED_CHANNEL×4, DIN×2, LED_CCT×2, PowerSupplyVoltage | brak | – | u autora 1 |
| 0x1F `RELAY_FM` 01, 02 | DIN×2, DOUT×2, PowerSupplyVoltage | brak | – | u autora 1 |
| 0x20 `ROLLER_SH_FM` 01–03 | DIN×2, ROLLER_SHUTTER×1, PowerSupplyVoltage | brak | – | – |
| 0x27 `DALI_MASTER` 01–04 | DALI_MASTER, PowerSupplyVoltage | brak | – | – |
| 0x28 `DALI_GEAR` 02–04, `DALI_GEAR_DT8` 02–05 | DALI_GEAR×1 / DALI_GEAR_DT8×1 | brak | – | – |
| 0x2A `ROLLER_SH_DIN_3` 01–03 | ROLLER_SHUTTER×3, PowerSupplyVoltage | brak | – | u autora 4 |
| 0x2B `RS232_CONTROLLER_DIN` 01 | RS232_CONTROLLER, PowerSupplyVoltage | brak | – | – |
| 0x2C `DIMMER_MOSFET_FM` 01 | DIMM×1, DIN×1 | brak | – | – |
| 0x2D `MULTISENSOR` 01 | czujniki temperatury, wilgotności, ciśnienia, światła, CO2, VOC, dźwięku, IR | brak | – | – |
| 0x33 `DIGITAL_IN_FM` 01 | DIN×4, PowerSupplyVoltage | brak | – | – |
| 0x34 `GRENTON_SWITCH_FM` 01 | SWITCH×4, PowerSupplyVoltage | brak | – | – |
| 0x35 `ROLLER_SH_DIN_4` 03 | DIN×8, ROLLER_SHUTTER×4, PowerSupplyVoltage | brak | – | – |
| 0x37 `DIGITAL_INPUT_MINI_FM` 01 | DIN×2, PowerSupplyVoltage | częściowe | `grenton_devices.cpp` (`kMiniPorts`), `value_io/analog_in.cpp`, `lib/modules/din_module_filter`, `lib/modules/button_timing` | odtwarzany jak `DIGITAL_IN_FM` 1.1.4; filtr `Inertion` na pinach ESP32 (A-42); czujniki 1-Wire huba czytane na magistrali openClu; `PowerSupplyVoltage` 24,0 V (A-4); u autora 1 |
| 0x03 `SMART_PANEL_FM_4` 03–07 | PANEL_BUTTON×4/×16, PANEL, PANEL_PAGE×4, PANELSENSLIGHT, PANELSENSTEMP | częściowe | `lib/smartpanel/`, `src/ui/smartpanel/`, `src/grenton/smartpanel/` | najwyżej jeden na openClu (I-8), tylko na płytce z ekranem (I-28). Odtwarzane: przyciski z czasami jak w CLU, strony typu przyciski, termostat i rysowanie swobodne, diody, gesty, czujniki z wartościami ze źródeł (A-12), ekran OLED 128×64 pokazany na LCD w powiększeniu ×3 z własnymi czcionkami (A-40). Strona termostatu zachowuje się jak firmware 7.0.6 (A-38). Bez czujnika zbliżeniowego, dźwięku i wibracji (I-9, I-10, I-11); naciśnięcie dociera do 250 ms później (A-39); u autora 3 |
| 0x09 `TOUCH_PANEL_FM_4` / `_FM_8` („PLUS”) 00 | BUTTON×4/×8, PANEL, PANELSENSLIGHT, PANELSENSTEMP, PowerSupplyVoltage | brak | – | – |
| 0x00 `DINModule` (TF-Bus 1.0) | DIN×2…8 | brak | – | TF-Bus 1.0 (A-34) |
| 0x01 `DOUTModule` (TF-Bus 1.0) | DOUT×2/×4, DIN×2 | brak | – | jw. |
| 0x02 `DIMMModule` (TF-Bus 1.0) | DIMM×1/×2 | brak | – | jw. |
| 0x03 `BUTTModule` (TF-Bus 1.0) | BUTTON×4/×8, PANELSENSLIGHT, PANELSENSTEMP | brak | – | jw. |
| 0x04 `LEDRGBmodule` (TF-Bus 1.0) | LEDRGB×1 | brak | – | jw. |
| 0x05 `GSM` (TF-Bus 1.0) | GSM×1 | brak | – | jw. |
| 0x07 `ROLLER_SH` (TF-Bus 1.0) | DIN×2, ROLLER_SH×1 | brak | – | jw. |
| 0x08 `ANALOGModule` (TF-Bus 1.0) | AnalogIN×2/×4, AnalogOUT×2/×4 | brak | – | jw. |
| 0xFF `ONE_WIRE` (czujnik 1-Wire, linia `:ff:28:03`) | ONEW_SENSOR×1 | częściowe | `grenton_devices.cpp` (`kOneWirePorts`, `check_hub`), `value_io/one_wire.cpp`, `src/plugins/onewire/`, `src/plugins/mqtt/`, `lib/plugins/onewire_model` | czujnik na module-hubie, do 20 na hub (A-30); dane z magistrali 1-Wire openClu albo z MQTT; czujnik przypisuje użytkownik (A-20); utrata i powrót jak w CLU (F-89); rytm odczytu własny (A-43); także DS18S20 i DS1822 (A-44); zasilanie pasożytnicze nieobsługiwane; u autora 3 |
| Z-Wave: 0x06 `GENERIC_ZWAVE` i pliki produktów | XML | poza zakresem (D-22) | – | u autora 10 |
| moduły wewnętrzne CLU Wi-Fi: 0x22, 0x23, 0x29 | XML | poza zakresem | – | należą do CLU Wi-Fi, nie do TF-Bus |

### 3.7 Pliki CLU na `a:` i `m:`

| Element | Oryginał | openClu: status | Gdzie | Uwagi |
|---|---|---|---|---|
| `a:\CONFIG.TXT` | F-03, F-102 | pełne | `grenton_descriptors.cpp` (`write_config_txt`), `catalog.cpp` (`generated_file`), `regen.cpp` | zapisywany przed odpowiedzią na discovery i `refresh_modules`; tylko linie TF-Bus (D-22) |
| `a:\CONFIG.JSON` | F-08, F-09a, F-102 | pełne | `grenton_descriptors.cpp` (`write_config_json`), `cjson_print.cpp`, `regen.cpp` | zapisywany 1 s po starcie, po `req_refresh_config` i razem z `CONFIG.TXT`; `zwaveDevices: []` |
| `m:\DIAGNOSTIC_PACK.JSON` | F-09, F-102 | pełne | `grenton_descriptors.cpp` (`write_diagnostic_json`), `regen.cpp` | zapisywany na `req_diagnostic_refresh`; stałe wartości napięcia i liczników (I-32) |
| `a:\MAIN.LUA` | F-39 | pełne | `script_files.cpp` (`load_main`), `task.cpp` | brak pliku uruchamia tryb awaryjny (D-39) |
| `a:\USER.LUA` | F-38 | pełne | `src/grenton/script/load.cpp` (`load_configured_scripts`) | – |
| `a:\OM.LUA` | F-36 | pełne | `src/grenton/script/load.cpp` (`load_configured_scripts`, `publish_names_from_om`) | – |
| `a:\SETTINGS.USR` (ustawienia Calendar, Scheduler, Thermostat, EventScheduler) | zapis co 15 000 ms | pełne | `object_settings/settings_usr.cpp`, `src/grenton/script/clu/files/settings_usr_file.cpp` | rekordy binarne jak w CLU (nagłówek, CRC-32, MD5); zmiany niezapisane przed `req_reset` przepadają jak w CLU |
| wartości Storage | F-46; hipoteza: osobny obszar flash | pełne | `user_storage_file.cpp`, `file_store.cpp` | plik `/user-storage.txt` na partycji LittleFS, poza woluminami, niewidoczny przez TFTP; budżet 64 KB (A-54) |
| `a:\LOG.TXT` | F-63, F-64 | pełne | `clu_log.cpp` | dopisywany tylko przy `a:\LOGS.ON`; zapis ponad limit woluminu przepada |
| `a:\LOGS.ON` | F-63 | pełne | `clu_log.cpp`, `clu.cpp` | czytany przy tworzeniu obiektu CLU |
| `a:\error_lua.txt` – błędy Lua | F-99 | pełne | `emergency.cpp` (`save_lua_error`, `note_emergency_state`) | każdy błąd wczytania dopisywany raz; plik usuwany po poprawnym starcie (D-43) |
| `a:\EMERGNCY.LUA` | `LuaRunEmergency` | pełne | `emergency.cpp` (`ensure_emergency_script`), `src/grenton/script/load.cpp` (`load_emergency_mode`) | tworzony z domyślną treścią, gdy go nie ma |
| `a:\BAD_M.LUA` | F-93 | pełne | `bad_main.cpp`, `file_store.cpp` (`rename_file`) | `MAIN.LUA` po szybkiej awarii wczytania (D-39, rozdz. 3.8) |
| `a:\WATCHDOG.LOG` | F-94 | pełne | `watchdog_log.cpp` | linia CLU po restarcie z powodu watchdoga (D-40, A-11) |
| `m:\DEBUG.BIN` | F-20 | częściowe | `catalog.cpp` (`generated_file`), `regen.cpp` | 0 B; tworzony raz po starcie, nie przez `DumpDebug` (I-4) |
| `a:\CLOUD-PUBLIC.CRT` | P-13 | częściowe | `cloud_cert.cpp`, `catalog.cpp` (`generated_file`), `regen.cpp` | samopodpisany, tworzony raz po starcie; Object Manager pomija wtedy chmurę (I-4) |
| `a:\CLOUD-PUBLIC.CSR` | pomiary | poza zakresem | `file_store.cpp` (`FileStore::read`) | zawsze błąd TFTP 1 |
| `a:\CLOUD-PRIVATE.PEM`, `a:\CLOUD-ROOT.PEM` | analiza firmware | poza zakresem (chmura) | – | – |
| `a:\ZWAVE.MOD` | analiza firmware | poza zakresem (D-22) | – | – |
| inny plik zapisany przez Object Managera | analiza protokołu | pełne | `file_store.cpp` (`FileStore::write`) | limity 512 KB i 2 MB (I-19); przekroczenie daje błąd TFTP „TFTP Server Failure” |

### 3.8 Zachowania i limity

Limity płytek ESP32-S3 są równe limitom CLU, z wyjątkiem modułu SmartPanel: najwyżej jeden (I-8), a na płytce bez
ekranu żadnego (I-28). KC868-A8 (LITE) ma mniejsze limity (A-59, A-60, A-71, A-72), a jej zgodność nie wchodzi do
współczynnika. Po przekroczeniu limitu obiektów płytki `OBJECT:new` zwraca `nil` i większy projekt nie wczyta się
w całości. Płytki z Ethernetem przy ustawieniach fabrycznych i bez adresu przechodzą w tryb serwisowy bez
uruchamiania projektu (A-61). Tabela celów i limity: [targets.md](targets.md).

| Element | Oryginał | openClu: status | Gdzie | Uwagi |
|---|---|---|---|---|
| progi `OnClick` / `OnShortPress` / `OnLongPress` wejścia | `lDinClass_SendOnChangeEvents` | pełne | `button_timing.cpp` (`classify_release`), `io_din8.cpp` (`apply_din_input`) | jedno zdarzenie przy puszczeniu: `OnLongPress` powyżej 2000 ms, `OnShortPress` od 751 ms, inaczej `OnClick`; licznik w krokach 100 ms |
| `OnHold` (`HoldDelay`, `HoldInterval`, krok 100 ms) | F-70 | pełne | `button_timing.cpp` (`tick`) | wspólne z PANEL_BUTTON |
| odtwarzanie zgubionych zboczy | `lDinClass_Isr` | pełne | `button_timing.cpp` (`plan_state_change`) | wtyczka ESP32 podaje poziom każdego pinu raz po wczytaniu projektu |
| bramka TF-Bus wejścia (`TFBus_2_0_ActionDIN`) | analiza firmware | pełne | `button_timing.cpp` (`tfbus_din_gate`), `io_din8.cpp` (`apply_din_input`) | poziom równy zapamiętanemu jest pomijany |
| `InputType` wejścia (ukryta cecha 7) | `lDinClass_input_type` | pełne | `io_din8.cpp` (`write_din`), `button_timing.cpp` (`din_value_now`) | wartość różna od 0 odwraca poziom (hipoteza) |
| `Inertion` wejścia (filtr) | XML, F-92; firmware modułów | pełne | `din_module_filter.cpp`, `din_channel_filter.cpp`, `src/plugins/host/host.cpp`, `io_din8.cpp` (`write_din`) | piny próbkowane co 10 ms, okna modułu przeliczone na tę siatkę (A-108); wejścia z MQTT bez filtra (A-41); okna, które w module nie działają, tu działają (A-42, I-12) |
| `SwitchOn(czas)` wyjścia – powrót po czasie | F-76 | pełne | `io_din8.cpp` (`execute_dout`), `lib/modules/module_logic/src/io8.cpp` (`tick_dout`) | wyłącza po czasie jak CLU; nowe wywołanie albo zapis `Value` anuluje powrót |
| `Switch(czas)` / `SwitchOff(czas)` wyjścia | `TFB_REQ_BLINK`, firmware modułu | pełne | `io_din8.cpp` (obsługa `execute` wyjścia, `poll_outputs`) | czas modułu, jedno przełączenie po upływie czasu; niepotwierdzone na prawdziwym module |
| ukryte cechy wyjścia (`VoltageType`, `VoltageValue`, `Power`, `Overload`, `Frequency`, metody 3–4, `OnOverload`) | `lDoutClass_Properties` | pełne | `io_din8.cpp` (`write_dout`, `push_dout`) | `Power` 0, bo moduł nie wysyła mocy |
| `Value` wyjścia dopiero po potwierdzeniu z modułu | `lDoutClass_Isr` | pełne | `lib/modules/module_logic/src/io8.cpp` (`drive_dout`, `apply_dout_report`) | wyjście przełącza się od razu, `Value` i zdarzenia w następnym takcie 100 ms |
| `PowerSupplyVoltage` modułu | P-19, `TFBus_2_0_ActionAin` | pełne | `module_voltage.h`, `value_io/analog_in.cpp`, `src/grenton/script/loop.cpp`, `src/grenton/script/modules/bus_requests.cpp` | jeden raport 24,0 V po pierwszym przebiegu skryptu (A-4) |
| `StatisticState`, `Load` (DIN, DOUT, AnalogIN, AnalogOUT) | XML | pełne | komórka | tylko przechowywane; statystyki idą do chmury (D-37, A-6) |
| Rozproszona Logika (`DistributedLogicGroup`) | XML | poza zakresem | komórka | openClu jest jednocześnie CLU i modułami; wartość tylko przechowywana (A-21) |
| takt obiektów 100 ms | `LUATIMER_DELAY` | pełne | `script_load.cpp` (`Vm::advance`) | każdy pominięty krok jest nadrabiany jak w CLU |
| takt klientów i Storage (`ClientsPollInterval`, 1000 ms) | analiza firmware | pełne | `clu.cpp` (`clu_tick`), `script_load.cpp` (`poll_clients`), `storage.cpp` (`tick`) | – |
| takt termostatów 1000 ms | analiza firmware | pełne | `thermostat_control.cpp` (`poll_tick`) | – |
| reset i przeładowanie | analiza protokołu | pełne | `tftp_frames.cpp` (`handle_reset`) | bez restartu procesora (A-1) |
| `main.lua` kończy się przed upływem 5 s → `bad_m.lua`, reset | F-93 | pełne | `clu_emergency.cpp` (`on_load_failure`, `init_needs_bad_main`), `bad_main.cpp`, `src/grenton/script/load.cpp` (`load_configured_scripts`) | plik zmienia nazwę na `BAD_M.LUA`, openClu restartuje się i przechodzi w tryb awaryjny do nowego `MAIN.LUA` (D-39, A-8, A-128) |
| tryb awaryjny: `EMERGNCY.LUA`, `State` 3, przyczyna co pewien czas na telnet | `LuaRunEmergency` | pełne | `src/grenton/script/load.cpp` (`load_emergency_mode`), `script_files.cpp` (`load_emergency`) | `checkAlive()` zwraca `emergency`, `req:` działa, logowanie telnet zawsze włączone, linia z przyczyną co 2 s (A-78) |
| watchdog i `WATCHDOG.LOG` | F-94 | pełne | `platform/src/core/supervisor`, `watchdog_log.cpp`, `platform/lib/core/clu_watchdog_log` | własny nadzór zadań i przyczyna restartu w API; linia CLU po restarcie z powodu watchdoga (D-40, A-11) |
| paczka diagnostyczna Object Managera (`execute(6, "debug")` i pliki) | F-20 | częściowe | `clu.cpp` (`execute`), `catalog.cpp` (`generated_file`) | `DumpDebug` zwraca `nil` jak CLU, ale nie zapisuje `m:\DEBUG.BIN` (I-4); pozostałe pliki pełne |
| widok diagnostyki Object Managera (`req_diagnostic_refresh`) | F-09 | pełne | `session_frames.cpp` (`handle_diagnostic_refresh`) | – |
| pełne odśmiecanie powyżej 2200 KB | analiza firmware | pełne | `script_load.cpp` (`Vm::system_loop`) | próg leży powyżej limitu 2 MB pamięci Lua (A-9), więc nie jest osiągany |

### 3.9 Obraz modułu TF-Bus

Obraz `tfbus` nie udaje CLU, tylko jeden moduł na magistrali prawdziwego CLU.
Jego elementy są porównywane z oryginalnymi modułami i liczone osobno, poza tabelą współczynnika. Zbudowany jest
model `SMART_PANEL_FM_4` (obraz dla Waveshare Touch-LCD-4.3), który nadaje na magistrali. Modeli
`IO_MODULE_DIN_8` i `DIGITAL_INPUT_MINI_FM` nie ma: obraz dla tych typów tylko nasłuchuje. Na prawdziwej magistrali
sprawdzono odbiór; nadawania nie sprawdzono.

| Element | Oryginał | openClu: status | Gdzie | Uwagi |
|---|---|---|---|---|
| ramkowanie (tabela długości, rekordy, XOR, resynchronizacja) | specyfikacja TF-Bus | pełne | `lib/tfbus/tfbus_link` (`tfbus_framer_*.cpp`) | sprawdzone na 31 ramkach z przechwyconego ruchu; bez limitu czasu między bajtami |
| reguły łącza (SETLOCADDR, RESET, SEEK, FORCEASK, PING, numer seryjny, GET_VER) | specyfikacja, rozdz. 3 | częściowe | `lib/tfbus/tfbus_link` (`tfbus_link*.cpp`), `src/tfbus/task.cpp` | nadawanie tylko dla typu, którego model jest w obrazie (SmartPanel); pozostałe typy tylko nasłuchują |
| UART 115200 8N1, RS-485 półdupleks, sterowanie DE przez UART | specyfikacja | częściowe | `src/tfbus/uart.cpp` | zwolnienie DE (A-112), prędkość jako ustawienie (A-121); działa też z nadajnikiem bez linii DE |
| opóźnienie odpowiedzi (0,30–0,43 ms po bajcie XOR) | specyfikacja | brak | `src/tfbus/task.cpp` | odpowiedź wysyła zadanie, nie przerwanie (A-122); nie zmierzono |
| RESET 0x07 | reset procesora, bez odpowiedzi | częściowe | `src/tfbus/task.cpp`, `lib/tfbus/tfbus_link` (`tfbus_owner.h`) | reset protokołu bez restartu układu (A-113) |
| aktualizacja firmware przez magistralę (0xFD, FA–FE) | bootloader modułów | poza zakresem (I-33) | `lib/tfbus/tfbus_link` | cisza na 0xFD jak w oryginale; aktualizacja przez OTA |
| modele typów (STATUS, rekordy, żądania typu) | specyfikacja, rozdz. 4 | częściowe | `lib/tfbus/tfbus_smartpanel` | tylko model SmartPanel (wiersze niżej) |
| żądania SmartPanel 0x11, 0x12, 0x16, 0x17, 0x18, 0x30, 0x31 | specyfikacja SmartPanel | częściowe | `lib/tfbus/tfbus_smartpanel` (`sp_requests.cpp`, `sp_panel_cmd.cpp`, `sp_fdraw.cpp`, `sp_pages.cpp`) | wyjścia nie sterują niczym (I-35), bez dźwięku (A-116), tekst dłuższy niż 16 znaków (I-38) |
| bloki stanu SmartPanel A/B/C | specyfikacja SmartPanel | częściowe | `lib/tfbus/tfbus_smartpanel` (`sp_blocks.cpp`) | odtworzenie przechwyconego ruchu zgodne co do bajta poza wymienionymi wyjątkami |
| strony, klawisze, diody, zasilanie ekranu, gesty, rysowanie swobodne | zachowanie modułu | częściowe | `lib/tfbus/tfbus_smartpanel` (`sp_ui.cpp`, `sp_keys.cpp`, `sp_leds.cpp`, `sp_display.cpp`) | pola dotykowe jako klawisze i diody na ekranie (A-117), przesunięcia palcem jako gesty (A-127), bez czekania na semafor ekranu (A-126); ekrany modułu poza stronami nie są rysowane (P-48) |
| strona termostatu SmartPanel | specyfikacja SmartPanel | częściowe | `lib/tfbus/tfbus_smartpanel` (`sp_therm.cpp`), `therm_page` | – |
| czujniki SmartPanel | zachowanie modułu | częściowe | `lib/tfbus/tfbus_smartpanel` (`sp_sensors.cpp`) | wartości z ustawień `tfbus_temp_c` i `tfbus_light` przechodzą przez regułę próbkowania i raportu modułu (A-116) |
| stan „brak CLU”, restart po powrocie CLU, Rozproszona Logika | specyfikacja SmartPanel | częściowe | `lib/tfbus/tfbus_smartpanel` (`sp_link_state.cpp`), `lib/tfbus/tfbus_link` | restart jako reset protokołu (A-113); stan „brak CLU” widać na stronie Przegląd |
| kopia konfiguracji we flash (452 B) | zachowanie modułu | częściowe | `lib/tfbus/tfbus_smartpanel` (`sp_flash_copy.cpp`), `src/tfbus/store/` | przechowywana w NVS z tą samą zawartością i regułą zapisu (A-118) |

### 3.10 GATE ALARM image (1.20.0)

The `gatealarm` image presents itself to OM as `CLU_GATE_ALARM` and maps the Satel family onto a beWave hub over
MQTT. Its elements are counted separately, outside the coefficient
table: 1 full, 6 partial, 4 stubs = (1 + 0.5 × 6) / 11 = 36 %. Nothing of it was checked with OM or a hub yet
(open questions remain).

| Element | Oryginał | openClu: status | Gdzie | Uwagi |
|---|---|---|---|---|
| Identity `CLU_GATE_ALARM` (fwType 2, fwApiVer 0x578, 1.4.2-2346) | XML GATE ALARM | częściowe | `src/grenton/script/gate_alarm/gate_alarm_identity.cpp` | discovery values from the spec; not checked against a real gateway |
| GATE CLU object (class 0) | XML GATE | częściowe | `lib/clu/gate_objects/src/gate_clu.cpp` | shared with GATE MODBUS (A-64) |
| `Timer` v2 (class 6) | XML GATE | pełne | `lib/clu/gate_objects/src/gate_timer.cpp` | shared with GATE MODBUS |
| `Satel` (class 103) | XML Satel | częściowe | `lib/clu/clu_gate_alarm_objects/src/satel_classes.cpp`, `lib/clu/clu_bewave_map` | State and LastError from the beWave hub; codes 2–6 are openClu's own (A-88) |
| `SatelZone` (class 100) | XML Satel | częściowe | `lib/clu/clu_gate_alarm_objects/src/satel_classes.cpp` | a beWave arming profile; no bypass arming, no exit time |
| `SatelInput` (class 101) | XML Satel | częściowe | `lib/clu/clu_gate_alarm_objects/src/satel_classes.cpp` | a device input (`violation` or `input_state`) |
| `SatelOutput` (class 102) | XML Satel | częściowe | `lib/clu/clu_gate_alarm_objects/src/satel_classes.cpp` | a device output, or a scene for Nr 201–256 with scenes on |
| `Jablotron` (class 150) | XML Jablotron | zaślepka | `lib/clu/clu_gate_alarm_objects/src/jablotron_stubs.cpp` | XML defaults, no effect; listed as „not supported” on the page |
| `JablotronSection` (class 151) | XML Jablotron | zaślepka | `lib/clu/clu_gate_alarm_objects/src/jablotron_stubs.cpp` | as above |
| `JablotronOutput` (class 152) | XML Jablotron | zaślepka | `lib/clu/clu_gate_alarm_objects/src/jablotron_stubs.cpp` | as above |
| `JablotronDevice` (class 153) | XML Jablotron | zaślepka | `lib/clu/clu_gate_alarm_objects/src/jablotron_stubs.cpp` | as above |

## 4. Największe braki

W kolejności ważności dla instalacji autora:

1. **Moduły TF-Bus (3.6, 13 %, 29 wierszy `brak`)** – jedyna duża luka.
   - Proste moduły z istniejących klas: `RELAY_FM`, `RELAY_DIN_2/4`, `DIGITAL_IN_DIN`, `DIGITAL_IN_FM`. Wymagają
     tylko wpisów w katalogu i portów.
   - `ROLLER_SH_DIN_3`: klasa ROLLER_SHUTTER i wyjścia góra/dół.
   - Oświetlenie: `DIMMER_MOSFET_DIN`, `LED_RGBW_DIN`, `LED_RGBW_FM` z klasami DIMM, LEDRGB, LED_CHANNEL i LED_CCT.
   - `TOUCH_PANEL_FM_4/8` na klasach SmartPanelu.
   - `MULTISENSOR` (mała waga).
   - Poza zakresem: TF-Bus 1.0 i DALI (A-34), Z-Wave (D-22).
2. **Konsola na porcie 24 (3.2, 71 %)**: `gen_cert`, `stat_debug`, polecenia TF-Bus dla SmartPanelu i niepotwierdzone
   szczegóły sesji.
3. **Klasy bramki GATE (3.5, 83 %)**: 7 wierszy `częściowe` to tożsamość GATE i jej klasy Modbus. Nie było
   urządzenia GATE, na którym dałoby się je sprawdzić. Klasy wirtualne CLU są `pełne`.
4. **Klasa znana CLU bez obsługi w openClu → `nil` (3.4)**: dotyczy tylko klas elementów modułów spoza katalogu
   i zniknie wraz z punktem 1.
5. **Datagram powyżej ok. 1472 B** (I-2).
6. **Niepotwierdzone na prawdziwym module**: czasowe przełączanie wyjścia (`TFB_REQ_BLINK`) i część zachowań klas
   wirtualnych.
