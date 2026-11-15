// ESP-IDF UART calls of the RS485 transport (see rs485_uart.h).  No logging here: the caller logs a failure once
// with esp_err_to_name.

#include "plugins/rs485/rs485_uart.h"

#include <driver/gpio.h>
#include <driver/uart.h>

#include "app/app_config.h"

namespace plugins::rs485::uart
{
namespace
{

// Leaves the DE pin of a removed bus as an input with the pull-down (Z-863 A4-09): gpio_reset_pin() enables the
// pull-up, which would keep an active-high transceiver driving the line while the bus is off or in driver error.
esp_err_t release_de(int gpio)
{
  esp_err_t err = gpio_reset_pin(static_cast<gpio_num_t>(gpio));
  if (err == ESP_OK)
  {
    err = gpio_set_pull_mode(static_cast<gpio_num_t>(gpio), GPIO_PULLDOWN_ONLY);
  }
  return err;
}

// UART parity of the OM index.
uart_parity_t parity_of(modbus_rtu::Parity p)
{
  switch (p)
  {
  case modbus_rtu::Parity::Odd: return UART_PARITY_ODD;
  case modbus_rtu::Parity::Even: return UART_PARITY_EVEN;
  case modbus_rtu::Parity::None: break;
  }
  return UART_PARITY_DISABLE;
}

// UART stop bits of the OM index.
uart_stop_bits_t stop_of(modbus_rtu::StopBits s)
{
  switch (s)
  {
  case modbus_rtu::StopBits::OneHalf: return UART_STOP_BITS_1_5;
  case modbus_rtu::StopBits::Two: return UART_STOP_BITS_2;
  case modbus_rtu::StopBits::One: break;
  }
  return UART_STOP_BITS_1;
}

// Pin number for uart_set_pin: the GPIO or UART_PIN_NO_CHANGE.
int pin_or_none(int gpio)
{
  return gpio >= 0 ? gpio : UART_PIN_NO_CHANGE;
}

} // namespace

// Install, parameters, pins, mode, then the pad hold of the DE pin released; each step's result checked, the driver
// removed again on a failure.
esp_err_t install(const Pins &p, const modbus_rtu::SerialParams &serial, const char *&step)
{
  const uart_port_t port = static_cast<uart_port_t>(p.port);
  step = "uart_driver_install";
  esp_err_t err = uart_driver_install(port, cfg::kRs485RxRingBytes, cfg::kRs485TxRingBytes, 0, nullptr, 0);
  if (err != ESP_OK)
  {
    return err;
  }
  uart_config_t c = {};
  c.baud_rate = static_cast<int>(serial.baud);
  c.data_bits = UART_DATA_8_BITS;
  c.parity = parity_of(serial.parity);
  c.stop_bits = stop_of(serial.stop);
  c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  c.source_clk = UART_SCLK_DEFAULT;
  step = "uart_param_config";
  err = uart_param_config(port, &c);
  if (err == ESP_OK)
  {
    step = "uart_set_pin";
    // DE goes on the RTS line: the RS485 half-duplex mode drives RTS high while sending.
    err = uart_set_pin(port, pin_or_none(p.tx), pin_or_none(p.rx), pin_or_none(p.de), UART_PIN_NO_CHANGE);
  }
  if (err == ESP_OK)
  {
    step = "uart_set_mode";
    err = uart_set_mode(port, UART_MODE_RS485_HALF_DUPLEX);
  }
  if (err == ESP_OK && p.de >= 0)
  {
    // The former TF-Bus sniff test firmware (up to 0.14.x) held the board DE pad low through restarts (gpio_hold_en,
    // kept until power-on); after an update from it the hold would keep the driver off.  Released
    // only now that the pin is the RTS line, which is low while not sending, so the release makes no edge.  A pin
    // without a hold is unchanged.
    step = "gpio_hold_dis";
    err = gpio_hold_dis(static_cast<gpio_num_t>(p.de));
  }
  if (err != ESP_OK)
  {
    // The failed step is the error to report; a failing delete leaves the port unusable just the same.
    (void)uart_driver_delete(port);
  }
  return err;
}

// The pins are reset even when the delete failed: the bus is left either way; DE is held low by its pull-down.
esp_err_t remove(const Pins &p, bool own_pins)
{
  esp_err_t err = uart_driver_delete(static_cast<uart_port_t>(p.port));
  if (!own_pins)
  {
    return err;
  }
  for (const int gpio : {p.tx, p.rx})
  {
    if (gpio >= 0)
    {
      const esp_err_t e = gpio_reset_pin(static_cast<gpio_num_t>(gpio));
      err = err == ESP_OK ? e : err;
    }
  }
  if (p.de >= 0)
  {
    const esp_err_t e = release_de(p.de);
    err = err == ESP_OK ? e : err;
  }
  return err;
}

// Only the changed fields: a baud rate change recomputes the divider, the others are register writes.
esp_err_t apply_serial(int port, uint8_t changes, const modbus_rtu::SerialParams &serial)
{
  const uart_port_t u = static_cast<uart_port_t>(port);
  esp_err_t err = ESP_OK;
  if ((changes & modbus_rtu::kSetBaud) != 0)
  {
    err = uart_set_baudrate(u, serial.baud);
  }
  if (err == ESP_OK && (changes & modbus_rtu::kSetParity) != 0)
  {
    err = uart_set_parity(u, parity_of(serial.parity));
  }
  if (err == ESP_OK && (changes & modbus_rtu::kSetStop) != 0)
  {
    err = uart_set_stop_bits(u, stop_of(serial.stop));
  }
  return err;
}

// uart_write_bytes copies into the ring and returns at once while the ring has room (it holds four frames).
esp_err_t write(int port, const uint8_t *frame, std::size_t n)
{
  const uart_port_t u = static_cast<uart_port_t>(port);
  const esp_err_t err = uart_flush_input(u);
  if (err != ESP_OK)
  {
    return err;
  }
  const int sent = uart_write_bytes(u, frame, n);
  return sent == static_cast<int>(n) ? ESP_OK : ESP_FAIL;
}

// Zero wait.
esp_err_t tx_done(int port)
{
  return uart_wait_tx_done(static_cast<uart_port_t>(port), 0);
}

// Buffered length first, then a zero-wait read of at most `cap`.
esp_err_t read(int port, uint8_t *buf, std::size_t cap, std::size_t &got)
{
  got = 0;
  const uart_port_t u = static_cast<uart_port_t>(port);
  size_t avail = 0;
  const esp_err_t err = uart_get_buffered_data_len(u, &avail);
  if (err != ESP_OK || avail == 0)
  {
    return err;
  }
  const int n = uart_read_bytes(u, buf, static_cast<uint32_t>(avail < cap ? avail : cap), 0);
  if (n < 0)
  {
    return ESP_FAIL;
  }
  got = static_cast<std::size_t>(n);
  return ESP_OK;
}

} // namespace plugins::rs485::uart
