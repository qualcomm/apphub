// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
#include "xml.h"
#include "util.h"
#include <cstring>
#include <cstdlib>

namespace qcsd {

static const char* LocalOf(const std::string& q) {
  size_t c = q.find(':');
  return c == std::string::npos ? q.c_str() : q.c_str() + c + 1;
}
std::string XmlNode::local() const { return LocalOf(name); }
bool XmlNode::is(const char* l) const { return strcmp(LocalOf(name), l) == 0; }
const XmlNode* XmlNode::child(const char* l) const {
  for (auto& c : children) if (c.is(l)) return &c;
  return nullptr;
}
std::vector<const XmlNode*> XmlNode::all(const char* l) const {
  std::vector<const XmlNode*> r;
  for (auto& c : children) if (c.is(l)) r.push_back(&c);
  return r;
}
const XmlNode* XmlNode::path(const char* p) const {
  const XmlNode* cur = this;
  std::string s = p;
  size_t st = 0;
  while (cur && st < s.size()) {
    size_t e = s.find('/', st);
    if (e == std::string::npos) e = s.size();
    cur = cur->child(s.substr(st, e - st).c_str());
    st = e + 1;
  }
  return cur;
}
std::string XmlNode::attr(const char* l, const char* def) const {
  if (strchr(l, ':')) {  // qualified lookup: "r:id"
    for (auto& a : attrs) if (a.first == l) return a.second;
    const char* loc = strchr(l, ':') + 1;  // fall back to any prefixed attribute with that local name
    for (auto& a : attrs) if (a.first.find(':') != std::string::npos && strcmp(LocalOf(a.first), loc) == 0) return a.second;
    return def;
  }
  for (auto& a : attrs) if (strcmp(LocalOf(a.first), l) == 0) return a.second;
  return def;
}
bool XmlNode::hasAttr(const char* l) const {
  for (auto& a : attrs) if (strcmp(LocalOf(a.first), l) == 0) return true;
  return false;
}
int XmlNode::attrInt(const char* l, int def) const {
  std::string v = attr(l, "");
  return v.empty() ? def : atoi(v.c_str());
}
double XmlNode::attrNum(const char* l, double def) const {
  std::string v = attr(l, "");
  return v.empty() ? def : atof(v.c_str());
}
void XmlNode::descendants(const char* l, std::vector<const XmlNode*>& out) const {
  for (auto& c : children) {
    if (c.is(l)) out.push_back(&c);
    c.descendants(l, out);
  }
}

static void AppendUtf8(std::string& s, unsigned cp) {
  if (cp < 0x80) s += (char)cp;
  else if (cp < 0x800) { s += (char)(0xC0 | (cp >> 6)); s += (char)(0x80 | (cp & 63)); }
  else if (cp < 0x10000) { s += (char)(0xE0 | (cp >> 12)); s += (char)(0x80 | ((cp >> 6) & 63)); s += (char)(0x80 | (cp & 63)); }
  else { s += (char)(0xF0 | (cp >> 18)); s += (char)(0x80 | ((cp >> 12) & 63)); s += (char)(0x80 | ((cp >> 6) & 63)); s += (char)(0x80 | (cp & 63)); }
}
static std::string Unescape(const char* p, size_t n) {
  std::string r;
  r.reserve(n);
  for (size_t i = 0; i < n; i++) {
    if (p[i] != '&') { r += p[i]; continue; }
    size_t e = i + 1;
    while (e < n && p[e] != ';' && e - i < 12) e++;
    if (e >= n || p[e] != ';') { r += '&'; continue; }
    std::string ent(p + i + 1, e - i - 1);
    if (ent == "lt") r += '<';
    else if (ent == "gt") r += '>';
    else if (ent == "amp") r += '&';
    else if (ent == "quot") r += '"';
    else if (ent == "apos") r += '\'';
    else if (!ent.empty() && ent[0] == '#') {
      unsigned cp = (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X')) ? strtoul(ent.c_str() + 2, nullptr, 16) : strtoul(ent.c_str() + 1, nullptr, 10);
      AppendUtf8(r, cp);
    } else { r += '&'; continue; }
    i = e;
  }
  return r;
}

namespace {
struct Parser {
  const char* p; const char* end;
  void SkipWs() { while (p < end && (unsigned char)*p <= ' ') p++; }
  bool StartsWith(const char* s) { size_t n = strlen(s); return (size_t)(end - p) >= n && memcmp(p, s, n) == 0; }
  bool SkipPast(const char* s) {
    size_t n = strlen(s);
    while (p + n <= end) { if (memcmp(p, s, n) == 0) { p += n; return true; } p++; }
    p = end;
    return false;
  }
  std::string Name() {
    const char* s = p;
    while (p < end && !strchr(" \t\r\n/>=", *p)) p++;
    return std::string(s, p - s);
  }
  bool Element(XmlNode& n, int depth) {
    if (depth > 512) return false;
    // at '<'
    p++;
    n.name = Name();
    for (;;) {
      SkipWs();
      if (p >= end) return false;
      if (*p == '/') { p++; if (p < end && *p == '>') p++; return true; }
      if (*p == '>') { p++; break; }
      std::string an = Name();
      SkipWs();
      if (p >= end || *p != '=') return false;
      p++;
      SkipWs();
      if (p >= end) return false;
      char q = *p++;
      const char* s = p;
      while (p < end && *p != q) p++;
      n.attrs.emplace_back(an, Unescape(s, p - s));
      if (p < end) p++;
    }
    // content
    for (;;) {
      const char* s = p;
      while (p < end && *p != '<') p++;
      if (p > s) n.text += Unescape(s, p - s);
      if (p >= end) return false;
      if (StartsWith("</")) { SkipPast(">"); return true; }
      if (StartsWith("<!--")) { SkipPast("-->"); continue; }
      if (StartsWith("<![CDATA[")) {
        p += 9;
        const char* cs = p;
        SkipPast("]]>");
        n.text.append(cs, (p - 3 > cs) ? (size_t)(p - 3 - cs) : 0);
        continue;
      }
      if (StartsWith("<?") || StartsWith("<!")) { SkipPast(">"); continue; }
      n.children.emplace_back();
      if (!Element(n.children.back(), depth + 1)) return false;
    }
  }
};
}  // namespace

bool ParseXml(const std::string& src, XmlNode& root) {
  root = XmlNode();
  Parser ps{src.data(), src.data() + src.size()};
  if (src.size() >= 3 && (unsigned char)src[0] == 0xEF) ps.p += 3;
  for (;;) {
    ps.SkipWs();
    if (ps.p >= ps.end) return false;
    if (ps.StartsWith("<?") || ps.StartsWith("<!")) {
      if (ps.StartsWith("<!--")) ps.SkipPast("-->"); else ps.SkipPast(">");
      continue;
    }
    if (*ps.p == '<') return ps.Element(root, 0) || !root.name.empty();
    ps.p++;
  }
}

std::string XmlEsc(const std::string& s) {
  std::string r;
  r.reserve(s.size() + 8);
  for (char c : s) {
    switch (c) {
      case '&': r += "&amp;"; break;
      case '<': r += "&lt;"; break;
      case '>': r += "&gt;"; break;
      case '"': r += "&quot;"; break;
      default:
        if ((unsigned char)c < 0x20 && c != '\t' && c != '\n' && c != '\r') break;  // illegal in XML 1.0
        r += c;
    }
  }
  return r;
}
std::string XmlEsc(const std::wstring& s) { return XmlEsc(U8(s)); }

bool OnOff(const XmlNode* n) {
  if (!n) return false;
  std::string v = n->attr("val", "1");
  return !(v == "0" || v == "false" || v == "off" || v == "none");
}

}  // namespace qcsd
