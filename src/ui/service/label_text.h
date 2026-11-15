#pragma once

// Change-only label text of the service screens (CLAUDE.md §8: set_text() only on change; Z-933).
// ui task only (LVGL).

#include <cstring>

#include <lvgl.h>

namespace ui::service
{

// Sets the text of `label` only when it differs, so the label is not redrawn on every refresh.  ui task only.
inline void set_text_if_changed(lv_obj_t *label, const char *text)
{
  if (std::strcmp(lv_label_get_text(label), text) != 0)
  {
    lv_label_set_text(label, text);
  }
}

} // namespace ui::service
