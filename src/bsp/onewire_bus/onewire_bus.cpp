// 1-Wire bus master on the RMT peripheral (see onewire_bus.h): channel set-up, the release symbol, reset,
// byte write and read, search triplet.  The symbols and their decoding come from lib/plugins/onewire_model
// (slot_timing.h); this file only moves them through the RMT driver of ESP-IDF 5.4.
//
// Why RMT and these settings (docs/clu-plugins.md 13.2): the slot timing is generated and measured by
// the RMT hardware, so no interrupt has to be disabled (a bit-banged driver such as the Arduino OneWire
// library disables interrupts for every bit, which would hold off the RGB screen's bounce-buffer
// interrupts).  The RGB screen uses LCD_CAM with GDMA; the RMT channels here take no DMA (with_dma 0),
// so no GDMA channel is shared, and their interrupt is a separate RMT source at the default (lowest)
// priority, allocated on the core of the calling task (cluio, core 0) while the screen's interrupt runs
// on core 1.  The RX and TX buffers of each bus (512 B together) are allocated in internal RAM when the bus
// starts, because the RMT ISR copies from and into them, and freed when it stops.
//
// Clock (Z-233): every non-DMA RMT channel creates a CPU_FREQ_MAX power-management lock; rmt_enable() takes it
// and rmt_disable() gives it back (esp_driver_rmt rmt_common.c, rmt_tx.c, rmt_rx.c).  The channels are therefore
// enabled only while an operation runs (onewire_model::ChannelHold, Bus::Session) and the CPU clock can scale
// between operations.  The line stays released while the channels are disabled: rmt_disable() of an idle TX
// channel changes no register, so the GPIO matrix connection, open drain and the fixed idle level set to the
// end-of-transmission level 1 by every transmission stay; only a timed-out transmission is stopped, and its idle
// level is that same fixed 1.  Cost per operation (from the driver code, not measured): two state changes and two
// lock counts per channel pair; the first lock taken while the clock is lower switches the CPU clock and waits for
// the other core to follow (esp_pm pm_impl.c), the second only counts.

#include "bsp/onewire_bus/onewire_bus.h"

#include <driver/gpio.h>
#include <esp_err.h>
#include <esp_heap_caps.h>

#include <cstring>

#include "app/app_config.h"
#include "core/log.h"
#include "slot_timing.h"

namespace onewire_bus
{
namespace
{

constexpr const char *kTag = "onewire";

// RMT tick = 1 us (the times of slot_timing.h are in microseconds).
constexpr uint32_t kResolutionHz = 1000000;
// One RMT memory block per channel (48 symbols on the ESP32-S3).
constexpr std::size_t kMemSymbols = SOC_RMT_MEM_WORDS_PER_CHANNEL;
// Pulses shorter than this are glitches (the RMT filter counts in its source clock, at most 255 ticks).
constexpr uint32_t kGlitchNs = 1000;
// Most symbols of one transmission: kMaxWriteBytes bytes of 8 slots.
constexpr std::size_t kTxSymbols = Bus::kMaxWriteBytes * 8;

// Capabilities of the buffers the RMT ISR reads (TX refill) and writes (RX copy): internal RAM.
constexpr uint32_t kIsrBufCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

// RMT word from a lib symbol.
rmt_symbol_word_t to_word(const onewire_model::Symbol &s)
{
  rmt_symbol_word_t w;
  w.duration0 = s.dur0;
  w.level0 = s.level0;
  w.duration1 = s.dur1;
  w.level1 = s.level1;
  return w;
}

// Lib symbol from an RMT word.
onewire_model::Symbol from_word(const rmt_symbol_word_t &w)
{
  return onewire_model::Symbol{static_cast<uint16_t>(w.duration0), static_cast<uint8_t>(w.level0),
                               static_cast<uint16_t>(w.duration1), static_cast<uint8_t>(w.level1)};
}

// RX done callback (RMT ISR): hands the symbol count to the waiting task; no logging, no locks.
bool on_rx_done(rmt_channel_handle_t, const rmt_rx_done_event_data_t *edata, void *ctx)
{
  BaseType_t woken = pdFALSE;
  const std::size_t n = edata->num_symbols;
  xQueueSendFromISR(static_cast<QueueHandle_t>(ctx), &n, &woken);
  return woken == pdTRUE;
}

// Transmit options: the line is released (high) after every transmission.
rmt_transmit_config_t tx_config()
{
  rmt_transmit_config_t c = {};
  c.loop_count = 0;
  c.flags.eot_level = 1;
  return c;
}

} // namespace

// Logged once per error streak: the plugin calls the bus every loop while a sensor is unplugged.
void Bus::note(bool ok, const char *what, int err)
{
  if (ok)
  {
    error_logged_ = false;
    return;
  }
  if (!error_logged_)
  {
    LOGW(kTag, "%s failed: %s", what, esp_err_to_name(static_cast<esp_err_t>(err)));
    error_logged_ = true;
  }
}

// Buffers and queue in internal RAM (the FreeRTOS heap is internal); all or nothing.
bool Bus::allocate()
{
  tx_buf_ = static_cast<rmt_symbol_word_t *>(heap_caps_malloc(kTxSymbols * sizeof(rmt_symbol_word_t), kIsrBufCaps));
  rx_buf_ = static_cast<rmt_symbol_word_t *>(heap_caps_malloc(kMemSymbols * sizeof(rmt_symbol_word_t), kIsrBufCaps));
  done_ = xQueueCreate(1, sizeof(std::size_t));
  if (tx_buf_ == nullptr || rx_buf_ == nullptr || done_ == nullptr)
  {
    LOGE(kTag, "no internal RAM for the bus buffers (%u B)",
         static_cast<unsigned>((kTxSymbols + kMemSymbols) * sizeof(rmt_symbol_word_t)));
    release();
    return false;
  }
  return true;
}

// Safe on a half-made allocation.
void Bus::release()
{
  heap_caps_free(tx_buf_);
  heap_caps_free(rx_buf_);
  tx_buf_ = nullptr;
  rx_buf_ = nullptr;
  if (done_ != nullptr)
  {
    vQueueDelete(done_);
    done_ = nullptr;
  }
}

// Order of the Espressif 1-Wire example: buffers, RX channel first, then the TX channel on the same pin with
// open drain and loop-back, then the release symbol (the TX output is low until its first transmission).
bool Bus::start(uint8_t gpio)
{
  stop();
  if (!allocate())
  {
    return false;
  }
  rmt_rx_channel_config_t rx_cfg = {};
  rx_cfg.gpio_num = static_cast<gpio_num_t>(gpio);
  rx_cfg.clk_src = RMT_CLK_SRC_DEFAULT;
  rx_cfg.resolution_hz = kResolutionHz;
  rx_cfg.mem_block_symbols = kMemSymbols;
  esp_err_t err = rmt_new_rx_channel(&rx_cfg, &rx_);
  if (err != ESP_OK)
  {
    LOGE(kTag, "rmt_new_rx_channel(GPIO%u): %s", static_cast<unsigned>(gpio), esp_err_to_name(err));
    rx_ = nullptr;
    stop();
    return false;
  }
  rmt_tx_channel_config_t tx_cfg = {};
  tx_cfg.gpio_num = static_cast<gpio_num_t>(gpio);
  tx_cfg.clk_src = RMT_CLK_SRC_DEFAULT;
  tx_cfg.resolution_hz = kResolutionHz;
  tx_cfg.mem_block_symbols = kMemSymbols;
  tx_cfg.trans_queue_depth = 1;
  tx_cfg.flags.io_loop_back = 1;
  tx_cfg.flags.io_od_mode = 1;
  err = rmt_new_tx_channel(&tx_cfg, &tx_);
  if (err != ESP_OK)
  {
    LOGE(kTag, "rmt_new_tx_channel(GPIO%u): %s", static_cast<unsigned>(gpio), esp_err_to_name(err));
    tx_ = nullptr;
    stop();
    return false;
  }
  gpio_ = gpio;
  rmt_copy_encoder_config_t enc_cfg = {};
  rmt_rx_event_callbacks_t cbs = {};
  cbs.on_recv_done = on_rx_done;
  const esp_err_t steps[] = {
      rmt_new_copy_encoder(&enc_cfg, &enc_),
      rmt_rx_register_event_callbacks(rx_, &cbs, done_),
  };
  for (esp_err_t e : steps)
  {
    if (e != ESP_OK)
    {
      LOGE(kTag, "RMT set-up on GPIO%u: %s", static_cast<unsigned>(gpio), esp_err_to_name(e));
      stop();
      return false;
    }
  }
  // Internal pull-up as well (about 45 kOhm): keeps the line defined without the external resistor, but
  // a bus needs the 4.7 kOhm one (docs/testy.md).
  err = gpio_pullup_en(static_cast<gpio_num_t>(gpio));
  if (err != ESP_OK)
  {
    LOGW(kTag, "gpio_pullup_en(GPIO%u): %s", static_cast<unsigned>(gpio), esp_err_to_name(err));
  }
  tx_buf_[0] = to_word(onewire_model::Symbol{1, 1, 0, 1});
  bool released = false;
  {
    const Session session(*this);
    released = hold_.active() && send(1);
  }
  if (!released)
  {
    stop();
    return false;
  }
  LOGI(kTag, "bus on GPIO%u (RMT, open drain)", static_cast<unsigned>(gpio));
  return true;
}

// Every step tolerates a half-made bus (start() failing midway calls it); the RMT channels go before the
// buffers they use.  Enabled channels (stop inside an operation) are disabled first: only a disabled channel can be
// deleted.
void Bus::stop()
{
  const bool enabled = hold_.stop();
  if (tx_ != nullptr)
  {
    if (enabled)
    {
      rmt_disable(tx_);
    }
    rmt_del_channel(tx_);
    tx_ = nullptr;
  }
  if (rx_ != nullptr)
  {
    if (enabled)
    {
      rmt_disable(rx_);
    }
    rmt_del_channel(rx_);
    rx_ = nullptr;
  }
  if (enc_ != nullptr)
  {
    rmt_del_encoder(enc_);
    enc_ = nullptr;
  }
  if (gpio_ != 0xFF)
  {
    gpio_reset_pin(static_cast<gpio_num_t>(gpio_));
    LOGI(kTag, "bus on GPIO%u stopped", static_cast<unsigned>(gpio_));
    gpio_ = 0xFF;
  }
  release();
}

// Outermost hold enables the channels (Z-233); runs on the task that drives the bus.
void Bus::acquire()
{
  if (hold_.enter())
  {
    hold_.enabled(enable_channels());
  }
}

// Outermost hold closed: the channels are disabled, the power-management locks released.
void Bus::release_hold()
{
  if (hold_.leave())
  {
    disable_channels();
  }
}

// RX first, then TX (the order of the set-up); a TX failure disables RX again so both stay in the same state.  Only
// failures are noted: a success here must not end the error streak of the transmissions.
bool Bus::enable_channels()
{
  if (rx_ == nullptr || tx_ == nullptr)
  {
    return false;
  }
  esp_err_t err = rmt_enable(rx_);
  if (err == ESP_OK)
  {
    err = rmt_enable(tx_);
    if (err != ESP_OK)
    {
      rmt_disable(rx_);
    }
  }
  if (err != ESP_OK)
  {
    note(false, "RMT enable", err);
  }
  return err == ESP_OK;
}

// TX, then RX; both are tried even when the first fails.  Only failures are noted (see enable_channels()).
void Bus::disable_channels()
{
  const esp_err_t tx_err = rmt_disable(tx_);
  const esp_err_t rx_err = rmt_disable(rx_);
  const esp_err_t err = tx_err != ESP_OK ? tx_err : rx_err;
  if (err != ESP_OK)
  {
    note(false, "RMT disable", err);
  }
}

// Transmission of the first `count` symbols of the TX buffer, waited for at most cfg::kOneWireOpTimeoutMs.
bool Bus::send(std::size_t count)
{
  if (tx_ == nullptr || tx_buf_ == nullptr || count == 0 || count > kTxSymbols)
  {
    return false;
  }
  const rmt_transmit_config_t cfg = tx_config();
  esp_err_t err = rmt_transmit(tx_, enc_, tx_buf_, count * sizeof(rmt_symbol_word_t), &cfg);
  if (err == ESP_OK)
  {
    err = rmt_tx_wait_all_done(tx_, static_cast<int>(cfg::kOneWireOpTimeoutMs));
  }
  note(err == ESP_OK, "RMT transmit", err);
  return err == ESP_OK;
}

// Reception armed before the transmission (the loop-back sees our own first edge); a reception that does
// not end in time is cancelled by disabling and enabling the RX channel (inside the caller's hold, so the channel
// stays enabled as the hold counts it).
bool Bus::exchange(std::size_t count, uint32_t idle_us, std::size_t &rx_count)
{
  rx_count = 0;
  if (rx_ == nullptr || rx_buf_ == nullptr || done_ == nullptr)
  {
    return false;
  }
  xQueueReset(done_);
  rmt_receive_config_t rcfg = {};
  rcfg.signal_range_min_ns = kGlitchNs;
  rcfg.signal_range_max_ns = idle_us * 1000u;
  esp_err_t err = rmt_receive(rx_, rx_buf_, kMemSymbols * sizeof(rmt_symbol_word_t), &rcfg);
  if (err != ESP_OK)
  {
    note(false, "RMT receive", err);
    return false;
  }
  if (!send(count))
  {
    rmt_disable(rx_);
    rmt_enable(rx_);
    return false;
  }
  std::size_t n = 0;
  if (xQueueReceive(done_, &n, pdMS_TO_TICKS(cfg::kOneWireOpTimeoutMs)) != pdPASS)
  {
    rmt_disable(rx_);
    rmt_enable(rx_);
    note(false, "RMT receive wait", ESP_ERR_TIMEOUT);
    return false;
  }
  rx_count = n < kMemSymbols ? n : kMemSymbols;
  return true;
}

// Reset symbol out, presence decoded from the loop-back; holds the bus for the exchange.
bool Bus::reset(bool &presence)
{
  presence = false;
  if (!running())
  {
    return false;
  }
  const Session session(*this);
  if (!hold_.active())
  {
    return false;
  }
  tx_buf_[0] = to_word(onewire_model::reset_symbol());
  std::size_t n = 0;
  if (!exchange(1, onewire_model::kResetIdleUs, n))
  {
    return false;
  }
  onewire_model::Symbol rx[2];
  for (std::size_t i = 0; i < n && i < 2; ++i)
  {
    rx[i] = from_word(rx_buf_[i]);
  }
  presence = onewire_model::decode_presence(rx, n < 2 ? n : 2);
  return true;
}

// One byte as eight slots.
bool Bus::write_byte(uint8_t value)
{
  return write_bytes(&value, 1);
}

// All bytes in one transmission (the TX driver refills the 48-symbol block from the TX buffer); holds the bus.
bool Bus::write_bytes(const uint8_t *data, std::size_t len)
{
  if (!running() || data == nullptr || len == 0 || len > kMaxWriteBytes)
  {
    return false;
  }
  const Session session(*this);
  if (!hold_.active())
  {
    return false;
  }
  for (std::size_t i = 0; i < len; ++i)
  {
    onewire_model::Symbol sym[8];
    onewire_model::byte_symbols(data[i], sym);
    for (int k = 0; k < 8; ++k)
    {
      tx_buf_[i * 8 + k] = to_word(sym[k]);
    }
  }
  return send(len * 8);
}

// Eight read slots per reception (one RX block holds them); holds the bus over all bytes.
bool Bus::read_bytes(uint8_t *out, std::size_t len)
{
  if (!running() || out == nullptr)
  {
    return false;
  }
  const Session session(*this);
  if (!hold_.active())
  {
    return false;
  }
  for (std::size_t i = 0; i < len; ++i)
  {
    for (int k = 0; k < 8; ++k)
    {
      tx_buf_[k] = to_word(onewire_model::bit_symbol(true));
    }
    std::size_t n = 0;
    if (!exchange(8, onewire_model::kSlotIdleUs, n))
    {
      return false;
    }
    onewire_model::Symbol rx[8];
    for (std::size_t k = 0; k < n && k < 8; ++k)
    {
      rx[k] = from_word(rx_buf_[k]);
    }
    if (!onewire_model::decode_bits(rx, n < 8 ? n : 8, 8, out[i]))
    {
      note(false, "1-Wire read slots", ESP_ERR_INVALID_SIZE);
      return false;
    }
  }
  return true;
}

// Two read slots in one reception, then the direction slot; holds the bus over both.
bool Bus::triplet(bool want, onewire_model::Triplet &out)
{
  if (!running())
  {
    return false;
  }
  const Session session(*this);
  if (!hold_.active())
  {
    return false;
  }
  tx_buf_[0] = to_word(onewire_model::bit_symbol(true));
  tx_buf_[1] = to_word(onewire_model::bit_symbol(true));
  std::size_t n = 0;
  if (!exchange(2, onewire_model::kSlotIdleUs, n))
  {
    return false;
  }
  onewire_model::Symbol rx[2];
  for (std::size_t k = 0; k < n && k < 2; ++k)
  {
    rx[k] = from_word(rx_buf_[k]);
  }
  uint8_t bits = 0;
  if (!onewire_model::decode_bits(rx, n < 2 ? n : 2, 2, bits))
  {
    note(false, "1-Wire search slots", ESP_ERR_INVALID_SIZE);
    return false;
  }
  out.id_bit = (bits & 1u) != 0;
  out.cmp_bit = (bits & 2u) != 0;
  out.dir = onewire_model::triplet_direction(out.id_bit, out.cmp_bit, want);
  tx_buf_[0] = to_word(onewire_model::bit_symbol(out.dir));
  return send(1);
}

} // namespace onewire_bus
