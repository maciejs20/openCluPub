# Analiza bramki CLU_GATE_MODBUS

Opis tego, co robi bramka GATE MODBUS (hwType 0x12, hwVer 2, fwType 1, fwApiVer 0x578, firmware 1.4.1-2334).
Pochodzi z plików interfejsu dołączonych do Object Managera i z instrukcji użytkownika Grentona. Obrazy firmware
bramki są zaszyfrowane i nie były analizowane. Na podstawie [modbus.md](modbus.md) powstał tryb GATE w openClu:
po wybraniu tożsamości „Bramka Modbus” openClu przedstawia się jako `CLU_GATE_MODBUS` i obsługuje jej obiekty.

## Źródła

Pliki XML interfejsów leżą poza repozytorium, w instalacji Object Managera 1.13.1, w katalogu
`configuration/com.grenton.om/device-interfaces/`. Instrukcja to „Grenton 2 – User Manual” (rozdział XIV;
rozdziały XIII i XV tylko dla obiektu CLU i timera wspólnych dla każdej bramki). Oba źródła są objęte prawem
autorskim: `modbus.md` opisuje je własnymi słowami i nie kopiuje żadnego zdania ani tabeli.

| Znacznik | Źródło |
|---|---|
| `G578` | `clu_GATE_MODBUS_ft00000001_fv00000578_ht00000012_hv00000002.xml` (aktualny) |
| `G3e8`, `G44c`, `G456` | ten sam plik dla fwApiVer 0x3e8, 0x44c, 0x456 (starsze wersje) |
| `TMR2` | `object_gate_timer_v2.xml` (GATE Timer, klasa 6) |
| `RTU` | `object_modbus_rtu_v1.xml` (ModbusRTU, klasa 203) |
| `SCFG` | `object_modbus_config_v1.xml` (ModbusSlaveConfigRTU, klasa 202) |
| `SRTU` | `object_modbus_slave_rtu_v1.xml` (ModbusSlaveRTU, klasa 204) |
| `CLI` | `object_modbus_client_v1.xml` (ModbusClient, klasa 205) |
| `SRV` | `object_modbus_server_v1.xml` (ModbusServer, klasa 206) |
| `MB1`, `MB2` | `object_modbus_v1.xml`, `object_modbus_v2.xml` (Modbus, klasa 200, wycofany) |
| `MBV` | `object_modbus_val_v1.xml` (ModbusValue, klasa 201, wycofany) |
| `TMR1` | interfejs timera CLU w wersji 1 (do porównania w rozdz. 3) |
| `M` | instrukcja użytkownika |

Do porównań służy też własna wiedza o CLU: [grenton.md](../grenton.md), [odstepstwa.md](../odstepstwa.md) oraz kod
`lib/proto/modbus_rtu`, `lib/clu/gate_objects` i `src/plugins/rs485/`.

## Jak czytać `modbus.md`

- Odwołanie `[RTU:ResponseTimeout/6]` oznacza element `ResponseTimeout` o indeksie 6 w pliku ze znacznikiem `RTU`.
  Dla cech to indeks cechy; `setN` i `execN` to metoda ustawiająca albo wykonawcza o indeksie N; `evN` to
  zdarzenie o adresie N. `[G578:options]` i `[RTU:features]` wskazują całą sekcję XML. `[M]` to instrukcja.
- Zdanie bez słowa *hipoteza* podaje to, co mówi źródło. *Hipoteza* oznacza naszą interpretację.
  **Nieustalone** znaczy, że żadne źródło tego nie podaje i rozstrzygnąć może tylko próba na prawdziwej bramce.
  Przy takich punktach jest opisane, jak zachowuje się openClu.
- Rozdział 2 oznacza każdy element obiektu CLU bramki jako **jest** albo **brak** w openClu. Wiersze **brak** to
  lista elementów odstępstwa „tożsamość GATE: cechy, których openClu nie może mieć”.
- Rozdział 11 zbiera 31 pytań ze stanem: 9 rozstrzygniętych, 17 częściowo, 5 otwartych.

## Pytania otwarte

Wszystkie wymagają próby na prawdziwej bramce CLU_GATE_MODBUS 1.4.1-2334. Potrzebne są: symulator urządzenia
Modbus na RS-485, analizator stanów logicznych albo podsłuch portu szeregowego, klient i serwer Modbus TCP
w sieci LAN oraz Object Manager do konfiguracji.

| Temat | Rozdział |
|---|---|
| ResponseTimeout i RefreshInterval: rozdzielczość 25 ms i 5 ms, zaokrąglanie, wartości spoza zakresu ustawiane z Lua | 5.1 |
| kolejność odpytywania, pierwszeństwo zapisów, powtórzenia, podstawa i długość znaku dla ModbusMasterFrameSpace | 5.2, 5.4 |
| obiekty ModbusRTU o różnych parametrach portu na jednej magistrali | 4.1 |
| szczegóły ErrorCode (CRC, −6, −7 dla RTU), kiedy występuje OnError, IsValueValid, zapis do typów tylko do odczytu | 7 |
| blokowanie WriteValue, limity czekania, zdarzenia OnValueChange, OnValueRead i OnValueWritten przy błędach i na starcie | 5.3, 7.2 |
| etap RawValue, Divisor jako tekst, zapisy pola bitowego i korekty, kodowanie Value dla cewek, funkcja dla szerokich zapisów | 4.2, 6.3, 6.4 |
| InitialValueAccess i InitialValue: chwila pierwszego odczytu albo zapisu, zdarzenia, powtórzenia | 6.6 |
| mapy slave RTU i serwera, adresy urządzeń, rejestry bez obiektu; obsługa połączeń klienta i serwera | 8 |
| szczegóły tożsamości (config.txt, FirmwareVersion, ResetReason, teksty dziennika magistrali, stare obiekty) | 1, 2, 9 |
