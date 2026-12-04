# Strony połączeń na stronie WWW openClu (Moduły, Źródła, Płytka)

Dokument opisuje, jak na stronie WWW łączy się porty modułów ze źródłami sygnału i jakie zasady obowiązują
w zakładkach Moduły, Źródła i Płytka. Opis dla użytkownika jest w [instrukcja.md](instrukcja.md), rozdz. 20.
Wzorce wyglądu są zapisane w `.interface-design/system.md`.

## 1. Podział na zakładki

| Zakładka | Rola |
|---|---|
| Moduły (`#modules`) | To, co widzi Object Manager: moduły, ich porty i źródło każdego portu. Jedyna lista modułów. |
| Źródła (`#plugins`) | Sprzęt i sygnały: tryby pinów, opcje, czujniki, kanały MQTT i Modbus (Modbus tylko w obrazie eksperymentalnym, `OPENCLU_EXPERIMENTAL_BUILD`). Części: „Zaciski płytki”, „Termometry 1-Wire”, „MQTT – kanały”, „Modbus – kanały”. |
| Płytka (`#board`) | Sprzęt i magistrale. Pasek pinów prowadzi do wiersza zacisku w Źródłach, a tabela pinów jest zwinięta pod „Możliwości pinów”. |

Każde połączenie portu ze źródłem ma jeden edytor: okno „Podłącz” (natywny `<dialog>`). Otwiera się je z obu
stron, od portu w Moduły i od wiersza źródła w Źródła.

## 2. Jak przebiega praca

- **Zacisk przekaźnika jako wyjście w OM.** Moduły → wolny port „DOUT 3” → okno „Podłącz DOUT 3”, zakładka
  „Zaciski płytki”, pozycja „P7 pin 1 (FIO1) · GPIO4 · wolny”. Pod listą jest jedno zdanie: wolny zacisk stanie
  się wyjściem cyfrowym. Pasek zapisu opisuje zmianę słowami („1 zmiana: DOUT 3 ← P7 pin 1 (FIO1); FIO1 będzie
  wyjściem cyfrowym”). Po „Zapisz” strona pokazuje: „Zapisano. W Object Managerze kliknij „Odśwież moduły”.”
- **To samo od strony zacisku.** Źródła › „Zaciski płytki” → wiersz FIO1 → „Podłącz…” → to samo okno z listą
  wolnych portów pasującego rodzaju we wszystkich modułach.
- **Nowy termometr.** Źródła › „Termometry 1-Wire” → „Skanuj” → nowy czujnik pojawia się na górze z przyciskiem
  „Podepnij”. Przy jednym hubie hub jest wybierany sam, przy kilku trzeba go wskazać. Potem „Zapisz”
  i przypomnienie o „Odśwież moduły”.
- **Więcej wejść.** Moduły → „Dodaj moduł” → typ, nazwa i podpowiedziany numer seryjny → wolne porty jako rząd
  przycisków → dalej jak w pierwszym punkcie.

## 3. Zasady

| # | Zasada |
|---|---|
| D1 | Zakładka nazywa się „Źródła”. Jej adres to `#plugins`. |
| D2 | Termometry są częścią zakładki Źródła (z szybkim odnośnikiem na górze), a nie osobną pozycją menu. |
| D3 | Porty mają nazwy jak w Object Managerze („DOUT 1”, nie „dout0”). Identyfikator `dout0` jest tylko w podpowiedzi i w JSON. |
| D4 | Wybranie wolnego pinu dla portu ustawia tryb pinu: „wyjście cyfrowe” dla DOUT, „wejście cyfrowe” dla DIN. Pin analogowy jest oferowany tylko tam, gdzie pasuje. Okno mówi o tym jednym zdaniem, a pasek zapisu to opisuje. |
| D5 | Nowy moduł dostaje pierwszy wolny numer seryjny „numer openClu + n” (n od 1; moduły płytki zajmują +1 i +2). Numer można zmienić. |
| D6 | Tabela „Piny płytki – szczegóły” w zakładce Płytka jest zwinięta pod „Możliwości pinów”. |
| D7 | Pola „Nazwa zacisków ESP32” i przycisku „Wczytaj ponownie” nie ma na stronie. Nazwa zostaje w API. |
| D8 | Przełącznik korekty termometrów jest w części „Termometry 1-Wire”. W Ustawieniach zostaje odnośnik. |
| D9 | „Odepnij” przy termometrze pyta o potwierdzenie, bo obiekt czujnika znika z OM. „Odłącz” przy porcie nie pyta, bo obiekt zostaje. |
| D10 | Nie ma kreatora „Dodaj podłączenie”. |
| D11 | Zaciski nie mają osobnej krótkiej nazwy. Pokazywany jest pełny opis złącza. |

Zajęte pozycje zostają widoczne w oknie „Podłącz” razem z powodem, np. „zajęty: DOUT 1 – stałe podpięcie
płytki”.

## 4. Zasady układu

- Jeden obiekt (port, zacisk, termometr) to jedna linia. Wiersze jednej tabeli mają stałą wysokość: 40 px przy
  obsłudze myszą, stała trzywierszowa karta na telefonie. Tabela jest używana od 640 px szerokości kontenera.
  W komórce jest jedna linia tekstu, a długi tekst kończy się wielokropkiem. W wierszu nie ma pola wyboru: zmiany
  robi się akcją wiersza i oknem.
- Nic pustego: żadnych wyłączonych pól wyboru, pustych paneli ani „— brak —” w każdym wierszu. Puste miejsce
  zastępuje rząd przycisków wolnych pozycji albo jedna zwinięta linia z liczbą.
- Dłuższa pomoc jest pod przyciskiem „i”, tak jak w Ustawieniach. Widoczna podpowiedź ma najwyżej jedno zdanie.
- Wartość i stan są zawsze widoczne (kontrolka i słowo). Błąd zostaje widoczny na stronie Przegląd.
- Nie dodaje się nowych zmiennych stylu. Używane wzorce: `button.chip` z przerywaną ramką dla wolnego portu,
  ikona kłódki 12 px dla stałego połączenia płytki, lista `.opts` w oknie ze stanem pozycji („wolny”, „zajęty: …”)
  i jednym zdaniem o trybie, który dostanie zacisk.

## 5. API i dane

- Strony korzystają z istniejących odpowiedzi `GET`: `/api/clu/devices`, `/api/clu/ports`, `/api/plugins/state`,
  `/api/plugins/config`, `/api/board/pins`, `/api/plugins/onewire/sensors`. Opis: [api.md](api.md).
- Połączenie ze zmianą trybu pinu to dwa zapisy w tej kolejności: `PUT /api/plugins/config?id=esp32` (tryb), potem
  `PUT /api/clu/devices` (połączenie, z polem `rev`). Błąd sieci między nimi zostawia pin skonfigurowany, ale
  niepodłączony. Jest to nieszkodliwe, a pasek zapisu pokazuje taki stan.
- Przełącznik korekty termometrów zmienia ustawienie `ow_calibration`. `POST /api/config` przyjmuje część pól,
  więc strona wysyła tylko to jedno pole, razem z paskiem zapisu zakładki.
- Płytki ze stałym zestawem modułów (KC868-A8, KC868-A2v3) pokazują moduł wbudowany tylko do odczytu. Opis:
  [fixed-board-io.md](fixed-board-io.md).

## 6. Sprawdzanie zmian strony

- Podgląd strony na danych przykładowych: `test/web/fixtures/kc868-a2v3/` i `test/web/fixtures/kc868-a8/`.
- Zrzuty ekranu przed zmianą i po niej: `platform/scripts/web/web_shots.py` (szerokości 390, 820 i 1280 px, motyw
  jasny i ciemny).
- Widoki tylko do odczytu na płytkach ze stałym zestawem modułów: `scripts/test/web/web_fixed_check.py`.
