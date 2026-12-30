// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// SpreadsheetML (.xlsx) and CSV import/export.
#include "sheet.h"
#include "../common/zip.h"
#include "../common/xml.h"
#include <cmath>
#include <algorithm>

namespace qcsd {

std::string CorePropsXml(const std::wstring& title, const std::wstring& author);
std::string AppPropsXml(const char* app);
bool ReadChartXml(const std::string& xml, Chart& ch);
std::string WriteChartXml(Workbook& wb, int sheet, const Chart& ch);

namespace {

const char* kCfOps[] = {"between", "notBetween", "equal", "notEqual", "greaterThan", "lessThan", "greaterThanOrEqual", "lessThanOrEqual"};
int CfOpOf(const std::string& s, int def) {
  for (int i = 0; i < 8; i++) if (s == kCfOps[i]) return i;
  return def;
}
const char* kDvTypes[] = {"none", "whole", "decimal", "list", "date", "time", "textLength", "custom"};

// Sheet name as used in references: quoted when it is not a plain identifier.
std::wstring QuoteSheet(const std::wstring& n) { return QuoteSheetName(n); }

const XmlNode* FirstChild(const XmlNode& n) { return n.children.empty() ? nullptr : &n.children[0]; }

std::wstring CommentText(const XmlNode* t) {
  if (!t) return L"";
  std::string s;
  if (auto x = t->child("t")) s += x->text;
  for (auto r : t->all("r")) if (auto x = r->child("t")) s += x->text;
  std::wstring w = U16(s);
  // Threaded comments carry an explanatory prefix in the legacy note
  if (w.rfind(L"[Threaded comment]", 0) == 0) {
    size_t k = w.find(L"Comment:");
    if (k != std::wstring::npos) w = Trim(w.substr(k + 8));
  }
  size_t k;
  while ((k = w.find(L"\r\n")) != std::wstring::npos) w.erase(k, 1);
  return w;
}

const char* kThemeColors[] = {"FFFFFF", "000000", "E7E6E6", "44546A", "4472C4", "ED7D31", "A5A5A5", "FFC000", "5B9BD5", "70AD47"};
const char* kIndexed[] = {"000000", "FFFFFF", "FF0000", "00FF00", "0000FF", "FFFF00", "FF00FF", "00FFFF", "000000", "FFFFFF", "FF0000", "00FF00",
                          "0000FF", "FFFF00", "FF00FF", "00FFFF", "800000", "008000", "000080", "808000", "800080", "008080", "C0C0C0", "808080"};

int ColorOf(const XmlNode* n) {
  if (!n) return -1;
  COLORREF c;
  std::string rgb = n->attr("rgb");
  if (rgb.size() == 8 && ParseHex(rgb.substr(2), c)) return (int)c;
  if (rgb.size() == 6 && ParseHex(rgb, c)) return (int)c;
  if (n->hasAttr("theme")) {
    int t = n->attrInt("theme");
    if (t >= 0 && t < 10 && ParseHex(kThemeColors[t], c)) {
      double tint = n->attrNum("tint", 0);
      int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
      auto ap = [&](int v) { return (int)(tint < 0 ? v * (1 + tint) : v + (255 - v) * tint); };
      return (int)RGB(ap(r), ap(g), ap(b));
    }
  }
  if (n->hasAttr("indexed")) {
    int i = n->attrInt("indexed");
    if (i >= 0 && i < 24 && ParseHex(kIndexed[i], c)) return (int)c;
  }
  return -1;
}

std::wstring BuiltinFmt(int id) {
  switch (id) {
    case 0: return L"General";
    case 1: return L"0";
    case 2: return L"0.00";
    case 3: return L"#,##0";
    case 4: return L"#,##0.00";
    case 9: return L"0%";
    case 10: return L"0.00%";
    case 11: return L"0.00E+00";
    case 14: return L"yyyy/m/d";
    case 15: return L"d-mmm-yy";
    case 16: return L"d-mmm";
    case 17: return L"mmm-yy";
    case 18: return L"h:mm AM/PM";
    case 19: return L"h:mm:ss AM/PM";
    case 20: return L"h:mm";
    case 21: return L"h:mm:ss";
    case 22: return L"yyyy/m/d h:mm";
    case 37: return L"#,##0 ;(#,##0)";
    case 38: return L"#,##0 ;[Red](#,##0)";
    case 39: return L"#,##0.00;(#,##0.00)";
    case 40: return L"#,##0.00;[Red](#,##0.00)";
    case 45: return L"mm:ss";
    case 46: return L"[h]:mm:ss";
    case 49: return L"@";
    case 56: return L"yyyy\"年\"m\"月\"d\"日\"";
    case 57: case 58: return L"yyyy\"年\"m\"月\"";
    default: return L"General";
  }
}

std::wstring CellText(const XmlNode* n) {  // <si> or <is>: t or r/t
  if (!n) return L"";
  std::string s;
  if (auto t = n->child("t")) s += t->text;
  for (auto r : n->all("r")) if (auto t = r->child("t")) s += t->text;
  return U16(s);
}

int NodeInt(const XmlNode* n, const char* child) {
  const XmlNode* c = n ? n->child(child) : nullptr;
  return c ? atoi(c->text.c_str()) : 0;
}
long long NodeLL(const XmlNode* n, const char* child) {
  const XmlNode* c = n ? n->child(child) : nullptr;
  return c ? _atoi64(c->text.c_str()) : 0;
}

void ReadCfvo(const XmlNode* v, int& type, double& val) {
  std::string t = v->attr("type");
  type = t == "min" || t == "autoMin" ? 0 : t == "max" || t == "autoMax" ? 1 : t == "percent" ? 3 : t == "percentile" ? 4 : 2;
  val = v->attrNum("val", 0);
}

void ReadValidation(const XmlNode* d, const std::wstring& sq, const std::wstring& f1, const std::wstring& f2, Sheet& sh) {
  Validation v;
  if (!ParseSqref(sq, v.ranges)) return;
  std::string t = d->attr("type", "none");
  for (int i = 0; i < 8; i++) if (t == kDvTypes[i]) v.type = i;
  v.op = CfOpOf(d->attr("operator"), CFO_BETWEEN);
  auto on = [&](const char* a, bool def) { if (!d->hasAttr(a)) return def; std::string x = d->attr(a); return x == "1" || x == "true"; };
  v.allowBlank = on("allowBlank", false);
  v.inCellDropdown = !on("showDropDown", false);  // the attribute means "hide the drop-down"
  v.showError = on("showErrorMessage", false);
  v.showPrompt = on("showInputMessage", false);
  std::string es = d->attr("errorStyle");
  v.errStyle = es == "warning" ? 1 : es == "information" ? 2 : 0;
  v.errTitle = U16(d->attr("errorTitle"));
  v.error = U16(d->attr("error"));
  v.promptTitle = U16(d->attr("promptTitle"));
  v.prompt = U16(d->attr("prompt"));
  v.f1 = f1;
  v.f2 = f2;
  sh.validations.push_back(v);
}

// Everything after sheetData: AutoFilter, conditional formats, validation, print setup, drawings, comments.
void ReadSheetExtras(const ZipReader& z, const XmlNode& sx, const std::string& sheetPath, const std::vector<CfStyle>& dxfs, Sheet& sh) {
  if (auto po = sx.child("printOptions")) {
    auto on = [&](const char* a) { std::string x = po->attr(a); return x == "1" || x == "true"; };
    sh.print.gridLines = on("gridLines");
    sh.print.headings = on("headings");
    sh.print.centerH = on("horizontalCentered");
  }
  if (auto ps = sx.child("pageSetup")) {
    std::string o = ps->attr("orientation");
    sh.print.orientation = o == "landscape" ? 2 : o == "portrait" ? 1 : 0;
    if (ps->hasAttr("paperSize")) sh.print.paper = ps->attrInt("paperSize", 9);
    if (ps->hasAttr("scale")) sh.print.scale = std::max(10, std::min(400, ps->attrInt("scale", 100)));
    if (sh.print.fitToPage) { sh.print.fitW = ps->attrInt("fitToWidth", 1); sh.print.fitH = ps->attrInt("fitToHeight", 1); }
  } else if (sh.print.fitToPage) { sh.print.fitW = sh.print.fitH = 1; }
  // AutoFilter
  if (auto af = sx.child("autoFilter")) {
    RangeRef rr;
    if (ParseRange(U16(af->attr("ref")), rr.r1, rr.c1, rr.r2, rr.c2)) {
      sh.filter.on = true;
      sh.filter.ref = rr;
      for (auto fc : af->all("filterColumn")) {
        FilterCol f;
        f.col = fc->attrInt("colId");
        if (auto fs = fc->child("filters")) {
          f.kind = 1;
          f.blanks = fs->attr("blank") == "1" || fs->attr("blank") == "true";
          for (auto v : fs->all("filter")) f.values.push_back(U16(v->attr("val")));
        } else if (auto cf = fc->child("customFilters")) {
          f.kind = 2;
          f.andOp = cf->attr("and") == "1" || cf->attr("and") == "true";
          auto list = cf->all("customFilter");
          if (!list.empty()) { f.op1 = CfOpOf(list[0]->attr("operator", "equal"), CFO_EQ); f.v1 = U16(list[0]->attr("val")); }
          if (list.size() > 1) { f.op2 = CfOpOf(list[1]->attr("operator", "equal"), CFO_EQ); f.v2 = U16(list[1]->attr("val")); }
        } else continue;  // top10 / dynamic / colour filters: hidden rows are kept as saved
        sh.filter.cols.push_back(f);
      }
      if (auto ss = af->child("sortState"))
        if (auto sc = ss->child("sortCondition")) {
          RangeRef k;
          if (ParseRange(U16(sc->attr("ref")), k.r1, k.c1, k.r2, k.c2)) { sh.filter.sortCol = k.c1; sh.filter.sortDesc = sc->attr("descending") == "1"; }
        }
    }
  }
  // conditional formatting
  for (auto cfm : sx.all("conditionalFormatting")) {
    std::vector<RangeRef> ranges;
    if (!ParseSqref(U16(cfm->attr("sqref")), ranges)) continue;
    for (auto r : cfm->all("cfRule")) {
      CfRule cr;
      cr.ranges = ranges;
      std::string t = r->attr("type");
      cr.priority = r->attrInt("priority", (int)sh.condFmts.size() + 1);
      cr.stopIfTrue = r->attr("stopIfTrue") == "1";
      int dxf = r->hasAttr("dxfId") ? r->attrInt("dxfId") : -1;
      if (dxf >= 0 && dxf < (int)dxfs.size()) cr.style = dxfs[dxf];
      auto fs = r->all("formula");
      std::wstring f1 = fs.size() > 0 ? FormulaFromFile(U16(fs[0]->text)) : L"", f2 = fs.size() > 1 ? FormulaFromFile(U16(fs[1]->text)) : L"";
      if (t == "cellIs") { cr.type = CFR_CELL; cr.op = CfOpOf(r->attr("operator"), CFO_EQ); cr.f1 = f1; cr.f2 = f2; }
      else if (t == "containsText" || t == "notContainsText" || t == "beginsWith" || t == "endsWith") {
        cr.type = CFR_TEXT;
        cr.op = t == "containsText" ? 0 : t == "notContainsText" ? 1 : t == "beginsWith" ? 2 : 3;
        cr.f1 = U16(r->attr("text"));
      } else if (t == "duplicateValues") cr.type = CFR_DUP;
      else if (t == "uniqueValues") cr.type = CFR_UNIQUE;
      else if (t == "top10") {
        cr.type = CFR_TOP;
        cr.rank = r->attrInt("rank", 10);
        cr.bottom = r->attr("bottom") == "1";
        cr.percent = r->attr("percent") == "1";
      } else if (t == "aboveAverage") { cr.type = CFR_AVERAGE; cr.bottom = r->attr("aboveAverage") == "0"; }
      else if (t == "expression") { cr.type = CFR_EXPR; cr.f1 = f1; }
      else if (t == "containsBlanks") cr.type = CFR_BLANK;
      else if (t == "notContainsBlanks") cr.type = CFR_NOTBLANK;
      else if (t == "colorScale" || t == "dataBar") {
        const XmlNode* sc = r->child(t == "colorScale" ? "colorScale" : "dataBar");
        if (!sc) continue;
        cr.type = t == "colorScale" ? CFR_SCALE : CFR_BAR;
        auto vos = sc->all("cfvo");
        auto cols = sc->all("color");
        cr.points = std::max(2, std::min(3, (int)vos.size()));
        for (int i = 0; i < 3 && i < (int)vos.size(); i++) ReadCfvo(vos[i], cr.vt[i], cr.vv[i]);
        if (cr.type == CFR_SCALE && cr.points == 2) { cr.vt[2] = cr.vt[1]; cr.vv[2] = cr.vv[1]; }
        for (int i = 0; i < 3 && i < (int)cols.size(); i++) { int c = ColorOf(cols[i]); if (c >= 0) cr.colors[i] = c; }
        if (cr.type == CFR_SCALE && cr.points == 2) cr.colors[2] = cr.colors[1];
        if (cr.type == CFR_BAR && cols.empty()) cr.colors[0] = (int)RGB(0x63, 0x8E, 0xC6);
      } else continue;
      sh.condFmts.push_back(cr);
    }
  }
  // data validation (classic and the x14 (2010) extension for references to other sheets)
  if (auto dvs = sx.child("dataValidations"))
    for (auto d : dvs->all("dataValidation"))
      ReadValidation(d, U16(d->attr("sqref")), d->child("formula1") ? FormulaFromFile(U16(d->child("formula1")->text)) : L"",
                     d->child("formula2") ? FormulaFromFile(U16(d->child("formula2")->text)) : L"", sh);
  if (auto ext = sx.child("extLst")) {
    std::vector<const XmlNode*> list;
    ext->descendants("dataValidation", list);
    for (auto d : list) {
      auto f = [&](const char* n) -> std::wstring { const XmlNode* x = d->child(n); if (x && x->child("f")) return FormulaFromFile(U16(x->child("f")->text)); return L""; };
      const XmlNode* sq = d->child("sqref");
      if (sq) ReadValidation(d, U16(sq->text), f("formula1"), f("formula2"), sh);
    }
  }
  // relationships: drawings (charts) and comments
  size_t sl = sheetPath.rfind('/');
  std::string dir = sl == std::string::npos ? "" : sheetPath.substr(0, sl);
  XmlNode rx;
  if (!ParseXml(z.ReadText(dir + "/_rels/" + sheetPath.substr(sl + 1) + ".rels"), rx)) return;
  std::map<std::string, std::string> srels;
  for (auto r : rx.all("Relationship")) srels[r->attr("Id")] = r->attr("Type") + "|" + ResolvePart(dir, r->attr("Target"));
  for (auto& kv : srels) {
    std::string type = kv.second.substr(0, kv.second.find('|')), part = kv.second.substr(kv.second.find('|') + 1);
    if (EndsWith(type, "/comments")) {
      XmlNode cx;
      if (!ParseXml(z.ReadText(part), cx)) continue;
      std::vector<std::wstring> authors;
      if (auto au = cx.child("authors")) for (auto a : au->all("author")) authors.push_back(U16(a->text));
      if (auto cl = cx.child("commentList"))
        for (auto c : cl->all("comment")) {
          int r, cc;
          if (!ParseCellRef(U16(c->attr("ref")), r, cc)) continue;
          CellComment cm;
          int ai = c->attrInt("authorId");
          if (ai >= 0 && ai < (int)authors.size()) cm.author = authors[ai];
          cm.text = CommentText(c->child("text"));
          // XLSX writers put "Author:" as the first (bold) line of the note text
          if (!cm.author.empty() && cm.text.rfind(cm.author + L":", 0) == 0) {
            cm.text = cm.text.substr(cm.author.size() + 1);
            if (!cm.text.empty() && cm.text[0] == L'\n') cm.text = cm.text.substr(1);
          }
          sh.comments[CellKey(r, cc)] = cm;
        }
    }
  }
  if (auto dr = sx.child("drawing")) {
    auto it = srels.find(dr->attr("id"));
    if (it == srels.end()) return;
    std::string part = it->second.substr(it->second.find('|') + 1);
    XmlNode dx;
    if (!ParseXml(z.ReadText(part), dx)) return;
    size_t dsl = part.rfind('/');
    std::string ddir = dsl == std::string::npos ? "" : part.substr(0, dsl);
    std::map<std::string, std::string> drels;
    XmlNode drx;
    if (ParseXml(z.ReadText(ddir + "/_rels/" + part.substr(dsl + 1) + ".rels"), drx))
      for (auto r : drx.all("Relationship")) drels[r->attr("Id")] = ResolvePart(ddir, r->attr("Target"));
    for (auto& an : dx.children) {
      if (!(an.is("twoCellAnchor") || an.is("oneCellAnchor") || an.is("absoluteAnchor"))) continue;
      std::vector<const XmlNode*> cs;
      an.descendants("chart", cs);
      if (cs.empty()) continue;
      auto ri = drels.find(cs[0]->attr("id"));
      if (ri == drels.end()) continue;
      Chart ch;
      if (!ReadChartXml(z.ReadText(ri->second), ch)) continue;
      long long x = 0, y = 0, w = 480, h = 288;
      if (an.is("absoluteAnchor")) {
        if (auto p = an.child("pos")) { x = (long long)(p->attrNum("x") / 9525); y = (long long)(p->attrNum("y") / 9525); }
      } else {
        const XmlNode* fr = an.child("from");
        x = sh.ColPos(NodeInt(fr, "col")) + NodeLL(fr, "colOff") / 9525;
        y = sh.RowPos(NodeInt(fr, "row")) + NodeLL(fr, "rowOff") / 9525;
      }
      if (an.is("twoCellAnchor")) {
        const XmlNode* to = an.child("to");
        w = sh.ColPos(NodeInt(to, "col")) + NodeLL(to, "colOff") / 9525 - x;
        h = sh.RowPos(NodeInt(to, "row")) + NodeLL(to, "rowOff") / 9525 - y;
      } else if (auto e = an.child("ext")) { w = (long long)(e->attrNum("cx") / 9525); h = (long long)(e->attrNum("cy") / 9525); }
      ch.w = (int)std::max(40LL, std::min(20000LL, w));
      ch.h = (int)std::max(30LL, std::min(20000LL, h));
      sh.SetChartPos(ch, x, y);
      sh.charts.push_back(ch);
    }
  }
}

}  // namespace

bool ReadXlsx(const bytes& data, Workbook& wb, std::wstring* err) {
  wb = Workbook();
  ZipReader z;
  if (!z.Open(data)) { if (err) *err = tr(L"The file is not a valid XLSX package.", L"文件不是有效的 XLSX 包。"); return false; }
  std::string wbPath = "xl/workbook.xml";
  XmlNode prels;
  if (ParseXml(z.ReadText("_rels/.rels"), prels))
    for (auto r : prels.all("Relationship"))
      if (EndsWith(r->attr("Type"), "/officeDocument")) wbPath = ResolvePart("", r->attr("Target"));
  size_t sl = wbPath.rfind('/');
  std::string dir = sl == std::string::npos ? "" : wbPath.substr(0, sl);
  XmlNode wbx;
  if (!ParseXml(z.ReadText(wbPath), wbx)) { if (err) *err = tr(L"workbook.xml is missing or damaged.", L"workbook.xml 缺失或已损坏。"); return false; }
  std::map<std::string, std::string> rels;
  std::string ssPath, stPath;
  XmlNode rx;
  if (ParseXml(z.ReadText(dir + "/_rels/" + wbPath.substr(sl + 1) + ".rels"), rx))
    for (auto r : rx.all("Relationship")) {
      std::string tgt = ResolvePart(dir, r->attr("Target"));
      rels[r->attr("Id")] = tgt;
      if (EndsWith(r->attr("Type"), "/sharedStrings")) ssPath = tgt;
      if (EndsWith(r->attr("Type"), "/styles")) stPath = tgt;
    }
  if (ssPath.empty()) ssPath = dir + "/sharedStrings.xml";
  if (stPath.empty()) stPath = dir + "/styles.xml";
  // shared strings
  std::vector<std::wstring> sst;
  XmlNode ssx;
  if (ParseXml(z.ReadText(ssPath), ssx))
    for (auto si : ssx.all("si")) sst.push_back(CellText(si));
  // styles
  std::vector<int> xfMap{0};
  std::vector<CfStyle> dxfs;
  XmlNode stx;
  if (ParseXml(z.ReadText(stPath), stx)) {
    if (auto dx = stx.child("dxfs"))
      for (auto d : dx->all("dxf")) {
        CfStyle cs;
        if (auto f = d->child("font")) {
          cs.b = f->child("b") && OnOff(f->child("b"));
          cs.i = f->child("i") && OnOff(f->child("i"));
          cs.strike = f->child("strike") && OnOff(f->child("strike"));
          cs.u = f->child("u") && f->child("u")->attr("val") != "none";
          cs.color = ColorOf(f->child("color"));
        }
        if (auto fl = d->child("fill"))
          if (auto pf = fl->child("patternFill")) {
            cs.fill = ColorOf(pf->child("bgColor"));
            if (cs.fill < 0) cs.fill = ColorOf(pf->child("fgColor"));
          }
        dxfs.push_back(cs);
      }
    std::map<int, std::wstring> numFmts;
    if (auto nf = stx.child("numFmts"))
      for (auto n : nf->all("numFmt")) numFmts[n->attrInt("numFmtId")] = U16(n->attr("formatCode"));
    struct F { bool b, i, u, s; int color, size; std::wstring name; };
    std::vector<F> fonts;
    if (auto fs = stx.child("fonts"))
      for (auto f : fs->all("font")) {
        F x = {OnOff(f->child("b")), OnOff(f->child("i")), f->child("u") != nullptr && f->child("u")->attr("val") != "none", OnOff(f->child("strike")),
               ColorOf(f->child("color")), f->child("sz") ? (int)(f->child("sz")->attrNum("val", 11) + 0.5) : 11,
               f->child("name") ? U16(f->child("name")->attr("val")) : L""};
        if (x.color == 0) x.color = -1;
        fonts.push_back(x);
      }
    if (!fonts.empty() && !fonts[0].name.empty()) wb.defFont = fonts[0].name;
    std::vector<int> fills;
    if (auto fl = stx.child("fills"))
      for (auto f : fl->all("fill")) {
        const XmlNode* pf = f->child("patternFill");
        int c = -1;
        if (pf && pf->attr("patternType") != "none" && !pf->attr("patternType").empty()) c = ColorOf(pf->child("fgColor"));
        fills.push_back(c);
      }
    std::vector<bool> borders;
    if (auto bl = stx.child("borders"))
      for (auto b : bl->all("border")) {
        bool any = false;
        for (auto& c : b->children) if (!c.attr("style").empty()) any = true;
        borders.push_back(any);
      }
    xfMap.clear();
    if (auto xfs = stx.child("cellXfs"))
      for (auto xf : xfs->all("xf")) {
        CellStyle s;
        int fid = xf->attrInt("fontId"), flid = xf->attrInt("fillId"), bid = xf->attrInt("borderId"), nid = xf->attrInt("numFmtId");
        if (fid >= 0 && fid < (int)fonts.size()) {
          const F& f = fonts[fid];
          s.b = f.b; s.i = f.i; s.u = f.u; s.strike = f.s; s.color = f.color; s.sizePt = f.size;
          if (f.name != wb.defFont) s.font = f.name;
        }
        if (flid >= 0 && flid < (int)fills.size()) s.fill = fills[flid];
        if (bid >= 0 && bid < (int)borders.size()) s.border = borders[bid];
        s.fmt = numFmts.count(nid) ? numFmts[nid] : BuiltinFmt(nid);
        if (auto al = xf->child("alignment")) {
          std::string h = al->attr("horizontal");
          s.align = h == "left" ? 1 : h == "center" || h == "centerContinuous" ? 2 : h == "right" ? 3 : 0;
          std::string v = al->attr("vertical");
          s.valign = v == "top" ? 0 : v == "center" ? 1 : 2;
          s.wrap = al->attr("wrapText") == "1" || al->attr("wrapText") == "true";
        }
        xfMap.push_back(wb.StyleIndex(s));
      }
    if (xfMap.empty()) xfMap.push_back(0);
  }
  // sheets
  const XmlNode* sheetsNode = wbx.child("sheets");
  if (!sheetsNode) { if (err) *err = tr(L"The workbook has no sheets.", L"工作簿中没有工作表。"); return false; }
  int activeTab = 0;
  if (auto bv = wbx.path("bookViews/workbookView")) activeTab = bv->attrInt("activeTab", 0);
  // print titles per sheet position (localSheetId)
  std::map<int, std::wstring> printTitles;
  if (auto dn = wbx.child("definedNames"))
    for (auto d : dn->all("definedName"))
      if (d->attr("name") == "_xlnm.Print_Titles" && d->hasAttr("localSheetId")) printTitles[d->attrInt("localSheetId")] = U16(d->text);
  int sheetPos = -1;
  for (auto sn : sheetsNode->all("sheet")) {
    sheetPos++;
    auto it = rels.find(sn->attr("r:id"));
    if (it == rels.end()) continue;
    XmlNode sx;
    if (!ParseXml(z.ReadText(it->second), sx)) continue;
    if (!sx.is("worksheet")) continue;  // chartsheets are skipped
    Sheet sh;
    sh.name = U16(sn->attr("name"));
    std::string sheetPath = it->second;
    if (auto pr = sx.child("sheetPr")) {
      if (auto tc = pr->child("tabColor")) sh.tabColor = ColorOf(tc);
      if (auto ps = pr->child("pageSetUpPr")) sh.print.fitToPage = ps->attr("fitToPage") == "1" || ps->attr("fitToPage") == "true";
    }
    if (auto fp = sx.path("sheetFormatPr")) {
      if (fp->hasAttr("defaultRowHeight")) sh.defRowH = std::max(8, (int)(fp->attrNum("defaultRowHeight") * 96 / 72 + 0.5));
      if (fp->hasAttr("defaultColWidth")) sh.defColW = std::max(8, (int)(fp->attrNum("defaultColWidth") * 7 + 5));
      else if (fp->hasAttr("baseColWidth")) sh.defColW = std::max(8, (int)((fp->attrNum("baseColWidth") + 0.71) * 7 + 5));
    }
    if (auto cols = sx.child("cols"))
      for (auto col : cols->all("col")) {
        int mn = col->attrInt("min", 1) - 1, mx = std::min(col->attrInt("max", 1) - 1, mn + 2000);
        bool hidden = col->attr("hidden") == "1" || col->attr("hidden") == "true";
        double wch = col->attrNum("width", 0);
        int px = (int)(wch * 7 + 5 + 0.5);
        for (int c = mn; c <= mx; c++) {
          if (col->hasAttr("width") && wch > 0) sh.colW[c] = px;
          if (hidden || (col->hasAttr("width") && wch <= 0)) sh.hidCols.insert(c);
        }
      }
    if (auto pane = sx.path("sheetViews/sheetView/pane"))
      if (pane->attr("state") == "frozen" || pane->attr("state") == "frozenSplit") {
        sh.freezeCols = (int)pane->attrNum("xSplit");
        sh.freezeRows = (int)pane->attrNum("ySplit");
      }
    if (auto sv = sx.path("sheetViews/sheetView")) if (sv->attr("showGridLines") == "0") sh.showGrid = false;
    std::map<std::string, std::pair<std::wstring, std::pair<int, int>>> shared;  // si -> formula, origin
    std::vector<RangeRef> arrays;  // array / dynamic-array formula ranges
    if (auto sd = sx.child("sheetData")) {
      int autoRow = 0;
      for (auto row : sd->all("row")) {
        int r = row->hasAttr("r") ? row->attrInt("r") - 1 : autoRow;
        autoRow = r + 1;
        if (row->hasAttr("ht") && row->attr("customHeight") == "1" && row->attrNum("ht") > 0) sh.rowH[r] = (int)(row->attrNum("ht") * 96 / 72 + 0.5);
        if (row->attr("hidden") == "1" || row->attr("hidden") == "true") sh.hidRows.insert(r);
        int autoCol = 0;
        for (auto c : row->all("c")) {
          int rr = r, cc = autoCol;
          if (c->hasAttr("r")) ParseCellRef(U16(c->attr("r")), rr, cc);
          autoCol = cc + 1;
          std::string t = c->attr("t");
          int s = c->attrInt("s", 0);
          Cell cell;
          cell.style = (s >= 0 && s < (int)xfMap.size()) ? xfMap[s] : 0;
          const XmlNode* v = c->child("v");
          const XmlNode* f = c->child("f");
          std::wstring vs = v ? U16(v->text) : L"";
          if (t == "s") { int i = _wtoi(vs.c_str()); cell.v = Value::Text(i >= 0 && i < (int)sst.size() ? sst[i] : L""); }
          else if (t == "inlineStr") cell.v = Value::Text(CellText(c->child("is")));
          else if (t == "str") cell.v = Value::Text(vs);
          else if (t == "b") cell.v = Value::Boolean(vs == L"1");
          else if (t == "e") cell.v = Value::Error(vs.c_str());
          else if (v) cell.v = Value::Number(_wtof(vs.c_str()));
          // input text
          if (f) {
            std::wstring ft = FormulaFromFile(U16(f->text));
            if (f->attr("t") == "array" && f->hasAttr("ref")) {
              RangeRef ar;
              if (ParseRange(U16(f->attr("ref")), ar.r1, ar.c1, ar.r2, ar.c2) && (ar.r1 != ar.r2 || ar.c1 != ar.c2)) arrays.push_back(ar);
            }
            if (f->attr("t") == "shared") {
              std::string si = f->attr("si");
              if (!ft.empty()) shared[si] = {ft, {rr, cc}};
              else if (shared.count(si)) {
                auto& o = shared[si];
                ft = ShiftFormula(o.first, rr - o.second.first, cc - o.second.second);
              }
            }
            if (!ft.empty()) cell.input = L"=" + ft;
          }
          if (cell.input.empty()) {
            switch (cell.v.t) {
              case Value::Num: cell.input = FormatValue(cell.v, L"General"); {
                  // keep full precision for editing
                  wchar_t buf[64]; swprintf(buf, 64, L"%.15g", cell.v.n); cell.input = buf; }
                break;
              case Value::Str: {
                double d; std::wstring h;
                cell.input = ParseNumber(cell.v.s, d, &h) || (!cell.v.s.empty() && cell.v.s[0] == L'=') ? L"'" + cell.v.s : cell.v.s;
                break;
              }
              case Value::Bool: cell.input = cell.v.n ? L"TRUE" : L"FALSE"; break;
              case Value::Err: cell.input = cell.v.s; break;
              default: break;
            }
          }
          if (cell.input.empty() && cell.style == 0) continue;
          sh.cells[CellKey(rr, cc)] = std::move(cell);
        }
      }
    }
    // cells inside an array result are recomputed (spilled) from the anchor formula
    for (auto& ar : arrays)
      for (int r = ar.r1; r <= ar.r2; r++)
        for (int c = ar.c1; c <= ar.c2; c++) {
          if (r == ar.r1 && c == ar.c1) continue;
          Cell* x = sh.Get(r, c);
          if (!x || x->IsFormula()) continue;
          if (x->style == 0) sh.cells.erase(CellKey(r, c));
          else { x->input.clear(); x->v = Value(); }
        }
    if (auto mc = sx.child("mergeCells"))
      for (auto m : mc->all("mergeCell")) {
        Merge mg;
        if (ParseRange(U16(m->attr("ref")), mg.r1, mg.c1, mg.r2, mg.c2)) sh.merges.push_back(mg);
      }
    ReadSheetExtras(z, sx, sheetPath, dxfs, sh);
    if (printTitles.count(sheetPos)) {
      std::wstring t = printTitles[sheetPos];
      size_t bang = t.rfind(L'!');
      if (bang != std::wstring::npos) t = t.substr(bang + 1);
      size_t comma = t.find(L',');  // "$A:$A,$1:$1": keep the rows part
      std::vector<RangeRef> rs;
      std::wstring part = t;
      if (comma != std::wstring::npos) part = t.substr(0, comma).find_first_of(L"0123456789") != std::wstring::npos ? t.substr(0, comma) : t.substr(comma + 1);
      if (ParseSqref(part, rs) && rs[0].c1 == 0 && rs[0].c2 >= kMaxCols - 1) { sh.print.repeatR1 = rs[0].r1; sh.print.repeatR2 = rs[0].r2; }
    }
    wb.sheets.push_back(std::move(sh));
  }
  if (wb.sheets.empty()) { if (err) *err = tr(L"The workbook has no worksheets.", L"工作簿中没有工作表。"); return false; }
  wb.active = std::min<int>(activeTab, (int)wb.sheets.size() - 1);
  wb.Recalc();
  return true;
}

bytes WriteXlsx(Workbook& wb) {
  wb.Recalc();
  ZipWriter z;
  // ---- styles ----
  std::vector<std::wstring> fmts;  // custom formats (id 164+)
  auto fmtId = [&](const std::wstring& f) -> int {
    for (int id : {0, 1, 2, 3, 4, 9, 10, 11, 14, 20, 21, 22, 49}) if (BuiltinFmt(id) == f) return id;
    for (size_t i = 0; i < fmts.size(); i++) if (fmts[i] == f) return 164 + (int)i;
    fmts.push_back(f);
    return 163 + (int)fmts.size();
  };
  std::string fontsXml, fillsXml, xfsXml;
  int nFonts = 0, nFills = 2;
  std::vector<std::string> fontKeys, fillKeys;
  fillsXml = "<fill><patternFill patternType=\"none\"/></fill><fill><patternFill patternType=\"gray125\"/></fill>";
  for (auto& s : wb.styles) {
    std::string fk = "<font>";
    if (s.b) fk += "<b/>";
    if (s.i) fk += "<i/>";
    if (s.strike) fk += "<strike/>";
    if (s.u) fk += "<u/>";
    fk += FmtA("<sz val=\"%d\"/>", s.sizePt);
    fk += s.color >= 0 ? "<color rgb=\"FF" + U8(ColorHex((COLORREF)s.color)) + "\"/>" : "<color theme=\"1\"/>";
    fk += "<name val=\"" + XmlEsc(s.font.empty() ? wb.defFont : s.font) + "\"/><family val=\"2\"/></font>";
    int fontId = -1;
    for (size_t i = 0; i < fontKeys.size(); i++) if (fontKeys[i] == fk) fontId = (int)i;
    if (fontId < 0) { fontKeys.push_back(fk); fontsXml += fk; fontId = nFonts++; }
    int fillId = 0;
    if (s.fill >= 0) {
      std::string k = "<fill><patternFill patternType=\"solid\"><fgColor rgb=\"FF" + U8(ColorHex((COLORREF)s.fill)) + "\"/><bgColor indexed=\"64\"/></patternFill></fill>";
      fillId = -1;
      for (size_t i = 0; i < fillKeys.size(); i++) if (fillKeys[i] == k) fillId = 2 + (int)i;
      if (fillId < 0) { fillKeys.push_back(k); fillsXml += k; fillId = nFills++; }
    }
    int nid = fmtId(s.fmt);
    std::string xf = FmtA("<xf numFmtId=\"%d\" fontId=\"%d\" fillId=\"%d\" borderId=\"%d\" xfId=\"0\"", nid, fontId, fillId, s.border ? 1 : 0);
    if (nid) xf += " applyNumberFormat=\"1\"";
    if (fontId) xf += " applyFont=\"1\"";
    if (fillId) xf += " applyFill=\"1\"";
    if (s.border) xf += " applyBorder=\"1\"";
    if (s.align || s.valign != 2 || s.wrap) {
      static const char* h[] = {"general", "left", "center", "right"};
      static const char* v[] = {"top", "center", "bottom"};
      xf += " applyAlignment=\"1\"><alignment horizontal=\"" + std::string(h[s.align & 3]) + "\" vertical=\"" + v[std::min(2, std::max(0, s.valign))] + "\"" + (s.wrap ? " wrapText=\"1\"" : "") + "/></xf>";
    } else xf += "/>";
    xfsXml += xf;
  }
  // differential formats of the conditional formats
  std::string dxfsXml;
  int nDxf = 0;
  std::vector<std::vector<int>> dxfIds(wb.sheets.size());
  for (size_t si = 0; si < wb.sheets.size(); si++)
    for (auto& r : wb.sheets[si].condFmts) {
      int id = -1;
      if (r.type != CFR_SCALE && r.type != CFR_BAR) {
        const CfStyle& c = r.style;
        std::string d = "<dxf>";
        if (c.b || c.i || c.u || c.strike || c.color >= 0) {
          d += "<font>";
          if (c.b) d += "<b/>";
          if (c.i) d += "<i/>";
          if (c.strike) d += "<strike/>";
          if (c.u) d += "<u/>";
          if (c.color >= 0) d += "<color rgb=\"FF" + U8(ColorHex((COLORREF)c.color)) + "\"/>";
          d += "</font>";
        }
        if (c.fill >= 0) d += "<fill><patternFill><bgColor rgb=\"FF" + U8(ColorHex((COLORREF)c.fill)) + "\"/></patternFill></fill>";
        d += "</dxf>";
        dxfsXml += d;
        id = nDxf++;
      }
      dxfIds[si].push_back(id);
    }
  std::string numFmtsXml;
  if (!fmts.empty()) {
    numFmtsXml = FmtA("<numFmts count=\"%d\">", (int)fmts.size());
    for (size_t i = 0; i < fmts.size(); i++) numFmtsXml += FmtA("<numFmt numFmtId=\"%d\" formatCode=\"", 164 + (int)i) + XmlEsc(fmts[i]) + "\"/>";
    numFmtsXml += "</numFmts>";
  }
  std::string styles =
      "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">" + numFmtsXml +
      FmtA("<fonts count=\"%d\">", nFonts) + fontsXml + "</fonts>" + FmtA("<fills count=\"%d\">", nFills) + fillsXml + "</fills>" +
      "<borders count=\"2\"><border><left/><right/><top/><bottom/><diagonal/></border>"
      "<border><left style=\"thin\"><color auto=\"1\"/></left><right style=\"thin\"><color auto=\"1\"/></right><top style=\"thin\"><color auto=\"1\"/></top><bottom style=\"thin\"><color auto=\"1\"/></bottom><diagonal/></border></borders>"
      "<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs>" +
      FmtA("<cellXfs count=\"%d\">", (int)wb.styles.size()) + xfsXml + "</cellXfs>"
      "<cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/></cellStyles>" + FmtA("<dxfs count=\"%d\">", nDxf) + dxfsXml + "</dxfs><tableStyles count=\"0\" defaultTableStyle=\"TableStyleMedium2\" defaultPivotStyle=\"PivotStyleLight16\"/></styleSheet>";
  // ---- shared strings + sheets ----
  std::vector<std::wstring> sst;
  std::map<std::wstring, int> sstIdx;
  int sstCount = 0;
  auto strId = [&](const std::wstring& s) {
    sstCount++;
    auto it = sstIdx.find(s);
    if (it != sstIdx.end()) return it->second;
    sstIdx[s] = (int)sst.size();
    sst.push_back(s);
    return (int)sst.size() - 1;
  };
  std::vector<std::string> sheetXml, sheetRels;
  std::string extraCt, definedNames;
  int nChart = 0, nDrawing = 0, nComments = 0;
  bool anyDynamic = false;
  for (size_t si = 0; si < wb.sheets.size(); si++) {
    Sheet& sh = wb.sheets[si];
    std::wstring qname = QuoteSheet(sh.name.empty() ? Fmt(L"Sheet%d", (int)si + 1) : sh.name);
    int maxR, maxC;
    sh.UsedRange(maxR, maxC);
    std::string x = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                    "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">";
    if (sh.tabColor >= 0 || sh.print.fitToPage || sh.filter.on) {
      x += "<sheetPr";
      if (sh.filter.on) x += " filterMode=\"" + std::string(sh.filter.cols.empty() ? "0" : "1") + "\"";
      x += ">";
      if (sh.tabColor >= 0) x += "<tabColor rgb=\"FF" + U8(ColorHex((COLORREF)sh.tabColor)) + "\"/>";
      if (sh.print.fitToPage) x += "<pageSetUpPr fitToPage=\"1\"/>";
      x += "</sheetPr>";
    }
    x += "<dimension ref=\"" + (maxR < 0 ? std::string("A1") : U8(L"A1:" + CellName(maxR, maxC))) + "\"/>";
    x += "<sheetViews><sheetView workbookViewId=\"0\"";
    if ((int)si == wb.active) x += " tabSelected=\"1\"";
    if (!sh.showGrid) x += " showGridLines=\"0\"";
    if (sh.freezeRows || sh.freezeCols) {
      x += ">";
      std::string tl = U8(CellName(sh.freezeRows, sh.freezeCols));
      x += "<pane";
      if (sh.freezeCols) x += FmtA(" xSplit=\"%d\"", sh.freezeCols);
      if (sh.freezeRows) x += FmtA(" ySplit=\"%d\"", sh.freezeRows);
      const char* pane = sh.freezeRows && sh.freezeCols ? "bottomRight" : sh.freezeRows ? "bottomLeft" : "topRight";
      x += " topLeftCell=\"" + tl + "\" activePane=\"" + pane + "\" state=\"frozen\"/>";
      x += std::string("<selection pane=\"") + pane + "\" activeCell=\"" + tl + "\" sqref=\"" + tl + "\"/></sheetView>";
    } else x += "/>";
    x += "</sheetViews>";
    x += FmtA("<sheetFormatPr defaultRowHeight=\"%.2f\"/>", sh.defRowH * 72.0 / 96);
    std::set<int> colSet;
    for (auto& kv : sh.colW) colSet.insert(kv.first);
    for (int c : sh.hidCols) colSet.insert(c);
    if (!colSet.empty()) {
      x += "<cols>";
      for (int c : colSet) {
        int px = sh.RawColW(c);
        bool hid = sh.hidCols.count(c) || px <= 0;
        double w = px <= 0 ? 0 : std::max(0.0, (px - 5) / 7.0);
        x += FmtA("<col min=\"%d\" max=\"%d\" width=\"%.2f\" customWidth=\"1\"%s/>", c + 1, c + 1, w, hid ? " hidden=\"1\"" : "");
      }
      x += "</cols>";
    }
    x += "<sheetData>";
    std::map<int, std::vector<int>> rows;
    for (auto& kv : sh.cells) rows[(int)(kv.first >> 20)].push_back((int)(kv.first & 0xFFFFF));
    for (auto& kv : sh.spill) if (!sh.Get((int)(kv.first >> 20), (int)(kv.first & 0xFFFFF))) rows[(int)(kv.first >> 20)].push_back((int)(kv.first & 0xFFFFF));
    for (auto& kv : sh.rowH) rows[kv.first];
    for (int r : sh.hidRows) rows[r];
    for (auto& rv : rows) {
      int r = rv.first;
      std::sort(rv.second.begin(), rv.second.end());
      x += FmtA("<row r=\"%d\"", r + 1);
      auto hi = sh.rowH.find(r);
      if (hi != sh.rowH.end() && hi->second > 0) x += FmtA(" ht=\"%.2f\" customHeight=\"1\"", hi->second * 72.0 / 96);
      if (sh.hidRows.count(r) || (hi != sh.rowH.end() && hi->second <= 0)) x += " hidden=\"1\"";
      x += ">";
      for (int c : rv.second) {
        const Cell* pc = sh.Get(r, c);
        std::string ref = U8(CellName(r, c));
        std::string sAttr = pc && pc->style ? FmtA(" s=\"%d\"", pc->style) : "";
        if (pc && pc->IsFormula()) {
          const Cell& cell = *pc;
          std::string f = XmlEsc(FormulaToFile(cell.input.substr(1)));
          std::string fx = "<f>" + f + "</f>", cm;
          if (cell.spillRows > 0 || cell.spillCols > 0) {
            anyDynamic = true;
            cm = " cm=\"1\"";
            fx = "<f t=\"array\" ref=\"" + ref + ":" + U8(CellName(r + std::max(1, cell.spillRows) - 1, c + std::max(1, cell.spillCols) - 1)) + "\">" + f + "</f>";
          }
          const Value& v = cell.v;
          if (v.t == Value::Str) x += "<c r=\"" + ref + "\"" + sAttr + cm + " t=\"str\">" + fx + "<v>" + XmlEsc(v.s) + "</v></c>";
          else if (v.t == Value::Bool) x += "<c r=\"" + ref + "\"" + sAttr + cm + " t=\"b\">" + fx + "<v>" + (v.n ? "1" : "0") + "</v></c>";
          else if (v.t == Value::Err) x += "<c r=\"" + ref + "\"" + sAttr + cm + " t=\"e\">" + fx + "<v>" + XmlEsc(v.s) + "</v></c>";
          else x += "<c r=\"" + ref + "\"" + sAttr + cm + ">" + fx + "<v>" + FmtA("%.17g", v.n) + "</v></c>";
          continue;
        }
        Value v = pc ? pc->v : Value();
        if (!pc || pc->input.empty()) { auto it = sh.spill.find(CellKey(r, c)); if (it != sh.spill.end()) v = it->second; }
        switch (v.t) {
          case Value::Num: x += "<c r=\"" + ref + "\"" + sAttr + "><v>" + FmtA("%.17g", v.n) + "</v></c>"; break;
          case Value::Str: x += "<c r=\"" + ref + "\"" + sAttr + FmtA(" t=\"s\"><v>%d</v></c>", strId(v.s)); break;
          case Value::Bool: x += "<c r=\"" + ref + "\"" + sAttr + " t=\"b\"><v>" + (v.n ? "1" : "0") + "</v></c>"; break;
          case Value::Err: x += "<c r=\"" + ref + "\"" + sAttr + " t=\"e\"><v>" + XmlEsc(v.s) + "</v></c>"; break;
          default: x += "<c r=\"" + ref + "\"" + sAttr + "/>"; break;
        }
      }
      x += "</row>";
    }
    x += "</sheetData>";
    // AutoFilter
    if (sh.filter.on) {
      const AutoFilter& af = sh.filter;
      std::string aref = U8(RangeText(af.ref));
      x += "<autoFilter ref=\"" + aref + "\"";
      bool body = !af.cols.empty() || af.sortCol >= 0;
      if (!body) x += "/>";
      else {
        x += ">";
        std::vector<FilterCol> cols = af.cols;
        std::sort(cols.begin(), cols.end(), [](const FilterCol& a, const FilterCol& b) { return a.col < b.col; });
        for (auto& f : cols) {
          if (f.kind == 0) continue;
          x += FmtA("<filterColumn colId=\"%d\">", f.col);
          if (f.kind == 1) {
            x += std::string("<filters") + (f.blanks ? " blank=\"1\"" : "") + ">";
            for (auto& v : f.values) x += "<filter val=\"" + XmlEsc(v) + "\"/>";
            x += "</filters>";
          } else {
            x += std::string("<customFilters") + (f.op2 >= 0 && f.andOp ? " and=\"1\"" : "") + ">";
            auto one = [&](int op, const std::wstring& v) {
              x += "<customFilter";
              if (op != CFO_EQ) x += std::string(" operator=\"") + kCfOps[std::max(0, std::min(7, op))] + "\"";
              x += " val=\"" + XmlEsc(v) + "\"/>";
            };
            one(f.op1, f.v1);
            if (f.op2 >= 0) one(f.op2, f.v2);
            x += "</customFilters>";
          }
          x += "</filterColumn>";
        }
        if (af.sortCol >= af.ref.c1 && af.sortCol <= af.ref.c2 && af.ref.r2 > af.ref.r1) {
          RangeRef body2 = af.ref;
          body2.r1++;
          RangeRef key = body2;
          key.c1 = key.c2 = af.sortCol;
          x += "<sortState ref=\"" + U8(RangeText(body2)) + "\"><sortCondition" + (af.sortDesc ? std::string(" descending=\"1\"") : std::string()) + " ref=\"" + U8(RangeText(key)) + "\"/></sortState>";
        }
        x += "</autoFilter>";
      }
      definedNames += FmtA("<definedName name=\"_xlnm._FilterDatabase\" localSheetId=\"%d\" hidden=\"1\">", (int)si) + XmlEsc(qname + L"!" + RangeText(af.ref, true)) + "</definedName>";
    }
    if (!sh.merges.empty()) {
      x += FmtA("<mergeCells count=\"%d\">", (int)sh.merges.size());
      for (auto& m : sh.merges) x += "<mergeCell ref=\"" + U8(CellName(m.r1, m.c1) + L":" + CellName(m.r2, m.c2)) + "\"/>";
      x += "</mergeCells>";
    }
    // conditional formatting, grouped by range
    {
      std::vector<std::wstring> order;
      std::map<std::wstring, std::vector<int>> groups;
      for (size_t i = 0; i < sh.condFmts.size(); i++) {
        std::wstring sq = SqrefText(sh.condFmts[i].ranges);
        if (sq.empty()) continue;
        if (!groups.count(sq)) order.push_back(sq);
        groups[sq].push_back((int)i);
      }
      for (auto& sq : order) {
        x += "<conditionalFormatting sqref=\"" + XmlEsc(sq) + "\">";
        for (int i : groups[sq]) {
          const CfRule& r = sh.condFmts[i];
          std::string tl = U8(CellName(r.ranges[0].r1, r.ranges[0].c1));
          std::string head = FmtA("<cfRule priority=\"%d\"", std::max(1, r.priority));
          if (dxfIds[si][i] >= 0) head += FmtA(" dxfId=\"%d\"", dxfIds[si][i]);
          if (r.stopIfTrue) head += " stopIfTrue=\"1\"";
          auto fm = [&](const std::wstring& f) { return "<formula>" + XmlEsc(FormulaToFile(f)) + "</formula>"; };
          std::string qt;
          for (wchar_t ch : r.f1) { if (ch == L'"') qt += "\"\""; else qt += U8(std::wstring(1, ch)); }
          std::string lit = "\"" + qt + "\"";
          switch (r.type) {
            case CFR_CELL:
              x += head + " type=\"cellIs\" operator=\"" + kCfOps[std::max(0, std::min(7, r.op))] + "\">" + fm(r.f1);
              if (r.op == CFO_BETWEEN || r.op == CFO_NOTBETWEEN) x += fm(r.f2);
              x += "</cfRule>";
              break;
            case CFR_TEXT: {
              static const char* tt[] = {"containsText", "notContainsText", "beginsWith", "endsWith"};
              int op = std::max(0, std::min(3, r.op));
              std::string f = op == 0 ? "NOT(ISERROR(SEARCH(" + lit + "," + tl + ")))" : op == 1 ? "ISERROR(SEARCH(" + lit + "," + tl + "))"
                              : op == 2 ? "LEFT(" + tl + ",LEN(" + lit + "))=" + lit : "RIGHT(" + tl + ",LEN(" + lit + "))=" + lit;
              x += head + " type=\"" + tt[op] + "\" operator=\"" + (op == 0 ? "containsText" : op == 1 ? "notContains" : tt[op]) + "\" text=\"" + XmlEsc(r.f1) + "\"><formula>" + XmlEsc(f) + "</formula></cfRule>";
              break;
            }
            case CFR_DUP: x += head + " type=\"duplicateValues\"/>"; break;
            case CFR_UNIQUE: x += head + " type=\"uniqueValues\"/>"; break;
            case CFR_TOP: x += head + FmtA(" type=\"top10\" rank=\"%d\"", std::max(1, r.rank)) + (r.percent ? " percent=\"1\"" : "") + (r.bottom ? " bottom=\"1\"" : "") + "/>"; break;
            case CFR_AVERAGE: x += head + " type=\"aboveAverage\"" + (r.bottom ? " aboveAverage=\"0\"" : "") + "/>"; break;
            case CFR_EXPR: x += head + " type=\"expression\">" + fm(r.f1) + "</cfRule>"; break;
            case CFR_BLANK: x += head + " type=\"containsBlanks\"><formula>LEN(TRIM(" + tl + "))=0</formula></cfRule>"; break;
            case CFR_NOTBLANK: x += head + " type=\"notContainsBlanks\"><formula>LEN(TRIM(" + tl + "))&gt;0</formula></cfRule>"; break;
            case CFR_SCALE: case CFR_BAR: {
              static const char* vtn[] = {"min", "max", "num", "percent", "percentile"};
              bool bar = r.type == CFR_BAR;
              int n = bar ? 2 : std::max(2, std::min(3, r.points));
              x += head + (bar ? " type=\"dataBar\"><dataBar>" : " type=\"colorScale\"><colorScale>");
              for (int k = 0; k < n; k++) {
                int idx = (!bar && n == 2 && k == 1) ? 2 : k;
                if (bar && k == 1) idx = 1;
                int t = r.vt[idx];
                x += std::string("<cfvo type=\"") + vtn[std::max(0, std::min(4, t))] + "\"";
                if (t >= 2) x += FmtA(" val=\"%g\"", r.vv[idx]);
                x += "/>";
              }
              if (bar) x += "<color rgb=\"FF" + U8(ColorHex((COLORREF)r.colors[0])) + "\"/></dataBar></cfRule>";
              else {
                for (int k = 0; k < n; k++) x += "<color rgb=\"FF" + U8(ColorHex((COLORREF)r.colors[n == 2 && k == 1 ? 2 : k])) + "\"/>";
                x += "</colorScale></cfRule>";
              }
              break;
            }
          }
        }
        x += "</conditionalFormatting>";
      }
    }
    // data validation
    if (!sh.validations.empty()) {
      x += FmtA("<dataValidations count=\"%d\">", (int)sh.validations.size());
      for (auto& v : sh.validations) {
        x += "<dataValidation";
        if (v.type != DV_ANY) x += std::string(" type=\"") + kDvTypes[std::max(0, std::min(7, v.type))] + "\"";
        if (v.errStyle) x += std::string(" errorStyle=\"") + (v.errStyle == 1 ? "warning" : "information") + "\"";
        if (v.type != DV_LIST && v.type != DV_CUSTOM && v.type != DV_ANY && v.op != CFO_BETWEEN) x += std::string(" operator=\"") + kCfOps[std::max(0, std::min(7, v.op))] + "\"";
        if (v.allowBlank) x += " allowBlank=\"1\"";
        if (v.type == DV_LIST && !v.inCellDropdown) x += " showDropDown=\"1\"";
        if (v.showPrompt) x += " showInputMessage=\"1\"";
        if (v.showError) x += " showErrorMessage=\"1\"";
        if (!v.errTitle.empty()) x += " errorTitle=\"" + XmlEsc(v.errTitle) + "\"";
        if (!v.error.empty()) x += " error=\"" + XmlEsc(v.error) + "\"";
        if (!v.promptTitle.empty()) x += " promptTitle=\"" + XmlEsc(v.promptTitle) + "\"";
        if (!v.prompt.empty()) x += " prompt=\"" + XmlEsc(v.prompt) + "\"";
        x += " sqref=\"" + XmlEsc(SqrefText(v.ranges)) + "\">";
        if (!v.f1.empty()) x += "<formula1>" + XmlEsc(FormulaToFile(v.f1)) + "</formula1>";
        if (!v.f2.empty() && (v.op == CFO_BETWEEN || v.op == CFO_NOTBETWEEN) && v.type != DV_LIST && v.type != DV_CUSTOM) x += "<formula2>" + XmlEsc(FormulaToFile(v.f2)) + "</formula2>";
        x += "</dataValidation>";
      }
      x += "</dataValidations>";
    }
    const PrintSetup& ps = sh.print;
    if (ps.gridLines || ps.headings || ps.centerH) {
      x += "<printOptions";
      if (ps.centerH) x += " horizontalCentered=\"1\"";
      if (ps.headings) x += " headings=\"1\"";
      if (ps.gridLines) x += " gridLines=\"1\"";
      x += "/>";
    }
    x += "<pageMargins left=\"0.7\" right=\"0.7\" top=\"0.75\" bottom=\"0.75\" header=\"0.3\" footer=\"0.3\"/>";
    x += FmtA("<pageSetup paperSize=\"%d\"", ps.paper > 0 ? ps.paper : 9);
    if (ps.scale != 100 && !ps.fitToPage) x += FmtA(" scale=\"%d\"", ps.scale);
    if (ps.fitToPage) x += FmtA(" fitToWidth=\"%d\" fitToHeight=\"%d\"", ps.fitW, ps.fitH);
    if (ps.orientation) x += std::string(" orientation=\"") + (ps.orientation == 2 ? "landscape" : "portrait") + "\"";
    x += "/>";
    if (ps.repeatR1 >= 0 && ps.repeatR2 >= ps.repeatR1)
      definedNames += FmtA("<definedName name=\"_xlnm.Print_Titles\" localSheetId=\"%d\">", (int)si) + XmlEsc(qname + Fmt(L"!$%d:$%d", ps.repeatR1 + 1, ps.repeatR2 + 1)) + "</definedName>";
    // drawing (charts) and comments
    std::string rels;
    int relId = 0;
    if (!sh.charts.empty()) {
      int dn = ++nDrawing;
      std::string dr = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<xdr:wsDr xmlns:xdr=\"http://schemas.openxmlformats.org/drawingml/2006/spreadsheetDrawing\" "
                       "xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\">";
      std::string drRels = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">";
      for (size_t k = 0; k < sh.charts.size(); k++) {
        const Chart& ch = sh.charts[k];
        int cn = ++nChart;
        z.Add(FmtA("xl/charts/chart%d.xml", cn), WriteChartXml(wb, (int)si, ch));
        extraCt += FmtA("<Override PartName=\"/xl/charts/chart%d.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.drawingml.chart+xml\"/>", cn);
        drRels += FmtA("<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/chart\" Target=\"../charts/chart%d.xml\"/>", (int)k + 1, cn);
        long long x0, y0;
        sh.ChartRect(ch, x0, y0);
        Chart end;
        sh.SetChartPos(end, x0 + ch.w, y0 + ch.h);
        dr += FmtA("<xdr:twoCellAnchor editAs=\"oneCell\"><xdr:from><xdr:col>%d</xdr:col><xdr:colOff>%lld</xdr:colOff><xdr:row>%d</xdr:row><xdr:rowOff>%lld</xdr:rowOff></xdr:from>",
                   ch.col, (long long)ch.dx * 9525, ch.row, (long long)ch.dy * 9525);
        dr += FmtA("<xdr:to><xdr:col>%d</xdr:col><xdr:colOff>%lld</xdr:colOff><xdr:row>%d</xdr:row><xdr:rowOff>%lld</xdr:rowOff></xdr:to>", end.col, (long long)end.dx * 9525, end.row,
                   (long long)end.dy * 9525);
        dr += FmtA("<xdr:graphicFrame macro=\"\"><xdr:nvGraphicFramePr><xdr:cNvPr id=\"%d\" name=\"Chart %d\"/><xdr:cNvGraphicFramePr/></xdr:nvGraphicFramePr>", (int)k + 2, (int)k + 1);
        dr += "<xdr:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/></xdr:xfrm><a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/chart\">";
        dr += FmtA("<c:chart xmlns:c=\"http://schemas.openxmlformats.org/drawingml/2006/chart\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" r:id=\"rId%d\"/>", (int)k + 1);
        dr += "</a:graphicData></a:graphic></xdr:graphicFrame><xdr:clientData/></xdr:twoCellAnchor>";
      }
      dr += "</xdr:wsDr>";
      drRels += "</Relationships>";
      z.Add(FmtA("xl/drawings/drawing%d.xml", dn), dr);
      z.Add(FmtA("xl/drawings/_rels/drawing%d.xml.rels", dn), drRels);
      extraCt += FmtA("<Override PartName=\"/xl/drawings/drawing%d.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.drawing+xml\"/>", dn);
      rels += FmtA("<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/drawing\" Target=\"../drawings/drawing%d.xml\"/>", ++relId, dn);
      x += FmtA("<drawing r:id=\"rId%d\"/>", relId);
    }
    if (!sh.comments.empty()) {
      int cn = ++nComments;
      std::vector<std::wstring> authors;
      std::string list;
      std::string vml = FmtA("<xml xmlns:v=\"urn:schemas-microsoft-com:vml\" xmlns:o=\"urn:schemas-microsoft-com:office:office\" xmlns:x=\"urn:schemas-microsoft-com:office:excel\">"
                             "<o:shapelayout v:ext=\"edit\"><o:idmap v:ext=\"edit\" data=\"%d\"/></o:shapelayout>"
                             "<v:shapetype id=\"_x0000_t202\" coordsize=\"21600,21600\" o:spt=\"202\" path=\"m,l,21600r21600,l21600,xe\"><v:stroke joinstyle=\"miter\"/>"
                             "<v:path gradientshapeok=\"t\" o:connecttype=\"rect\"/></v:shapetype>", cn);
      int shapeNo = 0;
      for (auto& kv : sh.comments) {
        int r = (int)(kv.first >> 20), c = (int)(kv.first & 0xFFFFF);
        const CellComment& cm = kv.second;
        int ai = -1;
        for (size_t a = 0; a < authors.size(); a++) if (authors[a] == cm.author) ai = (int)a;
        if (ai < 0) { authors.push_back(cm.author); ai = (int)authors.size() - 1; }
        list += "<comment ref=\"" + U8(CellName(r, c)) + FmtA("\" authorId=\"%d\"><text>", ai);
        if (!cm.author.empty()) list += "<r><rPr><b/><sz val=\"9\"/><color indexed=\"81\"/><rFont val=\"Tahoma\"/><family val=\"2\"/></rPr><t>" + XmlEsc(cm.author) + ":</t></r>";
        list += "<r><rPr><sz val=\"9\"/><color indexed=\"81\"/><rFont val=\"Tahoma\"/><family val=\"2\"/></rPr><t xml:space=\"preserve\">" + XmlEsc((cm.author.empty() ? L"" : L"\n") + cm.text) + "</t></r></text></comment>";
        vml += FmtA("<v:shape id=\"_x0000_s%d\" type=\"#_x0000_t202\" style=\"position:absolute;margin-left:59.25pt;margin-top:1.5pt;width:108pt;height:59.25pt;z-index:%d;visibility:%s\" "
                    "fillcolor=\"#ffffe1\" o:insetmode=\"auto\"><v:fill color2=\"#ffffe1\"/><v:shadow on=\"t\" color=\"black\" obscured=\"t\"/><v:path o:connecttype=\"none\"/>"
                    "<v:textbox style=\"mso-direction-alt:auto\"><div style=\"text-align:left\"></div></v:textbox><x:ClientData ObjectType=\"Note\"><x:MoveWithCells/><x:SizeWithCells/>"
                    "<x:Anchor>%d, 15, %d, 10, %d, 15, %d, 4</x:Anchor><x:AutoFill>False</x:AutoFill><x:Row>%d</x:Row><x:Column>%d</x:Column>%s</x:ClientData></v:shape>",
                    1024 * cn + 1 + shapeNo, shapeNo + 1, cm.visible ? "visible" : "hidden", c + 1, std::max(0, r - 1), c + 3, r + 3, r, c, cm.visible ? "<x:Visible/>" : "");
        shapeNo++;
      }
      vml += "</xml>";
      std::string cx = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<comments xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><authors>";
      for (auto& a : authors) cx += "<author>" + XmlEsc(a) + "</author>";
      cx += "</authors><commentList>" + list + "</commentList></comments>";
      z.Add(FmtA("xl/comments%d.xml", cn), cx);
      z.Add(FmtA("xl/drawings/vmlDrawing%d.vml", cn), vml);
      extraCt += FmtA("<Override PartName=\"/xl/comments%d.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.comments+xml\"/>", cn);
      rels += FmtA("<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/comments\" Target=\"../comments%d.xml\"/>", ++relId, cn);
      rels += FmtA("<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/vmlDrawing\" Target=\"../drawings/vmlDrawing%d.vml\"/>", ++relId, cn);
      x += FmtA("<legacyDrawing r:id=\"rId%d\"/>", relId);
    }
    x += "</worksheet>";
    sheetXml.push_back(x);
    sheetRels.push_back(rels.empty() ? "" : "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">" + rels + "</Relationships>");
  }
  std::string ct =
      "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
      "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>"
      "<Default Extension=\"vml\" ContentType=\"application/vnd.openxmlformats-officedocument.vmlDrawing\"/>"
      "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
      "<Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>"
      "<Override PartName=\"/xl/sharedStrings.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sharedStrings+xml\"/>"
      "<Override PartName=\"/docProps/core.xml\" ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/>"
      "<Override PartName=\"/docProps/app.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.extended-properties+xml\"/>";
  for (size_t i = 0; i < sheetXml.size(); i++)
    ct += FmtA("<Override PartName=\"/xl/worksheets/sheet%d.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>", (int)i + 1);
  ct += extraCt;
  if (anyDynamic) ct += "<Override PartName=\"/xl/metadata.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheetMetadata+xml\"/>";
  ct += "</Types>";
  z.Add("[Content_Types].xml", ct);
  z.Add("_rels/.rels",
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/>"
        "<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/extended-properties\" Target=\"docProps/app.xml\"/></Relationships>");
  std::string wbx = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
                    + FmtA("<bookViews><workbookView activeTab=\"%d\"/></bookViews><sheets>", wb.active);
  std::string wrels = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">";
  for (size_t i = 0; i < sheetXml.size(); i++) {
    std::string name = XmlEsc(wb.sheets[i].name.empty() ? Fmt(L"Sheet%d", (int)i + 1) : wb.sheets[i].name);
    wbx += FmtA("<sheet name=\"%s\" sheetId=\"%d\" r:id=\"rId%d\"/>", name.c_str(), (int)i + 1, (int)i + 1);
    wrels += FmtA("<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet%d.xml\"/>", (int)i + 1, (int)i + 1);
    z.Add(FmtA("xl/worksheets/sheet%d.xml", (int)i + 1), sheetXml[i]);
    if (!sheetRels[i].empty()) z.Add(FmtA("xl/worksheets/_rels/sheet%d.xml.rels", (int)i + 1), sheetRels[i]);
  }
  wbx += "</sheets>";
  if (!definedNames.empty()) wbx += "<definedNames>" + definedNames + "</definedNames>";
  wbx += "<calcPr calcId=\"191029\" fullCalcOnLoad=\"1\"/></workbook>";
  int n = (int)sheetXml.size();
  wrels += FmtA("<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>", n + 1);
  wrels += FmtA("<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/sharedStrings\" Target=\"sharedStrings.xml\"/>", n + 2);
  if (anyDynamic) {
    wrels += FmtA("<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/sheetMetadata\" Target=\"metadata.xml\"/>", n + 3);
    z.Add("xl/metadata.xml",
          "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<metadata xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
          "xmlns:xda=\"http://schemas.microsoft.com/office/spreadsheetml/2017/dynamicarray\"><metadataTypes count=\"1\"><metadataType name=\"XLDAPR\" minSupportedVersion=\"120000\" "
          "copy=\"1\" pasteAll=\"1\" pasteValues=\"1\" merge=\"1\" splitFirst=\"1\" rowColShift=\"1\" clearFormats=\"1\" clearComments=\"1\" assign=\"1\" coerce=\"1\" cellMeta=\"1\"/>"
          "</metadataTypes><futureMetadata name=\"XLDAPR\" count=\"1\"><bk><extLst><ext uri=\"{bdbb8cdc-fa1e-496e-a857-3c3f30c029c3}\"><xda:dynamicArrayProperties fDynamic=\"1\" fCollapsed=\"0\"/>"
          "</ext></extLst></bk></futureMetadata><cellMetadata count=\"1\"><bk><rc t=\"1\" v=\"0\"/></bk></cellMetadata></metadata>");
  }
  wrels += "</Relationships>";
  z.Add("xl/workbook.xml", wbx);
  z.Add("xl/_rels/workbook.xml.rels", wrels);
  z.Add("xl/styles.xml", styles);
  std::string ss = FmtA("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<sst xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" count=\"%d\" uniqueCount=\"%d\">", sstCount, (int)sst.size());
  for (auto& s : sst) ss += "<si><t xml:space=\"preserve\">" + XmlEsc(s) + "</t></si>";
  ss += "</sst>";
  z.Add("xl/sharedStrings.xml", ss);
  z.Add("docProps/core.xml", CorePropsXml(L"", L""));
  z.Add("docProps/app.xml", AppPropsXml("QCOM-SmartDesk Sheet"));
  return z.Finish();
}

// ------------------------------------------------------------------ CSV
bool ReadCsv(const bytes& data, Workbook& wb, const std::wstring& name) {
  wb = Workbook();
  std::wstring t = DecodeText(data);
  size_t firstLine = t.find_first_of(L"\r\n");
  std::wstring head = t.substr(0, firstLine);
  wchar_t delim = L',';
  size_t nc = std::count(head.begin(), head.end(), L','), nt = std::count(head.begin(), head.end(), L'\t'), ns = std::count(head.begin(), head.end(), L';');
  if (nt > nc && nt >= ns) delim = L'\t';
  else if (ns > nc) delim = L';';
  Sheet sh;
  sh.name = name.empty() ? L"Sheet1" : name;
  wb.sheets.push_back(sh);
  int r = 0, c = 0;
  std::wstring field;
  bool inq = false, quoted = false;
  auto flush = [&]() {
    if (!field.empty()) {
      double tmp;
      // quoted fields stay text, formulas from CSV are never executed
      bool literal = field[0] == L'=' || (quoted && ParseNumber(field, tmp, nullptr));
      wb.SetInput(0, r, c, literal ? L"'" + field : field);
    }
    field.clear();
    quoted = false;
  };
  for (size_t i = 0; i < t.size(); i++) {
    wchar_t ch = t[i];
    if (inq) {
      if (ch == L'"') { if (i + 1 < t.size() && t[i + 1] == L'"') { field += L'"'; i++; } else inq = false; }
      else field += ch;
      continue;
    }
    if (ch == L'"' && field.empty()) { inq = true; quoted = true; continue; }
    if (ch == delim) { flush(); c++; continue; }
    if (ch == L'\r' || ch == L'\n') {
      if (ch == L'\r' && i + 1 < t.size() && t[i + 1] == L'\n') i++;
      flush();
      r++; c = 0;
      continue;
    }
    field += ch;
  }
  flush();
  wb.Recalc();
  return true;
}

std::string WriteCsv(Workbook& wb, int sheet, wchar_t delim) {
  wb.Recalc();
  Sheet& sh = wb.sheets[sheet];
  int maxR, maxC;
  sh.UsedRange(maxR, maxC);
  std::wstring out;
  for (int r = 0; r <= maxR; r++) {
    for (int c = 0; c <= maxC; c++) {
      if (c) out += delim;
      const Value* pv = sh.ValueAt(r, c);
      if (!pv) continue;
      const Cell* cell = sh.Get(r, c);
      const std::wstring& fmt = wb.styles[cell ? cell->style : 0].fmt;
      std::wstring s = FormatValue(*pv, fmt);
      if (pv->t == Value::Num && Lower(fmt) == L"general") { wchar_t b[64]; swprintf(b, 64, L"%.15g", pv->n); s = b; }
      if (s.find_first_of(std::wstring(L"\"\r\n") + delim) != std::wstring::npos) {
        std::wstring q = L"\"";
        for (wchar_t ch : s) { if (ch == L'"') q += L"\"\""; else q += ch; }
        s = q + L"\"";
      }
      out += s;
    }
    out += L"\r\n";
  }
  return "\xEF\xBB\xBF" + U8(out);
}

}  // namespace qcsd
