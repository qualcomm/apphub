// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// PDF Standard Security Handler (ISO 32000-1 7.6.3 / ISO 32000-2 7.6.4): RC4 40/128-bit
// (R2/R3), AES-128 (R4, AESV2) and AES-256 (R5/R6, AESV3) for opening password-protected
// files and for encrypting on save. Contains self-contained MD5, SHA-2, RC4 and AES.
// Pure C++, no Windows or third-party dependencies.
#pragma once
#include <cstdint>
#include <string>

namespace qcsd::pdf {

// ---- primitives (exposed for unit tests) ----
std::string Md5(const std::string& data);
std::string Sha256(const std::string& data);
std::string Sha384(const std::string& data);
std::string Sha512(const std::string& data);
std::string Rc4(const std::string& key, const std::string& data);
// AES-CBC. key 16 or 32 bytes, iv 16 bytes. pad = PKCS#5 padding (otherwise data must be a
// multiple of 16 bytes). Decrypt returns false on bad length/padding.
std::string AesCbcEncrypt(const std::string& key, const std::string& iv, const std::string& data, bool pad);
bool AesCbcDecrypt(const std::string& key, const std::string& iv, const std::string& data, bool pad, std::string& out);
std::string AesEcbEncryptBlock(const std::string& key, const std::string& block16);
std::string RandomBytes(size_t n);

enum class Cipher { None, RC4, AESV2, AESV3 };

struct Security {
  int V = 0, R = 0, lengthBytes = 5;  // key length in bytes
  int32_t P = -4;
  bool encryptMetadata = true;
  Cipher strF = Cipher::RC4, stmF = Cipher::RC4;
  std::string O, U, OE, UE, Perms, id0;
  std::string key;  // file encryption key (valid after Authenticate / Create)
  bool ownerAuth = false;

  // Reads the parameters of an /Encrypt dictionary (fields must be filled by the caller via
  // these setters; see Document). Returns false when the handler/revision is unsupported.
  bool Supported() const { return (R >= 2 && R <= 6) && (V == 1 || V == 2 || V == 4 || V == 5); }
  // Tries the password as user and as owner password; on success 'key' is set.
  bool Authenticate(const std::string& password);
  // Creates new parameters for encrypting: method "aes256" (R6), "aes128" (R4) or "rc4" (R3, 128-bit).
  // ownerPw may be empty (then the user password is used). id0 must be the first file ID.
  void Create(const std::string& method, const std::string& userPw, const std::string& ownerPw, const std::string& fileId0, int32_t perms = -4);

  // Per-object string / stream crypt.
  std::string Decrypt(const std::string& data, int num, int gen, bool stream) const;
  std::string Encrypt(const std::string& data, int num, int gen, bool stream) const;

 private:
  std::string ObjectKey(int num, int gen, bool aes) const;
  std::string KeyR4(const std::string& pw) const;  // algorithm 2
  std::string UValueR4(const std::string& fileKey) const;  // algorithms 4/5
  std::string OwnerRc4Key(const std::string& ownerPw) const;
  bool AuthUserR4(const std::string& pw);
  bool AuthR6(const std::string& pw);
};

// ISO 32000-2 algorithm 2.B (R6) / plain SHA-256 (R5).
std::string HashR6(const std::string& pw, const std::string& salt, const std::string& udata, int R);

}  // namespace qcsd::pdf
