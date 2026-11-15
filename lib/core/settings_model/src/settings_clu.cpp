// Settings field group of the CLU emulation (settings_model.h FieldSet::clu): the CLU serial number, the Secret
// Key and the Object Manager identity – their JSON reads, checks and output, and the Secret Key generators.  Built in
// every image; linked only where a build passes FieldSet::clu (clu_group()) or calls a function of this file.
//
// Only pure functions: call from any task.

#include "settings_internal.h"
#include "settings_model.h"

#include <cstring>

namespace settings
{

using detail::read_str;
using detail::read_u32;

namespace
{

// clu_identity from its text: "clu" or "gate-modbus"; FieldTypeMismatch / FieldTooLong like read_str, any other
// text GrentonIdentityInvalid.  A missing key leaves `dst` unchanged.
ValidationResult read_identity(JsonObjectConst in, GrentonIdentity &dst)
{
  char text[kGrentonIdentityMax + 1] = {};
  if (in["clu_identity"].isNull())
  {
    return {};
  }
  const ValidationResult r = read_str(in, "clu_identity", text);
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
    return {Error::GrentonIdentityInvalid, "clu_identity"};
  }
  return {};
}

// Reads the CLU serial number, Secret Key (empty keeps the stored one) and identity; the first error, or none.
// A stored or posted integration switch of firmware up to 0.3.21 is ignored: the integration is always on.
ValidationResult read_clu(JsonObjectConst in, Settings &s)
{
  ValidationResult r;
  if (!(r = read_u32(in, "clu_sn", s.grenton_sn)).ok() ||
      !(r = read_str(in, "clu_pass", s.grenton_pass, /*empty_means_unchanged=*/true)).ok() ||
      !(r = read_identity(in, s.grenton_identity)).ok())
  {
    return r;
  }
  return {};
}

// The CLU fields: Secret Key, serial number and identity value; the first error with its field, or none.
ValidationResult validate_clu(const Settings &s)
{
  if (!grenton_pass_ok(s.grenton_pass))
  {
    return {Error::GrentonPassInvalid, "clu_pass"};
  }
  if (s.grenton_sn > 0x7fffffffu)
  {
    return {Error::GrentonSnInvalid, "clu_sn"};
  }
  if (s.grenton_identity != GrentonIdentity::Clu && s.grenton_identity != GrentonIdentity::GateModbus)
  {
    return {Error::GrentonIdentityInvalid, "clu_identity"};
  }
  return {};
}

// Writes the CLU fields; the Secret Key itself only with Secrets::Include (else its "_set" flag; a logged-in
// GET /api/config adds the key in the web layer, WB-2).
void clu_to_json(const Settings &s, JsonObject out, Secrets secrets)
{
  out["clu_sn"] = s.grenton_sn;
  out["clu_identity"] = identity_is_gate(s) ? kIdentityGateModbus : kIdentityClu;
  if (secrets == Secrets::Include)
  {
    out["clu_pass"] = static_cast<const char *>(s.grenton_pass);
  }
  else
  {
    out["clu_pass_set"] = s.grenton_pass[0] != '\0';
  }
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

// Draws one Secret Key character per accepted byte of `random`; a byte >= 255 (3 * 85) is skipped so every
// character is equally likely.  At most kMaxWords words are taken; false (out = "") when the key is not complete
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
    return {Error::GrentonIdentityUnavailable, "clu_identity"};
  }
  return {};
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

} // namespace settings
