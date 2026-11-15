#pragma once

// 1-Wire bus master on one GPIO with the RMT peripheral of ESP-IDF 5.4 (docs/clu-plugins.md 13.2).
// One RMT TX channel drives the pin in open-drain mode with loop-back; one RX channel on the same pin
// measures every low pulse, ours and the devices'.  The slot timing comes from the RMT hardware, so the
// interrupts of the RGB screen (or any other) cannot stretch a slot; the CPU only waits between whole
// transactions.  The bus needs an external 4.7 kOhm pull-up to 3.3 V (the internal pull-up is enabled
// too, but it is far too weak for a cable).  Timing and decoding: lib/plugins/onewire_model/slot_timing.h.
//
// Several buses: one Bus object per pin (the 1-Wire plugin keeps one per enabled bus), each with its own RMT TX/RX
// pair, result queue and symbol buffers (internal RAM, allocated by start() and freed by stop()).
//
// Threads: one task drives every bus (cluio, through the 1-Wire plugin).  Every operation waits at most
// cfg::kOneWireOpTimeoutMs for the RMT; nothing blocks without a limit.  Not for ISRs.

#include <cstddef>
#include <cstdint>

#include <driver/rmt_rx.h>
#include <driver/rmt_tx.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include "rom_search.h"

namespace onewire_bus
{

// The bus on one pin; implements the search interface of lib/plugins/onewire_model.
class Bus : public onewire_model::TripletBus
{
public:
  // Allocates the symbol buffers and the result queue (internal RAM), creates the RX and TX channels on `gpio` and
  // enables them.  false = no memory or an RMT call failed (logged with esp_err_to_name); the bus stays stopped
  // with nothing allocated.  Calling it while running stops the old bus first.
  bool start(uint8_t gpio);
  // Disables and deletes the channels, frees the buffers and the queue; the pin is released (input).  Safe when
  // not running.
  void stop();
  // True between a successful start() and stop().
  bool running() const { return tx_ != nullptr; }

  // Reset pulse and presence detection.  false = RMT error or timeout.
  bool reset(bool &presence) override;
  // Writes one byte, least significant bit first.
  bool write_byte(uint8_t value) override;
  // Writes up to kMaxWriteBytes bytes in one transmission.
  bool write_bytes(const uint8_t *data, std::size_t len);
  // Reads `len` bytes, one reception per byte.
  bool read_bytes(uint8_t *out, std::size_t len);
  // Search triplet: two read slots, then the direction slot (onewire_model::triplet_direction).
  bool triplet(bool want, onewire_model::Triplet &out) override;

  // Longest write_bytes() (match ROM + 8 ROM bytes + a function command).
  static constexpr std::size_t kMaxWriteBytes = 10;

private:
  // Starts a reception, sends `count` symbols of the TX buffer and waits for the reception; `rx_count`
  // gets the symbols received.  `idle_us` ends the reception.
  bool exchange(std::size_t count, uint32_t idle_us, std::size_t &rx_count);
  // Sends `count` symbols of the TX buffer and waits until they are out.
  bool send(std::size_t count);
  // Logs an RMT error once until the next success (cluio calls this module every loop).
  void note(bool ok, const char *what, int err);
  // Allocates the buffers and the queue; false = no internal memory (logged).
  bool allocate();
  // Frees what allocate() took.
  void release();

  rmt_channel_handle_t tx_ = nullptr;
  rmt_channel_handle_t rx_ = nullptr;
  rmt_encoder_handle_t enc_ = nullptr; // copy encoder: the symbols are built by lib/plugins/onewire_model
  QueueHandle_t done_ = nullptr;       // reception results from the RMT ISR (length 1)
  rmt_symbol_word_t *tx_buf_ = nullptr; // kTxSymbols words, internal RAM (the RMT ISR refills from it)
  rmt_symbol_word_t *rx_buf_ = nullptr; // one RMT block, internal RAM (the RMT ISR copies into it)
  uint8_t gpio_ = 0xFF;
  bool error_logged_ = false;
};

} // namespace onewire_bus
