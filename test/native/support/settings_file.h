#pragma once

// In-memory a:\SETTINGS.USR for the native tests: the flush of lib object_settings writes into a byte vector and a
// "restart" reads it back like the firmware does at every start of the scripts.  Header only; single-threaded tests.

#include "object_settings/settings_usr.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace test_support
{

// The bytes of the file and the read position of the next restore.
inline std::vector<std::uint8_t> &settings_bytes()
{
  static std::vector<std::uint8_t> bytes;
  return bytes;
}

// Read position of settings_read().
inline std::size_t &settings_pos()
{
  static std::size_t pos = 0;
  return pos;
}

// FileSink open: truncates the file ("wb").
inline bool settings_open(void *)
{
  settings_bytes().clear();
  return true;
}

// FileSink write: appends the bytes.
inline bool settings_write(const std::uint8_t *data, std::size_t n, void *)
{
  settings_bytes().insert(settings_bytes().end(), data, data + n);
  return true;
}

// ReadFn over the bytes.
inline std::size_t settings_read(std::uint8_t *dst, std::size_t n, void *)
{
  std::vector<std::uint8_t> &bytes = settings_bytes();
  const std::size_t left = bytes.size() - settings_pos();
  const std::size_t take = n < left ? n : left;
  if (take > 0)
  {
    std::memcpy(dst, bytes.data() + settings_pos(), take);
  }
  settings_pos() += take;
  return take;
}

// The flush of lib object_settings into the in-memory file; returns its result.
inline bool flush_settings()
{
  clu_objects::object_settings::FileSink sink;
  sink.open = &settings_open;
  sink.write = &settings_write;
  return clu_objects::object_settings::flush(sink);
}

// A start of the scripts: the records read back from the in-memory file.
inline clu_objects::object_settings::RestoreResult restore_settings()
{
  settings_pos() = 0;
  return clu_objects::object_settings::restore(&settings_read, nullptr, settings_bytes().size());
}

// No file at all: an empty record list and no bytes.
inline void erase_settings()
{
  settings_bytes().clear();
  clu_objects::object_settings::clear();
}

} // namespace test_support
