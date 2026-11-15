-- P-19: odczyt jednego DIN, jednego DOUT i napięcia modulu IO1.
-- Nazwy z projektu OM. Same odczyty cech Value.
-- Wynik idzie przez logInfo.

local FN = "p19"

local function pack_n(...)
  return { n = select("#", ...), ... }
end

local function show_one(v)
  local mt = ""
  if type(v) == "number" then
    if math.type ~= nil then
      mt = " math.type=" .. math.type(v)
    end
  end
  return type(v) .. mt .. " tostring=" .. tostring(v)
end

local function eval_case(label, fn)
  local caught = pack_n(pcall(fn))
  if not caught[1] then
    logInfo(FN .. ": " .. label .. " = BLAD " .. tostring(caught[2]))
    return
  end
  logInfo(FN .. ": " .. label .. " = " .. show_one(caught[2]))
end

local function case_din_value()
  return CLU220000001->I_IO1_I1_PK200_L42led_sypWej->Value
end

local function case_dout_value()
  return CLU220000001->O_IO1_O1_ogrzSalon_CH1->Value
end

local function case_io_voltage()
  return CLU220000001->IO1_PowerSupplyVoltage_01->Value
end

eval_case("DIN I_IO1_I1 Value", case_din_value)
eval_case("DOUT O_IO1_O1 Value", case_dout_value)
eval_case("IO1 PowerSupplyVoltage Value", case_io_voltage)
logInfo(FN .. ": KONIEC")
