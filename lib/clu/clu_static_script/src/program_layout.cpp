// Layout of the names block and the action pool of a static program (program_layout.h).

#include "program_layout.h"

#include <new>

namespace grenton::static_script
{
namespace
{

// Rounds `n` up to the alignment of every table (8 bytes: doubles and 64-bit fields).
constexpr std::size_t align8(std::size_t n)
{
  return (n + 7u) & ~static_cast<std::size_t>(7u);
}

// A count clamped to 16 bits.
std::uint16_t clamp16(std::uint32_t n)
{
  return n > 0xFFFFu ? static_cast<std::uint16_t>(0xFFFFu) : static_cast<std::uint16_t>(n);
}

} // namespace

// Objects (at most object_cap), variables and their names.
NamesLayout names_layout(const NameCounts &c, std::uint16_t object_cap)
{
  NamesLayout l;
  l.objects = c.objects < object_cap ? static_cast<std::uint16_t>(c.objects) : object_cap;
  l.vars = clamp16(c.vars);
  l.names = clamp16(c.name_bytes);
  l.bytes = align8(sizeof(Object) * l.objects) + align8(sizeof(Variable) * l.vars) + align8(l.names);
  return l;
}

// Objects, then variables, then the names text.
Tables place_names(void *block, const NamesLayout &layout)
{
  Tables t;
  if (block == nullptr)
  {
    return t;
  }
  auto *base = static_cast<unsigned char *>(block);
  t.objects = new (base) Object[layout.objects];
  t.object_cap = layout.objects;
  base += align8(sizeof(Object) * layout.objects);
  t.vars = new (base) Variable[layout.vars];
  t.var_cap = layout.vars;
  base += align8(sizeof(Variable) * layout.vars);
  t.names = reinterpret_cast<char *>(base);
  t.names_cap = layout.names;
  return t;
}

// References, load list, records, variable texts, anomalies, then the tail.
PoolLayout pool_layout(const PoolSizes &sizes, std::uint32_t more_anomalies, std::uint16_t anomaly_cap,
                       std::size_t tail_bytes)
{
  PoolLayout l;
  l.sizes = sizes;
  const std::uint32_t anomalies = sizes.anomalies + more_anomalies;
  l.anomalies = anomalies < anomaly_cap ? static_cast<std::uint16_t>(anomalies) : anomaly_cap;
  l.tail = align8(sizeof(std::uint16_t) * sizes.refs) + align8(sizeof(std::uint16_t) * sizes.loads) +
           align8(sizes.record_bytes) + align8(sizes.var_text) + align8(sizeof(Anomaly) * l.anomalies);
  l.bytes = l.tail + tail_bytes;
  return l;
}

// The pool tables in the order of pool_layout().
Tables place_pool(void *block, const PoolLayout &layout)
{
  Tables t;
  if (block == nullptr)
  {
    return t;
  }
  const PoolSizes &s = layout.sizes;
  auto *base = static_cast<unsigned char *>(block);
  t.refs = reinterpret_cast<std::uint16_t *>(base);
  t.ref_cap = s.refs;
  base += align8(sizeof(std::uint16_t) * s.refs);
  t.load = reinterpret_cast<std::uint16_t *>(base);
  t.load_cap = s.loads;
  base += align8(sizeof(std::uint16_t) * s.loads);
  t.records = base;
  t.record_cap = s.record_bytes;
  base += align8(s.record_bytes);
  t.var_text = reinterpret_cast<char *>(base);
  t.var_text_cap = s.var_text;
  base += align8(s.var_text);
  t.anomalies = new (base) Anomaly[layout.anomalies];
  t.anomaly_cap = layout.anomalies;
  return t;
}

} // namespace grenton::static_script
