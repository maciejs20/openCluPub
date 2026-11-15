// Key state of the Grenton UDP protocol (grenton_keys.h): one current key and IV like the CLU Crypt_* functions,
// opening of incoming frames, the discovery proof and answer, req_set_key and the NVS decision of req_start_ftp
// (docs/grenton.md F-10..F-16, 6.1).

#include "grenton_keys.h"

#include <cstring>

namespace grenton::proto
{
namespace
{

static_assert(kDiscoveryResponsePlain ==
              kDiscoveryInner + 1 + kAesBlock + 1 + std::string_view("resp_discovery_clu:").size() + 8 + 1 +
                  kMacLen * 2);
static_assert(sealed_size(kDiscoveryResponsePlain) == kDiscoveryResponseCipher);

// Longest mangled block: a valid pad gives 16..31 bytes, everything else 31 (Crypt_HandleDiscoveryReq).
constexpr size_t kMangleMax = 31;
constexpr size_t kMangleMin = 16;
constexpr char kFactoryReject[] = "factory phase";

// True when the two byte ranges share at least one byte; empty or null ranges never overlap.
bool ranges_overlap(const uint8_t *a, size_t a_len, const uint8_t *b, size_t b_len)
{
  if (a == nullptr || b == nullptr || a_len == 0 || b_len == 0)
  {
    return false;
  }
  const auto a0 = reinterpret_cast<uintptr_t>(a);
  const auto b0 = reinterpret_cast<uintptr_t>(b);
  return a0 < b0 + b_len && b0 < a0 + a_len;
}

// True when key and IV of the two pairs are equal.
bool same_pair(const KeyPair &a, const KeyPair &b)
{
  return std::memcmp(a.key, b.key, kAesBlock) == 0 && std::memcmp(a.iv, b.iv, kAesBlock) == 0;
}

// Crypt_DecryptDataUsing into `raw` (its first cipher.size() bytes): nothing for a length that is not a multiple
// of the block; a valid pad puts a NUL at its first byte; a bad pad leaves every decrypted byte. Returns the
// status of the decryption.
CryptStatus decrypt_into(AesCbc &aes, const uint8_t *key, const uint8_t *iv, std::span<const uint8_t> cipher,
                         std::span<uint8_t> raw)
{
  const CryptResult opened = open(aes, std::span<const uint8_t, kAesBlock>(key, kAesBlock),
                                  std::span<const uint8_t, kAesBlock>(iv, kAesBlock), cipher,
                                  raw.first(cipher.size()));
  if (opened.status == CryptStatus::Ok)
  {
    raw[opened.size] = 0;
  }
  return opened.status;
}

// Bit 0 of (AND of `first` bytes) when the last byte is 0xff, or the last byte is 0, or a first byte is not 0:
// one group of the blank test (see crypt_key_blank).
bool blank_group(const uint8_t *bytes, size_t first)
{
  uint8_t all = 0xff;
  uint8_t any = 0;
  for (size_t i = 0; i < first; ++i)
  {
    all = static_cast<uint8_t>(all & bytes[i]);
    any = static_cast<uint8_t>(any | bytes[i]);
  }
  const uint8_t last = bytes[first];
  const bool and_test = ((all & 1u) != 0) && last == 0xff;
  return and_test || last == 0 || any != 0;
}

} // namespace

// Bytes 0..3 equal, then the groups 4..7 and 8..15.
bool crypt_key_blank(std::span<const uint8_t, kAesBlock> key)
{
  if (key[0] != key[1] || key[2] != key[1] || key[3] != key[1])
  {
    return false;
  }
  return blank_group(key.data() + 4, 3) && blank_group(key.data() + 8, 7);
}

// Keeps the Grenton pair, the private key and the random source; starts like Crypt_Init without a stored pair.
KeyStore::KeyStore(std::span<const uint8_t, kAesBlock> grenton_key, std::span<const uint8_t, kAesBlock> grenton_iv,
                   std::span<const uint8_t, kAesBlock> private_key, RandomFn random, void *random_ctx)
    : random_(random), random_ctx_(random_ctx)
{
  std::memcpy(grenton_.key, grenton_key.data(), kAesBlock);
  std::memcpy(grenton_.iv, grenton_iv.data(), kAesBlock);
  std::memcpy(private_, private_key.data(), kAesBlock);
  init(nullptr);
}

// Key bytes of a table index.
const uint8_t *KeyStore::key_bytes(KeyIndex index) const
{
  switch (index)
  {
  case KeyIndex::Private:
    return private_;
  case KeyIndex::Project:
    return project_;
  case KeyIndex::Grenton:
    break;
  }
  return grenton_.key;
}

// The IV buffer or the Grenton IV.
const uint8_t *KeyStore::current_iv() const
{
  return iv_is_buffer_ ? iv_buf_ : grenton_.iv;
}

// Crypt_SetCurrentKey: switches only to a key that is not blank.
void KeyStore::set_current(KeyIndex index)
{
  if (!crypt_key_blank(std::span<const uint8_t, kAesBlock>(key_bytes(index), kAesBlock)))
  {
    cur_key_ = index;
  }
}

// Crypt_Init: the CLU tests the stored key twice (once for the key, once for the IV); both tests are the same.
void KeyStore::init(const KeyPair *stored)
{
  std::memset(project_, 0, sizeof project_);
  std::memset(iv_buf_, 0, sizeof iv_buf_);
  std::memset(disc_iv_, 0, sizeof disc_iv_);
  std::memset(proof_, 0, sizeof proof_);
  proof_set_ = false;
  cur_key_ = KeyIndex::Grenton;
  iv_is_buffer_ = false;
  project_set_ = false;
  if (stored != nullptr)
  {
    persisted_ = *stored;
    persisted_set_ = true;
  }
  if (stored == nullptr || crypt_key_blank(std::span<const uint8_t, kAesBlock>(stored->key, kAesBlock)))
  {
    return;
  }
  std::memcpy(project_, stored->key, kAesBlock);
  std::memcpy(iv_buf_, stored->iv, kAesBlock);
  cur_key_ = KeyIndex::Project;
  iv_is_buffer_ = true;
  project_set_ = true;
}

// A reboot of the CLU reads the stored pair again.
void KeyStore::reset()
{
  if (persisted_set_)
  {
    const KeyPair stored = persisted_;
    init(&stored);
    return;
  }
  init(nullptr);
}

// No NVS copy and the boot state without one.
void KeyStore::forget()
{
  persisted_ = {};
  persisted_set_ = false;
  init(nullptr);
}

// D-13: in the factory phase only the frames that bring the panel into a project pass.
std::string_view KeyStore::reject_reason(FrameType type) const
{
  if (project_set_)
  {
    return {};
  }
  if (type == FrameType::ReqDiscoveryClu || type == FrameType::ReqSetCluIp || type == FrameType::ReqSetKey)
  {
    return {};
  }
  return kFactoryReject;
}

// Current key first; the Grenton fallback only when no type was found and only for discovery.
OpenResult KeyStore::open_frame(AesCbc &aes, std::span<const uint8_t> cipher, std::span<uint8_t> raw,
                                PlainHook first_pass) const
{
  OpenResult result;
  const size_t raw_size = cipher.size() + kRawExtra;
  if (raw.size() < raw_size || ranges_overlap(cipher.data(), cipher.size(), raw.data(), raw.size()))
  {
    result.status = OpenStatus::BadBuffer;
    return result;
  }
  const std::span<uint8_t> work = raw.first(raw_size);
  std::memset(work.data(), 0, work.size());
  decrypt_into(aes, key_bytes(cur_key_), current_iv(), cipher, work);
  // The debug print of UDPs_NewMessage_unsafe sees this buffer, whatever the key gave.
  if (first_pass.fn != nullptr)
  {
    first_pass.fn(first_pass.context, work);
  }
  std::optional<IdentifiedFrame> frame = identify_frame(work);
  if (!frame && cur_key_ != KeyIndex::Grenton)
  {
    // Every decrypted byte is written again, so the buffer needs no new zeroing (the tail stays zero).
    decrypt_into(aes, grenton_.key, grenton_.iv, cipher, work);
    frame = identify_frame(work);
    if (!frame || frame->type != FrameType::ReqDiscoveryClu)
    {
      return result;
    }
    result.via_grenton = true;
  }
  if (!frame)
  {
    return result;
  }
  result.status = OpenStatus::Opened;
  result.frame = *frame;
  result.raw_size = raw_size;
  return result;
}

// Crypt_HandleDiscoveryReq (N:101203); the answer is built later by discovery_answer().
bool KeyStore::on_discovery_request(AesCbc &aes, std::span<const uint8_t> raw)
{
  const DiscoveryFields fields = discovery_fields(raw);
  std::memcpy(iv_buf_, fields.iv, kAesBlock);
  iv_is_buffer_ = true;
  // Static 32-byte buffer of the CLU: decrypted with the project buffer (zeros when never set) and the new IV.
  uint8_t inner[kDiscoveryInner] = {};
  const CryptResult opened = open(aes, std::span<const uint8_t, kAesBlock>(project_, kAesBlock),
                                  std::span<const uint8_t, kAesBlock>(iv_buf_, kAesBlock), fields.inner, inner);
  size_t length = kMangleMax;
  if (opened.status == CryptStatus::Ok)
  {
    inner[opened.size] = 0;
    if (opened.size >= kMangleMin && opened.size <= kMangleMax)
    {
      length = opened.size;
    }
  }
  uint8_t disc_iv[kAesBlock] = {};
  if (random_ == nullptr || !random_(random_ctx_, std::span<uint8_t>(disc_iv, kAesBlock)))
  {
    return false;
  }
  uint8_t mangled[kMangleMax] = {};
  if (!mangle(std::span<const uint8_t>(inner, length), std::span<uint8_t>(mangled, length)))
  {
    return false;
  }
  uint8_t proof[kDiscoveryInner] = {};
  const CryptResult sealed = proto::seal(aes, std::span<const uint8_t, kAesBlock>(private_, kAesBlock), disc_iv,
                                         std::span<const uint8_t>(mangled, length), proof);
  // 16..31 bytes always seal into one 32-byte proof.
  if (sealed.status != CryptStatus::Ok || sealed.size != kDiscoveryInner)
  {
    return false;
  }
  std::memcpy(disc_iv_, disc_iv, kAesBlock);
  std::memcpy(proof_, proof, kDiscoveryInner);
  proof_set_ = true;
  return true;
}

// Grenton key with the current IV (the IV buffer of the request unless another frame changed it since).
std::optional<size_t> KeyStore::discovery_answer(AesCbc &aes, uint32_t sn, std::span<const uint8_t, kMacLen> mac,
                                                 std::span<uint8_t> out, PlainHook plain) const
{
  if (!proof_set_)
  {
    return std::nullopt;
  }
  uint8_t body[kDiscoveryResponsePlain] = {};
  const std::optional<size_t> body_len = build_discovery_response(proof_, disc_iv_, sn, mac, body);
  if (!body_len)
  {
    return std::nullopt;
  }
  // UDPs_WrapCryptedSend prints the plain answer before it encrypts it.
  if (plain.fn != nullptr)
  {
    plain.fn(plain.context, std::span<const uint8_t>(body, *body_len));
  }
  const CryptResult sealed = proto::seal(aes, std::span<const uint8_t, kAesBlock>(grenton_.key, kAesBlock),
                                         std::span<const uint8_t, kAesBlock>(current_iv(), kAesBlock),
                                         std::span<const uint8_t>(body, *body_len), out);
  if (sealed.status != CryptStatus::Ok)
  {
    return std::nullopt;
  }
  return sealed.size;
}

// Crypt_SetCurrentKey(1) + Crypt_UseDicoveryIV (FUN_000c3438, N:144989).
void KeyStore::after_discovery_sent()
{
  set_current(KeyIndex::Private);
  std::memcpy(iv_buf_, disc_iv_, kAesBlock);
  iv_is_buffer_ = true;
}

// Crypt_HandleSetKeyReq + Crypt_SetCurrentKey(2).
void KeyStore::set_key(std::span<const uint8_t> raw)
{
  const SetKeyFields fields = set_key_fields(raw);
  std::memcpy(iv_buf_, fields.iv, kAesBlock);
  iv_is_buffer_ = true;
  std::memcpy(project_, fields.key, kAesBlock);
  project_set_ = true;
  set_current(KeyIndex::Project);
}

// Current key and IV.
CryptResult KeyStore::seal(AesCbc &aes, std::span<const uint8_t> plain, std::span<uint8_t> out) const
{
  return proto::seal(aes, std::span<const uint8_t, kAesBlock>(key_bytes(cur_key_), kAesBlock),
                     std::span<const uint8_t, kAesBlock>(current_iv(), kAesBlock), plain, out);
}

// FUN_0008de74 runs only while the project key is current; the NVS copy saves a write of the same pair.
PersistNeed KeyStore::start_ftp(KeyPair &out) const
{
  if (cur_key_ != KeyIndex::Project)
  {
    return PersistNeed::NotProject;
  }
  std::memcpy(out.key, project_, kAesBlock);
  std::memcpy(out.iv, current_iv(), kAesBlock);
  return persisted_set_ && same_pair(persisted_, out) ? PersistNeed::Stored : PersistNeed::Needed;
}

// The pair now in NVS.
void KeyStore::commit_persisted(const KeyPair &pair)
{
  persisted_ = pair;
  persisted_set_ = true;
}

} // namespace grenton::proto
