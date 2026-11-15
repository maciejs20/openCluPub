// PCF85063 board RTC driver (pcf85063.h): Control_1 start check (0x00), Control_2/Offset normalisation (0x01/0x02) and
// register pointer 0x04 + 7-byte time block over i2c_bus; the Control_1 decision, the BCD conversion, the refused block
// and the validity rule are in lib/core/core_rtc_time.

#include "bsp/pcf85063/pcf85063.h"

#include <cstring>

#include "pcf85063_time.h"
#include "bsp/board.h"
#include "core/log.h"

namespace pcf85063
{

namespace
{
constexpr const char *kTag = "pcf85063";

// 7-bit I2C address of the PCF85063 (fixed by the chip; kI2cReserved of the board spec holds it).
constexpr uint8_t kAddr = 0x51;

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
// Built only on a board whose RtcChip is Pcf85063 (scripts/build/features.py entry rtc_pcf85063).
static_assert(board::kSpec.rtc_chip == board_model::RtcChip::Pcf85063,
              "the PCF85063 driver built for another RTC chip");
static_assert(reserved_by_spec(kAddr), "the PCF85063 address is not in kI2cReserved of the board spec");
// CAP_SEL of the board crystal (board spec fact, Z-779; validate() rule 21 makes it set on every rtc board).
constexpr bool kCap12p5pF = board::kSpec.rtc_load == board_model::RtcLoad::Pf12_5;
// Control_1 the panel keeps (check_control1() of a clean byte): CAP_SEL per crystal, every other bit 0.
constexpr uint8_t kCtrl1Run = kCap12p5pF ? rtc_time::kCtrl1CapSel : uint8_t{ 0 };

// Control_2 (01h) and Offset (02h), PCF85063A datasheet Rev. 7, tables 9-12 (Control_2: AIE b7, AF b6, MI b5, HMI b4,
// TF b3, COF[2:0] b2-0; reset value 00h = CLKOUT 32.768 kHz) and tables 13-14 (Offset: MODE b7, OFFSET[6:0]; reset
// value 00h = no correction).  The panel uses no alarm, minute/half-minute interrupt or clock output: Control_2 07h
// (COF = 111, CLKOUT held LOW, no current into a load on the pin while running from the backup cell), Offset 00h (the
// drift is the crystal's own, as checked in docs/testy.md 162.9).
constexpr uint8_t kControl2Reg = 0x01;
constexpr uint8_t kControl2Wanted = 0x07;
constexpr uint8_t kOffsetWanted = 0x00;

// Writes one register `reg` with `value`; the bus result.
i2c_bus::Result write_reg(uint8_t reg, uint8_t value)
{
  const uint8_t frame[2] = { reg, value };
  return i2c_bus::write(kAddr, frame, sizeof frame);
}

// Reads Control_2 and Offset in one transfer and writes both (from 01h) when either differs from the wanted value, so
// an alarm, interrupt, clock output or offset left by another firmware does not stay; the bus result of the first
// failed transfer, Ok otherwise.
i2c_bus::Result normalise_control2_offset()
{
  uint8_t cur[2] = {};
  const i2c_bus::Result r = i2c_bus::read_reg8(kAddr, kControl2Reg, cur, sizeof cur);
  if (r != i2c_bus::Result::Ok || (cur[0] == kControl2Wanted && cur[1] == kOffsetWanted))
  {
    return r;
  }
  const uint8_t frame[3] = { kControl2Reg, kControl2Wanted, kOffsetWanted };
  return i2c_bus::write(kAddr, frame, sizeof frame);
}

// Writes the time block `reg` from register 0x04 in one transfer; the bus result.
i2c_bus::Result write_block(const uint8_t (&reg)[rtc_time::kRegCount])
{
  uint8_t frame[1 + rtc_time::kRegCount] = { rtc_time::kFirstReg };
  std::memcpy(frame + 1, reg, sizeof reg);
  return i2c_bus::write(kAddr, frame, sizeof frame);
}
} // namespace

// See pcf85063.h.  Called once from bsp init before read(); the Control_1 write keeps every bit outside the checked
// four at 0; Control_2 and Offset are normalised after it.  An untrusted time always comes with a Control_1 write
// (EXT_TEST, STOP or 12_24 set), and the refused block follows it, so the counter already runs in 24 h mode when the
// block lands.
i2c_bus::Result init(bool &time_trusted)
{
  time_trusted = false;
  uint8_t ctrl1 = 0;
  const i2c_bus::Result r = i2c_bus::read_reg8(kAddr, rtc_time::kControl1Reg, &ctrl1, 1);
  if (r != i2c_bus::Result::Ok)
  {
    return r;
  }
  const rtc_time::Control1Check c = rtc_time::check_control1(ctrl1, kCap12p5pF);
  time_trusted = c.time_trusted;
  if (c.write)
  {
    const i2c_bus::Result w = write_reg(rtc_time::kControl1Reg, c.value);
    if (w != i2c_bus::Result::Ok)
    {
      return w;
    }
  }
  const i2c_bus::Result n = normalise_control2_offset();
  if (n != i2c_bus::Result::Ok)
  {
    return n;
  }
  // Z-780: the stale or 12 h time block is replaced, so a later boot with a correct Control_1 cannot restore it.
  return c.time_trusted ? i2c_bus::Result::Ok : write_block(rtc_time::kRefusedBlock);
}

// See pcf85063.h.
i2c_bus::Result read(int64_t &epoch, bool &valid)
{
  uint8_t reg[rtc_time::kRegCount] = {};
  const i2c_bus::Result r = i2c_bus::read_reg8(kAddr, rtc_time::kFirstReg, reg, sizeof reg);
  valid = r == i2c_bus::Result::Ok && rtc_time::decode(reg, epoch);
  return r;
}

// See pcf85063.h.  Datasheet procedure (PCF85063A Rev. 7, 8.2.2 STOP bit): STOP set resets the prescaler, the time
// block is written while the counter stands, STOP clear restarts it; the first second increment then comes 0.507813 to
// 0.507935 s later.  The release runs even after a failed block write, so the counter never stays stopped by the
// panel; a failed release is retried once at once (Z-866, rtc_time::run_write_retry()) and a release that still fails
// is logged as a stopped RTC.  The first failed transfer is returned.
i2c_bus::Result write(int64_t epoch)
{
  uint8_t reg[rtc_time::kRegCount] = {};
  rtc_time::encode(epoch, reg);
  const i2c_bus::Result s = write_reg(rtc_time::kControl1Reg, kCtrl1Run | rtc_time::kCtrl1Stop);
  if (s != i2c_bus::Result::Ok)
  {
    return s;
  }
  const i2c_bus::Result b = write_block(reg);
  i2c_bus::Result g = i2c_bus::Result::Ok;
  uint8_t attempts = 0;
  do
  {
    g = write_reg(rtc_time::kControl1Reg, kCtrl1Run);
    ++attempts;
  } while (rtc_time::run_write_retry(attempts, g == i2c_bus::Result::Ok));
  if (g != i2c_bus::Result::Ok)
  {
    LOGE(kTag, "RTC stopped: STOP clear failed %u times", static_cast<unsigned>(attempts));
  }
  return b != i2c_bus::Result::Ok ? b : g;
}

} // namespace pcf85063
