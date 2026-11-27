// Test helper: reads the beWave capture fixtures in test/native/fixtures/bewave/ (one message per line: JSON meta
// {"r": <retained>, "t": "<topic>"}, one space, payload). Used by the bewave_map native tests.
#pragma once

#include <ArduinoJson.h>

#include <cstdio>
#include <string>
#include <vector>

namespace bewave_fixture
{

// One captured message.
struct Message
{
  bool retained = false;
  std::string topic;
  std::string payload;
};

// Splits one fixture line into meta and payload; false when the meta is not a JSON object with "r" and "t".
inline bool split_line(const std::string &line, Message &m)
{
  const std::size_t end = line.find("} ");
  if (end == std::string::npos)
  {
    return false;
  }
  JsonDocument meta;
  if (deserializeJson(meta, line.data(), end + 1) || !meta["r"].is<bool>() || !meta["t"].is<const char *>())
  {
    return false;
  }
  m.retained = meta["r"].as<bool>();
  m.topic = meta["t"].as<const char *>();
  m.payload = line.substr(end + 2);
  return true;
}

// Reads every message of `path` (relative to the project root); empty when the file is missing.
inline std::vector<Message> load(const char *path)
{
  std::vector<Message> out;
  std::FILE *f = std::fopen(path, "rb");
  if (f == nullptr)
  {
    return out;
  }
  std::string line;
  for (int c = std::fgetc(f); c != EOF; c = std::fgetc(f))
  {
    if (c != '\n')
    {
      line.push_back(static_cast<char>(c));
      continue;
    }
    Message m;
    if (split_line(line, m))
    {
      out.push_back(std::move(m));
    }
    line.clear();
  }
  std::fclose(f);
  return out;
}

inline constexpr const char *kSnapshot = "test/native/fixtures/bewave/bewave_snapshot.txt";
inline constexpr const char *kLive = "test/native/fixtures/bewave/bewave_live.txt";

} // namespace bewave_fixture
