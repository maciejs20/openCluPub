#pragma once

// AES-128-CBC tylko do testów natywnych (FIPS-197). Firmware użyje mbedTLS;
// ta klasa nie wchodzi do obrazu panelu. Wejście i wyjście mogą być tym samym buforem.

#include "grenton_crypto.h"

#include <array>
#include <cstdint>
#include <cstring>

namespace grenton::test
{
namespace
{

constexpr std::array<uint8_t, 256> kSbox = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16};

// Inverse S-box built from the forward S-box.
constexpr std::array<uint8_t, 256> make_inv_sbox()
{
  std::array<uint8_t, 256> inv{};
  for (int i = 0; i < 256; ++i)
  {
    inv[kSbox[static_cast<size_t>(i)]] = static_cast<uint8_t>(i);
  }
  return inv;
}

constexpr std::array<uint8_t, 256> kInvSbox = make_inv_sbox();

constexpr int kNr = 10;
constexpr size_t kExpanded = 176;

// Multiplication by x (0x02) in GF(2^8) with the AES polynomial.
constexpr uint8_t xtime(uint8_t value)
{
  return static_cast<uint8_t>(static_cast<uint8_t>(value << 1) ^ ((value & 0x80) != 0 ? 0x1b : 0));
}

// Multiplication of two bytes in GF(2^8).
constexpr uint8_t gmul(uint8_t a, uint8_t b)
{
  uint8_t product = 0;
  for (int i = 0; i < 8; ++i)
  {
    if ((b & 1) != 0)
    {
      product = static_cast<uint8_t>(product ^ a);
    }
    a = xtime(a);
    b = static_cast<uint8_t>(b >> 1);
  }
  return product;
}

// AES-128 key expansion: 11 round keys of 16 bytes into round_key.
inline void expand_key(const uint8_t *key, uint8_t *round_key)
{
  std::memcpy(round_key, key, grenton::proto::kAesBlock);
  size_t produced = grenton::proto::kAesBlock;
  uint8_t rcon = 1;
  uint8_t temp[4];
  while (produced < kExpanded)
  {
    temp[0] = round_key[produced - 4];
    temp[1] = round_key[produced - 3];
    temp[2] = round_key[produced - 2];
    temp[3] = round_key[produced - 1];
    if (produced % grenton::proto::kAesBlock == 0)
    {
      const uint8_t first = temp[0];
      temp[0] = static_cast<uint8_t>(kSbox[temp[1]] ^ rcon);
      temp[1] = kSbox[temp[2]];
      temp[2] = kSbox[temp[3]];
      temp[3] = kSbox[first];
      rcon = xtime(rcon);
    }
    for (int i = 0; i < 4; ++i)
    {
      round_key[produced] = static_cast<uint8_t>(round_key[produced - grenton::proto::kAesBlock] ^ temp[i]);
      ++produced;
    }
  }
}

// Copies a 16-byte block into the column-major state.
inline void load_state(uint8_t state[4][4], const uint8_t *block)
{
  for (int col = 0; col < 4; ++col)
  {
    for (int row = 0; row < 4; ++row)
    {
      state[row][col] = block[col * 4 + row];
    }
  }
}

// Copies the state back into a 16-byte block.
inline void store_state(const uint8_t state[4][4], uint8_t *block)
{
  for (int col = 0; col < 4; ++col)
  {
    for (int row = 0; row < 4; ++row)
    {
      block[col * 4 + row] = state[row][col];
    }
  }
}

// XORs round key number round into the state.
inline void add_round_key(uint8_t state[4][4], const uint8_t *round_key, int round)
{
  const uint8_t *word = round_key + static_cast<size_t>(round) * grenton::proto::kAesBlock;
  for (int col = 0; col < 4; ++col)
  {
    for (int row = 0; row < 4; ++row)
    {
      state[row][col] = static_cast<uint8_t>(state[row][col] ^ word[col * 4 + row]);
    }
  }
}

// SubBytes: every state byte through the S-box.
inline void sub_bytes(uint8_t state[4][4])
{
  for (int row = 0; row < 4; ++row)
  {
    for (int col = 0; col < 4; ++col)
    {
      state[row][col] = kSbox[state[row][col]];
    }
  }
}

// InvSubBytes: every state byte through the inverse S-box.
inline void inv_sub_bytes(uint8_t state[4][4])
{
  for (int row = 0; row < 4; ++row)
  {
    for (int col = 0; col < 4; ++col)
    {
      state[row][col] = kInvSbox[state[row][col]];
    }
  }
}

// ShiftRows: row r rotated left by r.
inline void shift_rows(uint8_t state[4][4])
{
  uint8_t tmp = state[1][0];
  state[1][0] = state[1][1];
  state[1][1] = state[1][2];
  state[1][2] = state[1][3];
  state[1][3] = tmp;

  tmp = state[2][0];
  state[2][0] = state[2][2];
  state[2][2] = tmp;
  tmp = state[2][1];
  state[2][1] = state[2][3];
  state[2][3] = tmp;

  tmp = state[3][3];
  state[3][3] = state[3][2];
  state[3][2] = state[3][1];
  state[3][1] = state[3][0];
  state[3][0] = tmp;
}

// InvShiftRows: row r rotated right by r.
inline void inv_shift_rows(uint8_t state[4][4])
{
  uint8_t tmp = state[1][3];
  state[1][3] = state[1][2];
  state[1][2] = state[1][1];
  state[1][1] = state[1][0];
  state[1][0] = tmp;

  tmp = state[2][0];
  state[2][0] = state[2][2];
  state[2][2] = tmp;
  tmp = state[2][1];
  state[2][1] = state[2][3];
  state[2][3] = tmp;

  tmp = state[3][0];
  state[3][0] = state[3][1];
  state[3][1] = state[3][2];
  state[3][2] = state[3][3];
  state[3][3] = tmp;
}

// MixColumns of one 4-byte column.
inline void mix_column(uint8_t *col)
{
  const uint8_t a0 = col[0];
  const uint8_t a1 = col[1];
  const uint8_t a2 = col[2];
  const uint8_t a3 = col[3];
  col[0] = static_cast<uint8_t>(xtime(a0) ^ xtime(a1) ^ a1 ^ a2 ^ a3);
  col[1] = static_cast<uint8_t>(a0 ^ xtime(a1) ^ xtime(a2) ^ a2 ^ a3);
  col[2] = static_cast<uint8_t>(a0 ^ a1 ^ xtime(a2) ^ xtime(a3) ^ a3);
  col[3] = static_cast<uint8_t>(xtime(a0) ^ a0 ^ a1 ^ a2 ^ xtime(a3));
}

// MixColumns of the whole state.
inline void mix_columns(uint8_t state[4][4])
{
  for (int col = 0; col < 4; ++col)
  {
    uint8_t column[4] = {state[0][col], state[1][col], state[2][col], state[3][col]};
    mix_column(column);
    for (int row = 0; row < 4; ++row)
    {
      state[row][col] = column[row];
    }
  }
}

// InvMixColumns of the whole state.
inline void inv_mix_columns(uint8_t state[4][4])
{
  for (int col = 0; col < 4; ++col)
  {
    const uint8_t a0 = state[0][col];
    const uint8_t a1 = state[1][col];
    const uint8_t a2 = state[2][col];
    const uint8_t a3 = state[3][col];
    state[0][col] = static_cast<uint8_t>(gmul(a0, 14) ^ gmul(a1, 11) ^ gmul(a2, 13) ^ gmul(a3, 9));
    state[1][col] = static_cast<uint8_t>(gmul(a0, 9) ^ gmul(a1, 14) ^ gmul(a2, 11) ^ gmul(a3, 13));
    state[2][col] = static_cast<uint8_t>(gmul(a0, 13) ^ gmul(a1, 9) ^ gmul(a2, 14) ^ gmul(a3, 11));
    state[3][col] = static_cast<uint8_t>(gmul(a0, 11) ^ gmul(a1, 13) ^ gmul(a2, 9) ^ gmul(a3, 14));
  }
}

// Encrypts one 16-byte block in place with the expanded key (reference, FIPS-197).
inline void encrypt_block(uint8_t *block, const uint8_t *round_key)
{
  uint8_t state[4][4];
  load_state(state, block);
  add_round_key(state, round_key, 0);
  for (int round = 1; round < kNr; ++round)
  {
    sub_bytes(state);
    shift_rows(state);
    mix_columns(state);
    add_round_key(state, round_key, round);
  }
  sub_bytes(state);
  shift_rows(state);
  add_round_key(state, round_key, kNr);
  store_state(state, block);
}

// Decrypts one 16-byte block in place with the expanded key (reference, FIPS-197).
inline void decrypt_block(uint8_t *block, const uint8_t *round_key)
{
  uint8_t state[4][4];
  load_state(state, block);
  add_round_key(state, round_key, kNr);
  for (int round = kNr - 1; round >= 1; --round)
  {
    inv_shift_rows(state);
    inv_sub_bytes(state);
    add_round_key(state, round_key, round);
    inv_mix_columns(state);
  }
  inv_shift_rows(state);
  inv_sub_bytes(state);
  add_round_key(state, round_key, 0);
  store_state(state, block);
}

inline bool block_args_ok(std::span<const uint8_t> key, std::span<const uint8_t> iv, std::span<const uint8_t> input,
                          std::span<uint8_t> output)
{
  return key.size() == grenton::proto::kAesBlock && iv.size() == grenton::proto::kAesBlock && !input.empty() &&
         input.size() % grenton::proto::kAesBlock == 0 && output.size() >= input.size();
}

} // namespace

class Aes128Ref final : public grenton::proto::AesCbc
{
public:
  bool encrypt(std::span<const uint8_t> key, std::span<const uint8_t> iv, std::span<const uint8_t> plain,
               std::span<uint8_t> out) override
  {
    if (!block_args_ok(key, iv, plain, out))
    {
      return false;
    }
    uint8_t round_key[kExpanded];
    expand_key(key.data(), round_key);
    uint8_t prev[grenton::proto::kAesBlock];
    std::memcpy(prev, iv.data(), sizeof(prev));
    for (size_t offset = 0; offset < plain.size(); offset += grenton::proto::kAesBlock)
    {
      uint8_t block[grenton::proto::kAesBlock];
      for (size_t i = 0; i < grenton::proto::kAesBlock; ++i)
      {
        block[i] = static_cast<uint8_t>(plain[offset + i] ^ prev[i]);
      }
      encrypt_block(block, round_key);
      std::memcpy(out.data() + offset, block, sizeof(block));
      std::memcpy(prev, block, sizeof(prev));
    }
    return true;
  }

  bool decrypt(std::span<const uint8_t> key, std::span<const uint8_t> iv, std::span<const uint8_t> cipher,
               std::span<uint8_t> out) override
  {
    if (!block_args_ok(key, iv, cipher, out))
    {
      return false;
    }
    uint8_t round_key[kExpanded];
    expand_key(key.data(), round_key);
    uint8_t prev[grenton::proto::kAesBlock];
    std::memcpy(prev, iv.data(), sizeof(prev));
    for (size_t offset = 0; offset < cipher.size(); offset += grenton::proto::kAesBlock)
    {
      uint8_t saved[grenton::proto::kAesBlock];
      std::memcpy(saved, cipher.data() + offset, sizeof(saved));
      uint8_t block[grenton::proto::kAesBlock];
      std::memcpy(block, saved, sizeof(block));
      decrypt_block(block, round_key);
      for (size_t i = 0; i < grenton::proto::kAesBlock; ++i)
      {
        block[i] = static_cast<uint8_t>(block[i] ^ prev[i]);
      }
      std::memcpy(out.data() + offset, block, sizeof(block));
      std::memcpy(prev, saved, sizeof(prev));
    }
    return true;
  }
};

} // namespace grenton::test
