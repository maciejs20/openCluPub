// The „Podłącz” dialog (docs/web-connections.md stage 2, 0.5.55): one native <dialog id="conn-dlg"> used from
// both directions – from a module port on „Moduły” (the sources that fit the port, with a switch of the source
// kinds) and from an ESP32 pin row on „Wtyczki” (the free ports of every module that fit the pin).  Every item is
// a radio of at least 44 px with its state („wolny”, „zajęty: …”, taken items stay visible and disabled);
// one sentence under the list says the mode the terminal gets (D4).  The dialog only returns the choice: the callers
// put it into their pending changes, nothing is saved here.  The items and the texts come from connect_logic.js.
'use strict';

// State of the open dialog: { spec, kind, resolve } (one dialog at a time).
var connOpen = null;

// Opens the dialog for `spec` and resolves with the chosen item, 'detach' („Odłącz”) or null (closed,
// „Anuluj”). spec: { title, sub, items, kinds (connKinds() result; null = no switch), kind (start kind),
// note(item, kind) -> sentence under the list, canDetach, fixedNote (true: the line about the built-in module ports
// with a link to „Moduły”, Z-936) }.
function openConnectDialog(spec) {
  const dlg = $('#conn-dlg');
  $('#conn-title').textContent = spec.title;
  $('#conn-sub').textContent = spec.sub || '';
  $('#conn-detach').hidden = !spec.canDetach;
  connOpen = { spec, kind: spec.kind || 'pins', resolve: null };
  connDrawKinds();
  connDrawList();
  return new Promise(resolve => {
    connOpen.resolve = resolve;
    dlg.returnValue = '';
    dlg.showModal();
    const first = $('#conn-opts input:checked:not(:disabled)') || $('#conn-opts input:not(:disabled)') ||
      $('button[value=cancel]', dlg);
    first.focus();
  });
}

// Draws the switch of the source kinds (only when there is more than one) and the reasons of the disabled ones as
// text under it.
function connDrawKinds() {
  const kinds = connOpen.spec.kinds || [];
  const seg = $('#conn-kinds');
  const why = $('#conn-kinds-why');
  seg.hidden = kinds.length < 2;
  seg.replaceChildren(...kinds.map(k => {
    const input = h('input', { type: 'radio', name: 'conn-kind', value: k.id, disabled: k.disabled,
      checked: k.id === connOpen.kind });
    input.addEventListener('change', () => {
      connOpen.kind = k.id;
      connDrawList();
    });
    const count = k.count ? h('span', { class: 'n', text: ' ' + k.count }) : null;
    return h('label', {}, input, h('span', {}, k.label, count));
  }));
  const reasons = kinds.length < 2 ? [] : kinds.filter(k => k.disabled).map(k => `${k.label}: ${k.why}.`);
  why.textContent = reasons.join(' ');
  why.hidden = !reasons.length;
}

// One radio item of the list: name and sub text, the state tag, the reason of a taken item or a warning; taken items
// are disabled, the current binding is checked.
function connItem(item, index) {
  const input = h('input', { type: 'radio', name: 'conn-src', value: String(index),
    disabled: item.state === 'taken', checked: item.state === 'current' });
  input.addEventListener('change', connRefresh);
  const why = item.state === 'taken' ? item.why : item.warn;
  return h('li', {}, h('label', { class: 'conn-opt' + (item.state === 'taken' ? ' taken' : '') }, input,
    h('span', { class: 't' }, h('span', { translate: 'no', text: item.main }),
      item.sub ? h('small', { translate: 'no', text: item.sub }) : null),
    h('span', { class: 'tag' + (item.state === 'free' ? ' free' : ''),
      text: item.state === 'taken' ? 'zajęty' : connStateText(item) }),
    why ? h('span', { class: 'why' + (item.warn && item.state !== 'taken' ? ' warn' : ''), text: why }) : null));
}

// Draws the items of the selected kind (with a group line where the group changes) and the sentence under them.
function connDrawList() {
  const list = $('#conn-opts');
  const items = connOpen.spec.items.filter(i => !connOpen.spec.kinds || i.kind === connOpen.kind);
  const rows = [];
  let group = null;
  items.forEach(item => {
    if (item.group && item.group !== group) {
      group = item.group;
      rows.push(h('li', { class: 'grp', translate: 'no', text: group }));
    }
    rows.push(connItem(item, connOpen.spec.items.indexOf(item)));
  });
  if (!items.length) rows.push(h('li', { class: 'conn-empty', text: 'Nic tu nie pasuje do tego portu.' }));
  if (connOpen.spec.fixedNote) rows.push(connFixedLine());
  list.replaceChildren(...rows);
  connRefresh();
}

// Line under the list on a board with a locked set: the built-in module ports are fixed, a new source needs a new
// module; the link closes the dialog and opens „Moduły”.
function connFixedLine() {
  const link = h('a', { href: '#modules', text: 'na stronie „Moduły”',
    onclick: () => $('#conn-dlg').close() });
  return h('li', { class: 'conn-fixed' }, CONN_FIXED_NOTE, link, '.');
}

// The item of the checked radio, or null.
function connChosen() {
  const input = $('#conn-opts input:checked');
  return input ? connOpen.spec.items[Number(input.value)] : null;
}

// Follows the checked item: the sentence under the list and „Podłącz” (enabled for a choice other than the
// current binding).
function connRefresh() {
  const item = connChosen();
  const note = $('#conn-note');
  note.textContent = connOpen.spec.note ? connOpen.spec.note(item, connOpen.kind) : '';
  note.hidden = !note.textContent;
  $('#conn-ok').disabled = !item || item.state !== 'free';
}

// Wires the dialog's close (once, at page start): „Podłącz” resolves with the item, „Odłącz” with 'detach',
// anything else with null.
function initConnect() {
  const dlg = $('#conn-dlg');
  $('#conn-detach').addEventListener('click', () => dlg.close('detach'));
  // Enter on a radio must not press the form's first submit button („Anuluj”).
  dlg.addEventListener('keydown', e => {
    if (e.key !== 'Enter' || e.target.tagName !== 'INPUT') return;
    e.preventDefault();
    if (!$('#conn-ok').disabled) dlg.close('ok');
  });
  dlg.addEventListener('close', () => {
    if (!connOpen || !connOpen.resolve) return;
    const resolve = connOpen.resolve;
    const value = dlg.returnValue;
    const item = value === 'ok' ? connChosen() : null;
    connOpen = null;
    resolve(value === 'detach' ? 'detach' : item);
  });
}

onPageStart(initConnect);
