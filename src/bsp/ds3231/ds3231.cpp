// DS3231 board RTC driver (ds3231.h): Control/Status start check (0x0E/0x0F) and register pointer 0x00 + 7-byte time
// block over i2c_bus; the decision, the BCD conversion, the refused block and the validity rule are in
// lib/core/core_rtc_time (ds3231_time.h).

#include "bsp/ds3231/ds3231.h"

#include <cstring>

#include "ds3231_time.h"
#include "bsp/board.h"

namespace ds3231
{

namespace
{
namespace dt = rtc_time::ds3231;

// 7-bit I2C address of the DS3231 (fixed by the chip; kI2cReserved of the board spec holds it).
constexpr uint8_t kAddr = 0x68;

// True when the board spec reserves `addr` on the board I2C bus (kI2cReserved).
constexpr bool reserved_by_spec(uint8_t addr)
{
  for (uint8_t i = 0; i < board::kSpec.i2c_reserved_count; ++i)
  {
    if (addr >= board::kSpec.i2c_reserved[i].first && addr <= board::kSpec.i2c_reserved[i].last)
    {
      return true;
    }
  }
  return false;
}
// Built only on a board whose RtcChip is Ds3231 (scripts/build/features.py entry rtc_ds3231).
static_assert(board::kSpec.rtc_chip == board_model::RtcChip::Ds3231, "the DS3231 driver built for another RTC chip");
static_assert(reserved_by_spec(kAddr), "the DS3231 address is not in kI2cReserved of the board spec");

// Writes one register `reg` with `value`; the bus result.
i2c_bus::Result write_reg(uint8_t reg, uint8_t value)
{
  const uint8_t frame[2] = { reg, value };
  return i2c_bus::write(kAddr, frame, sizeof frame);
}

// Writes the time block `reg` from register 0x00 in one transfer; the bus result.
i2c_bus::Result write_block(const uint8_t (&reg)[dt::kRegCount])
{
  uint8_t frame[1 + dt::kRegCount] = { dt::kFirstReg };
  std::memcpy(frame + 1, reg, sizeof reg);
  return i2c_bus::write(kAddr, frame, sizeof frame);
}
} // namespace

// See ds3231.h.  Called once from bsp init before read(): Control and Status in one read (0x0E, 0x0F are adjacent),
// the hours register in a second; a Control write only when EOSC was set.
i2c_bus::Result init(bool &time_trusted)
{
  time_trusted = false;
  uint8_t cs[2] = {};
  const i2c_bus::Result r = i2c_bus::read_reg8(kAddr, dt::kControlReg, cs, sizeof cs);
  if (r != i2c_bus::Result::Ok)
  {
    return r;
  }
  uint8_t hours = 0;
  const i2c_bus::Result h = i2c_bus::read_reg8(kAddr, static_cast<uint8_t>(dt::kFirstReg + 2), &hours, 1);
  if (h != i2c_bus::Result::Ok)
  {
    return h;
  }
  const dt::StatusCheck c = dt::check_status(cs[0], cs[1], hours);
  time_trusted = c.time_trusted;
  if (c.write)
  {
    const i2c_bus::Result w = write_reg(dt::kControlReg, c.control);
    if (w != i2c_bus::Result::Ok)
    {
      return w;
    }
  }
  // Z-780 rule: the stale or 12 h time block is replaced, so a later boot cannot restore it.  OSF stays set until the
  // next write() of a real time.
  return c.time_trusted ? i2c_bus::Result::Ok : write_block(dt::kRefusedBlock);
}

// See ds3231.h.
i2c_bus::Result read(int64_t &epoch, bool &valid)
{
  uint8_t reg[dt::kRegCount] = {};
  const i2c_bus::Result r = i2c_bus::read_reg8(kAddr, dt::kFirstReg, reg, sizeof reg);
  valid = r == i2c_bus::Result::Ok && dt::decode(reg, epoch);
  return r;
}

// See ds3231.h.  The countdown chain resets on a write to the seconds register (datasheet "Clock and Calendar"), so
// the block lands in one transfer starting there; OSF is cleared after it by a read-modify-write of Status.
i2c_bus::Result write(int64_t epoch)
{
  uint8_t reg[dt::kRegCount] = {};
  dt::encode(epoch, reg);
  const i2c_bus::Result b = write_block(reg);
  if (b != i2c_bus::Result::Ok)
  {
    return b;
  }
  uint8_t status = 0;
  const i2c_bus::Result s = i2c_bus::read_reg8(kAddr, dt::kStatusReg, &status, 1);
  if (s != i2c_bus::Result::Ok || (status & dt::kStatusOsf) == 0)
  {
    return s;
  }
  return write_reg(dt::kStatusReg, static_cast<uint8_t>(status & ~dt::kStatusOsf));
}

} // namespace ds3231
