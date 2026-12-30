// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// WordprocessingML (.docx) import/export.
#include "docmodel.h"
#include "../common/zip.h"
#include "../common/xml.h"
#include "../common/gfx.h"
#include <map>
#include <functional>
#include <algorithm>
#include <cstdint>

namespace qcsd {

namespace {

const char* kHighlightNames[][2] = {
    {"yellow", "FFFF00"}, {"green", "00FF00"}, {"cyan", "00FFFF"}, {"magenta", "FF00FF"}, {"blue", "0000FF"},
    {"red", "FF0000"}, {"darkBlue", "000080"}, {"darkCyan", "008080"}, {"darkGreen", "008000"},
    {"darkMagenta", "800080"}, {"darkRed", "800000"}, {"darkYellow", "808000"}, {"darkGray", "808080"},
    {"lightGray", "C0C0C0"}, {"black", "000000"}, {"white", "FFFFFF"}};

bool HasCjk(const std::wstring& s) {
  for (wchar_t c : s) if ((c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF00 && c <= 0xFFEF)) return true;
  return false;
}

struct FontPick { std::wstring ascii, ea; };

void ApplyRPr(const XmlNode* r, RunProps& p, FontPick& f) {
  if (!r) return;
  if (auto n = r->child("b")) p.b = OnOff(n);
  if (auto n = r->child("i")) p.i = OnOff(n);
  if (auto n = r->child("u")) p.u = OnOff(n);
  if (auto n = r->child("strike")) p.strike = OnOff(n);
  if (auto n = r->child("dstrike")) p.strike = p.strike || OnOff(n);
  if (auto n = r->child("vertAlign")) {
    std::string v = n->attr("val");
    p.sup = v == "superscript";
    p.sub = v == "subscript";
  }
  if (auto n = r->child("sz")) { int v = n->attrInt("val"); if (v > 0) p.halfPt = v; }
  if (auto n = r->child("color")) {
    COLORREF c;
    std::string v = n->attr("val");
    if (v == "auto") p.color = -1;
    else if (ParseHex(v, c)) p.color = (int)c;
  }
  if (auto n = r->child("highlight")) {
    std::string v = n->attr("val");
    p.highlight = -1;
    for (auto& h : kHighlightNames) { COLORREF c; if (v == h[0] && ParseHex(h[1], c)) p.highlight = (int)c; }
  }
  if (auto n = r->child("shd")) {
    COLORREF c;
    std::string v = n->attr("fill");
    if (v != "auto" && ParseHex(v, c) && c != RGB(255, 255, 255)) p.highlight = (int)c;
  }
  if (auto n = r->child("rFonts")) {
    std::string a = n->attr("ascii");
    if (a.empty()) a = n->attr("hAnsi");
    if (!a.empty()) f.ascii = U16(a);
    std::string e = n->attr("eastAsia");
    if (!e.empty()) f.ea = U16(e);
  }
}

void ApplyPPr(const XmlNode* pp, Para& p) {
  if (!pp) return;
  if (auto n = pp->child("jc")) {
    std::string v = n->attr("val");
    p.align = (v == "center") ? 1 : (v == "right" || v == "end") ? 2 : (v == "both" || v == "distribute") ? 3 : 0;
  }
  if (auto n = pp->child("ind")) {
    if (n->hasAttr("left")) p.indent = n->attrInt("left");
    if (n->hasAttr("start")) p.indent = n->attrInt("start");
    if (n->hasAttr("firstLine")) p.first = n->attrInt("firstLine");
    if (n->hasAttr("hanging")) p.first = -n->attrInt("hanging");
  }
  if (auto n = pp->child("spacing")) {
    if (n->hasAttr("before")) p.before = n->attrInt("before");
    if (n->hasAttr("after")) p.after = n->attrInt("after");
    if (n->hasAttr("line")) {
      std::string rule = n->attr("lineRule", "auto");
      if (rule == "auto") p.line = n->attrInt("line", 240);
    }
  }
  if (auto n = pp->child("outlineLvl")) {
    int l = n->attrInt("val", 9);
    if (l >= 0 && l < 6) p.heading = l + 1;
    else if (l >= 9) p.heading = 0;  // explicit body level overrides an inherited heading
  }
}

// "toc 1" .. "toc 9" / "TOC Heading" style names (built-in names).
int TocLevelOfName(const std::string& nameLower) {
  if (nameLower == "toc heading") return 10;
  if (nameLower.size() == 5 && nameLower.compare(0, 4, "toc ") == 0 && nameLower[4] >= '1' && nameLower[4] <= '9') return nameLower[4] - '0';
  return 0;
}

// Field instruction keyword ("PAGE", "NUMPAGES", "TOC" ...), upper case.
std::string FieldKeyword(const std::string& instr) {
  size_t a = instr.find_first_not_of(" \t");
  if (a == std::string::npos) return "";
  size_t b = instr.find_first_of(" \t\\", a);
  std::string k = instr.substr(a, b == std::string::npos ? std::string::npos : b - a);
  for (auto& c : k) c = (char)toupper((unsigned char)c);
  return k;
}

struct Reader {
  ZipReader zip;
  XmlNode styles, numbering, docXml;
  std::map<std::string, const XmlNode*> styleById;
  std::map<std::string, std::string> rels;  // rId -> part path
  std::map<int, int> numFmt;                // numId -> 1 bullet / 2 numbered (level 0)
  std::map<std::pair<int, int>, int> numFmtLvl;
  Doc* doc = nullptr;
  std::string docDir;
  // complex field state (fldChar begin/separate/end may span runs and paragraphs)
  struct Fld { std::string instr; bool sep = false; };
  std::vector<Fld> fields;
  std::vector<int> openComments;          // commentRangeStart ids not yet ended
  std::map<int, bool> commentHasRange;    // comment id -> some text was tagged
  int curRev = 0, curRevIdx = 0;          // inside w:ins / w:del
  bool inNote = false;                    // parsing footnotes/comments (skip footnoteRef / annotationRef)

  int RevIndex(const XmlNode& n) {
    std::wstring a = U16(n.attr("author")), dt = U16(n.attr("date"));
    if (doc->revs.empty()) doc->revs.push_back(RevInfo());
    for (size_t i = 1; i < doc->revs.size(); i++)
      if (doc->revs[i].author == a && doc->revs[i].date == dt) return (int)i;
    if (doc->revs.size() >= 250) {  // RichEdit keeps the index in one byte: reuse the author's latest entry
      for (size_t i = doc->revs.size(); i-- > 1;) if (doc->revs[i].author == a) return (int)i;
      return 0;
    }
    doc->revs.push_back({a, dt});
    return (int)doc->revs.size() - 1;
  }
  // Link applied to text runs at this point (active field or comment range).
  std::wstring ActiveLink() {
    for (size_t i = fields.size(); i-- > 0;) {
      if (!fields[i].sep) return L"\x1";  // inside the instruction part: drop text
      std::string k = FieldKeyword(fields[i].instr);
      if (k == "PAGE" || k == "NUMPAGES") return L"qcsd:" + U16(k);
    }
    if (!openComments.empty()) return QcsdLinkCm(openComments.back());
    return L"";
  }
  void LoadRels(const std::string& part) {
    rels.clear();
    size_t sl = part.rfind('/');
    std::string dir = sl == std::string::npos ? "" : part.substr(0, sl);
    std::string rp = dir + "/_rels/" + part.substr(sl + 1) + ".rels";
    XmlNode x;
    if (ParseXml(zip.ReadText(rp), x))
      for (auto r : x.all("Relationship")) {
        if (r->attr("TargetMode") == "External") continue;
        rels[r->attr("Id")] = ResolvePart(dir, r->attr("Target"));
      }
  }

  void StyleChain(const std::string& id, std::vector<const XmlNode*>& chain, int depth = 0) {
    auto it = styleById.find(id);
    if (it == styleById.end() || depth > 10) return;
    std::string base = it->second->child("basedOn") ? it->second->child("basedOn")->attr("val") : "";
    if (!base.empty()) StyleChain(base, chain, depth + 1);
    chain.push_back(it->second);
  }
  int HeadingOf(const std::string& id) {
    auto it = styleById.find(id);
    if (it == styleById.end()) {
      std::string l = LowerA(id);
      if (l.rfind("heading", 0) == 0 && l.size() > 7 && isdigit((unsigned char)l[7])) return l[7] - '0';
      if (l == "title") return 10;
      return 0;
    }
    std::string nm = it->second->child("name") ? LowerA(it->second->child("name")->attr("val")) : "";
    if (nm.rfind("heading ", 0) == 0 && nm.size() > 8) return atoi(nm.c_str() + 8);
    if (nm == "title") return 10;
    return 0;
  }

  bool LoadImage(const std::string& rid, Run& run) {
    auto it = rels.find(rid);
    if (it == rels.end()) return false;
    bytes data;
    if (!zip.Read(it->second, data)) return false;
    std::string ext = SniffImageExt(data);
    if (ext != "png" && ext != "jpeg") {
      auto bmp = LoadImageBytes(data);
      if (!bmp) return false;
      bytes png;
      if (!EncodeImage(bmp.get(), L"image/png", png)) return false;
      data.swap(png);
      ext = "png";
    }
    run.image = std::move(data);
    run.imageExt = ext;
    return true;
  }

  void AddText(Para& para, const std::wstring& t, const RunProps& p0) {
    if (t.empty()) return;
    RunProps p = p0;
    std::wstring lk = ActiveLink();
    if (lk == L"\x1") return;
    if (!lk.empty() && p.link.empty()) p.link = lk;
    if (curRev) { p.rev = curRev; p.revIdx = curRevIdx; }
    if (!p.link.empty() && QcsdLinkId(p.link, L"cm") >= 0) commentHasRange[QcsdLinkId(p.link, L"cm")] = true;
    if (!para.runs.empty() && para.runs.back().image.empty() && !para.runs.back().pageBreak && para.runs.back().p == p)
      para.runs.back().text += t;
    else {
      Run r;
      r.text = t;
      r.p = p;
      para.runs.push_back(r);
    }
  }

  void RunContent(const XmlNode& r, Para& para, const RunProps& baseP, const FontPick& baseF) {
    RunProps p = baseP;
    FontPick f = baseF;
    const XmlNode* rpr = r.child("rPr");
    if (rpr) {
      if (auto rs = rpr->child("rStyle")) {
        std::vector<const XmlNode*> chain;
        StyleChain(rs->attr("val"), chain);
        for (auto s : chain) ApplyRPr(s->child("rPr"), p, f);
      }
      ApplyRPr(rpr, p, f);
    }
    std::wstring text;
    auto flushText = [&]() {
      if (text.empty()) return;
      RunProps rp = p;
      rp.font = (HasCjk(text) && !f.ea.empty()) ? f.ea : f.ascii;
      AddText(para, text, rp);
      text.clear();
    };
    for (auto& c : r.children) {
      if (c.is("t") || c.is("delText")) text += U16(c.text);
      else if (c.is("fldChar")) {
        flushText();
        std::string t = c.attr("fldCharType");
        if (t == "begin") fields.push_back(Fld());
        else if (t == "separate") { if (!fields.empty()) fields.back().sep = true; }
        else if (t == "end") { if (!fields.empty()) fields.pop_back(); }
      } else if (c.is("instrText") || c.is("delInstrText")) {
        if (!fields.empty()) fields.back().instr += c.text;
      } else if (c.is("footnoteReference")) {
        flushText();
        Run fr;
        fr.p = p;
        fr.p.font = f.ascii;
        fr.p.sup = true;
        fr.p.sub = false;
        fr.p.link = QcsdLinkFn(c.attrInt("id"));
        if (curRev) { fr.p.rev = curRev; fr.p.revIdx = curRevIdx; }
        fr.text = L"1";
        para.runs.push_back(fr);
      } else if (c.is("commentReference")) {
        flushText();
        int id = c.attrInt("id");
        if (!commentHasRange[id]) {
          Run cr;
          cr.p = p;
          cr.p.font = f.ascii;
          cr.p.sup = cr.p.sub = false;
          cr.p.link = QcsdLinkCm(id);
          cr.text = std::wstring(1, kCommentMark);
          para.runs.push_back(cr);
          commentHasRange[id] = true;
        }
      } else if (c.is("footnoteRef") || c.is("annotationRef") || c.is("separator") || c.is("continuationSeparator")) {
        // automatic note number / separators are generated by the renderer
      }
      else if (c.is("tab") || c.is("ptab")) text += L'\t';
      else if (c.is("br") || c.is("cr")) {
        if (c.attr("type") == "page") {
          RunProps rp = p; rp.font = f.ascii;
          AddText(para, text, rp);
          text.clear();
          Run pb;
          pb.pageBreak = true;
          para.runs.push_back(pb);
        } else text += L'\v';
      } else if (c.is("noBreakHyphen")) text += L'-';
      else if (c.is("sym")) {
        unsigned ch = strtoul(c.attr("char").c_str(), nullptr, 16);
        if (ch >= 0xF000) ch -= 0xF000;
        if (ch) text += (wchar_t)ch;
      } else if (c.is("drawing") || c.is("pict") || c.is("object")) {
        std::vector<const XmlNode*> blips;
        c.descendants("blip", blips);
        std::string rid = blips.empty() ? "" : blips[0]->attr("embed");
        if (rid.empty()) {
          std::vector<const XmlNode*> vi;
          c.descendants("imagedata", vi);
          if (!vi.empty()) rid = vi[0]->attr("r:id");
        }
        Run img;
        if (!rid.empty() && LoadImage(rid, img)) {
          RunProps rp = p; rp.font = f.ascii;
          AddText(para, text, rp);
          text.clear();
          std::vector<const XmlNode*> ext;
          c.descendants("extent", ext);
          if (!ext.empty()) {
            img.imgW = (int)(ext[0]->attrNum("cx") / 635);
            img.imgH = (int)(ext[0]->attrNum("cy") / 635);
          }
          if (img.imgW <= 0 || img.imgH <= 0) {
            int w, h;
            if (PngSize(img.image, w, h)) { img.imgW = w * 15; img.imgH = h * 15; }
            else { img.imgW = 2880; img.imgH = 2160; }
          }
          para.runs.push_back(std::move(img));
        }
        // Text boxes: append their text inline so it is not lost.
        std::vector<const XmlNode*> tbx;
        c.descendants("txbxContent", tbx);
        if (!tbx.empty()) {
          std::vector<const XmlNode*> ts;
          tbx[0]->descendants("t", ts);
          for (auto t : ts) text += U16(t->text);
          break;  // VML fallback inside mc:AlternateContent would duplicate it
        }
      } else if (c.is("AlternateContent")) {
        // prefer mc:Choice; process its children as run content
        const XmlNode* ch = c.child("Choice");
        if (!ch) ch = c.child("Fallback");
        if (ch) {
          XmlNode tmp;
          tmp.children = ch->children;
          RunProps rp = p; rp.font = f.ascii;
          AddText(para, text, rp);
          text.clear();
          RunContent(tmp, para, baseP, baseF);
        }
      }
    }
    flushText();
  }

  void Inline(const XmlNode& n, Para& para, const RunProps& baseP, const FontPick& baseF) {
    for (auto& c : n.children) {
      if (c.is("r")) RunContent(c, para, baseP, baseF);
      else if (c.is("ins") || c.is("del") || c.is("moveTo") || c.is("moveFrom")) {
        int sr = curRev, si = curRevIdx;
        curRev = (c.is("ins") || c.is("moveTo")) ? 1 : 2;
        curRevIdx = RevIndex(c);
        Inline(c, para, baseP, baseF);
        curRev = sr; curRevIdx = si;
      } else if (c.is("fldSimple")) {
        Fld fl;
        fl.instr = c.attr("instr");
        fl.sep = true;
        fields.push_back(fl);
        Inline(c, para, baseP, baseF);
        fields.pop_back();
      } else if (c.is("commentRangeStart")) openComments.push_back(c.attrInt("id"));
      else if (c.is("commentRangeEnd")) {
        int id = c.attrInt("id");
        for (size_t i = openComments.size(); i-- > 0;) if (openComments[i] == id) { openComments.erase(openComments.begin() + i); break; }
      } else if (c.is("hyperlink") || c.is("smartTag") || c.is("customXml") || c.is("bdo") || c.is("dir"))
        Inline(c, para, baseP, baseF);
      else if (c.is("sdt")) { if (auto sc = c.child("sdtContent")) Inline(*sc, para, baseP, baseF); }
      else if (c.is("AlternateContent")) { if (auto ch = c.child("Choice")) Inline(*ch, para, baseP, baseF); }
    }
  }

  Para Paragraph(const XmlNode& pn) {
    Para para;
    RunProps rp;
    FontPick fp;
    fp.ascii = doc->defFont;
    const XmlNode* ppr = pn.child("pPr");
    std::string styleId = "Normal";
    if (ppr && ppr->child("pStyle")) styleId = ppr->child("pStyle")->attr("val");
    std::vector<const XmlNode*> chain;
    StyleChain(styleId, chain);
    int numId = 0, ilvl = 0;
    for (auto s : chain) {
      ApplyPPr(s->child("pPr"), para);
      ApplyRPr(s->child("rPr"), rp, fp);
      if (auto np = s->path("pPr/numPr")) {
        if (np->child("numId")) numId = np->child("numId")->attrInt("val");
        if (np->child("ilvl")) ilvl = np->child("ilvl")->attrInt("val");
      }
    }
    int h = HeadingOf(styleId);
    if (h) para.heading = h;
    {
      auto it = styleById.find(styleId);
      std::string nm = it != styleById.end() && it->second->child("name") ? LowerA(it->second->child("name")->attr("val")) : LowerA(styleId);
      if (nm.size() == 4 && nm.compare(0, 3, "toc") == 0) nm = "toc " + nm.substr(3);  // styleId "TOC1" without styles part
      if (nm == "tocheading") nm = "toc heading";
      para.toc = TocLevelOfName(nm);
    }
    ApplyPPr(ppr, para);
    if (para.toc) para.heading = 0;
    if (ppr) {
      if (auto np = ppr->child("numPr")) {
        if (np->child("numId")) numId = np->child("numId")->attrInt("val");
        if (np->child("ilvl")) ilvl = np->child("ilvl")->attrInt("val");
      }
    }
    if (numId > 0) {
      auto it = numFmtLvl.find({numId, ilvl});
      para.list = it != numFmtLvl.end() ? it->second : (numFmt.count(numId) ? numFmt[numId] : 0);
      para.listLevel = ilvl;
      para.numId = numId;
    }
    Inline(pn, para, rp, fp);
    return para;
  }

  void CellParas(const XmlNode& tc, TCell& cell) {
    for (auto& c : tc.children) {
      if (c.is("p")) cell.paras.push_back(Paragraph(c));
      else if (c.is("tbl")) {  // nested table: flatten
        for (auto tr : c.all("tr"))
          for (auto t2 : tr->all("tc")) CellParas(*t2, cell);
      } else if (c.is("sdt")) { if (auto sc = c.child("sdtContent")) CellParas(*sc, cell); }
    }
  }

  void Table(const XmlNode& tbl) {
    Block b;
    b.table = true;
    std::vector<int> grid;
    if (auto g = tbl.child("tblGrid"))
      for (auto gc : g->all("gridCol")) grid.push_back(gc->attrInt("w"));
    for (auto tr : tbl.all("tr")) {
      TRow row;
      size_t gi = 0;
      for (auto tc : tr->all("tc")) {
        TCell cell;
        const XmlNode* tcpr = tc->child("tcPr");
        int span = 1;
        if (tcpr && tcpr->child("gridSpan")) span = std::max(1, tcpr->child("gridSpan")->attrInt("val", 1));
        if (tcpr && tcpr->child("tcW") && tcpr->child("tcW")->attr("type", "dxa") == "dxa") cell.width = tcpr->child("tcW")->attrInt("w");
        if (cell.width <= 0) {
          int w = 0;
          for (int k = 0; k < span && gi + k < grid.size(); k++) w += grid[gi + k];
          cell.width = w > 0 ? w : 2000;
        }
        gi += span;
        if (tcpr && tcpr->child("shd")) {
          COLORREF c;
          std::string fill = tcpr->child("shd")->attr("fill");
          if (fill != "auto" && ParseHex(fill, c)) cell.shade = c;
        }
        CellParas(*tc, cell);
        if (cell.paras.empty()) cell.paras.emplace_back();
        row.cells.push_back(std::move(cell));
      }
      if (!row.cells.empty()) b.rows.push_back(std::move(row));
    }
    if (!b.rows.empty()) doc->blocks.push_back(std::move(b));
  }

  void Body(const XmlNode& body) {
    for (auto& c : body.children) {
      if (c.is("p")) {
        Block b;
        b.para = Paragraph(c);
        doc->blocks.push_back(std::move(b));
      } else if (c.is("tbl")) Table(c);
      else if (c.is("sdt")) { if (auto sc = c.child("sdtContent")) Body(*sc); }
      else if (c.is("customXml") || c.is("ins")) Body(c);
      else if (c.is("AlternateContent")) { if (auto ch = c.child("Choice")) Body(*ch); }
    }
  }

  // Paragraphs of a header/footer/note container (tables flattened to their paragraphs).
  void Container(const XmlNode& n, std::vector<Para>& out) {
    for (auto& c : n.children) {
      if (c.is("p")) out.push_back(Paragraph(c));
      else if (c.is("tbl")) {
        for (auto tr : c.all("tr"))
          for (auto tc : tr->all("tc")) Container(*tc, out);
      } else if (c.is("sdt")) { if (auto sc = c.child("sdtContent")) Container(*sc, out); }
      else if (c.is("customXml")) Container(c, out);
    }
  }
  std::vector<Para> PartParas(const std::string& part) {
    std::vector<Para> out;
    XmlNode x;
    if (!ParseXml(zip.ReadText(part), x)) return out;
    auto saved = rels;
    LoadRels(part);
    auto savedFields = fields;
    fields.clear();
    Container(x, out);
    fields = savedFields;
    rels = saved;
    return out;
  }
};

}  // namespace

bool ReadDocx(const bytes& data, Doc& doc, std::wstring* err) {
  Reader rd;
  rd.doc = &doc;
  doc = Doc();
  if (!rd.zip.Open(data)) { if (err) *err = tr(L"The file is not a valid DOCX package.", L"文件不是有效的 DOCX 包。"); return false; }
  std::string main = "word/document.xml";
  XmlNode prels;
  if (ParseXml(rd.zip.ReadText("_rels/.rels"), prels))
    for (auto r : prels.all("Relationship"))
      if (EndsWith(r->attr("Type"), "/officeDocument")) main = ResolvePart("", r->attr("Target"));
  std::string mainXml = rd.zip.ReadText(main);
  if (mainXml.empty() || !ParseXml(mainXml, rd.docXml)) { if (err) *err = tr(L"document.xml is missing or damaged.", L"document.xml 缺失或已损坏。"); return false; }
  size_t sl = main.rfind('/');
  rd.docDir = sl == std::string::npos ? "" : main.substr(0, sl);
  std::string relPath = rd.docDir + "/_rels/" + main.substr(sl + 1) + ".rels";
  XmlNode rels;
  std::string stylesPart = rd.docDir + "/styles.xml", numPart = rd.docDir + "/numbering.xml";
  std::string footPart, commentsPart, settingsPart;
  if (ParseXml(rd.zip.ReadText(relPath), rels))
    for (auto r : rels.all("Relationship")) {
      if (r->attr("TargetMode") == "External") continue;
      std::string tgt = ResolvePart(rd.docDir, r->attr("Target"));
      rd.rels[r->attr("Id")] = tgt;
      std::string type = r->attr("Type");
      if (type.size() > 7 && type.compare(type.size() - 7, 7, "/styles") == 0) stylesPart = tgt;
      if (type.find("/numbering") != std::string::npos) numPart = tgt;
      if (EndsWith(type, "/footnotes")) footPart = tgt;
      if (EndsWith(type, "/comments")) commentsPart = tgt;
      if (EndsWith(type, "/settings")) settingsPart = tgt;
    }
  if (ParseXml(rd.zip.ReadText(stylesPart), rd.styles)) {
    for (auto s : rd.styles.all("style")) rd.styleById[s->attr("styleId")] = s;
    if (auto d = rd.styles.path("docDefaults/rPrDefault/rPr")) {
      RunProps p;
      FontPick f;
      ApplyRPr(d, p, f);
      if (p.halfPt) doc.defHalfPt = p.halfPt;
      if (!f.ascii.empty()) doc.defFont = f.ascii;
      else if (!f.ea.empty()) doc.defFont = f.ea;
    }
  }
  if (ParseXml(rd.zip.ReadText(numPart), rd.numbering)) {
    std::map<std::string, const XmlNode*> abs;
    for (auto a : rd.numbering.all("abstractNum")) abs[a->attr("abstractNumId")] = a;
    for (auto n : rd.numbering.all("num")) {
      int id = n->attrInt("numId");
      const XmlNode* an = n->child("abstractNumId");
      if (!an) continue;
      auto it = abs.find(an->attr("val"));
      if (it == abs.end()) continue;
      for (auto lvl : it->second->all("lvl")) {
        int il = lvl->attrInt("ilvl");
        std::string fmt = lvl->child("numFmt") ? lvl->child("numFmt")->attr("val") : "decimal";
        int kind = fmt == "bullet" ? 1 : fmt == "none" ? 0 : 2;
        rd.numFmtLvl[{id, il}] = kind;
        if (il == 0) rd.numFmt[id] = kind;
      }
    }
  }
  const XmlNode* body = rd.docXml.child("body");
  if (!body) { if (err) *err = tr(L"Document body not found.", L"未找到文档正文。"); return false; }
  // Comments first: their ranges are tagged while the body is read.
  if (!commentsPart.empty()) {
    XmlNode cx;
    if (ParseXml(rd.zip.ReadText(commentsPart), cx)) {
      rd.inNote = true;
      auto saved = rd.rels;
      rd.LoadRels(commentsPart);
      for (auto c : cx.all("comment")) {
        Comment cm;
        cm.id = c->attrInt("id");
        cm.author = U16(c->attr("author"));
        cm.initials = U16(c->attr("initials"));
        cm.date = U16(c->attr("date"));
        rd.Container(*c, cm.paras);
        doc.comments.push_back(std::move(cm));
      }
      rd.rels = saved;
      rd.inNote = false;
    }
  }
  if (!footPart.empty()) {
    XmlNode fx;
    if (ParseXml(rd.zip.ReadText(footPart), fx)) {
      auto saved = rd.rels;
      rd.LoadRels(footPart);
      for (auto f : fx.all("footnote")) {
        std::string t = f->attr("type");
        if (!t.empty() && t != "normal") continue;
        Note n;
        n.id = f->attrInt("id");
        rd.Container(*f, n.paras);
        // drop the space written after the automatic number
        if (!n.paras.empty() && !n.paras[0].runs.empty() && !n.paras[0].runs[0].text.empty() && n.paras[0].runs[0].text[0] == L' ') {
          n.paras[0].runs[0].text.erase(0, 1);
          if (n.paras[0].runs[0].text.empty() && n.paras[0].runs[0].image.empty()) n.paras[0].runs.erase(n.paras[0].runs.begin());
        }
        doc.footnotes.push_back(std::move(n));
      }
      rd.rels = saved;
    }
  }
  if (!settingsPart.empty()) {
    XmlNode sx;
    if (ParseXml(rd.zip.ReadText(settingsPart), sx) && sx.child("trackRevisions")) doc.trackChanges = OnOff(sx.child("trackRevisions"));
  }
  rd.Body(*body);
  rd.openComments.clear();
  // Section properties: the last section defines the page; header/footer references not
  // given there are inherited from earlier sections (DOCX semantics).
  std::vector<const XmlNode*> sects;
  {
    std::vector<const XmlNode*> pp;
    body->descendants("sectPr", pp);
    for (auto s : pp) sects.push_back(s);
  }
  if (auto sp = body->child("sectPr")) {
    if (auto pg = sp->child("pgSz")) {
      doc.pageW = pg->attrInt("w", doc.pageW);
      doc.pageH = pg->attrInt("h", doc.pageH);
    }
    if (auto m = sp->child("pgMar")) {
      doc.marL = m->attrInt("left", doc.marL);
      doc.marR = m->attrInt("right", doc.marR);
      doc.marT = abs(m->attrInt("top", doc.marT));
      doc.marB = abs(m->attrInt("bottom", doc.marB));
      doc.hdrDist = m->attrInt("header", doc.hdrDist);
      doc.ftrDist = m->attrInt("footer", doc.ftrDist);
    }
    if (auto c = sp->child("cols")) {
      doc.cols = std::max(1, std::min(4, c->attrInt("num", 1)));
      doc.colSpace = c->attrInt("space", 720);
    }
    if (auto t = sp->child("titlePg")) doc.titlePg = OnOff(t);
    if (auto n = sp->child("pgNumType")) doc.pgNumStart = n->attrInt("start", 0);
  }
  bool got[2][HF_COUNT] = {};
  for (size_t si = sects.size(); si-- > 0;) {
    for (auto& ch : sects[si]->children) {
      bool hdr = ch.is("headerReference"), ftr = ch.is("footerReference");
      if (!hdr && !ftr) continue;
      std::string t = ch.attr("type", "default");
      int slot = t == "first" ? HF_FIRST : t == "default" ? HF_DEFAULT : -1;
      if (slot < 0 || got[ftr][slot]) continue;
      auto it = rd.rels.find(ch.attr("id"));
      if (it == rd.rels.end()) continue;
      got[ftr][slot] = true;
      (hdr ? doc.header[slot] : doc.footer[slot]) = rd.PartParas(it->second);
    }
  }
  RenumberFootnotes(doc);
  XmlNode core;
  if (ParseXml(rd.zip.ReadText("docProps/core.xml"), core)) {
    if (auto t = core.child("title")) doc.title = U16(t->text);
    if (auto a = core.child("creator")) doc.author = U16(a->text);
  }
  return true;
}

// ============================ export ============================
namespace {

std::string Hex(COLORREF c) { return U8(ColorHex(c)); }

std::string RPrXml(const RunProps& p, const Doc& d) {
  std::string s;
  if (!p.font.empty() && p.font != d.defFont) {
    std::string f = XmlEsc(p.font);
    s += "<w:rFonts w:ascii=\"" + f + "\" w:hAnsi=\"" + f + "\" w:eastAsia=\"" + f + "\" w:cs=\"" + f + "\"/>";
  }
  if (p.b) s += "<w:b/><w:bCs/>";
  if (p.i) s += "<w:i/><w:iCs/>";
  if (p.strike) s += "<w:strike/>";
  if (p.color >= 0) s += "<w:color w:val=\"" + Hex((COLORREF)p.color) + "\"/>";
  if (p.halfPt && p.halfPt != d.defHalfPt) s += FmtA("<w:sz w:val=\"%d\"/><w:szCs w:val=\"%d\"/>", p.halfPt, p.halfPt);
  bool named = false;
  if (p.highlight >= 0) {
    for (auto& h : kHighlightNames) {
      COLORREF c;
      if (ParseHex(h[1], c) && c == (COLORREF)p.highlight) { s += std::string("<w:highlight w:val=\"") + h[0] + "\"/>"; named = true; break; }
    }
  }
  if (p.u) s += "<w:u w:val=\"single\"/>";
  if (p.highlight >= 0 && !named) s += "<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"" + Hex((COLORREF)p.highlight) + "\"/>";
  if (p.sup) s += "<w:vertAlign w:val=\"superscript\"/>";
  else if (p.sub) s += "<w:vertAlign w:val=\"subscript\"/>";
  return s.empty() ? "" : "<w:rPr>" + s + "</w:rPr>";
}

struct PartCtx {  // state shared by all parts of one package
  const Doc& d;
  int drawId = 1, revId = 1, media = 0;
  std::map<int, const Run*> cmFirst, cmLast;  // comment id -> first / last tagged body run
  std::vector<int> notesUsed, commentsUsed;
  explicit PartCtx(const Doc& doc) : d(doc) {}
};

const char* kTocInstr = " TOC \\o \"1-%d\" \\h \\z \\u ";

struct Writer {
  PartCtx& cx;
  const Doc& d;
  std::string body;
  std::vector<std::pair<std::string, const Run*>> images;  // rId -> run
  std::vector<std::string> mediaNames;                     // parallel to images
  std::vector<int> numInstances;  // numId values (>=2) for decimal lists
  bool isBody = false;
  Writer(PartCtx& c, bool bodyPart) : cx(c), d(c.d), isBody(bodyPart) {}

  void TextRun(const std::wstring& t, const RunProps& p, bool del = false) {
    std::string rpr = RPrXml(p, d);
    std::wstring seg;
    auto flush = [&]() {
      if (seg.empty()) return;
      body += "<w:r>" + rpr + (del ? "<w:delText xml:space=\"preserve\">" : "<w:t xml:space=\"preserve\">") + XmlEsc(seg) + (del ? "</w:delText></w:r>" : "</w:t></w:r>");
      seg.clear();
    };
    for (wchar_t c : t) {
      if (c == L'\t') { flush(); body += "<w:r>" + rpr + "<w:tab/></w:r>"; }
      else if (c == L'\v' || c == L'\n') { flush(); body += "<w:r>" + rpr + "<w:br/></w:r>"; }
      else if (c == L'\r') {}
      else seg += c;
    }
    flush();
  }

  void ImageRun(const Run& r) {
    std::string rid = FmtA("rIdImg%d", (int)images.size() + 1);
    images.push_back({rid, &r});
    mediaNames.push_back(FmtA("media/image%d.%s", ++cx.media, r.imageExt == "jpeg" ? "jpeg" : "png"));
    long long cx_ = (long long)r.imgW * 635, cy = (long long)r.imgH * 635;
    int id = cx.drawId++;
    body += FmtA(
        "<w:r><w:drawing><wp:inline distT=\"0\" distB=\"0\" distL=\"0\" distR=\"0\"><wp:extent cx=\"%lld\" cy=\"%lld\"/>"
        "<wp:effectExtent l=\"0\" t=\"0\" r=\"0\" b=\"0\"/><wp:docPr id=\"%d\" name=\"Picture %d\"/>"
        "<wp:cNvGraphicFramePr><a:graphicFrameLocks xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" noChangeAspect=\"1\"/></wp:cNvGraphicFramePr>"
        "<a:graphic xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\"><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/picture\">"
        "<pic:pic xmlns:pic=\"http://schemas.openxmlformats.org/drawingml/2006/picture\"><pic:nvPicPr><pic:cNvPr id=\"%d\" name=\"image%d.%s\"/><pic:cNvPicPr/></pic:nvPicPr>"
        "<pic:blipFill><a:blip r:embed=\"%s\"/><a:stretch><a:fillRect/></a:stretch></pic:blipFill>"
        "<pic:spPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"%lld\" cy=\"%lld\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></pic:spPr>"
        "</pic:pic></a:graphicData></a:graphic></wp:inline></w:drawing></w:r>",
        cx_, cy, id, id, id, cx.media, r.imageExt == "jpeg" ? "jpeg" : "png", rid.c_str(), cx_, cy);
  }

  std::string RevAttrs(int idx) {
    const RevInfo* ri = (idx > 0 && idx < (int)d.revs.size()) ? &d.revs[idx] : nullptr;
    std::wstring a = ri && !ri->author.empty() ? ri->author : L"Author";
    std::string s = FmtA(" w:id=\"%d\" w:author=\"", 1000 + cx.revId++) + XmlEsc(a) + "\"";
    if (ri && !ri->date.empty()) s += " w:date=\"" + XmlEsc(ri->date) + "\"";
    return s;
  }

  void FieldRuns(const std::string& instr, const std::wstring& result, const RunProps& p, bool del) {
    std::string rpr = RPrXml(p, d);
    body += "<w:r>" + rpr + "<w:fldChar w:fldCharType=\"begin\"/></w:r>";
    body += "<w:r>" + rpr + (del ? "<w:delInstrText xml:space=\"preserve\">" : "<w:instrText xml:space=\"preserve\">") + XmlEsc(instr) +
            (del ? "</w:delInstrText></w:r>" : "</w:instrText></w:r>");
    body += "<w:r>" + rpr + "<w:fldChar w:fldCharType=\"separate\"/></w:r>";
    TextRun(result, p, del);
    body += "<w:r>" + rpr + "<w:fldChar w:fldCharType=\"end\"/></w:r>";
  }

  void EmitRun(const Run& r) {
    int cm = isBody ? QcsdLinkId(r.p.link, L"cm") : -1;
    if (cm >= 0 && cx.cmFirst[cm] == &r) body += FmtA("<w:commentRangeStart w:id=\"%d\"/>", cm);
    bool del = r.p.rev == 2;
    if (r.p.rev == 1) body += "<w:ins" + RevAttrs(r.p.revIdx) + ">";
    else if (del) body += "<w:del" + RevAttrs(r.p.revIdx) + ">";
    int fn = QcsdLinkId(r.p.link, L"fn");
    if (r.pageBreak) body += "<w:r><w:br w:type=\"page\"/></w:r>";
    else if (!r.image.empty()) ImageRun(r);
    else if (fn >= 0 && isBody) {
      body += FmtA("<w:r><w:rPr><w:rStyle w:val=\"FootnoteReference\"/></w:rPr><w:footnoteReference w:id=\"%d\"/></w:r>", fn);
      if (std::find(cx.notesUsed.begin(), cx.notesUsed.end(), fn) == cx.notesUsed.end()) cx.notesUsed.push_back(fn);
    } else if (fn >= 0) {
      // notes inside headers are not supported: keep the visible number
      RunProps p = r.p; p.link.clear();
      TextRun(r.text, p, del);
    } else if (r.p.link == L"qcsd:PAGE" || r.p.link == L"qcsd:NUMPAGES") {
      RunProps p = r.p; p.link.clear();
      FieldRuns(r.p.link == L"qcsd:PAGE" ? " PAGE " : " NUMPAGES ", r.text.empty() ? L"1" : r.text, p, del);
    } else if (cm >= 0 && r.text == std::wstring(1, kCommentMark)) {
      // point comment: only the reference is written
    } else TextRun(r.text, r.p, del);
    if (r.p.rev == 1) body += "</w:ins>";
    else if (del) body += "</w:del>";
    if (cm >= 0 && cx.cmLast[cm] == &r) {
      body += FmtA("<w:commentRangeEnd w:id=\"%d\"/><w:r><w:rPr><w:rStyle w:val=\"CommentReference\"/></w:rPr><w:commentReference w:id=\"%d\"/></w:r>", cm, cm);
      if (std::find(cx.commentsUsed.begin(), cx.commentsUsed.end(), cm) == cx.commentsUsed.end()) cx.commentsUsed.push_back(cm);
    }
  }

  void Paragraph(const Para& p, int numId, const std::string& pre = "", const std::string& post = "", const char* pstyle = nullptr) {
    body += "<w:p>";
    std::string ppr;
    if (pstyle) ppr += std::string("<w:pStyle w:val=\"") + pstyle + "\"/>";
    else if (p.toc == 10) ppr += "<w:pStyle w:val=\"TOCHeading\"/>";
    else if (p.toc > 0) ppr += FmtA("<w:pStyle w:val=\"TOC%d\"/>", p.toc);
    else if (p.heading == 10) ppr += "<w:pStyle w:val=\"Title\"/>";
    else if (p.heading > 0) ppr += FmtA("<w:pStyle w:val=\"Heading%d\"/>", p.heading);
    else if (p.list) ppr += "<w:pStyle w:val=\"ListParagraph\"/>";
    if (p.list) ppr += FmtA("<w:numPr><w:ilvl w:val=\"%d\"/><w:numId w:val=\"%d\"/></w:numPr>", std::min(p.listLevel, 2), numId);
    if (p.toc > 0 && p.toc < 10) ppr += FmtA("<w:tabs><w:tab w:val=\"right\" w:leader=\"dot\" w:pos=\"%d\"/></w:tabs>", std::max(1440, (d.pageW - d.marL - d.marR) / std::max(1, d.cols) - 10));
    ppr += FmtA("<w:spacing w:before=\"%d\" w:after=\"%d\" w:line=\"%d\" w:lineRule=\"auto\"/>", p.before, p.after, p.line > 0 ? p.line : 240);
    if (!p.list && (p.indent || p.first)) {
      ppr += FmtA("<w:ind w:left=\"%d\"", p.indent);
      if (p.first > 0) ppr += FmtA(" w:firstLine=\"%d\"", p.first);
      else if (p.first < 0) ppr += FmtA(" w:hanging=\"%d\"", -p.first);
      ppr += "/>";
    }
    static const char* jc[] = {"left", "center", "right", "both"};
    if (p.align > 0 && p.align < 4) ppr += std::string("<w:jc w:val=\"") + jc[p.align] + "\"/>";
    body += "<w:pPr>" + ppr + "</w:pPr>";
    body += pre;
    for (auto& r : p.runs) EmitRun(r);
    body += post;
    body += "</w:p>";
  }

  void Paras(const std::vector<Para>& ps, const std::string& firstPre = "", const char* pstyle = nullptr) {
    for (size_t i = 0; i < ps.size(); i++) Paragraph(ps[i], ps[i].list == 1 ? 1 : ps[i].list == 2 ? 2 : 0, i == 0 ? firstPre : "", "", pstyle);
    if (ps.empty()) { Para e; Paragraph(e, 0, firstPre, "", pstyle); }
  }

  void Build(const std::string& sectRefs) {
    int prevList = 0, curNum = 0;
    auto numFor = [&](const Para& p) {
      if (p.list == 1) { prevList = 1; return 1; }
      if (p.list == 2) {
        if (prevList != 2) { curNum = 2 + (int)numInstances.size(); numInstances.push_back(curNum); }
        prevList = 2;
        return curNum;
      }
      prevList = 0;
      return 0;
    };
    auto isToc = [&](size_t i) { return i < d.blocks.size() && !d.blocks[i].table && d.blocks[i].para.toc > 0; };
    for (size_t bi = 0; bi < d.blocks.size(); bi++) {
      auto& b = d.blocks[bi];
      if (!b.table && b.para.toc > 0 && (bi == 0 || !isToc(bi - 1))) {
        // A run of TOC paragraphs becomes a DOCX TOC field inside a \"Table of Contents\" content control.
        size_t end = bi;
        while (isToc(end + 1)) end++;
        size_t firstE = SIZE_MAX, lastE = SIZE_MAX;
        int maxLvl = 3;
        for (size_t k = bi; k <= end; k++)
          if (d.blocks[k].para.toc < 10) { if (firstE == SIZE_MAX) firstE = k; lastE = k; maxLvl = std::max(maxLvl, d.blocks[k].para.toc); }
        body += "<w:sdt><w:sdtPr><w:docPartObj><w:docPartGallery w:val=\"Table of Contents\"/><w:docPartUnique/></w:docPartObj></w:sdtPr><w:sdtContent>";
        for (size_t k = bi; k <= end; k++) {
          std::string pre, post;
          if (k == firstE) pre = "<w:r><w:fldChar w:fldCharType=\"begin\"/></w:r><w:r><w:instrText xml:space=\"preserve\">" + FmtA(kTocInstr, std::min(9, maxLvl)) +
                                 "</w:instrText></w:r><w:r><w:fldChar w:fldCharType=\"separate\"/></w:r>";
          if (k == lastE) post = "<w:r><w:fldChar w:fldCharType=\"end\"/></w:r>";
          prevList = 0;
          Paragraph(d.blocks[k].para, 0, pre, post);
        }
        body += "</w:sdtContent></w:sdt>";
        bi = end;
        continue;
      }
      if (!b.table) { Paragraph(b.para, numFor(b.para)); continue; }
      prevList = 0;
      size_t cols = 0;
      for (auto& r : b.rows) cols = std::max(cols, r.cells.size());
      std::vector<int> widths(cols, 0);
      for (auto& r : b.rows)
        for (size_t i = 0; i < r.cells.size(); i++) widths[i] = std::max(widths[i], r.cells[i].width);
      int avail = d.pageW - d.marL - d.marR;
      for (auto& w : widths) if (w <= 0) w = cols ? avail / (int)cols : avail;
      body += "<w:tbl><w:tblPr><w:tblW w:w=\"0\" w:type=\"auto\"/><w:tblBorders>"
              "<w:top w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"auto\"/><w:left w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"auto\"/>"
              "<w:bottom w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"auto\"/><w:right w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"auto\"/>"
              "<w:insideH w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"auto\"/><w:insideV w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"auto\"/>"
              "</w:tblBorders><w:tblLayout w:type=\"fixed\"/><w:tblLook w:val=\"04A0\" w:firstRow=\"1\" w:lastRow=\"0\" w:firstColumn=\"1\" w:lastColumn=\"0\" w:noHBand=\"0\" w:noVBand=\"1\"/></w:tblPr><w:tblGrid>";
      for (int w : widths) body += FmtA("<w:gridCol w:w=\"%d\"/>", w);
      body += "</w:tblGrid>";
      for (auto& r : b.rows) {
        body += "<w:tr>";
        for (size_t i = 0; i < cols; i++) {
          body += FmtA("<w:tc><w:tcPr><w:tcW w:w=\"%d\" w:type=\"dxa\"/>", widths.at(i));
          if (i < r.cells.size() && r.cells[i].shade != (COLORREF)-1)
            body += "<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"" + Hex(r.cells[i].shade) + "\"/>";
          body += "</w:tcPr>";
          if (i < r.cells.size() && !r.cells[i].paras.empty())
            for (auto& p : r.cells[i].paras) Paragraph(p, p.list == 1 ? 1 : p.list == 2 ? 2 : 0);
          else body += "<w:p/>";
          body += "</w:tc>";
        }
        body += "</w:tr>";
      }
      body += "</w:tbl>";
    }
    if (d.blocks.empty() || d.blocks.back().table || d.blocks.back().para.toc > 0) body += "<w:p/>";
    bool land = d.pageW > d.pageH;
    body += "<w:sectPr>" + sectRefs;
    body += FmtA("<w:pgSz w:w=\"%d\" w:h=\"%d\"%s/><w:pgMar w:top=\"%d\" w:right=\"%d\" w:bottom=\"%d\" w:left=\"%d\" w:header=\"%d\" w:footer=\"%d\" w:gutter=\"0\"/>",
                 d.pageW, d.pageH, land ? " w:orient=\"landscape\"" : "", d.marT, d.marR, d.marB, d.marL, d.hdrDist, d.ftrDist);
    if (d.pgNumStart > 0) body += FmtA("<w:pgNumType w:start=\"%d\"/>", d.pgNumStart);
    if (d.cols > 1) body += FmtA("<w:cols w:num=\"%d\" w:space=\"%d\"/>", d.cols, d.colSpace);
    else body += "<w:cols w:space=\"720\"/>";
    if (d.titlePg) body += "<w:titlePg/>";
    body += "</w:sectPr>";
  }
};

const char* kNs =
    "xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" "
    "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
    "xmlns:wp=\"http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing\" "
    "xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" "
    "xmlns:pic=\"http://schemas.openxmlformats.org/drawingml/2006/picture\"";

std::string StylesXml(const Doc& d) {
  std::string f = XmlEsc(d.defFont);
  std::string s =
      "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
      "<w:styles xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
      "<w:docDefaults><w:rPrDefault><w:rPr><w:rFonts w:ascii=\"" + f + "\" w:eastAsia=\"" + f + "\" w:hAnsi=\"" + f + "\" w:cs=\"" + f + "\"/>" +
      FmtA("<w:sz w:val=\"%d\"/><w:szCs w:val=\"%d\"/>", d.defHalfPt, d.defHalfPt) +
      "<w:lang w:val=\"en-US\" w:eastAsia=\"zh-CN\" w:bidi=\"ar-SA\"/></w:rPr></w:rPrDefault>"
      "<w:pPrDefault><w:pPr><w:spacing w:after=\"0\" w:line=\"240\" w:lineRule=\"auto\"/></w:pPr></w:pPrDefault></w:docDefaults>"
      "<w:style w:type=\"paragraph\" w:default=\"1\" w:styleId=\"Normal\"><w:name w:val=\"Normal\"/><w:qFormat/></w:style>"
      "<w:style w:type=\"character\" w:default=\"1\" w:styleId=\"DefaultParagraphFont\"><w:name w:val=\"Default Paragraph Font\"/><w:uiPriority w:val=\"1\"/><w:semiHidden/><w:unhideWhenUsed/></w:style>"
      "<w:style w:type=\"table\" w:default=\"1\" w:styleId=\"TableNormal\"><w:name w:val=\"Normal Table\"/><w:uiPriority w:val=\"99\"/><w:semiHidden/><w:unhideWhenUsed/><w:tblPr><w:tblInd w:w=\"0\" w:type=\"dxa\"/><w:tblCellMar><w:top w:w=\"0\" w:type=\"dxa\"/><w:left w:w=\"108\" w:type=\"dxa\"/><w:bottom w:w=\"0\" w:type=\"dxa\"/><w:right w:w=\"108\" w:type=\"dxa\"/></w:tblCellMar></w:tblPr></w:style>"
      "<w:style w:type=\"numbering\" w:default=\"1\" w:styleId=\"NoList\"><w:name w:val=\"No List\"/><w:uiPriority w:val=\"99\"/><w:semiHidden/><w:unhideWhenUsed/></w:style>"
      "<w:style w:type=\"paragraph\" w:styleId=\"Title\"><w:name w:val=\"Title\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:uiPriority w:val=\"10\"/><w:qFormat/><w:pPr><w:contextualSpacing/></w:pPr><w:rPr><w:sz w:val=\"56\"/><w:szCs w:val=\"56\"/></w:rPr></w:style>";
  for (int h = 1; h <= 6; h++)
    s += FmtA("<w:style w:type=\"paragraph\" w:styleId=\"Heading%d\"><w:name w:val=\"heading %d\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:uiPriority w:val=\"9\"/><w:qFormat/>"
              "<w:pPr><w:keepNext/><w:keepLines/><w:outlineLvl w:val=\"%d\"/></w:pPr><w:rPr><w:b/><w:bCs/><w:sz w:val=\"%d\"/><w:szCs w:val=\"%d\"/></w:rPr></w:style>",
              h, h, h - 1, HeadingHalfPt(h), HeadingHalfPt(h));
  s += "<w:style w:type=\"paragraph\" w:styleId=\"ListParagraph\"><w:name w:val=\"List Paragraph\"/><w:basedOn w:val=\"Normal\"/><w:uiPriority w:val=\"34\"/><w:qFormat/><w:pPr><w:ind w:left=\"720\"/><w:contextualSpacing/></w:pPr></w:style>";
  // notes, comments, header/footer and table-of-contents styles (built-in DOCX names)
  s += "<w:style w:type=\"paragraph\" w:styleId=\"FootnoteText\"><w:name w:val=\"footnote text\"/><w:basedOn w:val=\"Normal\"/><w:uiPriority w:val=\"99\"/><w:unhideWhenUsed/><w:pPr><w:spacing w:after=\"0\" w:line=\"240\" w:lineRule=\"auto\"/></w:pPr><w:rPr><w:sz w:val=\"20\"/><w:szCs w:val=\"20\"/></w:rPr></w:style>"
       "<w:style w:type=\"character\" w:styleId=\"FootnoteReference\"><w:name w:val=\"footnote reference\"/><w:basedOn w:val=\"DefaultParagraphFont\"/><w:uiPriority w:val=\"99\"/><w:unhideWhenUsed/><w:rPr><w:vertAlign w:val=\"superscript\"/></w:rPr></w:style>"
       "<w:style w:type=\"paragraph\" w:styleId=\"CommentText\"><w:name w:val=\"annotation text\"/><w:basedOn w:val=\"Normal\"/><w:uiPriority w:val=\"99\"/><w:unhideWhenUsed/><w:rPr><w:sz w:val=\"20\"/><w:szCs w:val=\"20\"/></w:rPr></w:style>"
       "<w:style w:type=\"character\" w:styleId=\"CommentReference\"><w:name w:val=\"annotation reference\"/><w:basedOn w:val=\"DefaultParagraphFont\"/><w:uiPriority w:val=\"99\"/><w:unhideWhenUsed/><w:rPr><w:sz w:val=\"16\"/><w:szCs w:val=\"16\"/></w:rPr></w:style>"
       "<w:style w:type=\"paragraph\" w:styleId=\"Header\"><w:name w:val=\"header\"/><w:basedOn w:val=\"Normal\"/><w:uiPriority w:val=\"99\"/><w:unhideWhenUsed/></w:style>"
       "<w:style w:type=\"paragraph\" w:styleId=\"Footer\"><w:name w:val=\"footer\"/><w:basedOn w:val=\"Normal\"/><w:uiPriority w:val=\"99\"/><w:unhideWhenUsed/></w:style>"
       "<w:style w:type=\"paragraph\" w:styleId=\"TOCHeading\"><w:name w:val=\"TOC Heading\"/><w:basedOn w:val=\"Heading1\"/><w:next w:val=\"Normal\"/><w:uiPriority w:val=\"39\"/><w:unhideWhenUsed/><w:qFormat/><w:pPr><w:outlineLvl w:val=\"9\"/></w:pPr></w:style>";
  for (int t = 1; t <= 9; t++)
    s += FmtA("<w:style w:type=\"paragraph\" w:styleId=\"TOC%d\"><w:name w:val=\"toc %d\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:autoRedefine/><w:uiPriority w:val=\"39\"/><w:unhideWhenUsed/>"
              "<w:pPr><w:spacing w:after=\"100\"/><w:ind w:left=\"%d\"/></w:pPr></w:style>", t, t, (t - 1) * 220);
  s += "</w:styles>";
  return s;
}

std::string NumberingXml(const std::vector<int>& inst) {
  std::string s = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<w:numbering xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">";
  const char* bullets[] = {"\xE2\x80\xA2", "o", "\xE2\x96\xAA"};
  s += "<w:abstractNum w:abstractNumId=\"0\"><w:multiLevelType w:val=\"hybridMultilevel\"/>";
  for (int l = 0; l < 3; l++)
    s += FmtA("<w:lvl w:ilvl=\"%d\"><w:start w:val=\"1\"/><w:numFmt w:val=\"bullet\"/><w:lvlText w:val=\"%s\"/><w:lvlJc w:val=\"left\"/><w:pPr><w:ind w:left=\"%d\" w:hanging=\"360\"/></w:pPr></w:lvl>",
              l, bullets[l], 720 * (l + 1));
  s += "</w:abstractNum><w:abstractNum w:abstractNumId=\"1\"><w:multiLevelType w:val=\"hybridMultilevel\"/>";
  const char* fmts[] = {"decimal", "lowerLetter", "lowerRoman"};
  for (int l = 0; l < 3; l++)
    s += FmtA("<w:lvl w:ilvl=\"%d\"><w:start w:val=\"1\"/><w:numFmt w:val=\"%s\"/><w:lvlText w:val=\"%%%d.\"/><w:lvlJc w:val=\"left\"/><w:pPr><w:ind w:left=\"%d\" w:hanging=\"360\"/></w:pPr></w:lvl>",
              l, fmts[l], l + 1, 720 * (l + 1));
  s += "</w:abstractNum>";
  s += "<w:num w:numId=\"1\"><w:abstractNumId w:val=\"0\"/></w:num>";
  s += "<w:num w:numId=\"2\"><w:abstractNumId w:val=\"1\"/></w:num>";
  for (int id : inst)
    if (id > 2) s += FmtA("<w:num w:numId=\"%d\"><w:abstractNumId w:val=\"1\"/><w:lvlOverride w:ilvl=\"0\"><w:startOverride w:val=\"1\"/></w:lvlOverride></w:num>", id);
  s += "</w:numbering>";
  return s;
}

}  // namespace

std::string CorePropsXml(const std::wstring& title, const std::wstring& author);
std::string AppPropsXml(const char* app);

namespace {
std::string PartRels(const Writer& w, const std::string& extra = "") {
  std::string rels = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">" + extra;
  for (size_t i = 0; i < w.images.size(); i++)
    rels += "<Relationship Id=\"" + w.images[i].first + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/image\" Target=\"" + w.mediaNames[i] + "\"/>";
  return rels + "</Relationships>";
}
void AddMedia(ZipWriter& z, const Writer& w) {
  for (size_t i = 0; i < w.images.size(); i++) z.Add("word/" + w.mediaNames[i], w.images[i].second->image);
}
// First / last tagged run of every comment in body order.
void CollectComments(PartCtx& cx) {
  auto visit = [&](const Para& p) {
    for (auto& r : p.runs) {
      int id = QcsdLinkId(r.p.link, L"cm");
      if (id < 0) continue;
      if (!cx.cmFirst.count(id)) cx.cmFirst[id] = &r;
      cx.cmLast[id] = &r;
    }
  };
  for (auto& b : cx.d.blocks) {
    if (!b.table) visit(b.para);
    else for (auto& r : b.rows) for (auto& c : r.cells) for (auto& p : c.paras) visit(p);
  }
}
}  // namespace

bytes WriteDocx(const Doc& d) {
  PartCtx cx(d);
  CollectComments(cx);
  ZipWriter z;
  std::string ctExtra, relExtra, sectRefs;
  // headers / footers
  int partNo = 0;
  for (int kind = 0; kind < 2; kind++) {
    for (int slot = 0; slot < HF_COUNT; slot++) {
      const auto& ps = kind == 0 ? d.header[slot] : d.footer[slot];
      if (ps.empty()) continue;
      partNo++;
      const char* tag = kind == 0 ? "hdr" : "ftr";
      const char* nm = kind == 0 ? "header" : "footer";
      std::string file = FmtA("%s%d.xml", nm, partNo), rid = FmtA("rIdHf%d", partNo);
      Writer hw(cx, false);
      hw.Paras(ps, "", kind == 0 ? "Header" : "Footer");
      z.Add("word/" + file, std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<w:") + tag + " " + kNs + ">" + hw.body + "</w:" + tag + ">");
      if (!hw.images.empty()) z.Add("word/_rels/" + file + ".rels", PartRels(hw));
      AddMedia(z, hw);
      ctExtra += "<Override PartName=\"/word/" + file + "\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml." + nm + "+xml\"/>";
      relExtra += "<Relationship Id=\"" + rid + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/" + nm + "\" Target=\"" + file + "\"/>";
      sectRefs += std::string("<w:") + nm + "Reference w:type=\"" + (slot == HF_FIRST ? "first" : "default") + "\" r:id=\"" + rid + "\"/>";
    }
  }
  Writer w(cx, true);
  w.Build(sectRefs);
  // footnotes actually referenced from the body
  if (!cx.notesUsed.empty()) {
    Writer fw(cx, false);
    std::string fb = "<w:footnote w:type=\"separator\" w:id=\"-1\"><w:p><w:pPr><w:spacing w:after=\"0\" w:line=\"240\" w:lineRule=\"auto\"/></w:pPr><w:r><w:separator/></w:r></w:p></w:footnote>"
                     "<w:footnote w:type=\"continuationSeparator\" w:id=\"0\"><w:p><w:pPr><w:spacing w:after=\"0\" w:line=\"240\" w:lineRule=\"auto\"/></w:pPr><w:r><w:continuationSeparator/></w:r></w:p></w:footnote>";
    for (int id : cx.notesUsed) {
      if (id <= 0) continue;
      const Note* n = d.FindNote(id);
      fw.body.clear();
      fw.Paras(n ? n->paras : std::vector<Para>(), "<w:r><w:rPr><w:rStyle w:val=\"FootnoteReference\"/></w:rPr><w:footnoteRef/></w:r><w:r><w:t xml:space=\"preserve\"> </w:t></w:r>", "FootnoteText");
      fb += FmtA("<w:footnote w:id=\"%d\">", id) + fw.body + "</w:footnote>";
    }
    z.Add("word/footnotes.xml", std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<w:footnotes ") + kNs + ">" + fb + "</w:footnotes>");
    if (!fw.images.empty()) z.Add("word/_rels/footnotes.xml.rels", PartRels(fw));
    AddMedia(z, fw);
    ctExtra += "<Override PartName=\"/word/footnotes.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.footnotes+xml\"/>";
    relExtra += "<Relationship Id=\"rIdFn\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/footnotes\" Target=\"footnotes.xml\"/>";
  }
  if (!cx.commentsUsed.empty()) {
    Writer cw(cx, false);
    std::string cb;
    for (int id : cx.commentsUsed) {
      const Comment* c = d.FindComment(id);
      Comment empty;
      if (!c) c = &empty;
      cw.body.clear();
      cw.Paras(c->paras, "<w:r><w:rPr><w:rStyle w:val=\"CommentReference\"/></w:rPr><w:annotationRef/></w:r>", "CommentText");
      std::wstring au = c->author.empty() ? L"Author" : c->author;
      std::wstring ini = c->initials;
      if (ini.empty()) ini = au.substr(0, 1);
      cb += FmtA("<w:comment w:id=\"%d\" w:author=\"", id) + XmlEsc(au) + "\"" + (c->date.empty() ? "" : " w:date=\"" + XmlEsc(c->date) + "\"") +
            " w:initials=\"" + XmlEsc(ini) + "\">" + cw.body + "</w:comment>";
    }
    z.Add("word/comments.xml", std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<w:comments ") + kNs + ">" + cb + "</w:comments>");
    if (!cw.images.empty()) z.Add("word/_rels/comments.xml.rels", PartRels(cw));
    AddMedia(z, cw);
    ctExtra += "<Override PartName=\"/word/comments.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.comments+xml\"/>";
    relExtra += "<Relationship Id=\"rIdCm\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/comments\" Target=\"comments.xml\"/>";
  }
  std::string ct =
      "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
      "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
      "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
      "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
      "<Default Extension=\"png\" ContentType=\"image/png\"/><Default Extension=\"jpeg\" ContentType=\"image/jpeg\"/>"
      "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/>"
      "<Override PartName=\"/word/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml\"/>"
      "<Override PartName=\"/word/numbering.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.numbering+xml\"/>"
      "<Override PartName=\"/word/settings.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.settings+xml\"/>"
      "<Override PartName=\"/docProps/core.xml\" ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/>"
      "<Override PartName=\"/docProps/app.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.extended-properties+xml\"/>" +
      ctExtra + "</Types>";
  z.Add("[Content_Types].xml", ct);
  z.Add("_rels/.rels",
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/>"
        "<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/extended-properties\" Target=\"docProps/app.xml\"/>"
        "</Relationships>");
  z.Add("word/document.xml", std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<w:document ") + kNs + "><w:body>" + w.body + "</w:body></w:document>");
  z.Add("word/_rels/document.xml.rels",
        PartRels(w, "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
                    "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/numbering\" Target=\"numbering.xml\"/>"
                    "<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/settings\" Target=\"settings.xml\"/>" + relExtra));
  AddMedia(z, w);
  z.Add("word/styles.xml", StylesXml(d));
  z.Add("word/numbering.xml", NumberingXml(w.numInstances));
  z.Add("word/settings.xml",
        std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                    "<w:settings xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">") +
            (d.trackChanges ? "<w:trackRevisions/>" : "") +
            "<w:defaultTabStop w:val=\"720\"/><w:characterSpacingControl w:val=\"doNotCompress\"/>" +
            (cx.notesUsed.empty() ? "" : "<w:footnotePr><w:footnote w:id=\"-1\"/><w:footnote w:id=\"0\"/></w:footnotePr>") +
            "<w:compat><w:compatSetting w:name=\"compatibilityMode\" w:uri=\"http://schemas.microsoft.com/office/word\" w:val=\"15\"/></w:compat></w:settings>");
  z.Add("docProps/core.xml", CorePropsXml(d.title, d.author));
  z.Add("docProps/app.xml", AppPropsXml("QCOM-SmartDesk Writer"));
  return z.Finish();
}

// ---- model helpers ----
std::wstring ParasText(const std::vector<Para>& ps) {
  std::wstring s;
  for (size_t i = 0; i < ps.size(); i++) {
    if (i) s += L"\n";
    for (auto& r : ps[i].runs) if (r.image.empty() && !r.pageBreak) s += r.text;
  }
  return s;
}
std::vector<int> FootnoteOrder(const Doc& d) {
  std::vector<int> ids;
  auto visit = [&](const Para& p) {
    for (auto& r : p.runs) {
      int id = QcsdLinkId(r.p.link, L"fn");
      if (id >= 0 && std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
    }
  };
  for (auto& b : d.blocks) {
    if (!b.table) visit(b.para);
    else for (auto& r : b.rows) for (auto& c : r.cells) for (auto& p : c.paras) visit(p);
  }
  return ids;
}
void RenumberFootnotes(Doc& d) {
  std::vector<int> ids = FootnoteOrder(d);
  auto fix = [&](Para& p) {
    for (auto& r : p.runs) {
      int id = QcsdLinkId(r.p.link, L"fn");
      if (id < 0) continue;
      size_t k = std::find(ids.begin(), ids.end(), id) - ids.begin();
      r.text = std::to_wstring(k + 1);
    }
  };
  for (auto& b : d.blocks) {
    if (!b.table) fix(b.para);
    else for (auto& r : b.rows) for (auto& c : r.cells) for (auto& p : c.paras) fix(p);
  }
}

std::string CorePropsXml(const std::wstring& title, const std::wstring& author) {
  SYSTEMTIME st;
  GetSystemTime(&st);
  std::string now = FmtA("%04d-%02d-%02dT%02d:%02d:%02dZ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  std::wstring who = author;
  if (who.empty()) {
    wchar_t u[256];
    DWORD n = 256;
    if (GetUserNameW(u, &n)) who = u;
  }
  return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
         "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
         "xmlns:dcterms=\"http://purl.org/dc/terms/\" xmlns:dcmitype=\"http://purl.org/dc/dcmitype/\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\">"
         "<dc:title>" + XmlEsc(title) + "</dc:title><dc:creator>" + XmlEsc(who) + "</dc:creator><cp:lastModifiedBy>" + XmlEsc(who) + "</cp:lastModifiedBy>"
         "<dcterms:created xsi:type=\"dcterms:W3CDTF\">" + now + "</dcterms:created><dcterms:modified xsi:type=\"dcterms:W3CDTF\">" + now + "</dcterms:modified>"
         "</cp:coreProperties>";
}
std::string AppPropsXml(const char* app) {
  return std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                     "<Properties xmlns=\"http://schemas.openxmlformats.org/officeDocument/2006/extended-properties\" xmlns:vt=\"http://schemas.openxmlformats.org/officeDocument/2006/docPropsVTypes\">"
                     "<Application>") + app + "</Application><AppVersion>1.0000</AppVersion></Properties>";
}

}  // namespace qcsd
