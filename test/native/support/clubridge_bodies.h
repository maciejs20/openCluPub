#pragma once

// The two req: bodies of the cluBridge integration (the cluBridge project) verbatim, as its
// generators write them (Z-854): the discovery body of src/grenton/expressions.js discoveryExpression (10 PAN
// names, limit 500) and the health body of src/health/expression.js buildHealthExpression (alive block and 40
// entries of the controller and its 1-Wire sensors).  Used by test_static_req and test_static_engine; test code,
// any thread.

#include <string>

namespace test_support
{

// The discovery body, exactly the generator's whitespace (LF line ends, 6/8/10-space indentation).
inline std::string clubridge_names_body()
{
  return R"lua((function()
      local pan_allowed = {}
      for _, name in ipairs({"PAN0131","PAN1038","PAN1587","PAN3624","PAN3693","PAN3725","PAN4065",)lua"
         R"lua("PAN6225","PAN6440","PAN6950"}) do pan_allowed[name] = true end
      local objects = {}
      for name, value in pairs(_G) do
        local prefix = type(name) == "string" and name:match("^[A-Z]+") or ""
        local wanted = prefix == "DIM" or prefix == "LED" or prefix == "ROL"
          or prefix == "RELAY" or prefix == "DOU" or prefix == "DOUT"
          or prefix == "ONE" or prefix == "PAN"
          or prefix == "ZWA" or prefix == "THE" or prefix == "PRE"
          or prefix == "DIN"
        local readable = true
        if wanted and prefix == "PAN" then
          if true then readable = pan_allowed[name] end
        end
        if type(name) == "string" and type(value) == "userdata" and wanted and readable then
          objects[#objects + 1] = name
        end
      end
      table.sort(objects)
      while #objects > 500 do objects[#objects] = nil end
      return "names:" .. table.concat(objects, ",")
    end)())lua";
}

// The health body, lines joined by LF without indentation.
inline std::string clubridge_health_body()
{
  return R"lua((function()
local alive = "-"
local ca = rawget(_G, "checkAlive")
if type(ca) == "function" then
local ok, r = pcall(ca)
if ok then alive = tostring(r) else alive = "!" end
end
local q = {{"CLU1215045468",2},{"CLU1215045468",0},{"CLU1215045468",17},{"CLU1215045468",27},)lua"
         R"lua({"CLU1215045468",30},{"CLU1215045468",29},{"ONE7005",4},{"ONE7005",0},{"ONE7005",5},)lua"
         R"lua({"ONE7005",6},{"ONE5362",4},{"ONE5362",0},{"ONE5362",5},{"ONE5362",6},{"ONE0035",4},)lua"
         R"lua({"ONE0035",0},{"ONE0035",5},{"ONE0035",6},{"ONE1737",4},{"ONE1737",0},{"ONE1737",5},)lua"
         R"lua({"ONE1737",6},{"ONE3279",4},{"ONE3279",0},{"ONE3279",5},{"ONE3279",6},{"ONE3500",4},)lua"
         R"lua({"ONE3500",0},{"ONE3500",5},{"ONE3500",6},{"ONE5065",4},{"ONE5065",0},{"ONE5065",5},)lua"
         R"lua({"ONE5065",6},{"ONE0719",4},{"ONE0719",0},{"ONE0719",5},{"ONE0719",6},{"ONE1547",4},)lua"
         R"lua({"ONE1547",0}}
local out = {}
for k = 1, #q do
local o = rawget(_G, q[k][1])
local v = "?"
if o ~= nil then
local ok, r = pcall(o.get, o, q[k][2])
if ok then v = tostring(r) else v = "!" end
end
out[k] = (string.gsub(v, "|", "/"))
end
return "health:" .. (string.gsub(alive, "|", "/")) .. "|" .. table.concat(out, "|")
end)())lua";
}

// The raw strings above are split only to keep the lines short (adjacent literals join with no byte between).

// `text` with every `from` replaced by `to`.
inline std::string replaced(std::string text, const std::string &from, const std::string &to)
{
  for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
  {
    text.replace(at, from.size(), to);
  }
  return text;
}

} // namespace test_support
