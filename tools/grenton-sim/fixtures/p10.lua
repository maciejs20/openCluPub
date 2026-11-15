-- Pomiar P-10 na CLU220000001. Same odczyty, bez zapisu i bez execute.
-- Kazdy wiersz idzie przez logInfo. Nie ma zwrotu wartosci.

local FN = "p10_report"

local function pack_n(...)
  return { n = select("#", ...), ... }
end

local function show_values(packed)
  if packed.n == 0 then
    return "wynikow: 0"
  end
  local parts = {}
  local i = 1
  while i <= packed.n do
    local v = packed[i]
    local mt = ""
    if type(v) == "number" then
      if math.type ~= nil then
        mt = " math.type=" .. math.type(v)
      end
    end
    parts[i] = i .. ":" .. type(v) .. mt .. " tostring=" .. tostring(v)
    i = i + 1
  end
  return "wynikow: " .. packed.n .. " " .. table.concat(parts, " | ")
end

local function eval_case(label, fn)
  local caught = pack_n(pcall(fn))
  if not caught[1] then
    return label .. " = BLAD " .. tostring(caught[2])
  end
  local values = {}
  local i = 2
  while i <= caught.n do
    values[i - 1] = caught[i]
    i = i + 1
  end
  values.n = caught.n - 1
  return label .. " = " .. show_values(values)
end

local function case_maxinteger()
  return math.maxinteger
end

local function case_mininteger()
  return math.mininteger
end

local function case_one()
  return 1
end

local function case_one_half()
  return 1.5
end

local function case_small()
  return -0.004
end

local function case_two_pow_53()
  return 2 ^ 53
end

local function case_hex_plus()
  return 0x7fffffff + 1
end

local function case_idiv()
  return 7 // 2
end

local function case_div()
  return 3 / 2
end

local function case_text()
  return "a:b"
end

local function case_true()
  return true
end

local function case_nil()
  return nil
end

local function case_table()
  return {}
end

local function case_two_results()
  return 1, 2
end

local function case_error_x()
  error("x")
end

local function case_check_alive()
  return checkAlive()
end

local function case_uptime()
  return CLU220000001->Uptime
end

local function case_date()
  return CLU220000001->Date
end

local function case_state()
  return CLU220000001->State
end

function p10_report()
  local function add(text)
    logInfo(FN .. ": " .. text)
  end

  add("VERSION " .. tostring(_VERSION))
  add(eval_case("math.maxinteger", case_maxinteger))
  add(eval_case("math.mininteger", case_mininteger))
  add(eval_case("1", case_one))
  add(eval_case("1.5", case_one_half))
  add(eval_case("-0.004", case_small))
  add(eval_case("2^53", case_two_pow_53))
  add(eval_case("0x7fffffff+1", case_hex_plus))
  add(eval_case("7//2", case_idiv))
  add(eval_case("3/2", case_div))
  add(eval_case("a:b", case_text))
  add(eval_case("true", case_true))
  add(eval_case("nil", case_nil))
  add(eval_case("{}", case_table))
  add(eval_case("1,2", case_two_results))

  local loaded, syntax = load(")")
  if loaded ~= nil then
    add("skladnia ) = wczytalo sie")
  else
    add("skladnia ) = " .. tostring(syntax))
  end

  add(eval_case("error x", case_error_x))

  if checkAlive ~= nil then
    add(eval_case("checkAlive", case_check_alive))
  else
    add("checkAlive = brak funkcji")
  end

  add(eval_case("Uptime", case_uptime))
  add(eval_case("Date", case_date))
  add(eval_case("State", case_state))

  logInfo(FN .. ": KONIEC")
end

p10_report()
