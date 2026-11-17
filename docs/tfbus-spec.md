# TF-Bus: protokół i obraz „moduł TF-Bus”

Dokument ma dwie części. Rozdziały 2–4 opisują protokół magistrali TF-Bus i zachowanie oryginalnych modułów.
Rozdziały 1 i 5–9 opisują obraz firmware, w którym openClu nie udaje CLU, tylko jeden moduł podłączony do
magistrali TF-Bus prawdziwego CLU.

**ALFA.** Komunikacja z CLU po magistrali TF-Bus zamiast przez sieć jest zaimplementowana wstępnie i nie była testowana. Autor włączy ją i dokończy, jeśli będzie zainteresowanie. Obraz jest budowany tylko dla płytki Waveshare ESP32-S3-RS485-CAN i na razie wyłącznie nasłuchuje magistrali. Kod emulacji `SMART_PANEL_FM_4` po TF-Bus jest w repozytorium, ale żadne środowisko go nie buduje.

Opis protokołu pochodzi z analizy firmware CLU i modułów oraz z ruchu przechwyconego na magistrali działającej
instalacji. Materiały źródłowe nie są częścią repozytorium. Dokument opisuje wyłącznie zachowanie, nie zawiera
cudzego kodu.

Oznaczenia pewności:

- **potwierdzone** – zgadzają się co najmniej dwa niezależne źródła (kod dwóch modułów albo kod modułu i kod CLU),
- **potwierdzone pomiarem** – widziane w przechwyconym ruchu magistrali,
- **tylko z kodu** – odczytane w jednym źródle, nie widziane na magistrali,
- **hipoteza** – wniosek własny.

Wersje CLU: przebieg sterowania odczytano w kodzie maszynowym CLU 5.13.02. Instalacja, na której przechwytywano
ruch, pracuje na CLU 5.15.24 i ta wersja jest punktem odniesienia. Stałe czasowe obu wersji są takie same.
Przebieg sterowania w 5.15.24 znany jest tylko z dekompilacji, więc tam, gdzie nie potwierdza go pomiar, jest
hipotezą.

Skróty używane dalej:

| Skrót | Znaczenie |
|---|---|
| SP | `SMART_PANEL_FM_4`, firmware 7.0.6 |
| IO8 | `IO_MODULE_DIN_8`, firmware 2.0.2 |
| MINI | `DIGITAL_INPUT_MINI_FM`, firmware 1.1.10 |
| DFM | `DIGITAL_IN_FM`, firmware 1.1.4. Obraz MINI 1.1.10 nie był dostępny, więc zachowanie MINI opisano na podstawie tego pokrewnego modułu |
| DL | logika rozproszona (Distributed Logic): praca modułów bez CLU |

## 1. Zakres

### 1.1 Czym jest obraz TF-Bus

W obrazie klasy `tfbus` openClu jest **urządzeniem końcowym (slave) magistrali TF-Bus** na linii RS-485
prawdziwego CLU. Dla CLU i Object Managera (OM) jest jednym oryginalnym modułem: ma tę samą tożsamość, ramki,
klasę czasową i zachowanie.

Protokół opisano dla trzech typów modułów:

| Moduł Grenton | hwType / fwType / fwApiVer | Interfejs OM | Stan w openClu |
|---|---|---|---|
| `SMART_PANEL_FM_4`, firmware 7.0.6-2345 | 0x03 / 0x03 / 0x07 | `module_SMART_PANEL_FM_4_fv07_03.xml` | model zbudowany (rozdz. 4.1) |
| `IO_MODULE_DIN_8` (8 DIN, 8 DOUT, PowerSupplyVoltage) | 0x1E / 0x02 / 0x02 | `module_2_0_IO_MODULE_DIN_8_fv02_02.xml` | tylko opis protokołu (rozdz. 4.2) |
| `DIGITAL_INPUT_MINI_FM` (2 DIN, PowerSupplyVoltage, hub 1-Wire) | 0x37 / 0x02 / 0x01 | `module_2_0_DIGITAL_INPUT_MINI_FM_fv01_02.xml` | tylko opis protokołu (rozdz. 4.3) |

Uwagi do identyfikacji:

- `IO_MODULE_DIN_8` (hwType 0x1E) ma w OM dokładnie 8 DIN i 8 DOUT. `IO_MODULE_FM` to inny moduł: w OM nazywa się
  `RELAY_FM`, ma hwType 0x1F, 2 DIN i 2 DOUT. Prawdziwy `IO_MODULE_DIN_8` zgłasza hwVer 1 i fwVer 2.0.2
  ([grenton.md](grenton.md), F-08).
- `DIGITAL_INPUT_MINI_FM` (hwType 0x37) ma w OM 2 DIN i PowerSupplyVoltage. Jego XML różni się od XML
  `DIGITAL_IN_FM` tylko identyfikatorem typu i liczbą wejść. Moduł z instalacji zgłasza hwVer 2, fwVer 1.1.10
  ([grenton.md](grenton.md), F-83) i jest hubem czujników 1-Wire. `DIGITAL_IN_FM` (0x33, 4 DIN) to inny moduł.

### 1.2 Co obraz TF-Bus pomija

Logikę projektu wykonuje CLU. Oryginalne moduły nie mają Lua, projektu OM, UDP, telnetu ani wykrywania po IP.
Ich jedynym interfejsem jest RS-485. Obraz TF-Bus nie zawiera więc poniższych części firmware:

| Obszar | pełny | LITE | moduł TF-Bus |
|---|---|---|---|
| Maszyna Lua, `om.lua`, obiekty CLU (`src/grenton/script/`) | jest | zastąpiona silnikiem statycznym (`src/grenton/lite/`) | **brak** |
| Silnik statyczny (`clu_static_*`) | – | jest | **brak** |
| Protokół CLU: UDP 1234, TFTP, telnet na porcie 24, config.txt, CONFIG.JSON, clientReport | jest | jest | **brak** |
| Emulacja modułów i wtyczki łączące porty z pinami i MQTT | jest | jest (stały zestaw) | **brak**, zastąpiona modelem modułu |
| MQTT, Modbus, wtyczka 1-Wire | jest | jest | **brak** |
| Ethernet | zależnie od płytki | jest (KC868-A8) | **brak** |
| Wi-Fi, strona WWW, API JSON, ustawienia, OTA, dziennik, nadzór zadań | jest | Ethernet zamiast Wi-Fi | **jest** (tylko konfiguracja i podgląd) |
| Ekran i LVGL | zależnie od płytki | – | tylko dla modułu SmartPanel na płytce z ekranem |
| Moduł TF-Bus (`src/tfbus/`, `lib/tfbus/*`) | – | – | **jest** |

Zasady:

- Pola ustawień i API JSON są takie same wszędzie, gdzie dana funkcja istnieje. Obraz bez funkcji pomija jej
  klucze w `GET /api/config`, nie rejestruje jej tras i nie pokazuje jej formularzy.
- Kod nieużywany nie trafia do pamięci flash ani RAM. Każdy pominięty obszar jest wycinany przez wpisy
  `scripts/build/features.py`, nie przez warunki sprawdzane w czasie pracy.

### 1.3 Jak klasa obrazu jest zapisana w kompilacji

- Klasę obrazu wyznacza pole `Firmware` wariantu płytki (`kVariant_<id>` w `board_spec.h`): `Full`, `Lite` albo
  `Tfbus`.
- Płytka ma osobny zestaw funkcji dla każdej klasy, którą oferuje: `kFeatures_full`, `kFeatures_lite`,
  `kFeatures_tfbus`. Płytka bez PSRAM nie oferuje klasy pełnej.
- Środowisko wybiera klasę przez `-DOPENCLU_VARIANT=<id>`. Nazwa środowiska to przedrostek płytki i identyfikator
  wariantu, np. `waveshare-s3-rs485can-n16r8-tfbus` (`-DOPENCLU_VARIANT=n16r8_tfbus`).
- `platform/scripts/build/bin_layout.py` bierze klasę z pola `Firmware`. Obrazy trafiają do
  `bin/tfbus/<env>/<wersja>/`.
- Funkcje płytki związane z klasą:

  | Funkcja | zestaw pełny i LITE | zestaw TF-Bus |
  |---|---|---|
  | `clu` (cała emulacja CLU) | włączona | wyłączona |
  | `tfbus_slave` | wyłączona | włączona |
  | `mqtt` | zależnie od płytki | wyłączona |

- Linie RS-485 obrazu TF-Bus opisuje blok `kTfbus` płytki (`TfbusSpec`): numer UART, piny TX, RX i DE oraz typy
  modułów, które płytka może udawać.

Zbudowane środowiska:

| Środowisko | Płytka | Linie TF-Bus | Typ modułu |
|---|---|---|---|
| `waveshare-s3-rs485can-n16r8-tfbus` | Waveshare ESP32-S3-RS485-CAN | UART1, TX 17, RX 18, DE 21 | `DIGITAL_INPUT_MINI_FM` (bez modelu: obraz tylko nasłuchuje, rozdz. 9) |

Środowiska dla Touch-LCD-4.3 z modelem `SMART_PANEL_FM_4` nie ma. Opis modelu SmartPanelu w tym dokumencie dotyczy
kodu, który jest w repozytorium dla przyszłej płytki TF-Bus z ekranem, ale nie jest budowany.

## 2. Warstwa fizyczna i łącza

| # | Element | Wartość | Pewność |
|---|---|---|---|
| L1 | Medium | RS-485, półdupleks, jeden master (CLU), moduły są urządzeniami slave | potwierdzone |
| L2 | Okablowanie i zasilanie | 4 przewody: A, B, +24 V, GND. Moduły FM są zasilane z magistrali: ich PowerSupplyVoltage pokazuje 23,88–24,35 V. Układ wyprowadzeń nie jest znany | hipoteza |
| L3 | Prędkość | 115200 bodów, 8N1. W 1365 s ruchu nie było błędu XOR, ramki ani parzystości. Zegary modułów odbiegają o −0,8 … +0,6 % (114 286 … 115 942) | potwierdzone pomiarem (F-108) |
| L4 | Kierunek | DE wysoki = nadawanie, niski w spoczynku i od resetu. IO8 trzyma DE około 1,6 znaku po ostatnim bajcie. DFM zwalnia je około 1 znak za wcześnie (hipoteza). SP czeka na koniec nadawania i usuwa własne echo z bufora odbiorczego | tylko z kodu |
| L5 | Własne echo | Echo **odpowiedzi** (adresowanej do 0x00) odrzuca parser każdego modułu. Echo **własnego rozgłoszenia 0xFF** (ramka DL `F1`) nie jest odrzucane: IO8 w trybie DL stosuje odebrane ramki F1, więc echo zdarzenia 2 przełączyłoby wyjście dwa razy. SP unika tego, usuwając echo | tylko z kodu |
| L6 | Ramka mastera | `AA addr kod dane[n] XOR`. Nie ma bajtu długości: `n` jest stałe dla kodu. Ramki rekordowe (0xF0, w DFM także 0x10) niosą `dataCount` w bajcie 3. XOR obejmuje wszystkie wcześniejsze bajty razem z AA. CLU buduje najwyżej 28 bajtów danych, czyli ramkę ≤ 32 B. IO8 i DFM odrzucają ramki > 30 B. Najdłuższe ramki, które CLU wysyła do trzech opisanych typów, mają 26 B (PANEL_30/31) i 11 B (0xF0 z jednym rekordem) | potwierdzone |
| L7 | Ramka modułu | `AA 00 L dane[L-1] XOR`. ACK to `AA 00 01 AB`, NACK to `AA 00 00 AA`. L = 0 i 1 są zarezerwowane. Najwyżej 32 B: CLU odrzuca bufor, gdy 3 + L ≥ 33, więc L ≤ 29. Odpowiedź modułu ma najwyżej 30 B. Parser CLU odrzuca 1 bajt, gdy bajt 0 ≠ `AA`, i 2 bajty, gdy bajt 1 ≠ 0x00. Rozgłoszenia modułów (`AA FF F1 …`) i echa ramek mastera nie są więc przez CLU przetwarzane | potwierdzone |
| L8 | Rozgłoszenie z modułu | `AA FF F1 g_lo g_hi zdarzenie XOR`, tylko w trybie DL | potwierdzone (IO8, DFM, SP) |
| L9 | Adresowanie | 0xFF = rozgłoszenie, 1..66 = adres lokalny (indeks w puli CLU + 1), 0x00 = master. Moduł obsługuje ramki na własny adres **i na 0xFF**, i odpowiada na nie tak jak zawsze | potwierdzone |
| L10 | Tabela długości | 22 kody znane parserowi (`07 02 08 2A 04 F9 FA FB FC FE FD 30 31 01 05 06 0A 26 27 16 0B F1`). Długości danych: 02→5, 16→4, 26/27/F1/FD/FE→3, 30/31→22, FB→21, pozostałe 0. Tabela SP jest inna: 03→8, 11/12→1, 17/18→3 | potwierdzone (IO8 i DFM zgodne); tabela SP tylko z kodu SP |
| L11 | Ponowna synchronizacja parsera | Odrzucanie bajtów do następnego `AA`. Zły XOR przesuwa bufor o jeden bajt. IO8 nie ma limitu czasu między bajtami. SP odrzuca połówkę ramki po 1000 ms. DFM wymaga `AA`, po którym idzie bajt ≠ `AA`. **Prawdziwe ramki mają przerwy w środku**: odpowiedzi ściemniaczy z przerwami 0,65–2,2 ms, ramka STATUS mastera przerwana na około 12 ms podczas wysyłania konfiguracji, cztery ramki STATUS przerwane na około 175–190 ms po pierwszych 2–3 bajtach. Moduły odpowiedziały na wszystkie normalnie. CLU też nie ma limitu między bajtami: czyści bufor parsera tylko na początku okna odbioru, a kolejki sterownika UART nie czyści | synchronizacja tylko z kodu; przerwy potwierdzone pomiarem |
| L12 | Opóźnienie odpowiedzi oryginałów | Ramka jest analizowana i odpowiedź wysyłana **w przerwaniu UART**. Odpowiedź zaczyna się 0,30–0,43 ms po bajcie XOR żądania, u ściemniaczy do 4,86 ms. Typy, które zaczynają odpowiedź przed 0,35 ms (SP, panele dotykowe, MINI, LED_RGBW_FM), tracą pierwsze 1–4 bajty w około 3 na 100 000 odpowiedzi i CLU powtarza wtedy odpytanie. Typy zaczynające po 0,30–0,43 ms i ściemniacze nie straciły żadnej odpowiedzi przez 27,8 h | potwierdzone pomiarem (F-109); przyczyna utraty bajtów to hipoteza |
| L13 | Limit czasu mastera, powtórzenia, odłączenie | 20 ms od końca żądania. Brak odpowiedzi → ta sama ramka ponownie po 21 ms, kolejne powtórzenia co 33 ms, najwyżej 3, potem następny adres. Uszkodzona odpowiedź jest powtarzana tak samo. Powtórzenie jest dokładną kopią ostatniej ramki dowolnego rodzaju. Po czwartym pustym oknie jednej transakcji moduł jest odłączany. Pełny opis w rozdz. 2.2. Po przerwie w pracy CLU pierwsze powtórzenie przyszło 1,11–1,13 s po żądaniu | powtórzenia potwierdzone pomiarem (F-110); odłączenie z kodu, w pomiarach nie wystąpiło |
| L14 | Cykl odpytywania | STATUS po kolei do adresów 1 → 24, jedno żądanie naraz. Przy 24 modułach każdy adres co 131 ms. Następny STATUS 3–7 ms po odpowiedzi, przerwa 15,3–15,9 ms po adresie 24. W pracy ustalonej nie ma FORCE_GET_STATUS, PING ani rozgłoszeń. FORCE_GET_STATUS (0x0B) wysyła tylko polecenie konsoli telnet, PING (0x01) nie wysyła nic | potwierdzone pomiarem (F-109) |
| L15 | Kolizje | Żadna strona nie obsługuje kolizji. Odpowiedzi na SEEK są rozłożone losowym opóźnieniem. **Rozgłoszenia, na które odpowiada każdy moduł, kolidują z założenia.** FORCEASK `AA FF 2A 7F` potwierdzają ACK-iem IO8 i DFM, SP nie odpowiada. CLU 5.15.24 wysyła FORCEASK przy każdym starcie skonfigurowanego CLU i powtarza co 20 ms do pierwszego czystego ACK (zderzone ACK-i nie przechodzą XOR, więc okno się nie kończy). SETLOCADDR jest rozgłoszeniem (`AA FF 02 SN …`), ale odpowiada tylko moduł o tym numerze seryjnym | potwierdzone |
| L16 | Błędy linii | Moduły ich nie obsługują. Ramka z błędem ramki po prostu nie przechodzi XOR | tylko z kodu |

**Wymagania wobec łącza w openClu:**

- **R-L1.** 115200 8N1 (prędkość jest ustawieniem, A-121). UART ESP32 w trybie `UART_MODE_RS485_HALF_DUPLEX`,
  z RTS jako DE na płytkach z pinem DE, bez wykrywania kolizji. Płytki z automatycznym kierunkiem nie potrzebują
  DE (Touch-LCD-4.3).
  - W tym trybie zwolnienie RTS (DE) po ostatnim bicie stopu wykonuje przerwanie UART: sterownik ESP-IDF
    podnosi RTS przy zapisie do FIFO nadajnika i opuszcza go w przerwaniu `TX_DONE`, gdy nadajnik jest bezczynny.
    To zachowanie lepsze niż w DFM i w granicach jednego znaku względem IO8 (A-112).
  - DE jest więc bezpieczne tylko wtedy, gdy to przerwanie działa (rozdz. 5.4, ryzyko 1).
- **R-L2.** Parser bajtowy z tabelą długości udawanego typu modułu (L10). Rekordy są ramkowane bajtem 3.
  Ponowna synchronizacja jak w udawanym module. Tabela i reguła są osobne dla SP i dla modułów TF-Bus 2.0.
  - **Ramka kończy się długością z nagłówka i sumą XOR, nigdy przerwą.** Żaden limit czasu między bajtami nie
    kończy ani nie odrzuca ramki. Przerwa w środku ramki jest tolerowana bez własnego limitu czasu (CLU robił
    przerwy do około 190 ms). Połówkę ramki odrzuca tylko ponowna synchronizacja (zły XOR, nowe `AA`, które nie
    może kontynuować ramki) albo limit udawanego typu (SP 1000 ms, IO8 i DFM bez limitu).
- **R-L3.** Odpowiedź **dokładnie taka, jak daje udawany typ**: każde obsługiwane żądanie na własny adres albo
  na 0xFF dostaje odpowiedź oryginału (FORCEASK w rozgłoszeniu → ACK w IO8 i MINI, nic w SP; RESET w rozgłoszeniu
  → nic).
  - Ramki bez żądania to tylko opóźniona odpowiedź na SEEK i rozgłoszenia DL.
  - **Najwyżej jedna odpowiedź na jedną ramkę żądania.** CLU bierze pierwszą poprawną ramkę `AA 00 …` w oknie
    za odpowiedź adresowanego modułu, bez sprawdzania nadawcy. Późniejsze bajty zostają w kolejce UART i następne
    okno odczyta je jako odpowiedź na następne żądanie, czyli innego modułu. Druga odpowiedź na jedno żądanie
    przesuwa więc odpowiedzi na magistrali o jedną transakcję. CLU wysyła do IO8 i MINI tylko ramki 0xF0 z jednym
    rekordem (rozdz. 3.5), więc odpowiedzi „na każdy rekord” oryginalnych modułów zawsze są jedną odpowiedzią.
  - Powtórzone żądanie (dokładna kopia, rozdz. 2.2) dostaje odpowiedź i jest stosowane ponownie. Nie ma numeru
    sekwencji i oryginały też stosują je ponownie (np. powtórzony BLINK z trybem 2 przełącza jeszcze raz).
    Powtórzenie nie jest związane z rytmem 21/33 ms.
  - Spodziewana kolizja FORCEASK jest liczona na stronie Przegląd (`broadcast_replies`) i nie jest błędem.
  - Najwyżej 32 B na ramkę. Strażnik nadawania opuszcza DE i zatrzymuje moduł, gdy nadawanie trwa dłużej niż
    32 znaki plus 1 ms (A-119).
- **R-L4.** Początek odpowiedzi ≤ 2 ms po ostatnim bajcie żądania w 99,9 % przypadków i nigdy ≥ 15 ms
  (rozdz. 5.4).
  - **Twardy limit CLU:** cała odpowiedź razem z bajtem XOR musi dotrzeć w oknie 20 ms, które zaczyna się po
    zakończeniu nadawania żądania. Odpowiedź 32-bajtowa trwa 2,8 ms, więc musi się zacząć nie później niż po
    17 ms. Odpowiedź, która kończy się później, zostanie odczytana w następnym oknie jako odpowiedź na następne
    żądanie.
  - Początek wcześniejszy niż około 0,3 ms nie jest celem: oryginały odpowiadające tak szybko czasem tracą
    początek odpowiedzi (L12). Ścieżka przez zadanie (około 0,2–2 ms, A-122) nie jest gorsza od oryginałów.
  - Przerwy w odpowiedzi są dla CLU dopuszczalne, o ile odpowiedź kończy się w oknie. Strażnik nadawania i tak
    utrzymuje je krótkie.
- **R-L5.** Odebrane bajty są ignorowane od początku własnego nadawania do jego końca plus jeden znak, na
  każdej płytce (żadne echo własnej ramki F1 nie może trafić do modelu). Czekanie na koniec nadawania jest
  ograniczone czasem transmisji przy ustawionej prędkości, zaokrąglonym w górę do ms, plus 1 ms. Przekroczenie
  limitu zamyka transmisję i zwiększa licznik `tx_wait_timeouts`.
- **R-L6 (sprzęt).** DE musi być niskie od włączenia zasilania, zanim ruszy firmware. Na Waveshare RS485-CAN
  rezystor R22 podciąga DE do góry. Obraz, który nadaje, **nie może więc pracować na tej płytce na żywej
  magistrali, dopóki R22 nie zostanie zastąpiony rezystorem ściągającym do masy** (około 10 kΩ). Firmware jako
  pierwszy krok ustawia DE nisko i utrzymuje stan pinu przez `gpio_hold_en` także podczas restartów.

### 2.1 Płytki od strony magistrali

| Płytka | Złącze | Terminacja i polaryzacja | Izolacja | Zasilanie z magistrali 24 V |
|---|---|---|---|---|
| Waveshare RS485-CAN | J6: A, B, SGND | 120 Ω na H2 (domyślnie wyłączone); 4,7 kΩ polaryzacji na A (R27) i B (R24); 4,7 kΩ podciągające DE (R22) | jest | wejście 7–36 V, więc tak |
| Waveshare Touch-LCD-4.3 | HY2.0 2P: **tylko A i B, bez GND** | 120 Ω na zworce J1 | **brak** | **nie**: tylko USB-C 5 V albo ogniwo Li-ion, potrzebna przetwornica |

Szczegóły sprzętu: [HARDWARE.md](../HARDWARE.md).

- Węzeł w środku magistrali ma terminację **wyłączoną**. Dodatkowe rezystory polaryzujące obciążają magistralę.
- Płytka jest zasilana z 24 V magistrali (przez przetwornicę 24 → 5 V, gdy jest potrzebna), ze wspólną masą.
- Na Touch-LCD-4.3 masa dociera do płytki przez masę zasilania przetwornicy, bo złącze ma tylko A i B.
- Touch-LCD-4.3 nie jest izolowana. Gdy jest na magistrali, nie podłączaj jej USB do komputera zasilanego
  z sieci. Użyj komputera na baterii albo izolowanego adaptera USB.
- **Hipoteza:** nadajniki z automatycznym kierunkiem (Touch-LCD-4.3) aktywnie wysterowują tylko bity 0. Bity 1
  zależą od polaryzacji magistrali, a nie wiadomo, czy magistrala Grentona ją ma. Nie sprawdzono na płytce.

### 2.2 Transakcja CLU, powtórzenia, odłączenie i ponowne przyłączenie

Opis tego, co moduł widzi ze strony zadania TF-Bus w CLU. Przebieg odczytano w kodzie 5.13.02, stałe są takie
same w 5.15.24.

Różnice w 5.15.x: zadanie jest tworzone raz i przełączane komunikatami trybu; polecenie telnet `forceAsk`
wysyła FORCE_GET_STATUS 0x0B; istnieje nowy rekord statusu 0x1A (wartość 8-bajtowa), którego żaden z trzech
opisanych typów nie wysyła.

**Pętla zadania:** etap wysyłania; jeśli oczekiwana jest odpowiedź, etap odbioru i od razu następny etap
wysyłania; jeśli nic nie wysłano, 10 ms przerwy. Jedno żądanie naraz.

**Okno odbioru:**

| Element | Reguła |
|---|---|
| Początek | bufor parsera wyczyszczony, kolejka UART zachowana (L11) |
| Pętla | 1 ms czekania, odczyt wszystkich bajtów, analiza |
| Koniec, żądanie inne niż SEEK | po pierwszej poprawnej ramce (`AA 00`, reguła długości, XOR) albo po 20 krokach pętli |
| Koniec, SEEK | po 1015 krokach; każda poprawna ramka jest traktowana jako odpowiedź na SEEK |
| Sprawdzenie nadawcy | brak: każda poprawna ramka kończy oczekiwanie i trafia do obsługi adresowanego modułu |
| Zły XOR | komunikat „TFBus: Wrong checksum”, okno trwa dalej (późniejsza poprawna ramka może je zakończyć) |

**Obsługa odpowiedzi:**

| Odpowiedź | Działanie CLU |
|---|---|
| dowolna, żądanie inne niż SEEK | moduł oznaczony jako komunikujący się |
| NACK `AA 00 00 AA` | wpis w dzienniku, bez powtórzenia; po 1WIRE_DISC: 20 ms przerwy i licznik błędów +1 |
| na STATUS (0x04, także 0x1E, 0x21) | jeśli bajt danych 0 = 0xFF **i** bajty 1..4 = numer seryjny modułu → moduł uznany za będący w bootloaderze, ramka odrzucona; w przeciwnym razie, gdy ustawiona jest flaga ponownego połączenia: jednorazowo `D_EV_RECONNECTED`; potem, jeśli to nie ACK, rekordy trafiają do obiektów |
| na SETLOCADDR | rozdz. 3.2, krok 3 |
| na GET_VER 0xF9 | wersja z bajtów danych 0..2; bajt 3 = hwVer tylko gdy ramka ma ≥ 8 B, inaczej hwVer 1 |
| na żądanie 0xFF (bootloader) | bajty danych 0..3 = numer seryjny → moduł w bootloaderze |

**Limit czasu i powtórzenia** (przy następnym etapie wysyłania po oknie bez poprawnej ramki):

1. Licznik błędów < 3: licznik +1 i ponowne wysłanie ostatniej ramki, bajt w bajt. Wyjątek: moduł uznany za
   będący w bootloaderze nie dostaje powtórzeń przez pierwsze 10 s pracy CLU.
2. Licznik błędów ≥ 3: stan „odłączony”, bez powtórzenia. Jeśli moduł miał adres, CLU go odłącza.

Jedna transakcja to więc żądanie i do 3 powtórzeń; czwarte puste okno odłącza moduł. Licznik błędów jest
zerowany przy budowaniu następnego STATUS dla tego modułu, więc nigdy nie obejmuje dwóch transakcji. W pomiarach
(5.15.24): pierwsze powtórzenie po 21 ms, kolejne co 33 ms, najwyżej 3 powtórzenia, żadnego odłączenia przez
20,9 h i 27,8 h. Ściemniacze odpowiedziały dopiero na trzecie powtórzenie 131 razy w 9,6 h, ale czwartego
pustego okna nie było.

**Odłączenie:** CLU kasuje adres lokalny i znacznik pierwszej odpowiedzi. Zdarzenie `D_EV_DISCONNECTED`
(zdarzenie modułu OnDisconnect) pojawia się tylko w trybie normalnym z uruchomionym Lua. Czujniki 1-Wire huba
dostają stan 3 „hub niedostępny”. Żadna ramka nie jest wysyłana.

**Odpytywanie i ponowne przyłączenie:**

| Stan modułu | Ramka |
|---|---|
| ma adres | STATUS `AA idx 04 XOR` |
| bez adresu (po odłączeniu albo każdy moduł z zapisanej listy przy starcie skonfigurowanego CLU) | SETLOCADDR `AA FF 02 SN idx XOR` ze starym numerem seryjnym i indeksem, **gdy** CLU pracuje krócej niż 60 000 ms **albo** licznik błędów < 5 **albo** minęło 3000 ms od ostatniej próby; każda próba zwiększa licznik błędów; w przeciwnym razie w tej rundzie nie ma ramki dla tego modułu |

- Po odłączeniu licznik błędów wynosi 3: dwie następne rundy wysyłają SETLOCADDR (licznik 4, 5), potem jedna
  próba co 3 s. Przez pierwsze 60 s pracy CLU próba jest w każdej rundzie. SETLOCADDR bez odpowiedzi nie jest
  powtarzany, gdy licznik błędów ≥ 3.
- Ponowne przyłączenie: ACK (albo rekord MODULE_HUB) na ten SETLOCADDR ustawia adres i, poza wykrywaniem, flagę
  ponownego połączenia. Następna odpowiedź na STATUS wywołuje `D_EV_RECONNECTED`: zdarzenie modułu OnConnect,
  a potem `D_EV_RECONNECTED` do każdego elementu modułu, od indeksu 528 do 0. Elementy wysyłają ponownie swoje
  ustawienia (DIN: Inertion; przyciski SmartPanelu: tryb, LED, teksty, ikony). Pierwsza odpowiedź na STATUS po
  (ponownym) połączeniu jest pierwszą aktualizacją: klawisze SmartPanelu nie wywołują z niej zdarzeń kliknięcia.
- Start skonfigurowanego CLU (F-116) to dokładnie ta ścieżka: SETLOCADDR dla każdego modułu z zapisanej listy,
  runda STATUS, a potem konfiguracja. **Hipoteza:** z dwóch przebiegów konfiguracji SmartPanelu ten w odwrotnej
  kolejności klawiszy to pętla elementów 528 → 0.

**Kolejkowanie poleceń:** polecenia pochodzą z kolejki komunikatów, jedna ramka na przebieg. W kodzie 5.13.02
pełna runda STATUS jest wymuszana co najmniej co 500 ms i polecenia wtedy czekają. W pomiarach (5.15.24)
polecenie idzie po bieżącej transakcji STATUS, a odpytywanie przechodzi do następnego adresu.

**Żądania, których CLU w normalnej pracy nie wysyła:** FORCE_GET_STATUS 0x0B (tylko z polecenia telnet) i PING
0x01 (brak nadawcy). Moduł odpowiada na oba tak jak jego typ (rozdz. 4), ale żadne zachowanie CLU od nich nie
zależy.

## 3. Warstwa sieciowa

### 3.1 Tożsamość

| Pole | Rozmiar | IO_MODULE_DIN_8 | DIGITAL_INPUT_MINI_FM | SMART_PANEL_FM_4 |
|---|---|---|---|---|
| SN | u32 LE | wartość fabryczna | wartość fabryczna | wartość fabryczna |
| hwType | u8 | 0x1E | 0x37 | 0x03 |
| fwType | u8 | 0x02 | 0x02 | 0x03 |
| fwApiVer | u8 | 0x02 | 0x01 | 0x07 (panele 6.1.8 w instalacji: 6) |
| Odpowiedź na GET_VER 0xF9 | – | `AA 00 04 02 00 02 XOR` (2.0.2, bez hwVer) | forma DFM `AA 00 05 maj min fix hwVer XOR`; dla MINI z instalacji `01 01 0A 02` (1.1.10, hwVer 2; hipoteza) | `AA 00 04 07 00 06 XOR` (7.0.6) |

- **Reguła dopasowania w OM:** OM przyjmuje moduł tylko przy dokładnej zgodności `hwType` oraz
  `fwType/fwApiVer` ze swoim plikiem XML. CLU zapisuje te trzy bajty z odpowiedzi na SEEK w config.txt.
- **Numer seryjny** jest ustawieniem (rozdz. 5.5). Musi być unikalny na magistrali i nie może być równy numerowi
  prawdziwego modułu. Dwa moduły z tym samym numerem odpowiadają oba na SETLOCADDR i psują sobie odpowiedzi.
- Obraz TF-Bus zgłasza SmartPanel jako 7.0.6 / fwApiVer 7 (OM ma `fv07_03`), żeby tożsamość zgadzała się
  z zachowaniem. Obraz pełny zgłasza swój symulowany SmartPanel inaczej ([odstepstwa.md](odstepstwa.md)).

### 3.2 Wykrywanie i nadawanie adresu

1. CLU wysyła `AA FF 07 52` (RESET w rozgłoszeniu). Każdy moduł resetuje się **bez odpowiedzi**. W openClu jest
   to reset protokołu (rozdz. 3.7), nie reset układu.
2. Po 230 ms CLU wysyła `AA FF 08 5D` (SEEK) i zbiera ramki przez 1016 ms (potwierdzone pomiarem, F-117).
   - Odpowiada tylko moduł **bez adresu**: `AA 00 08 SN0..SN3 hwType fwType fwApiVer XOR`.
   - Odpowiedź przychodzi po pseudolosowym opóźnieniu:

     | Moduł | Reguła opóźnienia | Zakres |
     |---|---|---|
     | IO8 | szczelina = (takt + SN0) mod 80 + SN[i] mod 20, +1 gdy szczelina mod 10 = 0; opóźnienie = szczelina × 10 ms; i zmienia się 1, 2, 3, 0 przy kolejnych SEEK | 10–980 ms, nigdy wielokrotność 100 |
     | SmartPanel | ta sama formuła, ale **zawsze bajt 1 numeru seryjnego** | 10–980 ms |
     | DFM | (SN0 mod 80) + (SN[i] mod 20) ms; i zmienia się 1, 2, 3, 0 | 0–98 ms |

3. Dla każdego zebranego numeru seryjnego CLU rozgłasza SETLOCADDR `AA FF 02 SN0..SN3 idx XOR`. Reaguje tylko
   moduł o tym numerze.

   | Moduł | idx 0 albo 0xFF | Poprawny idx |
   |---|---|---|
   | IO8 | NACK | adres przyjęty, ACK |
   | DFM | NACK | adres przyjęty, rekord huba `AA 00 0A 01 0C 05 00 SN0..SN3 01 XOR` (13 B: L = 0x0A, liczba 1, typ 0x0C MODULE_HUB, byte_nr 5, bit_nr 0, SN, 01) |
   | SmartPanel | **ACK**, adres bez zmiany (nigdy nie daje NACK) | adres przyjęty, ACK |

   **Jak CLU ocenia odpowiedź na SETLOCADDR:**

   | Odpowiedź | CLU |
   |---|---|
   | ACK | adres przyjęty |
   | dane, pierwszy rekord typu 0x0C | dane rekordu `SN0..SN3 hub_id`: SN równy numerowi modułu → moduł jest hubem (wykrywanie 1-Wire tylko dla `hub_id` 1); SN inny → komunikat „Hub_sn is wrong”, **adres mimo to przyjęty**, bez huba |
   | dane, pierwszy rekord innego typu | komunikat „OneWireHUB is not recognized”, **adres nieprzyjęty** |
   | NACK | adres nieprzyjęty |
   | brak w 20 ms | adres nieprzyjęty |

   - Podczas wykrywania moduł, który po oknie nadal nie ma adresu, dostaje SETLOCADDR ponownie, do 3 okien.
     Potem jest pomijany w tym wykrywaniu. CLU obsługuje jeden moduł na przebieg, w kolejności miejsc na liście.
   - Poza wykrywaniem przyjęty SETLOCADDR ustawia też flagę ponownego połączenia (rozdz. 2.2).
4. **Rundy SEEK.** Pierwszy SEEK poprzedza RESET i 230 ms. Każda następna runda to sam SEEK, wysyłany po
   zaadresowaniu wszystkich zebranych modułów. Wykrywanie kończy runda, w której oknie 1015 ms nie przyszedł
   **żaden bajt** (liczą się też śmieci). Okno z odpowiedziami albo śmieciami po kolizji prowadzi do następnej
   rundy. Najwyżej 17 ramek SEEK. W pomiarze były 3 rundy: druga zebrała 3 moduły utracone w kolizjach, trzecia
   nie usłyszała nic. Potem 1WIRE_DISC, GET_VER × 24 i odpytywanie.

   Po wykryciu:
   - GET_VER (0xF9) jest wysyłany raz do każdego włączonego modułu TF-Bus 2.0 i do SmartPaneli z fwApiVer 5..8;
   - w kodzie 5.13.02 FORCEASK `AA FF 2A 7F` jest rozgłaszany raz (spodziewana kolizja, L15); w pomiarze 5.15.24
     po wykrywaniu z OM nie było FORCEASK;
   - potem STATUS `AA idx 04 XOR` po kolei.
5. **Ponowne przyłączenie** (rozdz. 2.2): odłączenie następuje po czwartym pustym oknie jednej transakcji. CLU
   wysyła potem SETLOCADDR ze starym numerem i indeksem: w dwóch następnych rundach, a dalej co 3000 ms
   (w pierwszych 60 s pracy CLU w każdej rundzie). Moduł, który stracił adres, wraca więc bez nowego SEEK,
   najpóźniej 3,2 s po tym, jak znów może odpowiadać. Po następnej odpowiedzi na STATUS przychodzi
   `D_EV_RECONNECTED` i obiekty CLU wysyłają ponownie ustawienia (rozdz. 3.6).

**Restart CLU (potwierdzone pomiarem, F-116):** odpytywanie ustaje; RESET `AA FF 07 52` → 4,06 s ciszy →
FORCEASK `AA FF 2A 7F` (każdy moduł odpowiada ACK naraz; powtarzane co 20 ms do pierwszego czystego ACK) →
SETLOCADDR po jednym na moduł (24 ramki co 7–15 ms) z zapisanej listy CLU w kolejności adresów, **bez SEEK** →
jedna runda STATUS → 1WIRE_DISC dla każdego huba → konfiguracja każdego modułu (rekordy 0xF0, jeden ACK na
ramkę) → GET_VER → konfiguracja SmartPaneli dwa razy → odpytywanie co 131 ms, 11,1–11,4 s po RESET. Adres na
magistrali jest równy miejscu modułu na liście CLU (F-115), więc moduł dostaje ten sam adres przy każdym
starcie. Moduł musi nasłuchiwać najpóźniej 4 s po RESET.

- Ramki SETLOCADDR to zwykłe odpytywanie modułów bez adresu z zapisanej listy, nie wykrywanie. Każdy przyjęty
  ustawia flagę ponownego połączenia, następna odpowiedź na STATUS wywołuje `D_EV_RECONNECTED`, a obiekty
  wysyłają ustawienia. To jest krok „konfiguracja każdego modułu”. **Hipoteza:** 4,06 s ciszy to start CLU przed
  uruchomieniem zadania TF-Bus.
- Wniosek dla modułu: po RESET musi odpowiedzieć ACK na FORCEASK (IO8, MINI) albo milczeć (SP), przyjąć
  SETLOCADDR ze swoim numerem bez wcześniejszego SEEK, a potem przyjąć całą konfigurację, z jedną odpowiedzią na
  ramkę.

CLU odpytuje tylko moduły, które są na magistrali **i** zostały utworzone przez `om.lua` (F-91). Wykryty moduł
trzeba więc dodać do projektu w OM i wysłać projekt do CLU.

### 3.3 Podtrzymanie, cykl odpytywania i kontakt z CLU

- **Okres odpytywania (potwierdzone pomiarem, F-109):** STATUS po kolei do adresów 1 → 24, jedno żądanie naraz.
  Przy 24 modułach każdy adres co 131 ms (średnia 131,4 ms z 27,8 h). Powtórzenia po 21 ms, potem co 33 ms,
  najwyżej 3.
- **Raportowanie:** w obrazie TF-Bus openClu zgłasza swój stan tylko wtedy, gdy odpytuje go prawdziwe CLU
  (odpowiedź na STATUS), dokładnie tak jak prawdziwy moduł.
- **Kontakt z CLU** (wejście dla zegarów trybu DL i stanu NO CLU):

  | Moduł | Co liczy się jako kontakt |
  |---|---|
  | IO8 | wysłana odpowiedź na STATUS albo FORCE_GET_STATUS, SEEK, własny SETLOCADDR |
  | DFM | każda poprawna ramka oprócz 0xF1, do kogokolwiek |
  | SP | 0x01, własny SETLOCADDR, 0x04, 0x08 adresowane do niego |

- **Utrata adresu:**

  | Moduł | Zachowanie |
  |---|---|
  | IO8 | porzuca adres ponad 10 000 ms po ostatniej obsłużonej ramce (własnej albo rozgłoszonej, razem z F1) i znów odpowiada na SEEK |
  | DFM | nigdy nie porzuca |
  | SP | restartuje się, gdy CLU wraca po stanie NO CLU (rozdz. 4.1.6) |

### 3.4 Zdarzenia (moduł → CLU)

- **Nie ma zdarzeń bez żądania.** Zmiany podróżują tylko w odpowiedzi na STATUS (0x04) albo FORCE_GET_STATUS
  (0x0B). Potwierdzone w kodzie wszystkich trzech modułów.
- CLU wyznacza OnClick, OnShortPress, OnLongPress i OnHold z czasu trwania poziomów.
- Moduł nie potrzebuje więc pomiaru czasu kliknięć. Potrzebuje tylko **zatrzasku zmian** swojego typu, żeby
  nie zgubić zbocza między dwoma odpytaniami (rozdz. 4.2 i 4.3 różnią się tu).
- **Jak CLU czyta rekordy statusu TF-Bus 2.0** (reguły, które muszą spełniać odpowiedzi IO8 i MINI; takie same
  w 5.13.02 i 5.15.24):

  | Rekord | Kontrola i użycie w CLU |
  |---|---|
  | 0x00 DI | `byte_nr` bajtów skopiowanych jako maska; zdarzenie dla wejścia, gdy bit różni się od ostatniego raportu, więc rekord jest maską **poziomów**, nie zmian |
  | 0x01 DO | `byte_nr` musi być ≤ 1 (inaczej „Unsupported mask > 1 byte”, rekord pominięty); zdarzenie dla wyjścia, gdy bit się różni |
  | 0x02 ANALOG_IN (zasilanie) | `bit_nr` musi być ≥ 8 (inaczej rekord pominięty); `bit_nr` niebędący wielokrotnością 8 i więcej niż 8 kanałów są **tylko odnotowane w dzienniku, rekord jest użyty**; kanały = 8·byte_nr / bit_nr; ostatni kanał jest też napięciem modułu. IO8 i MINI: `02 02 10 lo hi` |
  | 0x0B wartość 1-Wire | **`byte_nr` musi być 3**, inaczej CLU się zatrzymuje (pętla po nieudanej asercji): `idx`, int16 LE w 0,1 °C; nieznany idx → pominięty; pierwsza wartość czujnika wysyła też do Lua jego numer ROM |
  | 0x0D stan | **`byte_nr` musi być 2**, inaczej CLU się zatrzymuje: `idx`, stan → zdarzenie czujnika (rozdz. 4.3.2) |
  | inne typy | obsługiwane tylko dla typów elementów, do których należą; nieznane są pomijane |

  Błędny rekord 0x0B albo 0x0D zatrzymuje całe CLU (reset przez watchdog). Odpowiedź na STATUS nie może też
  zaczynać się bajtem danych 0xFF, po którym idzie własny numer seryjny (reguła bootloadera, rozdz. 2.2).
  Odpowiedzi rekordowe tak się nie zaczynają (bajt 0 to liczba rekordów ≤ 6). Blok statusu SmartPanelu
  w praktyce też nie: musiałyby zmienić się naraz klawisze 1..8 (bajt 0xFF), a bajty 1..4 być równe numerowi
  seryjnemu.

### 3.5 Polecenia (CLU → moduł)

- **Żądania zwykłe:** tabele w rozdz. 4.1.2 (SP), 4.2.2 (IO8) i 4.3.2 (MINI).
- **Rekordy TF-Bus 2.0:** `AA addr F0 dataCount cnt {typ byte_nr bit_nr dane}… XOR`.
  - Każdy typ rekordu ma swoją obsługę.
  - IO8 i DFM odpowiadają ACK albo NACK **na każdy rekord**, więc n rekordów daje n odpowiedzi. CLU wysyła do
    IO8, IO_MODULE_FM, ANALOG_IN_DIN i MINI tylko ramki z jednym rekordem, więc tam wychodzi jedna odpowiedź.
    Ramki wielorekordowe (rolety, LED) dostają jeden ACK na ramkę.
  - **Potwierdzone pomiarem (F-111):** CLU 5.15.24 wysyła każde polecenie do modułu i konfigurację startową jako
    ramki rekordowe 0xF0, z jednym ACK na ramkę także przy 2–4 rekordach. Parser openClu przyjmuje rekordy
    w ramkach 0xF0, a dla DFM także 0x10.
  - **Jeden rekord na ramkę dla obiektów IO8 i MINI:** każdy nadawca rekordów dla tych typów czyści bufor,
    dodaje jeden rekord i wysyła. Ramka: `dataCount` = 2 + 3 + byte_nr (bajty od `dataCount` do ostatniego
    bajtu rekordu), `cnt` = 1. CLU 5.13.02 używał identyfikatora żądania (0x11, 0x12, 0x13, 0x19) jako kodu
    ramki dla poleceń DOUT; 5.15.12 i 5.15.24 wysyłają 0xF0.
  - **Rekordy tak, jak zapisuje je CLU** (rekord = `typ byte_nr bit_nr dane`; pełna ramka
    `AA idx F0 dc 01 <rekord> XOR`):

    | Typ | Bajty rekordu | Źródło w CLU |
    |---|---|---|
    | 0x04 SET_INERTIA | `04 03 00 00 ch v`, v = (uint8)(Inertion / 10), obcięte do 8 bitów | DIN Inertion, wysyłane ponownie po ponownym połączeniu |
    | 0x08 / 0x09 SET_OUT_ON / OFF | `08 01 01 m` / `09 01 01 m`, m = 1 << kanał | DOUT Value, Switch, SwitchOn, SwitchOff bez czasu |
    | 0x0A BLINK | `0A 05 01 m t0 t1 t2 tryb` (rozdz. 4.2.2) | DOUT Switch(t), SwitchOff(t) |
    | 0x0B SET_VOLTAGE_TYPE | `0B 02 00 ch typ` | DOUT VoltageType |
    | 0x0F SET_SM_GROUP | `0F 04 00 ch rodzaj g_lo g_hi`, rodzaj 0 = wejście (DIN), 1 = wyjście (DOUT) | DistributedLogicGroup |
    | 0x10 SET_FREQUENCY | `10 01 00 hz`, tylko gdy ≠ 50, raz na moduł | ustawienia napięcia modułu |
    | 0x11 SET_VOLTAGE_VALUE | `11 02 00 ch wolty`, tylko gdy ≠ 0 i ≠ 230 | wartość napięcia DOUT |

    `byte_nr` rekordów 0x10 i 0x11 (1 i 2 B) to hipoteza.

### 3.6 Odczyt i zapis cech, pobieranie konfiguracji

- **Cech nie czyta się przez magistralę.** Każda cecha z OM (Value, Inertion, HoldDelay, …) żyje w obiekcie CLU.
  Moduł dostaje tylko ustawienia, których potrzebuje:
  - Inertion (rekord 0x04),
  - grupę DL (0x0F),
  - częstotliwość sieci (0x10),
  - typ i wartość napięcia (0x0B, 0x11),
  - dla SP: 0x16, 0x17, 0x18, 0x30, 0x31.
- CLU wysyła je ponownie po `D_EV_RECONNECTED`: wejścia wysyłają Inertion (F-92), przyciski SmartPanelu tryb
  klawisza, tryb LED, teksty i ikony.
- **Nic, co konfiguruje CLU, nie musi więc przetrwać resetu**, z wyjątkiem grup DL (flash) i, dla SP, kopii
  konfiguracji przycisków i stron we flashu (rozdz. 4.1.6). Dla modułów TF-Bus 2.0 jest to potwierdzone kodem
  IO8 i DFM, dla SP znane tylko z kodu.

### 3.7 Błędy i reset

| Zdarzenie | Oryginał | Obraz TF-Bus |
|---|---|---|
| RESET 0x07 (własny albo rozgłoszony) | natychmiastowy reset procesora, bez odpowiedzi, adres 0xFF | reset protokołu do dokładnego stanu typu po włączeniu: adres 0xFF, zatrzaski wyczyszczone, ustawienia trzymane w RAM domyślne, w SP blok A oczekujący (rozdz. 4.1.3). Układ się nie restartuje, więc Wi-Fi zostaje (A-113) |
| Zły XOR, nieznany kod | ciche odrzucenie (bufor wyczyszczony) | tak samo |
| Nieznany typ rekordu | pominięty po cichu (IO8) albo bez odpowiedzi (DFM) | jak dany typ modułu |
| Awaria procesora | reset (IO8, DFM) | nadzór zadań restartuje ESP; adres jest tracony jak przy zaniku zasilania modułu |
| Watchdog | brak w każdym module | jest watchdog nadzoru zadań; restart odpowiada zanikowi zasilania modułu |

**Powrót po restarcie:** po każdym restarcie ESP moduł nie ma adresu. CLU odłącza go po czwartym pustym oknie
i adresuje ponownie przez zwykłe odpytywanie (rozdz. 3.2, krok 5), nie przez SEEK: w ciągu około 3,2 s od
chwili, gdy moduł znów nasłuchuje, jeśli CLU pracuje dłużej niż 60 s, a wcześniej w następnej rundzie. Dlatego:

- UART i model nasłuchują, zanim nadejdzie ten SETLOCADDR: cel ≤ 1 s od resetu (hipoteza, nie zmierzono),
- DE jest niskie, a odbiór ignorowany od pierwszej instrukcji `setup()` (R-L6).

CLU widzi `D_EV_DISCONNECTED` i `D_EV_RECONNECTED`, tak jak przy prawdziwym module, który stracił zasilanie.

### 3.8 Aktualizacja firmware przez magistralę

- **Oryginały:** IO8 i DFM obsługują `0xFD hwType fwType hwVer`. Przy zgodności ustawiają znacznik we flashu,
  resetują się i nie odpowiadają. Dalej bootloader używa kodów FA, FB, FC, FE. Tego protokołu **nie ma**
  w obrazach aplikacji.
- **CLU:** polecenie `update` z portu 24 albo z OM używa pliku `TFBUS_UPDATE.FW` (F-105).
- **SmartPanel** aktualizuje się z karty SD, nie przez magistralę.
- **Obraz TF-Bus:** poza zakresem. Firmware aktualizuje się przez OTA po Wi-Fi. Na 0xFD openClu milczy jak
  oryginał, ale nie wchodzi w tryb bootloadera. Kody FA–FE są ramkowane i ignorowane, jak w aplikacji oryginału.
  Skutek: aktualizacja „tego modułu” uruchomiona z CLU nie udaje się na etapie bootloadera, CLU czeka, a potem
  odłącza moduł. To odstępstwo **I-33** (obrazy Grentona są na inny sprzęt).

## 4. Typy modułów

### 4.1 SMART_PANEL_FM_4 (7.0.6-2345)

#### 4.1.1 Model obiektów widziany przez CLU

Interfejs OM `fv07_03`: `PANEL_BUTTON` ×16, `PANEL`, `PANEL_PAGE` ×4, `PANELSENSLIGHT`, `PANELSENSTEMP`.
Tabele cech i metod są w `lib/clu/clu_xml_tables/src/module_SMART_PANEL_FM_4_fv07_03.h`.

CLU wykonuje wszystkie zdarzenia i wywołania Lua strony termostatu (`OBJ:get(n)`, `set(n, v/10)`,
`execute(n)`, także zdalne `CLUx->OBJ`). Moduł tylko raportuje i rysuje.

#### 4.1.2 Obsługiwane żądania

| Kod | n | Odpowiedź | Uwagi |
|---|---|---|---|
| 0x01 | 0 | ACK | kontakt |
| 0x02 | 5 | ACK zawsze, gdy zgadza się numer seryjny; adres przyjęty tylko gdy ∉ {0, FF}; **nigdy NACK** | kontakt |
| 0x03 | 8 | `AA 00 05 SN XOR`, gdy bajty 0..3 = SN | cel nieznany |
| 0x04 | 0 | blok statusu albo ACK (rozdz. 4.1.3) | kontakt |
| 0x05 | 0 | `AA 00 05 SN XOR` | |
| 0x06 | 0 | brak | |
| 0x07 | 0 | reset, brak | |
| 0x08 | 0 | opóźniona odpowiedź na SEEK, tylko bez adresu | kontakt |
| 0x11 / 0x12 | 1 | ACK | ustawienie i kasowanie bitów ogólnej maski wyjść; oryginał steruje bitami 5–7 rejestru przesuwnego. openClu zapisuje maskę, ale takich wyjść nie ma (I-35) |
| 0x16 | 4 | ACK / ACK 0 | czułość czujnika: temperatura (0) albo światło (1), czułość ×100 ms, próg u16 |
| 0x17 | 3 | ACK | tryb klawisza według maski: 0 chwilowy, 1 bistabilny, 2 zablokowany |
| 0x18 | 3 | ACK | LED klawisza według maski: 0 ShowOK, 1 ShowError, 2 zielony, 4 wyłączony, 0x10 czerwony |
| 0x30 | 22 | ACK | przycisk 0..15, identyfikator (0 IconA, 1 IconB, 2–5 ikony gestów, 10 Label), 20 B tekstu. Label 15 znaków, ikony 9 znaków + `.bmp` |
| 0x31 | 22 | ACK / ACK 0 | podpolecenia 0x00–0x1E. Podpolecenia rysowania swobodnego dają ACK 0, gdy 16-elementowa kolejka jest pełna albo strona nie jest stroną rysowania swobodnego |
| 0xF9 | 0 | `AA 00 04 07 00 06 XOR` | tożsamość (rozdz. 3.1) |
| 0x0B, 0x2A (także rozgłoszone), inne | – | **brak odpowiedzi** | |

#### 4.1.3 Odpowiedź na STATUS

Są trzy oczekujące bloki po 13 B. Na jedno odpytanie wychodzi jeden, w kolejności C > B > A, jako
`AA 00 0E <13 B> XOR` (17 B). Gdy nic nie czeka, odpowiedzią jest ACK. Bity 7..5 bajtu 10 niosą typ bloku.

| Blok | Typ | Zawartość |
|---|---|---|
| A | 0 | maska zmienionych klawiszy (LE16), wartości klawiszy (LE16), temperatura w 0,1 °C (≥ 0, z Calibration), światło w 0,1 %, 2 B o nieznanym znaczeniu (wysyłane 0), flagi zbliżenia i gestów UP/DOWN/LEFT/RIGHT, ProximityValue. Maska, wartości i bity gestów są kasowane po wysłaniu, czujniki zostają |
| B | 1 / 2 / 5 | pokazana strona / żądanie OnDraw / kliknięcie trybu termostatu: strona, poprzednia strona albo obiekt |
| C | 3 | żądanie obiektu termostatu: obiekt, indeks, kod, wartość u32. Nowy blok C jest odrzucany, gdy poprzedni czeka |
| C | 4 | ekran włączony (1) albo wyłączony (0) |

- Wartości klawiszy to tylko 0 i 1. Czas kliknięć mierzy CLU.
- **Po włączeniu blok A już czeka.** Pierwszy STATUS po starcie zwraca więc blok A, nie ACK. Reset protokołu
  (rozdz. 3.7) odtwarza ten stan.

**Jak CLU używa odpowiedzi SmartPanelu:**

- SmartPanel (hwType 3, fwType 3) działa w CLU na ścieżce TF-Bus 1.0. Ścieżka 2.0 jest tylko dla hwType 9 albo
  dla fwType 2 z hwType ≥ 10.
- **Klawisze:** tylko z bloku typu 0. Klawisz z ustawionym bitem w masce zmian (bajty 0..1) dostaje swój bit
  wartości (bajty 2..3). Pierwsza odpowiedź po (ponownym) połączeniu jest pierwszą aktualizacją: zapisuje
  wartość bez zdarzeń kliknięcia. Klawisz bez bitu w masce nie jest ruszany, więc maska musi nieść każdą zmianę
  od ostatniej odpowiedzi.
- **Czujniki:** PANELSENSTEMP czyta bajty 4..5, PANELSENSLIGHT bajty 6..7 każdego bloku typu 0. Zmiany filtrują
  obiekty.
- **Bloki typu ≠ 0:** 1 – pokazana strona → zdarzenia zamknięcia i otwarcia strony; 2 – żądanie OnDraw dla
  strony z bajtu 0; 3 – żądanie obiektu dla elementu strony `bajt 2 − 1` (przekazywane jest 10 bajtów 0..9);
  4 – ekran włączony albo wyłączony (bajt 0); 5 – przycisk trybu termostatu (w 5.15.24 zdarzenie 7 dla strony
  `LE16 z bajtów 0..1 − 1`).
- **Odpowiedzi na żądanie obiektu:** rodzaj 1 (get) → po wywołaniu Lua `OBJ:get(cecha)` CLU wysyła PANEL_31
  z podpoleceniem 0x13, 10 bajtami żądania i wartością × 10 w bajtach 6..9 (dane
  `13 01 00 strona obiekt f_lo f_hi v0 v1 v2 v3 …`). Rodzaj 2 (set) i 3 (execute) nie dają odpowiedzi.
  Nieudane wywołanie Lua też nie.
- **Odczyt grupowy 0xFE:** CLU 5.15.12 i 5.15.24 odpowiadają na get z cechą 0xFE. CLU wykonuje 7 wewnętrznych
  odczytów i po zakończeniu wszystkich wysyła jedno PANEL_31 z podpoleceniem 0x13: dane
  `13 13 00 strona obiekt FE 00 07 v0 v1 … v6` (vi = LE16, wartość × 10). Kolejność wartości: Mode, State,
  CurrentTemp, TargetTemp, PointValue, ControlOutValue, ControlDirection. Gdy v5 i v6 są oba równe 10, CLU
  wysyła v5 = 20 (chłodzenie). CLU 5.13.02 nie ma tego przypadku: odpowiada wartością 0 bez znacznika 7 i panel
  od razu przechodzi na odczyty pojedyncze. Model modułu w openClu (`sp_therm.cpp`) czyta dokładnie układ
  5.15.24 (cecha w bajcie 5 danych, znacznik 7 w bajcie 7, wartości od bajtu 8), a każdą inną odpowiedź grupową
  traktuje jako nieudaną.
- **Ramki konfiguracji** (0x16, 0x17, 0x18, 0x30, 0x31) i GET_VER idą przez kolejkę komunikatów z czekaniem na
  odpowiedź. Brak odpowiedzi → do 3 powtórzeń, potem odłączenie (rozdz. 2.2). ACK 0 (NACK) → wpis w dzienniku,
  bez powtórzenia. Odpowiedź „kolejka pełna” przy rysowaniu swobodnym po prostu gubi to polecenie rysowania,
  tak jak w oryginale.
- **Ruch do SmartPanelu w czasie pracy:** po konfiguracji startowej CLU wysyła do paneli tylko STATUS, PANEL_31
  0x10 SetPageNr i PANEL_31 0x13 (odpowiedzi na bloki typu 3). W 27,8 h nie było PANEL_30, 0x16, 0x17, 0x18 ani
  innych podpoleceń 0x31. Widziane typy bloków: 0, 1, 3, 4; nigdy 2 ani 5.

#### 4.1.4 Czasy i wartości domyślne

- Oryginał odpowiada z przerwania. Odpowiedź na SEEK jest opóźniona o 10–980 ms (rozdz. 3.2).
- Cykl termostatu: odczyt grupowy 0xFE, czekanie 300 ms, następne odpytanie po 3000 ms, awaryjnie odczyty
  pojedyncze. Model używa `lib/smartpanel/smartpanel_page` (`therm_page`).
- Wartości domyślne ustawień 0x31:

  | Ustawienie | Domyślnie |
  |---|---|
  | ProximitySens | 8 |
  | ProximityTimeout | 5000 ms |
  | BuzzerValue | 1 |
  | GestureMode | 2 |
  | GestureSens | 2 |
  | PageDisplayMode | 1 |
  | ButtonsLEDMode | 1 |
  | PageControlMode | 1 |
  | GestureDisplayMode | 0 |

  Dla porównania: wartości, które CLU z instalacji wysłało jednemu z paneli przy starcie (ustawienia z OM, nie
  domyślne modułu): ProximitySens 5, ProximityTimeout 5000, BuzzerValue 1, GestureMode 3, GestureSens 2,
  SetPageNr 1, PageDisplayMode 0, ButtonsLEDMode 1, PageControlMode 1, GestureDisplayMode 1, Calibration 0.

- Stan po włączeniu: bez adresu, blok A oczekujący, ekran „czekam na konfigurację” do chwili, gdy wszystkie
  4 strony mają typ ≠ 4.

#### 4.1.5 NO CLU, logika rozproszona, pamięć trwała

- **Stan NO CLU:** po 5000 ms bez kontaktu panel wchodzi w stan NO CLU (sprawdzenie co 100 ms, więc po
  5001–5100 ms; czas kontaktu jest ustawiany przy starcie, więc NO CLU zaczyna się też 5 s po włączeniu bez
  kontaktu). Panel wtedy:
  - przywraca ustawienia domyślne,
  - wczytuje konfigurację przycisków i stron z kopii we flashu,
  - ustawia wszystkie klawisze jako chwilowe,
  - pokazuje migający przekreślony napis „CLU”.
- **Powrót CLU:** oryginalny panel **restartuje się** i znów czeka na konfigurację. Model w openClu robi zamiast
  tego reset protokołu do stanu po włączeniu (A-113).
  - Reset następuje w obsłudze żądania. Przy pierwszym kontakcie po NO CLU: PING nie dostaje ACK, STATUS nie
    dostaje odpowiedzi, własny SETLOCADDR dostaje ACK i potem następuje reset (adres znów FF), SEEK nie dostaje
    odpowiedzi.
- **Logika rozproszona:** tylko w stanie NO CLU, na stronie przycisków z obiektami mającymi grupy DL:
  - puszczenie przed 200 ms → wartość 2,
  - przytrzymanie → wartość 1 po 200 ms, potem 0 po puszczeniu,
  - grupa 1 → identyfikator 0xFF00 + ćwiartka,
  - grupa 0 → nic.
- **Kopia we flashu:** obraz **452 B** (na przycisk jeden napis 10-znakowy; na stronę typ, nazwa
  i 4 × {identyfikator obiektu, nazwa, grupa DL}; nazwy dłuższe niż 10 znaków jako 9 znaków + „..”). IconB,
  CustomIcons, ikony gestów i ustawienia PANEL nie są zapisywane. Kopia jest używana w stanie NO CLU i wtedy,
  gdy konfiguracja nie nadejdzie w 11 s od startu. W openClu jest to wpis NVS o tej samej zawartości
  (przestrzeń `tfbus`, klucz `sp_copy`), zapisywany tylko wtedy, gdy spakowany obraz różni się od zapisanego
  (A-118).

#### 4.1.6 Sprzęt

| Element | Oryginał | openClu na Waveshare Touch-LCD-4.3 |
|---|---|---|
| Ekran | OLED 128×64, 1 bit | LCD 800×480: obraz OLED rysowany w powiększeniu ×3 z wybraną skórką (A-117) |
| Klawisze | 4 pola pojemnościowe z dwukolorowymi LED | 4 pola dotykowe ekranu (ćwiartki); LED rysowane na ekranie |
| RS-485 | sterowanie DE z procesora | SP3485 na płytce, automatyczny kierunek, TX 15 / RX 16; tylko A i B, bez GND, bez izolacji, bez wejścia 24 V (rozdz. 2.1) |
| Temperatura i światło | czujnik temperatury, pomiar światła przez ADC | brak czujników: wartości z ustawień `tfbus_temp_c` i `tfbus_light` (A-116) |
| Gesty | czujnik podczerwieni | przesunięcia palcem w lewo i w prawo (A-127) |
| Brzęczyk | PWM 30–5700 Hz | brak (A-116) |

### 4.2 IO_MODULE_DIN_8 (2.0.2)

Rozdział opisuje protokół i zachowanie oryginalnego modułu. Modelu tego typu w openClu nie ma (rozdz. 9).

#### 4.2.1 Model obiektów

Interfejs OM `fv02_02`:

| Obiekt | Cechy | Metody | Zdarzenia |
|---|---|---|---|
| DIN ×8 | Value, Inertion (0–500 ms), HoldDelay, HoldInterval, StatisticState, Load, DistributedLogicGroup | – | OnValueChange, OnSwitchOn, OnSwitchOff, OnShortPress, OnLongPress, OnHold, OnClick |
| DOUT ×8 | Value, StatisticState, Load, DistributedLogicGroup | SetValue, Switch(t), SwitchOn(t), SwitchOff(t) | OnValueChange, OnSwitchOn, OnSwitchOff |
| PowerSupplyVoltage | Value, Value%, Sensitivity, MinValue, MaxValue | – | zdarzenia wartości i zakresu |

Wszystko poza filtrowaniem wejść, przełączaniem wyjść, BLINK, pomiarem napięcia i DL wykonuje CLU.

#### 4.2.2 Żądania

| Kod | Dane | Odpowiedź |
|---|---|---|
| 01 | – | ACK |
| 02 | SN, adres | ACK / NACK / cisza |
| 03 | – | w praktyce nigdy nie odpowiada |
| 04 | – | status, zawsze (nigdy sam ACK) |
| 05 | – | `AA 00 05 SN XOR` |
| 07 | – | reset, brak |
| 08 | – | opóźniona odpowiedź na SEEK `… 1E 02 02` |
| 0B | – | status z wymuszonym napięciem |
| 19 | – | ACK |
| 2A | – | tylko ACK, także na rozgłoszenie `AA FF 2A 7F` (L15) |
| F1 | grupa, zdarzenie | brak; stosowane tylko w trybie DL |
| F9 | – | 2.0.2 |
| FD | – | cisza (rozdz. 3.8) |

Typy rekordów (każdy rekord dostaje własny ACK albo NACK):

| Typ | Nazwa | Dane | Działanie |
|---|---|---|---|
| 04 | SET_INERTIA | `00 ch v` (v = Inertion/10) | N = ⌊v/5⌋ próbek co 5 ms; v = 0 → N = 2; **v 1–4 → wejście zablokowane na 1 (błąd oryginału, A-42)** |
| 08 / 09 | SET_OUT_ON / OFF | maska | zegary anulowane |
| 0A | BLINK | maska (CLU wysyła 1 << kanał; moduł używa tylko najniższego ustawionego bitu), czas LE24 w 10 ms (CLU wysyła `(t / 10) & 0xFFFFFF`, więc t 1–9 ms → 0), tryb 0 wyłącz / 1 włącz / ≥ 2 przełącz (DOUT wysyła 0 dla SwitchOff(t), 2 dla Switch(t), nigdy 1) | zastosuj od razu jak SET_OUT_ON/OFF; czas ≠ 0 → jedno przełączenie po czasie × 10 ms (maks. około 46,6 h); czas 0 → bez terminu (na stałe); nowe SET_OUT_ON/OFF albo BLINK na tym wyjściu anuluje albo zastępuje termin; obie zmiany w następnym rekordzie DOUT statusu. `SwitchOff(t)` kończy się stanem włączonym |
| 0B | SET_VOLTAGE_TYPE | ch, typ | ≠ 0 → zapis bezpośredni |
| 0F | SET_SM_GROUP | ch, rodzaj, grupa u16 | zapis do flasha 500 ms po ostatniej zmianie |
| 10 | SET_FREQUENCY | Hz | 50 / 60 |
| 11 | SET_VOLTAGE_VALUE | ch, wolty | ACK, ignorowane |

#### 4.2.3 Odpowiedź na STATUS

`AA 00 L cnt`, a po tym rekordy:

1. DIN `00 01 01 m`: maska zatrzaśnięta; pierwsza zmiana po odpowiedzi jest zatrzaskiwana, następne czekają.
2. DOUT `01 01 01 m`: maska zadana.
3. Napięcie `02 02 10 lo hi`: jednostka 10 mV; tylko przy zmianie albo zawsze dla 0x0B.

Długość: 13 B bez napięcia, 18 B z napięciem. Po resecie pierwsza odpowiedź pokazuje DIN = 0.

#### 4.2.4 Czasy i zachowanie

- **DIN:** próbkowanie co 5 ms. Zbocze narastające po N aktywnych próbkach, opadające przy pierwszej
  nieaktywnej.
- **DOUT:** synchronizacja z przejściem napięcia sieci przez zero, osobno dla każdej grupy 4 wyjść. Gdy przez
  100 ms nie ma zbocza przejścia przez zero, wyjścia są zapisywane bezpośrednio w każdym przebiegu.
- **Napięcie:** próbkowanie co około 101 ms.
- **Tryb DL:** zaczyna się po 5000 ms bez kontaktu. W trybie DL moduł dodatkowo:
  - przy przytrzymaniu ≥ 200 ms daje zdarzenie 1 po 200 ms, a potem 0 po puszczeniu; przy puszczeniu przed
    200 ms daje zdarzenie 2,
  - grupą 1 steruje własnym DOUT o tym samym numerze **tylko wtedy, gdy to DOUT też ma grupę 1**,
  - dla grupy ≥ 2 rozgłasza F1 i steruje własnymi DOUT tej grupy tylko dla 2 ≤ g < 0xFF00,
  - zdarzeniem 2 przełącza **osobny bajt stanu DL** wyjścia, nie rzeczywisty stan wyjścia (po poleceniach CLU
    mogą się różnić),
  - stosuje odebrane ramki F1 tylko wtedy, gdy sam jest w trybie DL, z tym samym zakresem grup,
  - odnawia zatrzask DIN co 11 ms, więc raportowana maska podąża za wejściami.
- **Utrata adresu:** ponad 10 000 ms bez obsłużonej ramki (ramki F1 innych modułów się liczą).
- **Po włączeniu:** wszystkie wyjścia wyłączone, Inertion N = 2, 50 Hz.

### 4.3 DIGITAL_INPUT_MINI_FM (1.1.10; zachowanie według DIGITAL_IN_FM 1.1.4)

Rozdział opisuje protokół i zachowanie oryginalnego modułu. Modelu tego typu w openClu nie ma (rozdz. 9).

#### 4.3.1 Model obiektów

| Obiekt | Zawartość |
|---|---|
| DIN ×2 | jak DIN w IO8 |
| PowerSupplyVoltage | jak w IO8 |
| Rola huba | jego numer seryjny jest polem `hub` obiektów `ONEW_SENSOR` (osobne obiekty OM, wiersze z hwType 0xFF w config.txt) |

#### 4.3.2 Żądania

| Kod | Odpowiedź |
|---|---|
| 01 | ACK |
| 02 | idx 0 albo 0xFF → NACK; inaczej **rekord huba `AA 00 0A 01 0C 05 00 SN 01 XOR`** zamiast ACK (zawsze, także bez układu 1-Wire; rozdz. 3.2) |
| 04 | rekordy: DIN `00 01 01 bitmapa`; najwyżej jeden czujnik na odpowiedź, po kolei: `0B 03 00 idx v16` (tylko w stanie 1 i po zmianie o więcej niż 0,09 °C od ostatnio zgłoszonej wartości) przed `0D 02 00 idx stan` (tylko gdy stan się zmienił; 0 utracony, 1 OK, 2 = 85,00 °C); bez czujników nie ma rekordu 1-Wire; napięcie `02 02 10 v16` przy zmianie o ≥ 10 jednostek |
| 05 | SN |
| 07 | reset |
| 08 | odpowiedź na SEEK po 0–98 ms |
| 0A | 1WIRE_DISC: kolejny `idx 03 ROM0..7`, po ostatnim `liczba 03 00×8`; NACK podczas skanowania |
| 0B | DIN i napięcie z bit_nr 0, bez 1-Wire |
| 2A | oznacza każde DIN jako zmienione i ustawia każdy czujnik w stan „niezgłoszony” (3), więc następne odpowiedzi wysyłają każdy stan raz (widziane po każdym starcie CLU); ACK, także na rozgłoszenie (L15) |
| F9 | wersja |
| FD | cisza |

Typy rekordów:

| Typ | Nazwa | Reguła |
|---|---|---|
| 04 | SET_INERTIA | t = (k·10) & 0xFF, > 100 → 100, 0 → 50; N = t/2 próbek co 2 ms; błąd przy N mod 8 = 0 (A-42). Odpowiedzi: byte_nr ≠ 3 → NACK, ale przetwarzanie trwa; dane[0] ≠ 0 → NACK; inaczej ACK |
| 0F | SET_SM_GROUP | wymaga typu 0, ch < liczba wejść (4 w 1.1.4; 2 dla MINI to hipoteza) i grupy ≤ 10000, inaczej NACK; byte_nr < 4 → najpierw dodatkowy NACK; zapisywany jest tylko młodszy bajt; zapis do flasha po 500 ms |

Rekordy są przyjmowane w ramkach 0xF0 **i 0x10**.

**Hub, wykrywanie 1-Wire i rekordy czujników od strony CLU:**

- **Rekord huba przy SETLOCADDR:** `AA 00 0A 01 0C 05 00 SN0..SN3 01 XOR`. CLU wymaga, żeby pierwszy rekord
  miał typ 0x0C i zawierał numer seryjny modułu; `hub_id` 1 oznacza hub 1-Wire (rozdz. 3.2, krok 3). Bez tego
  rekordu CLU nigdy nie wyśle 1WIRE_DISC.
- **1WIRE_DISC** `AA idx 0A XOR`: na hub najwyżej **24** żądania, jedno na przebieg wysyłania, z oknem 20 ms.
  Hub kończy wcześniej odpowiedzią, w której bajty 1..6 numeru ROM są zerami. Dane odpowiedzi:
  `idx typ ROM0..ROM7` (L = 0x0B). CLU zapisuje ROM, rodzinę (ROM0) i typ, a czujnik identyfikuje bajtami
  ROM1..ROM4 (LE32). CLU obsługuje 160 czujników. NACK („jeszcze skanuję”) kosztuje jedno z 24 żądań i 20 ms
  przerwy. Na jeden hub mieszczą się więc 23 czujniki i odpowiedź kończąca albo 24 czujniki.
- **Wartość 0x0B i stan 0x0D:** `byte_nr` dokładnie 3 i 2, inaczej CLU się zatrzymuje (rozdz. 3.4). CLU nie
  prosi o wartości: kontrola odczytu co 60 s niczego nie wysyła. Każda zmiana wartości musi więc przyjść
  w odpowiedzi na STATUS.
- **Reakcja CLU na 0x0D:** stan równy zapamiętanemu → nic; zapamiętany stan 1 (połączony) → OnDisconnect;
  w przeciwnym razie stan 1 → OnConnect; potem stan jest zapamiętywany. Odłączenie huba zapisuje stan 3
  (niedostępny), więc po ponownym przyłączeniu pierwsze `0D … 01` znów wywołuje OnConnect. Zgadza się to
  z regułą MINI, która przy FORCEASK i przy starcie ustawia każdy czujnik w stan „niezgłoszony”.

#### 4.3.3 Powtarzanie zmian i czasy

- **Powtarzanie zmian:** każde wejście ma licznik zboczy c.
  - c ≤ 1 → bieżący poziom,
  - c = 2 → poziom przeciwny do ostatnio zgłoszonego,
  - c ≥ 3 → poziom przeciwny, a c = 2.
- **Próbkowanie DIN:** co 2 ms.
- **Napięcie:** co 100 ms. DFM 1.1.4 zgłasza napięcie przy zmianie o ≥ 10 surowych jednostek (hipoteza:
  0,10 V). MINI 1.1.10 z instalacji nie wysłał rekordu zasilania ani razu w 27,8 h. Nie wiadomo, jaką regułę
  stosuje 1.1.10.
- **1-Wire:**
  - jeden odczyt czujnika na sekundę,
  - skanowanie raz przy starcie; w 1.1.4 najwyżej 2 czujniki (dla 1.1.10 nieznane),
  - stan 0 utracony, 1 OK, 2 = 85,0 °C,
  - po powrocie czujnika wartość idzie przed stanem 1 w tej samej ramce.
- **DL:**
  - zaczyna się po 5000 ms bez poprawnej ramki (oprócz F1) na magistrali,
  - gdy CLU nie ma, zmiany wejść **nie są kolejkowane** (licznik zmian wymuszony na 0), więc po powrocie CLU
    widzi tylko bieżące poziomy,
  - bajt grupy 1 → identyfikator 0xFF00 + indeks wejścia; inne grupy są obcinane do młodszego bajtu,
  - adres nigdy nie jest porzucany.

## 5. Budowa obrazu TF-Bus w openClu

### 5.1 Katalogi i biblioteki

| Miejsce | Zawartość |
|---|---|
| `lib/tfbus/tfbus_link/` | kodek ramek: XOR, parser ramek mastera według tabeli długości (tabele SP, IO8 i DFM), reguły ponownej synchronizacji, iterator rekordów, budowanie odpowiedzi (≤ 32 B), obliczanie szczeliny SEEK, stan łącza: adres, zegary kontaktu, utraty adresu i trybu DL |
| `lib/tfbus/tfbus_smartpanel/` | model `SMART_PANEL_FM_4`: żądania 0x30, 0x31, 0x16–0x18 → `smartpanel::SmartPanelSnap` i lista rysowania; kolejka bloków A, B, C; nawigacja po stronach i zdarzenia; NO CLU; DL; kodek kopii konfiguracji |
| `lib/tfbus/tfbus_guard/` | strażnik nadawania, reguły okna odpowiedzi, kolejka ramek do wysłania |
| `lib/tfbus/tfbus_handoff/` | przekazanie obrazu ekranu z modelu do zadania `ui` i dotyku z ekranu do modelu |
| `lib/tfbus/tfbus_stats/`, `lib/tfbus/tfbus_status/` | liczniki, pomiar opóźnień, migawka stanu i jej JSON |
| `src/tfbus/tfbus.h` | **jedyny nagłówek publiczny**: `hold_line_early()`, `start()`, `store_step()`, `fill_status()`, `fill_summary()`, `service_text()`, `reset_guard()`, `fault()` oraz dla ekranu SmartPanelu `post_smartpanel_key()`, `post_smartpanel_gesture()`, `post_smartpanel_touch()` i odczyt migawki |
| `src/tfbus/uart.cpp`, `task.cpp`, `status.cpp` | sterownik UART w trybie RS-485, zadanie `tfbus`, publikacja stanu |
| `src/tfbus/smartpanel/` | połączenie modelu SmartPanelu z zadaniem i ekranem |
| `src/tfbus/store/` | zapis kopii konfiguracji SmartPanelu w NVS |
| `src/web/api_tfbus.cpp` | `GET /api/tfbus` (stan), `POST /api/tfbus/reset_guard` (wymaga logowania) |
| `web/` | karta „Magistrala TF-Bus” na stronie Przegląd i grupa ustawień „Moduł TF-Bus” |

- Na płytkę przypada jeden obraz TF-Bus. Typ modułu wybiera ustawienie `tfbus_module`; zmiana wymaga restartu.
- Płytka ogranicza dostępne typy (`kTfbus.module_types`). Do obrazu trafiają tylko modele typów, które płytka
  oferuje i które są zbudowane. Dziś jest to wyłącznie model SmartPanelu.
- **Typ bez modelu tylko nasłuchuje.** Strażnik nadawania odrzuca każdą ramkę, a linie TX i DE nie są podłączone
  do UART (DE pozostaje trzymane nisko). Tak działa obraz `waveshare-s3-rs485can-n16r8-tfbus`: dekoduje ruch
  magistrali, liczy ramki i błędy, pokazuje je na stronie WWW, ale nic nie wysyła.

### 5.2 Zadania

| Zadanie | Rdzeń | Priorytet | Stos | Praca |
|---|---|---|---|---|
| `tfbus` | 1 (rdzeń 0 obsługuje Wi-Fi i sieć) | 12 (powyżej `ui` 4, `httpd` 5) | 4 KB (`kStacks.tfbus`), zawsze w wewnętrznej pamięci RAM | instaluje sterownik UART na rdzeniu 1, czeka na kolejkę zdarzeń UART, analizuje ramki, wykonuje model modułu, buduje i wysyła odpowiedzi; **jedyny piszący do UART** |
| `ui` | jak w obrazie pełnym | 4 | jak w obrazie pełnym | ekran SmartPanelu i ekrany serwisowe, tylko na płytce z ekranem |

- Model modułu działa w zadaniu `tfbus`. Zadanie `ui` nigdy go nie dotyka: czyta obraz ekranu przez podwójny
  bufor (zadanie `tfbus` wypełnia go najwyżej co 50 ms, `cfg::kTfbusSnapMinMs`), a dotyk wstawia do kolejki
  16 zdarzeń, którą opróżnia zadanie `tfbus`.
- Stan dla strony WWW (rdzeń 0) nie bierze żadnej blokady zadania `tfbus`. Zadanie publikuje migawkę do
  podwójnego bufora co 250 ms, a `fill_status()` kopiuje stabilną połowę.
- Kopię konfiguracji SmartPanelu zapisuje do NVS pętla aplikacji (`store_step()`), bo zapis NVS blokuje na
  milisekundy i nie może działać w zadaniu `tfbus`.
- Odbiór jest ignorowany od początku nadawania do jego końca plus jeden znak (R-L5).

### 5.3 Watchdog

- Zadanie `Tfbus` jest wpisane na listę nadzoru zadań (`src/app/platform_lists.h`) w każdym obrazie, ale
  rejestruje je tylko obraz TF-Bus. Etapy: `tfb_rx` (jedno zdarzenie UART), `tfb_tx` (jedna odpowiedź albo
  ramka z kolejki), `tfb_idle` (czekanie na kolejkę UART), `tfb_store` (zapis kopii SmartPanelu do NVS w pętli
  aplikacji).
- Zadanie zgłasza się nadzorowi przy każdym zdarzeniu i po 100 ms czekania na kolejkę.
- Nadzór zadań ma 10 miejsc (`kMaxTasks` w `platform/src/core/supervisor/state.h`).
- Cisza na magistrali nie powoduje restartu: brak CLU to dla modułu stan normalny.

### 5.4 Ścieżka czasu rzeczywistego

| Granica | Wartość |
|---|---|
| Twarda | 20 ms, limit czasu CLU |
| Cel | ≤ 2 ms w 99,9 % przypadków |
| Oryginał | około 0,35 ms |

- **Ustawienia UART:**
  - próg zapełnienia FIFO odbiornika 32 bajty (więcej niż najdłuższa ramka mastera, 30 B),
  - limit czasu odbiornika 2 znaki (zdarzenie około 174 µs po ostatnim bajcie). To **tylko pobudka** zadania
    `tfbus`, które przekazuje bajty do parsera. Nigdy nie oznacza końca ramki.
  - Koniec ramki wyznaczają długość z nagłówka i XOR (R-L2). Przerwa w środku ramki daje tylko kolejną pobudkę
    z resztą ramki.
  - Kompletne żądanie jest więc widoczne około 174 µs po ostatnim bajcie, czyli w zakresie 0,30–0,43 ms
    oryginałów. Przerwania na każdy bajt nie są potrzebne.
  - Bufor odbiorczy sterownika ma 1 KB, kolejka zdarzeń 16 pozycji.
- **Przeterminowane żądanie (A-119):** ramka żądania, która jest kompletna, gdy za nią czekają już kolejne
  odebrane bajty, nie jest stosowana ani nie dostaje odpowiedzi. Jest liczona w `stale_requests`. CLU poszło
  już dalej (powtórzenie albo następna ramka), a odpowiedź trafiłaby w następne okno (R-L3). Nie zdarza się,
  dopóki zadanie nadąża.
- **Górna granica czasu nadejścia:** zdarzenie, które już czekało w kolejce, gdy zadanie o nie zapytało, jest
  datowane na początek poprzedniego przebiegu pętli zadania. Od tej chwili liczą się okno odpowiedzi
  i opóźnienie. `loop_busy_max_us` pokazuje najdłuższy przebieg. Wpisy dziennika zadania czekają, aż nie będzie
  bajtów ani zdarzeń do obsłużenia.
- **Odczyt i pobudka:** każde zdarzenie danych odczytuje wszystkie bajty z bufora sterownika. Pobudka od ekranu
  jest semaforem w zestawie kolejek razem z kolejką zdarzeń UART, a nie wpisem tej kolejki.
- **Strażnik nadawania (A-119):** ramka wychodzi tylko jako odpowiedź w ciągu 15 ms od kompletnej ramki dla
  openClu, jako opóźniona odpowiedź na SEEK albo jako rozgłoszenie DL, i ma najwyżej 32 bajty. Nadawanie
  dłuższe niż (długość + 1) znaków plus 1 ms wyzwala strażnika: DE jest wymuszane nisko i trzymane, nadajnik
  zatrzymany, nic więcej nie wychodzi. Strona Status i `/health/ready` pokazują to do restartu albo do
  `POST /api/tfbus/reset_guard`.
- **Opóźnienie ścieżki przez zadanie:** nie zmierzono. Hipoteza: 50–200 µs od przerwania do zadania na
  bezczynnym rdzeniu 1 plus rozpoczęcie nadawania.
- **Ryzyko 1 – operacje na pamięci flash.** Przerwanie UART sterownika ESP-IDF jest w pamięci flash, a w trybie
  RS-485 to ono zwalnia DE po zakończeniu nadawania.
  - Na zwykłym ESP32 (bez PSRAM) każde kasowanie i zapis flasha zatrzymuje pamięć podręczną i wszystkie
    przerwania spoza IRAM: zapisy OTA, NVS i LittleFS. Gdyby zdarzyło się to w trakcie odpowiedzi, DE zostałoby
    wysokie przez dziesiątki do setek ms i zablokowało całą magistralę. Obraz TF-Bus na takiej płytce wymagałby
    własnej obsługi przerwania UART i strażnika nadawania w IRAM. Takiego obrazu nie ma (rozdz. 9).
  - Na ESP32-S3 z PSRAM funkcje flasha używanego SDK nie wyłączają pamięci podręcznej ani przerwań spoza IRAM,
    więc przerwanie działa dalej (hipoteza, nie sprawdzono na płytce). Oba zbudowane obrazy są na takich
    płytkach.
  - Zapisy NVS następują tylko tam, gdzie oryginał zapisuje flash (kopia konfiguracji SmartPanelu).
- **Ryzyko 2:** ruch Wi-Fi działa na rdzeniu 0 i nie dotyka rdzenia 1.
- **Ryzyko 3:** LVGL na rdzeniu 1 (SmartPanel na LCD) ma priorytet niższy niż `tfbus` i jest wywłaszczany.
- **Start:** UART i model ruszają przed Wi-Fi i serwerem WWW (cel ≤ 1 s od resetu, hipoteza).

### 5.5 Ustawienia

Grupa `tfbus_*` w `lib/core/settings_model`. Pola istnieją tylko w obrazie z funkcją `tfbus_slave`.

| Klucz | Typ | Domyślnie | Zakres i uwagi |
|---|---|---|---|
| `tfbus_module` | `smartpanel` \| `io_din8` \| `din_mini` | pierwszy typ oferowany przez płytkę | musi być oferowany przez płytkę; zmiana wymaga restartu |
| `tfbus_sn` | u32 | młodsze 32 bity adresu MAC | 1–4294967294 |
| `tfbus_baud` | u32 | 115200 | 9600–250000 (A-121) |
| `tfbus_temp_c` | i16, 0,1 °C | 210 (21,0 °C) | −200–500; temperatura zgłaszana przez model SmartPanelu; zmiana działa od razu (A-116) |
| `tfbus_light` | u16, 0,1 % | 0 | 0–1000; poziom światła zgłaszany przez model SmartPanelu; zmiana działa od razu (A-116) |

- Piny nie są ustawieniem: pochodzą z opisu płytki.
- Kopia konfiguracji SmartPanelu jest stanem modułu w NVS, nie ustawieniem użytkownika.
- Wi-Fi, hasło administratora, OTA i dziennik działają jak w pozostałych obrazach.

Opis pól w API: [api.md](api.md).

### 5.6 Strona WWW i dziennik

`GET /api/tfbus` zwraca między innymi:

- `module`: typ, hwType, fwType, fwApiVer, zgłaszana wersja, numer seryjny,
- `uart`: stan sterownika,
- `link`: adres albo `null`, czas od ostatniego kontaktu z CLU, tryb (`addressed`, `unaddressed`, `no_clu`,
  `listen`), prędkość,
- `counters`: ramki odebrane, ramki dla modułu, wysłane odpowiedzi, odpowiedzi na rozgłoszenia (FORCEASK,
  spodziewane), błędy XOR, błędy linii, przepełnienia FIFO, resety, utraty adresu, przeterminowane żądania,
  odpowiedzi spóźnione i odrzucone przez strażnika,
- `latency_us`: opóźnienie odpowiedzi (min, średnie, maks., p99,9),
- `guard`: stan strażnika nadawania,
- `last_frame`: ostatnia ramka szesnastkowo (≤ 32 B) i jej wiek,
- `anomalies`: wykryte nieprawidłowości,
- dla SmartPanelu: strona, typy stron, oczekujące bloki, stan konfiguracji i kopii we flashu.

Pełny opis pól: [api.md](api.md).

- Strona Status pokazuje każdą nieprawidłowość: brak CLU dłużej niż 5 s, utratę adresu, rosnącą liczbę błędów
  XOR (okno 60 s), zadziałanie strażnika nadawania, opóźnienie odpowiedzi powyżej 15 ms.
- Dziennik (znacznik `tfbus`) zapisuje tylko zmiany stanu: nadanie adresu z indeksem, utratę adresu, NO CLU,
  żądanie resetu, zadziałanie strażnika. Nie ma wpisów dla pojedynczych ramek.

### 5.7 Opis płytki

Klasa TF-Bus płytki to wariant `kVariant_<id>_tfbus` z `Firmware::Tfbus` i zestawem funkcji `kFeatures_tfbus`:

- `clu`, `lua`, `mqtt`, `modbus`, `rs485`, `onewire`, `ethernet` wyłączone; `tfbus_slave` i `wifi` włączone;
  `psram`, `display` i `smartpanel` zgodnie z płytką. Funkcja `rs485` dotyczy wtyczki RS485 emulacji CLU,
  dlatego jest wyłączona: UART magistrali TF-Bus bierze numer i piny wyłącznie z bloku `kTfbus`.
- Blok `TfbusSpec kTfbus`: numer UART, TX, RX, DE (brak przy automatycznym kierunku) i `module_types`, czyli
  typy modułów, które płytka może udawać (`io_din8`, `din_mini`, `smartpanel`).
- Limity klasy TF-Bus to limity klasy pełnej bez silnika Lua i bez Modbus.

Płytka, która nie oferuje klasy TF-Bus, ma pusty blok `kTfbus`.

### 5.8 Co jest wycinane z kompilacji

Wpisy w `scripts/build/features.py`:

| Wpis | Co obejmuje |
|---|---|
| `clu` | całą emulację CLU: `src/grenton/`, `src/plugins/`, trasy API modułów i wtyczek, biblioteki `lib/clu/*`, protokół Grentona, telnet, TFTP, modele modułów i wtyczek |
| `mqtt` | klienta MQTT i jego zadanie |
| `tfbus_slave` | `src/tfbus/`, `src/web/api_tfbus.cpp`, `lib/tfbus/tfbus_link` |
| `tfbus_smartpanel` | model SmartPanelu; wymaga `tfbus_slave` i typu `smartpanel` w `kTfbus.module_types` |

Obraz TF-Bus nie zawiera symboli Lua ani emulacji CLU.

## 6. Sprzęt i rozmiary

Sam moduł potrzebuje niewiele pamięci: stan modułu poniżej 1 KB, model SmartPanelu około 45 KB. Migawka ekranu
(`SmartPanelSnap`) ma 16 116 B; cztery jej kopie leżą w jednym bloku PSRAM (64 464 B).

| Środowisko | Rozmiar `firmware.bin` | Zajętość slotu 5 MB |
|---|---|---|
| `waveshare-s3-rs485can-n16r8-tfbus` | 1 566 345 B | 29,9 % |

Dla porównania obraz pełny tej płytki ma 2 662 429 B.

| Płytka | RS-485 | Oferowany typ modułu | Uwagi |
|---|---|---|---|
| Waveshare ESP32-S3-Touch-LCD-4.3 | na płytce, automatyczny kierunek, tylko A i B | `SMART_PANEL_FM_4` | ekran zajmuje większość GPIO, wolny jest tylko GPIO6; środowisko nie jest budowane |
| Waveshare ESP32-S3-RS485-CAN | na płytce, DE na GPIO21 (R22 podciąga DE, rozdz. 2, R-L6) | `DIGITAL_INPUT_MINI_FM` | bez ekranu; 14 wolnych GPIO to za mało na `IO_MODULE_DIN_8` (16 linii) |

Obraz TF-Bus jest kompilowany i objęty testami automatycznymi. Nie sprawdzono go na magistrali z prawdziwym CLU.

## 7. Odstępstwa od oryginalnych modułów

Pełne opisy są w [odstepstwa.md](odstepstwa.md).

| # | Odstępstwo |
|---|---|
| A-112 | DE jest zwalniane po ostatnim bicie stopu (sprzętowy tryb RS-485), a nie 1 znak za wcześnie (DFM) ani 1,6 znaku za późno (IO8) |
| A-113 | RESET 0x07 i powrót CLU po stanie NO CLU to reset protokołu do stanu po włączeniu, bez restartu układu; Wi-Fi i strona WWW zostają |
| A-116 | SmartPanel: temperatura i światło to wartości z ustawień, przepuszczone przez oryginalną regułę próbkowania i raportowania; brak brzęczyka |
| A-117 | SmartPanel: ekran LCD 800×480 z powiększeniem ×3 i skórką zamiast OLED 128×64; pola dotykowe zamiast klawiszy pojemnościowych; LED rysowane na ekranie |
| A-118 | SmartPanel: kopia konfiguracji w NVS zamiast we flashu modułu; ta sama zawartość i reguła zapisu |
| A-119 | Strażnik nadawania: dodatek, który w normalnej pracy nie działa |
| A-120 | Interfejs konfiguracji i podglądu przez Wi-Fi (strona WWW, API JSON, OTA, dziennik); oryginalne moduły mają tylko RS-485 |
| A-121 | Prędkość linii jest ustawieniem (domyślnie 115200) |
| A-122 | Odpowiedź zaczyna zadanie po zdarzeniu UART (około 0,2–2 ms), a nie przerwanie (około 0,35 ms); zawsze poniżej 20 ms |
| A-126 | SmartPanel: rysowanie nie czeka na koniec sygnału dźwiękowego ani pomiaru podczerwieni, bo ich nie ma |
| A-127 | SmartPanel: gesty LEFT i RIGHT pochodzą z przesunięć palcem; UP i DOWN nie są przekazywane |
| I-33 | Brak aktualizacji firmware przez magistralę: na 0xFD cisza, bez trybu bootloadera; FA–FE ignorowane |
| I-35 | SmartPanel 0x11 / 0x12: bity wyjść 5–7 są zapisywane, ale takich wyjść nie ma |

To nie są odstępstwa i nie należy ich „wyrównywać”:

- IO8 porzuca adres po 10 s, DFM nigdy, SP restartuje się po powrocie CLU (odtworzone jako A-113),
- `SwitchOff(t)` w oryginalnym IO8 kończy się stanem włączonym.

## 8. Testy

### 8.1 Testy na komputerze

Katalog `test/native/tfbus/`, uruchamiane przez `pio test -e native`:

| Test | Zakres |
|---|---|
| `test_tfbus_framer` | XOR, tabele długości, ramkowanie rekordów, limity 30 i 32 B, ponowna synchronizacja (śmieci, `AA AA`, zły XOR w środku strumienia, połówka ramki, własne echo) |
| `test_tfbus_seek` | formuły szczeliny SEEK |
| `test_tfbus_link`, `test_tfbus_link_rules`, `test_tfbus_link_hooks` | nadawanie adresu i NACK, reguły kontaktu dla każdego typu, utrata adresu po 10 s (IO8), wejście w DL po 5 s, rekordy (w tym `byte_nr` 3 dla 0x0B i 2 dla 0x0D) |
| `test_tfbus_owner` | sekwencje CLU z rozdz. 2.2: powtórzone żądanie dostaje odpowiedź ponownie, start skonfigurowanego CLU daje dokładnie jedną odpowiedź na ramkę, przeterminowane żądania |
| `test_tfbus_guard` | strażnik nadawania, okno odpowiedzi, górna granica czasu nadejścia, kolejka ramek |
| `test_tfbus_stats`, `test_tfbus_status` | liczniki, opóźnienia, JSON stanu |
| `test_tfbus_handoff` | przekazanie obrazu ekranu i kodek dotyku |
| `test_tfbus_smartpanel*` | model SmartPanelu: każde podpolecenie 0x31, kolejność i kasowanie bloków A, B, C, ACK w spoczynku, odrzucenie drugiego bloku C, reguła zakończenia konfiguracji, wejście i wyjście z NO CLU, DL, cykl termostatu z odpowiedzią grupową w układzie 5.15.24 i w formie 5.13.02 |
| `test_tfbus_smartpanel_replay` | odtworzenie przechwyconego ruchu: model dostaje ramki CLU wysłane do prawdziwego panelu, a jego odpowiedzi są porównywane z prawdziwymi |

W odtwarzaniu ruchu SmartPanelu (panele z instalacji mają firmware 6.1.8, model 7.0.6) z porównania wyłączone
są: odpowiedź na GET_VER i na SEEK (bajt fwApiVer), ruch termostatu różniący się między 6.x a 7.0.6 (odczyt
grupowy 0xFE), wartości czujników w bloku A (A-116) i bajty 8–9 bloku A. Każda inna odpowiedź musi być zgodna
co do bajtu.

Wektory testowe powstają z przechwyconego ruchu narzędziami `tools/tfbus-sniff/` (`decode.py`,
`make_vectors.py`, `make_sp_vectors.py`).

### 8.2 Test na stole

Prawdziwe CLU nie jest potrzebne. Zestaw:

- płytka z obrazem TF-Bus,
- **master na komputerze**: `tools/tfbus-master/` (Python) steruje adapterem USB–RS485 i odtwarza ramki CLU
  z przechwyceń (RESET, SEEK, SETLOCADDR, cykl STATUS, rekordy, rozgłoszenie FORCEASK),
- drugi odbiornik na tej samej parze przewodów do pomiaru czasu odpowiedzi.

Kryteria:

- bajty odpowiedzi równe przechwyconym (z wyłączeniami z rozdz. 8.1),
- początek odpowiedzi w 99,9 % przypadków ≤ 2 ms, maksimum < 15 ms na 100 000 odpytań przy otwartej stronie
  WWW, także podczas pobierania OTA i wielokrotnego zapisu ustawień,
- żadnego nadawania bez żądania, poza odpowiedzią na SEEK, ramkami DL i odpowiedziami na rozgłoszenia (R-L3),
- żadne echo własnej ramki F1 nie trafia do modelu (R-L5),
- DE niskie podczas włączania, resetu, OTA i restartu po awarii,
- na płytkach z automatycznym kierunkiem: bity 1 czytelne dla drugiego odbiornika z rezystorami polaryzującymi
  i bez nich (rozdz. 2.1).

### 8.3 Próba z prawdziwym CLU

Podłączenie do magistrali działającej instalacji robisz na własne ryzyko. Kolejność:

1. Test na stole (8.2) zaliczony. Na RS485-CAN rezystor R22 zastąpiony ściągającym do masy (R-L6). Terminacja
   wyłączona, polaryzacja według rozdz. 2.1.
2. Podłącz openClu do magistrali przy wyłączonym CLU. Okablowanie i zasilanie według rozdz. 2.1.
3. Włącz CLU. Strona Status powinna pokazać: adres nadany, kontakt z CLU poniżej 1 s, 0 błędów XOR, jedną
   policzoną odpowiedź na rozgłoszenie (FORCEASK), jeśli typ modułu na nie odpowiada.
4. W OM wykryj moduły. Powinien pojawić się nowy moduł z ustawionym numerem seryjnym, typem i wersją według
   rozdz. 3.1.
5. Dodaj moduł do projektu, przypisz mu proste działania (strony SmartPanelu) i wyślij projekt do CLU.
6. Sprawdź SmartPanel: wszystkie typy stron, teksty, ikony, rysowanie swobodne, stronę termostatu, tryby LED.
7. Odłącz A i B na 6 s: moduł wchodzi w stan NO CLU. Po podłączeniu CLU adresuje go ponownie (rozdz. 2.2):
   3 powtórzenia utraconego STATUS, potem SETLOCADDR ze starym indeksem w dwóch następnych rundach i co 3 s
   dalej; po ACK jedna odpowiedź na STATUS, a potem ustawienia każdego obiektu modułu.
8. Zaktualizuj openClu przez OTA: ta sama ścieżka ponownego adresowania.
9. Zresetuj CLU z OM: rozgłoszony RESET, ponowne wykrycie, ten sam adres.

## 9. Czego nie ma

- **Model `IO_MODULE_DIN_8`.** Rozdział 4.2 opisuje tylko protokół oryginału. Typ `io_din8` istnieje jako wartość
  ustawienia, ale żadna płytka go nie oferuje.
- **Model `DIGITAL_INPUT_MINI_FM`** razem z hubem 1-Wire. Rozdział 4.3 opisuje tylko protokół oryginału. Obraz
  `waveshare-s3-rs485can-n16r8-tfbus` oferuje ten typ, ale bez modelu tylko nasłuchuje (rozdz. 5.1).
- **Tryb DL dla modułów TF-Bus 2.0** (rozgłoszenia F1) – należy do brakujących modeli.
- **Wykrywanie zbliżenia i gesty UP/DOWN w SmartPanelu.** Ekran przekazuje modelowi tylko dotyk klawiszy
  i przesunięcia w lewo i w prawo.
- **SmartPanel na ekranie OLED 128×64** i brzęczyk.
- **Obrazy TF-Bus dla pozostałych płytek** (DevKitC, KC868-A2v3, KC868-A8) oraz własna obsługa przerwania UART
  w IRAM, potrzebna na płytkach bez PSRAM (rozdz. 5.4).
- **Aktualizacja firmware przez magistralę** (I-33).

## 10. Otwarte kwestie protokołu

Rozstrzygnięte pomiarem:

| Fakt | Wynik |
|---|---|
| Prędkość i format linii | 115200 8N1, 0 błędów XOR (F-108, L3) |
| Bajt polecenia rekordowego | każde polecenie i konfiguracja w ramkach rekordowych 0xF0, jeden ACK na ramkę (F-111, rozdz. 3.5) |
| Opóźnienie odpowiedzi oryginałów | 0,30–0,43 ms, ściemniacze do 4,7 ms; przerwy w środku ramek (L11, L12) |
| Okres odpytywania i przerwy | po kolei 1 → 24, 131 ms na adres, powtórzenia 21 / 33 ms, najwyżej 3 (F-109, F-110) |
| Sekwencja startu | restart CLU i wykrywanie z OM (F-116, F-117, rozdz. 3.2) |
| Ramki bez żądania podczas pracy CLU | żadnej w 1105 s, 20,9 h ani 27,8 h |
| Kolizja FORCEASK | wszystkie moduły odpowiadają ACK naraz; CLU powtarza FORCEASK co 20 ms do pierwszego czystego ACK (F-116) |

Nadal otwarte:

| Fakt | Stan |
|---|---|
| SmartPanel: rzeczywiste bajty 8–9 bloku A; użycie żądań 0x03, 0x05, 0x06, 0x11, 0x12 i podpolecenia 0x1D ramki 0x31 | nieznane |
| SmartPanel: odpowiedź CLU na odczyt grupowy 0xFE | układ znany z kodu 5.15.24 (rozdz. 4.1.3), nie widziany na magistrali, bo panele 6.1.8 nie wysyłają 0xFE |
| MINI 1.1.10: kolejność rekordów po powrocie czujnika, próg zgłaszania napięcia, bajty odpowiedzi na 0xF9, zachowanie bez czujnika | nieznane; wersje w instalacji różnią się od analizowanych obrazów |
| IO8: bajty rekordu BLINK dla `Switch(t)` i `SwitchOff(t)` | rekord 0x0A widziany na magistrali dwa razy (potwierdzony ACK), bajtów nie zachowano |
| DL: rozgłoszenia F1 przy wyłączonym CLU (grupy, wartości, czas 200 ms) | nie przechwycono |
| Czas zwalniania DE w oryginałach | hipoteza (L4) |
| Poziom spoczynkowy i polaryzacja magistrali bez aktywnego nadajnika | nie sprawdzono (rozdz. 2.1) |
| Odłączenie i ponowne przyłączenie modułu w CLU 5.15.24 | reguły znane z kodu (rozdz. 2.2), na magistrali nie widziane |
