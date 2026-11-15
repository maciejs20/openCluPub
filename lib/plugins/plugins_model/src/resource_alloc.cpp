// Pin allocation check for plugin channels: board table, board functions and their modes decide
// whether a GPIO may be used in a channel mode.  See pin_alloc.h.

#include "resource_alloc.h"

#include <cstring>

namespace board_model
{
namespace
{

// Returns the index of the board function that lists `gpio` among its pins, or fn_count when none.
uint8_t function_of_pin(uint8_t gpio, const BoardFunction *fns, uint8_t fn_count)
{
  for (uint8_t f = 0; f < fn_count; ++f)
  {
    for (uint8_t k = 0; k < fns[f].pin_count; ++k)
    {
      if (fns[f].pins[k] == gpio)
      {
        return f;
      }
    }
  }
  return fn_count;
}

// Checks `mode` against capabilities `caps` and the boot-pin rule.
PinAllocError check_caps(ChannelMode mode, PinCap caps, bool strapping)
{
  if (mode == ChannelMode::DigitalIn && (caps & kCapDin) == 0)
  {
    return PinAllocError::CapsMismatch;
  }
  if (mode == ChannelMode::DigitalOut && (caps & kCapDout) == 0)
  {
    return PinAllocError::CapsMismatch;
  }
  if (mode == ChannelMode::AnalogIn && (caps & kCapAin) == 0)
  {
    return PinAllocError::CapsMismatch;
  }
  if (mode == ChannelMode::OneWire && (caps & kCapOneWire) == 0)
  {
    return PinAllocError::CapsMismatch;
  }
  // A boot pin driven as an output (or pulled low by a 1-Wire bus) can change the boot mode after a reset.
  if ((mode == ChannelMode::DigitalOut || mode == ChannelMode::OneWire) && strapping)
  {
    return PinAllocError::Strapping;
  }
  return PinAllocError::Ok;
}

} // namespace

// Linear search: the tables have a few dozen entries.
const BoardPin *find_pin(uint8_t gpio, const BoardPin *pins, uint8_t count)
{
  for (uint8_t i = 0; i < count; ++i)
  {
    if (pins[i].gpio == gpio)
    {
      return &pins[i];
    }
  }
  return nullptr;
}

// Compares by name, so the position of "gpio" in the mode list does not matter.
bool function_mode_is_gpio(const BoardFunction &fn, uint8_t mode)
{
  return mode < fn.mode_count && std::strcmp(fn.modes[mode], "gpio") == 0;
}

// Order: table entry, then board function (its mode and gpio_caps), then role, then caps.
PinAllocError check_pin_alloc(uint8_t gpio, ChannelMode mode, const BoardPin *pins, uint8_t pin_count,
                              const BoardFunction *fns, uint8_t fn_count, const uint8_t *fn_modes)
{
  const BoardPin *p = find_pin(gpio, pins, pin_count);
  if (p == nullptr)
  {
    return PinAllocError::NotInTable;
  }

  // A board function pin: free only in mode "gpio", then with the function's capabilities
  // (its own caps in the table are 0 because it has a role).  Without the mode list the
  // function counts as not in "gpio" - nothing is guessed.
  const uint8_t f = function_of_pin(gpio, fns, fn_count);
  if (f < fn_count)
  {
    if (fn_modes == nullptr || !function_mode_is_gpio(fns[f], fn_modes[f]))
    {
      return PinAllocError::FunctionBusy;
    }
    return check_caps(mode, fns[f].gpio_caps, p->strapping);
  }

  if (p->role != Role::None)
  {
    return PinAllocError::HasRole;
  }
  return check_caps(mode, p->caps, p->strapping);
}

// ---------------------------------------------------------------------------
// Claims of the plugins
// ---------------------------------------------------------------------------

namespace
{

// Capability a pin needs for `use`.
PinCap cap_of(PinUse use)
{
  switch (use)
  {
  case PinUse::Din: return kCapDin;
  case PinUse::Dout: return kCapDout;
  case PinUse::Ain: return kCapAin;
  case PinUse::OneWire: return kCapOneWire;
  case PinUse::UartTx: return kCapUartTx;
  case PinUse::UartRx: return kCapUartRx;
  case PinUse::UartDe: return kCapDout;
  case PinUse::I2cSda: return kCapI2c;
  case PinUse::I2cScl: return kCapI2c;
  case PinUse::ExpanderInt: return kCapDin;
  }
  return kCapNone;
}

// True for the uses that drive the line (refused on a boot pin, rule 4).
bool drives_line(PinUse use)
{
  return use == PinUse::Dout || use == PinUse::UartDe || use == PinUse::UartTx || use == PinUse::I2cSda ||
         use == PinUse::I2cScl || use == PinUse::OneWire;
}

// True for the uses that need a pull-up on the line (refused on a pin without one, rule 5).
bool needs_pull(PinUse use)
{
  return use == PinUse::OneWire || use == PinUse::I2cSda || use == PinUse::I2cScl;
}

// Capabilities of `gpio` with the board function modes of `cfg`: rules 1 and 2 decide `err`.
PinCap pin_caps(const BoardSpec &spec, const BoardConfig &cfg, uint8_t gpio, AllocError &err)
{
  err = AllocError::Ok;
  const BoardPin *p = find_pin(gpio, spec.pins, spec.pin_count);
  if (p == nullptr)
  {
    err = AllocError::NotInTable;
    return kCapNone;
  }
  const uint8_t f = function_of_pin(gpio, spec.functions, spec.function_count);
  if (f < spec.function_count)
  {
    if (!function_mode_is_gpio(spec.functions[f], cfg.mode[f]))
    {
      err = AllocError::FunctionBusy;
    }
    return spec.functions[f].gpio_caps;
  }
  if (p->role != Role::None)
  {
    err = AllocError::HasRole;
  }
  return p->caps;
}

// Rules 1-5 for one pin claim.
AllocError check_pin_use(const BoardSpec &spec, const BoardConfig &cfg, uint8_t gpio, PinUse use)
{
  AllocError err = AllocError::Ok;
  const PinCap caps = pin_caps(spec, cfg, gpio, err);
  if (err != AllocError::Ok)
  {
    return err;
  }
  if ((caps & cap_of(use)) == 0)
  {
    return AllocError::CapsMismatch;
  }
  // A boot pin driven by the panel (or pulled low by a bus) can change the boot mode after a reset.
  if (find_pin(gpio, spec.pins, spec.pin_count)->strapping && drives_line(use))
  {
    return AllocError::Strapping;
  }
  if ((caps & kCapNoPull) != 0 && needs_pull(use))
  {
    return AllocError::NoPull;
  }
  return AllocError::Ok;
}

// Board range of an address on the board bus, or nullptr.
const I2cRange *board_range_of(const BoardSpec &spec, uint8_t addr)
{
  for (uint8_t i = 0; i < spec.i2c_reserved_count; ++i)
  {
    if (addr >= spec.i2c_reserved[i].first && addr <= spec.i2c_reserved[i].last)
    {
      return &spec.i2c_reserved[i];
    }
  }
  return nullptr;
}

// True when `addr` lies in the address range of `chip` (PCF8574 / PCF8575 0x20-0x27, PCF8574A 0x38-0x3F).
bool chip_addr_ok(I2cChip chip, uint8_t addr)
{
  switch (chip)
  {
  case I2cChip::Any: return true;
  case I2cChip::Pcf8574:
  case I2cChip::Pcf8575: return addr >= 0x20 && addr <= 0x27;
  case I2cChip::Pcf8574A: return addr >= 0x38 && addr <= 0x3F;
  }
  return false;
}

// Sets the error position of `r`.
AllocResult &fail(AllocResult &r, AllocError e, size_t g, size_t c)
{
  r.error = e;
  r.plugin = static_cast<uint8_t>(g);
  r.claim = static_cast<uint8_t>(c);
  return r;
}

// Rule 8 for one UART claim: unit 0 is the console, an unknown unit, or the board's own UART unit when the board
// drives it.
AllocError check_uart_claim(const BoardSpec &spec, const Claim &cl, bool board_uart)
{
  if (cl.a == 0)
  {
    return AllocError::UartTaken;
  }
  if ((cl.a == kUartBoard && !board_uart) || (cl.a != kUartBoard && cl.a > spec.bus_max.uart))
  {
    return AllocError::UartUnknown;
  }
  return cl.a == kBoardUartUnit && board_uart ? AllocError::UartTaken : AllocError::Ok;
}

// Rule 9 for one I2C address claim: an address of a board chip on the board bus, or outside the chip's range.
AllocError check_i2c_claim(const BoardSpec &spec, const Claim &cl)
{
  if (cl.a == kI2cBusBoard && board_range_of(spec, cl.b) != nullptr)
  {
    return AllocError::I2cAddrBoard;
  }
  return chip_addr_ok(cl.chip, cl.b) ? AllocError::Ok : AllocError::I2cAddrRange;
}

// Board rules of one claim of group `group`: pin use (not for the ESP32 plugin's own pins), UART unit, I2C address.
AllocError check_claim(const BoardSpec &spec, const BoardConfig &cfg, const ResourceClaims &group, const Claim &cl,
                       bool board_uart)
{
  switch (cl.kind)
  {
  case ClaimKind::Pin:
    return group.esp32 ? AllocError::Ok : check_pin_use(spec, cfg, cl.a, cl.use);
  case ClaimKind::Uart:
    return check_uart_claim(spec, cl, board_uart);
  case ClaimKind::I2cAddr:
    return check_i2c_claim(spec, cl);
  default:
    return AllocError::Ok;
  }
}

// Rules checked per claim against the board (1-5, the UART units of rule 8, the address rules of 9).
bool check_board(const BoardSpec &spec, const BoardConfig &cfg, const ResourceClaims *all, size_t n, AllocResult &r)
{
  const bool board_uart = board_has_uart(spec);
  for (size_t g = 0; g < n; ++g)
  {
    for (size_t c = 0; c < all[g].count; ++c)
    {
      const AllocError e = check_claim(spec, cfg, all[g], all[g].claims[c], board_uart);
      if (e != AllocError::Ok)
      {
        fail(r, e, g, c);
        return false;
      }
    }
  }
  return true;
}

// Earlier active claim of the same kind and resource as claim (g, c), searched in all groups before it.
bool earlier_owner(const ResourceClaims *all, size_t g, size_t c, ClaimRef &out)
{
  const Claim &cl = all[g].claims[c];
  for (size_t og = 0; og <= g; ++og)
  {
    const size_t end = og == g ? c : all[og].count;
    for (size_t oc = 0; oc < end; ++oc)
    {
      const Claim &o = all[og].claims[oc];
      const bool same = o.kind == cl.kind && o.active && o.a == cl.a &&
                        (cl.kind != ClaimKind::I2cAddr || o.b == cl.b);
      if (same)
      {
        out.plugin = static_cast<uint8_t>(og);
        out.claim = static_cast<uint8_t>(oc);
        return true;
      }
    }
  }
  return false;
}

// True when two pins of one bus must differ with their own text (TX/RX, SDA/SCL).
bool bus_pair(PinUse a, PinUse b)
{
  return (a == PinUse::UartTx && b == PinUse::UartRx) || (a == PinUse::UartRx && b == PinUse::UartTx) ||
         (a == PinUse::I2cSda && b == PinUse::I2cScl) || (a == PinUse::I2cScl && b == PinUse::I2cSda);
}

// Error of an active claim whose resource an earlier claim holds.
AllocError taken_error(const ResourceClaims *all, size_t g, size_t c, const ClaimRef &o)
{
  const Claim &cl = all[g].claims[c];
  switch (cl.kind)
  {
  case ClaimKind::Pin:
    if (all[o.plugin].esp32 || all[g].esp32)
    {
      return AllocError::Esp32Channel;
    }
    if (o.plugin == g && all[g].claims[o.claim].bus == cl.bus && bus_pair(all[g].claims[o.claim].use, cl.use))
    {
      return AllocError::SamePinInBus;
    }
    return AllocError::PinTaken;
  case ClaimKind::Uart: return AllocError::UartTaken;
  case ClaimKind::I2cAddr: return AllocError::I2cAddrTaken;
  case ClaimKind::I2cController:
  case ClaimKind::RmtPair: return AllocError::TooManyBuses;
  }
  return AllocError::PinTaken;
}

// Rules 6, 8 and 9 between the claims: every active resource has one owner, the earlier one keeps it.
bool check_owners(const ResourceClaims *all, size_t n, ClaimKind kind, AllocResult &r)
{
  for (size_t g = 0; g < n; ++g)
  {
    for (size_t c = 0; c < all[g].count; ++c)
    {
      const Claim &cl = all[g].claims[c];
      ClaimRef o;
      if (cl.kind != kind || !cl.active || !earlier_owner(all, g, c, o))
      {
        continue;
      }
      fail(r, taken_error(all, g, c, o), g, c);
      r.other_plugin = o.plugin;
      r.other_claim = o.claim;
      r.count = kind == ClaimKind::I2cController ? BusCount::I2c : BusCount::OneWire;
      return false;
    }
  }
  return true;
}

// Counts the claims that stand for one bus of `kind` and remembers the last one.
uint8_t count_buses(const ResourceClaims *all, size_t n, BusCount kind, size_t &last_g, size_t &last_c)
{
  uint8_t count = 0;
  for (size_t g = 0; g < n; ++g)
  {
    for (size_t c = 0; c < all[g].count; ++c)
    {
      const Claim &cl = all[g].claims[c];
      const bool hit = (kind == BusCount::Uart && cl.kind == ClaimKind::Uart && cl.a != kUartBoard) ||
                       (kind == BusCount::OneWire && cl.kind == ClaimKind::RmtPair) ||
                       (kind == BusCount::I2c && cl.kind == ClaimKind::I2cController) ||
                       (kind == BusCount::Expander && cl.kind == ClaimKind::I2cAddr && cl.chip != I2cChip::Any);
      const bool board_uart_claim = kind == BusCount::Uart && cl.kind == ClaimKind::Uart;
      if (hit || board_uart_claim)
      {
        count = static_cast<uint8_t>(count + (hit ? 1 : 0));
        last_g = g;
        last_c = c;
      }
    }
  }
  return count;
}

// Rule 7: the buses of each kind (the board UART holds its unit, so it counts while any UART is claimed).
bool check_counts(const BoardSpec &spec, const ResourceClaims *all, size_t n, const ResourceLimits &limits,
                  AllocResult &r)
{
  const BusCount kinds[] = {BusCount::Uart, BusCount::OneWire, BusCount::I2c, BusCount::Expander};
  const uint8_t max[] = {limits.uart, limits.onewire, limits.i2c, limits.expanders};
  for (size_t k = 0; k < sizeof kinds / sizeof kinds[0]; ++k)
  {
    size_t g = n;
    size_t c = 0;
    uint8_t used = count_buses(all, n, kinds[k], g, c);
    if (g == n)
    {
      continue; // nothing of this kind is claimed
    }
    if (kinds[k] == BusCount::Uart && board_has_uart(spec))
    {
      ++used;
    }
    if (used > max[k])
    {
      fail(r, AllocError::TooManyBuses, g, c);
      r.count = kinds[k];
      r.limit = max[k];
      return false;
    }
  }
  return true;
}

// Rule 11: the active analog inputs of all plugins against the ADC pins of the variant.
bool check_analog(const BoardSpec &spec, const ResourceClaims *all, size_t n, AllocResult &r)
{
  const uint8_t limit = analog_pin_limit(spec);
  uint8_t used = 0;
  for (size_t g = 0; g < n; ++g)
  {
    for (size_t c = 0; c < all[g].count; ++c)
    {
      const Claim &cl = all[g].claims[c];
      if (cl.kind == ClaimKind::Pin && cl.active && cl.use == PinUse::Ain && ++used > limit)
      {
        fail(r, AllocError::TooManyAnalog, g, c);
        r.limit = limit;
        return false;
      }
    }
  }
  return true;
}

// The claim an error is about, or nullptr.
const Claim *claim_at(const ResourceClaims *all, size_t n, uint8_t g, uint8_t c)
{
  return g < n && c < all[g].count ? &all[g].claims[c] : nullptr;
}

// Polish word of a use after "nie może być" (rule 3 and 4 texts).
const char *use_word(PinUse use)
{
  switch (use)
  {
  case PinUse::Din:
  case PinUse::ExpanderInt: return "wejściem";
  case PinUse::Dout:
  case PinUse::UartDe: return "wyjściem";
  case PinUse::Ain: return "wejściem analogowym";
  case PinUse::OneWire: return "magistralą 1-Wire";
  case PinUse::UartTx: return "linią TX";
  case PinUse::UartRx: return "linią RX";
  case PinUse::I2cSda:
  case PinUse::I2cScl: return "linią I2C";
  }
  return "";
}

// Polish name of a bus kind in the counting text.
const char *bus_word(BusCount kind)
{
  switch (kind)
  {
  case BusCount::Uart: return "RS485";
  case BusCount::OneWire: return "1-Wire";
  case BusCount::I2c: return "I2C";
  case BusCount::Expander: return "";
  }
  return "";
}

// Texts of the board rules 1-2 (the pin and its role).  False when `r` is another error.
bool role_error_text(const AllocResult &r, const BoardSpec &spec, const Claim &cl, char *out, size_t cap)
{
  const unsigned gpio = cl.a;
  const BoardPin *p = find_pin(cl.a, spec.pins, spec.pin_count);
  const uint8_t f = function_of_pin(cl.a, spec.functions, spec.function_count);
  switch (r.error)
  {
  case AllocError::NotInTable:
    std::snprintf(out, cap, "GPIO%u nie jest wyprowadzony na tej płytce", gpio);
    return true;
  case AllocError::HasRole:
    std::snprintf(out, cap, "GPIO%u jest zajęty przez płytkę: %s", gpio, p != nullptr ? p->reason : "");
    return true;
  case AllocError::FunctionBusy:
    std::snprintf(out, cap, "GPIO%u należy do funkcji płytki „%s” – przełącz ją na „GPIO”", gpio,
                  f < spec.function_count ? spec.functions[f].title : "");
    return true;
  default: return false;
  }
}

// Texts of the use rules 3-5 and of the same pin twice in one bus.  False when `r` is another error.
bool use_error_text(const AllocResult &r, const Claim &cl, char *out, size_t cap)
{
  const unsigned gpio = cl.a;
  const bool uart = cl.use == PinUse::UartTx || cl.use == PinUse::UartRx;
  switch (r.error)
  {
  case AllocError::CapsMismatch:
    std::snprintf(out, cap, "GPIO%u nie może być %s", gpio, use_word(cl.use));
    return true;
  case AllocError::Strapping:
    std::snprintf(out, cap, "GPIO%u to pin rozruchowy – nie może być %s", gpio, use_word(cl.use));
    return true;
  case AllocError::NoPull:
    std::snprintf(out, cap, "GPIO%u nie ma podciągania – nie nadaje się na %s", gpio,
                  cl.use == PinUse::OneWire ? "1-Wire" : "I2C");
    return true;
  case AllocError::SamePinInBus:
    std::snprintf(out, cap, "%s",
                  uart ? "TX i RX muszą być różnymi pinami" : "SDA i SCL muszą być różnymi pinami");
    return true;
  default: return false;
  }
}

// Texts of the owner rules 6 and 8 and of the ESP32 channel.  False when `r` is another error.
bool owner_error_text(const AllocResult &r, const ResourceClaims *all, size_t n, const Claim &cl, char *out,
                      size_t cap)
{
  char owner[40] = {};
  claim_owner_text(all, n, r.other_plugin, r.other_claim, owner, sizeof owner);
  const unsigned num = cl.a;
  const char *unit_owner = cl.a == 0 ? "konsola" : r.other_plugin == kNoClaim ? "RS485 płytki" : owner;
  switch (r.error)
  {
  case AllocError::PinTaken: std::snprintf(out, cap, "GPIO%u jest już używany: %s", num, owner); return true;
  case AllocError::Esp32Channel:
    std::snprintf(out, cap, "GPIO%u jest kanałem wtyczki ESP32 – najpierw ustaw ten kanał na „wyłączony”",
                  num);
    return true;
  case AllocError::UartTaken: std::snprintf(out, cap, "UART%u jest już używany: %s", num, unit_owner); return true;
  case AllocError::UartUnknown: std::snprintf(out, cap, "nie ma UART%u na tej płytce", num); return true;
  default: return false;
  }
}

// Texts of the address rules 9.  Empty for another error.
void addr_error_text(const AllocResult &r, const BoardSpec &spec, const ResourceClaims *all, size_t n,
                     const Claim &cl, char *out, size_t cap)
{
  const I2cRange *range = board_range_of(spec, cl.b);
  const unsigned addr = cl.b;
  const bool a_chip = cl.chip == I2cChip::Pcf8574A;
  const char *chip = a_chip ? "PCF8574A" : cl.chip == I2cChip::Pcf8575 ? "PCF8575" : "PCF8574";
  switch (r.error)
  {
  case AllocError::I2cAddrBoard:
    std::snprintf(out, cap, "adres 0x%02X należy do układu płytki: %s", addr, range != nullptr ? range->owner : "");
    return;
  case AllocError::I2cAddrTaken:
    std::snprintf(out, cap, "adres 0x%02X jest zajęty na tej magistrali: %s", addr,
                  r.other_plugin < n ? all[r.other_plugin].plugin : "");
    return;
  case AllocError::I2cAddrRange:
    std::snprintf(out, cap, "%s ma adresy %s", chip, a_chip ? "0x38–0x3F" : "0x20–0x27");
    return;
  default: out[0] = '\0'; return;
  }
}

// Texts of the claim-related errors (pins, units, addresses).
void claim_error_text(const AllocResult &r, const BoardSpec &spec, const ResourceClaims *all, size_t n,
                      const Claim &cl, char *out, size_t cap)
{
  if (!role_error_text(r, spec, cl, out, cap) && !use_error_text(r, cl, out, cap) &&
      !owner_error_text(r, all, n, cl, out, cap))
  {
    addr_error_text(r, spec, all, n, cl, out, cap);
  }
}

} // namespace

// Any pin with the RS485 TX role.
bool board_has_uart(const BoardSpec &spec)
{
  for (uint8_t i = 0; i < spec.pin_count; ++i)
  {
    if (spec.pins[i].role == Role::Rs485Tx)
    {
      return true;
    }
  }
  return false;
}

// Units in number order.
size_t free_uart_units(const BoardSpec &spec, const ResourceClaims *all, size_t n, uint8_t *out, size_t cap)
{
  size_t found = 0;
  for (uint8_t u = 1; u <= spec.bus_max.uart && found < cap; ++u)
  {
    bool taken = u == kBoardUartUnit && board_has_uart(spec);
    for (size_t g = 0; g < n && !taken; ++g)
    {
      for (size_t c = 0; c < all[g].count; ++c)
      {
        taken = taken || (all[g].claims[c].kind == ClaimKind::Uart && all[g].claims[c].a == u);
      }
    }
    if (!taken)
    {
      out[found++] = u;
    }
  }
  return found;
}

// The bus claims of each kind; the board UART counts while the board has it.
BusUsageCount count_bus_usage(const BoardSpec &spec, const ResourceClaims *all, size_t n)
{
  BusUsageCount u;
  size_t g = 0;
  size_t c = 0;
  u.uart = static_cast<uint8_t>(count_buses(all, n, BusCount::Uart, g, c) + (board_has_uart(spec) ? 1 : 0));
  u.onewire = count_buses(all, n, BusCount::OneWire, g, c);
  u.i2c = count_buses(all, n, BusCount::I2c, g, c);
  return u;
}

// Pins without a role with the ADC capability (on the ESP32 family the table gives it to ADC1 pins only).
uint8_t analog_pin_limit(const BoardSpec &spec)
{
  uint8_t count = 0;
  for (uint8_t i = 0; i < spec.pin_count; ++i)
  {
    if (spec.pins[i].role == Role::None && (spec.pins[i].caps & kCapAin) != 0)
    {
      ++count;
    }
  }
  return count;
}

// Boot pin read as an input, or an input without a pull-up.
bool pin_warning(const BoardSpec &spec, uint8_t gpio, PinUse use, AllocWarning &out)
{
  const BoardPin *p = find_pin(gpio, spec.pins, spec.pin_count);
  if (p == nullptr)
  {
    return false;
  }
  if (p->strapping && !drives_line(use))
  {
    out = AllocWarning::StrappingInput;
    return true;
  }
  if ((p->caps & kCapNoPull) != 0 && use == PinUse::Din)
  {
    out = AllocWarning::NoPull;
    return true;
  }
  return false;
}

// Every pin claim, active or not, in group order.
void collect_warnings(const BoardSpec &spec, const ResourceClaims *all, size_t n, AllocResult &r)
{
  r.warning_count = 0;
  for (size_t g = 0; g < n; ++g)
  {
    for (size_t c = 0; c < all[g].count; ++c)
    {
      const Claim &cl = all[g].claims[c];
      AllocWarning w = AllocWarning::StrappingInput;
      if (cl.kind != ClaimKind::Pin || !pin_warning(spec, cl.a, cl.use, w) || r.warning_count >= kMaxAllocWarnings)
      {
        continue;
      }
      WarningEntry &e = r.warnings[r.warning_count++];
      e.gpio = cl.a;
      e.code = w;
      e.plugin = static_cast<uint8_t>(g);
      e.claim = static_cast<uint8_t>(c);
    }
  }
}

// Order: warnings; board rules per claim; pin owners (6); counts (7); UART units (8); addresses (9);
// controllers and RMT pairs (counted as buses); analog inputs (11).
AllocResult check_resources(const BoardSpec &spec, const BoardConfig &cfg, const ResourceClaims *all, size_t n,
                            const ResourceLimits &limits)
{
  AllocResult r;
  collect_warnings(spec, all, n, r);
  // Each step returns false after setting the error; the later steps assume the earlier ones passed.
  if (!check_board(spec, cfg, all, n, r) || !check_owners(all, n, ClaimKind::Pin, r) ||
      !check_counts(spec, all, n, limits, r) || !check_owners(all, n, ClaimKind::Uart, r) ||
      !check_owners(all, n, ClaimKind::I2cAddr, r) || !check_owners(all, n, ClaimKind::I2cController, r) ||
      !check_owners(all, n, ClaimKind::RmtPair, r))
  {
    return r;
  }
  check_analog(spec, all, n, r);
  return r;
}

// Rule texts; the counting texts need no claim.
void alloc_error_text(const AllocResult &r, const BoardSpec &spec, const ResourceClaims *all, size_t n, char *out,
                      size_t cap)
{
  if (cap == 0)
  {
    return;
  }
  out[0] = '\0';
  if (r.error == AllocError::TooManyBuses)
  {
    if (r.count == BusCount::Expander)
    {
      std::snprintf(out, cap, "najwyżej %u ekspanderów na tej płytce", static_cast<unsigned>(r.limit));
    }
    else
    {
      std::snprintf(out, cap, "najwyżej %u magistral %s na tej płytce", static_cast<unsigned>(r.limit),
                    bus_word(r.count));
    }
    return;
  }
  if (r.error == AllocError::TooManyAnalog)
  {
    std::snprintf(out, cap, "za dużo wejść analogowych: najwyżej %u na tej płytce",
                  static_cast<unsigned>(r.limit));
    return;
  }
  const Claim *cl = claim_at(all, n, r.plugin, r.claim);
  if (cl != nullptr && r.error != AllocError::Ok)
  {
    claim_error_text(r, spec, all, n, *cl, out, cap);
  }
}

// Codes of the API.
const char *alloc_warning_code(AllocWarning w)
{
  return w == AllocWarning::NoPull ? "no_pull" : "strapping_input";
}

// Short names of the API.
const char *pin_use_name(PinUse use)
{
  switch (use)
  {
  case PinUse::Din: return "din";
  case PinUse::Dout: return "dout";
  case PinUse::Ain: return "ain";
  case PinUse::OneWire: return "onewire";
  case PinUse::UartTx: return "tx";
  case PinUse::UartRx: return "rx";
  case PinUse::UartDe: return "de";
  case PinUse::I2cSda: return "sda";
  case PinUse::I2cScl: return "scl";
  case PinUse::ExpanderInt: return "int";
  }
  return "?";
}

// "<plugin>:<label>", or "<plugin>:<use>" ("uart", "addr", "i2c", "rmt" for the other kinds); "" out of range.
void claim_owner_text(const ResourceClaims *all, size_t n, uint8_t plugin, uint8_t claim, char *out, size_t cap)
{
  const Claim *cl = claim_at(all, n, plugin, claim);
  if (cap == 0)
  {
    return;
  }
  if (cl == nullptr)
  {
    out[0] = '\0';
    return;
  }
  const char *what = cl->label;
  if (what == nullptr)
  {
    what = cl->kind == ClaimKind::Pin             ? pin_use_name(cl->use)
           : cl->kind == ClaimKind::Uart          ? "uart"
           : cl->kind == ClaimKind::I2cAddr       ? "addr"
           : cl->kind == ClaimKind::I2cController ? "i2c"
                                                  : "rmt";
  }
  std::snprintf(out, cap, "%s:%s", all[plugin].plugin, what);
}

// Every active pin claim against the earlier ones; a pin is listed once with all its claimants.
size_t find_pin_conflicts(const ResourceClaims *all, size_t n, PinConflict *out, size_t cap)
{
  size_t found = 0;
  for (size_t g = 0; g < n; ++g)
  {
    for (size_t c = 0; c < all[g].count; ++c)
    {
      const Claim &cl = all[g].claims[c];
      ClaimRef first;
      if (cl.kind != ClaimKind::Pin || !cl.active || !earlier_owner(all, g, c, first))
      {
        continue;
      }
      size_t k = 0;
      while (k < found && out[k].gpio != cl.a)
      {
        ++k;
      }
      if (k == found)
      {
        if (found >= cap)
        {
          continue; // full: the rest is left out
        }
        out[k] = PinConflict{};
        out[k].gpio = cl.a;
        out[k].owners[0] = first;
        out[k].count = 1;
        ++found;
      }
      if (out[k].count < kMaxConflictOwners)
      {
        out[k].owners[out[k].count++] = ClaimRef{static_cast<uint8_t>(g), static_cast<uint8_t>(c)};
      }
    }
  }
  return found;
}

// First active pin claim in group order.
bool find_pin_owner(const ResourceClaims *all, size_t n, uint8_t gpio, ClaimRef &out)
{
  for (size_t g = 0; g < n; ++g)
  {
    for (size_t c = 0; c < all[g].count; ++c)
    {
      const Claim &cl = all[g].claims[c];
      if (cl.kind == ClaimKind::Pin && cl.active && cl.a == gpio)
      {
        out = ClaimRef{static_cast<uint8_t>(g), static_cast<uint8_t>(c)};
        return true;
      }
    }
  }
  return false;
}

// Capabilities of `gpio` as the pin answer reports them (Z-511): the function's gpio_caps while its board function is
// in mode "gpio", the table value otherwise (and kCapNone for a pin outside the table).
PinCap effective_pin_caps(const BoardSpec &spec, const BoardConfig &cfg, uint8_t gpio)
{
  AllocError err = AllocError::Ok;
  const PinCap caps = pin_caps(spec, cfg, gpio, err);
  if (err == AllocError::FunctionBusy)
  {
    return find_pin(gpio, spec.pins, spec.pin_count)->caps;
  }
  return caps;
}

} // namespace board_model
