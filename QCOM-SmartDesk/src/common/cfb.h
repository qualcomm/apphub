// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// OLE2 Compound File Binary (MS-CFB) container used by the legacy document formats
// (.doc / .xls / .ppt and the .wps / .et / .dps variants). Reader for version 3
// (512-byte sectors) and version 4 (4096-byte sectors) files with FAT, DIFAT, mini FAT
// and mini stream support; a small writer (version 3) used for tests and tools.
#pragma once
#include <string>
#include <vector>
#include <cstdint>

namespace qcsd {

bool IsCfb(const std::vector<uint8_t>& data);  // checks the D0 CF 11 E0 A1 B1 1A E1 signature

class CfbReader {
 public:
  struct Entry {
    std::wstring name;
    std::wstring path;   // "Storage/Stream" (root children have no prefix)
    int type = 0;        // 1 storage, 2 stream, 5 root
    uint32_t start = 0;
    uint64_t size = 0;
    int left = -1, right = -1, child = -1;
  };
  bool Open(const std::vector<uint8_t>& data);  // keeps a reference to data
  // Stream paths are '/'-separated and matched case-insensitively ("WordDocument", "ObjectPool/_1234/\x01Ole").
  bool Has(const std::wstring& path) const;
  bool Read(const std::wstring& path, std::vector<uint8_t>& out) const;
  std::vector<std::wstring> Streams() const;  // every stream path
  const std::vector<Entry>& Entries() const { return entries_; }

 private:
  bool Chain(uint32_t start, std::vector<uint32_t>& out, bool mini) const;
  bool ReadSector(uint32_t s, std::vector<uint8_t>& out) const;
  int Find(const std::wstring& path) const;
  void Walk(int node, const std::wstring& prefix, int depth);
  const std::vector<uint8_t>* data_ = nullptr;
  uint32_t secSize_ = 512, miniSize_ = 64, cutoff_ = 4096;
  std::vector<uint32_t> fat_, minifat_;
  std::vector<Entry> entries_;
  std::vector<uint8_t> ministream_;
};

// Extracts the picture of an OfficeArt BLIP record (as found in the .ppt "Pictures" stream, in
// OfficeArtFBSE records and in .doc PICF data). Returns PNG / JPEG (ext "png" / "jpeg"), or a
// DIB converted to BMP file bytes (ext "bmp"). 'consumed' receives the record size (header + body).
bool ParseOfficeArtBlip(const uint8_t* p, size_t n, std::vector<uint8_t>& img, std::string& ext, size_t* consumed = nullptr);

class CfbWriter {
 public:
  void Add(const std::wstring& path, const std::vector<uint8_t>& data);  // storages are created implicitly
  std::vector<uint8_t> Finish();

 private:
  struct Item { std::wstring path; std::vector<uint8_t> data; };
  std::vector<Item> items_;
};

}  // namespace qcsd
