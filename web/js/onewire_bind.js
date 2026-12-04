// Automatic 1-Wire binding on the page (A-131, op. 2026-12-02; docs/clu-plugins.md 12.1, 12.4): the attention items
// of /api/status "onewire" (new thermometers and hub modules waiting for discovery in Object Manager, thermometers
// left unbound), the state cell of a bus pin on "Źródła" (Z-1000, Z-1001) and the rule which bound
// thermometer may be unbound by hand.  Loaded after onewire.js (OW_BUS, OW_BUS_BADGE, owLineChanged); the
// firmware checks everything again.
'use strict';

// Polish reasons of a thermometer the automatic binding left unbound (docs/api.md onewire.unbound_new[].reason;
// 25 = devices::kMaxSensorsPerHub, A-30; 160 = devices::kMaxSensors, F-91).
var OW_UNBOUND = {
  no_hub: 'Brak modułu z magistralą 1-Wire, a openClu nie mógł go dodać (stały zestaw modułów płytki): '
    + 'dodaj go na stronie „Moduły”.',
  hub_full: 'Każdy moduł z magistralą 1-Wire ma już 25 czujników: dodaj kolejny na stronie „Moduły”.',
  list_full: 'Lista modułów jest pełna (160 czujników 1-Wire albo limit modułów płytki).',
  no_memory: 'Brak pamięci na nowy wpis listy modułów.',
  save_failed: 'Nie udało się zapisać listy modułów; openClu spróbuje znowu przy następnym skanie.',
};

// Attention items of the automatic binding from /api/status "onewire": one warning per hub module openClu added
// and per thermometer bound in openClu that the loaded project has no object for (they go away when Object Manager
// sends a project with them), and one per new thermometer left unbound with the reason.  [] without the fields.
function owAutoBindItems(o) {
  const x0 = o || {};
  const pane = { label: 'Pokaż termometry', run: () => openPluginPane('ow-view') };
  const hubs = (x0.new_hubs || []).map(sn => ({ level: 'warn',
    title: `Nowy moduł 1-Wire ${sn} dodany – wykonaj discovery w projekcie Grenton (Object Manager)`,
    text: 'openClu dodał moduł DIGITAL_INPUT_MINI_FM dla nowego termometru. Ostrzeżenie zniknie, gdy Object Manager '
      + 'wyśle projekt z jego czujnikiem.' }));
  const news = (x0.new_sensors || []).map(x => ({ level: 'warn',
    title: `Nowy termometr ${x.rom} podłączony – wykonaj discovery w projekcie Grenton (Object Manager)`,
    text: `openClu podpiął go do modułu SN ${x.hub_sn}. Ostrzeżenie zniknie, gdy Object Manager wyśle projekt `
      + 'z tym czujnikiem.' }));
  const more = (x0.new_sensors_total || 0) - news.length;
  if (more > 0 && news.length) news[news.length - 1].text += ` Kolejne nowe termometry: ${more}.`;
  const unbound = (x0.unbound_new || []).map(x => ({ level: 'warn',
    title: `Termometr ${x.rom} nie został podpięty`, text: OW_UNBOUND[x.reason] || x.reason, action: pane }));
  return hubs.concat(news, unbound);
}

// LED, text and title of the state cell of a 1-Wire bus pin on "Źródła": the short badge word in the cell, the
// full sentence in the title; an empty bus while no sensor is configured or was seen (`awaiting`) shows the
// information state with the LED off, not a warning (Z-1001).
function owBusCell(bus, awaiting) {
  if (!bus) return { led: 'warn', text: 'magistrala 1-Wire', title: 'magistrala 1-Wire' };
  if (bus.state === 'no_devices' && awaiting) {
    return { led: 'off', text: 'brak czujników',
      title: 'Brak czujników: podłącz termometr, openClu znajdzie go sam.' };
  }
  const led = bus.state === 'ok' ? 'ok' : (bus.state === 'off' ? 'off' : 'warn');
  return { led, text: OW_BUS_BADGE[bus.state] || bus.state, title: OW_BUS[bus.state] || bus.state };
}

// True when "Odepnij" is offered for the bound line `line` (op. 2026-12-02): a sensor fed from MQTT, a bus
// thermometer that is lost (its bus source has `lost`), or a binding of this edit not saved yet.  The firmware
// refuses the removal of a bus thermometer that answers (Error::SensorPresent, PUT /api/clu/devices in docs/api.md).
function owUnbindAllowed(line) {
  const target = ((line.bound && line.bound.ports) || {}).temp || '';
  if (!target.startsWith('onewire/') || owLineChanged(line)) return true;
  const src = (line.sources || []).find(x => x.target === target);
  return !!(src && src.lost);
}
