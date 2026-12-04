// The type-model hooks of the tfbus task (internal.h): what the task does for the SmartPanel model
// (src/tfbus/smartpanel/) and the IO_MODULE_DIN_8 model (src/tfbus/io8/) besides the owner rules, each under
// `if constexpr` on the models the image compiled (internal::kModels, G3), so task.cpp stays type-neutral.
//
// Threads: create_model() from tfbus::start() in setup(), before the task runs; every other function only from the
// tfbus task.
#include "tfbus/internal.h"

#include <esp_timer.h>

#include "core/uptime.h"
#include "tfbus/io8/io8_host.h"
#include "tfbus/smartpanel/sp_host.h"
#include "tfbus/store/copy_store.h"
#include "tfbus_owner.h"

namespace tfbus::internal
{

namespace
{

// Milliseconds of the monotonic clock, as the task reads time (task.cpp now_ms()).
uint32_t clock_ms()
{
  return static_cast<uint32_t>(esp_timer_get_time() / uptime::kUsPerMs);
}

// The stored copy of `bytes` under `key` read into the store's slot; nullptr when none (or without memory).
const uint8_t *read_stored(std::size_t bytes, const char *key)
{
  if (store::init(bytes, key) && store::read() == status::CopyRead::Stored)
  {
    return store::slot_bytes();
  }
  return nullptr;
}

} // namespace

// The SmartPanel model with its flash copy (A-118) or the IO8 model with its groups (A-132), each read from NVS once.
link::TypeModel *create_model(const Params &params, bool transmit, bool &no_memory)
{
  no_memory = false;
  link::TypeModel *m = nullptr;
  if constexpr (kModels.smartpanel)
  {
    if (transmit && params.module == settings::TfbusModule::SmartPanel)
    {
      m = sp_host::create(read_stored(sp_host::kCopyBytes, store::kCopyKey), clock_ms());
      no_memory = m == nullptr;
      sp_host::set_operator_values(params.temp_c, params.light);
    }
  }
  if constexpr (kModels.io_din8)
  {
    if (transmit && params.module == settings::TfbusModule::Io8)
    {
      m = io8_host::create(read_stored(io8_host::kGroupsBytes, io8_host::kGroupsKey), clock_ms());
      no_memory = m == nullptr;
    }
  }
  return m;
}

// The SmartPanel snapshot fill and the IO8 pin sample.
uint32_t type_ms_to_next(uint32_t now)
{
  uint32_t next = UINT32_MAX;
  if constexpr (kModels.smartpanel)
  {
    next = sp_host::screen_ms_to_next(now);
  }
  if constexpr (kModels.io_din8)
  {
    const uint32_t s = io8_host::ms_to_next(now);
    next = s < next ? s : next;
  }
  return next;
}

// The SmartPanel screen's touch input and the IO8 pin sample go to the model before its poll.
void type_before_poll(uint32_t now)
{
  if constexpr (kModels.smartpanel)
  {
    sp_host::screen_input();
  }
  if constexpr (kModels.io_din8)
  {
    io8_host::sample(now);
  }
}

// The IO8 outputs to the board after the model's poll (its records were applied by the frames of this wake).
void type_after_poll(uint32_t now)
{
  if constexpr (kModels.io_din8)
  {
    io8_host::drive_outputs(now);
  }
}

// A new SmartPanel flash copy or IO8 groups block into the store's slot for the app loop; asked only while the slot
// is free, so the model keeps it due until it can be handed over.
void type_hand_over(bool has_model)
{
  uint8_t *slot = has_model ? store::slot() : nullptr;
  if (slot == nullptr)
  {
    return;
  }
  bool taken = false;
  if constexpr (kModels.smartpanel)
  {
    taken = sp_host::take_flash_copy(slot);
  }
  if constexpr (kModels.io_din8)
  {
    taken = taken || io8_host::take_groups(slot);
  }
  if (taken)
  {
    store::post();
  }
}

// The model parts of the snapshot.
void type_fill_status(status::Snapshot &s, bool has_model, uint32_t now)
{
  if constexpr (kModels.smartpanel)
  {
    if (has_model)
    {
      sp_host::fill_status(s.sp);
    }
    s.sp.screen_no_snapshot = sp_host::screen_no_snapshot(now);
  }
  if constexpr (kModels.io_din8)
  {
    if (has_model)
    {
      io8_host::fill_status(s.io8);
    }
  }
}

} // namespace tfbus::internal
