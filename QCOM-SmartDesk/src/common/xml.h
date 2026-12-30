// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Small non-validating XML DOM parser (UTF-8) for OOXML parts.
#pragma once
#include <string>
#include <vector>
#include <utility>

namespace qcsd {

struct XmlNode {
  std::string name;  // qualified name, e.g. "w:p"
  std::vector<std::pair<std::string, std::string>> attrs;
  std::vector<XmlNode> children;
  std::string text;  // concatenated direct character data

  // local-name helpers (namespace prefix ignored)
  std::string local() const;
  bool is(const char* localName) const;
  const XmlNode* child(const char* localName) const;
  std::vector<const XmlNode*> all(const char* localName) const;
  const XmlNode* path(const char* slashPath) const;  // "a/b/c" by local names
  std::string attr(const char* localName, const char* def = "") const;  // matches local name of attribute
  bool hasAttr(const char* localName) const;
  int attrInt(const char* localName, int def = 0) const;
  double attrNum(const char* localName, double def = 0) const;
  void descendants(const char* localName, std::vector<const XmlNode*>& out) const;
};

bool ParseXml(const std::string& src, XmlNode& root);  // root = document element
std::string XmlEsc(const std::string& s);                // escapes &<>"
std::string XmlEsc(const std::wstring& s);
// Truthiness of OOXML on/off values: absent val => true; "0","false","off" => false
bool OnOff(const XmlNode* n);
inline bool EndsWith(const std::string& s, const char* suf) {
  size_t n = 0;
  while (suf[n]) n++;
  return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}

}  // namespace qcsd
