#pragma once

// Test fixture of the CLU start (native tests only): in-memory CLU files on the volumes a: and m: behind the
// module-file hooks of a Vm (MemFiles), and load_scripts(), which writes the production a:\MAIN.LUA
// (main.lua of a real installation, byte for byte), USER.LUA and OM.LUA and starts
// the project with Vm::load_main like the panel does.  Single-threaded tests; the files live until mem_files_clear().

#include "req_eval.h"

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

namespace test_support
{

// Production main.lua (of a real installation): user, om, checkAlive, Init,
// the loop.
inline constexpr const char *kProdMainLua = "\ncollectgarbage(\"collect\")\nrequire \"user\"\n\n"
                                            "collectgarbage(\"collect\")\nrequire \"om\"\n"
                                            "collectgarbage(\"collect\")\n\n\n"
                                            "function checkAlive()\n\treturn \"0d1cef01\"\nend\n\n"
                                            "SYSTEM.Init()\n\n\nrepeat\n\tSYSTEM.Loop()\nuntil 1==2\n";

// One stored file: volume, name as the store keeps it (upper case) and its bytes.
struct MemFile
{
  grenton::runtime::clu_env::Volume volume = grenton::runtime::clu_env::Volume::A;
  std::string name;
  std::string text;
};

// Every stored file of the fixture.
inline std::vector<MemFile> &mem_files()
{
  static std::vector<MemFile> files;
  return files;
}

// Finds a stored file; nullptr when absent.
inline const MemFile *mem_find(grenton::runtime::clu_env::Volume volume, const char *name)
{
  for (const MemFile &file : mem_files())
  {
    if (file.volume == volume && file.name == name)
    {
      return &file;
    }
  }
  return nullptr;
}

// Stores (or replaces) file `name` (upper case, as the store keeps it) on `volume`.
inline void mem_put(grenton::runtime::clu_env::Volume volume, const char *name, const char *text, std::size_t n)
{
  for (MemFile &file : mem_files())
  {
    if (file.volume == volume && file.name == name)
    {
      file.text.assign(text, n);
      return;
    }
  }
  mem_files().push_back(MemFile{volume, name, std::string(text, n)});
}

// Removes file `name` from `volume`; nothing when absent.
inline void mem_remove(grenton::runtime::clu_env::Volume volume, const char *name)
{
  std::vector<MemFile> &files = mem_files();
  for (std::size_t i = 0; i < files.size(); ++i)
  {
    if (files[i].volume == volume && files[i].name == name)
    {
      files.erase(files.begin() + static_cast<std::ptrdiff_t>(i));
      return;
    }
  }
}

// Removes every stored file.
inline void mem_files_clear()
{
  mem_files().clear();
}

// Module-file size hook over the stored files.
inline bool mem_size(grenton::runtime::clu_env::Volume volume, const char *name, std::size_t &size, void *)
{
  const MemFile *file = mem_find(volume, name);
  if (file == nullptr)
  {
    return false;
  }
  size = file->text.size();
  return true;
}

// Module-file read hook over the stored files: exactly `size` bytes.
inline bool mem_read(grenton::runtime::clu_env::Volume volume, const char *name, char *dst, std::size_t size, void *)
{
  const MemFile *file = mem_find(volume, name);
  if (file == nullptr || file->text.size() != size)
  {
    return false;
  }
  if (size != 0)
  {
    std::memcpy(dst, file->text.data(), size);
  }
  return true;
}

// Puts the hooks of the fixture on `vm`.
inline void use_mem_files(grenton::runtime::Vm &vm)
{
  vm.set_module_files(&mem_size, &mem_read, nullptr);
}

// Writes MAIN.LUA (production text), USER.LUA (`user`, empty for nullptr) and OM.LUA (`om`; none for nullptr) and
// starts the project with Vm::load_main under `budget_ms` of `now_ms` (0 / nullptr = no limit).  Returns its result.
inline bool load_scripts(grenton::runtime::Vm &vm, const char *user, std::size_t user_n, const char *om,
                         std::size_t om_n, std::uint32_t (*now_ms)() = nullptr, std::uint32_t budget_ms = 0,
                         void (*feed)() = nullptr)
{
  using grenton::runtime::clu_env::Volume;
  mem_put(Volume::A, "MAIN.LUA", kProdMainLua, std::strlen(kProdMainLua));
  mem_put(Volume::A, "USER.LUA", user != nullptr ? user : "", user != nullptr ? user_n : 0);
  if (om != nullptr)
  {
    mem_put(Volume::A, "OM.LUA", om, om_n);
  }
  else
  {
    mem_remove(Volume::A, "OM.LUA");
  }
  use_mem_files(vm);
  return vm.load_main(grenton::runtime::clu_env::kMainFile, now_ms, budget_ms, feed);
}

// Runs the OnInit step of a started project without a host clock: advance() at 0 stamps the start (when no earlier
// advance did), advance() at kLuaTimerStepMs queues OnInit and the init confirmation and runs them (the timers are
// armed at that time).
inline void run_on_init(grenton::runtime::Vm &vm)
{
  vm.advance(0);
  vm.advance(grenton::runtime::kLuaTimerStepMs);
}

} // namespace test_support
