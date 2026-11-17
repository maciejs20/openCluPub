# Historia zmian

Format: Keep a Changelog, SemVer. Pierwszy nagłówek `## [x.y.z]` to numer wersji firmware (czyta go
`platform/scripts/build/gen_common.py`). Historia wersji testowych sprzed 1.9.0 nie jest publikowana.

## [1.16.1] - 2026-11-17

### Podsumowanie

Wspólna platforma espPlatform 0.23.1: mniej zbędnych wpisów w dzienniku. Sprawdzone testami natywnymi. Obrazy
zbudowane dla wszystkich płytek, nie uruchamiane na sprzęcie.

### Zmienione

- Dziennik: zamknięcie nieużywanego połączenia przeglądarki nie zapisuje już linii `http: overdue client fd N shut`.
  Zostaje tylko ostrzeżenie, gdy zamknięcie się nie uda.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.16.0] - 2026-11-17

### Podsumowanie

Emulacja CLU startuje dopiero po połączeniu z siecią, a spóźnione odczyty pinów sprzed jej startu nie są już
ostrzeżeniem. Sprawdzone testami natywnymi. Obrazy zbudowane dla wszystkich płytek, nie uruchamiane na sprzęcie.

### Zmienione

- Emulacja CLU (projekt z OM, skrypty, porty) startuje, gdy Wi-Fi albo LAN ma adres, najpóźniej 30 s po starcie
  wtyczek. Bez sieci po tym czasie startuje mimo to, z ostrzeżeniem `no network after 30000 ms` w dzienniku.
  Wcześniej startowała zaraz po wtyczkach, zanim sieć była gotowa.
- Przerwy w odczycie pinów przed startem emulacji CLU (zwykle w trakcie łączenia z Wi-Fi) nie liczą się do
  „Pominięte próbki wejść pinów” i nie dają ostrzeżenia. Dziennik dostaje po starcie jedną linię informacyjną
  z ich liczbą i najdłuższym opóźnieniem. Przerwy w czasie pracy liczą się jak dotąd.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.15.0] - 2026-11-17

### Podsumowanie

Termometr można podpiąć także do portu temperatury panelu SmartPanel. Sprawdzone testami natywnymi i testami
strony WWW. Obrazy zbudowane dla wszystkich płytek, nie uruchamiane na sprzęcie.

### Dodane

- Źródła, termometry: „Podepnij” pyta „Gdzie”, gdy jest wybór: moduł-hub (nowy obiekt czujnika, jak dotąd) albo
  port temperatury innego modułu, np. „TEMP” panelu `SMART_PANEL_FM_4`. Wiersz termometru na porcie pokazuje ten
  port w kolumnie „Obiekt w OM”, a „Odepnij” odłącza go bez pytania (obiekt panelu zostaje).
- Termometr z magistrali 1-Wire może zasilać port `temp` panelu SmartPanel (wcześniej tylko obiekt czujnika
  `ONE_WIRE`). Panel dostaje samą temperaturę, bez tożsamości czujnika; po zgubieniu czujnika zostaje ostatnia
  wartość. Ten sam termometr da się też wybrać w oknie „Podłącz” portu „TEMP” na stronie Moduły.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.14.1] - 2026-11-16

### Podsumowanie

Termometry symulowane z MQTT są wyraźnie opisane na stronie. Sprawdzone testami natywnymi i testami strony WWW.
Obrazy zbudowane dla wszystkich płytek, nie uruchamiane na sprzęcie.

### Zmienione

- Źródła: część „Termometry 1-Wire” nazywa się „Termometry 1-Wire i symulowane z MQTT”. Termometr z kanału MQTT
  ma przy numerze ROM znacznik „MQTT: <kanał>” (temat w podpowiedzi), a bez wiadomości na temacie zamiast „—”
  pokazuje „brak wiadomości MQTT”. Przy wyłączonej magistrali linia pod nagłówkiem mówi, że termometry na liście
  przychodzą z kanałów MQTT; przy włączonej dodaje ich liczbę.
- Moduły: linia modułu-huba to „Termometry: n z 20” (liczy też termometry z MQTT).

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.14.0] - 2026-11-16

### Podsumowanie

Prostsze strony WWW i wspólna platforma v0.23.0. Sprawdzone testami natywnymi i testami strony WWW. Obrazy
zbudowane dla wszystkich płytek, nie uruchamiane na sprzęcie i nie oglądane w przeglądarce.

### Zmienione

- Moduły, moduł wbudowany płytki: podłączone porty są tabelą z kolumnami „Element CLU”, „Stan”, „Nazwa
  w projekcie”, odnośnikiem „Źródło” i „Pin płytki”.
- Płytka, pasek pinów: szersze komórki; opis taki jak „P7 PIN 4” nie jest już ucinany, dłuższy zajmuje dwie linie.
- Przegląd: nagłówek podaje tylko stan ogólny („openClu działa, ale wymaga uwagi.”, „openClu ma usterkę.”); samo
  ostrzeżenie jest opisane raz, na liście obok.
- Pamięć (wspólna platforma v0.23.0): RAM i PSRAM wymieniają 12 największych bloków, mniejsze są w jednym wierszu
  „Pozostałe zgłoszone (mniejsze)”; karty „Flash” i „Pamięć zajęta przy starcie” są przy otwarciu zwinięte.
- Ostrzeżenie „Zegar nie jest zsynchronizowany” wskazuje serwer NTP w projekcie Object Managera.

### Usunięte

- Ustawienia: grupa „Czas” (strefa czasowa i serwer NTP). Oba ustawia Object Manager przy wczytaniu projektu
  (cechy CLU `TimeZone` i `NTPServer`); API nadal je przyjmuje.
- Źródła, zaciski ESP32: „Ustawienia zacisków” z nazwą zacisków i przyciskiem „Wczytaj ponownie” (nazwa zostaje
  w API; niezapisane zmiany odrzuca „Anuluj” na pasku zapisu).
- Termometry: pole „Czujnik spoza magistrali”. Wiersz korekty ma każdy termometr znaleziony na magistrali.

### Dokumentacja

- Cała dokumentacja po polsku, poprawiona według audytu z kodem.
- README i instrukcja (rozdz. 5.1, 5.2, 5.8): gotowe obrazy każdej płytki do pobrania ze strony Releases na GitHubie
  i ich wgranie przez `esptool` albo w przeglądarce, bez kompilowania.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.13.2] - 2026-11-16

### Podsumowanie

Wspólna platforma v0.22.1. Sprawdzone testami natywnymi i testami strony WWW. Obrazy zbudowane dla wszystkich
płytek, nie uruchamiane na sprzęcie.

### Usunięte

- Zakładka Pamięć: uwaga „Część bloków nie trafiła do rejestru (…) – są w „Pozostałe”.”. Te bloki nadal są
  liczone w „Pozostałe”.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.13.1] - 2026-11-16

### Podsumowanie

Wspólna platforma v0.21.0 z pakietem SDK panel.6. Sprawdzone testami natywnymi i testami strony WWW. Obrazy
zbudowane dla wszystkich płytek, nie uruchamiane na sprzęcie.

### Poprawione

- Pakiet SDK nie śledzi już zużycia sterty na zadanie. To śledzenie mogło zawiesić urządzenie (watchdog przerwań
  przy starcie i w czasie pracy). openClu nigdy nie korzystał z tych danych.

## [1.13.0] - 2026-11-15

### Podsumowanie

Diagnostyka spóźnionych próbek pinów i licznik zapisów na flash. Sprawdzone testami natywnymi i testami strony
WWW. Obraz zbudowany dla `kc868-a2v3-n16r8`, nie uruchamiany na sprzęcie.

### Dodane

- Licznik zapisów na flash: ile razy i ile bajtów zapisała od startu każda część firmware (ustawienia, pliki CLU,
  klucze, pliki wtyczek, konsola, pamięć modułu TF-Bus). Jest w odpowiedzi `/api/status` i na stronie Przegląd
  w karcie pamięci („Zapisy na flash: N op., X kB od startu”, po jednym wierszu na źródło).
- Po każdym ostrzeżeniu o spóźnionej próbce pinów druga linia dziennika podaje zapis na flash, który skończył się
  w tej przerwie, oraz najbardziej obciążone zadanie rdzenia 0 w ostatnim oknie pomiaru.
- Zmiana produktu: wgranie openClu na wyświetlacz e-papierowy do garażu kasuje przy pierwszym starcie ustawienia
  i pliki tamtego produktu, tak jak wcześniej dla espCluBridge.

### Zmienione

- Kod wspólnej platformy 0.19.0. Dodatki do roamingu Wi-Fi są w openClu wyłączone.

### Dokumentacja

- Wspólna platforma v0.20.0 (tylko skrypty kompilacji, firmware bez zmian): po udanej kompilacji każda płytka
  zachowuje 3 najnowsze wersje obrazu, wersję bieżącą i wersje wymienione w `keep.txt`. Starsze są usuwane.

## [1.12.0] - 2026-11-15

### Podsumowanie

Płytka Waveshare 4,3" buduje tylko obraz pełny. Sprawdzone testami natywnymi, testami strony WWW i kontrolą
celów. Obraz zbudowany dla `waveshare-s3-lcd43-n16r8`, nie uruchamiany na sprzęcie.

### Usunięte

- Obraz modułu TF-Bus dla płytki Waveshare 4,3". Obraz modułu TF-Bus jest budowany tylko dla płytki RS485-CAN.

## [1.11.0] - 2026-11-15

### Podsumowanie

Ustawienie taktowania procesora na każdej płytce. Sprawdzone testami natywnymi i testami strony WWW. Obrazy
zbudowane dla `kc868-a2v3-n16r8` i `waveshare-s3-lcd43-n16r8`, nie uruchamiane na sprzęcie. Nie zmierzono
taktowania pod obciążeniem ani czasów CLU i TF-Bus przy 80 MHz.

### Dodane

- Ustawienia, grupa „Procesor”: taktowanie 80, 160, 240 MHz albo auto (80–240 MHz zależnie od obciążenia), na
  każdej płytce, stosowane od razu bez restartu. Podpowiedź pokazuje bieżące taktowanie. Domyślnie 240 MHz, więc
  aktualizacja niczego nie zmienia. Przy wygaszonym ekranie płytka z ekranem przechodzi w tryb auto jak
  dotychczas, a przy ustawieniu 80 zostaje na 80 MHz.

## [1.10.1] - 2026-11-15

### Podsumowanie

Sprawdzone testami natywnymi. Zbudowany jeden obraz (Waveshare 4,3" TF-Bus), nie uruchamiany na sprzęcie.

### Poprawione

- Obsługa klawiszy SmartPanelu TF-Bus czyta zmieniony klawisz raz. Kompilator nie ostrzega już o odczycie poza
  czterema klawiszami. Zachowanie się nie zmieniło, bo każde wywołanie już sprawdzało numer klawisza.
- Obrazy nie są już oznaczane jako zmodyfikowane z powodu pliku generowanego przez narzędzia kompilacji.

## [1.10.0] - 2026-11-15

### Podsumowanie

Karta „Procesor” pokazuje, jak długo procesor pracował z każdym taktowaniem od startu (płytki ESP32-S3).
Sprawdzone testami strony WWW i testami natywnymi. Zbudowane bez ostrzeżeń:

| Środowisko | Flash | RAM |
|---|---|---|
| `waveshare-s3-lcd43-n16r8` | 3 257 001 B | 57 760 B |
| `kc868-a2v3-n16r8` | 2 456 361 B | 46 536 B |
| `kc868a8-n4` | 1 762 690 B | 49 880 B |

Nie uruchamiane na sprzęcie.

### Dodane

- Karta „Procesor”: część „Taktowanie od startu” z udziałem i czasem pracy na każde taktowanie (MHz) od startu.
  Wspólna platforma v0.17.0. Nie jest pokazywana na klasycznym ESP32 (LITE).

### Zmienione

- Wspólna platforma v0.17.1.

### Dokumentacja

- Skrypty kompilacji i testów używają własnego PlatformIO (rdzeń i przypięty `pio` w katalogu użytkownika
  `pio-build/openclu`), niezależnego od instalacji PlatformIO w edytorze.

## [1.9.0] - 2026-11-15

### Podsumowanie

Pierwsze publiczne wydanie openClu ze źródłami (licencja PolyForm Noncommercial 1.0.0). openClu to firmware na
płytki ESP32-S3 (oraz, w odmianie LITE, na klasyczny ESP32), który wobec Object Managera i innych CLU zachowuje
się jak CLU instalacji zgodnej z Grentonem (model `CLU_ZWAVE_2`). Porty symulowanych modułów TF-Bus łączy się na
stronie WWW z pinami płytki, ADC, ekspanderami I2C, czujnikami 1-Wire, kanałami RS485/Modbus RTU i tematami MQTT.

- Sprawdzone na sprzęcie: Kincony KC868-A2v3 i Waveshare ESP32-S3-Touch-LCD-4.3. Tylko kompilowane i objęte
  testami automatycznymi: ESP32-S3-DevKitC-1, Waveshare ESP32-S3-RS485-CAN, Kincony KC868-A8 (LITE).
- Wydanie poprzedziło 470 prywatnych wersji testowych, od 0.1.0 (2026-10-04) do 0.16.0 (2026-11-15).
- Rozmiar kodu (linie śledzonych plików tekstowych): openClu 321 824, w tym firmware `src/` 73 328, biblioteki
  `lib/` 110 834 (bez kodu obcego i generowanych tabel), strona WWW 15 261, skrypty 7 186, testy 115 215. Wspólna
  platforma 73 358, w tym `src/` 16 883, `lib/` 17 146, strona WWW 3 560, skrypty 14 130, testy 21 639.
- Testy: 3421 przypadków testów natywnych (3418 zaliczonych, 3 pominięte), 125 testów strony WWW.
- Rozmiary obrazów (`firmware.bin`, w bajtach), zmierzone na kompilacji 0.16.0 z tym samym kodem:

  | Środowisko | Rozmiar |
  |---|---|
  | `esp32s3-devkit-n16r8` | 2 656 213 |
  | `kc868-a2v3-n16r8` | 2 417 121 |
  | `kc868a8-n4` | 1 736 094 |
  | `waveshare-s3-lcd43-n16r8` | 3 217 609 |
  | `waveshare-s3-lcd43-n16r8-tfbus` | 2 111 269 |
  | `waveshare-s3-rs485can-n16r8` | 2 662 429 |
  | `waveshare-s3-rs485can-n16r8-tfbus` | 1 566 345 |

### Dodane

- Emulacja CLU wobec Object Managera: wykrywanie, adres i klucze (fabryczny, prywatny z Secret Key, projektu),
  wysyłanie projektu przez TFTP, podgląd cech, wywołania między CLU, konsola serwisowa telnet (port 24), pliki na
  `a:` i `m:` (`m:` trzymany we flashu).
- Zgodność z CLU: 81 % z 267 elementów objętych projektem. Usługi sieciowe i protokół 96 %, konsola 71 %,
  obiekt CLU 99 %, środowisko Lua 98 %, obiekty wirtualne 83 %, moduły TF-Bus 13 %, pliki 94 %, zachowanie
  i limity 98 %.
- Lua 5.3 z bibliotekami CLU, wszystkie klasy obiektów wirtualnych CLU oraz silnik statyczny bez Lua dla LITE.
- Symulowane moduły TF-Bus: `IO_MODULE_DIN_8` (8 wejść, 8 wyjść), `ANALOG_DIN`, `DIGITAL_INPUT_MINI_FM`,
  `SMART_PANEL_FM_4` (jeden na urządzenie, płytki z ekranem), `ONEW_SENSOR` na hubie 1-Wire. Najwyżej 48 modułów
  i 160 czujników 1-Wire.
- Symulacja SmartPanelu na ekranie dotykowym 4,3": przyciski, strony termostatu i rysowania, diody, gesty, skórki.
- Źródła łączone z portami modułów: piny i ADC ESP32, ekspandery PCF857x, 1-Wire, RS485/Modbus RTU, MQTT (z TLS)
  z lustrem portów. Na płytkach ze stałymi zaciskami pierwszy moduł IO jest przypisany 1:1 do zacisków płytki.
- Korekta wskazań termometrów 1-Wire, osobno dla każdego czujnika: nachylenie i przesunięcie.
- Strona WWW po polsku: przegląd ze stanem modułów i Lua oraz wszystkimi nieprawidłowościami, moduły, źródła,
  ustawienia, płytka, ekran, pamięć, serwis. Hasło administratora, logowanie potrzebne tylko do zmian. Kopia
  ustawień.
- Aktualizacja OTA ze strony WWW z automatycznym powrotem do poprzedniej wersji, gdy nowy firmware nie potwierdzi
  poprawnej pracy. Watchdog. Zrzut pamięci.
- Ekran na płytce: ekrany serwisowe (start, diagnostyka, podstawowe ustawienia) na ekranie dotykowym i na OLED
  płytki KC868-A2v3.
- Płytki: Waveshare ESP32-S3-Touch-LCD-4.3, ESP32-S3-DevKitC-1 N16R8, Waveshare ESP32-S3-RS485-CAN, Kincony
  KC868-A2v3 (Ethernet W5500), Kincony KC868-A8 (LITE, Ethernet LAN8720). Na płytkach z Wi-Fi otwarty punkt
  dostępowy do konfiguracji przy pierwszym uruchomieniu.
- Klasy firmware: `full` (CLU z Lua, wymaga PSRAM), `lite` (silnik statyczny, bez PSRAM), `tfbus`
  (ALFA, wstępna i nietestowana: openClu jako moduł TF-Bus `DIGITAL_INPUT_MINI_FM` albo `SMART_PANEL_FM_4` przy prawdziwym CLU).

### Dokumentacja

- Instrukcja użytkownika, opis sprzętu, cele kompilacji, API, architektura, tabela zgodności z CLU i rejestr
  odstępstw.
