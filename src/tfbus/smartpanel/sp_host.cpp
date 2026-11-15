// Host of the SmartPanel module model (sp_host.h): the model object in PSRAM.
#include "tfbus/smartpanel/sp_host.h"

#include <cstring>
#include <new>

#include "core/log.h"
#include "core/psram.h"
#include "tfbus_smartpanel.h"
#include "tfbus_snapshot.h"

namespace tfbus::sp_host
{

namespace
{

constexpr const char *kTag = "tfbus";
static_assert(kCopyBytes == smartpanel::kFlashCopySize, "sp_host: flash copy size differs from the model's");

// The model (PSRAM, created once, never freed); written by create() before the task starts, then used only by it.
smartpanel::Model *s_model = nullptr;
// The FlashCopy behind the model in the same block: the stored copy for the constructor, then the scratch of
// take_flash_copy() (not on the 4 KB tfbus stack).
smartpanel::FlashCopy *s_copy = nullptr;

} // namespace

// One PSRAM block with the model built in place; the stored copy goes through a FlashCopy behind the model in the
// same block (the constructor copies it), so no 452 B lie on the setup() stack.
link::TypeModel *create(const uint8_t *stored, uint32_t now_ms)
{
  if (s_model != nullptr)
  {
    return s_model;
  }
  void *mem = psram::allocate(sizeof(smartpanel::Model) + sizeof(smartpanel::FlashCopy), "tfbus model", kTag);
  if (mem == nullptr)
  {
    LOGE(kTag, "SmartPanel model alloc failed (%u B)", static_cast<unsigned>(sizeof(smartpanel::Model)));
    return nullptr;
  }
  s_copy = new (static_cast<uint8_t *>(mem) + sizeof(smartpanel::Model)) smartpanel::FlashCopy;
  if (stored != nullptr)
  {
    std::memcpy(s_copy->bytes.data(), stored, kCopyBytes);
  }
  s_model = new (mem) smartpanel::Model(stored != nullptr ? s_copy : nullptr, now_ms);
  return s_model;
}

// The model's new image through the scratch copy.
bool take_flash_copy(uint8_t *out)
{
  if (s_model == nullptr || !s_model->take_flash_copy(*s_copy))
  {
    return false;
  }
  std::memcpy(out, s_copy->bytes.data(), kCopyBytes);
  return true;
}

// Both values to the model.
void set_operator_values(int16_t temp_tenths, uint16_t light_tenths)
{
  if (s_model == nullptr)
  {
    return;
  }
  s_model->set_operator_temperature(temp_tenths);
  s_model->set_operator_light(light_tenths);
}

// Every SpStatus field from the model's read-outs and the screen's dropped inputs (the missing snapshot is set by the
// task with its clock, screen_no_snapshot()).
void fill_status(status::SpStatus &out)
{
  if (s_model == nullptr)
  {
    return;
  }
  const smartpanel::Model &m = *s_model;
  out.present = true;
  out.no_clu = m.no_clu();
  out.config_received = m.config_complete();
  out.config_wait_over = m.config_wait_over();
  out.shown_page = m.shown_page();
  static_assert(sizeof out.page_types == smartpanel::detail::kPages, "sp_host: one type per page");
  for (uint8_t p = 0; p < smartpanel::detail::kPages; ++p)
  {
    out.page_types[p] = m.page_type(static_cast<uint8_t>(p + 1));
  }
  const smartpanel::PendingBlocks pend = m.pending();
  out.pending_a = pend.a;
  out.pending_b = pend.b;
  out.pending_c = pend.c;
  out.output_mask = m.output_mask();
  out.main_loop_blocked = m.main_loop_blocked();
  out.input_dropped = screen_input_dropped();
}

// The model for the hand-off of the same task.
smartpanel::Model *model()
{
  return s_model;
}

} // namespace tfbus::sp_host
