// Native tests of the static engine executor (lib/clu/clu_static_engine, LITE stage 10): project load in the CLU
// order with the synthetic KC868 project of the stage 8 fixture (test/native/clu/test_static_script/kc868_*.lua), the
// dispatch loop over the module logic (DIN press and click to DOUT switch, ONEW range event to an action, OnInit
// actions), the remote CLU call with its session life and OnNoResponse, req: answers equal to the shared vectors and
// the engine's own objects, client reports, the anomaly list, the refused loads (missing files, no memory), the event
// queue places of bound events, the KC868-A8 project as OM uploaded it to the board (module report burst, OM's bodies)
// and an end-to-end run of the production om.lua (skipped when absent).  A fake platform keeps files, clock and memory.
// Run: bash .claude/skills/openclu-coding/test.sh test_static_engine

#include <unity.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "../../support/om_clu_refresh.h"
#include "../../support/om_project.h"
#include "clu_emergency.h"
#include "io8.h"
#include "static_engine.h"
#include "storage_store.h"
#include "tftp_server.h"

#include "../../support/clubridge_bodies.h"
#include "../../support/req_vectors.h"

using namespace grenton::static_engine;
namespace ss = grenton::static_script;
namespace io8 = module_logic::io8;

namespace
{

// Enum to int for the assertions.
template <typename E> int ei(E v)
{
  return static_cast<int>(v);
}

// Reads a whole file ("" when missing).
std::string read_file(const std::string &path)
{
  std::ifstream f(path, std::ios::binary);
  if (!f.good())
  {
    return std::string();
  }
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}

// Path of a file of the stage 8 fixture directory.
std::string fixture(const char *name)
{
  std::string path = __FILE__;
  const auto slash = path.find_last_of("/\\");
  return (slash == std::string::npos ? std::string() : path.substr(0, slash + 1)) + "../test_static_script/" + name;
}

// The fake firmware: files of volume a:, the clock, the module list, sent remote calls, settings and log hooks, and
// an allocator that can refuse a named block.
struct FakePlatform
{
  std::map<std::string, std::string> files;
  std::uint32_t now = 1000;
  std::int64_t epoch = 0;
  bool missing_module = false;
  bool remote_ok = true;
  std::vector<std::pair<std::uint32_t, std::string>> remote;
  std::vector<std::uint32_t> sessions;
  std::string fail_block;
  int blocks = 0;
  bool config_txt = true;
  int bad_main = 0;
  int ntp_stores = 0;
  std::int64_t zone = -1;
  std::string console;
  std::vector<std::string> log;
  bool logs_on = false;
  // Uptime of the CLU status from the clock (like the firmware) instead of the fixed 77 s of the older cases.
  bool live_uptime = false;
  // This read of OM.LUA (1 = the first of the load) delivers half the file and fails like a mid-file read error.
  int om_read_fails_at = 0;
  int om_reads = 0;

  // The hook table over this object.
  Platform platform()
  {
    Platform p;
    p.ctx = this;
    p.allocate = [](void *ctx, std::size_t n, const char *name) -> void *
    {
      FakePlatform &f = *static_cast<FakePlatform *>(ctx);
      if (!f.fail_block.empty() && f.fail_block == name)
      {
        return nullptr;
      }
      f.blocks += 1;
      return std::calloc(1, n);
    };
    p.release = [](void *ctx, void *ptr)
    {
      static_cast<FakePlatform *>(ctx)->blocks -= 1;
      std::free(ptr);
    };
    p.read_file = [](void *ctx, const char *name, void (*sink)(void *, std::string_view), void *s)
    {
      FakePlatform &f = *static_cast<FakePlatform *>(ctx);
      const auto it = f.files.find(name);
      if (it == f.files.end())
      {
        return false;
      }
      if (std::strcmp(name, "OM.LUA") == 0 && ++f.om_reads == f.om_read_fails_at)
      {
        sink(s, std::string_view(it->second).substr(0, it->second.size() / 2));
        return false;
      }
      // Chunks of 256 bytes like the firmware glue reads the file store.
      for (std::size_t at = 0; at < it->second.size(); at += 256)
      {
        sink(s, std::string_view(it->second).substr(at, 256));
      }
      return true;
    };
    p.now_ms = [](void *ctx) { return static_cast<FakePlatform *>(ctx)->now; };
    p.module_known = [](void *ctx, std::uint32_t, std::uint32_t)
    { return !static_cast<FakePlatform *>(ctx)->missing_module; };
    p.module_type = [](void *, std::uint8_t hw) -> const char *
    {
      switch (hw)
      {
      case 0x1e: return "IO_MODULE_DIN_8";
      case 0x37: return "DIGITAL_INPUT_MINI_FM";
      case 0xff: return "ONE_WIRE";
      default: return nullptr;
      }
    };
    p.send_remote = [](void *ctx, std::uint32_t ip, std::uint32_t session, const char *body)
    {
      FakePlatform &f = *static_cast<FakePlatform *>(ctx);
      f.remote.emplace_back(ip, body);
      f.sessions.push_back(session);
      return f.remote_ok;
    };
    p.status_input = [](void *ctx, grenton::runtime::clu_object::StatusInput &in)
    {
      const FakePlatform &f = *static_cast<const FakePlatform *>(ctx);
      in.firmware = "05.15.24-2635";
      in.has_uptime = true;
      in.uptime_s = f.live_uptime ? f.now / 1000 : 77;
      in.ntp_server = "pool.ntp.org";
      in.time_zone = 3;
    };
    p.clock = [](void *ctx, std::int64_t &epoch, std::uint32_t &uptime)
    {
      FakePlatform &f = *static_cast<FakePlatform *>(ctx);
      epoch = f.epoch;
      uptime = f.now / 1000;
      return true;
    };
    p.log_enabled = [](void *ctx) { return static_cast<FakePlatform *>(ctx)->logs_on; };
    p.log_append = [](void *ctx, const char *text, std::size_t n)
    {
      static_cast<FakePlatform *>(ctx)->log.emplace_back(text, n);
      return true;
    };
    p.log_read = [](void *ctx, char *buf, std::size_t cap, std::size_t &len)
    {
      FakePlatform &f = *static_cast<FakePlatform *>(ctx);
      std::string all;
      for (const std::string &e : f.log)
      {
        all += e + "\r\n";
      }
      len = all.size();
      std::memcpy(buf, all.data(), all.size() < cap ? all.size() : cap);
      return !f.log.empty();
    };
    p.console = [](void *ctx, const char *text) { static_cast<FakePlatform *>(ctx)->console = text; };
    p.set_wall_time = [](void *, double) { return true; };
    p.store_time = [](void *ctx, const char *ntp, std::int64_t zone)
    {
      FakePlatform &f = *static_cast<FakePlatform *>(ctx);
      f.ntp_stores += ntp != nullptr ? 1 : 0;
      f.zone = zone >= 0 ? zone : f.zone;
      return true;
    };
    p.set_telnet_level = [](void *, bool, std::int8_t) {};
    p.config_txt_opens = [](void *ctx) { return static_cast<FakePlatform *>(ctx)->config_txt; };
    p.bad_main_at_init = [](void *ctx) { static_cast<FakePlatform *>(ctx)->bad_main += 1; };
    return p;
  }
};

// Sizes of the KC868-A8 spec (Z-719) and the engine tuning.
Sizes kc868_sizes()
{
  Sizes s;
  s.objects = 80;
  s.anomalies = 64;
  s.text_step = 64;
  s.text_max = 700;
  s.wait_text = 64;
  s.waits = 8;
  s.line_bytes = 512;
  s.queue = 32;
  s.events_per_pass = 128;
  s.report_max = 4096;
  return s;
}

// The output of every DOUT write (io8 output hook): the last (sn, number, level) and the count.
int s_out_calls = 0;
std::uint8_t s_out_number = 0xFF;
std::int32_t s_out_level = -1;

// Output hook of the module logic.
void on_output(std::uint32_t, std::uint8_t number, std::int32_t level)
{
  s_out_calls += 1;
  s_out_number = number;
  s_out_level = level;
}

// A loaded engine over the fake platform (the synthetic KC868 project with an empty user.lua by default).
struct Rig
{
  FakePlatform f;
  Engine e;
  char out[ss::kReqAnswerCap] = {};
  std::vector<char> body;

  // The fixture files and the engine configured; `load` loads at once.
  explicit Rig(bool load = true, const Sizes &sizes = kc868_sizes())
  {
    f.files["MAIN.LUA"] = read_file(fixture("kc868_main.lua"));
    f.files["OM.LUA"] = read_file(fixture("kc868_om.lua"));
    f.files["USER.LUA"] = "-- empty\n";
    e.configure(sizes, f.platform());
    if (load)
    {
      TEST_ASSERT_TRUE(e.load(f.now));
    }
  }

  // Index of object `name` (fails the test when missing).
  int slot(const char *name)
  {
    const std::uint16_t i = ss::find_object(e.program(), name);
    TEST_ASSERT_NOT_EQUAL_MESSAGE(ss::kNone, i, name);
    return i;
  }

  // Advances the clock by `ms` in passes of 100 ms.
  void run(std::uint32_t ms)
  {
    for (std::uint32_t t = 0; t < ms; t += 100)
    {
      f.now += 100;
      e.poll_outputs(f.now);
      e.step(f.now);
    }
  }

  // Answers `text` (the answer text, or "<none>").
  std::string ask(const std::string &text)
  {
    body.assign(text.begin(), text.end());
    body.push_back('\0');
    const ReqResult r = e.answer(body.data(), text.size(), out);
    return r.answered ? std::string(out, r.len) : std::string("<none>");
  }

  // Number of anomalies of `kind` in the program.
  int anomalies(ss::AnomalyKind kind)
  {
    return ss::count_of(e.program(), kind);
  }
};


// The static engine as the adapter of the shared OM auto-refresh vectors (om_clu_refresh.h): the CLU object of the
// KC868 fixture, the rig clock, and the client poll in batches of 4 after every 100 ms pass like the firmware loop
// (send step after the engine step), its reports kept until poll().
struct StaticRefreshRig
{
  Rig &r;
  std::vector<std::string> sent;

  // Name of the CLU object of the fixture om.lua.
  const char *clu() const { return "CLU100000002"; }

  // The answer text of `text`, or "<none>".
  std::string ask(const std::string &text) { return r.ask(text); }

  // Advances the rig by `ms` in 100 ms passes, each followed by the client poll.
  void run_ms(std::uint32_t ms)
  {
    for (std::uint32_t t = 0; t < ms; t += 100)
    {
      r.run(100);
      // Batches of 4 like the firmware send step, until a batch is not full.
      ClientReport out[4];
      int n = 4;
      while (n == 4)
      {
        n = r.e.poll_clients(out, 4);
        for (int i = 0; i < n; ++i)
        {
          sent.emplace_back(out[i].text, out[i].len);
        }
      }
    }
  }

  // The reports of the passes since the last call.
  std::vector<std::string> poll()
  {
    std::vector<std::string> texts;
    texts.swap(sent);
    return texts;
  }
};

} // namespace

// Module logic state of the io8 core: one allocation for the KC868 slot count, a fresh state per test.
void setUp()
{
  io8::set_slot_count(80);
  io8::allocate();
  io8::set_output_cb(&on_output);
  io8::reset_state();
  grenton::runtime::storage_store::clear();
  grenton::runtime::storage_store::set_budget(64u * 1024u);
  s_out_calls = 0;
  s_out_number = 0xFF;
  s_out_level = -1;
}

// Nothing to release (the io8 arrays stay, like on the board).
void tearDown() {}

// The load in the CLU order: every object of the fixed set in a slot (the full set, CLU, remote CLU, Storage and the
// virtual timer: 66), the OnInit binding found, the checkAlive id, OnInit not run yet (ready only after it).
void test_load_counts_and_ready_after_on_init()
{
  Rig r;
  TEST_ASSERT_EQUAL_UINT16(66, r.e.program().objects);
  TEST_ASSERT_EQUAL_UINT16(21, ss::body_length(r.e.program(), static_cast<std::uint16_t>(r.slot("CLU100000002")),
                                                ss::kOnInitEvent));
  TEST_ASSERT_EQUAL_STRING("05f5e102", r.e.program().check_alive);
  TEST_ASSERT_TRUE(r.e.loaded());
  TEST_ASSERT_FALSE(r.e.ready());
  TEST_ASSERT_EQUAL_INT(ei(Kind::Dout), ei(r.e.slot(r.slot("DOU2101"))->kind));
  TEST_ASSERT_EQUAL_INT(ei(Kind::Supply), ei(r.e.slot(r.slot("POW2403"))->kind));
  TEST_ASSERT_EQUAL_INT(ei(Kind::OneWire), ei(r.e.slot(r.slot("ONE2520"))->kind));
  TEST_ASSERT_EQUAL_UINT32(0x05f5e103u, r.e.slot(r.slot("DIN2208"))->sn);
  // Before OnInit the firmware drops the frame (route_req); the engine itself answers.
  TEST_ASSERT_EQUAL_STRING("05f5e102", r.ask("checkAlive()").c_str());
  r.run(100);
  TEST_ASSERT_TRUE(r.e.ready());
  TEST_ASSERT_EQUAL_UINT32(0x0A4D0B2Eu, r.e.declared_clu_ip());
}

// OnInit actions: the sets of INIT_CLU_OBJECTS run once after the first timer step (DOUT StatisticState, ONEW
// Threshold), the virtual timer's line and onInitScript did nothing (anomalies), a second step runs nothing again.
void test_on_init_actions()
{
  Rig r;
  TEST_ASSERT_EQUAL_STRING("1", r.ask("ONE2501:get(1)").c_str()); // Threshold 1.0 before OnInit (l1WireClass_Init)
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("1", r.ask("ONE2520:get(1)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", r.ask("DOU2101:get(1)").c_str());
  TEST_ASSERT_TRUE(r.anomalies(ss::AnomalyKind::UserCall) >= 2); // sterujLed and onInitScript
  TEST_ASSERT_TRUE(r.anomalies(ss::AnomalyKind::VirtualObject) >= 2);
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().action_errors);
}

// A DIN press of DI1 raises OnValueChange: its binding switches DOU2101 on (module report on the next tick); the
// release switches it off again (a click is two changes).
void test_din_click_switches_dout()
{
  Rig r;
  r.run(100);
  r.e.apply_din_input(0x05f5e103u, 0, true);
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("1", r.ask("DIN2201:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", r.ask("DOU2101:get(0)").c_str());
  TEST_ASSERT_EQUAL_UINT8(0, s_out_number);
  TEST_ASSERT_EQUAL_INT32(1, s_out_level);
  r.e.apply_din_input(0x05f5e103u, 0, false);
  r.run(200);
  TEST_ASSERT_EQUAL_STRING("0", r.ask("DOU2101:get(0)").c_str());
  TEST_ASSERT_EQUAL_INT32(0, s_out_level);
}

// A short press (800 ms) of DI2 raises OnShortPress: DOU2102 SwitchOn(5000) and DOU2103 takes DIN2202's Value (0
// after the release); the timed SwitchOn returns DOU2102 to 0 after five seconds.
void test_short_press_timed_switch_on()
{
  Rig r;
  r.run(100);
  r.e.apply_din_input(0x05f5e103u, 1, true);
  r.run(800);
  r.e.apply_din_input(0x05f5e103u, 1, false);
  r.run(200);
  TEST_ASSERT_EQUAL_STRING("1", r.ask("DOU2102:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", r.ask("DOU2103:get(0)").c_str());
  r.run(5200);
  TEST_ASSERT_EQUAL_STRING("0", r.ask("DOU2102:get(0)").c_str());
}

// The remote CLU call of DIN2203 OnLongPress: the text sent verbatim to 10.77.12.102, the body waits; without a
// resp: within the session life (10 ms) OnNoResponse and the rest of the body (DOU2105 set -1.5: off) runs.
void test_remote_execute_waits_then_no_response()
{
  Rig r;
  r.run(100);
  r.e.raise(r.slot("DIN2203"), 4);
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_size_t(1, r.f.remote.size());
  TEST_ASSERT_EQUAL_UINT32(0x0A4D0C66u, r.f.remote[0].first);
  TEST_ASSERT_EQUAL_STRING("DOU4914:execute(0, \"x\")", r.f.remote[0].second.c_str());
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().remote_failed);
  r.f.now += 9;
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().remote_failed);
  r.f.now += 1;
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_UINT32(1, r.e.counters().remote_failed);
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().action_errors);
}

// A resp: of the session within its life lets the body go on without OnNoResponse; a send that fails gives "error"
// at once and the body goes on (counted as failed); a second session number follows the first.
void test_remote_execute_reply_and_failed_send()
{
  Rig r;
  r.run(100);
  r.e.raise(r.slot("DIN2203"), 4);
  r.e.step(r.f.now);
  r.e.deliver_remote(r.f.sessions[0], "nil");
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().remote_failed);
  r.f.remote_ok = false;
  r.e.raise(r.slot("DIN2203"), 4);
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_UINT32(1, r.e.counters().remote_failed);
  TEST_ASSERT_EQUAL_UINT32(r.f.sessions[0] + 1, r.f.sessions[1]);
}

// Every waiting place taken: a further body with a remote call is dropped and counted (no coroutine in the Lua
// engine); a body without one still runs.
void test_remote_waits_full_drops_body()
{
  Sizes s = kc868_sizes();
  s.waits = 1;
  Rig r(true, s);
  r.run(100);
  r.e.raise(r.slot("DIN2203"), 4);
  r.e.raise(r.slot("DIN2203"), 4);
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_size_t(1, r.f.remote.size());
  TEST_ASSERT_EQUAL_UINT32(1, r.e.counters().events_dropped);
}

// ONEW_SENSOR: a project binding OnOutOfRange (3) of a sensor to a DOUT; the identity and a reading above MaxValue
// raise it and the action switches the output on.
void test_onew_range_event_runs_action()
{
  Rig r(false);
  std::string om = r.f.files["OM.LUA"];
  om += "\nfunction EventsFor_ONE2502_3()\n\tDOU2108:execute(1, 0)\nend\nONE2502:add_event(3, EventsFor_ONE2502_3)\n";
  r.f.files["OM.LUA"] = om;
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("ONE2502:set(3, 30)").c_str()); // MaxValue 30.0
  module_logic::one_wire::Report rep;
  rep.has_ident = true;
  rep.hub_sn = 0x05f5e106u;
  rep.sensor_sn = 0x12345678u;
  rep.has_value = true;
  rep.hundredths = 3550;
  r.e.apply_one_wire(0x035f8452u, rep, 20);
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("35.50", r.ask("ONE2502:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", r.ask("DOU2108:get(0)").c_str());
}

// OnInit due while the queue is full: its entries wait for room instead of being dropped, so after the queue drained
// OnInit ran (ONE2520 Threshold) and the engine is ready, with no event dropped.
void test_on_init_waits_for_queue_room()
{
  Sizes s = kc868_sizes();
  s.queue = 2;
  s.events_per_pass = 1;
  Rig r(true, s);
  r.e.raise(r.slot("DIN2201"), 0);
  r.e.raise(r.slot("DIN2201"), 0);
  const std::uint32_t before = r.e.counters().events_dropped;
  r.run(1000);
  TEST_ASSERT_TRUE(r.e.ready());
  TEST_ASSERT_EQUAL_STRING("1", r.ask("ONE2520:get(1)").c_str());
  TEST_ASSERT_EQUAL_UINT32(before, r.e.counters().events_dropped);
}

// Only an event with a body takes a queue place (Z-728): with a queue of two places, three raises of the bound DIN2201
// OnChange before a pass keep two and drop one; raises of the unbound DIN2202 OnChange take no place and drop nothing.
void test_queue_keeps_places_for_bound_events()
{
  Sizes s = kc868_sizes();
  s.queue = 2;
  Rig r(true, s);
  r.run(300);
  const std::uint32_t before = r.e.counters().events_dropped;
  for (int i = 0; i < 5; ++i)
  {
    r.e.raise(r.slot("DIN2202"), 0);
  }
  TEST_ASSERT_EQUAL_UINT32(before, r.e.counters().events_dropped);
  r.e.raise(r.slot("DIN2201"), 0);
  r.e.raise(r.slot("DIN2201"), 0);
  TEST_ASSERT_EQUAL_UINT32(before, r.e.counters().events_dropped);
  r.e.raise(r.slot("DIN2201"), 0);
  TEST_ASSERT_EQUAL_UINT32(before + 1, r.e.counters().events_dropped);
}

// The KC868-A8 project as OM 1.14 uploaded it to the board (CRLF, 43 objects, only OnInit bound, 9 ONEW_SENSOR on the
// DIGITAL_INPUT_MINI_FM hub): the load counts of the board log, then the module reports of the board's first pass
// (every sensor's identity and reading, the ten DIN levels, the supply report) and OnInit drop no event (the board
// logged "static events dropped (total 7)" per load, Z-728) and the engine is ready.
void test_board_project_report_burst_drops_nothing()
{
  Rig r(false);
  // The two fixtures keep the CRLF line ends of the files as Object Manager sent them to the board (the file hygiene
  // test allows them, test/scripts/file_hygiene/run.sh).
  r.f.files["OM.LUA"] = read_file(fixture("kc868_board_om.lua"));
  r.f.files["MAIN.LUA"] = read_file(fixture("kc868_board_main.lua"));
  r.f.files["USER.LUA"] = "";
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
  const ss::Program &p = r.e.program();
  TEST_ASSERT_EQUAL_UINT16(43, p.objects);
  TEST_ASSERT_EQUAL_UINT16(0, p.vars);
  TEST_ASSERT_EQUAL_UINT16(1, p.events);
  TEST_ASSERT_EQUAL_UINT16(147, p.actions);
  const std::uint32_t sensors[9] = {0xb23bc7b4u, 0xb1a69ff4u, 0xb1f6e98cu, 0xb1e4e1b2u, 0x613839f2u,
                                    0xb2378896u, 0xb1e7079eu, 0xb2332ad1u, 0xb1c445dfu};
  for (const std::uint32_t sn : sensors)
  {
    module_logic::one_wire::Report rep;
    rep.has_ident = true;
    rep.hub_sn = 0x486c1f5eu;
    rep.sensor_sn = sn;
    rep.has_value = true;
    rep.hundredths = 2900;
    r.e.apply_one_wire(sn, rep, 20);
  }
  for (std::uint8_t i = 0; i < 8; ++i)
  {
    r.e.apply_din_input(0x486c1f5du, i, true);
  }
  r.e.apply_din_input(0x486c1f5eu, 0, true);
  r.e.apply_din_input(0x486c1f5eu, 1, true);
  r.e.report_supply(2400);
  r.run(300);
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().events_dropped);
  TEST_ASSERT_TRUE(r.e.ready());
  TEST_ASSERT_EQUAL_STRING("29", r.ask("ONE0981:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("230", r.ask("CLU1215045468:get(21)").c_str()); // OnInit's DefaultVoltageValue
}

// The bodies OM 1.14 sends to this board (om.log of 2026-10-19, OM classes OMLCommand and dialogs.c.A, Z-728 note): the
// CLU window's clientRegister of its 34 readable features and its clientDestroy, the storage use fetch, a DOUT window
// register and the SwitchOn / SwitchOff calls; every one is answered with the CLU's text.
void test_board_project_om_bodies()
{
  Rig r(false);
  r.f.files["OM.LUA"] = read_file(fixture("kc868_board_om.lua"));
  r.f.files["MAIN.LUA"] = read_file(fixture("kc868_board_main.lua"));
  r.f.files["USER.LUA"] = "";
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
  r.run(300);
  TEST_ASSERT_EQUAL_STRING("486c1f5c", r.ask("checkAlive()").c_str());
  std::string list;
  const int features[] = {0, 1, 2, 3, 5, 6, 7, 8, 9, 10, 11, 12, 13, 15, 16, 17, 18,
                          19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35};
  for (const int f : features)
  {
    list += (list.empty() ? "{CLU1215045468," : ",{CLU1215045468,") + std::to_string(f) + "}";
  }
  const std::string report = r.ask("SYSTEM:clientRegister(\"10.77.11.196\",4344,4711,{" + list + "})");
  TEST_ASSERT_EQUAL_STRING("clientReport:4711:{", report.substr(0, 19).c_str());
  TEST_ASSERT_TRUE(report.find(",\"05.15.24-2635\",") != std::string::npos);
  TEST_ASSERT_TRUE(report.find(",true,false,50,230,") != std::string::npos); // UseCloud .. DefaultVoltageValue
  TEST_ASSERT_EQUAL_STRING("4711", r.ask("SYSTEM:clientDestroy(\"10.77.11.196\",4344,4711)").c_str());
  TEST_ASSERT_EQUAL_STRING("values:{0}", r.ask("SYSTEM:fetchValues({{STO99999,1}})").c_str());
  TEST_ASSERT_EQUAL_STRING("clientReport:12:{0,0,0,0}",
                           r.ask("SYSTEM:clientRegister(\"10.77.11.196\",4344,12,{{DOU5013,0},{DOU5013,1},"
                                 "{DOU5013,2},{DOU5013,6}})")
                               .c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("DOU5013:execute(1, 0)").c_str());
  r.run(100); // the module reports the new output state on its next tick
  TEST_ASSERT_EQUAL_STRING("1", r.ask("DOU5013:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("DOU5013:execute(2, 0)").c_str());
  // Switch / SwitchOn / SwitchOff without the time: a call error like luaL_checkinteger (Z-843); the output stays.
  TEST_ASSERT_EQUAL_STRING("<none>", r.ask("DOU5013:execute(1)").c_str());
  TEST_ASSERT_EQUAL_STRING("<none>", r.ask("DOU5013:execute(0)").c_str());
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("0", r.ask("DOU5013:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("DOU5013:execute(7)").c_str());
  TEST_ASSERT_EQUAL_STRING("12", r.ask("SYSTEM:clientDestroy(\"10.77.11.196\",4344,12)").c_str());
}

// The hub limit: a sensor new on a hub that already carries `limit` sensors is not taken (hub_accepts).
void test_onew_hub_limit()
{
  Rig r;
  module_logic::one_wire::Report rep;
  rep.has_ident = true;
  rep.hub_sn = 0x05f5e106u;
  rep.sensor_sn = 1;
  r.e.apply_one_wire(0x035f8451u, rep, 1);
  rep.sensor_sn = 2;
  r.e.apply_one_wire(0x035f8452u, rep, 1);
  TEST_ASSERT_EQUAL_STRING(std::to_string(0x05f5e106u).c_str(), r.ask("ONE2501:get(5)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", r.ask("ONE2502:get(5)").c_str());
}

// req: answers of the engine equal the shared vectors for every body that names none of the vector objects
// (literals, refusals, lengths); the engine's own objects answer as the Lua engine would.
void test_req_vectors_without_objects()
{
  Rig r;
  r.run(100);
  const test_support::VectorSet set = test_support::load_req_vectors();
  int checked = 0;
  for (const test_support::Vector &v : set.vectors)
  {
    bool names_object = v.body.find("checkAlive") != std::string::npos || v.body.find("SYSTEM") != std::string::npos ||
                        v.body.find("getVar") != std::string::npos || v.report_max != 0 || set.names_var(v.body);
    for (const test_support::VecObject &o : set.objects)
    {
      names_object = names_object || v.body.find(o.name) != std::string::npos;
    }
    if (names_object || v.kind == test_support::VecKind::Reject)
    {
      continue;
    }
    char msg[64];
    std::snprintf(msg, sizeof msg, "req_vectors.txt line %d", v.line);
    const std::string got = r.ask(v.body);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(v.kind == test_support::VecKind::Answer ? v.expect.c_str() : "<none>",
                                     got.c_str(), msg);
    ++checked;
  }
  TEST_ASSERT_TRUE(checked >= 20);
}

// The cluBridge bodies verbatim through Engine::answer (Z-854): discovery lists the fixture's objects of the wanted
// prefixes in byte order, health answers the checkAlive id and "?" for each of the 40 names the fixture has not.
void test_req_clubridge_bodies()
{
  Rig r;
  r.run(100);
  const std::string names = "names:DIN2201,DIN2202,DIN2203,DIN2204,DIN2205,DIN2206,DIN2207,DIN2208,DIN2401,DIN2402,"
                            "DOU2101,DOU2102,DOU2103,DOU2104,DOU2105,DOU2106,DOU2107,DOU2108,ONE2501,ONE2502,"
                            "ONE2503,ONE2504,ONE2505,ONE2506,ONE2507,ONE2508,ONE2509,ONE2510,ONE2511,ONE2512,"
                            "ONE2513,ONE2514,ONE2515,ONE2516,ONE2517,ONE2518,ONE2519,ONE2520";
  TEST_ASSERT_EQUAL_STRING(names.c_str(), r.ask(test_support::clubridge_names_body()).c_str());
  std::string expect = "health:05f5e102";
  for (int i = 0; i < 40; ++i)
  {
    expect += "|?";
  }
  TEST_ASSERT_EQUAL_STRING(expect.c_str(), r.ask(test_support::clubridge_health_body()).c_str());
}

// The engine's objects: checkAlive, Storage (Z-704: UsedSpace of the empty store "0", values:{0}, Erase nil, Keys
// with the registered variable, a Set answers nil), getVar of a declared variable (its start value), the CLU firmware
// and uptime, a DOUT without a value yet, the module object's Connected, a set that the CLU refuses with a Lua error
// (no answer).
void test_req_engine_objects()
{
  Rig r;
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("05f5e102", r.ask("checkAlive()").c_str());
  TEST_ASSERT_EQUAL_STRING("0", r.ask("STO99999:get(1)").c_str());
  TEST_ASSERT_EQUAL_STRING("values:{0}", r.ask("SYSTEM:fetchValues({{STO99999,1}})").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("STO99999:execute(3,1)").c_str());
  // tempTest is registered (om.lua STO99999:execute(4, ...)): the Erase runs a poll round that stores it again, an
  // integer box without a value text (Storage_GetKeyList has no branch for type 3).
  TEST_ASSERT_EQUAL_STRING("{{\"tempTest\",}}", r.ask("STO99999:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("{{\"tempTest\",}}", r.ask("STO99999:set(0, 5)").c_str()); // Keys set = get (Z-846)
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("STO99999:set(1, 5)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("STO99999:execute(0, \"k\", 1)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", r.ask("getVar(\"tempTest\")").c_str());
  TEST_ASSERT_EQUAL_STRING("05.15.24-2635", r.ask("CLU100000002:get(17)").c_str());
  TEST_ASSERT_EQUAL_STRING("77", r.ask("CLU100000002:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", r.ask("CLU100000002:get(2)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", r.ask("DOU2104:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("true", r.ask("mm_100000003:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("<none>", r.ask("DOU2104:set(0, \"x\")").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("DOU2104:set(0, \"1\")").c_str());
  TEST_ASSERT_EQUAL_STRING("1", r.ask("CLU100000002:set(15, 100)").c_str());
  TEST_ASSERT_EQUAL_UINT32(1, r.e.counters().req.unanswered[ei(ss::NoAnswer::CallError)]); // DOU2104:set(0, "x")
}

// Typed cells of the elements (Z-844, like the Lua plugins): VoltageType low byte, HoldDelay int32 of the number,
// DistributedLogicGroup uint32, Load a float cell, wrong argument types a call error.
void test_typed_cells()
{
  Rig r;
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("DOU2104:set(3, 257)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", r.ask("DOU2104:get(3)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("DIN2201:set(2, 1500.7)").c_str());
  TEST_ASSERT_EQUAL_STRING("1500", r.ask("DIN2201:get(2)").c_str());
  TEST_ASSERT_EQUAL_STRING("<none>", r.ask("DIN2201:set(3, \"abc\")").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("DIN2201:set(6, -1)").c_str());
  TEST_ASSERT_EQUAL_STRING("4294967295", r.ask("DIN2201:get(6)").c_str());
  TEST_ASSERT_EQUAL_STRING("<none>", r.ask("DOU2104:set(6, 1.5)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("DOU2104:set(2, 3)").c_str());
  TEST_ASSERT_EQUAL_STRING("3", r.ask("DOU2104:get(2)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", r.ask("DIN2201:get(5)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", r.ask("POW2301:get(8)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("POW2301:set(7, 4)").c_str());
  TEST_ASSERT_EQUAL_STRING("4", r.ask("POW2301:get(7)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("POW2301:set(1, 4)").c_str());
}

// A module object missing from the panel's module list: Connected false and CLU State 6 (status_leds_get_mode).
void test_module_missing_state()
{
  Rig r(false);
  r.f.missing_module = true;
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
  r.run(100);
  TEST_ASSERT_TRUE(r.e.module_missing());
  TEST_ASSERT_EQUAL_STRING("false", r.ask("mm_100000006:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("6", r.ask("CLU100000002:get(2)").c_str());
}

// Refused bodies are counted with the last text for the dashboard (A-104).
void test_req_refused_counted()
{
  Rig r;
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("<none>", r.ask("if x then y end").c_str());
  TEST_ASSERT_EQUAL_STRING("<none>", r.ask("TIM4527:get(0)").c_str());
  const Counters &c = r.e.counters();
  TEST_ASSERT_EQUAL_UINT32(1, c.req.refused[ei(ss::AnomalyKind::Unsupported)]);
  TEST_ASSERT_EQUAL_UINT32(1, c.req.refused[ei(ss::AnomalyKind::VirtualObject)]);
  TEST_ASSERT_TRUE(c.has_refused);
  TEST_ASSERT_EQUAL_STRING("TIM4527:get(0)", c.last_refused);
  TEST_ASSERT_EQUAL_INT(ei(ss::AnomalyKind::VirtualObject), ei(c.last_refused_kind));
}

// Z-722: no read of the fixed set fails: every object of the project (every kind) answers get(f) for every f.
void test_reads_never_fail()
{
  Rig r;
  r.run(100);
  for (std::uint16_t i = 0; i < r.e.program().objects; ++i)
  {
    for (int f = 0; f < 256; ++f)
    {
      ss::Value v;
      TEST_ASSERT_TRUE(r.e.call_get(i, static_cast<std::uint8_t>(f), v));
    }
  }
}

// Z-746: OM's auto-refresh of the CLU embedded features on the static engine (shared vector om_clu_refresh.h).
void test_om_clu_auto_refresh_reports()
{
  Rig r;
  r.f.epoch = 1760000000;
  r.f.live_uptime = true;
  StaticRefreshRig rig{r, {}};
  rig.run_ms(100);
  rig.poll();
  test_support::check_om_auto_refresh(rig);
}

// Z-746: more changed clients than one send batch all get their report on the same tick (static engine).
void test_om_clu_reports_beyond_one_batch()
{
  Rig r;
  r.f.epoch = 1760000000;
  r.f.live_uptime = true;
  StaticRefreshRig rig{r, {}};
  rig.run_ms(100);
  rig.poll();
  test_support::check_reports_beyond_one_batch(rig);
}

// Z-746: a poll without an output (no buffer, no room) hands out nothing and keeps the pass with its due tick for
// the next poll with room, which gets the changed report.
void test_poll_without_output_keeps_the_pass()
{
  Rig r;
  r.f.live_uptime = true;
  r.run(100);
  ClientReport out[4];
  r.e.poll_clients(out, 4);
  TEST_ASSERT_EQUAL_size_t(test_support::om_clu_feature_count(),
                           test_support::om_report_values(r.ask(test_support::om_clu_register("CLU100000002")),
                                                          test_support::kOmClientId).size());
  r.run(2000);
  TEST_ASSERT_EQUAL_INT(0, r.e.poll_clients(nullptr, 4));
  TEST_ASSERT_EQUAL_INT(0, r.e.poll_clients(out, 0));
  TEST_ASSERT_EQUAL_INT(1, r.e.poll_clients(out, 4));
  TEST_ASSERT_EQUAL_INT(0, r.e.poll_clients(out, 4));
}

// Z-746: the client of OM's CLU list ends after its life without the 55 s re-registration (static engine).
void test_om_clu_client_life()
{
  Rig r;
  r.f.epoch = 1760000000;
  r.f.live_uptime = true;
  StaticRefreshRig rig{r, {}};
  rig.run_ms(100);
  rig.poll();
  test_support::check_om_client_life(rig);
}

// clientRegister: the first report answered and kept; a changed DIN gives a new report at the next client poll
// tick of the CLU timer; an unchanged one gives nothing; clientDestroy removes the client.
void test_client_reports()
{
  Rig r;
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("clientReport:7:{0,1}",
                           r.ask("SYSTEM:clientRegister(\"10.0.0.9\",4344,7,{{DIN2201,0},{ONE2501,1}})").c_str());
  TEST_ASSERT_EQUAL_INT(1, r.e.client_count());
  ClientReport out[4];
  r.run(1000);
  TEST_ASSERT_EQUAL_INT(0, r.e.poll_clients(out, 4));
  r.e.apply_din_input(0x05f5e103u, 0, true);
  r.run(1000);
  TEST_ASSERT_EQUAL_INT(1, r.e.poll_clients(out, 4));
  TEST_ASSERT_EQUAL_STRING("10.0.0.9", out[0].ip);
  TEST_ASSERT_EQUAL_UINT16(4344, out[0].port);
  TEST_ASSERT_EQUAL_STRING("clientReport:7:{1,1}", std::string(out[0].text, out[0].len).c_str());
  TEST_ASSERT_EQUAL_STRING("7", r.ask("SYSTEM:clientDestroy(\"10.0.0.9\",4344,7)").c_str());
  TEST_ASSERT_EQUAL_INT(0, r.e.client_count());
}

// A new load drops the clients (the CLU drops them with its Lua state) and frees nothing twice.
void test_reload_drops_clients_and_keeps_memory_flat()
{
  Rig r;
  r.run(100);
  r.ask("SYSTEM:clientRegister(\"10.0.0.9\",4344,7,{{DIN2201,0}})");
  const int blocks = r.f.blocks;
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
  TEST_ASSERT_EQUAL_INT(0, r.e.client_count());
  TEST_ASSERT_TRUE(r.f.blocks <= blocks);
}

// The anomaly list of the KC868 project: user call, user variable, virtual object lines with their file and line.
void test_anomalies_listed()
{
  Rig r;
  const ss::Program &p = r.e.program();
  TEST_ASSERT_TRUE(p.anomalies > 0);
  bool sterujled = false;
  for (std::uint16_t i = 0; i < p.anomalies; ++i)
  {
    const ss::Anomaly &a = p.t.anomalies[i];
    sterujled = sterujled || (a.kind == ss::AnomalyKind::UserCall && a.file == ss::File::Om && a.line == 187);
  }
  TEST_ASSERT_TRUE(sterujled);
  TEST_ASSERT_EQUAL_INT(0, r.anomalies(ss::AnomalyKind::UserVariable));
  TEST_ASSERT_EQUAL_INT(0, r.anomalies(ss::AnomalyKind::Unsupported)); // the expression argument runs (P-47)
  TEST_ASSERT_EQUAL_INT(0, r.anomalies(ss::AnomalyKind::ModuleType));
}

// An element of a module the board does not run (ANALOG_DIN, hw 0x19) is the ModuleType anomaly at its line and a
// stub (get answers nil).
void test_module_type_anomaly()
{
  Rig r(false);
  std::string om = r.f.files["OM.LUA"];
  om += "mm_99 = OBJECT:new(2, 0x00000063, 0x19, \"00000063\")\nANA1 = OBJECT:new(12, mm_99, 0, \"ANA1\")\n";
  r.f.files["OM.LUA"] = om;
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
  TEST_ASSERT_EQUAL_INT(1, r.anomalies(ss::AnomalyKind::ModuleType));
  TEST_ASSERT_EQUAL_INT(ei(Kind::None), ei(r.e.slot(r.slot("ANA1"))->kind));
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("ANA1:get(0)").c_str());
}

// user.lua (A-101, decision d): missing with `require "user"` → one MissingFile anomaly, the project does not run
// (the CLU's require fails and main.lua stops before om.lua); with statements → one UserScript anomaly.
void test_user_lua_missing_and_with_statements()
{
  Rig r(false);
  r.f.files.erase("USER.LUA");
  TEST_ASSERT_FALSE(r.e.load(r.f.now));
  TEST_ASSERT_EQUAL_INT(ei(LoadFailure::MissingUser), ei(r.e.failure()));
  TEST_ASSERT_EQUAL_INT(1, r.anomalies(ss::AnomalyKind::MissingFile));
  TEST_ASSERT_EQUAL_UINT16(0, r.e.program().objects);
  TEST_ASSERT_EQUAL_UINT16(0, r.e.program().anomalies); // no pool: only the counts stay
  TEST_ASSERT_FALSE(r.e.loaded());
  r.f.files["USER.LUA"] = "function sterujLed(x)\nend\n";
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
  TEST_ASSERT_EQUAL_INT(1, r.anomalies(ss::AnomalyKind::UserScript));
  TEST_ASSERT_EQUAL_INT(0, r.anomalies(ss::AnomalyKind::MissingFile));
}

// main.lua or om.lua missing: the start fails with its own reason and one MissingFile anomaly; the emergency state
// then answers checkAlive "emergency" for the default script and nothing for another one.
void test_missing_main_and_emergency()
{
  Rig r(false);
  r.f.files.erase("MAIN.LUA");
  TEST_ASSERT_FALSE(r.e.load(r.f.now));
  TEST_ASSERT_EQUAL_INT(ei(LoadFailure::MissingMain), ei(r.e.failure()));
  r.e.enter_emergency(true, r.f.now);
  // req: readiness 3000 ms after the emergency start, strict (l_local_clu_is_ready, Z-833).
  TEST_ASSERT_TRUE(r.e.emergency());
  TEST_ASSERT_FALSE(r.e.ready());
  r.f.now += 3000;
  TEST_ASSERT_FALSE(r.e.ready());
  r.f.now += 1;
  TEST_ASSERT_TRUE(r.e.ready());
  TEST_ASSERT_EQUAL_STRING("emergency", r.ask("checkAlive()").c_str());
  TEST_ASSERT_EQUAL_STRING("<none>", r.ask("DOU2101:get(0)").c_str());
  r.e.enter_emergency(false, r.f.now);
  TEST_ASSERT_EQUAL_STRING("<none>", r.ask("checkAlive()").c_str());
  r.f.files["MAIN.LUA"] = read_file(fixture("kc868_main.lua"));
  r.f.files.erase("OM.LUA");
  TEST_ASSERT_FALSE(r.e.load(r.f.now));
  TEST_ASSERT_EQUAL_INT(ei(LoadFailure::MissingOm), ei(r.e.failure()));
}

// A read of om.lua that fails in any of the three passes of the load fails the load, never a truncated project (Z-892).
void test_om_read_failure_in_any_pass_fails_the_load()
{
  for (int pass = 1; pass <= 3; ++pass)
  {
    Rig r(false);
    r.f.om_read_fails_at = pass;
    TEST_ASSERT_FALSE(r.e.load(r.f.now));
    TEST_ASSERT_EQUAL_INT(ei(LoadFailure::MissingOm), ei(r.e.failure()));
  }
  // The same rig loads with no failing read: the three passes are all there are.
  Rig ok(false);
  ok.f.om_read_fails_at = 4;
  TEST_ASSERT_TRUE(ok.e.load(ok.f.now));
}

// Reader of one file text that copies by the Reader contract (tftp::read_span), like the firmware's file store reader.
class TextReader : public tftp::Reader
{
public:
  // Serves `text` (kept by the caller).
  explicit TextReader(const std::string &text) : text_(text) {}
  // Size of the text.
  std::size_t size() const override { return text_.size(); }
  // Copies up to `len` bytes from `offset`.
  std::size_t read(std::size_t offset, std::uint8_t *dst, std::size_t len) override
  {
    const std::size_t n = tftp::read_span(text_.size(), offset, len);
    std::memcpy(dst, text_.data() + offset, n);
    return n;
  }
  // Nothing to release.
  void close() override {}

private:
  const std::string &text_;
};

// The emergency check of the firmware glue over `text`: 64 B asked at every offset until the end, each piece fed to
// the default text check (src/grenton/lite/load.cpp emergency_is_default).
bool default_script_read_back(const std::string &text)
{
  TextReader reader(text);
  clu_emergency::DefaultScriptCheck check;
  std::uint8_t buf[64];
  std::size_t at = 0;
  while (at < reader.size())
  {
    const std::size_t got = reader.read(at, buf, sizeof buf);
    if (got == 0)
    {
      break;
    }
    check.feed(reinterpret_cast<const char *>(buf), got);
    at += got;
  }
  return check.matches();
}

// No project on a fresh board (no MAIN.LUA, KC868-A8 log of 2026-10-19): the default a:\EMERGNCY.LUA (113 B, not a
// multiple of the 64 B pieces) read back through a contract reader is the CLU default text, so the emergency state
// answers checkAlive "emergency" like the Lua engine running that file (test_script_load); a changed or cut file
// is not the default text.
void test_no_project_answers_check_alive()
{
  Rig r(false);
  r.f.files.erase("MAIN.LUA");
  TEST_ASSERT_FALSE(r.e.load(r.f.now));
  TEST_ASSERT_EQUAL_INT(ei(LoadFailure::MissingMain), ei(r.e.failure()));
  const std::string file(clu_emergency::kDefaultScript, sizeof clu_emergency::kDefaultScript - 1);
  TEST_ASSERT_EQUAL_size_t(113, file.size());
  const bool is_default = default_script_read_back(file);
  TEST_ASSERT_TRUE(is_default);
  r.e.enter_emergency(is_default, r.f.now);
  TEST_ASSERT_EQUAL_STRING("emergency", r.ask("checkAlive()").c_str());
  const std::string changed = file + "-- x\r\n";
  TEST_ASSERT_FALSE(default_script_read_back(changed));
  TEST_ASSERT_FALSE(default_script_read_back(file.substr(0, 64)));
}

// A block that cannot be taken refuses the project (NoMemory), nothing crashes; the next load with memory runs.
void test_no_memory_refuses_project()
{
  Rig r(false);
  for (const char *block : {"static line", "static names", "static pool", "static objects"})
  {
    r.f.fail_block = block;
    TEST_ASSERT_FALSE_MESSAGE(r.e.load(r.f.now), block);
    TEST_ASSERT_EQUAL_INT_MESSAGE(ei(LoadFailure::NoMemory), ei(r.e.failure()), block);
    TEST_ASSERT_EQUAL_STRING("<none>", r.ask("checkAlive()").c_str());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, r.f.blocks, block); // every block of the failed load went back
    r.e.step(r.f.now);
  }
  r.f.fail_block.clear();
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
}

// SYSTEM.Init without a:\CONFIG.TXT: the bad main.lua rule of the CLU is asked once.
void test_system_init_config_check()
{
  Rig r(false);
  r.f.config_txt = false;
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
  TEST_ASSERT_EQUAL_INT(1, r.f.bad_main);
}

// The supply report after the first pass: 24.0 V on both PowerSupplyVoltage objects, once per load.
void test_supply_report_once()
{
  Rig r;
  r.e.step(r.f.now);
  TEST_ASSERT_TRUE(r.e.take_supply_report());
  TEST_ASSERT_FALSE(r.e.take_supply_report());
  r.e.report_supply(2400);
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("24", r.ask("POW2301:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("24", r.ask("POW2403:get(0)").c_str());
}

// The CLU log: AddToLog without a:\LOGS.ON goes to the console line; with it to a:\LOG.TXT, read back by Log (1).
void test_clu_log()
{
  Rig r;
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("CLU100000002:execute(0, \"abc\")").c_str());
  TEST_ASSERT_EQUAL_STRING("Log PRINT ONLY: [abc]", r.f.console.c_str());
  r.f.logs_on = true;
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
  r.run(100);
  r.ask("CLU100000002:execute(0, \"x1\")");
  TEST_ASSERT_EQUAL_STRING("x1\r\n", r.ask("CLU100000002:get(1)").c_str());
}

// End to end with om.lua and main.lua of OPENCLU_OM_PROJECT_DIR (skipped without it): the load ends without a
// crash, every count stays within the board tables, OnInit and some timer steps run, a req: is answered.
void test_production_project_bounded()
{
  const std::string om = test_support::om_project_file("om.lua");
  const std::string main = test_support::om_project_file("main.lua");
  if (om.empty() || main.empty())
  {
    TEST_IGNORE_MESSAGE(test_support::kOmProjectSkip);
  }
  Rig r(false);
  r.f.files["OM.LUA"] = om;
  r.f.files["MAIN.LUA"] = main;
  r.e.load(r.f.now);
  const ss::Program &p = r.e.program();
  const Sizes s = kc868_sizes();
  TEST_ASSERT_TRUE(p.objects <= s.objects);
  TEST_ASSERT_TRUE(p.anomalies <= s.anomalies);
  TEST_ASSERT_EQUAL_UINT16(p.t.record_cap, p.record_bytes); // the pool holds exactly the records
  TEST_ASSERT_TRUE(ss::count_of(p, ss::AnomalyKind::TableFull) > 0);
  r.run(3000);
  TEST_ASSERT_TRUE(r.e.queue_peak() <= s.queue);
  TEST_ASSERT_NOT_EQUAL(0, std::strlen(p.check_alive));
  TEST_ASSERT_EQUAL_STRING(p.check_alive, r.ask("checkAlive()").c_str());
}

// The shared vectors that name a user variable (and the undeclared "x"), in file order, against the executor with the
// vector variables declared in om.lua like OM writes them: the answers of the Lua engine (test_req_vectors).
void test_req_vectors_variables()
{
  const test_support::VectorSet set = test_support::load_req_vectors();
  Rig r(false);
  r.f.files["OM.LUA"] += test_support::vector_vars_om(set);
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
  r.run(100);
  int checked = 0;
  for (const test_support::Vector &v : set.vectors)
  {
    if (!set.names_var(v.body) || v.kind == test_support::VecKind::None)
    {
      continue;
    }
    char msg[64];
    std::snprintf(msg, sizeof msg, "req_vectors.txt line %d", v.line);
    const std::string got = r.ask(v.body);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(v.kind == test_support::VecKind::Answer ? v.expect.c_str() : "<none>",
                                     got.c_str(), msg);
    ++checked;
  }
  TEST_ASSERT_TRUE(checked >= 24);
}

// Events a req: raises run before its answer, like the Lua engine (Z-909, op. 2026-11-05: CLU fidelity): a Storage
// set raises OnChange, whose body sets a user variable that the very next body reads without an engine pass.
void test_req_events_run_before_answer()
{
  Rig r(false);
  std::string om = r.f.files["OM.LUA"];
  om += "\nfunction EventsFor_STO99999_0()\n\tsetVar(\"tempTest\", 7)\nend\n"
        "STO99999:add_event(0, EventsFor_STO99999_0)\n";
  r.f.files["OM.LUA"] = om;
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("0", r.ask("getVar(\"tempTest\")").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("STO99999:execute(0, \"k\", 1)").c_str());
  TEST_ASSERT_EQUAL_STRING("7", r.ask("getVar(\"tempTest\")").c_str());
}

// User variables: the start value of the declaration, setVar of an event body with the number conversion (ONEW
// Value through tonumber), a client report of a "name" entry that follows the variable.
void test_variables_init_set_and_report()
{
  Rig r;
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("0", r.ask("getVar(\"tempTest\")").c_str());
  TEST_ASSERT_EQUAL_STRING("abc", r.ask("strTest").c_str());
  TEST_ASSERT_EQUAL_STRING("clientReport:9:{0,\"abc\"}",
                           r.ask("SYSTEM:clientRegister(\"10.0.0.9\",4344,9,{\"tempTest\",\"strTest\"})").c_str());
  ClientReport out[4];
  r.run(1000);
  TEST_ASSERT_EQUAL_INT(0, r.e.poll_clients(out, 4));
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("setVar(\"tempTest\", \"21.5\")").c_str());
  r.run(1000);
  TEST_ASSERT_EQUAL_INT(1, r.e.poll_clients(out, 4));
  TEST_ASSERT_EQUAL_STRING("clientReport:9:{21.50,\"abc\"}", std::string(out[0].text, out[0].len).c_str());
  // ONE2501 OnValueChange: setVar("tempTest", ONE2501:get(0)), the sensor's Value (0 before a reading).
  r.e.raise(r.slot("ONE2501"), 0);
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_STRING("-255", r.ask("tempTest").c_str()); // the sensor Value before its first reading
}

// setVar("strTest", <n times 'a'>) through a req: body; true when answered nil.
bool set_text(Rig &r, std::size_t n)
{
  return r.ask("setVar(\"strTest\", \"" + std::string(n, 'a') + "\")") == "nil";
}

// Operator decision 2026-10-19 (P-45): the buffer of "abc" is 64 B; 63 characters fit, 64 grow it to 128, 200 to
// 256 (the old block freed), a shorter text keeps 256 (never shrunk), 1000 characters reach the 700 B bound: cut to
// 699 and counted.  The global `t` of the setVar helper takes its own blocks first (the baseline).
void test_variable_text_growth()
{
  Rig r;
  r.run(100);
  TEST_ASSERT_TRUE(set_text(r, 63));
  const std::size_t base = r.e.text_bytes();
  const int blocks = r.f.blocks;
  TEST_ASSERT_EQUAL_STRING(std::string(63, 'a').c_str(), r.ask("strTest").c_str());
  TEST_ASSERT_TRUE(set_text(r, 64));
  TEST_ASSERT_EQUAL_size_t(base + 128, r.e.text_bytes());
  TEST_ASSERT_EQUAL_INT(blocks + 1, r.f.blocks);
  TEST_ASSERT_EQUAL_STRING(std::string(64, 'a').c_str(), r.ask("strTest").c_str());
  TEST_ASSERT_TRUE(set_text(r, 200));
  TEST_ASSERT_EQUAL_size_t(base + 256, r.e.text_bytes());
  TEST_ASSERT_EQUAL_INT(blocks + 1, r.f.blocks);
  TEST_ASSERT_TRUE(set_text(r, 10));
  TEST_ASSERT_EQUAL_size_t(base + 256, r.e.text_bytes());
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().text_cut);
  TEST_ASSERT_TRUE(set_text(r, 1000));
  TEST_ASSERT_EQUAL_size_t(base + 700, r.e.text_bytes());
  TEST_ASSERT_EQUAL_STRING(std::string(699, 'a').c_str(), r.ask("strTest").c_str());
  TEST_ASSERT_EQUAL_UINT32(1, r.e.counters().text_cut);
  // A new load frees every grown block.
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
  TEST_ASSERT_EQUAL_size_t(0, r.e.text_bytes());
}

// A growth without memory keeps the old 64 B buffer: the text is cut to 63 and counted, nothing crashes.
void test_variable_text_growth_fails()
{
  Rig r;
  r.run(100);
  TEST_ASSERT_TRUE(set_text(r, 1)); // the global `t` has its buffer now
  r.f.fail_block = "static var text";
  TEST_ASSERT_TRUE(set_text(r, 100));
  TEST_ASSERT_EQUAL_STRING(std::string(63, 'a').c_str(), r.ask("strTest").c_str());
  TEST_ASSERT_EQUAL_UINT32(1, r.e.counters().text_cut);
  r.f.fail_block.clear();
  TEST_ASSERT_TRUE(set_text(r, 100));
  TEST_ASSERT_EQUAL_STRING(std::string(100, 'a').c_str(), r.ask("strTest").c_str());
}

// A waiting body's text grows like a variable's (P-45): a 300-character reply for setVar("strTest", <remote>) of the
// DIN2204 body arrives whole (the 64 B wait text grew), nothing cut.
void test_wait_text_growth()
{
  Rig r;
  r.run(100);
  r.e.raise(r.slot("DIN2204"), 0);
  r.e.step(r.f.now);
  r.e.deliver_remote(r.f.sessions[0], "1");
  r.run(100);
  TEST_ASSERT_EQUAL_size_t(2, r.f.remote.size());
  const std::string reply(300, 'r');
  r.e.deliver_remote(r.f.sessions[1], reply);
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_STRING(reply.c_str(), r.ask("strTest").c_str());
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().text_cut);
}

// Globals om.lua does not declare (P-46) in event bodies: getVar("fresh") reads nil (setVar of nil creates nothing),
// setVar creates "copy", an expression reads it, a client "name" entry registered before the global existed sees its
// value; the Storage registers it once it has a value and stores it at the next poll.
void test_undeclared_global_in_body()
{
  Rig r(false);
  r.f.files["OM.LUA"] += "function EventsFor_DIN2201_1()\n"
                         "\tsetVar(\"fresh\", getVar(\"fresh\"))\n"
                         "\tsetVar(\"copy\", 7)\n"
                         "\tsetVar(\"fresh\", copy*2)\n"
                         "end\n"
                         "DIN2201:add_event(1, EventsFor_DIN2201_1)\n";
  TEST_ASSERT_TRUE(r.e.load(r.f.now));
  TEST_ASSERT_EQUAL_INT(0, r.anomalies(ss::AnomalyKind::UserVariable));
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("clientReport:5:{nil}",
                           r.ask("SYSTEM:clientRegister(\"10.0.0.9\",4344,5,{\"fresh\"})").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("fresh").c_str());
  r.e.raise(r.slot("DIN2201"), 1);
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().action_errors);
  TEST_ASSERT_EQUAL_STRING("14", r.ask("getVar(\"fresh\")").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("t").c_str());
  ClientReport out[2];
  r.run(1000);
  TEST_ASSERT_EQUAL_INT(1, r.e.poll_clients(out, 2));
  TEST_ASSERT_EQUAL_STRING("clientReport:5:{14}", std::string(out[0].text, out[0].len).c_str());
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("STO99999:execute(4, \"fresh\")").c_str());
  r.run(2000);
  TEST_ASSERT_TRUE(r.ask("STO99999:get(0)").find("\"fresh\"") != std::string::npos);
}

// A value of another CLU as an argument (Z-740 (3)): the action sends the read, the body waits; the reply "1" is the
// argument of DOU2102 Value, the body goes on in CLU order and parks again at the setVar of a remote getVar; the
// reply text becomes the variable's value.
void test_remote_value_argument_reply()
{
  Rig r;
  r.run(100);
  r.e.raise(r.slot("DIN2204"), 0);
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_size_t(1, r.f.remote.size());
  TEST_ASSERT_EQUAL_STRING("DOU4914:get(0)", r.f.remote[0].second.c_str());
  TEST_ASSERT_EQUAL_STRING("0", r.ask("DOU2102:get(0)").c_str());
  r.e.deliver_remote(r.f.sessions[0], "1");
  r.run(100);
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().action_errors);
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().remote_failed);
  TEST_ASSERT_EQUAL_size_t(2, r.f.remote.size());
  r.run(100); // the module output follows on the next pass
  TEST_ASSERT_EQUAL_STRING("1", r.ask("DOU2102:get(0)").c_str());
  TEST_ASSERT_EQUAL_size_t(2, r.f.remote.size());
  TEST_ASSERT_EQUAL_STRING("getVar(\"x\")", r.f.remote[1].second.c_str());
  r.e.deliver_remote(r.f.sessions[1], "hello");
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_STRING("hello", r.ask("getVar(\"strTest\")").c_str());
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().remote_failed);
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().action_errors);
}

// No reply within the session life of a read (410 ms, remote_call::session_ms): OnNoResponse, the argument is
// "error", DOU2102 Value refuses it (luaL_checknumber, a Lua error) and the body ends there like the CLU's.
void test_remote_value_argument_timeout()
{
  Rig r;
  r.run(100);
  r.e.raise(r.slot("DIN2204"), 0);
  r.e.step(r.f.now);
  r.f.now += 409;
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().remote_failed);
  r.f.now += 1;
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_UINT32(1, r.e.counters().remote_failed);
  TEST_ASSERT_EQUAL_UINT32(1, r.e.counters().action_errors);
  TEST_ASSERT_EQUAL_size_t(1, r.f.remote.size()); // the rest of the body did not run
  TEST_ASSERT_EQUAL_STRING("abc", r.ask("strTest").c_str());
}

// om.lua lines of an event with arithmetic arguments (P-47) on DIN2201 event 1: a value of another CLU inside an
// expression, then the compound setter `tempTest += 0.5` as OM writes it (Z-740 (5)).
const char *const kExprEvent = "function EventsFor_DIN2201_1()\n"
                               "\tsetVar(\"tempTest\", 2*CLU521000634:execute(0, \"DOU4914:get(0)\")-1)\n"
                               "\tsetVar(\"tempTest\", getVar(\"tempTest\")+0.5)\n"
                               "end\n"
                               "DIN2201:add_event(1, EventsFor_DIN2201_1)\n";

// A rig with the expression event added to the KC868 project.
struct ExprRig
{
  Rig r{false};

  // Loads the project with kExprEvent and runs to ready.
  ExprRig()
  {
    r.f.files["OM.LUA"] += kExprEvent;
    TEST_ASSERT_TRUE(r.e.load(r.f.now));
    TEST_ASSERT_EQUAL_INT(0, r.anomalies(ss::AnomalyKind::Unsupported));
    r.run(100);
    r.e.raise(r.slot("DIN2201"), 1);
    r.e.step(r.f.now);
  }
};

// The body parks inside the expression with the stack [2], the reply 3 is pushed: 2*3-1 = 5, then 5 + 0.5.
void test_expression_remote_operand()
{
  ExprRig x;
  Rig &r = x.r;
  TEST_ASSERT_EQUAL_size_t(1, r.f.remote.size());
  TEST_ASSERT_EQUAL_STRING("0", r.ask("tempTest").c_str());
  r.e.deliver_remote(r.f.sessions[0], "3");
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_STRING("5.50", r.ask("tempTest").c_str());
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().action_errors);
}

// A reply that is no number ("abc"): 2*"abc" is the Lua arithmetic error, the body ends there.
void test_expression_remote_not_a_number()
{
  ExprRig x;
  Rig &r = x.r;
  r.e.deliver_remote(r.f.sessions[0], "abc");
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_UINT32(1, r.e.counters().action_errors);
  TEST_ASSERT_EQUAL_STRING("0", r.ask("tempTest").c_str());
}

// An empty resp: body ends the session (Z-832): the next step raises OnNoResponse once (counted as failed) and the
// value "error" ends the expression with the Lua error; a late resp: changes nothing.
void test_expression_remote_empty_reply()
{
  ExprRig x;
  Rig &r = x.r;
  r.e.deliver_remote(r.f.sessions[0], "");
  r.e.deliver_remote(r.f.sessions[0], "3");
  r.e.step(r.f.now);
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_UINT32(1, r.e.counters().remote_failed);
  TEST_ASSERT_EQUAL_UINT32(1, r.e.counters().action_errors);
  TEST_ASSERT_EQUAL_STRING("0", r.ask("tempTest").c_str());
}

// A resp: "0" is the number 0: 2*0-1 = -1, then -1 + 0.5.
void test_expression_remote_zero_reply()
{
  ExprRig x;
  Rig &r = x.r;
  r.e.deliver_remote(r.f.sessions[0], "0");
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_STRING("-0.50", r.ask("tempTest").c_str());
  TEST_ASSERT_EQUAL_UINT32(0, r.e.counters().remote_failed);
}

// No reply: OnNoResponse and the value "error", which no arithmetic takes: the body ends with the Lua error.
void test_expression_remote_timeout()
{
  ExprRig x;
  Rig &r = x.r;
  r.f.now += 410;
  r.e.step(r.f.now);
  TEST_ASSERT_EQUAL_UINT32(1, r.e.counters().remote_failed);
  TEST_ASSERT_EQUAL_UINT32(1, r.e.counters().action_errors);
  TEST_ASSERT_EQUAL_STRING("0", r.ask("tempTest").c_str());
}

// req: expressions over the engine's own values: a feature and a variable; a non-number operand gives no answer
// (CallError) like the Lua error; DOU2104:set(0, DIN2204:get(0)+1) sets the output.
void test_expression_engine_values()
{
  Rig r;
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("78", r.ask("CLU100000002:get(0)+1").c_str());
  TEST_ASSERT_EQUAL_STRING("-0.50", r.ask("(getVar(\"tempTest\")-1)/2").c_str());
  TEST_ASSERT_EQUAL_STRING("<none>", r.ask("strTest+1").c_str());
  TEST_ASSERT_EQUAL_UINT32(1, r.e.counters().req.unanswered[ei(ss::NoAnswer::CallError)]);
  TEST_ASSERT_EQUAL_STRING("nil", r.ask("DOU2104:set(0, DIN2204:get(0)+1)").c_str());
  r.run(100);
  TEST_ASSERT_EQUAL_STRING("1", r.ask("DOU2104:get(0)").c_str());
}

// A registered user variable (om.lua STO99999:execute(4, "tempTest")) is stored by the CLU poll and comes back after
// a restart: the saved snapshot loaded into a fresh store and a fresh load restore it; the Delete line of a variable
// that is not persistent (execute(2, "strTest")) leaves no box.
void test_variable_persists_over_restart()
{
  namespace store = grenton::runtime::storage_store;
  std::vector<std::uint8_t> file;
  {
    Rig r;
    r.run(100);
    TEST_ASSERT_EQUAL_STRING("nil", r.ask("setVar(\"tempTest\", 5)").c_str());
    TEST_ASSERT_EQUAL_STRING("nil", r.ask("setVar(\"strTest\", \"zz\")").c_str());
    r.run(2000);
    TEST_ASSERT_TRUE(store::is_dirty());
    TEST_ASSERT_TRUE(store::write_snapshot(
        [](const std::uint8_t *data, std::size_t n, void *ud)
        {
          auto *out = static_cast<std::vector<std::uint8_t> *>(ud);
          out->insert(out->end(), data, data + n);
          return true;
        },
        &file));
  }
  store::clear();
  struct Reader
  {
    const std::vector<std::uint8_t> *file;
    std::size_t at = 0;
  } reader{&file};
  TEST_ASSERT_EQUAL_INT(ei(store::LoadResult::Loaded), ei(store::load_snapshot(
                                                           [](std::uint8_t *dst, std::size_t n, void *ud)
                                                           {
                                                             auto *rd = static_cast<Reader *>(ud);
                                                             const std::size_t left = rd->file->size() - rd->at;
                                                             const std::size_t k = n < left ? n : left;
                                                             std::memcpy(dst, rd->file->data() + rd->at, k);
                                                             rd->at += k;
                                                             return k;
                                                           },
                                                           &reader, file.size())));
  Rig again;
  again.run(100);
  TEST_ASSERT_EQUAL_STRING("5", again.ask("getVar(\"tempTest\")").c_str());
  TEST_ASSERT_EQUAL_STRING("abc", again.ask("strTest").c_str());
  TEST_ASSERT_EQUAL_STRING("{{\"tempTest\",}}", again.ask("STO99999:get(0)").c_str());
}

// The RAM layout (operator 2026-10-19): without a project nothing is taken (every block of a failed start goes
// back, close() leaves none); a loaded project has three blocks (names, pool, objects) besides the store; an event
// without a binding below the highest bound one is only its four null references; the pool's records are exactly
// the sum of the records.
void test_slot_memory()
{
  Rig none(false);
  none.f.files.clear();
  TEST_ASSERT_FALSE(none.e.load(none.f.now));
  TEST_ASSERT_EQUAL_INT(0, none.f.blocks);
  TEST_ASSERT_EQUAL_size_t(0, none.e.names_bytes() + none.e.pool_bytes() + none.e.object_bytes());
  Rig r;
  TEST_ASSERT_EQUAL_INT(3 + 1, r.f.blocks); // names, pool, objects and the Storage feature block of tempTest
  const ss::Program &p = r.e.program();
  const auto din = static_cast<std::uint16_t>(r.slot("DIN2202"));
  TEST_ASSERT_EQUAL_UINT8(4, p.t.objects[din].events); // OnClick (3) bound
  for (std::uint8_t ev = 0; ev < 3; ++ev)
  {
    for (std::uint8_t k = 0; k < ss::kSlotsPerEvent; ++k)
    {
      TEST_ASSERT_EQUAL_UINT16(ss::kNone, ss::slot_ref(p, din, ev, k));
    }
  }
  TEST_ASSERT_EQUAL_UINT16(ss::kNone, p.t.objects[r.slot("DOU2108")].slots); // never bound: no reference
  TEST_ASSERT_EQUAL_UINT16(p.record_bytes, p.t.record_cap);
  char figures[200];
  std::snprintf(figures, sizeof figures,
                "KC868 project: names %u B, pool %u B (records %u B in %u actions, %u refs), objects %u B",
                static_cast<unsigned>(r.e.names_bytes()), static_cast<unsigned>(r.e.pool_bytes()),
                static_cast<unsigned>(p.record_bytes), static_cast<unsigned>(p.actions),
                static_cast<unsigned>(p.refs), static_cast<unsigned>(r.e.object_bytes()));
  TEST_MESSAGE(figures);
  r.e.close();
  TEST_ASSERT_EQUAL_INT(1, r.f.blocks); // only the Storage feature of tempTest stays (the CLU's store)
  TEST_ASSERT_EQUAL_size_t(0, r.e.pool_bytes());
}

// The reports of a pass stay readable after the call that also ends the pass with more than 100 clients: the oldest
// client goes at the next call, after the send (Z-898).
void test_client_report_survives_collection()
{
  Rig r;
  r.run(100);
  for (int id = 1; id <= 101; ++id)
  {
    r.ask(("SYSTEM:clientRegister(\"10.0.0.9\",4344," + std::to_string(id) + ",{{DIN2201,0}})").c_str());
  }
  TEST_ASSERT_EQUAL_INT(101, r.e.client_count());
  r.e.apply_din_input(0x05f5e103u, 0, true);
  r.run(1000);
  ClientReport out[110];
  TEST_ASSERT_EQUAL_INT(101, r.e.poll_clients(out, 110));
  TEST_ASSERT_EQUAL_STRING("clientReport:1:{1}", std::string(out[0].text, out[0].len).c_str());
  TEST_ASSERT_EQUAL_INT(101, r.e.client_count());
  TEST_ASSERT_EQUAL_INT(0, r.e.poll_clients(out, 110));
  TEST_ASSERT_EQUAL_INT(100, r.e.client_count());
}

// Runs every test of this suite.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_client_report_survives_collection);
  RUN_TEST(test_load_counts_and_ready_after_on_init);
  RUN_TEST(test_om_read_failure_in_any_pass_fails_the_load);
  RUN_TEST(test_on_init_actions);
  RUN_TEST(test_din_click_switches_dout);
  RUN_TEST(test_short_press_timed_switch_on);
  RUN_TEST(test_remote_execute_waits_then_no_response);
  RUN_TEST(test_remote_execute_reply_and_failed_send);
  RUN_TEST(test_remote_waits_full_drops_body);
  RUN_TEST(test_onew_range_event_runs_action);
  RUN_TEST(test_req_events_run_before_answer);
  RUN_TEST(test_onew_hub_limit);
  RUN_TEST(test_req_vectors_without_objects);
  RUN_TEST(test_req_engine_objects);
  RUN_TEST(test_typed_cells);
  RUN_TEST(test_req_clubridge_bodies);
  RUN_TEST(test_module_missing_state);
  RUN_TEST(test_req_refused_counted);
  RUN_TEST(test_reads_never_fail);
  RUN_TEST(test_client_reports);
  RUN_TEST(test_om_clu_auto_refresh_reports);
  RUN_TEST(test_om_clu_client_life);
  RUN_TEST(test_om_clu_reports_beyond_one_batch);
  RUN_TEST(test_poll_without_output_keeps_the_pass);
  RUN_TEST(test_reload_drops_clients_and_keeps_memory_flat);
  RUN_TEST(test_anomalies_listed);
  RUN_TEST(test_module_type_anomaly);
  RUN_TEST(test_user_lua_missing_and_with_statements);
  RUN_TEST(test_missing_main_and_emergency);
  RUN_TEST(test_no_project_answers_check_alive);
  RUN_TEST(test_no_memory_refuses_project);
  RUN_TEST(test_system_init_config_check);
  RUN_TEST(test_supply_report_once);
  RUN_TEST(test_clu_log);
  RUN_TEST(test_production_project_bounded);
  RUN_TEST(test_req_vectors_variables);
  RUN_TEST(test_variables_init_set_and_report);
  RUN_TEST(test_variable_text_growth);
  RUN_TEST(test_variable_text_growth_fails);
  RUN_TEST(test_wait_text_growth);
  RUN_TEST(test_undeclared_global_in_body);
  RUN_TEST(test_remote_value_argument_reply);
  RUN_TEST(test_remote_value_argument_timeout);
  RUN_TEST(test_expression_remote_operand);
  RUN_TEST(test_expression_remote_not_a_number);
  RUN_TEST(test_expression_remote_timeout);
  RUN_TEST(test_expression_remote_empty_reply);
  RUN_TEST(test_expression_remote_zero_reply);
  RUN_TEST(test_expression_engine_values);
  RUN_TEST(test_variable_persists_over_restart);
  RUN_TEST(test_slot_memory);
  RUN_TEST(test_queue_keeps_places_for_bound_events);
  RUN_TEST(test_on_init_waits_for_queue_room);
  RUN_TEST(test_board_project_report_burst_drops_nothing);
  RUN_TEST(test_board_project_om_bodies);
  return UNITY_END();
}
