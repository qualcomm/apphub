// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Intermediate word-processing model shared by the DOCX and RTF converters.
#pragma once
#include "../common/util.h"

namespace qcsd {

struct RunProps {
  bool b = false, i = false, u = false, strike = false, sup = false, sub = false;
  int halfPt = 0;          // 0 = inherit document default
  std::wstring font;       // empty = default
  int color = -1;          // COLORREF or -1 = auto
  int highlight = -1;      // COLORREF or -1 = none
  // Inline objects carried through RichEdit as friendly-name hyperlinks (see QcsdLink*):
  //   "qcsd:fn:<id>" footnote reference, "qcsd:cm:<id>" commented text, "qcsd:PAGE" / "qcsd:NUMPAGES" fields.
  std::wstring link;
  int rev = 0;             // tracked change: 0 none, 1 insertion, 2 deletion
  int revIdx = 0;          // index into Doc::revs (author/date), 0 = unknown
  bool operator==(const RunProps& o) const {
    return b == o.b && i == o.i && u == o.u && strike == o.strike && sup == o.sup && sub == o.sub && halfPt == o.halfPt &&
           font == o.font && color == o.color && highlight == o.highlight && link == o.link && rev == o.rev && revIdx == o.revIdx;
  }
};

struct Run {
  std::wstring text;       // '\t' tab, '\v' line break
  RunProps p;
  bool pageBreak = false;
  bytes image;             // PNG or JPEG data when this run is a picture
  std::string imageExt;    // "png" / "jpeg"
  int imgW = 0, imgH = 0;  // display size in twips
};

struct Para {
  int align = 0;           // 0 left, 1 center, 2 right, 3 justify
  int heading = 0;         // 0 body, 1..6 heading level, 10 = Title
  int list = 0;            // 0 none, 1 bullet, 2 decimal
  int listLevel = 0;
  int numId = 0;           // groups consecutive numbered items (DOCX export)
  int indent = 0, first = 0;          // twips (first may be negative = hanging)
  int before = 0, after = 0;          // twips
  int line = 240;                     // 240 = single (auto line rule)
  int toc = 0;                        // 1..9 table-of-contents entry level, 10 = TOC heading ("Contents")
  std::vector<Run> runs;
};

struct Note { int id = 0; std::vector<Para> paras; };  // footnote
struct Comment {
  int id = 0;
  std::wstring author, initials, date;  // date: ISO 8601 as in OOXML
  std::vector<Para> paras;
};
struct RevInfo { std::wstring author, date; };

// Header/footer slots.
enum { HF_DEFAULT = 0, HF_FIRST = 1, HF_COUNT = 2 };

struct TCell { std::vector<Para> paras; int width = 0; COLORREF shade = (COLORREF)-1; };
struct TRow { std::vector<TCell> cells; };

struct Block {
  bool table = false;
  Para para;
  std::vector<TRow> rows;
};

struct Doc {
  std::vector<Block> blocks;
  int pageW = 11906, pageH = 16838;                      // A4 in twips
  int marL = 1440, marR = 1440, marT = 1440, marB = 1440;
  std::wstring defFont = L"Calibri";
  int defHalfPt = 22;
  std::wstring title, author;
  // ---- section / page decorations ----
  std::vector<Para> header[HF_COUNT], footer[HF_COUNT];
  bool titlePg = false;                 // different first page
  int hdrDist = 720, ftrDist = 720;     // twips from the page edge
  int cols = 1, colSpace = 720;         // newspaper columns
  int pgNumStart = 0;                   // 0 = continue (1)
  // ---- notes, comments, revisions ----
  std::vector<Note> footnotes;
  std::vector<Comment> comments;
  std::vector<RevInfo> revs;            // revIdx -> author/date; [0] = unknown
  bool trackChanges = false;            // w:trackRevisions in settings.xml

  void CopyDecorations(const Doc& o) {  // everything except the body blocks
    pageW = o.pageW; pageH = o.pageH; marL = o.marL; marR = o.marR; marT = o.marT; marB = o.marB;
    title = o.title; author = o.author;
    for (int i = 0; i < HF_COUNT; i++) { header[i] = o.header[i]; footer[i] = o.footer[i]; }
    titlePg = o.titlePg; hdrDist = o.hdrDist; ftrDist = o.ftrDist; cols = o.cols; colSpace = o.colSpace; pgNumStart = o.pgNumStart;
    footnotes = o.footnotes; comments = o.comments; revs = o.revs; trackChanges = o.trackChanges;
  }
  const Note* FindNote(int id) const { for (auto& n : footnotes) if (n.id == id) return &n; return nullptr; }
  const Comment* FindComment(int id) const { for (auto& c : comments) if (c.id == id) return &c; return nullptr; }
};

// ---- inline link helpers ----
inline std::wstring QcsdLinkFn(int id) { return L"qcsd:fn:" + std::to_wstring(id); }
inline std::wstring QcsdLinkCm(int id) { return L"qcsd:cm:" + std::to_wstring(id); }
inline int QcsdLinkId(const std::wstring& link, const wchar_t* kind) {  // kind "fn" / "cm"; -1 when no match
  std::wstring pre = std::wstring(L"qcsd:") + kind + L":";
  if (link.compare(0, pre.size(), pre) != 0) return -1;
  return _wtoi(link.c_str() + pre.size());
}
const int kCommentShade = 0x00CCF2FF;   // RGB(255,242,204) background of commented text
const int kFieldShade = 0x00E6E6E6;    // grey background of PAGE / NUMPAGES fields while editing
const int kLinkAutoColor = 0x00010000;  // RGB(0,0,1): "automatic" text colour inside RichEdit links
const wchar_t kCommentMark = 0x25C6;    // anchor glyph of a comment without a text range
// Paragraph tags inside RichEdit (see rtf.cpp): space-before % 20 == 19 marks a TOC paragraph,
// space-after % 20 is then its level (1..9, 10 = TOC heading).
const int kTocTag = 19;

// Plain text of paragraphs (fields shown with their cached result).
std::wstring ParasText(const std::vector<Para>& ps);
// Footnote ids in body order (references found in runs).
std::vector<int> FootnoteOrder(const Doc& d);
// Renumbers footnote reference texts 1..n in body order (ids kept).
void RenumberFootnotes(Doc& d);

// Heading defaults applied when importing/creating headings.
inline int HeadingHalfPt(int h) { return h == 10 ? 56 : h == 1 ? 32 : h == 2 ? 26 : h == 3 ? 24 : 22; }
// Heading tag inside RichEdit: \keepn + (space-after % 20) == code. Title = 9.
inline int HeadingCode(int h) { return h == 10 ? 9 : (h < 1 ? 1 : h > 6 ? 6 : h); }
inline int HeadingFromCode(int c) { return c == 9 ? 10 : (c >= 1 && c <= 6) ? c : 0; }

bool ReadDocx(const bytes& data, Doc& doc, std::wstring* err);
bytes WriteDocx(const Doc& doc);
std::string DocToRtf(const Doc& doc);
bool RtfToDoc(const std::string& rtf, Doc& doc);
std::string WideToRtfText(const std::wstring& s);
bool ReadDoc(const bytes& data, Doc& doc, std::wstring* err);  // Word 97-2003 / .wps binary (docbin.cpp)
// RTF of a paragraph list (headers, footers, notes) using the document's page/font settings.
// pageNo/pageCount > 0 replace PAGE / NUMPAGES field results.
std::string ParasToRtf(const Doc& doc, const std::vector<Para>& ps, int pageNo = 0, int pageCount = 0, int halfPtOverride = 0);
// Strips the hidden instruction text RichEdit reports for friendly-name links (HYPERLINK "...").
std::wstring StripLinkInstructions(const std::wstring& s);
// RTF of one paragraph's runs without paragraph properties (inline insertion into RichEdit).
std::string RunsToRtf(const Doc& doc, const Para& p);
// Removes \revised / \deleted / \animtext from RichEdit RTF; rev 1/2 then marks all text
// inserted/deleted with revision index revIdx.
std::string RtfSetRevision(const std::string& rtf, int rev, int revIdx);
// RichEdit RTF -> RTF for other applications: footnote links become \footnote groups, field
// links PAGE/NUMPAGES fields, comment links plain text; headers/footers/columns are added.
std::string RtfForExport(const std::string& rtf, const Doc& settings);

}  // namespace qcsd
