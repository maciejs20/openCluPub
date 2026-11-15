#pragma once

// Shared vectors of the CLU object / RemoteClu core (lib/clu/clu_engine_core clu_object.h, remote_call.h), used by
// the Lua engine suite (test_clu_core_lua: the same input through the Vm) and the Lua-free core suite (test_clu_core)
// so both paths are compared with one expected text.  Native tests only, single-threaded.

#include <cstddef>
#include <cstdint>

namespace test_support
{

// Address of the panel in the req: text of the vectors.
inline constexpr const char *kRemoteOwnIp = "10.77.11.47";
// Address of the other CLU (10.0.0.1) as om.lua writes it in OBJECT:new(1, ...).
inline constexpr std::uint32_t kRemotePeerIp = 167772161u;

// One remote execute: body of execute(0, body), the session it gets (in vector order from a fresh engine), the
// whole req: text and the session life in ms.
struct RemoteVector
{
  const char *body;
  std::uint32_t session;
  const char *text;
  std::uint32_t life_ms;
};

// Bodies taken from the OM generated remote calls (CLUx:execute(0, "...")), read and write forms.
inline constexpr RemoteVector kRemoteVectors[] = {
    {"DOU1234:execute(0)", 1, "req:10.77.11.47:00000001:DOU1234:execute(0)", 10},
    {"DOU1234:get(0)", 2, "req:10.77.11.47:00000002:DOU1234:get(0)", 410},
    {"getVar(\"x\")", 3, "req:10.77.11.47:00000003:getVar(\"x\")", 410},
    {"DOU1234:set(0, 1)", 4, "req:10.77.11.47:00000004:DOU1234:set(0, 1)", 10},
    {"", 5, "req:10.77.11.47:00000005:", 10},
};
inline constexpr std::size_t kRemoteVectorCount = sizeof kRemoteVectors / sizeof kRemoteVectors[0];

// OnInit timing after a start stamped at 0 and SYSTEM.Init: host time of an advance and whether OnInit runs then.
struct OnInitVector
{
  std::uint32_t now_ms;
  bool runs;
};

inline constexpr OnInitVector kOnInitVectors[] = {
    {0, false},
    {99, false},
    {100, true},
    {200, false},
};
inline constexpr std::size_t kOnInitVectorCount = sizeof kOnInitVectors / sizeof kOnInitVectors[0];

// CLU object feature writes in order on a new CLU object: feature, argument, whether the setter replies the number 1
// (else nil) and the feature value read afterwards.
struct CluFeatureVector
{
  int feature;
  double arg;
  bool reply_one;
  double read;
};

inline constexpr CluFeatureVector kCluFeatureVectors[] = {
    {15, 199, true, 1000},  // ClientsPollInterval below 200 ms
    {15, 200, false, 200},  // the smallest taken
    {16, 10, true, 60},     // ClientsAliveTime 10 s or less
    {16, 11, false, 11},    // the smallest taken
    {28, 0.75, false, 0.75}, // bus sensitivity, any value
    {29, 24, false, 24},    // bus max above min
    {29, 22, false, 24},    // bus max not above min 23: ignored
    {30, 24.5, false, 23},  // bus min not below max 24: ignored
    {30, 20, false, 20},    // bus min below max
    {24, 1, false, 1},      // QoS 1 stored
    {24, 2, false, 1},      // QoS 2 changes nothing
    {24, 0, false, 0},      // QoS 0 stored
    {33, 1, false, 1},      // ZWaveRouting 1 stored
    {33, 2, false, 1},      // ZWaveRouting 2 changes nothing
};
inline constexpr std::size_t kCluFeatureVectorCount = sizeof kCluFeatureVectors / sizeof kCluFeatureVectors[0];

} // namespace test_support
