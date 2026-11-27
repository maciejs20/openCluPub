// Key state of the Grenton protocol (lib/proto/grenton_proto/grenton_keys.h) against the CLU Crypt_* model: one
// current key and IV, Grenton key retry for discovery, the discovery proof and answer, req_set_key, Crypt_Init and
// the blank-key test (docs/grenton.md F-10..F-16).
// Bytes of the run: node from the repository directory, the same synthetic keys and fillingRandom as
// tools/grenton-sim/test/protocol.test.js (pair + runAcceptance, without TFTP):
//   factory key  00112233445566778899aabbccddeeff
//   factory iv   ffeeddccbbaa99887766554433221100
//   mix          0f1e2d3c4b5a69788796a5b4c3d2e1f0
//   secret       TestKey!
//   project key  BBBBBBBBBBBBBBBB (ASCII) - "blank" by the CLU test (bytes 0..3 equal, the other bytes non-zero)
//   project iv   0102030405060708090a0b0c0d0e0f10
//   sn           0x01020304   mac aa:bb:cc:dd:ee:ff
// Shared RNG: 30 B rand, 16 B device IV, 32 B set_key, 30 B second rand, 16 B second IV.
// Run: bash .claude/skills/openclu-coding/test.sh test_grenton_keys
#include <unity.h>

#include "grenton_keys.h"
#include "delayed_reply.h"

#include "../../support/aes128_ref.h"

#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>

using grenton::proto::CryptStatus;
using grenton::proto::FrameType;
using grenton::proto::KeyIndex;
using grenton::proto::KeyPair;
using grenton::proto::KeyStore;
using grenton::proto::OpenResult;
using grenton::proto::OpenStatus;
using grenton::proto::PersistNeed;
using grenton::proto::Phase;
using grenton::test::Aes128Ref;

namespace
{

constexpr char kFactoryKeyHex[] = "00112233445566778899aabbccddeeff";
constexpr char kFactoryIvHex[] = "ffeeddccbbaa99887766554433221100";
constexpr char kMixHex[] = "0f1e2d3c4b5a69788796a5b4c3d2e1f0";
constexpr char kProjectIvHex[] = "0102030405060708090a0b0c0d0e0f10";
constexpr char kPrivateHex[] = "5b7b5e48003f1059a6efc0ffb7a184a4";

constexpr char kDisc1Req[] = "affe34a00a9f01cdfb39aaeb068d6481c614548dab731452afa4123e15b55985"
                             "6bd399226741e7663ab8014bf925ba9194cf978c3bdcac3abd3fb5a261268e7d"
                             "3f82294a0e85f482ae3abe0ffc39221b";
constexpr char kDisc1Resp[] = "8ac5905bef06e37d1a0588fbe557c126557d40d172201198737b146857e6432b"
                              "52cfe0ef75a38398917619e52b526a6c43e5f8e9d4b9331e3122a21bc190fef7"
                              "f2b3deed431365caa08304f907b6b02482bf53a9c402c416fd5dd91b91690b17";
constexpr char kSetIpReq[] = "6e1942808a21747787c804e1a236bdf81431c5822fd3ccbbcc43bcf0ae549fac"
                             "240a3d59133bc58571b21d679e5bff5b";
constexpr char kSetIpResp[] = "9eeb3ad7d785fefad3f135cd10551a4a2714c41985e2a86a9dcf8e515a29495f"
                              "147894d4ab37d1fe406cd4ecd4dd3e5d";
constexpr char kSetKeyReq[] = "c0c925e4b322871af54568dfe3cca43bf1432452ec21bb50a53cc29958a71466"
                              "f8ef42c4873de7c1c61c60a4f847fa12f951508a614a37e432df7ff83f66d4d9"
                              "9ecf7b774b9ff897098a2323527f236a5e355d1dee4c0eb0114d5bd9f2ed901a";
constexpr char kSetKeyResp[] = "20ee7b70f2ba2eaae56f9182e90b5c7d";
constexpr char kDisc2Req[] = "81c8f8da90ce0a9d6c5aaabf4449aced9c0d6054bfc90ff607417e7570e9bde1"
                             "24a949940c66677ce5f5743ef683b81400e3357e0ae91edf5ec6253e67f4605d"
                             "d54bf1f44d903f55ba5fad61404e66ff";
constexpr char kDisc2Resp[] = "bef14c313e00b3c6fc983194bce6d69bc9f701ed1d71a0820ec370ced7b35eed"
                              "5dd69a38ac4685b5ff5a14b4c9ef807716437ad0946c0da24de0c3ff04f25418"
                              "3cf2bf4823f81e3f144cdc3d14930f7113fba8a72b98792f04c5625393202fbe";

constexpr uint32_t kSn = 0x01020304;
constexpr uint8_t kMac[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
constexpr char kSecret[] = "TestKey!";

// Deterministic random source shared by the OM side and the openClu side of the device.js run.
struct Rng
{
  unsigned tick = 1;

  // Fills `dest` with tick, tick + 1, ... and advances tick by 17 (never 0).
  bool fill(std::span<uint8_t> dest)
  {
    for (size_t i = 0; i < dest.size(); ++i)
    {
      dest[i] = static_cast<uint8_t>((tick + i) & 0xffu);
    }
    tick = (tick + 17u) & 0xffu;
    if (tick == 0)
    {
      tick = 1;
    }
    return true;
  }
};

// RandomFn backed by the deterministic test Rng in ctx.
bool fill_random(void *ctx, std::span<uint8_t> dest)
{
  return static_cast<Rng *>(ctx)->fill(dest);
}

// RandomFn that fails while *ctx (bool) is false, otherwise fills 0x5a.
bool fill_when_allowed(void *ctx, std::span<uint8_t> dest)
{
  if (!*static_cast<bool *>(ctx))
  {
    return false;
  }
  for (size_t i = 0; i < dest.size(); ++i)
  {
    dest[i] = 0x5a;
  }
  return true;
}

// Converts one hex digit into its value; false for any other character.
bool nibble(char ch, uint8_t &out)
{
  if (ch >= '0' && ch <= '9')
  {
    out = static_cast<uint8_t>(ch - '0');
    return true;
  }
  if (ch >= 'a' && ch <= 'f')
  {
    out = static_cast<uint8_t>(ch - 'a' + 10);
    return true;
  }
  return false;
}

// Decodes a hex string into out (at most cap bytes); returns the byte count, 0 on bad input.
size_t decode_hex(const char *hex, uint8_t *out, size_t cap)
{
  const size_t n = std::strlen(hex);
  TEST_ASSERT_EQUAL_UINT(0, n % 2);
  TEST_ASSERT_TRUE(n / 2 <= cap);
  for (size_t i = 0; i < n; i += 2)
  {
    uint8_t hi = 0;
    uint8_t lo = 0;
    TEST_ASSERT_TRUE(nibble(hex[i], hi));
    TEST_ASSERT_TRUE(nibble(hex[i + 1], lo));
    out[i / 2] = static_cast<uint8_t>((hi << 4) | lo);
  }
  return n / 2;
}

// Asserts that got equals the bytes written as hex.
void expect_hex(std::span<const uint8_t> got, const char *hex)
{
  uint8_t expect[192];
  const size_t n = decode_hex(hex, expect, sizeof(expect));
  TEST_ASSERT_EQUAL_UINT(n, got.size());
  TEST_ASSERT_EQUAL_MEMORY(expect, got.data(), n);
}

// Asserts that got equals the ASCII text.
void expect_text(std::span<const uint8_t> got, std::string_view text)
{
  TEST_ASSERT_EQUAL_UINT(text.size(), got.size());
  TEST_ASSERT_EQUAL_MEMORY(text.data(), got.data(), text.size());
}

// Byte view of a text.
std::span<const uint8_t> bytes_of(std::string_view text)
{
  return {reinterpret_cast<const uint8_t *>(text.data()), text.size()};
}

// Fills the synthetic factory pair, project IV and private key used by device.js tests.
void load_identity(uint8_t factory_key[16], uint8_t factory_iv[16], uint8_t project_iv[16], uint8_t private_key[16])
{
  decode_hex(kFactoryKeyHex, factory_key, 16);
  decode_hex(kFactoryIvHex, factory_iv, 16);
  decode_hex(kProjectIvHex, project_iv, 16);
  uint8_t base[16];
  uint8_t expect[16];
  decode_hex(kMixHex, base, 16);
  decode_hex(kPrivateHex, expect, 16);
  const uint8_t secret[8] = {'T', 'e', 's', 't', 'K', 'e', 'y', '!'};
  static_assert(sizeof(kSecret) == 9);
  uint8_t mixed[16];
  TEST_ASSERT_TRUE(grenton::proto::mix(base, secret, mixed));
  std::memcpy(private_key, mixed, 16);
  TEST_ASSERT_EQUAL_MEMORY(expect, private_key, 16);
}

// KeyStore with the synthetic keys and the shared Rng.
KeyStore make_store(Rng &rng, uint8_t factory_key[16], uint8_t factory_iv[16], const uint8_t private_key[16])
{
  return KeyStore(std::span<const uint8_t, 16>(factory_key, 16), std::span<const uint8_t, 16>(factory_iv, 16),
                  std::span<const uint8_t, 16>(private_key, 16), fill_random, &rng);
}

// True when `proof` is AES(private key, device IV, mangled `rand`): the proof OM checks.
bool project_proof(Aes128Ref &aes, std::span<const uint8_t> proof, std::span<const uint8_t> device_iv,
                   std::span<const uint8_t> rand, std::span<const uint8_t> private_key)
{
  uint8_t mangled[32];
  TEST_ASSERT_TRUE(rand.size() <= sizeof(mangled));
  TEST_ASSERT_TRUE(grenton::proto::mangle(rand, std::span<uint8_t>(mangled, rand.size())));
  uint8_t expect[48];
  const auto sealed = grenton::proto::seal(aes, private_key, device_iv, std::span<const uint8_t>(mangled, rand.size()),
                                           expect);
  return sealed.status == CryptStatus::Ok && sealed.size == proof.size() &&
         std::memcmp(expect, proof.data(), proof.size()) == 0;
}

// Raw buffer for open_frame(): ciphertext + kRawExtra bytes.
constexpr size_t kRawCap = 192 + grenton::proto::kRawExtra;

// Opens `cipher` with `store` into `raw` (kRawCap bytes).
OpenResult open_bytes(KeyStore &store, Aes128Ref &aes, std::span<const uint8_t> cipher, uint8_t *raw)
{
  return store.open_frame(aes, cipher, std::span<uint8_t>(raw, kRawCap));
}

// Opens a hex-encoded datagram with `store` into `raw` (kRawCap bytes).
OpenResult open_hex(KeyStore &store, Aes128Ref &aes, const char *hex, uint8_t *raw)
{
  uint8_t cipher[192];
  const size_t n = decode_hex(hex, cipher, sizeof(cipher));
  return open_bytes(store, aes, std::span<const uint8_t>(cipher, n), raw);
}

// Seals `text` with `key`/`iv` into `out` and returns the ciphertext view.
std::span<const uint8_t> seal_text(Aes128Ref &aes, const uint8_t *key, const uint8_t *iv, std::span<const uint8_t> text,
                                   uint8_t *out, size_t cap)
{
  const auto sealed = grenton::proto::seal(aes, std::span<const uint8_t>(key, 16), std::span<const uint8_t>(iv, 16),
                                           text, std::span<uint8_t>(out, cap));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Ok), static_cast<int>(sealed.status));
  return {out, sealed.size};
}

// Asserts status and frame type of an open result.
void expect_open(const OpenResult &got, OpenStatus status, FrameType type)
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(status), static_cast<int>(got.status));
  if (status == OpenStatus::Opened)
  {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(type), static_cast<int>(got.frame.type));
  }
}

// Asserts the current key index.
void expect_key(const KeyStore &store, KeyIndex index)
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(index), static_cast<int>(store.current_key()));
}

// Asserts that `cipher` opens with `key`/`iv` to exactly `text`.
void expect_sealed_text(Aes128Ref &aes, std::span<const uint8_t> cipher, const uint8_t *key, const uint8_t *iv,
                        std::string_view text)
{
  uint8_t back[256];
  const auto opened = grenton::proto::open(aes, std::span<const uint8_t>(key, 16), std::span<const uint8_t>(iv, 16),
                                           cipher, std::span<uint8_t>(back, cipher.size()));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Ok), static_cast<int>(opened.status));
  expect_text(std::span<const uint8_t>(back, opened.size), text);
}

// Seals `text` with the store's current key and IV and checks it opens with `key`/`iv`.
void expect_answer_key(KeyStore &store, Aes128Ref &aes, const uint8_t *key, const uint8_t *iv)
{
  uint8_t cipher[32];
  const auto sealed = store.seal(aes, bytes_of("resp:OK"), cipher);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Ok), static_cast<int>(sealed.status));
  expect_sealed_text(aes, std::span<const uint8_t>(cipher, sealed.size), key, iv, "resp:OK");
}

// A non-blank project key: bytes 0..3 differ.
void fill_good_key(uint8_t key[16])
{
  for (int i = 0; i < 16; ++i)
  {
    key[i] = static_cast<uint8_t>(0x10 + 7 * i);
  }
}

// Builds the plain req_set_key text carrying key and iv; returns its length.
size_t craft_set_key(uint8_t *out, size_t cap, const uint8_t key[16], const uint8_t iv[16])
{
  constexpr char kPrefix[] = "req_set_key:";
  const size_t n = 32 + 1 + 16 + 1 + sizeof(kPrefix) - 1 + 16 + 2;
  TEST_ASSERT_TRUE(n <= cap);
  std::memset(out, 0x44, 32);
  out[32] = ':';
  std::memcpy(out + 33, iv, 16);
  out[49] = ':';
  std::memcpy(out + 50, kPrefix, sizeof(kPrefix) - 1);
  std::memcpy(out + 62, key, 16);
  out[78] = '\r';
  out[79] = '\n';
  return n;
}

// Builds a plain req_discovery_clu layout: 32 B of `fill` as the inner block, the iv, the tail.
size_t craft_discovery(uint8_t *out, size_t cap, const uint8_t iv[16], uint8_t fill = 0x11)
{
  constexpr char kTail[] = "req_discovery_clu:10.0.0.2\r\n";
  const size_t n = 32 + 1 + 16 + 1 + sizeof(kTail) - 1;
  TEST_ASSERT_TRUE(n <= cap);
  std::memset(out, fill, 32);
  out[32] = ':';
  std::memcpy(out + 33, iv, 16);
  out[49] = ':';
  std::memcpy(out + 50, kTail, sizeof(kTail) - 1);
  return n;
}

// Synthetic identity of the device.js run.
struct Identity
{
  uint8_t factory_key[16];
  uint8_t factory_iv[16];
  uint8_t project_iv[16];
  uint8_t private_key[16];

  // Loads the synthetic keys.
  Identity()
  {
    load_identity(factory_key, factory_iv, project_iv, private_key);
  }
};

// Runs a whole discovery like the firmware: open (Grenton key), request, answer, key switch.  Returns the answer.
size_t discover(KeyStore &store, Aes128Ref &aes, const Identity &id, uint8_t *answer, size_t cap)
{
  uint8_t layout[96];
  const size_t layout_n = craft_discovery(layout, sizeof(layout), id.project_iv);
  uint8_t cipher[128];
  const auto sealed = seal_text(aes, id.factory_key, id.factory_iv, std::span<const uint8_t>(layout, layout_n),
                                cipher, sizeof cipher);
  uint8_t raw[kRawCap];
  const OpenResult opened = open_bytes(store, aes, sealed, raw);
  expect_open(opened, OpenStatus::Opened, FrameType::ReqDiscoveryClu);
  TEST_ASSERT_TRUE(store.on_discovery_request(aes, std::span<const uint8_t>(raw, opened.raw_size)));
  const auto len = store.discovery_answer(aes, 0x01020304u, std::span<const uint8_t, 6>(kMac, 6),
                                          std::span<uint8_t>(answer, cap));
  TEST_ASSERT_TRUE(len.has_value());
  store.after_discovery_sent();
  return *len;
}

// Opens a set_key frame sealed with `opener_key`/`opener_iv` and applies it.
void apply_set_key(KeyStore &store, Aes128Ref &aes, const uint8_t key[16], const uint8_t iv[16],
                   const uint8_t *opener_key, const uint8_t *opener_iv)
{
  uint8_t plain[80];
  const size_t n = craft_set_key(plain, sizeof plain, key, iv);
  uint8_t cipher[96];
  const auto sealed = seal_text(aes, opener_key, opener_iv, std::span<const uint8_t>(plain, n), cipher, sizeof cipher);
  uint8_t raw[kRawCap];
  const OpenResult opened = open_bytes(store, aes, sealed, raw);
  expect_open(opened, OpenStatus::Opened, FrameType::ReqSetKey);
  store.set_key(std::span<const uint8_t>(raw, opened.raw_size));
}

} // namespace

// Unity hook: nothing to set up.
void setUp() {}
// Unity hook: nothing to tear down.
void tearDown() {}

// Discovery delay is 100 x (ms % 100) + 1 (F-13).
void test_discovery_delay_matches_f13()
{
  TEST_ASSERT_EQUAL_UINT(1, grenton::proto::discovery_delay_ms(0));
  TEST_ASSERT_EQUAL_UINT(9901, grenton::proto::discovery_delay_ms(99));
  TEST_ASSERT_EQUAL_UINT(1, grenton::proto::discovery_delay_ms(100));
  TEST_ASSERT_EQUAL_UINT(4501, grenton::proto::discovery_delay_ms(345));
  TEST_ASSERT_EQUAL_UINT(4501, grenton::proto::discovery_delay_ms(12345));
}

// resp_refresh_modules countdown (F-09b): fires once at the delay, not before; time while a discovery
// answer waits is not counted; cancel and re-arm.
void test_refresh_modules_countdown_pauses_for_discovery()
{
  grenton::proto::PausableCountdown countdown;
  TEST_ASSERT_FALSE(countdown.step(100, false));
  countdown.arm(grenton::proto::discovery_delay_ms(1234), 1000);
  TEST_ASSERT_EQUAL_UINT32(3401u, countdown.left_ms());
  TEST_ASSERT_FALSE(countdown.step(4400, false));
  TEST_ASSERT_EQUAL_UINT32(1u, countdown.left_ms());
  // Paused: 5 s pass while discovery waits, nothing is counted.
  TEST_ASSERT_FALSE(countdown.step(9400, true));
  TEST_ASSERT_EQUAL_UINT32(1u, countdown.left_ms());
  TEST_ASSERT_TRUE(countdown.step(9401, false));
  TEST_ASSERT_FALSE(countdown.armed());
  TEST_ASSERT_FALSE(countdown.step(20000, false));
  // Past the delay in one step: fires at once; wrap of the millisecond clock is counted correctly.
  countdown.arm(1, 0xFFFFFFF0u);
  TEST_ASSERT_TRUE(countdown.step(0x10u, false));
  countdown.arm(100, 0);
  countdown.cancel();
  TEST_ASSERT_FALSE(countdown.armed());
  TEST_ASSERT_FALSE(countdown.step(200, false));
}

// The blank test of Crypt_SetCurrentKey / Crypt_Init, transcribed from the asm (img:0x8d560): bytes 0..3 equal and,
// for 4..7 and 8..15, bit 0 of the AND with the last byte 0xff, or the last byte 0, or a non-zero first byte.
void test_crypt_key_blank_truth_table()
{
  uint8_t key[16] = {};
  // All zeros and all 0xff: blank.
  TEST_ASSERT_TRUE(grenton::proto::crypt_key_blank(key));
  std::memset(key, 0xff, sizeof key);
  TEST_ASSERT_TRUE(grenton::proto::crypt_key_blank(key));
  // Bytes 0..3 not equal: never blank.
  key[2] = 0xfe;
  TEST_ASSERT_FALSE(grenton::proto::crypt_key_blank(key));
  // 'B' x 16: bytes 0..3 equal, the other groups non-zero -> blank (the quirk of the compiled test).
  std::memset(key, 'B', sizeof key);
  TEST_ASSERT_TRUE(grenton::proto::crypt_key_blank(key));
  // Group 4..7: zeros in 4..6 with a non-zero last byte -> not blank.
  std::memset(key, 0, sizeof key);
  key[7] = 0x01;
  TEST_ASSERT_FALSE(grenton::proto::crypt_key_blank(key));
  // Same with the last byte 0xff: AND of 4..6 is 0, so not blank either.
  key[7] = 0xff;
  TEST_ASSERT_FALSE(grenton::proto::crypt_key_blank(key));
  // 0xff in 4..7 -> blank again (bit 0 of the AND set).
  key[4] = key[5] = key[6] = 0xff;
  TEST_ASSERT_TRUE(grenton::proto::crypt_key_blank(key));
  // Group 8..15: zeros in 8..14 with a non-zero last byte -> not blank.
  std::memset(key, 0, sizeof key);
  key[15] = 0x80;
  TEST_ASSERT_FALSE(grenton::proto::crypt_key_blank(key));
  // A typical random key is not blank.
  fill_good_key(key);
  TEST_ASSERT_FALSE(grenton::proto::crypt_key_blank(key));
}

// Full device.js handshake bytes with one current key: discovery opened with the Grenton key, the private key and
// discovery IV after the answer, set_key keeps the private key because 'B' x 16 is blank, a second discovery proves
// the project key from RAM.
void test_device_js_handshake_single_key()
{
  Aes128Ref aes;
  Rng rng;
  Identity id;
  KeyStore store = make_store(rng, id.factory_key, id.factory_iv, id.private_key);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Factory), static_cast<int>(store.phase()));
  expect_key(store, KeyIndex::Grenton);

  uint8_t rand1[30];
  TEST_ASSERT_TRUE(rng.fill(rand1));
  uint8_t raw[kRawCap];
  const OpenResult disc1 = open_hex(store, aes, kDisc1Req, raw);
  expect_open(disc1, OpenStatus::Opened, FrameType::ReqDiscoveryClu);
  TEST_ASSERT_FALSE(disc1.via_grenton);
  TEST_ASSERT_TRUE(store.on_discovery_request(aes, std::span<const uint8_t>(raw, disc1.raw_size)));
  uint8_t reply[192];
  const auto first = store.discovery_answer(aes, kSn, kMac, reply);
  TEST_ASSERT_TRUE(first.has_value());
  expect_hex(std::span<const uint8_t>(reply, *first), kDisc1Resp);
  store.after_discovery_sent();
  expect_key(store, KeyIndex::Private);

  const OpenResult set_ip = open_hex(store, aes, kSetIpReq, raw);
  expect_open(set_ip, OpenStatus::Opened, FrameType::ReqSetCluIp);
  TEST_ASSERT_EQUAL_STRING("req_set_clu_ip:01020304:10.1.0.20:10.1.0.1\r\n",
                           std::string(grenton::proto::c_string(std::span<const uint8_t>(raw, set_ip.raw_size)))
                               .c_str());
  uint8_t set_ip_cipher[64];
  const auto set_ip_sealed = store.seal(aes, bytes_of("resp_set_clu_ip:01020304:10.1.0.20"), set_ip_cipher);
  expect_hex(std::span<const uint8_t>(set_ip_cipher, set_ip_sealed.size), kSetIpResp);

  uint8_t discard[32];
  TEST_ASSERT_TRUE(rng.fill(discard));
  const OpenResult set_key = open_hex(store, aes, kSetKeyReq, raw);
  expect_open(set_key, OpenStatus::Opened, FrameType::ReqSetKey);
  store.set_key(std::span<const uint8_t>(raw, set_key.raw_size));
  // 'B' x 16 is blank: the private key stays current, only the IV changes to the project IV.
  expect_key(store, KeyIndex::Private);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Project), static_cast<int>(store.phase()));
  expect_answer_key(store, aes, id.private_key, id.project_iv);
  KeyPair pair;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PersistNeed::NotProject), static_cast<int>(store.start_ftp(pair)));

  uint8_t rand2[30];
  TEST_ASSERT_TRUE(rng.fill(rand2));
  const OpenResult disc2 = open_hex(store, aes, kDisc2Req, raw);
  expect_open(disc2, OpenStatus::Opened, FrameType::ReqDiscoveryClu);
  TEST_ASSERT_TRUE(disc2.via_grenton);
  TEST_ASSERT_TRUE(store.on_discovery_request(aes, std::span<const uint8_t>(raw, disc2.raw_size)));
  const auto second = store.discovery_answer(aes, kSn, kMac, reply);
  TEST_ASSERT_TRUE(second.has_value());
  expect_hex(std::span<const uint8_t>(reply, *second), kDisc2Resp);
  uint8_t body[192];
  const auto opened_second = grenton::proto::open(aes, id.factory_key, id.project_iv,
                                                  std::span<const uint8_t>(reply, *second), body);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Ok), static_cast<int>(opened_second.status));
  TEST_ASSERT_TRUE(project_proof(aes, std::span<const uint8_t>(body, 32), std::span<const uint8_t>(body + 33, 16),
                                 rand2, id.private_key));
}

// After the discovery answer only the current key opens frames: the project key no longer does, the private key
// with the discovery IV does, a discovery sealed with the Grenton key still opens through the retry.
void test_single_current_key_after_discovery()
{
  Aes128Ref aes;
  Rng rng;
  Identity id;
  KeyStore store = make_store(rng, id.factory_key, id.factory_iv, id.private_key);
  uint8_t project_key[16];
  fill_good_key(project_key);
  KeyPair stored{};
  std::memcpy(stored.key, project_key, 16);
  std::memcpy(stored.iv, id.project_iv, 16);
  store.init(&stored);
  expect_key(store, KeyIndex::Project);

  uint8_t answer[128];
  const size_t n = discover(store, aes, id, answer, sizeof answer);
  expect_key(store, KeyIndex::Private);
  uint8_t body[128];
  const auto opened =
      grenton::proto::open(aes, id.factory_key, id.project_iv, std::span<const uint8_t>(answer, n), body);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Ok), static_cast<int>(opened.status));
  const uint8_t *disc_iv = body + 33;

  uint8_t cipher[64];
  uint8_t raw[kRawCap];
  const auto by_project =
      seal_text(aes, project_key, id.project_iv, bytes_of("req_check_alive:a:1"), cipher, sizeof cipher);
  expect_open(open_bytes(store, aes, by_project, raw), OpenStatus::NotOpened, FrameType::None);
  const auto by_private =
      seal_text(aes, id.private_key, disc_iv, bytes_of("req_check_alive:a:1"), cipher, sizeof cipher);
  const OpenResult ok = open_bytes(store, aes, by_private, raw);
  expect_open(ok, OpenStatus::Opened, FrameType::ReqCheckAlive);
  TEST_ASSERT_FALSE(ok.via_grenton);
  // Answers are sealed with the current pair.
  expect_answer_key(store, aes, id.private_key, disc_iv);

  // A req_set_key with a good key makes the project key current again.
  uint8_t new_key[16];
  fill_good_key(new_key);
  new_key[0] = 0x99;
  apply_set_key(store, aes, new_key, id.project_iv, id.private_key, disc_iv);
  expect_key(store, KeyIndex::Project);
  expect_answer_key(store, aes, new_key, id.project_iv);
}

// A discovery request changes the IV at once; the key changes only after the answer.  A frame in between opens with
// (current key, request IV), and the answer is sealed with the IV current at send time.
void test_frame_between_request_and_answer()
{
  Aes128Ref aes;
  Rng rng;
  Identity id;
  KeyStore store = make_store(rng, id.factory_key, id.factory_iv, id.private_key);
  uint8_t project_key[16];
  fill_good_key(project_key);
  KeyPair stored{};
  std::memcpy(stored.key, project_key, 16);
  std::memcpy(stored.iv, id.project_iv, 16);
  store.init(&stored);

  uint8_t req_iv[16];
  std::memset(req_iv, 0x3c, sizeof req_iv);
  uint8_t layout[96];
  const size_t layout_n = craft_discovery(layout, sizeof layout, req_iv);
  uint8_t cipher[128];
  const auto sealed =
      seal_text(aes, id.factory_key, id.factory_iv, std::span<const uint8_t>(layout, layout_n), cipher, sizeof cipher);
  uint8_t raw[kRawCap];
  const OpenResult opened = open_bytes(store, aes, sealed, raw);
  expect_open(opened, OpenStatus::Opened, FrameType::ReqDiscoveryClu);
  TEST_ASSERT_TRUE(opened.via_grenton);
  TEST_ASSERT_TRUE(store.on_discovery_request(aes, std::span<const uint8_t>(raw, opened.raw_size)));
  expect_key(store, KeyIndex::Project);
  expect_answer_key(store, aes, project_key, req_iv);

  uint8_t alive[64];
  const auto between = seal_text(aes, project_key, req_iv, bytes_of("req_check_alive:a:2"), alive, sizeof alive);
  expect_open(open_bytes(store, aes, between, raw), OpenStatus::Opened, FrameType::ReqCheckAlive);

  uint8_t answer[128];
  const auto len = store.discovery_answer(aes, kSn, kMac, answer);
  TEST_ASSERT_TRUE(len.has_value());
  uint8_t body[128];
  const auto back = grenton::proto::open(aes, id.factory_key, req_iv, std::span<const uint8_t>(answer, *len), body);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Ok), static_cast<int>(back.status));
  expect_text(std::span<const uint8_t>(body + 50, 19), "resp_discovery_clu:");
}

// The discovery proof covers r bytes: the decrypted length when the pad is valid, else 31 (bad pad of OM's block).
void test_discovery_proof_length()
{
  Aes128Ref aes;
  Identity id;
  bool allow = true;
  KeyStore store(std::span<const uint8_t, 16>(id.factory_key, 16), std::span<const uint8_t, 16>(id.factory_iv, 16),
                 std::span<const uint8_t, 16>(id.private_key, 16), fill_when_allowed, &allow);
  // The project buffer is zero: OM's block is decrypted with a zero key.
  const uint8_t zero_key[16] = {};
  uint8_t req_iv[16];
  std::memset(req_iv, 0x21, sizeof req_iv);

  // Valid pad: 30 bytes of rand.
  uint8_t rand30[30];
  std::memset(rand30, 0x41, sizeof rand30);
  uint8_t inner[32];
  seal_text(aes, zero_key, req_iv, std::span<const uint8_t>(rand30, 30), inner, sizeof inner);
  uint8_t layout[96];
  const size_t layout_n = craft_discovery(layout, sizeof layout, req_iv);
  std::memcpy(layout, inner, 32);
  TEST_ASSERT_TRUE(store.on_discovery_request(aes, std::span<const uint8_t>(layout, layout_n)));
  uint8_t answer[128];
  auto len = store.discovery_answer(aes, kSn, kMac, answer);
  uint8_t body[128];
  grenton::proto::open(aes, id.factory_key, req_iv, std::span<const uint8_t>(answer, *len), body);
  uint8_t disc_iv[16];
  std::memset(disc_iv, 0x5a, sizeof disc_iv);
  TEST_ASSERT_TRUE(project_proof(aes, std::span<const uint8_t>(body, 32), disc_iv, rand30, id.private_key));

  // Bad pad (garbage block): the first 31 decrypted bytes are mangled.
  std::memset(layout, 0x77, 32);
  TEST_ASSERT_TRUE(store.on_discovery_request(aes, std::span<const uint8_t>(layout, layout_n)));
  len = store.discovery_answer(aes, kSn, kMac, answer);
  grenton::proto::open(aes, id.factory_key, req_iv, std::span<const uint8_t>(answer, *len), body);
  uint8_t decrypted[32];
  TEST_ASSERT_TRUE(aes.decrypt(std::span<const uint8_t>(zero_key, 16), std::span<const uint8_t>(req_iv, 16),
                               std::span<const uint8_t>(layout, 32), decrypted));
  TEST_ASSERT_TRUE(project_proof(aes, std::span<const uint8_t>(body, 32), disc_iv,
                                 std::span<const uint8_t>(decrypted, 31), id.private_key));
}

// req_set_key always takes the bytes: a bare frame gives a zero key (blank: current key unchanged) and a zero IV.
void test_set_key_bare_frame()
{
  Aes128Ref aes;
  Rng rng;
  Identity id;
  KeyStore store = make_store(rng, id.factory_key, id.factory_iv, id.private_key);
  uint8_t raw[kRawCap] = {};
  std::memcpy(raw, "req_set_key", 11);
  store.set_key(std::span<const uint8_t>(raw, 11 + grenton::proto::kRawExtra));
  expect_key(store, KeyIndex::Grenton);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Project), static_cast<int>(store.phase()));
  const uint8_t zero_iv[16] = {};
  expect_answer_key(store, aes, id.factory_key, zero_iv);
}

// Bad padding does not stop a frame: the decrypted bytes stay, the text ends at the first NUL.
void test_bad_padding_processed()
{
  Aes128Ref aes;
  Rng rng;
  Identity id;
  KeyStore store = make_store(rng, id.factory_key, id.factory_iv, id.private_key);
  uint8_t stored_key[16];
  fill_good_key(stored_key);
  KeyPair stored{};
  std::memcpy(stored.key, stored_key, 16);
  std::memcpy(stored.iv, id.project_iv, 16);
  store.init(&stored);
  // "req:a:1:return 1" + NUL + 15 bytes, last byte 0: pad byte 0 is invalid (CLU -2).
  uint8_t plain[32] = {};
  std::memcpy(plain, "req:a:1:return 1", 16);
  std::memset(plain + 17, 0x33, 14);
  uint8_t cipher[32];
  TEST_ASSERT_TRUE(aes.encrypt(std::span<const uint8_t>(stored_key, 16), std::span<const uint8_t>(id.project_iv, 16),
                               plain, cipher));
  uint8_t raw[kRawCap];
  const OpenResult opened = open_bytes(store, aes, cipher, raw);
  expect_open(opened, OpenStatus::Opened, FrameType::Req);
  TEST_ASSERT_EQUAL_UINT(32 + grenton::proto::kRawExtra, opened.raw_size);
  const std::string_view text = grenton::proto::c_string(std::span<const uint8_t>(raw, opened.raw_size));
  TEST_ASSERT_EQUAL_STRING_LEN("req:a:1:return 1", text.data(), text.size());
  TEST_ASSERT_EQUAL_UINT(16, text.size());
  TEST_ASSERT_EQUAL_UINT8(0x33, raw[20]);
  TEST_ASSERT_EQUAL_UINT8(0, raw[32]);

  // A length that is not a multiple of 16 leaves the zeroed buffer: no type.
  expect_open(open_bytes(store, aes, std::span<const uint8_t>(cipher, 20), raw), OpenStatus::NotOpened,
              FrameType::None);
  TEST_ASSERT_EQUAL_UINT8(0, raw[0]);
  // A raw buffer shorter than ciphertext + 55 is refused.
  const OpenResult bad = store.open_frame(aes, cipher, std::span<uint8_t>(raw, 32 + 54));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(OpenStatus::BadBuffer), static_cast<int>(bad.status));
}

// The Grenton retry accepts only discovery: another frame sealed with the Grenton key is not opened while the
// current key is another one; with the Grenton key current it opens directly.
void test_grenton_retry_only_for_discovery()
{
  Aes128Ref aes;
  Rng rng;
  Identity id;
  KeyStore store = make_store(rng, id.factory_key, id.factory_iv, id.private_key);
  uint8_t cipher[64];
  uint8_t raw[kRawCap];
  const auto alive = seal_text(aes, id.factory_key, id.factory_iv, bytes_of("req_check_alive:a:1"), cipher,
                               sizeof cipher);
  expect_open(open_bytes(store, aes, alive, raw), OpenStatus::Opened, FrameType::ReqCheckAlive);
  uint8_t answer[128];
  discover(store, aes, id, answer, sizeof answer);
  expect_open(open_bytes(store, aes, alive, raw), OpenStatus::NotOpened, FrameType::None);
  const auto unknown = seal_text(aes, id.factory_key, id.factory_iv, bytes_of("not-a-frame"), cipher, sizeof cipher);
  expect_open(open_bytes(store, aes, unknown, raw), OpenStatus::NotOpened, FrameType::None);
}

// Captured calls of a PlainHook in the hook test.
struct PlainCapture
{
  int calls = 0;
  std::string text;
};

// PlainHook of the test: counts the calls and keeps the text up to the first NUL.
void capture_plain(void *context, std::span<const uint8_t> plain)
{
  auto *c = static_cast<PlainCapture *>(context);
  c->calls += 1;
  c->text.assign(reinterpret_cast<const char *>(plain.data()), strnlen(reinterpret_cast<const char *>(plain.data()),
                                                                          plain.size()));
}

// msg_debug hooks: open_frame passes the first decryption once – an opened frame, a frame of no known type and one
// sealed with another key (the bytes the current key gives, not the Grenton retry); discovery_answer passes the
// plain answer that it seals.
void test_plain_hooks()
{
  Aes128Ref aes;
  Rng rng;
  Identity id;
  KeyStore store = make_store(rng, id.factory_key, id.factory_iv, id.private_key);
  uint8_t cipher[64];
  uint8_t raw[kRawCap];
  PlainCapture cap;
  const grenton::proto::PlainHook hook{&capture_plain, &cap};
  const auto alive = seal_text(aes, id.factory_key, id.factory_iv, bytes_of("req_check_alive:a:1"), cipher,
                               sizeof cipher);
  expect_open(store.open_frame(aes, alive, std::span<uint8_t>(raw, kRawCap), hook), OpenStatus::Opened,
              FrameType::ReqCheckAlive);
  TEST_ASSERT_EQUAL_INT(1, cap.calls);
  TEST_ASSERT_EQUAL_STRING("req_check_alive:a:1", cap.text.c_str());
  const auto unknown = seal_text(aes, id.factory_key, id.factory_iv, bytes_of("not-a-frame"), cipher, sizeof cipher);
  expect_open(store.open_frame(aes, unknown, std::span<uint8_t>(raw, kRawCap), hook), OpenStatus::NotOpened,
              FrameType::None);
  TEST_ASSERT_EQUAL_INT(2, cap.calls);
  TEST_ASSERT_EQUAL_STRING("not-a-frame", cap.text.c_str());
  uint8_t answer[128];
  discover(store, aes, id, answer, sizeof answer);
  const auto again = seal_text(aes, id.factory_key, id.factory_iv, bytes_of("req_check_alive:a:1"), cipher,
                               sizeof cipher);
  cap = PlainCapture{};
  store.open_frame(aes, again, std::span<uint8_t>(raw, kRawCap), hook);
  TEST_ASSERT_EQUAL_INT(1, cap.calls);
  TEST_ASSERT_TRUE(cap.text != "req_check_alive:a:1");
}

// discovery_answer passes the plain answer it seals to its hook.
void test_discovery_answer_plain_hook()
{
  Aes128Ref aes;
  Rng rng;
  Identity id;
  KeyStore store = make_store(rng, id.factory_key, id.factory_iv, id.private_key);
  uint8_t layout[96];
  const size_t layout_n = craft_discovery(layout, sizeof(layout), id.project_iv);
  uint8_t cipher[128];
  const auto sealed = seal_text(aes, id.factory_key, id.factory_iv, std::span<const uint8_t>(layout, layout_n),
                                cipher, sizeof cipher);
  uint8_t raw[kRawCap];
  const OpenResult opened = open_bytes(store, aes, sealed, raw);
  TEST_ASSERT_TRUE(store.on_discovery_request(aes, std::span<const uint8_t>(raw, opened.raw_size)));
  PlainCapture cap;
  uint8_t answer[128];
  const auto len = store.discovery_answer(aes, 0x01020304u, std::span<const uint8_t, 6>(kMac, 6),
                                          std::span<uint8_t>(answer, sizeof answer),
                                          grenton::proto::PlainHook{&capture_plain, &cap});
  TEST_ASSERT_TRUE(len.has_value());
  TEST_ASSERT_EQUAL_INT(1, cap.calls);
  uint8_t body[128];
  const auto back = grenton::proto::open(aes, id.factory_key, id.project_iv, std::span<const uint8_t>(answer, *len),
                                         body);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Ok), static_cast<int>(back.status));
  TEST_ASSERT_EQUAL_MEMORY(body + 50, "resp_discovery_clu:", 19);
}

// The factory phase accepts only discovery, set_clu_ip and set_key (D-13).
void test_factory_phase_rejects_other_frames()
{
  Rng rng;
  Identity id;
  KeyStore store = make_store(rng, id.factory_key, id.factory_iv, id.private_key);
  TEST_ASSERT_TRUE(store.reject_reason(FrameType::ReqDiscoveryClu).empty());
  TEST_ASSERT_TRUE(store.reject_reason(FrameType::ReqSetCluIp).empty());
  TEST_ASSERT_TRUE(store.reject_reason(FrameType::ReqSetKey).empty());
  TEST_ASSERT_EQUAL_STRING("factory phase", store.reject_reason(FrameType::Req).data());
  TEST_ASSERT_EQUAL_STRING("factory phase", store.reject_reason(FrameType::ReqStartFtp).data());
  TEST_ASSERT_EQUAL_STRING("factory phase", store.reject_reason(FrameType::ReqCheckAlive).data());
}

// Crypt_Init: nothing stored or a blank stored key -> Grenton key and IV; a good stored pair -> project key and IV.
void test_init_with_and_without_stored_pair()
{
  Aes128Ref aes;
  Rng rng;
  Identity id;
  KeyStore store = make_store(rng, id.factory_key, id.factory_iv, id.private_key);
  expect_key(store, KeyIndex::Grenton);
  expect_answer_key(store, aes, id.factory_key, id.factory_iv);
  TEST_ASSERT_FALSE(store.has_persisted());

  KeyPair blank{};
  std::memset(blank.key, 'B', 16);
  std::memcpy(blank.iv, id.project_iv, 16);
  store.init(&blank);
  expect_key(store, KeyIndex::Grenton);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Factory), static_cast<int>(store.phase()));
  expect_answer_key(store, aes, id.factory_key, id.factory_iv);
  TEST_ASSERT_TRUE(store.has_persisted());

  KeyPair good{};
  fill_good_key(good.key);
  std::memcpy(good.iv, id.project_iv, 16);
  store.init(&good);
  expect_key(store, KeyIndex::Project);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Project), static_cast<int>(store.phase()));
  expect_answer_key(store, aes, good.key, good.iv);
  TEST_ASSERT_TRUE(store.reject_reason(FrameType::ReqStartFtp).empty());
}

// req_start_ftp stores (project buffer, current IV) only while the project key is current; a stored pair is not
// written again; a later discovery request changes the IV, so the pair differs again.
void test_start_ftp_persist()
{
  Aes128Ref aes;
  Rng rng;
  Identity id;
  KeyStore store = make_store(rng, id.factory_key, id.factory_iv, id.private_key);
  KeyPair pair;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PersistNeed::NotProject), static_cast<int>(store.start_ftp(pair)));

  uint8_t answer[128];
  discover(store, aes, id, answer, sizeof answer);
  uint8_t body[128];
  grenton::proto::open(aes, id.factory_key, id.project_iv, std::span<const uint8_t>(answer, 96), body);
  uint8_t key[16];
  fill_good_key(key);
  apply_set_key(store, aes, key, id.project_iv, id.private_key, body + 33);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PersistNeed::Needed), static_cast<int>(store.start_ftp(pair)));
  TEST_ASSERT_EQUAL_MEMORY(key, pair.key, 16);
  TEST_ASSERT_EQUAL_MEMORY(id.project_iv, pair.iv, 16);
  store.commit_persisted(pair);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PersistNeed::Stored), static_cast<int>(store.start_ftp(pair)));

  uint8_t req_iv[16];
  std::memset(req_iv, 0x6b, sizeof req_iv);
  uint8_t layout[96];
  const size_t layout_n = craft_discovery(layout, sizeof layout, req_iv);
  TEST_ASSERT_TRUE(store.on_discovery_request(aes, std::span<const uint8_t>(layout, layout_n)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PersistNeed::Needed), static_cast<int>(store.start_ftp(pair)));
  TEST_ASSERT_EQUAL_MEMORY(req_iv, pair.iv, 16);
}

// req_reset (A-1): back to the boot state - the NVS pair when there is one, else the Grenton key with a zero project
// buffer; forget drops the NVS pair.
void test_reset_and_forget()
{
  Aes128Ref aes;
  Rng rng;
  Identity id;
  KeyStore store = make_store(rng, id.factory_key, id.factory_iv, id.private_key);
  uint8_t answer[128];
  discover(store, aes, id, answer, sizeof answer);
  uint8_t body[128];
  grenton::proto::open(aes, id.factory_key, id.project_iv, std::span<const uint8_t>(answer, 96), body);
  uint8_t key[16];
  fill_good_key(key);
  apply_set_key(store, aes, key, id.project_iv, id.private_key, body + 33);
  expect_key(store, KeyIndex::Project);
  // Nothing stored yet: reset goes back to the Grenton key, the RAM key is gone.
  store.reset();
  expect_key(store, KeyIndex::Grenton);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Factory), static_cast<int>(store.phase()));
  KeyPair pair;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PersistNeed::NotProject), static_cast<int>(store.start_ftp(pair)));

  KeyPair stored{};
  std::memcpy(stored.key, key, 16);
  std::memcpy(stored.iv, id.project_iv, 16);
  store.commit_persisted(stored);
  discover(store, aes, id, answer, sizeof answer);
  expect_key(store, KeyIndex::Private);
  store.reset();
  expect_key(store, KeyIndex::Project);
  expect_answer_key(store, aes, key, id.project_iv);
  // A discovery answer prepared before the reset is gone.
  TEST_ASSERT_FALSE(store.discovery_answer(aes, kSn, kMac, answer).has_value());

  store.forget();
  TEST_ASSERT_FALSE(store.has_persisted());
  expect_key(store, KeyIndex::Grenton);
  store.reset();
  expect_key(store, KeyIndex::Grenton);
  TEST_ASSERT_EQUAL_STRING("factory phase", store.reject_reason(FrameType::ReqStartFtp).data());
}

// Without random bytes no discovery answer is prepared (the IV buffer already took the request IV).
void test_failed_random_prepares_no_answer()
{
  Aes128Ref aes;
  Identity id;
  bool allow = false;
  KeyStore store(std::span<const uint8_t, 16>(id.factory_key, 16), std::span<const uint8_t, 16>(id.factory_iv, 16),
                 std::span<const uint8_t, 16>(id.private_key, 16), fill_when_allowed, &allow);
  uint8_t layout[96];
  const size_t layout_n = craft_discovery(layout, sizeof layout, id.project_iv);
  TEST_ASSERT_FALSE(store.on_discovery_request(aes, std::span<const uint8_t>(layout, layout_n)));
  uint8_t answer[128];
  TEST_ASSERT_FALSE(store.discovery_answer(aes, kSn, kMac, answer).has_value());
  expect_answer_key(store, aes, id.factory_key, id.project_iv);
  allow = true;
  TEST_ASSERT_TRUE(store.on_discovery_request(aes, std::span<const uint8_t>(layout, layout_n)));
  TEST_ASSERT_TRUE(store.discovery_answer(aes, kSn, kMac, answer).has_value());
}

// Runs the key-store tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_discovery_delay_matches_f13);
  RUN_TEST(test_refresh_modules_countdown_pauses_for_discovery);
  RUN_TEST(test_crypt_key_blank_truth_table);
  RUN_TEST(test_device_js_handshake_single_key);
  RUN_TEST(test_single_current_key_after_discovery);
  RUN_TEST(test_frame_between_request_and_answer);
  RUN_TEST(test_discovery_proof_length);
  RUN_TEST(test_set_key_bare_frame);
  RUN_TEST(test_bad_padding_processed);
  RUN_TEST(test_grenton_retry_only_for_discovery);
  RUN_TEST(test_plain_hooks);
  RUN_TEST(test_discovery_answer_plain_hook);
  RUN_TEST(test_factory_phase_rejects_other_frames);
  RUN_TEST(test_init_with_and_without_stored_pair);
  RUN_TEST(test_start_ftp_persist);
  RUN_TEST(test_reset_and_forget);
  RUN_TEST(test_failed_random_prepares_no_answer);
  return UNITY_END();
}
