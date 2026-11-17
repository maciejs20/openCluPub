# CLU_GATE_MODBUS – zachowanie według plików XML Object Managera i instrukcji

Zakres: co pliki interfejsu Object Managera 1.13.1 i instrukcja użytkownika Grentona mówią o bramce GATE MODBUS
(firmware 1.4.1-2334, fwApiVer 0x578) i jej obiektach. Obraz firmware bramki jest zaszyfrowany, więc nic tutaj nie
pochodzi z jej kodu: każde stwierdzenie wskazuje XML albo instrukcję. Gdzie żadne źródło nie rozstrzyga sprawy,
tekst mówi **nieustalone** i podaje, jak zachowuje się openClu. Słowo *hipoteza* oznacza naszą interpretację,
nigdy fakt. Opisy są własne, nic nie jest skopiowane.

Sposób czytania odwołań, lista źródeł i spis pytań otwartych: [README.md](README.md).

## Spis treści

1. Tożsamość, wykrywanie i limity obiektów
2. Obiekt CLU bramki
3. GATE Timer v2 a Timer CLU v1
4. ModbusRTU (203) i ModbusClient (205): obiekty master
5. Odpytywanie, wywołania synchroniczne i czasy
6. Przeliczanie wartości
7. Błędy i zdarzenia
8. Strona slave: ModbusSlaveConfigRTU (202), ModbusSlaveRTU (204), ModbusServer (206)
9. Obiekty wycofane: Modbus (200) i ModbusValue (201)
10. Tryb GATE w openClu
11. Spis pytań

## 1. Tożsamość, wykrywanie i limity obiektów

### 1.1 Tożsamość

| Pole | GATE MODBUS | openClu jako CLU |
|---|---|---|
| klasa i nazwa typu w Object Managerze | `GATE` / `CLU_GATE_MODBUS` [G578:2] | `CLU` / `CLU_ZWAVE_2` |
| hwType | 0x12 [G578:2-3] | 0x13 |
| hwVer | 2 [G578:2-3] | 1 |
| fwType | 1 [G578:2-3] | 3 |
| fwApiVer | 0x578 (1400) [G578:2-3] | 0x203 |
| firmware wymieniony w instrukcji | 1.4.1-2334 albo nowszy [M] | – |

Wartości openClu jako CLU są w `lib/proto/grenton_proto/src/grenton_descriptors.h`. Object Manager wybiera plik
interfejsu tylko wtedy, gdy wszystkie cztery liczby (fwType, fwApiVer, hwType, hwVer) dokładnie zgadzają się
z atrybutami elementu `<CLU>`. Dlatego openClu w trybie GATE zgłasza wszystkie cztery wartości bramki. Tożsamość
wybiera ustawienie `clu_identity` (rozdz. 10).

### 1.2 Wykrywanie i `config.txt`

- Object Manager obsługuje urządzenie klasy `GATE` tak jak CLU: wykrywanie przez UDP, `config.txt` przez TFTP,
  wysłanie wygenerowanego `om.lua`. Opcje w XML to potwierdzają: `cipher`, `accept_udp` i `accept_tftp` mają
  wartość true, `accept_tcp` i `accept_wifi` false [G578:options]. Samych ramek UDP nie opisuje ani XML, ani
  instrukcja; odniesieniem są ramki CLU.
- Układ `config.txt` jest taki jak w CLU: pierwsza linia, którą Object Manager pomija, potem numer seryjny, MAC,
  fwType, fwApiVer, hwType i hwVer. W bramce pierwsza linia miała wartość `00000001`, a w głównym CLU `00000000`.
  Dla GATE MODBUS cztery ostatnie linie niosą 1, 0x578, 0x12 i 2.
- Linie modułów: bramka nie ma TF-Bus. Starsze pliki interfejsu podawały `maxTfBusModules` 0 i `maxZwaveModules` 0
  [G3e8/G44c/G456:options]; fv578 usuwa obie opcje [G578:options]. *Hipoteza:* `config.txt` bramki nie ma linii
  modułów. Nieustalone. openClu w trybie GATE nie ma listy modułów.
- `om.lua` bramki nie dostaje obiektu Storage `STO99999` (F-36 w [grenton.md](../grenton.md)).
- Twardy reset (przycisk przytrzymany przy włączeniu zasilania) kasuje konfigurację i obiekty Lua; potem Object
  Manager musi ponownie wykryć CLU [M]. To procedura z przyciskiem; openClu ma własne przywracanie ustawień
  fabrycznych.

### 1.3 Obiekty i limity

| Obiekt (klasa) | maxInstances w fv578 | Uwaga |
|---|---|---|
| Timer v2 (6) | −1 [G578:objects] | rozdz. 3 |
| ModbusRTU v1 (203) | −1 | master na RS-485 |
| ModbusSlaveRTU v1 (204) | −1 | rejestr slave |
| ModbusSlaveConfigRTU v1 (202) | 1 | przełącza port RS-485 w tryb slave |
| ModbusClient v1 (205) | −1 | master Modbus TCP |
| ModbusServer v1 (206) | −1 | slave Modbus TCP |
| Modbus v2 (200) | 0 | wycofany, nie da się utworzyć |
| ModbusValue v1 (201) | 0 | wycofany, nie da się utworzyć |

- −1 oznacza brak limitu w XML. Instrukcja mówi to samo: nie ma stałej liczby obiektów, ogranicza ją tylko pamięć
  urządzenia i ilość logiki Lua w projekcie [M].
- Starsze wersje (fv3e8, fv44c, fv456) miały `maxObjects` 400 [G3e8/G44c/G456:options] i oferowały obiekt
  `Modbus` (a od fv456 także `ModbusValue`) z limitem −1. fv578 usunął `maxObjects` i ustawił starym obiektom 0.
- `maxIOMs` 64 jest w każdej wersji [G578:options]; znaczenie nieustalone.
- openClu: maszyna Lua ma jeden limit obiektów, `board::kLimits.object_slots` (400 na płytkach z ESP32-S3). 400
  to także ostatnia wartość `maxObjects` podana w XML bramki. Obiekty Modbus TCP ogranicza dodatkowo liczba gniazd
  (`cfg::kModbusTcpSocketsMax` = 4), patrz 8.4.

## 2. Obiekt CLU bramki

Obiekt CLU w fv578 ma 19 cech, 6 metod i jedno zdarzenie [G578:interface]. Indeksy **nie** są takie jak w obiekcie
CLU_ZWAVE_2 (np. PrimaryDNS ma tu 2, a w CLU 25; TimeZone 14, a w CLU 23; TelnetLogLevel 23, a w CLU 31).
OnInit ma tu adres zdarzenia 1, a w CLU i starszych plikach bramki 0 [G3e8:OnInit].

Kolumna *openClu*: **jest** = openClu udostępnia element ze znaczeniem bramki; **brak** = chmura, konsola albo
sprzęt, których openClu nie ma. Wiersze **brak** to lista elementów odstępstwa „tożsamość GATE: cechy, których
openClu nie może mieć” (ten sam rodzaj co A-3 i A-21 w [odstepstwa.md](../odstepstwa.md)).

### 2.1 Cechy

| Idx | Nazwa | Typ, dostęp | Zakres / domyślnie | Znaczenie | openClu |
|---|---|---|---|---|---|
| 0 | Uptime | liczba s, odczyt | – | sekundy od ostatniego startu | jest |
| 1 | ClientReportInterval | liczba ms, odczyt/zapis | 1000–10000 / 1000 | okres raportów zmian cech | jest |
| 2 | PrimaryDNS | tekst, odczyt/zapis | 8.8.8.8 | pierwszy serwer DNS | jest (jak A-3) |
| 3 | SecondaryDNS | tekst, odczyt/zapis | 8.8.4.4 | drugi serwer DNS | jest (jak A-3) |
| 5 | Date | tekst, odczyt | – | bieżąca data | jest |
| 6 | Time | tekst, odczyt | – | bieżący czas hh:mm:ss | jest |
| 13 | LocalTime | liczba s, odczyt | – | lokalny znacznik czasu | jest |
| 14 | TimeZone | wyliczenie, odczyt/zapis | 0–22 / 0 | strefa ze stałej listy (0 Warszawa … 22 UTC) | jest |
| 15 | UnixTime | liczba s, odczyt | – | znacznik czasu Unix | jest |
| 17 | FirmwareVersion | tekst, odczyt | – | tekst wersji firmware bramki | jest (dokładny tekst nieustalony) |
| 18 | UseCloud | bool, odczyt/zapis | 1 | łączenie z chmurą Grentona | **brak** (chmura) |
| 19 | CloudConnection | bool, odczyt | 0 | stan połączenia z chmurą | **brak** (chmura) |
| 20 | NTPTimeout | liczba ms, odczyt/zapis | 1000–10000 / 5000 | czekanie na odpowiedź NTP | jest |
| 21 | UseNTP | bool, odczyt/zapis | 1 | czas z NTP | jest |
| 23 | TelnetLogLevel | wyliczenie, odczyt/zapis | 0–4 / 0 | poziom dziennika na telnecie (wyłączony … debug) | jest |
| 24 | TelnetBusLogLevel | wyliczenie, odczyt/zapis | 0–4 / 0 | poziom dziennika Modbus na telnecie | jest (teksty nieustalone) |
| 25 | OverloadDetection | bool, odczyt/zapis | 0 | sygnalizacja przeciążenia procesora czerwoną diodą | **brak** (nie ma czerwonej diody) |
| 26 | ResetReason | liczba, odczyt | – | 0 włączenie zasilania, 2 przeładowanie konfiguracji, 3 wyjątek | jest (przypisanie przyczyn: hipoteza) |
| 27 | ModbusMasterFrameSpace | liczba, odczyt/zapis | 0–50 / 0 | dodatkowa cisza między ramkami, w znakach | jest (5.4) |

Źródła: każdy wiersz to cecha o tym indeksie w [G578:features]; instrukcja powtarza listę bez nowych faktów [M].
Dodatkowe fakty z instrukcji:

- NTP: czas pochodzi z `pool.ntp.org`, strefa uwzględnia czas letni, NTP wymaga dostępu do internetu. Ustawienie
  UseCloud na true wymusza UseNTP = true [M].
- ResetReason nie ma na liście wartości 1 [G578:ResetReason/26]. Które zdarzenie bramka liczy jako którą
  przyczynę, jest nieustalone. openClu: pierwszy start po restarcie z powodu błędu krytycznego albo watchdoga to
  wyjątek (3), po każdym innym restarcie włączenie zasilania (0), każde późniejsze wczytanie skryptów to
  przeładowanie konfiguracji (2).
- Lista `TimeZone` w XML urosła z 0–21 (fv44c, fv456) do 0–22 (doszło UTC) w fv578 [G456:TimeZone/14].
- ClientReportInterval miał domyślnie 10000 w fv3e8, a od fv44c ma 1000 [G3e8:ClientReportInterval/1].
- TelnetLogLevel DEBUG pozwala klientowi telnet zobaczyć, gdzie konfiguracja Lua się nie powiodła (tryb
  awaryjny); instrukcja mówi to o GATE HTTP [M]. Treść linii dziennika Modbus jest nieustalona.

### 2.2 Metody i zdarzenie

| Rodzaj, indeks | Nazwa | Parametr | openClu |
|---|---|---|---|
| wykonawcza 2 | SetDateTime | lokalny znacznik czasu | jest |
| ustawiająca 1 | SetClientReportInterval | liczba 1000–10000 ms | jest |
| ustawiająca 2 | SetPrimaryDNS | `IP`, zadeklarowany jako liczba | jest |
| ustawiająca 3 | SetSecondaryDNS | `IP`, zadeklarowany jako liczba | jest |
| ustawiająca 23 | SetTelnetLogLevel | liczba | jest |
| ustawiająca 24 | SetTelnetBusLogLevel | liczba | jest |
| zdarzenie 1 | OnInit | – (raz na starcie) | jest |

Źródła: [G578:methods], [G578:events], [M]. Metody ustawiające DNS deklarują parametr liczbowy, a cechy są
tekstami [G578:SetPrimaryDNS/set2]. Co przyjmuje bramka, jest nieustalone; obiekt CLU w openClu przyjmuje postać
tekstową. Nie ma metod `SetUseCloud`, `SetUseNTP`, `SetTimeZone`, `SetNTPTimeout` ani metod ustawiających cechy
25 i 27: te wartości ustawia się tylko w konfiguracji Object Managera (cechy z `set="true"`).

Elementy usunięte względem starszych plików, których openClu **nie** udostępnia: cecha `BuildTime` (5 w fv3e8,
16 w fv44c i fv456), metody `StartConsole` (wykonawcza 7), `StartConsoleOnReboot` (8) i `FactoryReset` (9)
[G3e8/G456:methods]. Elementów właściwych tylko dla CLU (Log, State, napięcie magistrali, Z-Wave, QoS, pomiary,
zdarzenia napięcia magistrali) bramka nie ma i nie ma ich też openClu w trybie GATE.

## 3. GATE Timer v2 a Timer CLU v1

Oba mają klasę 6. Różnice [TMR2] względem [TMR1]:

| Element | Timer CLU v1 | GATE Timer v2 |
|---|---|---|
| wartości `State` | 0 zatrzymany, 1 liczy, 2 wstrzymany | 0 zatrzymany, 1 liczy |
| `Value` (3, pozostałe ms) | jest | brak |
| `Pause` (wykonawcza 2) | jest | brak |
| `OnPause` (zdarzenie 3) | jest | brak |
| właściciel | CLU | `className="GATE"` |

Reszta jest taka sama: `Time` (0, ms), `Mode` (1: 0 odliczanie, 1 interwał), `State` (2), `Start` (wykonawcza 0),
`Stop` (wykonawcza 1), `SetTime` (ustawiająca 0), `SetMode` (ustawiająca 1), zdarzenia `OnTimer` 0, `OnStart` 1,
`OnStop` 2. Opis obu trybów w instrukcji (odliczanie kończy się po jednym OnTimer; interwał powtarza się do Stop)
zgadza się z timerem CLU [M].

## 4. ModbusRTU (203) i ModbusClient (205): obiekty master

Instrukcja podaje, że cechy rejestru w masterze RTU i TCP konfiguruje się tak samo; różni się tylko transport
[M]. Indeksy w obu klasach są różne:

| Cecha | idx RTU | idx Client | Zakres / domyślnie (RTU; Client, gdy inaczej) |
|---|---|---|---|
| TransmissionSpeed | 0 | – | 1200…115200 / 19200 |
| Parity | 1 | – | 0 brak, 1 nieparzysta, 2 parzysta / 0 |
| StopBits | 2 | – | 0 = 1, 1 = 1,5, 2 = 2 / 0 |
| SocketAddress | – | 1 | adres IP, opcjonalnie `:port` (domyślnie 502) |
| DeviceAddress | 5 | 2 | 0–255 / brak; Client 255 |
| ResponseTimeout | 6 | 3 | 25–6400 ms / 300; Client 1500 |
| RefreshInterval | 7 | 4 | 0–300000 ms / 1000 |
| RegisterAddress | 8 | 5 | 0–65535 / 0 |
| RegisterType | 10 | 7 | 0 cewki, 1 wejścia dyskretne, 2 rejestry przechowujące, 3 rejestry wejściowe / 2 |
| AlwaysWriteMultiple | 11 | 8 | 0/1 / 0 |
| InputOutputCount | 12 | 9 | 1–64 / 1 |
| DataType | 14 | 11 | 0 bez znaku, 1 ze znakiem, 2 zmiennoprzecinkowy / 0 |
| DataWidth | 15 | 12 | 16, 32, 48, 64 / 16 |
| Endianness | 16 | 13 | 0–3 / 1 |
| BitFieldWidth | 17 | 14 | 0–64 / 0 |
| BitFieldPosition | 18 | 15 | 0–63 / 0 |
| Divisor | 19 | 16 | tekst / „1” |
| InitialValueAccess | 20 | 17 | 0 odczyt, 1 zapis / 0 |
| InitialValue | 21 | 18 | tekst, tylko zapis / „0” |
| Value | 22 | 19 | liczba, tylko odczyt |
| RawValue | 23 | 20 | liczba, tylko odczyt |
| IsValueValid | 24 | 21 | liczba (bool), tylko odczyt |
| ErrorCode | 25 | 22 | liczba, tylko odczyt (rozdz. 7) |

Źródła: [RTU:features], [CLI:features], [M]. Każda cecha ma metodę ustawiającą o tym samym indeksie (RTU
`SetRefreshPeriod`/7, Client `SetRefreshInterval`/4). `SetInitialValueAccess` i `SetInitialValue` (obie klasy)
oraz `SetSocketAddress` klienta są w Object Managerze ukryte (`visible="false"`) [RTU:SetInitialValue/set21,
CLI:SetSocketAddress/set1]. Metody wykonawcze: `ReadValue` 0, `WriteValue(tekst)` 1. Zdarzenia: `OnValueChange` 0,
`OnValueRead` 1, `OnValueWritten` 2, `OnError` 3 [RTU:events, CLI:events].

Osobliwość XML: parametr `SetTransmissionSpeed` ma wartość domyślną 9600, a cecha 19200
[RTU:SetTransmissionSpeed/set0]. Nowy obiekt dostaje wartość domyślną cechy (19200); wartość domyślna metody
tylko wypełnia okno metody w Object Managerze (*hipoteza*, na urządzeniu nic nie zmienia).

### 4.1 Parametry portu szeregowego obiektu

Każdy obiekt ModbusRTU ma własną prędkość, parzystość i bity stopu [RTU:TransmissionSpeed/0, Parity/1,
StopBits/2]. Instrukcja ostrzega, że obiekty o różnych parametrach mogą powodować błędne działanie bramki,
i zaleca te same ustawienia we wszystkich obiektach ModbusRTU [M]. XML dopuszcza więc mieszanie, a instrukcja go
nie wspiera. Co bramka robi przy różnych ustawieniach, jest nieustalone. openClu wysyła każdą transakcję
z parametrami jej obiektu.

### 4.2 Rodzaj rejestru, kody funkcji, InputOutputCount, AlwaysWriteMultiple

| RegisterType | Funkcja odczytu | Funkcja zapisu |
|---|---|---|
| 0 cewki | 1 | 5 dla jednej cewki, 15 dla kilku; zawsze 15 przy AlwaysWriteMultiple |
| 1 wejścia dyskretne | 2 | – (tylko odczyt) |
| 2 rejestry przechowujące | 3 | 6 dla jednego rejestru, 16 dla kilku; zawsze 16 przy AlwaysWriteMultiple |
| 3 rejestry wejściowe | 4 | – (tylko odczyt) |

Źródła: [RTU:RegisterType/10, RTU:AlwaysWriteMultiple/11], [M].

- InputOutputCount 1–64 to liczba cewek albo wejść dyskretnych w jednym żądaniu [RTU:InputOutputCount/12]. Zapis
  jednej cewki używa funkcji 5, dwóch i więcej funkcji 15; funkcja 15 dla jednej cewki wymaga
  AlwaysWriteMultiple = 1 [M].
- Dla cewek i wejść dyskretnych DataType, DataWidth, Endianness, pole bitowe i Divisor nie mają znaczenia
  i czytają się jako 0 [M].
- Jak Value koduje kilka cewek (maska bitowa z pierwszą cewką w bicie 0?) i jak 64 cewki mieszczą się w liczbie
  Lua (2^53), jest nieustalone.
- Rejestry przechowujące szersze niż 16 bitów są zapisywane funkcją 16 [M]. Instrukcja podaje funkcję 6 dla
  zapisów pola bitowego w rejestrach 32- i 64-bitowych oraz dla całych liczb 64-bitowych; funkcja 6 przenosi
  jeden rejestr, więc te opisy nie zgadzają się z szerokością. Której funkcji bramka tam używa, jest nieustalone.
- Co robi zapis do typu tylko do odczytu (1, 3), jest nieustalone.

## 5. Odpytywanie, wywołania synchroniczne i czasy

### 5.1 Jednostki ResponseTimeout i RefreshInterval

| | ResponseTimeout | RefreshInterval |
|---|---|---|
| atrybut jednostki w XML | ms [RTU:ResponseTimeout/6] | ms [RTU:RefreshInterval/7] |
| zakres / domyślnie w XML | 25–6400 / 300 (Client 1500) | 0–300000 / 1000 |
| podpowiedź w XML | wartość zmienia się krokami 25 ms | okres minimalny, kroki 5 ms, 0 = bez odświeżania |
| instrukcja | kroki 25 ms; przekroczenie → ErrorCode −2 [M] | kroki 5 ms, 0 wyłącza [M] |
| stary obiekt Modbus (200) | 10–65535 / 100 ms, bez uwagi o kroku [MB2:ResponseTimeout/9] | 0–65535 / 1000 [MB2:RefreshInterval/8] |

Interpretacja: liczba jest w milisekundach (atrybut jednostki; zakres zaczyna się od jednego kroku, 25). „Kroki”
to rozdzielczość ustawienia, a nie jednostka: 6400 / 25 = 256 kroków (mieści się w bajcie), 300000 / 5 = 60000
kroków (mieści się w 16 bitach). Gdyby kroki były jednostką, wartości domyślne wynosiłyby 7,5 s i 5 s, czego nic
w instrukcji nie potwierdza. **Hipoteza:** bramka przechowuje wartość podzieloną przez 25 (albo 5). Jak
zaokrąglana jest wartość między krokami i czy 0 albo wartości poniżej 25 wysłane z Lua są obcinane do zakresu,
jest nieustalone. openClu przyjmuje dla cech liczbowych tylko liczby całkowite z zakresu XML; przy innej
wartości zostawia poprzednią.

### 5.2 Odpytywanie

- RefreshInterval to **najkrótszy** okres między dwoma automatycznymi odczytami jednego obiektu
  [RTU:RefreshInterval/7]. Przy wielu obiektach i krótkim okresie odpytywanie nie nadąża; instrukcja proponuje
  na to odstęp między ramkami (5.4) [M]. Rzeczywisty okres może więc być dłuższy od ustawionego.
- RefreshInterval 0 wyłącza automatyczny odczyt; obiekt czyta wtedy tylko po `ReadValue`
  [RTU:RefreshInterval/7, M].
- W jakiej kolejności bramka odpytuje obiekty, czy zapis idzie przed czekającymi odczytami i czy nieudane
  żądanie jest powtarzane, jest **nieustalone**. openClu: każdy obiekt wykonuje najpierw transfer początkowy,
  potem `WriteValue`, potem `ReadValue`, a na końcu odczyt okresowy, gdy od poprzedniego minął RefreshInterval.
- Czy obiekt z RefreshInterval 0 wykonuje na starcie jeden odczyt dla InitialValueAccess = 0, jest nieustalone.
  openClu wykonuje transfer początkowy także przy RefreshInterval 0.

### 5.3 ReadValue i WriteValue, z obsługą zdarzeń i bez niej

- `ReadValue` rozpoczyna odczyt. Gdy obiekt **nie** ma obsługi OnValueRead, wywołanie czeka do końca odczytu,
  więc skrypt widzi nowe Value i ErrorCode w następnej linii. Z obsługą wywołanie wraca od razu, a OnValueRead
  wykonuje się po zakończeniu odczytu [RTU:ReadValue/exec0, M].
- `WriteValue(wartość)` wysyła nową wartość [RTU:WriteValue/exec1]. Dla zapisu, po którym skrypt czyta Value albo
  ErrorCode, instrukcja każe zostawić OnValueChange i OnValueRead bez obsługi i zaleca RefreshInterval 0 [M].
  *Hipoteza:* WriteValue czeka na zakończenie, gdy te zdarzenia nie mają obsługi, a RefreshInterval 0 zapobiega
  zmianie Value przez odczyt okresowy między zapisem a odczytem.
- Nieustalone: czy WriteValue czeka, gdy obsługę ma tylko OnValueWritten; najdłuższe czekanie (jeden
  ResponseTimeout czy także czas w kolejce); czy czekające wywołanie blokuje inne zdarzenia Lua albo odpytywanie
  innych obiektów; co robi `WriteValue` z wartością spoza zakresu typu.

### 5.4 ModbusMasterFrameSpace

Cecha 27 obiektu bramki, 0–50, domyślnie 0 [G578:ModbusMasterFrameSpace/27]: **dodatkowa** cisza między ramkami
mastera, liczona w czasach znaku. Instrukcja dodaje, że istnieje od firmware 1.4.1-2334 i jest przeznaczona dla
projektów z wieloma obiektami ModbusRTU i krótkim RefreshInterval, z użytecznym zakresem 1–50 znaków [M].
Nieustalone: czy odstęp dodaje się do standardowych 3,5 znaku, czy je zastępuje; jaka długość znaku jest
używana; czy opóźnia też żądania ModbusClient (instrukcja wspomina o nim tylko dla RTU). openClu przekazuje
wartość do transportu RS485 jako liczbę znaków ciszy dla każdej transakcji obiektów ModbusRTU.

## 6. Przeliczanie wartości

### 6.1 DataType i DataWidth

- DataType 0 bez znaku, 1 ze znakiem, 2 zmiennoprzecinkowy; DataWidth 16/32/48/64 bity = 1 do 4 rejestrów
  [RTU:DataType/14, RTU:DataWidth/15].
- Typ zmiennoprzecinkowy jest pokazany tylko z szerokością 32 i 64 [M]. Typ zmiennoprzecinkowy z DataWidth 16
  albo 48 to błąd konfiguracji, który wprowadza bramkę w tryb awaryjny [M]. openClu robi to samo.
- Przy typie zmiennoprzecinkowym BitFieldWidth, BitFieldPosition i Divisor są pomijane i czytają się jako 0 [M].

### 6.2 Endianness

| Wartość | Kolejność słów | Kolejność bajtów w słowie | Nazwa w Object Managerze |
|---|---|---|---|
| 0 | od najstarszego | od najstarszego | SwapBytesAndWords |
| 1 (domyślna) | od najmłodszego | od najstarszego | SwapBytes |
| 2 | od najstarszego | od najmłodszego | SwapWords |
| 3 | od najmłodszego | od najmłodszego | NoSwap |

Źródło: [RTU:Endianness/16]. Nazwy w Object Managerze opisują zamiany potrzebne procesorowi little-endian. Dla
jednego rejestru 16-bitowego kolejność słów nie ma znaczenia, więc 0 i 1 dają standardową kolejność bajtów
Modbus. Przykłady w instrukcji używają wartości domyślnej dla 16 bitów i „Big Endian” (0) dla liczb całkowitych
i zmiennoprzecinkowych 32-bitowych [M].

### 6.3 Pole bitowe

- BitFieldWidth 0–64 (0 = cała DataWidth), BitFieldPosition 0–63 = najmłodszy bit pola; suma szerokości
  i pozycji nie może przekroczyć DataWidth [RTU:BitFieldWidth/17, RTU:BitFieldPosition/18].
- Użyteczny zakres wynika z DataWidth: 0–16 / 0–15 dla 16 bitów, 0–32 / 0–31 dla 32, 0–64 / 0–63 dla 64 [M].
- Gdy suma szerokości i pozycji jest za duża, szerokość jest obcinana do DataWidth − pozycja (przykłady:
  16/16/15 → 1, 32/32/15 → 17, 64/60/15 → 49) [M].
- Szerokość 0 wymusza pozycję 0; po wysłaniu konfiguracji szerokość 0 czyta się jako pełna DataWidth [M]. Czy te
  korekty robi Object Manager, czy bramka, i czy ustawienie szerokości albo pozycji z Lua jest korygowane tak
  samo, jest nieustalone.
- Zapis pola bitowego: instrukcja pokazuje takie zapisy [M]. Czy bramka najpierw czyta rejestr i zmienia tylko
  bity pola i jakiej funkcji używa (patrz 4.2), jest nieustalone. openClu wpisuje pole do ostatniego
  znanego słowa surowego i zachowuje jego pozostałe bity.

### 6.4 Divisor, Value, RawValue

- Divisor jest **tekstem**, domyślnie „1”, opisanym jako skala wartości [RTU:Divisor/19]. W starym obiekcie
  Modbus był liczbą 1–65535 [MB2:Divisor/10].
- Value to ostatnia odczytana wartość po przeliczeniu [RTU:Value/22]. RawValue to wartość przed skalowaniem
  [RTU:RawValue/23, M].
- *Hipoteza:* przy odczycie Value = RawValue / Divisor, przy zapisie rejestr = wartość × Divisor. Nieustalone:
  czy RawValue jest brane przed polem bitowym i znakiem, czy po nich; po co Divisor jest tekstem (ułamki takie
  jak „0.1”, „1e3”?); co robi dzielnik błędny albo „0”; jak skalowana i zaokrąglana jest wartość zapisywana przez
  WriteValue. openClu trzyma dzielnik jako dokładny ułamek dziesiętny i sprawdza jego tekst dopiero przy użyciu.

### 6.5 IsValueValid

Znacznik liczbowy (0/1), który mówi, czy Value można ufać [RTU:IsValueValid/24]; dla ModbusValue instrukcja
opisuje go jako „wartość zgadza się ze stanem obiektu” [M]. Kiedy przyjmuje 0 (przed pierwszym odczytem, po
nieudanym odczycie, po zmianie parametru), jest nieustalone.

### 6.6 InitialValueAccess i InitialValue

- InitialValueAccess 0: pierwsza wartość Value jest czytana z urządzenia; 1: InitialValue jest zapisywane do
  urządzenia [RTU:InitialValueAccess/20].
- InitialValue to tekst, który można tylko ustawić, a jego metoda ustawiająca jest w Object Managerze ukryta
  [RTU:InitialValue/21, RTU:SetInitialValue/set21]. Należy do konfiguracji Object Managera, nie do API Lua.
- Przy dostępie 1 bramka wysyła ramkę zapisu po tym, jak Object Manager wyśle konfigurację; przy dostępie 0
  InitialValue jest pomijane [M].
- Lista ModbusValue w instrukcji podaje odwrotne znaczenie 0 i 1, podczas gdy jej własna uwaga i XML zgadzają się
  z opisem powyżej; za źródło przyjęto XML.
- Nieustalone: kiedy dokładnie następuje początkowy odczyt albo zapis (przed OnInit czy po nim), czy wywołuje
  OnValueChange, OnValueWritten albo OnError i czy jest powtarzany, gdy urządzenie nie odpowiada.

## 7. Błędy i zdarzenia

### 7.1 ErrorCode

| Kod | Znaczenie | Źródło |
|---|---|---|
| 0 | ostatni odczyt albo zapis się udał | [RTU:ErrorCode/25], [M] |
| 1–8, 10, 11 | kod wyjątku Modbus zwrócony przez urządzenie | [RTU:ErrorCode/25] |
| −1 | tylko stare obiekty: ostatnia wartość rejestru jest nieaktualna | [MB2:ErrorCode/13] (uwaga 1) |
| −2 | brak odpowiedzi w czasie ResponseTimeout | [RTU:ErrorCode/25], [M] |
| −3 | odpowiedzi nie udało się zdekodować (błąd ramki) | [RTU:ErrorCode/25] |
| −4 | odpowiedź ma nieoczekiwaną długość | [RTU:ErrorCode/25] |
| −5 | odpowiedź ma nieoczekiwany kod funkcji | [RTU:ErrorCode/25] |
| −6 | obiekt jest w nieprawidłowym stanie | [RTU:ErrorCode/25] |
| −7 | błąd połączenia | [CLI:ErrorCode/22], [M] (uwaga 2) |

- Kody wyjątków są standardowe: 1 niedozwolona funkcja, 2 niedozwolony adres danych, 3 niedozwolona wartość
  danych, 4 awaria urządzenia, 5 potwierdzenie, 6 urządzenie zajęte, 7 potwierdzenie negatywne, 8 błąd
  parzystości pamięci, 10 ścieżka bramy niedostępna, 11 urządzenie docelowe bramy nie odpowiada
  [RTU:ErrorCode/25].
- Uwaga 1: −1 występuje też w niemieckiej podpowiedzi dla RTU, Client i ModbusValue, ale nie w angielskiej ani
  polskiej.
- Uwaga 2: XML dla RTU nie ma −7; instrukcja wymienia go także w tabeli RTU [M].
- Kody dodatnie pochodzą od urządzenia bez zmian; ich znaczenie jest w dokumentacji urządzenia [M].
- Nieustalone: czy błąd CRC to −3 (*hipoteza*: tak, ramki z błędną sumą nie da się zdekodować); co czyni stan
  „nieprawidłowym” (−6); czy obiekt RTU może pokazać −7; czy ErrorCode trzyma ostatni błąd do następnego sukcesu.
  openClu ustawia −7 w obiekcie ModbusRTU, gdy nie ma dostępnej magistrali RS485.

### 7.2 Zdarzenia

| Zdarzenie | Kiedy występuje | Źródło |
|---|---|---|
| OnValueChange (0) | zmieniło się Value (patrz uwaga niżej) | [RTU:OnValueChange/ev0], [M] |
| OnValueRead (1) | zakończył się odczyt rozpoczęty przez `ReadValue`; nie po odczytach okresowych | [RTU:OnValueRead/ev1], [M] |
| OnValueWritten (2) | zakończył się zapis rozpoczęty przez `WriteValue` | [RTU:OnValueWritten/ev2], [M] |
| OnError (3) | urządzenie zgłosiło błąd (RTU: slave, Client: serwer) | [RTU/CLI:OnError/ev3], [M] |

Uwaga: dla OnValueChange XML wymienia też zmianę parametrów obiektu, a tabela RTU w instrukcji mówi tylko
o zmianie przez Modbus; tabela ModbusValue w instrukcji jest zgodna z XML.

Nieustalone: czy OnError występuje dla kodów ujemnych (limit czasu, ramka), czy tylko dla odpowiedzi
z wyjątkiem; czy przy każdym nieudanym żądaniu, czy raz na zmianę ErrorCode; czy OnValueRead i OnValueWritten
występują także po nieudanej operacji; czy OnValueChange występuje przy pierwszym odczycie po starcie i po
ustawieniu parametru z Lua.

openClu po zakończonej transakcji wywołuje zdarzenia w kolejności OnError, OnValueChange, OnValueRead albo
OnValueWritten:

- OnError przy każdym niepowodzeniu,
- OnValueChange, gdy udany transfer zmienił Value albo dał pierwszą poprawną wartość,
- OnValueRead tylko po `ReadValue`, a OnValueWritten tylko po `WriteValue`, także po niepowodzeniu.

## 8. Strona slave

### 8.1 Master albo slave na RS-485

- Bramka jest albo masterem RTU, albo slave RTU. Gdy istnieje obiekt ModbusSlaveConfigRTU i konfiguracja została
  wysłana, bramka pracuje tylko jako slave obsługujący obiekty ModbusSlaveRTU, a obiekty ModbusRTU są pomijane
  [M]. Master i slave dzielą jeden port RS-485 i nigdy nie działają razem.
- Dozwolone zestawy działające jednocześnie: {ModbusRTU, ModbusClient, ModbusServer} oraz {ModbusSlaveRTU,
  ModbusClient, ModbusServer} [M]. Obiekty TCP działają przy obu rolach.

### 8.2 ModbusSlaveConfigRTU (202)

Jeden egzemplarz [G578:objects]. Cechy TransmissionSpeed (1; domyślnie 19200), Parity (2; 0), StopBits (3; 0).
Indeksy zaczynają się tu od 1, a w ModbusRTU od 0. Metody ustawiające istnieją, ale są ukryte w Object
Managerze; zdarzeń nie ma [SCFG:features, SCFG:methods], [M].

### 8.3 ModbusSlaveRTU (204) i ModbusServer (206)

| Cecha | idx SlaveRTU | idx Server | Zakres / domyślnie |
|---|---|---|---|
| Port | – | 1 | liczba / 502 |
| DeviceAddress | 2 | 2 | 0–255 / brak; Server 255 |
| RegisterAddress | 3 | 3 | 0–65535 / brak |
| RegisterType | 4 | 4 | 0–3 / 2 |
| DataType | 6 | 6 | 0–2 / 0 |
| DataWidth | 7 | 7 | 16–64 / 16 |
| Endianness | 8 | 8 | 0–3 / 1 |
| InitialValue | 9 | 9 | tekst, tylko zapis / „0” |
| Value | 10 | 10 | liczba, tylko odczyt |
| RawValue | 11 | 11 | liczba, tylko odczyt |

Źródła: [SRTU:features], [SRV:features], [M]. Wszystkie metody ustawiające są ukryte w Object Managerze. Jedyną
widoczną metodą jest `SetValue(tekst)` (wykonawcza 0), a jedynym zdarzeniem `OnValueChange` (0), które występuje,
gdy master albo klient Modbus zmienił wartość [SRTU:OnValueChange/ev0, SRV:OnValueChange/ev0]. Po stronie slave
nie ma cech Divisor, pola bitowego, IsValueValid ani ErrorCode.

- Każdy obiekt definiuje jeden rejestr (albo 2–4 rejestry przy szerszej DataWidth) pod swoim DeviceAddress
  i RegisterAddress. Dla cewek i wejść dyskretnych jeden obiekt to jeden bit; następny bit wymaga następnego
  obiektu [M].
- Wartości docierają do Lua przez `Value` i `OnValueChange`; Lua publikuje wartość metodą `SetValue`.
- Nieustalone: na jakie adresy urządzeń bramka odpowiada (każdy DeviceAddress użyty w obiekcie czy jeden);
  odpowiedź na adres albo rejestr, którego nie definiuje żaden obiekt (wyjątek 1 lub 2, cisza); odpowiedź na
  zapis mastera do rejestrów wejściowych albo wejść dyskretnych; czy wolno czytać wartość 32-bitową dwoma
  żądaniami; czy `SetValue` z Lua też wywołuje OnValueChange (*hipoteza*: nie); czy InitialValue jest stosowane
  raz na starcie, czy po każdym wysłaniu konfiguracji; jak slave dekoduje wartość zapisaną przez mastera, gdy
  DataType jest zmiennoprzecinkowy o szerokości 16 albo 48.

### 8.4 Modbus TCP: ModbusClient (205) i ModbusServer (206)

- Klient: SocketAddress to adres IP serwera; inny port podaje się jako `IP:port`, domyślnie 502
  [CLI:SocketAddress/1, M]. DeviceAddress (identyfikator jednostki) ma domyślnie 255 [CLI:DeviceAddress/2].
  ResponseTimeout ma domyślnie 1500 ms [CLI:ResponseTimeout/3]. Nieudane połączenie to ErrorCode −7
  [CLI:ErrorCode/22].
- Serwer: słucha na porcie `Port` (domyślnie 502) i odpowiada jako jednostka `DeviceAddress` (domyślnie 255)
  [SRV:Port/1, SRV:DeviceAddress/2].
- Nieustalone: czy obiekty klienta z tym samym SocketAddress dzielą jedno połączenie TCP; kiedy połączenie jest
  otwierane i zamykane; opóźnienie ponownego połączenia; czy kilka obiektów serwera z tym samym portem dzieli
  jeden nasłuch; ilu klientów TCP serwer przyjmuje naraz; limit bezczynności serwera.

openClu:

- wszystkie gniazda Modbus TCP (nasłuchy, połączenia klientów i połączenia serwerów) mieszczą się w limicie
  `cfg::kModbusTcpSocketsMax` = 4. Przy limicie najpierw zamykane jest bezczynne połączenie klienta; gdy takiego
  nie ma, gniazdo jest odmawiane i liczone na stronie Przegląd,
- obiekty klienta z tym samym adresem serwera dzielą jedno połączenie; na połączeniu trwa jedna transakcja
  naraz,
- połączenie klienta otwiera się przy pierwszej transakcji, zostaje otwarte i zamyka się po nieudanej transakcji
  (następna łączy ponownie) albo przy ponownym wczytaniu skryptów; łączenie i odpowiedź mieszczą się w jednym
  ResponseTimeout,
- obiekty serwera z tym samym portem mają jeden nasłuch. Nasłuch, którego nie udało się otworzyć, jest ponawiany
  co 5 s (`cfg::kGateTcpListenRetryMs`),
- połączenie serwera zamyka się, gdy zamknie je klient, po błędnym nagłówku albo po 60 s bez żądania
  (`cfg::kGateTcpIdleMs`).

## 9. Obiekty wycofane

- Modbus (200, v1/v2) i ModbusValue (201) zostały po to, żeby stare projekty dalej się wczytywały. Nowych nie da
  się utworzyć; oba zastępuje obiekt ModbusRTU [M]. fv578 ustawia im maxInstances 0 [G578:objects]. Co Object
  Manager albo bramka robi z takimi obiektami w projekcie wysłanym do bramki 1.4.1, jest nieustalone.
- Stary obiekt Modbus bardzo różni się od ModbusRTU (AccessRights, ValueType 1 liczba / 2 zmiennoprzecinkowy /
  3 bit, BitPosition, BitCount, Endianess 0–3 z innymi nazwami, `OnChange` przy każdym odczycie, ErrorCode z −1)
  [MB2:features, M]. Jest wymieniony tylko dla porządku.

## 10. Tryb GATE w openClu

openClu może przedstawiać się w Object Managerze jako bramka. W zakładce Ustawienia pole „Tożsamość w Object
Managerze” (ustawienie `clu_identity`) ma dwie wartości: „CLU z modułami” (`CLU_ZWAVE_2`) i „Bramka Modbus”
(`CLU_GATE_MODBUS`). Zmiana działa po restarcie. Tryb GATE wymaga Lua oraz funkcji płytki `rs485` i `modbus`,
więc jest dostępny w obrazach pełnych płytek z ESP32-S3.

W trybie GATE:

- openClu zgłasza cztery liczby tożsamości bramki (1.1) i nie ma listy modułów,
- zarejestrowane są klasy: obiekt CLU bramki (klasa 0), GATE Timer (6), ModbusRTU (203), ModbusSlaveConfigRTU
  (202), ModbusSlaveRTU (204), ModbusClient (205) i ModbusServer (206). Nie ma klas CLU, modułów ani SmartPanelu,
- magistrala `rs485-1` jest zawsze włączona. Portem obiektów ModbusRTU jest pierwsza włączona magistrala RS485
  (o najniższym numerze), bo bramka ma jeden port RS-485,
- kanały Modbus wtyczki `modbus` są ukryte i nie działają ([clu-plugins.md](../clu-plugins.md)).

Kod: `lib/clu/gate_objects` (logika obiektów), `src/grenton/script/gate/` (tożsamość, port RS-485, gniazda TCP),
`lib/proto/modbus_rtu` (ramki, rola slave, Modbus TCP), `src/plugins/rs485/` (transport).

Zachowanie w punktach, których źródła nie rozstrzygają:

| Sprawa | openClu |
|---|---|
| transakcje RTU | jedna naraz dla wszystkich obiektów; każda z parametrami portu i limitem czasu swojego obiektu |
| odstęp między ramkami | ModbusMasterFrameSpace (0–50 znaków) przekazywany do transportu |
| wartości cech liczbowych spoza zakresu XML ustawiane z Lua | odrzucane, zostaje poprzednia wartość; ResponseTimeout przyjmuje liczby całkowite 25–6400 |
| transfer początkowy | wykonywany także przy RefreshInterval 0 |
| kolejność działań obiektu | transfer początkowy, `WriteValue`, `ReadValue`, odczyt okresowy |
| zdarzenia | jak w 7.2 |
| typ zmiennoprzecinkowy z DataWidth 16 albo 48 | tryb awaryjny, jak w bramce |
| ModbusRTU bez magistrali | ErrorCode −7 |
| rola slave | gdy istnieje obiekt ModbusSlaveConfigRTU, port jest slave, a obiekty ModbusRTU nie rozpoczynają transakcji; transport odpowiada masterowi z mapy rejestrów obiektów ModbusSlaveRTU |
| Modbus TCP | jak w 8.4 |
| ResetReason | jak w 2.1 |

## 11. Spis pytań

Stan: **rozstrzygnięte** = źródła dają odpowiedź; **częściowo** = główna sprawa jest rozstrzygnięta, szczegóły
otwarte; **otwarte** = nieustalone, potrzebna próba na bramce.

| # | Pytanie | Stan | Gdzie |
|---|---|---|---|
| 1 | jednostka ResponseTimeout | częściowo | 5.1 |
| 2 | jednostka RefreshInterval | częściowo | 5.1 |
| 3 | kolejność odpytywania obiektów | otwarte | 5.2 |
| 4 | pierwszeństwo zapisów przed odczytami | otwarte | 5.2 |
| 5 | RefreshInterval 0 | rozstrzygnięte | 5.2 |
| 6 | ReadValue z obsługą OnValueRead i bez niej | rozstrzygnięte | 5.3 |
| 7 | WriteValue z obsługą zdarzeń i bez niej | częściowo | 5.3 |
| 8 | ModbusMasterFrameSpace | częściowo | 5.4 |
| 9 | powtórzenia | otwarte | 5.2 |
| 10 | parametry portu szeregowego obiektu | częściowo | 4.1 |
| 11 | wartości ErrorCode | częściowo | 7.1 |
| 12 | kiedy występuje OnError | otwarte | 7.2 |
| 13 | kiedy występuje OnValueChange | częściowo | 7.2 |
| 14 | kiedy występuje OnValueRead | rozstrzygnięte | 7.2 |
| 15 | kiedy występuje OnValueWritten | częściowo | 7.2 |
| 16 | Value a RawValue | częściowo | 6.4 |
| 17 | Divisor jako tekst | częściowo | 6.4 |
| 18 | pole bitowe | częściowo | 6.3 |
| 19 | Endianness | rozstrzygnięte | 6.2 |
| 20 | DataType i DataWidth (zmiennoprzecinkowy 16/48) | rozstrzygnięte | 6.1 |
| 21 | IsValueValid | otwarte | 6.5 |
| 22 | InputOutputCount dla cewek i wejść dyskretnych | częściowo | 4.2 |
| 23 | AlwaysWriteMultiple | rozstrzygnięte | 4.2 |
| 24 | InitialValueAccess i InitialValue na starcie | częściowo | 6.6 |
| 25 | slave RTU: wspólny port, adres, mapa, Lua | częściowo | 8.1–8.3 |
| 26 | klient TCP: port, identyfikator jednostki, połączenia | częściowo | 8.4 |
| 27 | serwer TCP: port, identyfikator jednostki, klienci | częściowo | 8.4 |
| 28 | obiekt CLU bramki: co jest, czego brak w openClu | rozstrzygnięte | 2 |
| 29 | GATE Timer v2 a Timer CLU v1 | rozstrzygnięte | 3 |
| 30 | tożsamość, wykrywanie, config.txt | częściowo | 1.1–1.2 |
| 31 | limity obiektów | rozstrzygnięte | 1.3 |

Razem: 9 rozstrzygniętych, 17 częściowo, 5 otwartych (31 pytań).
