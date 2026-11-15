// TF-Bus UART of the tfbus task (internal.h): driver install on the calling core (the driver allocates its interrupt
// there, so the UART ISR runs on core 1 next to the task), RS-485 half-duplex mode, read, write, TX done and the
// forced receive state of a transmit-guard trip.  Pins and unit from the board spec (board::kSpec.tfbus).
//
// In UART_MODE_RS485_HALF_DUPLEX the ESP-IDF 5.4 driver raises RTS (DE) when it writes the TX FIFO and drops it in
// its TX_DONE interrupt once the transmitter is idle, resetting the RX FIFO there (components/esp_driver_uart/src/
// uart.c, deviation A-112).
//
// Without a DE line (a transceiver with automatic direction, e.g. the SP3485 circuit of the Touch-LCD-4.3) the same
// mode is used with RTS left unrouted (UART_PIN_NO_CHANGE): the mode is a register setting of the UART, not of a pin.
// The source uart.c is not in the pioarduino package (prebuilt libraries only), so the finding rests on the shipped
// headers of framework-arduinoespressif32-libs/esp32s3/include: uart_ll_set_mode_rs485_half_duplex (hal/esp32s3/
// include/hal/uart_ll.h:738-750) sets sw_rts = 1 (RTS low = receive while idle), rs485tx_rx_en = 0 (the receiver
// does not take the own transmission: the echo of an automatic-direction transceiver is not stored) and
// rs485rxby_tx_en = 1 (no transmission starts while a byte is being received) and enables RS-485; uart_set_mode
// (esp_driver_uart/include/driver/uart.h:700-710) only needs the installed driver.  So RX is off for the own frame
// and back after it, and the unrouted RTS signal drives no pad: the mode fits an automatic-direction transceiver.
// The task still drops the input after each transmission (uart_flush_input), as with a DE line.

#include "tfbus/internal.h"

#include <driver/gpio.h>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "diag/tfbus_rx/tfbus_hold.h"

namespace tfbus::internal
{

namespace
{

constexpr const char *kTag = "tfbus";

// TF-Bus facts of the board (UART, TX, RX, DE).
constexpr const board_model::TfbusSpec &kBus = board::kSpec.tfbus;
constexpr uart_port_t kPort = static_cast<uart_port_t>(kBus.uart);
constexpr bool kHasDe = kBus.de != board_model::kNoTfbusPin;

// The UART parameters: 8N1 at `baud`, no flow control.
uart_config_t line_config(uint32_t baud)
{
  uart_config_t c = {};
  c.baud_rate = static_cast<int>(baud);
  c.data_bits = UART_DATA_8_BITS;
  c.parity = UART_PARITY_DISABLE;
  c.stop_bits = UART_STOP_BITS_1;
  c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  c.source_clk = UART_SCLK_DEFAULT;
  return c;
}

// Routes the pins: RX always; TX and DE (RTS) only for transmitting, else they stay as hold_line() left them.
esp_err_t route_pins(bool transmit)
{
  const int tx = transmit ? static_cast<int>(kBus.tx) : UART_PIN_NO_CHANGE;
  const int de = transmit && kHasDe ? static_cast<int>(kBus.de) : UART_PIN_NO_CHANGE;
  return uart_set_pin(kPort, tx, static_cast<int>(kBus.rx), de, UART_PIN_NO_CHANGE);
}

// Mode, receive threshold and time-out, then (transmitting with a DE line) the pad hold released: the pin is the RTS
// line now, low while not sending, so the release makes no edge.
esp_err_t configure(bool transmit, const char *&step)
{
  step = "uart_set_mode";
  esp_err_t err = uart_set_mode(kPort, UART_MODE_RS485_HALF_DUPLEX);
  if (err == ESP_OK)
  {
    step = "uart_set_rx_full_threshold";
    err = uart_set_rx_full_threshold(kPort, cfg::kTfbusRxFullThreshold);
  }
  if (err == ESP_OK)
  {
    step = "uart_set_rx_timeout";
    err = uart_set_rx_timeout(kPort, cfg::kTfbusRxTimeoutSymbols);
  }
  if (err == ESP_OK && transmit && kHasDe)
  {
    step = "gpio_hold_dis";
    err = gpio_hold_dis(static_cast<gpio_num_t>(kBus.de));
  }
  return err;
}

} // namespace

// Install, parameters, pins, mode and receive set-up; each step checked, the driver removed again on a failure.
esp_err_t uart_open(uint32_t baud, bool transmit, QueueHandle_t &events, const char *&step)
{
  step = "uart_driver_install";
  esp_err_t err = uart_driver_install(kPort, cfg::kTfbusUartRxBytes, 0, cfg::kTfbusUartEvents, &events, 0);
  if (err != ESP_OK)
  {
    return err;
  }
  const uart_config_t c = line_config(baud);
  step = "uart_param_config";
  err = uart_param_config(kPort, &c);
  if (err == ESP_OK)
  {
    step = "uart_set_pin";
    err = route_pins(transmit);
  }
  if (err == ESP_OK)
  {
    err = configure(transmit, step);
  }
  if (err != ESP_OK)
  {
    // The failed step is the error to report; a failing delete leaves the port unusable just the same.
    (void)uart_driver_delete(kPort);
    events = nullptr;
  }
  return err;
}

// Buffered bytes, at most `cap`, without waiting.
std::size_t uart_read(uint8_t *buf, std::size_t cap)
{
  const int n = uart_read_bytes(kPort, buf, static_cast<uint32_t>(cap), 0);
  return n > 0 ? static_cast<std::size_t>(n) : 0;
}

// uart_get_buffered_data_len; an error counts as nothing waiting.
std::size_t uart_buffered()
{
  std::size_t n = 0;
  return uart_get_buffered_data_len(kPort, &n) == ESP_OK ? n : 0;
}

// Drops the driver's receive ring (and the hardware FIFO).  Returns false when the driver refused; the first failure of
// an episode is logged with its cause, the recovery too (Z-933, U-09).  tfbus task only.
bool uart_flush_input()
{
  static bool s_flush_failed = false;
  const esp_err_t err = ::uart_flush_input(kPort);
  if (err != ESP_OK && !s_flush_failed)
  {
    LOGW(kTag, "uart_flush_input: %s", esp_err_to_name(err));
  }
  else if (err == ESP_OK && s_flush_failed)
  {
    LOGI(kTag, "uart_flush_input works again");
  }
  s_flush_failed = err != ESP_OK;
  return err == ESP_OK;
}

// Copies the bytes into the TX FIFO (no TX ring: the call returns once they are in the FIFO).
int uart_write(const uint8_t *data, std::size_t len)
{
  return uart_write_bytes(kPort, data, len);
}

// TX done with a bound.
esp_err_t uart_wait_tx_done(uint32_t wait_ms)
{
  return ::uart_wait_tx_done(kPort, pdMS_TO_TICKS(wait_ms));
}

// The pins of a transmitting UART again, then the DE hold released (as uart_open does).
esp_err_t uart_restore_transmit()
{
  esp_err_t err = route_pins(true);
  if (err == ESP_OK && kHasDe)
  {
    err = gpio_hold_dis(static_cast<gpio_num_t>(kBus.de));
  }
  return err;
}

// DE low and held, TX a plain GPIO: the receive-only state of start-up.
esp_err_t uart_force_receive()
{
  return diag::tfbus_rx::hold_receive(diag::tfbus_rx::Pins{kBus.uart, kBus.rx, kBus.de, kBus.tx});
}

} // namespace tfbus::internal
