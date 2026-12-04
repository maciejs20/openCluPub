# openClu – instrukcja użytkownika

Instrukcja dotyczy openClu w wersji 2.0.x.

Część I (rozdziały 1–13) jest dla właściciela domu, który nie jest programistą: co to jest, na jakiej płytce to
uruchomić, jak zacząć i co robić, gdy coś nie działa. Część II (od rozdziału 14) to opis szczegółowy dla osób,
które chcą wiedzieć dokładnie, jak openClu działa, albo chcą skonfigurować wszystkie ustawienia.

## Spis treści

Część I – krok po kroku

1. [Na początek: czym jest openClu i czy jest dla Ciebie](#1-na-początek-czym-jest-openclu-i-czy-jest-dla-ciebie)
2. [Słowniczek](#2-słowniczek)
3. [Obsługiwane płytki](#3-obsługiwane-płytki)
4. [Twojej płytki nie ma na liście](#4-twojej-płytki-nie-ma-na-liście)
5. [Co openClu potrafi i czego nie robi](#5-co-openclu-potrafi-i-czego-nie-robi)
6. [openClu a vclu](#6-openclu-a-vclu)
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
23. [Powiadomienia o usterkach](#23-powiadomienia-o-usterkach)
24. [Diagnostyka i API](#24-diagnostyka-i-api)
25. [Słowniczek techniczny](#25-słowniczek-techniczny)
26. [Licencja i podziękowania](#26-licencja-i-podziękowania)

---

# Część I – krok po kroku

## 1. Na początek: czym jest openClu i czy jest dla Ciebie

Wszelkie nazwy produktów i producentów – w tym Grenton – są użyte wyłącznie do ilustracji zagadnienia. Kod ten nie
jest w żaden sposób związany z tą firmą.

openClu to oprogramowanie (firmware) dla tanich płytek z układem ESP32. Po wgraniu płytka zachowuje się w sieci domowej
jak sterownik CLU z systemu automatyki Grenton, razem z jego modułami. Program Object Manager (OM), w którym standardowo
konfigurujesz instalację smart home Grenton, widzi ją jak zwykły sterownik: znajduje ją, wysyła do niej projekt
i skrypty, odczytuje stany. Wirtualne wejścia i wyjścia tych modułów łączysz na stronie WWW z tym, co masz w użytym
sterowniku: na przykład z przekaźnikiem na płytce, czujnikami temperatury 1-Wire albo
informacjami z wiadomości MQTT. Całą logiką steruje jednak konfiguracja z Object Managera.

![Gdzie w instalacji jest openClu](img/diagrams/system.svg)

*openClu w sieci domowej: OM widzi go obok prawdziwego CLU, a do jego wirtualnych modułów podłączasz czujniki,
przekaźniki i MQTT.*

Jako system produkcyjny zalecam oryginalny system Grenton: jest sprawdzony, producent zapewnia pomoc techniczną i pełny
katalog modułów. Ten projekt nie ma go zastąpić.
Początkowo openClu powstał, żeby dodać do instalacji stabilnie działające czujniki temperatury 1-Wire bez zewnętrznych
dodatków. Z czasem doszła emulacja reszty sterownika: projekt, skrypty Lua i moduły – na
początku bardziej jako ciekawostka, czy w ogóle się da. To dobry projekt do nauki działania systemu bez kupowania dość
kosztownych modułów.

openClu może zawierać błędy. Działa w prawdziwej instalacji autora, ale autor nie gwarantuje, że działa bezbłędnie.
Nie stosuj go tam, gdzie awaria mogłaby zagrozić zdrowiu, życiu lub mieniu (piec, zawór gazu, zamek drzwi bez
drugiego zabezpieczenia). Przekaźniki płytek mogą przełączać napięcie sieciowe 230 V: podłączenie takich odbiorników
zleć elektrykowi. Wyjścia płytki Waveshare ESP32-S3-POE-ETH-8DI-8DO to nie przekaźniki: przełączają tylko prąd stały
do 40 V DC.

> **OSTRZEŻENIE – ZAGROŻENIE ŻYCIA.** Do zacisków płytki Waveshare ESP32-S3-POE-ETH-8DI-8DO nigdy nie podłączaj
> napięcia sieci 230 V AC ani żadnego innego napięcia przemiennego. Wyjścia DO1–DO8 to klucze tranzystorowe prądu
> stałego do 40 V DC. Lampy, gniazda, grzałki i silniki zasilane z 230 V załączaj wyłącznie przez zewnętrzny
> przekaźnik albo stycznik, którego cewkę zasila napięcie stałe z wyjścia DO. Obwody 230 V podłącza tylko osoba
> z uprawnieniami elektrycznymi, przy wyłączonym zasilaniu.

Dla kogo jest:

- dla osoby, która chce połączyć z instalacją urządzenia sterowane przez MQTT albo 1-Wire bez pisania
  własnej bramki,
- dla właściciela instalacji Grenton, który chce dołożyć incydentalnie wejścia, wyjścia lub dodać czujniki
  widoczne w OM jak zwykłe moduły,
- dla hobbysty, który chce poznać działanie CLU na otwartym sprzęcie.

> **Ostrzeżenie.** openClu to projekt hobbystyczny i niezależny. Nie jest produktem firmy Grenton, firma go nie
> popiera ani nie zatwierdza i nie ma z nim żadnego związku. Nazwa „Grenton” pojawia się w tej instrukcji
> wyłącznie jako odniesienie do zgodności i jest znakiem towarowym jego właściciela.

Licencja: PolyForm Noncommercial 1.0.0. Wolno używać, zmieniać i rozpowszechniać, ale nie w celach komercyjnych. Autor:
Maciej Szulc. Pełny tekst jest w pliku [LICENSE](../LICENSE). Oprogramowanie jest dostarczane w stanie, w jakim jest,
bez gwarancji, a autor nie odpowiada za szkody wynikłe z jego użycia.

---

## 2. Słowniczek

- **CLU** – centralny sterownik instalacji Grenton. Trzyma projekt (skrypty) i komunikuje się z modułami oraz z innymi
  CLU.
- **OM (Object Manager)** – program producenta na komputerze, w którym projektujesz instalację i wysyłasz ją do CLU.
  Pobierzesz go ze strony producenta. openClu sprawdzono z wersją 1.13.1.
- **Projekt** – w tej instrukcji zawsze projekt instalacji w OM (plik `.omp`), a nie sam openClu.
- **Moduł** – urządzenie z wejściami i wyjściami, które w prawdziwej instalacji jest podłączone do szyny CLU (na
  przykład 8 wejść i 8 wyjść). W openClu moduły są wirtualne: dodajesz je na stronie WWW, a OM widzi je jak
  prawdziwe.
- **Port** – jedno wejście albo wyjście modułu, na przykład „DIN 1” (wejście cyfrowe) i „DOUT 1” (wyjście).
- **Źródło** – to, skąd port bierze sygnał: pin płytki, przekaźnik, czujnik albo temat MQTT.
  Port podłączasz do źródła. Przy pinach i kanałach przycisk nazywa się „Podłącz…”, przy termometrach „Podepnij”.
  Robią to samo.
- **TF-Bus** – firmowa szyna Grenton, przez którą w prawdziwej instalacji CLU łączy się z modułami. openClu nie ma tej
  szyny fizycznie: moduły są wirtualne i istnieją tylko w oprogramowaniu płytki.
- **Hub 1-Wire** – moduł (w openClu `DIGITAL_INPUT_MINI_FM`), do którego przypisujesz czujniki temperatury.
- **1-Wire** – prosta magistrala z jednym przewodem danych, popularna przy czujnikach temperatury DS18B20. Do jednej
  linii podłączasz wiele czujników.
- **MQTT** – sposób wymiany krótkich wiadomości przez serwer zwany brokerem (na przykład Mosquitto w Home
  Assistant). Każda wiadomość ma temat (adres) i treść.
- **Lua** – język skryptów, w którym OM zapisuje logikę projektu. openClu wykonuje je tak jak CLU.
- **SmartPanel** – dotykowy panel ścienny Grenton. Płytka z ekranem może działać jako taki panel.
- **Emulacja** – naśladowanie sterownika: openClu odpowiada OM tak, jak odpowiadałby prawdziwy CLU.
- **Firmware i obraz** – firmware to oprogramowanie płytki. Obraz to plik z firmware dla jednej płytki; wgrywasz go
  raz przez USB, potem aktualizujesz przez sieć.
- **Środowisko (env)** – nazwa obrazu dla danej płytki, na przykład `kc868-a2v3-n16r8`. Jest w nazwie pliku do
  pobrania.
- **Flash i PSRAM** – dwa rodzaje pamięci płytki: flash trzyma firmware, PSRAM pomaga mu w pracy. Pełny obraz
  wymaga PSRAM: 8 MB na płytkach z ESP32-S3, 2 MB na KC868-A8.
- **Secret Key** – 8-znakowy kod openClu, który wpisujesz w OM przy dodawaniu CLU (w prawdziwym CLU jest na
  naklejce). Wygenerowany klucz składa się z cyfr i wielkich liter A–F.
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

openClu ma gotowe obrazy firmware dla płytek z poniższej listy. W nawiasie jest nazwa środowiska, czyli obrazu
płytki; będzie potrzebna przy pobieraniu (rozdz. 7). Szczegóły (piny, limity, układy): [HARDWARE.md](../HARDWARE.md)
i [targets.md](targets.md).

Waveshare ESP32-S3-Touch-LCD-4.3 (`waveshare-s3-lcd43-n16r8`). Do zawieszenia na ścianie: ekran dotykowy 4,3″ działa
jako panel dotykowy SmartPanel albo jako ekran serwisowy ze stanem urządzenia. Sieć: Wi-Fi. Zasilanie USB-C 5 V lub
z akumulatora. Sprawdzona na sprzęcie z wersją 1.32.x.
Obsługiwana jest tylko wersja bez litery „B”: ESP32-S3-Touch-LCD-4.3B ma inne układy i nie jest obsługiwana.

<img src="img/boards/waveshare_s3_lcd43.jpg" width="420" alt="Waveshare ESP32-S3-Touch-LCD-4.3">

*Waveshare ESP32-S3-Touch-LCD-4.3: płytka z ekranem dotykowym 800×480. Zdjęcie: Waveshare.*

Kincony KC868-A2v3 (`kc868-a2v3-n16r8`). Do rozdzielnicy: dwa przekaźniki, dwa wejścia, dwie linie 1-Wire,
zasilanie 12/24 V. Sieć: Ethernet (DHCP), bez Wi-Fi. Steruje dwoma odbiornikami i odczytuje przewodowe czujniki
temperatury. Sprawdzona na sprzęcie z wersją 1.32.1. Fajna, stabilna płytka.

<img src="img/boards/kc868_a2v3.jpg" width="420" alt="Kincony KC868-A2v3">

*Kincony KC868-A2v3: dwa przekaźniki, dwa wejścia, Ethernet, mały ekran OLED. Zdjęcie: KinCony.*

ESP32-S3-DevKitC-1 N16R8 albo zgodna płytka, klon (`esp32s3-devkit-n16r8`). Tania płytka uruchomieniowa ESP32-S3, bez
ekranu, z wyprowadzonymi pinami. Sieć: Wi-Fi. Do własnych układów, na przykład mostka czujników 1-Wire albo wejść i
wyjść sterowanych przez MQTT. Wymaga modułu N16R8 (16 MB flash, 8 MB PSRAM): wersje bez PSRAM nie uruchomią pełnego
obrazu. Klony z tym modułem i rozkładem pinów DevKitC-1 pasują tak samo jak oryginał. Nie ma żadnych gotowych złączy,
więc nadaje się raczej do nauki.

<img src="img/boards/esp32s3_devkit.jpg" width="420" alt="ESP32-S3-DevKitC-1 N16R8 albo zgodna płytka (klon)">

*Płytka uruchomieniowa ESP32-S3 N16R8 bez ekranu; na zdjęciu zgodny klon, nie oryginał Espressif. Zdjęcie: sprzedawca
płytki.*

Waveshare ESP32-S3-RS485-CAN (`waveshare-s3-rs485can-n16r8`). Sieć: Wi-Fi. Zasilanie 7–36 V DC na zacisku J2 (na
przykład 24 V DC) albo USB-C 5 V. Ma zegar czasu rzeczywistego, który chodzi po zaniku zasilania.
Ma obudowę na szynę DIN, więc w rozdzielnicy z CLU zamontujesz ją na tej samej szynie i zasilisz z tego samego
zasilacza 24 V DC (sprawdź, czy ma zapas mocy).

<img src="img/boards/waveshare_s3_rs485can.jpg" width="420" alt="Waveshare ESP32-S3-RS485-CAN">

*Waveshare ESP32-S3-RS485-CAN: ESP32-S3 z zegarem RTC. Zdjęcie: Waveshare.*

Waveshare ESP32-S3-POE-ETH-8DI-8DO (`waveshare-s3-poe-8di8do-n16r8`, od 1.35.0). Do rozdzielnicy: osiem wejść
DI1–DI8 na styki bezpotencjałowe (płytka sama zasila wejścia: styk zwiera DIx z masą wejść), osiem wyjść
tranzystorowych DO1–DO8 dla obciążeń prądu stałego 5–40 V DC, RS485, zegar RTC. Sieć: Ethernet (DHCP) z zasilaniem
przez PoE, bez Wi-Fi. Zasilanie także 7–36 V DC na zacisku albo USB-C 5 V. Wyjście DO
jest załączone, gdy port w projekcie ma wartość 1; po włączeniu zasilania wszystkie wyjścia są wyłączone. Źródło:
obwód płytki prześledzony 2026-12-01 ([boards/waveshare_s3_poe_8di8do.md](boards/waveshare_s3_poe_8di8do.md)).
Uruchomiona na sprzęcie z wersją 2.0.3, bez usterek.

> **OSTRZEŻENIE – ZAGROŻENIE ŻYCIA.** Do zacisków płytki Waveshare ESP32-S3-POE-ETH-8DI-8DO nigdy nie podłączaj
> napięcia sieci 230 V AC ani żadnego innego napięcia przemiennego. Wyjścia DO1–DO8 to klucze tranzystorowe prądu
> stałego do 40 V DC. Lampy, gniazda, grzałki i silniki zasilane z 230 V załączaj wyłącznie przez zewnętrzny
> przekaźnik albo stycznik, którego cewkę zasila napięcie stałe z wyjścia DO. Obwody 230 V podłącza tylko osoba
> z uprawnieniami elektrycznymi, przy wyłączonym zasilaniu.

Kincony KC868-A8 (`kc868a8-n16r2`). Osiem przekaźników i osiem wejść, sieć: Ethernet (DHCP), bez Wi-Fi. **Płytka
wymaga przeróbki sprzętu**, bez niej openClu na niej nie działa:

1. Wymień fabryczny moduł ESP32-WROOM-32 (4 MB, bez PSRAM) na ESP32-WROOM-32E-N16R2 (16 MB flash, 2 MB PSRAM).
2. Usuń bufor U17 odbiornika 433 MHz (albo odetnij jego wyjście): jego wyjście jest połączone z GPIO16, czyli z
   linią wyboru układu PSRAM.
3. Odegnij nóżkę INT układu PCF8574 wejść (adres 0x22) od nóżki 27 modułu (GPIO16) albo przetnij jej
   ścieżkę i zostaw nóżkę niepodłączoną. Bez tego zmiana wejścia DI blokuje pamięć PSRAM i płytka się
   zawiesza, a po restarcie nie widzi PSRAM. Firmware nie może tego obejść.
4. Pierwsze wgranie zrób przez USB, z podłączonym zasilaczem 12 V: mostek USB-UART płytki zasila się z płytki, a
   nie z USB.
5. Port USB zwykle nie działa przy kablu USB-C – USB-C (zgłoszone na komputerze Mac). Użyj kabla USB-A – USB-C
   albo przejściówki.

Na tak przerobionej płytce działa pełna wersja z Lua. Sprawdzona na sprzęcie z wersją 2.0.3: wysłanie projektu
z OM, Storage, konsola na porcie 24, zmiana klucza i adresu CLU z OM, pełny test sprzętu. Dwa moduły są stałe (8
przekaźników i 8 wejść, hub
1-Wire) i nie podłączysz do nich innych źródeł; od 2.0.0 możesz dodać własne moduły za stałymi (rozdz. 16).
Odchudzoną wersję LITE dla fabrycznego modułu usunięto w 1.36.0; ostatni obraz LITE jest w wydaniu 1.34.3. Następca,
KC868-A8v3 z ESP32-S3, spełnia wymagania pełnej wersji, lecz openClu nie ma dla niego
obrazu i nie jest on obecnie planowany.

<img src="img/boards/kc868_a8.jpg" width="420" alt="Kincony KC868-A8">

*Kincony KC868-A8: osiem przekaźników i osiem wejść, Ethernet. Zdjęcie: KinCony.*

Ethernet mają KC868-A2v3, KC868-A8 i Waveshare ESP32-S3-POE-ETH-8DI-8DO; pozostałe płytki Waveshare i DevKitC łączą
się tylko przez Wi-Fi.
Połączenie przez Ethernet jest stabilniejsze niż Wi-Fi, dlatego do pracy na stałe zalecamy płytkę z Ethernetem,
na przykład KC868-A2v3.

Pełny obraz wymaga 16 MB pamięci flash i PSRAM: 8 MB na ESP32-S3, 2 MB na KC868-A8.

---

## 4. Twojej płytki nie ma na liście

openClu można przenieść na inną płytkę, ale wymaga to danych o niej. Płytka musi mieć co najmniej 8 MB pamięci flash
i 2 MB PSRAM, najlepiej na ESP32-S3. Płytki bez PSRAM (na przykład zwykłe ESP32-WROOM) nie nadają się: mają za mało
zasobów sprzętowych. ESP32-P4 na razie nie jest obsługiwany. Jeśli Twoja płytka spełnia te wymagania i chcesz, żeby
autor ją dodał, zbierz i wyślij:

1. Dokładny model płytki i link do strony sklepu albo producenta.
2. Układ i moduł (na przykład ESP32-S3-WROOM-1), rozmiar pamięci flash i PSRAM, jej typ (octal albo quad).
3. Schemat albo opis pinów (pinout) i kartę katalogową, jeśli są.
4. Które piny sterują przekaźnikami, które czytają wejścia, gdzie jest 1-Wire, ekran, przyciski, diody.
5. Rodzaj sieci: Wi-Fi, Ethernet (jaki układ) albo obie.
6. Zdjęcia obu stron płytki w dobrej rozdzielczości, z czytelnymi opisami układów.

Możesz też wysłać autorowi samą płytkę. Autor może ją dodać, ale nie obiecuje tego dla każdej płytki: płytka
z nietypowym układem może się nie nadawać.

Kontakt: zgłoszenie w zakładce Issues publicznego repozytorium
<https://github.com/maciejs20/openCluPub/issues>. Napisz w tytule „Nowa płytka: <nazwa>” i dołącz dane z listy.
Nie wklejaj tam haseł ani adresów swojej sieci.

---

## 5. Co openClu potrafi i czego nie robi

Co możesz zrobić:

- dodać do instalacji Grenton wirtualne moduły (na przykład moduł z 8 wejściami i 8 wyjściami) i połączyć ich porty
  z pinami płytki, przekaźnikami, ekspanderami wejść i wyjść, czujnikami i MQTT,
- podłączyć czujniki temperatury 1-Wire: do 25 na jedną magistralę i do 25 na jeden moduł-hub. Waveshare
  Touch-LCD-4.3 i KC868-A8 mają jedną magistralę (25 czujników), DevKitC, RS485-CAN i KC868-A2v3 do czterech (100).
  Razem z termometrami z MQTT openClu przyjmie 160 czujników, jak CLU. Nowy termometr openClu znajduje i podpina
  sam w ciągu minuty,
- skalibrować każdy termometr 1-Wire osobno: korekta odczytu y = a · x + b, ustawiana na stronie WWW (na przykład po
  pomiarze w wodzie z lodem i w ciepłej wodzie), zob.
  [Korekta wskazań termometrów 1-Wire](#korekta-wskazań-termometrów-1-wire),
- odbierać i wysyłać wiadomości MQTT: sterować instalacją z Home Assistant (wiadomość trafia na wejście, a projekt OM
  przełącza wyjście), publikować stany wejść i temperatury, podawać naciśnięcie przycisku jako kliknięcie, krótkie,
  długie i przytrzymanie (rozdz. 9),
- wgrać projekt z OM z własnymi skryptami Lua, zdarzeniami, zegarami i harmonogramami, jak do zwykłego CLU,
- używać płytki z ekranem jako panelu dotykowego SmartPanel: strony, przyciski i termostat ustawiasz w OM,
  a płytka wyświetla je i obsługuje dotykiem jak oryginalny panel,
- zarządzać wszystkim ze strony WWW na komputerze i telefonie, w kilku motywach jasnych i ciemnych albo zgodnie z
  ustawieniem systemu,
- otrzymywać przez MQTT powiadomienia o usterkach (na przykład do bramki SMS),
- aktualizować oprogramowanie przez sieć. Gdy nowa wersja zawiesi się w pierwszej minucie pracy, płytka sama wraca
  do poprzedniej,
- zrobić kopię ustawień i ją przywrócić.

openClu czyta czujniki 1-Wire co 60 s i podaje średnią z trzech ostatnich odczytów, więc zmiana temperatury dociera
do OM po 1–3 minutach (prawdziwy hub czyta co sekundę). Ma to znaczenie przy regulacji ogrzewania.

Czego openClu nie robi:

- nie obsługuje Z-Wave,
- nie przyjmie prawdziwych modułów Grenton na szynie TF-Bus: moduły są tylko wirtualne,
- nie ma wszystkich modułów z katalogu Grenton. Brakujące moduły: rozdz. 15.2. Dostępne są: moduł z 8 wejściami i 8
  wyjściami cyfrowymi, moduł wejść analogowych, mini moduł z dwoma wejściami i hubem 1-Wire oraz panel SmartPanel,
- nie dodaje własnej logiki ani automatyzacji: całą logikę tworzysz w OM,
- nie aktualizuje firmware prawdziwych CLU i modułów z OM i nie łączy się z chmurą producenta ani aplikacją mobilną,
- nie zastępuje w pełni prawdziwego CLU. Autor ocenia zgodność na 81 % elementów CLU z listy w
  [zgodnosc.md](zgodnosc.md) (stan z wersji 1.13.2), a z ponad 30 typów modułów TF-Bus działają tylko cztery, więc
  instalacji zbudowanej z modułów przekaźnikowych, roletowych albo ze ściemniaczami openClu nie zastąpi,
- KC868-A8 działa tylko po wymianie modułu na ESP32-WROOM-32E-N16R2 (rozdz. 3).

---

## 6. openClu a vclu

W sieci można znaleźć podobny projekt, vclu (<https://github.com/Domktorymysli/vclu>), o nieco innych założeniach.
openClu nie jest z nim powiązany i nie ma z nim wspólnego kodu. Powstał w zupełnie innym celu: żeby łatwo dodać do
instalacji stabilne czujniki 1-Wire bez zewnętrznych przejściówek. To bardzo udany projekt, z którym warto się
zapoznać – szczególnie jeśli chcesz dołożyć do instalacji automatyki w Lua, integracje i panele na tablety.

Dane o vclu w tabeli pochodzą z README tego projektu i mogą być nieaktualne.

| | openClu | vclu |
|---|---|---|
| Na czym działa | płytka z układem ESP32, zasilana z kabla lub zasilacza | program na Raspberry Pi albo inny mały komputer z Linuksem, także w kontenerze Docker |
| Rola w instalacji | CLU `CLU_ZWAVE_2` z wirtualnymi modułami; OM wysyła do niego projekt i skrypty Lua, opcjonalnie SmartPanel na ekranie płytki | kolejny CLU w sieci i jednocześnie klient Twoich CLU: importuje projekt z OM i steruje obiektami prawdziwych CLU; automatyki piszesz w Lua w vclu |
| Czujniki i wejścia/wyjścia | własne piny płytki, ekspandery I2C, magistrale 1-Wire, ADC i MQTT | obiekty prawdziwych CLU (także ich termometry 1-Wire), GPIO Raspberry Pi, MQTT, centrala Satel ETHM-1, kamery IP |
| Home Assistant i inne systemy | przez MQTT, kanały ustawiasz ręcznie | automatyczne wykrywanie w Home Assistant, mostek Apple HomeKit, panele na tablety, historia zmian z informacją, kto co zmienił |
| Agenci AI | brak | serwer MCP: agent AI pisze automatykę, testuje ją na wirtualnym zegarze i dopiero potem wdraża |
| Licencja | PolyForm Noncommercial 1.0.0 (bez użycia komercyjnego) | Business Source License 1.1: bezpłatna dla prywatnych i komercyjnych instalacji; każde wydanie po 4 latach przechodzi na Apache 2.0 |

vclu jest programem na komputerze, który rozbudowuje istniejącą instalację o automatyki, integracje i historię zmian.
openClu jest fizycznym urządzeniem z własnymi wejściami, wyjściami i magistralami, więc sam przyjmuje czujniki
1-Wire i przekaźniki, a MQTT jest tylko jednym ze źródeł.

vclu pasuje, gdy chcesz dołożyć automatyki w Lua, Home Assistant, HomeKit, Satel albo panele na tablety i masz
komputer z Linuksem. openClu pasuje, gdy chcesz dołożyć do instalacji czujniki 1-Wire, wejścia i wyjścia płytki
albo panel SmartPanel na ekranie płytki.

Nie sprawdzono, czy vclu i openClu działają razem w jednej instalacji. Powinny, bo każdy z nich jest w OM osobnym CLU,
ale to przypuszczenie.

---

## 7. Pierwsze uruchomienie krok po kroku

Potrzebujesz: płytki z listy (rozdz. 3) i jej zasilacza (KC868-A2v3: 12 albo 24 V, KC868-A8: 12 V, POE-8DI-8DO: PoE albo
7–36 V), kabla USB, komputera z przeglądarką i z programem Object Manager, domowego routera (przydziela adresy
automatycznie, to jest DHCP), a dla płytek z Ethernetem (KC868, POE-8DI-8DO) także kabla sieciowego.

### Krok 1. Pobierz obraz

1. Otwórz stronę [Releases](https://github.com/maciejs20/openCluPub/releases) repozytorium openClu.
2. Pobierz plik `openclu-<wersja>-<env>.zip` swojej płytki. Nazwa środowiska `<env>` jest podana w rozdz. 3 (na
   przykład `kc868-a2v3-n16r8`).
3. Rozpakuj go w osobnym katalogu.

W środku są wszystkie pliki potrzebne do wgrania i plik `flash_args`, który określa, pod jaki adres trafia każdy z nich.
Nie musisz ich otwierać ani zmieniać. Archiwum nie zawiera pliku `firmware.elf`; do zgłoszenia awarii wystarczą wersja i
nazwa środowiska.

### Krok 2. Wgraj obraz przez USB

Pierwsze wgranie zawsze odbywa się przez USB. Najpierw podłącz płytkę:

- Waveshare Touch-LCD-4.3: złącze USB-C „UART”. Jeśli płytka nie wchodzi sama w tryb wgrywania, przytrzymaj BOOT,
  podłącz USB (albo naciśnij RESET) i puść BOOT.
- ESP32-S3-DevKitC-1: złącze opisane „UART” (mostek USB-UART); drugie, „USB”, prowadzi wprost do wbudowanego portu USB
  układu.
- Waveshare RS485-CAN: jedyne USB-C; w razie potrzeby przytrzymaj BOOT i naciśnij RESET.
- KC868-A2v3: jedyne USB-C; tryb wgrywania włącza przycisk S2 przytrzymany przy włączaniu zasilania. Podłącz też
  zasilanie 12/24 V: samo USB-C może nie zasilać płytki.
- Waveshare POE-ETH-8DI-8DO: jedyne USB-C (wbudowany port USB układu, na macOS `/dev/cu.usbmodem*`); w razie potrzeby
  przytrzymaj BOOT i naciśnij RESET. Zworka „USB-OUT” musi stać w pozycji NC, inaczej płytka podaje 5 V na USB-C.
- KC868-A8: złącze USB płytki (mostek CH340). Podłącz też zasilacz 12 V: USB płytki nie zasila. Użyj kabla
  USB-A – USB-C albo przejściówki, bo przy kablu USB-C – USB-C port zwykle nie działa. Jak wejść w tryb
  wgrywania, nie sprawdzono; zajrzyj do dokumentacji płytki.

Jeśli komputer nie widzi portu płytki, spróbuj kabla USB-A – USB-C zamiast USB-C – USB-C; ten problem może
dotyczyć także innych płytek.

Nazwa portu: Linux `/dev/ttyUSB0` albo `/dev/ttyACM0`, macOS `/dev/cu.usbmodem*` albo `/dev/cu.wch*`, Windows `COM3`
i podobne (Menedżer urządzeń).

Sposób A, z przeglądarki (bez instalowania programów):

1. Otwórz w Chrome albo Edge stronę [ESP Tool](https://espressif.github.io/esptool-js/), kliknij „Connect” i wybierz
   port płytki.
2. Otwórz plik `flash_args` w Notatniku: każdy wiersz to adres i nazwa pliku, na przykład `0x10000 firmware.bin`.
3. W ESP Tool dodaj każdy plik z jego adresem i kliknij „Program”.

![ESP Tool w przeglądarce](img/flash/esptool-web.png)

*Strona ESP Tool (Espressif).*

Sposób B, z wiersza poleceń (dla osób, które mają Pythona 3):

1. Zainstaluj `esptool`: `pip install esptool`.
2. Otwórz terminal w katalogu z rozpakowanymi plikami (w Eksploratorze Windows: pasek adresu, wpisz `cmd`, Enter).
3. Uruchom:

   ```
   esptool --port <port> --baud 921600 write-flash @flash_args
   ```

   Polecenie jest dla esptool 5. W starszej wersji wpisz `esptool.py` zamiast `esptool` i `write_flash` zamiast
   `write-flash` (tak samo `erase_flash`).

Po wgraniu poczekaj na komunikat o zakończeniu, odłącz USB i zasil płytkę tak jak zwykle (KC868: zasilacz 12/24 V).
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
4. Na stronie Przegląd, w karcie „Połącz openClu z siecią Wi-Fi”, wybierz sieć z listy albo wpisz jej nazwę, wpisz hasło
   sieci i kliknij „Połącz”. openClu sprawdza połączenie, zapisuje sieć dopiero po udanej próbie, a potem uruchamia się
   ponownie i łączy z nią. Przy błędnym haśle strona wyświetli komunikat i niczego nie zapisze. Ten sam wybór sieci jest
   też w Ustawienia → Sieć (przycisk „Szukaj”).
5. Po połączeniu płytki z siecią punkt dostępowy wyłącza się po 120 s. Telefon wróci wtedy do zwykłej sieci.
6. Znajdź adres openClu: na liście urządzeń routera (nazwa `openclu-xy`, gdzie xy to ostatni bajt adresu MAC, dwa
   znaki szesnastkowe) albo na ekranie serwisowym płytki z ekranem.
   Otwórz go w przeglądarce, na przykład `http://192.0.2.50` (Twój adres będzie inny).

![Ustawienia, grupa Sieć, z listą sieci Wi-Fi](img/ok-settings-network-1280.png)

*Ustawienia → Sieć po kliknięciu „Szukaj”: lista sieci w zasięgu z siłą sygnału; połączona sieć jest podświetlona. Na
zrzucie zmieniono nazwy sieci.*

Płytki z Ethernetem (KC868-A2v3, KC868-A8, Waveshare POE-ETH-8DI-8DO):

1. Podłącz kabel do sieci z serwerem DHCP (router).
2. Znajdź adres płytki na liście urządzeń routera. Na KC868-A2v3 adres pokazuje też mały ekran OLED przez 5 minut po
   starcie.
3. Otwórz ten adres w przeglądarce i ustaw hasło administratora.

![Ekran ustawiania hasła administratora](img/faults-status-1280.png)

*Pierwszy ekran strony openClu: pole „Nowe hasło”, powtórzenie i przycisk „Ustaw hasło”.*

Jeśli płytka z Ethernetem i ustawieniami fabrycznymi nie dostanie adresu w 60 s, przechodzi w tryb serwisowy i czeka
na DHCP (rozdz. 12). Jeśli przeglądarka pokazuje „Header fields are too long”, usuń ciasteczka dla tego adresu albo
otwórz okno prywatne.

### Krok 4. Dodaj openClu do projektu w OM

Nazwy poleceń w OM zależą od jego wersji; poniżej opis działania bez zrzutów ekranu.

1. Otwórz w OM swój projekt albo utwórz nowy.
2. Podłącz komputer z OM do tego samego routera co openClu. Przy pierwszym uruchomieniu OM system Windows pyta o dostęp
   do sieci: zaznacz „Sieci prywatne” i kliknij „Zezwalaj”. Jeśli tego okna nie było: Panel sterowania → Zapora systemu
   Windows → Zezwalaj aplikacji → zaznacz Object Manager w kolumnie „Prywatne”. Zapora, która blokuje ruch UDP, sprawi,
   że OM nie zobaczy openClu.
3. Zaloguj się na stronie openClu, wejdź w **Ustawienia → CLU** i zapisz **Numer seryjny CLU** oraz **Secret Key**
   (8 znaków). Numer pozwoli rozpoznać openClu na liście znalezionych CLU.
4. W OM uruchom wyszukiwanie CLU w sieci. openClu odpowie jak `CLU_ZWAVE_2`. Na liście znalezionych urządzeń szukaj
   pozycji z numerem seryjnym zapisanym w kroku 3; jeśli lista jest pusta, sprawdź zaporę (punkt 2) i to, czy oba
   urządzenia są w jednej sieci.
5. Dodaj znaleziony CLU do projektu. OM zapyta o Secret Key: wpisz 8 znaków zapisanych w kroku 3. Po wpisaniu poprawnego
   klucza CLU pojawi się w drzewie projektu.
6. Na stronie openClu dodaj moduły w zakładce **Moduły** (rozdz. 9). Po zmianie listy modułów kliknij w OM
   „Odśwież moduły”; dodane moduły pojawią się pod CLU w drzewie projektu.
7. Wyślij projekt z OM. openClu wczyta skrypty i od tej chwili działa jak CLU. Gdy wysyłanie się powiedzie, OM nie
   pokazuje błędu; komunikaty o błędach: rozdz. 11.

Kolejne kroki: rozdz. 9. Gdyby coś się nie udało: rozdz. 11 i 12.

---

## 8. Strona WWW w skrócie

Stronę otwierasz pod adresem openClu w przeglądarce. Działa bez internetu, także przez punkt dostępowy. Bez
logowania możesz wszystko oglądać. Zmiany wymagają hasła administratora: kliknij przycisk zmiany, a strona poprosi
o hasło i potem wykona akcję.

![Okno logowania](img/ok-login-1280.png)

*Okno „Zaloguj się” po kliknięciu przycisku zmiany, gdy nie jesteś zalogowany: pole „Hasło”, „Anuluj” i „Zaloguj się”.*

Na telefonie menu jest na dole ekranu. Zakładki Płytka, Powiadomienia, Ekran, Pamięć i Serwis są w menu „Więcej”.

| Zakładka | Do czego służy |
|---|---|
| Przegląd | stan płytki, sieci i CLU, wszystkie usterki (rozdz. 11) |
| Moduły | lista wirtualnych modułów i ich porty; tu je dodajesz i łączysz ze źródłami |
| Źródła | piny płytki, czujniki 1-Wire, kanały MQTT |
| Ustawienia | sieć, zasilanie, procesor, CLU, MQTT, dostęp (zmiana hasła) |
| Płytka | magistrale (1-Wire, I2C), ekspandery i piny |
| Powiadomienia | wysyłanie powiadomień o usterkach przez MQTT |
| Ekran | podgląd ekranu płytki (tylko płytki z ekranem) |
| Pamięć (Zasoby) | zużycie pamięci i obciążenie procesora |
| Serwis | aktualizacja, kopia ustawień, dziennik, restart, ustawienia fabryczne |

![Przegląd – strona główna openClu](img/ok-status-1280.png)

*Zakładka Przegląd na komputerze: nagłówek stanu („openClu działa, ale wymaga uwagi.”), jedna uwaga (brak danych na
portach pomiarowych) i karty CLU oraz Sieć.*

<img src="img/ok-status-390.png" width="260" alt="Przegląd na telefonie">

*Ta sama zakładka na telefonie. Menu jest na dole ekranu, „Więcej” otwiera pozostałe zakładki.*

![Moduły – lista modułów na magistrali](img/ok-modules-1280.png)

*Zakładka Moduły: lista wirtualnych modułów z typem, numerem seryjnym i liczbą podłączonych portów. Pierwszy moduł jest
rozwinięty: porty bez źródła (DOUT 1–8, DIN 1–8) i przycisk „Podepnij kolejno…”.*

![Źródła – zaciski i kanały](img/ok-plugins-1280.png)

*Zakładka Źródła: piny płytki, termometry 1-Wire, kanały MQTT.*

Szczegółowy opis każdej zakładki i wszystkich ustawień: rozdz. 22.

---

## 9. Pierwsze użycie: przycisk, termometr, MQTT, panel

Każdy przykład przebiega tak samo: dodajesz wirtualny moduł (zakładka Moduły), podłączasz jego port do źródła (zakładka
Źródła albo okno „Podłącz…”), a w OM odświeżasz moduły i przypisujesz akcję do zdarzenia portu.

![Port wirtualnego modułu i źródło](img/diagrams/port-zrodlo.svg)

*Porty modułu `IO_MODULE_DIN_8` i huba 1-Wire podłączone do źródeł: pinu, kanału MQTT, przekaźnika i termometrów.*

### Przycisk na wejściu płytki

Chcesz, żeby naciśnięcie przycisku wywoływało zdarzenie w OM.

![Przycisk podłączony do wejścia cyfrowego](img/diagrams/przycisk-wejscie.svg)

*Przycisk na KC868-A2v3 (zacisk DI1 i GND) oraz na pinie GPIO pozostałych płytek.*

KC868-A2v3: podłącz przycisk między zaciskiem DI1 a GND (P6-1 i P6-8). Moduł wbudowany `INTERNAL_IO_MODULE_DIN_8` już
obsługuje to wejście, więc przejdź od razu do kroku 4 poniżej. Styk ma być bezpotencjałowy: nie podawaj na DI1 napięcia.

Pozostałe płytki:

1. Podłącz przycisk między wolnym pinem a GND (masą). Wolne piny pokazuje zakładka Źródła, część „Zaciski płytki”, pod
   „Wolne zaciski”. Na DevKitC użyj na przykład GPIO5. Na Waveshare Touch-LCD-4.3 GPIO6 jest wejściem 1-Wire, a wolne
   GPIO11–13 są na gnieździe microSD, więc do przycisku wygodniejsza jest inna płytka albo przycisk przez MQTT.
2. W zakładce **Moduły** kliknij „Dodaj moduł”, wybierz `IO_MODULE_DIN_8` i kliknij „Zapisz”.
3. W zakładce **Źródła**, w części „Zaciski płytki”, kliknij „Podłącz…” w wierszu swojego pinu, wybierz port DIN 1
   tego modułu, kliknij „Podłącz”, a potem „Zapisz” na dole strony. Pin ma domyślnie włączone podciąganie do 3,3 V;
   zaznacz „Odwróć”, żeby naciśnięcie
   dawało 1.
4. W OM użyj „Odśwież moduły” (tylko po dodaniu modułu), przypisz w projekcie akcję do zdarzenia wejścia DIN1 (na
   przykład `OnClick`) i wyślij projekt.
5. Naciśnij przycisk. Przy porcie DIN 1 w zakładce Moduły zmienia się stan, a CLU wykonuje akcję przypisaną do
   zdarzenia.

![Dodawanie modułu](img/ok-add-module-1280.png)

*Do kroku 2: po „Dodaj moduł” pojawia się nowy moduł z polami „Typ”, „Nazwa” i „Numer seryjny” oraz przyciskiem „Usuń
moduł”. Zmiana zacznie działać po kliknięciu „Zapisz”.*

![Okno Podłącz](img/ok-connect-1280.png)

*Do kroku 3: okno „Podłącz…” (tu otwarte z kanału MQTT; z pinu wygląda tak samo) z portami modułu `IO_MODULE_DIN_8`;
wolne porty mają znacznik „wolny”, przycisk „Podłącz” staje się aktywny po wyborze portu.*

<img src="img/ok-connect-390.png" width="260" alt="Okno Podłącz na telefonie">

*To samo okno na telefonie.*

### Termometry 1-Wire

![Podłączenie czujników 1-Wire](img/diagrams/1wire-przewody.svg)

*Czujniki DS18B20 równolegle na jednej linii z rezystorem 4,7 kΩ oraz złącza 1-Wire każdej płytki.*

1. Podłącz czujniki DS18B20 trzema przewodami: GND, dane i 3,3 V. Tryb „pasożytniczy” (dwa przewody) nie jest
   obsługiwany. Wejście 1-Wire jest na Waveshare Touch-LCD-4.3 w złączu Sensor (GPIO6), na DevKitC i RS485-CAN na GPIO4,
   na KC868-A2v3 na GPIO18 i GPIO8, na POE-8DI-8DO na GPIO1, na KC868-A8 na GPIO14 (złącze TEM/HUMI 1#). Na KC868-A2v3
   rezystor 4,7 kΩ jest na płytce; na pozostałych dołóż go między linią danych a 3,3 V.
2. W zakładce **Płytka**, w części „Magistrale”, znajdź magistralę 1-Wire (`ow1`) i włącz jej przełącznik. Zmiana
   działa od razu. Jeśli magistrali nie ma, kliknij „Dodaj magistralę 1-Wire”.
3. Podłącz termometr. openClu skanuje magistralę co minutę i sam podpina nowy czujnik do pierwszego modułu-huba
   z wolnym miejscem (`DIGITAL_INPUT_MINI_FM` albo `ANALOG_DIN`). Gdy na liście nie ma żadnego huba, openClu sam
   dodaje `DIGITAL_INPUT_MINI_FM`. Przegląd pokazuje wtedy ostrzeżenie „Nowy termometr <ROM> podłączony – wykonaj
   discovery w projekcie Grenton (Object Manager)” (i „Nowy moduł 1-Wire <SN> dodany – …” dla nowego huba). Przy
   pełnych hubach (25 czujników) czujnik zostaje niepodpięty, a przegląd podaje powód.
4. W OM użyj „Odśwież moduły”, dodaj czujnik (`ONEW_SENSOR`) do projektu i wyślij projekt. Ostrzeżenie znika.

![Termometry 1-Wire](img/ok-onewire-1280.png)

*Lista termometrów w zakładce Źródła. „Skanuj” jest szary, bo magistrala 1-Wire tej płytki jest wyłączona
(termometry na zrzucie pochodzą z kanałów MQTT). Od 1.39.0 termometr z magistrali ma „Odepnij” tylko wtedy, gdy
nie odpowiada.*

Każdy termometr możesz skalibrować osobno: korektę odczytu y = a · x + b ustawiasz na stronie WWW, zob.
[Korekta wskazań termometrów 1-Wire](#korekta-wskazań-termometrów-1-wire) (rozdz. 20).

### Przyciski przez MQTT

1. W **Ustawienia → MQTT** włącz „Łącz z brokerem MQTT”, wpisz adres w postaci `mqtt://192.0.2.10:1883`
   (adres brokera, na przykład Home Assistant), użytkownika i hasło brokera, a potem kliknij „Zapisz”.
2. W zakładce **Moduły** dodaj `IO_MODULE_DIN_8`, jeśli nie masz wolnego.
3. W zakładce **Źródła**, w części „MQTT – kanały”, kliknij „Dodaj wejście”, ustaw typ „binarny” i temat, na przykład
   `example/przycisk-garaz`, a potem kliknij „Zapisz”.
4. Kliknij „Podłącz…” przy kanale, wybierz port DIN 1, kliknij „Podłącz” i „Zapisz”.
5. W OM użyj „Odśwież moduły”, przypisz akcję do zdarzenia wejścia DIN1 (na przykład `OnClick`) i wyślij projekt.
6. Sprawdź: wyślij komendę `click` na ten temat z Home Assistant (usługa `mqtt.publish`) albo z programu MQTT
   Explorer.

![Kanał MQTT podłączony do wejścia cyfrowego](img/ok-mqtt-channel-1280.png)

*Kanał binarny „przycisk” podłączony do portu DIN: pod kluczem JSON widać podpowiedź o wartościach i gestach, a
rozwinięta „Ostatnia wiadomość” ma przycisk „Podsłuchaj temat lub wklej przykład…”.*

![Okno podsłuchu tematu](img/ok-mqtt-picker-1280.png)

*Okno „Temat i klucz JSON”: wklejenie przykładowej wiadomości albo „Słuchaj” na wybranym temacie, żeby ustawić klucz
JSON.*

Kanał podłączony do wejścia cyfrowego przyjmuje cztery komendy opisujące rodzaj naciśnięcia. Komendy pisz małymi
literami:

| Treść wiadomości | Co robi | Czas naciśnięcia | Zdarzenie w OM |
|---|---|---|---|
| `click` | jedno szybkie stuknięcie | 0,2 s | `OnClick` |
| `short` | przytrzymanie przez chwilę | 1,2 s | `OnShortPress` (oraz `OnHold` po 1 s) |
| `long` | długie przytrzymanie | 2,6 s | `OnLongPress` (oraz `OnHold` co 0,5 s od 1 s) |
| `hold:<s>` | przycisk trzymany `<s>` sekund (liczba całkowita od 1 do 600) | `<s>` s | do 2 s `OnShortPress`, powyżej 2 s `OnLongPress` |

openClu sam wciska i puszcza wejście według własnego zegara, więc opóźnienia sieci nie zmieniają czasu naciśnięcia.
Moduł wywołuje też `OnPress`, `OnRelease` i `OnValueChange`, jak przy prawdziwym przycisku.

![Czas naciśnięcia przy komendach MQTT](img/diagrams/mqtt-przycisk-czas.svg)

*Oś czasu komend `click`, `short`, `long` i `hold:5` ze zdarzeniami, które wywołuje moduł.*

Możesz też wysłać `1` i `0`: `1` ustawia wejście jako wciśnięte, a `0` jako puszczone. Wtedy czas
naciśnięcia liczy się od jednej wiadomości do drugiej i zależy od opóźnień w sieci. Zgubiona wiadomość `0` zostawia
wejście wciśnięte, więc do przycisków używaj raczej komend z tabeli.

Za trwającą komendą mogą czekać w kolejce najwyżej dwie; każda następna jest odrzucana. Wiadomość `0` albo `1` przerywa
trwającą komendę i czekające. Gdy kanał zostanie wstrzymany, połączenie z brokerem się zerwie albo openClu przeładuje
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

Płytka z ekranem dotykowym działa jako panel dotykowy SmartPanel (`SMART_PANEL_FM_4`). Object Manager
widzi go jak zwykły SmartPanel: w OM ustawiasz jego strony, przyciski i termostat, a płytka wyświetla je na ekranie
i reaguje na dotyk. Naciśnięcia przycisków i zmiany termostatu trafiają do CLU tak samo jak z oryginalnego panelu.
Obsługa jest częściowa; szczegóły w [rozdziale o zgodności](#15-zgodność-z-clu-i-odstępstwa).

Dotyczy tylko płytki Waveshare Touch-LCD-4.3. Na openClu może być najwyżej jeden panel.

1. W zakładce **Moduły** dodaj `SMART_PANEL_FM_4` i kliknij „Zapisz”.
2. W OM użyj „Odśwież moduły”.
3. W OM ustaw strony, przyciski i termostat panelu w projekcie i wyślij projekt.
4. Na ekranie płytki pojawia się panel. Port temperatury panelu (`TEMP`) możesz podłączyć do czujnika 1-Wire w zakładce
   Źródła. Porty światła i temperatury bez źródła podają stałe wartości (rozdz. 15.4).

Widok ekranu i gest otwierania ekranu serwisowego: rozdz. 21.

---

## 10. Utrzymanie: aktualizacja, kopia, reset, wycofanie

### Aktualizacja przez sieć

openClu nie sprawdza sam, czy jest nowa wersja: obserwuj stronę
[Releases](https://github.com/maciejs20/openCluPub/releases)
(na GitHubie: Watch → Releases).

1. Pobierz nowy plik `firmware.bin` ze strony Releases (w archiwum zip swojej płytki).
2. Zrób kopię ustawień (niżej).
3. Zaloguj się i wejdź w **Serwis → Aktualizacja firmware**, wybierz plik `firmware.bin` i kliknij „Wgraj”. Jeśli
   strona ostrzega, że plik nie wygląda na firmware openClu, sprawdź, czy wybrałeś `firmware.bin` z archiwum swojej
   płytki. „Wgraj mimo to” jest tylko dla obrazów skompilowanych samodzielnie. Na Waveshare Touch-LCD-4.3 wgraj też
   `assets.bin` w części „Grafika i czcionki”, jeśli wymaga tego opis wydania.
4. Poczekaj kilka minut. Gdy aktualizacja się skończy, strona się przeładuje, a karta „Urządzenie” pokaże nową wersję.
   openClu potwierdza nowy firmware po 60 s poprawnej pracy. Jeśli w pierwszej minucie pracy openClu się zawiesi albo
   zrestartuje, sam wraca do poprzedniej wersji.

Aktualizacja zachowuje ustawienia, hasła, klucz projektu, pliki projektu, listę modułów i konfigurację źródeł.
Jeśli wydanie zmienia tablicę partycji, opis wydania ([CHANGELOG.md](../CHANGELOG.md)) mówi to wprost; wtedy wgraj obraz
przez USB (rozdz. 17). Starszą wersję możesz wgrać tak samo, ale po cofnięciu wersji sprawdź ustawienia: nowsza wersja
mogła zmienić ich format. Aktualizacja skryptem `flash.py`: rozdz. 17.

![Aktualizacja firmware w Serwisie](img/ok-ota-1280.png)

*Serwis → „Aktualizacja firmware” i „Grafika i czcionki (assets.bin)”: pole wyboru pliku i przycisk „Wgraj” (nieaktywny,
dopóki nie wybierzesz pliku).*

### Kopia ustawień

Serwis → Kopia ustawień → „Pobierz kopię” zapisuje plik `openclu-config.json`, „Przywróć z pliku…” wczytuje go
z powrotem.

- Kopia zawiera: ustawienia (sieć, MQTT, CLU), magistrale, ustawienia pinów i kanałów MQTT oraz korektę
  termometrów. Hasło Wi-Fi, Secret Key i hasło MQTT są w niej zapisane jawnym tekstem, a hasło administratora tylko jako
  skrót. Przechowuj plik bezpiecznie.
- Kopia nie zawiera: listy modułów i tego, który port modułu jest podłączony do którego źródła, ani projektu z OM.
  Po przywróceniu kopii na nowej płytce dodaj moduły i podłącz porty od nowa, a projekt wyślij z OM.
- Zapisz sobie listę modułów: typ, numer seryjny i podłączone źródła (na przykład zrzutem ekranu zakładki Moduły).
  Projekt w OM jest przypisany do numerów seryjnych modułów, więc po wyczyszczeniu pamięci płytki dodaj moduły z tymi
  samymi numerami.
- Kopię przywrócisz tylko na płytce tego samego typu.

### Ustawienia fabryczne

Serwis → Ustawienia fabryczne → „Przywróć fabryczne…” (po zalogowaniu) kasuje sieć, hasła (także administratora) i
wszystkie ustawienia oraz generuje nowy Secret Key. Zostają: klucz projektu, pliki projektu, lista modułów i pliki
źródeł. Klucz projektu zostaje, więc OM powinien dalej komunikować się z openClu; nowy Secret Key jest potrzebny, gdy
dodajesz CLU do projektu od nowa. Tego zachowania nie sprawdzono na sprzęcie. Po resecie płytka z Wi-Fi uruchamia punkt
dostępowy.

### Zapomniane hasło administratora

Hasła nie da się zresetować przez sieć ani na samym urządzeniu. Jedyny sposób:

1. Skasuj pamięć płytki: w ESP Tool kliknij „Erase Flash” albo w wierszu poleceń `esptool --port <port> erase-flash`.
2. Wgraj obraz jak przy pierwszym uruchomieniu (rozdz. 7, krok 2). Kto kompiluje ze źródeł, może użyć `flash.py`
   z opcją `--erase-all` (rozdz. 17).
3. Płytka startuje jak nowa: ustaw hasło, przywróć ustawienia z kopii (jeśli ją masz), dodaj moduły z tymi samymi
   numerami seryjnymi, podłącz porty i wyślij projekt ponownie z OM.

To kasuje ustawienia i wszystkie pliki, więc regularna kopia ustawień oszczędza dużo pracy.

### Rezygnacja z openClu

1. Jeśli myślisz o powrocie, zrób kopię ustawień i zapisz listę modułów (wyżej).
2. W OM usuń openClu z projektu (CLU i jego moduły) i wyślij projekt do pozostałych CLU. Obiekty i skrypty, które
   odwołują się do modułów openClu, przestaną działać, więc przenieś tę logikę na prawdziwe moduły.
3. Wyczyść płytkę: `esptool --port <port> erase-flash`. Potem wgraj firmware producenta płytki (według jego
   instrukcji) albo inny własny.
4. Wgranie innego produktu tego samego autora przez sieć kasuje dane openClu przy pierwszym starcie nowego
   produktu.

### Dziennik, autotest, zrzut awarii

- Dziennik (Serwis → Dziennik) to bieżące komunikaty urządzenia z datą i godziną. Możesz wybrać poziom, szukać w treści,
  wstrzymać dopisywanie, pobrać do pliku i wyczyścić widok.
- Autotest (Serwis → „Uruchom autotest”) sprawdza sprzęt płytki.
- Pełny test sprzętu (Serwis → „Pełny test sprzętu”, po zalogowaniu) sprawdza całą wolną pamięć RAM i PSRAM, czyta
  całą pamięć flash, sprawdza obraz firmware, partycje i układy płytki (I2C, zegar RTC, PHY Ethernet, magistrale
  1-Wire). Trwa kilkadziesiąt sekund. Na ten czas emulacja CLU jest wstrzymana: Object Manager widzi CLU jako
  niedostępne, a projekt nie działa. Test niczego nie zapisuje i nie przełącza wyjść. Wynik każdego kroku pojawia się
  na liście pod przyciskiem.
- Zrzut pamięci z awarii (Serwis) jest widoczny tylko po awarii. Dołącz go do zgłoszenia (rozdz. 13). Zrzut zapisany
  przez inne oprogramowanie (na przykład fabryczny program płytki) Serwis pokazuje jako „Zrzut z innego
  oprogramowania”: to nie jest usterka openClu i nie wywołuje powiadomienia; „Pobierz” i „Usuń” działają
  tak samo.

![Autotest i pełny test sprzętu](img/ok-hwtest-1280.png)

*Serwis: karty „Autotest” i „Pełny test sprzętu”. Pełny test uruchamia dopiero kliknięcie przycisku po zalogowaniu.*

![Dziennik w Serwisie](img/ok-system-1280.png)

*Serwis → Dziennik: wpisy z datą, godziną i poziomem (I – informacja, W – ostrzeżenie), z filtrem poziomu, polem
szukania i przyciskami „Wstrzymaj”, „Pobierz”, „Wyczyść”.*

---

## 11. Co oznaczają komunikaty na stronie Przegląd

Na górze strony Przegląd jest nagłówek stanu. Może mieć jedną z trzech postaci:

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
| „openClu nie jest w sieci Wi-Fi” | płytka działa jako punkt dostępowy; kliknij „Wybierz sieć”, wybierz swoją sieć i wpisz hasło |
| „Brak hasla administratora” | nie ustawiłeś hasła; ustaw je na pierwszym ekranie |
| „Ethernet: brak kabla”, „Ethernet bez adresu IP (DHCP)” | sprawdź kabel i serwer DHCP routera |
| „Brak Secret Key”, „Brak klucza projektu z OM” | nie dodałeś jeszcze openClu do projektu w OM; zrób to (rozdz. 7, krok 4) |
| „Zaden projekt CLU nie dziala” | nie wysłałeś jeszcze projektu z OM |
| „CLU czeka na konfigurację z Object Managera” | informacja, nie usterka: płytka nie ma jeszcze projektu; dodaj openClu w OM i wyślij projekt (rozdz. 7, krok 4) |
| „Odrzucone ramki CLU” | ostrzeżenie, gdy odrzucono co najmniej 20 ramek z rzędu; znika, gdy OM rozmawia z openClu poprawnym kluczem |
| „Błędne hasła administratora” | informacja od 3 nieudanych logowań od startu; sprawdź, czy ktoś nie zgaduje hasła |
| „Nowy termometr … podłączony”, „Nowy moduł 1-Wire … dodany” | wykonaj discovery w projekcie Grenton (rozdz. 9, „Termometry 1-Wire”); znika po wysłaniu projektu z tym czujnikiem |
| „CLU w trybie awaryjnym” | skrypt się nie wczytał; sprawdź dziennik; zwykle projekt zawiera obiekt, którego openClu nie ma (rozdz. 12) |
| „Obiekty bez wtyczki openClu” | projekt z OM używa obiektu, którego openClu nie obsługuje; taki obiekt nic nie robi |
| „Moduly spoza listy urzadzen” | projekt używa modułów, których nie dodałeś na stronie Moduły |
| „Lista modulow odrzucona” | plik listy modułów był uszkodzony; openClu pracuje na liście domyślnej, następny zapis nadpisze plik |
| „Pamiec plikow sformatowana przy starcie” | system plików się nie zamontował i został sformatowany; przywróć kopię i wyślij projekt ponownie |
| „Brak polaczenia z brokerem MQTT” | sprawdź adres brokera, użytkownika i hasło w Ustawienia → MQTT |
| „Korekta termometrow 1-Wire nie dziala” | plik korekty jest uszkodzony; odczyty trafiają do CLU bez korekty |
| „Ostatni restart byl awaria” | płytka zrestartowała się po awarii; pobierz zrzut z Serwisu i zgłoś go (rozdz. 13) |
| „Malo wolnej pamieci RAM” | za dużo modułów, kanałów albo skryptów jak na płytkę |

Usterek jest znacznie więcej niż w tabeli. Pełna lista kodów, tekstów i wag: `GET /api/faults/catalog` i
[architektura.md](architektura.md). Pod nagłówkiem są karty z danymi: CLU, Urządzenie, Sieć, RAM i PSRAM, Stan źródeł,
Sprzęt i zadania.

---

## 12. Najczęstsze pytania i rozwiązywanie problemów

**Nie widzę punktu dostępowego openClu-XXXX.**
Punkt wyłącza się 120 s po ustawieniu hasła i połączeniu z siecią. Jeśli sieć zniknie, punkt włączy się po
5 minutach (ustawienie „Punkt dostępowy”: „Gdy brak sieci (po 5 min)”). Na płytce z ekranem można go włączyć od
razu przyciskiem „Uruchom punkt dostępowy” na ekranie serwisowym. Płytki z Ethernetem (KC868-A2v3, KC868-A8,
POE-8DI-8DO) nie mają punktu dostępowego.

**Zmieniłem router albo hasło Wi-Fi.**
openClu nie połączy się ze starą siecią. Po 5 minutach bez sieci włączy punkt dostępowy openClu-XXXX: połącz się
z nim i wybierz nową sieć jak w rozdz. 7, krok 3. Na płytce z ekranem możesz włączyć punkt od razu na ekranie
serwisowym.

**Płytka z Ethernetem nie odpowiada pod żadnym adresem.**
Sprawdź, czy w sieci działa serwer DHCP i czy płytka jest na liście urządzeń routera. Bez adresu płytka
z ustawieniami fabrycznymi po 60 s przechodzi w tryb serwisowy i dalej czeka na DHCP. Gdy adres się pojawi, wejdź
w Ustawienia → Sieć i kliknij „Zapisz”.

**Wi-Fi co jakiś czas się zrywa.**
Wi-Fi zależy od siły sygnału, zakłóceń i przełączania między punktami dostępowymi routera. Przenieś płytkę bliżej
routera albo użyj płytki z Ethernetem (KC868-A2v3, KC868-A8, POE-8DI-8DO): kabel nie ma tych problemów. Jeśli sieć ma
kilka punktów dostępowych, włącz w Ustawienia → Sieć „Przechodzenie między punktami dostępu”: openClu przejdzie do
silniejszego punktu tej samej sieci (rozdz. 22.4).

**OM nie znajduje openClu.**
Sprawdź, czy komputer z OM jest w tej samej podsieci, czy zapora przepuszcza UDP, czy strona Przegląd nie zgłasza
błędu CLU (na przykład nieważny Secret Key) i czy emulacja działa. Na płytkach z Ethernetem w trybie serwisowym CLU
nie startuje.

**Projekt nie wczytuje się, płytka uruchamia się ponownie w trybie awaryjnym.**
Błąd skryptu kończy się trybem awaryjnym, jak w CLU. Sprawdź dziennik i stronę Przegląd. Częsta przyczyna:
projekt zawiera obiekt klasy, której openClu nie ma (moduł spoza katalogu, rozdz. 15.2). Taki obiekt nic nie robi.

**Moduł w OM ma napięcie 24 V, choć nic nie mierzę.**
To zamierzone: brak pomiaru nie może wyglądać dla CLU jak awaria (rozdz. 15.4).

**Wejście z MQTT reaguje natychmiast, mimo ustawionego `Inertion` (czas filtrowania drgań styków wejścia).**
Tak działa openClu: filtr dotyczy tylko wejść z pinów (rozdz. 15.4).

**Nie mogę podłączyć MQTT do modułu na płytce KC868 albo Waveshare POE-ETH-8DI-8DO.**
Moduł wbudowany ma stałe połączenia z zaciskami płytki. Dodaj nowy moduł i podłącz źródło do niego
(od 2.0.0 także na KC868-A8).

**Pliki projektu przepadły po starcie („pliki zresetowane”).**
System plików nie dał się zamontować i został sformatowany. Przywróć kopię ustawień, dodaj moduły i wyślij projekt
ponownie z OM.

**Przeglądarka: „Header fields are too long”.**
Rozdz. 7, krok 3.

**Po aktualizacji wróciła stara wersja.**
Nowy firmware nie przepracował 60 s bez awarii i openClu wrócił do poprzedniej wersji. Sprawdź dziennik i zrzut pamięci.

**Plik z aktualizacją jest odrzucany.**
Strona odrzuca plik innej płytki albo plik, który nie wygląda na firmware openClu. Wybierz `firmware.bin` z archiwum
swojej płytki (rozdz. 10).

**Zablokowane logowanie.**
Po 5 próbach z błędnym hasłem z jednego adresu trzeba odczekać 5 minut.

**Po restarcie openClu muszę zalogować się ponownie.**
Tak ma być. Sesje kończą się przy każdym restarcie.

**Zapomniałem hasła administratora.**
Rozdz. 10, „Zapomniane hasło administratora”.

**Adres z końcówką „local” (mDNS) nie działa.**
openClu nie rozgłasza nazwy przez mDNS. Użyj adresu IP albo nazwy `openclu-xy`, jeśli router zna nazwy urządzeń z DHCP.

**Czy mogę dodać moduł przekaźnikowy albo roletowy?**
Nie. Katalog modułów jest ograniczony (rozdz. 15.2). Do wejść i wyjść płytki służy moduł `IO_MODULE_DIN_8`.

**openClu nie znajduje czujnika 1-Wire albo czujnik znika.**
Sprawdź rezystor 4,7 kΩ (poza KC868-A2v3), osobne zasilanie czujnika, długość i topologię kabla (jedna linia,
nie gwiazda). openClu uznaje czujnik za zgubiony po 3 nieudanych odczytach co 60 s. Odczyt 85 °C albo −127 °C to
zwykle błąd zasilania lub kabla.

**Zegar pokazuje zły czas.**
Strefę czasową i serwer NTP ustawia projekt z OM, nie strona openClu (rozdz. 22). Sprawdź, czy projekt został
wysłany.

---

## 13. Zgłaszanie błędów

Zgłoszenie powinno zawierać:

- wersję firmware i nazwę środowiska (strona Przegląd, karta „Urządzenie”),
- płytkę (nazwa środowiska),
- opis: co zrobiłeś, czego się spodziewałeś i co się stało,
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

openClu ma zachowywać się dokładnie jak oryginalny CLU. Każda różnica wobec oryginału jest opisana w rejestrze
odstępstw (rozdz. 15.4). Gdy brakuje danych (np. pomiaru napięcia zasilania modułu), openClu podaje stałą wartość,
którą CLU uzna za poprawną (np. 24,0 V), a nie zero, które CLU odczytałby jako awarię.

openClu nie ma własnej logiki poza tym, co robi CLU, moduły i projekt z OM. Nie zapisuje się sam z siebie na zdarzenia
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
        │                    (wirtualne)               │
        │                         │                    │
        │      wtyczki źródeł: ESP32, PCF857x, 1-Wire, │
        │      MQTT                                    │
        │  sieć (Wi-Fi/Ethernet) · WWW · ekran · OTA   │
        └──────────────────────────────────────────────┘
```

- Sprzęt: ESP32-S3 z 16 MB flash i 8 MB PSRAM albo klasyczny ESP32 z 16 MB flash i 2 MB PSRAM (KC868-A8 z modułem
  N16R2). PSRAM jest wymagana we wszystkich obrazach.
- Zadania: firmware działa na FreeRTOS jako zestaw zadań o stałych priorytetach i rdzeniach: osobne zadanie dla sieci,
  dla ekranu, dla emulacji CLU z interpreterem Lua, dla serwera WWW i dla wtyczek. Watchdog pilnuje każdego zadania.
  Awaria jednego podsystemu nie zatrzymuje reszty. Jest zgłaszana na stronie Przegląd i w `/health/ready`.
- Emulacja CLU wobec OM: wykrywanie i przyjęcie do projektu przez OM (UDP 1234, szyfrowanie AES-128,
  TFTP na porcie 69 do wgrywania plików), obiekt CLU, Storage, cechy użytkownika, zdarzenia, pętla `SYSTEM.Loop`,
  wywołania między CLU, `clientRegister`/`clientReport`, odświeżanie modułów, konsola serwisowa telnet (port 24).
- Moduły TF-Bus: openClu nie ma fizycznej magistrali TF-Bus. Moduły są wirtualne:
  ich listę ustawia się na stronie WWW (zakładka „Moduły”), a openClu zgłasza je OM w pliku `config.txt` jak moduły
  podłączone do magistrali. Najwyżej 48 modułów i 160 czujników 1-Wire w tabeli obiektów, jak w CLU (fizycznie
  do 25 na magistralę, rozdz. 16.1).
- Obiekty i Lua: OM generuje `om.lua` (i ewentualnie `user.lua`), które openClu wykonuje we własnym
  interpreterze Lua 5.3, tak jak CLU. Obiekty wirtualne CLU (Timer, Storage, Scheduler, Calendar, Thermostat,
  PresenceSensor itd.) openClu ma ich własne implementacje.
- Wtyczki (źródła): port modułu wiąże się z kanałem wtyczki. Wtyczki są wbudowane w firmware: `esp32` (piny
  sterownika), `pcf857x` (ekspandery I2C), `onewire` i `mqtt`. Nie dodaje się ich ani nie
  usuwa. Magistrale i ekspandery dodaje się w zakładce „Płytka”, MQTT włącza się w „Ustawieniach”. Kanał ma
  identyfikator `<wtyczka>/<kanał>`, np. `esp32/gpio6`.

### 14.3 Rodzaje obrazu

| Rodzaj | Katalog w `bin/` | Co robi | Wymagania |
|---|---|---|---|
| pełny | `full` | pełna emulacja CLU z interpreterem Lua i wszystkimi źródłami dostępnymi na płytce | ESP32-S3 z PSRAM albo ESP32 z 2 MB PSRAM (KC868-A8 z modułem N16R2) |

Nazwa środowiska kompilacji ma postać `<płytka>-n<flash>[r<psram>]`, na przykład `waveshare-s3-lcd43-n16r8`.

Obraz LITE (emulacja CLU bez Lua dla KC868-A8 z fabrycznym modułem) usunięto w 1.36.0; zostaje tylko pełna wersja.

### 14.4 Czego openClu nie robi

- Nie emuluje Z-Wave. Nie ma obiektów Z-Wave, a metody Z-Wave obiektu CLU zwracają `nil`.
- Nie obsługuje modułów TF-Bus 1.0 ani DALI (`DALI_MASTER`, `DALI_GEAR`, `DALI_GEAR_DT8`).
- Nie aktualizuje firmware CLU ani modułów z OM. Ma własną aktualizację, a ramki aktualizacji z OM ignoruje.
- Nie łączy się z chmurą producenta ani z aplikacją mobilną. Statystyki (`StatisticState`, `Load`) są tylko
  zapisywane.
- Nie dodaje własnej logiki ani własnych plików interfejsu dla OM.
- openClu nie ma fizycznej magistrali TF-Bus. Nie podłączysz do openClu prawdziwego modułu TF-Bus.
- 1-Wire działa tylko jako czujniki `ONEW_SENSOR` przypisane do modułu-huba.

## 15. Zgodność z CLU i odstępstwa

### 15.1 Współczynnik zgodności

Zgodność jest liczona dla płytek S3 z Lua jako
`(pełne + 0,5 × częściowe) / elementy w zakresie × 100 %`. Elementy w zakresie to wszystkie poza elementami
„poza zakresem”. Szczegóły: [zgodnosc.md](zgodnosc.md).

| Obszar | Zgodność | Elementy w zakresie | Pełne / częściowe | Poza zakresem |
|---|---|---|---|---|
| Usługi sieciowe i protokół | 96 % | 45 | 41 / 4 | 12 |
| Konsola telnet (port 24) | 71 % | 39 | 19 / 17 | 9 |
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
| czujnik 1-Wire `ONEW_SENSOR` na hubie | częściowe | do 25 czujników na hub |
| limit 48 modułów, 160 czujników 1-Wire w tabeli obiektów | pełne | na płytkach S3; fizycznie do 25 czujników na magistralę |
| `RELAY_FM`, `RELAY_DIN_2/4`, `DIGITAL_IN_DIN`, `DIGITAL_IN_FM` | brak | planowane jako pierwsze |
| `ROLLER_SH_DIN`, `ROLLER_SH_DIN_3`, `ROLLER_SH_DIN_4`, `ROLLER_SH_FM` | brak | planowane |
| `DIMMER_MOSFET_DIN/FM`, `LED_RGBW_DIN/FM` | brak | planowane |
| `TOUCH_PANEL_FM_4/8` (także „PLUS”) | brak | planowane |
| `MULTISENSOR`, `RS232_CONTROLLER_DIN`, `GRENTON_SWITCH_FM` | brak | |
| moduły TF-Bus 1.0, DALI | brak / poza zakresem | nie będą oferowane |
| Z-Wave, moduły wewnętrzne CLU Wi-Fi | poza zakresem | |

### 15.3 Pozostałe obszary w skrócie

- Usługi sieciowe i protokół (96 %): wykrywanie przez OM, nadawanie adresu, klucze (fabryczny, prywatny
  z Secret Key, projektu), wgrywanie plików przez TFTP, monitorowanie cech, wywołania między CLU. Różnice: ramki
  aktualizacji firmware, generowania certyfikatów i pomiarów są ignorowane, a datagram powyżej ok. 1472 B nie
  jest obsługiwany.
- Konsola telnet, port 24 (71 %): większość poleceń serwisowych (`ipconfig`, `lsmod`, `mem`, `setsn` …)
  działa. Część różni się szczegółami: `mem` nie testuje pamięci flash, `msg_debug` wypisuje odszyfrowane ramki,
  ale bez debugowania MQTT. `gen_cert` jest zaślepką: odpowiada komunikatem błędu i nic nie generuje.
- Obiekt CLU (99 %): prawie wszystkie cechy i metody. `BusVoltage` to stała 24,0 V.
- Środowisko Lua (98 %): Lua 5.3, biblioteki jak w CLU. `require` szuka też na `m:`. `SYSTEM.Wait` poza
  korutyną blokuje najwyżej 30 s.
- Obiekty wirtualne (83 %): klasy wirtualne CLU mają status pełny według analizy autora; części zachowań nie
  potwierdzono na prawdziwym CLU.
- Pliki `a:` i `m:` (94 %): wolumin `m:` jest trzymany w pamięci flash i przetrwa restart. W CLU jest to
  dysk RAM o rozmiarze 6 MB.

### 15.4 Znane odstępstwa od CLU

Pełny rejestr: [odstepstwa.md](odstepstwa.md). Najważniejsze dla użytkownika:

- Zasilanie i magistrala: moduły z obiektem `PowerSupplyVoltage` zawsze podają 24,0 V. `BusVoltage` CLU to
  też 24,0 V. Nie ma czego mierzyć, a 0 V CLU uznałoby za awarię.
- `Connected` modułu jest `true` dla każdego modułu na liście openClu.
- Restart skryptów zamiast procesora: `req_reset` przeładowuje skrypty Lua, a nie restartuje procesora.
  `Uptime` nie jest zerowany.
- Błąd wczytania skryptu uruchamia ponownie całą płytkę w trybie awaryjnym, jak ścieżka `bad_m.lua` w CLU.
- Wolumin `m:` jest w pamięci flash zamiast w RAM.
- Porty bez źródła podają stałe wartości: temperatura panelu 21,0 °C, światło 0 %, AnalogIN 0 V.
- 1-Wire: termometry z magistrali openClu przypisuje do huba sam, a czujniki z MQTT użytkownik (CLU dopasowuje je
  sam). Magistrala jest skanowana co 60 s; prawdziwy hub skanuje tylko przy starcie. openClu czyta magistralę co 60 s,
  wartość to średnia z 3 poprawnych odczytów, a czujnik jest uznawany za zgubiony po 3 nieudanych cyklach. openClu
  przyjmuje też DS18S20 i DS1822 (huby Grenton przyjmują tylko DS18B20). Najwyżej 25 czujników na hub. Odczyt można
  skorygować osobno dla każdego czujnika (rozdz. 20), czego CLU nie potrafi. `SensorSerialNumber` to cały 48-bitowy
  numer czujnika, liczba dodatnia, jak w prawdziwym CLU (przed 2.0.0 OM pokazywał liczbę ujemną albo obciętą).
- Wejścia DIN z MQTT nie przechodzą przez filtr `Inertion` modułu. Wejścia z pinów przechodzą.
- Z-Wave nie jest emulowany.
- Moduły spoza katalogu (TF-Bus 1.0, DALI) nie są oferowane. Obiekt klasy, dla której openClu nie ma
  implementacji, zwraca `nil`. Projekt OM z takim obiektem się nie wczyta.
- SmartPanel zgłasza się jako firmware 7.0.3 / API 7, a jego strona termostatu działa jak w firmware 7.0.6.
  Czcionki ekranu są własne (DejaVu Sans) i mogą różnić się o 1–2 px. Dotknięcie przycisku może dotrzeć do
  250 ms później niż na module.
- Wykrywanie z innej podsieci nie zmienia adresu openClu. CLU nadałby sobie adres w podsieci OM.
- Kilka błędów CLU nie jest odtwarzanych (zawieszenia, zapis przypadkowych danych w haśle przy `setsn`, nieskończone
  pętle). openClu zachowuje się w tych miejscach poprawnie.
- Usługi własne (WWW, API, punkt dostępowy, aktualizacja przez sieć, źródła) są dodatkiem niewidocznym dla OM.

### 15.5 Plan prac

Kolejność według wagi:

1. **Moduły TF-Bus**, jedyna duża luka: najpierw proste moduły (`RELAY_FM`, `RELAY_DIN_2/4`, `DIGITAL_IN_DIN`,
   `DIGITAL_IN_FM`), potem rolety (`ROLLER_SH_DIN_3`), oświetlenie (ściemniacze, LED RGBW), panele dotykowe
   `TOUCH_PANEL_FM_4/8`, na końcu `MULTISENSOR`.
2. Konsola na porcie 24 (m.in. `gen_cert`).
3. Datagramy powyżej ok. 1472 B.
4. Sprawdzenie na prawdziwych modułach i na płytkach, które dotąd były tylko kompilowane.

Kolejność może się zmieniać. Bieżący stan opisuje plik [CHANGELOG.md](../CHANGELOG.md).

## 16. Sprzęt: możliwości i limity płytek

Szczegóły: [HARDWARE.md](../HARDWARE.md) i [targets.md](targets.md).

| Płytka | Środowisko | Rodzaj obrazu | Układ, flash, PSRAM | Ekran | Sieć |
|---|---|---|---|---|---|
| Waveshare ESP32-S3-Touch-LCD-4.3 | `waveshare-s3-lcd43-n16r8` (domyślne) | pełny | ESP32-S3, 16 MB / 8 MB | 4,3″ 800×480 RGB, dotyk GT911 | Wi-Fi |
| ESP32-S3-DevKitC-1 N16R8 | `esp32s3-devkit-n16r8` | pełny | ESP32-S3, 16 MB / 8 MB | brak | Wi-Fi |
| Waveshare ESP32-S3-RS485-CAN | `waveshare-s3-rs485can-n16r8` | pełny | ESP32-S3R8, 16 MB / 8 MB | brak | Wi-Fi |
| Kincony KC868-A2v3 | `kc868-a2v3-n16r8` | pełny | ESP32-S3, 16 MB / 8 MB | OLED 128×64 (ekran serwisowy) | Ethernet W5500 |
| Waveshare ESP32-S3-POE-ETH-8DI-8DO | `waveshare-s3-poe-8di8do-n16r8` | pełny | ESP32-S3, 16 MB / 8 MB | brak | Ethernet W5500, PoE |
| Kincony KC868-A8 (po wymianie modułu na ESP32-WROOM-32E-N16R2) | `kc868a8-n16r2` | pełny | ESP32, 16 MB / 2 MB | brak | Ethernet LAN8720 |

Na sprzęcie sprawdzone są Kincony KC868-A2v3 (do wersji 1.32.1), Waveshare ESP32-S3-Touch-LCD-4.3 (do wersji 1.32.x) i
Kincony KC868-A8 (wersja 2.0.3); Waveshare POE-8DI-8DO uruchomiono z wersją 2.0.3. Nowsze wersje przechodzą najpierw
testy automatyczne. Obrazy dla ESP32-S3-DevKitC-1 i Waveshare RS485-CAN są tylko kompilowane i sprawdzane testami
automatycznymi.

### 16.1 Co openClu obsługuje na każdej płytce

| Funkcja | Touch-LCD-4.3 | DevKitC | RS485-CAN | KC868-A2v3 | KC868-A8 | POE-8DI-8DO |
|---|---|---|---|---|---|---|
| ekran, dotyk, SmartPanel, uśpienie, podświetlenie | tak | – | – | ekran OLED serwisowy | – | – |
| Wi-Fi i punkt dostępowy konfiguracji | tak | tak | tak | – | – | – |
| Ethernet | – | – | – | W5500 (SPI) | LAN8720 (RMII) | W5500 (SPI), PoE |
| MQTT | tak | tak | tak | tak | tak | tak |
| MQTT z TLS (tylko przez API, strona oferuje `mqtt://`) | tak | tak | tak | tak | tak | tak |
| powiadomienia o usterkach przez MQTT (rozdz. 23) | tak | tak | tak | tak | tak | tak |
| 1-Wire, ekspander I2C | tak | tak | tak | tak | tak | tak |
| wartość ADC | tak | tak | tak | tak | – | tak |
| interpreter Lua | tak | tak | tak | tak | tak | tak |
| zegar RTC na płytce | – | – | PCF85063 | DS3231 | – | PCF85063 |

Limity:

| Limit | Płytki z ESP32-S3 | KC868-A8 (moduł N16R2) |
|---|---|---|
| moduły | 48 | 48 (2 stałe, własne za nimi od 2.0.0) |
| czujniki 1-Wire na magistralach (do 25 na magistralę i na hub) | Touch-LCD-4.3, POE-8DI-8DO: 25 (jedna magistrala); DevKitC, RS485-CAN, KC868-A2v3: do 100 (cztery magistrale) | 25 |
| czujniki w CLU (razem z termometrami z MQTT) | 160 | 160 |
| kanały pinów ESP32 | 8 (KC868-A2v3: 12) | 6 |
| ekspandery PCF857x | 10 | 2 |
| kanały MQTT | 16 | 16 |

Na KC868-A8 kanały MQTT, piny i ekspandery podłączysz do portów własnego modułu dodanego po modułach
stałych (od 2.0.0).

Szczegóły płytek:

- **Waveshare Touch-LCD-4.3.** 1-Wire na GPIO6 (złącze Sensor). Dla źródeł
  dostępne są GPIO6 oraz GPIO11–13, dopóki funkcja microSD jest w domyślnym trybie `gpio`. Ekran pokazuje
  SmartPanel (`SMART_PANEL_FM_4`) albo ekran serwisowy. Firmware wgrywa się przez złącze USB-C „UART” (mostek
  CH343P, z automatycznym resetem).
- **ESP32-S3-DevKitC-1 N16R8.** Bez ekranu. 26 pinów złącza dostępnych dla źródeł. 1-Wire na GPIO4.
- **Waveshare ESP32-S3-RS485-CAN.** Zegar RTC, piny GPIO1–14
  (złącza J4, P1), 1-Wire na GPIO4.
- **Kincony KC868-A2v3.** Ethernet W5500, dwa przekaźniki i dwa wejścia na płytce, dwie
  magistrale 1-Wire (GPIO18, GPIO8). OLED 128×64 pokazuje ekran serwisowy przez 5 minut po starcie i 5 minut po
  naciśnięciu przycisku S2. Pierwszy moduł `IO_MODULE_DIN_8` jest modułem wbudowanym płytki: jego cztery porty są
  na stałe połączone z przekaźnikami K1, K2 i wejściami DI1, DI2 (rozdz. 20).
- **Waveshare ESP32-S3-POE-ETH-8DI-8DO.** Ethernet W5500 z PoE, bez Wi-Fi. Wejścia DI1–DI8 na GPIO4–11, wyjścia
  tranzystorowe DO1–DO8 (tylko prąd stały do 40 V DC, nigdy 230 V AC) na ekspanderze TCA9554, RS485, zegar RTC,
  1-Wire na GPIO1 (jedyny wolny pin). Pierwszy moduł `IO_MODULE_DIN_8` jest modułem wbudowanym płytki: jego
  szesnaście portów jest na stałe połączonych z wyjściami DO1–DO8 i wejściami DI1–DI8 (rozdz. 20).
- **Kincony KC868-A8.** Tylko po wymianie modułu na ESP32-WROOM-32E-N16R2 i usunięciu bufora U17 oraz odgięciu nóżki
  INT wejść (albo przecięciu jej ścieżki do GPIO16; rozdz. 3).
  Ekspandery PCF8574 (wejścia DI1–DI8, przekaźniki K1–K8), 1-Wire na GPIO14, tylko Ethernet z DHCP. Dwa pierwsze
  moduły są stałe; od 2.0.0 własne moduły można dodać za nimi.

### 16.2 Wymagania

- ESP32-S3 z 16 MB flash i 8 MB PSRAM (octal) dla obrazu pełnego; na KC868-A8 moduł ESP32-WROOM-32E-N16R2
  (16 MB flash, 2 MB PSRAM). PSRAM jest wymagana zawsze.
- Do 1-Wire: rezystor podciągający 4,7 kΩ między linią danych a 3,3 V. Czujniki z osobnym zasilaniem, bez trybu
  pasożytniczego.

## 17. Kompilacja ze źródeł i wgrywanie

### 17.1 Gotowe obrazy albo kompilacja ze źródeł

**Gotowe obrazy.** Nie musisz niczego kompilować: pobranie obrazu opisuje rozdz. 7, krok 1. Archiwum zawiera
`firmware.bin`, bootloader, tablicę partycji, `boot_app0.bin`, na Waveshare Touch-LCD-4.3 także `assets.bin` (czcionki i
grafika ekranu), plik `flash_args` z adresami i `FLASH_USB.txt` z opisem. Wgranie opisuje rozdz. 17.2, a aktualizację
działającego openClu – rozdz. 10. Kompilacja ze źródeł jest potrzebna tylko wtedy, gdy chcesz zmieniać kod.

**Kompilacja ze źródeł.** Wymagania:

- Python 3 i git.
- [PlatformIO](https://platformio.org/): polecenie `pio` (instalacja: `pip install platformio`) albo rozszerzenie
  „PlatformIO IDE” do VS Code.
- PlatformIO sam pobiera platformę pioarduino 55.03.38 (Arduino 3.3.8 / ESP-IDF 5.5.4) i własny pakiet SDK
  `esp32-3.3.8-h-panel.10` z publicznego repozytorium `maciejs20/idf-sdk-openclu`. Suma SHA-256 pakietu jest sprawdzana
  przed każdą kompilacją. Pierwsza kompilacja pobiera około 1–2 GB, więc trwa dłużej niż następne.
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

`build_all.sh` wypisuje jeden wiersz na płytkę (OK/FAIL, zużycie RAM i flash). Wszystkie płytki, także
`kc868a8-n16r2`, powinny dać OK.

Poziomy kompilacji (`--tier 1|2|3`) dotyczą tylko osób rozwijających openClu, nie użytkownika gotowych obrazów:
poziom 1 buduje cztery płytki (KC868-A2v3, KC868-A8, RS485-CAN, POE-8DI-8DO), poziom 2 dodaje DevKitC i Touch-LCD-4.3,
poziom 3 jest tylko na zlecenie autora. Szczegóły: [targets.md](targets.md).

Gotowe obrazy trafiają do `bin/full/<env>/<wersja>/`:

- `firmware.bin` – do aktualizacji przez sieć,
- bootloader, tablica partycji, `assets.bin` (czcionki i grafika ekranu), `flash_args`, `upload.sh`, `target.json`,
  `FLASH_USB.txt` – komplet do wgrania przez USB,
- `firmware.elf` – do analizy zrzutów pamięci po awarii.

Numer wersji pochodzi z pierwszego nagłówka `CHANGELOG.md`. Obraz nie zawiera żadnej sieci Wi-Fi ani hasła.
Ustawia się je po pierwszym uruchomieniu.

### 17.2 Wgrywanie

Pierwsze wgranie zawsze przez USB; kroki i złącza każdej płytki: rozdz. 7, krok 2. Waveshare Touch-LCD-4.3 ma mostek
USB-UART CH343P (na starszych systemach może być potrzebny sterownik CH34x/CH343 producenta układu). Waveshare RS485-CAN
i Kincony KC868-A2v3 nie mają mostka: USB-C jest połączone wprost z wbudowanym portem USB układu ESP32-S3 (na macOS port
`/dev/cu.usbmodem*`) i sterownik nie jest potrzebny. Samo USB-C może nie zasilać KC868-A2v3: wgrywaj z podłączonym
zasilaniem 12/24 V. KC868-A8 wgrywaj z podłączonym zasilaczem 12 V i kablem USB-A – USB-C. Przy zwykłym wgrywaniu
nie używaj „Erase Flash”; kasowanie służy do odzyskania zapomnianego hasła (rozdz. 10).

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
  ustawione, a openClu połączył się ze swoją siecią. Wyłącza się nawet wtedy, gdy ktoś jest jeszcze do niego
  podłączony.
- openClu zgłasza routerowi nazwę `openclu-xy`, gdzie xy to dwa ostatnie znaki adresu MAC (zmienisz ją w Ustawienia → Sieć → „Nazwa w sieci”). Jeśli router
  rozwiązuje nazwy urządzeń z DHCP, zadziała też `http://openclu-xy`. Płytka, która miała wspólną nazwę
  `openclu`, przechodzi na nazwę z końcówką raz przy aktualizacji do 2.0.0; nazwa wpisana przez użytkownika
  zostaje. openClu nie rozgłasza nazwy przez mDNS, więc adresy z końcówką „local” nie działają.
- Płytka z Ethernetem i ustawieniami fabrycznymi, która nie dostanie adresu w ciągu 60 s od startu, przechodzi
  w **tryb serwisowy**: emulacja CLU, źródła i MQTT nie startują, a płytka dalej czeka na adres z DHCP. Gdy adres się
  pojawi, otwórz stronę, zapisz ustawienia sieci, a openClu uruchomi się ponownie już z emulacją CLU.

**Hasło administratora.** Pierwszy ekran strony każe je ustawić i pokazuje tylko kartę ustawienia hasła: bez menu,
dolnego paska i przycisku logowania, dopóki hasło nie jest ustawione. Hasło musi mieć co najmniej 8 znaków, w tym
co najmniej jedną cyfrę i jeden znak specjalny (drukowalny, nie litera i nie cyfra). Dopóki hasło nie jest
ustawione, każda strona prowadzi do tego ekranu, a API odpowiada 401 (poza `/health/*`, `GET /api/auth` i samym
ustawieniem hasła). Hasło jest przechowywane wyłącznie jako skrót PBKDF2-HMAC-SHA256 (10 000 iteracji, losowa sól
16 B).

### 18.2 Zasady dostępu

- Bez logowania można oglądać wszystko, co jest tylko do odczytu: stronę Przegląd, stan, dziennik i zapytania
  `GET`. Wyjątkiem są kopia ustawień (`GET /api/config/backup`) i zrzut pamięci (`GET /api/coredump`), które
  wymagają zalogowania. Hasła i Secret Key nie są pokazywane osobom niezalogowanym.
- Logowanie (samo hasło, bez nazwy użytkownika) jest potrzebne do każdej zmiany: konfiguracji, restartu,
  aktualizacji, kasowania danych, zmiany hasła. Bez zalogowania działają tylko wybudzenie ekranu
  (`POST /api/screen/wake`) i nowe skanowanie sieci Wi-Fi (`POST /api/wifi/scan`).
- Przyciski zmieniające ustawienia można nacisnąć także bez zalogowania. Otwiera się wtedy okno logowania, a po
  udanym logowaniu akcja wykonuje się raz.
- Pięć prób z błędnym hasłem z jednego adresu blokuje logowanie z tego adresu na 5 minut.
- Sesję przechowuje ciasteczko. Kończy się po wylogowaniu, po 24 godzinach bez użycia, najpóźniej po 4 dniach i przy
  każdym restarcie openClu. Jednocześnie może istnieć najwyżej 8 sesji; nowa wypiera najstarszą.
- Uwaga o bezpieczeństwie: openClu ufa sieci domowej, jak CLU (rozdz. 1). Konsola serwisowa na porcie 24 używa
  wbudowanego loginu CLU, jawnego w kodzie źródłowym (odstępstwo A-7). Na brokerze MQTT ustaw użytkowników i prawa
  dostępu (ACL).
- Zmiana hasła wymaga podania obecnego hasła i wylogowuje pozostałe przeglądarki.

## 19. Łączenie z Object Managerem

Object Manager (OM) to program producenta systemu Grenton. Bez niego openClu nie da się skonfigurować jako CLU
(projekt, skrypty, moduły). Pobierz go ze strony producenta. Zgodność sprawdzono z OM 1.13.1.

Zapora sieciowa komputera musi przepuszczać ruch OM w sieci lokalnej. Wykrywanie i polecenia to UDP na porcie 1234
openClu (odpowiedzi i rozgłoszenia wracają do OM), pliki projektu są przesyłane przez TFTP (UDP, port 69 openClu, dane
na portach dynamicznych). Wystarczy zezwolić programowi OM na ruch UDP w sieci prywatnej.

1. Zaloguj się i w zakładce **Ustawienia → CLU** sprawdź **Numer seryjny CLU** i **Secret Key**. Numer seryjny jest
   domyślnie wyliczony z adresu MAC („Z adresu MAC”). Wybierz „Własny”, żeby wpisać inny (liczba od 1 do 2147483647).
   Numer musi być niepowtarzalny i taki sam jak w projekcie OM; po zmianie wyszukaj CLU w OM ponownie. Secret Key to
   dokładnie 8 znaków. Zastępuje klucz z naklejki prawdziwego CLU: OM poprosi o niego przy dodawaniu CLU. Można go
   zmienić.
2. Komputer z OM musi być w tej samej podsieci co openClu.
3. W OM uruchom wyszukiwanie CLU. openClu odpowiada jak CLU `CLU_ZWAVE_2`.
4. Dodaj znaleziony CLU do projektu i wpisz Secret Key. OM przekaże klucz projektu, który openClu zapamiętuje.
5. Na liście modułów CLU w OM zobaczysz moduły ustawione w zakładce **Moduły** (rozdz. 20). Po każdej zmianie
   listy modułów użyj w OM polecenia „Odśwież moduły”.
6. Wyślij projekt. OM wgrywa `om.lua` i pozostałe pliki przez TFTP. openClu wczytuje skrypty i od tej chwili
   działa jak CLU.

**Adres IP.** W Ustawienia → Sieć pole „Tryb adresu IP” ma dwie wartości:

- „CLU (adres z Object Managera)” – openClu bierze adres z DHCP, a po dodaniu do projektu używa adresu nadanego
  przez OM. Po zmianie sieci Wi-Fi albo zapomnieniu projektu openClu wraca do DHCP. To ustawienie domyślne.
- „Stały” – sam wpisujesz adres, maskę, bramę i serwery DNS.

**Tożsamość.** openClu zgłasza się w Object Managerze jako `CLU_ZWAVE_2` z modułami TF-Bus.

Stan integracji pokazuje karta „CLU” na stronie Przegląd: fazę (czy openClu jest dodany do projektu), numer
seryjny, adres CLU, tryb adresu i stan Lua. Błędy, np. nieudane wczytanie skryptów albo brakujący klucz, są
pokazane na górze strony.

Akcje serwisowe (Serwis → Ponowne uruchomienie i reset):

- **Przeładuj skrypty Lua** – emulacja CLU wczytuje od nowa pliki projektu,
- **Zapomnij projekt CLU** – kasuje klucz projektu, pliki Lua, Storage i adres nadany przez OM. openClu wraca do
  stanu sprzed dodania do projektu. Ustawienia openClu i lista modułów zostają.

## 20. Konfiguracja modułów i źródeł

Kolejność pracy:

1. W zakładce **Płytka** dodaj magistrale i ekspandery, których chcesz użyć: „Dodaj magistralę 1-Wire”,
   „Dodaj magistralę I2C”, „Dodaj ekspander”. Magistralę, która już jest, ale jest wyłączona,
   włącz przełącznikiem. Pin zajęty przez magistralę znika z listy
   zacisków ESP32. „Skanuj ponownie” pokazuje urządzenia odpowiadające na magistrali I2C.
2. Jeśli używasz MQTT, włącz „Łącz z brokerem MQTT” w Ustawienia → MQTT i wpisz adres brokera (rozdz. 22.4).
3. W zakładce **Moduły** przyciskiem „Dodaj moduł” dodaj moduły TF-Bus, które mają być widoczne w OM (np.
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
- Termometry 1-Wire i symulowane z MQTT – DS18B20 (także DS18S20 i DS1822) na magistralach płytki, do 25 na magistralę,
  oraz termometry z wejściowych kanałów MQTT typu temperatura (numer ROM, jeśli jest, to ostatni człon tematu albo pola
  JSON). Termometr z MQTT ma przy numerze znacznik „MQTT: <kanał>”, a bez wiadomości na temacie pokazuje „brak
  wiadomości MQTT”. Termometr z MQTT jest na liście także przy wyłączonej magistrali, informuje o tym wiersz pod
  nagłówkiem. Magistrala skanuje się sama co minutę i sama podpina nowe termometry do huba; „Skanuj” robi to od razu.
  „Podepnij” przypisuje czujnik do huba jako nowy obiekt czujnika albo do portu temperatury innego modułu (np. „TEMP”
  panelu SmartPanel; okno pyta „Gdzie”, gdy jest wybór). „Odepnij” jest przy czujniku z MQTT, przy porcie panelu i przy
  termometrze z magistrali, który nie odpowiada (odpowiadającego openClu nie usunie); czujnik huba pyta o potwierdzenie,
  bo jego obiekt znika z OM, port panelu nie pyta, bo obiekt zostaje. Panel dostaje samą temperaturę i po zgubieniu
  czujnika zostawia ostatnią wartość.
- MQTT – kanały – wejścia i wyjścia z tematem i kluczem JSON. „Podsłuchaj temat” pomaga dobrać temat, „Wklej
  przykład” – klucz JSON.

W modułach `IO_MODULE_DIN_8` i `DIGITAL_INPUT_MINI_FM` przycisk „Podepnij kolejno…” łączy po kolei wolne kanały
wybranego ekspandera albo płytki ze wszystkimi portami modułu.

Limity liczby kanałów i modułów dla każdej płytki są w rozdz. 16.1.

**Wejścia analogowe.** Pin w trybie „wejście analogowe – napięcie” przekazuje napięcie z pinu do portu AnalogIN 1–6
modułu `ANALOG_DIN`; opcja skali (0–30 000 mV) przelicza napięcie z dzielnika, 0 oznacza napięcie na samym pinie. Pin w
trybie „wejście analogowe – próg” daje wejście cyfrowe z histerezą (domyślnie dolny próg 1000, górny 3000 na skali
0–4095). Przykład: pin ustawiasz na „wejście analogowe – napięcie”, w zakładce Źródła podłączasz go do portu AnalogIN 1
modułu `ANALOG_DIN`, w OM używasz „Odśwież moduły” i odczytujesz napięcie. Tryb napięcia działa na płytkach z ESP32-S3,
nie na KC868-A8. Piny z wejściem analogowym są oznaczone na liście pinów strony Płytka.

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

**Moduł wbudowany płytki.** Na płytkach z własnymi zaciskami wejść i wyjść pierwszy moduł jest na stałe połączony z
płytką. Ma nazwę z przedrostkiem `INTERNAL_`, np. `INTERNAL_IO_MODULE_DIN_8`, i znacznik „wbudowany”. Nie można zmienić
jego nazwy ani połączeń, nie można też podłączyć do niego innego źródła. Porty bez połączenia nie są pokazywane i zawsze
podają 0.

- **KC868-A2v3:** wbudowany jest moduł `IO_MODULE_DIN_8` z czterema portami (przekaźniki K1, K2 i wejścia DI1,
  DI2). Żeby użyć MQTT albo innych pinów, dodaj nowy moduł. Hub 1-Wire dodaje się jak zwykły moduł.
- **KC868-A8:** wbudowane są `IO_MODULE_DIN_8` (przekaźniki K1–K8, wejścia DI1–DI8) i `DIGITAL_INPUT_MINI_FM`
  jako hub wszystkich czujników 1-Wire. Od 2.0.0 można dodać własne moduły za stałymi; stałe zostają
  zablokowane.
- **Waveshare POE-ETH-8DI-8DO:** wbudowany jest moduł `IO_MODULE_DIN_8` z szesnastoma portami: wyjścia DO1–DO8
  (strona pisze „Wyjście DO1”) i wejścia DI1–DI8. Żeby użyć MQTT albo GPIO1, dodaj nowy moduł. Wyjścia DO to klucze
  tranzystorowe prądu stałego do 40 V DC: nigdy nie podłączaj do nich 230 V AC; obciążenia sieciowe załączaj przez
  zewnętrzny przekaźnik albo stycznik podłączony przez elektryka. Wyjście jest załączone przy wartości 1 portu.
  Wejścia DI są zasilane z płytki: podłącz styk bezpotencjałowy między DIx a masą wejść i nie podawaj na nie
  napięcia.

Przykład krok po kroku: rozdz. 9, „Przycisk na wejściu płytki”.

### Korekta wskazań termometrów 1-Wire

Czujnik DS18B20 ma błąd do ±0,5 °C w zakresie od −10 do +85 °C i do ±2 °C
poza nim, a błąd ten zależy od temperatury. Samo przesunięcie odczytu o stałą wartość poprawia go więc tylko
w jednym punkcie. openClu koryguje każdy termometr osobno prostą o dwóch współczynnikach:

```
wysyłana temperatura = a · odczyt + b
```

`a` to nachylenie (od 0,5 do 1,5), `b` to przesunięcie w °C (od −10 do +10). Oba mają do sześciu miejsc po
przecinku. Oryginalny CLU takiej korekty nie ma.

1. W zakładce **Źródła**, w części „Termometry 1-Wire i symulowane z MQTT”, włącz przełącznik **Korekta wskazań** i
   zapisz.
2. W tabeli termometrów pojawią się kolumny `a`, `b` i „włączona”. Wpisz współczynniki przy czujniku, zaznacz
   „włączona” i zapisz. Wiersz korekty ma każdy termometr znaleziony na magistrali.

Skorygowana wartość trafia do obiektów CLU (z dokładnością 0,01 °C), do MQTT i na stronę WWW (0,1 °C). Tabela
pokazuje oba odczyty obok siebie, np. `21,4 °C → 21,6 °C`. Czujnik bez włączonego wpisu podaje odczyt bez zmian.
Współczynniki są częścią kopii ustawień.

Jak wyznaczyć współczynniki: porównaj odczyt czujnika w dwóch temperaturach razem z termometrem wzorcowym, najlepiej
blisko końców zakresu, w którym czujnik pracuje (np. w wodzie z lodem i w ciepłej wodzie). Korektę na czas pomiaru
wyłącz, żeby tabela pokazywała surowy odczyt. Mając odczyty czujnika `t1`, `t2` i wskazania wzorca `T1`, `T2`:

```
a = (T2 − T1) / (t2 − t1)
b = T1 − a · t1
```

Przykład: czujnik pokazuje 0,8 °C i 49,1 °C, wzorzec 0,0 °C i 50,0 °C. Wtedy `a` = 50,0 / 48,3 = 1,035197,
`b` = −0,828157. Więcej punktów pomiarowych i dopasowanie prostej metodą najmniejszych kwadratów da dokładniejszy
wynik.

Gdy plik z korektą jest uszkodzony albo nie da się go odczytać, odczyty trafiają do CLU bez korekty, a strona Przegląd
pokazuje ostrzeżenie „Korekta termometrow 1-Wire nie dziala”.

## 21. Ekran na płytce

Na płytce z ekranem (Waveshare Touch-LCD-4.3) ekran pokazuje jeden z dwóch widoków:

- **SmartPanel** – ekran działa jako panel `SMART_PANEL_FM_4`: wyświetla strony, przyciski i termostat
  z projektu OM i przekazuje dotyk do CLU,
- **ekran serwisowy** – pokazuje diagnostykę firmware, niezależną od CLU.

O tym, który widok jest na ekranie, decydują trzy rzeczy:

1. Ustawienie **Tryb ekranu** (zakładka Ekran strony WWW): „SmartPanel” (domyślne) albo „Serwisowy”.
2. Brak sieci: gdy działa punkt dostępowy konfiguracji albo połączenie jest przerwane dłużej niż 60 s, ekran przełącza
   się na widok serwisowy, żeby było widać stan sieci.
3. Przytrzymanie palca przy starcie, opisane niżej.

Ekran serwisowy ma zakładki **Start**, **CLU**, **Diagnostyka** i **System**. Pokazuje adres IP i stan sieci, stan
emulacji CLU, autotest i test kolorów. Można na nim zmienić tryb adresu IP, a przycisk **Uruchom punkt
dostępowy** od razu włącza punkt dostępowy konfiguracji, bez czekania 5 minut. Wyłącza się jak zwykle po
powrocie sieci (rozdz. 7).

**Ekran serwisowy na żądanie.** Gdy płytka jest w sieci, ale nie można otworzyć jej strony WWW, ekran serwisowy
(diagnostyka, stan CLU, adres IP) można otworzyć gestem tuż po włączeniu:

- przez 20 s od pierwszego wyświetlenia ekranu SmartPanel trwa okno startowe; dotyk rozpoczęty w tym czasie nie jest
  naciśnięciem przycisku panelu i nie trafia do CLU,
- przytrzymaj palec na ekranie przez 10 s – otworzy się ekran serwisowy,
- jeśli puścisz wcześniej, nic się nie stanie; po upływie 20 s dotyk działa normalnie jako SmartPanel, a przytrzymanie
  nie otwiera ekranu serwisowego,
- ekran serwisowy zostaje do restartu płytki, nie da się z niego wrócić do panelu.

**Wygaszanie i uśpienie.** Ekran może się wygaszać, a cała płytka usypiać. Czasy ustawia się w Ustawienia →
Zasilanie (rozdz. 22.4). W uśpieniu sieć i strona WWW nie działają. Płytkę budzi dotyk ekranu albo zegar. Gdy emulacja
CLU działa, płytka się nie usypia: gaśnie tylko ekran.
Podświetlenie jest też kanałem `backlight` wtyczki ESP32, więc może nim sterować projekt z OM.

**Zakładka Ekran** strony WWW pokazuje podgląd tego, co jest na wyświetlaczu. Bez zalogowania wiersz z Secret Key jest
zasłonięty. Zalogowany użytkownik może kliknąć, przytrzymać albo przeciągnąć kursorem po podglądzie, a openClu odtworzy
ten dotyk na ekranie. Przyciski: „Pokaż ekran” (potem „Odśwież obraz”), „Obudź ekran”, „Zapisz PNG”. W tej samej
zakładce wybiera się „Tryb ekranu” i „Wygląd SmartPanel” (tło i kolory obudowy: Skóra, Ciemne drewno, Włókno węglowe,
Beton, Tytan, Czarny, Biały).

Na KC868-A2v3 mały ekran OLED pokazuje stan serwisowy przez 5 minut po starcie i przez 5 minut po naciśnięciu S2.

## 22. Strona WWW: zakładki i ustawienia

Strona działa bez internetu (także przez punkt dostępowy), na komputerze i telefonie, w kilku motywach jasnych i
ciemnych.
Ma cztery zakładki główne: **Przegląd, Moduły, Źródła, Ustawienia** oraz grupę „Ustawienia i diagnostyka” (na
telefonie „Więcej”): **Płytka, Powiadomienia, Ekran, Pamięć** (na szerokim ekranie „Zasoby”), **Serwis**. Zakładka
jest częścią adresu, np. `http://192.0.2.50/#modules`. Płytka bez ekranu nie ma zakładki Ekran, a obraz bez
powiadomień zakładki Powiadomienia.

W nagłówku zawsze widać stan dostępu i jeden przycisk: „Zaloguj się” albo „Wyloguj”. Przycisk w nagłówku przełącza motyw
strony (kilka wariantów jasnych i ciemnych albo zgodny z systemem).

### 22.1 Przegląd (`#status`)

Na górze jest blok stanu z ostrzeżeniami i błędami. Na płytce z ekranem są w nim też przyciski „Włącz ekran”,
„Wygaś ekran” i „Uśpij openClu…”. Niżej są karty:

- **Urządzenie** – płytka, wersja firmware, czas pracy, zegar,
- procesor, sieć (adres, siła sygnału, punkt dostępowy), RAM i PSRAM,
- **CLU** – faza, numer seryjny, adres CLU, tryb adresu, stan Lua,
- stan źródeł i ich błędy, sprzęt, zadania.

Gdy działa punkt dostępowy (pierwsze uruchomienie albo brak sieci), strona pokazuje ostrzeżenie „openClu nie jest w
sieci Wi-Fi” z przyciskiem **Wybierz sieć**. Dopóki nie wyślesz projektu z OM, informuje też o braku skryptów
Lua; płytka bez żadnego projektu pokazuje informację „CLU czeka na konfigurację z Object Managera”, a nie
usterkę. Na tej stronie jest też karta „Połącz openClu z siecią Wi-Fi” (lista sieci, hasło, „Połącz”),
widoczna tylko w punkcie dostępowym (rozdz. 7, krok 3). Karta „Procesor” ma część „Taktowanie od startu” i,
gdy jakaś funkcja je blokuje, „Blokady taktowania aktywne teraz”. Od 2.0.0 pokazuje też zmierzone odświeżanie
pinów i zadania pod nagłówkami rdzeni (zakładka Zasoby, rozdz. 22.7).

<img src="img/ok-status-1280-dark.png" width="600" alt="Przegląd w motywie ciemnym">

*Przegląd w motywie ciemnym; przełącznik motywu jest w prawym górnym rogu.*

### 22.2 Moduły (`#modules`)

„Moduły na magistrali wirtualnego CLU”: lista wirtualnych modułów TF-Bus z typem, numerem seryjnym i portami. Tu dodaje
się, usuwa i nazywa moduły oraz łączy ich porty ze źródłami. Porty mają nazwy jak w OM („DOUT 1”), a przy każdym widać
bieżący stan. Moduł wbudowany jest pokazany jako karta „Moduł wbudowany płytki” ze znacznikiem „wbudowany”; jego
podłączone porty są pokazane w tabeli z kolumnami „Element CLU”, „Stan”, „Nazwa w projekcie”, odnośnikiem „Źródło” i
„Pin płytki”. Moduł-hub ma wiersz „Termometry: n z 25” z odnośnikiem „Termometry →” do zakładki Źródła.

<img src="img/ok-modules-390.png" width="260" alt="Moduły na telefonie">

*Zakładka Moduły na telefonie.*

![Moduły na płytce KC868-A2v3 z modułem wbudowanym](img/kc868-a2v3-modules-1280.png)

*Zakładka Moduły na płytce KC868-A2v3: moduł wbudowany rozwinięty (4 porty płytki: DOUT 1, DOUT 2, DIN 1, DIN 2 z pinami
GPIO) i moduł 1-Wire. Na zrzucie zmieniono nazwy projektu i numery seryjne.*

### 22.3 Źródła (`#plugins`)

Skąd porty modułów biorą sygnał. Części: „Zaciski płytki” (piny ESP32, wejścia i wyjścia płytki, ekspandery),
„Termometry 1-Wire i symulowane z MQTT”, i „MQTT – kanały”. Każdy wiersz pokazuje bieżący stan,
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

Grupy ustawień są podzakładkami: Sieć, Zasilanie, Procesor, CLU, MQTT i Dostęp.
Naraz widać jedną grupę, a podzakładki grup, których płytka nie ma, są ukryte. Adres zawiera grupę, np.
`#settings/mqtt`. Kropka na podzakładce oznacza niezapisane zmiany tej grupy; przycisk „Zapisz” zapisuje wszystkie
grupy naraz. Gdy zapis odrzuci pole z innej grupy, strona otwiera tę grupę i przenosi kursor do błędnego pola.

Zapisane hasła nigdy nie są pokazywane. Strona informuje tylko, że są ustawione. Ustawienia oznaczone „po
restarcie” działają po ponownym uruchomieniu.

**Sieć**

| Ustawienie | Co robi |
|---|---|
| Nazwa w sieci | Nazwa zgłaszana routerowi przez DHCP, domyślnie `openclu-xy` (xy to ostatni bajt adresu MAC, rozdz. 18.1). |
| Łącze sieciowe | Którym łączem openClu pracuje: „Ethernet”, „Wi-Fi” albo „Automatycznie” (Ethernet, jeśli połączy się w ciągu 5 s od startu, inaczej Wi-Fi). Do wyboru są tylko łącza, które płytka ma. |
| Sieć Wi-Fi, Hasło sieci | Sieć, z którą openClu się łączy. „Szukaj” pokazuje sieci w zasięgu. „Sieć otwarta, bez hasła” wyłącza pole hasła. |
| Punkt dostępowy | Kiedy openClu włącza własny punkt dostępowy konfiguracji: „Gdy brak sieci (po 5 min)”, „Tylko tryb serwisowy” albo „Wyłączony”. Na płytkach z Ethernetem pole ma jedną wartość, „Tylko tryb serwisowy”, i punkt dostępowy nigdy się nie włącza. |
| Tryb adresu IP | „CLU (adres z Object Managera)” albo „Stały” (rozdz. 19). |
| Adres IP, Maska podsieci, Brama domyślna, Serwer DNS 1 i 2 | Dane adresu stałego. |
| Przechodzenie między punktami dostępu | Płytki z Wi-Fi, domyślnie wyłączone. Włączone: openClu przechodzi do silniejszego punktu dostępu tej samej sieci i używa szybkiego przejścia 802.11r. 802.11r działa tylko z punktami dostępu, które je obsługują, i tylko w sieci z hasłem; z innymi przejście jest zwykłym ponownym połączeniem. Działa od razu, bez restartu. |
| Uśpienie przy bezczynności | Płytki z Wi-Fi bez Ethernetu, domyślnie wyłączone. Włączone: procesor zasypia na chwilę, gdy nie ma pracy (light sleep), a Wi-Fi przechodzi w tryb oszczędny. Może opóźnić odczyt wejść, więc jest dla płytek bez szybkich wejść. Gdy płytka odmówi uśpienia, pod polem pojawia się „Płytka odmówiła uśpienia – ustawienie nie działa.”. Działa od razu, bez restartu. |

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
| Taktowanie procesora | auto (80–240 MHz zależnie od obciążenia, domyślnie), 80 MHz, 160 MHz albo 240 MHz. Płytka, która miała dotychczasowe domyślne 240 MHz, przechodzi na auto raz przy aktualizacji do 2.0.0; inne wybrane taktowanie i 240 MHz wybrane później zostają. Działa od razu, bez restartu; podpowiedź pod polem pokazuje bieżące taktowanie. Niższe taktowanie zmniejsza pobór prądu i nagrzewanie. Przy wygaszonym ekranie płytka z ekranem przechodzi w tryb auto, a przy ustawieniu 80 MHz zostaje na 80 MHz. Działania przy 80 MHz pod obciążeniem nie zmierzono. KC868-A8 nie ma „auto” (domyślnie 240 MHz, zapisane „auto” przechodzi na 240 MHz): jego sterownik Ethernetu trzyma stale pełną szybkość szyny, więc na tym procesorze „auto” i tak zostawałoby na 240 MHz. |

![Ustawienia, grupa Procesor](img/ok-settings-cpu-1280.png)

*Ustawienia, grupa Procesor, na płytce z taktowaniem „auto” (Waveshare POE-8DI-8DO).*

Strefy czasowej i serwera NTP nie ma w Ustawieniach: ustawia je projekt Object Managera (cechy CLU `TimeZone`
i `NTPServer`) przy wczytaniu skryptów.

**CLU** (nagłówek „Widoczność sterownika w Object Manager”)

![Ustawienia CLU](img/ok-settings-clu-1280.png)

*Ustawienia, grupa CLU: numer seryjny i Secret Key.*

| Ustawienie | Co robi |
|---|---|
| Numer seryjny CLU | Numer, pod którym OM widzi openClu. „Z adresu MAC” pokazuje numer wyliczony z adresu MAC płytki, „Własny” daje pole na numer 1–2 147 483 647. Numer musi być taki sam jak w projekcie OM; po zmianie wyszukaj CLU w OM ponownie. |
| Secret Key | Dokładnie 8 znaków, które wpisujesz w OM przy dodawaniu CLU. Widoczny po zalogowaniu. Klucz, który openClu sam wygeneruje, ma tylko znaki 0–9 i A–F (wielkie litery); klucz zapisany wcześniej zostaje. |

Włącznik korekty termometrów 1-Wire jest w zakładce Źródła (rozdz. 20).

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
`mqtts://` ustawiony przez API ([api.md](api.md), ustawienia MQTT).

Pod prefiksem jest też temat dostępności `status` („online” / „offline”) i domyślne tematy kanałów
`<SN>/<port>/set` oraz `<SN>/<port>/state`.

**Dostęp** – zmiana hasła administratora: „Obecne hasło”, „Nowe hasło”, „Powtórz nowe hasło”, przycisk „Zmień
hasło”.

### 22.5 Płytka (`#board`)

![Płytka – magistrale i piny](img/ok-board-1280.png)

*Zakładka Płytka: pojemność płytki, magistrale i piny.*

Dla niektórych funkcji płytki (na przykład microSD na Waveshare Touch-LCD-4.3) wybierasz tryb. Zmiana zajmuje albo
zwalnia piny i uruchamia openClu ponownie. Poza tym strona pokazuje pojemność płytki, magistrale I2C i 1-Wire
(dodawanie przyciskami „Dodaj magistralę …”, usuwanie „Usuń magistralę”), ekspandery („Dodaj ekspander”), piny i ich
funkcje oraz skan magistrali I2C („Skanuj ponownie”).

### 22.6 Ekran (`#screen`)

![Ekran – podgląd wyświetlacza](img/ok-screen-1280.png)

*Zakładka Ekran po „Pokaż ekran”: podgląd wyświetlacza z ekranem SmartPanel, przyciski „Odśwież obraz” i „Zapisz PNG”
oraz ustawienia „Tryb ekranu” i „Wygląd SmartPanel”.*

Tylko na płytkach z ekranem: podgląd obrazu wyświetlacza, zdalny dotyk, „Tryb ekranu” i „Wygląd SmartPanel”.
Opis: rozdz. 21.

### 22.7 Zasoby (`#memory`)

![Zasoby](img/ok-memory-1280.png)

*Zakładka Zasoby (KC868-A8): RAM wewnętrzny, PSRAM i karta „Procesor” z zadaniami pod nagłówkami rdzeni, czasem pracy
przy każdym taktowaniu i zmierzonym odświeżaniem pinów.*

RAM wewnętrzny, PSRAM, flash, stosy zadań i pamięć zajęta przy starcie. Na szerokim ekranie (od 960 px) także
karta „Procesor”: obciążenie, zmierzone odświeżanie pinów (okres, najdłuższy przebieg, ostatni spóźniony
odczyt wobec tolerancji i pominięte próbki) oraz zadania pod nagłówkami „Rdzeń 0”, „Rdzeń 1” i „Dowolny
rdzeń”. Karty RAM i PSRAM wymieniają 12 największych bloków, mniejsze są zsumowane w wierszu „Pozostałe
zgłoszone (mniejsze)”. Karty „Flash” i „Pamięć zajęta przy starcie” są zwinięte; rozwija je kliknięcie
nagłówka. Strona pokazuje też licznik zapisów do pamięci flash („Zapisy na flash”).

### 22.8 Serwis (`#system`)

- **Aktualizacja firmware** i **Grafika i czcionki (assets.bin)** – rozdz. 10.
- **Kopia ustawień** – „Pobierz kopię” i „Przywróć z pliku…”.
- **Autotest**, **Pełny test sprzętu** i **Dziennik** – rozdz. 10.
- **Ponowne uruchomienie i reset** – „Uruchom ponownie”, „Przeładuj Lua”, „Zapomnij projekt…”, „Przywróć
  fabryczne…” oraz zrzut pamięci z awarii („Pobierz”, „Usuń”), widoczny tylko wtedy, gdy zrzut istnieje.

<img src="img/ok-system-390.png" width="260" alt="Serwis na telefonie">

*Serwis na telefonie.*

## 23. Powiadomienia o usterkach

![Powiadomienia](img/ok-notify-1280.png)

*Zakładka Powiadomienia, podzakładka „Ustawienia”: stan ścieżki, ustawienia ogólne z ustawionym odbiorcą i tabela
„Kategorie usterek”. Niżej są kolejka i dziennik.*

openClu wysyła komunikaty o swoich usterkach przez broker MQTT, np. do bramki SMS. Wysyła tylko powiadomienia o
usterkach: nie wysyła komunikatów o starcie, o powrocie do normy ani cyklicznych. Strona działa na każdej płytce z MQTT,
a zmiany na niej wymagają zalogowania. Błąd samej ścieżki powiadomień (broker niedostępny, brak odbiorcy) jest
ostrzeżeniem na tej stronie i na stronie Przegląd, a nie powiadomieniem.

Powiadomienie trafia na temat `<prefiks>/notify`, a odbiorca może odpowiedzieć na `<prefiks>/notify/result` (odpowiedź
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
| Długość jak SMS | Najdłuższa treść w segmentach po 160 znaków, 1–5. Usterki, które się nie mieszczą, są liczone jako „+N innych”. |
| Prefiks tematów MQTT | Początek tematu powiadomień, 1–47 znaków. Broker jest ten sam co w ustawieniach MQTT. |
| Odbiorca | Jeden odbiorca wszystkich powiadomień, także testowego: identyfikator po stronie odbiorcy, 1–32 znaków `a-z 0-9 _ -`, wysyłany w polu „to”. |
| Czeka na odpowiedź odbiorcy | Włączone: openClu czeka do 90 s na odpowiedź na `<prefiks>/notify/result` i pokazuje ją w dzienniku. |

Tabela „Kategorie usterek” ma dla każdej wagi (Krytyczna, Błąd, Ostrzeżenie) osobne ustawienia: włączenie, jedno okno
dozwolonych godzin (`GG:MM-GG:MM`, `00:00-24:00` to cała doba), czas zbierania usterek w jedną wiadomość, odstęp
przypomnień o trwającej usterce (0 – bez przypomnień) i limit dzienny. Poza oknem powiadomienia czekają na jego
początek. Podzakładka „Kategorie powiadamiania” wymienia wszystkie usterki, które openClu rozpoznaje; każdą można
wyłączyć albo przenieść do innej wagi.

![Kategorie powiadamiania](img/ok-notify-categories-1280.png)

*Podzakładka „Kategorie powiadamiania”: usterki krytyczne z kodem, tekstem powiadomienia, wagą domyślną, przełącznikiem
„Wysyłaj” i wagą powiadomienia.*

Niżej strona pokazuje kolejkę oczekujących powiadomień, dziennik ostatnich 100 powiadomień i przycisk „Wyślij test”.
Test pomija okno godzin, zbieranie usterek i przypomnienia, ale wlicza się do limitu dziennego. Test wymaga ustawionego
zegara (NTP).

## 24. Diagnostyka i API

Dziennik, autotest i zrzut pamięci z awarii: rozdz. 10. Zrzut analizuje się narzędziem `esp-coredump` z plikiem
`firmware.elf` tej samej kompilacji. Znaczenie komunikatów strony Przegląd: rozdz. 11.

- **Przegląd** pokazuje stan płytki, sieci, CLU, źródeł i pamięci. Każda nieprawidłowość (błąd wczytania skryptów,
  brak klucza, odrzucona ramka, awaria źródła) ma na liście jeden wiersz.
- **`GET /health/live`** – `200 {"status":"ok"}`, bez logowania. Nadaje się do prostego monitorowania.
- **`GET /health/ready`** – `200` ze stanem `ready` albo `degraded`, albo `503` ze stanem `not-ready`. Pole
  `reason` podaje przyczynę. Brak hasła administratora to stan `degraded` (odpowiedź 200).
- **`GET /api/status`** – pełny stan w sekcjach (urządzenie, sieć, CLU, pamięć, zadania, usterki…).
- **`GET /api/faults/catalog`** – lista usterek rozpoznawanych przez obraz: kod, tekst, waga.
- Po kilku awariach z rzędu firmware stopniowo wyłącza podsystemy (tryb bezpieczny), aż zostaną tylko sieć i strona WWW.
  Widać to w polu `device.safe_mode` odpowiedzi `/api/status`.

Pełny opis: [api.md](api.md). Zasady:

- odczyty (`GET`) działają bez logowania, z wyjątkiem `GET /api/config/backup` (kopia zawiera hasła)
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
| GET / POST | `/api/notify`, `/api/notify/settings`, `/api/notify/test` | powiadomienia o usterkach: stan, zmiana ustawień, test |

Przykład:

```
curl http://192.0.2.50/health/ready
```

## 25. Słowniczek techniczny

- **fwApi** – wersja interfejsu firmware modułu TF-Bus. OM rozróżnia po niej warianty tego samego modułu.
- **korutyna** – wątek skryptu Lua, który może się wstrzymać (np. `SYSTEM.Wait`) i wrócić później.
- **Storage** – obiekt wirtualny CLU, który przechowuje wartości trwale (przetrwają restart).
- **cecha** – właściwość obiektu widoczna w OM (np. `Value`, `Inertion`), odczytywana i ustawiana ze skryptów.
- **Inertion** – cecha wejścia DIN: czas filtrowania drgań styków.
- **moduł wbudowany** – moduł na stałe połączony z zaciskami płytki (KC868), bez możliwości zmiany.
- **lustro** – publikowanie przez MQTT bieżącego stanu wejść, wyjść albo temperatur pod wspólnym prefiksem.

## 26. Licencja i podziękowania

openClu: PolyForm Noncommercial 1.0.0, autor Maciej Szulc (rozdz. 1). Przy rozpowszechnianiu zachowaj wiersz „Required
Notice” z pliku [LICENSE](../LICENSE).

Zdjęcia płytek w rozdz. 3 należą do ich producentów i pokazują tylko, o jaki sprzęt chodzi; nie obejmuje ich licencja
projektu.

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
