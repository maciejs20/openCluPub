#pragma once

// Shared vector of the Object Manager auto-refresh of the CLU window "Cechy wbudowane" (Z-746), used by the Lua
// engine suite (test_clu_object) and the static engine suite (test_static_engine): the same registration and the
// same expected client reports on both engines.  OM registers every readable embedded feature of the CLU interface
// XML (dialogs/c/A.java b(String): one {CLU<sn>,<index>} per feature, write-only ones skipped), repeats the
// registration every 55 s while auto-refresh is on (A.java r(): Timer 0 ms, then every 55000 ms) and takes every
// later `clientReport:<id>:{…}` on its port 4344 (utils/a.java run()) as the new values of all features, in order
// (A.java a(int, int, String[])).  The CLU sends a report on each client poll tick whose text changed
// (lClientClass_handlePollingTickEvent, useful-source.c:14219-14235; tick every ClientsPollInterval, 1000 ms by
// default, lLocalCluClass_Init useful-source.c:4621).  Pure C++, single-threaded native tests.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <unity.h>

#include "client_table.h"
#include "clu_model.h"
#include "clu_ZWAVE_2_ft00000003_fv203_ht00000013_hv00000001.h"

namespace test_support
{

namespace om_xml = grenton::gen::clu_ZWAVE_2_ft00000003_fv203_ht00000013_hv00000001;

// Client id OM draws for the window (utils/n.java: Random.nextInt(65534)); any value of that range.
inline constexpr std::uint32_t kOmClientId = 4711;
// OM's address in the vectors and its async report port (utils/a.java: I(cipher, 4344)).
inline constexpr const char *kOmIp = "10.0.0.2";
inline constexpr std::uint16_t kOmReportPort = 4344;
// Period of OM's re-registration while auto-refresh is on (A.java: v = 55000).
inline constexpr std::uint32_t kOmReRegisterMs = 55000;
// Client poll interval of the CLU after start (ClientsPollInterval default, lLocalCluClass_Init; clu_model.h).
inline constexpr std::uint32_t kCluPollMs = clu_objects::clu::kPollIntervalDefaultMs;

// Number of features OM registers for the CLU: every readable feature of the interface XML.
inline std::size_t om_clu_feature_count()
{
  std::size_t n = 0;
  for (const auto &f : om_xml::kFeatures)
  {
    n += f.can_get ? 1 : 0;
  }
  return n;
}

// The registration OM sends for CLU object `clu` (OMLCommand.buildGroupPoolCLUCommandFromOMLRequests, one frame:
// the CLU list stays below OM's 1300-character split), as client `id` at report port `port` (another OM window or
// another client: other values).
inline std::string om_clu_register(const char *clu, std::uint32_t id = kOmClientId,
                                   std::uint16_t port = kOmReportPort)
{
  std::string list;
  for (const auto &f : om_xml::kFeatures)
  {
    if (!f.can_get)
    {
      continue;
    }
    list += list.empty() ? "{" : ",{";
    list += clu;
    list += ",";
    list += std::to_string(f.index);
    list += "}";
  }
  return std::string("SYSTEM:clientRegister(\"") + kOmIp + "\"," + std::to_string(port) + "," + std::to_string(id) +
         ",{" + list + "})";
}

// OM's clientDestroy of the window (OMLCommand.buildDestroyCommand).
inline std::string om_clu_destroy()
{
  return std::string("SYSTEM:clientDestroy(\"") + kOmIp + "\"," + std::to_string(kOmReportPort) + "," +
         std::to_string(kOmClientId) + ")";
}

// Values of `text` when it is a report "clientReport:<id>:{…}" of `id`, split like OM's ClientReport (commas
// outside quotes and outside braces); empty when the text is no report of that id.
inline std::vector<std::string> om_report_values(std::string_view text, std::uint32_t id)
{
  const std::string head = "clientReport:" + std::to_string(id) + ":{";
  std::vector<std::string> values;
  if (text.size() < head.size() + 1 || text.substr(0, head.size()) != head || text.back() != '}')
  {
    return values;
  }
  const std::string_view body = text.substr(head.size(), text.size() - head.size() - 1);
  bool quoted = false;
  int depth = 0;
  std::size_t start = 0;
  for (std::size_t i = 0; i < body.size(); ++i)
  {
    const char c = body[i];
    if (c == '"')
    {
      quoted = !quoted;
    }
    else if (!quoted && c == '{')
    {
      depth += 1;
    }
    else if (!quoted && c == '}')
    {
      depth -= 1;
    }
    else if (!quoted && depth == 0 && c == ',')
    {
      values.emplace_back(body.substr(start, i - start));
      start = i + 1;
    }
  }
  values.emplace_back(body.substr(start));
  return values;
}

// Position of feature `index` in OM's registered list (the order of the interface XML); -1 when not registered.
inline int om_clu_position(int index)
{
  int pos = 0;
  for (const auto &f : om_xml::kFeatures)
  {
    if (!f.can_get)
    {
      continue;
    }
    if (f.index == index)
    {
      return pos;
    }
    pos += 1;
  }
  return -1;
}

// The OM auto-refresh on engine adapter `e` (members: `std::string ask(const std::string &)` the req: answer text,
// `void run_ms(std::uint32_t)` the engine clock and its loop advanced, `std::vector<std::string> poll()` the client
// reports sent since the last call, `const char *clu()` the CLU object name).  The registration answers the first
// report with every feature and the Uptime the engine itself reads; then each poll interval gives exactly one
// report, every one with all features and the Uptime one second later than the report before; OM's
// re-registration at 55 s answers a report and keeps them coming past the client life; clientDestroy answers the
// id and stops them.
template <class Engine> void check_om_auto_refresh(Engine &e)
{
  const std::size_t count = om_clu_feature_count();
  const int uptime_at = om_clu_position(0);
  const std::string uptime_get = std::string(e.clu()) + ":get(0)";
  const std::vector<std::string> first = om_report_values(e.ask(om_clu_register(e.clu())), kOmClientId);
  TEST_ASSERT_EQUAL_size_t(count, first.size());
  TEST_ASSERT_EQUAL_STRING(e.ask(uptime_get).c_str(), first[uptime_at].c_str());
  std::string previous = first[uptime_at];
  // Past one client life (kClientLife ticks): only the re-registration keeps the client alive.
  const std::uint32_t seconds = static_cast<std::uint32_t>(grenton::runtime::kClientLife) + 10;
  for (std::uint32_t s = 1; s <= seconds; ++s)
  {
    // OM's timer fires at 55 s; its answer is a report with the values of that moment: the same Uptime as the last
    // report or the next second.
    const bool reregistered = (s - 1) * kCluPollMs == kOmReRegisterMs;
    if (reregistered)
    {
      const std::vector<std::string> answer = om_report_values(e.ask(om_clu_register(e.clu())), kOmClientId);
      TEST_ASSERT_EQUAL_size_t(count, answer.size());
      const unsigned long at = std::stoul(answer[uptime_at]);
      TEST_ASSERT_TRUE(at == std::stoul(previous) || at == std::stoul(previous) + 1);
      previous = answer[uptime_at];
    }
    e.run_ms(kCluPollMs);
    const std::vector<std::string> sent = e.poll();
    // The first tick after a registration may fall in the same Uptime second as its answer: no change, no report
    // (the CLU sends only a changed text).  Every other tick sees the next second.
    if ((s == 1 || reregistered) && sent.empty())
    {
      continue;
    }
    TEST_ASSERT_EQUAL_size_t_MESSAGE(1, sent.size(), ("second " + std::to_string(s)).c_str());
    const std::vector<std::string> values = om_report_values(sent[0], kOmClientId);
    TEST_ASSERT_EQUAL_size_t(count, values.size());
    // Each report carries the next Uptime second: one tick per second, none skipped and none sent twice.
    TEST_ASSERT_EQUAL_STRING(std::to_string(std::stoul(previous) + 1).c_str(), values[uptime_at].c_str());
    previous = values[uptime_at];
  }
  TEST_ASSERT_EQUAL_STRING(std::to_string(kOmClientId).c_str(), e.ask(om_clu_destroy()).c_str());
  e.run_ms(2 * kCluPollMs);
  TEST_ASSERT_EQUAL_size_t(0, e.poll().size());
}

// Without OM's re-registration the client lives kClientLife poll ticks (fixed at registration, FUN_000cdab0 0x3c):
// a report on each of the first kClientLife - 1 ticks, the client dropped on the last one, nothing afterwards.
template <class Engine> void check_om_client_life(Engine &e)
{
  TEST_ASSERT_EQUAL_size_t(om_clu_feature_count(),
                           om_report_values(e.ask(om_clu_register(e.clu())), kOmClientId).size());
  // Every tick sees a new Uptime except possibly the first (same second as the registration, see above).
  const int life = grenton::runtime::kClientLife;
  int reports = 0;
  int last_tick = 0;
  for (int tick = 1; tick <= life + 2; ++tick)
  {
    e.run_ms(kCluPollMs);
    const std::size_t n = e.poll().size();
    TEST_ASSERT_TRUE_MESSAGE(n <= 1, ("tick " + std::to_string(tick)).c_str());
    reports += static_cast<int>(n);
    last_tick = n == 1 ? tick : last_tick;
  }
  TEST_ASSERT_EQUAL_INT(life - 1, last_tick);
  TEST_ASSERT_TRUE(reports >= life - 2);
}

// Clients registered on one engine, one per OM window or other client: more of them than one send batch of the
// firmware.
inline constexpr std::uint32_t kManyClients = 6;

// Every changed client gets its report on the same tick, also past the first send batch: the CLU sends the report of
// each client in one pass of the tick (lClientClass_handlePollingTickEvent, useful-source.c:14219-14235); none is
// held back for a later tick or lost.
template <class Engine> void check_reports_beyond_one_batch(Engine &e)
{
  for (std::uint32_t k = 0; k < kManyClients; ++k)
  {
    const std::uint32_t id = kOmClientId + k;
    const std::string answer = e.ask(om_clu_register(e.clu(), id, static_cast<std::uint16_t>(kOmReportPort + k)));
    TEST_ASSERT_EQUAL_size_t(om_clu_feature_count(), om_report_values(answer, id).size());
  }
  // The first tick may fall in the registration's Uptime second; from the second one on every client reports.
  e.run_ms(kCluPollMs);
  e.poll();
  for (int s = 2; s <= 5; ++s)
  {
    e.run_ms(kCluPollMs);
    const std::vector<std::string> sent = e.poll();
    TEST_ASSERT_EQUAL_size_t_MESSAGE(kManyClients, sent.size(), ("second " + std::to_string(s)).c_str());
    for (std::uint32_t k = 0; k < kManyClients; ++k)
    {
      TEST_ASSERT_EQUAL_size_t(om_clu_feature_count(), om_report_values(sent[k], kOmClientId + k).size());
    }
  }
}

} // namespace test_support
