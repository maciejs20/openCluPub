// SmartPanel pages (tfbus_smartpanel.h; SMART_PANEL_FM_4 7.0.6 `page.c`, `button.c`, `led.c` page accessors): the
// page display state machine `page_set_state` 0xb410, page stepping (`page_step` 0xb356, `page_change_by_cmd`
// 0x812c, `page_set_nr` 0xb5d2), the PANEL_PAGE configuration (`page_set_obj` 0xb6fc with the "configuration
// complete" rule), OnDraw (`page_cmd_draw` 0xb696, `page_on_display_power` 0xb2fc) and the quarter accessors that map
// a quarter of the shown page to its button.
#include "tfbus_smartpanel.h"

namespace tfbus::smartpanel
{

namespace
{

// Page events of block B (`page_report_event` 0x821a).
constexpr uint8_t kEventShown = 1;
constexpr uint8_t kEventDraw = 2;
// Page fields of 0x31 sub 0x12 (`page_set_obj`).
constexpr uint8_t kFieldType = 0;
constexpr uint8_t kFieldName = 1;
constexpr uint8_t kFieldObjectId = 3;
constexpr uint8_t kFieldObjectName = 4;
constexpr uint8_t kFieldDlGroup = 5;
constexpr uint8_t kFieldIcon = 6;
// Byte read for the page type while no page is shown: `page_set_obj` and the other raw readers index the page table
// with page 0, i.e. 0x8a bytes below it: 0x200002ee, byte 3 of IconA of button 14.
constexpr uint8_t kBelowTableButton = 13;
constexpr uint8_t kBelowTableByte = 3;

// Button of a quarter for the mode/value/LED readers: 0 when the shown page is no buttons or FreeDraw page or the
// object has no button 1..16.
uint8_t mapped_button(uint8_t page_type, uint8_t id) noexcept
{
  if (page_type != detail::kPageButtons && page_type != detail::kPageFreeDraw)
  {
    return 0;
  }
  return id >= 1 && id <= detail::kButtons ? id : 0;
}

}  // namespace

// Page type as the module reads it from the table for page `nr` (1..4); page 0 reads the byte below the table.
uint8_t Model::page_type_raw(uint8_t nr) const noexcept
{
  if (nr == 0)
  {
    return static_cast<uint8_t>(buttons_[kBelowTableButton].icon_a[kBelowTableByte]);
  }
  return pages_[(nr - 1) % detail::kPages].type;
}

// `page_cur_type` 0xb3d6: type of the shown page, 0 when none.
uint8_t Model::cur_type() const noexcept
{
  return page_nr_ == 0 ? 0 : page_type_raw(page_nr_);
}

// Type of page 1..4 (0 for another number).
uint8_t Model::page_type(uint8_t page) const noexcept
{
  return page >= 1 && page <= detail::kPages ? pages_[page - 1].type : 0;
}

// `page_quarter_button` 0x7240: button of quarter q (1..4) on the shown page; q itself while no page is shown.
uint8_t Model::quarter_button(uint8_t q) const noexcept
{
  if (page_nr_ == 0 || q == 0 || q > detail::kQuarters)
  {
    return q;
  }
  return pages_[page_nr_ - 1].obj[q - 1].id;
}

// `page_quarter_is_button` 0x7348: quarter q holds button b (page 0: quarter q is button q; the page-0 table read
// below the page table is never a buttons or FreeDraw type for the CLU's printable icon names, so it is false).
bool Model::quarter_is_button(uint8_t q, uint8_t b) const noexcept
{
  if (q == 0 || q > detail::kQuarters)
  {
    return false;
  }
  if (page_nr_ == 0)
  {
    return q == b;
  }
  const uint8_t t = page_type_raw(page_nr_);
  if (t != detail::kPageButtons && t != detail::kPageFreeDraw)
  {
    return false;
  }
  return pages_[page_nr_ - 1].obj[q - 1].id == b;
}

// `page_quarter_value` 0x7390 (reads the mode byte +0x25): page 0 -> button q, else the mapped button, default 2.
uint8_t Model::quarter_mode(uint8_t q) const noexcept
{
  if (q == 0 || q > detail::kQuarters)
  {
    return 2;
  }
  if (page_nr_ == 0)
  {
    return buttons_[q - 1].mode;
  }
  const uint8_t b = mapped_button(page_type_raw(page_nr_), pages_[page_nr_ - 1].obj[q - 1].id);
  return b == 0 ? 2 : buttons_[b - 1].mode;
}

// `page_quarter_mode` 0x73f8 (reads the value byte +0x24): as quarter_mode, default 2.  The module does not bound the
// id here; ids above 16 (never sent by the CLU) give the default.
uint8_t Model::quarter_value(uint8_t q) const noexcept
{
  if (q == 0 || q > detail::kQuarters)
  {
    return 2;
  }
  if (page_nr_ == 0)
  {
    return buttons_[q - 1].value;
  }
  const uint8_t b = mapped_button(page_type_raw(page_nr_), pages_[page_nr_ - 1].obj[q - 1].id);
  return b == 0 ? 2 : buttons_[b - 1].value;
}

// `page_quarter_led` 0x72be: the stored LED code of the button of quarter q, default 0.
uint8_t Model::quarter_led(uint8_t q) const noexcept
{
  if (q == 0 || q > detail::kQuarters)
  {
    return 0;
  }
  if (page_nr_ == 0)
  {
    return buttons_[q - 1].led_code;
  }
  const uint8_t b = mapped_button(page_type_raw(page_nr_), pages_[page_nr_ - 1].obj[q - 1].id);
  return b == 0 ? 0 : buttons_[b - 1].led_code;
}

// `page_set_state` 0xb410: events 0 leave, 1 enter, 2 hint, 3 drawing, 5 FreeDraw time-out, 6 show, 7 content;
// nothing while the page lock is set (boot, until the configuration wait ended).
void Model::page_set_state(uint8_t ev, uint32_t now_ms) noexcept
{
  if (page_lock_)
  {
    return;
  }
  switch (ev)
  {
  case 0:
    page_leave(now_ms);
    return;
  case 1:
    page_state_ = detail::kStateLeft;
    if (cur_type() == detail::kPageThermostat)
    {
      therm_activate(1, now_ms);
    }
    return;
  case 2:
    page_state_ = detail::kStateHint;
    redraw_ = true;
    ui_timer_.start_ms(now_ms, detail::kHintMs);
    return;
  case 3:
    fdraw_timer_.start_ms(now_ms, detail::kFreeDrawWindowMs);
    page_state_ = detail::kStateDrawing;
    return;
  case 5:
    fdraw_timer_.stop();
    page_state_ = detail::kStateTimeout;
    redraw_ = true;
    return;
  case 6:
    page_show(now_ms);
    return;
  case 7:
    page_state_ = detail::kStateContent;
    fdraw_timer_.stop();
    redraw_ = true;
    return;
  default:
    return;
  }
}

// Event 0: the thermostat page stops; on a shown buttons page (or a FreeDraw page after its content) every held
// momentary key is released and reported as 0; the FreeDraw window stops; state 0, DL off.
void Model::page_leave(uint32_t now_ms) noexcept
{
  const uint8_t t = cur_type();
  if (t == detail::kPageThermostat)
  {
    therm_activate(0, now_ms);
  }
  else if ((t == detail::kPageButtons && page_state_ == detail::kStateShown) ||
           (t == detail::kPageFreeDraw && page_state_ == detail::kStateContent))
  {
    for (uint8_t q = 1; q <= detail::kQuarters; ++q)
    {
      if (quarter_mode(q) == 0 && quarter_value(q) == 1)
      {
        const uint8_t b = quarter_button(q);
        if (b >= 1 && b <= detail::kButtons)
        {
          buttons_[b - 1].value = 0;
        }
        queue_button_state(b, 0);
      }
    }
  }
  if (cur_type() == detail::kPageFreeDraw)
  {
    fdraw_timer_.stop();
  }
  page_state_ = detail::kStateLeft;
  dl_armed_ = 0;
}

// Event 6 per page type: no page (the "previous page" event once), thermostat (page event, keys cleared, page
// activated), FreeDraw (OnDraw event, frame buffer cleared, 2000 ms window), buttons (page event, DL armed with the
// objects' groups); a page type above 3 does nothing.
void Model::page_show(uint32_t now_ms) noexcept
{
  const uint8_t t = cur_type();
  if (t == detail::kPageInactive)
  {
    if (prev_page_ != 0)
    {
      queue_page_event(0, prev_page_, kEventShown);
      prev_page_ = 0;
    }
    page_state_ = detail::kStateShown;
  }
  else if (t == detail::kPageThermostat)
  {
    if (page_state_ != detail::kStateShown)
    {
      page_state_ = detail::kStateShown;
      queue_page_event(page_nr_, prev_page_, kEventShown);
    }
    refresh_quarters(false);
    therm_activate(2, now_ms);
    return;
  }
  else if (t == detail::kPageFreeDraw)
  {
    if (page_state_ != detail::kStateFreeDraw)
    {
      page_state_ = detail::kStateFreeDraw;
      queue_page_event(page_nr_, prev_page_, kEventDraw);
      draw_clear();
    }
    fdraw_timer_.start_ms(now_ms, detail::kFreeDrawWindowMs);
    refresh_quarters(false);
    return;
  }
  else if (t > detail::kPageFreeDraw)
  {
    return;
  }
  else if (page_state_ != detail::kStateShown)
  {
    page_state_ = detail::kStateShown;
    queue_page_event(page_nr_, prev_page_, kEventShown);
    dl_armed_ = 1;
    for (uint8_t q = 0; q < detail::kQuarters; ++q)
    {
      dl_[q].group = pages_[page_nr_ - 1].obj[q].dl_group;
    }
  }
  refresh_quarters(false);
  redraw_ = true;
}

// `page_step` 0xb356: the next (prev) page with a type != 0 other than the shown one becomes shown (leave, number,
// enter); when the shown page itself is inactive and no other is active, page 0 is shown.  Returns true on a change.
bool Model::page_step(bool next, uint32_t now_ms) noexcept
{
  const uint8_t start = page_nr_;
  if (start == 0)
  {
    return false;
  }
  prev_page_ = start;
  uint8_t b = start;
  do
  {
    if (page_type_raw(b) != 0 && b != start)
    {
      page_set_state(0, now_ms);
      page_nr_ = b;
      page_set_state(1, now_ms);
      return true;
    }
    b = next ? static_cast<uint8_t>(b >= detail::kPages ? 1 : b + 1)
             : static_cast<uint8_t>(b <= 1 ? detail::kPages : b - 1);
  } while (b != start);
  if (page_type_raw(b) != 0)
  {
    return false;
  }
  page_set_state(0, now_ms);
  page_nr_ = 0;
  page_set_state(6, now_ms);
  return true;
}

// `page_change_by_cmd` 0x812c: a page step, then the page at once (PageDisplayMode 0, or 2 without gesture display)
// or its hint first; returns false only when the gesture stays shown (GestureDisplayMode 1 with PageDisplayMode 2).
bool Model::page_change_by_cmd(bool next, uint32_t now_ms) noexcept
{
  if (page_step(next, now_ms) && page_nr_ != 0)
  {
    const uint8_t gdm = cfg_.gesture_display_mode;
    const uint8_t pdm = cfg_.page_display_mode;
    if (pdm == 0 || (gdm == 0 && pdm == 2))
    {
      page_set_state(6, now_ms);
    }
    else
    {
      page_set_state(2, now_ms);
      if (gdm == 1 && pdm == 2)
      {
        return false;
      }
    }
  }
  return true;
}

// `page_set_nr` 0xb5d2 (0x31 sub 0x10): page 1..4 other than the shown one with a type != 0; a page still of type 4
// is remembered for the configuration end; before the configuration is complete (or during the boot lock) only the
// number changes, else the page is left, entered and shown (or hinted).
void Model::page_set_nr(uint8_t nr, uint32_t now_ms) noexcept
{
  if (page_nr_ == nr || nr == 0 || nr > detail::kPages)
  {
    return;
  }
  const uint8_t t = page_type_raw(nr);
  if (t == detail::kPageInactive)
  {
    return;
  }
  if (t == detail::kPageUnset)
  {
    pending_page_ = nr;
    return;
  }
  prev_page_ = page_nr_;
  if (!cfg_received_ || page_lock_)
  {
    page_nr_ = nr;
    return;
  }
  page_set_state(0, now_ms);
  page_nr_ = nr;
  page_set_state(1, now_ms);
  page_set_state(cfg_.page_display_mode == 0 ? 6 : 2, now_ms);
}

// `page_set_obj` 0xb6fc (0x31 sub 0x12 and 0x1A): page 1..4, field, object 1..4, data; afterwards a configured shown
// page is shown again.
void Model::page_set_obj(uint8_t page, uint8_t field, uint8_t obj, const uint8_t *data, uint32_t now_ms) noexcept
{
  if (page == 0 || page > detail::kPages)
  {
    return;
  }
  const bool obj_ok = obj >= 1 && obj <= detail::kObjects;
  if (field >= kFieldObjectId && field <= kFieldIcon && !obj_ok)
  {
    return;
  }
  if (field == kFieldType)
  {
    page_set_type(page, data[0], now_ms);
  }
  else if (field == kFieldName)
  {
    set_string(pages_[page - 1].name.data(), data, detail::kLabelCopy, now_ms);
  }
  else if (obj_ok)
  {
    page_set_object_field(pages_[page - 1].obj[obj - 1], field, data, now_ms);
  }
  if (cfg_received_ && !page_lock_ && page_nr_ == page)
  {
    page_set_state(6, now_ms);
  }
}

// Object fields 3 (button id), 4 (name, 15 characters), 5 (DL group LE16), 6 (custom icon, 9); other fields store
// nothing.
void Model::page_set_object_field(detail::PageObject &o, uint8_t field, const uint8_t *data, uint32_t now_ms) noexcept
{
  switch (field)
  {
  case kFieldObjectId:
    o.id = data[0];
    return;
  case kFieldObjectName:
    set_string(o.name.data(), data, detail::kLabelCopy, now_ms);
    return;
  case kFieldDlGroup:
    o.dl_group = static_cast<uint16_t>(data[0] | (data[1] << 8));
    return;
  case kFieldIcon:
    set_string(o.icon.data(), data, detail::kIconCopy, now_ms);
    return;
  default:
    return;
  }
}

// Field 0 (PageType): stored unless it switches the shown configured page off, which leaves it and steps back.  The
// first time no page is of type 4 the configuration counts as received and the shown page is chosen.
void Model::page_set_type(uint8_t page, uint8_t type, uint32_t now_ms) noexcept
{
  detail::Page &pg = pages_[page - 1];
  if (pg.type != detail::kPageInactive && pg.type != detail::kPageUnset && type == 0 && page_nr_ == page)
  {
    page_set_state(0, now_ms);
    pg.type = type;
    page_change_by_cmd(false, now_ms);
    return;
  }
  pg.type = type;
  if (!cfg_received_)
  {
    page_select_first();
  }
  if (page_nr_ == 0 && pg.type != 0)
  {
    page_set_state(0, now_ms);
    page_nr_ = page;
  }
}

// The configuration-complete rule of `page_set_obj`: received when no page has type 4; then, when some page is
// active, the remembered 0x10 page (if any) and the first active page from there (wrapping 4 -> 1).
void Model::page_select_first() noexcept
{
  cfg_received_ = true;
  bool any = false;
  for (const detail::Page &p : pages_)
  {
    if (p.type == detail::kPageUnset)
    {
      cfg_received_ = false;
    }
    any = any || p.type != 0;
  }
  if (!cfg_received_ || !any)
  {
    return;
  }
  if (pending_page_ != 0)
  {
    page_nr_ = pending_page_;
  }
  while (page_type_raw(page_nr_) == 0)
  {
    page_nr_ = static_cast<uint8_t>(page_nr_ + 1 > detail::kPages ? 1 : page_nr_ + 1);
  }
}

// `page_cmd_draw` 0xb696 (0x31 sub 0x19): on a FreeDraw page the OnDraw event now, or when the display wakes.
void Model::page_cmd_draw() noexcept
{
  if (page_type_raw(page_nr_) != detail::kPageFreeDraw)
  {
    return;
  }
  if (display_off_)
  {
    draw_pending_ = true;
    return;
  }
  draw_pending_ = false;
  queue_page_event(page_nr_, page_nr_, kEventDraw);
}

// `page_fdraw_reshow` 0xb6ce: a FreeDraw page is shown again when the link is lost.
void Model::page_fdraw_reshow(bool lost, uint32_t now_ms) noexcept
{
  if (page_type_raw(page_nr_) == detail::kPageFreeDraw && lost)
  {
    page_set_state(6, now_ms);
  }
}

// `page_on_display_power` 0xb2fc: a deferred OnDraw is sent at the wake.  Its thermostat part (`therm_poll_ctl`:
// poll stop at off, poll at once at the wake) is the display flag the thermostat glue passes to therm_page_tick.
void Model::page_on_display_power(bool off, uint32_t) noexcept
{
  if (page_type_raw(page_nr_) == detail::kPageFreeDraw && !off && draw_pending_)
  {
    draw_pending_ = false;
    queue_page_event(page_nr_, page_nr_, kEventDraw);
  }
}

}  // namespace tfbus::smartpanel
