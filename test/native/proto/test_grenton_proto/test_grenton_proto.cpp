// Tests of the CLU protocol primitives (lib/proto/grenton_proto): AES/PKCS#7, mix and mangle, frame
// identification and parsing with the CLU C-string rules, and the answer builders. pio test -e native.
// Hex vectors: test/native/fixtures/grenton/vectors.json (synthetic keys, not the factory constants).
#include <unity.h>

#include "grenton_crypto.h"
#include "grenton_frames.h"

#include "../../support/aes128_ref.h"

#include <ArduinoJson.h>

#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>

using grenton::proto::CryptStatus;
using grenton::proto::FrameType;
using grenton::proto::PadStatus;
using grenton::test::Aes128Ref;

namespace
{

// Value of one hex digit in `out`; false for any other character.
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
  if (ch >= 'A' && ch <= 'F')
  {
    out = static_cast<uint8_t>(ch - 'A' + 10);
    return true;
  }
  return false;
}

// Decodes `hex` into `out` (at most `cap` bytes) and returns the byte count.
size_t decode_hex(std::string_view hex, uint8_t *out, size_t cap)
{
  TEST_ASSERT_EQUAL_UINT(0, hex.size() % 2);
  TEST_ASSERT_TRUE(hex.size() / 2 <= cap);
  const size_t n = hex.size() / 2;
  for (size_t i = 0; i < n; ++i)
  {
    uint8_t hi = 0;
    uint8_t lo = 0;
    TEST_ASSERT_TRUE(nibble(hex[i * 2], hi));
    TEST_ASSERT_TRUE(nibble(hex[i * 2 + 1], lo));
    out[i] = static_cast<uint8_t>((hi << 4) | lo);
  }
  return n;
}

// Byte view of a text (no terminating NUL).
std::span<const uint8_t> bytes_of(std::string_view text)
{
  return {reinterpret_cast<const uint8_t *>(text.data()), text.size()};
}

// Asserts that `got` holds exactly the bytes of `expected`.
void expect_text(std::span<const uint8_t> got, std::string_view expected)
{
  TEST_ASSERT_EQUAL_UINT(expected.size(), got.size());
  TEST_ASSERT_EQUAL_MEMORY(expected.data(), got.data(), expected.size());
}

// Fills `buf` with the marker 0xa5 to detect writes.
void fill_mark(uint8_t *buf, size_t n)
{
  std::memset(buf, 0xa5, n);
}

// Asserts that `buf` still holds the 0xa5 marker everywhere.
void expect_untouched(const uint8_t *buf, size_t n)
{
  for (size_t i = 0; i < n; ++i)
  {
    TEST_ASSERT_EQUAL_UINT8(0xa5, buf[i]);
  }
}

} // namespace

// Unity hook: nothing to set up.
void setUp() {}
// Unity hook: nothing to tear down.
void tearDown() {}

// The reference AES gives FIPS-197 appendix C.1 (CBC with a zero IV equals ECB for one block).
void test_fips197_c1_aes128_cbc_zero_iv()
{
  // FIPS-197 dodatek C.1. IV zerowe: pierwszy blok CBC = ECB.
  const uint8_t key[16] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                           0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
  const uint8_t plain[16] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                             0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
  const uint8_t iv[16] = {};
  const uint8_t expect[16] = {0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30,
                              0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a};
  Aes128Ref aes;
  uint8_t cipher[16];
  TEST_ASSERT_TRUE(aes.encrypt(key, iv, plain, cipher));
  TEST_ASSERT_EQUAL_MEMORY(expect, cipher, sizeof(expect));
  uint8_t back[16];
  TEST_ASSERT_TRUE(aes.decrypt(key, iv, cipher, back));
  TEST_ASSERT_EQUAL_MEMORY(plain, back, sizeof(plain));
}

// mix (private key) and mangle give the bytes of vectors.json.
void test_mix_and_mangle_vectors()
{
  // test/native/fixtures/grenton/vectors.json
  uint8_t base[16];
  uint8_t mixed[16];
  uint8_t expect[16];
  decode_hex("11111111111111111111111111111111", base, sizeof(base));
  decode_hex("50535255545756595956575455525350", expect, sizeof(expect));
  const uint8_t secret[8] = {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H'};
  TEST_ASSERT_TRUE(grenton::proto::mix(base, secret, mixed));
  TEST_ASSERT_EQUAL_MEMORY(expect, mixed, sizeof(expect));

  uint8_t in[2];
  uint8_t out[2];
  decode_hex("ff05", in, sizeof(in));
  TEST_ASSERT_TRUE(grenton::proto::mangle(in, out));
  TEST_ASSERT_EQUAL_UINT8(0xfa, out[0]);
  TEST_ASSERT_EQUAL_UINT8(0xe2, out[1]);

  // Ten sam przypadek co protocol.test.js (bajt dodatni, bez przeniesienia znaku).
  const uint8_t positive[2] = {0x01, 0x02};
  TEST_ASSERT_TRUE(grenton::proto::mangle(positive, out));
  TEST_ASSERT_EQUAL_UINT8(0x03, out[0]);
  TEST_ASSERT_EQUAL_UINT8(0x0c, out[1]);

  TEST_ASSERT_TRUE(grenton::proto::mangle({}, {}));
  TEST_ASSERT_FALSE(grenton::proto::mangle(in, std::span<uint8_t>(out, 1)));

  // crypto.js mangle(Buffer.from('feff','hex')) – starszy bit na indeksie > 0.
  const uint8_t high[2] = {0xfe, 0xff};
  uint8_t high_out[2];
  TEST_ASSERT_TRUE(grenton::proto::mangle(high, high_out));
  TEST_ASSERT_EQUAL_UINT8(0x01, high_out[0]);
  TEST_ASSERT_EQUAL_UINT8(0x00, high_out[1]);
}

// Secret Key: exactly 8 printable ASCII characters 0x21..0x7e (D-12).
void test_secret_valid_d12()
{
  TEST_ASSERT_TRUE(grenton::proto::secret_valid("ABCDEFGH"));
  TEST_ASSERT_TRUE(grenton::proto::secret_valid("!234567~"));
  TEST_ASSERT_FALSE(grenton::proto::secret_valid("ABCDEFG"));
  TEST_ASSERT_FALSE(grenton::proto::secret_valid("ABCDEFGHI"));
  TEST_ASSERT_FALSE(grenton::proto::secret_valid("ABCD EFG"));
  TEST_ASSERT_FALSE(grenton::proto::secret_valid("ABCDEFG\x7f"));
  TEST_ASSERT_FALSE(grenton::proto::secret_valid(""));
}

// PKCS#7 pad / unpad edges and the sealed vector of vectors.json.
void test_pkcs7_pad_unpad_and_vector_cipher()
{
  // test/native/fixtures/grenton/vectors.json – pkcs7
  uint8_t key[16];
  uint8_t iv[16];
  uint8_t plain[3];
  uint8_t expect[16];
  decode_hex("00112233445566778899aabbccddeeff", key, sizeof(key));
  decode_hex("ffeeddccbbaa99887766554433221100", iv, sizeof(iv));
  decode_hex("616263", plain, sizeof(plain));
  decode_hex("5467a363998369d08208e9c49c32d344", expect, sizeof(expect));

  uint8_t padded[16];
  size_t written = 99;
  TEST_ASSERT_TRUE(grenton::proto::pkcs7_pad(plain, padded, written));
  TEST_ASSERT_EQUAL_UINT(16, written);
  TEST_ASSERT_EQUAL_UINT8('a', padded[0]);
  TEST_ASSERT_EQUAL_UINT8(13, padded[3]);
  TEST_ASSERT_EQUAL_UINT8(13, padded[15]);

  uint8_t too_small[15];
  fill_mark(too_small, sizeof(too_small));
  TEST_ASSERT_FALSE(grenton::proto::pkcs7_pad(plain, too_small, written));
  TEST_ASSERT_EQUAL_UINT(0, written);
  expect_untouched(too_small, sizeof(too_small));

  Aes128Ref aes;
  uint8_t cipher[16];
  const auto sealed = grenton::proto::seal(aes, key, iv, plain, cipher);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Ok), static_cast<int>(sealed.status));
  TEST_ASSERT_EQUAL_UINT(16, sealed.size);
  TEST_ASSERT_EQUAL_MEMORY(expect, cipher, sizeof(expect));

  uint8_t opened[16];
  const auto round = grenton::proto::open(aes, key, iv, cipher, opened);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Ok), static_cast<int>(round.status));
  TEST_ASSERT_EQUAL_UINT(3, round.size);
  TEST_ASSERT_EQUAL_MEMORY(plain, opened, 3);

  const auto short_pad = grenton::proto::pkcs7_unpad(std::span<const uint8_t>(plain, 3));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PadStatus::BadLength), static_cast<int>(short_pad.status));
  TEST_ASSERT_EQUAL_UINT(0, short_pad.size);

  uint8_t bad_len[15] = {};
  fill_mark(opened, sizeof(opened));
  const auto length = grenton::proto::open(aes, key, iv, bad_len, opened);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::BadLength), static_cast<int>(length.status));
  TEST_ASSERT_EQUAL_UINT(0, length.size);
  expect_untouched(opened, sizeof(opened));

  const auto empty = grenton::proto::open(aes, key, iv, {}, opened);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::BadLength), static_cast<int>(empty.status));

  uint8_t raw[16] = {};
  uint8_t raw_cipher[16];
  TEST_ASSERT_TRUE(aes.encrypt(key, iv, raw, raw_cipher));
  const auto padding = grenton::proto::open(aes, key, iv, raw_cipher, opened);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::BadPadding), static_cast<int>(padding.status));
  TEST_ASSERT_EQUAL_UINT(16, padding.size);
  TEST_ASSERT_EQUAL_MEMORY(raw, opened, 16);

  uint8_t mismatch[16];
  std::memset(mismatch, 0x04, sizeof(mismatch));
  mismatch[15] = 0x02;
  const auto uneven = grenton::proto::pkcs7_unpad(mismatch);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PadStatus::BadPadding), static_cast<int>(uneven.status));
  TEST_ASSERT_EQUAL_UINT(16, uneven.size);

  uint8_t full[16];
  std::memset(full, 0x10, sizeof(full));
  const auto all_pad = grenton::proto::pkcs7_unpad(full);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PadStatus::Ok), static_cast<int>(all_pad.status));
  TEST_ASSERT_EQUAL_UINT(0, all_pad.size);

  uint8_t tiny_out[8];
  fill_mark(tiny_out, sizeof(tiny_out));
  const auto small = grenton::proto::seal(aes, key, iv, plain, tiny_out);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::TooSmall), static_cast<int>(small.status));
  expect_untouched(tiny_out, sizeof(tiny_out));

  fill_mark(opened, sizeof(opened));
  const auto small_open = grenton::proto::open(aes, key, iv, cipher, std::span<uint8_t>(opened, 15));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::TooSmall), static_cast<int>(small_open.status));
  expect_untouched(opened, 15);

  const auto bad_key = grenton::proto::seal(aes, std::span<const uint8_t>(key, 15), iv, plain, cipher);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Failed), static_cast<int>(bad_key.status));

  uint8_t block[16];
  std::memset(block, 0xab, sizeof(block));
  uint8_t padded32[32];
  TEST_ASSERT_TRUE(grenton::proto::pkcs7_pad(block, padded32, written));
  TEST_ASSERT_EQUAL_UINT(32, written);
  TEST_ASSERT_EQUAL_MEMORY(block, padded32, 16);
  for (size_t i = 16; i < 32; ++i)
  {
    TEST_ASSERT_EQUAL_UINT8(0x10, padded32[i]);
  }

  uint8_t bad_pad[16] = {};
  bad_pad[15] = 0x11;
  const auto pad_11 = grenton::proto::pkcs7_unpad(bad_pad);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PadStatus::BadPadding), static_cast<int>(pad_11.status));
  TEST_ASSERT_EQUAL_UINT(16, pad_11.size);
  bad_pad[15] = 0xff;
  const auto pad_ff = grenton::proto::pkcs7_unpad(bad_pad);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PadStatus::BadPadding), static_cast<int>(pad_ff.status));
  TEST_ASSERT_EQUAL_UINT(16, pad_ff.size);
}

// Discovery and set_key fields at the fixed offsets of the 50-byte layout, also past a short frame.
void test_discovery_and_set_key_vectors()
{
  // test/native/fixtures/grenton/vectors.json – discoveryPlain, setKeyPlain
  constexpr std::string_view kDiscovery =
      "77e7329e33ce066fa0266c73832279d28e6d324b106233d8a0ca03116d5a4d76"
      "3a0102030405060708090a0b0c0d0e0f10"
      "3a7265715f646973636f766572795f636c753a31302e302e302e320d0a";
  constexpr std::string_view kSetKey =
      "4444444444444444444444444444444444444444444444444444444444444444"
      "3a0102030405060708090a0b0c0d0e0f10"
      "3a7265715f7365745f6b65793a11223344556677889900aabbccddeeff0d0a";
  uint8_t discovery[128];
  uint8_t set_key[128];
  const size_t discovery_len = decode_hex(kDiscovery, discovery, sizeof(discovery));
  const size_t set_key_len = decode_hex(kSetKey, set_key, sizeof(set_key));

  const auto discovered = grenton::proto::discovery_fields({discovery, discovery_len});
  uint8_t iv[16];
  uint8_t project_key[16];
  decode_hex("0102030405060708090a0b0c0d0e0f10", iv, sizeof(iv));
  decode_hex("11223344556677889900aabbccddeeff", project_key, sizeof(project_key));
  TEST_ASSERT_EQUAL_MEMORY(iv, discovered.iv, 16);

  uint8_t rand_bytes[30];
  std::memset(rand_bytes, 0x5a, sizeof(rand_bytes));
  Aes128Ref aes;
  uint8_t inner[32];
  const auto sealed = grenton::proto::seal(aes, project_key, iv, rand_bytes, inner);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Ok), static_cast<int>(sealed.status));
  TEST_ASSERT_EQUAL_MEMORY(inner, discovered.inner, 32);
  TEST_ASSERT_EQUAL_MEMORY(discovery, discovered.inner, 32);

  const auto identified = grenton::proto::identify_frame({discovery, discovery_len});
  TEST_ASSERT_TRUE(identified.has_value());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameType::ReqDiscoveryClu), static_cast<int>(identified->type));
  TEST_ASSERT_EQUAL_UINT(50, identified->offset);
  TEST_ASSERT_FALSE(identified->ignored);

  const auto key = grenton::proto::set_key_fields({set_key, set_key_len});
  TEST_ASSERT_EQUAL_MEMORY(iv, key.iv, 16);
  TEST_ASSERT_EQUAL_MEMORY(project_key, key.key, 16);
  TEST_ASSERT_EQUAL_UINT8(':', set_key[32]);
  TEST_ASSERT_EQUAL_UINT8(':', set_key[49]);
  TEST_ASSERT_EQUAL_UINT8('r', set_key[50]);
  const auto key_type = grenton::proto::identify_frame({set_key, set_key_len});
  TEST_ASSERT_TRUE(key_type.has_value());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameType::ReqSetKey), static_cast<int>(key_type->type));
  TEST_ASSERT_EQUAL_UINT(50, key_type->offset);

  // The CLU reads the fixed bytes whatever the frame holds: past a short frame they are zeros (I-17).
  const auto short_key = grenton::proto::set_key_fields({set_key, 70});
  TEST_ASSERT_EQUAL_MEMORY(project_key, short_key.key, 8);
  for (int i = 8; i < 16; ++i)
  {
    TEST_ASSERT_EQUAL_UINT8(0, short_key.key[i]);
  }
  const auto bare = grenton::proto::set_key_fields(bytes_of("req_set_key"));
  for (int i = 0; i < 16; ++i)
  {
    TEST_ASSERT_EQUAL_UINT8(0, bare.key[i]);
    TEST_ASSERT_EQUAL_UINT8(0, bare.iv[i]);
  }

  uint8_t exact[78];
  std::memset(exact, 0x44, 32);
  exact[32] = ':';
  for (int i = 0; i < 16; ++i)
  {
    exact[33 + i] = static_cast<uint8_t>(i + 1);
  }
  exact[49] = ':';
  std::memcpy(exact + 50, "req_set_key:", 12);
  uint8_t key_bytes[16];
  for (int i = 0; i < 16; ++i)
  {
    key_bytes[i] = static_cast<uint8_t>(0xa0 + i);
  }
  std::memcpy(exact + 62, key_bytes, 16);
  const auto exact_key = grenton::proto::set_key_fields(exact);
  TEST_ASSERT_EQUAL_MEMORY(key_bytes, exact_key.key, 16);
  TEST_ASSERT_EQUAL_MEMORY(exact + 33, exact_key.iv, 16);
}

// Type identification (F-12): layout offset, printable name, C-string end, every known and ignored name.
void test_identify_f12_edges_and_known_types()
{
  TEST_ASSERT_FALSE(grenton::proto::identify_frame({}).has_value());
  // C string: a NUL ends the name; "req_start_ftp" followed by NUL is the bare type.
  const uint8_t nul_end[] = {'r', 'e', 'q', '_', 'r', 'e', 's', 'e', 't', 0, 'x'};
  const auto nul_type = grenton::proto::identify_frame(nul_end);
  TEST_ASSERT_TRUE(nul_type.has_value());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameType::ReqReset), static_cast<int>(nul_type->type));

  const auto ftp = grenton::proto::identify_frame(bytes_of("req_start_ftp"));
  TEST_ASSERT_TRUE(ftp.has_value());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameType::ReqStartFtp), static_cast<int>(ftp->type));
  TEST_ASSERT_EQUAL_UINT(0, ftp->offset);

  const auto crlf = grenton::proto::identify_frame(bytes_of("req_start_ftp\r\n"));
  TEST_ASSERT_TRUE(crlf.has_value());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameType::ReqStartFtp), static_cast<int>(crlf->type));

  uint8_t dirty[4] = {'r', 'e', 'q', 0x01};
  TEST_ASSERT_FALSE(grenton::proto::identify_frame(dirty).has_value());
  uint8_t high[4] = {'r', 'e', 'q', 0x7f};
  TEST_ASSERT_FALSE(grenton::proto::identify_frame(high).has_value());

  uint8_t forty[40];
  std::memset(forty, 'a', sizeof(forty));
  TEST_ASSERT_FALSE(grenton::proto::identify_frame(forty).has_value());

  TEST_ASSERT_FALSE(grenton::proto::identify_frame(bytes_of("reqX")).has_value());
  TEST_ASSERT_FALSE(grenton::proto::identify_frame(bytes_of("REQ")).has_value());
  TEST_ASSERT_FALSE(grenton::proto::identify_frame(bytes_of("req_start_ftp;")).has_value());

  // 50 B (nie 51): znaczniki [32] i [49] nie wolno traktować jak układu discovery.
  uint8_t exact50[50];
  std::memset(exact50, 'b', sizeof(exact50));
  std::memcpy(exact50, "req_check_alive", 15);
  exact50[15] = ':';
  exact50[32] = ':';
  exact50[49] = ':';
  const auto no_shift = grenton::proto::identify_frame(exact50);
  TEST_ASSERT_TRUE(no_shift.has_value());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameType::ReqCheckAlive), static_cast<int>(no_shift->type));
  TEST_ASSERT_EQUAL_UINT(0, no_shift->offset);

  uint8_t shifted[59];
  std::memset(shifted, 'a', sizeof(shifted));
  shifted[32] = ':';
  shifted[49] = ':';
  std::memcpy(shifted + 50, "req_reset", 9);
  const auto with_shift = grenton::proto::identify_frame(shifted);
  TEST_ASSERT_TRUE(with_shift.has_value());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameType::ReqReset), static_cast<int>(with_shift->type));
  TEST_ASSERT_EQUAL_UINT(50, with_shift->offset);

  shifted[50] = 'R';
  TEST_ASSERT_FALSE(grenton::proto::identify_frame(shifted).has_value());

  const char *handled[] = {
      "req",
      "resp",
      "req_discovery_clu",
      "resp_discovery_clu",
      "req_set_clu_ip",
      "resp_set_clu_ip",
      "req_set_key",
      "req_start_ftp",
      "req_tftp_stop",
      "req_reset",
      "resp_reset",
      "req_check_alive",
      "resp_check_alive",
      "req_refresh_modules",
      "resp_refresh_modules",
      "req_refresh_config",
      "resp_refresh_config",
      "req_diagnostic_refresh",
      "req_diagnostic_pack",
  };
  for (const char *name : handled)
  {
    const auto frame = grenton::proto::identify_frame(bytes_of(name));
    TEST_ASSERT_TRUE(frame.has_value());
    TEST_ASSERT_FALSE(frame->ignored);
  }
  const char *ignored[] = {
      "req_cert_gen",       "monitor_req_control", "req_start_fw_upgrade", "req_fw_upgrade",
      "req_fw_upgrade_status", "req_gen_measurements", "req_reload_scripts",
  };
  for (const char *name : ignored)
  {
    const auto frame = grenton::proto::identify_frame(bytes_of(name));
    TEST_ASSERT_TRUE(frame.has_value());
    TEST_ASSERT_TRUE(frame->ignored);
  }
  const auto reload = grenton::proto::identify_frame(bytes_of("req_reload_scripts\r\n"));
  TEST_ASSERT_TRUE(reload.has_value());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameType::ReqReloadScripts), static_cast<int>(reload->type));
  TEST_ASSERT_TRUE(reload->ignored);
}

// Byte view of a C string literal including its terminating NUL, as the zero-extended CLU buffer holds it.
std::string_view text_of(const char *text)
{
  return std::string_view(text);
}

// `%8x` of MQX sscanf: blanks, optional 0x inside the width of 8, at least one digit.
void test_scan_hex8()
{
  TEST_ASSERT_EQUAL_UINT32(1, grenton::proto::scan_hex8("1").value());
  TEST_ASSERT_EQUAL_UINT32(0xabcd, grenton::proto::scan_hex8("0000abcd").value());
  TEST_ASSERT_EQUAL_UINT32(0x1f, grenton::proto::scan_hex8(" 1f").value());
  TEST_ASSERT_EQUAL_UINT32(0x1f, grenton::proto::scan_hex8("\t0x1f").value());
  TEST_ASSERT_EQUAL_UINT32(0x1f, grenton::proto::scan_hex8("0X1F").value());
  TEST_ASSERT_EQUAL_UINT32(0x12345678, grenton::proto::scan_hex8("123456789").value());
  // "0x" takes 2 of the 8 characters: six digits follow.
  TEST_ASSERT_EQUAL_UINT32(0x123456, grenton::proto::scan_hex8("0x12345678").value());
  TEST_ASSERT_EQUAL_UINT32(0, grenton::proto::scan_hex8("0").value());
  TEST_ASSERT_EQUAL_UINT32(0x1f, grenton::proto::scan_hex8("1fzz").value());
  TEST_ASSERT_FALSE(grenton::proto::scan_hex8("g").has_value());
  TEST_ASSERT_FALSE(grenton::proto::scan_hex8("").has_value());
  TEST_ASSERT_FALSE(grenton::proto::scan_hex8("0x").has_value());
  TEST_ASSERT_FALSE(grenton::proto::scan_hex8("-1").has_value());
}

// req:/resp: like Prot_ReadSessionID + Prot_ReadDataPtr: field 3 is the session, the body is not trimmed.
void test_parse_req_clu_rules()
{
  const auto req = grenton::proto::parse_req(text_of("req:/10.77.11.196:0000f46b:checkAlive()"));
  TEST_ASSERT_TRUE(req.has_value());
  TEST_ASSERT_EQUAL_UINT(13, req->address.size());
  TEST_ASSERT_EQUAL_MEMORY("/10.77.11.196", req->address.data(), req->address.size());
  TEST_ASSERT_EQUAL_UINT32(0xf46b, req->session);
  TEST_ASSERT_EQUAL_STRING_LEN("checkAlive()", req->body.data(), req->body.size());
  TEST_ASSERT_EQUAL_UINT(12, req->body.size());

  // Empty address, 0x prefix, short session.
  const auto empty_addr = grenton::proto::parse_req(text_of("req::1:x"));
  TEST_ASSERT_TRUE(empty_addr.has_value());
  TEST_ASSERT_EQUAL_UINT32(1, empty_addr->session);
  TEST_ASSERT_EQUAL_UINT(0, empty_addr->address.size());
  const auto prefixed = grenton::proto::parse_req(text_of("req:a:0x1f:x"));
  TEST_ASSERT_TRUE(prefixed.has_value());
  TEST_ASSERT_EQUAL_UINT32(0x1f, prefixed->session);
  // Nine digits: %8x reads eight.
  const auto nine = grenton::proto::parse_req(text_of("req:a:123456789:x"));
  TEST_ASSERT_TRUE(nine.has_value());
  TEST_ASSERT_EQUAL_UINT32(0x12345678, nine->session);
  TEST_ASSERT_FALSE(grenton::proto::parse_req(text_of("req:a:zz:x")).has_value());
  TEST_ASSERT_FALSE(grenton::proto::parse_req(text_of("req:a:1")).has_value());
  const auto empty_body = grenton::proto::parse_req(text_of("req:a:1:"));
  TEST_ASSERT_TRUE(empty_body.has_value());
  TEST_ASSERT_EQUAL_UINT(0, empty_body->body.size());

  // Not trimmed: CR/LF and a trailing ';' stay in the body (D-08 tolerance removed).
  const auto crlf = grenton::proto::parse_req(text_of("req:10.0.0.2:00ab12:CLU1:get(17);\r\n"));
  TEST_ASSERT_TRUE(crlf.has_value());
  TEST_ASSERT_EQUAL_UINT32(0xab12, crlf->session);
  TEST_ASSERT_EQUAL_STRING_LEN("CLU1:get(17);\r\n", crlf->body.data(), crlf->body.size());
  TEST_ASSERT_EQUAL_UINT(15, crlf->body.size());

  // A NUL inside the decrypted text ends the frame (C string of the buffer).
  const uint8_t with_nul[] = {'r', 'e', 'q', ':', 'a', ':', '1', ':', 'x', '=', '1', 0, 'y', 'y'};
  const auto cut = grenton::proto::parse_req(grenton::proto::c_string(with_nul));
  TEST_ASSERT_TRUE(cut.has_value());
  TEST_ASSERT_EQUAL_STRING_LEN("x=1", cut->body.data(), cut->body.size());
  TEST_ASSERT_EQUAL_UINT(3, cut->body.size());
}

// check_alive, diagnostic_refresh, get_measurementkey: `%8x` after the 2nd ':'; bare and 2-field frames dropped.
void test_parse_session_field3()
{
  const auto alive = grenton::proto::parse_session_field3(text_of("req_check_alive:x:0000abcd"));
  TEST_ASSERT_TRUE(alive.has_value());
  TEST_ASSERT_EQUAL_UINT32(0xabcd, alive->session);
  TEST_ASSERT_FALSE(grenton::proto::parse_session_field3(text_of("req_check_alive")).has_value());
  TEST_ASSERT_FALSE(grenton::proto::parse_session_field3(text_of("req_check_alive:1f")).has_value());
  TEST_ASSERT_FALSE(grenton::proto::parse_session_field3(text_of("req_check_alive:a:")).has_value());
  const auto diag = grenton::proto::parse_session_field3(text_of("req_diagnostic_refresh::7"));
  TEST_ASSERT_TRUE(diag.has_value());
  TEST_ASSERT_EQUAL_UINT32(7, diag->session);
  const auto spaced = grenton::proto::parse_session_field3(text_of("req_diagnostic_refresh:a: 0x10"));
  TEST_ASSERT_TRUE(spaced.has_value());
  TEST_ASSERT_EQUAL_UINT32(0x10, spaced->session);
  // Anything after the digits is ignored, also a 4th field.
  const auto fourth = grenton::proto::parse_session_field3(text_of("req_check_alive:a:82a7:more\r\n"));
  TEST_ASSERT_TRUE(fourth.has_value());
  TEST_ASSERT_EQUAL_UINT32(0x82a7, fourth->session);
}

// req_set_clu_ip like FUN_0008e622 type 8: %x SN, %ld octets with carry, optional gateway, missing numbers 0.
void test_parse_set_clu_ip_clu_rules()
{
  // docs/grenton-pomiary.md
  const auto clu_ip =
      grenton::proto::parse_set_clu_ip(text_of("req_set_clu_ip:10000001:10.77.11.196:10.77.11.254\r\n"));
  TEST_ASSERT_TRUE(clu_ip.has_value());
  TEST_ASSERT_EQUAL_HEX32(0x10000001, clu_ip->sn);
  TEST_ASSERT_EQUAL_HEX32(0x0A4D0BC4, clu_ip->ip);
  TEST_ASSERT_EQUAL_HEX32(0x0A4D0BFE, clu_ip->gateway);

  const auto no_gw = grenton::proto::parse_set_clu_ip(text_of("req_set_clu_ip:10000001:10.77.11.196\r\n"));
  TEST_ASSERT_TRUE(no_gw.has_value());
  TEST_ASSERT_EQUAL_HEX32(0, no_gw->gateway);
  const auto empty_gw = grenton::proto::parse_set_clu_ip(text_of("req_set_clu_ip:10000001:10.77.11.196:"));
  TEST_ASSERT_TRUE(empty_gw.has_value());
  TEST_ASSERT_EQUAL_HEX32(0, empty_gw->gateway);

  // An octet over 255 carries into the next one: 10.0.0.300 = 10.0.1.44.
  const auto carry = grenton::proto::parse_set_clu_ip(text_of("req_set_clu_ip:1:10.0.0.300"));
  TEST_ASSERT_TRUE(carry.has_value());
  TEST_ASSERT_EQUAL_HEX32(0x0A00012C, carry->ip);
  char text[grenton::proto::kIpv4TextCap];
  grenton::proto::format_ipv4(carry->ip, text);
  TEST_ASSERT_EQUAL_STRING("10.0.1.44", text);

  // Seven-digit SN is read as is; fewer than four numbers leave the rest 0 (I-18).
  const auto short_sn = grenton::proto::parse_set_clu_ip(text_of("req_set_clu_ip:1000001:10.77"));
  TEST_ASSERT_TRUE(short_sn.has_value());
  TEST_ASSERT_EQUAL_HEX32(0x1000001, short_sn->sn);
  TEST_ASSERT_EQUAL_HEX32(0x0A4D0000, short_sn->ip);
  const auto bad_sn = grenton::proto::parse_set_clu_ip(text_of("req_set_clu_ip:zz:1.2.3.4"));
  TEST_ASSERT_TRUE(bad_sn.has_value());
  TEST_ASSERT_EQUAL_HEX32(0, bad_sn->sn);
  TEST_ASSERT_EQUAL_HEX32(0x01020304, bad_sn->ip);

  // Without the first or the second ':' the frame is dropped.
  TEST_ASSERT_FALSE(grenton::proto::parse_set_clu_ip(text_of("req_set_clu_ip")).has_value());
  TEST_ASSERT_FALSE(grenton::proto::parse_set_clu_ip(text_of("req_set_clu_ip:10000001")).has_value());
}

// Discovery fields are read at fixed offsets whatever the layout; past the end they are zeros.
void test_discovery_fields_any_layout()
{
  uint8_t disc[80];
  std::memset(disc, 0x5a, 32);
  disc[32] = ':';
  for (int i = 0; i < 16; ++i)
  {
    disc[33 + i] = static_cast<uint8_t>(i + 1);
  }
  disc[49] = ':';
  const char tail[] = "req_discovery_clu:10.0.0.2;\r\n";
  std::memcpy(disc + 50, tail, sizeof(tail) - 1);
  const auto parsed = grenton::proto::discovery_fields({disc, 50 + sizeof(tail) - 1});
  TEST_ASSERT_EQUAL_UINT8(0x5a, parsed.inner[0]);
  TEST_ASSERT_EQUAL_UINT8(1, parsed.iv[0]);
  TEST_ASSERT_EQUAL_UINT8(16, parsed.iv[15]);
  // A bare type name: the inner block holds the name and zeros, the IV zeros.
  const auto bare = grenton::proto::discovery_fields(bytes_of("req_discovery_clu"));
  TEST_ASSERT_EQUAL_UINT8('r', bare.inner[0]);
  TEST_ASSERT_EQUAL_UINT8(0, bare.inner[17]);
  TEST_ASSERT_EQUAL_UINT8(0, bare.iv[0]);
}

// Builders write exactly the CLU texts and leave a too short buffer untouched.
void test_builders_exact_bytes()
{
  uint8_t out[160];
  uint8_t proof[32];
  uint8_t iv[16];
  uint8_t mac[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
  std::memset(proof, 0x11, sizeof(proof));
  std::memset(iv, 0x22, sizeof(iv));
  const auto discovery = grenton::proto::build_discovery_response(proof, iv, 0x10000001, mac, out);
  TEST_ASSERT_TRUE(discovery.has_value());
  TEST_ASSERT_EQUAL_UINT(32 + 1 + 16 + 1 + 19 + 8 + 1 + 12, *discovery);
  TEST_ASSERT_EQUAL_MEMORY(proof, out, 32);
  TEST_ASSERT_EQUAL_UINT8(':', out[32]);
  TEST_ASSERT_EQUAL_MEMORY(iv, out + 33, 16);
  TEST_ASSERT_EQUAL_UINT8(':', out[49]);
  expect_text({out + 50, *discovery - 50}, "resp_discovery_clu:10000001:aabbccddeeff");
  TEST_ASSERT_NOT_EQUAL(static_cast<int>('\n'), static_cast<int>(out[*discovery - 1]));

  fill_mark(out, sizeof(out));
  TEST_ASSERT_FALSE(
      grenton::proto::build_discovery_response(proof, iv, 1, mac, std::span<uint8_t>(out, 89)).has_value());
  expect_untouched(out, 89);
  TEST_ASSERT_FALSE(
      grenton::proto::build_discovery_response(std::span<const uint8_t>(proof, 31), iv, 1, mac, out).has_value());

  const auto resp = grenton::proto::build_resp("10.77.11.196", 0xf46b, "10000001", out);
  TEST_ASSERT_TRUE(resp.has_value());
  expect_text({out, *resp}, "resp:10.77.11.196:0000f46b:10000001");

  const auto set_ip = grenton::proto::build_resp_set_clu_ip(0x10000001, "10.77.11.196", out);
  TEST_ASSERT_TRUE(set_ip.has_value());
  expect_text({out, *set_ip}, "resp_set_clu_ip:10000001:10.77.11.196");

  fill_mark(out, sizeof(out));
  TEST_ASSERT_FALSE(grenton::proto::build_resp("10.0.0.1", 1, "nil", std::span<uint8_t>(out, 4)).has_value());
  expect_untouched(out, 4);
}

// mix and mangle refuse partially overlapping buffers and accept the same buffer.
void test_mix_mangle_reject_partial_overlap()
{
  uint8_t buf[24];
  std::memset(buf, 0xa5, sizeof(buf));
  const uint8_t secret[8] = {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H'};
  const std::span<const uint8_t, 16> base_span(buf, 16);
  const std::span<uint8_t, 16> overlapped(buf + 4, 16);
  TEST_ASSERT_FALSE(grenton::proto::mix(base_span, secret, overlapped));
  expect_untouched(buf, sizeof(buf));

  uint8_t shared[16];
  std::memset(shared, 0xa5, sizeof(shared));
  const std::span<const uint8_t, 8> secret_in_out(shared, 8);
  const std::span<uint8_t, 16> out_alias(shared, 16);
  TEST_ASSERT_FALSE(grenton::proto::mix(base_span, secret_in_out, out_alias));
  expect_untouched(shared, sizeof(shared));

  uint8_t inplace[16];
  std::memset(inplace, 0x11, sizeof(inplace));
  uint8_t separate[16];
  TEST_ASSERT_TRUE(grenton::proto::mix(std::span<const uint8_t, 16>(inplace, 16), secret, separate));
  TEST_ASSERT_TRUE(grenton::proto::mix(std::span<const uint8_t, 16>(inplace, 16), secret,
                                       std::span<uint8_t, 16>(inplace, 16)));
  TEST_ASSERT_EQUAL_MEMORY(separate, inplace, 16);

  uint8_t mangled_src[4] = {0xfe, 0xff, 0x10, 0x20};
  uint8_t mangled_keep[4];
  std::memcpy(mangled_keep, mangled_src, sizeof(mangled_src));
  TEST_ASSERT_FALSE(grenton::proto::mangle(std::span<const uint8_t>(mangled_src, 3),
                                           std::span<uint8_t>(mangled_src + 1, 3)));
  TEST_ASSERT_EQUAL_MEMORY(mangled_keep, mangled_src, sizeof(mangled_src));

  const uint8_t feff[2] = {0xfe, 0xff};
  uint8_t apart[2];
  uint8_t same[2] = {0xfe, 0xff};
  TEST_ASSERT_TRUE(grenton::proto::mangle(feff, apart));
  TEST_ASSERT_TRUE(grenton::proto::mangle(same, same));
  TEST_ASSERT_EQUAL_MEMORY(apart, same, 2);
  TEST_ASSERT_EQUAL_UINT8(0x01, same[0]);
  TEST_ASSERT_EQUAL_UINT8(0x00, same[1]);
}

// open() keeps the decrypted bytes on a bad pad; their first 31 bytes mangle like crypto.js.
void test_open_bad_padding_mangle_matches_js()
{
  // 32 B (dwa bloki), ostatni bajt 0 – złe PKCS#7. Pierwsze 31 B jak w node:
  // mangle(Buffer.from(bytes 0..30)) → poniższy hex (crypto.js).
  uint8_t key[16];
  uint8_t iv[16];
  decode_hex("00112233445566778899aabbccddeeff", key, sizeof(key));
  decode_hex("ffeeddccbbaa99887766554433221100", iv, sizeof(iv));
  uint8_t raw[32];
  for (int i = 0; i < 31; ++i)
  {
    raw[i] = static_cast<uint8_t>(i);
  }
  raw[31] = 0;

  Aes128Ref aes;
  uint8_t cipher[32];
  TEST_ASSERT_TRUE(aes.encrypt(key, iv, raw, cipher));
  uint8_t decrypted[32];
  TEST_ASSERT_TRUE(aes.decrypt(key, iv, cipher, decrypted));
  TEST_ASSERT_EQUAL_MEMORY(raw, decrypted, sizeof(raw));

  uint8_t opened[32];
  const auto result = grenton::proto::open(aes, key, iv, cipher, opened);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::BadPadding), static_cast<int>(result.status));
  TEST_ASSERT_EQUAL_UINT(32, result.size);
  TEST_ASSERT_EQUAL_MEMORY(raw, opened, sizeof(raw));

  uint8_t mangled[31];
  TEST_ASSERT_TRUE(grenton::proto::mangle(std::span<const uint8_t>(opened, 31), mangled));
  uint8_t expect[31];
  decode_hex("1e0a2120233c3f60361e373082909700115af7f8f20004194e0740750a793c", expect, sizeof(expect));
  TEST_ASSERT_EQUAL_MEMORY(expect, mangled, sizeof(expect));
}

// Every vector of vectors.json, read from the file, so an edit of the fixture breaks the test.
void test_vectors_json_fixture()
{
  // Obok skopiowanych stałych: edycja fixtures/grenton/vectors.json ma wywrócić test.
  std::string path = __FILE__;
  const auto slash = path.find_last_of("/\\");
  path = (slash == std::string::npos ? std::string() : path.substr(0, slash + 1)) +
         "../../fixtures/grenton/vectors.json";
  std::ifstream file(path);
  TEST_ASSERT_TRUE_MESSAGE(file.good(), path.c_str());
  std::stringstream text;
  text << file.rdbuf();
  JsonDocument doc;
  const DeserializationError err = deserializeJson(doc, text.str());
  TEST_ASSERT_TRUE_MESSAGE(err == DeserializationError::Ok, err.c_str());

  uint8_t base[16];
  uint8_t mixed[16];
  uint8_t expect_mix[16];
  decode_hex(doc["mix"]["base"].as<const char *>(), base, sizeof(base));
  decode_hex(doc["mix"]["out"].as<const char *>(), expect_mix, sizeof(expect_mix));
  const char *secret_text = doc["mix"]["secret"].as<const char *>();
  TEST_ASSERT_EQUAL_UINT(8, std::strlen(secret_text));
  uint8_t secret[8];
  std::memcpy(secret, secret_text, 8);
  TEST_ASSERT_TRUE(grenton::proto::mix(base, secret, mixed));
  TEST_ASSERT_EQUAL_MEMORY(expect_mix, mixed, sizeof(mixed));

  uint8_t mangle_in[8];
  uint8_t mangle_out[8];
  uint8_t mangle_expect[8];
  const char *mangle_in_hex = doc["mangle"]["input"].as<const char *>();
  const char *mangle_out_hex = doc["mangle"]["output"].as<const char *>();
  const size_t mangle_n = decode_hex(mangle_in_hex, mangle_in, sizeof(mangle_in));
  TEST_ASSERT_EQUAL_UINT(mangle_n, decode_hex(mangle_out_hex, mangle_expect, sizeof(mangle_expect)));
  TEST_ASSERT_TRUE(grenton::proto::mangle(std::span<const uint8_t>(mangle_in, mangle_n),
                                          std::span<uint8_t>(mangle_out, mangle_n)));
  TEST_ASSERT_EQUAL_MEMORY(mangle_expect, mangle_out, mangle_n);

  uint8_t key[16];
  uint8_t iv[16];
  uint8_t plain[16];
  uint8_t cipher_expect[32];
  decode_hex(doc["pkcs7"]["key"].as<const char *>(), key, sizeof(key));
  decode_hex(doc["pkcs7"]["iv"].as<const char *>(), iv, sizeof(iv));
  const size_t plain_n = decode_hex(doc["pkcs7"]["plain"].as<const char *>(), plain, sizeof(plain));
  const size_t cipher_n = decode_hex(doc["pkcs7"]["cipher"].as<const char *>(), cipher_expect, sizeof(cipher_expect));
  Aes128Ref aes;
  uint8_t cipher[32];
  const auto sealed = grenton::proto::seal(aes, key, iv, std::span<const uint8_t>(plain, plain_n), cipher);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Ok), static_cast<int>(sealed.status));
  TEST_ASSERT_EQUAL_UINT(cipher_n, sealed.size);
  TEST_ASSERT_EQUAL_MEMORY(cipher_expect, cipher, cipher_n);

  uint8_t discovery[160];
  uint8_t rand_bytes[48];
  uint8_t project_key[16];
  uint8_t project_iv[16];
  const char *discovery_hex = doc["discoveryPlain"]["plain"].as<const char *>();
  const size_t discovery_n = decode_hex(discovery_hex, discovery, sizeof(discovery));
  const size_t rand_n = decode_hex(doc["discoveryPlain"]["rand"].as<const char *>(), rand_bytes, sizeof(rand_bytes));
  decode_hex(doc["discoveryPlain"]["projectKey"].as<const char *>(), project_key, sizeof(project_key));
  decode_hex(doc["discoveryPlain"]["projectIv"].as<const char *>(), project_iv, sizeof(project_iv));
  const auto discovered = grenton::proto::discovery_fields({discovery, discovery_n});
  TEST_ASSERT_EQUAL_MEMORY(project_iv, discovered.iv, 16);
  uint8_t inner[32];
  const auto inner_sealed =
      grenton::proto::seal(aes, project_key, project_iv, std::span<const uint8_t>(rand_bytes, rand_n), inner);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Ok), static_cast<int>(inner_sealed.status));
  TEST_ASSERT_EQUAL_MEMORY(inner, discovered.inner, 32);

  uint8_t set_key[128];
  const size_t set_key_n = decode_hex(doc["setKeyPlain"].as<const char *>(), set_key, sizeof(set_key));
  const auto parsed_key = grenton::proto::set_key_fields({set_key, set_key_n});
  TEST_ASSERT_EQUAL_MEMORY(project_iv, parsed_key.iv, 16);
  TEST_ASSERT_EQUAL_MEMORY(project_key, parsed_key.key, 16);
  const auto identified = grenton::proto::identify_frame({set_key, set_key_n});
  TEST_ASSERT_TRUE(identified.has_value());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameType::ReqSetKey), static_cast<int>(identified->type));
}

namespace
{

// AES backend whose every call fails (an AES driver error).
class FailingAes final : public grenton::proto::AesCbc
{
public:
  // Always fails.
  bool encrypt(std::span<const uint8_t>, std::span<const uint8_t>, std::span<const uint8_t>,
               std::span<uint8_t>) override
  {
    return false;
  }
  // Always fails.
  bool decrypt(std::span<const uint8_t>, std::span<const uint8_t>, std::span<const uint8_t>,
               std::span<uint8_t>) override
  {
    return false;
  }
};

} // namespace

// An AES driver error makes seal() and open() Failed with size 0; a short key makes open() Failed.
void test_crypt_aes_failure()
{
  FailingAes aes;
  uint8_t key[16] = {};
  uint8_t iv[16] = {};
  const uint8_t plain[5] = {1, 2, 3, 4, 5};
  uint8_t cipher[16] = {};
  uint8_t out[16];
  const auto sealed = grenton::proto::seal(aes, key, iv, plain, out);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Failed), static_cast<int>(sealed.status));
  TEST_ASSERT_EQUAL_UINT(0, sealed.size);
  const auto opened = grenton::proto::open(aes, key, iv, cipher, out);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Failed), static_cast<int>(opened.status));
  TEST_ASSERT_EQUAL_UINT(0, opened.size);
  const auto bad_key = grenton::proto::open(aes, std::span<const uint8_t>(key, 15), iv, cipher, out);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CryptStatus::Failed), static_cast<int>(bad_key.status));
  TEST_ASSERT_EQUAL_UINT(0, bad_key.size);
}

// Runs the protocol tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_fips197_c1_aes128_cbc_zero_iv);
  RUN_TEST(test_mix_and_mangle_vectors);
  RUN_TEST(test_mix_mangle_reject_partial_overlap);
  RUN_TEST(test_secret_valid_d12);
  RUN_TEST(test_pkcs7_pad_unpad_and_vector_cipher);
  RUN_TEST(test_open_bad_padding_mangle_matches_js);
  RUN_TEST(test_discovery_and_set_key_vectors);
  RUN_TEST(test_vectors_json_fixture);
  RUN_TEST(test_identify_f12_edges_and_known_types);
  RUN_TEST(test_scan_hex8);
  RUN_TEST(test_parse_req_clu_rules);
  RUN_TEST(test_parse_session_field3);
  RUN_TEST(test_parse_set_clu_ip_clu_rules);
  RUN_TEST(test_discovery_fields_any_layout);
  RUN_TEST(test_builders_exact_bytes);
  RUN_TEST(test_crypt_aes_failure);
  return UNITY_END();
}
