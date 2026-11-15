// Wyjście descriptors.js: configTxt, configJson, diagnosticJson.
// Wygenerowane node z katalogu repozytorium (komentarz w teście).
inline constexpr char kTxt0[] =
    "00000000\r\n01020304\r\naa:bb:cc:dd:ee:ff\r\n00000003\r\n00000203\r\n00000013\r\n00000001\r\n";

inline constexpr char kTxt1[] =
    "00000000\r\n01020304\r\naa:bb:cc:dd:ee:ff\r\n00000003\r\n00000203\r\n00000013\r\n00000001\r\n0102030"
    "5:1e:02:02\r\n";

inline constexpr char kTxt48[] =
    "00000000\r\n01020304\r\naa:bb:cc:dd:ee:ff\r\n00000003\r\n00000203\r\n00000013\r\n00000001\r\n0000000"
    "1:1e:02:02\r\n00000002:1e:02:02\r\n00000003:1e:02:02\r\n00000004:1e:02:02\r\n00000005:1e:02:02\r\n00"
    "000006:1e:02:02\r\n00000007:1e:02:02\r\n00000008:1e:02:02\r\n00000009:1e:02:02\r\n0000000a:1e:02:02"
    "\r\n0000000b:1e:02:02\r\n0000000c:1e:02:02\r\n0000000d:1e:02:02\r\n0000000e:1e:02:02\r\n0000000f:1e:"
    "02:02\r\n00000010:1e:02:02\r\n00000011:1e:02:02\r\n00000012:1e:02:02\r\n00000013:1e:02:02\r\n0000001"
    "4:1e:02:02\r\n00000015:1e:02:02\r\n00000016:1e:02:02\r\n00000017:1e:02:02\r\n00000018:1e:02:02\r\n00"
    "000019:1e:02:02\r\n0000001a:1e:02:02\r\n0000001b:1e:02:02\r\n0000001c:1e:02:02\r\n0000001d:1e:02:02"
    "\r\n0000001e:1e:02:02\r\n0000001f:1e:02:02\r\n00000020:1e:02:02\r\n00000021:1e:02:02\r\n00000022:1e:"
    "02:02\r\n00000023:1e:02:02\r\n00000024:1e:02:02\r\n00000025:1e:02:02\r\n00000026:1e:02:02\r\n0000002"
    "7:1e:02:02\r\n00000028:1e:02:02\r\n00000029:1e:02:02\r\n0000002a:1e:02:02\r\n0000002b:1e:02:02\r\n00"
    "00002c:1e:02:02\r\n0000002d:1e:02:02\r\n0000002e:1e:02:02\r\n0000002f:1e:02:02\r\n00000030:1e:02:02"
    "\r\n";

inline constexpr char kCfg0[] = R"JSON({
  "sn": 16909060,
  "mac": "aa:bb:cc:dd:ee:ff",
  "hwType": 19,
  "hwVer": 1,
  "fwType": 3,
  "fwApiVer": 515,
  "fwVer": "5.15.12-2607",
  "status": "OK",
  "tfbusDevices": [],
  "zwaveDevices": []
}
)JSON";

inline constexpr char kCfg1[] = R"JSON({
  "sn": 16909060,
  "mac": "aa:bb:cc:dd:ee:ff",
  "hwType": 19,
  "hwVer": 1,
  "fwType": 3,
  "fwApiVer": 515,
  "fwVer": "5.15.12-2607",
  "status": "OK",
  "tfbusDevices": [
    {
      "sn": 16909061,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 258,
      "fwVer": "2.0.2",
      "status": "DETACHED"
    }
  ],
  "zwaveDevices": []
}
)JSON";

inline constexpr char kCfg48[] = R"JSON({
  "sn": 16909060,
  "mac": "aa:bb:cc:dd:ee:ff",
  "hwType": 19,
  "hwVer": 1,
  "fwType": 3,
  "fwApiVer": 515,
  "fwVer": "5.15.12-2607",
  "status": "OK",
  "tfbusDevices": [
    {
      "sn": 1,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 2,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 3,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 4,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 5,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 6,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 7,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 8,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 9,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 10,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 11,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 12,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 13,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 14,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 15,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 16,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 17,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 18,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 19,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 20,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 21,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 22,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 23,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 24,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 25,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 26,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 27,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 28,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 29,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 30,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 31,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 32,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 33,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 34,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 35,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 36,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 37,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 38,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 39,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 40,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 41,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 42,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 43,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 44,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 45,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 46,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 47,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "OK"
    },
    {
      "sn": 48,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2",
      "status": "DETACHED"
    }
  ],
  "zwaveDevices": []
}
)JSON";

inline constexpr char kDiag0[] = R"JSON({
  "sn": 16909060,
  "status": "OK",
  "ipAddress": "10.1.0.20",
  "cloudConn": false,
  "voltage": 24.719,
  "hwType": 19,
  "hwVer": 1,
  "fwType": 3,
  "fwApiVer": 515,
  "fwVer": "5.15.12-2607",
  "tfbusDiagnostic": [],
  "zwaveDiagnostic": []
}
)JSON";

inline constexpr char kDiag1[] = R"JSON({
  "sn": 16909060,
  "status": "OK",
  "ipAddress": "10.1.0.20",
  "cloudConn": false,
  "voltage": 24.719,
  "hwType": 19,
  "hwVer": 1,
  "fwType": 3,
  "fwApiVer": 515,
  "fwVer": "5.15.12-2607",
  "tfbusDiagnostic": [
    {
      "sn": 16909061,
      "status": "DETACHED",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 258,
      "fwVer": "2.0.2"
    }
  ],
  "zwaveDiagnostic": []
}
)JSON";

inline constexpr char kDiag48[] = R"JSON({
  "sn": 16909060,
  "status": "OK",
  "ipAddress": "10.1.0.20",
  "cloudConn": false,
  "voltage": 24.719,
  "hwType": 19,
  "hwVer": 1,
  "fwType": 3,
  "fwApiVer": 515,
  "fwVer": "5.15.12-2607",
  "tfbusDiagnostic": [
    {
      "sn": 1,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 2,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 3,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 4,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 5,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 6,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 7,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 8,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 9,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 10,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 11,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 12,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 13,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 14,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 15,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 16,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 17,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 18,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 19,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 20,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 21,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 22,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 23,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 24,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 25,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 26,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 27,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 28,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 29,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 30,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 31,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 32,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 33,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 34,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 35,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 36,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 37,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 38,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 39,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 40,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 41,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 42,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 43,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 44,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 45,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 46,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 47,
      "status": "OK",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    },
    {
      "sn": 48,
      "status": "DETACHED",
      "voltage": 24.0,
      "fails": 0,
      "banned": false,
      "hwType": 30,
      "hwVer": 1,
      "fwType": 2,
      "fwApiVer": 2,
      "fwVer": "2.0.2"
    }
  ],
  "zwaveDiagnostic": []
}
)JSON";
