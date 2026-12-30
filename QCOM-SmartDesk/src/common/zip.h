// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Minimal ZIP container (OOXML packages): reader with a full DEFLATE decoder and a
// writer with an LZ77 + fixed-Huffman DEFLATE encoder. No third-party code.
#pragma once
#include <string>
#include <vector>
#include <map>
#include <cstdint>

namespace qcsd {

uint32_t Crc32(const uint8_t* p, size_t n, uint32_t crc = 0);
bool Inflate(const uint8_t* src, size_t n, std::vector<uint8_t>& out, size_t expected = 0);
std::vector<uint8_t> Deflate(const uint8_t* src, size_t n);

class ZipReader {
 public:
  bool Open(const std::vector<uint8_t>& data);  // keeps a reference to data
  bool Has(const std::string& name) const;
  bool Read(const std::string& name, std::vector<uint8_t>& out) const;
  std::string ReadText(const std::string& name) const;  // empty if missing
  std::vector<std::string> Names() const;

 private:
  struct Entry { uint32_t method, csize, usize, offset; };
  const std::vector<uint8_t>* data_ = nullptr;
  std::map<std::string, Entry> entries_;  // key: lower-case name
  std::vector<std::string> names_;
};

class ZipWriter {
 public:
  void Add(const std::string& name, const std::string& content) { Add(name, (const uint8_t*)content.data(), content.size()); }
  void Add(const std::string& name, const std::vector<uint8_t>& d) { Add(name, d.data(), d.size()); }
  void Add(const std::string& name, const uint8_t* p, size_t n);
  std::vector<uint8_t> Finish();

 private:
  struct Entry { std::string name; uint32_t crc, csize, usize, offset; uint16_t method; };
  std::vector<uint8_t> buf_;
  std::vector<Entry> entries_;
};

// Normalises an OOXML part path: resolves "../" relative to a base directory.
std::string ResolvePart(const std::string& baseDir, const std::string& target);

}  // namespace qcsd
