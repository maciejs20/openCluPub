-- FwType 00000003
-- FwVersion 00000203
-- HwType 00000013
-- HwVersion 00000001

--STORAGE
STO99999 = OBJECT:new(44, "STO99999")


-- setVar type support
_type = {}
CLU100000002 = OBJECT:new(0, 0xA4D0B2E, "CLU100000002")
-- NAME_CLU CLU100000002=CLU100000002

CLU521000634 = OBJECT:new(1, 0xA4D0C66, "CLU521000634")

TIM4527 = OBJECT:new(6, "TIM4527")
-- NAME_PERIPHERY timerTest=TIM4527

-- MODULES
mm_100000003 = OBJECT:new(2, 0x05f5e103, 0x1e, "05f5e103") -- 100000003 02 02
mm_100000006 = OBJECT:new(2, 0x05f5e106, 0x37, "05f5e106") -- 100000006 02 01
mm_56591441 = OBJECT:new(2, 0x035f8451, 0xff, "035f8451") -- 56591441 28 03
mm_56591442 = OBJECT:new(2, 0x035f8452, 0xff, "035f8452") -- 56591442 28 03
mm_56591443 = OBJECT:new(2, 0x035f8453, 0xff, "035f8453") -- 56591443 28 03
mm_56591444 = OBJECT:new(2, 0x035f8454, 0xff, "035f8454") -- 56591444 28 03
mm_56591445 = OBJECT:new(2, 0x035f8455, 0xff, "035f8455") -- 56591445 28 03
mm_56591446 = OBJECT:new(2, 0x035f8456, 0xff, "035f8456") -- 56591446 28 03
mm_56591447 = OBJECT:new(2, 0x035f8457, 0xff, "035f8457") -- 56591447 28 03
mm_56591448 = OBJECT:new(2, 0x035f8458, 0xff, "035f8458") -- 56591448 28 03
mm_56591449 = OBJECT:new(2, 0x035f8459, 0xff, "035f8459") -- 56591449 28 03
mm_56591450 = OBJECT:new(2, 0x035f845a, 0xff, "035f845a") -- 56591450 28 03
mm_56591451 = OBJECT:new(2, 0x035f845b, 0xff, "035f845b") -- 56591451 28 03
mm_56591452 = OBJECT:new(2, 0x035f845c, 0xff, "035f845c") -- 56591452 28 03
mm_56591453 = OBJECT:new(2, 0x035f845d, 0xff, "035f845d") -- 56591453 28 03
mm_56591454 = OBJECT:new(2, 0x035f845e, 0xff, "035f845e") -- 56591454 28 03
mm_56591455 = OBJECT:new(2, 0x035f845f, 0xff, "035f845f") -- 56591455 28 03
mm_56591456 = OBJECT:new(2, 0x035f8460, 0xff, "035f8460") -- 56591456 28 03
mm_56591457 = OBJECT:new(2, 0x035f8461, 0xff, "035f8461") -- 56591457 28 03
mm_56591458 = OBJECT:new(2, 0x035f8462, 0xff, "035f8462") -- 56591458 28 03
mm_56591459 = OBJECT:new(2, 0x035f8463, 0xff, "035f8463") -- 56591459 28 03
mm_56591460 = OBJECT:new(2, 0x035f8464, 0xff, "035f8464") -- 56591460 28 03

-- IO_MODULES
 DOU2101 = OBJECT:new(4, mm_100000003, 0, "DOU2101")
-- NAME_IO x100000003_DOUT_01=DOU2101
 DOU2102 = OBJECT:new(4, mm_100000003, 1, "DOU2102")
-- NAME_IO x100000003_DOUT_02=DOU2102
 DOU2103 = OBJECT:new(4, mm_100000003, 2, "DOU2103")
-- NAME_IO x100000003_DOUT_03=DOU2103
 DOU2104 = OBJECT:new(4, mm_100000003, 3, "DOU2104")
-- NAME_IO x100000003_DOUT_04=DOU2104
 DOU2105 = OBJECT:new(4, mm_100000003, 4, "DOU2105")
-- NAME_IO x100000003_DOUT_05=DOU2105
 DOU2106 = OBJECT:new(4, mm_100000003, 5, "DOU2106")
-- NAME_IO x100000003_DOUT_06=DOU2106
 DOU2107 = OBJECT:new(4, mm_100000003, 6, "DOU2107")
-- NAME_IO x100000003_DOUT_07=DOU2107
 DOU2108 = OBJECT:new(4, mm_100000003, 7, "DOU2108")
-- NAME_IO x100000003_DOUT_08=DOU2108
 DIN2201 = OBJECT:new(3, mm_100000003, 0, "DIN2201")
-- NAME_IO x100000003_DIN_01=DIN2201
 DIN2202 = OBJECT:new(3, mm_100000003, 1, "DIN2202")
-- NAME_IO x100000003_DIN_02=DIN2202
 DIN2203 = OBJECT:new(3, mm_100000003, 2, "DIN2203")
-- NAME_IO x100000003_DIN_03=DIN2203
 DIN2204 = OBJECT:new(3, mm_100000003, 3, "DIN2204")
-- NAME_IO x100000003_DIN_04=DIN2204
 DIN2205 = OBJECT:new(3, mm_100000003, 4, "DIN2205")
-- NAME_IO x100000003_DIN_05=DIN2205
 DIN2206 = OBJECT:new(3, mm_100000003, 5, "DIN2206")
-- NAME_IO x100000003_DIN_06=DIN2206
 DIN2207 = OBJECT:new(3, mm_100000003, 6, "DIN2207")
-- NAME_IO x100000003_DIN_07=DIN2207
 DIN2208 = OBJECT:new(3, mm_100000003, 7, "DIN2208")
-- NAME_IO x100000003_DIN_08=DIN2208
 POW2301 = OBJECT:new(12, mm_100000003, 0, "POW2301")
-- NAME_IO x100000003_PowerSupplyVoltage_01=POW2301
 DIN2401 = OBJECT:new(3, mm_100000006, 0, "DIN2401")
-- NAME_IO OW_hub_DIN_01=DIN2401
 DIN2402 = OBJECT:new(3, mm_100000006, 1, "DIN2402")
-- NAME_IO OW_hub_DIN_02=DIN2402
 POW2403 = OBJECT:new(12, mm_100000006, 0, "POW2403")
-- NAME_IO OW_hub_PowerSupplyVoltage_01=POW2403
 ONE2501 = OBJECT:new(23, mm_56591441, 0, "ONE2501")
-- NAME_IO OW_temp01=ONE2501
 ONE2502 = OBJECT:new(23, mm_56591442, 0, "ONE2502")
-- NAME_IO OW_temp02=ONE2502
 ONE2503 = OBJECT:new(23, mm_56591443, 0, "ONE2503")
-- NAME_IO OW_temp03=ONE2503
 ONE2504 = OBJECT:new(23, mm_56591444, 0, "ONE2504")
-- NAME_IO OW_temp04=ONE2504
 ONE2505 = OBJECT:new(23, mm_56591445, 0, "ONE2505")
-- NAME_IO OW_temp05=ONE2505
 ONE2506 = OBJECT:new(23, mm_56591446, 0, "ONE2506")
-- NAME_IO OW_temp06=ONE2506
 ONE2507 = OBJECT:new(23, mm_56591447, 0, "ONE2507")
-- NAME_IO OW_temp07=ONE2507
 ONE2508 = OBJECT:new(23, mm_56591448, 0, "ONE2508")
-- NAME_IO OW_temp08=ONE2508
 ONE2509 = OBJECT:new(23, mm_56591449, 0, "ONE2509")
-- NAME_IO OW_temp09=ONE2509
 ONE2510 = OBJECT:new(23, mm_56591450, 0, "ONE2510")
-- NAME_IO OW_temp10=ONE2510
 ONE2511 = OBJECT:new(23, mm_56591451, 0, "ONE2511")
-- NAME_IO OW_temp11=ONE2511
 ONE2512 = OBJECT:new(23, mm_56591452, 0, "ONE2512")
-- NAME_IO OW_temp12=ONE2512
 ONE2513 = OBJECT:new(23, mm_56591453, 0, "ONE2513")
-- NAME_IO OW_temp13=ONE2513
 ONE2514 = OBJECT:new(23, mm_56591454, 0, "ONE2514")
-- NAME_IO OW_temp14=ONE2514
 ONE2515 = OBJECT:new(23, mm_56591455, 0, "ONE2515")
-- NAME_IO OW_temp15=ONE2515
 ONE2516 = OBJECT:new(23, mm_56591456, 0, "ONE2516")
-- NAME_IO OW_temp16=ONE2516
 ONE2517 = OBJECT:new(23, mm_56591457, 0, "ONE2517")
-- NAME_IO OW_temp17=ONE2517
 ONE2518 = OBJECT:new(23, mm_56591458, 0, "ONE2518")
-- NAME_IO OW_temp18=ONE2518
 ONE2519 = OBJECT:new(23, mm_56591459, 0, "ONE2519")
-- NAME_IO OW_temp19=ONE2519
 ONE2520 = OBJECT:new(23, mm_56591460, 0, "ONE2520")
-- NAME_IO OW_temp20=ONE2520

tempTest = 0 -- number
_type["tempTest"] = "number"

function toboolean(value)
    local valueType = type(value)
    if valueType == "boolean" then
      return value
    elseif valueType == "number" then
      return value ~= 0
    elseif valueType == "string" then
      local numeric = tonumber(value)
      if numeric ~= nil then
         return numeric ~= 0
      elseif value == "false" then
         return false
      end
      return value and true
    elseif valueType == "nil" then
      return false
    end
    return value and true
end

function setVar(name, value)
    t = _type[name]
    if(t == "string") then
        _G[name] = tostring(value)
    elseif(t == "number") then
        _G[name] = tonumber(value)
    elseif(t == "boolean") then
        _G[name] = toboolean(value)
    else
        _G[name] = value
    end
end

function getVar(name)
	return _G[name]
end


function EventsFor_DIN2201_0()
	DOU2101:execute(0, 0)
end
DIN2201:add_event(0, EventsFor_DIN2201_0)

function EventsFor_DIN2202_3()
	DOU2102:execute(1, 5000)
	DOU2103:set(0, DIN2202:get(0))
end
DIN2202:add_event(3, EventsFor_DIN2202_3)

function EventsFor_DIN2203_4()
	DOU2104:execute(2, 0)
	CLU521000634:execute(0, "DOU4914:execute(0, \"x\")")
	DOU2105:set(0, -1.5)
end
DIN2203:add_event(4, EventsFor_DIN2203_4)

function EventsFor_DIN2401_1()
	DOU2106:execute(0, "on", nil, true, POW2301:get(1))
	sterujLed(nil)
	DOU2107:execute(0, 0x10)
	DOU2108:set(0, false)
end
DIN2401:add_event(1, EventsFor_DIN2401_1)

function EventsFor_ONE2501_0()
	setVar("tempTest", ONE2501:get(0))
end
ONE2501:add_event(0, EventsFor_ONE2501_0)

function EventsFor_POW2301_3()
	DOU2101:execute(2)
end
POW2301:add_event(3, EventsFor_POW2301_3)

function EventsFor_TIM4527_0()
	DOU2102:execute(0)
end
TIM4527:add_event(0, EventsFor_TIM4527_0)

function OnInit()

-- INIT_CLU_OBJECTS
DOU2101:set(1, 0)
ONE2501:set(1, 1)
ONE2502:set(1, 1)
ONE2503:set(1, 1)
ONE2504:set(1, 1)
ONE2505:set(1, 1)
ONE2506:set(1, 1)
ONE2507:set(1, 1)
ONE2508:set(1, 1)
ONE2509:set(1, 1)
ONE2510:set(1, 1)
ONE2511:set(1, 1)
ONE2512:set(1, 1)
ONE2513:set(1, 1)
ONE2514:set(1, 1)
ONE2515:set(1, 1)
ONE2516:set(1, 1)
ONE2517:set(1, 1)
ONE2518:set(1, 1)
ONE2519:set(1, 1)
ONE2520:set(1, 1)
TIM4527:set(0, 900)

	onInitScript(nil) -- CluOnInit
end

CLU100000002:add_event(0, OnInit)
STO99999:execute(4, "tempTest")
strTest = "abc" -- string
_type["strTest"] = "string"
STO99999:execute(2, "strTest")

function EventsFor_DIN2204_0()
	DOU2101:set(0, getVar("tempTest"))
	DOU2102:set(0, CLU521000634:execute(0, "DOU4914:get(0)"))
	DOU2103:execute(0, CLU100000002:get(2), strTest)
	setVar("strTest", CLU521000634:execute(0, "getVar(\"x\")"))
	DOU2104:set(0, DIN2204:get(0)+1)
end
DIN2204:add_event(0, EventsFor_DIN2204_0)
