#pragma once

// Internal interface of src/tfbus/ (not part of the module API, tfbus.h): the UART access of the tfbus task
// (uart.cpp), the task start (task.cpp) and the start parameters taken from the settings by tfbus.cpp.
//
// Threads: every uart_* function only from the tfbus task, which installed the driver (the only writer and reader
// of the TF-Bus UART); task_start() once from setup().

#include <driver/uart.h>
#include <esp_err.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <cstddef>
#include <cstdint>

#include "bsp/board.h"
#include "settings_model.h"
#include "tfbus_snapshot.h"

namespace tfbus::internal
{

// The module models this image compiled (scripts/build/features.py: "tfbus_smartpanel" needs tfbus_slave and the
// board's kTfbus.module_types.smartpanel; the IO8 and MINI models come with stages 2 and 3).  The configured type
// transmits only when its model is here (status::transmits); every other type only listens: the transmit guard
// refuses every frame and the UART gets neither the TX nor the DE line (the DE pad stays held low, R-L6).
inline constexpr settings::TfbusChoices kModels{
    .io_din8 = false, .din_mini = false, .smartpanel = board::kSpec.tfbus.module_types.smartpanel};

// What the task takes from the settings at start (a change restarts the panel).
struct Params
{
  settings::TfbusModule module = settings::TfbusModule::SmartPanel;
  uint32_t serial = 0;
  uint32_t baud = 0;
  // SmartPanel sensor values (tfbus_temp_c 0.1 degC, tfbus_light 0.1 %, A-116); later changes come live
  // (take_sensor_change()).
  int16_t temp_c = 0;
  uint16_t light = 0;
};

// Installs the TF-Bus UART on the calling core: driver with an event queue, 8N1 at `baud`, the RS-485 half-duplex
// mode without collision detection, the receive threshold and time-out of app_config.h.  With `transmit` the TX and
// DE (RTS) lines are routed to the UART and the DE pad hold is released; without it only RX is routed and DE stays
// held low.  ESP_OK, or the first failed call with its name in `step` (the driver is removed again).
esp_err_t uart_open(uint32_t baud, bool transmit, QueueHandle_t &events, const char *&step);

// Reads up to `cap` buffered bytes without waiting; returns the count (0 when none or on an error).
std::size_t uart_read(uint8_t *buf, std::size_t cap);

// Bytes waiting in the driver's receive ring (0 on an error).
std::size_t uart_buffered();

// Drops the buffered input (line error, overflow, own echo after a transmission); false when the driver refused
// (logged once per episode).
bool uart_flush_input();

// Writes `len` bytes into the transmit FIFO; returns the number taken (negative on an error).
int uart_write(const uint8_t *data, std::size_t len);

// Waits up to `wait_ms` for the transmission to end; ESP_OK or ESP_ERR_TIMEOUT.
esp_err_t uart_wait_tx_done(uint32_t wait_ms);

// Transmit guard trip: DE driven low and held, TX back to a plain GPIO (diag::tfbus_rx::hold_receive), so nothing
// reaches the bus any more.  ESP_OK or the first failed call.
esp_err_t uart_force_receive();

// Routes the TX and DE lines to the UART again after a cleared guard trip (transmitting images only) and releases the
// DE pad hold.  ESP_OK or the first failed call.
esp_err_t uart_restore_transmit();

// Publishes a snapshot into the double buffer (status.cpp); only the tfbus task calls it.
void publish(const status::Snapshot &s);

// True once after reset_guard() posted a request (status.cpp); the tfbus task clears the trip then.
bool take_guard_reset();

// UART state of the last published snapshot (status.cpp).  Any task.
status::UartState uart_state();

// Records why the module never published a snapshot (status.cpp, Z-864, audit A6-02); the first cause recorded wins.
// tfbus::start() (setup) and the tfbus task.
void note_start_error(status::StartError e);

// Wakes the tfbus task out of its event wait (task.cpp): gives a wake semaphore that shares a queue set with the UART
// event queue but takes no slot of it (Z-839), so a posted SmartPanel touch input reaches the model at once; nothing
// before the UART is up (the input is then taken at the next wake, at the latest after cfg::kTfbusEventWaitMs).  Any
// task, never waits.
void wake_task();

// True once after the settings listener saw a change of tfbus_temp_c / tfbus_light (tfbus.cpp); the tfbus task then
// reads the settings and passes the values to the model.
bool take_sensor_change();

// Starts the tfbus task with `params` (cfg::kTaskTfbus: core 1, internal stack).  False when the task or its state
// could not be created.
bool task_start(const Params &params);

} // namespace tfbus::internal
