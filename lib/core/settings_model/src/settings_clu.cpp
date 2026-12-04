// Settings field group of the CLU emulation (settings_model.h FieldSet::clu): the CLU serial number, the Secret
// Key and the Object Manager identity – their JSON reads, checks and output, and the Secret Key generators.  Built in
// every image; linked only where a build passes FieldSet::clu (clu_group()) or calls a function of this file.
//
// Only pure functions: call from any task.

#include "settings_internal.h"
#include "settings_model.h"
#include "settings_keys.h"

#include <cstdio>
#include <cstring>

namespace settings
{

// Adds clu_sn_auto, clu_sn_mac and (stored 0) clu_sn to `out`; see settings_model.h.  Pure, any task.
void add_clu_sn_answer(JsonObject out, uint32_t stored, uint32_t mac_sn)
{
  out["clu_sn_auto"] = stored == 0;
  out["clu_sn_mac"] = mac_sn;
  if (stored == 0)
  {
    out["clu_sn"] = mac_sn;
  }
}

using detail::read_str;
using detail::read_u32;

namespace
{

// clu_identity from its text: "clu" or "gate-modbus"; FieldTypeMismatch / FieldTooLong like read_str, any other
// text GrentonIdentityInvalid.  A missing key leaves `dst` unchanged.
ValidationResult read_identity(JsonObjectConst in, GrentonIdentity &dst)
{
  char text[kGrentonIdentityMax + 1] = {};
  if (in[kCluIdentityKey].isNull())
  {
    return {};
  }
  const ValidationResult r = read_str(in, kCluIdentityKey, text);
  if (!r.ok())
  {
    return r;
  }
  if (std::strcmp(text, kIdentityClu) == 0)
  {
    dst = GrentonIdentity::Clu;
  }
  else if (std::strcmp(text, kIdentityGateModbus) == 0)
  {
    dst = GrentonIdentity::GateModbus;
  }
  else
  {
    return {Error::GrentonIdentityInvalid, kCluIdentityKey};
  }
  return {};
}

// Reads the CLU serial number and Secret Key (empty keeps the stored one); the first error, or none.  A stored or
// posted integration switch of firmware up to 0.3.21 is ignored: the integration is always on.  clu_identity is not
// read (the group without the identity field).
ValidationResult read_clu_base(JsonObjectConst in, Settings &s)
{
  ValidationResult r;
  if (!(r = read_u32(in, kCluSnKey, s.grenton_sn)).ok() ||
      !(r = read_str(in, kCluPassKey, s.grenton_pass, /*empty_means_unchanged=*/true)).ok())
  {
    return r;
  }
  return {};
}

// read_clu_base() plus the identity; the first error, or none.
ValidationResult read_clu(JsonObjectConst in, Settings &s)
{
  const ValidationResult r = read_clu_base(in, s);
  return r.ok() ? read_identity(in, s.grenton_identity) : r;
}

// The CLU fields without the identity: Secret Key and serial number; the first error with its field, or none.
ValidationResult validate_clu_base(const Settings &s)
{
  if (!grenton_pass_ok(s.grenton_pass))
  {
    return {Error::GrentonPassInvalid, kCluPassKey};
  }
  if (s.grenton_sn > kCluSnMax)
  {
    return {Error::GrentonSnInvalid, kCluSnKey};
  }
  return {};
}

// validate_clu_base() plus the identity value; the first error with its field, or none.
ValidationResult validate_clu(const Settings &s)
{
  const ValidationResult r = validate_clu_base(s);
  if (!r.ok())
  {
    return r;
  }
  if (s.grenton_identity != GrentonIdentity::Clu && s.grenton_identity != GrentonIdentity::GateModbus)
  {
    return {Error::GrentonIdentityInvalid, kCluIdentityKey};
  }
  return {};
}

// Writes the CLU fields with (`identity`) or without clu_identity; the Secret Key itself only with Secrets::Include
// (else its "_set" flag; a logged-in GET /api/config adds the key in the web layer, WB-2).
void clu_fields_to_json(const Settings &s, JsonObject out, Secrets secrets, bool identity)
{
  out[kCluSnKey] = s.grenton_sn;
  if (identity)
  {
    out[kCluIdentityKey] = identity_is_gate(s) ? kIdentityGateModbus : kIdentityClu;
  }
  if (secrets == Secrets::Include)
  {
    out[kCluPassKey] = static_cast<const char *>(s.grenton_pass);
  }
  else
  {
    out["clu_pass_set"] = s.grenton_pass[0] != '\0';
  }
}

// The CLU fields with clu_identity.
void clu_to_json(const Settings &s, JsonObject out, Secrets secrets)
{
  clu_fields_to_json(s, out, secrets, true);
}

// The CLU fields without clu_identity.
void clu_base_to_json(const Settings &s, JsonObject out, Secrets secrets)
{
  clu_fields_to_json(s, out, secrets, false);
}

} // namespace

// Validates the CLU Secret Key: empty (replaced by a generated key at start) or exactly 8 printable ASCII
// chars (0x21–0x7E).
bool grenton_pass_ok(const char *text)
{
  const size_t n = std::strlen(text);
  if (n == 0)
  {
    return true;
  }
  if (n != 8)
  {
    return false;
  }
  for (size_t i = 0; i < n; ++i)
  {
    const auto c = static_cast<unsigned char>(text[i]);
    if (c < 0x21 || c > 0x7e)
    {
      return false;
    }
  }
  return true;
}

// Draws one Secret Key character per accepted byte of `random` from the 16 hex characters of kGrentonPassChars
// (Z-1003); a byte at or above kLimit is skipped so every character is equally likely (with 16 characters kLimit is
// 256, so every byte is taken).  At most kMaxWords words are taken; false (out = "") when the key is not complete
// by then.
bool make_grenton_pass(RandomWord random, char (&out)[8 + 1])
{
  constexpr size_t kCount = sizeof kGrentonPassChars - 1;
  constexpr unsigned kLimit = 256 / kCount * kCount;
  constexpr int kMaxWords = 16;
  size_t n = 0;
  for (int w = 0; w < kMaxWords && n < 8; ++w)
  {
    uint32_t word = random();
    for (int b = 0; b < 4 && n < 8; ++b, word >>= 8)
    {
      const unsigned byte = word & 0xffu;
      if (byte < kLimit)
      {
        out[n++] = kGrentonPassChars[byte % kCount];
      }
    }
  }
  out[n == 8 ? 8 : 0] = '\0';
  return n == 8;
}

// Mixes `seed` and `device_seed` with FNV-1a and stretches it with splitmix64 into accepted key bytes (same bias
// rule as
// make_grenton_pass()).  The words run until 8 characters are taken (a word yields at least one in practice; the
// bound only guards the loop).
bool derive_grenton_pass(const uint8_t *seed, size_t len, const uint8_t *device_seed, size_t device_len,
                         char (&out)[8 + 1])
{
  out[0] = '\0';
  if (seed == nullptr || len == 0 || device_seed == nullptr || device_len == 0)
  {
    return false;
  }
  uint64_t state = 0xcbf29ce484222325ull;
  for (size_t i = 0; i < len; ++i)
  {
    state = (state ^ seed[i]) * 0x100000001b3ull;
  }
  for (size_t i = 0; i < device_len; ++i)
  {
    state = (state ^ device_seed[i]) * 0x100000001b3ull;
  }
  constexpr size_t kCount = sizeof kGrentonPassChars - 1;
  constexpr unsigned kLimit = 256 / kCount * kCount;
  size_t n = 0;
  for (int w = 0; w < 64 && n < 8; ++w)
  {
    state += 0x9e3779b97f4a7c15ull;
    uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    z ^= z >> 31;
    for (int b = 0; b < 8 && n < 8; ++b, z >>= 8)
    {
      const unsigned byte = static_cast<unsigned>(z & 0xffu);
      if (byte < kLimit)
      {
        out[n++] = kGrentonPassChars[byte % kCount];
      }
    }
  }
  out[n == 8 ? 8 : 0] = '\0';
  return n == 8;
}

// "gate-modbus" only on a board with the modbus feature; "clu" everywhere.
ValidationResult validate_identity(const Settings &s, bool modbus)
{
  if (!modbus && identity_is_gate(s))
  {
    return {Error::GrentonIdentityUnavailable, kCluIdentityKey};
  }
  return {};
}

// A stored "gate-modbus" on a build without Modbus (a public image after an experimental one, op. 2026-11-27, Z-991)
// becomes "clu" and "clu_identity" joins `rep` (shown on the overview until the next save, which stores "clu").
bool fallback_identity(Settings &s, bool modbus, ReplacedFields &rep)
{
  if (validate_identity(s, modbus).ok())
  {
    return false;
  }
  s.grenton_identity = GrentonIdentity::Clu;
  if (rep.count < kStoredFieldResetMax)
  {
    std::snprintf(rep.names[rep.count++], kFieldNameCap, "%s", kCluIdentityKey);
  }
  return true;
}

// clu_identity == "gate-modbus".
bool identity_is_gate(const Settings &s)
{
  return s.grenton_identity == GrentonIdentity::GateModbus;
}

// The hooks of the CLU field group (no migration).
const GroupOps &clu_group()
{
  static constexpr GroupOps kOps{ read_clu, validate_clu, clu_to_json, nullptr };
  return kOps;
}

// The hooks of the CLU field group without clu_identity (the gatealarm image; no migration).
const GroupOps &clu_base_group()
{
  static constexpr GroupOps kOps{ read_clu_base, validate_clu_base, clu_base_to_json, nullptr };
  return kOps;
}

} // namespace settings
