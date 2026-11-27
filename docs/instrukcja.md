# openClu – instrukcja użytkownika

Instrukcja dotyczy openClu w wersjach 1.33.x.

Część I (rozdziały 1–13) jest dla właściciela domu, który nie jest programistą: co to jest, na jakiej płytce to
uruchomić, jak zacząć i co robić, gdy coś nie działa. Część II (od rozdziału 14) to opis szczegółowy dla osób,
które chcą wiedzieć dokładnie, jak openClu działa, albo konfigurują wszystko do końca.

## Spis treści

Część I – krok po kroku

1. [Na początek: czym jest openClu i czy jest dla Ciebie](#1-na-początek-czym-jest-openclu-i-czy-jest-dla-ciebie)
2. [Słowniczek](#2-słowniczek)
3. [Obsługiwane płytki](#3-obsługiwane-płytki)
4. [Twojej płytki nie ma na liście](#4-twojej-płytki-nie-ma-na-liście)
5. [Co openClu potrafi i czego nie robi](#5-co-openclu-potrafi-i-czego-nie-robi)
6. [openClu a vClu](#6-openclu-a-vclu)
7. [Pierwsze uruchomienie krok po kroku](#7-pierwsze-uruchomienie-krok-po-kroku)
8. [Strona WWW w skrócie](#8-strona-www-w-skrócie)
9. [Pierwsze użycie: przycisk, termometr, MQTT, panel](#9-pierwsze-użycie-przycisk-termometr-mqtt-panel)
10. [Utrzymanie: aktualizacja, kopia, reset, wycofanie](#10-utrzymanie-aktualizacja-kopia-reset-wycofanie)
11. [Co oznaczają komunikaty na stronie Przegląd](#11-co-oznaczają-komunikaty-na-stronie-przegląd)
12. [Najczęstsze pytania i rozwiązywanie problemów](#12-najczęstsze-pytania-i-rozwiązywanie-problemów)
13. [Zgłaszanie błędów](#13-zgłaszanie-błędów)

Część II – opis szczegółowy

14. [Zasada działania i rodzaje obrazu](#14-zasada-działania-i-rodzaje-obrazu)
15. [Zgodność z CLU i odstępstwa](#15-zgodność-z-clu-i-odstępstwa)
16. [Sprzęt: możliwości i limity płytek](#16-sprzęt-możliwości-i-limity-płytek)
17. [Kompilacja ze źródeł i wgrywanie](#17-kompilacja-ze-źródeł-i-wgrywanie)
18. [Logowanie i dostęp](#18-logowanie-i-dostęp)
19. [Łączenie z Object Managerem](#19-łączenie-z-object-managerem)
20. [Konfiguracja modułów i źródeł](#20-konfiguracja-modułów-i-źródeł)
21. [Ekran na płytce](#21-ekran-na-płytce)
22. [Strona WWW: zakładki i ustawienia](#22-strona-www-zakładki-i-ustawienia)
23. [Bramka alarmowa](#23-bramka-alarmowa)
24. [Powiadomienia o usterkach](#24-powiadomienia-o-usterkach)
25. [Diagnostyka i API](#25-diagnostyka-i-api)
26. [Słowniczek techniczny](#26-słowniczek-techniczny)
27. [Licencja i podziękowania](#27-licencja-i-podziękowania)

---

# Część I – krok po kroku

## 1. Na początek: czym jest openClu i czy jest dla Ciebie

openClu to oprogramowanie (firmware) dla tanich płytek z układem ESP32. Po wgraniu płytka zachowuje się w sieci
domowej jak sterownik CLU z systemu automatyki Grenton, razem z jego modułami. Program Object Manager (OM), którym
konfigurujesz instalację Grenton, widzi ją jak zwykły sterownik: znajduje go, wysyła projekt i skrypty, odczytuje
stany. Wejścia i wyjścia tych modułów łączysz na stronie WWW z tym, co masz pod ręką: przekaźnikiem na płytce,
czujnikami temperatury, urządzeniami na RS485 albo wiadomościami MQTT.

![Gdzie w instalacji jest openClu](img/diagrams/system.svg)

*openClu w sieci domowej: OM widzi go obok prawdziwego CLU, a do jego wirtualnych modułów podłączasz czujniki,
przekaźniki, urządzenia RS485 i MQTT.*

Jeśli budujesz instalację od zera, zalecamy oryginalny system Grenton: ma wsparcie producenta i pełny katalog
modułów. openClu powstało, żeby dodać do instalacji stabilne czujniki temperatury 1-Wire bez zewnętrznych dodatków,
na przykład konwerterów RS485. Z czasem doszła emulacja reszty sterownika: projekt, skrypty Lua i moduły.

openClu może zawierać błędy. Działa w prawdziwej instalacji autora, ale nie ma gwarancji pełnej poprawności.
Nie stosuj go tam, gdzie awaria mogłaby zagrozić zdrowiu, życiu lub mieniu (piec, zawór gazu, zamek drzwi bez
drugiego zabezpieczenia). Przekaźniki płytek mogą przełączać napięcie sieciowe: przeczytaj uwagi o bezpieczeństwie
w rozdz. 3.

openClu, jak prawdziwe CLU, ufa sieci domowej. Każdy w niej widzi stany, dziennik i podgląd ekranu bez hasła, może
połączyć się z konsolą na porcie 24 (jej wbudowane hasło CLU jest jawne) i przez broker MQTT naciskać przyciski.
Trzymaj openClu w sieci bez gości, a na brokerze ustaw użytkowników i prawa dostępu (rozdz. 18).

Dla kogo jest:

- dla właściciela instalacji Grenton, który chce dołożyć tanie wejścia, wyjścia lub czujniki widoczne w OM jak
  zwykłe moduły,
- dla osoby, która chce połączyć z instalacją urządzenia sterowane przez MQTT, Modbus albo 1-Wire bez pisania
  własnej bramki,
- dla hobbysty, który chce poznać działanie CLU na otwartym sprzęcie.

> **Ostrzeżenie.** openClu to projekt hobbystyczny i niezależny. Nie jest produktem firmy Grenton, nie jest przez
> nią popierany ani zatwierdzony i nie ma z nią żadnego związku. Nazwa „Grenton” pojawia się w tej instrukcji
> wyłącznie jako odniesienie do zgodności i jest znakiem towarowym jego właściciela.

Licencja: PolyForm Noncommercial 1.0.0. Wolno używać, zmieniać i rozpowszechniać, ale nie w celach komercyjnych.
Autor: Maciej Szulc. Pełny tekst jest w pliku [LICENSE](../LICENSE). Oprogramowanie jest dostarczane „tak jak jest”,
bez gwarancji, a autor nie odpowiada za szkody wynikłe z jego użycia.

---

## 2. Słowniczek

- **CLU** – centralny sterownik instalacji Grenton. Trzyma projekt (skrypty) i rozmawia z modułami oraz z innymi CLU.
- **OM (Object Manager)** – program producenta na komputerze, w którym projektujesz instalację i wysyłasz ją do CLU.
  Pobierzesz go ze strony producenta. Z openClu sprawdzano wersję 1.13.1.
- **Projekt** – w tej instrukcji zawsze projekt instalacji w OM (plik `.omp`), a nie sam openClu.
- **Moduł** – urządzenie z wejściami i wyjściami, które w prawdziwej instalacji siedzi na szynie przy CLU (na
  przykład 8 wejść i 8 wyjść). W openClu moduły są wirtualne: dodajesz je na stronie WWW, a OM widzi je jak
  prawdziwe.
- **Port** – jedno wejście albo wyjście modułu, na przykład „DIN 1” (wejście cyfrowe) i „DOUT 1” (wyjście).
- **Źródło** – to, skąd port bierze sygnał: pin płytki, przekaźnik, czujnik, urządzenie Modbus albo temat MQTT.
  Port podłączasz do źródła. Przy pinach i kanałach przycisk nazywa się „Podłącz…”, przy termometrach „Podepnij”.
  Robią to samo.
- **TF-Bus** – własna szyna, którą w prawdziwej instalacji CLU łączy się z modułami. openClu nie ma tej szyny
  fizycznie: moduły są symulowane.
- **Hub 1-Wire** – moduł (w openClu `DIGITAL_INPUT_MINI_FM`), do którego przypisujesz czujniki temperatury.
- **1-Wire** – prosta magistrala z jednym przewodem danych, popularna przy czujnikach temperatury DS18B20. Do jednej
  linii podłączasz wiele czujników.
- **RS485 i Modbus** – RS485 to dwuprzewodowe łącze dla urządzeń przemysłowych (liczniki energii, regulatory).
  Modbus to protokół rozmowy z nimi.
- **MQTT** – sposób wymiany krótkich wiadomości przez serwer zwany brokerem (na przykład Mosquitto w Home
  Assistant). Każda wiadomość ma temat (adres) i treść.
- **Lua** – język skryptów, w którym OM zapisuje logikę projektu. openClu je wykonuje jak CLU.
- **SmartPanel** – dotykowy panel ścienny Grenton. Płytka z ekranem może go udawać.
- **Emulacja** – naśladowanie sterownika: openClu odpowiada OM tak, jak odpowiadałby prawdziwy CLU.
- **Firmware i obraz** – firmware to oprogramowanie płytki. Obraz to plik z firmware dla jednej płytki; wgrywasz go
  raz przez USB, potem aktualizujesz przez sieć.
- **Środowisko (env)** – nazwa obrazu dla danej płytki, na przykład `kc868-a2v3-n16r8`. Jest w nazwie pliku do
  pobrania.
- **Flash i PSRAM** – dwa rodzaje pamięci płytki: flash trzyma firmware, PSRAM pomaga mu w pracy. Pełny obraz
  wymaga 16 MB flash i 8 MB PSRAM.
- **Secret Key** – 8-znakowy kod openClu, który wpisujesz w OM przy dodawaniu CLU (w prawdziwym CLU jest na
  naklejce).
- **Router, DHCP, podsieć** – router domowy przydziela urządzeniom adresy automatycznie (to jest DHCP). Urządzenia
  jednej podsieci widzą się bezpośrednio, na przykład komputer i openClu pod jednym routerem.
- **Pin, GPIO, GND (masa)** – pin to wyprowadzenie układu, GPIO to jego numer (GPIO5), GND to przewód masy,
  wspólny punkt odniesienia obwodu.
- **Ekspander I2C** – układ dodający płytce kolejne wejścia i wyjścia przez magistralę I2C.
- **Punkt dostępowy (AP)** – własna sieć Wi-Fi, którą płytka uruchamia do pierwszej konfiguracji.
- **Tryb serwisowy** – stan płytki z Ethernetem bez adresu z DHCP: emulacja CLU nie startuje, płytka czeka na adres.
- **OTA** – aktualizacja firmware przez sieć, bez kabla USB.
- **Zrzut pamięci** – zapis stanu płytki z chwili awarii, pomocny przy zgłoszeniu błędu.
- **„Odśwież moduły”** – polecenie OM, po którym CLU ponownie zgłasza listę swoich modułów. Używasz go po każdej zmianie
  listy modułów na stronie openClu.
- **Waga usterki** – jak poważna jest usterka: ostrzeżenie, błąd albo usterka krytyczna.

Przykład, jak to się łączy: przycisk na pinie GPIO5 jest źródłem „GPIO5”. Podłączasz je do portu DIN 1
wirtualnego modułu `IO_MODULE_DIN_8`. W OM zdarzenie `OnClick` wejścia DIN1 włącza światło.

---

## 3. Obsługiwane płytki

Płytkę kupujesz osobno. openClu ma gotowe obrazy dla płytek z tej listy. W nawiasie jest nazwa środowiska, czyli obrazu
płytki; będzie potrzebna przy pobieraniu (rozdz. 7). Szczegóły (piny, limity, układy): [HARDWARE.md](../HARDWARE.md)
i [targets.md](targets.md).

Waveshare ESP32-S3-Touch-LCD-4.3 (`waveshare-s3-lcd43-n16r8`). Do zawieszenia na ścianie: ekran dotykowy 4,3″ pokazuje
symulację SmartPanelu albo stan urządzenia. Wi-Fi, zasilanie USB-C 5 V. Sprawdzona na sprzęcie z wersją 1.32.x.
Obsługiwana jest tylko wersja bez litery „B”: ESP32-S3-Touch-LCD-4.3B ma inne układy i nie jest obsługiwana.

![Waveshare ESP32-S3-Touch-LCD-4.3](img/boards/waveshare_s3_lcd43.jpg)

*Waveshare ESP32-S3-Touch-LCD-4.3: płytka z ekranem dotykowym 800×480. Zdjęcie dodaje operator.*

Kincony KC868-A2v3 (`kc868-a2v3-n16r8`). Do szafki: dwa przekaźniki, dwa wejścia, dwie linie 1-Wire i RS485,
zasilanie 12/24 V i Ethernet (bez Wi-Fi). Steruje dwoma odbiornikami i czyta czujniki temperatury po kablu. Sprawdzona
na sprzęcie z wersją 1.32.1.

![Kincony KC868-A2v3](img/boards/kc868_a2v3.jpg)

*Kincony KC868-A2v3: dwa przekaźniki, dwa wejścia, Ethernet, mały ekran OLED. Zdjęcie dodaje operator.*

ESP32-S3-DevKitC-1 N16R8 (`esp32s3-devkit-n16r8`). Najtańsza płytka uruchomieniowa Espressif, bez ekranu, z Wi-Fi
i wyprowadzonymi pinami. Dobra na własne układy, na przykład mostek czujników 1-Wire albo wejścia i wyjścia pod MQTT.
Kupuj wersję z oznaczeniem N16R8: wersje bez PSRAM nie uruchomią pełnego obrazu. Nikt jeszcze nie uruchomił tego
obrazu na prawdziwej płytce; może wymagać poprawek.

![ESP32-S3-DevKitC-1 N16R8](img/boards/esp32s3_devkit.jpg)

*ESP32-S3-DevKitC-1 N16R8: płytka uruchomieniowa bez ekranu. Zdjęcie dodaje operator.*

Waveshare ESP32-S3-RS485-CAN (`waveshare-s3-rs485can-n16r8`). Izolowany RS485, zegar czasu rzeczywistego i Wi-Fi,
zasilanie 7–36 V na zacisku śrubowym albo USB-C 5 V. Pasuje do urządzeń Modbus RTU i do miejsc, gdzie zegar ma
działać po zaniku zasilania. Nikt jeszcze nie uruchomił tego obrazu na prawdziwej płytce; może wymagać poprawek.

![Waveshare ESP32-S3-RS485-CAN](img/boards/waveshare_s3_rs485can.jpg)

*Waveshare ESP32-S3-RS485-CAN: ESP32-S3 z izolowanym RS485 i zegarem RTC. Zdjęcie dodaje operator.*

Kincony KC868-A8 V1.4 (`kc868a8-n4`). Osiem przekaźników i osiem wejść na klasycznym ESP32 bez PSRAM, z Ethernetem.
Działa w odchudzonej wersji LITE: bez skryptów Lua, bez timerów, harmonogramów i termostatów, najwyżej 80 obiektów,
z dwoma stałymi modułami (8 przekaźników i 8 wejść, hub 1-Wire), do których nie podłączysz innych źródeł (rozdz. 14).
Pasuje, gdy potrzebujesz wielu przekaźników na szynie DIN. Nikt jeszcze nie uruchomił tego obrazu na prawdziwej
płytce; może wymagać poprawek.

![Kincony KC868-A8 V1.4](img/boards/kc868_a8.jpg)

*Kincony KC868-A8 V1.4: osiem przekaźników i osiem wejść, Ethernet. Zdjęcie dodaje operator.*

Trzy płytki z ESP32-S3 (DevKitC, RS485-CAN, KC868-A2v3) mają też obraz „bramka alarmowa” do współpracy z centralą
alarmową beWave (rozdz. 23). Waveshare RS485-CAN ma też wstępny obraz „moduł TF-Bus” (ALFA to wersja
wstępna, nie do użytku w domu).

Pełny obraz wymaga ESP32-S3 z 16 MB pamięci flash i 8 MB PSRAM. Płytka bez PSRAM może uruchomić tylko odchudzoną
wersję LITE.

### Co kupić oprócz płytki

- Zasilacz: KC868-A2v3 12 albo 24 V DC na zacisk P6-9; RS485-CAN 7–36 V DC na zacisk J2 albo USB-C 5 V; Waveshare
  Touch-LCD-4.3 i DevKitC zasilacz USB-C 5 V. Dla KC868-A8 zasilanie opisuje producent płytki (w tym repozytorium nie
  jest opisane).
- Kabel USB do przesyłania danych (nie tylko do ładowania) do wgrania obrazu. Dla płytek KC868 także kabel sieciowy
  do routera.
- Do czujników temperatury: czujniki DS18B20 w wersji trzyprzewodowej i rezystor 4,7 kΩ (rozdz. 9). KC868-A2v3 ma
  ten rezystor na płytce.
- Do RS485 na DevKitC: zewnętrzny nadajnik 3,3 V (na przykład MAX3485 albo SP3485); pozostałe płytki z RS485 mają go
  na płytce.
- Przyciski, przewody, w razie potrzeby ekspander wejść i wyjść I2C.

### Zasilanie i bezpieczeństwo przy podłączaniu

Przekaźniki płytek Kincony mogą przełączać napięcie sieciowe 230 V. Podłączenie odbiorników 230 V zleć elektrykowi,
sprawdź obciążalność styków w danych płytki i nie łącz obwodów 230 V z zaciskami wejść, 1-Wire ani RS485. Przed
dotykaniem przewodów odłącz zasilanie. Nie wolno wpiąć napięcia w wejścia DI1 i DI2 płytki KC868-A2v3: są na styk
bezpotencjałowy.

---

## 4. Twojej płytki nie ma na liście

openClu można przenieść na inną płytkę, ale wymaga to danych o niej. Jeśli chcesz, żeby autor dodał Twoją płytkę,
zbierz i wyślij:

1. Dokładny model płytki i link do strony sklepu albo producenta.
2. Układ i moduł (na przykład ESP32-S3-WROOM-1), rozmiar pamięci flash i PSRAM, jej typ (octal albo quad).
3. Schemat albo opis pinów (pinout) i datasheet, jeśli są.
4. Które piny sterują przekaźnikami, które czytają wejścia, gdzie jest RS485, 1-Wire, ekran, przyciski, diody.
5. Rodzaj sieci: Wi-Fi, Ethernet (jaki układ) albo obie.
6. Zdjęcia obu stron płytki w dobrej rozdzielczości, z czytelnymi opisami układów.

Możesz też wysłać autorowi samą płytkę. Autor może ją dodać, ale nie obiecuje tego dla każdej płytki: płytka bez
PSRAM albo z nietypowym układem może się nie nadawać.

Kontakt: zgłoszenie w zakładce Issues publicznego repozytorium
<https://github.com/maciejs20/openCluPub/issues>. Napisz w tytule „Nowa płytka: <nazwa>” i dołącz dane z listy.
Nie wklejaj tam haseł ani adresów swojej sieci.

---

## 5. Co openClu potrafi i czego nie robi

Co możesz zrobić:

- dodać do instalacji Grenton wirtualne moduły (na przykład moduł z 8 wejściami i 8 wyjściami) i połączyć ich porty
  z pinami płytki, przekaźnikami, ekspanderami wejść i wyjść, czujnikami i MQTT,
- podłączyć czujniki temperatury 1-Wire: do 20 na jedną magistralę i do 20 na jeden moduł-hub. Waveshare
  Touch-LCD-4.3 i KC868-A8 mają jedną magistralę (20 czujników), DevKitC, RS485-CAN i KC868-A2v3 do czterech (80).
  Razem z termometrami z MQTT openClu przyjmie 160 czujników, jak CLU. Odczyt każdego czujnika możesz poprawić osobno,
  jeśli się myli,
- podłączyć urządzenia Modbus RTU na RS485 (liczniki energii, regulatory) i podać ich wartości do portów modułów w OM
  (w tożsamości „Bramka Modbus” jako obiekty Modbus),
- odbierać i wysyłać wiadomości MQTT: sterować instalacją z Home Assistant (wiadomość trafia na wejście, a projekt OM
  przełącza wyjście), publikować stany wejść i temperatury, podawać naciśnięcie przycisku jako kliknięcie, krótkie,
  długie i przytrzymanie (rozdz. 9),
- wgrać projekt z OM z własnymi skryptami Lua, zdarzeniami, zegarami i harmonogramami, jak do zwykłego CLU,
- pokazać na płytce z ekranem panel SmartPanel (strony, przyciski, termostat) sterowany projektem z OM,
- zarządzać wszystkim ze strony WWW na komputerze i telefonie, w kilku motywach jasnych i ciemnych albo zgodnie
  z systemem,
- dostawać na MQTT powiadomienia o usterkach (na przykład do bramki SMS),
- aktualizować oprogramowanie przez sieć. Gdy nowa wersja zawiesi się w pierwszej minucie pracy, płytka sama wraca
  do poprzedniej,
- zrobić kopię ustawień i ją przywrócić,
- w obrazie „bramka alarmowa”: sterować centralą alarmową beWave przez MQTT jak urządzeniem Satel w OM (sprawdzone
  tylko testami automatycznymi).

openClu czyta czujniki 1-Wire co 60 s i podaje średnią z trzech ostatnich odczytów, więc zmiana temperatury dociera
do OM po 1–3 minutach (prawdziwy hub czyta co sekundę). Ma to znaczenie przy regulacji ogrzewania.

Czego openClu nie robi:

- nie obsługuje Z-Wave,
- nie przyjmie prawdziwych modułów Grenton na szynie TF-Bus: moduły są tylko wirtualne,
- nie ma wszystkich modułów z katalogu Grenton. Brakujące moduły: rozdz. 15.2. Są moduł z 8 wejściami i 8 wyjściami
  cyfrowymi, moduł wejść analogowych, mini moduł z dwoma wejściami i hubem 1-Wire oraz panel SmartPanel,
- nie dodaje własnej logiki ani automatyzacji: całą logikę tworzysz w OM,
- nie aktualizuje firmware prawdziwych CLU i modułów z OM i nie łączy się z chmurą producenta ani aplikacją mobilną,
- nie zastępuje w pełni prawdziwego CLU. Autor ocenia zgodność na 81 % elementów CLU z listy w
  [zgodnosc.md](zgodnosc.md) (stan z wersji 1.13.2), ale z ponad 30 typów modułów TF-Bus działają cztery rodzaje:
  instalacji opartej na modułach przekaźnikowych, roletowych albo ściemniaczach openClu nie obsłuży,
- obraz LITE (KC868-A8) nie ma skryptów Lua ani części funkcji (rozdz. 14).

---

## 6. openClu a vClu

Oba projekty udają CLU, ale robią to inaczej. Dane o vClu pochodzą z README projektu
[github.com/psobiech/opengr8on](https://github.com/psobiech/opengr8on), w którym vClu (też „VCLU”, „Virtual CLU”) to
program na komputer. Mogą być nieaktualne: sprawdź stronę projektu przed decyzją.

| | openClu | vClu (OpenGr8on) |
|---|---|---|
| Na czym działa | płytka z układem ESP32, zasilana z kabla lub zasilacza | program na komputer lub Raspberry Pi z Linuksem |
| Co udaje | CLU `CLU_ZWAVE_2` z wirtualnymi modułami TF-Bus, opcjonalnie SmartPanel, CLU_GATE_ALARM i CLU_GATE_MODBUS; bez obiektów HttpRequest i HttpListener | wirtualne CLU z obiektami wirtualnymi (MqttTopic, Timer, HttpRequest, HttpListener) |
| Czujniki i wejścia/wyjścia | własne piny płytki, ekspandery I2C, 1-Wire, RS485/Modbus, ADC i MQTT | README nie opisuje 1-Wire ani pinów; integracja idzie przez MQTT |
| Home Assistant | przez MQTT, kanały ustawiasz ręcznie | automatyczne wykrywanie urządzeń z projektu `.omp` przez MQTT |
| Nakład pracy | kupić płytkę, wgrać obraz, skonfigurować moduły na stronie WWW | uruchomić kontener lub Javę, ustawić sieć dla OM |
| Wersja OM | zgodność z OM 1.13.1 | README nie podaje wersji OM |
| Stan prac | 81 % zbadanych zachowań CLU; brakuje części modułów | brakuje m.in. Calendar, Scheduler, SunriseSunsetCalendar, PresenceSensor, EventScheduler; przyciski obsługują tylko pojedyncze naciśnięcie |
| Dojrzałość | działa w instalacji autora, może zawierać błędy | README nazywa go „mature, well-tested” i poleca do codziennego użytku z Home Assistant |
| Licencja | PolyForm Noncommercial 1.0.0 (bez użycia komercyjnego) | AGPLv3 (kod), CC BY-SA 4.0 (dokumentacja) |

vClu jest wirtualnym CLU w oprogramowaniu na serwerze i dobrze nadaje się do połączenia instalacji z Home Assistant.
openClu jest fizycznym urządzeniem z własnymi wejściami, wyjściami i magistralami, więc samo przyjmuje czujniki
1-Wire, urządzenia Modbus i przekaźniki, a MQTT jest tylko jednym ze źródeł.

Wybierz vClu, gdy masz serwer lub Raspberry Pi i chcesz przede wszystkim zintegrować Home Assistant z projektem OM.
Wybierz openClu, gdy potrzebujesz fizycznych wejść, wyjść i czujników 1-Wire na płytce przy instalacji.

Nie sprawdzono, czy vClu i openClu działają razem w jednej instalacji. Powinny, bo każdy z nich jest w OM osobnym CLU,
ale to przypuszczenie. README vClu nie opisuje 1-Wire, więc nie wiadomo, jak vClu go obsługuje.

---

## 7. Pierwsze uruchomienie krok po kroku

Potrzebujesz: płytki z listy (rozdz. 3) i jej zasilacza (KC868: 12 albo 24 V), kabla USB, komputera z przeglądarką
i z programem Object Manager, domowego routera (przydziela adresy automatycznie, to jest DHCP), a dla płytek KC868
także kabla sieciowego.

### Krok 1. Pobierz obraz

1. Otwórz stronę [Releases](https://github.com/maciejs20/openCluPub/releases) repozytorium openClu.
2. Pobierz plik `openclu-<wersja>-<env>.zip` swojej płytki. Nazwa środowiska `<env>` jest podana w rozdz. 3 (na
   przykład `kc868-a2v3-n16r8`).
3. Rozpakuj go w osobnym katalogu.

W środku są wszystkie pliki potrzebne do wgrania i plik `flash_args`, który mówi, gdzie każdy z nich trafia. Nie
musisz ich otwierać ani zmieniać. Archiwum nie zawiera pliku `firmware.elf`; do zgłoszenia awarii wystarczą wersja
i nazwa środowiska.

### Krok 2. Wgraj obraz przez USB

Pierwsze wgranie zawsze idzie przez USB. Najpierw podłącz płytkę:

- Waveshare Touch-LCD-4.3: złącze USB-C „UART”. Jeśli płytka nie wchodzi sama w tryb wgrywania, przytrzymaj BOOT,
  podłącz USB (albo naciśnij RESET) i puść BOOT.
- ESP32-S3-DevKitC-1: złącze opisane „UART” (mostek USB-UART); drugie, „USB”, jest natywne.
- Waveshare RS485-CAN: jedyne USB-C; w razie potrzeby przytrzymaj BOOT i naciśnij RESET.
- KC868-A2v3: jedyne USB-C; tryb wgrywania włącza przycisk S2 przytrzymany przy włączaniu zasilania. Podłącz też
  zasilanie 12/24 V: samo USB-C może nie zasilać płytki.
- KC868-A8: złącze USB płytki (mostek CH340). Jak wejść w tryb wgrywania, nie sprawdzono; zajrzyj do dokumentacji
  płytki.

Nazwa portu: Linux `/dev/ttyUSB0` albo `/dev/ttyACM0`, macOS `/dev/cu.usbmodem*` albo `/dev/cu.wch*`, Windows `COM3`
i podobne (Menedżer urządzeń).

Sposób A, z przeglądarki (bez instalowania programów):

1. Otwórz w Chrome albo Edge stronę [ESP Tool](https://espressif.github.io/esptool-js/), kliknij „Connect” i wybierz
   port płytki.
2. Otwórz plik `flash_args` w Notatniku: każdy wiersz to adres i nazwa pliku, na przykład `0x10000 firmware.bin`.
3. W ESP Tool dodaj każdy plik z jego adresem i kliknij „Program”.

![ESP Tool w przeglądarce](img/flash/esptool-web.png)

*ESP Tool: lista plików z adresami z `flash_args` i przycisk „Program”. Zrzut dodaje operator.*

Sposób B, z wiersza poleceń (dla osób, które mają Pythona 3):

1. Zainstaluj `esptool`: `pip install esptool`.
2. Otwórz terminal w katalogu z rozpakowanymi plikami (w Eksploratorze Windows: pasek adresu, wpisz `cmd`, Enter).
3. Uruchom:

   ```
   esptool --port <port> --baud 921600 write-flash @flash_args
   ```

   Jeśli w katalogu jest plik `upload.sh` (katalog wersji z kompilacji ze źródeł), możesz zamiast tego wpisać
   `./upload.sh --port <port>`. Skrypt wgrywa dokładnie pliki z `flash_args`.

Po wgraniu poczekaj na komunikat o zakończeniu, odłącz USB i zasil płytkę normalnie (KC868: zasilacz 12/24 V).
Przy zwykłym wgrywaniu nie używaj „Erase Flash”: kasuje ustawienia i pliki projektu. Kasowanie jest potrzebne tylko
przy zapomnianym haśle (rozdz. 10). Opcje skryptu `flash.py` i kompilację ze źródeł opisuje rozdz. 17.

### Krok 3. Połącz płytkę z siecią

Płytki z Wi-Fi (Waveshare Touch-LCD-4.3, DevKitC, RS485-CAN):

1. Po wgraniu płytka uruchamia otwarty punkt dostępowy Wi-Fi bez hasła o nazwie **openClu-XXXX**. `XXXX` to ostatnie
   cztery znaki adresu MAC płytki.
2. Połącz się z tą siecią telefonem lub komputerem. Telefon zwykle sam otworzy stronę openClu; jeśli nie, wpisz
   w przeglądarce `http://192.168.4.1`. Telefon może ostrzec, że sieć nie ma dostępu do internetu: wybierz
   „Pozostań połączony” i wyłącz na chwilę dane komórkowe.
3. Ustaw hasło administratora: co najmniej 8 znaków, w tym jedna cyfra i jeden znak specjalny. Po ustawieniu hasła
   jesteś zalogowany.
4. Na stronie Przegląd, w karcie „Połącz openClu z siecią Wi-Fi”, wybierz sieć z listy albo wpisz jej nazwę, wpisz
   hasło sieci i kliknij „Połącz”. openClu sprawdza połączenie, zapisuje sieć dopiero po udanej próbie i uruchamia się
   w niej ponownie. Przy złym haśle strona to powie i nic nie zapisze. Ten sam wybór sieci jest też w Ustawienia →
   Sieć (przycisk „Szukaj”).
5. Po połączeniu płytki z siecią punkt dostępowy wyłącza się po 120 s. Telefon wróci wtedy do zwykłej sieci.
6. Znajdź adres openClu: w liście urządzeń routera (nazwa `openclu`) albo na ekranie serwisowym płytki z ekranem.
   Otwórz go w przeglądarce, na przykład `http://192.0.2.50` (Twój adres będzie inny).

![Ustawienia, grupa Sieć, z listą sieci Wi-Fi](img/ok-settings-network-1280.png)

*Ustawienia → Sieć po kliknięciu „Szukaj”: lista sieci w zasięgu z siłą sygnału; połączona sieć jest podświetlona. Nazwy sieci na zrzucie są zastąpione.*

Płytki z Ethernetem (KC868-A2v3, KC868-A8):

1. Podłącz kabel do sieci z serwerem DHCP (router).
2. Znajdź adres płytki w liście urządzeń routera. Na KC868-A2v3 adres pokazuje też mały ekran OLED przez 5 minut po
   starcie.
3. Otwórz ten adres w przeglądarce i ustaw hasło administratora.

![Ekran ustawiania hasła administratora](img/faults-status-1280.png)

*Pierwszy ekran strony openClu: pole „Nowe hasło”, powtórzenie i przycisk „Ustaw hasło”.*

Jeśli płytka z Ethernetem i ustawieniami fabrycznymi nie dostanie adresu w 60 s, przechodzi w tryb serwisowy i czeka
na DHCP (rozdz. 12). Jeśli przeglądarka pokazuje „Header fields are too long”, usuń ciasteczka dla tego adresu albo
otwórz okno prywatne.

### Krok 4. Dodaj openClu do projektu w OM

Nazwy poleceń w OM zależą od jego wersji; poniżej opis działania, a zrzuty z OM 1.13.1 dodaje operator.

1. Otwórz w OM swój projekt albo utwórz nowy.
2. Podłącz komputer z OM do tego samego routera co openClu. Przy pierwszym uruchomieniu OM Windows pyta o dostęp do
   sieci: zaznacz „Sieci prywatne” i kliknij „Zezwalaj”. Jeśli tego okna nie było: Panel sterowania → Zapora systemu
   Windows → Zezwalaj aplikacji → zaznacz Object Manager w kolumnie „Prywatne”. Zapora, która blokuje ruch UDP,
   sprawi, że OM nie zobaczy openClu.
3. Zaloguj się na stronie openClu, wejdź w **Ustawienia → CLU** i zapisz **Numer seryjny CLU** oraz **Secret Key**
   (8 znaków). Numer pozwoli rozpoznać openClu na liście znalezionych CLU.
4. W OM uruchom wyszukiwanie CLU w sieci. openClu odpowie jak `CLU_ZWAVE_2`.

   ![Wyszukiwanie CLU w Object Managerze](img/om/om-wyszukiwanie-clu.png)

   *Wynik wyszukiwania CLU w OM z openClu na liście. Zrzut dodaje operator.*

5. Dodaj znalezione CLU do projektu i wpisz Secret Key.

   ![Pytanie o Secret Key w Object Managerze](img/om/om-secret-key.png)

   *Okno z pytaniem o Secret Key przy dodawaniu CLU. Zrzut dodaje operator.*

6. Na stronie openClu dodaj moduły w zakładce **Moduły** (rozdz. 9). Po zmianie listy modułów kliknij w OM
   „Odśwież moduły”.

   ![Lista modułów CLU w Object Managerze](img/om/om-lista-modulow.png)

   *Lista modułów CLU w OM po „Odśwież moduły”. Zrzut dodaje operator.*

7. Wyślij projekt z OM. openClu wczyta skrypty i od tej chwili działa jak CLU.

   ![Wysyłanie projektu w Object Managerze](img/om/om-wyslij-projekt.png)

   *Wysyłanie projektu do CLU w OM. Zrzut dodaje operator.*

Kolejne kroki: rozdz. 9. Gdyby coś się nie udało: rozdz. 11 i 12.

---

## 8. Strona WWW w skrócie

Stronę otwierasz pod adresem openClu w przeglądarce. Działa bez internetu, także przez punkt dostępowy. Bez
logowania możesz wszystko oglądać. Zmiany wymagają hasła administratora: kliknij przycisk zmiany, a strona poprosi
o hasło i potem wykona akcję.

![Okno logowania](img/ok-login-1280.png)

*Okno „Zaloguj się” po kliknięciu przycisku zmiany bez sesji: pole „Hasło”, „Anuluj” i „Zaloguj się”.*

Na telefonie menu jest na dole ekranu. Zakładki Płytka, Powiadomienia, Ekran, Pamięć i Serwis są w menu „Więcej”.

| Zakładka | Do czego służy |
|---|---|
| Przegląd | stan płytki, sieci i CLU, wszystkie usterki (rozdz. 11) |
| Moduły | lista wirtualnych modułów i ich porty; tu je dodajesz i łączysz ze źródłami |
| Źródła | piny płytki, czujniki 1-Wire, kanały MQTT i Modbus |
| Ustawienia | sieć, zasilanie, procesor, CLU, MQTT, dostęp (zmiana hasła) |
| Płytka | magistrale (1-Wire, RS485, I2C), ekspandery i piny |
| Powiadomienia | wysyłanie usterek przez MQTT |
| Ekran | podgląd ekranu płytki (tylko płytki z ekranem) |
| Pamięć (Zasoby) | zajętość pamięci i procesora |
| Serwis | aktualizacja, kopia ustawień, dziennik, restart, ustawienia fabryczne |

![Przegląd – strona główna openClu](img/ok-status-1280.png)

*Zakładka Przegląd na komputerze: nagłówek stanu („openClu działa, ale wymaga uwagi.”), jedna uwaga (brak danych na portach pomiarowych) i karty CLU oraz Sieć.*

<img src="img/ok-status-390.png" width="260" alt="Przegląd na telefonie">

*Ta sama zakładka na telefonie. Menu jest na dole ekranu, „Więcej” otwiera pozostałe zakładki.*

![Moduły – lista modułów na magistrali](img/ok-modules-1280.png)

*Zakładka Moduły: lista wirtualnych modułów z typem, numerem seryjnym i liczbą podpiętych portów. Pierwszy moduł jest
rozwinięty: porty bez źródła (DOUT 1–8, DIN 1–8) i przycisk „Podepnij kolejno…”.*

![Źródła – zaciski i kanały](img/ok-plugins-1280.png)

*Zakładka Źródła: piny płytki, termometry 1-Wire, kanały MQTT i Modbus.*

Szczegółowy opis każdej zakładki i wszystkich ustawień: rozdz. 22.

---

## 9. Pierwsze użycie: przycisk, termometr, MQTT, panel

Zasada każdego przykładu: dodajesz wirtualny moduł (zakładka Moduły), podłączasz jego port do źródła (zakładka
Źródła albo okno „Podłącz…”), a w OM odświeżasz moduły i przypisujesz akcję do zdarzenia portu.

![Port wirtualnego modułu i źródło](img/diagrams/port-zrodlo.svg)

*Porty modułu `IO_MODULE_DIN_8` i huba 1-Wire podłączone do źródeł: pinu, kanału MQTT, przekaźnika i termometrów.*

### Przycisk na wejściu płytki

Chcesz, żeby wciśnięcie przycisku wywoływało zdarzenie w OM.

![Przycisk podłączony do wejścia cyfrowego](img/diagrams/przycisk-wejscie.svg)

*Przycisk na KC868-A2v3 (zacisk DI1 i GND) oraz na pinie GPIO pozostałych płytek.*

KC868-A2v3: podłącz przycisk między zacisk DI1 a GND (P6-1 i P6-8). Moduł wbudowany `INTERNAL_IO_MODULE_DIN_8` już
obsługuje to wejście, więc przejdź od razu do kroku 4 poniżej. Styk ma być bezpotencjałowy: nie podawaj na DI1 napięcia.

Pozostałe płytki:

1. Podłącz przycisk między wolny pin a GND (masę). Wolne piny pokazuje zakładka Źródła, część „Zaciski płytki”, pod
   „Wolne zaciski”. Na DevKitC użyj na przykład GPIO5. Na Waveshare Touch-LCD-4.3 GPIO6 jest wejściem 1-Wire, a wolne
   GPIO11–13 są na gnieździe microSD, więc do przycisku wygodniejsza jest inna płytka albo przycisk przez MQTT.
2. W zakładce **Moduły** kliknij „Dodaj moduł”, wybierz `IO_MODULE_DIN_8` i kliknij „Zapisz”.
3. W zakładce **Źródła**, w części „Zaciski płytki”, kliknij „Podłącz…” w wierszu swojego pinu, wybierz port DIN 1
   tego modułu i kliknij „Zapisz”. Pin ma domyślnie włączone podciąganie do 3,3 V; zaznacz „Odwróć”, żeby wciśnięcie
   dawało 1.
4. W OM użyj „Odśwież moduły” (tylko po dodaniu modułu), przypisz w projekcie akcję do zdarzenia wejścia DIN1 (na
   przykład `OnValueChange`) i wyślij projekt.
5. Naciśnij przycisk. Przy porcie DIN 1 w zakładce Moduły zmienia się stan, a w OM wykonuje się zdarzenie.

![Dodawanie modułu](img/ok-add-module-1280.png)

*Do kroku 2: po „Dodaj moduł” pojawia się nowy moduł z polami „Typ”, „Nazwa” i „Numer seryjny” oraz przyciskiem „Usuń moduł”. Zmiana czeka na „Zapisz”.*

![Okno Podłącz](img/ok-connect-1280.png)

*Do kroku 3: okno „Podłącz…” z portami modułu `IO_MODULE_DIN_8`; wolne porty mają znacznik „wolny”, „Podłącz” staje się aktywne po wyborze portu.*

<img src="img/ok-connect-390.png" width="260" alt="Okno Podłącz na telefonie">

*To samo okno na telefonie.*

### Termometry 1-Wire

![Podłączenie czujników 1-Wire](img/diagrams/1wire-przewody.svg)

*Czujniki DS18B20 równolegle na jednej linii z rezystorem 4,7 kΩ oraz złącza 1-Wire każdej płytki.*

1. Podłącz czujniki DS18B20 trzema przewodami: GND, dane i 3,3 V. Tryb „pasożytniczy” (dwa przewody) nie jest
   obsługiwany. Wejście 1-Wire jest na Waveshare Touch-LCD-4.3 w złączu Sensor (GPIO6), na DevKitC i RS485-CAN na
   GPIO4, na KC868-A2v3 na GPIO18 i GPIO8. Na KC868-A2v3 rezystor 4,7 kΩ jest na płytce; na pozostałych dołóż go
   między linię danych a 3,3 V.
2. W zakładce **Płytka** sprawdź, czy jest magistrala 1-Wire. Jeśli nie ma, kliknij „Dodaj magistralę 1-Wire”.
3. W zakładce **Moduły** dodaj moduł `DIGITAL_INPUT_MINI_FM`: w openClu jest to hub 1-Wire.
4. W zakładce **Źródła**, w części „Termometry 1-Wire i symulowane z MQTT”, kliknij „Skanuj”, a potem „Podepnij” przy
   znalezionym czujniku i wybierz hub.
5. Zapisz, w OM użyj „Odśwież moduły”, dodaj czujnik (`ONEW_SENSOR`) do projektu i wyślij projekt.

![Termometry 1-Wire](img/ok-onewire-1280.png)

*Do kroku 4: lista termometrów. Nowy czujnik ma znacznik „nowy” i odnośnik „Podepnij”, podpięty ma „Odepnij”. „Skanuj” jest szary, bo magistrala 1-Wire tej płytki jest wyłączona (termometry na zrzucie pochodzą z kanałów MQTT).*

Jeśli czujnik mierzy z błędem, możesz go skorygować (rozdz. 20).

### Przyciski przez MQTT

1. W **Ustawienia → MQTT** włącz „Łącz z brokerem MQTT”, wpisz adres w postaci `mqtt://192.0.2.10:1883`
   (adres brokera, na przykład Home Assistant), użytkownika i hasło brokera, kliknij „Zapisz”.
2. W zakładce **Moduły** dodaj `IO_MODULE_DIN_8`, jeśli nie masz wolnego.
3. W zakładce **Źródła**, w części „MQTT – kanały”, kliknij „Dodaj wejście”, ustaw typ „binarny” i temat, na przykład
   `example/przycisk-garaz`, kliknij „Zapisz”.
4. Kliknij „Podłącz…” przy kanale, wybierz port DIN 1 i kliknij „Zapisz”.
5. W OM użyj „Odśwież moduły”, przypisz akcję do zdarzenia wejścia DIN1 (na przykład `OnClick`) i wyślij projekt.
6. Sprawdź: wyślij komendę `click` na ten temat z Home Assistant (usługa `mqtt.publish`) albo z programu MQTT
   Explorer.

![Kanał MQTT podłączony do wejścia cyfrowego](img/ok-mqtt-channel-1280.png)

*Kanał binarny „przycisk” podłączony do portu DIN: pod kluczem JSON widać podpowiedź o wartościach i gestach, a rozwinięta „Ostatnia wiadomość” ma przycisk „Podsłuchaj temat lub wklej przykład…”.*

![Okno podsłuchu tematu](img/ok-mqtt-picker-1280.png)

*Okno „Temat i klucz JSON”: wklejenie przykładowej wiadomości albo „Słuchaj” na wybranym temacie, żeby ustawić klucz JSON.*

Kanał podłączony do wejścia cyfrowego przyjmuje cztery komendy opisujące rodzaj naciśnięcia. Komendy pisz małymi
literami:

| Treść wiadomości | Co robi | Czas naciśnięcia |
|---|---|---|
| `click` | jedno szybkie stuknięcie | 0,2 s |
| `short` | przytrzymanie przez chwilę | 1,2 s |
| `long` | długie przytrzymanie | 2,6 s |
| `hold:<s>` | przycisk trzymany `<s>` sekund (liczba całkowita od 1 do 600) | `<s>` s |

openClu robi prawdziwe wciśnięcie i puszczenie wejścia własnym zegarem, więc opóźnienia sieci nie zmieniają czasu.
Moduł wywołuje wtedy wszystkie zdarzenia, które wywołałby prawdziwy przycisk trzymany tak długo: także `OnPress`,
`OnRelease` i `OnValueChange`. Przy domyślnym `HoldDelay` (1 s) `short` i `long` wywołują też `OnHold`, a komenda
`hold:<s>` dłuższa niż 2 s kończy się zdarzeniem `OnLongPress`.

![Czas naciśnięcia przy komendach MQTT](img/diagrams/mqtt-przycisk-czas.svg)

*Oś czasu komend `click`, `short`, `long` i `hold:5` z zdarzeniami, które wywołuje moduł.*

Prostsza metoda zostaje: treść `1` ustawia wejście na stałe jako wciśnięte, a `0` jako puszczone. Wtedy czas
naciśnięcia liczy się od jednej wiadomości do drugiej i zależy od opóźnień w sieci. Zgubiona wiadomość `0` zostawia
wejście wciśnięte, więc do przycisków używaj raczej komend z tabeli.

Najwyżej dwie komendy czekają w kolejce za trwającą; kolejna jest odrzucana. Wiadomość `0` albo `1` przerywa trwającą
komendę i czekające. Gdy kanał zostanie wstrzymany, połączenie z brokerem się zerwie albo openClu przeładuje
ustawienia lub skrypty, trwające naciśnięcie kończy się od razu i wejście nie zostaje wciśnięte.

Przykłady z wiersza poleceń (broker `192.0.2.10`, temat `example/przycisk-garaz`):

```
mosquitto_pub -h 192.0.2.10 -t example/przycisk-garaz -m click
mosquitto_pub -h 192.0.2.10 -t example/przycisk-garaz -m short
mosquitto_pub -h 192.0.2.10 -t example/przycisk-garaz -m long
mosquitto_pub -h 192.0.2.10 -t example/przycisk-garaz -m hold:5
mosquitto_pub -h 192.0.2.10 -t example/przycisk-garaz -m 1
mosquitto_pub -h 192.0.2.10 -t example/przycisk-garaz -m 0
```

Pola kanałów i wszystkie dozwolone wartości: rozdz. 20. Publikowanie stanów wejść i wyjść na MQTT (lustra) i ustawienia
brokera: rozdz. 22.

### Panel SmartPanel na płytce z ekranem

Tylko Waveshare Touch-LCD-4.3. Na openClu może być najwyżej jeden panel.

1. W zakładce **Moduły** dodaj `SMART_PANEL_FM_4` i kliknij „Zapisz”.
2. W OM użyj „Odśwież moduły”.
3. W OM ustaw strony, przyciski i termostat panelu w projekcie i wyślij projekt.
4. Na ekranie płytki pojawia się panel. Port temperatury panelu (`TEMP`) możesz podłączyć do czujnika 1-Wire w zakładce
   Źródła. Porty światła i temperatury bez źródła podają stałe wartości (rozdz. 15.4).

Widok ekranu i gest otwierania ekranu serwisowego: rozdz. 21.

---

## 10. Utrzymanie: aktualizacja, kopia, reset, wycofanie

### Aktualizacja przez sieć

openClu nie sprawdza samo, czy jest nowa wersja: obserwuj stronę
[Releases](https://github.com/maciejs20/openCluPub/releases)
(na GitHubie: Watch → Releases).

1. Pobierz nowy plik `firmware.bin` ze strony Releases (w archiwum zip swojej płytki).
2. Zrób kopię ustawień (niżej).
3. Zaloguj się i wejdź w **Serwis → Aktualizacja firmware**, wybierz plik `firmware.bin` i kliknij „Wgraj”. Jeśli
   strona ostrzega, że plik nie wygląda na firmware openClu, sprawdź, czy wybrałeś `firmware.bin` z archiwum swojej
   płytki. „Wgraj mimo to” jest tylko dla obrazów skompilowanych samodzielnie. Na Waveshare Touch-LCD-4.3 wgraj też
   `assets.bin` w części „Grafika i czcionki”, gdy opis wydania tak mówi.
4. Poczekaj kilka minut. Gdy aktualizacja się skończy, strona przeładuje się z nową wersją w karcie „Urządzenie”. Nowy
   firmware jest potwierdzany po 60 s poprawnej pracy. Jeśli w pierwszej minucie pracy openClu się zawiesi albo
   zrestartuje, samo wraca do poprzedniej wersji.

Aktualizacja zachowuje ustawienia, hasła, klucz projektu, pliki projektu, listę modułów i konfigurację źródeł.
Jeśli wydanie zmienia tablicę partycji, opis wydania ([CHANGELOG.md](../CHANGELOG.md)) mówi to wprost; wtedy wgraj obraz
przez USB (rozdz. 17). Starszą wersję możesz wgrać tak samo, ale po cofnięciu wersji sprawdź ustawienia: nowsza wersja
mogła zmienić ich format. Aktualizacja skryptem `flash.py`: rozdz. 17.

![Aktualizacja firmware w Serwisie](img/ok-ota-1280.png)

*Serwis → „Aktualizacja firmware” i „Grafika i czcionki (assets.bin)”: pole wyboru pliku i przycisk „Wgraj” (szary do wyboru pliku).*

### Kopia ustawień

Serwis → Kopia ustawień → „Pobierz kopię” zapisuje plik `openclu-config.json`, „Przywróć z pliku…” wczytuje go
z powrotem.

- Kopia zawiera: ustawienia (sieć, MQTT, CLU), magistrale, ustawienia pinów i kanałów MQTT i Modbus oraz korektę
  termometrów. Hasło Wi-Fi, Secret Key i hasło MQTT są w niej jawnym tekstem, a hasło administratora tylko jako
  skrót. Przechowuj plik bezpiecznie.
- Kopia nie zawiera: listy modułów i tego, który port modułu jest podłączony do którego źródła, ani projektu z OM.
  Po przywróceniu kopii na nowej płytce dodaj moduły i podłącz porty od nowa, a projekt wyślij z OM.
- Zapisz sobie listę modułów: typ, numer seryjny i podłączone źródła (na przykład zrzutem ekranu zakładki Moduły).
  Projekt w OM jest przypisany do numerów seryjnych modułów, więc po skasowaniu płytki dodaj moduły z tymi samymi
  numerami.
- Kopię przywrócisz tylko na płytce tego samego typu. W obrazie bramki alarmowej kopia zawiera tabelę numerów
  z zakładki Alarm.

### Ustawienia fabryczne

Serwis → Ustawienia fabryczne → „Przywróć fabryczne…” (po zalogowaniu) kasuje sieć, hasła (także administratora)
i wszystkie ustawienia oraz generuje nowy Secret Key. Zostają: klucz projektu, pliki projektu, lista modułów i pliki
źródeł. Klucz projektu zostaje, więc OM powinien dalej rozmawiać z openClu; nowy Secret Key jest potrzebny, gdy
dodajesz CLU do projektu od nowa. Tego zachowania nie sprawdzono na sprzęcie. Płytka z Wi-Fi startuje po resecie jako
punkt dostępowy.

### Zapomniane hasło administratora

Hasła nie da się zresetować przez sieć ani na samym urządzeniu. Jedyna droga:

1. Skasuj pamięć płytki: w ESP Tool kliknij „Erase Flash”, albo w wierszu poleceń `esptool --port <port> erase-flash`.
2. Wgraj obraz jak przy pierwszym uruchomieniu (rozdz. 7, krok 2). Kto kompiluje ze źródeł, może użyć `flash.py`
   z opcją `--erase-all` (rozdz. 17).
3. Płytka startuje jak nowa: ustaw hasło, przywróć ustawienia z kopii (jeśli ją masz), dodaj moduły z tymi samymi
   numerami seryjnymi, podłącz porty i wyślij projekt ponownie z OM.

To kasuje ustawienia i wszystkie pliki, więc regularna kopia ustawień oszczędza dużo pracy.

### Wycofanie openClu

1. Jeśli możesz chcieć wrócić, zrób kopię ustawień i zapisz listę modułów (wyżej).
2. W OM usuń openClu z projektu (CLU i jego moduły) i wyślij projekt do pozostałych CLU. Obiekty i skrypty, które
   odwołują się do modułów openClu, przestaną działać, więc przenieś tę logikę na prawdziwe moduły.
3. Wyczyść płytkę: `esptool --port <port> erase-flash`. Potem wgraj firmware producenta płytki (według jego
   instrukcji) albo inny własny.
4. Wgranie innego produktu tego samego autora przez sieć kasuje dane openClu przy pierwszym starcie nowego
   produktu.

### Dziennik, autotest, zrzut awarii

- Dziennik (Serwis → Dziennik) to bieżący log urządzenia z datą i godziną. Możesz wybrać poziom, szukać w treści,
  wstrzymać dopisywanie, pobrać do pliku i wyczyścić widok.
- Autotest (Serwis → „Uruchom autotest”) sprawdza sprzęt płytki.
- Zrzut pamięci z awarii (Serwis) jest widoczny tylko po awarii. Dołącz go do zgłoszenia (rozdz. 13).

![Dziennik w Serwisie](img/ok-system-1280.png)

*Serwis → Dziennik: wpisy z datą, godziną i poziomem (I – informacja, W – ostrzeżenie), z filtrem poziomu, polem szukania i przyciskami „Wstrzymaj”, „Pobierz”, „Wyczyść”.*

---

## 11. Co oznaczają komunikaty na stronie Przegląd

Na górze strony Przegląd jest nagłówek stanu. Ma trzy wartości:

| Nagłówek | Znaczenie |
|---|---|
| „Wszystko działa.” | nie ma żadnej aktywnej usterki |
| „openClu działa, ale wymaga uwagi.” | są ostrzeżenia; płytka pracuje, ale coś trzeba sprawdzić |
| „openClu ma usterkę.” | jest błąd albo usterka krytyczna; część funkcji nie działa |

Obok niego, na liście, każda nieprawidłowość ma jeden wiersz z krótkim opisem i wagą: ostrzeżenie (żółty), błąd
i usterka krytyczna (czerwony). Ten sam spis widać pod adresem `http://<adres openClu>/health/ready`. Teksty wierszy
są takie, jakie pokazuje strona: część z nich nie ma polskich liter. Najczęstsze:

| Tekst na stronie | Co to znaczy i co zrobić |
|---|---|
| „openClu nie jest w sieci Wi-Fi” | płytka działa jako punkt dostępowy; kliknij „Wybierz sieć” i wpisz swoją sieć |
| „Brak hasla administratora” | nie ustawiłeś hasła; ustaw je na pierwszym ekranie |
| „Ethernet: brak kabla”, „Ethernet bez adresu IP (DHCP)” | sprawdź kabel i serwer DHCP routera |
| „Brak Secret Key”, „Brak klucza projektu z OM” | nie dodałeś jeszcze openClu do projektu w OM; zrób to (rozdz. 7, krok 4) |
| „Zaden projekt CLU nie dziala” | nie wysłałeś jeszcze projektu z OM |
| „CLU w trybie awaryjnym” | skrypt się nie wczytał; sprawdź dziennik; zwykle projekt zawiera obiekt, którego openClu nie ma (rozdz. 12) |
| „Obiekty bez wtyczki openClu” | projekt z OM używa obiektu, którego openClu nie obsługuje; taki obiekt nic nie robi |
| „Moduly spoza listy urzadzen” | projekt używa modułów, których nie dodałeś na stronie Moduły |
| „Lista modulow odrzucona” | plik listy modułów był uszkodzony; openClu pracuje na liście domyślnej, następny zapis nadpisze plik |
| „Pamiec plikow sformatowana przy starcie” | system plików się nie zamontował i został sformatowany; przywróć kopię i wyślij projekt ponownie |
| „Brak polaczenia z brokerem MQTT” | sprawdź adres brokera, użytkownika i hasło w Ustawienia → MQTT |
| „Korekta termometrow 1-Wire nie dziala” | plik korekty jest uszkodzony; odczyty przechodzą bez korekty |
| „Ostatni restart byl awaria” | płytka zrestartowała się po awarii; pobierz zrzut z Serwisu i zgłoś go (rozdz. 13) |
| „Malo wolnej pamieci RAM” | za dużo modułów, kanałów albo skryptów jak na płytkę |

Usterek jest znacznie więcej niż w tabeli. Pełna lista kodów, tekstów i wag: `GET /api/faults/catalog` i
[architektura.md](architektura.md). Pod nagłówkiem są karty z danymi: CLU, Urządzenie, Sieć, RAM i PSRAM, Stan źródeł,
Sprzęt i zadania.

![Przegląd w trybie punktu dostępowego](img/ap-status-1280.png)

*Przegląd, gdy płytka działa jako punkt dostępowy: ostrzeżenie „openClu nie jest w sieci Wi-Fi” z przyciskiem
„Wybierz sieć”. Zrzut pochodzi ze starszej wersji strony.*

---

## 12. Najczęstsze pytania i rozwiązywanie problemów

**Nie widzę punktu dostępowego openClu-XXXX.**
Punkt wyłącza się 120 s po ustawieniu hasła i połączeniu z siecią. Jeśli sieć zniknie, punkt włączy się po
5 minutach (ustawienie „Punkt dostępowy”: „Gdy brak sieci (po 5 min)”). Na płytce z ekranem można go włączyć od
razu przyciskiem „Uruchom punkt dostępowy” na ekranie serwisowym. Płytki z Ethernetem (KC868-A2v3, KC868-A8) nie
mają punktu dostępowego.

**Płytka z Ethernetem nie odpowiada pod żadnym adresem.**
Sprawdź, czy w sieci działa serwer DHCP i czy płytka jest na liście urządzeń routera. Bez adresu płytka
z ustawieniami fabrycznymi po 60 s przechodzi w tryb serwisowy i dalej czeka na DHCP. Gdy adres się pojawi, wejdź
w Ustawienia → Sieć i kliknij „Zapisz”.

**OM nie znajduje openClu.**
Sprawdź, czy komputer z OM jest w tej samej podsieci, czy zapora przepuszcza UDP, czy strona Przegląd nie zgłasza
błędu CLU (na przykład nieważny Secret Key) i czy emulacja działa. Na płytkach z Ethernetem w trybie serwisowym CLU
nie startuje.

**Projekt nie wczytuje się, płytka restartuje się w tryb awaryjny.**
Błąd skryptu kończy się trybem awaryjnym, jak w CLU. Sprawdź dziennik i stronę Przegląd. Częsta przyczyna:
projekt zawiera obiekt klasy, której openClu nie ma (moduł spoza katalogu, rozdz. 15.2). Taki obiekt nic nie robi.

**Moduł w OM ma napięcie 24 V, choć nic nie mierzę.**
To zamierzone: brak pomiaru nie może wyglądać dla CLU jak awaria (rozdz. 15.4).

**Wejście z MQTT reaguje natychmiast, mimo ustawionego `Inertion` (czas filtrowania drgań styków wejścia).**
Tak działa openClu: filtr dotyczy tylko wejść z pinów (rozdz. 15.4).

**Nie mogę podłączyć MQTT do modułu na płytce KC868.**
Moduł wbudowany ma stałe połączenia z zaciskami płytki. Na KC868-A2v3 dodaj nowy moduł i podłącz źródło do niego.
Na KC868-A8 zestaw modułów jest zamknięty.

**Pliki projektu przepadły po starcie („pliki zresetowane”).**
System plików nie dał się zamontować i został sformatowany. Przywróć kopię ustawień, ustaw moduły i wyślij projekt
ponownie z OM.

**Przeglądarka: „Header fields are too long”.**
Rozdz. 7, krok 3.

**Po aktualizacji wróciła stara wersja.**
Nowy firmware nie przepracował 60 s bez awarii i openClu wróciło do poprzedniego. Sprawdź dziennik i zrzut pamięci.

**Plik z aktualizacją jest odrzucany.**
Strona odrzuca plik innej płytki albo plik, który nie wygląda na firmware openClu. Wybierz `firmware.bin` z archiwum
swojej płytki (rozdz. 10).

**Zablokowane logowanie.**
Po 5 błędnych hasłach z jednego adresu trzeba odczekać 5 minut.

**Po restarcie openClu muszę logować się od nowa.**
Tak ma być. Sesje kończą się przy każdym restarcie.

**Zapomniałem hasła administratora.**
Rozdz. 10, „Zapomniane hasło administratora”.

**Adres `openclu.local` nie działa.**
openClu nie rozgłasza nazwy przez mDNS. Użyj adresu IP albo nazwy `openclu`, jeśli router rozwiązuje nazwy urządzeń
z DHCP.

**Czy mogę dodać moduł przekaźnikowy albo roletowy?**
Nie. Katalog modułów jest ograniczony (rozdz. 15.2). Wejścia i wyjścia płytki obsługuje moduł `IO_MODULE_DIN_8`.

**Czujnik 1-Wire nie jest znajdowany albo znika.**
Sprawdź rezystor 4,7 kΩ (poza KC868-A2v3), osobne zasilanie czujnika, długość i topologię kabla (jedna linia,
nie gwiazda). openClu uznaje czujnik za zgubiony po 3 nieudanych odczytach co 60 s. Odczyt 85 °C albo −127 °C to
zwykle błąd zasilania lub kabla.

**Urządzenie Modbus nie odpowiada.**
Sprawdź adres urządzenia, numer rejestru (rejestry liczy się od 0: numer z instrukcji urządzenia minus 1), przewody
A i B (mogą być zamienione), terminator 120 Ω na końcach linii oraz prędkość i parzystość magistrali (rozdz. 20).

**Zegar pokazuje zły czas.**
Strefę czasową i serwer NTP ustawia projekt z OM, nie strona openClu (rozdz. 22). Sprawdź, czy projekt został
wysłany.

---

## 13. Zgłaszanie błędów

Zgłoszenie powinno zawierać:

- wersję firmware i nazwę środowiska (strona Przegląd, karta „Urządzenie”),
- płytkę i rodzaj obrazu (pełny, LITE, moduł TF-Bus, bramka alarmowa),
- opis: co zrobiono, czego oczekiwano, co się stało,
- fragment dziennika (Serwis → Dziennik → „Pobierz”) i cały tekst ze strony `http://<adres openClu>/health/ready`,
- przy awarii: zrzut pamięci (Serwis → Zrzut pamięci z awarii). Jeśli kompilowałeś firmware sam, dołącz też
  `firmware.elf` z katalogu tej wersji; przy obrazie z Releases wystarczy wersja i nazwa środowiska,
- przy problemie z OM: wersję OM i, jeśli to możliwe, uproszczony projekt, który problem odtwarza.

Przed wysłaniem usuń z dziennika i plików dane prywatne: hasła, Secret Key, adresy i nazwy swojej sieci.

Zgłoszenia: zakładka Issues repozytorium <https://github.com/maciejs20/openCluPub/issues>.

---

# Część II – opis szczegółowy

## 14. Zasada działania i rodzaje obrazu

### 14.1 Główne założenie: dokładnie jak CLU

openClu ma zachowywać się dokładnie jak oryginalne CLU. Każda różnica wobec oryginału jest opisana w rejestrze
odstępstw (rozdz. 15.4). Gdy brakuje danych (np. pomiaru napięcia zasilania modułu), openClu podaje stałą wartość,
którą CLU uzna za poprawną (np. 24,0 V), a nie zero, które CLU odczytałoby jako awarię.

openClu nie ma własnej logiki poza tym, co robi CLU, moduły i projekt z OM. Nie subskrybuje samo z siebie
innych CLU i nie dodaje automatyzacji. Cała logika instalacji powstaje w OM, jak w zwykłym CLU.

Funkcje zarządzania, których CLU nie ma (strona WWW i API, punkt dostępowy konfiguracji, aktualizacje przez sieć,
MQTT i pozostałe źródła), działają obok emulacji. OM i skrypty Lua ich nie widzą.

### 14.2 Budowa w skrócie

```
            Object Manager / inne CLU (UDP 1234, TFTP, telnet)
                              │
        ┌─────────────────────┴──────────────────────┐
        │  openClu (ESP32-S3)                         │
        │  ┌──────────────┐   ┌────────────────────┐  │
        │  │ emulacja CLU │──▶│ interpreter Lua 5.3│  │
        │  │ (protokół,   │   │ om.lua, user.lua   │  │
        │  │  klucze, FS) │   └─────────┬──────────┘  │
        │  └──────────────┘             │              │
        │              obiekty CLU i moduły TF-Bus     │
        │                    (symulowane)              │
        │                         │                    │
        │      wtyczki źródeł: ESP32, PCF857x, 1-Wire, │
        │      RS485/Modbus, MQTT                      │
        │  sieć (Wi-Fi/Ethernet) · WWW · ekran · OTA   │
        └──────────────────────────────────────────────┘
```

- Sprzęt: ESP32-S3 z 16 MB flash i 8 MB PSRAM. PSRAM jest wymagana we wszystkich obrazach poza LITE.
- Zadania: Firmware działa na FreeRTOS jako zestaw zadań o stałych priorytetach i rdzeniach: osobne zadanie
  dla sieci, dla ekranu, dla emulacji CLU z interpreterem Lua, dla serwera WWW i dla wtyczek. Każde zadanie jest
  pilnowane przez watchdog. Awaria jednego podsystemu nie zatrzymuje reszty. Jest zgłaszana na stronie Przegląd
  i w `/health/ready`.
- Emulacja CLU wobec OM: Wykrywanie i przyjęcie do projektu przez OM (UDP 1234, szyfrowanie AES-128,
  TFTP na porcie 69 do wgrywania plików), obiekt CLU, Storage, cechy użytkownika, zdarzenia, pętla `SYSTEM.Loop`,
  wywołania między CLU, `clientRegister`/`clientReport`, odświeżanie modułów, konsola serwisowa telnet (port 24).
- Moduły TF-Bus: W pełnym obrazie i w LITE openClu nie ma fizycznej magistrali TF-Bus. Moduły są wirtualne:
  ich listę ustawia się na stronie WWW (zakładka „Moduły”), a openClu zgłasza je OM w pliku `config.txt` jak moduły
  podłączone do magistrali. Najwyżej 48 modułów i 160 czujników 1-Wire w tabeli obiektów, jak w CLU (fizycznie do 20
  na magistralę, rozdz. 16.1). Na KC868-A8 (LITE): 2 moduły
  i 20 czujników.
- Obiekty i Lua: OM generuje `om.lua` (i ewentualnie `user.lua`), które openClu wykonuje we własnym
  interpreterze Lua 5.3, tak jak CLU. Obiekty wirtualne CLU (Timer, Storage, Scheduler, Calendar, Thermostat,
  PresenceSensor itd.) mają swoje implementacje.
- Wtyczki (źródła): Port modułu wiąże się z kanałem wtyczki. Wtyczki są wbudowane w firmware: `esp32` (piny
  sterownika), `pcf857x` (ekspandery I2C), `onewire`, `rs485` z `modbus` i `mqtt`. Nie dodaje się ich ani nie
  usuwa. Magistrale i ekspandery dodaje się w zakładce „Płytka”, MQTT włącza się w „Ustawieniach”. Kanał ma
  identyfikator `<wtyczka>/<kanał>`, np. `esp32/gpio6`.

### 14.3 Rodzaje obrazu

| Rodzaj | Katalog w `bin/` | Co robi | Wymagania |
|---|---|---|---|
| pełny | `full` | pełna emulacja CLU z interpreterem Lua i wszystkimi źródłami dostępnymi na płytce | ESP32-S3 z PSRAM |
| LITE | `lite` | emulacja CLU bez interpretera Lua: projekt z OM przetwarza statyczny silnik, zestaw modułów jest stały | klasyczny ESP32 bez PSRAM (Kincony KC868-A8) |
| moduł TF-Bus | `tfbus` | openClu nie udaje CLU, tylko jeden moduł TF-Bus podłączony do prawdziwego CLU (ALFA: na razie tylko nasłuchuje magistrali) | ESP32-S3 z nadajnikiem RS485 na płytce |
| bramka alarmowa | `gatealarm` | openClu udaje bramkę `CLU_GATE_ALARM` z obiektami Satel zasilanymi z centrali beWave przez MQTT (rozdz. 23) | ESP32-S3 z PSRAM (DevKitC, Waveshare RS485-CAN, KC868-A2v3) |

Nazwa środowiska kompilacji ma postać `<płytka>-n<flash>[r<psram>][-tfbus|-gatealarm]`, np.
`waveshare-s3-lcd43-n16r8` albo `waveshare-s3-rs485can-n16r8-tfbus`.

LITE nie obsługuje między innymi: interpretera Lua i `user.lua`, obiektów wirtualnych, zapytań `req:` spoza
statycznej gramatyki i ramek TCP powyżej 2 KB (odstępstwa A-100…A-107). Zmienne użytkownika w LITE działają. Działają
też zdarzenia wejść DIN, ustawianie wyjść DOUT z OM i czujniki 1-Wire na stałym hubie. Projekt z elementem, którego
silnik statyczny nie zna, wczytuje się częściowo, a strona Przegląd pokazuje usterkę (odstępstwa A-100…A-107).

ALFA: komunikacja z CLU po magistrali TF-Bus zamiast przez sieć jest zaimplementowana wstępnie i nie była
testowana. Autor włączy ją i dokończy, jeśli będzie zainteresowanie. Obraz jest budowany tylko dla płytki Waveshare
ESP32-S3-RS485-CAN i na razie wyłącznie nasłuchuje magistrali. Kod emulacji `SMART_PANEL_FM_4` po TF-Bus jest w
repozytorium, ale żadne środowisko go nie buduje.

### 14.4 Czego openClu nie robi

- Nie emuluje Z-Wave. Nie ma obiektów Z-Wave, a metody Z-Wave obiektu CLU zwracają `nil`.
- Nie obsługuje modułów TF-Bus 1.0 ani DALI (`DALI_MASTER`, `DALI_GEAR`, `DALI_GEAR_DT8`).
- Nie aktualizuje firmware CLU ani modułów z OM. Ma własną aktualizację, a ramki aktualizacji z OM ignoruje.
- Nie łączy się z chmurą producenta ani z aplikacją mobilną. Statystyki (`StatisticState`, `Load`) są tylko
  zapisywane.
- Nie dodaje własnej logiki ani własnych plików interfejsu dla OM.
- W pełnym obrazie nie ma fizycznej magistrali TF-Bus. Nie podłączysz do openClu prawdziwego modułu TF-Bus.
- 1-Wire działa tylko jako czujniki `ONEW_SENSOR` przypisane do modułu-huba.

## 15. Zgodność z CLU i odstępstwa

### 15.1 Współczynnik zgodności

Zgodność jest liczona dla płytek S3 z Lua jako
`(pełne + 0,5 × częściowe) / elementy w zakresie × 100 %`. Elementy w zakresie to wszystkie poza elementami
„poza zakresem”. Szczegóły: [zgodnosc.md](zgodnosc.md).

| Obszar | Zgodność | Elementy w zakresie | Pełne / częściowe | Poza zakresem |
|---|---|---|---|---|
| Usługi sieciowe i protokół | 96 % | 45 | 41 / 4 | 12 |
| Konsola telnet CLU (port 24) | 71 % | 39 | 19 / 17 | 9 |
| Obiekt CLU (klasa 0) | 99 % | 47 | 46 / 1 | 6 |
| Środowisko Lua | 98 % | 40 | 38 / 2 | 0 |
| Obiekty wirtualne CLU | 83 % | 21 | 14 / 7 | 1 |
| Moduły TF-Bus | 13 % | 36 | 2 / 5 | 3 |
| Pliki CLU na `a:` i `m:` | 94 % | 17 | 15 / 2 | 3 |
| Zachowania i limity | 98 % | 22 | 21 / 1 | 1 |
| Razem | 81 % | 267 | 196 / 39 | 35 |

Znaczenie statusów:

- **pełne** – działa jak w oryginale,
- **częściowe** – działa, ale część zachowania lub limit się różni,
- **zaślepka** – przyjmuje wywołania, ale nic nie robi,
- **brak** – nie ma,
- **poza zakresem** – świadomie wyłączone z projektu.

Stan z wersji 1.13.2. Statusy ocenia autor na podstawie analizy i pomiarów, a nie testu porównawczego z OM. Rdzeń CLU
(protokół, obiekt CLU, Lua, pliki, obiekty wirtualne) jest prawie kompletny. Największa luka to katalog
modułów TF-Bus.

### 15.2 Moduły TF-Bus

| Moduł | Status | Uwagi |
|---|---|---|
| `IO_MODULE_DIN_8` (fwApi 02) – DIN×8, DOUT×8, PowerSupplyVoltage | częściowe | główny moduł do wiązania z pinami; wersja fwApi 01 nie jest oferowana |
| `ANALOG_DIN` – AnalogIN×7, AnalogOUT×4 | częściowe | AnalogOUT bez kalibracji przetwornika modułu |
| `DIGITAL_INPUT_MINI_FM` – DIN×2 | częściowe | |
| `SMART_PANEL_FM_4` – panel z ekranem | częściowe | najwyżej jeden na openClu, tylko na płytce z ekranem |
| czujnik 1-Wire `ONEW_SENSOR` na hubie | częściowe | do 20 czujników na hub |
| limit 48 modułów, 160 czujników 1-Wire w tabeli obiektów | pełne | na płytkach S3; fizycznie do 20 czujników na magistralę |
| `RELAY_FM`, `RELAY_DIN_2/4`, `DIGITAL_IN_DIN`, `DIGITAL_IN_FM` | brak | planowane jako pierwsze |
| `ROLLER_SH_DIN`, `ROLLER_SH_DIN_3`, `ROLLER_SH_DIN_4`, `ROLLER_SH_FM` | brak | planowane |
| `DIMMER_MOSFET_DIN/FM`, `LED_RGBW_DIN/FM` | brak | planowane |
| `TOUCH_PANEL_FM_4/8` (także „PLUS”) | brak | planowane |
| `MULTISENSOR`, `RS232_CONTROLLER_DIN`, `GRENTON_SWITCH_FM` | brak | |
| moduły TF-Bus 1.0, DALI | brak / poza zakresem | nie będą oferowane |
| Z-Wave, moduły wewnętrzne CLU Wi-Fi | poza zakresem | |

### 15.3 Pozostałe obszary w skrócie

- Usługi sieciowe i protokół (96 %): Wykrywanie przez OM, nadawanie adresu, klucze (fabryczny, prywatny
  z Secret Key, projektu), wgrywanie plików przez TFTP, monitorowanie cech, wywołania między CLU. Różnice: ramki
  aktualizacji firmware, generowania certyfikatów i pomiarów są ignorowane, a datagram powyżej ok. 1472 B nie
  jest obsługiwany.
- Konsola telnet, port 24 (71 %): Większość poleceń serwisowych (`ipconfig`, `lsmod`, `mem`, `setsn` …)
  działa. Część różni się szczegółami: `mem` nie testuje pamięci flash, `msg_debug` wypisuje odszyfrowane ramki,
  ale bez debugowania MQTT. `gen_cert` jest zaślepką: odpowiada komunikatem błędu i nic nie generuje.
- Obiekt CLU (99 %): Prawie wszystkie cechy i metody. `BusVoltage` to stała 24,0 V.
- Środowisko Lua (98 %): Lua 5.3, biblioteki jak w CLU. `require` szuka też na `m:`. `SYSTEM.Wait` poza
  korutyną blokuje najwyżej 30 s.
- Obiekty wirtualne (83 %): Klasy wirtualne CLU mają status pełny według analizy autora; części zachowań nie
  potwierdzono na prawdziwym CLU. Częściowe są klasy tożsamości GATE
  (Modbus), bo nie były sprawdzone na prawdziwym GATE.
- Pliki `a:` i `m:` (94 %): Wolumin `m:` jest trzymany w pamięci flash i przetrwa restart. W CLU jest to
  dysk RAM o rozmiarze 6 MB.

### 15.4 Znane odstępstwa od CLU

Pełny rejestr: [odstepstwa.md](odstepstwa.md). Najważniejsze dla użytkownika:

- Zasilanie i magistrala: Moduły z obiektem `PowerSupplyVoltage` zawsze podają 24,0 V. `BusVoltage` CLU to
  też 24,0 V. Nie ma czego mierzyć, a 0 V CLU uznałoby za awarię.
- `Connected` modułu jest `true` dla każdego modułu na liście openClu.
- Restart skryptów zamiast procesora: `req_reset` przeładowuje skrypty Lua, a nie restartuje procesora.
  `Uptime` nie jest zerowany.
- Błąd wczytania skryptu restartuje całą płytkę w tryb awaryjny, jak ścieżka `bad_m.lua` w CLU.
- Wolumin `m:` jest w pamięci flash zamiast w RAM.
- Porty bez źródła podają stałe wartości: temperatura panelu 21,0 °C, światło 0 %, AnalogIN 0 V.
- 1-Wire: Czujniki przypisuje do huba użytkownik (CLU dopasowuje je sam). openClu czyta magistralę co 60 s,
  wartość to średnia z 3 poprawnych odczytów, a czujnik jest uznany za zgubiony po 3 nieudanych cyklach. openClu
  przyjmuje też DS18S20 i DS1822 (huby Grentona tylko DS18B20). Najwyżej 20 czujników na hub. Odczyt można
  skorygować osobno dla każdego czujnika (rozdz. 20), czego CLU nie ma.
- Wejścia DIN z MQTT nie przechodzą przez filtr `Inertion` modułu. Wejścia z pinów przechodzą.
- Z-Wave nie jest emulowany.
- Moduły spoza katalogu (TF-Bus 1.0, DALI) nie są oferowane. Obiekt klasy, dla której openClu nie ma
  implementacji, zwraca `nil`. Projekt OM z takim obiektem się nie wczyta.
- SmartPanel zgłasza się jako firmware 7.0.3 / API 7, a jego strona termostatu działa jak w firmware 7.0.6.
  Czcionki ekranu są własne (DejaVu Sans) i mogą różnić się o 1–2 px. Dotknięcie przycisku może dotrzeć do
  250 ms później niż na module.
- Wykrywanie z innej podsieci nie zmienia adresu openClu. CLU nadałoby sobie adres w podsieci OM.
- Kilka błędów CLU nie jest odtwarzanych (zawieszenia, zapis śmieci do hasła przy `setsn`, nieskończone
  pętle). openClu zachowuje się w tych miejscach poprawnie.
- Usługi własne (WWW, API, punkt dostępowy, aktualizacja przez sieć, źródła) są dodatkiem niewidocznym dla OM.

### 15.5 Plan prac

Kolejność według wagi:

1. **Moduły TF-Bus**, jedyna duża luka: najpierw proste moduły (`RELAY_FM`, `RELAY_DIN_2/4`, `DIGITAL_IN_DIN`,
   `DIGITAL_IN_FM`), potem rolety (`ROLLER_SH_DIN_3`), oświetlenie (ściemniacze, LED RGBW), panele dotykowe
   `TOUCH_PANEL_FM_4/8`, na końcu `MULTISENSOR`.
2. Konsola na porcie 24 (m.in. `gen_cert`).
3. Klasy GATE (Modbus): sprawdzenie na prawdziwym urządzeniu.
4. Datagramy powyżej ok. 1472 B.
5. Sprawdzenie na prawdziwych modułach i na płytkach, które dotąd były tylko kompilowane.

Kolejność może się zmieniać. Bieżący stan opisuje plik [CHANGELOG.md](../CHANGELOG.md).

## 16. Sprzęt: możliwości i limity płytek

Szczegóły: [HARDWARE.md](../HARDWARE.md) i [targets.md](targets.md).

| Płytka | Środowisko | Rodzaj obrazu | Układ, flash, PSRAM | Ekran | Sieć |
|---|---|---|---|---|---|
| Waveshare ESP32-S3-Touch-LCD-4.3 | `waveshare-s3-lcd43-n16r8` (domyślne) | pełny | ESP32-S3, 16 MB / 8 MB | 4,3″ 800×480 RGB, dotyk GT911 | Wi-Fi |
| ESP32-S3-DevKitC-1 N16R8 | `esp32s3-devkit-n16r8`, `esp32s3-devkit-n16r8-gatealarm` | pełny, bramka alarmowa | ESP32-S3, 16 MB / 8 MB | brak | Wi-Fi |
| Waveshare ESP32-S3-RS485-CAN | `waveshare-s3-rs485can-n16r8`, `waveshare-s3-rs485can-n16r8-tfbus`, `waveshare-s3-rs485can-n16r8-gatealarm` | pełny, moduł TF-Bus, bramka alarmowa | ESP32-S3R8, 16 MB / 8 MB | brak | Wi-Fi |
| Kincony KC868-A2v3 | `kc868-a2v3-n16r8`, `kc868-a2v3-n16r8-gatealarm` | pełny, bramka alarmowa | ESP32-S3, 16 MB / 8 MB | OLED 128×64 (ekran serwisowy) | Ethernet W5500 |
| Kincony KC868-A8 V1.4 | `kc868a8-n4` | LITE | ESP32, 4 MB / brak | brak | Ethernet LAN8720 |

Na sprzęcie sprawdzone są Kincony KC868-A2v3 (do wersji 1.32.1) i Waveshare ESP32-S3-Touch-LCD-4.3 (do wersji 1.32.x);
nowsze wersje przechodzą najpierw testy automatyczne. Obrazy dla ESP32-S3-DevKitC-1,
Waveshare RS485-CAN i KC868-A8 oraz wszystkie obrazy bramki alarmowej są tylko kompilowane i sprawdzane testami
automatycznymi.

### 16.1 Co openClu obsługuje na każdej płytce

| Funkcja | Touch-LCD-4.3 | DevKitC | RS485-CAN | KC868-A2v3 | KC868-A8 |
|---|---|---|---|---|---|
| ekran, dotyk, SmartPanel, uśpienie, podświetlenie | tak | – | – | ekran OLED serwisowy | – |
| Wi-Fi i punkt dostępowy konfiguracji | tak | tak | tak | – | – |
| Ethernet | – | – | – | W5500 (SPI) | LAN8720 (RMII) |
| MQTT | tak | tak | tak | tak | tak |
| MQTT z TLS (tylko przez API, strona oferuje `mqtt://`) | tak | tak | tak | tak | – |
| powiadomienia o usterkach przez MQTT (rozdz. 24) | tak | tak | tak | tak | – |
| 1-Wire, ekspander I2C | tak | tak | tak | tak | tak |
| RS485, Modbus, wartość ADC | tak | tak | tak | tak | – |
| interpreter Lua | tak | tak | tak | tak | – (silnik statyczny) |
| zegar RTC na płytce | – | – | PCF85063 | DS3231 | – |

Limity:

| Limit | Płytki z ESP32-S3 | KC868-A8 (LITE) |
|---|---|---|
| moduły | 48 | 2 (stały zestaw) |
| czujniki 1-Wire na magistralach (do 20 na magistralę i na hub) | Touch-LCD-4.3: 20; DevKitC, RS485-CAN, KC868-A2v3: do 80 (cztery magistrale) | 20 |
| czujniki w CLU (razem z termometrami z MQTT) | 160 | 20 |
| kanały pinów ESP32 | 8 (KC868-A2v3: 12) | 6 |
| ekspandery PCF857x | 10 | 2 |
| kanały MQTT | 16 | 4 |
| kanały Modbus | 32 | brak |

Na KC868-A8 kanały MQTT, piny i ekspandery można dodać, ale nie da się ich podłączyć do portów modułów (zestaw modułów
jest zamknięty).

Szczegóły płytek:

- **Waveshare Touch-LCD-4.3.** RS485 na płytce (SP3485, GPIO15/16), 1-Wire na GPIO6 (złącze Sensor). Dla źródeł
  dostępne są GPIO6 oraz GPIO11–13, dopóki funkcja microSD jest w domyślnym trybie `gpio`. Ekran pokazuje
  SmartPanel (`SMART_PANEL_FM_4`) albo ekran serwisowy. Firmware wgrywa się przez złącze USB-C „UART” (mostek
  CH343P, z automatycznym resetem).
- **ESP32-S3-DevKitC-1 N16R8.** Bez ekranu. 26 pinów złącza dostępnych dla źródeł. RS485 przez zewnętrzny
  nadajnik 3,3 V (domyślnie UART1 TX 17 / RX 18 / DE 16, wyłączony). 1-Wire na GPIO4.
- **Waveshare ESP32-S3-RS485-CAN.** Izolowany SP3485 (TX 17 / RX 18 / DE 21), zegar RTC, piny GPIO1–14
  (złącza J4, P1), 1-Wire na GPIO4.
- **Kincony KC868-A2v3.** Ethernet W5500, dwa przekaźniki i dwa wejścia na płytce, RS485 (TX 7 / RX 15), dwie
  magistrale 1-Wire (GPIO18, GPIO8). OLED 128×64 pokazuje ekran serwisowy przez 5 minut po starcie i 5 minut po
  naciśnięciu przycisku S2. Pierwszy moduł `IO_MODULE_DIN_8` jest modułem wbudowanym płytki: jego cztery porty są
  na stałe połączone z przekaźnikami K1, K2 i wejściami DI1, DI2 (rozdz. 20).
- **Kincony KC868-A8 (LITE).** Ekspandery PCF8574 (wejścia DI1–DI8, przekaźniki K1–K8), 1-Wire na GPIO14, tylko
  Ethernet z DHCP. Zestaw modułów jest stały.

### 16.2 Wymagania

- ESP32-S3 z 16 MB flash i 8 MB PSRAM (octal) dla obrazu pełnego i dla modułu TF-Bus. PSRAM nie jest wymagana
  tylko w LITE.
- Do 1-Wire: rezystor podciągający 4,7 kΩ między linią danych a 3,3 V. Czujniki z osobnym zasilaniem, bez trybu
  pasożytniczego.
- Do RS485: nadajnik 3,3 V (MAX3485, SP3485) z automatycznym kierunkiem albo pinem DE, terminator 120 Ω na obu
  końcach linii i wspólna masa. Nadajnik 5 V wymaga konwertera poziomów na RX.

## 17. Kompilacja ze źródeł i wgrywanie

### 17.1 Gotowe obrazy albo kompilacja ze źródeł

**Gotowe obrazy.** Nie musisz niczego kompilować: pobranie obrazu opisuje rozdz. 7, krok 1. Archiwum zawiera
`firmware.bin`, bootloader, tablicę partycji, `boot_app0.bin`, na Waveshare Touch-LCD-4.3 także `assets.bin` (czcionki
i grafika ekranu), plik `flash_args` z adresami i `FLASH_USB.txt` z opisem. Wgranie opisuje rozdz. 17.2, a aktualizację
właściwego openClu rozdz. 10. Do kompilacji ze źródeł wracasz tylko, gdy chcesz zmieniać kod.

**Kompilacja ze źródeł.** Wymagania:

- Python 3 i git.
- [PlatformIO](https://platformio.org/): polecenie `pio` (instalacja: `pip install platformio`) albo rozszerzenie
  „PlatformIO IDE” do VS Code.
- Platformę pioarduino 55.03.38 (Arduino 3.3.8 / ESP-IDF 5.5.4) i własny pakiet SDK `esp32-3.3.8-h-panel.6`
  z publicznego repozytorium `maciejs20/idf-sdk-openclu` PlatformIO pobiera samo. Suma SHA-256 pakietu jest
  sprawdzana przed każdą kompilacją. Pierwsza kompilacja pobiera około 1–2 GB, więc trwa dłużej niż następne.
- Kompilator C++23 (`gnu++2b`) dostarcza platforma. Do testów na komputerze potrzebny jest `g++`.
- **Windows:** włącz długie ścieżki (raz, jako administrator). Bez tego rozpakowanie bibliotek ESP-IDF kończy się
  błędem `FileNotFoundError`:
  ```
  reg add HKLM\SYSTEM\CurrentControlSet\Control\FileSystem /v LongPathsEnabled /t REG_DWORD /d 1 /f
  ```
  Polecenia `pio` uruchamiaj w PowerShellu albo w terminalu VS Code. Instalator narzędzi ESP-IDF nie działa
  w Git Bash/MSYS.

Pobranie źródeł:

```
git clone --recurse-submodules https://github.com/maciejs20/openCluPub.git
cd openCluPub
```

Katalog `platform/` to podmoduł ze wspólną bazą (publiczne repozytorium espPlatformPub). Po klonowaniu bez
`--recurse-submodules` jest pusty. Uzupełnisz go poleceniem `git submodule update --init`.

Jeśli projekt leży na udziale sieciowym albo wynik kompilacji ma trafić w inne miejsce, skopiuj
`platformio_local.ini.example` jako `platformio_local.ini` i ustaw w nim lokalny `workspace_dir`.

Kompilacja:

| Co | Polecenie |
|---|---|
| wszystkie płytki | `bash platform/scripts/build/build_all.sh` |
| jedna płytka (Waveshare, domyślna) | `pio run -e waveshare-s3-lcd43-n16r8` |
| inna płytka | `pio run -e esp32s3-devkit-n16r8` |
| testy logiki na komputerze | `pio test -e native` |

`build_all.sh` wypisuje jedną linię na płytkę (OK/FAIL, zużycie RAM i flash). Wszystkie płytki, także
`kc868a8-n4`, powinny dać OK.

Gotowe obrazy trafiają do `bin/<lite|full|tfbus|gatealarm>/<env>/<wersja>/`:

- `firmware.bin` – do aktualizacji przez sieć,
- bootloader, tablica partycji, `assets.bin` (czcionki i grafika ekranu), `flash_args`, `upload.sh`, `target.json`,
  `FLASH_USB.txt` – komplet do wgrania przez USB,
- `firmware.elf` – do analizy zrzutów pamięci po awarii.

Numer wersji pochodzi z pierwszego nagłówka `CHANGELOG.md`. Obraz nie zawiera żadnej sieci Wi-Fi ani hasła.
Ustawia się je po pierwszym uruchomieniu.

### 17.2 Wgrywanie

Pierwsze wgranie zawsze przez USB; kroki i złącza każdej płytki: rozdz. 7, krok 2. Waveshare Touch-LCD-4.3 ma mostek
USB-UART CH343P (na starszych systemach może być potrzebny sterownik CH34x/CH343 producenta układu). Waveshare RS485-CAN
i Kincony KC868-A2v3 nie mają mostka: USB-C idzie wprost do natywnego USB układu ESP32-S3 (na macOS port
`/dev/cu.usbmodem*`) i sterownik nie jest potrzebny. Samo USB-C może nie zasilać KC868-A2v3: wgrywaj z podłączonym
zasilaniem 12/24 V. Przy zwykłym wgrywaniu nie używaj „Erase Flash”; kasowanie służy do odzyskania zapomnianego hasła
(rozdz. 10).

**Z gotowego obrazu** (rozdz. 17.1) wystarczy `esptool` (`pip install esptool`). W katalogu rozpakowanego
archiwum wykonaj:

```
esptool --port <port> --baud 921600 write-flash @flash_args
```

`esptool` sam rozpozna układ, a plik `flash_args` podaje adres każdego pliku. Bez instalowania czegokolwiek możesz
użyć przeglądarki (rozdz. 7, krok 2, sposób A).

**Ze skompilowanych źródeł** skrypt `platform/scripts/flash/flash.py` sprawdza przed wgraniem układ i rozmiar pamięci
flash, tablicę partycji
w urządzeniu i znacznik płytki w obrazie. Obraz innej płytki odrzuca. Pierwszy argument to nazwa środowiska
i jest obowiązkowy.

| Co | Polecenie |
|---|---|
| lista płytek i wersji w `bin/` | `python3 platform/scripts/flash/flash.py --list` |
| USB | `python3 platform/scripts/flash/flash.py waveshare-s3-lcd43-n16r8 --port /dev/ttyUSB0` |
| USB, wybrana wersja | `... --version 1.9.0` |
| przez sieć | `OPENCLU_ADMIN_PASSWORD=<hasło> python3 platform/scripts/flash/flash.py <env> --ota 192.0.2.50` |
| tylko sprawdzenie | dodaj `--dry-run` |

Najczęściej używane opcje:

- `--no-assets` – nie wgrywa partycji z grafiką i czcionkami,
- `--erase-all` – kasuje też ustawienia i pliki użytkownika (zwykle niepotrzebne),
- `--move-storage` – zgoda na nową tablicę partycji, która przesuwa partycję plików; pliki z niej przepadają,
  więc potem wyślij projekt ponownie z OM, a ustawienia przywróć z kopii,
- `--new-board` – przy wgrywaniu przez USB zgoda na obraz innej płytki niż ta, która jest w urządzeniu,
- `--force` – przy aktualizacji przez sieć pomija kontrolę nazwy projektu w wysyłanym obrazie; obraz innej płytki
  nadal jest odrzucany.

Pełna lista opcji jest w [targets.md](targets.md). Bez `--erase-all` ustawienia, hasła i pliki projektu zostają.

Katalog wersji jest kompletnym zestawem: `./upload.sh --port <port>` uruchomiony w nim wgrywa dokładnie pliki z
`flash_args` (opcja `--baud`, domyślnie 921600) i niczego nie kasuje poza tym, co te pliki zajmują. Można też użyć
samego `esptool` z plikami z katalogu wersji. Adresy i parametry są w pliku `FLASH_USB.txt`.

## 18. Logowanie i dostęp

### 18.1 Pierwsze uruchomienie: szczegóły

Kroki są w rozdz. 7. Tu są szczegóły, których tam nie ma.

- Punkt dostępowy konfiguracji jest otwarty i bez hasła. Wyłącza się 120 s po tym, jak hasło administratora jest
  ustawione, a openClu połączyło się ze swoją siecią. Wyłącza się nawet wtedy, gdy ktoś jest jeszcze do niego
  podłączony.
- openClu zgłasza routerowi nazwę `openclu` (zmienisz ją w Ustawienia → Sieć → „Nazwa w sieci”). Jeśli router
  rozwiązuje nazwy urządzeń z DHCP, zadziała też `http://openclu`. openClu nie rozgłasza nazwy przez mDNS, więc adres
  `openclu.local` nie działa.
- Płytka z Ethernetem i ustawieniami fabrycznymi, która nie dostanie adresu w ciągu 60 s od startu, przechodzi
  w **tryb serwisowy**: emulacja CLU, źródła i MQTT nie startują, a płytka dalej czeka na adres z DHCP. Gdy adres się
  pojawi, otwórz stronę, zapisz ustawienia sieci, a openClu uruchomi się ponownie już z emulacją CLU.

**Hasło administratora.** Pierwszy ekran strony każe je ustawić. Hasło musi mieć co najmniej 8 znaków, w tym co
najmniej jedną cyfrę i jeden znak specjalny (drukowalny, nie litera i nie cyfra). Dopóki hasło nie jest ustawione,
każda strona prowadzi do tego ekranu, a API odpowiada 401 (poza `/health/*`, `GET /api/auth` i samym ustawieniem
hasła). Hasło jest przechowywane wyłącznie jako skrót PBKDF2-HMAC-SHA256 (10 000 iteracji, losowa sól 16 B).

### 18.2 Zasady dostępu

- Bez logowania można oglądać wszystko, co jest tylko do odczytu: stronę Przegląd, stan, dziennik i zapytania
  `GET`. Wyjątkiem są kopia ustawień (`GET /api/config/backup`) i zrzut pamięci (`GET /api/coredump`), które
  wymagają zalogowania. Sekrety (hasła, Secret Key) nie są pokazywane niezalogowanym.
- Logowanie (samo hasło, bez nazwy użytkownika) jest potrzebne do każdej zmiany: konfiguracji, restartu,
  aktualizacji, kasowania danych, zmiany hasła. Bez zalogowania działają tylko wybudzenie ekranu
  (`POST /api/screen/wake`) i nowe skanowanie sieci Wi-Fi (`POST /api/wifi/scan`).
- Przyciski zmieniające ustawienia można nacisnąć także bez zalogowania. Otwiera się wtedy okno logowania, a po
  udanym logowaniu akcja wykonuje się raz.
- 5 błędnych haseł z jednego adresu blokuje logowanie z tego adresu na 5 minut.
- Sesja jest ciasteczkiem. Kończy się po wylogowaniu, po 24 godzinach bez użycia, najpóźniej po 4 dniach i przy
  każdym restarcie openClu. Jednocześnie może istnieć najwyżej 8 sesji; nowa wypiera najstarszą.
- Uwaga o bezpieczeństwie: openClu, jak CLU, ufa sieci domowej. Każdy w niej widzi stany, dziennik i podgląd ekranu
  bez hasła. Konsola serwisowa na porcie 24 używa wbudowanego loginu CLU, jawnego w kodzie źródłowym (odstępstwo A-7).
  Kto może publikować na brokerze MQTT, naciska przyciski i przełącza wyjścia przez kanały wejściowe. Trzymaj openClu
  w sieci bez gości, a na brokerze ustaw użytkowników i prawa dostępu (ACL).
- Zmiana hasła wymaga podania obecnego hasła i wylogowuje pozostałe przeglądarki.

## 19. Łączenie z Object Managerem

Object Manager (OM) to program producenta systemu Grenton. Bez niego openClu nie da się skonfigurować jako CLU
(projekt, skrypty, moduły). Pobierz go ze strony producenta. Zgodność sprawdzano z OM 1.13.1.

Zapora sieciowa komputera musi przepuszczać ruch OM w sieci lokalnej. Wykrywanie i polecenia to UDP na porcie
1234 openClu (odpowiedzi i rozgłoszenia wracają do OM), pliki projektu idą przez TFTP (UDP, port 69 openClu, dane
na portach dynamicznych). Wystarczy zezwolić programowi OM na ruch UDP w sieci prywatnej.

1. Zaloguj się i w zakładce **Ustawienia → CLU** sprawdź **Numer seryjny CLU** i **Secret Key**. Numer seryjny
   jest domyślnie wyliczony z adresu MAC („Z adresu MAC”). Wybierz „Własny”, żeby wpisać inny (liczba od 1 do
   2147483647). Numer musi być unikalny i taki sam jak w projekcie OM; po zmianie wyszukaj CLU w OM ponownie. Secret
   Key to
   dokładnie 8 znaków. Zastępuje klucz z naklejki prawdziwego CLU: OM poprosi o niego przy dodawaniu CLU. Można go
   zmienić.
2. Komputer z OM musi być w tej samej podsieci co openClu.
3. W OM uruchom wyszukiwanie CLU. openClu odpowiada jak CLU `CLU_ZWAVE_2`.
4. Dodaj znalezione CLU do projektu i wpisz Secret Key. OM przekaże klucz projektu, który openClu zapamiętuje.
5. Na liście modułów CLU w OM zobaczysz moduły ustawione w zakładce **Moduły** (rozdz. 20). Po każdej zmianie
   listy modułów użyj w OM polecenia „Odśwież moduły”.
6. Wyślij projekt. OM wgrywa `om.lua` i pozostałe pliki przez TFTP. openClu wczytuje skrypty i od tej chwili
   działa jak CLU.

**Adres IP.** W Ustawienia → Sieć pole „Tryb adresu IP” ma dwie wartości:

- „CLU (adres z Object Managera)” – openClu bierze adres z DHCP, a po dodaniu do projektu używa adresu nadanego
  przez OM. Zmiana sieci Wi-Fi albo zapomnienie projektu wraca do DHCP. To ustawienie domyślne.
- „Stały” – sam wpisujesz adres, maskę, bramę i serwery DNS.

**Tożsamość.** Pole „Tożsamość w Object Managerze” (Ustawienia → CLU) decyduje, jako co openClu się zgłasza:
„CLU z modułami” (`CLU_ZWAVE_2` z modułami TF-Bus) albo „Bramka Modbus” (`CLU_GATE_MODBUS` z obiektami Modbus
RTU). Bramka Modbus zawsze włącza magistralę RS485 `rs485-1`. W tej tożsamości nie ma modułów TF-Bus: w OM dodajesz
obiekty ModbusRTU, a kanały Modbus ze strony openClu zasilają je wartościami. Zmiana działa po restarcie.

Stan integracji pokazuje karta „CLU” na stronie Przegląd: fazę (czy openClu jest dodane do projektu), numer
seryjny, adres CLU, tryb adresu i stan Lua. Błędy, np. nieudane wczytanie skryptów albo brakujący klucz, są
pokazane na górze strony.

Akcje serwisowe (Serwis → Ponowne uruchomienie i reset):

- **Przeładuj skrypty Lua** – emulacja CLU wczytuje od nowa pliki projektu,
- **Zapomnij projekt CLU** – kasuje klucz projektu, pliki Lua, Storage i adres nadany przez OM. openClu wraca do
  stanu sprzed dodania do projektu. Ustawienia openClu i lista modułów zostają.

## 20. Konfiguracja modułów i źródeł

Kolejność pracy:

1. W zakładce **Płytka** dodaj magistrale i ekspandery, których chcesz użyć: „Dodaj magistralę 1-Wire”, „Dodaj
   magistralę RS485”, „Dodaj magistralę I2C”, „Dodaj ekspander”. Pin zajęty przez magistralę znika z listy
   zacisków ESP32. „Skanuj ponownie” pokazuje urządzenia odpowiadające na magistrali I2C.
2. Jeśli używasz MQTT, włącz „Łącz z brokerem MQTT” w Ustawienia → MQTT i wpisz adres brokera (rozdz. 22.4).
3. W zakładce **Moduły** przyciskiem „Dodaj moduł” dodaj moduły TF-Bus, które openClu ma udawać (np.
   `IO_MODULE_DIN_8`, `ANALOG_DIN`, `DIGITAL_INPUT_MINI_FM` jako hub 1-Wire, `SMART_PANEL_FM_4`). Numer seryjny
   nowego modułu jest podpowiadany (numer openClu + kolejna wolna liczba) i można go zmienić.
4. Połącz porty modułów ze źródłami. Można to zrobić z obu stron w tym samym oknie „Podłącz”:
   - w zakładce **Moduły** kliknij wolny port i wybierz źródło,
   - w zakładce **Źródła** kliknij „Podłącz…” w wierszu zacisku albo kanału i wybierz port.

   Wolny pin wybrany dla portu sam dostaje właściwy tryb: wyjście cyfrowe dla DOUT, wejście cyfrowe dla DIN.
5. Zapisz. Po zapisie strona przypomina, żeby w Object Managerze kliknąć „Odśwież moduły”.

Zakładka **Źródła** ma cztery części:

- Zaciski płytki – piny ESP32, wejścia i wyjścia płytki oraz kanały ekspanderów PCF8574/8574A/8575. Pin może
  być wejściem cyfrowym, wyjściem cyfrowym, progiem analogowym albo kanałem wartości ADC. Piny, których płytka
  używa do własnych zadań, nie są dostępne.
- Termometry 1-Wire i symulowane z MQTT – DS18B20 (także DS18S20 i DS1822) na magistralach płytki, do 20 na
  magistralę, oraz termometry symulowane z wejściowych kanałów MQTT typu temperatura (numer ROM, jeśli jest, to
  ostatni człon tematu albo pola JSON). Termometr z MQTT ma przy numerze znacznik „MQTT: <kanał>”, a bez wiadomości na
  temacie pokazuje „brak wiadomości MQTT”. Jest na liście także przy wyłączonej magistrali, co mówi linia pod
  nagłówkiem.
  „Skanuj” szuka czujników na magistrali. „Podepnij” przypisuje czujnik do huba jako nowy obiekt czujnika albo do
  portu temperatury innego modułu (np.
  „TEMP” panelu SmartPanel; okno pyta „Gdzie”, gdy jest wybór). 
  „Odepnij” odpina go; czujnik huba pyta
  o potwierdzenie, bo jego obiekt znika z OM, port panelu nie pyta, bo obiekt zostaje. Panel dostaje samą
  temperaturę i po zgubieniu czujnika zostawia ostatnią wartość.
- MQTT – kanały – wejścia i wyjścia z tematem i kluczem JSON. „Podsłuchaj temat” pomaga dobrać temat, „Wklej
  przykład” – klucz JSON.
- Modbus – kanały – rejestry urządzeń Modbus RTU na magistrali RS485.

W module `IO_MODULE_DIN_8` i `DIGITAL_INPUT_MINI_FM` przycisk „Podepnij kolejno…” łączy po kolei wolne kanały
wybranego ekspandera albo płytki ze wszystkimi portami modułu.

Limity liczby kanałów i modułów dla każdej płytki są w rozdz. 16.1.

**Wejścia analogowe.** Pin w trybie „wejście analogowe – napięcie” podaje napięcie na pinie portowi AnalogIN 1–6 modułu
`ANALOG_DIN`; opcja skali (0–30 000 mV) przelicza napięcie z dzielnika, 0 oznacza napięcie na samym pinie. Pin w trybie
„wejście analogowe – próg” daje wejście cyfrowe z histerezą (domyślnie dolny próg 1000, górny 3000 na skali 0–4095).
Przykład: pin ustawiasz na „wejście analogowe – napięcie”, w zakładce Źródła podłączasz go do portu AnalogIN 1 modułu
`ANALOG_DIN`, w OM użyj „Odśwież moduły” i odczytujesz napięcie. Tryb napięcia jest na płytkach z ESP32-S3, nie na
KC868-A8. Piny z wejściem analogowym są oznaczone na liście pinów strony Płytka.

**Kanały MQTT.** Pola kanału (zakładka Źródła, „MQTT – kanały”):

| Pole | Znaczenie |
|---|---|
| Kierunek | wejście (z brokera do portu modułu) albo wyjście (ze stanu portu do brokera) |
| Typ | wejście: auto, binarny (DIN), temperatura (`ONEW_SENSOR`, `TEMP` SmartPanelu), światło, analogowy (AnalogIN); wyjście: auto, binarny (DOUT), liczba (AnalogOUT) |
| Temat | dokładny temat MQTT do 96 bajtów, bez znaków `+` i `#`. Puste pole daje temat domyślny: `<prefiks>/<SN modułu>/<port>/set` dla wejścia i `…/state` dla wyjścia |
| Klucz JSON | wejście: pole, z którego czytana jest wartość (puste: cała wiadomość). Wyjście: pod tym polem JSON publikowana jest wartość (puste: sama wartość) |
| Wstrzymany | kanał nie przetwarza wiadomości i niczego nie publikuje |

Wejście binarne przyjmuje `0`, `1`, `false`, `true` oraz komendy `click`, `short`, `long`, `hold:<s>` (rozdz. 9).
Wyjście binarne publikuje wartość logiczną, wyjście liczbowe liczbę z najwyżej dwoma miejscami po przecinku. Każdy
kanał używa QoS 0, wyjście nie ustawia flagi retain, wiadomość ma najwyżej 256 B.
Maksymalna liczba kanałów: rozdz. 16.1. Pełny opis pól: [api.md](api.md), „Wtyczka MQTT”.

**Modbus: magistrala RS485 i kanały.** Najpierw w zakładce Płytka dodaj i włącz magistralę RS485 (prędkość 1200–115200
b/s,
parzystość, bity stopu). Potem w zakładce Źródła, „Modbus – kanały”, dodaj kanał i podłącz go do portu modułu:

| Pole | Znaczenie |
|---|---|
| Magistrala | `rs485-1` albo `rs485-2`, musi być dodana i włączona |
| Adres urządzenia | 1–247 |
| Typ rejestru | cewka (`coil`), wejście dyskretne (`discrete`), rejestr wejściowy (`input`), rejestr przechowujący (`holding`) |
| Rejestr | adres od 0; jeśli instrukcja urządzenia numeruje od 1, wpisz numer minus 1 |
| Typ danych i szerokość | bez znaku (domyślnie), ze znakiem, zmiennoprzecinkowy; 16, 32, 48 lub 64 bity (zmiennoprzecinkowy tylko 32 i 64) |
| Kolejność słów i bajtów | `be_be`, `le_be` (domyślna, jak w OM), `be_le`, `le_le` |
| Dzielnik | wartość = surowa / dzielnik (domyślnie 1) |
| Okres | 0 albo 100–3 600 000 ms (domyślnie 1000); wejście: odczyt co okres, wyjście: zapis przy zmianie |

Przykład: licznik energii pod adresem 2 podaje temperaturę zasilania w rejestrze `holding` 32 jako liczbę
zmiennoprzecinkową
32-bitową z dzielnikiem 10. Dodajesz kanał z tymi wartościami, podłączasz go do portu AnalogIN modułu `ANALOG_DIN`,
w OM użyj „Odśwież moduły” i odczytujesz wartość. W tożsamości „Bramka Modbus” (rozdz. 19) wartości trafiają do obiektów
Modbus zamiast portów modułów. Pełny opis pól: [api.md](api.md), „Wtyczka Modbus”.

**Moduł wbudowany płytki.** Na płytkach z własnymi zaciskami wejść i wyjść pierwszy moduł jest na stałe połączony
z płytką. Ma nazwę z przedrostkiem `INTERNAL_`, np. `INTERNAL_IO_MODULE_DIN_8`, i znacznik „wbudowany”. Jego
nazwy i połączeń nie można zmienić ani podłączyć do niego innego źródła. Porty bez połączenia nie są pokazywane
i zawsze podają 0.

- **KC868-A2v3:** wbudowany jest moduł `IO_MODULE_DIN_8` z czterema portami (przekaźniki K1, K2 i wejścia DI1,
  DI2). Żeby użyć MQTT, Modbus albo innych pinów, dodaj nowy moduł. Hub 1-Wire dodaje się jak zwykły moduł.
- **KC868-A8:** wbudowane są `IO_MODULE_DIN_8` (przekaźniki K1–K8, wejścia DI1–DI8) i `DIGITAL_INPUT_MINI_FM`
  jako hub wszystkich czujników 1-Wire. Zestaw jest zamknięty: innych modułów dodać się nie da.

Przykład krok po kroku: rozdz. 9, „Przycisk na wejściu płytki”.

**Korekta wskazań termometrów 1-Wire.** Czujnik DS18B20 ma błąd do ±0,5 °C w zakresie od −10 do +85 °C i do ±2 °C
poza nim, a błąd ten zmienia się z temperaturą. Samo przesunięcie odczytu o stałą wartość poprawia go więc tylko
w jednym punkcie. openClu koryguje każdy termometr osobno prostą o dwóch współczynnikach:

```
wysyłana temperatura = a · odczyt + b
```

`a` to nachylenie (od 0,5 do 1,5), `b` to przesunięcie w °C (od −10 do +10). Oba mają do sześciu miejsc po
przecinku. Oryginalne CLU takiej korekty nie ma.

1. W zakładce **Źródła**, w części „Termometry 1-Wire i symulowane z MQTT”, włącz przełącznik **Korekta wskazań** i
   zapisz.
2. W tabeli termometrów pojawią się kolumny `a`, `b` i „włączona”. Wpisz współczynniki przy czujniku, zaznacz
   „włączona” i zapisz. Wiersz korekty ma każdy termometr znaleziony na magistrali.

Skorygowana wartość trafia do obiektów CLU (z dokładnością 0,01 °C), do MQTT i na stronę WWW (0,1 °C). Tabela
pokazuje oba odczyty obok siebie, np. `21,4 °C → 21,6 °C`. Czujnik bez włączonego wpisu podaje odczyt bez zmian.
Współczynniki są częścią kopii ustawień.

Jak wyznaczyć współczynniki: zmierz czujnik w dwóch temperaturach razem z termometrem wzorcowym, najlepiej blisko
końców zakresu, w którym czujnik pracuje (np. w wodzie z lodem i w ciepłej wodzie). Korektę na czas pomiaru
wyłącz, żeby tabela pokazywała surowy odczyt. Mając odczyty czujnika `t1`, `t2` i wskazania wzorca `T1`, `T2`:

```
a = (T2 − T1) / (t2 − t1)
b = T1 − a · t1
```

Przykład: czujnik pokazuje 0,8 °C i 49,1 °C, wzorzec 0,0 °C i 50,0 °C. Wtedy `a` = 50,0 / 48,3 = 1,035197,
`b` = −0,828157. Więcej punktów pomiarowych i dopasowanie prostej metodą najmniejszych kwadratów da dokładniejszy
wynik.

Gdy plik z korektą jest uszkodzony albo nie da się go odczytać, odczyty przechodzą bez korekty, a strona Przegląd
pokazuje ostrzeżenie „Korekta termometrów 1-Wire nie działa”.

## 21. Ekran na płytce

Na płytce z ekranem (Waveshare Touch-LCD-4.3) ekran pokazuje jeden z dwóch widoków:

- **SmartPanel** – symulację panelu `SMART_PANEL_FM_4` (strony, przyciski, termostat), sterowaną projektem z OM,
- **ekran serwisowy** – diagnostykę firmware, niezależną od CLU.

O tym, który widok jest na ekranie, decydują trzy rzeczy:

1. Ustawienie **Tryb ekranu** (zakładka Ekran strony WWW): „SmartPanel” (domyślne) albo „Serwisowy”.
2. Brak sieci: gdy działa punkt dostępowy konfiguracji albo łącze nie działa dłużej niż 60 s, ekran przechodzi
   na serwisowy, żeby było widać stan sieci.
3. Przytrzymanie palca przy starcie, opisane niżej.

Ekran serwisowy ma zakładki **Start**, **CLU**, **Diagnostyka** i **System**. Pokazuje adres IP i stan sieci, stan
emulacji CLU, autotest i test kolorów. Można na nim zmienić tryb adresu IP, a przycisk **Uruchom punkt
dostępowy** od razu włącza punkt dostępowy konfiguracji, bez czekania 5 minut. Punkt wyłącza się 120 s po
powrocie sieci.

**Ekran serwisowy na żądanie.** Gdy płytka jest w sieci, ale nie da się do niej dostać, ekran serwisowy (diagnostyka,
stan CLU, adres IP) można otworzyć gestem tuż po włączeniu:

- przez 20 s od pierwszego pokazania SmartPanelu trwa okno startowe; dotyk rozpoczęty w tym czasie nie jest
  naciśnięciem przycisku panelu i nie trafia do CLU,
- przytrzymaj palec na ekranie 10 s bez puszczania – otworzy się ekran serwisowy,
- puszczenie wcześniej nic nie robi; po upływie 20 s dotyk działa normalnie jako SmartPanel, a przytrzymanie
  nie otwiera ekranu serwisowego,
- ekran serwisowy zostaje do restartu płytki, nie da się z niego wrócić do panelu.

Do codziennej diagnostyki używaj strony WWW albo trybu ekranu „Serwisowy”.

**Wygaszanie i uśpienie.** Ekran może się wygaszać, a cała płytka usypiać. Czasy ustawia się w Ustawienia →
Zasilanie (rozdz. 22.4). W uśpieniu sieć i strona WWW nie działają. Płytkę budzi dotyk ekranu albo zegar. Gdy emulacja
CLU działa, płytka się nie usypia: gaśnie tylko ekran.
Podświetlenie jest też kanałem `backlight` wtyczki ESP32, więc może nim sterować projekt z OM.

**Zakładka Ekran** strony WWW pokazuje podgląd tego, co jest na wyświetlaczu. Bez zalogowania linia z Secret Key
jest zaczerniona. Zalogowany użytkownik może kliknąć, przytrzymać albo przeciągnąć po podglądzie, a openClu
odtworzy ten dotyk na ekranie. Przyciski: „Pokaż ekran”, „Obudź ekran”, „Zapisz PNG”. W tej samej zakładce
wybiera się „Tryb ekranu” i „Wygląd SmartPanel” (tło i kolory obudowy: Skóra, Ciemne drewno, Włókno węglowe,
Beton, Tytan, Czarny, Biały).

Na KC868-A2v3 mały ekran OLED pokazuje stan serwisowy przez 5 minut po starcie i przez 5 minut po naciśnięciu S2.

## 22. Strona WWW: zakładki i ustawienia

Strona działa bez internetu (także przez punkt dostępowy), na komputerze i telefonie, w kilku motywach jasnych i
ciemnych.
Ma cztery zakładki główne: **Przegląd, Moduły, Źródła, Ustawienia**, oraz grupę „Ustawienia i diagnostyka” (na
telefonie „Więcej”): **Płytka, Powiadomienia, Ekran, Pamięć** (na szerokim ekranie „Zasoby”), **Serwis**. Zakładka
jest częścią adresu, np. `http://192.0.2.50/#modules`. Płytka bez ekranu nie ma zakładki Ekran, a obraz bez
powiadomień (KC868-A8) zakładki Powiadomienia.

W obrazie „moduł TF-Bus” nie ma zakładek Moduły, Źródła i Płytka. Zostają Przegląd, Ustawienia, Powiadomienia, Ekran
(na płytce z ekranem), Pamięć i Serwis. Obraz bramki alarmowej nie ma zakładek Moduły i Źródła, a ma zakładkę Alarm
(rozdz. 23).

W nagłówku zawsze widać stan dostępu i jeden przycisk: „Zaloguj się” albo „Wyloguj”. Motyw strony (kilka wariantów
jasnych i ciemnych albo zgodny z systemem) przełącza przycisk w nagłówku.

### 22.1 Przegląd (`#status`)

Na górze jest blok stanu z ostrzeżeniami i błędami. Na płytce z ekranem są w nim też przyciski „Włącz ekran”,
„Wygaś ekran” i „Uśpij openClu…”. Niżej są karty:

- **Urządzenie** – płytka, wersja firmware, czas pracy, zegar,
- procesor, sieć (adres, siła sygnału, punkt dostępowy), RAM i PSRAM,
- **CLU** – faza, numer seryjny, adres CLU, tryb adresu, stan Lua,
- moduł TF-Bus (tylko w obrazie „moduł TF-Bus”),
- stan źródeł i ich błędy, sprzęt, zadania.

Gdy działa punkt dostępowy (pierwsze uruchomienie albo brak sieci), strona pokazuje ostrzeżenie „openClu nie jest
w sieci Wi-Fi” z przyciskiem **Wybierz sieć**. Dopóki nie wyślesz projektu z OM, pokazuje też brak skryptów Lua. Na
tej stronie jest też karta „Połącz openClu z siecią Wi-Fi” (lista sieci, hasło, „Połącz”), widoczna tylko w punkcie
dostępowym (rozdz. 7, krok 3). Karta „Procesor” ma część „Taktowanie od startu” i, gdy coś je trzyma, „Blokady
taktowania aktywne teraz”.

<img src="img/ok-status-1280-dark.png" width="600" alt="Przegląd w motywie ciemnym">

*Przegląd w motywie ciemnym; przełącznik motywu jest w prawym górnym rogu.*

### 22.2 Moduły (`#modules`)

„Moduły na magistrali wirtualnego CLU”: lista symulowanych modułów TF-Bus z typem, numerem seryjnym i portami. Tu
dodaje się, usuwa i nazywa moduły oraz łączy ich porty ze źródłami. Porty mają nazwy jak w OM („DOUT 1”), a przy
każdym widać bieżący stan. Moduł wbudowany jest pokazany jako karta „Moduł wbudowany płytki” ze znacznikiem
„wbudowany”; jego podłączone porty są tabelą z kolumnami „Element CLU”, „Stan”, „Nazwa w projekcie”, odnośnikiem
„Źródło” i „Pin płytki”.
Moduł-hub ma linię „Termometry: n z 20” z odnośnikiem „Termometry →” do zakładki Źródła.

<img src="img/ok-modules-390.png" width="260" alt="Moduły na telefonie">

*Zakładka Moduły na telefonie.*

![Moduły na płytce KC868-A2v3 z modułem wbudowanym](img/kc868-a2v3-modules-1280.png)

*Zakładka Moduły na płytce KC868-A2v3: moduł wbudowany rozwinięty (4 porty płytki: DOUT 1, DOUT 2, DIN 1, DIN 2 z pinami GPIO) i moduł 1-Wire. Nazwy projektu i numery seryjne na zrzucie są zastąpione.*

### 22.3 Źródła (`#plugins`)

Skąd porty modułów biorą sygnał. Części: „Zaciski płytki” (piny ESP32, wejścia i wyjścia płytki, ekspandery),
„Termometry 1-Wire i symulowane z MQTT”, „MQTT – kanały” i „Modbus – kanały”. Każdy wiersz pokazuje bieżący stan,
błędy i port, do
którego jest podłączony. Wolne zaciski są zwinięte pod „Wolne zaciski”. Odnośnik „Magistrale i piny – strona
Płytka →” prowadzi do ustawień magistral. Opis pracy: rozdz. 20.

Wyjście po starcie jest wyłączone, a potem jego stan ustawia projekt Lua.

<img src="img/ok-plugins-390.png" width="260" alt="Źródła na telefonie">

*Zakładka Źródła na telefonie.*

### 22.4 Ustawienia (`#settings`)

![Ustawienia](img/ok-settings-1280.png)

*Zakładka Ustawienia, grupa Sieć, na komputerze.*

<img src="img/ok-settings-390.png" width="260" alt="Ustawienia na telefonie">

*Ustawienia na telefonie.*

Grupy ustawień są podzakładkami: Sieć, Zasilanie, Procesor, CLU, MQTT, Bramka alarmowa, Moduł TF-Bus i Dostęp.
Naraz widać jedną grupę, a podzakładki grup, których płytka nie ma, są ukryte. Adres zawiera grupę, np.
`#settings/mqtt`. Kropka na podzakładce oznacza niezapisane zmiany tej grupy; przycisk „Zapisz” zapisuje wszystkie
grupy naraz. Gdy zapis odrzuci pole z innej grupy, strona otwiera tę grupę i przenosi kursor do błędnego pola.

Zapisane hasła nigdy nie są pokazywane. Strona informuje tylko, że są ustawione. Ustawienia oznaczone „po
restarcie” działają po ponownym uruchomieniu.

**Sieć**

| Ustawienie | Co robi |
|---|---|
| Nazwa w sieci | Nazwa zgłaszana routerowi przez DHCP, domyślnie `openclu`. |
| Łącze sieciowe | Którym łączem openClu pracuje: „Ethernet”, „Wi-Fi” albo „Automatycznie” (Ethernet, jeśli połączy się w ciągu 5 s od startu, inaczej Wi-Fi). Do wyboru są tylko łącza, które płytka ma. |
| Sieć Wi-Fi, Hasło sieci | Sieć, z którą openClu się łączy. „Szukaj” pokazuje sieci w zasięgu. „Sieć otwarta, bez hasła” wyłącza pole hasła. |
| Punkt dostępowy | Kiedy openClu włącza własny punkt dostępowy konfiguracji: „Gdy brak sieci (po 5 min)”, „Tylko tryb serwisowy” albo „Wyłączony”. Płytki z Ethernetem mają tylko „Tylko tryb serwisowy” i punktu dostępowego nie uruchamiają. |
| Tryb adresu IP | „CLU (adres z Object Managera)” albo „Stały” (rozdz. 19). |
| Adres IP, Maska podsieci, Brama domyślna, Serwer DNS 1 i 2 | Dane adresu stałego. |

**Zasilanie** (płytki z ekranem)

| Ustawienie | Co robi |
|---|---|
| Wygaś ekran po | Czas bez dotyku, po którym ekran gaśnie: 10–86 400 s, 0 – nigdy. |
| Usypiaj po wygaszeniu | Włącza usypianie całej płytki. W uśpieniu sieć i strona nie działają. Gdy emulacja CLU działa, płytka się nie usypia, gaśnie tylko ekran. |
| Uśpij po wygaszeniu | Czas od wygaszenia ekranu do uśpienia: 30–604 800 s, 0 – nigdy. |
| Budź openClu co | Co ile zegar budzi uśpioną płytkę: 60–604 800 s, 0 – budzi tylko dotyk. |

**Procesor**

| Ustawienie | Co robi |
|---|---|
| Taktowanie procesora | 80 MHz, 160 MHz, 240 MHz (domyślnie) albo auto (80–240 MHz zależnie od obciążenia). Działa od razu, bez restartu; podpowiedź pod polem pokazuje bieżące taktowanie. Niższe taktowanie zmniejsza pobór prądu i nagrzewanie. Przy wygaszonym ekranie płytka z ekranem przechodzi w tryb auto, a przy ustawieniu 80 MHz zostaje na 80 MHz. Działania przy 80 MHz pod obciążeniem nie zmierzono. |

Strefy czasowej i serwera NTP nie ma w Ustawieniach: ustawia je projekt Object Managera (cechy CLU `TimeZone`
i `NTPServer`) przy wczytaniu skryptów.

**CLU** (nagłówek „Widoczność sterownika w Object Manager”)

![Ustawienia CLU](img/ok-settings-clu-1280.png)

*Ustawienia, grupa CLU: numer seryjny, Secret Key i tożsamość w Object Managerze.*

| Ustawienie | Co robi |
|---|---|
| Numer seryjny CLU | Numer, pod którym OM widzi openClu. „Z adresu MAC” pokazuje numer wyliczony z adresu MAC płytki, „Własny” daje pole na numer 1–2 147 483 647. Numer musi być taki sam jak w projekcie OM; po zmianie wyszukaj CLU w OM ponownie. |
| Secret Key | Dokładnie 8 znaków, które wpisujesz w OM przy dodawaniu CLU. Widoczny po zalogowaniu. |
| Tożsamość w Object Managerze | „CLU z modułami” albo „Bramka Modbus” (rozdz. 19). Tylko na płytkach, które oferują oba. |

Włącznik korekty termometrów 1-Wire jest w zakładce Źródła (rozdz. 20).

**Moduł TF-Bus** (tylko obraz „moduł TF-Bus”)

| Ustawienie | Co robi |
|---|---|
| Typ modułu | Jaki moduł płytka udaje na magistrali prawdziwego CLU (ALFA: na razie tylko nasłuchuje magistrali). |
| Numer seryjny modułu | Numer, pod którym CLU widzi ten moduł. |
| Prędkość magistrali | Prędkość transmisji TF-Bus. |
| Temperatura (°C), Jasność (%) | Wartości czujników, które moduł zgłasza do CLU. |

**MQTT**

![Ustawienia MQTT](img/ok-settings-mqtt-1280.png)

*Ustawienia, grupa MQTT: broker, prefiks tematów i lustra.*

| Ustawienie | Co robi |
|---|---|
| Łącz z brokerem MQTT | Włącza połączenie z brokerem. |
| Adres brokera, Użytkownik, Hasło | Dane brokera. Adres ma postać `mqtt://host:port`. |
| Prefiks tematów | Wspólny początek wszystkich tematów. Puste pole daje `/cluBridge/<nazwa openClu>`. |
| Identyfikator klienta | Nazwa, pod którą openClu przedstawia się brokerowi. Puste pole daje nazwę openClu. |
| Keepalive | Odstęp sygnału podtrzymania połączenia: 10–3600 s. |
| Brak danych po | Czas bez wiadomości, po którym kanał wejściowy przechodzi w stan „brak danych”, a czujnik 1-Wire z MQTT jest uznany za zgubiony: 0–86 400 s, 0 – nigdy. |
| Lustro wejść | Publikuje stan wejść (DIN, AnalogIN, napięcie modułów) pod prefiksem, w poddrzewie `in/`. |
| Lustro wyjść | Publikuje stan wyjść (DOUT, AnalogOUT) w poddrzewie `out/`. |
| Lustro temperatur, Co ile | Publikuje temperatury czujników 1-Wire w poddrzewie `temp/`, co podany czas (10–3600 s). |

Strona nie oferuje szyfrowania połączenia z brokerem: przyjmuje tylko adresy `mqtt://`. Zapisany wcześniej adres
`mqtts://` strona pokazuje jako `mqtt://` z ostrzeżeniem, a zapis formularza wyłącza TLS. Firmware nadal obsługuje
`mqtts://` ustawiony przez API (rozdz. 25).

Pod prefiksem jest też temat dostępności `status` („online” / „offline”) i domyślne tematy kanałów
`<SN>/<port>/set` oraz `<SN>/<port>/state`.

**Dostęp** – zmiana hasła administratora: „Obecne hasło”, „Nowe hasło”, „Powtórz nowe hasło”, przycisk „Zmień
hasło”.

### 22.5 Płytka (`#board`)

![Płytka – magistrale i piny](img/ok-board-1280.png)

*Zakładka Płytka: pojemność płytki, magistrale i piny.*

Funkcje płytki: dla niektórych funkcji (na przykład microSD na Waveshare Touch-LCD-4.3) wybierasz tryb. Zmiana zabiera
albo zwalnia piny i uruchamia openClu ponownie. Poza tym strona pokazuje pojemność płytki, magistrale I2C, RS485 i
1-Wire (dodawanie przyciskami „Dodaj magistralę …”, usuwanie „Usuń
magistralę”), ekspandery („Dodaj ekspander”), piny i ich funkcje oraz skan magistrali I2C („Skanuj ponownie”).

### 22.6 Ekran (`#screen`)

![Ekran – podgląd wyświetlacza](img/ok-screen-1280.png)

*Zakładka Ekran po „Pokaż ekran”: podgląd wyświetlacza z ekranem SmartPanel, przyciski „Odśwież obraz” i „Zapisz PNG” oraz ustawienia „Tryb ekranu” i „Wygląd SmartPanel”.*

Tylko na płytkach z ekranem: podgląd obrazu wyświetlacza, zdalny dotyk, „Tryb ekranu” i „Wygląd SmartPanel”.
Opis: rozdz. 21.

### 22.7 Zasoby (`#memory`)

![Zasoby](img/ok-memory-1280.png)

*Zakładka Zasoby: RAM wewnętrzny, PSRAM, procesor i stosy zadań.*

RAM wewnętrzny, PSRAM, flash, stosy zadań i pamięć zajęta przy starcie. Na szerokim ekranie także obciążenie
procesora. Karty RAM i PSRAM wymieniają 12 największych bloków, mniejsze są zsumowane w wierszu „Pozostałe
zgłoszone (mniejsze)”. Karty „Flash” i „Pamięć zajęta przy starcie” są zwinięte; rozwija je kliknięcie nagłówka.
Strona pokazuje też licznik zapisów na flash („Zapisy na flash”).

### 22.8 Serwis (`#system`)

- **Aktualizacja firmware** i **Grafika i czcionki (assets.bin)** – rozdz. 10.
- **Kopia ustawień** – „Pobierz kopię” i „Przywróć z pliku…”.
- **Autotest** i **Dziennik** – rozdz. 10.
- **Ponowne uruchomienie i reset** – „Uruchom ponownie”, „Przeładuj Lua”, „Zapomnij projekt…”, „Przywróć
  fabryczne…” oraz zrzut pamięci z awarii („Pobierz”, „Usuń”), widoczny tylko wtedy, gdy zrzut istnieje.

<img src="img/ok-system-390.png" width="260" alt="Serwis na telefonie">

*Serwis na telefonie.*

## 23. Bramka alarmowa

Obraz bramki alarmowej przedstawia się w Object Managerze jako `CLU_GATE_ALARM` i odwzorowuje obiekty Satel na
centralę alarmową beWave, z którą rozmawia przez broker MQTT. Lua, skrypty użytkownika, cechy użytkownika i GATE
`Timer` działają jak w bramce GATE MODBUS. Ten obraz nie ma modułów TF-Bus ani stron „Moduły” i „Źródła”; strona
„Płytka” pokazuje tylko płytkę, piny i limity. Ten obraz sprawdzono dotąd tylko testami automatycznymi, nie
z prawdziwą centralą ani z OM.

1. Pobierz z Releases plik `openclu-<wersja>-<płytka>-n16r8-gatealarm.zip` i wgraj go jak w rozdz. 7 (albo z katalogu
   `bin/gatealarm/<płytka>-n16r8-gatealarm/<wersja>/`, jeśli kompilujesz sam). Obraz
   ma stałą tożsamość: ustawienia `clu_identity` w nim nie ma.
2. W Ustawienia → MQTT włącz MQTT i wpisz adres brokera, do którego centrala beWave wysyła swój stan.
3. W Ustawienia → Bramka alarmowa wpisz prefiks publikacji centrali `<P>` (tematy
   `<P>/system/tx`, `<P>/devices/<id>/tx`, `<P>/alarms/<nazwa>/tx`) i prefiks poleceń `<S>` (tematy `…/rx`).
   Uzbrajanie, rozbrajanie, sterowanie wyjściami i sceny są domyślnie wyłączone; włącz tylko to, czego używasz.
   Polecenia wymagają lokalnego kodu (1–5 cyfr); kod podany w obiekcie Satel musi się z nim zgadzać, inaczej
   `LastError` = 1.
4. Strona „Alarm” pokazuje połączenie z centralą (nazwa, firmware, MAC, ostatnia wiadomość,
   liczniki), strefy (profile uzbrojenia, Nr 1–32), sceny (Nr 201–256, gdy włączone), wejścia i wyjścia urządzeń
   (Nr = numer urządzenia w centrali, 1–256), problemy i nieobsługiwane obiekty. Obiekty tworzysz w Object
   Managerze: `Satel`, `SatelZone`, `SatelInput`, `SatelOutput`; numer Nr przepisz z tej tabeli. Numer strefy
   i sceny zostaje przy zmianie nazwy w centrali.
5. Obiekt, którego centrala już nie zgłasza, ma znacznik „brakuje” i zachowuje numer, aż
   naciśniesz „Zapomnij” (wymaga logowania).
6. Gdy wiadomości przychodzą z innej centrali niż zapamiętana, obiekty mają `State` = 0
   i `LastError` = 3; przycisk „Potwierdź tę centralę” (wymaga logowania) przyjmuje nową.
7. Obiekty Jablotron działają tylko jako zaślepki (wartości domyślne, bez skutku) i są
   wypisane jako nieobsługiwane. Nie ma uzbrajania z pominięciem wejść (bypass) ani czasu na wyjście.
8. Każdy, kto może publikować na brokerze pod `<S>`, może sterować centralą: ogranicz prawa
   na brokerze (ACL) do openClu. Stan bramki (`GET /api/gate-alarm`) jest czytelny bez logowania, jak cała strona
   – z niego widać, czy alarm jest uzbrojony.

## 24. Powiadomienia o usterkach

![Powiadomienia](img/ok-notify-1280.png)

*Zakładka Powiadomienia, podzakładka „Ustawienia”: stan ścieżki, ustawienia ogólne z ustawionym odbiorcą i tabela „Kategorie usterek”. Niżej są kolejka i dziennik.*

openClu wysyła komunikaty o swoich usterkach przez broker MQTT, np. do bramki SMS. Wysyła tylko usterki: nie wysyła
komunikatów o starcie, o powrocie do normy ani cyklicznych. Strona działa na płytkach z MQTT poza KC868-A8, a
zmiany na niej wymagają zalogowania. Błąd samej ścieżki powiadomień (broker niedostępny, brak odbiorcy) jest
ostrzeżeniem na tej stronie i na stronie Przegląd, a nie powiadomieniem.

Powiadomienie idzie na temat `<prefiks>/notify`, a odbiorca może odpowiedzieć na `<prefiks>/notify/result` (odpowiedź
zawiera odesłane `ref`). Treść to JSON: `{"ref", "name", "kind", "severity", "to", "text", "faults", "more", "ts"}`,
gdzie `kind` to `fault` albo `test`, `faults` to lista `{"code", "severity", "text", "source", "since"}`, a czasy są w
UTC (ISO). Obraz
publiczny wysyła tylko ten ogólny format.

Strona ma dwie podzakładki. „Ustawienia”:

| Pole | Co robi |
|---|---|
| Wysyłanie powiadomień | Wyłączone: żadnych powiadomień, także testowych. Usterki dalej widać na stronie Przegląd. |
| Nazwa w powiadomieniu | Nazwa urządzenia w treści, 1–20 znaków; odróżnia wiadomości z kilku openClu. |
| Limit dzienny | Najwięcej powiadomień na dobę ze wszystkich wag razem, 0–100; 0 wyłącza wysyłanie. |
| Długość jak SMS | Najdłuższa treść w segmentach po 160 znaków, 1–5. Usterki, które się nie mieszczą, są zliczone jako „+N innych”. |
| Prefiks tematów MQTT | Początek tematu powiadomień, 1–47 znaków. Broker jest ten sam co w ustawieniach MQTT. |
| Odbiorca | Jeden odbiorca wszystkich powiadomień, także testowego: identyfikator po stronie odbiorcy, 1–32 znaków `a-z 0-9 _ -`, wysyłany w polu „to”. |
| Czeka na odpowiedź odbiorcy | Włączone: openClu czeka do 90 s na odpowiedź na `<prefiks>/notify/result` i pokazuje ją w dzienniku. |

Tabela „Kategorie usterek” daje każdej wadze (Krytyczna, Błąd, Ostrzeżenie) osobne ustawienia: włączenie, jedno okno
dozwolonych godzin (`GG:MM-GG:MM`, `00:00-24:00` to cała doba), czas zbierania usterek w jedną wiadomość, odstęp
przypomnień o trwającej usterce (0 – bez przypomnień) i limit dzienny. Poza oknem powiadomienia czekają na jego
początek. Podzakładka „Kategorie powiadamiania” wymienia wszystkie usterki, które openClu rozpoznaje; każdą można
wyłączyć albo przenieść do innej wagi.

![Kategorie powiadamiania](img/ok-notify-categories-1280.png)

*Podzakładka „Kategorie powiadamiania”: usterki krytyczne z kodem, tekstem powiadomienia, wagą domyślną, przełącznikiem „Wysyłaj” i wagą powiadomienia.*

Niżej strona pokazuje kolejkę oczekujących powiadomień, dziennik ostatnich 100 powiadomień i przycisk „Wyślij test”.
Test pomija godziny, zbieranie i przypomnienia, ale wlicza się do limitu dziennego. Test wymaga ustawionego zegara
(NTP).

## 25. Diagnostyka i API

Dziennik, autotest i zrzut pamięci z awarii: rozdz. 10. Zrzut analizuje się narzędziem `esp-coredump` z plikiem
`firmware.elf` tej samej kompilacji. Znaczenie komunikatów strony Przegląd: rozdz. 11.

- **Przegląd** pokazuje stan płytki, sieci, CLU, źródeł i pamięci. Każda nieprawidłowość (błąd wczytania skryptów,
  brak klucza, odrzucona ramka, awaria źródła) jest raz opisana na liście.
- **`GET /health/live`** – `200 {"status":"ok"}`, bez logowania. Nadaje się do prostego monitorowania.
- **`GET /health/ready`** – `200` ze stanem `ready` albo `degraded`, albo `503` ze stanem `not-ready`. Pole
  `reason` podaje przyczynę. Brak hasła administratora to stan `degraded` (odpowiedź 200).
- **`GET /api/status`** – pełny stan w sekcjach (urządzenie, sieć, CLU, pamięć, zadania, usterki…).
- **`GET /api/faults/catalog`** – lista usterek rozpoznawanych przez obraz: kod, tekst, waga.
- Po kilku awariach z rzędu firmware stopniowo wyłącza podsystemy (tryb bezpieczny), aż zostaje sama sieć
  i strona WWW. Widać to w polu `device.safe_mode` odpowiedzi `/api/status`.

Pełny opis: [api.md](api.md). Zasady:

- odczyty (`GET`) działają bez logowania, z wyjątkiem `GET /api/config/backup` (kopia z sekretami)
  i `GET /api/coredump` (zrzut pamięci), które wymagają sesji,
- zmiany wymagają sesji i nagłówka `X-Requested-With: fetch`; bez sesji, ale z tym nagłówkiem, działają tylko
  `POST /api/screen/wake` (wybudzenie ekranu) i `POST /api/wifi/scan` (nowe skanowanie sieci Wi-Fi),
- odpowiedź błędu ma postać `{"error": "<polski komunikat>", "field": "<pole>"}`.

| Metoda | Ścieżka | Opis |
|---|---|---|
| GET | `/health/live` | żywotność, `{"status":"ok"}` |
| GET | `/health/ready` | gotowość: `ready` / `degraded` / `not-ready` i `reason` |
| GET | `/api/status` | pełny stan w sekcjach |
| GET | `/api/auth` | `{"passwordSet", "loggedIn"}` |
| POST | `/api/setup` | pierwsze ustawienie hasła `{"password"}` |
| POST | `/api/login`, `/api/logout` | logowanie i wylogowanie |
| POST | `/api/password` | zmiana hasła `{"current", "password"}` |
| GET / POST | `/api/config` | ustawienia (bez haseł) / zmiana |
| GET | `/api/config/backup` | kopia ustawień (wymaga sesji) |
| POST | `/api/config/reset` | ustawienia fabryczne i restart |
| GET | `/api/logs?since=<id>` | dziennik przyrostowo |
| GET | `/api/clu/devices`, `/api/clu/ports` | lista modułów i stan portów |
| POST | `/api/clu/restart`, `/api/clu/forget` | przeładowanie skryptów, zapomnienie projektu |
| GET | `/api/board/pins` | piny płytki |
| GET | `/api/memory` | dane strony Pamięć |
| GET | `/api/screen` | obraz ekranu |
| GET | `/api/ws` | WebSocket z bieżącym stanem |
| GET / POST | `/api/notify`, `/api/notify/settings`, `/api/notify/test` | powiadomienia o usterkach: stan, zmiana ustawień, test (nie ma ich w obrazie LITE) |

Przykład:

```
curl http://192.0.2.50/health/ready
```

## 26. Słowniczek techniczny

- **fwApi** – wersja interfejsu firmware modułu TF-Bus. OM rozróżnia po niej warianty tego samego modułu.
- **korutyna** – wątek skryptu Lua, który może się wstrzymać (np. `SYSTEM.Wait`) i wrócić później.
- **Storage** – obiekt wirtualny CLU, który przechowuje wartości trwale (przetrwają restart).
- **cecha** – właściwość obiektu widoczna w OM (np. `Value`, `Inertion`), odczytywana i ustawiana ze skryptów.
- **Inertion** – cecha wejścia DIN: czas filtrowania drgań styków.
- **moduł wbudowany** – moduł na stałe połączony z zaciskami płytki (KC868), bez możliwości zmiany.
- **lustro** – publikowanie przez MQTT bieżącego stanu wejść, wyjść albo temperatur pod wspólnym prefiksem.
- **pin DE** – pin sterujący kierunkiem nadajnika RS485 (nadawanie albo odbiór).

## 27. Licencja i podziękowania

openClu: PolyForm Noncommercial 1.0.0, autor Maciej Szulc (rozdz. 1). Przy rozpowszechnianiu zachowaj linię
„Required Notice” z pliku [LICENSE](../LICENSE).

Pozostałe zastrzeżenia: rozdz. 1.

Wykorzystane komponenty:

| Komponent | Zastosowanie | Licencja |
|---|---|---|
| ESP-IDF 5.5.4 (Espressif) | system i sterowniki | Apache 2.0 |
| arduino-esp32 3.3.8 (pioarduino) | warstwa Arduino | LGPL 2.1 |
| Lua 5.3.6 | interpreter skryptów, bez zmian (`lib/vendor/lua`) | MIT |
| LVGL 9.2 | grafika ekranu | MIT |
| ArduinoJson 7 | JSON | MIT |
| Montserrat | czcionka ekranu | SIL Open Font License 1.1 (`assets/fonts/OFL.txt`) |
| DejaVu Sans | czcionki ekranu SmartPanel | licencja DejaVu/Bitstream Vera (`assets/fonts/DejaVuSans-LICENSE.txt`) |
| Font Awesome 5 Free | ikony | SIL OFL 1.1 (czcionki) / MIT (`assets/fonts/FontAwesome5-LICENSE.txt`) |

Podziękowania twórcom powyższych projektów oraz społeczności użytkowników instalacji zgodnych z Grenton.
