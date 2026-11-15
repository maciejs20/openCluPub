// SmartPanel flash copy (tfbus_smartpanel.h; SMART_PANEL_FM_4 7.0.6 `page.c` `cfg_pack_backup` 0x6c28,
// `cfg_save_flash` 0x6cf4, `cfg_load_flash` 0x6b78, `cfg_name10_copy` 0x6b32; `touch.c` `touch_init` 0xb8f0).
//
// Image of 452 bytes (RAM 0x200005b0..0x20000773, flash 0xfd80..0xff43):
//   0..175    16 buttons x 11: name[10] (IconA, or the Label when IconA is empty), flag (1 = Label, 0 = IconA);
//   176..447  4 pages x 68: 4 objects x 14 {DL group LE16, button id, name[10], 0}, type (+56), name[10] (+57), 0;
//   448..451  the touch thresholds LE16 (+0 finger 0xa0, +2 noise 0x50), read back by `touch_init` at boot.
// A name of more than 10 characters is packed as 9 characters + 0xFE and unpacked as those 9 + "..".  IconB, the
// custom icons, the gesture icons and the PANEL settings are not in the image.
#include "tfbus_smartpanel.h"

namespace tfbus::smartpanel
{

namespace
{

constexpr std::size_t kButtonEntry = 11;
constexpr std::size_t kNameLen = 10;
constexpr std::size_t kFlagAt = 10;
constexpr std::size_t kPagesAt = kButtonEntry * detail::kButtons;
constexpr std::size_t kPageEntry = 68;
constexpr std::size_t kObjEntry = 14;
constexpr std::size_t kObjIdAt = 2;
constexpr std::size_t kObjNameAt = 3;
constexpr std::size_t kPageTypeAt = 56;
constexpr std::size_t kPageNameAt = 57;
constexpr std::size_t kThresholdsAt = kPagesAt + kPageEntry * detail::kPages;
static_assert(kThresholdsAt + 4 == kFlashCopySize, "flash copy layout: 452 bytes");
// Marker of a cut name and its unpacked form.
constexpr uint8_t kCutMarker = 0xFE;
constexpr char kCutDot = '.';
// `touch_init`: a threshold of 0 or from 401 (finger) / 201 (noise) on gets the default 0xa0 / 0x50.
constexpr uint16_t kFingerDefault = 0xA0;
constexpr uint16_t kFingerLimit = 401;
constexpr uint16_t kNoiseDefault = 0x50;
constexpr uint16_t kNoiseLimit = 201;

// `cfg_name10_copy` in pack direction: 10 bytes; with `cut` a source longer than 10 ends with the marker.
void pack_name(uint8_t *dst, const char *src, bool cut) noexcept
{
  for (std::size_t i = 0; i < kNameLen; ++i)
  {
    dst[i] = static_cast<uint8_t>(src[i]);
  }
  if (cut && src[kNameLen] != 0)
  {
    dst[kNameLen - 1] = kCutMarker;
  }
}

// `cfg_name10_copy` in unpack direction: 10 bytes; with `terminate` a terminator after them, or the marker as "..".
// `dst` holds at least 12 bytes when `terminate` is set.
void unpack_name(char *dst, const uint8_t *src, bool terminate) noexcept
{
  for (std::size_t i = 0; i < kNameLen; ++i)
  {
    dst[i] = static_cast<char>(src[i]);
  }
  if (!terminate)
  {
    return;
  }
  if (src[kNameLen - 1] == kCutMarker)
  {
    dst[kNameLen - 1] = kCutDot;
    dst[kNameLen] = kCutDot;
    dst[kNameLen + 1] = 0;
    return;
  }
  dst[kNameLen] = 0;
}

// LE16 at p.
uint16_t le16(const uint8_t *p) noexcept
{
  return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

}  // namespace

// `cfg_pack_backup`: the RAM image (fields not written stay 0; the thresholds as `touch_init` left them).
void Model::cfg_pack_backup(FlashCopy &out) const noexcept
{
  out.bytes.fill(0);
  for (std::size_t i = 0; i < detail::kButtons; ++i)
  {
    uint8_t *e = out.bytes.data() + i * kButtonEntry;
    const detail::Button &b = buttons_[i];
    const bool label = b.icon_a[0] == 0;
    e[kFlagAt] = label ? 1 : 0;
    pack_name(e, label ? b.label.data() : b.icon_a.data(), label);
  }
  for (std::size_t p = 0; p < detail::kPages; ++p)
  {
    uint8_t *e = out.bytes.data() + kPagesAt + p * kPageEntry;
    const detail::Page &pg = pages_[p];
    pack_name(e + kPageNameAt, pg.name.data(), true);
    e[kPageTypeAt] = pg.type;
    for (std::size_t o = 0; o < detail::kObjects; ++o)
    {
      uint8_t *oe = e + o * kObjEntry;
      oe[0] = static_cast<uint8_t>(pg.obj[o].dl_group);
      oe[1] = static_cast<uint8_t>(pg.obj[o].dl_group >> 8);
      oe[kObjIdAt] = pg.obj[o].id;
      pack_name(oe + kObjNameAt, pg.obj[o].name.data(), true);
    }
  }
  uint8_t *t = out.bytes.data() + kThresholdsAt;
  t[0] = static_cast<uint8_t>(touch_thr_a_);
  t[1] = static_cast<uint8_t>(touch_thr_a_ >> 8);
  t[2] = static_cast<uint8_t>(touch_thr_b_);
  t[3] = static_cast<uint8_t>(touch_thr_b_ >> 8);
}

// `cfg_save_flash`: the packed image replaces the stored one only when they differ; take_flash_copy() hands it on.
// The image is packed into a member, not onto the caller's stack (the 4 KB tfbus task stack runs the model).
void Model::cfg_save_flash() noexcept
{
  cfg_pack_backup(packed_);
  if (packed_.bytes == flash_.bytes)
  {
    return;
  }
  flash_ = packed_;
  flash_new_ = true;
}

// `cfg_load_flash`: per button the IconA (when the entry is an icon) and always the Label from the entry name; per
// page its name, type and objects (id, DL group, name).  Custom icons, IconB and gesture icons stay.
void Model::cfg_load_flash() noexcept
{
  const uint8_t *img = flash_.bytes.data();
  for (std::size_t i = 0; i < detail::kButtons; ++i)
  {
    const uint8_t *e = img + i * kButtonEntry;
    if (e[kFlagAt] == 0)
    {
      unpack_name(buttons_[i].icon_a.data(), e, false);
    }
    unpack_name(buttons_[i].label.data(), e, true);
  }
  for (std::size_t p = 0; p < detail::kPages; ++p)
  {
    const uint8_t *e = img + kPagesAt + p * kPageEntry;
    detail::Page &pg = pages_[p];
    unpack_name(pg.name.data(), e + kPageNameAt, true);
    pg.type = e[kPageTypeAt];
    for (std::size_t o = 0; o < detail::kObjects; ++o)
    {
      const uint8_t *oe = e + o * kObjEntry;
      pg.obj[o].id = oe[kObjIdAt];
      pg.obj[o].dl_group = le16(oe);
      unpack_name(pg.obj[o].name.data(), oe + kObjNameAt, true);
    }
  }
}

// The touch thresholds `touch_init` reads from the stored image at boot.
void Model::touch_thresholds() noexcept
{
  const uint8_t *t = flash_.bytes.data() + kThresholdsAt;
  const uint16_t a = le16(t);
  const uint16_t b = le16(t + 2);
  touch_thr_a_ = (a == 0 || a >= kFingerLimit) ? kFingerDefault : a;
  touch_thr_b_ = (b == 0 || b >= kNoiseLimit) ? kNoiseDefault : b;
}

// A new image once, when the module wrote its flash rows.
bool Model::take_flash_copy(FlashCopy &out) noexcept
{
  if (!flash_new_)
  {
    return false;
  }
  flash_new_ = false;
  out = flash_;
  return true;
}

}  // namespace tfbus::smartpanel
