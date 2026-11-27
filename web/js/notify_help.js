// openClu glue of the shared notifier page "Powiadomienia" (platform js/notify_view.js and js/notify_page.js,
// docs/contract.md 31 "Page"): the field help of openClu behind the "i" buttons, the mount in section #notify-page
// and the show/hide calls from the section hook of openclu_page.js.  Embedded only with the board feature notify
// (project_config.WEB_FEATURE_FILES; no notifier on LITE, op. 2026-11-25), so openclu_page.js calls it through
// typeof checks.  Runs in the page's single thread.
'use strict';

// Field help of the notifier page per text key of notify_view.js (the key without the "notify" prefix); a key
// missing here gets no "i" button.
var NOTIFY_HELP = {
  Enabled: 'Wyłączone: openClu nie wysyła żadnych powiadomień, także testowych. ' +
    'Usterki dalej widać na stronie Przegląd i w /health/ready.',
  Prefix: 'Początek tematów MQTT. Powiadomienie idzie na temat <prefiks>/notify, ' +
    'odpowiedź odbiorcy przychodzi na <prefiks>/notify/result. Broker to ten sam, co w ustawieniach MQTT.',
  Name: 'Nazwa urządzenia w treści powiadomienia, np. „Garaż”. ' +
    'Odróżnia wiadomości z kilku urządzeń openClu.',
  DailyCap: 'Najwięcej powiadomień na dobę ze wszystkich wag razem. Po osiągnięciu limitu ostatnia wiadomość ' +
    'dostaje dopisek „(limit dzienny)”, a kolejne czekają na następną dobę. 0 wyłącza wysyłanie.',
  Segments: 'Najdłuższa treść w segmentach SMS po 160 znaków. ' +
    'Usterki, które się nie mieszczą, są zliczone jako „+N innych”.',
  Recipient: 'Jeden odbiorca wszystkich powiadomień: każdej wagi i testowego. To identyfikator po stronie ' +
    'odbiorcy MQTT (1–32 znaki: a-z, 0-9, _ i -), wysyłany w polu „to”. Puste: pole „to” zostaje puste.',
  Window: 'Jedno okno dozwolonych godzin na wagę, GG:MM-GG:MM, np. 07:00-22:00. Poza oknem powiadomienia ' +
    'czekają na jego początek. 00:00-24:00 to cała doba.',
  SeverityTitle: 'Dla każdej wagi: czy wysyłać, w jakich godzinach, jak długo zbierać usterki w jedną ' +
    'wiadomość, co ile przypominać o usterce, która trwa, i ile wiadomości na dobę.',
  CodesTitle: 'Wszystkie usterki, które openClu rozpoznaje. ' +
    'Wyłącz te, o których nie chcesz dostawać wiadomości, albo zmień ich wagę.',
  Answer: 'Włącz, gdy odbiorca (np. bramka SMS) odpowiada na <prefiks>/notify/result. openClu czeka wtedy ' +
    'do 90 s na odpowiedź i pokazuje ją w dzienniku. Bez odpowiedzi wiadomość liczy się jako wysłana, gdy ' +
    'przyjął ją broker.',
  // No format name or topic here: the field and its option texts come from the image only in a private build, and a
  // public page holds no text of the private format (Z-983, op. 2026-11-26).
  MqttFormat: 'Postać wiadomości MQTT dla odbiorcy. Każda opcja podaje temat, na który openClu ją publikuje. ' +
    'Format zlecenia SMS wymaga pola „Odbiorca”.',
};

// Running number of the help paragraphs (their ids; a redraw of the page creates new ones).
var notifyHelpSeq = 0;

// The "i" button with its hidden explanation for text key `key` (one span: the button toggles the text below it
// and keeps aria-expanded in step), or null for a key without help.
function notifyHelpButton(key) {
  const text = NOTIFY_HELP[key];
  if (!text) return null;
  const id = `i-notify-${++notifyHelpSeq}`;
  const more = h('span', { class: 'more notify-more', id, hidden: true, text });
  const button = h('button', { type: 'button', class: 'info', 'data-no-lock': '', 'aria-expanded': 'false',
    'aria-controls': id, 'aria-label': `Więcej: ${pageText(`notify${key}`)}`, text: 'i' });
  button.addEventListener('click', ev => {
    // Inside a label the click would also reach its field.
    ev.preventDefault();
    more.hidden = !more.hidden;
    button.setAttribute('aria-expanded', String(!more.hidden));
  });
  return h('span', { class: 'notify-info' }, button, more);
}

// The notifier page mounted in #notify-page; every status read sets the warning count on its navigation entry.
var notifyMounted = null;

// Mounts the page once at page start (the section is in index.html of every image; this script only with notify).
function mountNotifyPage() {
  const el = document.getElementById('notify-page');
  if (!el || notifyMounted) return;
  notifyMounted = notifyPage.mount(el, { status: '/api/notify', helpButton: notifyHelpButton,
    onStatus: status => setBadge('notify', notifyView.navCount(status)) });
}

// The section hook (openclu_page.js runTabLoaders): the page reads and refreshes only while "Powiadomienia" is on
// show.
function notifyOnShow(name) {
  if (!notifyMounted) return;
  if (name === 'notify') notifyMounted.show();
  else notifyMounted.hide();
}

onPageStart(mountNotifyPage);
