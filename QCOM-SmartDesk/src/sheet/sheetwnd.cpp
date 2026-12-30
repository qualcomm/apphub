// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// QCOM-SmartDesk Sheet: spreadsheet window (grid, formula bar, sheet tabs).
#include "sheet.h"
#include "sheetdlg.h"
#include "../common/app.h"
#include "../common/gfx.h"
#include "../common/frame.h"
#include "../common/theme.h"
#include "../common/services.h"
#include <commctrl.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>

namespace qcsd {

bool ReadXlsx(const bytes& data, Workbook& wb, std::wstring* err);
bool ReadXls(const bytes& data, Workbook& wb, std::wstring* err);  // xlsbin.cpp
bytes WriteXlsx(Workbook& wb);
bool ReadCsv(const bytes& data, Workbook& wb, const std::wstring& name);
std::string WriteCsv(Workbook& wb, int sheet, wchar_t delim);
void DrawChart(HDC hdc, Workbook& wb, int sheet, const Chart& ch, const RECT& rc, double scale, const RECT* clip = nullptr);
int ChartPaletteColor(int i);

enum {
  S_BOLD = 2000, S_ITALIC, S_UNDER, S_STRIKE, S_COLOR, S_FILL, S_ALEFT, S_ACENTER, S_ARIGHT, S_WRAP, S_BORDER, S_MERGE,
  S_FONT, S_SIZE, S_NUMFMT, S_DECINC, S_DECDEC, S_COLOR_PICK, S_FILL_PICK, S_VTOP, S_VMID, S_VBOT,
  S_FMT_GENERAL = 2040, S_FMT_NUMBER, S_FMT_THOUSANDS, S_FMT_CURRENCY, S_FMT_CNY, S_FMT_PERCENT, S_FMT_DATE, S_FMT_DATECN, S_FMT_TIME, S_FMT_TEXT, S_FMT_CUSTOM,
  S_INS_ROW = 2060, S_INS_COL, S_DEL_ROW, S_DEL_COL, S_INS_SHEET, S_DEL_SHEET, S_REN_SHEET, S_COLW, S_ROWH, S_AUTOFIT,
  S_SORT_ASC = 2080, S_SORT_DESC, S_FREEZE, S_UNFREEZE, S_GRID, S_AUTOSUM, S_FILL_DOWN, S_FILL_RIGHT, S_CLEAR, S_CLEAR_FMT, S_FINDNEXT,
  S_PASTE_VALUES, S_GOTO, S_SHEET_LEFT, S_SHEET_RIGHT,
  // charts
  S_CHART_COL = 2100, S_CHART_COL_STACK, S_CHART_COL_PCT, S_CHART_BAR, S_CHART_BAR_STACK, S_CHART_LINE, S_CHART_LINE_STACK, S_CHART_PIE,
  S_CHART_AREA, S_CHART_AREA_STACK, S_CHART_SCATTER, S_CHART_OPTIONS, S_CHART_DELETE, S_CHART_FRONT, S_CHART_BACK,
  // conditional formatting
  S_CF_GT = 2120, S_CF_LT, S_CF_BETWEEN, S_CF_EQ, S_CF_TEXT, S_CF_DUP, S_CF_TOP10, S_CF_BOTTOM10, S_CF_ABOVEAVG, S_CF_BELOWAVG,
  S_CF_SCALE_GYR, S_CF_SCALE_RYG, S_CF_SCALE_WR, S_CF_SCALE_WB, S_CF_BAR_BLUE, S_CF_BAR_GREEN, S_CF_BAR_RED, S_CF_BAR_ORANGE, S_CF_FORMULA,
  S_CF_CLEAR_SEL, S_CF_CLEAR_SHEET, S_CF_MANAGE,
  // data
  S_FILTER = 2150, S_FILTER_CLEAR, S_FILTER_REAPPLY, S_VALIDATION, S_VALIDATION_CLEAR, S_DV_PICK,
  // rows / columns / view / review
  S_HIDE_ROWS = 2160, S_UNHIDE_ROWS, S_HIDE_COLS, S_UNHIDE_COLS, S_COMMENT_NEW, S_COMMENT_DEL, S_COMMENT_SHOW, S_COMMENT_SHOWALL,
  S_COMMENT_NEXT, S_COMMENT_PREV, S_FREEZE_ROW, S_FREEZE_COL, S_NUMFMT_DLG, S_TAB_COLOR, S_TAB_COLOR_NONE, S_TAB_COLOR_PICK,
  // page layout
  S_PAGE_AUTO = 2190, S_PAGE_PORTRAIT, S_PAGE_LANDSCAPE, S_FIT_NONE, S_FIT_PAGE, S_FIT_WIDTH, S_FIT_HEIGHT, S_PRINT_TITLES, S_PRINT_GRID,
  S_PRINT_HEAD, S_PAPER_A4, S_PAPER_LETTER, S_PAPER_A3, S_PAPER_LEGAL, S_PAGE_SETUP,
  S_STYLE_BASE = 2300,  // + index into the cell style gallery
  S_TABCOLOR_BASE = 2400,  // + index into the tab colour swatches
};

struct GalleryStyle { const wchar_t* en; const wchar_t* zh; int fill, color; bool b; int size; bool border; };
// Cell style gallery (built-in styles, colours as 0xRRGGBB)
const GalleryStyle kGallery[] = {
    {L"Normal", L"常规", -1, -1, false, 0, false},
    {L"Good", L"好", 0xC6EFCE, 0x006100, false, 0, false},
    {L"Bad", L"差", 0xFFC7CE, 0x9C0006, false, 0, false},
    {L"Neutral", L"适中", 0xFFEB9C, 0x9C5700, false, 0, false},
    {L"Calculation", L"计算", 0xF2F2F2, 0xFA7D00, true, 0, true},
    {L"Check Cell", L"检查单元格", 0xA5A5A5, 0xFFFFFF, true, 0, true},
    {L"Input", L"输入", 0xFFCC99, 0x3F3F76, false, 0, true},
    {L"Output", L"输出", 0xF2F2F2, 0x3F3F3F, true, 0, true},
    {L"Note", L"注释", 0xFFFFCC, -1, false, 0, true},
    {L"Warning Text", L"警告文本", -1, 0xFF0000, false, 0, false},
    {L"Title", L"标题", -1, 0x44546A, true, 18, false},
    {L"Heading 1", L"标题 1", -1, 0x44546A, true, 15, false},
    {L"Heading 2", L"标题 2", -1, 0x44546A, true, 13, false},
    {L"Heading 3", L"标题 3", -1, 0x44546A, true, 11, false},
    {L"Total", L"汇总", -1, -1, true, 0, true},
    {L"Accent 1", L"着色 1", 0x4472C4, 0xFFFFFF, false, 0, false},
    {L"Accent 2", L"着色 2", 0xED7D31, 0xFFFFFF, false, 0, false},
    {L"Accent 3", L"着色 3", 0xA5A5A5, 0xFFFFFF, false, 0, false},
    {L"Accent 4", L"着色 4", 0xFFC000, 0xFFFFFF, false, 0, false},
    {L"Accent 5", L"着色 5", 0x5B9BD5, 0xFFFFFF, false, 0, false},
    {L"Accent 6", L"着色 6", 0x70AD47, 0xFFFFFF, false, 0, false},
    {L"20% - Accent 1", L"20% - 着色 1", 0xD9E1F2, -1, false, 0, false},
    {L"20% - Accent 2", L"20% - 着色 2", 0xFCE4D6, -1, false, 0, false},
    {L"20% - Accent 6", L"20% - 着色 6", 0xE2EFDA, -1, false, 0, false},
};
const int kGalleryCount = sizeof(kGallery) / sizeof(kGallery[0]);
inline COLORREF Rgb(int hex) { return RGB((hex >> 16) & 255, (hex >> 8) & 255, hex & 255); }
const int kTabColors[] = {0xC00000, 0xFF0000, 0xFFC000, 0xFFFF00, 0x92D050, 0x00B050, 0x00B0F0, 0x0070C0, 0x002060, 0x7030A0, 0x808080, 0x000000};

namespace {

const wchar_t* kSheetClass = L"QCSDSheetWnd";
const wchar_t* kGridClass = L"QCSDSheetGrid";
const wchar_t* kTabsClass = L"QCSDSheetTabs";

struct ViewState { int top = 0, left = 0, curR = 0, curC = 0, ancR = 0, ancC = 0; };

struct ClipCell { int dr, dc; Cell cell; };
struct InternalClip { std::vector<ClipCell> cells; int rows = 0, cols = 0, srcR = 0, srcC = 0; DWORD seq = 0; std::map<int, CellStyle> styles; };
InternalClip g_clip;

struct SheetWnd;

struct SheetPages : PageSource {
  SheetWnd* w;
  int sheet;
  struct Pg { int r1, r2, c1, c2; bool titles; };
  std::vector<Pg> pages;
  SIZE pageTw = {11906, 16838};
  double k = 1;  // print scale (fit to page / adjust to %)
  explicit SheetPages(SheetWnd* ww, int s);
  int PageCount() override { return std::max(1, (int)pages.size()); }
  SIZE PageSizeTw() override { return pageTw; }
  void RenderPage(HDC hdc, int page, const RECT& rc) override;
};

struct SheetWnd {
  HWND hwnd = nullptr, grid = nullptr, tabs = nullptr, status = nullptr, nameBox = nullptr, fxEdit = nullptr, fxLabel = nullptr, editor = nullptr;
  HWND fontCombo = nullptr, sizeCombo = nullptr, fmtCombo = nullptr;
  Frame frame;
  Ribbon& rb = frame.rb;
  Workbook wb;
  std::vector<ViewState> views;
  std::wstring path;
  bool modified = false, headless = false;
  int zoom = 100;
  bool editing = false, editFromTyping = false, editInFx = false;
  int dragMode = 0;  // 1 select, 2 col resize, 3 row resize, 4 col header select, 5 row header select
  int dragIdx = 0, dragStart = 0, dragOrig = 0;
  std::vector<Workbook> undo, redo;
  std::map<std::wstring, HFONT> fonts;
  COLORREF fontColor = RGB(192, 0, 0), fillColor = RGB(255, 242, 204);
  std::wstring findText;
  int tabScroll = 0;
  std::vector<RECT> tabRects;
  RECT addTabRect = {};
  bool updatingUi = false;
  // charts
  int selChart = -1;  // selected chart on the active sheet
  int chartDrag = 0;  // 0 none, 1 move, 2..9 resize handles
  long long chartOrigX = 0, chartOrigY = 0;
  int chartOrigW = 0, chartOrigH = 0, chartDownX = 0, chartDownY = 0;
  bool chartMoved = false;
  bool printing = false;
  // comments / filter buttons / validation drop-down
  uint64_t hoverComment = ~0ull;
  bool trackingLeave = false;
  std::vector<std::pair<RECT, int>> filterBtns;
  RECT dvBtn = {};
  // find & replace
  HWND findDlg = nullptr;
  std::unique_ptr<Dlg> findDlgObj;
  std::wstring replaceText;
  bool findCase = false, findWhole = false, findAllSheets = false, findInFormulas = true;

  Sheet& S() { return wb.sheets[wb.active]; }
  ViewState& V() { if (views.size() < wb.sheets.size()) views.resize(wb.sheets.size()); return views[wb.active]; }
  int Z(int px) { return MulDiv(MulDiv(px, Dpi(hwnd), 96), zoom, 100); }
  int HdrW() { return Z(46); }
  int HdrH() { return Z(22); }

  std::wstring Title() {
    std::wstring n = path.empty() ? tr(L"Book1", L"工作簿1") : FileName(path);
    return (modified ? L"* " : L"") + n + L" - QCOM-SmartDesk Sheet";
  }
  void UpdateTitle() { if (hwnd) SetWindowTextW(hwnd, Title().c_str()); }
  void Changed() { modified = true; UpdateTitle(); }
  void Snapshot() {
    undo.push_back(wb);
    if (undo.size() > 40) undo.erase(undo.begin());
    redo.clear();
  }

  // ---------------------------------------------------------------- geometry
  int FrozenW() { int w = 0; for (int c = 0; c < S().freezeCols; c++) w += Z(S().ColW(c)); return w; }
  int FrozenH() { int h = 0; for (int r = 0; r < S().freezeRows; r++) h += Z(S().RowH(r)); return h; }
  int ColX(int c) {
    Sheet& s = S();
    if (c < s.freezeCols) { int x = HdrW(); for (int i = 0; i < c; i++) x += Z(s.ColW(i)); return x; }
    int x = HdrW() + FrozenW();
    int left = std::max(V().left, s.freezeCols);
    if (c >= left) { for (int i = left; i < c; i++) x += Z(s.ColW(i)); }
    else { for (int i = c; i < left; i++) x -= Z(s.ColW(i)); }
    return x;
  }
  int RowY(int r) {
    Sheet& s = S();
    if (r < s.freezeRows) { int y = HdrH(); for (int i = 0; i < r; i++) y += Z(s.RowH(i)); return y; }
    int y = HdrH() + FrozenH();
    int top = std::max(V().top, s.freezeRows);
    if (r >= top) { for (int i = top; i < r && i - top < 100000; i++) y += Z(s.RowH(i)); }
    else { for (int i = r; i < top; i++) y -= Z(s.RowH(i)); }
    return y;
  }
  RECT CellRect(int r, int c) {
    const Merge* m = S().MergeAt(r, c);
    int r2 = r, c2 = c;
    if (m) { r = m->r1; c = m->c1; r2 = m->r2; c2 = m->c2; }
    RECT rc = {ColX(c), RowY(r), 0, 0};
    rc.right = ColX(c2) + Z(S().ColW(c2));
    rc.bottom = RowY(r2) + Z(S().RowH(r2));
    return rc;
  }
  void ColAt(int x, int& c) {
    Sheet& s = S();
    int fx = HdrW() + FrozenW();
    if (x < fx) {
      int cx = HdrW();
      for (c = 0; c < s.freezeCols; c++) { cx += Z(s.ColW(c)); if (x < cx) return; }
      c = s.freezeCols;
      return;
    }
    int cx = fx;
    for (c = std::max(V().left, s.freezeCols); c < kMaxCols - 1; c++) { cx += Z(s.ColW(c)); if (x < cx) return; }
  }
  void RowAt(int y, int& r) {
    Sheet& s = S();
    int fy = HdrH() + FrozenH();
    if (y < fy) {
      int cy = HdrH();
      for (r = 0; r < s.freezeRows; r++) { cy += Z(s.RowH(r)); if (y < cy) return; }
      r = s.freezeRows;
      return;
    }
    int cy = fy;
    for (r = std::max(V().top, s.freezeRows); r < kMaxRows - 1; r++) { cy += Z(s.RowH(r)); if (y < cy) return; }
  }

  // ---------------------------------------------------------------- fonts
  HFONT FontFor(const CellStyle& st, double scale) {
    int h = (int)(st.sizePt * scale * 96.0 / 72.0 + 0.5);
    std::wstring face = st.font.empty() ? wb.defFont : st.font;
    std::wstring key = Fmt(L"%s|%d|%d%d%d%d", face.c_str(), h, st.b, st.i, st.u, st.strike);
    auto it = fonts.find(key);
    if (it != fonts.end()) return it->second;
    HFONT f = CreateFontW(-std::max(1, h), 0, 0, 0, st.b ? FW_BOLD : FW_NORMAL, st.i, st.u, st.strike, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face.c_str());
    fonts[key] = f;
    return f;
  }
  void ClearFonts() { for (auto& kv : fonts) DeleteObject(kv.second); fonts.clear(); }

  // Draws cells [r1..r2]x[c1..c2]; xs/ys are the left/top device coordinates of each column/row.
  void DrawCells(HDC dc, int sheet, const std::vector<int>& rows, const std::vector<int>& ys, const std::vector<int>& cols,
                 const std::vector<int>& xs, double scale, bool grid, std::map<std::wstring, HFONT>* fontCache) {
    Sheet& s = wb.sheets[sheet];
    auto colW = [&](size_t i) { return (int)(s.ColW(cols[i]) * scale + 0.5); };
    auto rowH = [&](size_t i) { return (int)(s.RowH(rows[i]) * scale + 0.5); };
    (void)fontCache;
    HPEN gridPen = CreatePen(PS_SOLID, 1, RGB(218, 220, 224));
    HPEN borderPen = CreatePen(PS_SOLID, std::max(1, (int)(scale + 0.5)), RGB(0, 0, 0));
    SetBkMode(dc, TRANSPARENT);
    std::vector<const Merge*> drawnMerges;
    // conditional formats of the visible cells
    std::unordered_map<uint64_t, CfResult> cfs;
    if (!s.condFmts.empty()) {
      wb.PrepareCf(sheet);
      for (int r : rows)
        for (int c : cols) { CfResult cr; if (wb.EvalCf(sheet, r, c, cr)) cfs[CellKey(r, c)] = cr; }
    }
    auto cfAt = [&](int r, int c) -> const CfResult* { if (cfs.empty()) return nullptr; auto it = cfs.find(CellKey(r, c)); return it == cfs.end() ? nullptr : &it->second; };
    auto drawBar = [&](const CfResult* cf, RECT f) {
      if (!cf || cf->bar < 0) return;
      int pad = std::max(1, (int)(2 * scale));
      RECT b = {f.left + pad, f.top + pad, f.left + pad + (int)((f.right - f.left - 2 * pad) * cf->bar), f.bottom - pad - 1};
      if (b.right <= b.left || b.bottom <= b.top) return;
      COLORREF bc = (COLORREF)cf->barColor;
      TRIVERTEX vx[2] = {{b.left, b.top, (COLOR16)(GetRValue(bc) << 8), (COLOR16)(GetGValue(bc) << 8), (COLOR16)(GetBValue(bc) << 8), 0},
                         {b.right, b.bottom, (COLOR16)(0xFF00), (COLOR16)(0xFF00), (COLOR16)(0xFF00), 0}};
      vx[1].Red = (COLOR16)((GetRValue(bc) + (255 - GetRValue(bc)) * 3 / 4) << 8);
      vx[1].Green = (COLOR16)((GetGValue(bc) + (255 - GetGValue(bc)) * 3 / 4) << 8);
      vx[1].Blue = (COLOR16)((GetBValue(bc) + (255 - GetBValue(bc)) * 3 / 4) << 8);
      GRADIENT_RECT gr = {0, 1};
      GradientFill(dc, vx, 2, &gr, 1, GRADIENT_FILL_RECT_H);
      HBRUSH ob = CreateSolidBrush(bc);
      FrameRect(dc, &b, ob);
      DeleteObject(ob);
    };
    // pass 1: fills and gridlines
    for (size_t ri = 0; ri < rows.size(); ri++) {
      int r = rows[ri], y = ys[ri], h = rowH(ri);
      if (h <= 0) continue;
      for (size_t ci = 0; ci < cols.size(); ci++) {
        int c = cols[ci], x = xs[ci], w = colW(ci);
        if (w <= 0) continue;
        const Cell* cell = s.Get(r, c);
        const CellStyle& st = wb.styles[cell ? cell->style : 0];
        if (s.MergeAt(r, c)) continue;
        int fill = st.fill;
        const CfResult* cf = cfAt(r, c);
        if (cf) { if (cf->scaleColor >= 0) fill = cf->scaleColor; if (cf->style.fill >= 0) fill = cf->style.fill; }
        if (fill >= 0) {
          RECT f = {x, y, x + w, y + h};
          HBRUSH b = CreateSolidBrush((COLORREF)fill);
          FillRect(dc, &f, b);
          DeleteObject(b);
        }
        if (cf) drawBar(cf, RECT{x, y, x + w, y + h});
        if (grid) {
          HGDIOBJ op = SelectObject(dc, gridPen);
          MoveToEx(dc, x + w - 1, y, nullptr); LineTo(dc, x + w - 1, y + h);
          MoveToEx(dc, x, y + h - 1, nullptr); LineTo(dc, x + w, y + h - 1);
          SelectObject(dc, op);
        }
      }
    }
    auto colPos = [&](int c, int& x, int& w) -> bool {
      for (size_t i = 0; i < cols.size(); i++) if (cols[i] == c) { x = xs[i]; w = colW(i); return true; }
      return false;
    };
    // pass 2: text, borders, merges
    for (size_t ri = 0; ri < rows.size(); ri++) {
      int r = rows[ri], y = ys[ri], h = rowH(ri);
      if (h <= 0) continue;
      for (size_t ci = 0; ci < cols.size(); ci++) {
        int c = cols[ci], x = xs[ci], w = colW(ci);
        if (w <= 0) continue;
        RECT cr = {x, y, x + w, y + h};
        const Merge* m = s.MergeAt(r, c);
        int cellR = r, cellC = c;
        if (m) {
          if (std::find(drawnMerges.begin(), drawnMerges.end(), m) != drawnMerges.end()) continue;
          drawnMerges.push_back(m);
          // compute merged rect from visible rows/cols (relative positions)
          int mx = x, my = y;
          for (int cc = c; cc > m->c1; cc--) mx -= (int)(s.ColW(cc - 1) * scale + 0.5);
          for (int rr = r; rr > m->r1; rr--) my -= (int)(s.RowH(rr - 1) * scale + 0.5);
          int mw = 0, mh = 0;
          for (int cc = m->c1; cc <= m->c2; cc++) mw += (int)(s.ColW(cc) * scale + 0.5);
          for (int rr = m->r1; rr <= m->r2; rr++) mh += (int)(s.RowH(rr) * scale + 0.5);
          cr = {mx, my, mx + mw, my + mh};
          cellR = m->r1; cellC = m->c1;
          const Cell* mc = s.Get(cellR, cellC);
          const CellStyle& mst = wb.styles[mc ? mc->style : 0];
          HBRUSH b = CreateSolidBrush(mst.fill >= 0 ? (COLORREF)mst.fill : RGB(255, 255, 255));
          FillRect(dc, &cr, b);
          DeleteObject(b);
          if (grid) {
            HGDIOBJ op = SelectObject(dc, gridPen);
            HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
            Rectangle(dc, cr.left - 1, cr.top - 1, cr.right, cr.bottom);
            SelectObject(dc, ob);
            SelectObject(dc, op);
          }
        }
        const Cell* cell = s.Get(cellR, cellC);
        if (!printing && !s.comments.empty() && s.comments.count(CellKey(cellR, cellC))) {
          int t = std::max(4, (int)(5 * scale));
          POINT tri[3] = {{cr.right - t - 1, cr.top}, {cr.right - 1, cr.top}, {cr.right - 1, cr.top + t}};
          HBRUSH rb2 = CreateSolidBrush(RGB(204, 0, 0));
          HGDIOBJ ob = SelectObject(dc, rb2);
          HGDIOBJ op = SelectObject(dc, GetStockObject(NULL_PEN));
          Polygon(dc, tri, 3);
          SelectObject(dc, op);
          SelectObject(dc, ob);
          DeleteObject(rb2);
        }
        const Value* pv = s.ValueAt(cellR, cellC);
        if (!cell && !pv) continue;
        const CfResult* cf = cfAt(cellR, cellC);
        CellStyle st = wb.styles[cell ? cell->style : 0];
        if (m && cf) {
          int fill = cf->scaleColor >= 0 ? cf->scaleColor : -1;
          if (cf->style.fill >= 0) fill = cf->style.fill;
          if (fill >= 0) { HBRUSH b = CreateSolidBrush((COLORREF)fill); FillRect(dc, &cr, b); DeleteObject(b); }
          drawBar(cf, cr);
        }
        if (cf) {
          st.b = st.b || cf->style.b;
          st.i = st.i || cf->style.i;
          st.u = st.u || cf->style.u;
          st.strike = st.strike || cf->style.strike;
          if (cf->style.color >= 0) st.color = cf->style.color;
        }
        if (st.border) {
          HGDIOBJ op = SelectObject(dc, borderPen);
          HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
          Rectangle(dc, cr.left - 1, cr.top - 1, cr.right, cr.bottom);
          SelectObject(dc, ob);
          SelectObject(dc, op);
        }
        if (!pv || pv->t == Value::Empty) continue;
        const Value& cv = *pv;
        bool negRed = false;
        std::wstring text = FormatValue(cv, st.fmt, &negRed);
        if (text.empty()) continue;
        int align = st.align;
        if (align == 0) align = (cv.t == Value::Num) ? 3 : (cv.t == Value::Bool || cv.t == Value::Err) ? 2 : 1;
        HGDIOBJ of = SelectObject(dc, FontFor(st, scale));
        COLORREF tc = st.color >= 0 ? (COLORREF)st.color : RGB(0, 0, 0);
        if (negRed && cv.n < 0) tc = RGB(255, 0, 0);
        SetTextColor(dc, tc);
        int pad = std::max(1, (int)(2 * scale));
        RECT tr = cr;
        tr.left += pad;
        tr.right -= pad;
        // overflow of left-aligned text into empty neighbours
        if (!m && !st.wrap && align == 1 && cv.t == Value::Str) {
          SIZE sz;
          GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &sz);
          int cc = c + 1;
          while (tr.right - tr.left < sz.cx && cc < c + 30 && !s.ValueAt(r, cc) && !s.MergeAt(r, cc)) {
            int nx, nw;
            if (!colPos(cc, nx, nw)) break;
            tr.right = nx + nw - pad;
            cc++;
          }
        }
        if (cv.t == Value::Num && !st.wrap) {
          SIZE sz;
          GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &sz);
          if (sz.cx > tr.right - tr.left) text = std::wstring(std::max<size_t>(1, (tr.right - tr.left) / std::max<LONG>(1, sz.cx / (LONG)text.size())), L'#');
        }
        UINT fl = DT_NOPREFIX | (align == 2 ? DT_CENTER : align == 3 ? DT_RIGHT : DT_LEFT);
        if (st.wrap) {
          fl |= DT_WORDBREAK;
          RECT calc = tr;
          DrawTextW(dc, text.c_str(), -1, &calc, fl | DT_CALCRECT);
          int th = calc.bottom - calc.top;
          if (st.valign == 1) tr.top += std::max(0L, (tr.bottom - tr.top - th) / 2);
          else if (st.valign == 2) tr.top = std::max(tr.top, tr.bottom - th - 1);
        } else {
          fl |= DT_SINGLELINE | (st.valign == 0 ? DT_TOP : st.valign == 1 ? DT_VCENTER : DT_BOTTOM);
          if (st.valign == 2) tr.bottom -= std::max(1, (int)(2 * scale));
        }
        HRGN clip = CreateRectRgn(cr.left, cr.top, std::max(cr.right, tr.right + pad), cr.bottom);
        SaveDC(dc);
        ExtSelectClipRgn(dc, clip, RGN_AND);
        DrawTextW(dc, text.c_str(), (int)text.size(), &tr, fl);
        RestoreDC(dc, -1);
        DeleteObject(clip);
        SelectObject(dc, of);
      }
    }
    DeleteObject(gridPen);
    DeleteObject(borderPen);
  }

  void PaintGrid(HDC dc) {
    RECT rc;
    GetClientRect(grid, &rc);
    FillRect(dc, &rc, (HBRUSH)GetStockObject(WHITE_BRUSH));
    Sheet& s = S();
    ViewState& v = V();
    double scale = Dpi(hwnd) / 96.0 * zoom / 100.0;
    int hw = HdrW(), hh = HdrH();
    // visible rows/cols for each quadrant
    auto build = [&](bool rowsAxis, std::vector<int>& idx, std::vector<int>& pos) {
      int frozen = rowsAxis ? s.freezeRows : s.freezeCols;
      int p = rowsAxis ? hh : hw;
      int lim = rowsAxis ? rc.bottom : rc.right;
      for (int i = 0; i < frozen; i++) { idx.push_back(i); pos.push_back(p); p += Z(rowsAxis ? s.RowH(i) : s.ColW(i)); }
      int start = std::max(rowsAxis ? v.top : v.left, frozen);
      for (int i = start; p < lim && i < (rowsAxis ? kMaxRows : kMaxCols); i++) { idx.push_back(i); pos.push_back(p); p += Z(rowsAxis ? s.RowH(i) : s.ColW(i)); }
    };
    std::vector<int> rows, ys, cols, xs;
    build(true, rows, ys);
    build(false, cols, xs);
    SaveDC(dc);
    IntersectClipRect(dc, hw, hh, rc.right, rc.bottom);
    DrawCells(dc, wb.active, rows, ys, cols, xs, scale, s.showGrid, nullptr);
    // selection overlay
    int r1 = std::min(v.curR, v.ancR), r2 = std::max(v.curR, v.ancR), c1 = std::min(v.curC, v.ancC), c2 = std::max(v.curC, v.ancC);
    RECT a = CellRect(r1, c1), b = CellRect(r2, c2);
    RECT sel = {a.left, a.top, b.right, b.bottom};
    if (r1 != r2 || c1 != c2) {
      HDC mdc = CreateCompatibleDC(dc);
      HBITMAP bmp = CreateCompatibleBitmap(dc, 1, 1);
      HGDIOBJ ob = SelectObject(mdc, bmp);
      SetPixel(mdc, 0, 0, RGB(33, 115, 70));
      BLENDFUNCTION bf = {AC_SRC_OVER, 0, 40, 0};
      RECT cur = CellRect(v.curR, v.curC);
      HRGN rgn = CreateRectRgnIndirect(&sel);
      HRGN cr = CreateRectRgnIndirect(&cur);
      CombineRgn(rgn, rgn, cr, RGN_DIFF);
      SaveDC(dc);
      ExtSelectClipRgn(dc, rgn, RGN_AND);
      AlphaBlend(dc, sel.left, sel.top, sel.right - sel.left, sel.bottom - sel.top, mdc, 0, 0, 1, 1, bf);
      RestoreDC(dc, -1);
      DeleteObject(rgn);
      DeleteObject(cr);
      SelectObject(mdc, ob);
      DeleteObject(bmp);
      DeleteDC(mdc);
    }
    HPEN selPen = CreatePen(PS_SOLID, std::max(2, Z(2)), RGB(33, 115, 70));
    HGDIOBJ op = SelectObject(dc, selPen);
    HGDIOBJ obr = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, sel.left - 1, sel.top - 1, sel.right, sel.bottom);
    SelectObject(dc, obr);
    SelectObject(dc, op);
    DeleteObject(selPen);
    RECT handle = {sel.right - Z(3), sel.bottom - Z(3), sel.right + Z(3), sel.bottom + Z(3)};
    HBRUSH hb = CreateSolidBrush(RGB(33, 115, 70));
    if (selChart < 0) FillRect(dc, &handle, hb);
    DeleteObject(hb);
    PaintOverlays(dc, scale, rows, cols);
    RestoreDC(dc, -1);
    // freeze lines
    if (s.freezeRows || s.freezeCols) {
      HPEN fp = CreatePen(PS_SOLID, 1, RGB(120, 120, 120));
      HGDIOBJ o2 = SelectObject(dc, fp);
      if (s.freezeRows) { int y = hh + FrozenH(); MoveToEx(dc, 0, y, nullptr); LineTo(dc, rc.right, y); }
      if (s.freezeCols) { int x = hw + FrozenW(); MoveToEx(dc, x, 0, nullptr); LineTo(dc, x, rc.bottom); }
      SelectObject(dc, o2);
      DeleteObject(fp);
    }
    // headers
    HFONT hf = UiFont(MulDiv(Dpi(hwnd), zoom, 100), 9);
    HGDIOBJ of = SelectObject(dc, hf);
    HBRUSH hdrBg = CreateSolidBrush(RGB(245, 245, 245)), hdrSel = CreateSolidBrush(RGB(210, 230, 218));
    HPEN hp = CreatePen(PS_SOLID, 1, RGB(210, 210, 210));
    SelectObject(dc, hp);
    RECT colHdr = {0, 0, rc.right, hh};
    FillRect(dc, &colHdr, hdrBg);
    RECT rowHdr = {0, 0, hw, rc.bottom};
    FillRect(dc, &rowHdr, hdrBg);
    SetBkMode(dc, TRANSPARENT);
    for (size_t i = 0; i < cols.size(); i++) {
      int c = cols[i], x = xs[i], w = Z(s.ColW(c));
      if (w <= 0) continue;
      RECT r = {x, 0, x + w, hh};
      if (c >= c1 && c <= c2) FillRect(dc, &r, hdrSel);
      SetTextColor(dc, (c >= c1 && c <= c2) ? RGB(33, 115, 70) : RGB(80, 80, 80));
      DrawTextW(dc, ColName(c).c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      MoveToEx(dc, x + w - 1, 0, nullptr); LineTo(dc, x + w - 1, hh);
      if (s.hidCols.count(c + 1) || (c > 0 && s.hidCols.count(c - 1) && i == 0)) {  // hidden-column marker
        HPEN mp = CreatePen(PS_SOLID, 2, RGB(33, 115, 70));
        HGDIOBJ o3 = SelectObject(dc, mp);
        int mx = s.hidCols.count(c + 1) ? x + w - 1 : x;
        MoveToEx(dc, mx, Z(4), nullptr); LineTo(dc, mx, hh - Z(4));
        SelectObject(dc, o3);
        DeleteObject(mp);
      }
    }
    for (size_t i = 0; i < rows.size(); i++) {
      int r = rows[i], y = ys[i], h = Z(s.RowH(r));
      if (h <= 0) continue;
      RECT q = {0, y, hw, y + h};
      if (r >= r1 && r <= r2) FillRect(dc, &q, hdrSel);
      SetTextColor(dc, (r >= r1 && r <= r2) ? RGB(33, 115, 70) : RGB(80, 80, 80));
      DrawTextW(dc, std::to_wstring(r + 1).c_str(), -1, &q, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      MoveToEx(dc, 0, y + h - 1, nullptr); LineTo(dc, hw, y + h - 1);
      if (s.hidRows.count(r + 1)) {  // hidden-row marker
        HPEN mp = CreatePen(PS_SOLID, 2, RGB(33, 115, 70));
        HGDIOBJ o3 = SelectObject(dc, mp);
        MoveToEx(dc, Z(4), y + h - 1, nullptr); LineTo(dc, hw - Z(4), y + h - 1);
        SelectObject(dc, o3);
        DeleteObject(mp);
      }
    }
    MoveToEx(dc, 0, hh - 1, nullptr); LineTo(dc, rc.right, hh - 1);
    MoveToEx(dc, hw - 1, 0, nullptr); LineTo(dc, hw - 1, rc.bottom);
    SelectObject(dc, of);
    DeleteObject(hf);
    DeleteObject(hp);
    DeleteObject(hdrBg);
    DeleteObject(hdrSel);
  }

  // ---------------------------------------------------------------- charts / overlays
  RECT ChartScreenRect(const Chart& ch) {
    RECT r;
    r.left = ColX(ch.col) + Z(ch.dx);
    r.top = RowY(ch.row) + Z(ch.dy);
    r.right = r.left + Z(ch.w);
    r.bottom = r.top + Z(ch.h);
    return r;
  }
  // Resize handles of a chart rectangle: 0 TL, 1 T, 2 TR, 3 R, 4 BR, 5 B, 6 BL, 7 L
  RECT HandleRect(const RECT& r, int i) {
    int hs = Z(4);
    int xs[3] = {r.left, (r.left + r.right) / 2, r.right}, ys[3] = {r.top, (r.top + r.bottom) / 2, r.bottom};
    static const int hx[8] = {0, 1, 2, 2, 2, 1, 0, 0}, hy[8] = {0, 0, 0, 1, 2, 2, 2, 1};
    return {xs[hx[i]] - hs, ys[hy[i]] - hs, xs[hx[i]] + hs, ys[hy[i]] + hs};
  }
  int ChartHit(int x, int y, int* handle) {
    Sheet& s = S();
    POINT p = {x, y};
    if (handle) *handle = -1;
    if (selChart >= 0 && selChart < (int)s.charts.size()) {
      RECT r = ChartScreenRect(s.charts[selChart]);
      for (int i = 0; i < 8; i++) { RECT h = HandleRect(r, i); InflateRect(&h, Z(2), Z(2)); if (PtInRect(&h, p)) { if (handle) *handle = i; return selChart; } }
    }
    for (int i = (int)s.charts.size() - 1; i >= 0; i--) { RECT r = ChartScreenRect(s.charts[i]); if (PtInRect(&r, p)) return i; }
    return -1;
  }
  void DrawGlyph(HDC dc, const wchar_t* g, RECT r, COLORREF col, int pt) {
    HFONT ic = CreateFontW(-MulDiv(pt, Dpi(hwnd) * zoom / 100, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, IconFontName());
    HGDIOBJ of = SelectObject(dc, ic);
    SetTextColor(dc, col);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, g, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, of);
    DeleteObject(ic);
  }
  void DropButton(HDC dc, RECT b, bool active) {
    HBRUSH bg = CreateSolidBrush(active ? RGB(220, 235, 225) : RGB(250, 250, 250));
    FillRect(dc, &b, bg);
    DeleteObject(bg);
    HBRUSH fr = CreateSolidBrush(RGB(160, 160, 160));
    FrameRect(dc, &b, fr);
    DeleteObject(fr);
    DrawGlyph(dc, active ? L"\uE71C" : L"\uE70D", b, active ? RGB(33, 115, 70) : RGB(80, 80, 80), 6);
  }
  void PaintOverlays(HDC dc, double scale, const std::vector<int>& rows, const std::vector<int>& cols) {
    Sheet& s = S();
    ViewState& v = V();
    RECT gr;
    GetClientRect(grid, &gr);
    auto visibleRow = [&](int r) { return std::find(rows.begin(), rows.end(), r) != rows.end(); };
    auto visibleCol = [&](int c) { return std::find(cols.begin(), cols.end(), c) != cols.end(); };
    // AutoFilter buttons
    filterBtns.clear();
    if (s.filter.on && visibleRow(s.filter.ref.r1)) {
      for (int c = s.filter.ref.c1; c <= s.filter.ref.c2; c++) {
        if (!visibleCol(c) || s.ColW(c) <= 0) continue;
        RECT cr = CellRect(s.filter.ref.r1, c);
        int sz = std::min<int>(Z(16), cr.bottom - cr.top - 2);
        RECT b = {cr.right - sz - 2, cr.bottom - sz - 2, cr.right - 2, cr.bottom - 2};
        const FilterCol* fc = nullptr;
        for (auto& f : s.filter.cols) if (f.col == c - s.filter.ref.c1 && f.kind) fc = &f;
        DropButton(dc, b, fc != nullptr);
        filterBtns.push_back({b, c});
      }
    }
    // list validation drop-down next to the active cell
    dvBtn = {};
    if (!editing && selChart < 0) {
      const Validation* dv = s.ValidationAt(v.curR, v.curC);
      if (dv && dv->type == DV_LIST && dv->inCellDropdown) {
        RECT cr = CellRect(v.curR, v.curC);
        int sz = std::min<int>(Z(16), cr.bottom - cr.top);
        dvBtn = {cr.right + 1, cr.bottom - sz, cr.right + 1 + sz, cr.bottom};
        DropButton(dc, dvBtn, false);
      }
      if (dv && dv->showPrompt && (!dv->prompt.empty() || !dv->promptTitle.empty())) {  // input message
        RECT cr = CellRect(v.curR, v.curC);
        HFONT f = UiFont(MulDiv(Dpi(hwnd), zoom, 100), 9), fb = UiFont(MulDiv(Dpi(hwnd), zoom, 100), 9, true);
        RECT tr2 = {0, 0, Z(180), 0};
        HGDIOBJ of = SelectObject(dc, f);
        DrawTextW(dc, dv->prompt.c_str(), -1, &tr2, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        int th = dv->promptTitle.empty() ? 0 : Z(16);
        RECT box = {cr.left + Z(20), cr.bottom + Z(6), cr.left + Z(20) + Z(190), cr.bottom + Z(6) + tr2.bottom + th + Z(10)};
        HBRUSH bg = CreateSolidBrush(RGB(255, 255, 255));
        FillRect(dc, &box, bg);
        DeleteObject(bg);
        HBRUSH br = CreateSolidBrush(RGB(120, 120, 120));
        FrameRect(dc, &box, br);
        DeleteObject(br);
        SetTextColor(dc, RGB(0, 0, 0));
        SetBkMode(dc, TRANSPARENT);
        RECT t = {box.left + Z(5), box.top + Z(4), box.right - Z(5), box.bottom - Z(4)};
        if (th) { SelectObject(dc, fb); DrawTextW(dc, dv->promptTitle.c_str(), -1, &t, DT_SINGLELINE | DT_NOPREFIX); t.top += th; SelectObject(dc, f); }
        DrawTextW(dc, dv->prompt.c_str(), -1, &t, DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, of);
        DeleteObject(f);
        DeleteObject(fb);
      }
    }
    // charts
    for (size_t i = 0; i < s.charts.size(); i++) {
      RECT r = ChartScreenRect(s.charts[i]);
      if (r.right < HdrW() || r.bottom < HdrH() || r.left > gr.right || r.top > gr.bottom) continue;
      RECT clip = {HdrW(), HdrH(), gr.right, gr.bottom};
      DrawChart(dc, wb, wb.active, s.charts[i], r, scale, &clip);
      if ((int)i == selChart) {
        HPEN p = CreatePen(PS_SOLID, 1, RGB(33, 115, 70));
        HGDIOBJ op = SelectObject(dc, p);
        HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, r.left, r.top, r.right, r.bottom);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(p);
        HBRUSH wbr = CreateSolidBrush(RGB(255, 255, 255)), gb = CreateSolidBrush(RGB(33, 115, 70));
        for (int k = 0; k < 8; k++) { RECT h = HandleRect(r, k); FillRect(dc, &h, wbr); FrameRect(dc, &h, gb); }
        DeleteObject(wbr);
        DeleteObject(gb);
      }
    }
    // comment boxes (always-visible notes and the one under the mouse)
    for (auto& kv : s.comments) {
      if (!kv.second.visible && kv.first != hoverComment) continue;
      int r = (int)(kv.first >> 20), c = (int)(kv.first & 0xFFFFF);
      if (!visibleRow(r) || !visibleCol(c)) continue;
      RECT cr = CellRect(r, c);
      std::wstring head = kv.second.author.empty() ? L"" : kv.second.author + L":";
      HFONT f = UiFont(MulDiv(Dpi(hwnd), zoom, 100), 9), fb = UiFont(MulDiv(Dpi(hwnd), zoom, 100), 9, true);
      int bw = Z(170);
      RECT tr = {0, 0, bw - Z(8), 0};
      HGDIOBJ of = SelectObject(dc, f);
      DrawTextW(dc, kv.second.text.c_str(), -1, &tr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
      int hh2 = head.empty() ? 0 : Z(16);
      RECT box = {cr.right + Z(12), cr.top - Z(4), cr.right + Z(12) + bw, cr.top - Z(4) + std::max<int>(Z(40), tr.bottom + hh2 + Z(8))};
      HPEN lp = CreatePen(PS_SOLID, 1, RGB(0, 0, 0));
      HGDIOBJ op = SelectObject(dc, lp);
      MoveToEx(dc, cr.right - 1, cr.top + 1, nullptr);
      LineTo(dc, box.left, box.top + Z(6));
      HBRUSH yb = CreateSolidBrush(RGB(255, 255, 225));
      HGDIOBJ ob = SelectObject(dc, yb);
      Rectangle(dc, box.left, box.top, box.right, box.bottom);
      SelectObject(dc, ob);
      SelectObject(dc, op);
      DeleteObject(yb);
      DeleteObject(lp);
      SetTextColor(dc, RGB(0, 0, 0));
      SetBkMode(dc, TRANSPARENT);
      RECT t = {box.left + Z(4), box.top + Z(4), box.right - Z(4), box.bottom - Z(4)};
      if (!head.empty()) { SelectObject(dc, fb); DrawTextW(dc, head.c_str(), -1, &t, DT_SINGLELINE | DT_NOPREFIX); t.top += hh2; SelectObject(dc, f); }
      DrawTextW(dc, kv.second.text.c_str(), -1, &t, DT_WORDBREAK | DT_NOPREFIX);
      SelectObject(dc, of);
      DeleteObject(f);
      DeleteObject(fb);
    }
  }

  void PaintTabs(HDC dc) {
    RECT rc;
    GetClientRect(tabs, &rc);
    HBRUSH bg = CreateSolidBrush(RGB(240, 240, 240));
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    HFONT f = UiFont(Dpi(hwnd), 9), fb = UiFont(Dpi(hwnd), 9, true);
    SetBkMode(dc, TRANSPARENT);
    int x = Sc(hwnd, 8);
    tabRects.clear();
    for (size_t i = 0; i < wb.sheets.size(); i++) {
      HGDIOBJ of = SelectObject(dc, (int)i == wb.active ? fb : f);
      SIZE sz;
      GetTextExtentPoint32W(dc, wb.sheets[i].name.c_str(), (int)wb.sheets[i].name.size(), &sz);
      RECT t = {x, 0, x + sz.cx + Sc(hwnd, 24), rc.bottom - Sc(hwnd, 2)};
      tabRects.push_back(t);
      if ((int)i < tabScroll) { SelectObject(dc, of); continue; }
      int tc = wb.sheets[i].tabColor;
      if ((int)i == wb.active) {
        FillRect(dc, &t, (HBRUSH)GetStockObject(WHITE_BRUSH));
        RECT ul = {t.left, t.bottom - Sc(hwnd, tc >= 0 ? 4 : 3), t.right, t.bottom};
        HBRUSH g = CreateSolidBrush(tc >= 0 ? (COLORREF)tc : RGB(33, 115, 70));
        FillRect(dc, &ul, g);
        DeleteObject(g);
        SetTextColor(dc, tc >= 0 ? RGB(30, 30, 30) : RGB(33, 115, 70));
      } else if (tc >= 0) {
        HBRUSH g = CreateSolidBrush((COLORREF)tc);
        FillRect(dc, &t, g);
        DeleteObject(g);
        int lum = (GetRValue(tc) * 299 + GetGValue(tc) * 587 + GetBValue(tc) * 114) / 1000;
        SetTextColor(dc, lum < 140 ? RGB(255, 255, 255) : RGB(30, 30, 30));
      } else SetTextColor(dc, RGB(60, 60, 60));
      DrawTextW(dc, wb.sheets[i].name.c_str(), -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
      SelectObject(dc, of);
      x = t.right + Sc(hwnd, 2);
    }
    addTabRect = {x + Sc(hwnd, 4), 0, x + Sc(hwnd, 30), rc.bottom};
    HFONT ic = CreateFontW(-MulDiv(10, Dpi(hwnd), 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, IconFontName());
    HGDIOBJ of = SelectObject(dc, ic);
    SetTextColor(dc, RGB(60, 60, 60));
    DrawTextW(dc, L"\uE710", -1, &addTabRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, of);
    DeleteObject(ic);
    DeleteObject(f);
    DeleteObject(fb);
  }

  // ---------------------------------------------------------------- selection / scrolling
  void EnsureVisible(int r, int c) {
    RECT rc;
    GetClientRect(grid, &rc);
    ViewState& v = V();
    Sheet& s = S();
    if (r >= s.freezeRows) {
      if (r < v.top) v.top = r;
      else {
        while (v.top < r && RowY(r) + Z(s.RowH(r)) > rc.bottom) v.top++;
      }
    }
    if (c >= s.freezeCols) {
      if (c < v.left) v.left = c;
      else {
        while (v.left < c && ColX(c) + Z(s.ColW(c)) > rc.right) v.left++;
      }
    }
    v.top = std::max(v.top, s.freezeRows);
    v.left = std::max(v.left, s.freezeCols);
    UpdateScroll();
  }
  void Select(int r, int c, bool extend) {
    r = std::max(0, std::min(kMaxRows - 1, r));
    c = std::max(0, std::min(kMaxCols - 1, c));
    ViewState& v = V();
    v.curR = r;
    v.curC = c;
    if (!extend) { v.ancR = r; v.ancC = c; }
    EnsureVisible(r, c);
    InvalidateRect(grid, nullptr, FALSE);
    SyncFormulaBar();
    UpdateStatus();
    UpdateUi();
  }
  void UpdateScroll() {
    int maxR, maxC;
    S().UsedRange(maxR, maxC);
    ViewState& v = V();
    SCROLLINFO si = {sizeof(si), SIF_RANGE | SIF_POS | SIF_PAGE};
    si.nMin = 0;
    si.nMax = std::max({maxR + 50, v.top + 60, v.curR + 30});
    si.nPage = 20;
    si.nPos = v.top;
    SetScrollInfo(grid, SB_VERT, &si, TRUE);
    si.nMax = std::max({maxC + 10, v.left + 20, v.curC + 10});
    si.nPage = 5;
    si.nPos = v.left;
    SetScrollInfo(grid, SB_HORZ, &si, TRUE);
  }
  void OnScroll(int bar, int code) {
    ViewState& v = V();
    SCROLLINFO si = {sizeof(si), SIF_ALL};
    GetScrollInfo(grid, bar, &si);
    int& pos = bar == SB_VERT ? v.top : v.left;
    int minPos = bar == SB_VERT ? S().freezeRows : S().freezeCols;
    switch (code) {
      case SB_LINEUP: pos--; break;
      case SB_LINEDOWN: pos++; break;
      case SB_PAGEUP: pos -= bar == SB_VERT ? 20 : 5; break;
      case SB_PAGEDOWN: pos += bar == SB_VERT ? 20 : 5; break;
      case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = si.nTrackPos; break;
      case SB_TOP: pos = 0; break;
    }
    pos = std::max(minPos, std::min(pos, bar == SB_VERT ? kMaxRows - 1 : kMaxCols - 1));
    UpdateScroll();
    InvalidateRect(grid, nullptr, FALSE);
  }

  void SyncFormulaBar() {
    if (editing) return;
    ViewState& v = V();
    SetWindowTextW(nameBox, CellName(v.curR, v.curC).c_str());
    const Cell* c = S().Get(v.curR, v.curC);
    SetWindowTextW(fxEdit, c ? c->input.c_str() : L"");
  }

  void UpdateStatus() {
    if (!status) return;
    ViewState& v = V();
    int r1 = std::min(v.curR, v.ancR), r2 = std::max(v.curR, v.ancR), c1 = std::min(v.curC, v.ancC), c2 = std::max(v.curC, v.ancC);
    double sum = 0;
    int cnt = 0, nums = 0;
    long long area = (long long)(r2 - r1 + 1) * (c2 - c1 + 1);
    auto visit = [&](const Cell& c) { if (c.v.t != Value::Empty) cnt++; if (c.v.t == Value::Num) { nums++; sum += c.v.n; } };
    if (area < 200000) { for (int r = r1; r <= r2; r++) for (int c = c1; c <= c2; c++) if (const Cell* x = S().Get(r, c)) visit(*x); }
    else for (auto& kv : S().cells) { int r = (int)(kv.first >> 20), c = (int)(kv.first & 0xFFFFF); if (r >= r1 && r <= r2 && c >= c1 && c <= c2) visit(kv.second); }
    std::wstring t0 = tr(L"Ready", L"就绪");
    std::wstring t1 = (cnt > 1 || nums > 1) ? Fmt(tr(L"Average: %s    Count: %d    Sum: %s", L"平均值：%s    计数：%d    求和：%s"),
                                                  nums ? FormatValue(Value::Number(sum / nums), L"General").c_str() : L"-", cnt, FormatValue(Value::Number(sum), L"General").c_str())
                                             : L"";
    SendMessageW(status, SB_SETTEXTW, 0, (LPARAM)t0.c_str());
    SendMessageW(status, SB_SETTEXTW, 1, (LPARAM)t1.c_str());
    std::wstring z = Fmt(L"%d%%", zoom);
    SendMessageW(status, SB_SETTEXTW, 2, (LPARAM)z.c_str());
  }

  void UpdateUi() {
    if (!hwnd || headless) return;
    updatingUi = true;
    ViewState& v = V();
    const CellStyle& st = CurStyle();
    rb.SetChecked(S_BOLD, st.b);
    rb.SetChecked(S_ITALIC, st.i);
    rb.SetChecked(S_UNDER, st.u);
    rb.SetChecked(S_STRIKE, st.strike);
    rb.SetChecked(S_ALEFT, st.align == 1);
    rb.SetChecked(S_ACENTER, st.align == 2);
    rb.SetChecked(S_ARIGHT, st.align == 3);
    rb.SetChecked(S_WRAP, st.wrap);
    rb.SetChecked(S_BORDER, st.border);
    rb.SetChecked(S_MERGE, S().MergeAt(v.curR, v.curC) != nullptr);
    rb.SetChecked(S_GRID, S().showGrid);
    rb.SetChecked(S_VTOP, st.valign == 0);
    rb.SetChecked(S_VMID, st.valign == 1);
    rb.SetChecked(S_VBOT, st.valign == 2);
    const PrintSetup& ps = S().print;
    rb.SetChecked(S_FILTER, S().filter.on);
    rb.SetChecked(S_PRINT_GRID, ps.gridLines);
    rb.SetChecked(S_PRINT_HEAD, ps.headings);
    rb.SetChecked(S_PAGE_AUTO, ps.orientation == 0);
    rb.SetChecked(S_PAGE_PORTRAIT, ps.orientation == 1);
    rb.SetChecked(S_PAGE_LANDSCAPE, ps.orientation == 2);
    rb.SetChecked(S_FIT_NONE, !ps.fitToPage);
    rb.SetChecked(S_FIT_PAGE, ps.fitToPage && ps.fitW == 1 && ps.fitH == 1);
    rb.SetChecked(S_FIT_WIDTH, ps.fitToPage && ps.fitW == 1 && ps.fitH == 0);
    rb.SetChecked(S_FIT_HEIGHT, ps.fitToPage && ps.fitW == 0 && ps.fitH == 1);
    rb.SetChecked(S_PAPER_A4, ps.paper == 9);
    rb.SetChecked(S_PAPER_LETTER, ps.paper == 1);
    rb.SetChecked(S_PAPER_A3, ps.paper == 8);
    rb.SetChecked(S_PAPER_LEGAL, ps.paper == 5);
    SetWindowTextW(fontCombo, (st.font.empty() ? wb.defFont : st.font).c_str());
    SetWindowTextW(sizeCombo, std::to_wstring(st.sizePt).c_str());
    int sel = 0;
    const wchar_t* fm[] = {L"General", L"0.00", L"#,##0.00", L"$#,##0.00", L"\u00A5#,##0.00", L"0.00%", L"yyyy-mm-dd", L"yyyy\"年\"m\"月\"d\"日\"", L"h:mm:ss", L"@"};
    sel = -1;
    for (int i = 0; i < 10; i++) if (st.fmt == fm[i]) sel = i;
    SendMessageW(fmtCombo, CB_SETCURSEL, sel, 0);
    if (sel < 0) SetWindowTextW(fmtCombo, st.fmt.c_str());
    updatingUi = false;
  }

  // ---------------------------------------------------------------- editing
  void BeginEdit(const std::wstring* initial) {
    if (editing) return;
    if (selChart >= 0) { selChart = -1; InvalidateRect(grid, nullptr, FALSE); }
    ViewState& v = V();
    EnsureVisible(v.curR, v.curC);
    RECT r = CellRect(v.curR, v.curC);
    const Cell* c = S().Get(v.curR, v.curC);
    const CellStyle& st = wb.styles[c ? c->style : 0];
    double scale = Dpi(hwnd) / 96.0 * zoom / 100.0;
    editing = true;
    editFromTyping = initial != nullptr;
    editInFx = false;
    RECT gr;
    GetClientRect(grid, &gr);
    int w = std::max<int>(r.right - r.left, Z(120));
    if (r.left + w > gr.right) w = std::max<int>(r.right - r.left, gr.right - r.left);
    SetWindowPos(editor, HWND_TOP, r.left, r.top, w, std::max<int>(r.bottom - r.top, Z(20)), SWP_SHOWWINDOW);
    SendMessageW(editor, WM_SETFONT, (WPARAM)FontFor(st, scale), FALSE);
    std::wstring text = initial ? *initial : (c ? c->input : L"");
    SetWindowTextW(editor, text.c_str());
    SetWindowTextW(fxEdit, text.c_str());
    SetFocus(editor);
    SendMessageW(editor, EM_SETSEL, text.size(), text.size());
  }
  void CommitEdit(int moveR, int moveC) {
    if (!editing) return;
    HWND src = editInFx ? fxEdit : editor;
    int n = GetWindowTextLengthW(src);
    std::wstring t(n + 1, 0);
    GetWindowTextW(src, &t[0], n + 1);
    t.resize(n);
    editing = false;
    ShowWindow(editor, SW_HIDE);
    ViewState& v = V();
    const Cell* old = S().Get(v.curR, v.curC);
    if (!old || old->input != t) {
      std::wstring msg;
      const Validation* dv = S().ValidationAt(v.curR, v.curC);
      if (dv && dv->showError && !wb.CheckValidation(wb.active, v.curR, v.curC, t, &msg)) {
        std::wstring title = dv->errTitle.empty() ? std::wstring(L"QCOM-SmartDesk") : dv->errTitle;
        if (dv->errStyle == 0) {
          int r = MessageBoxW(hwnd, msg.c_str(), title.c_str(), MB_RETRYCANCEL | MB_ICONSTOP);
          if (r == IDRETRY) { BeginEdit(&t); return; }
          SetFocus(grid);
          SyncFormulaBar();
          InvalidateRect(grid, nullptr, FALSE);
          return;
        }
        if (dv->errStyle == 1) {
          int r = MessageBoxW(hwnd, (msg + L"\n\n" + tr(L"Continue?", L"是否继续？")).c_str(), title.c_str(), MB_YESNOCANCEL | MB_ICONWARNING);
          if (r == IDNO) { BeginEdit(&t); return; }
          if (r == IDCANCEL) { SetFocus(grid); SyncFormulaBar(); InvalidateRect(grid, nullptr, FALSE); return; }
        } else if (MessageBoxW(hwnd, msg.c_str(), title.c_str(), MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) {
          SetFocus(grid); SyncFormulaBar(); InvalidateRect(grid, nullptr, FALSE);
          return;
        }
      }
      Snapshot();
      if (!t.empty() && t[0] == L'=') {
        // auto-close parentheses
        int open = 0;
        for (wchar_t ch : t) { if (ch == L'(') open++; else if (ch == L')') open--; }
        while (open-- > 0) t += L')';
        for (auto& ch : t) if (ch == L'\uFF08') ch = L'('; else if (ch == L'\uFF09') ch = L')'; else if (ch == L'\uFF0C') ch = L',';
      }
      wb.SetInput(wb.active, v.curR, v.curC, t);
      wb.Recalc();
      Changed();
    }
    SetFocus(grid);
    Select(v.curR + moveR, v.curC + moveC, false);
  }
  void CancelEdit() {
    if (!editing) return;
    editing = false;
    ShowWindow(editor, SW_HIDE);
    SetFocus(grid);
    SyncFormulaBar();
    InvalidateRect(grid, nullptr, FALSE);
  }

  // ---------------------------------------------------------------- range helpers
  void SelRange(int& r1, int& c1, int& r2, int& c2) {
    ViewState& v = V();
    r1 = std::min(v.curR, v.ancR); r2 = std::max(v.curR, v.ancR);
    c1 = std::min(v.curC, v.ancC); c2 = std::max(v.curC, v.ancC);
    int mr, mc;
    S().UsedRange(mr, mc);
    if (r2 - r1 > 100000) r2 = std::max(r1, mr);
    if (c2 - c1 > 1000) c2 = std::max(c1, mc);
  }
  template <class F> void ForSelStyle(F fn) {
    int r1, c1, r2, c2;
    SelRange(r1, c1, r2, c2);
    Snapshot();
    for (int r = r1; r <= r2; r++)
      for (int c = c1; c <= c2; c++) {
        Cell& cell = S().At(r, c);
        CellStyle st = wb.styles[cell.style];
        fn(st);
        cell.style = wb.StyleIndex(st);
      }
    Changed();
    InvalidateRect(grid, nullptr, FALSE);
    UpdateUi();
  }
  const CellStyle& CurStyle() {
    // Selecting whole rows/columns leaves the cursor on the far edge of the sheet; show the starting cell's format there.
    const ViewState& v = V();
    const Cell* c = S().Get(v.curR == kMaxRows - 1 ? v.ancR : v.curR, v.curC == kMaxCols - 1 ? v.ancC : v.curC);
    return wb.styles[c ? c->style : 0];
  }

  void ClearRange(bool contents, bool formats) {
    int r1, c1, r2, c2;
    SelRange(r1, c1, r2, c2);
    Snapshot();
    std::vector<uint64_t> keys;
    for (auto& kv : S().cells) {
      int r = (int)(kv.first >> 20), c = (int)(kv.first & 0xFFFFF);
      if (r >= r1 && r <= r2 && c >= c1 && c <= c2) keys.push_back(kv.first);
    }
    for (auto k : keys) {
      Cell& cell = S().cells[k];
      if (contents) { cell.input.clear(); cell.v = Value(); }
      if (formats) cell.style = 0;
      if (cell.input.empty() && cell.style == 0) S().cells.erase(k);
    }
    wb.Recalc();
    Changed();
    InvalidateRect(grid, nullptr, FALSE);
    SyncFormulaBar();
  }

  // ---------------------------------------------------------------- clipboard
  void Copy(bool cut) {
    int r1, c1, r2, c2;
    SelRange(r1, c1, r2, c2);
    g_clip = InternalClip();
    g_clip.rows = r2 - r1 + 1;
    g_clip.cols = c2 - c1 + 1;
    g_clip.srcR = r1;
    g_clip.srcC = c1;
    std::wstring tsv;
    for (int r = r1; r <= r2; r++) {
      for (int c = c1; c <= c2; c++) {
        const Cell* cell = S().Get(r, c);
        if (cell) {
          g_clip.cells.push_back({r - r1, c - c1, *cell});
          std::wstring t = FormatValue(cell->v, wb.styles[cell->style].fmt);
          if (t.find_first_of(L"\t\r\n\"") != std::wstring::npos) {
            std::wstring q = L"\"";
            for (wchar_t ch : t) { if (ch == L'"') q += L"\"\""; else q += ch; }
            t = q + L"\"";
          }
          tsv += t;
        }
        if (c < c2) tsv += L'\t';
      }
      tsv += L"\r\n";
    }
    // styles are workbook-relative: store the style objects through index mapping
    for (auto& cc : g_clip.cells) g_clip.styles[cc.cell.style] = wb.styles[cc.cell.style];
    if (OpenClipboard(hwnd)) {
      EmptyClipboard();
      HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (tsv.size() + 1) * 2);
      memcpy(GlobalLock(g), tsv.c_str(), (tsv.size() + 1) * 2);
      GlobalUnlock(g);
      SetClipboardData(CF_UNICODETEXT, g);
      CloseClipboard();
      g_clip.seq = GetClipboardSequenceNumber();
    }
    if (cut) ClearRange(true, true);
  }


  void Paste(bool valuesOnly) {
    ViewState& v = V();
    int r0 = std::min(v.curR, v.ancR), c0 = std::min(v.curC, v.ancC);
    if (g_clip.seq && g_clip.seq == GetClipboardSequenceNumber()) {
      Snapshot();
      for (int r = 0; r < g_clip.rows; r++) for (int c = 0; c < g_clip.cols; c++) wb.SetInput(wb.active, r0 + r, c0 + c, L"");
      for (auto& cc : g_clip.cells) {
        Cell n = cc.cell;
        auto it = g_clip.styles.find(n.style);
        n.style = it != g_clip.styles.end() ? wb.StyleIndex(it->second) : 0;
        if (n.IsFormula()) {
          if (valuesOnly) { n.input = n.v.t == Value::Num ? Fmt(L"%.15g", n.v.n) : FormatValue(n.v, L"General"); }
          else n.input = L"=" + ShiftFormula(n.input.substr(1), r0 - g_clip.srcR, c0 - g_clip.srcC);
        }
        S().cells[CellKey(r0 + cc.dr, c0 + cc.dc)] = n;
      }
      wb.Recalc();
      v.ancR = r0; v.ancC = c0;
      v.curR = r0 + g_clip.rows - 1; v.curC = c0 + g_clip.cols - 1;
      Changed();
      InvalidateRect(grid, nullptr, FALSE);
      SyncFormulaBar();
      return;
    }
    if (!OpenClipboard(hwnd)) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    std::wstring t;
    if (h) { t = (const wchar_t*)GlobalLock(h); GlobalUnlock(h); }
    CloseClipboard();
    if (t.empty()) return;
    Snapshot();
    int r = 0, c = 0;
    std::wstring field;
    bool inq = false;
    auto put = [&]() { wb.SetInput(wb.active, r0 + r, c0 + c, field); field.clear(); };
    for (size_t i = 0; i < t.size(); i++) {
      wchar_t ch = t[i];
      if (inq) { if (ch == L'"') { if (i + 1 < t.size() && t[i + 1] == L'"') { field += L'"'; i++; } else inq = false; } else field += ch; continue; }
      if (ch == L'"' && field.empty()) { inq = true; continue; }
      if (ch == L'\t') { put(); c++; continue; }
      if (ch == L'\r' || ch == L'\n') { if (ch == L'\r' && i + 1 < t.size() && t[i + 1] == L'\n') i++; put(); r++; c = 0; continue; }
      field += ch;
    }
    if (!field.empty()) put();
    wb.Recalc();
    Changed();
    InvalidateRect(grid, nullptr, FALSE);
    SyncFormulaBar();
  }

  void Fill(bool down) {
    int r1, c1, r2, c2;
    SelRange(r1, c1, r2, c2);
    Snapshot();
    if (down) {
      for (int c = c1; c <= c2; c++) {
        const Cell* src = S().Get(r1, c);
        for (int r = r1 + 1; r <= r2; r++) {
          if (!src) { wb.SetInput(wb.active, r, c, L""); continue; }
          Cell n = *src;
          if (n.IsFormula()) n.input = L"=" + ShiftFormula(n.input.substr(1), r - r1, 0);
          S().cells[CellKey(r, c)] = n;
        }
      }
    } else {
      for (int r = r1; r <= r2; r++) {
        const Cell* src = S().Get(r, c1);
        for (int c = c1 + 1; c <= c2; c++) {
          if (!src) { wb.SetInput(wb.active, r, c, L""); continue; }
          Cell n = *src;
          if (n.IsFormula()) n.input = L"=" + ShiftFormula(n.input.substr(1), 0, c - c1);
          S().cells[CellKey(r, c)] = n;
        }
      }
    }
    wb.Recalc();
    Changed();
    InvalidateRect(grid, nullptr, FALSE);
  }

  // ---------------------------------------------------------------- structure
  void InsertDelete(bool rows, bool insert) {
    int r1, c1, r2, c2;
    SelRange(r1, c1, r2, c2);
    int at = rows ? r1 : c1;
    int n = rows ? (r2 - r1 + 1) : (c2 - c1 + 1);
    if (n > 10000) n = 1;
    int delta = insert ? n : -n;
    Snapshot();
    for (size_t si = 0; si < wb.sheets.size(); si++) {
      Sheet& s = wb.sheets[si];
      bool same = (int)si == wb.active;
      std::unordered_map<uint64_t, Cell> nc;
      for (auto& kv : s.cells) {
        int r = (int)(kv.first >> 20), c = (int)(kv.first & 0xFFFFF);
        Cell cell = kv.second;
        if (cell.IsFormula()) {
          // only references to the modified sheet are adjusted (same-sheet refs and sheet-qualified ones are treated alike)
          if (same || cell.input.find(S().name + L"!") != std::wstring::npos) cell.input = L"=" + AdjustFormula(cell.input.substr(1), rows, at, delta);
        }
        if (same) {
          int& x = rows ? r : c;
          if (!insert && x >= at && x < at + n) continue;
          if (x >= at) x += delta;
          if (x < 0 || x >= (rows ? kMaxRows : kMaxCols)) continue;
        }
        nc[CellKey(r, c)] = cell;
      }
      s.cells.swap(nc);
      if (same) {
        std::map<int, int>& sz = rows ? s.rowH : s.colW;
        std::map<int, int> ns;
        for (auto& kv : sz) {
          int x = kv.first;
          if (!insert && x >= at && x < at + n) continue;
          if (x >= at) x += delta;
          ns[x] = kv.second;
        }
        sz.swap(ns);
        std::vector<Merge> nm;
        for (auto m : s.merges) {
          int& a = rows ? m.r1 : m.c1;
          int& b = rows ? m.r2 : m.c2;
          if (!insert && a >= at && b < at + n) continue;
          if (a >= at) a += delta;
          if (b >= at) b += delta;
          if (b >= a) nm.push_back(m);
        }
        s.merges.swap(nm);
        ShiftSheetObjects(s, rows, at, delta, insert ? 0 : n);
      }
      // chart series that point at the modified sheet
      std::wstring self = S().name;
      for (auto& ch : s.charts)
        for (auto& se : ch.series)
          for (std::wstring* ref : {&se.nameRef, &se.catRef, &se.valRef}) {
            if (ref->empty()) continue;
            size_t bang = ref->rfind(L'!');
            std::wstring shName = bang == std::wstring::npos ? s.name : ref->substr(0, bang);
            if (shName.size() > 1 && shName[0] == L'\'') shName = shName.substr(1, shName.size() - 2);
            if (Lower(shName) == Lower(self)) *ref = AdjustFormula(*ref, rows, at, delta);
          }
    }
    wb.Recalc();
    Changed();
    InvalidateRect(grid, nullptr, FALSE);
    SyncFormulaBar();
  }

  // Moves the sheet's ranged objects after inserting (delta > 0) or deleting (deleted > 0) rows/columns.
  static bool ShiftRange(RangeRef& r, bool rows, int at, int delta, int deleted) {
    int& a = rows ? r.r1 : r.c1;
    int& b = rows ? r.r2 : r.c2;
    int lim = rows ? kMaxRows - 1 : kMaxCols - 1;
    if (b >= lim && a == 0) return true;  // whole column / row
    if (deleted) {
      int e = at + deleted - 1;
      if (a >= at && b <= e) return false;
      auto mv = [&](int x) { return x > e ? x - deleted : x >= at ? at : x; };
      int na = mv(a), nb = b > e ? b - deleted : (b >= at ? at - 1 : b);
      if (a >= at && a <= e) na = at;
      a = na; b = std::max(na, nb);
      return true;
    }
    if (a >= at) a = std::min(lim, a + delta);
    if (b >= at) b = std::min(lim, b + delta);
    return true;
  }
  void ShiftSheetObjects(Sheet& s, bool rows, int at, int delta, int deleted) {
    // hidden rows / columns
    std::set<int>& hid = rows ? s.hidRows : s.hidCols;
    std::set<int> nh;
    for (int x : hid) { if (deleted && x >= at && x < at + deleted) continue; nh.insert(x >= at ? x + delta : x); }
    hid.swap(nh);
    // comments
    std::map<uint64_t, CellComment> nc;
    for (auto& kv : s.comments) {
      int r = (int)(kv.first >> 20), c = (int)(kv.first & 0xFFFFF);
      int& x = rows ? r : c;
      if (deleted && x >= at && x < at + deleted) continue;
      if (x >= at) x += delta;
      nc[CellKey(r, c)] = kv.second;
    }
    s.comments.swap(nc);
    // charts keep their size; the anchor cell moves
    for (auto& ch : s.charts) {
      int& x = rows ? ch.row : ch.col;
      if (deleted && x >= at && x < at + deleted) x = at;
      else if (x >= at) x = std::max(0, x + delta);
    }
    auto shiftList = [&](std::vector<RangeRef>& rs) {
      std::vector<RangeRef> out;
      for (auto r : rs) if (ShiftRange(r, rows, at, delta, deleted)) out.push_back(r);
      rs.swap(out);
    };
    for (auto& cf : s.condFmts) {
      shiftList(cf.ranges);
      if (cf.type != CFR_TEXT) { if (!cf.f1.empty()) cf.f1 = AdjustFormula(cf.f1, rows, at, delta); if (!cf.f2.empty()) cf.f2 = AdjustFormula(cf.f2, rows, at, delta); }
    }
    s.condFmts.erase(std::remove_if(s.condFmts.begin(), s.condFmts.end(), [](const CfRule& r) { return r.ranges.empty(); }), s.condFmts.end());
    for (auto& dv : s.validations) {
      shiftList(dv.ranges);
      if (!dv.f1.empty() && !(dv.f1[0] == L'"')) dv.f1 = AdjustFormula(dv.f1, rows, at, delta);
      if (!dv.f2.empty()) dv.f2 = AdjustFormula(dv.f2, rows, at, delta);
    }
    s.validations.erase(std::remove_if(s.validations.begin(), s.validations.end(), [](const Validation& v) { return v.ranges.empty(); }), s.validations.end());
    if (s.filter.on) {
      RangeRef old = s.filter.ref;
      if (!ShiftRange(s.filter.ref, rows, at, delta, deleted)) s.filter = AutoFilter();
      else if (!rows) {
        int d0 = s.filter.ref.c1 - old.c1;
        std::vector<FilterCol> keep;
        for (auto f : s.filter.cols) {
          int c = old.c1 + f.col;
          if (deleted && c >= at && c < at + deleted) continue;
          if (c >= at) c += delta;
          f.col = c - s.filter.ref.c1;
          if (f.col >= 0) keep.push_back(f);
        }
        (void)d0;
        s.filter.cols = keep;
      }
    }
    if (rows && s.print.repeatR1 >= 0) {
      RangeRef t = {s.print.repeatR1, 0, s.print.repeatR2, 0};
      if (ShiftRange(t, true, at, delta, deleted)) { s.print.repeatR1 = t.r1; s.print.repeatR2 = t.r2; }
      else s.print.repeatR1 = s.print.repeatR2 = -1;
    }
    if (rows && s.freezeRows > at) s.freezeRows = std::max(at, s.freezeRows + delta);
    if (!rows && s.freezeCols > at) s.freezeCols = std::max(at, s.freezeCols + delta);
    wb.cfSheet = -1;
  }

  void Sort(bool asc) {
    int r1, c1, r2, c2;
    SelRange(r1, c1, r2, c2);
    ViewState& v = V();
    const AutoFilter& af = S().filter;
    if (af.on && af.ref.Has(v.curR, v.curC) && SelIsSingle()) {
      SortRows(af.ref.r1 + 1, af.ref.c1, af.ref.r2, af.ref.c2, v.curC, asc);
      S().filter.sortCol = v.curC;
      S().filter.sortDesc = !asc;
      return;
    }
    if (r1 == r2 && c1 == c2) {
      // current region: expand to contiguous data
      CurrentRegion(v.curR, v.curC, r1, c1, r2, c2);
      // header detection: first row text while column has numbers below
      const Value* h = S().ValueAt(r1, v.curC);
      const Value* b = S().ValueAt(r1 + 1, v.curC);
      if (h && b && h->t == Value::Str && b->t == Value::Num) r1++;
      else if (h && h->t == Value::Str && b && b->t == Value::Str) {
        bool hb = false;  // bold first row = header
        const Cell* hc = S().Get(r1, v.curC);
        if (hc && wb.styles[hc->style].b) hb = true;
        if (hb) r1++;
      }
    }
    SortRows(r1, c1, r2, c2, v.curC, asc);
  }
  void SortRows(int r1, int c1, int r2, int c2, int key, bool asc) {
    if (r2 <= r1) return;
    if (key < c1 || key > c2) key = c1;
    Snapshot();
    std::vector<std::vector<Cell>> rows;
    std::vector<int> idx;
    for (int r = r1; r <= r2; r++) {
      std::vector<Cell> row;
      for (int c = c1; c <= c2; c++) { const Cell* x = S().Get(r, c); row.push_back(x ? *x : Cell()); }
      rows.push_back(row);
      idx.push_back(r - r1);
    }
    int kc = key - c1;
    std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) {
      const Value& x = rows[a][kc].v;
      const Value& y = rows[b][kc].v;
      if (x.t == Value::Empty) return false;
      if (y.t == Value::Empty) return true;
      bool xs = x.t == Value::Str, ys = y.t == Value::Str;
      int cmp;
      if (xs != ys) cmp = xs ? 1 : -1;
      else if (xs) cmp = CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE, x.s.c_str(), -1, y.s.c_str(), -1, nullptr, nullptr, 0) - 2;
      else cmp = x.n < y.n ? -1 : x.n > y.n ? 1 : 0;
      return asc ? cmp < 0 : cmp > 0;
    });
    for (int i = 0; i < (int)idx.size(); i++)
      for (int c = c1; c <= c2; c++) {
        Cell cell = rows[idx[i]][c - c1];
        if (cell.IsFormula()) cell.input = L"=" + ShiftFormula(cell.input.substr(1), i - idx[i], 0);
        if (cell.input.empty() && cell.style == 0) S().cells.erase(CellKey(r1 + i, c));
        else S().cells[CellKey(r1 + i, c)] = cell;
      }
    wb.Recalc();
    if (S().filter.on) wb.ApplyFilter(wb.active);
    Changed();
    InvalidateRect(grid, nullptr, FALSE);
  }

  void AutoFit(int c) {
    HDC dc = GetDC(grid);
    int best = 30;
    for (auto& kv : S().cells) {
      if ((int)(kv.first & 0xFFFFF) != c) continue;
      const CellStyle& st = wb.styles[kv.second.style];
      HGDIOBJ of = SelectObject(dc, FontFor(st, 1.0));
      std::wstring t = FormatValue(kv.second.v, st.fmt);
      SIZE sz;
      GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &sz);
      best = std::max<int>(best, sz.cx + 10);
      SelectObject(dc, of);
    }
    ReleaseDC(grid, dc);
    S().colW[c] = std::min(best, 600);
  }

  void AutoSum() {
    ViewState& v = V();
    int r = v.curR, c = v.curC;
    int top = r - 1;
    while (top >= 0) { const Cell* x = S().Get(top, c); if (!x || x->v.t != Value::Num) break; top--; }
    std::wstring f;
    if (top < r - 1) f = L"=SUM(" + CellName(top + 1, c) + L":" + CellName(r - 1, c) + L")";
    else {
      int left = c - 1;
      while (left >= 0) { const Cell* x = S().Get(r, left); if (!x || x->v.t != Value::Num) break; left--; }
      if (left < c - 1) f = L"=SUM(" + CellName(r, left + 1) + L":" + CellName(r, c - 1) + L")";
      else f = L"=SUM()";
    }
    BeginEdit(&f);
  }

  void FindNext() {
    if (findText.empty()) {
      bool ok;
      findText = InputBox(hwnd, tr(L"Find", L"查找"), tr(L"Find what:", L"查找内容："), L"", &ok);
      if (!ok || findText.empty()) return;
    }
    std::wstring needle = Lower(findText);
    std::vector<std::pair<int, int>> hits;
    for (auto& kv : S().cells) {
      std::wstring t = Lower(FormatValue(kv.second.v, wb.styles[kv.second.style].fmt));
      if (t.find(needle) != std::wstring::npos || Lower(kv.second.input).find(needle) != std::wstring::npos)
        hits.push_back({(int)(kv.first >> 20), (int)(kv.first & 0xFFFFF)});
    }
    if (hits.empty()) { InfoBox(hwnd, Fmt(tr(L"\"%s\" was not found.", L"未找到“%s”。"), findText.c_str())); return; }
    std::sort(hits.begin(), hits.end());
    ViewState& v = V();
    for (auto& h : hits)
      if (h.first > v.curR || (h.first == v.curR && h.second > v.curC)) { Select(h.first, h.second, false); return; }
    Select(hits[0].first, hits[0].second, false);
  }

  // ---------------------------------------------------------------- file I/O
  bool LoadFile(const std::wstring& p) {
    bytes data;
    if (!ReadFileBytes(p, data)) { ReportError(hwnd, headless, tr(L"Cannot read the file.", L"无法读取文件。")); return false; }
    std::wstring err;
    std::wstring ext = FileExt(p);
    bool ok;
    if (data.size() > 8 && data[0] == 0xD0 && data[1] == 0xCF) ok = ReadXls(data, wb, &err);  // legacy .xls / .et (BIFF8)
    else if (data.size() > 2 && data[0] == 'P' && data[1] == 'K') ok = ReadXlsx(data, wb, &err);
    else ok = ReadCsv(data, wb, ReplaceExt(FileName(p), L"").substr(0, std::max<size_t>(1, FileName(p).size() - ext.size() - 1)));
    if (!ok) { ReportError(hwnd, headless, err.empty() ? tr(L"Cannot open the file.", L"无法打开文件。") : err); return false; }
    path = p;
    selChart = -1;
    hoverComment = ~0ull;
    views.assign(wb.sheets.size(), ViewState());
    for (size_t i = 0; i < wb.sheets.size(); i++) { views[i].top = wb.sheets[i].freezeRows; views[i].left = wb.sheets[i].freezeCols; }
    modified = false;
    undo.clear();
    redo.clear();
    ClearFonts();
    if (!headless) { AddRecent(p); UpdateTitle(); InvalidateRect(grid, nullptr, FALSE); InvalidateRect(tabs, nullptr, FALSE); UpdateScroll(); SyncFormulaBar(); UpdateUi(); }
    return true;
  }
  bool SaveTo(const std::wstring& p) {
    if (editing) CommitEdit(0, 0);
    std::wstring ext = FileExt(p);
    bool ok;
    if (ext == L"pdf") return ExportPdfTo(p);
    if (ext == L"csv" || ext == L"tsv" || ext == L"txt") ok = WriteFileBytes(p, WriteCsv(wb, wb.active, ext == L"csv" ? L',' : L'\t'));
    else ok = WriteFileBytes(p, WriteXlsx(wb));
    if (!ok) { ReportError(hwnd, headless, tr(L"Could not save the file.", L"无法保存文件。")); return false; }
    if (ext == L"xlsx" || ext == L"xlsm") { path = p; modified = false; }
    if (!headless) { AddRecent(p); UpdateTitle(); }
    return true;
  }
  bool Save(bool as) {
    std::wstring p = path;
    std::wstring ext = FileExt(p);
    if (as || p.empty() || (ext != L"xlsx")) {
      if (!as && (ext == L"csv" || ext == L"tsv")) {
        int r = MessageBoxW(hwnd, tr(L"CSV keeps only the values of the current sheet. Keep CSV format?\n\nYes = save as CSV, No = choose another format.",
                                     L"CSV 只保存当前工作表的数值。是否保持 CSV 格式？\n\n是 = 保存为 CSV，否 = 选择其他格式。"), L"QCOM-SmartDesk", MB_YESNOCANCEL | MB_ICONQUESTION);
        if (r == IDCANCEL) return false;
        if (r == IDYES) return SaveTo(p);
      }
      int idx = DefaultSaveFilterIndex(DocKind::Sheet);  // File > Options default format
      const wchar_t* defExt = std::vector<const wchar_t*>{L"xlsx", L"csv", L"txt", L"pdf"}[(idx - 1) & 3];
      std::wstring init = path.empty() ? std::wstring(tr(L"Book1", L"工作簿1")) : ReplaceExt(FileName(path), defExt);
      p = SaveFileDlg(hwnd, tr(L"Excel Workbook (*.xlsx)|*.xlsx|CSV (comma delimited) (*.csv)|*.csv|Text (tab delimited) (*.txt)|*.txt|PDF (*.pdf)|*.pdf|",
                               L"Excel 工作簿 (*.xlsx)|*.xlsx|CSV（逗号分隔）(*.csv)|*.csv|文本（制表符分隔）(*.txt)|*.txt|PDF (*.pdf)|*.pdf|"), defExt, init, &idx);
      if (p.empty()) return false;
    }
    return SaveTo(p);
  }
  bool ExportPdfTo(const std::wstring& p) {
    SheetPages pg(this, wb.active);
    std::wstring err;
    if (!ExportPdf(pg, p, path.empty() ? L"Book" : FileName(path), &err)) { ReportError(hwnd, headless, err); return false; }
    return true;
  }
  bool ConfirmClose() {
    if (editing) CommitEdit(0, 0);
    if (!modified) return true;
    int r = AskSave(hwnd, path.empty() ? tr(L"Book1", L"工作簿1") : FileName(path));
    if (r == IDCANCEL) return false;
    if (r == IDYES) return Save(false);
    return true;
  }

  void SetFormat(const std::wstring& f) { ForSelStyle([&](CellStyle& s) { s.fmt = f; }); }
  void ChangeDecimals(int d) {
    std::wstring f = CurStyle().fmt;
    if (Lower(f) == L"general") f = L"0";
    size_t dot = f.find(L'.');
    if (d > 0) {
      size_t pos = f.find_last_of(L"0#");
      if (pos == std::wstring::npos) return;
      if (dot == std::wstring::npos) f.insert(pos + 1, L".0");
      else f.insert(pos + 1, L"0");
    } else {
      if (dot == std::wstring::npos) return;
      size_t pos = f.find_last_of(L"0#");
      if (pos == std::wstring::npos || pos <= dot) return;
      f.erase(pos, 1);
      if (pos == dot + 1) f.erase(dot, 1);
    }
    SetFormat(f);
  }

  void SwitchSheet(int i) {
    if (i < 0 || i >= (int)wb.sheets.size()) return;
    if (editing) CommitEdit(0, 0);
    wb.active = i;
    selChart = -1;
    hoverComment = ~0ull;
    V();
    InvalidateRect(grid, nullptr, FALSE);
    InvalidateRect(tabs, nullptr, FALSE);
    UpdateScroll();
    SyncFormulaBar();
    UpdateStatus();
    UpdateUi();
  }
  void AddSheet() {
    Snapshot();
    Sheet s;
    int n = (int)wb.sheets.size() + 1;
    while (wb.FindSheet(Fmt(L"Sheet%d", n)) >= 0) n++;
    s.name = Fmt(L"Sheet%d", n);
    wb.sheets.insert(wb.sheets.begin() + wb.active + 1, s);
    views.insert(views.begin() + wb.active + 1, ViewState());
    Changed();
    SwitchSheet(wb.active + 1);
  }
  void DeleteSheet() {
    if (wb.sheets.size() <= 1) return;
    if (MessageBoxW(hwnd, Fmt(tr(L"Delete sheet \"%s\"?", L"删除工作表“%s”？"), S().name.c_str()).c_str(), L"QCOM-SmartDesk", MB_OKCANCEL | MB_ICONWARNING) != IDOK) return;
    Snapshot();
    wb.sheets.erase(wb.sheets.begin() + wb.active);
    views.erase(views.begin() + wb.active);
    wb.active = std::min<int>(wb.active, (int)wb.sheets.size() - 1);
    wb.Recalc();
    Changed();
    SwitchSheet(wb.active);
  }
  void RenameSheet() {
    bool ok;
    std::wstring n = Trim(InputBox(hwnd, tr(L"Rename Sheet", L"重命名工作表"), tr(L"Sheet name:", L"工作表名称："), S().name, &ok));
    if (!ok || n.empty() || n == S().name) return;
    if (n.find_first_of(L"[]:*?/\\") != std::wstring::npos || n.size() > 31) { ErrorBox(hwnd, tr(L"Sheet names cannot contain [ ] : * ? / \\ and are limited to 31 characters.", L"工作表名称不能包含 [ ] : * ? / \\，且不超过 31 个字符。")); return; }
    if (wb.FindSheet(n) >= 0) { ErrorBox(hwnd, tr(L"A sheet with this name already exists.", L"已存在同名工作表。")); return; }
    Snapshot();
    std::wstring old = S().name;
    for (auto& s : wb.sheets)
      for (auto& kv : s.cells)
        if (kv.second.IsFormula()) {
          auto& in = kv.second.input;
          for (const std::wstring& pat : {old + L"!", L"'" + old + L"'!"}) {
            size_t k;
            while ((k = in.find(pat)) != std::wstring::npos) in.replace(k, pat.size(), (n.find(L' ') != std::wstring::npos ? L"'" + n + L"'" : n) + L"!");
          }
        }
    S().name = n;
    wb.Recalc();
    Changed();
    InvalidateRect(tabs, nullptr, FALSE);
  }

  void ZoomTo(int z) {
    zoom = std::max(25, std::min(400, z));
    ClearFonts();
    if (editing) CancelEdit();
    InvalidateRect(grid, nullptr, FALSE);
    UpdateStatus();
  }

  // ---------------------------------------------------------------- shared helpers
  void Refresh() { InvalidateRect(grid, nullptr, FALSE); SyncFormulaBar(); UpdateStatus(); UpdateUi(); }
  bool HasValue(int r, int c) { const Value* v = S().ValueAt(r, c); return v && !(v->t == Value::Str && v->s.empty()); }
  // Contiguous block of non-empty cells around (r, c) (the "current region").
  void CurrentRegion(int r, int c, int& r1, int& c1, int& r2, int& c2) {
    r1 = r2 = r; c1 = c2 = c;
    int mr, mc;
    S().UsedRange(mr, mc);
    auto rowAny = [&](int rr, int a, int b) { for (int k = std::max(0, a); k <= b; k++) if (HasValue(rr, k)) return true; return false; };
    auto colAny = [&](int cc, int a, int b) { for (int k = std::max(0, a); k <= b; k++) if (HasValue(k, cc)) return true; return false; };
    for (bool grew = true; grew;) {
      grew = false;
      if (r1 > 0 && rowAny(r1 - 1, c1 - 1, c2 + 1)) { r1--; grew = true; }
      if (r2 < mr && rowAny(r2 + 1, c1 - 1, c2 + 1)) { r2++; grew = true; }
      if (c1 > 0 && colAny(c1 - 1, r1 - 1, r2 + 1)) { c1--; grew = true; }
      if (c2 < mc && colAny(c2 + 1, r1 - 1, r2 + 1)) { c2++; grew = true; }
    }
  }
  bool SelIsSingle() { ViewState& v = V(); return v.curR == v.ancR && v.curC == v.ancC; }
  std::wstring SheetPrefix() { return QuoteSheetName(S().name) + L"!"; }
  std::wstring AbsRange(int r1, int c1, int r2, int c2) { return SheetPrefix() + RangeText(RangeRef{r1, c1, r2, c2}, true); }

  // ---------------------------------------------------------------- charts
  // Fills the series of a chart from a data block (header row / category column detected automatically).
  bool BuildSeries(Chart& ch, int r1, int c1, int r2, int c2) {
    Sheet& s = S();
    auto isTxt = [&](int r, int c) { const Value* v = s.ValueAt(r, c); return v && v->t == Value::Str && !v->s.empty(); };
    auto isNum = [&](int r, int c) { const Value* v = s.ValueAt(r, c); return v && v->t == Value::Num; };
    bool header = false, catCol = false;
    if (r2 > r1) {
      bool txt = false, numBelow = false;
      for (int c = c1; c <= c2; c++) if (isTxt(r1, c)) txt = true;
      for (int r = r1 + 1; r <= r2; r++) for (int c = c1; c <= c2; c++) if (isNum(r, c)) numBelow = true;
      header = txt && numBelow;
      if (!header && !s.ValueAt(r1, c1) && c2 > c1) header = true;  // empty top-left corner
    }
    if (c2 > c1) {
      bool allNonNum = true, any = false;
      for (int r = r1 + (header ? 1 : 0); r <= r2; r++) { if (isNum(r, c1)) allNonNum = false; if (s.ValueAt(r, c1)) any = true; }
      catCol = ch.type == CH_SCATTER ? true : (allNonNum && any);
      if (!catCol && header && !s.ValueAt(r1, c1)) catCol = true;
    }
    int dr1 = r1 + (header ? 1 : 0), dc1 = c1 + (catCol ? 1 : 0);
    if (dr1 > r2 || dc1 > c2) return false;
    bool byCols = (r2 - dr1 + 1) >= (c2 - dc1 + 1) || ch.type == CH_SCATTER;
    ch.series.clear();
    if (byCols) {
      for (int c = dc1; c <= c2; c++) {
        ChartSeries cs;
        if (header) cs.nameRef = AbsRange(r1, c, r1, c);
        if (catCol) cs.catRef = AbsRange(dr1, c1, r2, c1);
        cs.valRef = AbsRange(dr1, c, r2, c);
        ch.series.push_back(cs);
      }
    } else {
      for (int r = dr1; r <= r2; r++) {
        ChartSeries cs;
        if (catCol) cs.nameRef = AbsRange(r, c1, r, c1);
        if (header) cs.catRef = AbsRange(r1, dc1, r1, c2);
        cs.valRef = AbsRange(r, dc1, r, c2);
        ch.series.push_back(cs);
      }
    }
    if (ch.type == CH_PIE && ch.series.size() > 1) ch.series.resize(1);
    return !ch.series.empty();
  }
  void InsertChart(int type, int grouping) {
    if (editing) CommitEdit(0, 0);
    int r1, c1, r2, c2;
    SelRange(r1, c1, r2, c2);
    if (SelIsSingle()) CurrentRegion(r1, c1, r1, c1, r2, c2);
    Chart ch;
    ch.type = type;
    ch.grouping = grouping;
    if (!HasValue(r1, c1) && r1 == r2 && c1 == c2) { ErrorBox(hwnd, tr(L"Select the data for the chart first (for example A1:C5).", L"请先选择图表数据（例如 A1:C5）。")); return; }
    if (!BuildSeries(ch, r1, c1, r2, c2)) { ErrorBox(hwnd, tr(L"The selection contains no numbers to chart.", L"所选区域中没有可用于图表的数值。")); return; }
    std::vector<Value> nv;
    if (ch.series.size() == 1 && !ch.series[0].nameRef.empty() && wb.RefValues(wb.active, ch.series[0].nameRef, nv) && !nv.empty() && nv[0].t != Value::Empty)
      ch.title = FormatValue(nv[0], L"General");
    else ch.title = tr(L"Chart Title", L"图表标题");
    if (type == CH_PIE) ch.legendPos = 1;
    else ch.legendPos = ch.series.size() > 1 ? 2 : 0;
    Sheet& s = S();
    s.SetChartPos(ch, s.ColPos(c2 + 1) + 16, s.RowPos(r1));
    Snapshot();
    s.charts.push_back(ch);
    selChart = (int)s.charts.size() - 1;
    EnsureChartVisible();
    Changed();
    Refresh();
  }
  void EnsureChartVisible() {
    if (selChart < 0) return;
    const Chart& ch = S().charts[selChart];
    RECT gr;
    GetClientRect(grid, &gr);
    RECT r = ChartScreenRect(ch);
    if (r.right > gr.right || r.left < HdrW()) { V().left = std::max(S().freezeCols, ch.col - 1); }
    if (r.top < HdrH() || r.top > gr.bottom - Z(40)) { V().top = std::max(S().freezeRows, ch.row - 1); }
    UpdateScroll();
  }
  void DeleteChart() {
    if (selChart < 0 || selChart >= (int)S().charts.size()) return;
    Snapshot();
    S().charts.erase(S().charts.begin() + selChart);
    selChart = -1;
    Changed();
    Refresh();
  }
  static void TypeToIndex(const Chart& ch, int& idx) {
    switch (ch.type) {
      case CH_COLUMN: idx = ch.grouping == 2 ? 2 : ch.grouping == 1 ? 1 : 0; break;
      case CH_BAR: idx = ch.grouping ? 4 : 3; break;
      case CH_LINE: idx = ch.grouping ? 6 : 5; break;
      case CH_PIE: idx = 7; break;
      case CH_AREA: idx = ch.grouping ? 9 : 8; break;
      default: idx = 10; break;
    }
  }
  static void IndexToType(int idx, Chart& ch) {
    static const int t[] = {CH_COLUMN, CH_COLUMN, CH_COLUMN, CH_BAR, CH_BAR, CH_LINE, CH_LINE, CH_PIE, CH_AREA, CH_AREA, CH_SCATTER};
    static const int g[] = {0, 1, 2, 0, 1, 0, 1, 0, 0, 1, 0};
    idx = std::max(0, std::min(10, idx));
    ch.type = t[idx];
    ch.grouping = g[idx];
  }
  void ChartOptions() {
    if (selChart < 0 || selChart >= (int)S().charts.size()) return;
    Chart ch = S().charts[selChart];
    enum { ID_TYPE = 101, ID_TITLE, ID_XT, ID_YT, ID_LEG, ID_GRID, ID_RANGE, ID_SER, ID_COLOR, ID_AUTO, ID_W, ID_H };
    Dlg d(tr(L"Chart Options", L"图表选项"), 280, 236);
    d.Label(8, 10, 70, 10, tr(L"Chart type:", L"图表类型："));
    d.Combo(ID_TYPE, 84, 8, 188, 160);
    d.Label(8, 28, 70, 10, tr(L"Chart title:", L"图表标题："));
    d.Edit(ID_TITLE, 84, 26, 188, 13);
    d.Label(8, 46, 76, 10, tr(L"Horizontal axis:", L"横坐标轴标题："));
    d.Edit(ID_XT, 84, 44, 188, 13);
    d.Label(8, 64, 76, 10, tr(L"Vertical axis:", L"纵坐标轴标题："));
    d.Edit(ID_YT, 84, 62, 188, 13);
    d.Label(8, 82, 70, 10, tr(L"Legend:", L"图例："));
    d.Combo(ID_LEG, 84, 80, 90, 100);
    d.Check(ID_GRID, 184, 81, 90, 11, tr(L"Gridlines", L"网格线"));
    d.Label(8, 100, 76, 10, tr(L"Data range:", L"数据区域："));
    d.Edit(ID_RANGE, 84, 98, 188, 13);
    d.Label(8, 118, 70, 10, tr(L"Series:", L"系列："));
    d.List(ID_SER, 84, 116, 120, 50);
    d.Button(ID_COLOR, 210, 116, 62, 14, tr(L"Color...", L"颜色..."));
    d.Button(ID_AUTO, 210, 134, 62, 14, tr(L"Automatic", L"自动"));
    d.Label(8, 176, 76, 10, tr(L"Size (px):", L"大小（像素）："));
    d.Edit(ID_W, 84, 174, 40, 13, std::to_wstring(ch.w), ES_NUMBER);
    d.Label(128, 176, 8, 10, L"x");
    d.Edit(ID_H, 138, 174, 40, 13, std::to_wstring(ch.h), ES_NUMBER);
    d.OkCancel();
    auto seriesName = [&](size_t i) {
      std::vector<Value> nv;
      const ChartSeries& s = ch.series[i];
      if (!s.nameRef.empty() && wb.RefValues(wb.active, s.nameRef, nv) && !nv.empty() && nv[0].t != Value::Empty) return FormatValue(nv[0], L"General");
      return s.name.empty() ? Fmt(tr(L"Series%d", L"系列%d"), (int)i + 1) : s.name;
    };
    auto fillSeries = [&](HWND h) {
      SendDlgItemMessageW(h, ID_SER, LB_RESETCONTENT, 0, 0);
      for (size_t i = 0; i < ch.series.size(); i++) {
        std::wstring t = seriesName(i) + (ch.series[i].color >= 0 ? L"  (#" + ColorHex((COLORREF)ch.series[i].color) + L")" : L"");
        SendDlgItemMessageW(h, ID_SER, LB_ADDSTRING, 0, (LPARAM)t.c_str());
      }
      SendDlgItemMessageW(h, ID_SER, LB_SETCURSEL, 0, 0);
    };
    d.onInit = [&](HWND h) {
      const wchar_t* types[] = {tr(L"Clustered Column", L"簇状柱形图"), tr(L"Stacked Column", L"堆积柱形图"), tr(L"100% Stacked Column", L"百分比堆积柱形图"),
                                tr(L"Clustered Bar", L"簇状条形图"), tr(L"Stacked Bar", L"堆积条形图"), tr(L"Line", L"折线图"), tr(L"Stacked Line", L"堆积折线图"),
                                tr(L"Pie", L"饼图"), tr(L"Area", L"面积图"), tr(L"Stacked Area", L"堆积面积图"), tr(L"Scatter", L"散点图")};
      for (auto t : types) Dlg::ComboAdd(h, ID_TYPE, t);
      int idx;
      TypeToIndex(ch, idx);
      Dlg::SetComboSel(h, ID_TYPE, idx);
      for (auto t : {tr(L"None", L"无"), tr(L"Right", L"右侧"), tr(L"Bottom", L"底部"), tr(L"Top", L"顶部"), tr(L"Left", L"左侧")}) Dlg::ComboAdd(h, ID_LEG, t);
      Dlg::SetComboSel(h, ID_LEG, ch.legendPos);
      Dlg::SetText(h, ID_TITLE, ch.title);
      Dlg::SetText(h, ID_XT, ch.xTitle);
      Dlg::SetText(h, ID_YT, ch.yTitle);
      Dlg::SetCheck(h, ID_GRID, ch.majorGrid);
      fillSeries(h);
    };
    d.onCommand = [&](HWND h, int id, int code) {
      int sel = (int)SendDlgItemMessageW(h, ID_SER, LB_GETCURSEL, 0, 0);
      if (id == ID_COLOR && code == BN_CLICKED && sel >= 0 && sel < (int)ch.series.size()) {
        COLORREF c = ch.series[sel].color >= 0 ? (COLORREF)ch.series[sel].color : (COLORREF)ChartPaletteColor(sel);
        if (PickColor(h, c)) { ch.series[sel].color = (int)c; fillSeries(h); SendDlgItemMessageW(h, ID_SER, LB_SETCURSEL, sel, 0); }
        return true;
      }
      if (id == ID_AUTO && code == BN_CLICKED && sel >= 0 && sel < (int)ch.series.size()) { ch.series[sel].color = -1; fillSeries(h); return true; }
      return false;
    };
    bool rangeErr = false;
    d.onOk = [&](HWND h) {
      IndexToType(Dlg::ComboSel(h, ID_TYPE), ch);
      ch.title = Dlg::Text(h, ID_TITLE);
      ch.xTitle = Dlg::Text(h, ID_XT);
      ch.yTitle = Dlg::Text(h, ID_YT);
      ch.legendPos = std::max(0, Dlg::ComboSel(h, ID_LEG));
      ch.majorGrid = Dlg::Checked(h, ID_GRID);
      ch.w = std::max(60, std::min(4000, _wtoi(Dlg::Text(h, ID_W).c_str())));
      ch.h = std::max(40, std::min(4000, _wtoi(Dlg::Text(h, ID_H).c_str())));
      std::wstring rg = Trim(Dlg::Text(h, ID_RANGE));
      if (!rg.empty()) {
        int a, b, c, e;
        std::vector<ChartSeries> keep = ch.series;
        if (!ParseRange(rg, a, b, c, e) || !BuildSeries(ch, a, b, c, e)) { ErrorBox(h, tr(L"The data range is not valid.", L"数据区域无效。")); rangeErr = true; ch.series = keep; return false; }
        for (size_t i = 0; i < ch.series.size() && i < keep.size(); i++) ch.series[i].color = keep[i].color;
      }
      if (ch.type == CH_PIE && ch.series.size() > 1) ch.series.resize(1);
      return true;
    };
    if (d.Run(hwnd) != IDOK) return;
    Snapshot();
    S().charts[selChart] = ch;
    Changed();
    Refresh();
  }
  void SetChartType(int type, int grouping) {
    if (selChart < 0 || selChart >= (int)S().charts.size()) { InsertChart(type, grouping); return; }
    Snapshot();
    Chart& ch = S().charts[selChart];
    ch.type = type;
    ch.grouping = grouping;
    if (type == CH_PIE && ch.series.size() > 1) ch.series.resize(1);
    Changed();
    Refresh();
  }

  // ---------------------------------------------------------------- conditional formatting
  std::vector<RangeRef> SelRanges() {
    int r1, c1, r2, c2;
    SelRange(r1, c1, r2, c2);
    return {RangeRef{r1, c1, r2, c2}};
  }
  void AddCfRule(CfRule r) {
    Snapshot();
    for (auto& x : S().condFmts) x.priority++;
    r.priority = 1;
    S().condFmts.insert(S().condFmts.begin(), r);
    wb.cfSheet = -1;
    Changed();
    Refresh();
  }
  static void PresetStyle(int i, CfStyle& st) {
    st = CfStyle();
    switch (i) {
      case 0: st.fill = (int)Rgb(0xFFC7CE); st.color = (int)Rgb(0x9C0006); break;
      case 1: st.fill = (int)Rgb(0xFFEB9C); st.color = (int)Rgb(0x9C5700); break;
      case 2: st.fill = (int)Rgb(0xC6EFCE); st.color = (int)Rgb(0x006100); break;
      case 3: st.fill = (int)Rgb(0xFFC7CE); break;
      case 4: st.color = (int)Rgb(0xFF0000); break;
      case 5: st.b = true; break;
    }
  }
  // Quick "Highlight Cells Rules" / "Top/Bottom Rules" dialogs.
  void CfQuick(int cmd) {
    if (editing) CommitEdit(0, 0);
    CfRule r;
    r.ranges = SelRanges();
    std::wstring prompt, def1, def2;
    bool two = false, list = false, noValue = false;
    const Value* cur = S().ValueAt(V().curR, V().curC);
    std::wstring curText = cur ? FormatValue(*cur, L"General") : L"";
    switch (cmd) {
      case S_CF_GT: r.type = CFR_CELL; r.op = CFO_GT; prompt = tr(L"Format cells that are GREATER THAN:", L"为大于以下值的单元格设置格式："); def1 = curText; break;
      case S_CF_LT: r.type = CFR_CELL; r.op = CFO_LT; prompt = tr(L"Format cells that are LESS THAN:", L"为小于以下值的单元格设置格式："); def1 = curText; break;
      case S_CF_EQ: r.type = CFR_CELL; r.op = CFO_EQ; prompt = tr(L"Format cells that are EQUAL TO:", L"为等于以下值的单元格设置格式："); def1 = curText; break;
      case S_CF_BETWEEN: r.type = CFR_CELL; r.op = CFO_BETWEEN; two = true; prompt = tr(L"Format cells that are BETWEEN:", L"为介于以下值之间的单元格设置格式："); break;
      case S_CF_TEXT: r.type = CFR_TEXT; r.op = 0; prompt = tr(L"Format cells that contain the text:", L"为包含以下文本的单元格设置格式："); def1 = curText; break;
      case S_CF_DUP: r.type = CFR_DUP; list = true; prompt = tr(L"Format cells that contain:", L"为包含以下类型值的单元格设置格式："); break;
      case S_CF_TOP10: r.type = CFR_TOP; prompt = tr(L"Format cells that rank in the TOP:", L"为值最大的那些单元格设置格式（项数）："); def1 = L"10"; break;
      case S_CF_BOTTOM10: r.type = CFR_TOP; r.bottom = true; prompt = tr(L"Format cells that rank in the BOTTOM:", L"为值最小的那些单元格设置格式（项数）："); def1 = L"10"; break;
      case S_CF_ABOVEAVG: r.type = CFR_AVERAGE; noValue = true; prompt = tr(L"Format cells that are ABOVE AVERAGE", L"为高于平均值的单元格设置格式"); break;
      case S_CF_BELOWAVG: r.type = CFR_AVERAGE; r.bottom = true; noValue = true; prompt = tr(L"Format cells that are BELOW AVERAGE", L"为低于平均值的单元格设置格式"); break;
    }
    enum { ID_V1 = 101, ID_V2, ID_STYLE, ID_LIST };
    Dlg d(tr(L"Conditional Formatting", L"条件格式"), 300, 84);
    d.Label(8, 8, 284, 10, prompt);
    int x = 8;
    if (list) { d.Combo(ID_LIST, 8, 22, 90, 60); x = 104; }
    else if (!noValue) {
      d.Edit(ID_V1, 8, 22, two ? 70 : 120, 13, def1);
      x = two ? 82 : 134;
      if (two) { d.Label(82, 24, 20, 10, tr(L"and", L"到")); d.Edit(ID_V2, 102, 22, 70, 13, def2); x = 178; }
    }
    d.Label(x, 24, 24, 10, tr(L"with", L"设置为"));
    d.Combo(ID_STYLE, x + 26, 22, 292 - x - 26, 100);
    d.OkCancel();
    int preset = 0, dupSel = 0;
    std::wstring v1, v2;
    d.onInit = [&](HWND h) {
      for (auto t : {tr(L"Light Red Fill with Dark Red Text", L"浅红填充色深红色文本"), tr(L"Yellow Fill with Dark Yellow Text", L"黄填充色深黄色文本"),
                     tr(L"Green Fill with Dark Green Text", L"绿填充色深绿色文本"), tr(L"Light Red Fill", L"浅红色填充"), tr(L"Red Text", L"红色文本"),
                     tr(L"Bold", L"加粗")})
        Dlg::ComboAdd(h, ID_STYLE, t);
      Dlg::SetComboSel(h, ID_STYLE, 0);
      if (list) { Dlg::ComboAdd(h, ID_LIST, tr(L"Duplicate", L"重复")); Dlg::ComboAdd(h, ID_LIST, tr(L"Unique", L"唯一")); Dlg::SetComboSel(h, ID_LIST, 0); }
      if (!list && !noValue) { SetFocus(GetDlgItem(h, ID_V1)); SendDlgItemMessageW(h, ID_V1, EM_SETSEL, 0, -1); }
    };
    d.onOk = [&](HWND h) {
      preset = std::max(0, Dlg::ComboSel(h, ID_STYLE));
      if (list) dupSel = Dlg::ComboSel(h, ID_LIST);
      if (!list && !noValue) v1 = Trim(Dlg::Text(h, ID_V1));
      if (two) v2 = Trim(Dlg::Text(h, ID_V2));
      if (!list && !noValue && v1.empty()) { ErrorBox(h, tr(L"Enter a value.", L"请输入值。")); return false; }
      return true;
    };
    if (d.Run(hwnd) != IDOK) return;
    PresetStyle(preset, r.style);
    auto operand = [](const std::wstring& v) -> std::wstring {
      if (v.empty()) return v;
      if (v[0] == L'=') return v.substr(1);
      double dd;
      std::wstring hint;
      if (ParseNumber(v, dd, &hint)) return Fmt(L"%.15g", dd);
      std::wstring q = L"\"";
      for (wchar_t ch : v) { if (ch == L'"') q += L"\"\""; else q += ch; }
      return q + L"\"";
    };
    if (r.type == CFR_CELL) { r.f1 = operand(v1); r.f2 = operand(v2); }
    else if (r.type == CFR_TEXT) r.f1 = v1;
    else if (r.type == CFR_TOP) r.rank = std::max(1, _wtoi(v1.c_str()));
    else if (r.type == CFR_DUP && dupSel == 1) r.type = CFR_UNIQUE;
    AddCfRule(r);
  }
  void CfScaleOrBar(int cmd) {
    CfRule r;
    r.ranges = SelRanges();
    switch (cmd) {
      case S_CF_SCALE_GYR: r.type = CFR_SCALE; r.points = 3; r.colors[0] = (int)Rgb(0xF8696B); r.colors[1] = (int)Rgb(0xFFEB84); r.colors[2] = (int)Rgb(0x63BE7B); break;
      case S_CF_SCALE_RYG: r.type = CFR_SCALE; r.points = 3; r.colors[0] = (int)Rgb(0x63BE7B); r.colors[1] = (int)Rgb(0xFFEB84); r.colors[2] = (int)Rgb(0xF8696B); break;
      case S_CF_SCALE_WR: r.type = CFR_SCALE; r.points = 2; r.colors[0] = (int)Rgb(0xFFFFFF); r.colors[1] = r.colors[2] = (int)Rgb(0xF8696B); r.vt[1] = 1; break;
      case S_CF_SCALE_WB: r.type = CFR_SCALE; r.points = 2; r.colors[0] = (int)Rgb(0xFFFFFF); r.colors[1] = r.colors[2] = (int)Rgb(0x5A8AC6); r.vt[1] = 1; break;
      case S_CF_BAR_BLUE: r.type = CFR_BAR; r.colors[0] = (int)Rgb(0x638EC6); break;
      case S_CF_BAR_GREEN: r.type = CFR_BAR; r.colors[0] = (int)Rgb(0x63C384); break;
      case S_CF_BAR_RED: r.type = CFR_BAR; r.colors[0] = (int)Rgb(0xFF555A); break;
      case S_CF_BAR_ORANGE: r.type = CFR_BAR; r.colors[0] = (int)Rgb(0xFFB628); break;
    }
    if (r.type == CFR_SCALE && r.points == 3) { r.vt[0] = 0; r.vt[1] = 4; r.vv[1] = 50; r.vt[2] = 1; }
    if (r.type == CFR_SCALE && r.points == 2) { r.vt[0] = 0; r.vt[2] = 1; }
    if (r.type == CFR_BAR) { r.vt[0] = 0; r.vt[1] = 1; }
    AddCfRule(r);
  }
  // New rule from a formula, with a custom format.
  void CfFormulaDialog() {
    if (editing) CommitEdit(0, 0);
    enum { ID_F = 101, ID_FILL, ID_FONT, ID_B, ID_I, ID_U, ID_S, ID_NOFILL, ID_SAMPLE };
    CfRule r;
    r.type = CFR_EXPR;
    r.ranges = SelRanges();
    r.style.fill = (int)Rgb(0xFFC7CE);
    r.style.color = (int)Rgb(0x9C0006);
    Dlg d(tr(L"New Formatting Rule", L"新建格式规则"), 300, 120);
    d.Label(8, 8, 284, 10, tr(L"Format values where this formula is true (relative to the top-left cell):", L"为符合此公式的值设置格式（相对于左上角单元格）："));
    d.Edit(ID_F, 8, 22, 284, 13, L"=" + CellName(r.ranges[0].r1, r.ranges[0].c1) + L">0");
    d.Button(ID_FILL, 8, 44, 70, 14, tr(L"Fill Color...", L"填充颜色..."));
    d.Button(ID_NOFILL, 82, 44, 50, 14, tr(L"No Fill", L"无填充"));
    d.Button(ID_FONT, 136, 44, 70, 14, tr(L"Font Color...", L"字体颜色..."));
    d.Check(ID_B, 8, 66, 50, 11, tr(L"Bold", L"加粗"));
    d.Check(ID_I, 60, 66, 50, 11, tr(L"Italic", L"倾斜"));
    d.Check(ID_U, 112, 66, 60, 11, tr(L"Underline", L"下划线"));
    d.Check(ID_S, 174, 66, 70, 11, tr(L"Strikethrough", L"删除线"));
    d.Label(8, 84, 284, 10, L"", ID_SAMPLE);
    d.OkCancel();
    auto sample = [&](HWND h) {
      std::wstring t = tr(L"Fill: ", L"填充：") + (r.style.fill >= 0 ? L"#" + ColorHex((COLORREF)r.style.fill) : std::wstring(tr(L"none", L"无"))) + L"    " +
                       tr(L"Font: ", L"字体：") + (r.style.color >= 0 ? L"#" + ColorHex((COLORREF)r.style.color) : std::wstring(tr(L"automatic", L"自动")));
      Dlg::SetText(h, ID_SAMPLE, t);
    };
    d.onInit = [&](HWND h) { sample(h); };
    d.onCommand = [&](HWND h, int id, int code) {
      if (code != BN_CLICKED) return false;
      COLORREF c;
      if (id == ID_FILL) { c = r.style.fill >= 0 ? (COLORREF)r.style.fill : RGB(255, 255, 0); if (PickColor(h, c)) r.style.fill = (int)c; sample(h); return true; }
      if (id == ID_NOFILL) { r.style.fill = -1; sample(h); return true; }
      if (id == ID_FONT) { c = r.style.color >= 0 ? (COLORREF)r.style.color : 0; if (PickColor(h, c)) r.style.color = (int)c; sample(h); return true; }
      return false;
    };
    d.onOk = [&](HWND h) {
      std::wstring f = Trim(Dlg::Text(h, ID_F));
      if (!f.empty() && f[0] == L'=') f = f.substr(1);
      if (f.empty()) return false;
      r.f1 = f;
      r.style.b = Dlg::Checked(h, ID_B);
      r.style.i = Dlg::Checked(h, ID_I);
      r.style.u = Dlg::Checked(h, ID_U);
      r.style.strike = Dlg::Checked(h, ID_S);
      return true;
    };
    if (d.Run(hwnd) == IDOK) AddCfRule(r);
  }
  std::wstring CfDescription(const CfRule& r) {
    static const wchar_t* ops[] = {L"between", L"not between", L"=", L"<>", L">", L"<", L">=", L"<="};
    switch (r.type) {
      case CFR_CELL: return tr(L"Cell value ", L"单元格值 ") + std::wstring(ops[std::max(0, std::min(7, r.op))]) + L" " + r.f1 + (r.op <= CFO_NOTBETWEEN ? L" / " + r.f2 : L"");
      case CFR_TEXT: return std::wstring(r.op == 0 ? tr(L"Text contains ", L"文本包含 ") : r.op == 1 ? tr(L"Text does not contain ", L"文本不包含 ") : r.op == 2 ? tr(L"Begins with ", L"开头是 ") : tr(L"Ends with ", L"结尾是 ")) + L"\"" + r.f1 + L"\"";
      case CFR_DUP: return tr(L"Duplicate values", L"重复值");
      case CFR_UNIQUE: return tr(L"Unique values", L"唯一值");
      case CFR_TOP: return Fmt(r.bottom ? tr(L"Bottom %d%s", L"最后 %d%s") : tr(L"Top %d%s", L"前 %d%s"), r.rank, r.percent ? L"%" : L"");
      case CFR_AVERAGE: return r.bottom ? tr(L"Below average", L"低于平均值") : tr(L"Above average", L"高于平均值");
      case CFR_SCALE: return Fmt(tr(L"%d-color scale", L"%d 色刻度"), r.points);
      case CFR_BAR: return tr(L"Data bar", L"数据条");
      case CFR_EXPR: return tr(L"Formula: =", L"公式：=") + r.f1;
      case CFR_BLANK: return tr(L"Blanks", L"空值");
      case CFR_NOTBLANK: return tr(L"No blanks", L"无空值");
    }
    return L"";
  }
  void CfManage() {
    enum { ID_LIST = 101, ID_DEL, ID_UP, ID_DOWN };
    std::vector<CfRule> rules = S().condFmts;
    std::sort(rules.begin(), rules.end(), [](const CfRule& a, const CfRule& b) { return a.priority < b.priority; });
    Dlg d(tr(L"Conditional Formatting Rules Manager", L"条件格式规则管理器"), 330, 170);
    d.Label(8, 6, 300, 10, tr(L"Rules of this worksheet (first = highest priority):", L"本工作表的规则（最上面优先级最高）："));
    d.List(ID_LIST, 8, 18, 250, 124);
    d.Button(ID_DEL, 264, 18, 58, 14, tr(L"Delete Rule", L"删除规则"));
    d.Button(ID_UP, 264, 36, 58, 14, tr(L"Move Up", L"上移"));
    d.Button(ID_DOWN, 264, 54, 58, 14, tr(L"Move Down", L"下移"));
    d.OkCancel();
    auto fill = [&](HWND h, int sel) {
      SendDlgItemMessageW(h, ID_LIST, LB_RESETCONTENT, 0, 0);
      for (auto& r : rules) { std::wstring t = CfDescription(r) + L"    [" + SqrefText(r.ranges) + L"]"; SendDlgItemMessageW(h, ID_LIST, LB_ADDSTRING, 0, (LPARAM)t.c_str()); }
      SendDlgItemMessageW(h, ID_LIST, LB_SETCURSEL, std::min(sel, (int)rules.size() - 1), 0);
    };
    d.onInit = [&](HWND h) { fill(h, 0); };
    d.onCommand = [&](HWND h, int id, int code) {
      if (code != BN_CLICKED) return false;
      int sel = (int)SendDlgItemMessageW(h, ID_LIST, LB_GETCURSEL, 0, 0);
      if (sel < 0 || sel >= (int)rules.size()) return id == ID_DEL || id == ID_UP || id == ID_DOWN;
      if (id == ID_DEL) { rules.erase(rules.begin() + sel); fill(h, sel); return true; }
      if (id == ID_UP && sel > 0) { std::swap(rules[sel], rules[sel - 1]); fill(h, sel - 1); return true; }
      if (id == ID_DOWN && sel + 1 < (int)rules.size()) { std::swap(rules[sel], rules[sel + 1]); fill(h, sel + 1); return true; }
      return id == ID_DEL || id == ID_UP || id == ID_DOWN;
    };
    if (d.Run(hwnd) != IDOK) return;
    Snapshot();
    for (size_t i = 0; i < rules.size(); i++) rules[i].priority = (int)i + 1;
    S().condFmts = rules;
    wb.cfSheet = -1;
    Changed();
    Refresh();
  }
  void CfClear(bool sheet) {
    Snapshot();
    auto& v = S().condFmts;
    if (sheet) v.clear();
    else {
      int r1, c1, r2, c2;
      SelRange(r1, c1, r2, c2);
      // drop ranges that intersect the selection (whole rule ranges, simplified)
      for (auto& rule : v) {
        std::vector<RangeRef> keep;
        for (auto& rg : rule.ranges)
          if (rg.r2 < r1 || rg.r1 > r2 || rg.c2 < c1 || rg.c1 > c2) keep.push_back(rg);
          else {  // split off the parts outside the selection
            if (rg.r1 < r1) keep.push_back({rg.r1, rg.c1, r1 - 1, rg.c2});
            if (rg.r2 > r2) keep.push_back({r2 + 1, rg.c1, rg.r2, rg.c2});
            int a = std::max(rg.r1, r1), b = std::min(rg.r2, r2);
            if (rg.c1 < c1) keep.push_back({a, rg.c1, b, c1 - 1});
            if (rg.c2 > c2) keep.push_back({a, c2 + 1, b, rg.c2});
          }
        if (!keep.empty() && !rule.ranges.empty() && (keep[0].r1 != rule.ranges[0].r1 || keep[0].c1 != rule.ranges[0].c1)) {
          // formulas are relative to the first cell of the first range: keep their meaning
          int dr = keep[0].r1 - rule.ranges[0].r1, dc = keep[0].c1 - rule.ranges[0].c1;
          if (!rule.f1.empty() && rule.type != CFR_TEXT) rule.f1 = ShiftFormula(rule.f1, dr, dc);
          if (!rule.f2.empty()) rule.f2 = ShiftFormula(rule.f2, dr, dc);
        }
        rule.ranges = keep;
      }
      v.erase(std::remove_if(v.begin(), v.end(), [](const CfRule& r) { return r.ranges.empty(); }), v.end());
    }
    wb.cfSheet = -1;
    Changed();
    Refresh();
  }

  // ---------------------------------------------------------------- AutoFilter
  void ToggleFilter() {
    if (editing) CommitEdit(0, 0);
    Sheet& s = S();
    Snapshot();
    if (s.filter.on) {
      for (int r = s.filter.ref.r1 + 1; r <= s.filter.ref.r2; r++) s.hidRows.erase(r);
      s.filter = AutoFilter();
    } else {
      int r1, c1, r2, c2;
      SelRange(r1, c1, r2, c2);
      if (SelIsSingle()) CurrentRegion(r1, c1, r1, c1, r2, c2);
      if (r1 == r2 && !HasValue(r1, c1)) { undo.pop_back(); ErrorBox(hwnd, tr(L"Select a cell inside the data (with a header row) first.", L"请先选择数据区域（含标题行）中的单元格。")); return; }
      s.filter.on = true;
      s.filter.ref = {r1, c1, std::max(r2, r1), c2};
    }
    Changed();
    Refresh();
  }
  void ReapplyFilter() {
    Sheet& s = S();
    if (!s.filter.on) return;
    Snapshot();
    int r1, c1, r2, c2;
    CurrentRegion(s.filter.ref.r1, s.filter.ref.c1, r1, c1, r2, c2);
    s.filter.ref.r2 = std::max(s.filter.ref.r2, r2);
    wb.ApplyFilter(wb.active);
    Changed();
    Refresh();
  }
  void ClearFilter() {
    Sheet& s = S();
    if (!s.filter.on) return;
    Snapshot();
    s.filter.cols.clear();
    for (int r = s.filter.ref.r1 + 1; r <= s.filter.ref.r2; r++) s.hidRows.erase(r);
    Changed();
    Refresh();
  }
  // Custom AutoFilter condition dialog. Returns false when cancelled.
  bool CustomFilterDlg(FilterCol& fc, const std::wstring& colName) {
    enum { ID_OP1 = 101, ID_V1, ID_AND, ID_OR, ID_OP2, ID_V2 };
    const wchar_t* ops[] = {tr(L"equals", L"等于"), tr(L"does not equal", L"不等于"), tr(L"is greater than", L"大于"), tr(L"is greater than or equal to", L"大于或等于"),
                            tr(L"is less than", L"小于"), tr(L"is less than or equal to", L"小于或等于"), tr(L"begins with", L"开头是"), tr(L"ends with", L"结尾是"),
                            tr(L"contains", L"包含"), tr(L"does not contain", L"不包含")};
    static const int opMap[] = {CFO_EQ, CFO_NE, CFO_GT, CFO_GE, CFO_LT, CFO_LE, CFO_EQ, CFO_EQ, CFO_EQ, CFO_NE};
    auto decode = [&](int op, const std::wstring& v, int& idx, std::wstring& text) {
      text = v;
      bool st = v.size() > 1 && v[0] == L'*', en = v.size() > 1 && v.back() == L'*';
      idx = 0;
      for (int i = 0; i < 6; i++) if (opMap[i] == op) { idx = i; break; }
      if (op == CFO_EQ && st && en) { idx = 8; text = v.substr(1, v.size() - 2); }
      else if (op == CFO_NE && st && en) { idx = 9; text = v.substr(1, v.size() - 2); }
      else if (op == CFO_EQ && en) { idx = 6; text = v.substr(0, v.size() - 1); }
      else if (op == CFO_EQ && st) { idx = 7; text = v.substr(1); }
    };
    auto encode = [&](int idx, const std::wstring& t, int& op, std::wstring& v) {
      op = opMap[std::max(0, std::min(9, idx))];
      v = idx == 6 ? t + L"*" : idx == 7 ? L"*" + t : idx >= 8 ? L"*" + t + L"*" : t;
    };
    Dlg d(tr(L"Custom AutoFilter", L"自定义自动筛选"), 280, 110);
    d.Label(8, 6, 264, 10, Fmt(tr(L"Show rows where \"%s\":", L"显示行，其中“%s”："), colName.c_str()));
    d.Combo(ID_OP1, 8, 20, 120, 140);
    d.Edit(ID_V1, 134, 20, 138, 13);
    d.Radio(ID_AND, 20, 40, 50, 11, tr(L"And", L"与"), true);
    d.Radio(ID_OR, 76, 40, 50, 11, tr(L"Or", L"或"));
    d.Combo(ID_OP2, 8, 56, 120, 140);
    d.Edit(ID_V2, 134, 56, 138, 13);
    d.OkCancel();
    d.onInit = [&](HWND h) {
      for (auto o : ops) Dlg::ComboAdd(h, ID_OP1, o);
      Dlg::ComboAdd(h, ID_OP2, tr(L"(none)", L"（无）"));
      for (auto o : ops) Dlg::ComboAdd(h, ID_OP2, o);
      int i1 = 0, i2 = -1;
      std::wstring t1, t2;
      if (fc.kind == 2) { decode(fc.op1, fc.v1, i1, t1); if (fc.op2 >= 0) decode(fc.op2, fc.v2, i2, t2); }
      Dlg::SetComboSel(h, ID_OP1, i1);
      Dlg::SetComboSel(h, ID_OP2, i2 + 1);
      Dlg::SetText(h, ID_V1, t1);
      Dlg::SetText(h, ID_V2, t2);
      Dlg::SetCheck(h, fc.kind == 2 && !fc.andOp ? ID_OR : ID_AND, true);
    };
    d.onOk = [&](HWND h) {
      FilterCol n;
      n.col = fc.col;
      n.kind = 2;
      encode(Dlg::ComboSel(h, ID_OP1), Dlg::Text(h, ID_V1), n.op1, n.v1);
      int i2 = Dlg::ComboSel(h, ID_OP2) - 1;
      if (i2 >= 0) encode(i2, Dlg::Text(h, ID_V2), n.op2, n.v2);
      n.andOp = !Dlg::Checked(h, ID_OR);
      fc = n;
      return true;
    };
    return d.Run(hwnd) == IDOK;
  }
  // Drop-down of an AutoFilter header cell: sort, clear, custom condition and the value checklist.
  void FilterMenu(int col, RECT btn) {
    Sheet& s = S();
    AutoFilter& af = s.filter;
    int off = col - af.ref.c1;
    // values present in the column (rows that pass the other columns' filters)
    std::vector<std::pair<std::wstring, double>> vals;
    std::set<std::wstring> seen;
    bool blanks = false;
    for (int r = af.ref.r1 + 1; r <= af.ref.r2; r++) {
      if (!wb.RowPassesFilter(wb.active, r, off)) continue;
      std::wstring t = wb.DisplayText(wb.active, r, col);
      if (Trim(t).empty()) { blanks = true; continue; }
      if (!seen.insert(Lower(t)).second) continue;
      const Value* v = s.ValueAt(r, col);
      vals.push_back({t, v && v->t == Value::Num ? v->n : NAN});
    }
    std::sort(vals.begin(), vals.end(), [](const std::pair<std::wstring, double>& a, const std::pair<std::wstring, double>& b) {
      bool an = !std::isnan(a.second), bn = !std::isnan(b.second);
      if (an != bn) return an;
      if (an) return a.second < b.second;
      return CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE, a.first.c_str(), -1, b.first.c_str(), -1, nullptr, nullptr, 0) == CSTR_LESS_THAN;
    });
    FilterCol* cur = af.Find(off);
    std::set<std::wstring> checked;
    bool all = !cur || cur->kind != 1;
    if (cur && cur->kind == 1) for (auto& v : cur->values) checked.insert(Lower(v));
    enum { ID_ASC = 201, ID_DESC, ID_CLEAR, ID_CUSTOM, ID_LIST };
    Dlg d(tr(L"Filter", L"筛选"), 170, 226);
    d.Button(ID_ASC, 6, 6, 158, 14, tr(L"Sort Smallest to Largest (A to Z)", L"升序（A 到 Z）"));
    d.Button(ID_DESC, 6, 22, 158, 14, tr(L"Sort Largest to Smallest (Z to A)", L"降序（Z 到 A）"));
    d.Button(ID_CLEAR, 6, 42, 158, 14, tr(L"Clear Filter From This Column", L"从此列清除筛选"));
    d.Button(ID_CUSTOM, 6, 58, 158, 14, tr(L"Custom Filter (Number / Text)...", L"自定义筛选（数字 / 文本）..."));
    d.Control(WC_LISTVIEWW, ID_LIST, 6, 78, 158, 120, WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SINGLESEL | LVS_SHOWSELALWAYS);
    d.Button(IDOK, 60, 206, 50, 14, tr(L"OK", L"确定"), true);
    d.Button(IDCANCEL, 114, 206, 50, 14, tr(L"Cancel", L"取消"));
    int action = 0;
    bool syncing = false;
    int nItems = 0;
    d.onInit = [&](HWND h) {
      POINT p = {btn.left, btn.bottom};
      ClientToScreen(grid, &p);
      RECT wr;
      GetWindowRect(h, &wr);
      HMONITOR mon = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
      MONITORINFO mi = {sizeof(mi)};
      GetMonitorInfoW(mon, &mi);
      int w = wr.right - wr.left, hh = wr.bottom - wr.top;
      int x = std::min<int>(p.x, mi.rcWork.right - w), y = p.y + 2 + hh > mi.rcWork.bottom ? std::max<int>(mi.rcWork.top, p.y - hh - 20) : p.y + 2;
      SetWindowPos(h, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
      HWND lv = GetDlgItem(h, ID_LIST);
      ListView_SetExtendedListViewStyle(lv, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT);
      LVCOLUMNW c = {LVCF_WIDTH};
      RECT lr;
      GetClientRect(lv, &lr);
      c.cx = lr.right - GetSystemMetrics(SM_CXVSCROLL);
      ListView_InsertColumn(lv, 0, &c);
      syncing = true;
      auto add = [&](const std::wstring& t, bool on) {
        LVITEMW it = {LVIF_TEXT};
        it.iItem = nItems++;
        it.pszText = (LPWSTR)t.c_str();
        int i = ListView_InsertItem(lv, &it);
        ListView_SetCheckState(lv, i, on);
      };
      add(tr(L"(Select All)", L"（全选）"), all);
      for (auto& v : vals) add(v.first, all || checked.count(Lower(v.first)));
      if (blanks) add(tr(L"(Blanks)", L"（空白）"), all || (cur && cur->blanks));
      syncing = false;
    };
    d.onNotify = [&](HWND h, NMHDR* nm) {
      if (nm->idFrom != ID_LIST || nm->code != LVN_ITEMCHANGED || syncing) return;
      NMLISTVIEW* lv = (NMLISTVIEW*)nm;
      if (!(lv->uChanged & LVIF_STATE) || ((lv->uNewState ^ lv->uOldState) & LVIS_STATEIMAGEMASK) == 0) return;
      HWND l = GetDlgItem(h, ID_LIST);
      syncing = true;
      if (lv->iItem == 0) { bool on = ListView_GetCheckState(l, 0) != 0; for (int i = 1; i < nItems; i++) ListView_SetCheckState(l, i, on); }
      else {
        bool allOn = true;
        for (int i = 1; i < nItems; i++) if (!ListView_GetCheckState(l, i)) allOn = false;
        ListView_SetCheckState(l, 0, allOn);
      }
      syncing = false;
    };
    FilterCol result;
    result.col = off;
    d.onCommand = [&](HWND h, int id, int code) {
      if (code != BN_CLICKED) return false;
      if (id == ID_ASC || id == ID_DESC || id == ID_CLEAR || id == ID_CUSTOM) { action = id; EndDialog(h, IDOK); return true; }
      return false;
    };
    d.onOk = [&](HWND h) {
      HWND l = GetDlgItem(h, ID_LIST);
      bool allOn = true;
      for (int i = 1; i < nItems; i++) if (!ListView_GetCheckState(l, i)) allOn = false;
      if (allOn) { result.kind = 0; return true; }
      result.kind = 1;
      for (size_t i = 0; i < vals.size(); i++) if (ListView_GetCheckState(l, (int)i + 1)) result.values.push_back(vals[i].first);
      result.blanks = blanks && ListView_GetCheckState(l, nItems - 1);
      if (result.values.empty() && !result.blanks) { ErrorBox(h, tr(L"Select at least one value.", L"请至少选择一个值。")); return false; }
      return true;
    };
    if (d.Run(hwnd) != IDOK) return;
    if (action == ID_ASC || action == ID_DESC) {
      SortRows(af.ref.r1 + 1, af.ref.c1, af.ref.r2, af.ref.c2, col, action == ID_ASC);
      S().filter.sortCol = col;
      S().filter.sortDesc = action == ID_DESC;
      Refresh();
      return;
    }
    if (action == ID_CUSTOM) {
      FilterCol fc = cur ? *cur : FilterCol();
      fc.col = off;
      std::wstring name = wb.DisplayText(wb.active, af.ref.r1, col);
      if (!CustomFilterDlg(fc, name.empty() ? ColName(col) : name)) return;
      result = fc;
    }
    if (action == ID_CLEAR) result.kind = 0;
    Snapshot();
    AutoFilter& f = S().filter;
    f.cols.erase(std::remove_if(f.cols.begin(), f.cols.end(), [&](const FilterCol& x) { return x.col == off; }), f.cols.end());
    if (result.kind) f.cols.push_back(result);
    wb.ApplyFilter(wb.active);
    Changed();
    Refresh();
  }

  // ---------------------------------------------------------------- data validation
  void ValidationDialog() {
    if (editing) CommitEdit(0, 0);
    int r1, c1, r2, c2;
    SelRange(r1, c1, r2, c2);
    const Validation* existing = S().ValidationAt(V().curR, V().curC);
    Validation dv = existing ? *existing : Validation();
    enum { ID_ALLOW = 101, ID_OP, ID_L1, ID_F1, ID_L2, ID_F2, ID_BLANK, ID_DROP, ID_SHOWIN, ID_INT, ID_INM, ID_SHOWERR, ID_STYLE, ID_ERRT, ID_ERRM, ID_CLEARALL };
    Dlg d(tr(L"Data Validation", L"数据验证"), 300, 252);
    d.Group(6, 4, 288, 92, tr(L"Validation criteria", L"验证条件"));
    d.Label(14, 18, 40, 10, tr(L"Allow:", L"允许："));
    d.Combo(ID_ALLOW, 60, 16, 100, 120);
    d.Check(ID_BLANK, 170, 17, 110, 11, tr(L"Ignore blank", L"忽略空值"));
    d.Label(14, 36, 40, 10, tr(L"Data:", L"数据："));
    d.Combo(ID_OP, 60, 34, 100, 120);
    d.Check(ID_DROP, 170, 35, 110, 11, tr(L"In-cell dropdown", L"提供下拉箭头"));
    d.Label(14, 56, 60, 10, L"", ID_L1);
    d.Edit(ID_F1, 80, 54, 206, 13);
    d.Label(14, 74, 60, 10, L"", ID_L2);
    d.Edit(ID_F2, 80, 72, 206, 13);
    d.Group(6, 100, 288, 58, tr(L"Input message", L"输入信息"));
    d.Check(ID_SHOWIN, 14, 112, 270, 11, tr(L"Show input message when cell is selected", L"选定单元格时显示输入信息"));
    d.Label(14, 128, 40, 10, tr(L"Title:", L"标题："));
    d.Edit(ID_INT, 60, 126, 226, 13);
    d.Label(14, 143, 40, 10, tr(L"Message:", L"信息："));
    d.Edit(ID_INM, 60, 141, 226, 13);
    d.Group(6, 162, 288, 64, tr(L"Error alert", L"出错警告"));
    d.Check(ID_SHOWERR, 14, 174, 180, 11, tr(L"Show error alert after invalid data", L"输入无效数据时显示出错警告"));
    d.Combo(ID_STYLE, 200, 172, 86, 60);
    d.Label(14, 190, 40, 10, tr(L"Title:", L"标题："));
    d.Edit(ID_ERRT, 60, 188, 226, 13);
    d.Label(14, 206, 40, 10, tr(L"Message:", L"错误信息："));
    d.Edit(ID_ERRM, 60, 204, 226, 13);
    d.Button(ID_CLEARALL, 6, 231, 60, 14, tr(L"Clear All", L"全部清除"));
    d.OkCancel();
    bool clearAll = false;
    auto shown = [&](const std::wstring& f, int type) -> std::wstring {
      if (f.empty()) return f;
      if (type == DV_LIST) {
        if (f.size() >= 2 && f[0] == L'"' && f.back() == L'"') return f.substr(1, f.size() - 2);
        return L"=" + f;
      }
      double x;
      if ((type == DV_DATE || type == DV_TIME) && ParseNumber(f, x)) return FormatValue(Value::Number(x), type == DV_DATE ? L"yyyy-mm-dd" : L"h:mm:ss");
      if (type == DV_CUSTOM) return L"=" + f;
      return f;
    };
    auto layout = [&](HWND h) {
      int t = Dlg::ComboSel(h, ID_ALLOW);
      bool list = t == DV_LIST, custom = t == DV_CUSTOM, any = t == DV_ANY;
      int op = Dlg::ComboSel(h, ID_OP);
      bool two = !list && !custom && (op == CFO_BETWEEN || op == CFO_NOTBETWEEN);
      EnableWindow(GetDlgItem(h, ID_OP), !list && !custom && !any);
      EnableWindow(GetDlgItem(h, ID_DROP), list);
      EnableWindow(GetDlgItem(h, ID_F1), !any);
      EnableWindow(GetDlgItem(h, ID_F2), two);
      Dlg::SetText(h, ID_L1, any ? L"" : list ? tr(L"Source:", L"来源：") : custom ? tr(L"Formula:", L"公式：") : two ? tr(L"Minimum:", L"最小值：") : tr(L"Value:", L"数值："));
      Dlg::SetText(h, ID_L2, two ? tr(L"Maximum:", L"最大值：") : L"");
    };
    d.onInit = [&](HWND h) {
      for (auto t : {tr(L"Any value", L"任何值"), tr(L"Whole number", L"整数"), tr(L"Decimal", L"小数"), tr(L"List", L"序列"), tr(L"Date", L"日期"),
                     tr(L"Time", L"时间"), tr(L"Text length", L"文本长度"), tr(L"Custom", L"自定义")})
        Dlg::ComboAdd(h, ID_ALLOW, t);
      for (auto t : {tr(L"between", L"介于"), tr(L"not between", L"未介于"), tr(L"equal to", L"等于"), tr(L"not equal to", L"不等于"), tr(L"greater than", L"大于"),
                     tr(L"less than", L"小于"), tr(L"greater than or equal to", L"大于或等于"), tr(L"less than or equal to", L"小于或等于")})
        Dlg::ComboAdd(h, ID_OP, t);
      for (auto t : {tr(L"Stop", L"停止"), tr(L"Warning", L"警告"), tr(L"Information", L"信息")}) Dlg::ComboAdd(h, ID_STYLE, t);
      Dlg::SetComboSel(h, ID_ALLOW, dv.type);
      Dlg::SetComboSel(h, ID_OP, dv.op);
      Dlg::SetComboSel(h, ID_STYLE, dv.errStyle);
      Dlg::SetText(h, ID_F1, shown(dv.f1, dv.type));
      Dlg::SetText(h, ID_F2, shown(dv.f2, dv.type));
      Dlg::SetCheck(h, ID_BLANK, dv.allowBlank);
      Dlg::SetCheck(h, ID_DROP, dv.inCellDropdown);
      Dlg::SetCheck(h, ID_SHOWIN, dv.showPrompt);
      Dlg::SetCheck(h, ID_SHOWERR, dv.showError);
      Dlg::SetText(h, ID_INT, dv.promptTitle);
      Dlg::SetText(h, ID_INM, dv.prompt);
      Dlg::SetText(h, ID_ERRT, dv.errTitle);
      Dlg::SetText(h, ID_ERRM, dv.error);
      layout(h);
    };
    d.onCommand = [&](HWND h, int id, int code) {
      if ((id == ID_ALLOW || id == ID_OP) && code == CBN_SELCHANGE) { layout(h); return true; }
      if (id == ID_CLEARALL && code == BN_CLICKED) { clearAll = true; EndDialog(h, IDOK); return true; }
      return false;
    };
    d.onOk = [&](HWND h) {
      dv.type = std::max(0, Dlg::ComboSel(h, ID_ALLOW));
      dv.op = std::max(0, Dlg::ComboSel(h, ID_OP));
      dv.errStyle = std::max(0, Dlg::ComboSel(h, ID_STYLE));
      dv.allowBlank = Dlg::Checked(h, ID_BLANK);
      dv.inCellDropdown = Dlg::Checked(h, ID_DROP);
      dv.showPrompt = Dlg::Checked(h, ID_SHOWIN);
      dv.showError = Dlg::Checked(h, ID_SHOWERR);
      dv.promptTitle = Dlg::Text(h, ID_INT);
      dv.prompt = Dlg::Text(h, ID_INM);
      dv.errTitle = Dlg::Text(h, ID_ERRT);
      dv.error = Dlg::Text(h, ID_ERRM);
      auto conv = [&](std::wstring t) -> std::wstring {
        t = Trim(t);
        if (t.empty()) return t;
        if (dv.type == DV_LIST) {
          if (t[0] == L'=') return t.substr(1);
          std::wstring q;
          for (wchar_t ch : t) if (ch != L'"') q += ch;
          return L"\"" + q + L"\"";
        }
        if (t[0] == L'=') return t.substr(1);
        double x;
        if (ParseNumber(t, x)) return Fmt(L"%.15g", x);
        if ((dv.type == DV_DATE || dv.type == DV_TIME) && ParseDateText(t, x)) return Fmt(L"%.15g", x);
        return t;
      };
      dv.f1 = dv.type == DV_ANY ? L"" : conv(Dlg::Text(h, ID_F1));
      bool two = dv.type != DV_LIST && dv.type != DV_CUSTOM && (dv.op == CFO_BETWEEN || dv.op == CFO_NOTBETWEEN);
      dv.f2 = two ? conv(Dlg::Text(h, ID_F2)) : L"";
      if (dv.type != DV_ANY && dv.f1.empty()) { ErrorBox(h, tr(L"Enter a value or source.", L"请输入数值或来源。")); return false; }
      if (two && dv.f2.empty()) { ErrorBox(h, tr(L"Enter the maximum.", L"请输入最大值。")); return false; }
      return true;
    };
    if (d.Run(hwnd) != IDOK) return;
    Snapshot();
    RemoveValidation(r1, c1, r2, c2);
    if (!clearAll && dv.type != DV_ANY) {
      dv.ranges = {RangeRef{r1, c1, r2, c2}};
      S().validations.push_back(dv);
    } else if (!clearAll && (dv.showPrompt && !dv.prompt.empty())) {
      dv.ranges = {RangeRef{r1, c1, r2, c2}};
      S().validations.push_back(dv);
    }
    Changed();
    Refresh();
  }
  void RemoveValidation(int r1, int c1, int r2, int c2) {
    auto& v = S().validations;
    for (auto& x : v) {
      std::vector<RangeRef> keep;
      for (auto& rg : x.ranges) {
        if (rg.r2 < r1 || rg.r1 > r2 || rg.c2 < c1 || rg.c1 > c2) { keep.push_back(rg); continue; }
        if (rg.r1 < r1) keep.push_back({rg.r1, rg.c1, r1 - 1, rg.c2});
        if (rg.r2 > r2) keep.push_back({r2 + 1, rg.c1, rg.r2, rg.c2});
        int a = std::max(rg.r1, r1), b = std::min(rg.r2, r2);
        if (rg.c1 < c1) keep.push_back({a, rg.c1, b, c1 - 1});
        if (rg.c2 > c2) keep.push_back({a, c2 + 1, b, rg.c2});
      }
      x.ranges = keep;
    }
    v.erase(std::remove_if(v.begin(), v.end(), [](const Validation& x) { return x.ranges.empty(); }), v.end());
  }
  // List validation: pick a value from the drop-down.
  void DvPick() {
    ViewState& v = V();
    const Validation* dv = S().ValidationAt(v.curR, v.curC);
    if (!dv || dv->type != DV_LIST) return;
    std::vector<std::wstring> items;
    wb.ListItems(wb.active, *dv, items);
    if (items.empty()) return;
    HMENU m = CreatePopupMenu();
    for (size_t i = 0; i < items.size() && i < 500; i++) AppendMenuStr(m, (int)i + 1, items[i]);
    RECT cr = CellRect(v.curR, v.curC);
    POINT p = {cr.left, cr.bottom};
    ClientToScreen(grid, &p);
    int sel = TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, p.x, p.y, 0, hwnd, nullptr);
    DestroyMenu(m);
    if (sel <= 0) return;
    Snapshot();
    wb.SetInput(wb.active, v.curR, v.curC, items[sel - 1]);
    wb.Recalc();
    Changed();
    Refresh();
  }

  // ---------------------------------------------------------------- hide / unhide
  void HideUnhide(bool rows, bool hide) {
    int r1, c1, r2, c2;
    SelRange(r1, c1, r2, c2);
    Snapshot();
    Sheet& s = S();
    std::set<int>& set = rows ? s.hidRows : s.hidCols;
    std::map<int, int>& sz = rows ? s.rowH : s.colW;
    int a = rows ? r1 : c1, b = rows ? r2 : c2;
    if (!hide && a == b) {  // a single row/column selected: unhide its hidden neighbours
      int lo = a, hi = a;
      while (lo > 0 && (set.count(lo - 1) || (sz.count(lo - 1) && sz[lo - 1] <= 0))) lo--;
      while (set.count(hi + 1) || (sz.count(hi + 1) && sz[hi + 1] <= 0)) hi++;
      a = lo; b = hi;
    }
    if (b - a > 200000) b = a + 200000;
    for (int i = a; i <= b; i++) {
      if (hide) set.insert(i);
      else {
        set.erase(i);
        auto it = sz.find(i);
        if (it != sz.end() && it->second <= 0) sz.erase(it);
      }
    }
    if (hide) {  // move the cursor off hidden cells
      ViewState& v = V();
      if (rows) { int r = r2 + 1; v.curR = v.ancR = std::min(kMaxRows - 1, r); }
      else { int c = c2 + 1; v.curC = v.ancC = std::min(kMaxCols - 1, c); }
    }
    Changed();
    UpdateScroll();
    Refresh();
  }
  int StepRow(int r, int d) {
    int n = r + d;
    while (n >= 0 && n < kMaxRows && S().RowH(n) <= 0) n += d > 0 ? 1 : -1;
    return (n < 0 || n >= kMaxRows) ? r : n;
  }
  int StepCol(int c, int d) {
    int n = c + d;
    while (n >= 0 && n < kMaxCols && S().ColW(n) <= 0) n += d > 0 ? 1 : -1;
    return (n < 0 || n >= kMaxCols) ? c : n;
  }

  // ---------------------------------------------------------------- comments (notes)
  static std::wstring UserName() {
    wchar_t b[256];
    DWORD n = 256;
    if (GetUserNameW(b, &n)) return b;
    return L"QCOM-SmartDesk";
  }
  void EditComment() {
    if (editing) CommitEdit(0, 0);
    ViewState& v = V();
    uint64_t key = CellKey(v.curR, v.curC);
    auto it = S().comments.find(key);
    CellComment cm = it != S().comments.end() ? it->second : CellComment();
    if (cm.author.empty()) cm.author = UserName();
    enum { ID_TEXT = 101, ID_AUTHOR };
    Dlg d(it != S().comments.end() ? tr(L"Edit Comment", L"编辑批注") : tr(L"New Comment", L"新建批注"), 240, 140);
    d.Label(8, 8, 40, 10, tr(L"Author:", L"作者："));
    d.Edit(ID_AUTHOR, 50, 6, 182, 13, cm.author);
    d.Edit(ID_TEXT, 8, 24, 224, 90, L"", ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL);
    d.OkCancel();
    d.onInit = [&](HWND h) {
      std::wstring t;
      for (wchar_t ch : cm.text) { if (ch == L'\n') t += L"\r\n"; else t += ch; }
      Dlg::SetText(h, ID_TEXT, t);
      SetFocus(GetDlgItem(h, ID_TEXT));
      SendDlgItemMessageW(h, ID_TEXT, EM_SETSEL, t.size(), t.size());
    };
    d.onOk = [&](HWND h) {
      std::wstring t = Dlg::Text(h, ID_TEXT), o;
      for (wchar_t ch : t) if (ch != L'\r') o += ch;
      cm.text = o;
      cm.author = Trim(Dlg::Text(h, ID_AUTHOR));
      return true;
    };
    if (d.Run(hwnd) != IDOK) return;
    Snapshot();
    if (Trim(cm.text).empty()) S().comments.erase(key);
    else S().comments[key] = cm;
    Changed();
    Refresh();
  }
  void DeleteComments() {
    int r1, c1, r2, c2;
    SelRange(r1, c1, r2, c2);
    std::vector<uint64_t> del;
    for (auto& kv : S().comments) {
      int r = (int)(kv.first >> 20), c = (int)(kv.first & 0xFFFFF);
      if (r >= r1 && r <= r2 && c >= c1 && c <= c2) del.push_back(kv.first);
    }
    if (del.empty()) return;
    Snapshot();
    for (auto k : del) S().comments.erase(k);
    Changed();
    Refresh();
  }
  void ToggleComment(bool all) {
    auto& cm = S().comments;
    if (cm.empty()) return;
    Snapshot();
    if (all) {
      bool anyHidden = false;
      for (auto& kv : cm) if (!kv.second.visible) anyHidden = true;
      for (auto& kv : cm) kv.second.visible = anyHidden;
    } else {
      auto it = cm.find(CellKey(V().curR, V().curC));
      if (it == cm.end()) { undo.pop_back(); return; }
      it->second.visible = !it->second.visible;
    }
    Changed();
    Refresh();
  }
  void NextComment(int dir) {
    auto& cm = S().comments;
    if (cm.empty()) return;
    std::vector<std::pair<int, int>> keys;
    for (auto& kv : cm) keys.push_back({(int)(kv.first >> 20), (int)(kv.first & 0xFFFFF)});
    std::sort(keys.begin(), keys.end());
    std::pair<int, int> cur = {V().curR, V().curC};
    if (dir > 0) { for (auto& k : keys) if (k > cur) { Select(k.first, k.second, false); return; } Select(keys[0].first, keys[0].second, false); }
    else { for (size_t i = keys.size(); i-- > 0;) if (keys[i] < cur) { Select(keys[i].first, keys[i].second, false); return; } Select(keys.back().first, keys.back().second, false); }
  }

  // ---------------------------------------------------------------- styles / formats
  void ApplyGalleryStyle(int i) {
    if (i < 0 || i >= kGalleryCount) return;
    const GalleryStyle& g = kGallery[i];
    ForSelStyle([&](CellStyle& s) {
      if (i == 0) { s.b = s.i = s.u = s.strike = false; s.color = s.fill = -1; s.sizePt = 11; s.font.clear(); s.border = false; return; }
      s.fill = g.fill >= 0 ? (int)Rgb(g.fill) : -1;
      s.color = g.color >= 0 ? (int)Rgb(g.color) : -1;
      s.b = g.b;
      if (g.size) s.sizePt = g.size;
      if (g.border) s.border = true;
    });
  }
  void NumberFormatDialog() {
    if (editing) CommitEdit(0, 0);
    enum { ID_CAT = 101, ID_SAMPLE, ID_DEC, ID_SEP, ID_SYM, ID_NEG, ID_CODE, ID_LDEC, ID_LSYM, ID_LNEG };
    const wchar_t* cats[] = {tr(L"General", L"常规"), tr(L"Number", L"数值"), tr(L"Currency", L"货币"), tr(L"Accounting", L"会计专用"), tr(L"Date", L"日期"),
                             tr(L"Time", L"时间"), tr(L"Percentage", L"百分比"), tr(L"Fraction", L"分数"), tr(L"Scientific", L"科学记数"), tr(L"Text", L"文本"), tr(L"Custom", L"自定义")};
    static const wchar_t* dates[] = {L"yyyy-mm-dd", L"yyyy/m/d", L"m/d/yyyy", L"d-mmm-yy", L"mmmm d, yyyy", L"dddd, mmmm d, yyyy", L"yyyy\"年\"m\"月\"d\"日\"",
                                     L"yyyy\"年\"m\"月\"", L"m\"月\"d\"日\"", L"yyyy-mm-dd h:mm"};
    static const wchar_t* times[] = {L"h:mm", L"h:mm:ss", L"h:mm AM/PM", L"h:mm:ss AM/PM", L"[h]:mm:ss", L"mm:ss", L"yyyy-mm-dd h:mm:ss"};
    static const wchar_t* fracs[] = {L"# ?/?", L"# ??/??", L"# ???/???", L"# ?/2", L"# ?/4", L"# ?/8", L"# ??/16", L"# ?/10", L"# ??/100"};
    static const wchar_t* customs[] = {L"General", L"0", L"0.00", L"#,##0", L"#,##0.00", L"#,##0;[Red]-#,##0", L"0%", L"0.00%", L"0.00E+00", L"@", L"yyyy-mm-dd", L"h:mm:ss", L"$#,##0.00", L"\u00A5#,##0.00"};
    static const wchar_t* syms[] = {L"$", L"\u00A5", L"\u20AC", L"\u00A3", L""};
    std::wstring code = CurStyle().fmt;
    const Value* cv = S().ValueAt(V().curR, V().curC);
    Value sample = cv && cv->t == Value::Num ? *cv : Value::Number(-1234.5678);
    Dlg d(tr(L"Format Cells - Number", L"设置单元格格式 - 数字"), 330, 214);
    d.Label(8, 6, 90, 10, tr(L"Category:", L"分类："));
    d.List(ID_CAT, 8, 18, 90, 168);
    d.Label(104, 6, 100, 10, tr(L"Sample:", L"示例："));
    d.Label(104, 18, 218, 12, L"", ID_SAMPLE, SS_SUNKEN | SS_CENTERIMAGE);
    d.Label(104, 40, 74, 10, tr(L"Decimal places:", L"小数位数："), ID_LDEC);
    d.Edit(ID_DEC, 180, 38, 30, 13, L"2", ES_NUMBER);
    d.Check(ID_SEP, 104, 56, 200, 11, tr(L"Use 1000 Separator (,)", L"使用千位分隔符(,)"));
    d.Label(104, 74, 74, 10, tr(L"Symbol:", L"货币符号："), ID_LSYM);
    d.Combo(ID_SYM, 180, 72, 60, 80);
    d.Label(104, 92, 218, 10, L"", ID_LNEG);
    d.List(ID_NEG, 104, 104, 218, 62);
    d.Label(104, 174, 58, 10, tr(L"Format code:", L"格式代码："));
    d.Edit(ID_CODE, 164, 172, 158, 13, code);
    d.Button(IDOK, 216, 194, 50, 14, tr(L"OK", L"确定"), true);
    d.Button(IDCANCEL, 272, 194, 50, 14, tr(L"Cancel", L"取消"));
    bool busy = false;
    int cat = 10;
    auto list = [&](HWND h, const std::vector<std::wstring>& items, int sel) {
      SendDlgItemMessageW(h, ID_NEG, LB_RESETCONTENT, 0, 0);
      for (auto& s : items) SendDlgItemMessageW(h, ID_NEG, LB_ADDSTRING, 0, (LPARAM)s.c_str());
      SendDlgItemMessageW(h, ID_NEG, LB_SETCURSEL, std::max(0, sel), 0);
    };
    auto show = [&](HWND h, int id, bool on) { ShowWindow(GetDlgItem(h, id), on ? SW_SHOW : SW_HIDE); };
    auto setSample = [&](HWND h) {
      std::wstring c = Dlg::Text(h, ID_CODE);
      Value v = sample;
      if (cat == 4 || cat == 5) { if (!(cv && cv->t == Value::Num)) v = Value::Number(DateSerial(2026, 3, 14) + 0.5625); }
      if (cat == 9 || c == L"@") { Dlg::SetText(h, ID_SAMPLE, cv ? FormatValue(*cv, L"General") : L"abc"); return; }
      Dlg::SetText(h, ID_SAMPLE, FormatValue(v, c));
    };
    auto build = [&](HWND h) {
      if (busy) return;
      int dec = std::max(0, std::min(30, _wtoi(Dlg::Text(h, ID_DEC).c_str())));
      std::wstring z = dec ? L"." + std::wstring(dec, L'0') : L"";
      bool sep = Dlg::Checked(h, ID_SEP);
      int si = std::max(0, Dlg::ComboSel(h, ID_SYM));
      std::wstring sym = syms[std::min(4, si)];
      int ni = std::max(0, (int)SendDlgItemMessageW(h, ID_NEG, LB_GETCURSEL, 0, 0));
      std::wstring c;
      auto neg = [&](const std::wstring& base) {
        switch (ni) {
          case 1: return base + L";[Red]-" + base;
          case 2: return base + L"_);(" + base + L")";
          case 3: return base + L"_);[Red](" + base + L")";
        }
        return base;
      };
      switch (cat) {
        case 0: c = L"General"; break;
        case 1: c = neg((sep ? L"#,##0" : L"0") + z); break;
        case 2: c = neg(sym + L"#,##0" + z); break;
        case 3: c = L"_(" + sym + L"* #,##0" + z + L"_);_(" + sym + L"* (#,##0" + z + L");_(" + sym + L"* \"-\"" + (dec ? L"??" : L"") + L"_);_(@_)"; break;
        case 4: c = dates[std::min(ni, 9)]; break;
        case 5: c = times[std::min(ni, 6)]; break;
        case 6: c = L"0" + z + L"%"; break;
        case 7: c = fracs[std::min(ni, 8)]; break;
        case 8: c = L"0" + z + L"E+00"; break;
        case 9: c = L"@"; break;
        default: {
          wchar_t b[256] = {0};
          if (ni >= 0 && SendDlgItemMessageW(h, ID_NEG, LB_GETTEXTLEN, ni, 0) < 255) SendDlgItemMessageW(h, ID_NEG, LB_GETTEXT, ni, (LPARAM)b);
          c = b[0] ? std::wstring(b) : Dlg::Text(h, ID_CODE);
        }
      }
      busy = true;
      Dlg::SetText(h, ID_CODE, c);
      busy = false;
      setSample(h);
    };
    auto setCat = [&](HWND h, int c, bool rebuild) {
      cat = c;
      busy = true;
      bool num = c == 1 || c == 2 || c == 3 || c == 6 || c == 8;
      show(h, ID_LDEC, num); show(h, ID_DEC, num);
      show(h, ID_SEP, c == 1);
      show(h, ID_LSYM, c == 2 || c == 3); show(h, ID_SYM, c == 2 || c == 3);
      bool lst = c == 1 || c == 2 || c == 4 || c == 5 || c == 7 || c == 10;
      show(h, ID_LNEG, lst); show(h, ID_NEG, lst);
      Dlg::SetText(h, ID_LNEG, (c == 1 || c == 2) ? tr(L"Negative numbers:", L"负数：") : tr(L"Type:", L"类型："));
      if (c == 1 || c == 2) list(h, {L"-1,234.10", tr(L"-1,234.10 (red)", L"-1,234.10（红色）"), L"(1,234.10)", tr(L"(1,234.10) (red)", L"(1,234.10)（红色）")}, 0);
      else if (c == 4) { std::vector<std::wstring> v; for (auto x : dates) v.push_back(FormatValue(Value::Number(DateSerial(2026, 3, 14) + 0.5625), x)); list(h, v, 0); }
      else if (c == 5) { std::vector<std::wstring> v; for (auto x : times) v.push_back(FormatValue(Value::Number(DateSerial(2026, 3, 14) + 0.5625), x)); list(h, v, 0); }
      else if (c == 7) { std::vector<std::wstring> v(std::begin(fracs), std::end(fracs)); list(h, v, 0); }
      else if (c == 10) { std::vector<std::wstring> v(std::begin(customs), std::end(customs)); list(h, v, -1); }
      busy = false;
      if (rebuild && c != 10) build(h);
      setSample(h);
    };
    d.onInit = [&](HWND h) {
      for (auto c : cats) SendDlgItemMessageW(h, ID_CAT, LB_ADDSTRING, 0, (LPARAM)c);
      for (auto s : syms) Dlg::ComboAdd(h, ID_SYM, s[0] ? s : tr(L"None", L"无"));
      Dlg::SetComboSel(h, ID_SYM, IsChinese() ? 1 : 0);
      // initial category from the current code
      std::wstring l = Lower(code);
      int c = 10;
      bool hasDigits = code.find_first_of(L"0#?") != std::wstring::npos;
      bool dateLike = false;
      { bool inq = false; for (wchar_t ch : l) { if (ch == L'"') inq = !inq; else if (!inq && (ch == L'y' || ch == L'd' || ch == L'h' || ch == L's' || (ch == L'm' && !hasDigits))) dateLike = true; } }
      if (l == L"general") c = 0;
      else if (code == L"@") c = 9;
      else if (l.find(L"e+") != std::wstring::npos) c = 8;
      else if (dateLike) c = (l.find(L'y') != std::wstring::npos || l.find(L'd') != std::wstring::npos) ? 4 : 5;
      else if (code.find(L'%') != std::wstring::npos) c = 6;
      else if (code.find(L'/') != std::wstring::npos) c = 7;
      else if (code.find(L'*') != std::wstring::npos) c = 3;
      else if (code.find_first_of(L"$\u00A5\u20AC\u00A3") != std::wstring::npos) c = 2;
      else if (hasDigits) c = 1;
      size_t dot = code.find(L'.');
      int dec = 0;
      if (dot != std::wstring::npos) for (size_t i = dot + 1; i < code.size() && code[i] == L'0'; i++) dec++;
      Dlg::SetText(h, ID_DEC, std::to_wstring(c == 0 ? 2 : dec));
      Dlg::SetCheck(h, ID_SEP, code.find(L',') != std::wstring::npos);
      SendDlgItemMessageW(h, ID_CAT, LB_SETCURSEL, c, 0);
      setCat(h, c, false);
      Dlg::SetText(h, ID_CODE, code);
      setSample(h);
    };
    d.onCommand = [&](HWND h, int id, int code2) {
      if (id == ID_CAT && code2 == LBN_SELCHANGE) { setCat(h, (int)SendDlgItemMessageW(h, ID_CAT, LB_GETCURSEL, 0, 0), true); return true; }
      if (id == ID_NEG && code2 == LBN_SELCHANGE) { build(h); return true; }
      if ((id == ID_DEC && code2 == EN_CHANGE) || (id == ID_SEP && code2 == BN_CLICKED) || (id == ID_SYM && code2 == CBN_SELCHANGE)) { build(h); return true; }
      if (id == ID_CODE && code2 == EN_CHANGE && !busy) { setSample(h); return true; }
      return false;
    };
    d.onOk = [&](HWND h) { code = Dlg::Text(h, ID_CODE); return !code.empty(); };
    if (d.Run(hwnd) == IDOK) SetFormat(code);
  }
  void SetTabColor(int c) {
    Snapshot();
    S().tabColor = c;
    Changed();
    InvalidateRect(tabs, nullptr, FALSE);
  }
  HMENU TabColorMenu() {
    HMENU m = CreatePopupMenu();
    const wchar_t* names[] = {tr(L"Dark Red", L"深红"), tr(L"Red", L"红色"), tr(L"Orange", L"橙色"), tr(L"Yellow", L"黄色"), tr(L"Light Green", L"浅绿"),
                              tr(L"Green", L"绿色"), tr(L"Light Blue", L"浅蓝"), tr(L"Blue", L"蓝色"), tr(L"Dark Blue", L"深蓝"), tr(L"Purple", L"紫色"), tr(L"Gray", L"灰色"), tr(L"Black", L"黑色")};
    for (int i = 0; i < 12; i++) AppendMenuStr(m, S_TABCOLOR_BASE + i, names[i], S().tabColor == (int)Rgb(kTabColors[i]) ? MF_STRING | MF_CHECKED : MF_STRING);
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuStr(m, S_TAB_COLOR_PICK, tr(L"More Colors...", L"其他颜色..."));
    AppendMenuStr(m, S_TAB_COLOR_NONE, tr(L"No Color", L"无颜色"));
    return m;
  }

  // ---------------------------------------------------------------- page setup
  void PageSetupDialog() {
    PrintSetup ps = S().print;
    enum { ID_AUTO = 101, ID_PORT, ID_LAND, ID_ADJ, ID_SCALE, ID_FIT, ID_FW, ID_FH, ID_PAPER, ID_TITLES, ID_GRID, ID_HEAD, ID_CENTER };
    Dlg d(tr(L"Page Setup", L"页面设置"), 270, 196);
    d.Group(6, 4, 258, 30, tr(L"Orientation", L"方向"));
    d.Radio(ID_AUTO, 14, 16, 70, 11, tr(L"Automatic", L"自动"), true);
    d.Radio(ID_PORT, 90, 16, 70, 11, tr(L"Portrait", L"纵向"));
    d.Radio(ID_LAND, 166, 16, 80, 11, tr(L"Landscape", L"横向"));
    d.Group(6, 38, 258, 48, tr(L"Scaling", L"缩放"));
    d.Radio(ID_ADJ, 14, 50, 60, 11, tr(L"Adjust to:", L"缩放比例："), true);
    d.Edit(ID_SCALE, 80, 48, 30, 13, L"", ES_NUMBER);
    d.Label(114, 50, 80, 10, tr(L"% normal size", L"% 正常尺寸"));
    d.Radio(ID_FIT, 14, 68, 60, 11, tr(L"Fit to:", L"调整为："));
    d.Edit(ID_FW, 80, 66, 24, 13, L"", ES_NUMBER);
    d.Label(108, 68, 60, 10, tr(L"page(s) wide by", L"页宽 ×"));
    d.Edit(ID_FH, 170, 66, 24, 13, L"", ES_NUMBER);
    d.Label(198, 68, 60, 10, tr(L"tall (blank = auto)", L"页高（空 = 自动）"));
    d.Label(8, 94, 60, 10, tr(L"Paper size:", L"纸张大小："));
    d.Combo(ID_PAPER, 80, 92, 100, 80);
    d.Label(8, 112, 72, 10, tr(L"Rows to repeat:", L"顶端标题行："));
    d.Edit(ID_TITLES, 80, 110, 100, 13);
    d.Label(186, 112, 80, 10, tr(L"(e.g. $1:$1)", L"（例如 $1:$1）"));
    d.Check(ID_GRID, 8, 132, 120, 11, tr(L"Print gridlines", L"打印网格线"));
    d.Check(ID_HEAD, 134, 132, 130, 11, tr(L"Print row and column headings", L"打印行号列标"));
    d.Check(ID_CENTER, 8, 148, 160, 11, tr(L"Center on page horizontally", L"水平居中"));
    d.OkCancel();
    static const int papers[] = {9, 1, 8, 5};
    d.onInit = [&](HWND h) {
      Dlg::SetCheck(h, ps.orientation == 1 ? ID_PORT : ps.orientation == 2 ? ID_LAND : ID_AUTO, true);
      Dlg::SetCheck(h, ps.fitToPage ? ID_FIT : ID_ADJ, true);
      Dlg::SetText(h, ID_SCALE, std::to_wstring(ps.scale));
      Dlg::SetText(h, ID_FW, ps.fitToPage && ps.fitW ? std::to_wstring(ps.fitW) : ps.fitToPage ? L"" : L"1");
      Dlg::SetText(h, ID_FH, ps.fitToPage && ps.fitH ? std::to_wstring(ps.fitH) : L"");
      for (auto p : {L"A4", L"Letter", L"A3", L"Legal"}) Dlg::ComboAdd(h, ID_PAPER, p);
      int pi = 0;
      for (int i = 0; i < 4; i++) if (papers[i] == ps.paper) pi = i;
      Dlg::SetComboSel(h, ID_PAPER, pi);
      if (ps.repeatR1 >= 0) Dlg::SetText(h, ID_TITLES, Fmt(L"$%d:$%d", ps.repeatR1 + 1, ps.repeatR2 + 1));
      Dlg::SetCheck(h, ID_GRID, ps.gridLines);
      Dlg::SetCheck(h, ID_HEAD, ps.headings);
      Dlg::SetCheck(h, ID_CENTER, ps.centerH);
    };
    d.onOk = [&](HWND h) {
      ps.orientation = Dlg::Checked(h, ID_PORT) ? 1 : Dlg::Checked(h, ID_LAND) ? 2 : 0;
      ps.fitToPage = Dlg::Checked(h, ID_FIT);
      ps.scale = std::max(10, std::min(400, _wtoi(Dlg::Text(h, ID_SCALE).c_str())));
      ps.fitW = std::max(0, _wtoi(Dlg::Text(h, ID_FW).c_str()));
      ps.fitH = std::max(0, _wtoi(Dlg::Text(h, ID_FH).c_str()));
      if (ps.fitToPage && !ps.fitW && !ps.fitH) ps.fitW = 1;
      ps.paper = papers[std::max(0, std::min(3, Dlg::ComboSel(h, ID_PAPER)))];
      std::wstring t = Trim(Dlg::Text(h, ID_TITLES));
      if (t.empty()) ps.repeatR1 = ps.repeatR2 = -1;
      else if (!ParsePrintTitles(t, ps)) { ErrorBox(h, tr(L"Rows to repeat must look like $1:$2.", L"标题行格式应为 $1:$2。")); return false; }
      ps.gridLines = Dlg::Checked(h, ID_GRID);
      ps.headings = Dlg::Checked(h, ID_HEAD);
      ps.centerH = Dlg::Checked(h, ID_CENTER);
      return true;
    };
    if (d.Run(hwnd) != IDOK) return;
    Snapshot();
    S().print = ps;
    Changed();
  }
  static bool ParsePrintTitles(const std::wstring& t, PrintSetup& ps) {
    std::wstring u = t;
    size_t bang = u.rfind(L'!');
    if (bang != std::wstring::npos) u = u.substr(bang + 1);
    std::vector<RangeRef> rs;
    if (!ParseSqref(u, rs)) {
      int n = _wtoi(u.c_str());
      if (n <= 0) return false;
      ps.repeatR1 = ps.repeatR2 = n - 1;
      return true;
    }
    ps.repeatR1 = rs[0].r1;
    ps.repeatR2 = std::min(rs[0].r2, rs[0].r1 + 50);
    return true;
  }
  void SetPrint(const std::function<void(PrintSetup&)>& fn) { Snapshot(); fn(S().print); Changed(); UpdateUi(); }

  // ---------------------------------------------------------------- find & replace
  bool CellMatches(int sh, int r, int c, const Cell& cell, const std::wstring& needle) {
    std::wstring hay = findInFormulas ? cell.input : wb.DisplayText(sh, r, c);
    if (!findCase) { hay = Lower(hay); }
    std::wstring n = findCase ? needle : Lower(needle);
    if (findWhole) return hay == n;
    return !n.empty() && hay.find(n) != std::wstring::npos;
  }
  // Next matching cell after the active one (row-major, wrapping, optionally across sheets).
  bool FindNextMatch(bool fromCurrent) {
    if (findText.empty()) return false;
    int ns = (int)wb.sheets.size();
    for (int k = 0; k <= (findAllSheets ? ns : 0); k++) {
      int sh = (wb.active + k) % ns;
      std::vector<std::pair<int, int>> hits;
      for (auto& kv : wb.sheets[sh].cells)
        if (!kv.second.input.empty() && CellMatches(sh, (int)(kv.first >> 20), (int)(kv.first & 0xFFFFF), kv.second, findText)) hits.push_back({(int)(kv.first >> 20), (int)(kv.first & 0xFFFFF)});
      if (hits.empty()) continue;
      std::sort(hits.begin(), hits.end());
      std::pair<int, int> cur = {V().curR, V().curC};
      std::pair<int, int> target = hits[0];
      if (k == 0) {
        bool found = false;
        for (auto& h : hits) if (fromCurrent ? h >= cur : h > cur) { target = h; found = true; break; }
        if (!found && findAllSheets && ns > 1) continue;
      }
      if (sh != wb.active) SwitchSheet(sh);
      if (S().hidRows.count(target.first)) S().hidRows.erase(target.first);
      Select(target.first, target.second, false);
      return true;
    }
    return false;
  }
  static std::wstring ReplaceAllIn(const std::wstring& s, const std::wstring& find, const std::wstring& rep, bool matchCase) {
    if (find.empty()) return s;
    std::wstring out, ls = matchCase ? s : Lower(s), lf = matchCase ? find : Lower(find);
    size_t i = 0;
    for (size_t k = ls.find(lf); k != std::wstring::npos; k = ls.find(lf, i)) { out += s.substr(i, k - i) + rep; i = k + find.size(); }
    return out + s.substr(i);
  }
  bool ReplaceCell(int sh, int r, int c) {
    Cell* cell = wb.sheets[sh].Get(r, c);
    if (!cell || !CellMatches(sh, r, c, *cell, findText)) return false;
    std::wstring n = findWhole ? replaceText : ReplaceAllIn(findInFormulas ? cell->input : wb.DisplayText(sh, r, c), findText, replaceText, findCase);
    if (!findInFormulas && cell->IsFormula()) return false;  // values of formulas cannot be replaced
    wb.SetInput(sh, r, c, n);
    return true;
  }
  void FindReplaceDialog(bool replace) {
    if (editing) CommitEdit(0, 0);
    if (findDlg && IsWindow(findDlg)) { SetForegroundWindow(findDlg); SetFocus(GetDlgItem(findDlg, replace ? 102 : 101)); return; }
    enum { ID_FIND = 101, ID_REP, ID_CASE, ID_WHOLE, ID_WITHIN, ID_LOOK, ID_NEXT = 110, ID_REPONE, ID_REPALL, ID_STATUS };
    findDlgObj.reset(new Dlg(tr(L"Find and Replace", L"查找和替换"), 290, 116));
    Dlg& d = *findDlgObj;
    d.Label(8, 9, 56, 10, tr(L"Find what:", L"查找内容："));
    d.Edit(ID_FIND, 66, 7, 154, 13, findText);
    d.Label(8, 27, 56, 10, tr(L"Replace with:", L"替换为："));
    d.Edit(ID_REP, 66, 25, 154, 13, replaceText);
    d.Check(ID_CASE, 8, 46, 100, 11, tr(L"Match case", L"区分大小写"));
    d.Check(ID_WHOLE, 8, 60, 140, 11, tr(L"Match entire cell contents", L"单元格匹配"));
    d.Label(150, 47, 40, 10, tr(L"Within:", L"范围："));
    d.Combo(ID_WITHIN, 190, 45, 70, 60);
    d.Label(150, 63, 40, 10, tr(L"Look in:", L"查找范围："));
    d.Combo(ID_LOOK, 190, 61, 70, 60);
    d.Button(ID_NEXT, 226, 6, 58, 14, tr(L"Find Next", L"查找下一个"), true);
    d.Button(ID_REPONE, 226, 24, 58, 14, tr(L"Replace", L"替换"));
    d.Button(ID_REPALL, 160, 96, 60, 14, tr(L"Replace All", L"全部替换"));
    d.Button(IDCANCEL, 226, 96, 58, 14, tr(L"Close", L"关闭"));
    d.Label(8, 82, 276, 10, L"", ID_STATUS);
    auto read = [this](HWND h) {
      findText = Dlg::Text(h, ID_FIND);
      replaceText = Dlg::Text(h, ID_REP);
      findCase = Dlg::Checked(h, ID_CASE);
      findWhole = Dlg::Checked(h, ID_WHOLE);
      findAllSheets = Dlg::ComboSel(h, ID_WITHIN) == 1;
      findInFormulas = Dlg::ComboSel(h, ID_LOOK) != 1;
    };
    d.onInit = [this, replace](HWND h) {
      Dlg::ComboAdd(h, ID_WITHIN, tr(L"Sheet", L"工作表"));
      Dlg::ComboAdd(h, ID_WITHIN, tr(L"Workbook", L"工作簿"));
      Dlg::SetComboSel(h, ID_WITHIN, findAllSheets ? 1 : 0);
      Dlg::ComboAdd(h, ID_LOOK, tr(L"Formulas", L"公式"));
      Dlg::ComboAdd(h, ID_LOOK, tr(L"Values", L"值"));
      Dlg::SetComboSel(h, ID_LOOK, findInFormulas ? 0 : 1);
      Dlg::SetCheck(h, ID_CASE, findCase);
      Dlg::SetCheck(h, ID_WHOLE, findWhole);
      SetFocus(GetDlgItem(h, replace ? ID_REP : ID_FIND));
      SendDlgItemMessageW(h, ID_FIND, EM_SETSEL, 0, -1);
    };
    d.onCommand = [this, read](HWND h, int id, int code) {
      if (code != BN_CLICKED) return false;
      if (id == ID_NEXT || id == IDOK) {
        read(h);
        bool ok = FindNextMatch(false);
        Dlg::SetText(h, ID_STATUS, ok ? L"" : Fmt(tr(L"\"%s\" was not found.", L"未找到“%s”。"), findText.c_str()));
        return true;
      }
      if (id == ID_REPONE) {
        read(h);
        ViewState& v = V();
        Cell* c = S().Get(v.curR, v.curC);
        if (c && CellMatches(wb.active, v.curR, v.curC, *c, findText)) {
          Snapshot();
          ReplaceCell(wb.active, v.curR, v.curC);
          wb.Recalc();
          Changed();
        }
        bool ok = FindNextMatch(false);
        Dlg::SetText(h, ID_STATUS, ok ? L"" : tr(L"No more matches.", L"没有更多匹配项。"));
        Refresh();
        return true;
      }
      if (id == ID_REPALL) {
        read(h);
        if (findText.empty()) return true;
        Snapshot();
        int n = 0;
        for (int sh = 0; sh < (int)wb.sheets.size(); sh++) {
          if (!findAllSheets && sh != wb.active) continue;
          std::vector<std::pair<int, int>> keys;
          for (auto& kv : wb.sheets[sh].cells) keys.push_back({(int)(kv.first >> 20), (int)(kv.first & 0xFFFFF)});
          for (auto& k : keys) if (ReplaceCell(sh, k.first, k.second)) n++;
        }
        if (n) { wb.Recalc(); Changed(); } else undo.pop_back();
        Dlg::SetText(h, ID_STATUS, Fmt(tr(L"%d replacement(s) made.", L"已完成 %d 处替换。"), n));
        Refresh();
        return true;
      }
      return false;
    };
    d.onDestroy = [this](HWND) { findDlg = nullptr; };
    findDlg = d.Modeless(hwnd);
  }

  // Alt+Down: AutoFilter drop-down of the header cell, or the validation list
  void AltDown() {
    ViewState& v = V();
    const AutoFilter& af = S().filter;
    if (af.on && v.curR == af.ref.r1 && v.curC >= af.ref.c1 && v.curC <= af.ref.c2) {
      RECT cr = CellRect(v.curR, v.curC);
      for (auto& fb : filterBtns) if (fb.second == v.curC) { FilterMenu(v.curC, fb.first); return; }
      FilterMenu(v.curC, cr);
      return;
    }
    DvPick();
  }

  void Command(int id, int code, HWND ctl);
  void BuildRibbon();
  void Layout();
  bool Create(bool show);
  void GridMouse(UINT m, WPARAM wp, int x, int y);
  bool GridKey(WPARAM vk);
  static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
  static LRESULT CALLBACK GridProc(HWND, UINT, WPARAM, LPARAM);
  static LRESULT CALLBACK TabsProc(HWND, UINT, WPARAM, LPARAM);
  static LRESULT CALLBACK EditSub(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
};

// ---------------------------------------------------------------- printing
SheetPages::SheetPages(SheetWnd* ww, int s) : w(ww), sheet(s) {
  Sheet& sh = w->wb.sheets[s];
  const PrintSetup& ps = sh.print;
  int maxR, maxC;
  sh.UsedRange(maxR, maxC);
  for (auto& ch : sh.charts) {  // charts extend the printed area
    long long cx, cy;
    sh.ChartRect(ch, cx, cy);
    Chart e;
    sh.SetChartPos(e, cx + ch.w, cy + ch.h);
    maxR = std::max(maxR, e.row);
    maxC = std::max(maxC, e.col);
  }
  if (maxR < 0) { maxR = 0; maxC = 0; }
  double totalW = 0, totalH = 0;
  for (int c = 0; c <= maxC; c++) totalW += sh.ColW(c);
  for (int r = 0; r <= maxR; r++) totalH += sh.RowH(r);
  SIZE paper = {11906, 16838};  // A4 portrait, twips
  if (ps.paper == 1) paper = {12240, 15840};
  else if (ps.paper == 8) paper = {16838, 23811};
  else if (ps.paper == 5) paper = {12240, 20160};
  // margins 0.7in left/right, 0.75in top/bottom; 1 px = 15 twips
  bool land;
  if (ps.orientation == 1) land = false;
  else if (ps.orientation == 2) land = true;
  else {
    double availPortrait = (paper.cx - 2016) / 15.0;
    land = !ps.fitToPage && totalW > availPortrait && totalW <= (paper.cy - 2016) / 15.0 * 1.6;
  }
  pageTw = land ? SIZE{paper.cy, paper.cx} : paper;
  double availW = (pageTw.cx - 2016) / 15.0, availH = (pageTw.cy - 2160) / 15.0;
  double hdrW = ps.headings ? 34 : 0, hdrH = ps.headings ? 18 : 0;
  availW -= hdrW;
  availH -= hdrH;
  bool titles = ps.repeatR1 >= 0 && ps.repeatR2 >= ps.repeatR1;
  double tH = 0;
  if (titles) for (int r = ps.repeatR1; r <= ps.repeatR2; r++) tH += sh.RowH(r);
  if (ps.fitToPage) {
    double kw = ps.fitW > 0 && totalW > 0 ? availW * ps.fitW / totalW : 1e9;
    double kh = ps.fitH > 0 && totalH > 0 ? availH * ps.fitH / totalH : 1e9;
    k = std::max(0.1, std::min(1.0, std::min(kw, kh)));
  } else k = std::max(10, std::min(400, ps.scale)) / 100.0;
  double aW = availW / k, aH = availH / k;
  std::vector<std::pair<int, int>> colGroups;
  std::vector<std::pair<std::pair<int, int>, bool>> rowGroups;
  int start = 0;
  double acc = 0;
  for (int c = 0; c <= maxC; c++) {
    int cw = sh.ColW(c);
    if (acc + cw > aW + 0.01 && c > start) { colGroups.push_back({start, c - 1}); start = c; acc = 0; }
    acc += cw;
  }
  colGroups.push_back({start, maxC});
  start = 0;
  acc = 0;
  auto budget = [&](int st) { return (titles && st > ps.repeatR2) ? std::max(20.0, aH - tH) : aH; };
  for (int r = 0; r <= maxR; r++) {
    int rh = sh.RowH(r);
    if (acc + rh > budget(start) + 0.01 && r > start) { rowGroups.push_back({{start, r - 1}, titles && start > ps.repeatR2}); start = r; acc = 0; }
    acc += rh;
  }
  rowGroups.push_back({{start, maxR}, titles && start > ps.repeatR2});
  for (auto& cg : colGroups)
    for (auto& rg : rowGroups) pages.push_back({rg.first.first, rg.first.second, cg.first, cg.second, rg.second});
}
void SheetPages::RenderPage(HDC hdc, int page, const RECT& rc) {
  if (page < 0 || page >= (int)pages.size()) return;
  Pg& p = pages[page];
  Sheet& sh = w->wb.sheets[sheet];
  const PrintSetup& ps = sh.print;
  double unit = (rc.right - rc.left) / (pageTw.cx / 15.0);  // device px per sheet px at 100%
  double scale = unit * k;
  double hdrW = ps.headings ? 34 * unit : 0, hdrH = ps.headings ? 18 * unit : 0;
  int x0 = rc.left + (int)(1008 / 15.0 * unit + hdrW), y0 = rc.top + (int)(1080 / 15.0 * unit + hdrH);
  if (ps.centerH) {
    double cw = 0;
    for (int c = p.c1; c <= p.c2; c++) cw += (int)(sh.ColW(c) * scale + 0.5);
    x0 = rc.left + (int)std::max(hdrW, ((rc.right - rc.left) - cw + hdrW) / 2);
  }
  std::vector<int> rows, ys, cols, xs;
  double y = y0;
  if (p.titles)
    for (int r = ps.repeatR1; r <= ps.repeatR2; r++) { rows.push_back(r); ys.push_back((int)y); y += (int)(sh.RowH(r) * scale + 0.5); }
  int yBody = (int)y;
  for (int r = p.r1; r <= p.r2; r++) { rows.push_back(r); ys.push_back((int)y); y += (int)(sh.RowH(r) * scale + 0.5); }
  double x = x0;
  for (int c = p.c1; c <= p.c2; c++) { cols.push_back(c); xs.push_back((int)x); x += (int)(sh.ColW(c) * scale + 0.5); }
  std::map<std::wstring, HFONT> saved;
  saved.swap(w->fonts);
  w->printing = true;
  w->DrawCells(hdc, sheet, rows, ys, cols, xs, scale, ps.gridLines, nullptr);
  w->printing = false;
  w->ClearFonts();
  w->fonts.swap(saved);
  if (ps.headings) {  // row numbers and column letters
    HFONT hf = CreateFontW(-(int)(8 * unit * 96 / 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, L"Segoe UI");
    HGDIOBJ of = SelectObject(hdc, hf);
    HPEN hp = CreatePen(PS_SOLID, 1, RGB(160, 160, 160));
    HGDIOBJ op = SelectObject(hdc, hp);
    SetTextColor(hdc, RGB(60, 60, 60));
    SetBkMode(hdc, TRANSPARENT);
    for (size_t i = 0; i < cols.size(); i++) {
      int cw = (int)(sh.ColW(cols[i]) * scale + 0.5);
      if (cw <= 0) continue;
      RECT hr = {xs[i], y0 - (int)hdrH, xs[i] + cw, y0};
      DrawTextW(hdc, ColName(cols[i]).c_str(), -1, &hr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      MoveToEx(hdc, hr.left, hr.top, nullptr); LineTo(hdc, hr.right, hr.top); LineTo(hdc, hr.right, hr.bottom);
    }
    for (size_t i = 0; i < rows.size(); i++) {
      int rh = (int)(sh.RowH(rows[i]) * scale + 0.5);
      if (rh <= 0) continue;
      RECT hr = {x0 - (int)hdrW, ys[i], x0, ys[i] + rh};
      DrawTextW(hdc, std::to_wstring(rows[i] + 1).c_str(), -1, &hr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      MoveToEx(hdc, hr.left, hr.top, nullptr); LineTo(hdc, hr.left, hr.bottom); LineTo(hdc, hr.right, hr.bottom);
    }
    SelectObject(hdc, op);
    SelectObject(hdc, of);
    DeleteObject(hp);
    DeleteObject(hf);
  }
  // charts that intersect this page
  if (!sh.charts.empty()) {
    long long ox = sh.ColPos(p.c1), oy = sh.RowPos(p.r1);
    RECT clip = {x0, yBody, (int)x, (int)y};
    for (auto& ch : sh.charts) {
      long long cx, cy;
      sh.ChartRect(ch, cx, cy);
      RECT cr = {x0 + (int)((cx - ox) * scale), yBody + (int)((cy - oy) * scale), 0, 0};
      cr.right = cr.left + (int)(ch.w * scale);
      cr.bottom = cr.top + (int)(ch.h * scale);
      RECT tmp;
      if (!IntersectRect(&tmp, &cr, &clip)) continue;
      DrawChart(hdc, w->wb, sheet, ch, cr, scale, &clip);
    }
  }
  // page number footer
  HFONT f = CreateFontW(-(int)(9 * scale * 96 / 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, L"Segoe UI");
  HGDIOBJ of = SelectObject(hdc, f);
  SetTextColor(hdc, RGB(100, 100, 100));
  RECT fr = {rc.left, rc.bottom - (int)(50 * scale), rc.right, rc.bottom - (int)(20 * scale)};
  std::wstring t = Fmt(L"%s  -  %d / %d", sh.name.c_str(), page + 1, (int)pages.size());
  DrawTextW(hdc, t.c_str(), -1, &fr, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
  SelectObject(hdc, of);
  DeleteObject(f);
}

// ---------------------------------------------------------------- commands
void SheetWnd::Command(int id, int code, HWND ctl) {
  if (ctl && (ctl == fontCombo || ctl == sizeCombo)) {
    if ((code == CBN_SELENDOK || code == CBN_KILLFOCUS) && !updatingUi) {
      wchar_t buf[LF_FACESIZE] = {0};
      int sel = (int)SendMessageW(ctl, CB_GETCURSEL, 0, 0);
      if (code == CBN_SELENDOK && sel >= 0) SendMessageW(ctl, CB_GETLBTEXT, sel, (LPARAM)buf);
      else GetWindowTextW(ctl, buf, LF_FACESIZE);
      if (!buf[0]) return;
      if (ctl == fontCombo) {
        std::wstring f = buf;
        if (f == (CurStyle().font.empty() ? wb.defFont : CurStyle().font)) return;
        ForSelStyle([&](CellStyle& s) { s.font = f == wb.defFont ? L"" : f; });
      } else {
        int pt = _wtoi(buf);
        if (pt < 1 || pt > 409 || pt == CurStyle().sizePt) return;
        ForSelStyle([&](CellStyle& s) { s.sizePt = pt; });
      }
      if (code == CBN_SELENDOK) SetFocus(grid);
    }
    return;
  }
  if (ctl && ctl == fmtCombo) {
    if (code == CBN_SELENDOK && !updatingUi) {
      const wchar_t* fm[] = {L"General", L"0.00", L"#,##0.00", L"$#,##0.00", L"\u00A5#,##0.00", L"0.00%", L"yyyy-mm-dd", L"yyyy\"年\"m\"月\"d\"日\"", L"h:mm:ss", L"@"};
      int sel = (int)SendMessageW(fmtCombo, CB_GETCURSEL, 0, 0);
      if (sel >= 0 && sel < 10) SetFormat(fm[sel]);
      SetFocus(grid);
    }
    return;
  }
  if (ctl && ctl == fxEdit) {
    if (code == EN_SETFOCUS && !editing) {
      editing = true;
      editInFx = true;
      editFromTyping = false;
    } else if (code == EN_CHANGE && editing && editInFx) {
      // nothing: committed on Enter
    }
    return;
  }
  if (ctl && ctl == editor) {
    if (code == EN_CHANGE && editing && !editInFx) {
      int n = GetWindowTextLengthW(editor);
      std::wstring t(n + 1, 0);
      GetWindowTextW(editor, &t[0], n + 1);
      t.resize(n);
      SetWindowTextW(fxEdit, t.c_str());
    }
    return;
  }
  if (ctl && ctl == nameBox) return;
  switch (id) {
    case CMD_NEW_DOC: OpenWriter(L""); break;
    case CMD_NEW_SHEET: OpenSheet(L""); break;
    case CMD_NEW_SLIDES: OpenSlides(L""); break;
    case CMD_OPEN: OpenDialogAndRoute(hwnd); break;
    case CMD_HOME: ShowHome(); break;
    case CMD_SAVE: Save(false); break;
    case CMD_SAVEAS: Save(true); break;
    case CMD_EXPORT_PDF: {
      std::wstring init = path.empty() ? std::wstring(tr(L"Book1", L"工作簿1")) + L".pdf" : ReplaceExt(FileName(path), L"pdf");
      std::wstring p = SaveFileDlg(hwnd, L"PDF (*.pdf)|*.pdf|", L"pdf", init);
      if (!p.empty() && ExportPdfTo(p) && MessageBoxW(hwnd, tr(L"PDF exported. Open it now?", L"PDF 已导出，现在打开吗？"), L"QCOM-SmartDesk", MB_YESNO | MB_ICONINFORMATION) == IDYES) OpenPdf(p);
      break;
    }
    case CMD_PREVIEW: {
      wchar_t tmp[MAX_PATH];
      GetTempPathW(MAX_PATH, tmp);
      std::wstring p = std::wstring(tmp) + L"QCOM-SmartDesk_Preview_" + Fmt(L"%u", GetTickCount()) + L".pdf";
      if (ExportPdfTo(p)) OpenPdf(p);
      break;
    }
    case CMD_PRINT: { SheetPages pg(this, wb.active); PrintDocument(hwnd, pg, path.empty() ? L"Book" : FileName(path)); break; }
    case CMD_CLOSE: case CMD_EXIT: PostMessageW(hwnd, WM_CLOSE, 0, 0); break;
    case CMD_ABOUT: case CMD_LICENSE: HandleCommonHelp(hwnd, id); break;
    case CMD_PROPS: InfoBox(hwnd, Fmt(tr(L"Sheets: %d\nStyles: %d", L"工作表数：%d\n样式数：%d"), (int)wb.sheets.size(), (int)wb.styles.size())); break;
    case CMD_UNDO:
      if (editing) { SendMessageW(editInFx ? fxEdit : editor, EM_UNDO, 0, 0); break; }
      if (!undo.empty()) { redo.push_back(wb); wb = undo.back(); undo.pop_back(); views.resize(wb.sheets.size()); wb.active = std::min<int>(wb.active, (int)wb.sheets.size() - 1); selChart = -1; wb.cfSheet = -1; Changed(); InvalidateRect(grid, nullptr, FALSE); InvalidateRect(tabs, nullptr, FALSE); SyncFormulaBar(); UpdateUi(); }
      break;
    case CMD_REDO:
      if (!redo.empty()) { undo.push_back(wb); wb = redo.back(); redo.pop_back(); views.resize(wb.sheets.size()); wb.active = std::min<int>(wb.active, (int)wb.sheets.size() - 1); selChart = -1; wb.cfSheet = -1; Changed(); InvalidateRect(grid, nullptr, FALSE); InvalidateRect(tabs, nullptr, FALSE); SyncFormulaBar(); UpdateUi(); }
      break;
    case CMD_CUT: if (editing) SendMessageW(GetFocus(), WM_CUT, 0, 0); else Copy(true); break;
    case CMD_COPY: if (editing) SendMessageW(GetFocus(), WM_COPY, 0, 0); else Copy(false); break;
    case CMD_PASTE: if (editing) SendMessageW(GetFocus(), WM_PASTE, 0, 0); else Paste(false); break;
    case S_PASTE_VALUES: Paste(true); break;
    case CMD_SELALL: if (editing) SendMessageW(GetFocus(), EM_SETSEL, 0, -1); else { V().ancR = 0; V().ancC = 0; V().curR = kMaxRows - 1; V().curC = kMaxCols - 1; InvalidateRect(grid, nullptr, FALSE); UpdateStatus(); } break;
    case CMD_DELETE: case S_CLEAR: ClearRange(true, false); break;
    case S_CLEAR_FMT: ClearRange(false, true); break;
    case CMD_FIND: FindReplaceDialog(false); break;
    case S_FINDNEXT:
      if (findText.empty()) FindReplaceDialog(false);
      else if (!FindNextMatch(false)) InfoBox(hwnd, Fmt(tr(L"\"%s\" was not found.", L"未找到“%s”。"), findText.c_str()));
      break;
    case S_GOTO: {
      bool ok;
      std::wstring t = InputBox(hwnd, tr(L"Go To", L"定位"), tr(L"Reference (e.g. B12):", L"引用位置（例如 B12）："), L"", &ok);
      int r, c;
      if (ok && ParseCellRef(t, r, c)) Select(r, c, false);
      break;
    }
    case CMD_ZOOMIN: ZoomTo(zoom + 10); break;
    case CMD_ZOOMOUT: ZoomTo(zoom - 10); break;
    case CMD_ZOOM100: ZoomTo(100); break;
    case S_BOLD: { bool on = !CurStyle().b; ForSelStyle([&](CellStyle& s) { s.b = on; }); break; }
    case S_ITALIC: { bool on = !CurStyle().i; ForSelStyle([&](CellStyle& s) { s.i = on; }); break; }
    case S_UNDER: { bool on = !CurStyle().u; ForSelStyle([&](CellStyle& s) { s.u = on; }); break; }
    case S_STRIKE: { bool on = !CurStyle().strike; ForSelStyle([&](CellStyle& s) { s.strike = on; }); break; }
    case S_COLOR: ForSelStyle([&](CellStyle& s) { s.color = (int)fontColor; }); break;
    case S_FILL: ForSelStyle([&](CellStyle& s) { s.fill = (int)fillColor; }); break;
    case S_COLOR_PICK: if (PickColor(hwnd, fontColor)) { rb.SetColorBar(S_COLOR, fontColor); Command(S_COLOR, 0, nullptr); } break;
    case S_FILL_PICK: if (PickColor(hwnd, fillColor)) { rb.SetColorBar(S_FILL, fillColor); Command(S_FILL, 0, nullptr); } break;
    case S_FILL_PICK + 100: ForSelStyle([&](CellStyle& s) { s.fill = -1; }); break;
    case S_ALEFT: { int a = CurStyle().align == 1 ? 0 : 1; ForSelStyle([&](CellStyle& s) { s.align = a; }); break; }
    case S_ACENTER: { int a = CurStyle().align == 2 ? 0 : 2; ForSelStyle([&](CellStyle& s) { s.align = a; }); break; }
    case S_ARIGHT: { int a = CurStyle().align == 3 ? 0 : 3; ForSelStyle([&](CellStyle& s) { s.align = a; }); break; }
    case S_VTOP: ForSelStyle([&](CellStyle& s) { s.valign = 0; }); break;
    case S_VMID: ForSelStyle([&](CellStyle& s) { s.valign = 1; }); break;
    case S_VBOT: ForSelStyle([&](CellStyle& s) { s.valign = 2; }); break;
    case S_WRAP: { bool on = !CurStyle().wrap; ForSelStyle([&](CellStyle& s) { s.wrap = on; }); break; }
    case S_BORDER: { bool on = !CurStyle().border; ForSelStyle([&](CellStyle& s) { s.border = on; }); break; }
    case S_MERGE: {
      int r1, c1, r2, c2;
      SelRange(r1, c1, r2, c2);
      Snapshot();
      auto& ms = S().merges;
      bool removed = false;
      for (size_t i = 0; i < ms.size();) {
        Merge m = ms[i];
        if (m.r1 <= r2 && m.r2 >= r1 && m.c1 <= c2 && m.c2 >= c1) { ms.erase(ms.begin() + i); removed = true; }
        else i++;
      }
      if (!removed && (r1 != r2 || c1 != c2)) {
        ms.push_back({r1, c1, r2, c2});
        Cell& tl = S().At(r1, c1);
        CellStyle st = wb.styles[tl.style];
        st.align = 2;
        st.valign = 1;
        tl.style = wb.StyleIndex(st);
      }
      Changed();
      InvalidateRect(grid, nullptr, FALSE);
      UpdateUi();
      break;
    }
    case S_FMT_GENERAL: SetFormat(L"General"); break;
    case S_FMT_NUMBER: SetFormat(L"0.00"); break;
    case S_FMT_THOUSANDS: SetFormat(L"#,##0.00"); break;
    case S_FMT_CURRENCY: SetFormat(L"$#,##0.00"); break;
    case S_FMT_CNY: SetFormat(L"\u00A5#,##0.00"); break;
    case S_FMT_PERCENT: SetFormat(L"0.00%"); break;
    case S_FMT_DATE: SetFormat(L"yyyy-mm-dd"); break;
    case S_FMT_DATECN: SetFormat(L"yyyy\"年\"m\"月\"d\"日\""); break;
    case S_FMT_TIME: SetFormat(L"h:mm:ss"); break;
    case S_FMT_TEXT: SetFormat(L"@"); break;
    case S_FMT_CUSTOM: {
      bool ok;
      std::wstring f = InputBox(hwnd, tr(L"Number Format", L"数字格式"), tr(L"Format code:", L"格式代码："), CurStyle().fmt, &ok);
      if (ok && !f.empty()) SetFormat(f);
      break;
    }
    case S_DECINC: ChangeDecimals(1); break;
    case S_DECDEC: ChangeDecimals(-1); break;
    case S_INS_ROW: InsertDelete(true, true); break;
    case S_INS_COL: InsertDelete(false, true); break;
    case S_DEL_ROW: InsertDelete(true, false); break;
    case S_DEL_COL: InsertDelete(false, false); break;
    case S_INS_SHEET: AddSheet(); break;
    case S_DEL_SHEET: DeleteSheet(); break;
    case S_REN_SHEET: RenameSheet(); break;
    case S_SHEET_LEFT: SwitchSheet(wb.active - 1); break;
    case S_SHEET_RIGHT: SwitchSheet(wb.active + 1); break;
    case S_COLW: case S_ROWH: {
      int r1, c1, r2, c2;
      SelRange(r1, c1, r2, c2);
      bool col = id == S_COLW;
      bool ok;
      int cur = col ? S().ColW(c1) : S().RowH(r1);
      std::wstring t = InputBox(hwnd, col ? tr(L"Column Width", L"列宽") : tr(L"Row Height", L"行高"), tr(L"Size in pixels:", L"尺寸（像素）："), std::to_wstring(cur), &ok);
      int v = _wtoi(t.c_str());
      if (!ok || v < 0 || v > 2000) break;
      Snapshot();
      if (col) for (int c = c1; c <= std::min(c2, c1 + 1000); c++) S().colW[c] = v;
      else for (int r = r1; r <= std::min(r2, r1 + 100000); r++) S().rowH[r] = v;
      Changed();
      InvalidateRect(grid, nullptr, FALSE);
      break;
    }
    case S_AUTOFIT: { int r1, c1, r2, c2; SelRange(r1, c1, r2, c2); Snapshot(); for (int c = c1; c <= std::min(c2, c1 + 200); c++) AutoFit(c); Changed(); InvalidateRect(grid, nullptr, FALSE); break; }
    case S_SORT_ASC: Sort(true); break;
    case S_SORT_DESC: Sort(false); break;
    case S_FREEZE: {
      ViewState& v = V();
      S().freezeRows = v.curR;
      S().freezeCols = v.curC;
      v.top = std::max(v.top, v.curR);
      v.left = std::max(v.left, v.curC);
      Changed();
      InvalidateRect(grid, nullptr, FALSE);
      break;
    }
    case S_UNFREEZE: S().freezeRows = S().freezeCols = 0; Changed(); InvalidateRect(grid, nullptr, FALSE); break;
    case S_GRID: S().showGrid = !S().showGrid; rb.SetChecked(S_GRID, S().showGrid); Changed(); InvalidateRect(grid, nullptr, FALSE); break;
    case S_AUTOSUM: AutoSum(); break;
    case S_FILL_DOWN: Fill(true); break;
    case S_FILL_RIGHT: Fill(false); break;
    // ---- charts
    case S_CHART_COL: case S_CHART_COL_STACK: case S_CHART_COL_PCT: case S_CHART_BAR: case S_CHART_BAR_STACK: case S_CHART_LINE: case S_CHART_LINE_STACK:
    case S_CHART_PIE: case S_CHART_AREA: case S_CHART_AREA_STACK: case S_CHART_SCATTER: {
      static const int tt[] = {CH_COLUMN, CH_COLUMN, CH_COLUMN, CH_BAR, CH_BAR, CH_LINE, CH_LINE, CH_PIE, CH_AREA, CH_AREA, CH_SCATTER};
      static const int gg[] = {0, 1, 2, 0, 1, 0, 1, 0, 0, 1, 0};
      InsertChart(tt[id - S_CHART_COL], gg[id - S_CHART_COL]);
      break;
    }
    case S_CHART_OPTIONS: if (selChart < 0 && !S().charts.empty()) selChart = 0; ChartOptions(); break;
    case S_CHART_DELETE: DeleteChart(); break;
    case S_CHART_FRONT: case S_CHART_BACK: {
      auto& cs = S().charts;
      if (selChart < 0 || selChart >= (int)cs.size()) break;
      Snapshot();
      Chart ch = cs[selChart];
      cs.erase(cs.begin() + selChart);
      if (id == S_CHART_FRONT) { cs.push_back(ch); selChart = (int)cs.size() - 1; }
      else { cs.insert(cs.begin(), ch); selChart = 0; }
      Changed();
      Refresh();
      break;
    }
    // ---- conditional formatting
    case S_CF_GT: case S_CF_LT: case S_CF_BETWEEN: case S_CF_EQ: case S_CF_TEXT: case S_CF_DUP: case S_CF_TOP10: case S_CF_BOTTOM10: case S_CF_ABOVEAVG: case S_CF_BELOWAVG:
      CfQuick(id);
      break;
    case S_CF_SCALE_GYR: case S_CF_SCALE_RYG: case S_CF_SCALE_WR: case S_CF_SCALE_WB: case S_CF_BAR_BLUE: case S_CF_BAR_GREEN: case S_CF_BAR_RED: case S_CF_BAR_ORANGE:
      CfScaleOrBar(id);
      break;
    case S_CF_FORMULA: CfFormulaDialog(); break;
    case S_CF_MANAGE: CfManage(); break;
    case S_CF_CLEAR_SEL: CfClear(false); break;
    case S_CF_CLEAR_SHEET: CfClear(true); break;
    // ---- data
    case S_FILTER: ToggleFilter(); break;
    case S_FILTER_CLEAR: ClearFilter(); break;
    case S_FILTER_REAPPLY: ReapplyFilter(); break;
    case S_VALIDATION: ValidationDialog(); break;
    case S_VALIDATION_CLEAR: { int r1, c1, r2, c2; SelRange(r1, c1, r2, c2); Snapshot(); RemoveValidation(r1, c1, r2, c2); Changed(); Refresh(); break; }
    case S_DV_PICK: DvPick(); break;
    // ---- rows / columns, review, view
    case S_HIDE_ROWS: HideUnhide(true, true); break;
    case S_UNHIDE_ROWS: HideUnhide(true, false); break;
    case S_HIDE_COLS: HideUnhide(false, true); break;
    case S_UNHIDE_COLS: HideUnhide(false, false); break;
    case S_COMMENT_NEW: EditComment(); break;
    case S_COMMENT_DEL: DeleteComments(); break;
    case S_COMMENT_SHOW: ToggleComment(false); break;
    case S_COMMENT_SHOWALL: ToggleComment(true); break;
    case S_COMMENT_NEXT: NextComment(1); break;
    case S_COMMENT_PREV: NextComment(-1); break;
    case S_FREEZE_ROW: case S_FREEZE_COL: {
      Snapshot();
      S().freezeRows = id == S_FREEZE_ROW ? 1 : 0;
      S().freezeCols = id == S_FREEZE_COL ? 1 : 0;
      V().top = std::max(V().top, S().freezeRows);
      V().left = std::max(V().left, S().freezeCols);
      Changed();
      UpdateScroll();
      Refresh();
      break;
    }
    case S_NUMFMT_DLG: NumberFormatDialog(); break;
    case S_TAB_COLOR: {
      HMENU m = TabColorMenu();
      POINT p;
      GetCursorPos(&p);
      int cmd = TrackPopupMenu(m, TPM_RETURNCMD, p.x, p.y, 0, hwnd, nullptr);
      DestroyMenu(m);
      if (cmd) Command(cmd, 0, nullptr);
      break;
    }
    case S_TAB_COLOR_NONE: SetTabColor(-1); break;
    case S_TAB_COLOR_PICK: { COLORREF c = S().tabColor >= 0 ? (COLORREF)S().tabColor : RGB(255, 0, 0); if (PickColor(hwnd, c)) SetTabColor((int)c); break; }
    // ---- page layout
    case S_PAGE_AUTO: SetPrint([](PrintSetup& p) { p.orientation = 0; }); break;
    case S_PAGE_PORTRAIT: SetPrint([](PrintSetup& p) { p.orientation = 1; }); break;
    case S_PAGE_LANDSCAPE: SetPrint([](PrintSetup& p) { p.orientation = 2; }); break;
    case S_FIT_NONE: SetPrint([](PrintSetup& p) { p.fitToPage = false; p.fitW = p.fitH = 0; p.scale = 100; }); break;
    case S_FIT_PAGE: SetPrint([](PrintSetup& p) { p.fitToPage = true; p.fitW = p.fitH = 1; }); break;
    case S_FIT_WIDTH: SetPrint([](PrintSetup& p) { p.fitToPage = true; p.fitW = 1; p.fitH = 0; }); break;
    case S_FIT_HEIGHT: SetPrint([](PrintSetup& p) { p.fitToPage = true; p.fitW = 0; p.fitH = 1; }); break;
    case S_PRINT_GRID: SetPrint([](PrintSetup& p) { p.gridLines = !p.gridLines; }); break;
    case S_PRINT_HEAD: SetPrint([](PrintSetup& p) { p.headings = !p.headings; }); break;
    case S_PAPER_A4: SetPrint([](PrintSetup& p) { p.paper = 9; }); break;
    case S_PAPER_LETTER: SetPrint([](PrintSetup& p) { p.paper = 1; }); break;
    case S_PAPER_A3: SetPrint([](PrintSetup& p) { p.paper = 8; }); break;
    case S_PAPER_LEGAL: SetPrint([](PrintSetup& p) { p.paper = 5; }); break;
    case S_PRINT_TITLES: {
      bool ok;
      PrintSetup ps = S().print;
      std::wstring cur = ps.repeatR1 >= 0 ? Fmt(L"$%d:$%d", ps.repeatR1 + 1, ps.repeatR2 + 1) : L"$1:$1";
      std::wstring t = Trim(InputBox(hwnd, tr(L"Print Titles", L"打印标题"), tr(L"Rows to repeat at top (e.g. $1:$1, empty = none):", L"顶端标题行（例如 $1:$1，留空 = 无）："), cur, &ok));
      if (!ok) break;
      if (t.empty()) ps.repeatR1 = ps.repeatR2 = -1;
      else if (!ParsePrintTitles(t, ps)) { ErrorBox(hwnd, tr(L"Rows to repeat must look like $1:$2.", L"标题行格式应为 $1:$2。")); break; }
      SetPrint([&](PrintSetup& p) { p.repeatR1 = ps.repeatR1; p.repeatR2 = ps.repeatR2; });
      break;
    }
    case S_PAGE_SETUP: PageSetupDialog(); break;
    case CMD_REPLACE: FindReplaceDialog(true); break;
    default:
      if (id >= S_STYLE_BASE && id < S_STYLE_BASE + kGalleryCount) ApplyGalleryStyle(id - S_STYLE_BASE);
      else if (id >= S_TABCOLOR_BASE && id < S_TABCOLOR_BASE + 12) SetTabColor((int)Rgb(kTabColors[id - S_TABCOLOR_BASE]));
      break;
  }
}

void SheetWnd::BuildRibbon() {
  const RbMenu numFormats = {{S_FMT_GENERAL, tr(L"General", L"常规")}, {S_FMT_NUMBER, tr(L"Number (0.00)", L"数值 (0.00)")},
                             {S_FMT_THOUSANDS, tr(L"Thousands (#,##0.00)", L"千位分隔 (#,##0.00)")}, {S_FMT_CURRENCY, tr(L"Currency ($)", L"货币 ($)")},
                             {S_FMT_CNY, tr(L"Currency (\u00A5)", L"货币 (\u00A5)")}, {S_FMT_PERCENT, tr(L"Percentage", L"百分比")},
                             {S_FMT_DATE, tr(L"Date (yyyy-mm-dd)", L"日期 (yyyy-mm-dd)")}, {S_FMT_DATECN, tr(L"Date (yyyy年m月d日)", L"日期 (yyyy年m月d日)")},
                             {S_FMT_TIME, tr(L"Time", L"时间")}, {S_FMT_TEXT, tr(L"Text", L"文本")}, {0, L""}, {S_FMT_CUSTOM, tr(L"Custom...", L"自定义...")}};
  const RbMenu insMenu = {{S_INS_ROW, tr(L"Insert Rows Above", L"在上方插入行")}, {S_INS_COL, tr(L"Insert Columns Left", L"在左侧插入列")},
                          {S_INS_SHEET, tr(L"Insert Worksheet", L"插入工作表")}};
  const RbMenu delMenu = {{S_DEL_ROW, tr(L"Delete Rows", L"删除行")}, {S_DEL_COL, tr(L"Delete Columns", L"删除列")}, {S_DEL_SHEET, tr(L"Delete Sheet", L"删除工作表")}};
  const RbMenu fmtMenu = {{S_ROWH, tr(L"Row Height...", L"行高...")}, {S_COLW, tr(L"Column Width...", L"列宽...")}, {S_AUTOFIT, tr(L"AutoFit Column Width", L"自动调整列宽")},
                          {0, L""}, {S_HIDE_ROWS, tr(L"Hide Rows", L"隐藏行")}, {S_HIDE_COLS, tr(L"Hide Columns", L"隐藏列")},
                          {S_UNHIDE_ROWS, tr(L"Unhide Rows", L"取消隐藏行")}, {S_UNHIDE_COLS, tr(L"Unhide Columns", L"取消隐藏列")},
                          {0, L""}, {S_REN_SHEET, tr(L"Rename Sheet...", L"重命名工作表...")}, {S_TAB_COLOR_PICK, tr(L"Tab Color...", L"工作表标签颜色...")},
                          {S_TAB_COLOR_NONE, tr(L"No Tab Color", L"无标签颜色")}, {0, L""}, {S_NUMFMT_DLG, tr(L"Format Cells...", L"设置单元格格式...")}};
  const RbMenu cfMenu = {{S_CF_GT, tr(L"Greater Than...", L"大于...")}, {S_CF_LT, tr(L"Less Than...", L"小于...")}, {S_CF_BETWEEN, tr(L"Between...", L"介于...")},
                         {S_CF_EQ, tr(L"Equal To...", L"等于...")}, {S_CF_TEXT, tr(L"Text that Contains...", L"文本包含...")}, {S_CF_DUP, tr(L"Duplicate Values...", L"重复值...")},
                         {0, L""}, {S_CF_TOP10, tr(L"Top 10 Items...", L"前 10 项...")}, {S_CF_BOTTOM10, tr(L"Bottom 10 Items...", L"最后 10 项...")},
                         {S_CF_ABOVEAVG, tr(L"Above Average...", L"高于平均值...")}, {S_CF_BELOWAVG, tr(L"Below Average...", L"低于平均值...")},
                         {0, L""}, {S_CF_BAR_BLUE, tr(L"Data Bars - Blue", L"数据条 - 蓝色")}, {S_CF_BAR_GREEN, tr(L"Data Bars - Green", L"数据条 - 绿色")},
                         {S_CF_BAR_RED, tr(L"Data Bars - Red", L"数据条 - 红色")}, {S_CF_BAR_ORANGE, tr(L"Data Bars - Orange", L"数据条 - 橙色")},
                         {0, L""}, {S_CF_SCALE_GYR, tr(L"Color Scale - Green-Yellow-Red", L"色阶 - 绿-黄-红")}, {S_CF_SCALE_RYG, tr(L"Color Scale - Red-Yellow-Green", L"色阶 - 红-黄-绿")},
                         {S_CF_SCALE_WR, tr(L"Color Scale - White-Red", L"色阶 - 白-红")}, {S_CF_SCALE_WB, tr(L"Color Scale - White-Blue", L"色阶 - 白-蓝")},
                         {0, L""}, {S_CF_FORMULA, tr(L"New Rule (Use a Formula)...", L"新建规则（使用公式）...")}, {S_CF_MANAGE, tr(L"Manage Rules...", L"管理规则...")},
                         {S_CF_CLEAR_SEL, tr(L"Clear Rules from Selected Cells", L"清除所选单元格的规则")}, {S_CF_CLEAR_SHEET, tr(L"Clear Rules from Entire Sheet", L"清除整个工作表的规则")}};
  RbMenu styleMenu;
  for (int i = 0; i < kGalleryCount; i++) { if (i == 1 || i == 4 || i == 10 || i == 15) styleMenu.push_back({0, L""}); styleMenu.push_back({S_STYLE_BASE + i, tr(kGallery[i].en, kGallery[i].zh)}); }
  const RbMenu colMenu = {{S_CHART_COL, tr(L"Clustered Column", L"簇状柱形图")}, {S_CHART_COL_STACK, tr(L"Stacked Column", L"堆积柱形图")}, {S_CHART_COL_PCT, tr(L"100% Stacked Column", L"百分比堆积柱形图")}};
  const RbMenu barMenu = {{S_CHART_BAR, tr(L"Clustered Bar", L"簇状条形图")}, {S_CHART_BAR_STACK, tr(L"Stacked Bar", L"堆积条形图")}};
  const RbMenu lineMenu = {{S_CHART_LINE, tr(L"Line", L"折线图")}, {S_CHART_LINE_STACK, tr(L"Stacked Line", L"堆积折线图")}};
  const RbMenu areaMenu = {{S_CHART_AREA, tr(L"Area", L"面积图")}, {S_CHART_AREA_STACK, tr(L"Stacked Area", L"堆积面积图")}};
  // ---- Home
  rb.Tab(tr(L"Home", L"开始"));
  rb.Group(tr(L"Clipboard", L"剪贴板"));
  rb.Large(CMD_PASTE, L"\uE77F", tr(L"Paste", L"粘贴"), tr(L"Paste from the clipboard", L"从剪贴板粘贴"), RB_SPLIT,
           {{CMD_PASTE, tr(L"Paste", L"粘贴")}, {S_PASTE_VALUES, tr(L"Paste Values", L"粘贴值")}});
  rb.Small(CMD_CUT, L"\uE8C6", tr(L"Cut", L"剪切"));
  rb.Small(CMD_COPY, L"\uE8C8", tr(L"Copy", L"复制"));
  rb.Small(S_PASTE_VALUES, L"\uE8C1", tr(L"Paste Values", L"粘贴值"));
  rb.Group(tr(L"Font", L"字体"));
  fontCombo = rb.Combo(S_FONT, 140, true, tr(L"Font", L"字体"));
  sizeCombo = rb.Combo(S_SIZE, 52, true, tr(L"Font size", L"字号"));
  for (auto s : {L"8", L"9", L"10", L"11", L"12", L"14", L"16", L"18", L"20", L"24", L"28", L"36", L"48", L"72"}) SendMessageW(sizeCombo, CB_ADDSTRING, 0, (LPARAM)s);
  HDC dc = GetDC(hwnd);
  LOGFONTW lf = {};
  lf.lfCharSet = DEFAULT_CHARSET;
  EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW* l, const TEXTMETRICW*, DWORD, LPARAM p) -> int {
    if (l->lfFaceName[0] != L'@' && SendMessageW((HWND)p, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)l->lfFaceName) == CB_ERR) SendMessageW((HWND)p, CB_ADDSTRING, 0, (LPARAM)l->lfFaceName);
    return 1;
  }, (LPARAM)fontCombo, 0);
  ReleaseDC(hwnd, dc);
  rb.Row();
  rb.Icon(S_BOLD, L"B", tr(L"Bold", L"加粗"), RB_TEXT | RB_BOLD);
  rb.Icon(S_ITALIC, L"I", tr(L"Italic", L"倾斜"), RB_TEXT | RB_ITALIC);
  rb.Icon(S_UNDER, L"U", tr(L"Underline", L"下划线"), RB_TEXT | RB_UNDER);
  rb.Icon(S_STRIKE, L"abc", tr(L"Strikethrough", L"删除线"), RB_TEXT | RB_STRIKE);
  rb.Icon(S_BORDER, L"\uE80A", tr(L"All Borders", L"所有框线"));
  rb.ColorSplit(S_FILL, S_FILL_PICK, L"\uE771", tr(L"Fill Color", L"填充颜色"), &fillColor, {{S_FILL_PICK + 100, tr(L"No Fill", L"无填充")}});
  rb.ColorSplit(S_COLOR, S_COLOR_PICK, L"\uE8D3", tr(L"Font Color", L"字体颜色"), &fontColor);
  rb.Group(tr(L"Alignment", L"对齐方式"));
  rb.Icon(S_VTOP, L"\uE74A", tr(L"Top Align", L"顶端对齐"));
  rb.Icon(S_VMID, L"\uE8E3", tr(L"Middle Align", L"垂直居中"));
  rb.Icon(S_VBOT, L"\uE74B", tr(L"Bottom Align", L"底端对齐"));
  rb.Icon(S_WRAP, L"\uE751", tr(L"Wrap Text", L"自动换行"));
  rb.Row();
  rb.Icon(S_ALEFT, L"\uE8E4", tr(L"Align Left", L"左对齐"));
  rb.Icon(S_ACENTER, L"\uE8E3", tr(L"Center", L"居中"));
  rb.Icon(S_ARIGHT, L"\uE8E2", tr(L"Align Right", L"右对齐"));
  rb.Icon(S_MERGE, L"\uE740", tr(L"Merge & Center / Unmerge", L"合并后居中 / 取消合并"));
  rb.Group(tr(L"Number", L"数字"));
  fmtCombo = rb.Combo(S_NUMFMT, 120, false, tr(L"Number format", L"数字格式"));
  const wchar_t* names[] = {tr(L"General", L"常规"), tr(L"Number", L"数值"), tr(L"Thousands", L"千位分隔"), tr(L"Currency $", L"货币 $"), tr(L"Currency \u00A5", L"货币 \u00A5"),
                            tr(L"Percent", L"百分比"), tr(L"Date", L"日期"), tr(L"Date (CN)", L"中文日期"), tr(L"Time", L"时间"), tr(L"Text", L"文本")};
  for (auto n : names) SendMessageW(fmtCombo, CB_ADDSTRING, 0, (LPARAM)n);
  rb.Row();
  rb.Icon(S_FMT_CURRENCY, L"$", tr(L"Currency", L"货币"), RB_TEXT);
  rb.Icon(S_FMT_PERCENT, L"%", tr(L"Percentage", L"百分比"), RB_TEXT);
  rb.Icon(S_FMT_THOUSANDS, L",", tr(L"Thousands Separator", L"千位分隔"), RB_TEXT | RB_BOLD);
  rb.Icon(S_DECINC, L".0+", tr(L"Increase Decimal", L"增加小数位数"), RB_TEXT);
  rb.Icon(S_DECDEC, L".0-", tr(L"Decrease Decimal", L"减少小数位数"), RB_TEXT);
  rb.Icon(0, L"\uE8EF", tr(L"Number Format", L"数字格式"), 0, numFormats);
  rb.Icon(S_NUMFMT_DLG, L"\uE713", tr(L"Format Cells (Number)", L"设置单元格格式（数字）"));
  rb.Group(tr(L"Styles", L"样式"));
  rb.Large(0, L"\uE7E6", tr(L"Conditional Formatting", L"条件格式"), tr(L"Highlight cells, data bars, color scales", L"突出显示单元格、数据条、色阶"), 0, cfMenu);
  rb.Large(0, L"\uE790", tr(L"Cell Styles", L"单元格样式"), tr(L"Apply a built-in cell style", L"应用内置单元格样式"), 0, styleMenu);
  rb.Group(tr(L"Cells", L"单元格"));
  rb.Small(0, L"\uE710", tr(L"Insert", L"插入"), tr(L"Insert cells, rows, columns or sheets", L"插入行、列或工作表"), 0, insMenu);
  rb.Small(0, L"\uE738", tr(L"Delete", L"删除"), tr(L"Delete rows, columns or sheets", L"删除行、列或工作表"), 0, delMenu);
  rb.Small(0, L"\uE8A9", tr(L"Format", L"格式"), tr(L"Row height, column width, sheet name", L"行高、列宽、工作表名称"), 0, fmtMenu);
  rb.Group(tr(L"Editing", L"编辑"));
  rb.Small(S_AUTOSUM, L"\u03A3", tr(L"AutoSum", L"自动求和"), nullptr, RB_TEXT);
  rb.Small(0, L"\uE74B", tr(L"Fill", L"填充"), nullptr, 0, {{S_FILL_DOWN, tr(L"Fill Down", L"向下填充")}, {S_FILL_RIGHT, tr(L"Fill Right", L"向右填充")}});
  rb.Small(0, L"\uE75C", tr(L"Clear", L"清除"), nullptr, 0, {{S_CLEAR, tr(L"Clear Contents", L"清除内容")}, {S_CLEAR_FMT, tr(L"Clear Formats", L"清除格式")}});
  rb.Small(0, L"\uE8CB", tr(L"Sort", L"排序"), nullptr, 0, {{S_SORT_ASC, tr(L"Sort Ascending", L"升序")}, {S_SORT_DESC, tr(L"Sort Descending", L"降序")}});
  rb.Small(CMD_FIND, L"\uE721", tr(L"Find", L"查找"), nullptr, RB_SPLIT,
           {{CMD_FIND, tr(L"Find...", L"查找...")}, {CMD_REPLACE, tr(L"Replace...", L"替换...")}, {S_FINDNEXT, tr(L"Find Next", L"查找下一个")}, {S_GOTO, tr(L"Go To...", L"定位...")},
            {0, L""}, {CMD_SELALL, tr(L"Select All", L"全选")}});
  // ---- Insert
  rb.Tab(tr(L"Insert", L"插入"));
  rb.Group(tr(L"Cells", L"单元格"));
  rb.Large(S_INS_ROW, L"\uE710", tr(L"Rows Above", L"在上方插入行"));
  rb.Large(S_INS_COL, L"\uE710", tr(L"Columns Left", L"在左侧插入列"));
  rb.Group(tr(L"Sheets", L"工作表"));
  rb.Large(S_INS_SHEET, L"\uE8A5", tr(L"Worksheet", L"工作表"), tr(L"Insert a new worksheet", L"插入新工作表"));
  rb.Group(tr(L"Charts", L"图表"));
  rb.Large(S_CHART_COL, L"\uE9D2", tr(L"Column", L"柱形图"), tr(L"Insert a column chart from the selected data", L"用所选数据插入柱形图"), RB_SPLIT, colMenu);
  rb.Small(S_CHART_BAR, L"\uE9D2", tr(L"Bar", L"条形图"), tr(L"Insert a bar chart", L"插入条形图"), RB_SPLIT, barMenu);
  rb.Small(S_CHART_LINE, L"\uE9D9", tr(L"Line", L"折线图"), tr(L"Insert a line chart", L"插入折线图"), RB_SPLIT, lineMenu);
  rb.Small(S_CHART_PIE, L"\uEB05", tr(L"Pie", L"饼图"), tr(L"Insert a pie chart", L"插入饼图"));
  rb.Small(S_CHART_AREA, L"\uE9D2", tr(L"Area", L"面积图"), tr(L"Insert an area chart", L"插入面积图"), RB_SPLIT, areaMenu);
  rb.Small(S_CHART_SCATTER, L"\uE9D9", tr(L"Scatter", L"散点图"), tr(L"Insert an X Y scatter chart", L"插入散点图"));
  rb.Small(S_CHART_OPTIONS, L"\uE713", tr(L"Chart Options", L"图表选项"), tr(L"Title, legend, axes and series colours of the selected chart", L"所选图表的标题、图例、坐标轴和系列颜色"));
  rb.Group(tr(L"Comments", L"批注"));
  rb.Large(S_COMMENT_NEW, L"\uE8BD", tr(L"Comment", L"批注"), tr(L"Insert or edit the comment (note) of the active cell", L"插入或编辑当前单元格的批注"));
  // ---- Page Layout
  rb.Tab(tr(L"Page Layout", L"页面布局"));
  rb.Group(tr(L"Page Setup", L"页面设置"));
  rb.Large(0, L"\uE7AD", tr(L"Orientation", L"纸张方向"), nullptr, 0,
           {{S_PAGE_AUTO, tr(L"Automatic", L"自动")}, {S_PAGE_PORTRAIT, tr(L"Portrait", L"纵向")}, {S_PAGE_LANDSCAPE, tr(L"Landscape", L"横向")}});
  rb.Large(0, L"\uE7C3", tr(L"Size", L"纸张大小"), nullptr, 0,
           {{S_PAPER_A4, L"A4 (210 x 297 mm)"}, {S_PAPER_LETTER, L"Letter (8.5 x 11 in)"}, {S_PAPER_A3, L"A3 (297 x 420 mm)"}, {S_PAPER_LEGAL, L"Legal (8.5 x 14 in)"}});
  rb.Large(S_PRINT_TITLES, L"\uE8FD", tr(L"Print Titles", L"打印标题"), tr(L"Rows to repeat at the top of every printed page", L"在每个打印页顶端重复的行"));
  rb.Large(S_PAGE_SETUP, L"\uE713", tr(L"Page Setup", L"页面设置"), tr(L"Orientation, scaling, paper, print titles and gridlines", L"方向、缩放、纸张、打印标题和网格线"));
  rb.Group(tr(L"Scale to Fit", L"调整为合适大小"));
  rb.Large(0, L"\uE9A6", tr(L"Scaling", L"缩放"), nullptr, 0,
           {{S_FIT_NONE, tr(L"No Scaling", L"无缩放")}, {S_FIT_PAGE, tr(L"Fit Sheet on One Page", L"将工作表调整为一页")},
            {S_FIT_WIDTH, tr(L"Fit All Columns on One Page", L"将所有列调整为一页")}, {S_FIT_HEIGHT, tr(L"Fit All Rows on One Page", L"将所有行调整为一页")}});
  rb.Group(tr(L"Sheet Options", L"工作表选项"));
  rb.Small(S_PRINT_GRID, L"\uE80A", tr(L"Print Gridlines", L"打印网格线"));
  rb.Small(S_PRINT_HEAD, L"\uE8EF", tr(L"Print Headings", L"打印标题"));
  rb.Small(CMD_PREVIEW, L"\uE7C3", tr(L"Print Preview", L"打印预览"));
  // ---- Formulas
  rb.Tab(tr(L"Formulas", L"公式"));
  rb.Group(tr(L"Function Library", L"函数库"));
  rb.Large(S_AUTOSUM, L"\u03A3", tr(L"AutoSum", L"自动求和"), tr(L"Sum the cells above or to the left", L"对上方或左侧的单元格求和"), RB_TEXT);
  rb.Group(tr(L"Fill", L"填充"));
  rb.Small(S_FILL_DOWN, L"\uE74B", tr(L"Fill Down", L"向下填充"));
  rb.Small(S_FILL_RIGHT, L"\uE72A", tr(L"Fill Right", L"向右填充"));
  rb.Group(tr(L"Navigate", L"定位"));
  rb.Large(S_GOTO, L"\uE8AD", tr(L"Go To", L"定位"), tr(L"Go to a cell reference", L"转到单元格引用"));
  // ---- Data
  rb.Tab(tr(L"Data", L"数据"));
  rb.Group(tr(L"Sort", L"排序"));
  rb.Large(S_SORT_ASC, L"\uE74A", tr(L"Sort Ascending", L"升序"));
  rb.Large(S_SORT_DESC, L"\uE74B", tr(L"Sort Descending", L"降序"));
  rb.Large(S_FILTER, L"\uE71C", tr(L"Filter", L"筛选"), tr(L"Turn AutoFilter on or off for the current data", L"为当前数据启用或取消自动筛选"));
  rb.Small(S_FILTER_CLEAR, L"\uE894", tr(L"Clear", L"清除"), tr(L"Clear all filter conditions", L"清除所有筛选条件"));
  rb.Small(S_FILTER_REAPPLY, L"\uE72C", tr(L"Reapply", L"重新应用"), tr(L"Reapply the filter to changed data", L"对更改后的数据重新应用筛选"));
  rb.Group(tr(L"Data Tools", L"数据工具"));
  rb.Large(S_VALIDATION, L"\uE73E", tr(L"Data Validation", L"数据验证"), tr(L"Restrict the values allowed in the selected cells", L"限制所选单元格允许输入的值"), RB_SPLIT,
           {{S_VALIDATION, tr(L"Data Validation...", L"数据验证...")}, {S_VALIDATION_CLEAR, tr(L"Clear Validation", L"清除验证")}});
  rb.Group(tr(L"Rows & Columns", L"行和列"));
  rb.Small(S_DEL_ROW, L"\uE738", tr(L"Delete Rows", L"删除行"));
  rb.Small(S_DEL_COL, L"\uE738", tr(L"Delete Columns", L"删除列"));
  rb.Small(S_AUTOFIT, L"\uE740", tr(L"AutoFit Columns", L"自动调整列宽"));
  rb.Small(S_ROWH, L"\uE8A9", tr(L"Row Height...", L"行高..."));
  rb.Small(S_COLW, L"\uE8A9", tr(L"Column Width...", L"列宽..."));
  rb.Group(tr(L"Sheets", L"工作表"));
  rb.Small(S_REN_SHEET, L"\uE8AC", tr(L"Rename Sheet", L"重命名工作表"));
  rb.Small(S_DEL_SHEET, L"\uE74D", tr(L"Delete Sheet", L"删除工作表"));
  rb.Small(S_SHEET_LEFT, L"\uE76B", tr(L"Previous Sheet", L"上一个工作表"));
  rb.Small(S_SHEET_RIGHT, L"\uE76C", tr(L"Next Sheet", L"下一个工作表"));
  // ---- Review
  rb.Tab(tr(L"Review", L"审阅"));
  rb.Group(tr(L"Comments", L"批注"));
  rb.Large(S_COMMENT_NEW, L"\uE8BD", tr(L"New / Edit Comment", L"新建/编辑批注"));
  rb.Large(S_COMMENT_DEL, L"\uE74D", tr(L"Delete", L"删除"), tr(L"Delete the comments in the selection", L"删除所选区域中的批注"));
  rb.Small(S_COMMENT_PREV, L"\uE76B", tr(L"Previous", L"上一条"));
  rb.Small(S_COMMENT_NEXT, L"\uE76C", tr(L"Next", L"下一条"));
  rb.Small(S_COMMENT_SHOW, L"\uE7B3", tr(L"Show/Hide Comment", L"显示/隐藏批注"));
  rb.Large(S_COMMENT_SHOWALL, L"\uE890", tr(L"Show All Comments", L"显示所有批注"));
  rb.Group(tr(L"Find", L"查找"));
  rb.Large(CMD_REPLACE, L"\uE8AB", tr(L"Find & Replace", L"查找和替换"));
  // ---- View
  rb.Tab(tr(L"View", L"视图"));
  rb.Group(tr(L"Show", L"显示"));
  rb.Large(S_GRID, L"\uE80A", tr(L"Gridlines", L"网格线"), tr(L"Show or hide gridlines", L"显示或隐藏网格线"));
  rb.Group(tr(L"Window", L"窗口"));
  rb.Large(0, L"\uE718", tr(L"Freeze Panes", L"冻结窗格"), nullptr, 0,
           {{S_FREEZE, tr(L"Freeze Panes (above and left of selection)", L"冻结窗格（所选单元格上方和左侧）")}, {S_FREEZE_ROW, tr(L"Freeze Top Row", L"冻结首行")},
            {S_FREEZE_COL, tr(L"Freeze First Column", L"冻结首列")}, {S_UNFREEZE, tr(L"Unfreeze Panes", L"取消冻结窗格")}});
  rb.Group(tr(L"Zoom", L"缩放"));
  rb.Large(CMD_ZOOM100, L"\uE71E", L"100%", tr(L"Zoom to 100%", L"缩放到 100%"));
  rb.Small(CMD_ZOOMIN, L"\uE8A3", tr(L"Zoom In", L"放大"));
  rb.Small(CMD_ZOOMOUT, L"\uE71F", tr(L"Zoom Out", L"缩小"));
  rb.Group(tr(L"Print", L"打印"));
  rb.Large(CMD_PREVIEW, L"\uE7C3", tr(L"Print Preview", L"打印预览"));
  frame.AddViewGroup();
  rb.SelectTab(0);
}

void SheetWnd::Layout() {
  RECT rc;
  GetClientRect(hwnd, &rc);
  int tbh = frame.Layout(rc.right);
  int fh = Sc(hwnd, 28);
  int y = tbh + Sc(hwnd, 3);
  SetWindowPos(nameBox, nullptr, Sc(hwnd, 4), y, Sc(hwnd, 90), Sc(hwnd, 24), SWP_NOZORDER);
  SetWindowPos(fxLabel, nullptr, Sc(hwnd, 100), y + Sc(hwnd, 2), Sc(hwnd, 28), Sc(hwnd, 20), SWP_NOZORDER);
  SetWindowPos(fxEdit, nullptr, Sc(hwnd, 132), y, std::max<int>(50, rc.right - Sc(hwnd, 136)), Sc(hwnd, 24), SWP_NOZORDER);
  SendMessageW(status, WM_SIZE, 0, 0);
  RECT sr;
  GetWindowRect(status, &sr);
  int sh = sr.bottom - sr.top;
  int th = Sc(hwnd, 28);
  int gy = tbh + fh + Sc(hwnd, 4);
  SetWindowPos(grid, nullptr, 0, gy, rc.right, std::max<int>(10, rc.bottom - gy - sh - th), SWP_NOZORDER);
  SetWindowPos(tabs, nullptr, 0, rc.bottom - sh - th, rc.right, th, SWP_NOZORDER);
}

bool SheetWnd::Create(bool show) {
  headless = !show;
  hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, kSheetClass, L"QCOM-SmartDesk Sheet", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                         nullptr, nullptr, GetModuleHandleW(nullptr), this);
  if (!hwnd) return false;
  if (IsChinese()) wb.defFont = L"\u7B49\u7EBF";  // DengXian, the usual default of Chinese spreadsheets
  if (wb.sheets.empty()) { Sheet s; s.name = L"Sheet1"; wb.sheets.push_back(s); }
  views.resize(1);
  SetAppIcon(hwnd, 2);
  frame.Create(hwnd, DocKind::Sheet, headless);
  frame.confirmClose = [this] { return ConfirmClose(); };
  frame.docPath = [this] { return path; };
  // shared services (services.h): AutoSave copies, recovery / templates, print preview
  frame.saveCopy = [this](const std::wstring& p) { return WriteFileBytes(p, WriteXlsx(wb)); };
  frame.adopt = [this](const std::wstring& p, bool dirty) { path = p; modified = dirty; UpdateTitle(); };
  frame.pages = [this]() -> PageSource* { return new SheetPages(this, wb.active); };
  BuildRibbon();
  HFONT uf = UiFont(Dpi(hwnd), 10);
  nameBox = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"A1", WS_CHILD | WS_VISIBLE | ES_CENTER | ES_AUTOHSCROLL, 0, 0, 10, 10, hwnd, (HMENU)10, nullptr, nullptr);
  fxLabel = CreateWindowW(L"STATIC", L"fx", WS_CHILD | WS_VISIBLE | SS_CENTER, 0, 0, 10, 10, hwnd, nullptr, nullptr, nullptr);
  fxEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 10, 10, hwnd, (HMENU)11, nullptr, nullptr);
  for (HWND c : {nameBox, fxLabel, fxEdit}) SendMessageW(c, WM_SETFONT, (WPARAM)uf, TRUE);
  grid = CreateWindowExW(0, kGridClass, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | WS_CLIPCHILDREN | WS_TABSTOP, 0, 0, 10, 10, hwnd, (HMENU)12, nullptr, this);
  tabs = CreateWindowExW(0, kTabsClass, L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, hwnd, (HMENU)13, nullptr, this);
  editor = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_BORDER | ES_AUTOHSCROLL, 0, 0, 10, 10, grid, (HMENU)14, nullptr, nullptr);
  SetWindowSubclass(editor, EditSub, 1, (DWORD_PTR)this);
  SetWindowSubclass(fxEdit, EditSub, 2, (DWORD_PTR)this);
  SetWindowSubclass(nameBox, EditSub, 3, (DWORD_PTR)this);
  status = CreateWindowExW(0, QCSD_STATUSCLASS, L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd, nullptr, nullptr, nullptr);
  int parts[3] = {Sc(hwnd, 200), Sc(hwnd, 700), -1};
  SendMessageW(status, SB_SETPARTS, 3, (LPARAM)parts);
  std::vector<ACCEL> acc = {
      {FCONTROL | FVIRTKEY, 'N', CMD_NEW_SHEET}, {FCONTROL | FVIRTKEY, 'Z', CMD_UNDO}, {FCONTROL | FVIRTKEY, 'Y', CMD_REDO},
      {FCONTROL | FVIRTKEY, 'X', CMD_CUT}, {FCONTROL | FVIRTKEY, 'C', CMD_COPY}, {FCONTROL | FVIRTKEY, 'V', CMD_PASTE},
      {FCONTROL | FSHIFT | FVIRTKEY, 'V', S_PASTE_VALUES}, {FCONTROL | FVIRTKEY, 'A', CMD_SELALL}, {FCONTROL | FVIRTKEY, 'F', CMD_FIND},
      {FVIRTKEY, VK_F3, S_FINDNEXT}, {FCONTROL | FVIRTKEY, 'G', S_GOTO}, {FCONTROL | FVIRTKEY, 'B', S_BOLD}, {FCONTROL | FVIRTKEY, 'I', S_ITALIC},
      {FCONTROL | FVIRTKEY, 'U', S_UNDER}, {FCONTROL | FVIRTKEY, '5', S_STRIKE}, {FCONTROL | FVIRTKEY, 'D', S_FILL_DOWN}, {FCONTROL | FVIRTKEY, 'R', S_FILL_RIGHT},
      {FALT | FVIRTKEY, VK_OEM_PLUS, S_AUTOSUM}, {FCONTROL | FVIRTKEY, VK_ADD, CMD_ZOOMIN}, {FCONTROL | FVIRTKEY, VK_SUBTRACT, CMD_ZOOMOUT},
      {FCONTROL | FVIRTKEY, '0', CMD_ZOOM100}, {FCONTROL | FVIRTKEY, VK_NEXT, S_SHEET_RIGHT}, {FCONTROL | FVIRTKEY, VK_PRIOR, S_SHEET_LEFT},
      {FCONTROL | FVIRTKEY, 'H', CMD_REPLACE}, {FCONTROL | FVIRTKEY, '1', S_NUMFMT_DLG}, {FCONTROL | FSHIFT | FVIRTKEY, 'L', S_FILTER},
      {FSHIFT | FVIRTKEY, VK_F2, S_COMMENT_NEW}, {FCONTROL | FVIRTKEY, '9', S_HIDE_ROWS}, {FCONTROL | FSHIFT | FVIRTKEY, '9', S_UNHIDE_ROWS},
      {FALT | FVIRTKEY, VK_F1, S_CHART_COL}};
  SetWindowAccel(hwnd, CommonAccel(acc));
  Layout();
  UpdateTitle();
  return true;
}

// ---------------------------------------------------------------- input handling
bool SheetWnd::GridKey(WPARAM vk) {
  ViewState& v = V();
  bool shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0;
  if (selChart >= 0 && selChart < (int)S().charts.size()) {
    Chart& ch = S().charts[selChart];
    if (vk == VK_DELETE || vk == VK_BACK) { DeleteChart(); return true; }
    if (vk == VK_ESCAPE) { selChart = -1; InvalidateRect(grid, nullptr, FALSE); return true; }
    if (vk == VK_RETURN) { ChartOptions(); return true; }
    if (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN) {
      long long x, y;
      S().ChartRect(ch, x, y);
      int step = ctrl ? 1 : 8;
      Snapshot();
      S().SetChartPos(ch, x + (vk == VK_LEFT ? -step : vk == VK_RIGHT ? step : 0), y + (vk == VK_UP ? -step : vk == VK_DOWN ? step : 0));
      Changed();
      InvalidateRect(grid, nullptr, FALSE);
      return true;
    }
    selChart = -1;
    InvalidateRect(grid, nullptr, FALSE);
  }
  int r = v.curR, c = v.curC;
  auto edge = [&](int dr, int dc) {
    // Ctrl+arrow: jump to the edge of the data region
    bool curFilled = S().Get(r, c) && S().Get(r, c)->v.t != Value::Empty;
    int nr = r + dr, nc = c + dc;
    auto filled = [&](int rr, int cc) { const Cell* x = S().Get(rr, cc); return x && x->v.t != Value::Empty; };
    int mr, mc;
    S().UsedRange(mr, mc);
    int limR = std::max(mr, r) + 1, limC = std::max(mc, c) + 1;
    if (curFilled && nr >= 0 && nc >= 0 && filled(nr, nc)) {
      while (nr + dr >= 0 && nc + dc >= 0 && nr + dr <= limR && nc + dc <= limC && filled(nr + dr, nc + dc)) { nr += dr; nc += dc; }
    } else {
      while (nr >= 0 && nc >= 0 && nr <= limR && nc <= limC && !filled(nr, nc)) { nr += dr; nc += dc; }
      if (nr > limR || nc > limC) { nr = dr ? (dr > 0 ? std::max(r, mr) : 0) : r; nc = dc ? (dc > 0 ? std::max(c, mc) : 0) : c; }
    }
    Select(std::max(0, nr), std::max(0, nc), shift);
  };
  switch (vk) {
    case VK_UP: if (ctrl) edge(-1, 0); else Select(StepRow(r, -1), c, shift); return true;
    case VK_DOWN: if (ctrl) edge(1, 0); else Select(StepRow(r, 1), c, shift); return true;
    case VK_LEFT: if (ctrl) edge(0, -1); else Select(r, StepCol(c, -1), shift); return true;
    case VK_RIGHT: if (ctrl) edge(0, 1); else Select(r, StepCol(c, 1), shift); return true;
    case VK_PRIOR: Select(r - 20, c, shift); return true;
    case VK_NEXT: Select(r + 20, c, shift); return true;
    case VK_HOME: if (ctrl) Select(0, 0, shift); else Select(r, 0, shift); return true;
    case VK_END: if (ctrl) { int mr, mc; S().UsedRange(mr, mc); Select(std::max(0, mr), std::max(0, mc), shift); } return true;
    case VK_TAB: Select(r, StepCol(c, shift ? -1 : 1), false); return true;
    case VK_RETURN: Select(StepRow(r, shift ? -1 : 1), c, false); return true;
    case VK_DELETE: ClearRange(true, false); return true;
    case VK_F2: BeginEdit(nullptr); return true;
    case VK_BACK: { std::wstring e; BeginEdit(&e); return true; }
  }
  return false;
}

void SheetWnd::GridMouse(UINT m, WPARAM wp, int x, int y) {
  Sheet& s = S();
  int hw = HdrW(), hh = HdrH();
  int tol = Sc(hwnd, 4);
  if (m == WM_MOUSEMOVE) {
    if (dragMode == 1 || dragMode == 4 || dragMode == 5) {
      int r, c;
      RowAt(std::max(y, hh), r);
      ColAt(std::max(x, hw), c);
      ViewState& v = V();
      if (dragMode == 4) r = kMaxRows - 1;
      if (dragMode == 5) c = kMaxCols - 1;
      if (r != v.curR || c != v.curC) {
        v.curR = r; v.curC = c;
        RECT rc;
        GetClientRect(grid, &rc);
        if (dragMode == 1) {
          if (y > rc.bottom) v.top++;
          if (x > rc.right) v.left++;
          if (y < hh && v.top > s.freezeRows) v.top--;
          if (x < hw && v.left > s.freezeCols) v.left--;
        }
        InvalidateRect(grid, nullptr, FALSE);
        UpdateStatus();
      }
      return;
    }
    if (dragMode == 10 && selChart >= 0 && selChart < (int)s.charts.size()) {
      Chart& ch = s.charts[selChart];
      int ddx = MulDiv(x - chartDownX, 96 * 100, Dpi(hwnd) * zoom), ddy = MulDiv(y - chartDownY, 96 * 100, Dpi(hwnd) * zoom);
      if (!chartMoved && abs(x - chartDownX) < 3 && abs(y - chartDownY) < 3) return;
      chartMoved = true;
      long long nx = chartOrigX, ny = chartOrigY;
      int nw = chartOrigW, nh = chartOrigH;
      if (chartDrag == 1) { nx += ddx; ny += ddy; }
      else {
        int hdl = chartDrag - 2;
        bool left = hdl == 0 || hdl == 6 || hdl == 7, right = hdl == 2 || hdl == 3 || hdl == 4, top = hdl == 0 || hdl == 1 || hdl == 2, bottom = hdl == 4 || hdl == 5 || hdl == 6;
        if (right) nw = std::max(60, chartOrigW + ddx);
        if (bottom) nh = std::max(40, chartOrigH + ddy);
        if (left) { int w2 = std::max(60, chartOrigW - ddx); nx = chartOrigX + (chartOrigW - w2); nw = w2; }
        if (top) { int h2 = std::max(40, chartOrigH - ddy); ny = chartOrigY + (chartOrigH - h2); nh = h2; }
      }
      s.SetChartPos(ch, nx, ny);
      ch.w = nw;
      ch.h = nh;
      InvalidateRect(grid, nullptr, FALSE);
      return;
    }
    if (dragMode == 2) { int w = std::max(0, dragOrig + MulDiv(x - dragStart, 96 * 100, Dpi(hwnd) * zoom)); s.colW[dragIdx] = w; InvalidateRect(grid, nullptr, FALSE); return; }
    if (dragMode == 3) { int h = std::max(0, dragOrig + MulDiv(y - dragStart, 96 * 100, Dpi(hwnd) * zoom)); s.rowH[dragIdx] = h; InvalidateRect(grid, nullptr, FALSE); return; }
    // cursor feedback
    LPCWSTR cur = IDC_ARROW;
    if (y < hh && x > hw) { int c; ColAt(x, c); int edgeX = ColX(c) + Z(s.ColW(c)); int edgeL = ColX(c); if (abs(x - edgeX) <= tol || (c > 0 && abs(x - edgeL) <= tol)) cur = IDC_SIZEWE; }
    else if (x < hw && y > hh) { int r; RowAt(y, r); int edgeY = RowY(r) + Z(s.RowH(r)); int edgeT = RowY(r); if (abs(y - edgeY) <= tol || (r > 0 && abs(y - edgeT) <= tol)) cur = IDC_SIZENS; }
    else if (x > hw && y > hh) {
      cur = IDC_CROSS;
      int hdl;
      if (ChartHit(x, y, &hdl) >= 0) {
        static const LPCWSTR hc[8] = {IDC_SIZENWSE, IDC_SIZENS, IDC_SIZENESW, IDC_SIZEWE, IDC_SIZENWSE, IDC_SIZENS, IDC_SIZENESW, IDC_SIZEWE};
        cur = hdl >= 0 ? hc[hdl] : IDC_SIZEALL;
      } else {
        POINT pt = {x, y};
        for (auto& fb : filterBtns) if (PtInRect(&fb.first, pt)) cur = IDC_ARROW;
        if (PtInRect(&dvBtn, pt)) cur = IDC_ARROW;
      }
      // comment under the mouse
      uint64_t key = ~0ull;
      if (!s.comments.empty()) {
        int r, c;
        RowAt(y, r);
        ColAt(x, c);
        if (const Merge* mg = s.MergeAt(r, c)) { r = mg->r1; c = mg->c1; }
        if (s.comments.count(CellKey(r, c))) key = CellKey(r, c);
      }
      if (key != hoverComment) { hoverComment = key; InvalidateRect(grid, nullptr, FALSE); }
      if (!trackingLeave) { TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, grid, 0}; TrackMouseEvent(&tme); trackingLeave = true; }
    }
    SetCursor(LoadCursor(nullptr, cur));
    return;
  }
  if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) {
    if (editing) CommitEdit(0, 0);
    SetFocus(grid);
    bool shift = (wp & MK_SHIFT) != 0;
    if (y < hh && x < hw) { V().ancR = 0; V().ancC = 0; V().curR = kMaxRows - 1; V().curC = kMaxCols - 1; InvalidateRect(grid, nullptr, FALSE); return; }
    if (y < hh) {
      int c;
      ColAt(x, c);
      int edgeX = ColX(c) + Z(s.ColW(c));
      if (abs(x - edgeX) <= tol || (c > 0 && abs(x - ColX(c)) <= tol)) {
        if (abs(x - edgeX) > tol) c--;
        if (m == WM_LBUTTONDBLCLK) { Snapshot(); AutoFit(c); Changed(); InvalidateRect(grid, nullptr, FALSE); return; }
        Snapshot();
        dragMode = 2; dragIdx = c; dragStart = x; dragOrig = s.ColW(c);
        SetCapture(grid);
        return;
      }
      ViewState& v = V();
      if (!shift) { v.ancC = c; }
      v.ancR = 0;
      v.curC = c;
      v.curR = kMaxRows - 1;
      dragMode = 4;
      SetCapture(grid);
      InvalidateRect(grid, nullptr, FALSE);
      SyncFormulaBar();
      UpdateStatus();
      return;
    }
    if (x < hw) {
      int r;
      RowAt(y, r);
      int edgeY = RowY(r) + Z(s.RowH(r));
      if (abs(y - edgeY) <= tol || (r > 0 && abs(y - RowY(r)) <= tol)) {
        if (abs(y - edgeY) > tol) r--;
        Snapshot();
        dragMode = 3; dragIdx = r; dragStart = y; dragOrig = s.RowH(r);
        SetCapture(grid);
        return;
      }
      ViewState& v = V();
      if (!shift) v.ancR = r;
      v.ancC = 0;
      v.curR = r;
      v.curC = kMaxCols - 1;
      dragMode = 5;
      SetCapture(grid);
      InvalidateRect(grid, nullptr, FALSE);
      SyncFormulaBar();
      UpdateStatus();
      return;
    }
    POINT pt = {x, y};
    for (auto& fb : filterBtns)
      if (PtInRect(&fb.first, pt)) { if (m == WM_LBUTTONDOWN) FilterMenu(fb.second, fb.first); return; }
    if (PtInRect(&dvBtn, pt)) { if (m == WM_LBUTTONDOWN) DvPick(); return; }
    int hdl;
    int ci = ChartHit(x, y, &hdl);
    if (ci >= 0) {
      selChart = ci;
      InvalidateRect(grid, nullptr, FALSE);
      if (m == WM_LBUTTONDBLCLK) { ChartOptions(); return; }
      Chart& ch = s.charts[ci];
      s.ChartRect(ch, chartOrigX, chartOrigY);
      chartOrigW = ch.w;
      chartOrigH = ch.h;
      chartDownX = x;
      chartDownY = y;
      chartDrag = hdl >= 0 ? 2 + hdl : 1;
      chartMoved = false;
      Snapshot();
      dragMode = 10;
      SetCapture(grid);
      return;
    }
    if (selChart >= 0) { selChart = -1; InvalidateRect(grid, nullptr, FALSE); }
    int r, c;
    RowAt(y, r);
    ColAt(x, c);
    if (const Merge* mg = s.MergeAt(r, c)) { r = mg->r1; c = mg->c1; }
    if (m == WM_LBUTTONDBLCLK) { Select(r, c, false); BeginEdit(nullptr); return; }
    Select(r, c, shift);
    dragMode = 1;
    SetCapture(grid);
    return;
  }
  if (m == WM_LBUTTONUP) {
    if (dragMode == 10) {
      if (chartMoved) Changed();
      else if (!undo.empty()) undo.pop_back();
      chartDrag = 0;
    }
    if (dragMode == 3 && dragIdx >= 0 && s.rowH.count(dragIdx) && s.rowH[dragIdx] <= 0) { s.rowH.erase(dragIdx); s.hidRows.insert(dragIdx); }
    if (dragMode == 2 && dragIdx >= 0 && s.colW.count(dragIdx) && s.colW[dragIdx] <= 0) { s.colW.erase(dragIdx); s.hidCols.insert(dragIdx); }
    if (dragMode == 2 || dragMode == 3) Changed();
    if (dragMode) ReleaseCapture();
    if (dragMode == 1 || dragMode == 4 || dragMode == 5) { SyncFormulaBar(); UpdateUi(); UpdateScroll(); }
    dragMode = 0;
  }
  if (m == WM_RBUTTONDOWN) {
    SetFocus(grid);
    if (editing) CommitEdit(0, 0);
    POINT spt = {x, y};
    ClientToScreen(grid, &spt);
    int hdl;
    int ci = (x > hw && y > hh) ? ChartHit(x, y, &hdl) : -1;
    if (ci >= 0) {
      selChart = ci;
      InvalidateRect(grid, nullptr, FALSE);
      HMENU pm = CreatePopupMenu(), types = CreatePopupMenu();
      AppendMenuStr(types, S_CHART_COL, tr(L"Clustered Column", L"簇状柱形图"));
      AppendMenuStr(types, S_CHART_COL_STACK, tr(L"Stacked Column", L"堆积柱形图"));
      AppendMenuStr(types, S_CHART_BAR, tr(L"Bar", L"条形图"));
      AppendMenuStr(types, S_CHART_LINE, tr(L"Line", L"折线图"));
      AppendMenuStr(types, S_CHART_PIE, tr(L"Pie", L"饼图"));
      AppendMenuStr(types, S_CHART_AREA, tr(L"Area", L"面积图"));
      AppendMenuStr(types, S_CHART_SCATTER, tr(L"Scatter", L"散点图"));
      AppendMenuW(pm, MF_POPUP, (UINT_PTR)types, tr(L"Change Chart &Type", L"更改图表类型(&T)"));
      AppendMenuStr(pm, S_CHART_OPTIONS, tr(L"Chart &Options...", L"图表选项(&O)..."));
      AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
      AppendMenuStr(pm, S_CHART_FRONT, tr(L"Bring to &Front", L"置于顶层(&F)"));
      AppendMenuStr(pm, S_CHART_BACK, tr(L"Send to &Back", L"置于底层(&B)"));
      AppendMenuStr(pm, S_CHART_DELETE, tr(L"&Delete Chart", L"删除图表(&D)"));
      int cmd = TrackPopupMenu(pm, TPM_RIGHTBUTTON | TPM_RETURNCMD, spt.x, spt.y, 0, hwnd, nullptr);
      DestroyMenu(pm);
      if (cmd >= S_CHART_COL && cmd <= S_CHART_SCATTER) {
        static const int tt[] = {CH_COLUMN, CH_COLUMN, CH_COLUMN, CH_BAR, CH_BAR, CH_LINE, CH_LINE, CH_PIE, CH_AREA, CH_AREA, CH_SCATTER};
        static const int gg[] = {0, 1, 2, 0, 1, 0, 1, 0, 0, 1, 0};
        SetChartType(tt[cmd - S_CHART_COL], gg[cmd - S_CHART_COL]);
      } else if (cmd) Command(cmd, 0, nullptr);
      return;
    }
    if (selChart >= 0) { selChart = -1; InvalidateRect(grid, nullptr, FALSE); }
    ViewState& v = V();
    int sr1, sc1, sr2, sc2;
    SelRange(sr1, sc1, sr2, sc2);
    if (y < hh && x > hw) {  // column header
      int c;
      ColAt(x, c);
      if (!(c >= sc1 && c <= sc2 && sr1 == 0 && sr2 >= kMaxRows - 1)) { v.ancC = v.curC = c; v.ancR = 0; v.curR = kMaxRows - 1; InvalidateRect(grid, nullptr, FALSE); }
      HMENU pm = CreatePopupMenu();
      AppendMenuStr(pm, CMD_CUT, tr(L"Cu&t", L"剪切(&T)"));
      AppendMenuStr(pm, CMD_COPY, tr(L"&Copy", L"复制(&C)"));
      AppendMenuStr(pm, CMD_PASTE, tr(L"&Paste", L"粘贴(&P)"));
      AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
      AppendMenuStr(pm, S_INS_COL, tr(L"&Insert", L"插入(&I)"));
      AppendMenuStr(pm, S_DEL_COL, tr(L"&Delete", L"删除(&D)"));
      AppendMenuStr(pm, S_CLEAR, tr(L"Clear Co&ntents", L"清除内容(&N)"));
      AppendMenuStr(pm, S_NUMFMT_DLG, tr(L"&Format Cells...", L"设置单元格格式(&F)..."));
      AppendMenuStr(pm, S_COLW, tr(L"Column &Width...", L"列宽(&W)..."));
      AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
      AppendMenuStr(pm, S_HIDE_COLS, tr(L"&Hide", L"隐藏(&H)"));
      AppendMenuStr(pm, S_UNHIDE_COLS, tr(L"&Unhide", L"取消隐藏(&U)"));
      TrackPopupMenu(pm, TPM_RIGHTBUTTON, spt.x, spt.y, 0, hwnd, nullptr);
      DestroyMenu(pm);
      return;
    }
    if (x < hw && y > hh) {  // row header
      int r;
      RowAt(y, r);
      if (!(r >= sr1 && r <= sr2 && sc1 == 0 && sc2 >= kMaxCols - 1)) { v.ancR = v.curR = r; v.ancC = 0; v.curC = kMaxCols - 1; InvalidateRect(grid, nullptr, FALSE); }
      HMENU pm = CreatePopupMenu();
      AppendMenuStr(pm, CMD_CUT, tr(L"Cu&t", L"剪切(&T)"));
      AppendMenuStr(pm, CMD_COPY, tr(L"&Copy", L"复制(&C)"));
      AppendMenuStr(pm, CMD_PASTE, tr(L"&Paste", L"粘贴(&P)"));
      AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
      AppendMenuStr(pm, S_INS_ROW, tr(L"&Insert", L"插入(&I)"));
      AppendMenuStr(pm, S_DEL_ROW, tr(L"&Delete", L"删除(&D)"));
      AppendMenuStr(pm, S_CLEAR, tr(L"Clear Co&ntents", L"清除内容(&N)"));
      AppendMenuStr(pm, S_NUMFMT_DLG, tr(L"&Format Cells...", L"设置单元格格式(&F)..."));
      AppendMenuStr(pm, S_ROWH, tr(L"&Row Height...", L"行高(&R)..."));
      AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
      AppendMenuStr(pm, S_HIDE_ROWS, tr(L"&Hide", L"隐藏(&H)"));
      AppendMenuStr(pm, S_UNHIDE_ROWS, tr(L"&Unhide", L"取消隐藏(&U)"));
      TrackPopupMenu(pm, TPM_RIGHTBUTTON, spt.x, spt.y, 0, hwnd, nullptr);
      DestroyMenu(pm);
      return;
    }
    if (x > hw && y > hh) {  // select the clicked cell when it is outside the selection
      int r, c;
      RowAt(y, r);
      ColAt(x, c);
      if (!(r >= sr1 && r <= sr2 && c >= sc1 && c <= sc2)) Select(r, c, false);
    }
    bool hasComment = S().comments.count(CellKey(V().curR, V().curC)) != 0;
    HMENU pm = CreatePopupMenu();
    AppendMenuStr(pm, CMD_CUT, tr(L"Cu&t", L"剪切(&T)"));
    AppendMenuStr(pm, CMD_COPY, tr(L"&Copy", L"复制(&C)"));
    AppendMenuStr(pm, CMD_PASTE, tr(L"&Paste", L"粘贴(&P)"));
    AppendMenuStr(pm, S_PASTE_VALUES, tr(L"Paste &Values", L"粘贴值(&V)"));
    AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
    AppendMenuStr(pm, S_INS_ROW, tr(L"Insert Rows", L"插入行"));
    AppendMenuStr(pm, S_INS_COL, tr(L"Insert Columns", L"插入列"));
    AppendMenuStr(pm, S_DEL_ROW, tr(L"Delete Rows", L"删除行"));
    AppendMenuStr(pm, S_DEL_COL, tr(L"Delete Columns", L"删除列"));
    AppendMenuStr(pm, S_CLEAR, tr(L"Clear Contents", L"清除内容"));
    AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
    AppendMenuStr(pm, S_SORT_ASC, tr(L"Sort Ascending", L"升序排序"));
    AppendMenuStr(pm, S_SORT_DESC, tr(L"Sort Descending", L"降序排序"));
    AppendMenuStr(pm, S_FILTER, S().filter.on ? tr(L"Remove &Filter", L"取消筛选(&F)") : tr(L"&Filter", L"筛选(&F)"));
    AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
    AppendMenuStr(pm, S_COMMENT_NEW, hasComment ? tr(L"Edit Co&mment...", L"编辑批注(&M)...") : tr(L"Insert Co&mment...", L"插入批注(&M)..."));
    if (hasComment) {
      AppendMenuStr(pm, S_COMMENT_DEL, tr(L"Delete Comment", L"删除批注"));
      AppendMenuStr(pm, S_COMMENT_SHOW, tr(L"Show/Hide Comment", L"显示/隐藏批注"));
    }
    AppendMenuStr(pm, S_NUMFMT_DLG, tr(L"&Format Cells...", L"设置单元格格式(&F)..."));
    AppendMenuStr(pm, S_VALIDATION, tr(L"Data &Validation...", L"数据验证(&V)..."));
    if (S().ValidationAt(V().curR, V().curC) && S().ValidationAt(V().curR, V().curC)->type == DV_LIST) AppendMenuStr(pm, S_DV_PICK, tr(L"Pick From &List...", L"从下拉列表中选择(&L)..."));
    TrackPopupMenu(pm, TPM_RIGHTBUTTON, spt.x, spt.y, 0, hwnd, nullptr);
    DestroyMenu(pm);
  }
}

LRESULT CALLBACK SheetWnd::EditSub(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
  SheetWnd* w = (SheetWnd*)ref;
  if (m == WM_GETDLGCODE) return DLGC_WANTALLKEYS;
  if (m == WM_KEYDOWN) {
    if (id == 3) {  // name box: go to reference
      if (wp == VK_RETURN) {
        wchar_t b[64];
        GetWindowTextW(h, b, 64);
        int r1, c1, r2, c2;
        if (ParseRange(b, r1, c1, r2, c2)) { w->Select(r1, c1, false); w->V().curR = r2; w->V().curC = c2; InvalidateRect(w->grid, nullptr, FALSE); }
        SetFocus(w->grid);
        return 0;
      }
      if (wp == VK_ESCAPE) { w->SyncFormulaBar(); SetFocus(w->grid); return 0; }
    } else {
      bool shift = GetKeyState(VK_SHIFT) < 0;
      if (wp == VK_RETURN && GetKeyState(VK_MENU) >= 0) { w->CommitEdit(shift ? -1 : 1, 0); return 0; }
      if (wp == VK_TAB) { w->CommitEdit(0, shift ? -1 : 1); return 0; }
      if (wp == VK_ESCAPE) { w->CancelEdit(); return 0; }
      if (id == 1 && w->editFromTyping && (wp == VK_UP || wp == VK_DOWN || wp == VK_LEFT || wp == VK_RIGHT)) {
        w->CommitEdit(wp == VK_UP ? -1 : wp == VK_DOWN ? 1 : 0, wp == VK_LEFT ? -1 : wp == VK_RIGHT ? 1 : 0);
        return 0;
      }
    }
  }
  if (m == WM_CHAR && (wp == L'\r' || wp == L'\t' || wp == 27)) return 0;
  if (m == WM_KILLFOCUS && id == 2 && w->editing && w->editInFx) {
    // leaving the formula bar without Enter keeps the edit (commit when clicking elsewhere)
    HWND to = (HWND)wp;
    if (to != w->editor) w->CommitEdit(0, 0);
  }
  return DefSubclassProc(h, m, wp, lp);
}

LRESULT CALLBACK SheetWnd::GridProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  SheetWnd* w = (SheetWnd*)GetWindowLongPtrW(h, GWLP_USERDATA);
  if (m == WM_NCCREATE) {
    w = (SheetWnd*)((CREATESTRUCTW*)lp)->lpCreateParams;
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w);
  }
  if (!w) return DefWindowProcW(h, m, wp, lp);
  switch (m) {
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      RECT rc;
      GetClientRect(h, &rc);
      HDC mdc = CreateCompatibleDC(dc);
      HBITMAP bmp = CreateCompatibleBitmap(dc, std::max<LONG>(1, rc.right), std::max<LONG>(1, rc.bottom));
      HGDIOBJ ob = SelectObject(mdc, bmp);
      w->PaintGrid(mdc);
      BitBlt(dc, 0, 0, rc.right, rc.bottom, mdc, 0, 0, SRCCOPY);
      SelectObject(mdc, ob);
      DeleteObject(bmp);
      DeleteDC(mdc);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: w->UpdateScroll(); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_VSCROLL: w->OnScroll(SB_VERT, LOWORD(wp)); return 0;
    case WM_HSCROLL: w->OnScroll(SB_HORZ, LOWORD(wp)); return 0;
    case WM_MOUSEWHEEL: {
      int d = GET_WHEEL_DELTA_WPARAM(wp);
      if (GetKeyState(VK_CONTROL) < 0) { w->ZoomTo(w->zoom + (d > 0 ? 10 : -10)); return 0; }
      ViewState& v = w->V();
      v.top = std::max(w->S().freezeRows, v.top - d / 40);
      if (w->editing) w->CommitEdit(0, 0);
      w->UpdateScroll();
      InvalidateRect(h, nullptr, FALSE);
      return 0;
    }
    case WM_MOUSEHWHEEL: {
      int d = GET_WHEEL_DELTA_WPARAM(wp);
      ViewState& v = w->V();
      v.left = std::max(w->S().freezeCols, v.left + d / 60);
      w->UpdateScroll();
      InvalidateRect(h, nullptr, FALSE);
      return 0;
    }
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_MOUSEMOVE: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN:
      w->GridMouse(m, wp, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      return 0;
    case WM_SETCURSOR: if (LOWORD(lp) == HTCLIENT) return TRUE; break;
    case WM_GETDLGCODE: return DLGC_WANTALLKEYS | DLGC_WANTCHARS;
    case WM_KEYDOWN: if (w->GridKey(wp)) return 0; break;
    case WM_MOUSELEAVE:
      w->trackingLeave = false;
      if (w->hoverComment != ~0ull) { w->hoverComment = ~0ull; InvalidateRect(h, nullptr, FALSE); }
      return 0;
    case WM_SYSKEYDOWN:
      if (wp == VK_DOWN) { w->AltDown(); return 0; }
      break;
    case WM_CHAR:
      if (wp >= 32 && GetKeyState(VK_CONTROL) >= 0) { std::wstring s(1, (wchar_t)wp); w->BeginEdit(&s); return 0; }
      return 0;
    case WM_IME_STARTCOMPOSITION: {
      // start an empty in-cell editor so the IME composes into it
      std::wstring e;
      w->BeginEdit(&e);
      return 0;
    }
    case WM_COMMAND: return SendMessageW(w->hwnd, m, wp, lp);
    case WM_CTLCOLOREDIT: return DefWindowProcW(h, m, wp, lp);
  }
  return DefWindowProcW(h, m, wp, lp);
}

LRESULT CALLBACK SheetWnd::TabsProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  SheetWnd* w = (SheetWnd*)GetWindowLongPtrW(h, GWLP_USERDATA);
  if (m == WM_NCCREATE) {
    w = (SheetWnd*)((CREATESTRUCTW*)lp)->lpCreateParams;
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w);
  }
  if (!w) return DefWindowProcW(h, m, wp, lp);
  switch (m) {
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      RECT rc;
      GetClientRect(h, &rc);
      HDC mdc = CreateCompatibleDC(dc);
      HBITMAP bmp = CreateCompatibleBitmap(dc, std::max<LONG>(1, rc.right), std::max<LONG>(1, rc.bottom));
      HGDIOBJ ob = SelectObject(mdc, bmp);
      w->PaintTabs(mdc);
      BitBlt(dc, 0, 0, rc.right, rc.bottom, mdc, 0, 0, SRCCOPY);
      SelectObject(mdc, ob);
      DeleteObject(bmp);
      DeleteDC(mdc);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: {
      POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      if (PtInRect(&w->addTabRect, p)) { if (m == WM_LBUTTONDOWN) w->AddSheet(); return 0; }
      for (size_t i = 0; i < w->tabRects.size(); i++)
        if (PtInRect(&w->tabRects[i], p)) {
          w->SwitchSheet((int)i);
          if (m == WM_LBUTTONDBLCLK) w->RenameSheet();
          if (m == WM_RBUTTONDOWN) {
            HMENU pm = CreatePopupMenu();
            AppendMenuStr(pm, S_INS_SHEET, tr(L"&Insert Sheet", L"插入工作表(&I)"));
            AppendMenuStr(pm, S_REN_SHEET, tr(L"&Rename...", L"重命名(&R)..."));
            AppendMenuStr(pm, S_DEL_SHEET, tr(L"&Delete", L"删除(&D)"));
            AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(pm, MF_POPUP, (UINT_PTR)w->TabColorMenu(), tr(L"&Tab Color", L"工作表标签颜色(&T)"));
            ClientToScreen(h, &p);
            TrackPopupMenu(pm, TPM_RIGHTBUTTON, p.x, p.y, 0, w->hwnd, nullptr);
            DestroyMenu(pm);
          }
          return 0;
        }
      return 0;
    }
  }
  return DefWindowProcW(h, m, wp, lp);
}

LRESULT CALLBACK SheetWnd::Proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  SheetWnd* w = (SheetWnd*)GetWindowLongPtrW(h, GWLP_USERDATA);
  if (m == WM_NCCREATE) {
    w = (SheetWnd*)((CREATESTRUCTW*)lp)->lpCreateParams;
    w->hwnd = h;
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w);
  }
  if (!w) return DefWindowProcW(h, m, wp, lp);
  switch (m) {
    case WM_CREATE: if (!w->headless) WindowOpened(); return 0;
    case WM_SIZE: if (w->grid) w->Layout(); return 0;
    case WM_SETFOCUS: if (w->grid) SetFocus(w->grid); return 0;
    case WM_COMMAND: w->Command(LOWORD(wp), HIWORD(wp), (HWND)lp); return 0;
    case WM_CTLCOLORSTATIC: SetBkMode((HDC)wp, TRANSPARENT); SetTextColor((HDC)wp, Pal().textDim); return (LRESULT)CachedBrush(Pal().chrome);
    case WM_DROPFILES: {
      wchar_t f[MAX_PATH * 2];
      HDROP d = (HDROP)wp;
      UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
      for (UINT i = 0; i < n; i++) if (DragQueryFileW(d, i, f, MAX_PATH * 2)) OpenAny(f, h);
      DragFinish(d);
      return 0;
    }
    case WM_CLOSE:
      if (!w->headless && !w->ConfirmClose()) return 0;
      DestroyWindow(h);
      return 0;
    case WM_DESTROY: {
      bool hl = w->headless;
      SetWindowLongPtrW(h, GWLP_USERDATA, 0);
      SetWindowLongPtrW(w->grid, GWLP_USERDATA, 0);
      SetWindowLongPtrW(w->tabs, GWLP_USERDATA, 0);
      if (w->findDlg && IsWindow(w->findDlg)) { HWND fd = w->findDlg; w->findDlg = nullptr; w->findDlgObj->onDestroy = nullptr; DestroyWindow(fd); }
      w->ClearFonts();
      RemoveWindowSubclass(w->editor, EditSub, 1);
      RemoveWindowSubclass(w->fxEdit, EditSub, 2);
      RemoveWindowSubclass(w->nameBox, EditSub, 3);
      delete w;
      if (!hl) WindowClosed();
      return 0;
    }
  }
  return DefWindowProcW(h, m, wp, lp);
}

void RegisterSheet() {
  static bool done = false;
  if (done) return;
  WNDCLASSEXW wc = {sizeof(wc)};
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.lpfnWndProc = SheetWnd::Proc;
  wc.lpszClassName = kSheetClass;
  wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
  RegisterClassExW(&wc);
  wc.lpfnWndProc = SheetWnd::GridProc;
  wc.lpszClassName = kGridClass;
  wc.hbrBackground = nullptr;
  wc.style = CS_DBLCLKS;
  wc.hCursor = nullptr;
  RegisterClassExW(&wc);
  wc.lpfnWndProc = SheetWnd::TabsProc;
  wc.lpszClassName = kTabsClass;
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  RegisterClassExW(&wc);
  done = true;
}

}  // namespace

HWND OpenSheet(const std::wstring& path) {
  RegisterSheet();
  SheetWnd* w = new SheetWnd();
  if (!w->Create(true)) { delete w; return nullptr; }
  HWND h = w->hwnd;
  ShowDocWindow(h);
  if (!path.empty() && !w->LoadFile(path)) { DestroyWindow(h); return nullptr; }
  w->UpdateScroll();
  w->SyncFormulaBar();
  w->UpdateStatus();
  w->UpdateUi();
  UpdateWindow(h);
  SetFocus(w->grid);
  return h;
}

int SheetConvert(const std::wstring& in, const std::wstring& out) {
  RegisterSheet();
  SheetWnd* w = new SheetWnd();
  if (!w->Create(false)) { delete w; return 2; }
  HWND h = w->hwnd;
  int rc = 0;
  if (!w->LoadFile(in)) rc = 3;
  else if (!w->SaveTo(out)) rc = 4;
  DestroyWindow(h);
  return rc;
}

}  // namespace qcsd
