// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// PresentationML (.pptx) import/export.
// Import keeps the slide masters, layouts and themes of the package verbatim (Deck::keep) and
// draws their decoration under the slides; export writes them back unchanged, so imported
// templates survive a round trip. Slides, notes, transitions and animations are regenerated.
#include "slides.h"
#include "../common/zip.h"
#include "../common/xml.h"
#include "../common/gfx.h"
#include <map>
#include <set>
#include <cmath>
#include <climits>
#include <algorithm>

namespace qcsd {
std::string CorePropsXml(const std::wstring& title, const std::wstring& author);
std::string AppPropsXml(const char* app);

namespace sl {
namespace {

struct Theme {
  std::map<std::string, COLORREF> colors;
  std::wstring major = L"Calibri Light", minor = L"Calibri";
};

struct PhInfo {
  bool has = false;
  long long x = 0, y = 0, cx = 0, cy = 0;
  int anchor = -1, size = 0, color = -1;
  bool bullet = false;
  int align = -1;
};

// Text defaults of a layout (from its master's txStyles and placeholders).
struct StyleCtx {
  std::map<std::string, PhInfo> layoutPh, masterPh;
  int titleSize = 4400, bodySize[9] = {3200, 2800, 2400, 2000, 2000, 2000, 2000, 2000, 2000}, otherSize = 1800;
  int titleColor = 0, bodyColor = 0;
  bool bodyBullets = true;
};

struct Ctx {
  ZipReader* z;
  Theme theme;
  std::map<std::string, std::string> rels;  // of the current part
  StyleCtx st;
  bool keepEmptyPh = false;
};

COLORREF ApplyMods(COLORREF c, const XmlNode* n) {
  double r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
  for (auto& m : n->children) {
    double v = m.attrNum("val", 100000) / 100000.0;
    if (m.is("lumMod")) { r *= v; g *= v; b *= v; }
    else if (m.is("lumOff")) { r += 255 * v; g += 255 * v; b += 255 * v; }
    else if (m.is("tint")) { r = r * v + 255 * (1 - v); g = g * v + 255 * (1 - v); b = b * v + 255 * (1 - v); }
    else if (m.is("shade")) { r *= v; g *= v; b *= v; }
  }
  auto cl = [](double x) { return (int)std::max(0.0, std::min(255.0, x + 0.5)); };
  return RGB(cl(r), cl(g), cl(b));
}

// Parses a colour choice element container (e.g. a:solidFill). Returns -1 if none.
int ColorIn(const XmlNode* fill, const Theme& th) {
  if (!fill) return -1;
  for (auto& c : fill->children) {
    COLORREF col;
    if (c.is("srgbClr") && ParseHex(c.attr("val"), col)) return (int)ApplyMods(col, &c);
    if (c.is("sysClr") && ParseHex(c.attr("lastClr", "000000"), col)) return (int)ApplyMods(col, &c);
    if (c.is("scrgbClr")) {
      auto f = [&](const char* a) { return (int)std::max(0.0, std::min(255.0, c.attrNum(a) / 100000.0 * 255 + 0.5)); };
      return (int)ApplyMods(RGB(f("r"), f("g"), f("b")), &c);
    }
    if (c.is("schemeClr")) {
      std::string v = c.attr("val");
      if (v == "bg1") v = "lt1";
      else if (v == "tx1") v = "dk1";
      else if (v == "bg2") v = "lt2";
      else if (v == "tx2") v = "dk2";
      auto it = th.colors.find(v);
      if (it != th.colors.end()) return (int)ApplyMods(it->second, &c);
      return v == "lt1" ? (int)RGB(255, 255, 255) : 0;
    }
    if (c.is("prstClr")) {
      std::string v = c.attr("val");
      static const std::map<std::string, COLORREF> pc = {{"black", RGB(0, 0, 0)}, {"white", RGB(255, 255, 255)}, {"red", RGB(255, 0, 0)},
                                                         {"green", RGB(0, 128, 0)}, {"blue", RGB(0, 0, 255)}, {"yellow", RGB(255, 255, 0)}};
      auto it = pc.find(v);
      if (it != pc.end()) return (int)ApplyMods(it->second, &c);
    }
  }
  return -1;
}

const char* kSchemeNames[12] = {"dk1", "lt1", "dk2", "lt2", "accent1", "accent2", "accent3", "accent4", "accent5", "accent6", "hlink", "folHlink"};

void ParseTheme(const std::string& xml, Theme& th) {
  XmlNode t;
  if (!ParseXml(xml, t)) return;
  if (auto cs = t.path("themeElements/clrScheme"))
    for (auto& c : cs->children) {
      XmlNode wrap;
      wrap.children = c.children;
      int col = ColorIn(&wrap, th);
      if (col >= 0) th.colors[c.local()] = (COLORREF)col;
    }
  if (auto f = t.path("themeElements/fontScheme/majorFont/latin")) th.major = U16(f->attr("typeface"));
  if (auto f = t.path("themeElements/fontScheme/minorFont/latin")) th.minor = U16(f->attr("typeface"));
}

std::wstring FontFace(const XmlNode* rpr, const Theme& th) {
  if (!rpr) return L"";
  const XmlNode* f = rpr->child("ea");
  const XmlNode* l = rpr->child("latin");
  std::string tf = l ? l->attr("typeface") : "";
  if (tf.empty() && f) tf = f->attr("typeface");
  if (tf == "+mj-lt" || tf == "+mj-ea") return th.major;
  if (tf == "+mn-lt" || tf == "+mn-ea") return th.minor;
  return U16(tf);
}

void Xfrm(const XmlNode* x, long long& ox, long long& oy, long long& cx, long long& cy) {
  if (!x) return;
  if (auto o = x->child("off")) { ox = (long long)o->attrNum("x"); oy = (long long)o->attrNum("y"); }
  if (auto e = x->child("ext")) { cx = (long long)e->attrNum("cx"); cy = (long long)e->attrNum("cy"); }
}

const XmlNode* PhNode(const XmlNode* sp) {
  for (auto nv : {"nvSpPr", "nvPicPr", "nvGraphicFramePr", "nvCxnSpPr"})
    if (auto n = sp->child(nv)) if (auto p = n->path("nvPr/ph")) return p;
  return nullptr;
}
std::string PhKey(const XmlNode* sp, std::string* typeOut) {
  const XmlNode* ph = PhNode(sp);
  if (!ph) return "";
  std::string type = ph->attr("type", "body");
  if (typeOut) *typeOut = type;
  return type;
}
std::string PhIdx(const XmlNode* sp) {
  const XmlNode* ph = PhNode(sp);
  return ph ? ph->attr("idx") : "";
}
const XmlNode* CNvPr(const XmlNode& sp) {
  for (auto nv : {"nvSpPr", "nvPicPr", "nvGraphicFramePr", "nvCxnSpPr", "nvGrpSpPr"})
    if (auto n = sp.child(nv)) if (auto c = n->child("cNvPr")) return c;
  return nullptr;
}

void CollectPh(const XmlNode& root, std::map<std::string, PhInfo>& out, const Theme& th) {
  const XmlNode* tree = root.path("cSld/spTree");
  if (!tree) return;
  for (auto& sp : tree->children) {
    std::string type;
    if (PhKey(&sp, &type).empty()) continue;
    PhInfo pi;
    const XmlNode* x = sp.path("spPr/xfrm");
    if (x) { pi.has = true; Xfrm(x, pi.x, pi.y, pi.cx, pi.cy); }
    if (auto bp = sp.path("txBody/bodyPr")) {
      std::string a = bp->attr("anchor");
      if (!a.empty()) pi.anchor = a == "ctr" ? 1 : a == "b" ? 2 : 0;
    }
    if (auto l1 = sp.path("txBody/lstStyle/lvl1pPr")) {
      if (auto d = l1->child("defRPr")) {
        pi.size = d->attrInt("sz");
        pi.color = ColorIn(d->child("solidFill"), th);
      }
      std::string al = l1->attr("algn");
      if (!al.empty()) pi.align = al == "ctr" ? 1 : al == "r" ? 2 : al == "just" ? 3 : 0;
    }
    std::string idx = PhIdx(&sp);
    if (!idx.empty() && !out.count("idx:" + idx)) out["idx:" + idx] = pi;
    if (!out.count(type)) out[type] = pi;
    if ((type == "title" || type == "ctrTitle") && !out.count("anytitle")) out["anytitle"] = pi;
  }
}

std::map<std::string, std::string> ReadRels(const ZipReader& z, const std::string& part) {
  std::map<std::string, std::string> m;
  if (part.empty()) return m;
  size_t sl = part.rfind('/');
  std::string dir = sl == std::string::npos ? "" : part.substr(0, sl);
  XmlNode r;
  if (ParseXml(z.ReadText(dir + "/_rels/" + part.substr(sl + 1) + ".rels"), r))
    for (auto x : r.all("Relationship")) {
      if (x->attr("TargetMode") == "External") continue;
      std::string target = ResolvePart(dir, x->attr("Target"));
      m[x->attr("Id")] = target;
      std::string type = x->attr("Type");
      std::string key = "type:" + type.substr(type.rfind('/') + 1);
      if (!m.count(key)) m[key] = target;
    }
  return m;
}

struct GroupXf {
  double sx = 1, sy = 1, ox = 0, oy = 0;  // child -> slide mapping
  long long MapX(long long x) const { return (long long)llround(ox + x * sx); }
  long long MapY(long long y) const { return (long long)llround(oy + y * sy); }
};

// solid / gradient fill of an spPr-like node
void ReadFill(const XmlNode* n, const Theme& th, int& fill, int& fill2, int& ang) {
  if (!n) return;
  if (n->child("noFill")) { fill = -1; return; }
  int c = ColorIn(n->child("solidFill"), th);
  if (c >= 0) { fill = c; fill2 = -1; return; }
  if (auto gf = n->child("gradFill")) {
    std::vector<const XmlNode*> gs;
    if (auto l = gf->child("gsLst")) gs = l->all("gs");
    if (!gs.empty()) {
      std::sort(gs.begin(), gs.end(), [](const XmlNode* a, const XmlNode* b) { return a->attrNum("pos") < b->attrNum("pos"); });
      XmlNode w;
      w.children = gs.front()->children;
      fill = ColorIn(&w, th);
      w.children = gs.back()->children;
      fill2 = gs.size() > 1 ? ColorIn(&w, th) : -1;
      if (fill2 == fill) fill2 = -1;
      ang = 5400000;
      if (auto lin = gf->child("lin")) ang = lin->attrInt("ang", 0);
    }
  }
}

void ReadTextBody(const XmlNode* tb, Shape& sh, Ctx& c, bool isBody) {
  if (!tb) return;
  if (auto bp = tb->child("bodyPr")) {
    std::string a = bp->attr("anchor");
    if (!a.empty()) sh.anchor = a == "ctr" ? 1 : a == "b" ? 2 : 0;
    if (auto na = bp->child("normAutofit")) { sh.fontScale = na->attrNum("fontScale", 100000) / 100000.0; sh.autofit = 1; }
    if (bp->child("spAutoFit")) sh.autofit = 2;
  }
  int lstSize = 0;
  if (auto l1 = tb->path("lstStyle/lvl1pPr/defRPr")) lstSize = l1->attrInt("sz");
  for (auto p : tb->all("p")) {
    TextPara para;
    const XmlNode* ppr = p->child("pPr");
    para.level = ppr ? ppr->attrInt("lvl") : 0;
    std::string al = ppr ? ppr->attr("algn") : "";
    para.align = al == "ctr" ? 1 : al == "r" ? 2 : al == "just" ? 3 : (al.empty() && (sh.phType == 3 || sh.phType == 4) ? 1 : 0);
    para.bullet = isBody && c.st.bodyBullets;
    if (ppr) {
      if (ppr->child("buNone")) para.bullet = false;
      if (ppr->child("buChar") || ppr->child("buAutoNum")) para.bullet = true;
    }
    for (auto& r : p->children) {
      if (r.is("r") || r.is("fld")) {
        TextRun tr;
        if (auto t = r.child("t")) tr.text = U16(t->text);
        const XmlNode* rp = r.child("rPr");
        if (rp) {
          tr.b = rp->attr("b") == "1" || rp->attr("b") == "true";
          tr.i = rp->attr("i") == "1" || rp->attr("i") == "true";
          tr.u = !rp->attr("u").empty() && rp->attr("u") != "none";
          tr.size = rp->attrInt("sz");
          tr.color = ColorIn(rp->child("solidFill"), c.theme);
          tr.font = FontFace(rp, c.theme);
        }
        if (!tr.size && lstSize) tr.size = lstSize;
        para.runs.push_back(tr);
      } else if (r.is("br")) {
        if (para.runs.empty()) para.runs.push_back(TextRun());
        para.runs.back().text += L'\v';
      }
    }
    if (para.runs.empty()) {
      TextRun e;
      if (auto ep = p->child("endParaRPr")) e.size = ep->attrInt("sz");
      para.runs.push_back(e);
    }
    sh.paras.push_back(para);
  }
}

void ReadTree(const XmlNode& tree, std::vector<Shape>& out, Ctx& c, const GroupXf& gx);

int LnColor(const XmlNode* ln, const Theme& th) {
  if (!ln) return -2;
  if (ln->child("noFill")) return -1;
  int col = ColorIn(ln->child("solidFill"), th);
  return col >= 0 ? col : -2;
}

void ReadTable(const XmlNode& gf, std::vector<Shape>& out, Ctx& c, const GroupXf& gx) {
  std::vector<const XmlNode*> v;
  gf.descendants("tbl", v);
  if (v.empty()) return;
  const XmlNode* tbl = v.front();
  Shape sh;
  sh.kind = Kind::Table;
  if (auto cn = CNvPr(gf)) { sh.id = cn->attrInt("id"); sh.name = U16(cn->attr("name")); }
  long long ox = 0, oy = 0, cx = 0, cy = 0;
  Xfrm(gf.child("xfrm"), ox, oy, cx, cy);
  Table& t = sh.table;
  if (auto pr = tbl->child("tblPr")) {
    auto on = [&](const char* a) { std::string s = pr->attr(a); return s == "1" || s == "true"; };
    t.firstRow = on("firstRow"); t.bandRow = on("bandRow"); t.firstCol = on("firstCol"); t.lastRow = on("lastRow"); t.lastCol = on("lastCol"); t.bandCol = on("bandCol");
    if (auto id = pr->child("tableStyleId")) t.styleId = id->text;
    else t.styleId = "";
  }
  if (auto g = tbl->child("tblGrid")) for (auto gc : g->all("gridCol")) t.cols.push_back((long long)(gc->attrNum("w") * gx.sx));
  for (auto tr : tbl->all("tr")) {
    t.rows.push_back((long long)(tr->attrNum("h", 370840) * gx.sy));
    std::vector<TableCell> row;
    for (auto tc : tr->all("tc")) {
      TableCell cell;
      cell.gridSpan = std::max(1, tc->attrInt("gridSpan", 1));
      cell.rowSpan = std::max(1, tc->attrInt("rowSpan", 1));
      cell.hMerge = tc->attr("hMerge") == "1" || tc->attr("hMerge") == "true";
      cell.vMerge = tc->attr("vMerge") == "1" || tc->attr("vMerge") == "true";
      if (auto tp = tc->child("tcPr")) {
        std::string a = tp->attr("anchor");
        cell.anchor = a == "ctr" ? 1 : a == "b" ? 2 : 0;
        if (tp->child("noFill")) cell.fill = -1;
        else { int f = ColorIn(tp->child("solidFill"), c.theme); if (f >= 0) cell.fill = f; }
        cell.bL = LnColor(tp->child("lnL"), c.theme);
        cell.bR = LnColor(tp->child("lnR"), c.theme);
        cell.bT = LnColor(tp->child("lnT"), c.theme);
        cell.bB = LnColor(tp->child("lnB"), c.theme);
      }
      Shape tmp;
      ReadTextBody(tc->child("txBody"), tmp, c, false);
      for (auto& p : tmp.paras) p.bullet = false;
      cell.paras = tmp.paras;
      row.push_back(cell);
    }
    t.cells.push_back(row);
  }
  // normalise: every row has Cols() cells
  for (auto& row : t.cells) row.resize(t.cols.size());
  if (t.cols.empty() || t.rows.empty()) return;
  sh.x = gx.MapX(ox); sh.y = gx.MapY(oy);
  long long w = 0, h = 0;
  for (auto x : t.cols) w += x;
  for (auto x : t.rows) h += x;
  sh.cx = w; sh.cy = std::max(h, (long long)(cy * gx.sy));
  out.push_back(sh);
}

void ReadShape(const XmlNode& sp, std::vector<Shape>& out, Ctx& c, const GroupXf& gx) {
  Shape sh;
  std::string type;
  std::string key = PhKey(&sp, &type);
  std::string idx = PhIdx(&sp);
  if (!key.empty()) {
    sh.phType = (type == "title") ? 1 : (type == "ctrTitle") ? 3 : (type == "subTitle") ? 4 : (type == "body" || type == "obj") ? 2 : 5;
    const XmlNode* ph = PhNode(&sp);
    sh.phName = ph->attr("type", "obj");
    sh.phIdx = idx;
  }
  if (auto cn = CNvPr(sp)) { sh.name = U16(cn->attr("name")); sh.id = cn->attrInt("id"); }
  const XmlNode* spPr = sp.child("spPr");
  const XmlNode* xf = spPr ? spPr->child("xfrm") : nullptr;
  PhInfo inh;
  if (!key.empty()) {
    auto look = [&](std::map<std::string, PhInfo>& m) -> PhInfo* {
      if (!idx.empty() && m.count("idx:" + idx)) return &m["idx:" + idx];
      if (m.count(type)) return &m[type];
      if ((type == "title" || type == "ctrTitle") && m.count("anytitle")) return &m["anytitle"];
      if (type == "obj" && m.count("body")) return &m["body"];
      return nullptr;
    };
    PhInfo* lp = look(c.st.layoutPh);
    PhInfo* mp = look(c.st.masterPh);
    if (lp && lp->has) inh = *lp; else if (mp && mp->has) inh = *mp;
    if (lp && !lp->size && mp) inh.size = mp->size;
    else if (lp) inh.size = lp->size;
    if (lp && lp->anchor >= 0) inh.anchor = lp->anchor; else if (mp) inh.anchor = mp->anchor;
    if (lp && lp->color >= 0) inh.color = lp->color; else if (mp && mp->color >= 0) inh.color = mp->color;
  }
  long long x = inh.x, y = inh.y, cx = inh.cx, cy = inh.cy;
  if (xf) {
    Xfrm(xf, x, y, cx, cy);
    sh.rot = xf->attrInt("rot");
    sh.flipH = xf->attr("flipH") == "1";
    sh.flipV = xf->attr("flipV") == "1";
  }
  if (cx == 0 && cy == 0 && key.empty() && !sp.is("cxnSp")) return;
  sh.x = gx.MapX(x); sh.y = gx.MapY(y); sh.cx = (long long)(cx * gx.sx); sh.cy = (long long)(cy * gx.sy);
  bool isTitle = sh.phType == 1 || sh.phType == 3;
  bool isBody = sh.phType == 2;
  sh.defSize = isTitle ? c.st.titleSize : isBody ? c.st.bodySize[0] : (sh.phType == 4 ? 2400 : c.st.otherSize);
  if (inh.size) sh.defSize = inh.size;
  sh.defColor = isTitle ? c.st.titleColor : isBody ? c.st.bodyColor : 0;
  if (inh.color >= 0) sh.defColor = inh.color;
  sh.anchor = isTitle && sh.phType == 1 ? 1 : 0;
  if (sh.phType == 3) sh.anchor = 2;
  if (inh.anchor >= 0) sh.anchor = inh.anchor;
  // geometry
  std::string prst = "rect";
  bool custom = false;
  if (spPr) {
    if (auto g = spPr->child("prstGeom")) {
      prst = g->attr("prst");
      if (auto av = g->child("avLst"))
        for (auto gd : av->all("gd")) {
          std::string f = gd->attr("fmla");
          if (f.rfind("val ", 0) == 0) sh.adj.push_back({gd->attr("name"), atoi(f.c_str() + 4)});
        }
    } else if (spPr->child("custGeom")) custom = true;
    ReadFill(spPr, c.theme, sh.fill, sh.fill2, sh.gradAng);
    if (auto ln = spPr->child("ln")) {
      if (!ln->child("noFill")) sh.line = ColorIn(ln->child("solidFill"), c.theme);
      sh.lineW = ln->attrInt("w", 12700);
    }
    if (auto ef = spPr->child("effectLst")) if (ef->child("outerShdw")) sh.shadow = true;
  }
  // style reference fills (shapes drawn from the theme)
  if (auto st = sp.child("style")) {
    if (sh.fill < 0 && spPr && !spPr->child("noFill") && !spPr->child("solidFill") && !spPr->child("gradFill")) if (auto fr = st->child("fillRef")) if (fr->attrInt("idx") > 0) sh.fill = ColorIn(fr, c.theme);
    bool lnNone = spPr && spPr->child("ln") && spPr->child("ln")->child("noFill");
    if (sh.line < 0 && !lnNone) if (auto lr = st->child("lnRef")) if (lr->attrInt("idx") > 0) sh.line = ColorIn(lr, c.theme);
    if (auto fo = st->child("fontRef")) { int fc = ColorIn(fo, c.theme); if (fc >= 0) sh.defColor = fc; }
  }
  if (sp.is("cxnSp")) sh.kind = Kind::Line;
  else if (custom) sh.kind = (sh.fill >= 0 || sh.line >= 0) ? Kind::Rect : Kind::Text;
  else if (prst == "rect") sh.kind = (sh.fill >= 0 || sh.line >= 0) ? Kind::Rect : Kind::Text;
  else sh.kind = PresetKind(prst);
  if (sh.kind == Kind::Text && spPr && spPr->child("effectLst") && sh.shadow && sh.fill < 0) sh.shadow = false;
  ReadTextBody(sp.child("txBody"), sh, c, isBody);
  // empty footer / date / number placeholders show nothing; empty content placeholders stay (prompt in the editor)
  if (!c.keepEmptyPh && sh.phType == 5 && !sh.HasText() && (type == "dt" || type == "ftr" || type == "sldNum")) return;
  out.push_back(sh);
}

bool ReadImage(Ctx& c, const std::string& rid, bytes& img, std::string* ext) {
  auto it = c.rels.find(rid);
  if (it == c.rels.end()) return false;
  if (!c.z->Read(it->second, img)) return false;
  std::string e = SniffImageExt(img);
  if (e != "png" && e != "jpeg") {
    auto bmp = LoadImageBytes(img);
    if (!bmp) return false;
    bytes png;
    EncodeImage(bmp.get(), L"image/png", png);
    img.swap(png);
    e = "png";
  }
  if (ext) *ext = e;
  return true;
}

void ReadPic(const XmlNode& pic, std::vector<Shape>& out, Ctx& c, const GroupXf& gx) {
  std::vector<const XmlNode*> blips;
  pic.descendants("blip", blips);
  if (blips.empty()) return;
  Shape sh;
  sh.kind = Kind::Picture;
  if (!ReadImage(c, blips[0]->attr("embed"), sh.image, &sh.imageExt)) return;
  if (auto sr = pic.path("blipFill/srcRect")) {
    sh.crop[0] = sr->attrInt("l"); sh.crop[1] = sr->attrInt("t"); sh.crop[2] = sr->attrInt("r"); sh.crop[3] = sr->attrInt("b");
  }
  long long x = 0, y = 0, cx = 0, cy = 0;
  const XmlNode* xf = pic.path("spPr/xfrm");
  Xfrm(xf, x, y, cx, cy);
  if (xf) { sh.rot = xf->attrInt("rot"); sh.flipH = xf->attr("flipH") == "1"; sh.flipV = xf->attr("flipV") == "1"; }
  if (cx == 0 || cy == 0) {
    std::string type;
    if (!PhKey(&pic, &type).empty()) {
      std::string idx = PhIdx(&pic);
      auto& m = c.st.layoutPh;
      PhInfo* p = (!idx.empty() && m.count("idx:" + idx)) ? &m["idx:" + idx] : m.count(type) ? &m[type] : nullptr;
      if (p) { x = p->x; y = p->y; cx = p->cx; cy = p->cy; }
    }
  }
  if (auto spPr = pic.child("spPr")) {
    if (auto ln = spPr->child("ln")) { if (!ln->child("noFill")) sh.line = ColorIn(ln->child("solidFill"), c.theme); sh.lineW = ln->attrInt("w", 12700); }
    if (auto ef = spPr->child("effectLst")) if (ef->child("outerShdw")) sh.shadow = true;
  }
  sh.x = gx.MapX(x); sh.y = gx.MapY(y); sh.cx = (long long)(cx * gx.sx); sh.cy = (long long)(cy * gx.sy);
  if (auto nv = pic.path("nvPicPr/cNvPr")) { sh.name = U16(nv->attr("name")); sh.id = nv->attrInt("id"); }
  if (const XmlNode* ph = PhNode(&pic)) { sh.phName = ph->attr("type", "obj"); sh.phIdx = ph->attr("idx"); sh.phType = 5; }
  out.push_back(sh);
}

void ReadTree(const XmlNode& tree, std::vector<Shape>& out, Ctx& c, const GroupXf& gx) {
  for (auto& n : tree.children) {
    if (n.is("sp") || n.is("cxnSp")) ReadShape(n, out, c, gx);
    else if (n.is("pic")) ReadPic(n, out, c, gx);
    else if (n.is("graphicFrame")) ReadTable(n, out, c, gx);
    else if (n.is("grpSp")) {
      const XmlNode* x = n.path("grpSpPr/xfrm");
      GroupXf g = gx;
      if (x) {
        long long ox = 0, oy = 0, cx = 1, cy = 1, chx = 0, chy = 0, chcx = 1, chcy = 1;
        Xfrm(x, ox, oy, cx, cy);
        if (auto o = x->child("chOff")) { chx = (long long)o->attrNum("x"); chy = (long long)o->attrNum("y"); }
        if (auto e = x->child("chExt")) { chcx = std::max(1LL, (long long)e->attrNum("cx")); chcy = std::max(1LL, (long long)e->attrNum("cy")); }
        double sx = chcx > 1 ? (double)cx / chcx : 1, sy = chcy > 1 ? (double)cy / chcy : 1;
        GroupXf inner;
        inner.sx = gx.sx * sx;
        inner.sy = gx.sy * sy;
        inner.ox = gx.ox + gx.sx * (ox - chx * sx);
        inner.oy = gx.oy + gx.sy * (oy - chy * sy);
        g = inner;
      }
      Shape grp;
      grp.kind = Kind::Group;
      if (auto cn = CNvPr(n)) { grp.id = cn->attrInt("id"); grp.name = U16(cn->attr("name")); }
      ReadTree(n, grp.kids, c, g);
      if (grp.kids.empty()) continue;
      long long l = LLONG_MAX, t = LLONG_MAX, r = LLONG_MIN, b = LLONG_MIN;
      for (auto& k : grp.kids) { l = std::min(l, k.x); t = std::min(t, k.y); r = std::max(r, k.x + k.cx); b = std::max(b, k.y + k.cy); }
      grp.x = l; grp.y = t; grp.cx = r - l; grp.cy = b - t;
      out.push_back(std::move(grp));
    } else if (n.is("AlternateContent")) {
      if (auto ch = n.child("Choice")) ReadTree(*ch, out, c, gx);
    }
  }
}

// Background of a slide / layout / master. Returns false when the part has none.
bool ReadBg(const XmlNode& root, Ctx& c, Slide& s) {
  if (auto bg = root.path("cSld/bg/bgPr")) {
    if (auto bf = bg->child("blipFill")) {
      if (auto bl = bf->child("blip")) {
        bytes img;
        if (ReadImage(c, bl->attr("embed"), img, nullptr)) { s.bgImage = img; return true; }
      }
    }
    int f = -1, f2 = -1, ang = 5400000;
    ReadFill(bg, c.theme, f, f2, ang);
    if (f >= 0) { s.bg = f; s.bg2 = f2; s.bgAng = ang; return true; }
    return false;
  }
  if (auto br = root.path("cSld/bg/bgRef")) {
    int col = ColorIn(br, c.theme);
    if (col >= 0) { s.bg = col; return true; }
  }
  return false;
}

void ReadTxStyles(const XmlNode& mas, Ctx& c) {
  if (auto ts = mas.child("txStyles")) {
    if (auto t = ts->path("titleStyle/lvl1pPr/defRPr")) { c.st.titleSize = t->attrInt("sz", 4400); int col = ColorIn(t->child("solidFill"), c.theme); if (col >= 0) c.st.titleColor = col; }
    if (auto b = ts->child("bodyStyle")) {
      for (int l = 0; l < 9; l++) if (auto d = b->path(FmtA("lvl%dpPr/defRPr", l + 1).c_str())) c.st.bodySize[l] = d->attrInt("sz", c.st.bodySize[l]);
      if (auto d = b->path("lvl1pPr/defRPr")) { int col = ColorIn(d->child("solidFill"), c.theme); if (col >= 0) c.st.bodyColor = col; }
      if (auto l1 = b->child("lvl1pPr")) c.st.bodyBullets = !l1->child("buNone");
    }
    if (auto o = ts->path("otherStyle/lvl1pPr/defRPr")) c.st.otherSize = o->attrInt("sz", 1800);
  }
}

// ---------------------------------------------------------------- transitions / timing
bool BaseEffect(const XmlNode* tn) {
  for (auto& e : tn->children) if (e.name.rfind("p:", 0) == 0 && !e.is("sndAc") && !e.is("extLst")) return true;
  return false;
}

void ReadTransition(const XmlNode& sx, Slide& s) {
  const XmlNode* tn = sx.child("transition");
  const XmlNode* durFrom = nullptr;
  for (auto& n : sx.children)
    if (!tn && n.is("AlternateContent")) {
      // the p14 choice carries the exact duration; its effect may be a p14 one we do not know
      const XmlNode* ch = n.child("Choice") ? n.child("Choice")->child("transition") : nullptr;
      const XmlNode* fb = n.child("Fallback") ? n.child("Fallback")->child("transition") : nullptr;
      if (ch && (BaseEffect(ch) || !fb)) tn = ch;
      else if (fb) { tn = fb; durFrom = ch; }
    }
  if (!tn) return;
  Transition& t = s.trans;
  std::string spd = tn->attr("spd", "fast");
  t.dur = spd == "slow" ? 1000 : spd == "med" ? 750 : 500;
  if (tn->hasAttr("dur")) t.dur = tn->attrInt("dur");
  else if (durFrom && durFrom->hasAttr("dur")) t.dur = durFrom->attrInt("dur");
  t.advClick = tn->attr("advClick", "1") != "0";
  if (tn->hasAttr("advTm")) t.advAfter = tn->attrInt("advTm");
  auto dir4 = [](const std::string& d, int def) { return d == "l" ? 0 : d == "u" ? 1 : d == "r" ? 2 : d == "d" ? 3 : def; };
  for (auto& e : tn->children) {
    std::string n = e.local();
    if (n == "fade") t.type = TR_FADE;
    else if (n == "push") { t.type = TR_PUSH; t.dir = dir4(e.attr("dir", "l"), 0); }
    else if (n == "wipe") { t.type = TR_WIPE; t.dir = dir4(e.attr("dir", "l"), 0); }
    else if (n == "cover") { t.type = TR_COVER; t.dir = dir4(e.attr("dir", "l").substr(0, 1), 0); }
    else if (n == "pull") { t.type = TR_UNCOVER; t.dir = dir4(e.attr("dir", "l").substr(0, 1), 0); }
    else if (n == "split") { t.type = TR_SPLIT; t.dir = (e.attr("orient", "horz") == "vert" ? 0 : 2) + (e.attr("dir", "out") == "in" ? 1 : 0); }
    else if (n == "zoom") { t.type = TR_ZOOM; t.dir = e.attr("dir", "in") == "out" ? 1 : 0; }
    else if (n == "cut") t.type = TR_CUT;
    else if (n == "dissolve" || n == "randomBar" || n == "circle" || n == "diamond" || n == "plus" || n == "wedge" || n == "wheel" || n == "newsflash" || n == "random" || n == "blinds" || n == "checker" || n == "comb" || n == "strips") t.type = TR_FADE;
    else if (n == "sndAc" || n == "extLst") continue;
    else t.type = TR_FADE;  // p14 / p15 effects we cannot play: fade instead
    if (t.type != TR_NONE) break;
  }
  if (t.type == TR_NONE && tn->children.empty()) t.type = TR_NONE;
}

int MaxDur(const XmlNode& n) {
  int m = 0;
  std::vector<const XmlNode*> v;
  n.descendants("cTn", v);
  for (auto c : v) {
    std::string d = c->attr("dur");
    if (!d.empty() && d != "indefinite") m = std::max(m, atoi(d.c_str()));
  }
  return m;
}

int CondDelay(const XmlNode* ctn) {
  if (!ctn) return 0;
  if (auto st = ctn->child("stCondLst"))
    for (auto c : st->all("cond")) {
      std::string d = c->attr("delay");
      if (!d.empty() && d != "indefinite") return atoi(d.c_str());
    }
  return 0;
}

// Effects without a native equivalent are played as the closest basic effect, judged by their behaviours.
int ClassifyEffect(const XmlNode& ec, int sub) {
  (void)sub;
  std::vector<const XmlNode*> v;
  ec.descendants("animEffect", v);
  for (auto e : v) if (e->attr("filter").find("wipe") != std::string::npos) return AE_WIPE;
  std::vector<const XmlNode*> names;
  ec.descendants("attrName", names);
  bool size = false, pos = false;
  for (auto n : names) {
    if (n->text == "ppt_w" || n->text == "ppt_h" || n->text == "style.scale" || n->text == "ScaleX") size = true;
    if (n->text == "ppt_x" || n->text == "ppt_y") pos = true;
  }
  if (size) return AE_ZOOM;
  if (pos) return AE_FLY;
  if (!v.empty()) return AE_FADE;
  std::vector<const XmlNode*> other;
  ec.descendants("anim", other);
  ec.descendants("animScale", other);
  ec.descendants("animRot", other);
  ec.descendants("animMotion", other);
  return other.empty() ? AE_APPEAR : AE_FADE;
}
int EffectDir(const XmlNode& ec, int effect) {
  if (effect == AE_WIPE) {
    std::vector<const XmlNode*> v;
    ec.descendants("animEffect", v);
    for (auto e : v) {
      std::string f = e->attr("filter");
      if (f.find("(down)") != std::string::npos) return 1;
      if (f.find("(left)") != std::string::npos) return 2;
      if (f.find("(right)") != std::string::npos) return 8;
      if (f.find("(up)") != std::string::npos) return 4;
    }
    return 4;
  }
  std::vector<const XmlNode*> tav;
  ec.descendants("strVal", tav);
  for (auto t : tav) {
    std::string v = t->attr("val");
    if (v.rfind("0-", 0) == 0 && v.find("ppt_h") != std::string::npos) return 1;
    if (v.rfind("1+", 0) == 0 && v.find("ppt_w") != std::string::npos) return 2;
    if (v.rfind("0-", 0) == 0 && v.find("ppt_w") != std::string::npos) return 8;
  }
  return 4;
}

void ReadTiming(const XmlNode& sx, Slide& s) {
  const XmlNode* tm = sx.child("timing");
  if (!tm) return;
  std::vector<const XmlNode*> ctns;
  tm->descendants("cTn", ctns);
  const XmlNode* main = nullptr;
  for (auto c : ctns) if (c->attr("nodeType") == "mainSeq") { main = c; break; }
  if (!main) return;
  const XmlNode* lst = main->child("childTnLst");
  if (!lst) return;
  for (auto clickPar : lst->all("par")) {
    const XmlNode* cc = clickPar->child("cTn");
    if (!cc || !cc->child("childTnLst")) continue;
    for (auto subPar : cc->child("childTnLst")->all("par")) {
      const XmlNode* sc = subPar->child("cTn");
      if (!sc || !sc->child("childTnLst")) continue;
      for (auto effPar : sc->child("childTnLst")->all("par")) {
        const XmlNode* ec = effPar->child("cTn");
        if (!ec) continue;
        std::string cls = ec->attr("presetClass");
        if (cls != "entr" && cls != "exit") continue;
        Anim a;
        a.exit = cls == "exit";
        int pid = ec->attrInt("presetID", 10);
        int sub = ec->attrInt("presetSubtype", 0);
        a.effect = (pid == AE_APPEAR || pid == AE_FLY || pid == AE_FADE || pid == AE_WIPE || pid == AE_ZOOM) ? pid : ClassifyEffect(*ec, sub);
        if (a.effect == AE_FLY || a.effect == AE_WIPE) a.dir = (sub == 1 || sub == 2 || sub == 4 || sub == 8) ? sub : 4;
        if (pid != a.effect && (a.effect == AE_FLY || a.effect == AE_WIPE)) a.dir = EffectDir(*ec, a.effect);
        if (pid != a.effect) { a.preset = pid; a.presetSub = sub; }
        std::string nt = ec->attr("nodeType");
        a.trigger = nt == "withEffect" ? AT_WITH : nt == "afterEffect" ? AT_AFTER : AT_CLICK;
        a.delay = CondDelay(ec);
        a.dur = MaxDur(*ec);
        if (a.effect == AE_APPEAR) a.dur = 0;
        else if (a.dur <= 1) a.dur = 500;
        std::vector<const XmlNode*> tg;
        ec->descendants("spTgt", tg);
        if (tg.empty()) continue;
        a.spid = tg[0]->attrInt("spid");
        s.anims.push_back(a);
      }
    }
  }
}

// ---------------------------------------------------------------- xml serialisation (kept fragments)
void Serialize(const XmlNode& n, std::string& out) {
  out += "<" + n.name;
  for (auto& a : n.attrs) out += " " + a.first + "=\"" + XmlEsc(a.second) + "\"";
  if (n.children.empty() && n.text.empty()) { out += "/>"; return; }
  out += ">";
  out += XmlEsc(n.text);
  for (auto& c : n.children) Serialize(c, out);
  out += "</" + n.name + ">";
}

std::string Dir(const std::string& part) { size_t p = part.rfind('/'); return p == std::string::npos ? "" : part.substr(0, p); }

}  // namespace

bool ReadPptx(const bytes& data, Deck& deck, std::wstring* err) {
  deck = Deck();
  ZipReader z;
  if (!z.Open(data)) { if (err) *err = tr(L"The file is not a valid PPTX package.", L"文件不是有效的 PPTX 包。"); return false; }
  std::string presPath = "ppt/presentation.xml";
  XmlNode prels;
  if (ParseXml(z.ReadText("_rels/.rels"), prels))
    for (auto r : prels.all("Relationship"))
      if (EndsWith(r->attr("Type"), "/officeDocument")) presPath = ResolvePart("", r->attr("Target"));
  XmlNode pres;
  if (!ParseXml(z.ReadText(presPath), pres)) { if (err) *err = tr(L"presentation.xml is missing or damaged.", L"presentation.xml 缺失或已损坏。"); return false; }
  if (auto sz = pres.child("sldSz")) { deck.cx = (long long)sz->attrNum("cx", 12192000); deck.cy = (long long)sz->attrNum("cy", 6858000); }
  if (auto dts = pres.child("defaultTextStyle")) Serialize(*dts, deck.defaultTextStyle);
  auto prel = ReadRels(z, presPath);
  Ctx c;
  c.z = &z;
  std::map<std::string, XmlNode> cache;
  auto load = [&](const std::string& part) -> XmlNode& {
    auto it = cache.find(part);
    if (it != cache.end()) return it->second;
    XmlNode& n = cache[part];
    ParseXml(z.ReadText(part), n);
    return n;
  };
  // content types of the package
  std::map<std::string, std::string> defaults, overrides;
  {
    XmlNode ct;
    if (ParseXml(z.ReadText("[Content_Types].xml"), ct)) {
      for (auto d : ct.all("Default")) defaults[LowerA(d->attr("Extension"))] = d->attr("ContentType");
      for (auto o : ct.all("Override")) { std::string p = o->attr("PartName"); if (!p.empty() && p[0] == '/') p = p.substr(1); overrides[p] = o->attr("ContentType"); }
    }
  }
  std::map<std::string, bytes> keepMap;
  auto keepPart = [&](const std::string& part) {
    if (part.empty() || keepMap.count(part) || !z.Has(part)) return;
    bytes b;
    if (!z.Read(part, b)) return;
    keepMap[part] = b;
    std::string type;
    if (overrides.count(part)) type = overrides[part];
    else {
      size_t dot = part.rfind('.');
      std::string ext = dot == std::string::npos ? "" : LowerA(part.substr(dot + 1));
      type = defaults.count(ext) ? defaults[ext] : "application/octet-stream";
    }
    deck.keepTypes[part] = type;
  };
  std::set<std::string> visited;
  std::function<void(const std::string&)> keepWithRels = [&](const std::string& part) {
    if (part.empty() || visited.count(part)) return;
    visited.insert(part);
    keepPart(part);
    std::string rp = Dir(part) + "/_rels/" + part.substr(part.rfind('/') + 1) + ".rels";
    keepPart(rp);
    // everything a master / layout / theme refers to (media, tags, other layouts...)
    for (auto& kv : ReadRels(z, part))
      if (kv.first.rfind("type:", 0) != 0) {
        const std::string& t = kv.second;
        if (t.find("/slides/") != std::string::npos || t.find("/notesSlides/") != std::string::npos || t.find("/notesMasters/") != std::string::npos ||
            t.find("/handoutMasters/") != std::string::npos) continue;
        keepWithRels(t);
      }
  };
  // masters (kept verbatim) and their layouts
  bool themeLoaded = false;
  std::map<std::string, int> layoutIdx;
  std::vector<StyleCtx> layoutStyles;
  auto loadLayout = [&](const std::string& lp) -> int {
    if (lp.empty()) return -1;
    auto it = layoutIdx.find(lp);
    if (it != layoutIdx.end()) return it->second;
    auto lrels = ReadRels(z, lp);
    std::string mp = lrels["type:slideMaster"];
    auto mrels = ReadRels(z, mp);
    if (!themeLoaded && !mrels["type:theme"].empty()) {
      ParseTheme(z.ReadText(mrels["type:theme"]), c.theme);
      deck.majorFont = c.theme.major;
      deck.minorFont = c.theme.minor;
      for (int i = 0; i < 12; i++) if (c.theme.colors.count(kSchemeNames[i])) deck.scheme[i] = c.theme.colors[kSchemeNames[i]];
      themeLoaded = true;
    }
    XmlNode& lay = load(lp);
    XmlNode& mas = load(mp);
    Layout L;
    L.part = lp;
    L.type = lay.attr("type", "cust");
    if (auto cs = lay.child("cSld")) L.name = U16(cs->attr("name"));
    c.st = StyleCtx();
    CollectPh(lay, c.st.layoutPh, c.theme);
    CollectPh(mas, c.st.masterPh, c.theme);
    ReadTxStyles(mas, c);
    GroupXf id;
    c.rels = lrels;
    if (!ReadBg(lay, c, L.base)) { c.rels = mrels; ReadBg(mas, c, L.base); }
    if (lay.attr("showMasterSp") != "0") {
      c.rels = mrels;
      std::vector<Shape> tmp;
      if (auto t = mas.path("cSld/spTree")) ReadTree(*t, tmp, c, id);
      for (auto& shp : tmp) if (shp.phType == 0) L.base.shapes.push_back(shp);
    }
    c.rels = lrels;
    std::vector<Shape> tmp2;
    c.keepEmptyPh = true;
    if (auto t = lay.path("cSld/spTree")) ReadTree(*t, tmp2, c, id);
    c.keepEmptyPh = false;
    for (auto& shp : tmp2) {
      if (shp.phType == 0) L.base.shapes.push_back(shp);
      else if (shp.phName != "dt" && shp.phName != "ftr" && shp.phName != "sldNum") { shp.paras.clear(); L.ph.push_back(shp); }
    }
    int i = (int)deck.layouts.size();
    deck.layouts.push_back(L);
    layoutStyles.push_back(c.st);
    layoutIdx[lp] = i;
    return i;
  };
  if (auto ml = pres.child("sldMasterIdLst"))
    for (auto m : ml->all("sldMasterId")) {
      auto it = prel.find(m->attr("r:id"));
      if (it == prel.end()) continue;
      std::string mp = it->second;
      deck.masters.push_back({m->attr("id"), mp});
      keepWithRels(mp);
      auto mrels = ReadRels(z, mp);
      if (!mrels["type:theme"].empty()) keepWithRels(mrels["type:theme"]);
      XmlNode& mas = load(mp);
      // layouts in the master's order
      if (auto ll = mas.child("sldLayoutIdLst"))
        for (auto l : ll->all("sldLayoutId")) {
          auto li = mrels.find(l->attr("r:id"));
          if (li == mrels.end()) continue;
          keepWithRels(li->second);
          loadLayout(li->second);
        }
    }
  if (!prel["type:tableStyles"].empty()) keepPart(prel["type:tableStyles"]);
  const XmlNode* lst = pres.child("sldIdLst");
  if (lst)
    for (auto sid : lst->all("sldId")) {
      auto it = prel.find(sid->attr("r:id"));
      if (it == prel.end()) continue;
      std::string sp = it->second;
      XmlNode sx;
      if (!ParseXml(z.ReadText(sp), sx)) continue;
      auto srels = ReadRels(z, sp);
      Slide s;
      s.hidden = sx.attr("show") == "0";
      std::string layoutPath = srels["type:slideLayout"];
      if (!layoutPath.empty() && !layoutIdx.count(layoutPath)) {  // layout of a master not listed: keep it too
        keepWithRels(layoutPath);
        auto lr = ReadRels(z, layoutPath);
        if (!lr["type:slideMaster"].empty() && !keepMap.count(lr["type:slideMaster"])) {
          keepWithRels(lr["type:slideMaster"]);
          deck.masters.push_back({FmtA("%u", 2147483648u + (unsigned)deck.masters.size() * 1000u + 900u), lr["type:slideMaster"]});
        }
      }
      s.layout = loadLayout(layoutPath);
      if (s.layout >= 0) { c.st = layoutStyles[s.layout]; s.layoutType = deck.layouts[s.layout].type; }
      else c.st = StyleCtx();
      c.rels = srels;
      if (!ReadBg(sx, c, s)) s.bg = -1;
      s.hideMaster = sx.attr("showMasterSp") == "0";
      GroupXf id;
      if (auto t = sx.path("cSld/spTree")) ReadTree(*t, s.shapes, c, id);
      ReadTransition(sx, s);
      ReadTiming(sx, s);
      // shape ids must be unique for the animations
      {
        std::set<int> seen;
        std::function<void(std::vector<Shape>&)> fix = [&](std::vector<Shape>& v) {
          for (auto& sh : v) {
            if (sh.id <= 1 || seen.count(sh.id)) sh.id = 0;
            else seen.insert(sh.id);
            fix(sh.kids);
          }
        };
        fix(s.shapes);
        std::function<void(std::vector<Shape>&)> assign = [&](std::vector<Shape>& v) {
          for (auto& sh : v) { if (!sh.id) { int n = 2; while (seen.count(n)) n++; sh.id = n; seen.insert(n); } assign(sh.kids); }
        };
        assign(s.shapes);
        std::vector<Anim> ok;
        for (auto& a : s.anims) if (seen.count(a.spid)) ok.push_back(a);
        s.anims = ok;
      }
      // speaker notes
      std::string np = srels["type:notesSlide"];
      if (!np.empty()) {
        XmlNode nx;
        if (ParseXml(z.ReadText(np), nx))
          if (auto t = nx.path("cSld/spTree"))
            for (auto& spn : t->children) {
              std::string type;
              if (PhKey(&spn, &type).empty() || type != "body") continue;
              std::vector<const XmlNode*> ps;
              if (auto tb = spn.child("txBody")) ps = tb->all("p");
              for (size_t pi = 0; pi < ps.size(); pi++) {
                if (pi) s.notes += L"\r\n";
                for (auto& r : ps[pi]->children) {
                  if (r.is("r") || r.is("fld")) { if (auto tt = r.child("t")) s.notes += U16(tt->text); }
                  else if (r.is("br")) s.notes += L"\r\n";
                }
              }
            }
        while (s.notes.size() >= 2 && s.notes.compare(s.notes.size() - 2, 2, L"\r\n") == 0) s.notes.resize(s.notes.size() - 2);
      }
      deck.slides.push_back(std::move(s));
    }
  deck.keep = std::make_shared<const std::map<std::string, bytes>>(std::move(keepMap));
  if (deck.slides.empty()) deck.slides.push_back(MakeSlide(deck, 2));
  return true;
}

// ================================================================ export
namespace {

std::string Clr(int c) { return "<a:solidFill><a:srgbClr val=\"" + U8(ColorHex((COLORREF)c)) + "\"/></a:solidFill>"; }
std::string SrgbClr(int c) { return "<a:srgbClr val=\"" + U8(ColorHex((COLORREF)c)) + "\"/>"; }

std::string FillXml(int fill, int fill2, int ang) {
  if (fill < 0) return "<a:noFill/>";
  if (fill2 < 0) return Clr(fill);
  return "<a:gradFill rotWithShape=\"1\"><a:gsLst><a:gs pos=\"0\">" + SrgbClr(fill) + "</a:gs><a:gs pos=\"100000\">" + SrgbClr(fill2) + "</a:gs></a:gsLst>" +
         FmtA("<a:lin ang=\"%d\" scaled=\"0\"/></a:gradFill>", ((ang % 21600000) + 21600000) % 21600000);
}

const char* kShadow = "<a:effectLst><a:outerShdw blurRad=\"50800\" dist=\"38100\" dir=\"2700000\" algn=\"tl\" rotWithShape=\"0\"><a:prstClr val=\"black\"><a:alpha val=\"40000\"/></a:prstClr></a:outerShdw></a:effectLst>";

std::string RunXml(const TextRun& r, const Shape& sh) {
  std::string s = "<a:r><a:rPr lang=\"" + std::string(IsChinese() ? "zh-CN" : "en-US") + "\" altLang=\"en-US\"";
  s += FmtA(" sz=\"%d\"", r.size ? r.size : sh.defSize);
  if (r.b) s += " b=\"1\"";
  if (r.i) s += " i=\"1\"";
  if (r.u) s += " u=\"sng\"";
  s += " dirty=\"0\">";
  int col = r.color >= 0 ? r.color : sh.defColor;
  if (col >= 0) s += Clr(col);
  if (!r.font.empty()) s += "<a:latin typeface=\"" + XmlEsc(r.font) + "\"/><a:ea typeface=\"" + XmlEsc(r.font) + "\"/>";
  s += "</a:rPr><a:t>" + XmlEsc(r.text) + "</a:t></a:r>";
  return s;
}

std::string Paras(const Shape& sh, const std::vector<TextPara>& in) {
  std::string s;
  std::vector<TextPara> paras = in;
  if (paras.empty()) paras.emplace_back();
  for (auto& p : paras) {
    s += "<a:p>";
    static const char* al[] = {"l", "ctr", "r", "just"};
    if (p.bullet) s += FmtA("<a:pPr marL=\"%d\" lvl=\"%d\" indent=\"-285750\" algn=\"%s\"><a:buFont typeface=\"Arial\"/><a:buChar char=\"&#8226;\"/></a:pPr>", 285750 + p.level * 457200, p.level, al[p.align & 3]);
    else s += FmtA("<a:pPr marL=\"%d\" lvl=\"%d\" indent=\"0\" algn=\"%s\"><a:buNone/></a:pPr>", p.level * 457200, p.level, al[p.align & 3]);
    int lastSize = sh.defSize;
    for (auto& r : p.runs) {
      if (r.size) lastSize = r.size;
      std::wstring seg;
      for (wchar_t ch : r.text) {
        if (ch == L'\v' || ch == L'\n') {
          if (!seg.empty()) { TextRun t = r; t.text = seg; s += RunXml(t, sh); seg.clear(); }
          s += FmtA("<a:br><a:rPr lang=\"en-US\" sz=\"%d\" dirty=\"0\"/></a:br>", r.size ? r.size : sh.defSize);
        } else if (ch != L'\r') seg += ch;
      }
      if (!seg.empty()) { TextRun t = r; t.text = seg; s += RunXml(t, sh); }
    }
    s += FmtA("<a:endParaRPr lang=\"en-US\" sz=\"%d\" dirty=\"0\"/></a:p>", lastSize);
  }
  return s;
}

std::string TxBody(const Shape& sh) {
  static const char* anch[] = {"t", "ctr", "b"};
  std::string s = std::string("<p:txBody><a:bodyPr wrap=\"square\" lIns=\"91440\" tIns=\"45720\" rIns=\"91440\" bIns=\"45720\" rtlCol=\"0\" anchor=\"") + anch[std::min(2, std::max(0, sh.anchor))] + "\">";
  if (sh.autofit == 2) s += "<a:spAutoFit/>";
  else if (sh.autofit == 1 || sh.fontScale < 0.999) s += sh.fontScale < 0.999 ? FmtA("<a:normAutofit fontScale=\"%d\"/>", (int)(sh.fontScale * 100000 + 0.5)) : std::string("<a:normAutofit/>");
  else s += "<a:noAutofit/>";
  s += "</a:bodyPr><a:lstStyle/>" + Paras(sh, sh.paras) + "</p:txBody>";
  return s;
}

std::string XfrmXml(const Shape& sh, const char* tag = "a:xfrm") {
  std::string a = std::string("<") + tag;
  if (sh.rot) a += FmtA(" rot=\"%d\"", sh.rot);
  if (sh.flipH) a += " flipH=\"1\"";
  if (sh.flipV) a += " flipV=\"1\"";
  return a + FmtA("><a:off x=\"%lld\" y=\"%lld\"/><a:ext cx=\"%lld\" cy=\"%lld\"/></", sh.x, sh.y, std::max(0LL, sh.cx), std::max(0LL, sh.cy)) + tag + ">";
}

std::string GeomXml(const Shape& sh) {
  std::string s = std::string("<a:prstGeom prst=\"") + (sh.kind == Kind::Text ? "rect" : PresetName(sh.kind)) + "\"><a:avLst>";
  for (auto& a : sh.adj) s += "<a:gd name=\"" + XmlEsc(a.first) + FmtA("\" fmla=\"val %d\"/>", a.second);
  return s + "</a:avLst></a:prstGeom>";
}

std::string PhXml(const Shape& sh) {
  std::string type = sh.phName, idx = sh.phIdx;
  if (type.empty()) {
    if (sh.phType == 1) type = "title";
    else if (sh.phType == 3) type = "ctrTitle";
    else if (sh.phType == 4) { type = "subTitle"; idx = "1"; }
    else if (sh.phType == 2) { type = "body"; idx = "1"; }
    else return "<p:nvPr/>";
  }
  std::string s = "<p:nvPr><p:ph";
  if (type != "obj") s += " type=\"" + XmlEsc(type) + "\"";
  if (!idx.empty()) s += " idx=\"" + XmlEsc(idx) + "\"";
  return s + "/></p:nvPr>";
}

const char* kNs = "xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\"";
const char* kGrp = "<p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr><p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>";
const char* kRelNs = "http://schemas.openxmlformats.org/officeDocument/2006/relationships/";
const char* kHdr = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";

std::string Rel(const std::string& id, const char* type, const std::string& target) {
  return "<Relationship Id=\"" + id + "\" Type=\"" + kRelNs + type + "\" Target=\"" + XmlEsc(target) + "\"/>";
}

// relative target of 'to' as seen from the part 'from'
std::string RelTarget(const std::string& from, const std::string& to) {
  std::string fd = Dir(from);
  std::vector<std::string> a, b;
  auto split = [](const std::string& s, std::vector<std::string>& v) { size_t st = 0; while (st <= s.size()) { size_t e = s.find('/', st); if (e == std::string::npos) e = s.size(); if (e > st) v.push_back(s.substr(st, e - st)); st = e + 1; } };
  split(fd, a);
  split(to, b);
  size_t i = 0;
  while (i < a.size() && i + 1 < b.size() && a[i] == b[i]) i++;
  std::string r;
  for (size_t k = i; k < a.size(); k++) r += "../";
  for (size_t k = i; k < b.size(); k++) { r += b[k]; if (k + 1 < b.size()) r += "/"; }
  return r;
}

std::string ThemeXml(const Deck& d, const char* name = "Default Theme") {
  std::string cs = "<a:clrScheme name=\"" + XmlEsc(d.schemeName) + "\">";
  for (int i = 0; i < 12; i++) {
    std::string tag = kSchemeNames[i];
    if (i == 0 && d.scheme[0] == RGB(0, 0, 0)) cs += "<a:dk1><a:sysClr val=\"windowText\" lastClr=\"000000\"/></a:dk1>";
    else if (i == 1 && d.scheme[1] == RGB(255, 255, 255)) cs += "<a:lt1><a:sysClr val=\"window\" lastClr=\"FFFFFF\"/></a:lt1>";
    else cs += "<a:" + tag + ">" + SrgbClr((int)d.scheme[i]) + "</a:" + tag + ">";
  }
  cs += "</a:clrScheme>";
  std::string s = std::string(kHdr) + "<a:theme xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" name=\"" + name + "\"><a:themeElements>" + cs +
                  "<a:fontScheme name=\"Default\"><a:majorFont><a:latin typeface=\"" + XmlEsc(d.majorFont) + "\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/></a:majorFont>"
                  "<a:minorFont><a:latin typeface=\"" + XmlEsc(d.minorFont) + "\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/></a:minorFont></a:fontScheme>"
                  "<a:fmtScheme name=\"Default\"><a:fillStyleLst><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:fillStyleLst>"
                  "<a:lnStyleLst><a:ln w=\"6350\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln><a:ln w=\"12700\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln><a:ln w=\"19050\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln></a:lnStyleLst>"
                  "<a:effectStyleLst><a:effectStyle><a:effectLst/></a:effectStyle><a:effectStyle><a:effectLst/></a:effectStyle><a:effectStyle><a:effectLst><a:outerShdw blurRad=\"57150\" dist=\"19050\" dir=\"5400000\" algn=\"ctr\" rotWithShape=\"0\"><a:srgbClr val=\"000000\"><a:alpha val=\"63000\"/></a:srgbClr></a:outerShdw></a:effectLst></a:effectStyle></a:effectStyleLst>"
                  "<a:bgFillStyleLst><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:bgFillStyleLst></a:fmtScheme>"
                  "</a:themeElements><a:objectDefaults/><a:extraClrSchemeLst/></a:theme>";
  return s;
}

// Replaces the colour scheme of a kept theme part when the deck's scheme was changed.
void PatchTheme(bytes& theme, const Deck& d) {
  std::string s(theme.begin(), theme.end());
  Theme th;
  ParseTheme(s, th);
  bool same = true;
  for (int i = 0; i < 12; i++) if (!th.colors.count(kSchemeNames[i]) || th.colors[kSchemeNames[i]] != d.scheme[i]) same = false;
  if (same) return;
  size_t a = s.find("<a:clrScheme"), b = s.find("</a:clrScheme>");
  if (a == std::string::npos || b == std::string::npos) return;
  std::string full = ThemeXml(d);
  size_t fa = full.find("<a:clrScheme"), fb = full.find("</a:clrScheme>");
  s = s.substr(0, a) + full.substr(fa, fb - fa) + s.substr(b);
  theme.assign(s.begin(), s.end());
}

const char* kMasterTx =
    "<p:txStyles><p:titleStyle><a:lvl1pPr algn=\"l\" defTabSz=\"914400\" rtl=\"0\" eaLnBrk=\"1\" latinLnBrk=\"0\" hangingPunct=\"1\"><a:lnSpc><a:spcPct val=\"90000\"/></a:lnSpc><a:spcBef><a:spcPct val=\"0\"/></a:spcBef><a:buNone/><a:defRPr sz=\"4400\" kern=\"1200\"><a:solidFill><a:schemeClr val=\"tx1\"/></a:solidFill><a:latin typeface=\"+mj-lt\"/><a:ea typeface=\"+mj-ea\"/><a:cs typeface=\"+mj-cs\"/></a:defRPr></a:lvl1pPr></p:titleStyle>"
    "<p:bodyStyle><a:lvl1pPr marL=\"228600\" indent=\"-228600\" algn=\"l\" defTabSz=\"914400\" rtl=\"0\" eaLnBrk=\"1\" latinLnBrk=\"0\" hangingPunct=\"1\"><a:lnSpc><a:spcPct val=\"90000\"/></a:lnSpc><a:spcBef><a:spcPts val=\"1000\"/></a:spcBef><a:buFont typeface=\"Arial\"/><a:buChar char=\"&#8226;\"/><a:defRPr sz=\"2800\" kern=\"1200\"><a:solidFill><a:schemeClr val=\"tx1\"/></a:solidFill><a:latin typeface=\"+mn-lt\"/><a:ea typeface=\"+mn-ea\"/><a:cs typeface=\"+mn-cs\"/></a:defRPr></a:lvl1pPr>"
    "<a:lvl2pPr marL=\"685800\" indent=\"-228600\" algn=\"l\" defTabSz=\"914400\" rtl=\"0\" eaLnBrk=\"1\" latinLnBrk=\"0\" hangingPunct=\"1\"><a:lnSpc><a:spcPct val=\"90000\"/></a:lnSpc><a:spcBef><a:spcPts val=\"500\"/></a:spcBef><a:buFont typeface=\"Arial\"/><a:buChar char=\"&#8226;\"/><a:defRPr sz=\"2400\" kern=\"1200\"><a:solidFill><a:schemeClr val=\"tx1\"/></a:solidFill><a:latin typeface=\"+mn-lt\"/><a:ea typeface=\"+mn-ea\"/><a:cs typeface=\"+mn-cs\"/></a:defRPr></a:lvl2pPr></p:bodyStyle>"
    "<p:otherStyle><a:defPPr><a:defRPr lang=\"en-US\"/></a:defPPr><a:lvl1pPr marL=\"0\" algn=\"l\" defTabSz=\"914400\" rtl=\"0\" eaLnBrk=\"1\" latinLnBrk=\"0\" hangingPunct=\"1\"><a:defRPr sz=\"1800\" kern=\"1200\"><a:solidFill><a:schemeClr val=\"tx1\"/></a:solidFill><a:latin typeface=\"+mn-lt\"/><a:ea typeface=\"+mn-ea\"/><a:cs typeface=\"+mn-cs\"/></a:defRPr></a:lvl1pPr></p:otherStyle></p:txStyles>";

std::string PhSp(int id, const char* name, const char* type, const char* idx, long long x, long long y, long long cx, long long cy, const char* anchor, const char* text) {
  std::string s = FmtA("<p:sp><p:nvSpPr><p:cNvPr id=\"%d\" name=\"%s\"/><p:cNvSpPr><a:spLocks noGrp=\"1\"/></p:cNvSpPr><p:nvPr><p:ph", id, name);
  if (type && *type) s += FmtA(" type=\"%s\"", type);
  if (idx && *idx) s += FmtA(" idx=\"%s\"", idx);
  s += FmtA("/></p:nvPr></p:nvSpPr><p:spPr><a:xfrm><a:off x=\"%lld\" y=\"%lld\"/><a:ext cx=\"%lld\" cy=\"%lld\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></p:spPr>", x, y, cx, cy);
  s += FmtA("<p:txBody><a:bodyPr vert=\"horz\" lIns=\"91440\" tIns=\"45720\" rIns=\"91440\" bIns=\"45720\" rtlCol=\"0\" anchor=\"%s\"><a:normAutofit/></a:bodyPr><a:lstStyle/><a:p><a:r><a:rPr lang=\"en-US\"/><a:t>%s</a:t></a:r><a:endParaRPr lang=\"en-US\"/></a:p></p:txBody></p:sp>", anchor, text);
  return s;
}

// Master + layouts + theme for decks created in QCOM-SmartDesk.
void DefaultParts(const Deck& d, std::map<std::string, bytes>& keep, std::map<std::string, std::string>& types,
                  std::vector<std::pair<std::string, std::string>>& masters, std::vector<std::pair<std::string, std::string>>& layouts) {
  auto put = [&](const std::string& p, const std::string& s, const char* type) { keep[p] = bytes(s.begin(), s.end()); if (type) types[p] = type; };
  long long W = d.cx, H = d.cy;
  std::string mas = std::string(kHdr) + "<p:sldMaster " + kNs + "><p:cSld><p:bg><p:bgRef idx=\"1001\"><a:schemeClr val=\"bg1\"/></p:bgRef></p:bg><p:spTree>" + kGrp +
                    PhSp(2, "Title Placeholder 1", "title", "", W * 5 / 72, H / 27, W * 31 / 36, H * 5 / 27, "ctr", "Click to edit Master title style") +
                    PhSp(3, "Text Placeholder 2", "body", "1", W * 5 / 72, H * 7 / 27, W * 31 / 36, H * 17 / 27, "t", "Click to edit Master text styles") +
                    "</p:spTree></p:cSld><p:clrMap bg1=\"lt1\" tx1=\"dk1\" bg2=\"lt2\" tx2=\"dk2\" accent1=\"accent1\" accent2=\"accent2\" accent3=\"accent3\" accent4=\"accent4\" accent5=\"accent5\" accent6=\"accent6\" hlink=\"hlink\" folHlink=\"folHlink\"/>"
                    "<p:sldLayoutIdLst><p:sldLayoutId id=\"2147483649\" r:id=\"rId1\"/><p:sldLayoutId id=\"2147483650\" r:id=\"rId2\"/><p:sldLayoutId id=\"2147483651\" r:id=\"rId3\"/><p:sldLayoutId id=\"2147483652\" r:id=\"rId4\"/></p:sldLayoutIdLst>" +
                    kMasterTx + "</p:sldMaster>";
  put("ppt/slideMasters/slideMaster1.xml", mas, "application/vnd.openxmlformats-officedocument.presentationml.slideMaster+xml");
  std::string mr = std::string(kHdr) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">";
  struct L { const char* type; const char* name; std::string body; };
  std::vector<L> ls = {
      {"title", "Title Slide", PhSp(2, "Title 1", "ctrTitle", "", W / 8, H * 2 / 9, W * 3 / 4, H * 2 / 9, "b", "Click to edit Master title style") +
                                   PhSp(3, "Subtitle 2", "subTitle", "1", W / 8, H * 31 / 64, W * 3 / 4, H / 6, "t", "Click to edit Master subtitle style")},
      {"obj", "Title and Content", PhSp(2, "Title 1", "title", "", W * 5 / 72, H / 27, W * 31 / 36, H * 5 / 27, "ctr", "Click to edit Master title style") +
                                       PhSp(3, "Content Placeholder 2", "", "1", W * 5 / 72, H * 7 / 27, W * 31 / 36, H * 17 / 27, "t", "Click to edit Master text styles")},
      {"secHead", "Section Header", PhSp(2, "Title 1", "title", "", W * 5 / 72, H * 3 / 10, W * 31 / 36, H / 4, "b", "Click to edit Master title style") +
                                        PhSp(3, "Text Placeholder 2", "body", "1", W * 5 / 72, H * 3 / 5, W * 31 / 36, H / 6, "t", "Click to edit Master text styles")},
      {"blank", "Blank", ""},
  };
  for (size_t i = 0; i < ls.size(); i++) {
    std::string p = FmtA("ppt/slideLayouts/slideLayout%d.xml", (int)i + 1);
    put(p, std::string(kHdr) + "<p:sldLayout " + kNs + " type=\"" + ls[i].type + "\" preserve=\"1\"><p:cSld name=\"" + ls[i].name + "\"><p:spTree>" + kGrp + ls[i].body +
               "</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sldLayout>",
        "application/vnd.openxmlformats-officedocument.presentationml.slideLayout+xml");
    put(FmtA("ppt/slideLayouts/_rels/slideLayout%d.xml.rels", (int)i + 1),
        std::string(kHdr) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">" + Rel("rId1", "slideMaster", "../slideMasters/slideMaster1.xml") + "</Relationships>", nullptr);
    mr += Rel(FmtA("rId%d", (int)i + 1), "slideLayout", FmtA("../slideLayouts/slideLayout%d.xml", (int)i + 1));
    layouts.push_back({p, ls[i].type});
  }
  mr += Rel("rId5", "theme", "../theme/theme1.xml") + "</Relationships>";
  put("ppt/slideMasters/_rels/slideMaster1.xml.rels", mr, nullptr);
  put("ppt/theme/theme1.xml", ThemeXml(d), "application/vnd.openxmlformats-officedocument.theme+xml");
  masters.push_back({"2147483648", "ppt/slideMasters/slideMaster1.xml"});
}

// ---- transitions / timing
std::string TransXml(const Transition& t) {
  if (t.type == TR_NONE && t.advAfter < 0 && t.advClick) return "";
  static const char* d4[] = {"l", "u", "r", "d"};
  std::string eff;
  int dir = t.dir & 3;
  switch (t.type) {
    case TR_FADE: eff = "<p:fade/>"; break;
    case TR_PUSH: eff = FmtA("<p:push dir=\"%s\"/>", d4[dir]); break;
    case TR_WIPE: eff = FmtA("<p:wipe dir=\"%s\"/>", d4[dir]); break;
    case TR_COVER: eff = FmtA("<p:cover dir=\"%s\"/>", d4[dir]); break;
    case TR_UNCOVER: eff = FmtA("<p:pull dir=\"%s\"/>", d4[dir]); break;
    case TR_SPLIT: eff = FmtA("<p:split orient=\"%s\" dir=\"%s\"/>", dir < 2 ? "vert" : "horz", dir % 2 ? "in" : "out"); break;
    case TR_ZOOM: eff = FmtA("<p:zoom dir=\"%s\"/>", t.dir == 1 ? "out" : "in"); break;
    case TR_CUT: eff = "<p:cut/>"; break;
    default: break;
  }
  int dur = t.dur > 0 ? t.dur : DefaultTransitionMs(t.type);
  const char* spd = dur <= 500 ? "fast" : dur <= 750 ? "med" : "slow";
  std::string attrs = FmtA(" spd=\"%s\"", spd);
  if (!t.advClick) attrs += " advClick=\"0\"";
  if (t.advAfter >= 0) attrs += FmtA(" advTm=\"%d\"", t.advAfter);
  if ((t.type == TR_NONE || t.type == TR_CUT) && t.dur <= 0) return "<p:transition" + attrs + ">" + eff + "</p:transition>";
  return "<mc:AlternateContent xmlns:mc=\"http://schemas.openxmlformats.org/markup-compatibility/2006\"><mc:Choice xmlns:p14=\"http://schemas.microsoft.com/office/powerpoint/2010/main\" Requires=\"p14\">"
         "<p:transition" + attrs + FmtA(" p14:dur=\"%d\">", dur) + eff + "</p:transition></mc:Choice><mc:Fallback><p:transition" + attrs + ">" + eff + "</p:transition></mc:Fallback></mc:AlternateContent>";
}

struct TimingWriter {
  int id = 2;
  std::string Tgt(int spid) { return FmtA("<p:tgtEl><p:spTgt spid=\"%d\"/></p:tgtEl>", spid); }
  std::string Set(int spid, int delay, bool visible) {
    std::string s = FmtA("<p:set><p:cBhvr><p:cTn id=\"%d\" dur=\"1\" fill=\"hold\"><p:stCondLst><p:cond delay=\"%d\"/></p:stCondLst></p:cTn>", ++id, delay);
    return s + Tgt(spid) + "<p:attrNameLst><p:attrName>style.visibility</p:attrName></p:attrNameLst></p:cBhvr><p:to><p:strVal val=\"" + (visible ? "visible" : "hidden") + "\"/></p:to></p:set>";
  }
  std::string Anim(int spid, int dur, const char* attr, const std::string& from, const std::string& to) {
    std::string s = FmtA("<p:anim calcmode=\"lin\" valueType=\"num\"><p:cBhvr additive=\"base\"><p:cTn id=\"%d\" dur=\"%d\" fill=\"hold\"/>", ++id, dur);
    return s + Tgt(spid) + "<p:attrNameLst><p:attrName>" + attr + "</p:attrName></p:attrNameLst></p:cBhvr><p:tavLst><p:tav tm=\"0\"><p:val><p:strVal val=\"" + from +
           "\"/></p:val></p:tav><p:tav tm=\"100000\"><p:val><p:strVal val=\"" + to + "\"/></p:val></p:tav></p:tavLst></p:anim>";
  }
  std::string Effect(int spid, int dur, bool in, const char* filter) {
    std::string s = FmtA("<p:animEffect transition=\"%s\" filter=\"%s\"><p:cBhvr><p:cTn id=\"%d\" dur=\"%d\"/>", in ? "in" : "out", filter, ++id, dur);
    return s + Tgt(spid) + "</p:cBhvr></p:animEffect>";
  }
  std::string Behaviors(const sl::Anim& a) {
    int dur = std::max(1, a.dur);
    std::string s;
    bool in = !a.exit;
    if (in && a.effect != AE_APPEAR) s += Set(a.spid, 0, true);
    switch (a.effect) {
      case AE_APPEAR: s += Set(a.spid, 0, in); break;
      case AE_FADE: s += Effect(a.spid, dur, in, "fade"); break;
      case AE_WIPE: {
        const char* f = a.dir == 1 ? "wipe(down)" : a.dir == 2 ? "wipe(left)" : a.dir == 8 ? "wipe(right)" : "wipe(up)";
        s += Effect(a.spid, dur, in, f);
        break;
      }
      case AE_FLY: {
        // entrance: from off-slide to the final place (#ppt_x = final value); exit: the reverse
        const char* hsh = in ? "#" : "";
        std::string ox = std::string(hsh) + "ppt_x", oy = std::string(hsh) + "ppt_y";
        if (a.dir == 1) oy = std::string("0-") + hsh + "ppt_h/2";
        else if (a.dir == 2) ox = std::string("1+") + hsh + "ppt_w/2";
        else if (a.dir == 8) ox = std::string("0-") + hsh + "ppt_w/2";
        else oy = std::string("1+") + hsh + "ppt_h/2";
        if (in) { s += Anim(a.spid, dur, "ppt_x", ox, "#ppt_x"); s += Anim(a.spid, dur, "ppt_y", oy, "#ppt_y"); }
        else { s += Anim(a.spid, dur, "ppt_x", "ppt_x", ox); s += Anim(a.spid, dur, "ppt_y", "ppt_y", oy); }
        break;
      }
      case AE_ZOOM:
        if (in) { s += Anim(a.spid, dur, "ppt_w", "0", "#ppt_w"); s += Anim(a.spid, dur, "ppt_h", "0", "#ppt_h"); }
        else { s += Anim(a.spid, dur, "ppt_w", "ppt_w", "0"); s += Anim(a.spid, dur, "ppt_h", "ppt_h", "0"); }
        s += Effect(a.spid, dur, in, "fade");
        break;
    }
    if (!in && a.effect != AE_APPEAR) s += Set(a.spid, std::max(0, dur - 1), false);
    return s;
  }
  int Subtype(const sl::Anim& a) {
    if (a.effect == AE_FLY || a.effect == AE_WIPE) return a.dir;
    if (a.effect == AE_ZOOM) return a.exit ? 32 : 16;
    return 0;
  }
  std::string Write(const Slide& s, const std::map<int, Kind>& kinds) {
    if (s.anims.empty()) return "";
    std::string seq;
    size_t i = 0;
    bool firstGroup = true;
    // every effect of a shape is its own build (grpId 0, 1, ... per shape), as PPTX files usually do
    std::vector<int> grpIds;
    std::map<int, int> perShape;
    for (auto& a : s.anims) grpIds.push_back(perShape[a.spid]++);
    while (i < s.anims.size()) {
      // one click group: anims[i] (a click, or the auto-start head) + the following with/after effects
      size_t j = i + 1;
      while (j < s.anims.size() && s.anims[j].trigger != AT_CLICK) j++;
      bool autoStart = firstGroup && s.anims[i].trigger != AT_CLICK;
      std::string grp = FmtA("<p:par><p:cTn id=\"%d\" fill=\"hold\"><p:stCondLst><p:cond delay=\"indefinite\"/>", ++id);
      if (autoStart) grp += "<p:cond evt=\"onBegin\" delay=\"0\"><p:tn val=\"2\"/></p:cond>";
      grp += "</p:stCondLst><p:childTnLst>";
      int groupStart = 0, groupEnd = 0;
      size_t k = i;
      while (k < j) {
        // sub group: an effect and the 'with previous' ones following it
        size_t m = k + 1;
        while (m < j && s.anims[m].trigger == AT_WITH) m++;
        if (k > i && s.anims[k].trigger == AT_AFTER) groupStart = groupEnd;
        std::string sub = FmtA("<p:par><p:cTn id=\"%d\" fill=\"hold\"><p:stCondLst><p:cond delay=\"%d\"/></p:stCondLst><p:childTnLst>", ++id, groupStart);
        for (size_t e = k; e < m; e++) {
          const sl::Anim& a = s.anims[e];
          const char* nt = a.trigger == AT_CLICK ? "clickEffect" : a.trigger == AT_WITH ? "withEffect" : "afterEffect";
          sub += FmtA("<p:par><p:cTn id=\"%d\" presetID=\"%d\" presetClass=\"%s\" presetSubtype=\"%d\" fill=\"hold\" grpId=\"%d\" nodeType=\"%s\"><p:stCondLst><p:cond delay=\"%d\"/></p:stCondLst><p:childTnLst>",
                      ++id, a.preset ? a.preset : a.effect, a.exit ? "exit" : "entr", a.preset ? a.presetSub : Subtype(a), grpIds[e], nt, a.delay);
          sub += Behaviors(a);
          sub += "</p:childTnLst></p:cTn></p:par>";
          groupEnd = std::max(groupEnd, groupStart + a.delay + (a.effect == AE_APPEAR ? 1 : a.dur));
        }
        sub += "</p:childTnLst></p:cTn></p:par>";
        grp += sub;
        k = m;
      }
      grp += "</p:childTnLst></p:cTn></p:par>";
      seq += grp;
      firstGroup = false;
      i = j;
    }
    std::string t = "<p:timing><p:tnLst><p:par><p:cTn id=\"1\" dur=\"indefinite\" restart=\"never\" nodeType=\"tmRoot\"><p:childTnLst><p:seq concurrent=\"1\" nextAc=\"seek\">";
    t += "<p:cTn id=\"2\" dur=\"indefinite\" nodeType=\"mainSeq\"><p:childTnLst>" + seq + "</p:childTnLst></p:cTn>"
         "<p:prevCondLst><p:cond evt=\"onPrev\" delay=\"0\"><p:tgtEl><p:sldTgt/></p:tgtEl></p:cond></p:prevCondLst><p:nextCondLst><p:cond evt=\"onNext\" delay=\"0\"><p:tgtEl><p:sldTgt/></p:tgtEl></p:cond></p:nextCondLst></p:seq>"
         "</p:childTnLst></p:cTn></p:par></p:tnLst><p:bldLst>";
    for (size_t e = 0; e < s.anims.size(); e++) {
      const sl::Anim& a = s.anims[e];
      auto it = kinds.find(a.spid);
      if (it == kinds.end()) continue;
      if (it->second == Kind::Table) t += FmtA("<p:bldGraphic spid=\"%d\" grpId=\"%d\"><p:bldAsOne/></p:bldGraphic>", a.spid, grpIds[e]);
      else if (it->second != Kind::Picture && it->second != Kind::Group && it->second != Kind::Line) t += FmtA("<p:bldP spid=\"%d\" grpId=\"%d\" animBg=\"1\"/>", a.spid, grpIds[e]);
    }
    t += "</p:bldLst></p:timing>";
    return t;
  }
};

struct SlideWriter {
  ZipWriter& z;
  int& imgNo;
  std::string rels;
  int rid = 2;
  std::map<int, Kind> kinds;

  std::string Image(const bytes& img, const std::string& ext0) {
    std::string ext = ext0 == "jpeg" ? "jpeg" : "png";
    std::string media = FmtA("qcsd_image%d.%s", ++imgNo, ext.c_str());
    z.Add("ppt/media/" + media, img);
    std::string id = FmtA("rId%d", rid++);
    rels += Rel(id, "image", "../media/" + media);
    return id;
  }

  std::string CellXml(const TableCell& c) {
    std::string s = "<a:tc";
    if (c.gridSpan > 1) s += FmtA(" gridSpan=\"%d\"", c.gridSpan);
    if (c.rowSpan > 1) s += FmtA(" rowSpan=\"%d\"", c.rowSpan);
    if (c.hMerge) s += " hMerge=\"1\"";
    if (c.vMerge) s += " vMerge=\"1\"";
    Shape tmp;
    tmp.defSize = 1800;
    tmp.defColor = -1;
    std::vector<TextPara> ps = c.paras;
    for (auto& p : ps) p.bullet = false;
    s += "><a:txBody><a:bodyPr/><a:lstStyle/>" + Paras(tmp, ps) + "</a:txBody>";
    static const char* anch[] = {"t", "ctr", "b"};
    s += std::string("<a:tcPr anchor=\"") + anch[std::min(2, std::max(0, c.anchor))] + "\">";
    const char* tags[4] = {"lnL", "lnR", "lnT", "lnB"};
    int bs[4] = {c.bL, c.bR, c.bT, c.bB};
    for (int k = 0; k < 4; k++) {
      if (bs[k] == -2) continue;
      if (bs[k] == -1) s += FmtA("<a:%s w=\"12700\"><a:noFill/></a:%s>", tags[k], tags[k]);
      else s += FmtA("<a:%s w=\"12700\" cap=\"flat\" cmpd=\"sng\" algn=\"ctr\">", tags[k]) + Clr(bs[k]) + "<a:prstDash val=\"solid\"/><a:round/><a:headEnd type=\"none\" w=\"med\" len=\"med\"/><a:tailEnd type=\"none\" w=\"med\" len=\"med\"/>" + FmtA("</a:%s>", tags[k]);
    }
    if (c.fill == -1) s += "<a:noFill/>";
    else if (c.fill >= 0) s += Clr(c.fill);
    s += "</a:tcPr></a:tc>";
    return s;
  }

  std::string Shapes(const std::vector<Shape>& v) {
    std::string sx;
    for (auto& sh : v) {
      kinds[sh.id] = sh.kind;
      std::wstring nm = sh.name.empty() ? Fmt(L"Shape %d", sh.id - 1) : sh.name;
      std::string nv = FmtA("<p:cNvPr id=\"%d\" name=\"", sh.id) + XmlEsc(nm) + "\"/>";
      if (sh.kind == Kind::Group) {
        sx += "<p:grpSp><p:nvGrpSpPr>" + nv + "<p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr><p:grpSpPr>" +
              FmtA("<a:xfrm><a:off x=\"%lld\" y=\"%lld\"/><a:ext cx=\"%lld\" cy=\"%lld\"/><a:chOff x=\"%lld\" y=\"%lld\"/><a:chExt cx=\"%lld\" cy=\"%lld\"/></a:xfrm>", sh.x, sh.y, sh.cx, sh.cy, sh.x, sh.y, sh.cx, sh.cy) +
              "</p:grpSpPr>" + Shapes(sh.kids) + "</p:grpSp>";
        continue;
      }
      if (sh.kind == Kind::Picture) {
        std::string id = Image(sh.image, sh.imageExt);
        std::string crop;
        if (sh.crop[0] || sh.crop[1] || sh.crop[2] || sh.crop[3]) crop = FmtA("<a:srcRect l=\"%d\" t=\"%d\" r=\"%d\" b=\"%d\"/>", sh.crop[0], sh.crop[1], sh.crop[2], sh.crop[3]);
        sx += "<p:pic><p:nvPicPr>" + nv + "<p:cNvPicPr><a:picLocks noChangeAspect=\"1\"/></p:cNvPicPr>" + (sh.phName.empty() ? std::string("<p:nvPr/>") : PhXml(sh)) + "</p:nvPicPr>" +
              "<p:blipFill><a:blip r:embed=\"" + id + "\"/>" + crop + "<a:stretch><a:fillRect/></a:stretch></p:blipFill>" +
              "<p:spPr>" + XfrmXml(sh) + "<a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom>" +
              (sh.line >= 0 ? FmtA("<a:ln w=\"%d\">", sh.lineW) + Clr(sh.line) + "</a:ln>" : std::string()) + (sh.shadow ? kShadow : "") + "</p:spPr></p:pic>";
        continue;
      }
      if (sh.kind == Kind::Table) {
        const Table& t = sh.table;
        sx += "<p:graphicFrame><p:nvGraphicFramePr>" + nv + "<p:cNvGraphicFramePr><a:graphicFrameLocks noGrp=\"1\"/></p:cNvGraphicFramePr><p:nvPr/></p:nvGraphicFramePr>" + XfrmXml(sh, "p:xfrm") +
              "<a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/table\"><a:tbl><a:tblPr";
        if (t.firstRow) sx += " firstRow=\"1\"";
        if (t.firstCol) sx += " firstCol=\"1\"";
        if (t.lastRow) sx += " lastRow=\"1\"";
        if (t.lastCol) sx += " lastCol=\"1\"";
        if (t.bandRow) sx += " bandRow=\"1\"";
        if (t.bandCol) sx += " bandCol=\"1\"";
        sx += ">";
        if (!t.styleId.empty()) sx += "<a:tableStyleId>" + XmlEsc(t.styleId) + "</a:tableStyleId>";
        sx += "</a:tblPr><a:tblGrid>";
        for (auto w : t.cols) sx += FmtA("<a:gridCol w=\"%lld\"/>", w);
        sx += "</a:tblGrid>";
        for (int r = 0; r < t.Rows(); r++) {
          sx += FmtA("<a:tr h=\"%lld\">", t.rows[r]);
          for (int c = 0; c < t.Cols(); c++) sx += CellXml(c < (int)t.cells[r].size() ? t.cells[r][c] : TableCell());
          sx += "</a:tr>";
        }
        sx += "</a:tbl></a:graphicData></a:graphic></p:graphicFrame>";
        continue;
      }
      bool isLine = sh.kind == Kind::Line;
      if (isLine) sx += "<p:cxnSp><p:nvCxnSpPr>" + nv + "<p:cNvCxnSpPr/><p:nvPr/></p:nvCxnSpPr>";
      else sx += "<p:sp><p:nvSpPr>" + nv + "<p:cNvSpPr" + std::string(sh.kind == Kind::Text && sh.phType == 0 ? " txBox=\"1\"" : "") + "/>" + PhXml(sh) + "</p:nvSpPr>";
      sx += "<p:spPr>" + XfrmXml(sh) + GeomXml(sh);
      sx += isLine ? std::string("<a:noFill/>") : FillXml(sh.fill, sh.fill2, sh.gradAng);
      if (sh.line >= 0) sx += FmtA("<a:ln w=\"%d\">", sh.lineW) + Clr(sh.line) + "</a:ln>";
      else sx += "<a:ln><a:noFill/></a:ln>";
      if (sh.shadow) sx += kShadow;
      sx += "</p:spPr>";
      if (isLine) { sx += "</p:cxnSp>"; continue; }
      sx += TxBody(sh) + "</p:sp>";
    }
    return sx;
  }
};

// Unique shape ids >= 2 (animations are remapped to the renumbered ids).
void FixIds(Slide& s) {
  std::set<int> used;
  std::map<int, int> remap;
  std::function<void(std::vector<Shape>&)> walk = [&](std::vector<Shape>& v) {
    for (auto& sh : v) {
      int old = sh.id;
      if (sh.id < 2 || used.count(sh.id)) {
        int n = 2;
        while (used.count(n)) n++;
        sh.id = n;
      }
      used.insert(sh.id);
      if (old >= 2 && !remap.count(old)) remap[old] = sh.id;
      walk(sh.kids);
    }
  };
  walk(s.shapes);
  std::vector<Anim> ok;
  for (auto a : s.anims) {
    auto it = remap.find(a.spid);
    if (it == remap.end()) continue;
    a.spid = it->second;
    ok.push_back(a);
  }
  s.anims = ok;
}

std::string NotesXml(const std::wstring& notes) {
  std::string body;
  size_t st = 0;
  while (true) {
    size_t e = notes.find(L'\n', st);
    std::wstring line = notes.substr(st, e == std::wstring::npos ? std::wstring::npos : e - st);
    if (!line.empty() && line.back() == L'\r') line.pop_back();
    body += "<a:p>";
    if (!line.empty()) body += "<a:r><a:rPr lang=\"" + std::string(IsChinese() ? "zh-CN" : "en-US") + "\" altLang=\"en-US\" dirty=\"0\"/><a:t>" + XmlEsc(line) + "</a:t></a:r>";
    body += "<a:endParaRPr lang=\"en-US\" dirty=\"0\"/></a:p>";
    if (e == std::wstring::npos) break;
    st = e + 1;
  }
  return std::string(kHdr) + "<p:notes " + kNs + "><p:cSld><p:spTree>" + kGrp +
         "<p:sp><p:nvSpPr><p:cNvPr id=\"2\" name=\"Slide Image Placeholder 1\"/><p:cNvSpPr><a:spLocks noGrp=\"1\" noRot=\"1\" noChangeAspect=\"1\"/></p:cNvSpPr><p:nvPr><p:ph type=\"sldImg\"/></p:nvPr></p:nvSpPr><p:spPr/></p:sp>"
         "<p:sp><p:nvSpPr><p:cNvPr id=\"3\" name=\"Notes Placeholder 2\"/><p:cNvSpPr><a:spLocks noGrp=\"1\"/></p:cNvSpPr><p:nvPr><p:ph type=\"body\" idx=\"1\"/></p:nvPr></p:nvSpPr><p:spPr/>"
         "<p:txBody><a:bodyPr/><a:lstStyle/>" + body + "</p:txBody></p:sp></p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:notes>";
}

std::string NotesMasterXml() {
  return std::string(kHdr) + "<p:notesMaster " + kNs + "><p:cSld><p:bg><p:bgRef idx=\"1001\"><a:schemeClr val=\"bg1\"/></p:bgRef></p:bg><p:spTree>" + kGrp +
         "<p:sp><p:nvSpPr><p:cNvPr id=\"2\" name=\"Slide Image Placeholder 1\"/><p:cNvSpPr><a:spLocks noGrp=\"1\" noRot=\"1\" noChangeAspect=\"1\"/></p:cNvSpPr><p:nvPr><p:ph type=\"sldImg\" idx=\"2\"/></p:nvPr></p:nvSpPr>"
         "<p:spPr><a:xfrm><a:off x=\"685800\" y=\"1143000\"/><a:ext cx=\"5486400\" cy=\"3086100\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom><a:noFill/><a:ln w=\"12700\"><a:solidFill><a:prstClr val=\"black\"/></a:solidFill></a:ln></p:spPr></p:sp>"
         "<p:sp><p:nvSpPr><p:cNvPr id=\"3\" name=\"Notes Placeholder 2\"/><p:cNvSpPr><a:spLocks noGrp=\"1\"/></p:cNvSpPr><p:nvPr><p:ph type=\"body\" sz=\"quarter\" idx=\"3\"/></p:nvPr></p:nvSpPr>"
         "<p:spPr><a:xfrm><a:off x=\"685800\" y=\"4400550\"/><a:ext cx=\"5486400\" cy=\"3600450\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></p:spPr>"
         "<p:txBody><a:bodyPr vert=\"horz\" lIns=\"91440\" tIns=\"45720\" rIns=\"91440\" bIns=\"45720\" rtlCol=\"0\"/><a:lstStyle/><a:p><a:pPr lvl=\"0\"/><a:r><a:rPr lang=\"en-US\"/><a:t>Click to edit Master text styles</a:t></a:r></a:p></p:txBody></p:sp>"
         "</p:spTree></p:cSld><p:clrMap bg1=\"lt1\" tx1=\"dk1\" bg2=\"lt2\" tx2=\"dk2\" accent1=\"accent1\" accent2=\"accent2\" accent3=\"accent3\" accent4=\"accent4\" accent5=\"accent5\" accent6=\"accent6\" hlink=\"hlink\" folHlink=\"folHlink\"/>"
         "<p:notesStyle><a:lvl1pPr marL=\"0\" algn=\"l\" defTabSz=\"914400\" rtl=\"0\" eaLnBrk=\"1\" latinLnBrk=\"0\" hangingPunct=\"1\"><a:defRPr sz=\"1200\" kern=\"1200\"><a:solidFill><a:schemeClr val=\"tx1\"/></a:solidFill><a:latin typeface=\"+mn-lt\"/><a:ea typeface=\"+mn-ea\"/><a:cs typeface=\"+mn-cs\"/></a:defRPr></a:lvl1pPr></p:notesStyle></p:notesMaster>";
}

}  // namespace

bytes WritePptx(const Deck& d) {
  ZipWriter z;
  std::map<std::string, bytes> keep = d.keep ? *d.keep : std::map<std::string, bytes>();
  std::map<std::string, std::string> types = d.keepTypes;
  std::vector<std::pair<std::string, std::string>> masters = d.masters;
  std::vector<std::pair<std::string, std::string>> layouts;  // part, type
  bool own = keep.empty() || masters.empty();
  if (own) {
    keep.clear();
    types.clear();
    masters.clear();
    DefaultParts(d, keep, types, masters, layouts);
  } else
    for (auto& l : d.layouts) layouts.push_back({l.part, l.type});
  // theme of the first master
  std::string themePart;
  {
    std::string mp = masters[0].second;
    std::string rp = Dir(mp) + "/_rels/" + mp.substr(mp.rfind('/') + 1) + ".rels";
    if (keep.count(rp)) {
      XmlNode r;
      if (ParseXml(std::string(keep[rp].begin(), keep[rp].end()), r))
        for (auto x : r.all("Relationship"))
          if (EndsWith(x->attr("Type"), "/theme")) { themePart = ResolvePart(Dir(mp), x->attr("Target")); break; }
    }
    if (!own && keep.count(themePart)) PatchTheme(keep[themePart], d);
  }
  auto layoutFor = [&](const Slide& s) -> std::string {
    if (!own && s.layout >= 0 && s.layout < (int)d.layouts.size() && keep.count(d.layouts[s.layout].part)) return d.layouts[s.layout].part;
    for (auto& l : layouts) if (!s.layoutType.empty() && l.second == s.layoutType) return l.first;
    for (auto& l : layouts) if (l.second == "blank") return l.first;
    return layouts.empty() ? std::string() : layouts[0].first;
  };
  bool anyNotes = false;
  for (auto& s : d.slides) if (!Trim(s.notes).empty()) anyNotes = true;
  int themeNo = 1;
  while (keep.count(FmtA("ppt/theme/theme%d.xml", themeNo))) themeNo++;
  std::string notesTheme = FmtA("ppt/theme/theme%d.xml", themeNo);
  // ---- content types
  std::string ct = std::string(kHdr) + "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                   "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>"
                   "<Default Extension=\"png\" ContentType=\"image/png\"/><Default Extension=\"jpeg\" ContentType=\"image/jpeg\"/>";
  std::set<std::string> exts = {"rels", "xml", "png", "jpeg"};
  for (auto& kv : keep) {
    size_t dot = kv.first.rfind('.');
    std::string ext = dot == std::string::npos ? "" : LowerA(kv.first.substr(dot + 1));
    if (ext == "rels") continue;
    auto ty = types.find(kv.first);
    if (ty == types.end()) continue;
    if (ext == "xml" || ext.empty()) ct += "<Override PartName=\"/" + XmlEsc(kv.first) + "\" ContentType=\"" + XmlEsc(ty->second) + "\"/>";
    else if (!exts.count(ext)) { exts.insert(ext); ct += "<Default Extension=\"" + XmlEsc(ext) + "\" ContentType=\"" + XmlEsc(ty->second) + "\"/>"; }
  }
  ct += "<Override PartName=\"/ppt/presentation.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.presentation.main+xml\"/>"
        "<Override PartName=\"/ppt/presProps.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.presProps+xml\"/>"
        "<Override PartName=\"/ppt/viewProps.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.viewProps+xml\"/>"
        "<Override PartName=\"/docProps/core.xml\" ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/>"
        "<Override PartName=\"/docProps/app.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.extended-properties+xml\"/>";
  if (!keep.count("ppt/tableStyles.xml")) ct += "<Override PartName=\"/ppt/tableStyles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.tableStyles+xml\"/>";
  if (anyNotes)
    ct += "<Override PartName=\"/ppt/notesMasters/notesMaster1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.notesMaster+xml\"/>"
          "<Override PartName=\"/" + notesTheme + "\" ContentType=\"application/vnd.openxmlformats-officedocument.theme+xml\"/>";
  for (size_t i = 0; i < d.slides.size(); i++) {
    ct += FmtA("<Override PartName=\"/ppt/slides/slide%d.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slide+xml\"/>", (int)i + 1);
    if (!Trim(d.slides[i].notes).empty()) ct += FmtA("<Override PartName=\"/ppt/notesSlides/notesSlide%d.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.notesSlide+xml\"/>", (int)i + 1);
  }
  ct += "</Types>";
  z.Add("[Content_Types].xml", ct);
  z.Add("_rels/.rels", std::string(kHdr) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">" +
                           Rel("rId1", "officeDocument", "ppt/presentation.xml") +
                           "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/>" +
                           Rel("rId3", "extended-properties", "docProps/app.xml") + "</Relationships>");
  // ---- kept parts
  for (auto& kv : keep) z.Add(kv.first, kv.second);
  // ---- presentation
  std::string pres = std::string(kHdr) + "<p:presentation " + kNs + " saveSubsetFonts=\"1\"><p:sldMasterIdLst>";
  std::string prels = std::string(kHdr) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">";
  for (size_t i = 0; i < masters.size(); i++) {
    pres += "<p:sldMasterId id=\"" + XmlEsc(masters[i].first) + FmtA("\" r:id=\"rId%d\"/>", (int)i + 1);
    prels += Rel(FmtA("rId%d", (int)i + 1), "slideMaster", RelTarget("ppt/presentation.xml", masters[i].second));
  }
  pres += "</p:sldMasterIdLst>";
  if (anyNotes) {
    pres += "<p:notesMasterIdLst><p:notesMasterId r:id=\"rIdNm\"/></p:notesMasterIdLst>";
    prels += Rel("rIdNm", "notesMaster", "notesMasters/notesMaster1.xml");
  }
  pres += "<p:sldIdLst>";
  int imgNo = 0;
  for (size_t i = 0; i < d.slides.size(); i++) {
    Slide s = d.slides[i];
    FixIds(s);
    pres += FmtA("<p:sldId id=\"%d\" r:id=\"rIdS%d\"/>", 256 + (int)i, (int)i + 1);
    prels += Rel(FmtA("rIdS%d", (int)i + 1), "slide", FmtA("slides/slide%d.xml", (int)i + 1));
    std::string part = FmtA("ppt/slides/slide%d.xml", (int)i + 1);
    std::string sx = std::string(kHdr) + "<p:sld " + kNs;
    if (s.hideMaster) sx += " showMasterSp=\"0\"";
    if (s.hidden) sx += " show=\"0\"";
    sx += "><p:cSld>";
    SlideWriter w{z, imgNo};
    w.rels = std::string(kHdr) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">" + Rel("rId1", "slideLayout", RelTarget(part, layoutFor(s)));
    if (!s.bgImage.empty()) {
      std::string id = w.Image(s.bgImage, SniffImageExt(s.bgImage));
      sx += "<p:bg><p:bgPr><a:blipFill dpi=\"0\" rotWithShape=\"1\"><a:blip r:embed=\"" + id + "\"/><a:srcRect/><a:stretch><a:fillRect/></a:stretch></a:blipFill><a:effectLst/></p:bgPr></p:bg>";
    } else if (s.bg >= 0) sx += "<p:bg><p:bgPr>" + FillXml(s.bg, s.bg2, s.bgAng) + "<a:effectLst/></p:bgPr></p:bg>";
    sx += std::string("<p:spTree>") + kGrp + w.Shapes(s.shapes) + "</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr>";
    sx += TransXml(s.trans);
    TimingWriter tw;
    sx += tw.Write(s, w.kinds);
    sx += "</p:sld>";
    if (!Trim(s.notes).empty()) {
      std::string np = FmtA("ppt/notesSlides/notesSlide%d.xml", (int)i + 1);
      w.rels += Rel("rIdN", "notesSlide", RelTarget(part, np));
      z.Add(np, NotesXml(s.notes));
      z.Add(FmtA("ppt/notesSlides/_rels/notesSlide%d.xml.rels", (int)i + 1),
            std::string(kHdr) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">" + Rel("rId1", "notesMaster", "../notesMasters/notesMaster1.xml") +
                Rel("rId2", "slide", FmtA("../slides/slide%d.xml", (int)i + 1)) + "</Relationships>");
    }
    w.rels += "</Relationships>";
    z.Add(part, sx);
    z.Add(FmtA("ppt/slides/_rels/slide%d.xml.rels", (int)i + 1), w.rels);
  }
  pres += FmtA("</p:sldIdLst><p:sldSz cx=\"%lld\" cy=\"%lld\"/><p:notesSz cx=\"6858000\" cy=\"9144000\"/>", d.cx, d.cy);
  if (!own && !d.defaultTextStyle.empty()) pres += d.defaultTextStyle;
  pres += "</p:presentation>";
  prels += Rel("rIdPp", "presProps", "presProps.xml") + Rel("rIdVp", "viewProps", "viewProps.xml") + Rel("rIdTs", "tableStyles", "tableStyles.xml");
  if (!themePart.empty()) prels += Rel("rIdTh", "theme", RelTarget("ppt/presentation.xml", themePart));
  prels += "</Relationships>";
  z.Add("ppt/presentation.xml", pres);
  z.Add("ppt/_rels/presentation.xml.rels", prels);
  z.Add("ppt/presProps.xml", std::string(kHdr) + "<p:presentationPr " + kNs + "/>");
  z.Add("ppt/viewProps.xml", std::string(kHdr) + "<p:viewPr " + kNs + "><p:normalViewPr><p:restoredLeft sz=\"15620\"/><p:restoredTop sz=\"94660\"/></p:normalViewPr><p:gridSpacing cx=\"76200\" cy=\"76200\"/></p:viewPr>");
  if (!keep.count("ppt/tableStyles.xml"))
    z.Add("ppt/tableStyles.xml", std::string(kHdr) + "<a:tblStyleLst xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" def=\"{5C22544A-7EE6-4342-B048-85BDC9FD1C3A}\"/>");
  if (anyNotes) {
    z.Add(notesTheme, ThemeXml(d));
    z.Add("ppt/notesMasters/notesMaster1.xml", NotesMasterXml());
    z.Add("ppt/notesMasters/_rels/notesMaster1.xml.rels", std::string(kHdr) + "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">" +
                                                              Rel("rId1", "theme", RelTarget("ppt/notesMasters/notesMaster1.xml", notesTheme)) + "</Relationships>");
  }
  z.Add("docProps/core.xml", CorePropsXml(L"", L""));
  z.Add("docProps/app.xml", AppPropsXml("QCOM-SmartDesk Slides"));
  return z.Finish();
}

// ================================================================ editor helpers
Slide MakeSlide(const Deck& d, int layout) {
  Slide s;
  static const char* types[] = {"title", "obj", "blank", "secHead"};
  s.layoutType = types[std::max(0, std::min(3, layout))];
  for (size_t i = 0; i < d.layouts.size(); i++) if (d.layouts[i].type == s.layoutType) { s.layout = (int)i; break; }
  if (s.layout < 0 && !d.layouts.empty())
    for (size_t i = 0; i < d.layouts.size(); i++) if (d.layouts[i].type == "blank") { s.layout = (int)i; break; }
  long long W = d.cx, H = d.cy;
  int id = 2;
  auto text = [&](long long x, long long y, long long cx, long long cy, int ph, int size, int align, int anchor, const std::wstring& name) {
    Shape sh;
    sh.kind = Kind::Text;
    sh.x = x; sh.y = y; sh.cx = cx; sh.cy = cy;
    sh.phType = ph;
    sh.defSize = size;
    sh.anchor = anchor;
    sh.name = name;
    sh.id = id++;
    sh.autofit = 1;
    // geometry / defaults of the matching placeholder of the deck's layout
    if (s.layout >= 0 && d.layouts[s.layout].type == s.layoutType)
      for (auto& p : d.layouts[s.layout].ph) {
        bool title = ph == 1 || ph == 3;
        bool match = title ? (p.phType == 1 || p.phType == 3) : (p.phType == 2 || p.phType == 4);
        if (!match) continue;
        sh.x = p.x; sh.y = p.y; sh.cx = p.cx; sh.cy = p.cy;
        sh.defSize = p.defSize; sh.defColor = p.defColor; sh.anchor = p.anchor;
        sh.phName = p.phName; sh.phIdx = p.phIdx; sh.phType = p.phType;
        break;
      }
    TextPara p;
    p.align = align;
    p.bullet = sh.phType == 2;
    p.runs.push_back(TextRun());
    sh.paras.push_back(p);
    s.shapes.push_back(sh);
  };
  if (layout == 0) {
    text(W / 8, H * 2 / 9, W * 3 / 4, H * 2 / 9, 3, 5400, 1, 2, L"Title 1");
    text(W / 8, H * 31 / 64, W * 3 / 4, H / 6, 4, 2400, 1, 0, L"Subtitle 2");
  } else if (layout == 1) {
    text(W * 5 / 72, H / 27, W * 31 / 36, H * 5 / 27, 1, 4400, 0, 1, L"Title 1");
    text(W * 5 / 72, H * 7 / 27, W * 31 / 36, H * 17 / 27, 2, 2800, 0, 0, L"Content 2");
  } else if (layout == 3) {
    text(W * 5 / 72, H * 3 / 10, W * 31 / 36, H / 4, 1, 6000, 0, 2, L"Title 1");
    text(W * 5 / 72, H * 3 / 5, W * 31 / 36, H / 6, 4, 2400, 0, 0, L"Text 2");
  }
  return s;
}

void DefaultText(const Deck& d, Shape& sh) {
  (void)d;
  if (sh.paras.empty()) { TextPara p; p.runs.push_back(TextRun()); sh.paras.push_back(p); }
}

Shape MakeTable(const Deck& d, int rows, int cols) {
  Shape sh;
  sh.kind = Kind::Table;
  sh.name = L"Table";
  Table& t = sh.table;
  t.styleId = TableStyles()[0].id;
  long long w = d.cx * 3 / 4;
  for (int c = 0; c < cols; c++) t.cols.push_back(w / cols);
  for (int r = 0; r < rows; r++) {
    t.rows.push_back(370840);
    std::vector<TableCell> row(cols);
    for (auto& cell : row) { TextPara p; p.runs.push_back(TextRun()); cell.paras.push_back(p); }
    t.cells.push_back(row);
  }
  sh.cx = (w / cols) * cols;
  sh.cy = 370840LL * rows;
  sh.x = (d.cx - sh.cx) / 2;
  sh.y = (d.cy - sh.cy) / 2;
  return sh;
}

int NextShapeId(const Slide& s) {
  int m = 1;
  std::function<void(const std::vector<Shape>&)> walk = [&](const std::vector<Shape>& v) { for (auto& sh : v) { m = std::max(m, sh.id); walk(sh.kids); } };
  walk(s.shapes);
  return m + 1;
}

}  // namespace sl
}  // namespace qcsd
