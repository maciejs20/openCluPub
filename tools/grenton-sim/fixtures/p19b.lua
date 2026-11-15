-- P-19b na CLU220000001. Same odczyty cech, ktorych panel nie mierzy.
-- Wynik idzie przez logInfo. Nie ma zwrotu wartosci.

local FN = "p19b"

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

local function case_use_cloud()
  return CLU220000001->UseCloud
end

local function case_cloud_connection()
  return CLU220000001->CloudConnection
end

local function case_bus_voltage()
  return CLU220000001->BusVoltage
end

local function case_voltage_frequency()
  return CLU220000001->VoltageFrequency
end

local function case_default_voltage()
  return CLU220000001->DefaultVoltageValue
end

local function case_local_time()
  return CLU220000001->LocalTime
end

local function case_firmware()
  return CLU220000001->FirmwareVersion
end

eval_case("UseCloud", case_use_cloud)
eval_case("CloudConnection", case_cloud_connection)
eval_case("BusVoltage", case_bus_voltage)
eval_case("VoltageFrequency", case_voltage_frequency)
eval_case("DefaultVoltageValue", case_default_voltage)
eval_case("LocalTime", case_local_time)
eval_case("FirmwareVersion", case_firmware)
logInfo(FN .. ": KONIEC")
