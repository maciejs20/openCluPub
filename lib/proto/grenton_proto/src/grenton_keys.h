#pragma once

// Key state of the Grenton UDP protocol copied from the CLU `Crypt_*` functions (5.15.24 N:100964-101420,
// docs/grenton.md F-10..F-16, 6.1). Pure logic, no hardware.
//
// Like the CLU there is ONE current key and ONE current IV (D-14 withdrawn):
//   - keys: index 0 Grenton (factory) key, 1 private key (Secret Key mix, Crypt_genSecretKey), 2 project key
//     buffer (zero until req_set_key or a stored key fills it);
//   - IVs: the Grenton IV or the single IV buffer (set by a discovery request, the discovery answer, req_set_key
//     and a stored pair).
// Every frame is opened with the current key and IV; a frame of no known type is tried once more with the Grenton
// key and IV, and from that second try only req_discovery_clu is accepted. Every answer is sealed with the current
// key and IV at send time, except the discovery answer (Grenton key, current IV).
//
// Thread: one task (grenton); the object has no lock. AES and randomness come from the caller; no factory constants
// here: the caller passes the Grenton key and IV and the private key.
//
// Invariant: the current key index points at a key that was not "blank" (crypt_key_blank) when it was selected,
// except the Grenton key, which is selected without the test (Crypt_Init).

#include "grenton_frames.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace grenton::proto
{

// Plain text of the discovery answer: 32 B proof, ':', 16 B IV, ':', "resp_discovery_clu:", 8-digit SN, ':', 12-digit
// MAC. Its PKCS#7 ciphertext takes exactly kDiscoveryResponseCipher bytes.
constexpr size_t kDiscoveryResponsePlain = 90;
constexpr size_t kDiscoveryResponseCipher = 96;

// Index of the current key, in the order of the CLU key table DAT_0008deb8 (Crypt_currentKeyIndex).
enum class KeyIndex : uint8_t
{
  Grenton = 0,
  Private = 1,
  Project = 2,
};

// Factory phase of the D-13 gate (A-21): no project key known (none stored, none set by req_set_key).
enum class Phase : uint8_t
{
  Factory = 0,
  Project,
};

enum class OpenStatus : uint8_t
{
  Opened = 0,
  NotOpened, // no known type with the current key, and no discovery with the Grenton key
  BadBuffer, // the caller's buffer is too small or overlaps the ciphertext
};

// What req_start_ftp has to do with the key (FUN_0008de74 writes it when the current key is the project key).
enum class PersistNeed : uint8_t
{
  NotProject = 0, // the current key is not the project key: nothing is written
  Stored,         // the NVS copy is already this pair
  Needed,         // the pair must be written to NVS
};

struct KeyPair
{
  uint8_t key[kAesBlock]{};
  uint8_t iv[kAesBlock]{};
};

// Result of open_frame(): the opened type and the size of the zero-extended raw buffer it fills.
struct OpenResult
{
  OpenStatus status = OpenStatus::NotOpened;
  IdentifiedFrame frame{};
  // cipher length + kRawExtra: the bytes of `raw` that hold the frame (the decrypted text and its zero tail).
  size_t raw_size = 0;
  // true when the Grenton key opened a discovery request because the current key did not (the second decryption
  // of UDPs_NewMessage_unsafe).
  bool via_grenton = false;
};

// true - `dest` was filled. Called only by on_discovery_request() for the discovery IV.
using RandomFn = bool (*)(void *context, std::span<uint8_t> dest);

// Sees a plain frame at the point where the CLU prints it with `msg_debug on`: the buffer of the first decryption of
// a received frame (UDPs_NewMessage_unsafe, before the type is read) or the discovery answer before it is sealed
// (UDPs_WrapCryptedSend).  Called synchronously; `plain` is valid only during the call.
struct PlainHook
{
  void (*fn)(void *context, std::span<const uint8_t> plain) = nullptr;
  void *context = nullptr;
};

// F-13: 100 x (ms % 100) + 1. `ms_of_second` is the millisecond within the second (any number: only the remainder
// of the division by 100 counts).
constexpr uint32_t discovery_delay_ms(uint32_t ms_of_second)
{
  return 100u * (ms_of_second % 100u) + 1u;
}

// The CLU "blank key" test of Crypt_SetCurrentKey and Crypt_Init (N:101030, asm img:0x8d560-0x8d772, checked
// byte for byte): bytes 0..3 equal, and for bytes 4..7 and 8..15 each: (AND of the first bytes) AND (last byte ==
// 0xff) has bit 0 set, or the last byte is 0, or one of the first bytes is not 0. Literal copy of the compiled
// test; a blank key is never selected as the current key.
bool crypt_key_blank(std::span<const uint8_t, kAesBlock> key);

class KeyStore
{
public:
  KeyStore(std::span<const uint8_t, kAesBlock> grenton_key, std::span<const uint8_t, kAesBlock> grenton_iv,
           std::span<const uint8_t, kAesBlock> private_key, RandomFn random, void *random_ctx);

  // Crypt_Init with the pair stored in NVS (nullptr: nothing stored). A stored key that is not blank becomes the
  // project buffer and the current key, and the stored IV the IV buffer and the current IV; otherwise the Grenton
  // key and IV are current and the project buffer and IV buffer are zero. The discovery state is cleared.
  void init(const KeyPair *stored);

  // req_reset (A-1): back to the boot state - init() with the NVS copy this object knows.
  void reset();

  // Forgets the project: no NVS copy, init(nullptr).
  void forget();

  KeyIndex current_key() const
  {
    return cur_key_;
  }
  Phase phase() const
  {
    return project_set_ ? Phase::Project : Phase::Factory;
  }
  bool has_project() const
  {
    return project_set_;
  }
  bool has_persisted() const
  {
    return persisted_set_;
  }

  // Empty when the D-13 gate lets `type` through; otherwise the reason for the log. Factory phase: only discovery,
  // set_clu_ip and set_key.
  std::string_view reject_reason(FrameType type) const;

  // UDPs_NewMessage_unsafe up to the type: zeroes `raw[0 .. cipher + kRawExtra)`, decrypts `cipher` into it with
  // the current key and IV (a length that is not a multiple of 16 leaves zeros; a bad pad leaves all decrypted bytes;
  // a good pad puts a NUL at its start), identifies the type, and retries with the Grenton key and IV for a discovery
  // request when no type was found and the current key is not the Grenton key. `raw` must not overlap `cipher`.
  // `first_pass` (when set) gets the whole zero-extended buffer of the first decryption, also of a frame that opens
  // nothing (the CLU prints it before reading the type); the retry with the Grenton key is not passed.
  OpenResult open_frame(AesCbc &aes, std::span<const uint8_t> cipher, std::span<uint8_t> raw,
                        PlainHook first_pass = {}) const;

  // Crypt_HandleDiscoveryReq on the raw buffer of a discovery request: IV buffer <- bytes 33..48 (current IV is the
  // buffer), OM's block decrypted with the project buffer and that IV, length r = 16..31 when the pad is valid, else
  // 31, mangled, a new discovery IV, proof = AES(private key, discovery IV, mangled). false only when the random
  // source fails (no answer; the IV buffer is already changed).
  bool on_discovery_request(AesCbc &aes, std::span<const uint8_t> raw);

  // The discovery answer "proof:discIV:resp_discovery_clu:<sn>:<mac>" sealed with the Grenton key and the current IV
  // (Crypt_EncryptDiscoveryData at send time) into `out`; nullopt without a prepared proof or when `out` is too small.
  // `plain` (when set) gets the answer text before it is sealed.
  std::optional<size_t> discovery_answer(AesCbc &aes, uint32_t sn, std::span<const uint8_t, kMacLen> mac,
                                         std::span<uint8_t> out, PlainHook plain = {}) const;

  // After the discovery answer, whether or not it was sent: the private key becomes current (unless blank) and the
  // discovery IV the IV buffer and current IV (Crypt_SetCurrentKey(1), Crypt_UseDicoveryIV).
  void after_discovery_sent();

  // Crypt_HandleSetKeyReq: IV buffer <- bytes 33..48 (current IV is the buffer), project buffer <- bytes 62..77
  // (zeros past the frame, I-17), then the project key becomes current unless it is blank. Always succeeds (the CLU
  // answers resp:OK).
  void set_key(std::span<const uint8_t> raw);

  // Seals `plain` with the current key and IV (UDPs_WrapCryptedSend).
  CryptResult seal(AesCbc &aes, std::span<const uint8_t> plain, std::span<uint8_t> out) const;

  // req_start_ftp: when the current key is the project key, `out` gets the pair FUN_0008de74 stores (project buffer,
  // current IV) and the result tells whether NVS already holds it. The caller writes NVS and then calls
  // commit_persisted(out).
  PersistNeed start_ftp(KeyPair &out) const;

  // Records `pair` as the NVS copy after a successful write.
  void commit_persisted(const KeyPair &pair);

private:
  const uint8_t *key_bytes(KeyIndex index) const;
  const uint8_t *current_iv() const;
  void set_current(KeyIndex index);

  KeyPair grenton_{};
  uint8_t private_[kAesBlock]{};
  uint8_t project_[kAesBlock]{};
  uint8_t iv_buf_[kAesBlock]{};
  uint8_t disc_iv_[kAesBlock]{};
  uint8_t proof_[kDiscoveryInner]{};
  KeyPair persisted_{};
  RandomFn random_ = nullptr;
  void *random_ctx_ = nullptr;
  KeyIndex cur_key_ = KeyIndex::Grenton;
  // false: the Grenton IV is current; true: the IV buffer.
  bool iv_is_buffer_ = false;
  bool project_set_ = false;
  bool persisted_set_ = false;
  bool proof_set_ = false;
};

} // namespace grenton::proto
