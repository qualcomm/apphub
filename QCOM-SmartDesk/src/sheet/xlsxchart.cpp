// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// DrawingML charts for SpreadsheetML: xl/charts/chartN.xml and the anchors in xl/drawings/drawingN.xml.
#include "sheet.h"
#include "../common/xml.h"
#include <cmath>
#include <algorithm>

namespace qcsd {

namespace {

const char* kAccent[] = {"4472C4", "ED7D31", "A5A5A5", "FFC000", "5B9BD5", "70AD47"};

// Concatenated text of all <a:t> descendants.
std::wstring AllText(const XmlNode* n) {
  if (!n) return L"";
  std::vector<const XmlNode*> ts;
  n->descendants("t", ts);
  std::string s;
  for (auto t : ts) s += t->text;
  return U16(s);
}

int ApplyLum(int c, const XmlNode* clr) {
  // lumMod / lumOff / tint / shade (values in 1/1000 %)
  double r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
  for (auto& m : clr->children) {
    double v = m.attrNum("val", 100000) / 100000.0;
    if (m.is("lumMod")) { r *= v; g *= v; b *= v; }
    else if (m.is("lumOff")) { r += 255 * v; g += 255 * v; b += 255 * v; }
    else if (m.is("shade")) { r *= v; g *= v; b *= v; }
    else if (m.is("tint")) { r = r * v + 255 * (1 - v); g = g * v + 255 * (1 - v); b = b * v + 255 * (1 - v); }
  }
  auto cl = [](double x) { return (int)std::max(0.0, std::min(255.0, x + 0.5)); };
  return (int)RGB(cl(r), cl(g), cl(b));
}

// Colour of a <a:solidFill> (srgbClr / schemeClr / sysClr), -1 if none.
int FillColor(const XmlNode* fill) {
  if (!fill) return -1;
  COLORREF c;
  if (auto s = fill->child("srgbClr")) { if (ParseHex(s->attr("val"), c)) return ApplyLum((int)c, s); }
  if (auto s = fill->child("sysClr")) { if (ParseHex(s->attr("lastClr", "000000"), c)) return (int)c; }
  if (auto s = fill->child("schemeClr")) {
    std::string v = s->attr("val");
    const char* hex = nullptr;
    if (v.size() == 7 && v.compare(0, 6, "accent") == 0 && v[6] >= '1' && v[6] <= '6') hex = kAccent[v[6] - '1'];
    else if (v == "tx1" || v == "dk1") hex = "000000";
    else if (v == "bg1" || v == "lt1") hex = "FFFFFF";
    else if (v == "tx2" || v == "dk2") hex = "44546A";
    if (hex && ParseHex(hex, c)) return ApplyLum((int)c, s);
  }
  return -1;
}

void ReadRef(const XmlNode* holder, std::wstring& ref, std::vector<std::wstring>* strs, std::vector<double>* nums) {
  if (!holder) return;
  for (auto& k : holder->children) {
    if (k.is("strRef") || k.is("numRef") || k.is("multiLvlStrRef")) {
      if (auto f = k.child("f")) ref = FormulaFromFile(U16(f->text));
      const XmlNode* cache = k.child("strCache");
      if (!cache) cache = k.child("numCache");
      if (!cache) if (auto mc = k.child("multiLvlStrCache")) cache = mc->child("lvl");
      if (cache) {
        int n = cache->child("ptCount") ? cache->child("ptCount")->attrInt("val") : 0;
        n = std::min(n, 100000);
        if (strs) strs->assign(n, L"");
        if (nums) nums->assign(n, NAN);
        for (auto pt : cache->all("pt")) {
          int i = pt->attrInt("idx");
          if (i < 0 || i >= n) continue;
          std::wstring v = pt->child("v") ? U16(pt->child("v")->text) : L"";
          if (strs) (*strs)[i] = v;
          if (nums) (*nums)[i] = _wtof(v.c_str());
        }
      }
    } else if (k.is("strLit") || k.is("numLit")) {
      int n = k.child("ptCount") ? std::min(k.child("ptCount")->attrInt("val"), 100000) : 0;
      if (strs) strs->assign(n, L"");
      if (nums) nums->assign(n, NAN);
      for (auto pt : k.all("pt")) {
        int i = pt->attrInt("idx");
        if (i < 0 || i >= n) continue;
        std::wstring v = pt->child("v") ? U16(pt->child("v")->text) : L"";
        if (strs) (*strs)[i] = v;
        if (nums) (*nums)[i] = _wtof(v.c_str());
      }
    }
  }
}

std::string Esc(const std::wstring& s) { return XmlEsc(s); }

std::string Hex(int c) { return U8(ColorHex((COLORREF)c)); }

std::string RichText(const std::wstring& t, int sz) {
  return "<c:tx><c:rich><a:bodyPr/><a:lstStyle/><a:p><a:pPr><a:defRPr" + (sz ? FmtA(" sz=\"%d\"", sz) : std::string()) + " b=\"0\"/></a:pPr><a:r><a:rPr lang=\"en-US\"" +
         (sz ? FmtA(" sz=\"%d\"", sz) : std::string()) + " b=\"0\"/><a:t>" + Esc(t) + "</a:t></a:r></a:p></c:rich></c:tx>";
}

}  // namespace

int ChartPaletteColor(int i) {
  COLORREF c = 0;
  ParseHex(kAccent[((i % 6) + 6) % 6], c);
  if (i >= 6) {  // darker variants for the second round
    c = RGB(GetRValue(c) * 3 / 5, GetGValue(c) * 3 / 5, GetBValue(c) * 3 / 5);
  }
  return (int)c;
}

bool ReadChartXml(const std::string& xml, Chart& ch) {
  XmlNode root;
  if (!ParseXml(xml, root)) return false;
  const XmlNode* chart = root.child("chart");
  if (!chart) return false;
  const XmlNode* plot = chart->child("plotArea");
  if (!plot) return false;
  bool typeSet = false;
  for (auto& k : plot->children) {
    std::string n = k.local();
    int type = -1;
    if (n == "barChart" || n == "bar3DChart") type = k.child("barDir") && k.child("barDir")->attr("val") == "bar" ? CH_BAR : CH_COLUMN;
    else if (n == "lineChart" || n == "line3DChart" || n == "radarChart" || n == "stockChart") type = CH_LINE;
    else if (n == "pieChart" || n == "pie3DChart" || n == "doughnutChart" || n == "ofPieChart") type = CH_PIE;
    else if (n == "areaChart" || n == "area3DChart") type = CH_AREA;
    else if (n == "scatterChart" || n == "bubbleChart") type = CH_SCATTER;
    if (type < 0) continue;
    if (!typeSet) {
      ch.type = type;
      typeSet = true;
      if (auto g = k.child("grouping")) {
        std::string gv = g->attr("val");
        ch.grouping = gv == "stacked" ? 1 : gv == "percentStacked" ? 2 : 0;
      }
    }
    for (auto ser : k.all("ser")) {
      ChartSeries s;
      if (auto tx = ser->child("tx")) {
        std::vector<std::wstring> nm;
        ReadRef(tx, s.nameRef, &nm, nullptr);
        if (!nm.empty()) s.name = nm[0];
        if (auto v = tx->child("v")) s.name = U16(v->text);
      }
      if (auto sp = ser->child("spPr")) {
        s.color = FillColor(sp->child("solidFill"));
        if (s.color < 0) if (auto ln = sp->child("ln")) s.color = FillColor(ln->child("solidFill"));
      }
      if (s.color < 0 && type == CH_SCATTER)
        if (auto mk = ser->child("marker")) if (auto sp = mk->child("spPr")) s.color = FillColor(sp->child("solidFill"));
      const XmlNode* cat = ser->child(type == CH_SCATTER ? "xVal" : "cat");
      const XmlNode* val = ser->child(type == CH_SCATTER ? "yVal" : "val");
      if (!cat) cat = ser->child("cat");
      if (!val) val = ser->child("val");
      ReadRef(cat, s.catRef, &s.cacheCat, nullptr);
      ReadRef(val, s.valRef, nullptr, &s.cacheVal);
      ch.series.push_back(s);
    }
  }
  if (!typeSet) return false;
  // title
  bool autoDel = chart->child("autoTitleDeleted") && chart->child("autoTitleDeleted")->attr("val") != "0";
  if (auto t = chart->child("title")) {
    ch.title = AllText(t->child("tx"));
    if (ch.title.empty() && ch.series.size() == 1) ch.title = ch.series[0].name.empty() ? L"" : ch.series[0].name;
    if (ch.title.empty()) ch.title = tr(L"Chart Title", L"图表标题");
  } else if (!autoDel && ch.series.size() == 1 && !ch.series[0].name.empty()) ch.title = ch.series[0].name;
  // axes
  ch.majorGrid = false;
  for (auto& k : plot->children) {
    if (!(k.is("catAx") || k.is("valAx") || k.is("dateAx"))) continue;
    std::string pos = k.child("axPos") ? k.child("axPos")->attr("val") : "";
    bool horizontal = pos == "b" || pos == "t";
    std::wstring t = k.child("title") ? AllText(k.child("title")) : L"";
    bool xAxis = ch.type == CH_BAR ? !horizontal : horizontal;  // category axis of a bar chart is vertical
    if (!t.empty()) (xAxis ? ch.xTitle : ch.yTitle) = t;
    if (k.child("majorGridlines") && !xAxis) ch.majorGrid = true;
    if (k.child("majorGridlines") && ch.type == CH_BAR && k.is("valAx")) ch.majorGrid = true;
  }
  // legend
  if (auto lg = chart->child("legend")) {
    std::string p = lg->child("legendPos") ? lg->child("legendPos")->attr("val") : "r";
    ch.legendPos = p == "b" ? 2 : p == "t" ? 3 : p == "l" ? 4 : 1;
  } else ch.legendPos = 0;
  return true;
}

std::string WriteChartXml(Workbook& wb, int sheet, const Chart& ch) {
  std::string x =
      "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<c:chartSpace xmlns:c=\"http://schemas.openxmlformats.org/drawingml/2006/chart\" "
      "xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
      "<c:roundedCorners val=\"0\"/><c:chart>";
  if (!ch.title.empty()) x += "<c:title>" + RichText(ch.title, 1400) + "<c:overlay val=\"0\"/></c:title><c:autoTitleDeleted val=\"0\"/>";
  else x += "<c:autoTitleDeleted val=\"1\"/>";
  x += "<c:plotArea><c:layout/>";
  const bool pie = ch.type == CH_PIE, scatter = ch.type == CH_SCATTER;
  const char* grouping = ch.grouping == 1 ? "stacked" : ch.grouping == 2 ? "percentStacked" : (ch.type == CH_COLUMN || ch.type == CH_BAR) ? "clustered" : "standard";
  switch (ch.type) {
    case CH_COLUMN: case CH_BAR:
      x += std::string("<c:barChart><c:barDir val=\"") + (ch.type == CH_BAR ? "bar" : "col") + "\"/><c:grouping val=\"" + grouping + "\"/><c:varyColors val=\"0\"/>";
      break;
    case CH_LINE: x += std::string("<c:lineChart><c:grouping val=\"") + grouping + "\"/><c:varyColors val=\"0\"/>"; break;
    case CH_AREA: x += std::string("<c:areaChart><c:grouping val=\"") + grouping + "\"/><c:varyColors val=\"0\"/>"; break;
    case CH_PIE: x += "<c:pieChart><c:varyColors val=\"1\"/>"; break;
    case CH_SCATTER: x += "<c:scatterChart><c:scatterStyle val=\"lineMarker\"/><c:varyColors val=\"0\"/>"; break;
  }
  for (size_t i = 0; i < ch.series.size(); i++) {
    const ChartSeries& s = ch.series[i];
    int color = s.color >= 0 ? s.color : ChartPaletteColor((int)i);
    x += FmtA("<c:ser><c:idx val=\"%d\"/><c:order val=\"%d\"/>", (int)i, (int)i);
    // name
    std::wstring name = s.name;
    std::vector<Value> nv;
    if (!s.nameRef.empty() && wb.RefValues(sheet, s.nameRef, nv) && !nv.empty()) name = nv[0].t == Value::Empty ? L"" : FormatValue(nv[0], L"General");
    if (!s.nameRef.empty())
      x += "<c:tx><c:strRef><c:f>" + Esc(FormulaToFile(s.nameRef)) + "</c:f><c:strCache><c:ptCount val=\"1\"/><c:pt idx=\"0\"><c:v>" + Esc(name) + "</c:v></c:pt></c:strCache></c:strRef></c:tx>";
    else if (!name.empty()) x += "<c:tx><c:v>" + Esc(name) + "</c:v></c:tx>";
    // fill
    if (ch.type == CH_LINE) x += "<c:spPr><a:ln w=\"28575\" cap=\"rnd\"><a:solidFill><a:srgbClr val=\"" + Hex(color) + "\"/></a:solidFill><a:round/></a:ln></c:spPr><c:marker><c:symbol val=\"none\"/></c:marker>";
    else if (scatter)
      x += "<c:spPr><a:ln w=\"19050\"><a:noFill/></a:ln></c:spPr><c:marker><c:symbol val=\"circle\"/><c:size val=\"6\"/><c:spPr><a:solidFill><a:srgbClr val=\"" + Hex(color) +
           "\"/></a:solidFill><a:ln><a:solidFill><a:srgbClr val=\"" + Hex(color) + "\"/></a:solidFill></a:ln></c:spPr></c:marker>";
    else if (!pie || s.color >= 0) x += "<c:spPr><a:solidFill><a:srgbClr val=\"" + Hex(color) + "\"/></a:solidFill></c:spPr>";
    if (ch.type == CH_COLUMN || ch.type == CH_BAR) x += "<c:invertIfNegative val=\"0\"/>";
    if (pie) {
      // explicit point colours so every viewer shows the same palette
      std::vector<Value> vv;
      int n = wb.RefValues(sheet, s.valRef, vv) ? (int)vv.size() : (int)s.cacheVal.size();
      if (s.color < 0)
        for (int k = 0; k < n && k < 255; k++)
          x += FmtA("<c:dPt><c:idx val=\"%d\"/><c:bubble3D val=\"0\"/><c:spPr><a:solidFill><a:srgbClr val=\"", k) + Hex(ChartPaletteColor(k)) +
               "\"/></a:solidFill><a:ln w=\"19050\"><a:solidFill><a:srgbClr val=\"FFFFFF\"/></a:solidFill></a:ln></c:spPr></c:dPt>";
    }
    // categories / x values
    if (!s.catRef.empty() || !s.cacheCat.empty()) {
      std::vector<Value> cv;
      bool ok = !s.catRef.empty() && wb.RefValues(sheet, s.catRef, cv);
      bool allNum = true;
      if (ok) { for (auto& v : cv) if (v.t != Value::Num && v.t != Value::Empty) allNum = false; }
      else { cv.clear(); for (auto& t : s.cacheCat) cv.push_back(Value::Text(t)); allNum = false; }
      if (scatter && !allNum) allNum = false;
      const char* tag = scatter ? "c:xVal" : "c:cat";
      std::string ref = s.catRef.empty() ? "" : "<c:f>" + Esc(FormulaToFile(s.catRef)) + "</c:f>";
      x += std::string("<") + tag + ">";
      if (allNum) {
        x += (s.catRef.empty() ? "<c:numLit>" : "<c:numRef>" + ref + "<c:numCache>") + std::string("<c:formatCode>General</c:formatCode>") + FmtA("<c:ptCount val=\"%d\"/>", (int)cv.size());
        for (size_t k = 0; k < cv.size(); k++) if (cv[k].t == Value::Num) x += FmtA("<c:pt idx=\"%d\"><c:v>%.15g</c:v></c:pt>", (int)k, cv[k].n);
        x += s.catRef.empty() ? "</c:numLit>" : "</c:numCache></c:numRef>";
      } else {
        x += (s.catRef.empty() ? "<c:strLit>" : "<c:strRef>" + ref + "<c:strCache>") + FmtA("<c:ptCount val=\"%d\"/>", (int)cv.size());
        for (size_t k = 0; k < cv.size(); k++) {
          std::wstring t = cv[k].t == Value::Empty ? L"" : cv[k].t == Value::Num ? FormatValue(cv[k], L"General") : FormatValue(cv[k], L"General");
          x += FmtA("<c:pt idx=\"%d\"><c:v>", (int)k) + Esc(t) + "</c:v></c:pt>";
        }
        x += s.catRef.empty() ? "</c:strLit>" : "</c:strCache></c:strRef>";
      }
      x += std::string("</") + tag + ">";
    }
    // values
    {
      std::vector<Value> vv;
      bool ok = !s.valRef.empty() && wb.RefValues(sheet, s.valRef, vv);
      if (!ok) { vv.clear(); for (double d : s.cacheVal) vv.push_back(std::isnan(d) ? Value() : Value::Number(d)); }
      const char* tag = scatter ? "c:yVal" : "c:val";
      x += std::string("<") + tag + ">";
      if (!s.valRef.empty()) x += "<c:numRef><c:f>" + Esc(FormulaToFile(s.valRef)) + "</c:f><c:numCache>";
      else x += "<c:numLit>";
      x += FmtA("<c:formatCode>General</c:formatCode><c:ptCount val=\"%d\"/>", (int)vv.size());
      for (size_t k = 0; k < vv.size(); k++) if (vv[k].t == Value::Num) x += FmtA("<c:pt idx=\"%d\"><c:v>%.15g</c:v></c:pt>", (int)k, vv[k].n);
      x += s.valRef.empty() ? "</c:numLit>" : "</c:numCache></c:numRef>";
      x += std::string("</") + tag + ">";
    }
    if (ch.type == CH_LINE || scatter) x += "<c:smooth val=\"0\"/>";
    x += "</c:ser>";
  }
  switch (ch.type) {
    case CH_COLUMN: case CH_BAR:
      x += "<c:gapWidth val=\"150\"/>";
      if (ch.grouping) x += "<c:overlap val=\"100\"/>";
      x += "<c:axId val=\"500000001\"/><c:axId val=\"500000002\"/></c:barChart>";
      break;
    case CH_LINE: x += "<c:marker val=\"1\"/><c:axId val=\"500000001\"/><c:axId val=\"500000002\"/></c:lineChart>"; break;
    case CH_AREA: x += "<c:axId val=\"500000001\"/><c:axId val=\"500000002\"/></c:areaChart>"; break;
    case CH_PIE: x += "<c:firstSliceAng val=\"0\"/></c:pieChart>"; break;
    case CH_SCATTER: x += "<c:axId val=\"500000001\"/><c:axId val=\"500000002\"/></c:scatterChart>"; break;
  }
  if (!pie) {
    bool bar = ch.type == CH_BAR;
    auto axTitle = [&](const std::wstring& t) { return t.empty() ? std::string() : "<c:title>" + RichText(t, 1000) + "<c:overlay val=\"0\"/></c:title>"; };
    std::string grid = ch.majorGrid ? "<c:majorGridlines><c:spPr><a:ln w=\"9525\"><a:solidFill><a:srgbClr val=\"D9D9D9\"/></a:solidFill></a:ln></c:spPr></c:majorGridlines>" : "";
    std::string common = "<c:majorTickMark val=\"out\"/><c:minorTickMark val=\"none\"/><c:tickLblPos val=\"nextTo\"/>";
    if (scatter)
      x += "<c:valAx><c:axId val=\"500000001\"/><c:scaling><c:orientation val=\"minMax\"/></c:scaling><c:delete val=\"0\"/><c:axPos val=\"b\"/>" + axTitle(ch.xTitle) +
           "<c:numFmt formatCode=\"General\" sourceLinked=\"1\"/>" + common + "<c:crossAx val=\"500000002\"/><c:crosses val=\"autoZero\"/><c:crossBetween val=\"midCat\"/></c:valAx>";
    else
      x += std::string("<c:catAx><c:axId val=\"500000001\"/><c:scaling><c:orientation val=\"minMax\"/></c:scaling><c:delete val=\"0\"/><c:axPos val=\"") + (bar ? "l" : "b") + "\"/>" +
           axTitle(ch.xTitle) + "<c:numFmt formatCode=\"General\" sourceLinked=\"1\"/>" + common +
           "<c:crossAx val=\"500000002\"/><c:crosses val=\"autoZero\"/><c:auto val=\"1\"/><c:lblAlgn val=\"ctr\"/><c:lblOffset val=\"100\"/><c:noMultiLvlLbl val=\"0\"/></c:catAx>";
    x += std::string("<c:valAx><c:axId val=\"500000002\"/><c:scaling><c:orientation val=\"minMax\"/></c:scaling><c:delete val=\"0\"/><c:axPos val=\"") + (bar ? "b" : "l") + "\"/>" + grid +
         axTitle(ch.yTitle) + std::string("<c:numFmt formatCode=\"") + (ch.grouping == 2 ? "0%" : "General") + "\" sourceLinked=\"1\"/>" + common +
         "<c:crossAx val=\"500000001\"/><c:crosses val=\"autoZero\"/><c:crossBetween val=\"" + (scatter ? "midCat" : "between") + "\"/></c:valAx>";
  }
  x += "</c:plotArea>";
  if (ch.legendPos) {
    const char* lp[] = {"r", "r", "b", "t", "l"};
    x += std::string("<c:legend><c:legendPos val=\"") + lp[std::min(4, ch.legendPos)] + "\"/><c:overlay val=\"0\"/></c:legend>";
  }
  x += "<c:plotVisOnly val=\"1\"/><c:dispBlanksAs val=\"gap\"/></c:chart>"
       "<c:spPr><a:solidFill><a:srgbClr val=\"FFFFFF\"/></a:solidFill><a:ln w=\"9525\"><a:solidFill><a:srgbClr val=\"D9D9D9\"/></a:solidFill></a:ln></c:spPr>"
       "</c:chartSpace>";
  return x;
}

}  // namespace qcsd
