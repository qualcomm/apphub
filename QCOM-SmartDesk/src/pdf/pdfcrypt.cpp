// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// PDF Standard Security Handler and the hash / cipher primitives it needs (see pdfcrypt.h).
#include "pdfcrypt.h"
#include <cstring>
#include <ctime>
#include <random>
#include <vector>

namespace qcsd::pdf {

namespace {

static const uint32_t K256[64] = {0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u};
static const uint32_t H256[8] = {0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u};
static const uint64_t K512[80] = {0x428a2f98d728ae22ULL,0x7137449123ef65cdULL,0xb5c0fbcfec4d3b2fULL,0xe9b5dba58189dbbcULL,0x3956c25bf348b538ULL,0x59f111f1b605d019ULL,0x923f82a4af194f9bULL,0xab1c5ed5da6d8118ULL,0xd807aa98a3030242ULL,0x12835b0145706fbeULL,0x243185be4ee4b28cULL,0x550c7dc3d5ffb4e2ULL,0x72be5d74f27b896fULL,0x80deb1fe3b1696b1ULL,0x9bdc06a725c71235ULL,0xc19bf174cf692694ULL,0xe49b69c19ef14ad2ULL,0xefbe4786384f25e3ULL,0x0fc19dc68b8cd5b5ULL,0x240ca1cc77ac9c65ULL,0x2de92c6f592b0275ULL,0x4a7484aa6ea6e483ULL,0x5cb0a9dcbd41fbd4ULL,0x76f988da831153b5ULL,0x983e5152ee66dfabULL,0xa831c66d2db43210ULL,0xb00327c898fb213fULL,0xbf597fc7beef0ee4ULL,0xc6e00bf33da88fc2ULL,0xd5a79147930aa725ULL,0x06ca6351e003826fULL,0x142929670a0e6e70ULL,0x27b70a8546d22ffcULL,0x2e1b21385c26c926ULL,0x4d2c6dfc5ac42aedULL,0x53380d139d95b3dfULL,0x650a73548baf63deULL,0x766a0abb3c77b2a8ULL,0x81c2c92e47edaee6ULL,0x92722c851482353bULL,0xa2bfe8a14cf10364ULL,0xa81a664bbc423001ULL,0xc24b8b70d0f89791ULL,0xc76c51a30654be30ULL,0xd192e819d6ef5218ULL,0xd69906245565a910ULL,0xf40e35855771202aULL,0x106aa07032bbd1b8ULL,0x19a4c116b8d2d0c8ULL,0x1e376c085141ab53ULL,0x2748774cdf8eeb99ULL,0x34b0bcb5e19b48a8ULL,0x391c0cb3c5c95a63ULL,0x4ed8aa4ae3418acbULL,0x5b9cca4f7763e373ULL,0x682e6ff3d6b2b8a3ULL,0x748f82ee5defb2fcULL,0x78a5636f43172f60ULL,0x84c87814a1f0ab72ULL,0x8cc702081a6439ecULL,0x90befffa23631e28ULL,0xa4506cebde82bde9ULL,0xbef9a3f7b2c67915ULL,0xc67178f2e372532bULL,0xca273eceea26619cULL,0xd186b8c721c0c207ULL,0xeada7dd6cde0eb1eULL,0xf57d4f7fee6ed178ULL,0x06f067aa72176fbaULL,0x0a637dc5a2c898a6ULL,0x113f9804bef90daeULL,0x1b710b35131c471bULL,0x28db77f523047d84ULL,0x32caab7b40c72493ULL,0x3c9ebe0a15c9bebcULL,0x431d67c49c100d4cULL,0x4cc5d4becb3e42b6ULL,0x597f299cfc657e2aULL,0x5fcb6fab3ad6faecULL,0x6c44198c4a475817ULL};
static const uint64_t H512[8] = {0x6a09e667f3bcc908ULL,0xbb67ae8584caa73bULL,0x3c6ef372fe94f82bULL,0xa54ff53a5f1d36f1ULL,0x510e527fade682d1ULL,0x9b05688c2b3e6c1fULL,0x1f83d9abfb41bd6bULL,0x5be0cd19137e2179ULL};
static const uint64_t H384[8] = {0xcbbb9d5dc1059ed8ULL,0x629a292a367cd507ULL,0x9159015a3070dd17ULL,0x152fecd8f70e5939ULL,0x67332667ffc00b31ULL,0x8eb44a8768581511ULL,0xdb0c2e0d64f98fa7ULL,0x47b5481dbefa4fa4ULL};
static const uint32_t MD5T[64] = {0xd76aa478u,0xe8c7b756u,0x242070dbu,0xc1bdceeeu,0xf57c0fafu,0x4787c62au,0xa8304613u,0xfd469501u,0x698098d8u,0x8b44f7afu,0xffff5bb1u,0x895cd7beu,0x6b901122u,0xfd987193u,0xa679438eu,0x49b40821u,0xf61e2562u,0xc040b340u,0x265e5a51u,0xe9b6c7aau,0xd62f105du,0x02441453u,0xd8a1e681u,0xe7d3fbc8u,0x21e1cde6u,0xc33707d6u,0xf4d50d87u,0x455a14edu,0xa9e3e905u,0xfcefa3f8u,0x676f02d9u,0x8d2a4c8au,0xfffa3942u,0x8771f681u,0x6d9d6122u,0xfde5380cu,0xa4beea44u,0x4bdecfa9u,0xf6bb4b60u,0xbebfbc70u,0x289b7ec6u,0xeaa127fau,0xd4ef3085u,0x04881d05u,0xd9d4d039u,0xe6db99e5u,0x1fa27cf8u,0xc4ac5665u,0xf4292244u,0x432aff97u,0xab9423a7u,0xfc93a039u,0x655b59c3u,0x8f0ccc92u,0xffeff47du,0x85845dd1u,0x6fa87e4fu,0xfe2ce6e0u,0xa3014314u,0x4e0811a1u,0xf7537e82u,0xbd3af235u,0x2ad7d2bbu,0xeb86d391u};

inline uint32_t Rol(uint32_t x, int c) { return (x << c) | (x >> (32 - c)); }
inline uint32_t Ror(uint32_t x, int c) { return (x >> c) | (x << (32 - c)); }
inline uint64_t Ror64(uint64_t x, int c) { return (x >> c) | (x << (64 - c)); }

const uint8_t kPad[32] = {0x28, 0xBF, 0x4E, 0x5E, 0x4E, 0x75, 0x8A, 0x41, 0x64, 0x00, 0x4E, 0x56, 0xFF, 0xFA, 0x01, 0x08,
                          0x2E, 0x2E, 0x00, 0xB6, 0xD0, 0x68, 0x3E, 0x80, 0x2F, 0x0C, 0xA9, 0xFE, 0x64, 0x53, 0x69, 0x7A};

std::string PadPw(const std::string& pw) {
  std::string s = pw.substr(0, 32);
  s.append((const char*)kPad, 32 - s.size());
  return s;
}

// ---------------------------------------------------------------- AES
uint8_t SBOX[256], INV[256];
uint8_t Mul(uint8_t a, uint8_t b) {
  uint8_t p = 0;
  for (int i = 0; i < 8; i++) {
    if (b & 1) p ^= a;
    bool hi = a & 0x80;
    a <<= 1;
    if (hi) a ^= 0x1B;
    b >>= 1;
  }
  return p;
}
void InitAes() {
  static bool done = false;
  if (done) return;
  for (int i = 0; i < 256; i++) {
    uint8_t inv = 0;
    if (i) for (int j = 1; j < 256; j++) if (Mul((uint8_t)i, (uint8_t)j) == 1) { inv = (uint8_t)j; break; }
    uint8_t s = inv, x = inv;
    for (int k = 0; k < 4; k++) { x = (uint8_t)((x << 1) | (x >> 7)); s ^= x; }
    s ^= 0x63;
    SBOX[i] = s;
    INV[s] = (uint8_t)i;
  }
  done = true;
}

struct Aes {
  uint8_t rk[240];
  int rounds;
  explicit Aes(const std::string& key) {
    InitAes();
    int nk = (int)key.size() / 4;  // 4 or 8
    rounds = nk + 6;
    memcpy(rk, key.data(), key.size());
    uint8_t rcon = 1;
    for (int i = nk; i < 4 * (rounds + 1); i++) {
      uint8_t t[4];
      memcpy(t, rk + (i - 1) * 4, 4);
      if (i % nk == 0) {
        uint8_t u = t[0];
        t[0] = SBOX[t[1]] ^ rcon; t[1] = SBOX[t[2]]; t[2] = SBOX[t[3]]; t[3] = SBOX[u];
        rcon = Mul(rcon, 2);
      } else if (nk > 6 && i % nk == 4) {
        for (auto& v : t) v = SBOX[v];
      }
      for (int k = 0; k < 4; k++) rk[i * 4 + k] = rk[(i - nk) * 4 + k] ^ t[k];
    }
  }
  void Enc(uint8_t* s) const {
    for (int k = 0; k < 16; k++) s[k] ^= rk[k];
    for (int r = 1; r <= rounds; r++) {
      uint8_t t[16];
      for (int k = 0; k < 16; k++) t[k] = SBOX[s[k]];
      for (int c = 0; c < 4; c++) for (int row = 0; row < 4; row++) s[c * 4 + row] = t[((c + row) % 4) * 4 + row];
      if (r != rounds) {
        for (int c = 0; c < 4; c++) {
          uint8_t* a = s + c * 4;
          uint8_t a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
          a[0] = Mul(a0, 2) ^ Mul(a1, 3) ^ a2 ^ a3;
          a[1] = a0 ^ Mul(a1, 2) ^ Mul(a2, 3) ^ a3;
          a[2] = a0 ^ a1 ^ Mul(a2, 2) ^ Mul(a3, 3);
          a[3] = Mul(a0, 3) ^ a1 ^ a2 ^ Mul(a3, 2);
        }
      }
      for (int k = 0; k < 16; k++) s[k] ^= rk[r * 16 + k];
    }
  }
  void Dec(uint8_t* s) const {
    for (int k = 0; k < 16; k++) s[k] ^= rk[rounds * 16 + k];
    for (int r = rounds - 1; r >= 0; r--) {
      uint8_t t[16];
      for (int c = 0; c < 4; c++) for (int row = 0; row < 4; row++) t[((c + row) % 4) * 4 + row] = s[c * 4 + row];
      for (int k = 0; k < 16; k++) s[k] = INV[t[k]];
      for (int k = 0; k < 16; k++) s[k] ^= rk[r * 16 + k];
      if (r) {
        for (int c = 0; c < 4; c++) {
          uint8_t* a = s + c * 4;
          uint8_t a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
          a[0] = Mul(a0, 14) ^ Mul(a1, 11) ^ Mul(a2, 13) ^ Mul(a3, 9);
          a[1] = Mul(a0, 9) ^ Mul(a1, 14) ^ Mul(a2, 11) ^ Mul(a3, 13);
          a[2] = Mul(a0, 13) ^ Mul(a1, 9) ^ Mul(a2, 14) ^ Mul(a3, 11);
          a[3] = Mul(a0, 11) ^ Mul(a1, 13) ^ Mul(a2, 9) ^ Mul(a3, 14);
        }
      }
    }
  }
};

// ---------------------------------------------------------------- SHA-2
std::string Sha256Impl(const std::string& m) {
  uint32_t h[8];
  memcpy(h, H256, sizeof(h));
  std::string d = m;
  uint64_t bits = (uint64_t)m.size() * 8;
  d += (char)0x80;
  while (d.size() % 64 != 56) d += '\0';
  for (int i = 7; i >= 0; i--) d += (char)((bits >> (i * 8)) & 0xFF);
  for (size_t off = 0; off < d.size(); off += 64) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = ((uint32_t)(uint8_t)d[off + i * 4] << 24) | ((uint32_t)(uint8_t)d[off + i * 4 + 1] << 16) | ((uint32_t)(uint8_t)d[off + i * 4 + 2] << 8) | (uint8_t)d[off + i * 4 + 3];
    for (int i = 16; i < 64; i++) {
      uint32_t s0 = Ror(w[i - 15], 7) ^ Ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
      uint32_t s1 = Ror(w[i - 2], 17) ^ Ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], e4 = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
      uint32_t S1 = Ror(e, 6) ^ Ror(e, 11) ^ Ror(e, 25);
      uint32_t ch = (e & f) ^ (~e & g);
      uint32_t t1 = hh + S1 + ch + K256[i] + w[i];
      uint32_t S0 = Ror(a, 2) ^ Ror(a, 13) ^ Ror(a, 22);
      uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
      uint32_t t2 = S0 + mj;
      hh = g; g = f; f = e; e = e4 + t1; e4 = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += e4; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }
  std::string out;
  for (int i = 0; i < 8; i++) for (int k = 3; k >= 0; k--) out += (char)((h[i] >> (k * 8)) & 0xFF);
  return out;
}

std::string Sha512Impl(const std::string& m, const uint64_t* iv, size_t outLen) {
  uint64_t h[8];
  memcpy(h, iv, sizeof(h));
  std::string d = m;
  uint64_t bits = (uint64_t)m.size() * 8;
  d += (char)0x80;
  while (d.size() % 128 != 112) d += '\0';
  for (int i = 0; i < 8; i++) d += '\0';
  for (int i = 7; i >= 0; i--) d += (char)((bits >> (i * 8)) & 0xFF);
  for (size_t off = 0; off < d.size(); off += 128) {
    uint64_t w[80];
    for (int i = 0; i < 16; i++) { w[i] = 0; for (int k = 0; k < 8; k++) w[i] = (w[i] << 8) | (uint8_t)d[off + i * 8 + k]; }
    for (int i = 16; i < 80; i++) {
      uint64_t s0 = Ror64(w[i - 15], 1) ^ Ror64(w[i - 15], 8) ^ (w[i - 15] >> 7);
      uint64_t s1 = Ror64(w[i - 2], 19) ^ Ror64(w[i - 2], 61) ^ (w[i - 2] >> 6);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint64_t a = h[0], b = h[1], c = h[2], dd = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 80; i++) {
      uint64_t S1 = Ror64(e, 14) ^ Ror64(e, 18) ^ Ror64(e, 41);
      uint64_t ch = (e & f) ^ (~e & g);
      uint64_t t1 = hh + S1 + ch + K512[i] + w[i];
      uint64_t S0 = Ror64(a, 28) ^ Ror64(a, 34) ^ Ror64(a, 39);
      uint64_t mj = (a & b) ^ (a & c) ^ (b & c);
      uint64_t t2 = S0 + mj;
      hh = g; g = f; f = e; e = dd + t1; dd = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += dd; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }
  std::string out;
  for (int i = 0; i < 8; i++) for (int k = 7; k >= 0; k--) out += (char)((h[i] >> (k * 8)) & 0xFF);
  return out.substr(0, outLen);
}

}  // namespace

// ---------------------------------------------------------------- public primitives

std::string Md5(const std::string& m) {
  static const int S[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
                            4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
  uint32_t a0 = 0x67452301, b0 = 0xefcdab89, c0 = 0x98badcfe, d0 = 0x10325476;
  std::string d = m;
  uint64_t bits = (uint64_t)m.size() * 8;
  d += (char)0x80;
  while (d.size() % 64 != 56) d += '\0';
  for (int i = 0; i < 8; i++) d += (char)((bits >> (i * 8)) & 0xFF);
  for (size_t off = 0; off < d.size(); off += 64) {
    uint32_t M[16];
    for (int i = 0; i < 16; i++) M[i] = (uint8_t)d[off + i * 4] | ((uint32_t)(uint8_t)d[off + i * 4 + 1] << 8) | ((uint32_t)(uint8_t)d[off + i * 4 + 2] << 16) | ((uint32_t)(uint8_t)d[off + i * 4 + 3] << 24);
    uint32_t A = a0, B = b0, C = c0, D = d0;
    for (int i = 0; i < 64; i++) {
      uint32_t F;
      int g;
      if (i < 16) { F = (B & C) | (~B & D); g = i; }
      else if (i < 32) { F = (D & B) | (~D & C); g = (5 * i + 1) % 16; }
      else if (i < 48) { F = B ^ C ^ D; g = (3 * i + 5) % 16; }
      else { F = C ^ (B | ~D); g = (7 * i) % 16; }
      F = F + A + MD5T[i] + M[g];
      A = D; D = C; C = B;
      B = B + Rol(F, S[i]);
    }
    a0 += A; b0 += B; c0 += C; d0 += D;
  }
  std::string out;
  for (uint32_t v : {a0, b0, c0, d0}) for (int k = 0; k < 4; k++) out += (char)((v >> (k * 8)) & 0xFF);
  return out;
}

std::string Sha256(const std::string& d) { return Sha256Impl(d); }
std::string Sha384(const std::string& d) { return Sha512Impl(d, H384, 48); }
std::string Sha512(const std::string& d) { return Sha512Impl(d, H512, 64); }

std::string Rc4(const std::string& key, const std::string& data) {
  uint8_t s[256];
  for (int i = 0; i < 256; i++) s[i] = (uint8_t)i;
  if (key.empty()) return data;
  for (int i = 0, j = 0; i < 256; i++) {
    j = (j + s[i] + (uint8_t)key[i % key.size()]) & 0xFF;
    std::swap(s[i], s[j]);
  }
  std::string out = data;
  int i = 0, j = 0;
  for (char& c : out) {
    i = (i + 1) & 0xFF;
    j = (j + s[i]) & 0xFF;
    std::swap(s[i], s[j]);
    c = (char)((uint8_t)c ^ s[(s[i] + s[j]) & 0xFF]);
  }
  return out;
}

std::string AesCbcEncrypt(const std::string& key, const std::string& iv, const std::string& data, bool pad) {
  Aes aes(key);
  std::string d = data;
  if (pad) { size_t n = 16 - d.size() % 16; d.append(n, (char)n); }
  std::string out;
  out.reserve(d.size());
  uint8_t prev[16];
  memcpy(prev, iv.data(), 16);
  for (size_t off = 0; off + 16 <= d.size(); off += 16) {
    uint8_t b[16];
    for (int k = 0; k < 16; k++) b[k] = (uint8_t)d[off + k] ^ prev[k];
    aes.Enc(b);
    out.append((const char*)b, 16);
    memcpy(prev, b, 16);
  }
  return out;
}

bool AesCbcDecrypt(const std::string& key, const std::string& iv, const std::string& data, bool pad, std::string& out) {
  out.clear();
  if (data.size() % 16 || (key.size() != 16 && key.size() != 32) || iv.size() < 16) return false;
  Aes aes(key);
  uint8_t prev[16];
  memcpy(prev, iv.data(), 16);
  out.reserve(data.size());
  for (size_t off = 0; off < data.size(); off += 16) {
    uint8_t b[16], c[16];
    memcpy(c, data.data() + off, 16);
    memcpy(b, c, 16);
    aes.Dec(b);
    for (int k = 0; k < 16; k++) b[k] ^= prev[k];
    out.append((const char*)b, 16);
    memcpy(prev, c, 16);
  }
  if (pad) {
    if (out.empty()) return false;
    uint8_t n = (uint8_t)out.back();
    if (n < 1 || n > 16 || n > out.size()) return false;
    out.resize(out.size() - n);
  }
  return true;
}

std::string AesEcbEncryptBlock(const std::string& key, const std::string& block16) {
  Aes aes(key);
  uint8_t b[16];
  memcpy(b, block16.data(), 16);
  aes.Enc(b);
  return std::string((const char*)b, 16);
}

std::string RandomBytes(size_t n) {
  static std::mt19937_64 rng(((uint64_t)std::random_device{}() << 32) ^ (uint64_t)time(nullptr));
  std::string s;
  for (size_t i = 0; i < n; i++) s += (char)(rng() & 0xFF);
  return s;
}

std::string HashR6(const std::string& pw, const std::string& salt, const std::string& udata, int R) {
  std::string k = Sha256(pw + salt + udata);
  if (R < 6) return k;
  for (int round = 0;; round++) {
    std::string k1;
    std::string unit = pw + k + udata;
    k1.reserve(unit.size() * 64);
    for (int i = 0; i < 64; i++) k1 += unit;
    std::string e = AesCbcEncrypt(k.substr(0, 16), k.substr(16, 16), k1, false);
    int sum = 0;
    for (int i = 0; i < 16; i++) sum += (uint8_t)e[i];
    switch (sum % 3) {
      case 0: k = Sha256(e); break;
      case 1: k = Sha384(e); break;
      default: k = Sha512(e); break;
    }
    if (round >= 63 && (uint8_t)e.back() <= round - 31) break;
  }
  return k.substr(0, 32);
}

// ---------------------------------------------------------------- security handler

std::string Security::KeyR4(const std::string& pw) const {
  std::string in = PadPw(pw) + O.substr(0, 32);
  for (int i = 0; i < 4; i++) in += (char)(((uint32_t)P >> (i * 8)) & 0xFF);
  in += id0;
  if (R >= 4 && !encryptMetadata) in += "\xFF\xFF\xFF\xFF";
  std::string h = Md5(in);
  int n = R == 2 ? 5 : lengthBytes;
  if (R >= 3) for (int i = 0; i < 50; i++) h = Md5(h.substr(0, n));
  return h.substr(0, n);
}

std::string Security::UValueR4(const std::string& k) const {
  if (R == 2) return Rc4(k, std::string((const char*)kPad, 32));
  std::string h = Md5(std::string((const char*)kPad, 32) + id0);
  std::string x = Rc4(k, h);
  for (int i = 1; i <= 19; i++) {
    std::string ki = k;
    for (char& c : ki) c = (char)((uint8_t)c ^ i);
    x = Rc4(ki, x);
  }
  return x + std::string(16, '\0');
}

std::string Security::OwnerRc4Key(const std::string& ownerPw) const {
  std::string h = Md5(PadPw(ownerPw));
  int n = R == 2 ? 5 : lengthBytes;
  if (R >= 3) for (int i = 0; i < 50; i++) h = Md5(h);
  return h.substr(0, n);
}

bool Security::AuthUserR4(const std::string& pw) {
  std::string k = KeyR4(pw);
  std::string u = UValueR4(k);
  size_t cmp = R == 2 ? 32 : 16;
  if (U.size() < cmp || u.compare(0, cmp, U, 0, cmp) != 0) return false;
  key = k;
  return true;
}

bool Security::AuthR6(const std::string& pw0) {
  std::string pw = pw0.substr(0, 127);
  if (U.size() < 48 || O.size() < 48) return false;
  std::string u48 = U.substr(0, 48);
  if (HashR6(pw, O.substr(32, 8), u48, R) == O.substr(0, 32)) {
    std::string ik = HashR6(pw, O.substr(40, 8), u48, R);
    std::string out;
    if (OE.size() >= 32 && AesCbcDecrypt(ik, std::string(16, '\0'), OE.substr(0, 32), false, out)) { key = out; ownerAuth = true; return true; }
  }
  if (HashR6(pw, U.substr(32, 8), "", R) == U.substr(0, 32)) {
    std::string ik = HashR6(pw, U.substr(40, 8), "", R);
    std::string out;
    if (UE.size() >= 32 && AesCbcDecrypt(ik, std::string(16, '\0'), UE.substr(0, 32), false, out)) { key = out; return true; }
  }
  return false;
}

bool Security::Authenticate(const std::string& pw) {
  if (!Supported()) return false;
  if (R >= 5) return AuthR6(pw);
  if (AuthUserR4(pw)) return true;
  // owner password: recover the user password from O
  std::string k = OwnerRc4Key(pw);
  std::string x = O.substr(0, 32);
  if (R == 2) x = Rc4(k, x);
  else for (int i = 19; i >= 0; i--) {
    std::string ki = k;
    for (char& c : ki) c = (char)((uint8_t)c ^ i);
    x = Rc4(ki, x);
  }
  if (AuthUserR4(x)) { ownerAuth = true; return true; }
  return false;
}

void Security::Create(const std::string& method, const std::string& userPw, const std::string& ownerPw0, const std::string& fileId0, int32_t perms) {
  std::string ownerPw = ownerPw0.empty() ? userPw : ownerPw0;
  P = perms;
  id0 = fileId0;
  encryptMetadata = true;
  ownerAuth = true;
  if (method == "aes256") {
    V = 5; R = 6; lengthBytes = 32;
    strF = stmF = Cipher::AESV3;
    key = RandomBytes(32);
    std::string up = userPw.substr(0, 127), op = ownerPw.substr(0, 127);
    std::string uvs = RandomBytes(8), uks = RandomBytes(8);
    U = HashR6(up, uvs, "", 6) + uvs + uks;
    UE = AesCbcEncrypt(HashR6(up, uks, "", 6), std::string(16, '\0'), key, false);
    std::string ovs = RandomBytes(8), oks = RandomBytes(8);
    O = HashR6(op, ovs, U, 6) + ovs + oks;
    OE = AesCbcEncrypt(HashR6(op, oks, U, 6), std::string(16, '\0'), key, false);
    std::string perm;
    for (int i = 0; i < 4; i++) perm += (char)(((uint32_t)P >> (i * 8)) & 0xFF);
    perm += "\xFF\xFF\xFF\xFF";
    perm += encryptMetadata ? 'T' : 'F';
    perm += "adb";
    perm += RandomBytes(4);
    Perms = AesEcbEncryptBlock(key, perm);
    return;
  }
  if (method == "aes128") { V = 4; R = 4; lengthBytes = 16; strF = stmF = Cipher::AESV2; }
  else { V = 2; R = 3; lengthBytes = 16; strF = stmF = Cipher::RC4; }
  // algorithm 3: O
  std::string k = OwnerRc4Key(ownerPw);
  std::string x = Rc4(k, PadPw(userPw));
  for (int i = 1; i <= 19; i++) {
    std::string ki = k;
    for (char& c : ki) c = (char)((uint8_t)c ^ i);
    x = Rc4(ki, x);
  }
  O = x;
  key = KeyR4(userPw);
  U = UValueR4(key);
  OE.clear(); UE.clear(); Perms.clear();
}

std::string Security::ObjectKey(int num, int gen, bool aes) const {
  if (R >= 5) return key;
  std::string in = key;
  in += (char)(num & 0xFF); in += (char)((num >> 8) & 0xFF); in += (char)((num >> 16) & 0xFF);
  in += (char)(gen & 0xFF); in += (char)((gen >> 8) & 0xFF);
  if (aes) in += "sAlT";
  std::string h = Md5(in);
  return h.substr(0, std::min<size_t>(key.size() + 5, 16));
}

std::string Security::Decrypt(const std::string& data, int num, int gen, bool stream) const {
  Cipher c = stream ? stmF : strF;
  if (c == Cipher::None || key.empty()) return data;
  if (c == Cipher::RC4) return Rc4(ObjectKey(num, gen, false), data);
  if (data.size() < 16) return std::string();
  std::string out;
  std::string body = data.substr(16);
  body.resize(body.size() / 16 * 16);
  if (!AesCbcDecrypt(ObjectKey(num, gen, true), data.substr(0, 16), body, true, out)) {
    // tolerate bad padding: keep the raw decrypted bytes
    AesCbcDecrypt(ObjectKey(num, gen, true), data.substr(0, 16), body, false, out);
  }
  return out;
}

std::string Security::Encrypt(const std::string& data, int num, int gen, bool stream) const {
  Cipher c = stream ? stmF : strF;
  if (c == Cipher::None || key.empty()) return data;
  if (c == Cipher::RC4) return Rc4(ObjectKey(num, gen, false), data);
  std::string iv = RandomBytes(16);
  return iv + AesCbcEncrypt(ObjectKey(num, gen, true), iv, data, true);
}

}  // namespace qcsd::pdf
