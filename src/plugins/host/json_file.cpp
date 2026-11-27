// JSON file reader of the plugin configuration loaders (json_file.h): file system checks, open, parse and the
// load state with its log line.  Runs in the caller's task; no module state.

#include "plugins/host/json_file.h"

#include <LittleFS.h>

#include "core/fs/fs.h"
#include "core/log.h"

namespace plugins
{

// See json_file.h.  The NoMemory case is a read failure (a bigger heap may parse it), any other parse error makes
// the file invalid.
BoardConfigState load_json_file(const char *path, JsonDocument &doc, const char *tag, const char *consequence)
{
  if (!core_fs::is_mounted())
  {
    return BoardConfigState::NoFiles;
  }
  if (!core_fs::present(path))
  {
    return BoardConfigState::Missing;
  }
  File file = LittleFS.open(path, "r");
  if (!file)
  {
    LOGE(tag, "%s: open failed", path);
    return BoardConfigState::ReadError;
  }
  const DeserializationError err = deserializeJson(doc, file);
  file.close();
  if (err == DeserializationError::NoMemory)
  {
    LOGE(tag, "%s: no memory to parse", path);
    return BoardConfigState::ReadError;
  }
  if (err)
  {
    LOGW(tag, "%s: not JSON (%s), %s", path, err.c_str(), consequence);
    return BoardConfigState::Invalid;
  }
  return BoardConfigState::Loaded;
}

} // namespace plugins
