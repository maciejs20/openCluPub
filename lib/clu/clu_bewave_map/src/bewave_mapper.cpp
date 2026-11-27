// Implementation of the GATE ALARM mapper (bewave_mapper.h).
#include "bewave_mapper.h"

#include "bewave_parse.h"
#include "bewave_store.h"
#include "bewave_topic.h"

#include <utility>

namespace bewave_map
{
namespace
{

// Zone with Nr `nr`; nullptr when none.
const Group *find_nr(const std::vector<Group> &gs, std::uint16_t nr)
{
  for (const Group &g : gs)
  {
    if (g.nr == nr)
    {
      return &g;
    }
  }
  return nullptr;
}

// Device with id `id`; nullptr when none.
const Device *find_device(const std::vector<Device> &ds, std::uint16_t id)
{
  for (const Device &d : ds)
  {
    if (d.id == id)
    {
      return &d;
    }
  }
  return nullptr;
}

// A group that can be addressed: present and its current name can be published.
bool group_source(const Group *g)
{
  return g != nullptr && !g->missing && publishable(g->name);
}

} // namespace

// Empty table and no stored hub until load().
Mapper::Mapper(const MapperConfig &cfg, MapperSettings settings)
    : table_(cfg.limits, cfg.quiet_ms, settings.switches.scenes),
      topic_cap_(cfg.topic_cap == 0 || cfg.topic_cap > kPublishTopicMax ? kPublishTopicMax : cfg.topic_cap),
      link_(cfg.live_timeout_ms),
      queue_(cfg.queue_depth, cfg.per_target_per_s, cfg.unconfirmed_ms), settings_(std::move(settings))
{
  link_.set_hub(table_.hub());
}

// Loads the persisted mapping and makes its hub the stored hub of the link.
LoadResult Mapper::load(std::string_view text)
{
  const LoadResult r = load_json(text, table_);
  link_.set_hub(table_.hub());
  return r;
}

// Stores the settings; the scenes switch changes the table's output numbering.
void Mapper::set_settings(MapperSettings settings)
{
  settings_ = std::move(settings);
  table_.set_scenes(settings_.switches.scenes);
}

// Feeds the hub MAC to the link; the table follows the stored hub only (D11).
bool Mapper::on_system(std::string_view payload, bool retained, std::uint32_t now_ms)
{
  Record r;
  if (parse(TopicKind::System, payload, r) != ParseResult::Ok)
  {
    ++counters_.unknown;
    return false;
  }
  if (r.mac && r.name)
  {
    hub_name_ = *r.name;
  }
  if (r.mac && r.fw_version)
  {
    hub_fw_ = *r.fw_version;
  }
  const SystemResult s = link_.system_message(r.mac ? std::string_view(*r.mac) : std::string_view(), retained, now_ms);
  if (!s.take_state)
  {
    return s.hub_stored;
  }
  return table_.on_message(TopicKind::System, TopicRef{}, r, retained, now_ms) || s.hub_stored;
}

// classify → parse → table (alarm.md 6.3); state of another hub is never taken.
bool Mapper::on_message(std::string_view topic, std::string_view payload, bool retained, std::uint32_t now_ms)
{
  ++counters_.messages;
  TopicRef ref;
  const TopicKind kind = classify(topic, settings_.pub_prefix, ref);
  if (kind == TopicKind::Other || kind == TopicKind::Invalid)
  {
    ++counters_.unknown;
    return false;
  }
  if (kind == TopicKind::System)
  {
    const bool changed = on_system(payload, retained, now_ms);
    check_source_back();
    return changed;
  }
  if (link_.other_hub())
  {
    return false;
  }
  Record r;
  const ParseResult p = parse(kind, payload, r);
  bool changed = false;
  if (p == ParseResult::Malformed)
  {
    ++counters_.unknown;
  }
  else
  {
    changed = p == ParseResult::Empty ? table_.on_empty(kind, ref) : table_.on_message(kind, ref, r, retained, now_ms);
  }
  check_source_back();
  return changed;
}

// Stores the confirmed hub in the table too (persisted "hub").
ConfirmResult Mapper::confirm_hub(std::string_view mac)
{
  const ConfirmResult c = link_.confirm_hub(mac);
  if (c == ConfirmResult::Ok)
  {
    Record r;
    r.mac = std::string(mac);
    table_.on_message(TopicKind::System, TopicRef{}, r, true, 0);
  }
  return c;
}

// Value of a target regardless of State (-1 without a source).
std::int8_t Mapper::raw_value(TargetKind k, std::uint16_t nr) const
{
  if (k == TargetKind::Zone)
  {
    const Group *g = find_nr(table_.zones(), nr);
    return (g == nullptr || g->missing) ? -1 : g->value.value;
  }
  if (k == TargetKind::Scene)
  {
    const Group *g = find_nr(table_.scenes(), nr);
    return (g == nullptr || g->missing) ? -1 : 0;
  }
  const Device *d = find_device(table_.devices(), nr);
  return (d == nullptr || d->missing || !table_.offered_output(*d)) ? -1 : d->output.value;
}

// SatelZone Value.
std::int8_t Mapper::zone_value(std::uint16_t nr) const
{
  return connected() ? raw_value(TargetKind::Zone, nr) : -1;
}

// SatelInput Value.
std::int8_t Mapper::input_value(std::uint16_t nr) const
{
  if (!connected())
  {
    return -1;
  }
  const Device *d = find_device(table_.devices(), nr);
  return (d == nullptr || d->missing || !Table::offered_input(*d)) ? -1 : d->input.value;
}

// SatelOutput Value (device or scene).
std::int8_t Mapper::output_value(std::uint16_t nr) const
{
  return connected() ? raw_value(kind_of(Action::SwitchOn, nr), nr) : -1;
}

// Zone for arm/disarm; scene for Nr 201-256 while scenes are on; device output otherwise.
TargetKind Mapper::kind_of(Action a, std::uint16_t nr) const
{
  if (a == Action::Arm || a == Action::Disarm)
  {
    return TargetKind::Zone;
  }
  const bool scene = table_.scenes_on() && nr >= kSceneNrFirst && nr <= kSceneNrLast;
  return scene ? TargetKind::Scene : TargetKind::Output;
}

// Source present, numbered, in range and with a publishable name whose command topic fits topic_cap (zones and
// scenes are addressed by name; I2: a too long name is refused here as LastError 6, never at the transport).
bool Mapper::has_source(TargetKind k, std::uint16_t nr) const
{
  if (k == TargetKind::Zone || k == TargetKind::Scene)
  {
    const Group *g = find_nr(k == TargetKind::Zone ? table_.zones() : table_.scenes(), nr);
    char topic[kPublishTopicMax];
    return group_source(g) && target_topic(k, settings_.sub_prefix, nr, g->name, topic, topic_cap_);
  }
  const Device *d = find_device(table_.devices(), nr);
  return d != nullptr && !d->missing && table_.offered_output(*d);
}

// Refuses `c` as a target without source (LastError 6) and remembers it, so the error clears when the source returns.
void Mapper::refuse_no_source(const Command &c)
{
  no_source_set_ = true;
  no_source_ = c;
  note_refusal(CommandResult::NoSource);
}

// Counters and LastError of a refused command; LastError 6 remembers its target.
void Mapper::note_refusal(CommandResult r)
{
  if (r == CommandResult::Dropped)
  {
    ++queue_.counters().dropped;
  }
  else
  {
    ++queue_.counters().refused;
  }
  link_.set_error(error_of(r));
}

// Checks (bewave_command.h order), then queues.
CommandResult Mapper::command(Action a, std::uint16_t nr, std::string_view user_password,
                              std::string_view admin_password)
{
  const TargetKind k = kind_of(a, nr);
  const Command c{k, nr, a};
  CheckInput in;
  in.action = a;
  in.kind = k;
  in.switches = settings_.switches;
  in.local_code = settings_.local_code;
  in.user_password = user_password;
  in.admin_password = admin_password;
  in.connected = connected();
  in.has_source = has_source(k, nr);
  in.queue_full = queue_.full_for(c);
  const CommandResult r = check(in);
  if (r == CommandResult::Ignored)
  {
    return r;
  }
  if (r != CommandResult::Accepted)
  {
    note_refusal(r);
    if (r == CommandResult::NoSource)
    {
      no_source_set_ = true;
      no_source_ = c;
    }
    return r;
  }
  link_.clear(LinkError::Code);
  queue_.push(c);
  return r;
}

// LastError 6 clears when the source of the target that set it returns.
void Mapper::check_source_back()
{
  if (!no_source_set_ || link_.last_error() != LinkError::NoSource)
  {
    no_source_set_ = false;
    return;
  }
  if (has_source(no_source_.kind, no_source_.nr))
  {
    link_.clear(LinkError::NoSource);
    no_source_set_ = false;
  }
}

// Periodic work of the owning task.
void Mapper::tick(std::uint32_t now_ms)
{
  link_.tick(now_ms);
  table_.poll(now_ms);
  queue_.watch(now_ms, [this](const Command &c) { return raw_value(c.kind, c.nr); });
  check_source_back();
}

// A command released while State is 0 or after its source went away is not sent (dropped 4 / refused 6).
bool Mapper::publish_next(std::uint32_t now_ms, const std::function<PostResult(const Publish &)> &post)
{
  Command c;
  Publish out;
  while (queue_.take_ready(now_ms, c))
  {
    if (!connected())
    {
      note_refusal(CommandResult::Dropped);
      continue;
    }
    const Group *g = c.kind == TargetKind::Zone    ? find_nr(table_.zones(), c.nr)
                     : c.kind == TargetKind::Scene ? find_nr(table_.scenes(), c.nr)
                                                   : nullptr;
    const std::string_view name = g != nullptr ? std::string_view(g->name) : std::string_view();
    if (!has_source(c.kind, c.nr) ||
        !target_topic(c.kind, settings_.sub_prefix, c.nr, name, out.topic, topic_cap_))
    {
      refuse_no_source(c);
      continue;
    }
    out.payload = payload(c.action, c.kind);
    const PostResult r = post(out);
    if (r == PostResult::Refused)
    {
      refuse_no_source(c);
      continue;
    }
    if (r == PostResult::Retry)
    {
      queue_.restore(c);
      return false;
    }
    queue_.mark_sent(c, now_ms);
    link_.clear(LinkError::Dropped);
    link_.clear(LinkError::Refused);
    return true;
  }
  return false;
}

} // namespace bewave_map
