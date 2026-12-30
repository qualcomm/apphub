// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// RTF <-> document model. The RTF dialect is the one RichEdit reads and writes.
#include "docmodel.h"
#include "../common/gfx.h"
#include <map>
#include <cstring>

namespace qcsd {

std::string WideToRtfText(const std::wstring& s) {
  std::string r;
  for (wchar_t c : s) {
    if (c == L'\\' || c == L'{' || c == L'}') { r += '\\'; r += (char)c; }
    else if (c == L'\t') r += "\\tab ";
    else if (c == L'\v' || c == L'\n') r += "\\line ";
    else if (c == L'\r') {}
    else if (c < 0x80) r += (char)c;
    else r += FmtA("\\u%d?", (int)(short)c);
  }
  return r;
}

namespace {

static const struct { const wchar_t* zh; const wchar_t* en; } kCjkFonts[] = {
    {L"宋体", L"SimSun"}, {L"黑体", L"SimHei"}, {L"微软雅黑", L"Microsoft YaHei"}, {L"等线", L"DengXian"},
    {L"楷体", L"KaiTi"}, {L"仿宋", L"FangSong"}, {L"新宋体", L"NSimSun"}, {L"微软雅黑 Light", L"Microsoft YaHei Light"}};

bool IsCjkFont(const std::wstring& f) {
  static const wchar_t* names[] = {L"SimSun", L"SimHei", L"Microsoft YaHei", L"DengXian", L"KaiTi", L"FangSong", L"NSimSun", L"Microsoft JhengHei", L"MingLiU", L"PMingLiU", L"MS Gothic", L"MS Mincho", L"Malgun Gothic"};
  for (auto n : names) if (_wcsnicmp(f.c_str(), n, wcslen(n)) == 0) return true;
  for (wchar_t c : f) if (c > 0x2E80) return true;
  return false;
}
std::wstring CanonFont(const std::wstring& f) {
  for (auto& k : kCjkFonts) if (f == k.zh) return k.en;
  return f;
}

std::string FontNameRtf(const std::wstring& f) {
  std::string r;
  bool ascii = true;
  for (wchar_t c : f) if (c >= 0x80) ascii = false;
  if (ascii) return U8(f);
  int n = WideCharToMultiByte(936, 0, f.c_str(), (int)f.size(), nullptr, 0, nullptr, nullptr);
  std::string mb(n, 0);
  WideCharToMultiByte(936, 0, f.c_str(), (int)f.size(), &mb[0], n, nullptr, nullptr);
  for (unsigned char c : mb) r += c < 0x80 ? std::string(1, (char)c) : FmtA("\\'%02x", c);
  return r;
}

struct RtfOut {
  const Doc& d;
  std::vector<std::wstring> fonts;
  std::vector<COLORREF> colors;
  std::string body;
  explicit RtfOut(const Doc& doc) : d(doc) { fonts.push_back(CanonFont(d.defFont)); fonts.push_back(L"Symbol"); }
  int Font(const std::wstring& f0) {
    std::wstring f = CanonFont(f0.empty() ? d.defFont : f0);
    for (size_t i = 0; i < fonts.size(); i++) if (fonts[i] == f) return (int)i;
    fonts.push_back(f);
    return (int)fonts.size() - 1;
  }
  int Color(COLORREF c) {
    for (size_t i = 0; i < colors.size(); i++) if (colors[i] == c) return (int)i + 1;
    colors.push_back(c);
    return (int)colors.size();
  }
  int pageNo = 0, pageCount = 0;  // > 0: field results substituted (rendering)
  void Runs(const Para& p) {
    std::wstring open;  // link group currently open
    auto closeLink = [&]() { if (!open.empty()) { body += "}}}"; open.clear(); } };
    for (auto& r0 : p.runs) {
      Run r = r0;
      if (pageNo > 0 && (r.p.link == L"qcsd:PAGE" || r.p.link == L"qcsd:NUMPAGES")) {
        r.text = std::to_wstring(r.p.link == L"qcsd:PAGE" ? pageNo : pageCount);
        r.p.link.clear();
      }
      if (r.p.link != open) {
        closeLink();
        if (!r.p.link.empty() && r.image.empty() && !r.pageBreak) {
          open = r.p.link;
          body += "{\\field{\\*\\fldinst{HYPERLINK \"" + WideToRtfText(open) + "\"}}{\\fldrslt{";
        }
      }
      if (r.pageBreak) { body += "\\page "; continue; }
      if (!r.image.empty()) {
        int pw = 0, ph = 0;
        if (!PngSize(r.image, pw, ph)) {
          auto bmp = LoadImageBytes(r.image);
          if (bmp) { pw = bmp->GetWidth(); ph = bmp->GetHeight(); }
        }
        body += FmtA("{\\pict\\%s\\picw%d\\pich%d\\picwgoal%d\\pichgoal%d\n", r.imageExt == "jpeg" ? "jpegblip" : "pngblip", pw, ph, r.imgW, r.imgH);
        static const char* hx = "0123456789abcdef";
        std::string hex;
        hex.reserve(r.image.size() * 2 + r.image.size() / 64);
        for (size_t i = 0; i < r.image.size(); i++) {
          hex += hx[r.image[i] >> 4];
          hex += hx[r.image[i] & 15];
          if ((i & 63) == 63) hex += '\n';
        }
        body += hex + "}";
        continue;
      }
      std::string fmt = FmtA("\\f%d\\fs%d", Font(r.p.font), r.p.halfPt ? r.p.halfPt : d.defHalfPt);
      if (r.p.b) fmt += "\\b";
      if (r.p.i) fmt += "\\i";
      if (r.p.u) fmt += "\\ul";
      if (r.p.strike) fmt += "\\strike";
      if (r.p.sup) fmt += "\\super";
      if (r.p.sub) fmt += "\\sub";
      int color = r.p.color, hl = r.p.highlight;
      if (!open.empty() && color < 0) color = kLinkAutoColor;  // otherwise RichEdit paints links blue
      if (QcsdLinkId(open, L"cm") >= 0 && hl < 0) hl = kCommentShade;
      if ((open == L"qcsd:PAGE" || open == L"qcsd:NUMPAGES") && hl < 0) hl = kFieldShade;
      if (color >= 0) fmt += FmtA("\\cf%d", Color((COLORREF)color));
      if (hl >= 0) fmt += FmtA("\\highlight%d", Color((COLORREF)hl));
      if (r.p.rev == 1) fmt += FmtA("\\revised\\animtext%d", r.p.revIdx & 255);
      else if (r.p.rev == 2) fmt += FmtA("\\deleted\\animtext%d", r.p.revIdx & 255);
      body += "{" + fmt + " " + WideToRtfText(r.text) + "}";
    }
    closeLink();
  }
  void ParaProps(const Para& p, bool inTable) {
    body += "\\pard";
    if (inTable) body += "\\intbl";
    static const char* al[] = {"\\ql", "\\qc", "\\qr", "\\qj"};
    body += al[p.align & 3];
    int indent = p.indent, first = p.first;
    if (p.list) { indent = 720 * (p.listLevel + 1); first = -360; }
    if (indent) body += FmtA("\\li%d", indent);
    if (first) body += FmtA("\\fi%d", first);
    if (p.toc) {
      // TOC paragraph: space-before remainder 19, space-after remainder = level; right tab with dot leader.
      body += FmtA("\\sb%d\\sa%d", (p.before / 20) * 20 + kTocTag, (p.after / 20) * 20 + (p.toc > 10 ? 10 : p.toc));
      if (p.toc < 10) body += FmtA("\\tqr\\tldot\\tx%d", std::max(1440, (d.pageW - d.marL - d.marR) / std::max(1, d.cols) - 10));
      if (p.line && p.line != 240) body += FmtA("\\sl%d\\slmult1", p.line);
      body += " ";
      return;
    }
    if (p.before) body += FmtA("\\sb%d", p.before);
    if (p.line && p.line != 240) body += FmtA("\\sl%d\\slmult1", p.line);
    // RichEdit drops \outlinelevel, so headings are tagged with \keepn plus a 1..9 twip
    // remainder on the space-after value (invisible, survives editing and round trips).
    if (p.heading) body += FmtA("\\keepn\\sa%d", (p.after / 20) * 20 + HeadingCode(p.heading));
    else if (p.after) body += FmtA("\\sa%d", p.after);
    if (p.list == 1) body += "{\\*\\pn\\pnlvlblt\\pnf1\\pnindent360{\\pntxtb\\'b7}}";
    else if (p.list == 2) body += "{\\*\\pn\\pnlvlbody\\pndec\\pnstart1\\pnindent360{\\pntxta.}}";
    body += " ";
  }
  void Para1(const Para& p, bool inTable, bool lastInCell, bool lastInDoc = false) {
    ParaProps(p, inTable);
    Runs(p);
    if (inTable && lastInCell) body += "\\cell ";
    else if (!lastInDoc) body += "\\par\n";
  }
  std::string Build() {
    for (size_t bi = 0; bi < d.blocks.size(); bi++) {
      auto& b = d.blocks[bi];
      if (!b.table) { Para1(b.para, false, false, bi + 1 == d.blocks.size()); continue; }
      int avail = d.pageW - d.marL - d.marR;
      for (auto& row : b.rows) {
        std::string defs = "\\trowd\\trgaph108\\trleft0";
        int x = 0;
        for (auto& c : row.cells) {
          int w = c.width > 0 ? c.width : avail / (int)row.cells.size();
          x += w;
          defs += "\\clbrdrt\\brdrs\\brdrw10\\clbrdrl\\brdrs\\brdrw10\\clbrdrb\\brdrs\\brdrw10\\clbrdrr\\brdrs\\brdrw10";
          if (c.shade != (COLORREF)-1) defs += FmtA("\\clcbpat%d", Color(c.shade));
          defs += FmtA("\\cellx%d", x);
        }
        body += defs + "\n";
        for (auto& c : row.cells) {
          if (c.paras.empty()) { body += "\\pard\\intbl \\cell "; continue; }
          for (size_t k = 0; k < c.paras.size(); k++) Para1(c.paras[k], true, k + 1 == c.paras.size());
        }
        body += defs + "\\row\n";
      }
    }
    std::string head = "{\\rtf1\\ansi\\ansicpg1252\\deff0\\uc1{\\fonttbl";
    for (size_t i = 0; i < fonts.size(); i++) {
      bool sym = fonts[i] == L"Symbol";
      head += FmtA("{\\f%d\\f%s\\fcharset%d %s;}", (int)i, sym ? "tech" : "nil", sym ? 2 : IsCjkFont(fonts[i]) ? 134 : 0, FontNameRtf(fonts[i]).c_str());
    }
    head += "}{\\colortbl ;";
    for (auto c : colors) head += FmtA("\\red%d\\green%d\\blue%d;", GetRValue(c), GetGValue(c), GetBValue(c));
    head += "}\n";
    head += FmtA("\\paperw%d\\paperh%d\\margl%d\\margr%d\\margt%d\\margb%d\\deftab720\\viewkind4\n", d.pageW, d.pageH, d.marL, d.marR, d.marT, d.marB);
    return head + body + "}";
  }
};

// ------------------------------ parser ------------------------------
enum Dest { D_NORMAL, D_SKIP, D_FONTTBL, D_COLORTBL, D_PICT, D_PN, D_PNTEXT, D_FONTNAME, D_FLDINST };

struct GState {
  Dest dest = D_NORMAL;
  RunProps cp;
  int font = -1;
  int uc = 1;
  std::wstring link;  // inside \fldrslt of a HYPERLINK field
};

std::wstring HyperlinkTarget(const std::string& inst) {
  size_t k = inst.find("HYPERLINK");
  if (k == std::string::npos) return L"";
  size_t q = inst.find('"', k);
  if (q == std::string::npos) return L"";
  size_t e = inst.find('"', q + 1);
  return U16(inst.substr(q + 1, e == std::string::npos ? std::string::npos : e - q - 1));
}

struct RtfIn {
  Doc& doc;
  std::string src;
  size_t pos = 0;
  std::vector<GState> stack;
  GState st;
  // fonts
  std::map<int, std::wstring> fonts;
  std::map<int, int> fontCharset;
  int curFontDef = -1;
  std::string fontNameBytes;
  int deff = 0;
  // colors
  std::vector<int> colors;  // index 0 = auto
  int cr = 0, cg = 0, cb = 0;
  bool colorSet = false;
  // paragraph
  Para para;
  bool inTable = false;
  std::wstring text;
  RunProps textProps;
  // table
  bool tableOpen = false;
  Block table;
  TRow row;
  TCell cell;
  std::vector<int> cellx;
  std::vector<int> cellShade;
  int pendingShade = -1;
  // picture
  std::string pictHex;
  std::string pictType;
  int picwgoal = 0, pichgoal = 0, picw = 0, pich = 0, scx = 100, scy = 100;
  int ansiCp = 1252;
  int skipChars = 0;
  bool afterPntext = false;
  bool keepNext = false;
  bool done = false;
  std::string fldInst, lastFldInst;

  explicit RtfIn(Doc& d) : doc(d) {}

  int CodePageOf(int font) {
    auto it = fontCharset.find(font);
    int cs = it == fontCharset.end() ? 0 : it->second;
    switch (cs) {
      case 134: return 936;
      case 136: return 950;
      case 128: return 932;
      case 129: return 949;
      case 2: return CP_SYMBOL_FALLBACK;
      default: return ansiCp;
    }
  }
  static const int CP_SYMBOL_FALLBACK = 1252;

  void FlushText() {
    if (text.empty()) return;
    RunProps p = textProps;
    if (!para.runs.empty() && para.runs.back().image.empty() && !para.runs.back().pageBreak && para.runs.back().p == p)
      para.runs.back().text += text;
    else {
      Run r;
      r.text = text;
      r.p = p;
      para.runs.push_back(r);
    }
    text.clear();
  }
  void PutChar(wchar_t c) {
    if (st.dest != D_NORMAL) return;
    if (afterPntext) {
      afterPntext = false;
      if (c == L' ' && text.empty() && para.runs.empty()) return;  // RichEdit separator after list text
    }
    RunProps p = st.cp;
    p.link = st.link;
    p.font = st.font >= 0 && fonts.count(st.font) ? fonts[st.font] : (fonts.count(deff) ? fonts[deff] : L"");
    if (!text.empty() && !(p == textProps)) FlushText();
    textProps = p;
    text += c;
  }
  void FlushTable() {
    if (!tableOpen) return;
    if (!row.cells.empty()) { table.rows.push_back(row); row = TRow(); }
    if (!table.rows.empty()) doc.blocks.push_back(table);
    table = Block();
    table.table = true;
    tableOpen = false;
  }
  void EndPara(bool isCell) {
    FlushText();
    afterPntext = false;
    if (para.before % 20 == kTocTag && para.after % 20 >= 1 && para.after % 20 <= 10) {
      para.toc = para.after % 20;
      para.before -= kTocTag;
      para.after -= para.toc;
      para.heading = 0;
    } else if (keepNext && para.heading == 0) {
      int h = HeadingFromCode(para.after % 20);
      if (h) { para.heading = h; para.after -= para.after % 20; }
    }
    if (inTable || isCell) {
      if (!tableOpen) { tableOpen = true; table = Block(); table.table = true; }
      cell.paras.push_back(para);
      if (isCell) {
        size_t idx = row.cells.size();
        if (idx < cellx.size()) cell.width = cellx[idx] - (idx ? cellx[idx - 1] : 0);
        if (idx < cellShade.size() && cellShade[idx] >= 0) cell.shade = (COLORREF)cellShade[idx];
        row.cells.push_back(cell);
        cell = TCell();
      }
    } else {
      FlushTable();
      Block b;
      b.para = para;
      doc.blocks.push_back(b);
    }
    Para np;
    np.align = para.align; np.indent = para.indent; np.first = para.first; np.before = para.before; np.after = para.after;
    np.line = para.line; np.list = para.list;
    if (para.heading && keepNext) np.after = para.after + HeadingCode(para.heading);
    if (para.toc) { np.before = para.before + kTocTag; np.after = para.after + para.toc; }
    para = np;
  }
  void EndPict() {
    bytes data;
    data.reserve(pictHex.size() / 2);
    int hi = -1;
    for (char c : pictHex) {
      int v = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
      if (v < 0) continue;
      if (hi < 0) hi = v; else { data.push_back((uint8_t)(hi * 16 + v)); hi = -1; }
    }
    Run r;
    if (pictType == "pngblip" || pictType == "jpegblip") {
      r.image = data;
      r.imageExt = pictType == "pngblip" ? "png" : "jpeg";
    } else if (pictType == "emfblip" || pictType == "wmetafile") {
      HENHMETAFILE emf = pictType == "emfblip" ? SetEnhMetaFileBits((UINT)data.size(), data.data())
                                               : SetWinMetaFileBits((UINT)data.size(), data.data(), nullptr, nullptr);
      if (emf) {
        GdiplusStartupOnce();
        int w = picwgoal > 0 ? picwgoal / 15 : 200, h = pichgoal > 0 ? pichgoal / 15 : 150;
        w = std::max(1, w * 2); h = std::max(1, h * 2);
        Gdiplus::Bitmap bmp(w, h, PixelFormat32bppARGB);
        {
          Gdiplus::Graphics g(&bmp);
          g.Clear(Gdiplus::Color(255, 255, 255, 255));
          Gdiplus::Metafile mf(emf, FALSE);
          g.DrawImage(&mf, 0, 0, w, h);
        }
        EncodeImage(&bmp, L"image/png", r.image);
        r.imageExt = "png";
        DeleteEnhMetaFile(emf);
      }
    } else if (pictType == "dibitmap" || pictType == "wbitmap") {
      return;
    }
    if (r.image.empty()) return;
    int pw = 0, ph = 0;
    if (!PngSize(r.image, pw, ph)) { auto b = LoadImageBytes(r.image); if (b) { pw = b->GetWidth(); ph = b->GetHeight(); } }
    r.imgW = picwgoal > 0 ? picwgoal : pw * 15;
    r.imgH = pichgoal > 0 ? pichgoal : ph * 15;
    r.imgW = r.imgW * scx / 100;
    r.imgH = r.imgH * scy / 100;
    FlushText();
    para.runs.push_back(std::move(r));
  }

  void Control(const std::string& w, bool hasP, int p) {
    // destinations
    if (w == "fonttbl") { st.dest = D_FONTTBL; return; }
    if (w == "colortbl") { st.dest = D_COLORTBL; colors.clear(); colors.push_back(-1); colorSet = false; return; }
    if (w == "stylesheet" || w == "info" || w == "header" || w == "footer" || w == "headerl" || w == "headerr" || w == "footerl" ||
        w == "footerr" || w == "footnote" || w == "objdata" || w == "nonshppict" || w == "xmlnstbl" ||
        w == "listtable" || w == "listoverridetable" || w == "generator" || w == "themedata" || w == "colorschememapping" ||
        w == "datastore" || w == "latentstyles" || w == "rsidtbl" || w == "mmathPr" || w == "pgdsctbl" || w == "bkmkstart" || w == "bkmkend") {
      st.dest = D_SKIP; return;
    }
    if (w == "fldinst") { st.dest = D_FLDINST; fldInst.clear(); return; }
    if (st.dest == D_FLDINST) return;
    if (w == "fldrslt") { st.link = HyperlinkTarget(lastFldInst); return; }
    if (w == "pict") { st.dest = D_PICT; pictHex.clear(); pictType.clear(); picwgoal = pichgoal = picw = pich = 0; scx = scy = 100; return; }
    if (w == "pntext") { st.dest = D_PNTEXT; return; }
    if (w == "pn") { st.dest = D_PN; return; }
    if (st.dest == D_SKIP || st.dest == D_PNTEXT) return;
    if (st.dest == D_PICT) {
      if (w == "pngblip" || w == "jpegblip" || w == "emfblip" || w == "wmetafile" || w == "dibitmap" || w == "wbitmap") pictType = w;
      else if (w == "picwgoal") picwgoal = p;
      else if (w == "pichgoal") pichgoal = p;
      else if (w == "picw") picw = p;
      else if (w == "pich") pich = p;
      else if (w == "picscalex") scx = p > 0 ? p : 100;
      else if (w == "picscaley") scy = p > 0 ? p : 100;
      else if (w == "bin") { /* binary data not supported */ }
      return;
    }
    if (st.dest == D_PN) {
      if (w == "pnlvlblt") para.list = 1;
      else if (w == "pnlvlbody" || w == "pndec" || w == "pnlcltr" || w == "pnucltr" || w == "pnlcrm" || w == "pnucrm") { if (para.list != 1 || w == "pnlvlbody") para.list = 2; }
      else if (w == "pnlvl" && hasP) { para.list = 2; para.listLevel = std::max(0, p - 1); }
      return;
    }
    if (st.dest == D_FONTTBL) {
      if (w == "f") { curFontDef = p; fontNameBytes.clear(); }
      else if (w == "fcharset") fontCharset[curFontDef] = p;
      return;
    }
    if (st.dest == D_COLORTBL) {
      if (w == "red") { cr = p; colorSet = true; }
      else if (w == "green") { cg = p; colorSet = true; }
      else if (w == "blue") { cb = p; colorSet = true; }
      return;
    }
    // document-level
    if (w == "ansicpg") { ansiCp = p; return; }
    if (w == "deff") { deff = p; return; }
    if (w == "paperw") { doc.pageW = p; return; }
    if (w == "paperh") { doc.pageH = p; return; }
    if (w == "margl") { doc.marL = p; return; }
    if (w == "margr") { doc.marR = p; return; }
    if (w == "margt") { doc.marT = p; return; }
    if (w == "margb") { doc.marB = p; return; }
    if (w == "uc") { st.uc = p; return; }
    if (w == "u") {
      PutChar((wchar_t)(p < 0 ? p + 65536 : p));
      skipChars = st.uc;
      return;
    }
    // character formatting
    bool on = !hasP || p != 0;
    if (w == "plain") { st.cp = RunProps(); st.font = -1; return; }
    if (w == "b") { st.cp.b = on; return; }
    if (w == "i") { st.cp.i = on; return; }
    if (w == "ul" || w == "uld" || w == "uldb" || w == "ulw" || w == "uldash" || w == "ulwave" || w == "ulth") { st.cp.u = on; return; }
    if (w == "ulnone") { st.cp.u = false; return; }
    if (w == "strike" || w == "striked") { st.cp.strike = on; return; }
    if (w == "revised") { if (on) st.cp.rev = 1; else if (st.cp.rev == 1) st.cp.rev = 0; return; }
    if (w == "deleted") { if (on) st.cp.rev = 2; else if (st.cp.rev == 2) st.cp.rev = 0; return; }
    if (w == "animtext") { st.cp.revIdx = hasP ? p : 0; return; }
    if (w == "super") { st.cp.sup = true; st.cp.sub = false; return; }
    if (w == "sub") { st.cp.sub = true; st.cp.sup = false; return; }
    if (w == "nosupersub") { st.cp.sup = st.cp.sub = false; return; }
    if (w == "fs") { st.cp.halfPt = p; return; }
    if (w == "f") { st.font = p; return; }
    if (w == "cf") { st.cp.color = (p > 0 && p < (int)colors.size()) ? colors[p] : -1; return; }
    if (w == "highlight" || w == "cb" || w == "chcbpat") { st.cp.highlight = (p > 0 && p < (int)colors.size()) ? colors[p] : -1; return; }
    // paragraph formatting
    if (w == "pard") {
      Para np;
      np.runs.swap(para.runs);
      para = np;
      inTable = false;
      keepNext = false;
      return;
    }
    if (w == "keepn") { keepNext = true; return; }
    if (w == "ql") { para.align = 0; return; }
    if (w == "qc") { para.align = 1; return; }
    if (w == "qr") { para.align = 2; return; }
    if (w == "qj" || w == "qd") { para.align = 3; return; }
    if (w == "li") { para.indent = p; return; }
    if (w == "fi") { para.first = p; return; }
    if (w == "sb") { para.before = p; return; }
    if (w == "sa") { para.after = p; return; }
    if (w == "sl") { para.line = p > 0 ? p : 240; return; }
    if (w == "outlinelevel") { para.heading = p + 1; return; }
    if (w == "intbl") { inTable = true; return; }
    if (w == "par") { EndPara(false); return; }
    if (w == "cell") { EndPara(true); return; }
    if (w == "row") {
      FlushText();
      if (!para.runs.empty()) EndPara(true);
      if (!row.cells.empty()) { table.rows.push_back(row); row = TRow(); }
      return;
    }
    if (w == "trowd") { cellx.clear(); cellShade.clear(); pendingShade = -1; return; }
    if (w == "clcbpat") { pendingShade = (p > 0 && p < (int)colors.size()) ? colors[p] : -1; return; }
    if (w == "cellx") { cellx.push_back(p); cellShade.push_back(pendingShade); pendingShade = -1; return; }
    if (w == "tab") { PutChar(L'\t'); return; }
    if (w == "line") { PutChar(L'\v'); return; }
    if (w == "page") {
      FlushText();
      Run r;
      r.pageBreak = true;
      para.runs.push_back(r);
      return;
    }
    if (w == "lquote") { PutChar(0x2018); return; }
    if (w == "rquote") { PutChar(0x2019); return; }
    if (w == "ldblquote") { PutChar(0x201C); return; }
    if (w == "rdblquote") { PutChar(0x201D); return; }
    if (w == "emdash") { PutChar(0x2014); return; }
    if (w == "endash") { PutChar(0x2013); return; }
    if (w == "bullet") { PutChar(0x2022); return; }
  }

  void Parse() {
    std::string pendingBytes;
    auto flushBytes = [&]() {
      if (pendingBytes.empty()) return;
      int cp = CodePageOf(st.font >= 0 ? st.font : deff);
      int n = MultiByteToWideChar(cp, 0, pendingBytes.data(), (int)pendingBytes.size(), nullptr, 0);
      std::wstring w(n, 0);
      MultiByteToWideChar(cp, 0, pendingBytes.data(), (int)pendingBytes.size(), &w[0], n);
      for (wchar_t c : w) PutChar(c);
      pendingBytes.clear();
    };
    bool starNext = false;
    while (pos < src.size()) {
      char c = src.at(pos);
      if (c == '{') {
        flushBytes();
        stack.push_back(st);
        pos++;
        continue;
      }
      if (c == '}') {
        flushBytes();
        if (st.dest == D_PICT) EndPict();
        if (st.dest == D_PNTEXT) afterPntext = true;
        if (st.dest == D_FLDINST) lastFldInst = fldInst;
        pos++;
        if (stack.empty()) break;
        st = stack.back();
        stack.pop_back();
        if (stack.empty()) break;  // end of the root group
        continue;
      }
      if (c == '\\') {
        pos++;
        if (pos >= src.size()) break;
        char d = src.at(pos);
        if (isalpha((unsigned char)d)) {
          size_t s = pos;
          while (pos < src.size() && isalpha((unsigned char)src[pos])) pos++;
          std::string word = src.substr(s, pos - s);
          bool hasP = false;
          int param = 0;
          bool neg = false;
          if (pos < src.size() && src[pos] == '-') { neg = true; pos++; }
          if (pos < src.size() && isdigit((unsigned char)src[pos])) {
            hasP = true;
            long v = 0;
            while (pos < src.size() && isdigit((unsigned char)src[pos])) { v = v * 10 + (src[pos] - '0'); pos++; if (v > 100000000) v = 100000000; }
            param = neg ? -(int)v : (int)v;
          }
          if (pos < src.size() && src[pos] == ' ') pos++;
          if (word != "u" || skipChars == 0) flushBytes();
          if (starNext) {
            starNext = false;
            if (word != "pn" && word != "shppict" && word != "outlinelevel" && word != "fldinst") { st.dest = D_SKIP; continue; }
          }
          if (word == "bin" && hasP) { pos += param; continue; }
          if (skipChars > 0 && word != "u") { skipChars = 0; }
          Control(word, hasP, param);
          continue;
        }
        pos++;
        if (d == '*') { starNext = true; continue; }
        if (d == '\'') {
          if (pos + 2 > src.size()) break;
          int v = (int)strtol(src.substr(pos, 2).c_str(), nullptr, 16);
          pos += 2;
          if (skipChars > 0) { skipChars--; continue; }
          if (st.dest == D_FONTTBL) { fontNameBytes += (char)v; continue; }
          if (st.dest != D_NORMAL) continue;
          pendingBytes += (char)v;
          continue;
        }
        flushBytes();
        if (skipChars > 0) { skipChars--; continue; }
        if (st.dest == D_FLDINST) { fldInst += d; continue; }
        if (d == '\\' || d == '{' || d == '}') { if (st.dest == D_FONTTBL) fontNameBytes += d; else PutChar((wchar_t)d); }
        else if (d == '~') PutChar(0x00A0);
        else if (d == '_') PutChar(0x2011);
        else if (d == '\r' || d == '\n') { if (st.dest == D_NORMAL) EndPara(false); }
        continue;
      }
      if (c == '\r' || c == '\n') { pos++; continue; }
      pos++;
      if (skipChars > 0) { skipChars--; continue; }
      if (st.dest == D_PICT) { pictHex += c; continue; }
      if (st.dest == D_FLDINST) { fldInst += c; continue; }
      if (st.dest == D_FONTTBL) {
        if (c == ';') {
          int cp = 1252;
          int cs = fontCharset.count(curFontDef) ? fontCharset[curFontDef] : 0;
          if (cs == 134) cp = 936; else if (cs == 136) cp = 950; else if (cs == 128) cp = 932; else if (cs == 129) cp = 949;
          int n = MultiByteToWideChar(cp, 0, fontNameBytes.data(), (int)fontNameBytes.size(), nullptr, 0);
          std::wstring wname(n, 0);
          MultiByteToWideChar(cp, 0, fontNameBytes.data(), (int)fontNameBytes.size(), &wname[0], n);
          fonts[curFontDef] = Trim(wname);
          fontNameBytes.clear();
        } else fontNameBytes += c;
        continue;
      }
      if (st.dest == D_COLORTBL) {
        if (c == ';') {
          if (colorSet) colors.push_back((int)RGB(cr, cg, cb));
          else if (colors.size() > 1 || colors.empty()) colors.push_back(-1);
          cr = cg = cb = 0;
          colorSet = false;
        }
        continue;
      }
      if (st.dest != D_NORMAL) continue;
      if ((unsigned char)c >= 0x80) pendingBytes += c;
      else { flushBytes(); PutChar((wchar_t)(unsigned char)c); }
    }
    flushBytes();
    FlushText();
    if (!para.runs.empty()) EndPara(false);
    FlushTable();
  }
};

}  // namespace

std::string DocToRtf(const Doc& doc) {
  RtfOut o(doc);
  return o.Build();
}

std::string ParasToRtf(const Doc& doc, const std::vector<Para>& ps, int pageNo, int pageCount, int halfPtOverride) {
  Doc d;
  d.defFont = doc.defFont;
  d.defHalfPt = halfPtOverride > 0 ? halfPtOverride : doc.defHalfPt;
  d.pageW = doc.pageW; d.pageH = doc.pageH; d.marL = doc.marL; d.marR = doc.marR; d.marT = doc.marT; d.marB = doc.marB;
  for (auto& p : ps) { Block b; b.para = p; d.blocks.push_back(b); }
  if (d.blocks.empty()) d.blocks.emplace_back();
  RtfOut o(d);
  o.pageNo = pageNo;
  o.pageCount = pageCount;
  return o.Build();
}

std::string RunsToRtf(const Doc& doc, const Para& p) {
  Doc d;
  d.defFont = doc.defFont;
  d.defHalfPt = doc.defHalfPt;
  d.pageW = doc.pageW; d.marL = doc.marL; d.marR = doc.marR;
  Block b;
  b.para = p;
  d.blocks.push_back(b);
  RtfOut o(d);
  std::string full = o.Build();
  // Build() = header + "\pard...props " + runs + "}": keep the header and the runs only.
  size_t k = full.find("\\pard");
  if (k == std::string::npos) return full;
  size_t sp = full.find(' ', k);  // paragraph properties end with one space (ParaProps)
  if (sp == std::string::npos) return full;
  return full.substr(0, k) + full.substr(sp + 1);
}

// Removes the revision control words (\revised, \deleted, \animtext) from RichEdit RTF and,
// when rev != 0, applies one revision state to all of the text.
std::string RtfSetRevision(const std::string& rtf, int rev, int revIdx) {
  std::string out;
  out.reserve(rtf.size() + 32);
  size_t i = 0, bodyAt = std::string::npos;
  int depth = 0;
  while (i < rtf.size()) {
    char c = rtf[i];
    if (c == '{') { depth++; out += c; i++; continue; }
    if (c == '}') { depth--; out += c; i++; continue; }
    if (c != '\\') { out += c; i++; continue; }
    if (i + 1 < rtf.size() && !isalpha((unsigned char)rtf[i + 1])) {
      out.append(rtf, i, rtf[i + 1] == '\'' ? 4 : 2);
      i += rtf[i + 1] == '\'' ? 4 : 2;
      continue;
    }
    size_t s = i + 1, e = s;
    while (e < rtf.size() && isalpha((unsigned char)rtf[e])) e++;
    std::string word = rtf.substr(s, e - s);
    size_t p = e;
    if (p < rtf.size() && rtf[p] == '-') p++;
    while (p < rtf.size() && isdigit((unsigned char)rtf[p])) p++;
    size_t after = p < rtf.size() && rtf[p] == ' ' ? p + 1 : p;
    if (depth == 1 && bodyAt == std::string::npos && (word == "pard" || word == "trowd")) bodyAt = out.size();
    if (word == "revised" || word == "deleted" || word == "animtext") { i = after; continue; }
    out.append(rtf, i, after - i);
    i = after;
  }
  // Explicit states: text streamed into a selection otherwise inherits the replaced text's state.
  if (bodyAt != std::string::npos)
    out.insert(bodyAt, rev == 2 ? FmtA("\\revised0\\deleted\\animtext%d ", revIdx & 255)
                       : rev == 1 ? FmtA("\\deleted0\\revised\\animtext%d ", revIdx & 255)
                                  : std::string("\\revised0\\deleted0\\animtext0 "));
  return out;
}

namespace {
// End of the group starting at s[i] == '{' (index of its closing brace).
size_t GroupEnd(const std::string& s, size_t i) {
  int depth = 0;
  for (size_t k = i; k < s.size(); k++) {
    char c = s[k];
    if (c == '\\') { k++; continue; }
    if (c == '{') depth++;
    else if (c == '}' && --depth == 0) return k;
  }
  return s.size() - 1;
}
std::string HfRtf(const std::vector<Para>& ps) {
  std::string o;
  for (size_t i = 0; i < ps.size(); i++) {
    static const char* al[] = {"\\ql", "\\qc", "\\qr", "\\qj"};
    o += std::string("\\pard\\plain") + al[ps[i].align & 3] + " ";
    for (auto& r : ps[i].runs) {
      if (r.p.link == L"qcsd:PAGE" || r.p.link == L"qcsd:NUMPAGES")
        o += std::string("{\\field{\\*\\fldinst ") + (r.p.link == L"qcsd:PAGE" ? "PAGE" : "NUMPAGES") + "}{\\fldrslt " + WideToRtfText(r.text) + "}}";
      else if (r.image.empty() && !r.pageBreak) o += WideToRtfText(r.text);
    }
    if (i + 1 < ps.size()) o += "\\par ";
  }
  return o;
}
// Colour-table index of c (1-based, as used by \cfN), or -1.
int ColorIndex(const std::string& rtf, COLORREF c) {
  size_t t = rtf.find("{\\colortbl");
  if (t == std::string::npos) return -1;
  size_t e = GroupEnd(rtf, t);
  std::string tbl = rtf.substr(t, e - t);
  int idx = 0, r = -1, g = -1, b = -1;
  for (size_t k = 10; k < tbl.size(); k++) {
    if (tbl[k] == ';') {
      if (r == GetRValue(c) && g == GetGValue(c) && b == GetBValue(c) && idx > 0) return idx;
      idx++;
      r = g = b = -1;
    } else if (tbl.compare(k, 4, "\\red") == 0) r = atoi(tbl.c_str() + k + 4);
    else if (tbl.compare(k, 6, "\\green") == 0) g = atoi(tbl.c_str() + k + 6);
    else if (tbl.compare(k, 5, "\\blue") == 0) b = atoi(tbl.c_str() + k + 5);
  }
  return -1;
}
// Replaces every exact control word "\<word>" (not followed by a digit) by repl.
void ReplaceCtl(std::string& s, const std::string& word, const std::string& repl) {
  size_t k = 0;
  while ((k = s.find(word, k)) != std::string::npos) {
    size_t e = k + word.size();
    bool wordEndsAlpha = isalpha((unsigned char)word.back());
    if (e < s.size() && (isdigit((unsigned char)s[e]) || (wordEndsAlpha && isalpha((unsigned char)s[e])))) { k = e; continue; }
    s.replace(k, word.size(), repl);
    k += repl.size();
  }
}
}  // namespace

std::string RtfForExport(const std::string& rtf, const Doc& s) {
  std::string out;
  out.reserve(rtf.size());
  size_t i = 0;
  while (i < rtf.size()) {
    size_t f = rtf.find("{\\field", i);
    if (f == std::string::npos) { out.append(rtf, i, std::string::npos); break; }
    out.append(rtf, i, f - i);
    size_t fe = GroupEnd(rtf, f);
    std::string grp = rtf.substr(f, fe - f + 1);
    size_t h = grp.find("HYPERLINK \"qcsd:");
    size_t rs = grp.find("{\\fldrslt");
    if (h == std::string::npos || rs == std::string::npos) { out += grp; i = fe + 1; continue; }
    size_t q = grp.find('"', h + 11);
    std::wstring target = U16(grp.substr(h + 11, q == std::string::npos ? 0 : q - h - 11));
    size_t re = GroupEnd(grp, rs);
    std::string content = grp.substr(rs + 9, re - rs - 9);  // after "{\fldrslt"
    int fn = QcsdLinkId(target, L"fn");
    if (fn >= 0) {
      const Note* n = s.FindNote(fn);
      std::wstring txt = n ? ParasText(n->paras) : L"";
      std::string body;
      for (wchar_t c : txt) body += c == L'\n' ? std::string("\\par ") : WideToRtfText(std::wstring(1, c));
      out += "{\\super\\chftn{\\footnote\\pard\\plain\\fs20{\\super\\chftn} " + body + "}}";
    } else if (target == L"qcsd:PAGE" || target == L"qcsd:NUMPAGES") {
      out += std::string("{\\field{\\*\\fldinst ") + (target == L"qcsd:PAGE" ? "PAGE" : "NUMPAGES") + "}{\\fldrslt" + content + "}}";
    } else {
      ReplaceCtl(content, "\\ul", "");  // RichEdit underlines link results in its output
      out += "{" + content + "}";
    }
    i = fe + 1;
  }
  // RichEdit display colours of links / comments back to automatic
  int ac = ColorIndex(out, (COLORREF)kLinkAutoColor), cs = ColorIndex(out, (COLORREF)kCommentShade), fs = ColorIndex(out, (COLORREF)kFieldShade);
  if (ac > 0) ReplaceCtl(out, FmtA("\\cf%d", ac), "\\cf0");
  if (cs > 0) ReplaceCtl(out, FmtA("\\highlight%d", cs), "\\highlight0");
  if (fs > 0) ReplaceCtl(out, FmtA("\\highlight%d", fs), "\\highlight0");
  // headers / footers in front of the first paragraph
  std::string hf;
  if (out.find("\\chftn") != std::string::npos) hf += "\\ftnbj\\fet0 ";  // footnotes (not endnotes) at the page bottom
  if (s.titlePg) hf += "\\titlepg ";
  if (!s.header[HF_DEFAULT].empty()) hf += "{\\header " + HfRtf(s.header[HF_DEFAULT]) + "}";
  if (!s.footer[HF_DEFAULT].empty()) hf += "{\\footer " + HfRtf(s.footer[HF_DEFAULT]) + "}";
  if (s.titlePg) hf += "{\\headerf " + HfRtf(s.header[HF_FIRST]) + "}{\\footerf " + HfRtf(s.footer[HF_FIRST]) + "}";
  if (s.cols > 1) hf += FmtA("\\cols%d\\colsx%d ", s.cols, s.colSpace);
  if (!hf.empty()) {
    size_t p = out.find("\\pard");
    if (p != std::string::npos) out.insert(p, hf);
  }
  return out;
}

std::wstring StripLinkInstructions(const std::wstring& s) {
  std::wstring r;
  r.reserve(s.size());
  size_t i = 0;
  while (i < s.size()) {
    size_t k = s.find(L"HYPERLINK \"", i);
    if (k == std::wstring::npos) { r.append(s, i, std::wstring::npos); break; }
    size_t e = s.find(L'"', k + 11);
    r.append(s, i, k - i);
    i = e == std::wstring::npos ? s.size() : e + 1;
  }
  return r;
}

bool RtfToDoc(const std::string& rtf, Doc& doc) {
  doc = Doc();
  if (rtf.compare(0, 5, "{\\rtf") != 0) return false;
  RtfIn in(doc);
  in.src = rtf;
  in.colors.push_back(-1);
  in.Parse();
  if (in.fonts.count(in.deff)) doc.defFont = in.fonts[in.deff];
  // RichEdit always keeps a final empty paragraph; do not let it accumulate across saves.
  if (doc.blocks.size() > 1 && !doc.blocks.back().table && doc.blocks.back().para.runs.empty() && doc.blocks.back().para.list == 0)
    doc.blocks.pop_back();
  // Normalise font names back to their localised form where useful and fill the default size.
  for (auto& b : doc.blocks) {
    auto fix = [&](Para& p) {
      for (auto& r : p.runs) {
        if (r.p.halfPt == 0) r.p.halfPt = 24;
        if (r.p.font == doc.defFont) r.p.font.clear();
        if (!r.p.link.empty() && r.p.color == kLinkAutoColor) r.p.color = -1;
        if (QcsdLinkId(r.p.link, L"cm") >= 0 && r.p.highlight == kCommentShade) r.p.highlight = -1;
        if ((r.p.link == L"qcsd:PAGE" || r.p.link == L"qcsd:NUMPAGES") && r.p.highlight == kFieldShade) r.p.highlight = -1;
        if (r.p.rev == 1) r.p.color = -1;  // RichEdit paints insertions in the author colour
        if (!r.p.link.empty() && r.p.link.compare(0, 5, L"qcsd:") != 0) r.p.link.clear();  // foreign hyperlinks: text only
      }
    };
    if (!b.table) fix(b.para);
    else for (auto& r : b.rows) for (auto& c : r.cells) for (auto& p : c.paras) fix(p);
  }
  return true;
}

}  // namespace qcsd
