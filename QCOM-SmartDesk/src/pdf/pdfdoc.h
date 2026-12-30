// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// PDF object model used by the PDF editor: parser (classic and cross-reference-stream files,
// object streams, damaged-file reconstruction), page-level editing and a full-rewrite writer.
// Pure C++, no Windows or third-party dependencies.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <cstdint>

namespace qcsd::pdf {

struct Obj;
using P = std::shared_ptr<Obj>;
enum class T : uint8_t { Null, Bool, Num, Str, Name, Array, Dict, Ref, Stream };

struct Obj {
  T t = T::Null;
  bool b = false;
  bool isInt = false;
  bool hex = false;        // string was written as <hex>
  double n = 0;
  std::string s;           // string bytes, or decoded name (without '/')
  std::vector<P> a;        // array items
  std::vector<std::pair<std::string, P>> d;  // dictionary (also the stream dictionary)
  int num = 0, gen = 0;    // reference
  std::string data;        // stream: raw (still encoded) bytes

  bool IsDict() const { return t == T::Dict || t == T::Stream; }
  P Get(const std::string& k) const;
  void Set(const std::string& k, P v);
  void Erase(const std::string& k);
};

P MakeNull();
P MakeBool(bool v);
P MakeInt(long long v);
P MakeReal(double v);
P MakeName(const std::string& s);
P MakeStr(const std::string& s, bool hex = false);
P MakeArr(std::vector<P> items = {});
P MakeDict();
P MakeRef(int num, int gen = 0);
P MakeStream(const std::string& data);  // uncompressed stream
P MakeFlateStream(const std::string& data);  // FlateDecode-compressed stream
P Clone(const P& o);                    // shallow copy (children are shared)
std::string Serialize(const P& o);      // direct serialisation (references stay references)

// One page of the edited document. dict is a materialised copy: inherited Resources,
// MediaBox, CropBox and Rotate are copied in, so pages can be moved freely.
struct Page {
  P dict;
  int orig = 0;  // object number the page came from (0 = created by the editor)
};

struct Box { double x0 = 0, y0 = 0, x1 = 612, y1 = 792; double W() const { return x1 - x0; } double H() const { return y1 - y0; } };

struct Security;

// Options of Document::Save.
struct SaveOptions {
  std::string producer = "QCOM-SmartDesk";
  bool compress = false;              // object streams + cross-reference stream, Flate for unfiltered streams
  const Security* security = nullptr; // encrypt the output (its id0 becomes the first file ID)
  bool setInfo = false;               // replace the document information entries below
  std::vector<std::pair<std::string, std::wstring>> info;  // e.g. {"Title", L"..."}; empty value = remove
};

// One entry of the document outline (bookmarks), flattened in tree order.
struct OutlineItem {
  std::wstring title;
  int level = 0;
  int pageNum = 0;      // object number of the target page (0 = none / unresolved)
  double top = -1;      // target y in user space (-1 = not given)
  bool open = false;    // /Count > 0
};

class Document {
 public:
  Document();
  ~Document();
  // password: tried as user and owner password when the file is encrypted.
  bool Load(const std::string& file, std::string* err = nullptr, const std::string& password = "");
  bool encrypted = false;     // the file has an /Encrypt dictionary
  bool locked = false;        // encrypted and the password was not accepted (needPassword)
  bool needPassword = false;  // a (correct) password is required to read the file
  bool repaired = false;  // the cross-reference table was rebuilt by scanning
  const Security* security() const { return sec_.get(); }  // parameters of the opened file (nullptr = none)
  std::string FileId0() const;  // first element of the trailer /ID
  P trailer, root;
  std::vector<Page> pages;

  P GetObj(int num);
  P Resolve(const P& o, int depth = 0);
  int AddObj(P o);  // stores a new indirect object, returns its number
  P Ref(P o) { return MakeRef(AddObj(std::move(o))); }

  // Decodes a stream (FlateDecode incl. PNG/TIFF predictors, ASCIIHex, ASCII85, none).
  bool Decode(const P& stream, std::string& out);

  // ---- page geometry (in PDF points) ----
  Box PageBox(const Page& p);    // CropBox clipped to MediaBox, normalised
  int Rotation(const Page& p);   // 0, 90, 180, 270
  void DisplaySize(const Page& p, double& w, double& h);  // after rotation

  // ---- editing (operate on 'pages'; pages vector may also be edited directly) ----
  void Rotate(Page& pg, int deltaDeg);
  Page MakeBlank(double w, double h);
  // Moves all objects of 'other' into this document and returns its pages (not inserted).
  std::vector<Page> Absorb(Document& other);
  // Appends content drawn in "display space" (origin top-left of the displayed page, y down,
  // units = points) to page i. Resource entries are (category, name, object), category e.g.
  // "XObject" or "ExtGState"; names must be unique (use NewResName).
  void AppendContent(Page& pg, const std::string& content, const std::vector<std::pair<std::string, std::pair<std::string, P>>>& res);
  std::string NewResName(const Page& pg, const std::string& category, const std::string& prefix);
  std::string DisplayMatrix(const Page& pg);  // "a b c d e f cm" mapping display space to user space

  // Writes a complete new PDF containing 'pages' (in order) plus everything reachable.
  bool Save(std::string& out, const std::vector<Page>& pageList, const SaveOptions& opt);
  bool Save(std::string& out, const std::vector<Page>& pageList, const std::string& producer = "QCOM-SmartDesk") {
    SaveOptions o;
    o.producer = producer;
    return Save(out, pageList, o);
  }
  bool Save(std::string& out) { return Save(out, pages); }

  // ---- object replacement with undo support ----
  // Replaces indirect object 'num' (objects are treated as immutable: build a new one, then set).
  void SetObj(int num, P o);
  // State of all objects added or replaced so far (cheap: shared pointers), and its restore.
  std::map<int, P> Overrides() const;
  void RestoreOverrides(const std::map<int, P>& state);

  // ---- document level ----
  std::wstring InfoText(const std::string& key);  // /Info entry (Title, Author, ...)
  std::vector<OutlineItem> Outline();
  // Resolves a destination (array, name or string, or an action dict with /D) to a page object number.
  int DestPage(const P& dest, double* top = nullptr, int depth = 0);

 private:
  std::unique_ptr<Security> sec_;
  int encNum_ = -1;  // object number of the /Encrypt dictionary (never decrypted)
  std::set<int> edited_;
  std::map<int, P> orig_;
  P DecryptObj(const P& o, int num, int gen, int depth = 0);
  bool SetupSecurity(const std::string& password, std::string* err);
  P NameTreeLookup(const P& node, const std::string& key, int depth = 0);
  struct XEntry { char type; uint64_t a; uint32_t b; };
  std::string buf_;
  std::map<int, XEntry> xref_;
  std::map<int, P> cache_;
  std::set<int> loading_;
  std::map<int, std::pair<std::vector<std::pair<int, size_t>>, std::shared_ptr<std::string>>> objstm_;
  std::set<int> origPages_;
  int next_ = 1;
  int resSeq_ = 0;
  bool scanned_ = false;

  bool ReadXref(size_t off, std::set<size_t>& seen, int depth);
  bool ReadXrefStream(const P& s);
  void Scan();
  P ParseIndirect(size_t off, int expectNum);
  P LoadFromObjStm(int stm, uint32_t index, int num);
  void CollectPages(const P& node, int num, P res, P mbox, P cbox, P rot, std::set<const Obj*>& seen, int depth);
  bool BuildPages();
};

// Helpers shared with the UI.
std::string Num(double v, int prec = 3);  // compact number formatting for content streams
std::string Utf16BeText(const std::wstring& s);  // PDF text string (UTF-16BE with BOM)
std::wstring DecodeTextString(const std::string& s);  // UTF-16BE/LE BOM, UTF-8 BOM or PDFDocEncoding
P MakeTextString(const std::wstring& s);  // literal for printable ASCII, else UTF-16BE
P ParseObject(const std::string& s, size_t& p);  // parses one direct object (content-stream operands)
// Parses an indirect-object-free buffer of whitespace-separated objects and keywords (content
// streams): calls op(keyword, operands) for every operator. Inline images (BI ... ID ... EI) are
// reported as op "BI" with the image dictionary entries as operands, data skipped.
void ParseContent(const std::string& s, const std::function<void(const std::string& op, std::vector<P>& args)>& op);
// Same, also passing the byte range [start, end) of the operation (first operand .. operator).
void ParseContentEx(const std::string& s, const std::function<void(const std::string& op, std::vector<P>& args, size_t start, size_t end)>& op);

}  // namespace qcsd::pdf
