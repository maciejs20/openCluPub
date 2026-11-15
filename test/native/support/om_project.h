#pragma once

// Optional real OM project for native tests (native tests only, single-threaded): the directory of an unpacked
// main CLU of an Object Manager project (om.lua, main.lua, user.lua, config.txt) comes from the environment
// variable OPENCLU_OM_PROJECT_DIR, never from a path in the repository, so no tracked file names a private
// installation. Unset or empty = the tests that need it are skipped (TEST_IGNORE_MESSAGE with kOmProjectSkip).
// Values that depend on the installation (CLU id, checkAlive id) are read from the project files themselves.

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

namespace test_support
{

// Skip message of every test that needs the OM project.
inline constexpr const char *kOmProjectSkip = "OPENCLU_OM_PROJECT_DIR unset or file absent: real OM project skipped";

// Path of `name` in the OM project directory; "" when OPENCLU_OM_PROJECT_DIR is unset or empty.
inline std::string om_project_path(const char *name)
{
  const char *dir = std::getenv("OPENCLU_OM_PROJECT_DIR");
  if (dir == nullptr || *dir == '\0')
  {
    return std::string();
  }
  std::string path = dir;
  if (path.back() != '/')
  {
    path += '/';
  }
  return path + name;
}

// Contents of `name` in the OM project directory; "" when the variable is unset or the file does not exist.
inline std::string om_project_file(const char *name)
{
  const std::string path = om_project_path(name);
  if (path.empty())
  {
    return std::string();
  }
  std::ifstream f(path, std::ios::binary);
  if (!f.good())
  {
    return std::string();
  }
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}

// Lua name of the CLU object of an om.lua (the first `CLU<digits> = OBJECT:new` line); "" when there is none.
inline std::string om_clu_name(const std::string &om)
{
  std::istringstream in(om);
  std::string line;
  while (std::getline(in, line))
  {
    const auto eq = line.find(" = OBJECT:new");
    if (line.rfind("CLU", 0) == 0 && eq != std::string::npos && eq > 3 &&
        line.find_first_not_of("0123456789", 3) == eq)
    {
      return line.substr(0, eq);
    }
  }
  return std::string();
}

// Line `n` (1-based) of a config.txt without the line end; "" when the file has fewer lines.
inline std::string config_line(const std::string &config, int n)
{
  std::istringstream in(config);
  std::string line;
  for (int i = 0; i < n; ++i)
  {
    if (!std::getline(in, line))
    {
      return std::string();
    }
  }
  if (!line.empty() && line.back() == '\r')
  {
    line.pop_back();
  }
  return line;
}

} // namespace test_support
