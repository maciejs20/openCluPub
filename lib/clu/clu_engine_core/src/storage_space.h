#pragma once

// Lua-free space accounting of the Storage object (class 44, STO99999) shared by the Lua engine (clu_objects
// storage.cpp) and the static engine (src/grenton/lite/, a Storage without boxes, A-102): the GFS bytes of the store
// and the UsedSpace percent of property 1.  Plain functions; any task.

#include <cstddef>
#include <cstdint>

#include "xml_types.h"

namespace grenton::runtime::storage_space
{

// Class of the Storage object and its properties (lStorage_Properties; 5.15.24 IMG 0x22610): 0 Keys, 1 UsedSpace
// (both read only).  The class has no OM XML of its own.
constexpr int kClass = 44;
inline constexpr grenton::gen::XmlFeature kFeatures[] = {
    {0, "Keys", "str", nullptr, nullptr, true, false},
    {1, "UsedSpace", "num", "%", nullptr, true, false},
};
constexpr int kPropKeys = 0;
constexpr int kPropUsedSpace = 1;
// Keys of a store without boxes (__lStorage_PushKeysToStack: "{" + "}"; "N/A" only after a failed buffer growth).
constexpr const char *kNoKeys = "{}";

// GFS accounting (dump:404288-405552): every key and every content has a BlockAllocInfo of 4 bytes, the store one
// more; an empty store takes these 4 bytes.
constexpr std::size_t kGfsBai = 4;
constexpr std::size_t kEmptyStoreBytes = kGfsBai;

// GFS bytes of one box with a key of `key_len` and a value of `value_len` bytes (both BAIs, the key's NUL).
constexpr std::size_t box_bytes(std::size_t key_len, std::size_t value_len)
{
  return 2 * kGfsBai + key_len + 1u + value_len;
}

// UsedSpace percent like Storage_CheckFreeSpacePercent (dump:373260-373270): (uint32)((float)used * 100.0 /
// (float)total + 0.5); 0 without a total (no budget, native tests).
std::uint32_t used_space_percent(std::size_t used, std::size_t total);

} // namespace grenton::runtime::storage_space
