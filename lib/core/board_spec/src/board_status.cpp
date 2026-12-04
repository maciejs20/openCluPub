// JSON of the "board" object of /api/status (board_status.h): feature names, limits with their use, network
// uplinks of the spec, plugin devices, boot check results and the core labels.  Pure logic, tested natively.

#include "board_status.h"

#include "board_lookup.h"

namespace board_model
{

namespace
{

// One Features field and its API name (the field name itself).
struct FeatureName
{
  bool Features::*field;
  const char *name;
};

// Every Features field in declaration order; the static_assert below fails when a field is added without a row.
constexpr FeatureName kFeatureNames[] = {
  { &Features::display, "display" },
  { &Features::touch, "touch" },
  { &Features::smartpanel, "smartpanel" },
  { &Features::assets, "assets" },
  { &Features::deep_sleep, "deep_sleep" },
  { &Features::backlight_channel, "backlight_channel" },
  { &Features::wifi, "wifi" },
  { &Features::ethernet, "ethernet" },
  { &Features::mqtt_tls, "mqtt_tls" },
  { &Features::onewire, "onewire" },
  { &Features::rs485, "rs485" },
  { &Features::modbus, "modbus" },
  { &Features::i2c_expander, "i2c_expander" },
  { &Features::adc_value, "adc_value" },
  { &Features::lua, "lua" },
  { &Features::psram, "psram" },
  { &Features::rtc, "rtc" },
  { &Features::eth_spi, "eth_spi" },
  { &Features::clu, "clu" },
  { &Features::tfbus_slave, "tfbus_slave" },
  { &Features::mqtt, "mqtt" },
  { &Features::usb_console, "usb_console" },
  { &Features::oled_service, "oled_service" },
  { &Features::ws_push, "ws_push" },
  { &Features::gate_alarm, "gate_alarm" },
  { &Features::notify, "notify" },
};
static_assert(sizeof kFeatureNames / sizeof kFeatureNames[0] == kFeatureCount, "a Features field has no name");
static_assert(sizeof(Features) == kFeatureCount * sizeof(bool), "Features has a field missing from kFeatureNames");

// Adds {"max","used"} under `key`.
JsonObject add_limit(JsonObject limits, const char *key, uint32_t max, uint32_t used)
{
  JsonObject o = limits[key].to<JsonObject>();
  o["max"] = max;
  o["used"] = used;
  return o;
}

// Fills "net" from net_offer(): the uplinks ("eth", "wifi", "auto" when both) and the AP modes in that order.
void fill_net(JsonObject net, const NetOffer &offer)
{
  JsonArray uplinks = net["uplinks"].to<JsonArray>();
  JsonArray ap = net["ap_modes"].to<JsonArray>();
  if (offer.eth)
  {
    uplinks.add("eth");
  }
  if (offer.wifi)
  {
    uplinks.add("wifi");
  }
  if (offer.eth && offer.wifi)
  {
    uplinks.add("auto");
  }
  if (offer.ap_service)
  {
    ap.add("service");
  }
  if (offer.ap_fallback)
  {
    ap.add("fallback");
  }
  if (offer.ap_off)
  {
    ap.add("off");
  }
}

// Fills "checks": every boot check result with its env suggestion (null when none).
void fill_checks(JsonArray checks, const BoardSpec &spec, const CheckReport *report)
{
  if (report == nullptr)
  {
    return;
  }
  for (uint8_t i = 0; i < report->count; ++i)
  {
    const CheckResult &r = report->results[i];
    JsonObject o = checks.add<JsonObject>();
    o["id"] = check_id_name(r.id);
    o["level"] = check_level_name(r.level);
    char env[48];
    if (r.suggest != nullptr && format_env(spec.id, r.suggest->id, env, sizeof env))
    {
      o["suggest_env"] = static_cast<const char *>(env);
    }
    else
    {
      o["suggest_env"] = nullptr;
    }
  }
}

} // namespace

// Names of the true fields, in declaration order.
size_t feature_names(const Features &features, const char **out, size_t cap)
{
  size_t n = 0;
  for (const FeatureName &f : kFeatureNames)
  {
    if (features.*(f.field) && n < cap)
    {
      out[n++] = f.name;
    }
  }
  return n;
}

// Every limit of the spec with its use; the bus limits come from bus_max.
void fill_limits(JsonObject out, const BoardSpec &spec, const BoardUsage &usage)
{
  const Limits &l = spec.limits;
  add_limit(out, "modules", l.tfbus_modules, usage.modules);
  add_limit(out, "sensors", l.sensors, usage.sensors);
  add_limit(out, "object_slots", l.object_slots, usage.object_slots)["peak"] = usage.object_slots_peak;
  add_limit(out, "lua_heap", l.lua_heap_bytes, usage.lua_heap)["peak"] = usage.lua_heap_peak;
  add_limit(out, "coroutines", l.coroutines, usage.coroutines)["peak"] = usage.coroutines_peak;
  add_limit(out, "mqtt_channels", l.mqtt_channels, usage.mqtt_channels);
  // Without the modbus feature (a build without the experimental switch, Z-991) the Modbus channel limit is 0, so the
  // page shows no Modbus capacity row (G6).
  add_limit(out, "modbus_channels", spec.features.modbus ? l.modbus_channels : 0u, usage.modbus_channels);
  add_limit(out, "uart", spec.bus_max.uart, usage.uart);
  add_limit(out, "onewire", spec.bus_max.onewire, usage.onewire);
  add_limit(out, "i2c", spec.bus_max.i2c_own, usage.i2c);
  add_limit(out, "devices_json", l.devices_json_bytes, usage.devices_json);
}

namespace
{

// The tfbus_module values of the types `tfbus` offers, in the TfbusSpec order io_din8, din_mini, smartpanel.
void fill_tfbus_modules(JsonArray out, const TfbusSpec &tfbus)
{
  if (tfbus.module_types.io_din8)
  {
    out.add("io_din8");
  }
  if (tfbus.module_types.din_mini)
  {
    out.add("din_mini");
  }
  if (tfbus.module_types.smartpanel)
  {
    out.add("smartpanel");
  }
}

// Object Manager identities a board with `features` can take (grenton_identity): both need the CLU emulation, the
// GATE one also the modbus feature; none in the tfbus class; only "gate-alarm" in the gatealarm class
// (docs/gate-alarm/alarm.md 1.3: its identity is fixed).
void fill_identities(JsonArray identities, const Features &features)
{
  if (features.clu && features.gate_alarm)
  {
    identities.add("gate-alarm");
  }
  else if (features.clu)
  {
    identities.add("clu");
    if (features.modbus)
    {
      identities.add("gate-modbus");
    }
  }
}

// Values of the cpu_clock setting the board offers (Z-1014): "80", "160", "240", and "auto" only where the board
// lowers the CPU clock in that mode (`cpu_auto_clock`).
void fill_cpu_clocks(JsonArray clocks, bool cpu_auto_clock)
{
  clocks.add("80");
  clocks.add("160");
  clocks.add("240");
  if (cpu_auto_clock)
  {
    clocks.add("auto");
  }
}

} // namespace

// The whole "board" object in the field order of docs/api.md.
void fill_board(JsonObject out, const BoardSpec &spec, const Variant &variant, const BoardRuntime &runtime)
{
  out["id"] = spec.id;
  out["title"] = spec.title;
  out["variant"] = variant.id;
  out["firmware"] = firmware_name(variant.firmware);
  out["chip"] = chip_name(spec.chip);
  out["env"] = runtime.env;
  JsonObject flash = out["flash"].to<JsonObject>();
  flash["build"] = variant.flash_bytes;
  flash["chip"] = runtime.flash_chip;
  JsonObject psram = out["psram"].to<JsonObject>();
  psram["build"] = variant.psram_bytes;
  psram["found"] = runtime.psram_found;
  out["ota"] = variant.ota;
  out["fs_bytes"] = variant.fs_bytes;
  JsonArray features = out["features"].to<JsonArray>();
  const char *names[kFeatureCount];
  const size_t n = feature_names(spec.features, names, kFeatureCount);
  for (size_t i = 0; i < n; ++i)
  {
    features.add(names[i]);
  }
  // Derived name, not a Features field: the MQTT channel fields and pages (the MQTT plugin with the CLU emulation, not
  // the gatealarm image; the tfbus broker session serves only the notifier, operator 2026-11-25).
  if (spec.features.mqtt && spec.features.clu && !spec.features.gate_alarm)
  {
    features.add("mqtt_channels");
  }
  fill_identities(out["identities"].to<JsonArray>(), spec.features);
  fill_cpu_clocks(out["cpu_clocks"].to<JsonArray>(), spec.cpu_auto_clock);
  // TF-Bus module types the board offers (tfbus_module values, TfbusSpec order), only in the tfbus class.
  if (spec.features.tfbus_slave)
  {
    fill_tfbus_modules(out["tfbus_modules"].to<JsonArray>(), spec.tfbus);
  }
  // Module set of the spec: "fixed" = the list holds exactly the spec's modules (no add, remove, type or SN
  // change), "locked" = their names, bindings and bound 1-Wire sensors cannot change either (grenton_devices), "open"
  // = further modules may follow the fixed ones (Z-794).
  const bool fixed = spec.module_set.count > 0;
  const bool locked = fixed && spec.module_set.locked;
  JsonObject set = out["module_set"].to<JsonObject>();
  set["fixed"] = fixed;
  set["locked"] = locked;
  set["open"] = fixed && spec.module_set.open;
  // What the board's fixed outputs switch (op. 2026-11-29): the page names them "Przekaźnik" or "Wyjście".
  out["fixed_outputs"] = output_kind_name(spec.fixed_outputs);
  fill_net(out["net"].to<JsonObject>(), net_offer(spec));
  // Plugin I2C devices of the spec with the state the expander plugin reports ("no_driver" without one).
  JsonArray devices = out["devices"].to<JsonArray>();
  for (uint8_t i = 0; i < spec.device_count; ++i)
  {
    JsonObject d = devices.add<JsonObject>();
    d["id"] = spec.devices[i].id;
    d["title"] = spec.devices[i].title;
    const char *state = runtime.device_states != nullptr && i < kMaxBoardDevices ? runtime.device_states[i] : nullptr;
    d["state"] = state != nullptr ? state : "no_driver";
  }
  fill_checks(out["checks"].to<JsonArray>(), spec, runtime.checks);
  fill_limits(out["limits"].to<JsonObject>(), spec, runtime.usage);
}

// Core labels of the task layout: network on core 0; core 1 runs the ui task with a display, else Grenton work.
const char *core_label(uint8_t core, bool display)
{
  if (core == 0)
  {
    return "Rdzeń 0 – sieć";
  }
  if (core == 1)
  {
    return display ? "Rdzeń 1 – ekran" : "Rdzeń 1 – CLU";
  }
  return "";
}

} // namespace board_model
