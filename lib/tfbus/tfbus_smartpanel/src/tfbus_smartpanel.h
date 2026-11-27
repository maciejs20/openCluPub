#pragma once

// SMART_PANEL_FM_4 7.0.6-2345 module model of the panel as one TF-Bus module (docs/tfbus-spec.md §4.1, §5.1): the
// link::TypeModel (tfbus_owner.h) of the SmartPanel flavor.  It holds the module's RAM state and runs its request
// handlers, its protothreads (`ui_task` 0x7464, `io_task` 0x8454, the LED blink threads 0xb014, `link_poll` 0x8a8a,
// the thermostat page through lib/smartpanel/smartpanel_page therm_page) and its flash copy (`cfg_pack_backup`
// 0x6c28), and fills smartpanel::SmartPanelSnap for the screen.
//
// Time: every method that changes state takes the time in ms of the owner's clock; the model never reads a clock.
// poll() runs every module timer; ms_to_next_poll() says when the next one is due (0: work is waiting).
//
// The stored flash copy given to the constructor plays the module's flash rows 0x1FB..0x1FE: it survives reset()
// (a reset is the module's restart, A-113) and take_flash_copy() replaces it when the module would write the rows.
//
// Not thread-safe: one owner (the tfbus task) calls every method; the link calls the Module overrides from it.

#include <array>
#include <cstddef>
#include <cstdint>

#include "smartpanel_snap.h"
#include "sp_state.h"
#include "therm_page.h"
#include "tfbus_frame.h"
#include "tfbus_module.h"
#include "tfbus_owner.h"
#include "ms_clock.h"

namespace tfbus::smartpanel
{

// Size of the module's flash copy (`cfg_save_flash` 0x6cf4: 0x1c4 bytes compared and written).
constexpr std::size_t kFlashCopySize = 452;

// The 452-byte flash copy: 16 x 11 button bytes, 4 x 68 page bytes, the two touch thresholds (layout in
// sp_flash_copy.cpp).
struct FlashCopy
{
  std::array<uint8_t, kFlashCopySize> bytes{};
};

// Gesture codes of `gest_on_event` 0x8004 (the gesture bits of block A byte 10).
enum class Gesture : uint8_t
{
  Proximity = 0x01,
  Up = 0x02,
  Down = 0x04,
  Left = 0x08,
  Right = 0x10,
};

// The last SetBeep request (0x31 sub 0x0F): stored, no sound (no buzzer, A-116).
struct BeepRequest
{
  uint16_t freq = 0;
  uint16_t duration = 0;
  uint16_t volume = 0;
  uint32_t count = 0;  // SetBeep requests since construction
};

// Pending flags of the three status blocks.
struct PendingBlocks
{
  bool a = false;
  bool b = false;
  bool c = false;
};

// The SmartPanel model.
class Model final : public link::TypeModel
{
public:
  // Power-on state after a reset at now_ms with the stored flash copy (nullptr: none stored yet).
  Model(const FlashCopy *stored, uint32_t now_ms) noexcept;

  // --- link::Module ---
  // STATUS: block C, else B, else A, else ACK (`tfb_send_status` 0x6944); force (0x0B) is not a SmartPanel code.
  bool on_status(bool force, link::Frame &reply) noexcept override;
  // No record frames on the SmartPanel.
  link::RecordResult on_record(const link::Record &) noexcept override { return link::RecordResult::Unknown; }
  // 0x11, 0x12, 0x16, 0x17, 0x18, 0x30, 0x31 (`proto.c`).
  bool on_request(uint8_t code, const uint8_t *payload, uint8_t len, uint32_t now_ms,
                  link::Frame &reply) noexcept override;
  // FORCEASK is not a SmartPanel code.
  void on_forceask() noexcept override {}
  // The SmartPanel receives no F1 broadcasts.
  void on_dl_event(uint16_t, uint8_t) noexcept override {}
  // Not a 1-Wire hub.
  bool hub() const noexcept override { return false; }
  // `prox_invalidate` 0xa21c: the running proximity sample is invalid.
  void on_rx_activity() noexcept override;
  // `link_on_clu_frame` 0x89e4: contact; true (restart) when the CLU returns after NO CLU.
  bool on_contact(uint32_t now_ms) noexcept override;

  // --- Owner ---
  // Power-on state after a reset at now_ms (RESET 0x07 and the restart on the CLU's return, A-113): the module's
  // tick 0 comes detail::kBootMs later; the stored copy stays.
  void reset(uint32_t now_ms) noexcept override;
  // The module runs (its first tick passed): before it the owner feeds no byte to the link (the module is silent).
  bool running(uint32_t now_ms) const noexcept override { return ms_clock::reached(now_ms, boot_ms_); }
  // Time of the module's tick 0 (the owner starts or restarts its link with it).
  uint32_t tick_origin() const noexcept override { return boot_ms_; }
  // Runs every module thread at now_ms; DistributedLogic frames go to `dl_sink`.
  void poll(uint32_t now_ms, link::ReplySink &dl_sink) noexcept override;
  // Milliseconds from now_ms until poll() has work (0: now).
  uint32_t ms_to_next_poll(uint32_t now_ms) const noexcept override;
  // True while the cleaning loop of `io_task` keeps the module's main loop from running (no beep playing): the
  // owner then also skips the link's main-loop part (`tfb_poll`: SEEK reply, receive reset), Z-820.
  bool main_loop_blocked() const noexcept override { return main_blocked(); }

  // --- Inputs (stage 1e) ---
  // Touch key of quarter 0..3 pressed or released (one CapSense widget).
  void key(uint8_t quarter, bool pressed, uint32_t now_ms) noexcept;
  // A classified gesture or the proximity detection (`gest_on_event`; GestureMode filter of `gest_classify`).
  void gesture(Gesture g, uint32_t now_ms) noexcept;
  // A proximity measurement may start (`io_task`: 6 ms after the last, 500 ms after a touch, none while
  // cleaning); true when it started (the invalid flag is cleared at its first phase, `prox_isr`).
  bool proximity_measure_start(uint32_t now_ms) noexcept;
  // ProximityValue of the measurement started last; dropped when a frame arrived during it.
  void proximity_sample(uint16_t value, uint32_t now_ms) noexcept;
  // Some key is touched (`touch_process` result): no proximity measurement for 500 ms.
  void touch(uint32_t now_ms) noexcept;
  // Width in px of the custom icon the screen drew on the thermostat page (`g_therm_icon_w`, from the bitmap): above
  // 64 the keys are the big-icon keys (every click OnThermXModeButtonClick, no other action).
  void set_therm_icon_width(uint8_t px) noexcept { therm_icon_w_ = px; }
  // Operator sensor values that play the ADC results (A-116): temperature in 0.1 degC, light in 0.1 %.
  void set_operator_temperature(int16_t tenths) noexcept { op_temp_ = tenths; }
  void set_operator_light(uint16_t tenths) noexcept { op_light_ = tenths; }

  // --- Read-outs ---
  // Fills the snapshot of the screen (sp_snapshot.cpp lists the fields).
  void fill(::smartpanel::SmartPanelSnap &snap) const noexcept;
  // NO CLU (link lost).
  bool no_clu() const noexcept { return clu_lost_; }
  // All four page types received (`page_set_obj`, g_ui +0xce).
  bool config_complete() const noexcept { return cfg_received_; }
  // The boot screens and the configuration wait of `ui_task` are over (its main stage runs: with the configuration,
  // or with the flash copy after 11 x 1000 ms without one).
  bool config_wait_over() const noexcept { return ui_stage_ == UiStage::Main; }
  // Pending status blocks.
  PendingBlocks pending() const noexcept { return {pend_a_, pend_b_, pend_c_}; }
  // A status block (0 A, 1 B, 2 C).
  const std::array<uint8_t, detail::kBlockLen> &block(int which) const noexcept;
  // Generic output mask of 0x11 / 0x12 (I-35: stored, drives nothing).
  uint8_t output_mask() const noexcept { return out_mask_; }
  // Shown page 1..4, 0 when none.
  uint8_t shown_page() const noexcept { return page_nr_; }
  // Page display state (sp_state.h kState*).
  uint8_t page_state() const noexcept { return page_state_; }
  // Page type of page 1..4.
  uint8_t page_type(uint8_t page) const noexcept;
  // PANEL settings.
  const detail::PanelConfig &config() const noexcept { return cfg_; }
  // Button 1..16 (index 0..15).
  const detail::Button &button(uint8_t index) const noexcept { return buttons_[index % detail::kButtons]; }
  // Page 1..4 (index 0..3).
  const detail::Page &page(uint8_t index) const noexcept { return pages_[index % detail::kPages]; }
  // Gesture icon 0..3 (LEFT, RIGHT, UP, DOWN).
  const char *gesture_icon(uint8_t index) const noexcept { return gest_icons_[index % 4].data(); }
  // Touch key and LED of quarter 0..3.
  const detail::TouchKey &touch_key(uint8_t q) const noexcept { return keys_[q % detail::kQuarters]; }
  const detail::QuarterLed &led(uint8_t q) const noexcept { return leds_[q % detail::kQuarters]; }
  // Display on (not switched off by the time-out).
  bool display_on() const noexcept { return !display_off_; }
  // Status screen mode and text of 0x31 sub 0x1D.
  uint8_t status_screen() const noexcept { return net_state_; }
  const char *status_text() const noexcept { return net_text_.data(); }
  // Cleaning counter (100 ms steps left).
  uint16_t cleaning_left() const noexcept { return clean_cnt_; }
  // Last SetBeep request.
  const BeepRequest &beep() const noexcept { return beep_; }
  // Free-draw ops waiting.
  uint8_t fdraw_waiting() const noexcept { return fdraw_.count; }
  // DistributedLogic armed (1 = a buttons page is shown).
  uint8_t dl_armed() const noexcept { return dl_armed_; }
  // The thermostat page state of therm_page.
  const ::smartpanel::ThermPage &therm() const noexcept { return therm_; }
  // True and the new image when the module would write its flash rows now; the stored copy is then this image.
  bool take_flash_copy(FlashCopy &out) noexcept;
  // The stored copy (the module's flash rows).
  const FlashCopy &stored_copy() const noexcept { return flash_; }
  // Proximity sample invalid flag (`g_prox_invalid`).
  bool proximity_invalid() const noexcept { return prox_invalid_; }

private:
  // sp_model.cpp
  void power_on(uint32_t now_ms) noexcept;
  void power_on_ui(uint32_t now_ms) noexcept;
  void pass(uint32_t now_ms, link::ReplySink &dl_sink) noexcept;
  bool main_blocked() const noexcept;
  bool work_waiting(uint32_t now_ms) const noexcept;
  bool scan_changes(uint8_t q) const noexcept;
  uint32_t ui_ms_left(uint32_t now_ms) const noexcept;

  // sp_blocks.cpp
  void queue_page_event(uint8_t p1, uint8_t p2, uint8_t kind) noexcept;
  bool queue_event(uint8_t kind, uint8_t page, uint8_t obj, uint8_t feature, uint32_t value) noexcept;
  void queue_button_state(uint8_t button, uint8_t value) noexcept;
  void queue_display_event(uint8_t on) noexcept;
  void queue_gesture(uint8_t bits, bool set) noexcept;
  void queue_proximity(uint16_t value) noexcept;
  void queue_temperature(int16_t value) noexcept;
  void queue_light(int16_t value) noexcept;
  uint8_t event_block_busy() const noexcept;

  // sp_requests.cpp
  bool req_setsensitivity(const uint8_t *p) noexcept;
  void req_keyboard_mode(const uint8_t *p, uint32_t now_ms) noexcept;
  void req_testkeyboard(const uint8_t *p) noexcept;
  void req_icon_text(const uint8_t *p, uint32_t now_ms) noexcept;
  void set_string(char *dst, const uint8_t *src, std::size_t n, uint32_t now_ms) noexcept;

  // sp_panel_cmd.cpp
  bool panel_cmd(const uint8_t *p, uint32_t now_ms) noexcept;
  bool panel_cmd_setting(const uint8_t *p, uint32_t now_ms) noexcept;
  void panel_cmd_page(const uint8_t *p, uint32_t now_ms) noexcept;
  void set_beep(const uint8_t *p, uint32_t now_ms) noexcept;

  // sp_pages.cpp
  uint8_t page_type_raw(uint8_t nr) const noexcept;
  uint8_t cur_type() const noexcept;
  uint8_t quarter_button(uint8_t q) const noexcept;
  bool quarter_is_button(uint8_t q, uint8_t b) const noexcept;
  uint8_t quarter_mode(uint8_t q) const noexcept;
  uint8_t quarter_value(uint8_t q) const noexcept;
  uint8_t quarter_led(uint8_t q) const noexcept;
  void page_set_state(uint8_t ev, uint32_t now_ms) noexcept;
  void page_leave(uint32_t now_ms) noexcept;
  void page_show(uint32_t now_ms) noexcept;
  bool page_step(bool next, uint32_t now_ms) noexcept;
  bool page_change_by_cmd(bool next, uint32_t now_ms) noexcept;
  void page_set_nr(uint8_t nr, uint32_t now_ms) noexcept;
  void page_set_obj(uint8_t page, uint8_t field, uint8_t obj, const uint8_t *data, uint32_t now_ms) noexcept;
  void page_set_type(uint8_t page, uint8_t type, uint32_t now_ms) noexcept;
  void page_set_object_field(detail::PageObject &o, uint8_t field, const uint8_t *data, uint32_t now_ms) noexcept;
  void page_select_first() noexcept;
  void page_cmd_draw() noexcept;
  void page_fdraw_reshow(bool lost, uint32_t now_ms) noexcept;
  void page_on_display_power(bool off, uint32_t now_ms) noexcept;

  // sp_fdraw.cpp
  bool fdraw_push(const std::array<uint8_t, detail::kFdrawOpLen> &op) noexcept;
  bool fdraw_exec_next(uint32_t now_ms) noexcept;
  void fdraw_apply(const std::array<uint8_t, detail::kFdrawOpLen> &op, uint8_t &result) noexcept;
  void draw_clear() noexcept;
  void draw_append(const ::smartpanel::DrawCommand &cmd) noexcept;

  // sp_keys.cpp
  void scan_key(uint8_t q, uint32_t now_ms) noexcept;
  void key_set_value(uint8_t q, uint8_t v, uint32_t now_ms) noexcept;
  void key_set_mode(uint8_t q, uint8_t m, uint32_t now_ms) noexcept;
  void key_set(uint8_t q, uint8_t m, uint8_t v) noexcept;
  uint8_t key_value(uint8_t q) const noexcept;
  static uint8_t key_value_of(const detail::TouchKey &k) noexcept;
  void on_quarter_change(uint8_t q, uint32_t now_ms) noexcept;
  bool dispatch_event(uint8_t q, uint8_t ev, bool &store, uint32_t now_ms) noexcept;
  void click_feedback(uint32_t now_ms) noexcept;
  void refresh_quarters(bool partial) noexcept;
  void process_all_quarters(uint32_t now_ms) noexcept;
  void set_mode_mask(uint16_t mask, uint8_t mode, uint32_t now_ms) noexcept;

  // sp_leds.cpp
  void led_apply_cmd(uint8_t q, uint8_t cmd) noexcept;
  void led_set_mode(uint8_t q, uint8_t mode) noexcept;
  void led_set_if_idle(uint8_t q, uint8_t colour) noexcept;
  void led_button_set(uint8_t q, uint8_t colour) noexcept;
  void led_set_mask(uint16_t mask, uint8_t cmd) noexcept;
  void led_thread(uint8_t q, uint32_t now_ms) noexcept;

  // sp_display.cpp
  void disp_wake(uint32_t now_ms) noexcept;
  bool display_timeout(uint32_t now_ms) noexcept;
  void redraw(uint32_t now_ms) noexcept;
  bool redraw_reaches_sign(uint8_t t) const noexcept;

  // sp_ui.cpp
  void ui_thread(uint32_t now_ms) noexcept;
  void ui_net_chain(uint8_t from, uint32_t now_ms) noexcept;
  void ui_net_wait(uint32_t now_ms) noexcept;
  void ui_config_wait(uint32_t now_ms) noexcept;
  void ui_config_done(uint32_t now_ms) noexcept;
  void ui_main(uint32_t now_ms) noexcept;
  bool ui_main_timers(uint32_t now_ms) noexcept;
  void ui_tail(uint32_t now_ms) noexcept;

  // sp_link_state.cpp
  void link_poll(uint32_t now_ms, link::ReplySink &dl_sink) noexcept;
  void link_lost(uint32_t now_ms) noexcept;
  void dl_track_key(uint8_t q, uint8_t ev, uint32_t now_ms) noexcept;
  void dl_poll(uint32_t now_ms, link::ReplySink &dl_sink) noexcept;

  // sp_sensors.cpp
  void io_thread(uint32_t now_ms) noexcept;
  void sensor_step(detail::Sensor &s, int32_t sample, bool temperature) noexcept;
  void cleaning_step(uint32_t now_ms) noexcept;
  void gest_on_event(uint8_t code, uint32_t now_ms) noexcept;

  // sp_therm.cpp
  void therm_activate(uint8_t how, uint32_t now_ms) noexcept;
  void therm_on_display_lost(uint32_t now_ms) noexcept;
  void therm_thread(uint32_t now_ms) noexcept;
  void therm_take(const ::smartpanel::ThermOutput &out, uint32_t now_ms) noexcept;
  bool therm_on_key(uint8_t q, uint8_t ev, uint32_t now_ms) noexcept;
  void therm_on_value(const uint8_t *p, uint32_t now_ms) noexcept;
  uint8_t therm_named_mask() const noexcept;
  uint32_t therm_ms_left(uint32_t now_ms) const noexcept;
  bool therm_work_now() const noexcept;
  bool therm_sends_pending() const noexcept;

  // sp_flash_copy.cpp
  void cfg_load_flash() noexcept;
  void cfg_pack_backup(FlashCopy &out) const noexcept;
  void cfg_save_flash() noexcept;
  void touch_thresholds() noexcept;

  // sp_snapshot.cpp
  void fill_buttons(::smartpanel::SmartPanelSnap &snap) const noexcept;
  void fill_pages(::smartpanel::SmartPanelSnap &snap) const noexcept;
  void fill_panel(::smartpanel::SmartPanelSnap &snap) const noexcept;
  void fill_thermostat(::smartpanel::SmartPanelSnap &snap) const noexcept;

  // --- State (sp_state.h) ---
  detail::PanelConfig cfg_{};
  std::array<detail::Button, detail::kButtons> buttons_{};
  std::array<std::array<char, detail::kIconField>, 4> gest_icons_{};
  std::array<detail::Page, detail::kPages> pages_{};
  std::array<detail::TouchKey, detail::kQuarters> keys_{};
  std::array<bool, detail::kQuarters> phys_{};  // physical touch of each widget (input side)
  std::array<detail::QuarterLed, detail::kQuarters> leds_{};
  std::array<detail::DlQuarter, detail::kQuarters> dl_{};
  // Status blocks and their pending flags (`tfbus.c` 0x20001709.., 0x20001730..0x20001732).
  std::array<uint8_t, detail::kBlockLen> blk_a_{};
  std::array<uint8_t, detail::kBlockLen> blk_b_{};
  std::array<uint8_t, detail::kBlockLen> blk_c_{};
  bool pend_a_ = false;
  bool pend_b_ = false;
  bool pend_c_ = false;
  // Outputs of 0x11 / 0x12 (`g_out` 0x20001656, `g_out_chg`).
  uint8_t out_mask_ = 0;
  uint8_t out_chg_ = 0;
  // UI (`g_ui` 0x20001448).
  enum class UiStage : uint8_t
  {
    Booting,
    Logo,
    Version,
    NetAp,
    NetConnecting,
    NetConnected,
    NetEmergency,
    ConfigWait,
    Main,
  };
  UiStage ui_stage_ = UiStage::Booting;
  uint32_t boot_ui_ms_ = 0;            // end of the SD check of the first `ui_task` pass
  detail::SoftTimer ui_timer_{};       // +0xa8 (boot screens, hint, gesture)
  detail::SoftTimer fdraw_timer_{};    // +0xb0
  detail::SoftTimer blink_timer_{};    // +0xb8
  detail::SoftTimer display_timer_{};  // g_ui_display_timer
  uint8_t page_state_ = 0;             // +0xc0
  bool display_off_ = true;            // +0xc1 (set by disp_init)
  bool oled_on_ = true;                // u8x8 power save off (boot screens on)
  bool draw_pending_ = false;          // +0xc3 (OnDraw deferred while the display is off)
  bool ui_off_loop_ = false;           // the display-off loop of `ui_task` (state 0x3b7)
  bool redraw_ = true;                 // +0xcc
  bool page_lock_ = true;              // +0xcd
  bool cfg_received_ = false;          // +0xce
  uint8_t page_nr_ = 0;                // +0xd0
  uint8_t prev_page_ = 0;              // +0xd1
  uint8_t pending_page_ = 0;           // +0xd2 (0x10 before the configuration was complete)
  uint8_t gesture_flags_ = 0;          // g_gesture_flags
  uint8_t net_state_ = 0;              // g_net_state (0x31 sub 0x1D)
  std::array<char, detail::kNetTextLen + 1> net_text_{};
  uint8_t cfg_wait_cnt_ = 0;           // 0x2000187f
  bool noclu_blink_ = false;           // g_noclu_blink
  bool prox_reported_ = false;         // g_prox_reported
  // Free draw: queue, the frame buffer as a command list and the shown list (DisplayContent).
  detail::FdrawQueue fdraw_{};
  ::smartpanel::DrawCmdList draw_{};
  ::smartpanel::DrawCmdList shown_{};
  uint32_t shown_gen_ = 0;
  bool shown_free_draw_ = false;  // the screen shows the shown list (else a page view)
  bool draw_overflow_ = false;
  // Link supervision and DL.
  bool clu_lost_ = false;
  uint32_t contact_ms_ = 0;
  uint32_t link_ms_ = 0;  // `g_link`: time of the last link_poll step
  uint8_t dl_armed_ = 0;
  // Sensors and cleaning.
  detail::Sensor temp_{};
  detail::Sensor light_{};
  detail::SoftTimer adc_timer_{};
  int16_t op_temp_ = 0;
  uint16_t op_light_ = 0;
  uint16_t clean_cnt_ = 0;
  bool suppress_ = false;
  bool beep_running_ = false;  // a SetBeep with volume plays (it lets the scheduler run during the cleaning)
  uint32_t beep_end_ms_ = 0;
  // Proximity.
  detail::SoftTimer prox_timer_{};
  bool prox_measuring_ = false;
  bool prox_invalid_ = false;
  int prox_last_ = 0;
  // Thermostat page (therm_page) and its request queue to block C.
  ::smartpanel::ThermPage therm_{};
  ::smartpanel::ThermTiming therm_timing_{};
  std::array<::smartpanel::ThermRequest, 2 * ::smartpanel::kThermMaxRequests> therm_req_{};
  uint8_t therm_req_count_ = 0;
  ::smartpanel::ThermRequest therm_inflight_{};  // the request in block C until the CLU takes it
  bool therm_inflight_set_ = false;
  uint8_t therm_icon_w_ = 0;
  detail::SoftTimer therm_lost_timer_{};
  // Flash copy (module flash rows) and the touch thresholds read from it at boot (`touch_init` 0xb8f0).
  FlashCopy flash_{};
  FlashCopy packed_{};  // work image of cfg_save_flash (kept off the owner's stack)
  bool flash_new_ = false;
  uint16_t touch_thr_a_ = 0;
  uint16_t touch_thr_b_ = 0;
  BeepRequest beep_{};
  uint32_t boot_ms_ = 0;
};

}  // namespace tfbus::smartpanel
