#pragma once

// Plugin files in the settings backup (docs/clu-plugins.md 4.7, decision 8 of 2026-10-09):
// GET /api/config/backup adds {"plugins":{"board":<board.json>,"esp32":<esp32.json>,"mqtt":<mqtt.json>,
// "onewire":<onewire.json>,"buses":{"rs485":[…],"i2c":[…],"expanders":[…]},"modbus":<modbus.json>,
// "onewire_cal":<onewire-cal.json>}} (the bus lists in the format of PUT /api/board/buses; "modbus" only on a board
// with the rs485 and modbus features, since 0.2.56; "onewire_cal" since 0.5.10 when the thermometer correction file
// exists, read through the cluplug task; the MQTT CA certificate is not part of it) and a restore (POST /api/config
// with the backup) validates them with the same lib logic as a save from the web page, then has the cluplug task
// write the changed files.  Internal to web/ (api_config.cpp).
//
// Threads: httpd task only.

#include <ArduinoJson.h>

#include <cstddef>

#include "board_config.h"
#include "bus_config.h"
#include "core/supervisor.h"
#include "esp32_config.h"
#include "modbus_config.h"
#include "mqtt_config.h"
#include "onewire_config.h"
#include "sensor_calibration.h"
#include "bsp/board.h"
#include "web/json_reply.h"

namespace web
{

// Plugin part of a restore, validated (about 12 KB plus 20 B per correction entry of the board's sensor limit: the
// caller keeps it in PSRAM on a board with PSRAM).
struct PluginRestore
{
  bool board_present = false;
  bool board_changed = false;
  board_model::BoardConfig board;
  bool esp32_present = false;
  bool esp32_changed = false;
  plugins::Esp32Config esp32;
  bool mqtt_present = false;
  bool mqtt_changed = false;
  mqtt_model::Config mqtt;
  bool onewire_present = false;
  bool onewire_changed = false;
  onewire_model::Config onewire;
  bool buses_present = false;
  bool buses_changed = false;
  board_model::BusesConfig buses; // RS485, own I2C and expander lists (the 1-Wire list stays empty)
  bool modbus_present = false;
  bool modbus_changed = false;
  modbus_model::Config modbus; // checked against the restored RS485 list (or the saved one)
  bool cal_present = false;
  bool cal_changed = false; // the table differs from /plugins/onewire-cal.json (or the file is missing)
  uint8_t cal_count = 0;
  onewire_model::CalEntry cal[board::kLimits.sensors]; // thermometer correction table of the backup
  char error_text[160] = {}; // formatted message returned by plugin_restore_check() (topic length, bus rule)

  // True when any of the seven plugin files differs from the saved one (it is written by plugin_restore_write).
  bool any_changed() const
  {
    return board_changed || esp32_changed || mqtt_changed || onewire_changed || buses_changed || modbus_changed ||
           cal_changed;
  }
};

// Writes the "plugins" member (saved board modes, saved ESP32, MQTT, 1-Wire and Modbus configurations, the bus lists,
// the thermometer correction file) into the open root object of the backup reply `r`, one file at a time (Z-743).
void plugin_backup_write(JsonReply &r);

// Validates the "plugins" object of a restore into `out`.  Returns nullptr when valid, otherwise the
// Polish message for the API and the field path in `field` (e.g. "plugins.esp32.channels.gpio6.mode",
// "plugins.board.board", "plugins.onewire_cal.items[2].a").  A file of another board is rejected.  Reads the saved
// correction file through the cluplug task to decide whether it changes.
const char *plugin_restore_check(JsonVariantConst plugins, PluginRestore &out, char *field, std::size_t field_cap);

// Has the cluplug task write the changed files of a validated restore (board first) and hands the new
// ESP32, MQTT, 1-Wire and Modbus configurations over.  Returns nullptr on success, otherwise the Polish message.
// `restart` is set when the board function modes changed (they apply after a restart).
const char *plugin_restore_write(const PluginRestore &r, supervisor::WdtRequestGuard &wdt, bool &restart);

} // namespace web
