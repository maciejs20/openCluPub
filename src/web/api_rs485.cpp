// RS485 / Modbus RTU transport part of the web API (see api_rs485.h): the per-bus state and counters from the
// transport's view (plugins::rs485_view, a copy taken under its lock).

#include "web/api_rs485.h"

#include <Arduino.h>

#include "bsp/board.h"
#include "plugins/plugins.h"

namespace web
{
namespace
{

// The transport exists only on a board with both features (scripts/build/features.py "rs485_modbus").
constexpr bool kRs485 = board::kFeatures.rs485 && board::kFeatures.modbus;

// One bus entry; the error fields are null until the first error (the age counts from the same millis() clock).
void fill_bus(JsonObject o, const plugins::Rs485BusView &v, uint32_t now_ms)
{
  const modbus_rtu::BusStats &s = v.stats;
  o["id"] = static_cast<const char *>(v.id);
  o["state"] = modbus_rtu::bus_state_name(v.state);
  o["tx_frames"] = s.tx_frames;
  o["rx_frames"] = s.rx_frames;
  o["timeouts"] = s.timeouts;
  o["crc_errors"] = s.crc_errors;
  o["frame_errors"] = s.frame_errors;
  o["exceptions"] = s.exceptions;
  o["last_error"] = modbus_rtu::tx_error_name(s.last_error);
  if (s.last_error != modbus_rtu::TxError::None)
  {
    o["last_error_age_s"] = modbus_rtu::stats_error_age_s(s, now_ms);
    o["last_device"] = s.last_device;
  }
  else
  {
    o["last_error_age_s"] = nullptr;
    o["last_device"] = nullptr;
  }
  o["slave"] = v.slave;
  o["slave_map_failed"] = v.slave_map_failed;
}

} // namespace

// Every configured bus in list order.
void fill_rs485(JsonArray out)
{
  if constexpr (kRs485)
  {
    const uint32_t now_ms = static_cast<uint32_t>(millis());
    for (uint8_t i = 0; i < board_model::kMaxRs485Buses; ++i)
    {
      plugins::Rs485BusView v;
      if (plugins::rs485_view(i, v))
      {
        fill_bus(out.add<JsonObject>(), v, now_ms);
      }
    }
  }
}

// A disabled bus is not a failure.
bool rs485_ready()
{
  if constexpr (kRs485)
  {
    for (uint8_t i = 0; i < board_model::kMaxRs485Buses; ++i)
    {
      plugins::Rs485BusView v;
      if (plugins::rs485_view(i, v) && (v.state == modbus_rtu::BusState::DriverError ||
                                        v.state == modbus_rtu::BusState::PinConflict))
      {
        return false;
      }
    }
  }
  return true;
}

} // namespace web
