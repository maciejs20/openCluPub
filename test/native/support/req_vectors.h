#pragma once

// Reader of the shared req: vectors (req_vectors.txt in this directory, format in its header) for the Lua engine
// suite test_req_vectors and the static engine suites test_static_req and test_static_engine: the checkAlive id, the
// fake objects with their get values and execute results, the user variables, and the vectors with their expected
// answer.  Pure C++ (no Lua, no static engine), single-threaded tests.

#include <cctype>
#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace test_support
{

// One fake object: its kind word and, per index, the Lua literal of a get value or an execute result.
struct VecObject
{
  std::string name;
  std::string kind;
  std::map<int, std::string> values;  // get(f): a Lua literal
  std::map<int, std::string> reps;    // get(f): the text itself (from a "rep" line)
  std::map<int, std::string> results; // execute(m): a Lua literal
};

// Kind of one vector line.
enum class VecKind
{
  Answer, // both engines answer `expect`
  None,   // neither answers; `anomaly` is the static outcome name
  Reject, // static engine only: refused with anomaly `anomaly`
};

// One vector.
struct Vector
{
  VecKind kind = VecKind::Answer;
  std::string body;
  std::string expect;
  std::string anomaly;
  std::size_t report_max = 0; // 0 = no bound
  int line = 0;               // line in req_vectors.txt (test messages)
};

// One user variable of the vector om.lua: name, OM type name and the Lua literal of its start value.
struct VecVar
{
  std::string name;
  std::string type;
  std::string value;
};

// The whole file.
struct VectorSet
{
  std::string alive;
  std::vector<VecObject> objects;
  std::vector<VecVar> vars;
  std::vector<std::string> globals; // names the vectors' setVar creates (P-46): no declaration
  std::vector<Vector> vectors;

  // True when `body` names one of the user variables, or one of the created globals as a whole word (such vectors
  // run against an executor with them, in file order).
  bool names_var(const std::string &body) const
  {
    for (const VecVar &v : vars)
    {
      if (body.find(v.name) != std::string::npos)
      {
        return true;
      }
    }
    for (const std::string &g : globals)
    {
      for (std::size_t at = body.find(g); at != std::string::npos; at = body.find(g, at + 1))
      {
        const std::size_t end = at + g.size();
        const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
        if ((at == 0 || !word(body[at - 1])) && (end >= body.size() || !word(body[end])))
        {
          return true;
        }
      }
    }
    return false;
  }
};

// The om.lua text of the vector user variables as OM writes it (configurations/i.java, Z-740): `_type = {}`, the
// declarations with their _type entries and the helpers toboolean, setVar and getVar (production om.lua 795-830).
inline std::string vector_vars_om(const VectorSet &set)
{
  std::string om = "_type = {}\n";
  for (const VecVar &v : set.vars)
  {
    om += v.name + " = " + v.value + " -- " + v.type + "\n_type[\"" + v.name + "\"] = \"" + v.type + "\"\n";
  }
  om += "function toboolean(value)\n    local valueType = type(value)\n    if valueType == \"boolean\" then\n"
        "      return value\n    elseif valueType == \"number\" then\n      return value ~= 0\n"
        "    elseif valueType == \"string\" then\n      local numeric = tonumber(value)\n"
        "      if numeric ~= nil then\n         return numeric ~= 0\n      elseif value == \"false\" then\n"
        "         return false\n      end\n      return value and true\n    elseif valueType == \"nil\" then\n"
        "      return false\n    end\n    return value and true\nend\n"
        "function setVar(name, value)\n    t = _type[name]\n    if(t == \"string\") then\n"
        "        _G[name] = tostring(value)\n    elseif(t == \"number\") then\n        _G[name] = tonumber(value)\n"
        "    elseif(t == \"boolean\") then\n        _G[name] = toboolean(value)\n    else\n        _G[name] = value\n"
        "    end\nend\n"
        "function getVar(name)\n\treturn _G[name]\nend\n";
  return om;
}

// Splits `line` at TAB characters.
inline std::vector<std::string> split_tabs(const std::string &line)
{
  std::vector<std::string> out;
  std::string::size_type from = 0;
  for (;;)
  {
    const std::string::size_type tab = line.find('\t', from);
    out.push_back(line.substr(from, tab == std::string::npos ? std::string::npos : tab - from));
    if (tab == std::string::npos)
    {
      return out;
    }
    from = tab + 1;
  }
}

// Expands the field notations "@rep <n> <c>", "@pad <n> <text>" and "@crlf <text>"; any other field is itself.
inline std::string expand_field(const std::string &f)
{
  if (f.rfind("@rep ", 0) == 0)
  {
    const std::string::size_type sp = f.find(' ', 5);
    return std::string(std::strtoul(f.c_str() + 5, nullptr, 10), f[sp + 1]);
  }
  if (f.rfind("@pad ", 0) == 0)
  {
    const std::string::size_type sp = f.find(' ', 5);
    std::string text = f.substr(sp + 1);
    text.resize(std::strtoul(f.c_str() + 5, nullptr, 10), ' ');
    return text;
  }
  if (f.rfind("@crlf ", 0) == 0)
  {
    return f.substr(6) + "\r\n";
  }
  return f;
}

// Object `name` of `set`, added when new.
inline VecObject &vec_object(VectorSet &set, const std::string &name)
{
  for (VecObject &o : set.objects)
  {
    if (o.name == name)
    {
      return o;
    }
  }
  set.objects.push_back(VecObject{name, "", {}, {}, {}});
  return set.objects.back();
}

// Applies one non-vector line (alive, object, value, rep, result, var).
inline void apply_state_line(VectorSet &set, const std::vector<std::string> &f)
{
  const std::string &k = f[0];
  if (k == "alive" && f.size() >= 2)
  {
    set.alive = f[1];
  }
  else if (k == "object" && f.size() >= 3)
  {
    vec_object(set, f[1]).kind = f[2];
  }
  else if (k == "value" && f.size() >= 4)
  {
    vec_object(set, f[1]).values[std::atoi(f[2].c_str())] = f[3];
  }
  else if (k == "rep" && f.size() >= 5)
  {
    const std::size_t count = std::strtoul(f[3].c_str(), nullptr, 10);
    vec_object(set, f[1]).reps[std::atoi(f[2].c_str())] = std::string(count, f[4][0]);
  }
  else if (k == "result" && f.size() >= 4)
  {
    vec_object(set, f[1]).results[std::atoi(f[2].c_str())] = f[3];
  }
  else if (k == "var" && f.size() >= 4)
  {
    set.vars.push_back(VecVar{f[1], f[2], f[3]});
  }
  else if (k == "global" && f.size() >= 2)
  {
    set.globals.push_back(f[1]);
  }
}

// Reads req_vectors.txt next to this header; an empty set when the file is missing.
inline VectorSet load_req_vectors()
{
  std::string path = __FILE__;
  const std::string::size_type slash = path.find_last_of("/\\");
  path = (slash == std::string::npos ? std::string() : path.substr(0, slash + 1)) + "req_vectors.txt";
  std::ifstream in(path, std::ios::binary);
  VectorSet set;
  std::string line;
  std::size_t report_max = 0;
  int number = 0;
  while (std::getline(in, line))
  {
    ++number;
    if (line.empty() || line[0] == '#')
    {
      continue;
    }
    const std::vector<std::string> f = split_tabs(line);
    Vector v;
    v.report_max = report_max;
    v.line = number;
    if (f[0] == "report_max" && f.size() >= 2)
    {
      report_max = std::strtoul(f[1].c_str(), nullptr, 10);
    }
    else if (f[0] == "answer" && f.size() >= 3)
    {
      v.body = expand_field(f[1]);
      v.expect = expand_field(f[2]);
      set.vectors.push_back(v);
    }
    else if (f[0] == "none" && f.size() >= 3)
    {
      v.kind = VecKind::None;
      v.body = expand_field(f[1]);
      v.anomaly = f[2];
      set.vectors.push_back(v);
    }
    else if (f[0] == "reject" && f.size() >= 3)
    {
      v.kind = VecKind::Reject;
      v.anomaly = f[1];
      v.body = expand_field(f[2]);
      set.vectors.push_back(v);
    }
    else
    {
      apply_state_line(set, f);
    }
  }
  return set;
}

} // namespace test_support
