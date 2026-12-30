// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// QCOM-SmartDesk Slides: presentation editor (normal view with thumbnails and notes, slide sorter),
// shapes / pictures / tables, transitions and animations; the slide show lives in show.cpp.
#include "slides.h"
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
#include <climits>
#include <set>

namespace qcsd {

enum {
  P_NEWSLIDE = 3000, P_NEW_TITLE, P_NEW_CONTENT, P_NEW_BLANK, P_NEW_SECTION, P_DUPSLIDE, P_DELSLIDE, P_UP, P_DOWN,
  P_TEXTBOX = 3020, P_RECT, P_ELLIPSE, P_ROUNDRECT, P_TRIANGLE, P_ARROW, P_LINE, P_PICTURE,
  P_BOLD = 3040, P_ITALIC, P_UNDER, P_COLOR, P_COLOR_PICK, P_FILL, P_FILL_PICK, P_NOFILL, P_LINECOL, P_NOLINE, P_ALEFT, P_ACENTER, P_ARIGHT,
  P_BULLETS, P_GROW, P_SHRINK, P_SIZE, P_FONT, P_FRONT, P_BACK, P_DELSHAPE, P_BG, P_BG_ALL, P_SHOW, P_SHOW_CUR, P_PNG, P_SIZE43, P_SIZE169,
  P_VTOP, P_VMID, P_VBOT,
  // transitions (P_TR_BASE + sl::TransType)
  P_TR_BASE = 3100,
  P_TDIR0 = 3120, P_TDIR1, P_TDIR2, P_TDIR3, P_TDUR, P_TAFTER_CHK, P_TAFTER, P_TCLICK, P_TALL, P_TPREVIEW, P_TOPTIONS,
  // animations
  P_AN_NONE = 3140, P_AN_APPEAR, P_AN_FADE, P_AN_FLY, P_AN_WIPE, P_AN_ZOOM, P_AX_APPEAR, P_AX_FADE, P_AX_FLY, P_AX_WIPE, P_AX_ZOOM,
  P_ADIR_T = 3160, P_ADIR_R, P_ADIR_B, P_ADIR_L, P_ASTART_CLICK, P_ASTART_WITH, P_ASTART_AFTER, P_ADUR, P_ADELAY, P_AEARLIER, P_ALATER, P_AREMOVE,
  P_APREVIEW, P_AOPTIONS, P_ASTART,
  // tables
  P_TABLE = 3200, P_TABLE_DLG, P_TBL_SIZE = 3210,  // + index into kTableSizes
  P_ROW_ABOVE = 3240, P_ROW_BELOW, P_COL_LEFT, P_COL_RIGHT, P_DEL_ROW, P_DEL_COL, P_DEL_TABLE, P_MERGE, P_UNMERGE, P_CELL_FILL, P_CELL_FILL_PICK,
  P_CELL_NOFILL, P_BORDER_ALL, P_BORDER_OUT, P_BORDER_NONE, P_HDR_ROW, P_BAND_ROW, P_FIRST_COL, P_LAST_ROW, P_TSTYLE, P_BORDERS,
  P_TSTYLE_BASE = 3270,
  // views / show
  P_NOTES = 3300, P_SORTER, P_NORMAL, P_PRESENTER, P_USE_PRESENTER,
  // shapes gallery: P_SHAPE_BASE + (int)sl::Kind
  P_SHAPE_BASE = 3320,
  // format
  P_GRAD = 3370, P_GRAD_NONE, P_GRAD_LIGHT, P_GRAD_DARK, P_GRAD_H, P_GRAD_V, P_GRAD_D, P_SHADOW, P_AUTOFIT_NONE, P_AUTOFIT_SHRINK, P_AUTOFIT_RESIZE,
  P_CROP, P_GROUP, P_UNGROUP, P_ALIGN_L, P_ALIGN_C, P_ALIGN_R, P_ALIGN_T, P_ALIGN_M, P_ALIGN_B, P_DIST_H, P_DIST_V, P_FORWARD, P_BACKWARD,
  P_ROT_R, P_ROT_L, P_FLIP_H, P_FLIP_V, P_ALIGN, P_ROTATE, P_AUTOFIT,
  P_SCHEME_BASE = 3420,
  P_BG_GRAD = 3440, P_BG_PIC, P_BG_RESET, P_HIDE_SLIDE, P_HIDE_BG, P_LINEW, P_ARRANGE_DUMMY_FRONT, P_DUPSLIDE_OR_SHAPE,
};

namespace {
using namespace sl;

const wchar_t* kSlidesClass = L"QCSDSlidesWnd";
const wchar_t* kCanvasClass = L"QCSDSlidesCanvas";
const wchar_t* kThumbClass = L"QCSDSlidesThumbs";
const UINT WM_SHOWEND = WM_APP + 41;

std::vector<Shape> g_shapeClip;

struct TblSize { int r, c; };
const TblSize kTableSizes[] = {{2, 2}, {2, 3}, {3, 3}, {3, 4}, {4, 4}, {4, 5}, {5, 5}, {6, 4}, {8, 5}, {10, 6}};

struct ShapeGallery { Kind k; const wchar_t* en; const wchar_t* zh; };
const ShapeGallery kShapes[] = {
    {Kind::Rect, L"Rectangle", L"矩形"}, {Kind::RoundRect, L"Rounded Rectangle", L"圆角矩形"}, {Kind::Ellipse, L"Oval", L"椭圆"},
    {Kind::Triangle, L"Triangle", L"三角形"}, {Kind::RtTriangle, L"Right Triangle", L"直角三角形"}, {Kind::Diamond, L"Diamond", L"菱形"},
    {Kind::Pentagon, L"Pentagon", L"五边形"}, {Kind::Hexagon, L"Hexagon", L"六边形"}, {Kind::Octagon, L"Octagon", L"八边形"},
    {Kind::Parallelogram, L"Parallelogram", L"平行四边形"}, {Kind::Trapezoid, L"Trapezoid", L"梯形"}, {Kind::Star5, L"Star: 5 Points", L"五角星"},
    {Kind::Star4, L"Star: 4 Points", L"四角星"}, {Kind::Heart, L"Heart", L"心形"}, {Kind::Plus, L"Cross", L"十字形"}, {Kind::Cloud, L"Cloud", L"云形"},
    {Kind::Arrow, L"Arrow: Right", L"右箭头"}, {Kind::LeftArrow, L"Arrow: Left", L"左箭头"}, {Kind::UpArrow, L"Arrow: Up", L"上箭头"},
    {Kind::DownArrow, L"Arrow: Down", L"下箭头"}, {Kind::LeftRightArrow, L"Arrow: Left-Right", L"左右箭头"}, {Kind::Chevron, L"Chevron", L"燕尾形"},
    {Kind::HomePlate, L"Arrow: Pentagon", L"箭头：五边形"}, {Kind::WedgeRect, L"Speech Bubble: Rectangle", L"对话气泡：矩形"},
    {Kind::WedgeRoundRect, L"Speech Bubble: Rounded Rectangle", L"对话气泡：圆角矩形"}, {Kind::WedgeEllipse, L"Speech Bubble: Oval", L"对话气泡：椭圆形"},
    {Kind::Line, L"Line", L"直线"},
};

struct TransInfo { int type; const wchar_t* glyph; const wchar_t* en; const wchar_t* zh; };
const TransInfo kTrans[] = {
    {TR_NONE, L"\u2715", L"None", L"无"}, {TR_CUT, L"\u2702", L"Cut", L"切出"}, {TR_FADE, L"\u25D0", L"Fade", L"淡入/淡出"}, {TR_PUSH, L"\u21C6", L"Push", L"推入"},
    {TR_WIPE, L"\u25A4", L"Wipe", L"擦除"}, {TR_SPLIT, L"\u21FF", L"Split", L"分割"}, {TR_COVER, L"\u25A3", L"Cover", L"覆盖"},
    {TR_UNCOVER, L"\u25A2", L"Uncover", L"揭开"}, {TR_ZOOM, L"\u2295", L"Zoom", L"缩放"},
};

double Rad(int rot) { return rot / 60000.0 * 3.14159265358979 / 180.0; }

void MoveShape(Shape& s, long long dx, long long dy) {
  s.x += dx;
  s.y += dy;
  for (auto& k : s.kids) MoveShape(k, dx, dy);
}
// Maps a shape (and its children) from the box o to the box n.
void MapShape(Shape& s, double ox, double oy, double ow, double oh, double nx, double ny, double nw, double nh) {
  double kx = ow > 0 ? nw / ow : 1, ky = oh > 0 ? nh / oh : 1;
  s.x = (long long)llround(nx + (s.x - ox) * kx);
  s.y = (long long)llround(ny + (s.y - oy) * ky);
  s.cx = (long long)llround(s.cx * kx);
  s.cy = (long long)llround(s.cy * ky);
  if (s.kind == Kind::Table) {
    for (auto& c : s.table.cols) c = (long long)llround(c * kx);
    for (auto& r : s.table.rows) r = (long long)llround(r * ky);
  }
  for (auto& k : s.kids) MapShape(k, ox, oy, ow, oh, nx, ny, nw, nh);
}
void Bounds(Shape& g) {
  if (g.kids.empty()) return;
  long long l = LLONG_MAX, t = LLONG_MAX, r = LLONG_MIN, b = LLONG_MIN;
  for (auto& k : g.kids) { l = std::min(l, k.x); t = std::min(t, k.y); r = std::max(r, k.x + k.cx); b = std::max(b, k.y + k.cy); }
  g.x = l; g.y = t; g.cx = r - l; g.cy = b - t;
}
void AssignIds(Slide& s, Shape& sh) {
  sh.id = NextShapeId(s) + 1000;  // provisional; made unique below
  std::set<int> used;
  std::function<void(const std::vector<Shape>&)> walk = [&](const std::vector<Shape>& v) { for (auto& x : v) { used.insert(x.id); walk(x.kids); } };
  walk(s.shapes);
  int n = NextShapeId(s);
  std::function<void(Shape&)> give = [&](Shape& x) { while (used.count(n)) n++; x.id = n; used.insert(n); for (auto& k : x.kids) give(k); };
  give(sh);
}

struct DeckPages;

struct SlidesWnd {
  HWND hwnd = nullptr, canvas = nullptr, thumbs = nullptr, status = nullptr, editor = nullptr, sizeCombo = nullptr, fontCombo = nullptr, show = nullptr;
  HWND notesEdit = nullptr, tdurEdit = nullptr, tafterEdit = nullptr, adurEdit = nullptr, adelayEdit = nullptr;
  Frame frame;
  Ribbon& rb = frame.rb;
  Deck deck;
  std::wstring path;
  bool modified = false, headless = false;
  int cur = 0, sel = -1;
  std::vector<int> sels;  // selected shapes (sel is the primary one)
  std::vector<Deck> undo, redo;
  // interaction
  int drag = 0;  // 1 move, 2 resize, 3 rotate, 4 cell range, 5 rubber band, 6 sorter drag, 7 column border
  int handle = -1;
  POINT dragStart = {}, dragNow = {};
  Shape dragOrig;
  std::vector<Shape> dragOrigs;
  bool editing = false;
  int thumbScroll = 0, sorterScroll = 0;
  COLORREF fontColor = RGB(192, 0, 0), fillColor = RGB(68, 114, 196), cellColor = RGB(255, 242, 204);
  bool updatingUi = false;
  bool showNotes = true, sorter = false, cropMode = false, notesDirty = false;
  int animTab = -1, tableTab = -1, lastTab = -1;
  // table cell selection (of the selected table)
  int cr0 = -1, cc0 = -1, cr1 = -1, cc1 = -1;
  bool editCell = false;
  int sorterDrop = -1;
  int lastAnim = -1;  // index into S().anims of the effect the Animations tab edits

  std::wstring Title() {
    std::wstring n = path.empty() ? tr(L"Presentation1", L"演示文稿1") : FileName(path);
    return (modified ? L"* " : L"") + n + L" - QCOM-SmartDesk Slides";
  }
  void UpdateTitle() { if (hwnd) SetWindowTextW(hwnd, Title().c_str()); }
  // Autofit (shrink text / resize shape / table rows) of the selection; run after edits of text,
  // formatting or size only, so that moving a shape never re-lays out imported text.
  void FitSel() {
    for (int i : sels) if (i >= 0 && i < (int)S().shapes.size()) AutoFit(deck, S().shapes[i]);
  }
  void Changed() {
    modified = true;
    UpdateTitle();
    if (canvas) InvalidateRect(canvas, nullptr, FALSE);
    if (thumbs) InvalidateRect(thumbs, nullptr, FALSE);
    UpdateStatus();
  }
  void Snapshot() {
    undo.push_back(deck);
    if (undo.size() > 40) undo.erase(undo.begin());
    redo.clear();
  }
  Slide& S() { return deck.slides[cur]; }
  Shape* Sel() { return (sel >= 0 && sel < (int)S().shapes.size()) ? &S().shapes[sel] : nullptr; }
  Shape* SelTable() { Shape* s = Sel(); return s && s->kind == Kind::Table && sels.size() == 1 ? s : nullptr; }
  bool IsSel(int i) { return std::find(sels.begin(), sels.end(), i) != sels.end(); }
  void SetSel(int i) {
    sel = i;
    sels.clear();
    if (i >= 0) sels.push_back(i);
    cr0 = cc0 = cr1 = cc1 = -1;
    cropMode = false;
    lastAnim = -1;
    if (i >= 0) for (int k = (int)S().anims.size() - 1; k >= 0; k--) if (S().anims[k].spid == S().shapes[i].id) { lastAnim = k; break; }
  }
  void ToggleSel(int i) {
    auto it = std::find(sels.begin(), sels.end(), i);
    if (it != sels.end()) { sels.erase(it); sel = sels.empty() ? -1 : sels.back(); }
    else { sels.push_back(i); sel = i; }
    cr0 = cc0 = cr1 = cc1 = -1;
    cropMode = false;
  }
  void ClearSel() { SetSel(-1); }

  RECT SlideRect() {
    RECT rc;
    GetClientRect(canvas, &rc);
    int m = Sc(hwnd, 28);
    double aw = std::max(10L, rc.right - 2 * m), ah = std::max(10L, rc.bottom - 2 * m);
    double ar = (double)deck.cx / deck.cy;
    double w = aw, h = aw / ar;
    if (h > ah) { h = ah; w = ah * ar; }
    RECT r;
    r.left = (LONG)((rc.right - w) / 2);
    r.top = (LONG)((rc.bottom - h) / 2);
    r.right = r.left + (LONG)w;
    r.bottom = r.top + (LONG)h;
    return r;
  }
  double Scale() { RECT r = SlideRect(); return (r.right - r.left) / (double)deck.cx; }
  RECT ShapeRect(const Shape& sh) {
    RECT r = SlideRect();
    double sc = Scale();
    return {r.left + (LONG)(sh.x * sc), r.top + (LONG)(sh.y * sc), r.left + (LONG)((sh.x + sh.cx) * sc), r.top + (LONG)((sh.y + sh.cy) * sc)};
  }
  // screen point -> the shape's unrotated frame
  POINT Unrotate(const Shape& sh, POINT p) {
    if (!sh.rot) return p;
    RECT r = ShapeRect(sh);
    double cx = (r.left + r.right) / 2.0, cy = (r.top + r.bottom) / 2.0, a = -Rad(sh.rot);
    double dx = p.x - cx, dy = p.y - cy;
    return {(LONG)llround(cx + dx * cos(a) - dy * sin(a)), (LONG)llround(cy + dx * sin(a) + dy * cos(a))};
  }
  POINT Rotate(const Shape& sh, POINT p) {
    if (!sh.rot) return p;
    RECT r = ShapeRect(sh);
    double cx = (r.left + r.right) / 2.0, cy = (r.top + r.bottom) / 2.0, a = Rad(sh.rot);
    double dx = p.x - cx, dy = p.y - cy;
    return {(LONG)llround(cx + dx * cos(a) - dy * sin(a)), (LONG)llround(cy + dx * sin(a) + dy * cos(a))};
  }
  void Handles(const Shape& sh, POINT* p) {  // 8 resize handles + rotation handle (index 8)
    RECT r = ShapeRect(sh);
    LONG mx = (r.left + r.right) / 2, my = (r.top + r.bottom) / 2;
    POINT h[9] = {{r.left, r.top}, {mx, r.top}, {r.right, r.top}, {r.right, my}, {r.right, r.bottom}, {mx, r.bottom}, {r.left, r.bottom}, {r.left, my}, {mx, r.top - Sc(hwnd, 22)}};
    for (int i = 0; i < 9; i++) p[i] = Rotate(sh, h[i]);
  }
  int HitHandle(POINT pt) {
    Shape* s = Sel();
    if (!s || sels.size() != 1) return -1;
    POINT hs[9];
    Handles(*s, hs);
    int tol = Sc(hwnd, 6);
    bool rotOk = s->kind != Kind::Table && s->kind != Kind::Line && !cropMode;
    for (int i = rotOk ? 8 : 7; i >= 0; i--)
      if (abs(hs[i].x - pt.x) <= tol && abs(hs[i].y - pt.y) <= tol) return i;
    return -1;
  }
  bool HitOne(const Shape& sh, POINT pt) {
    if (sh.kind == Kind::Group) {  // a group is hit through its members
      for (auto& k : sh.kids) if (HitOne(k, pt)) return true;
      return false;
    }
    RECT r = ShapeRect(sh);
    InflateRect(&r, Sc(hwnd, 3), Sc(hwnd, 3));
    POINT q = Unrotate(sh, pt);
    if (sh.kind == Kind::Line) {
      RECT b = ShapeRect(sh);
      double x1 = sh.flipH ? b.right : b.left, y1 = sh.flipV ? b.bottom : b.top, x2 = sh.flipH ? b.left : b.right, y2 = sh.flipV ? b.top : b.bottom;
      double len = std::max(1.0, hypot(x2 - x1, y2 - y1));
      double t = std::max(0.0, std::min(1.0, ((q.x - x1) * (x2 - x1) + (q.y - y1) * (y2 - y1)) / (len * len)));
      return hypot(q.x - (x1 + t * (x2 - x1)), q.y - (y1 + t * (y2 - y1))) <= Sc(hwnd, 5);
    }
    return PtInRect(&r, q) != 0;
  }
  int HitShape(POINT pt) {
    // topmost shape first
    for (int i = (int)S().shapes.size() - 1; i >= 0; i--)
      if (HitOne(S().shapes[i], pt)) return i;
    return -1;
  }
  bool CellAt(const Shape& t, POINT pt, int& r, int& c) {
    RECT sr = ShapeRect(t);
    double sc = Scale();
    long long ex = (long long)((pt.x - sr.left) / sc), ey = (long long)((pt.y - sr.top) / sc);
    long long y = 0;
    for (int i = 0; i < t.table.Rows(); i++) {
      long long x = 0;
      for (int j = 0; j < t.table.Cols(); j++) {
        if (ex >= x && ex < x + t.table.cols[j] && ey >= y && ey < y + t.table.rows[i]) {
          r = i; c = j;
          // covered cell -> its merge origin
          while (r > 0 && t.table.cells[r][c].vMerge) r--;
          while (c > 0 && t.table.cells[r][c].hMerge) c--;
          return true;
        }
        x += t.table.cols[j];
      }
      y += t.table.rows[i];
    }
    return false;
  }

  // ---------------------------------------------------------------- painting
  int AnimGroupOf(int animIdx) {  // 1-based click number (0 = automatic)
    int g = 0;
    for (int i = 0; i <= animIdx && i < (int)S().anims.size(); i++)
      if (S().anims[i].trigger == AT_CLICK) g++;
    return g;
  }

  void PaintCanvas(HDC dc) {
    RECT rc;
    GetClientRect(canvas, &rc);
    FillSolid(dc, rc, Pal().canvas);
    if (deck.slides.empty()) return;
    if (sorter) { PaintSorter(dc); return; }
    RECT sr = SlideRect();
    RECT shadow = {sr.left + 3, sr.top + 3, sr.right + 3, sr.bottom + 3};
    FillSolid(dc, shadow, IsDarkTheme() ? RGB(20, 20, 20) : RGB(200, 200, 204));
    RenderSlide(dc, deck, S(), sr, true);
    // dashed outline for empty text boxes so they can be found
    HPEN dash = CreatePen(PS_DOT, 1, RGB(160, 160, 160));
    HGDIOBJ op = SelectObject(dc, dash);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    for (auto& sh : S().shapes)
      if (sh.kind == Kind::Text && sh.line < 0 && !sh.rot) { RECT r = ShapeRect(sh); Rectangle(dc, r.left, r.top, r.right, r.bottom); }
    SelectObject(dc, op);
    DeleteObject(dash);
    // animation order badges (Animations tab)
    if (rb.CurrentTab() == animTab) {
      HFONT f = UiFont(Dpi(hwnd), 8);
      HGDIOBJ of = SelectObject(dc, f);
      SetBkMode(dc, TRANSPARENT);
      std::map<int, std::wstring> labels;
      for (int i = 0; i < (int)S().anims.size(); i++) {
        auto& l = labels[S().anims[i].spid];
        std::wstring n = std::to_wstring(AnimGroupOf(i));
        if (l.find(n) == std::wstring::npos) l += (l.empty() ? L"" : L",") + n;
      }
      for (auto& sh : S().shapes) {
        auto it = labels.find(sh.id);
        if (it == labels.end()) continue;
        RECT r = ShapeRect(sh);
        SIZE ts;
        GetTextExtentPoint32W(dc, it->second.c_str(), (int)it->second.size(), &ts);
        RECT b = {r.left - ts.cx - Sc(hwnd, 10), r.top, r.left - Sc(hwnd, 2), r.top + ts.cy + Sc(hwnd, 4)};
        FillSolid(dc, b, RGB(230, 230, 230));
        HPEN p = CreatePen(PS_SOLID, 1, RGB(120, 120, 120));
        HGDIOBJ o2 = SelectObject(dc, p);
        HGDIOBJ o3 = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, b.left, b.top, b.right, b.bottom);
        SelectObject(dc, o2);
        SelectObject(dc, o3);
        DeleteObject(p);
        SetTextColor(dc, RGB(30, 30, 30));
        DrawTextW(dc, it->second.c_str(), -1, &b, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      }
      SelectObject(dc, of);
      DeleteObject(f);
    }
    // selection
    for (int i : sels) {
      if (i < 0 || i >= (int)S().shapes.size()) continue;
      const Shape& s = S().shapes[i];
      bool primary = i == sel && sels.size() == 1;
      POINT hs[9];
      Handles(s, hs);
      HPEN p = CreatePen(cropMode && primary ? PS_DASH : PS_SOLID, Sc(hwnd, 1), cropMode && primary ? RGB(0, 0, 0) : RGB(43, 87, 154));
      HGDIOBJ o = SelectObject(dc, p);
      SelectObject(dc, GetStockObject(NULL_BRUSH));
      POINT box[5] = {hs[0], hs[2], hs[4], hs[6], hs[0]};
      Polyline(dc, box, 5);
      if (s.kind == Kind::Table && primary && cr0 >= 0) {
        // selected cell range
        int r0 = std::min(cr0, cr1), r1 = std::max(cr0, cr1), c0 = std::min(cc0, cc1), c1 = std::max(cc0, cc1);
        RECT a = CellRectEmu(s, r0, c0), b = CellRectEmu(s, r1, c1);
        RECT tr0 = ShapeRect(s);
        double sc = Scale();
        RECT cr = {tr0.left + (LONG)(a.left * sc), tr0.top + (LONG)(a.top * sc), tr0.left + (LONG)(b.right * sc), tr0.top + (LONG)(b.bottom * sc)};
        HPEN cp = CreatePen(PS_SOLID, Sc(hwnd, 2), RGB(43, 87, 154));
        SelectObject(dc, cp);
        Rectangle(dc, cr.left, cr.top, cr.right + 1, cr.bottom + 1);
        SelectObject(dc, p);
        DeleteObject(cp);
      }
      if (primary) {
        HBRUSH wb = CreateSolidBrush(RGB(255, 255, 255));
        SelectObject(dc, wb);
        int hsz = Sc(hwnd, 4);
        bool rotOk = s.kind != Kind::Table && s.kind != Kind::Line && !cropMode;
        int n = s.kind == Kind::Line ? 0 : 8;
        if (s.kind == Kind::Line) {
          POINT a = hs[s.flipH ? (s.flipV ? 4 : 2) : (s.flipV ? 6 : 0)], b = hs[s.flipH ? (s.flipV ? 0 : 6) : (s.flipV ? 2 : 4)];
          Ellipse(dc, a.x - hsz, a.y - hsz, a.x + hsz, a.y + hsz);
          Ellipse(dc, b.x - hsz, b.y - hsz, b.x + hsz, b.y + hsz);
        }
        for (int k = 0; k < n; k++) {
          if (cropMode) { HBRUSH bb = (HBRUSH)GetStockObject(BLACK_BRUSH); RECT q = {hs[k].x - hsz, hs[k].y - hsz, hs[k].x + hsz, hs[k].y + hsz}; FillRect(dc, &q, bb); }
          else Ellipse(dc, hs[k].x - hsz, hs[k].y - hsz, hs[k].x + hsz, hs[k].y + hsz);
        }
        if (rotOk) {
          MoveToEx(dc, hs[1].x, hs[1].y, nullptr);
          LineTo(dc, hs[8].x, hs[8].y);
          HBRUSH gb = CreateSolidBrush(RGB(255, 255, 255));
          SelectObject(dc, gb);
          Ellipse(dc, hs[8].x - hsz - 1, hs[8].y - hsz - 1, hs[8].x + hsz + 1, hs[8].y + hsz + 1);
          SelectObject(dc, wb);
          DeleteObject(gb);
        }
        SelectObject(dc, GetStockObject(NULL_BRUSH));
        DeleteObject(wb);
      }
      SelectObject(dc, o);
      DeleteObject(p);
    }
    if (drag == 5) {
      HPEN p = CreatePen(PS_DOT, 1, RGB(43, 87, 154));
      HGDIOBJ o = SelectObject(dc, p);
      SelectObject(dc, GetStockObject(NULL_BRUSH));
      Rectangle(dc, std::min(dragStart.x, dragNow.x), std::min(dragStart.y, dragNow.y), std::max(dragStart.x, dragNow.x), std::max(dragStart.y, dragNow.y));
      SelectObject(dc, o);
      DeleteObject(p);
    }
    SelectObject(dc, ob);
  }

  // ---- slide sorter
  int SorterCols() { RECT rc; GetClientRect(canvas, &rc); return std::max(1, (int)(rc.right - Sc(hwnd, 20)) / Sc(hwnd, 260)); }
  RECT SorterRect(int i) {
    RECT rc;
    GetClientRect(canvas, &rc);
    int cols = SorterCols();
    int cw = (rc.right - Sc(hwnd, 20)) / cols;
    int tw = cw - Sc(hwnd, 36), th = (int)(tw * deck.cy / (double)deck.cx);
    int x = Sc(hwnd, 10) + (i % cols) * cw + Sc(hwnd, 18), y = Sc(hwnd, 16) + (i / cols) * (th + Sc(hwnd, 40)) - sorterScroll;
    return {x, y, x + tw, y + th};
  }
  int SorterHit(POINT p, bool insertPos = false) {
    for (int i = 0; i < (int)deck.slides.size(); i++) {
      RECT r = SorterRect(i);
      RECT big = {r.left - Sc(hwnd, 18), r.top - Sc(hwnd, 10), r.right + Sc(hwnd, 18), r.bottom + Sc(hwnd, 30)};
      if (PtInRect(&big, p)) return insertPos && p.x > (r.left + r.right) / 2 ? i + 1 : i;
    }
    return insertPos ? (int)deck.slides.size() : -1;
  }
  void PaintSorter(HDC dc) {
    RECT rc;
    GetClientRect(canvas, &rc);
    HFONT f = UiFont(Dpi(hwnd), 9);
    HGDIOBJ of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    for (int i = 0; i < (int)deck.slides.size(); i++) {
      RECT r = SorterRect(i);
      if (r.bottom < 0 || r.top > rc.bottom) continue;
      if (i == cur) {
        RECT o = {r.left - Sc(hwnd, 4), r.top - Sc(hwnd, 4), r.right + Sc(hwnd, 4), r.bottom + Sc(hwnd, 4)};
        FillSolid(dc, o, RGB(196, 75, 37));
      }
      RenderSlide(dc, deck, deck.slides[i], r, false);
      if (deck.slides[i].hidden) {
        HPEN p = CreatePen(PS_SOLID, Sc(hwnd, 2), RGB(128, 128, 128));
        HGDIOBJ o = SelectObject(dc, p);
        MoveToEx(dc, r.left, r.top, nullptr); LineTo(dc, r.right, r.bottom);
        SelectObject(dc, o);
        DeleteObject(p);
      }
      SetTextColor(dc, Pal().text);
      RECT nr = {r.left, r.bottom + Sc(hwnd, 4), r.right, r.bottom + Sc(hwnd, 24)};
      std::wstring lab = std::to_wstring(i + 1);
      if (deck.slides[i].trans.type != TR_NONE) lab += L"   \u2605";
      if (!deck.slides[i].anims.empty()) lab += L"   \u2726";
      DrawTextW(dc, lab.c_str(), -1, &nr, DT_LEFT | DT_SINGLELINE);
    }
    if (drag == 6 && sorterDrop >= 0) {
      RECT r = SorterRect(std::min(sorterDrop, (int)deck.slides.size() - 1));
      int x = sorterDrop >= (int)deck.slides.size() ? r.right + Sc(hwnd, 9) : r.left - Sc(hwnd, 9);
      RECT bar = {x - Sc(hwnd, 2), r.top, x + Sc(hwnd, 2), r.bottom};
      FillSolid(dc, bar, RGB(196, 75, 37));
    }
    SelectObject(dc, of);
    DeleteObject(f);
  }

  int ThumbH() {
    RECT rc;
    GetClientRect(thumbs, &rc);
    int w = rc.right - Sc(hwnd, 40);
    return (int)(w * deck.cy / (double)deck.cx) + Sc(hwnd, 16);
  }
  RECT ThumbRect(int i) {
    RECT rc;
    GetClientRect(thumbs, &rc);
    int th = ThumbH();
    int y = Sc(hwnd, 10) + i * th - thumbScroll;
    return {Sc(hwnd, 28), y, rc.right - Sc(hwnd, 12), y + th - Sc(hwnd, 16)};
  }
  void PaintThumbs(HDC dc) {
    RECT rc;
    GetClientRect(thumbs, &rc);
    FillSolid(dc, rc, Pal().ribbon);
    HFONT f = UiFont(Dpi(hwnd), 9);
    HGDIOBJ of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    for (int i = 0; i < (int)deck.slides.size(); i++) {
      RECT r = ThumbRect(i);
      if (r.bottom < 0 || r.top > rc.bottom) continue;
      if (i == cur) {
        RECT o = {r.left - Sc(hwnd, 3), r.top - Sc(hwnd, 3), r.right + Sc(hwnd, 3), r.bottom + Sc(hwnd, 3)};
        HBRUSH ob = CreateSolidBrush(RGB(196, 75, 37));
        FillRect(dc, &o, ob);
        DeleteObject(ob);
      }
      RenderSlide(dc, deck, deck.slides[i], r, false);
      RECT nr = {0, r.top, r.left - Sc(hwnd, 4), r.top + Sc(hwnd, 18)};
      SetTextColor(dc, Pal().textDim);
      DrawTextW(dc, std::to_wstring(i + 1).c_str(), -1, &nr, DT_RIGHT | DT_SINGLELINE);
      if (deck.slides[i].trans.type != TR_NONE || !deck.slides[i].anims.empty()) {
        RECT sr2 = {0, r.top + Sc(hwnd, 18), r.left - Sc(hwnd, 4), r.top + Sc(hwnd, 36)};
        DrawTextW(dc, L"\u2605", -1, &sr2, DT_RIGHT | DT_SINGLELINE);
      }
    }
    SelectObject(dc, of);
    DeleteObject(f);
  }

  void UpdateStatus() {
    if (!status) return;
    std::wstring s = Fmt(tr(L"Slide %d of %d", L"幻灯片 第 %d 张，共 %d 张"), cur + 1, (int)deck.slides.size());
    if (sorter) s += tr(L"   Slide Sorter", L"   幻灯片浏览");
    SendMessageW(status, SB_SETTEXTW, 0, (LPARAM)s.c_str());
    std::wstring sz = Fmt(L"%.2f x %.2f in", deck.cx / 914400.0, deck.cy / 914400.0);
    SendMessageW(status, SB_SETTEXTW, 1, (LPARAM)sz.c_str());
  }
  const TextRun* FirstRun() {
    Shape* s = Sel();
    if (!s) return nullptr;
    if (s->kind == Kind::Table) {
      if (s->table.cells.empty()) return nullptr;
      int r = cr0 >= 0 ? std::min(cr0, cr1) : 0, c = cc0 >= 0 ? std::min(cc0, cc1) : 0;
      const TableCell& cell = s->table.cells[r][c];
      return (!cell.paras.empty() && !cell.paras[0].runs.empty()) ? &cell.paras[0].runs[0] : nullptr;
    }
    return (!s->paras.empty() && !s->paras[0].runs.empty()) ? &s->paras[0].runs[0] : nullptr;
  }
  void SetEditText(HWND e, const std::wstring& t) {
    if (!e || GetFocus() == e) return;
    SetWindowTextW(e, t.c_str());
  }
  static std::wstring Secs(int ms) { std::wstring s = Fmt(L"%.2f", ms / 1000.0); return s; }
  void UpdateUi() {
    if (headless) return;
    updatingUi = true;
    Shape* s = Sel();
    const TextRun* r = FirstRun();
    rb.SetChecked(P_BOLD, r && r->b);
    rb.SetChecked(P_ITALIC, r && r->i);
    rb.SetChecked(P_UNDER, r && r->u);
    int al = s && !s->paras.empty() ? s->paras[0].align : -1;
    rb.SetChecked(P_ALEFT, al == 0);
    rb.SetChecked(P_ACENTER, al == 1);
    rb.SetChecked(P_ARIGHT, al == 2);
    rb.SetChecked(P_BULLETS, s && !s->paras.empty() && s->paras[0].bullet);
    rb.SetChecked(P_VTOP, s && s->anchor == 0);
    rb.SetChecked(P_VMID, s && s->anchor == 1);
    rb.SetChecked(P_VBOT, s && s->anchor == 2);
    rb.SetChecked(P_SIZE169, deck.cx * 9 == deck.cy * 16);
    rb.SetChecked(P_SIZE43, deck.cx * 3 == deck.cy * 4);
    rb.SetChecked(P_SHADOW, s && s->shadow);
    rb.SetChecked(P_AUTOFIT_NONE, s && s->autofit == 0);
    rb.SetChecked(P_AUTOFIT_SHRINK, s && s->autofit == 1);
    rb.SetChecked(P_AUTOFIT_RESIZE, s && s->autofit == 2);
    rb.SetChecked(P_CROP, cropMode);
    rb.SetChecked(P_NOTES, showNotes);
    rb.SetChecked(P_SORTER, sorter);
    rb.SetChecked(P_NORMAL, !sorter);
    rb.SetChecked(P_USE_PRESENTER, GetSettingInt(L"SlidesPresenter", 1) != 0);
    rb.SetChecked(P_HIDE_SLIDE, S().hidden);
    rb.SetChecked(P_HIDE_BG, S().hideMaster);
    // table
    Shape* t = SelTable();
    rb.SetChecked(P_HDR_ROW, t && t->table.firstRow);
    rb.SetChecked(P_BAND_ROW, t && t->table.bandRow);
    rb.SetChecked(P_FIRST_COL, t && t->table.firstCol);
    rb.SetChecked(P_LAST_ROW, t && t->table.lastRow);
    for (int i = 0; i < (int)TableStyles().size(); i++) rb.SetChecked(P_TSTYLE_BASE + i, t && t->table.styleId == TableStyles()[i].id);
    // transitions
    const Transition& tn = S().trans;
    for (auto& ti : kTrans) rb.SetChecked(P_TR_BASE + ti.type, tn.type == ti.type);
    for (int d = 0; d < 4; d++) rb.SetChecked(P_TDIR0 + d, tn.dir == d);
    rb.SetChecked(P_TCLICK, tn.advClick);
    rb.SetChecked(P_TAFTER_CHK, tn.advAfter >= 0);
    SetEditText(tdurEdit, Secs(tn.dur > 0 ? tn.dur : DefaultTransitionMs(tn.type)));
    SetEditText(tafterEdit, Secs(std::max(0, tn.advAfter)));
    // animations
    const Anim* a = CurAnim();
    int eff = a ? a->effect : 0;
    bool ex = a && a->exit;
    rb.SetChecked(P_AN_NONE, s && !a);
    rb.SetChecked(P_AN_APPEAR, a && !ex && eff == AE_APPEAR);
    rb.SetChecked(P_AN_FADE, a && !ex && eff == AE_FADE);
    rb.SetChecked(P_AN_FLY, a && !ex && eff == AE_FLY);
    rb.SetChecked(P_AN_WIPE, a && !ex && eff == AE_WIPE);
    rb.SetChecked(P_AN_ZOOM, a && !ex && eff == AE_ZOOM);
    rb.SetChecked(P_AX_APPEAR, a && ex && eff == AE_APPEAR);
    rb.SetChecked(P_AX_FADE, a && ex && eff == AE_FADE);
    rb.SetChecked(P_AX_FLY, a && ex && eff == AE_FLY);
    rb.SetChecked(P_AX_WIPE, a && ex && eff == AE_WIPE);
    rb.SetChecked(P_AX_ZOOM, a && ex && eff == AE_ZOOM);
    rb.SetChecked(P_ADIR_T, a && a->dir == 1);
    rb.SetChecked(P_ADIR_R, a && a->dir == 2);
    rb.SetChecked(P_ADIR_B, a && a->dir == 4);
    rb.SetChecked(P_ADIR_L, a && a->dir == 8);
    rb.SetChecked(P_ASTART_CLICK, a && a->trigger == AT_CLICK);
    rb.SetChecked(P_ASTART_WITH, a && a->trigger == AT_WITH);
    rb.SetChecked(P_ASTART_AFTER, a && a->trigger == AT_AFTER);
    SetEditText(adurEdit, a ? Secs(a->dur) : L"");
    SetEditText(adelayEdit, a ? Secs(a->delay) : L"");
    int size = s ? ((r && r->size) ? r->size : s->defSize) : 0;
    SetWindowTextW(sizeCombo, size ? Fmt(L"%g", size / 100.0).c_str() : L"");
    SetWindowTextW(fontCombo, s ? ((r && !r->font.empty()) ? r->font : (s->phType == 1 || s->phType == 3 ? deck.majorFont : deck.minorFont)).c_str() : L"");
    updatingUi = false;
  }

  void GoTo(int i) {
    if (deck.slides.empty()) return;
    if (editing) CommitText();
    CommitNotes();
    cur = std::max(0, std::min((int)deck.slides.size() - 1, i));
    ClearSel();
    RECT tr = ThumbRect(cur), rc;
    GetClientRect(thumbs, &rc);
    if (tr.top < 0) thumbScroll += tr.top - Sc(hwnd, 10);
    if (tr.bottom > rc.bottom) thumbScroll += tr.bottom - rc.bottom + Sc(hwnd, 10);
    thumbScroll = std::max(0, thumbScroll);
    if (notesEdit) { SetWindowTextW(notesEdit, S().notes.c_str()); notesDirty = false; }
    InvalidateRect(canvas, nullptr, FALSE);
    InvalidateRect(thumbs, nullptr, FALSE);
    UpdateStatus();
    UpdateUi();
  }

  // ---------------------------------------------------------------- notes
  void CommitNotes() {
    if (!notesEdit || !notesDirty || deck.slides.empty()) return;
    notesDirty = false;
    int n = GetWindowTextLengthW(notesEdit);
    std::wstring t(n + 1, 0);
    GetWindowTextW(notesEdit, &t[0], n + 1);
    t.resize(n);
    if (t == S().notes) return;
    Snapshot();
    S().notes = t;
    modified = true;
    UpdateTitle();
  }

  // ---------------------------------------------------------------- text editing
  RECT EditRect(Shape& s) {
    if (s.kind == Kind::Table && cr0 >= 0) {
      RECT c = CellRectEmu(s, cr0, cc0);
      RECT tr0 = ShapeRect(s);
      double sc = Scale();
      return {tr0.left + (LONG)(c.left * sc), tr0.top + (LONG)(c.top * sc), tr0.left + (LONG)(c.right * sc), tr0.top + (LONG)(c.bottom * sc)};
    }
    return ShapeRect(s);
  }
  std::vector<TextPara>* EditParas(Shape& s) {
    if (s.kind == Kind::Table) {
      if (cr0 < 0) { cr0 = cr1 = 0; cc0 = cc1 = 0; }
      return &s.table.cells[cr0][cc0].paras;
    }
    return &s.paras;
  }
  void BeginText(const wchar_t* append) {
    Shape* s = Sel();
    if (!s || sels.size() != 1 || s->kind == Kind::Picture || s->kind == Kind::Line || s->kind == Kind::Group) return;
    if (s->kind == Kind::Table && cr0 < 0) { cr0 = cr1 = 0; cc0 = cc1 = 0; }
    if (s->kind == Kind::Table) { cr1 = cr0; cc1 = cc0; }
    editCell = s->kind == Kind::Table;
    editing = true;
    RECT r = EditRect(*s);
    int minH = Sc(hwnd, 40);
    if (r.bottom - r.top < minH) r.bottom = r.top + minH;
    if (r.right - r.left < Sc(hwnd, 80)) r.right = r.left + Sc(hwnd, 80);
    std::vector<TextPara>& ps = *EditParas(*s);
    int defSize = editCell ? 1800 : s->defSize;
    int size = defSize;
    if (!ps.empty() && !ps[0].runs.empty() && ps[0].runs[0].size) size = ps[0].runs[0].size;
    std::wstring face = (!ps.empty() && !ps[0].runs.empty() && !ps[0].runs[0].font.empty()) ? ps[0].runs[0].font
                        : (s->phType == 1 || s->phType == 3) ? deck.majorFont : deck.minorFont;
    HFONT f = CreateFontW(-FontPx((int)(size * (editCell ? 1.0 : s->fontScale)), Scale()), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face.c_str());
    HFONT old = (HFONT)SendMessageW(editor, WM_GETFONT, 0, 0);
    SendMessageW(editor, WM_SETFONT, (WPARAM)f, FALSE);
    if (old) DeleteObject(old);
    std::wstring text;
    for (size_t i = 0; i < ps.size(); i++) {
      if (i) text += L"\r\n";
      for (auto& run : ps[i].runs) for (wchar_t c : run.text) text += (c == L'\v') ? std::wstring(L"\r\n") : std::wstring(1, c);
    }
    if (append) text += append;
    int align = ps.empty() ? 0 : ps[0].align;
    LONG_PTR st = GetWindowLongPtrW(editor, GWL_STYLE) & ~(ES_CENTER | ES_RIGHT);
    st |= align == 1 ? ES_CENTER : align == 2 ? ES_RIGHT : 0;
    SetWindowLongPtrW(editor, GWL_STYLE, st);
    SetWindowTextW(editor, text.c_str());
    SetWindowPos(editor, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_SHOWWINDOW | SWP_FRAMECHANGED);
    SetFocus(editor);
    SendMessageW(editor, EM_SETSEL, text.size(), text.size());
    InvalidateRect(canvas, nullptr, FALSE);
  }
  // Return focus to the canvas unless it already moved elsewhere (e.g. the user clicked the font size box).
  void FocusCanvas() {
    HWND f = GetFocus();
    if (!f || f == editor) SetFocus(canvas);
  }
  void CommitText() {
    if (!editing) return;
    editing = false;
    ShowWindow(editor, SW_HIDE);
    Shape* s = Sel();
    if (!s) return;
    int n = GetWindowTextLengthW(editor);
    std::wstring t(n + 1, 0);
    GetWindowTextW(editor, &t[0], n + 1);
    t.resize(n);
    std::vector<std::wstring> lines;
    size_t st = 0;
    while (true) {
      size_t e = t.find(L"\r\n", st);
      lines.push_back(t.substr(st, e == std::wstring::npos ? std::wstring::npos : e - st));
      if (e == std::wstring::npos) break;
      st = e + 2;
    }
    std::vector<TextPara>* ps = EditParas(*s);
    std::wstring oldText;
    for (size_t i = 0; i < ps->size(); i++) { if (i) oldText += L"\r\n"; for (auto& r : (*ps)[i].runs) for (wchar_t c : r.text) oldText += c == L'\v' ? std::wstring(L"\r\n") : std::wstring(1, c); }
    if (oldText == t) { FocusCanvas(); return; }
    Snapshot();
    s = Sel();
    ps = EditParas(*s);
    std::vector<TextPara> np;
    for (size_t i = 0; i < lines.size(); i++) {
      TextPara p;
      TextRun fmt;
      if (!ps->empty()) {
        const TextPara& src = (*ps)[std::min(i, ps->size() - 1)];
        p.align = src.align; p.level = src.level; p.bullet = src.bullet;
        if (!src.runs.empty()) fmt = src.runs[0];
      } else p.bullet = s->phType == 2;
      if (i < ps->size() && (*ps)[i].PlainText() == lines[i]) { np.push_back((*ps)[i]); continue; }
      fmt.text = lines[i];
      p.runs.push_back(fmt);
      np.push_back(p);
    }
    *ps = np;
    FitSel();
    Changed();
    FocusCanvas();
  }
  void NextCell(bool back) {
    Shape* t = SelTable();
    if (!t) return;
    CommitText();
    t = SelTable();
    int r = cr0, c = cc0;
    auto& tb = t->table;
    do {
      if (back) { if (--c < 0) { c = tb.Cols() - 1; if (--r < 0) { r = 0; c = 0; break; } } }
      else if (++c >= tb.Cols()) {
        c = 0;
        if (++r >= tb.Rows()) {  // Tab in the last cell adds a row
          cr0 = cr1 = tb.Rows() - 1;
          cc0 = cc1 = 0;
          TableRow(false);
          t = SelTable();
          r = t->table.Rows() - 1;
          c = 0;
          break;
        }
      }
    } while (t->table.cells[r][c].hMerge || t->table.cells[r][c].vMerge);
    cr0 = cr1 = r;
    cc0 = cc1 = c;
    BeginText(nullptr);
  }

  // ---------------------------------------------------------------- shape ops
  void AddShape(Kind k) {
    if (editing) CommitText();
    Snapshot();
    Shape sh;
    sh.kind = k;
    sh.cx = deck.cx / 4;
    sh.cy = k == Kind::Text ? deck.cy / 10 : deck.cy / 4;
    if (k == Kind::Line) sh.cy = 0;
    sh.x = (deck.cx - sh.cx) / 2;
    sh.y = (deck.cy - sh.cy) / 2;
    if (k != Kind::Text && k != Kind::Line) { sh.fill = (int)deck.scheme[4]; sh.line = (int)RGB(GetRValue(deck.scheme[4]) * 7 / 10, GetGValue(deck.scheme[4]) * 7 / 10, GetBValue(deck.scheme[4]) * 7 / 10); sh.defColor = RGB(255, 255, 255); sh.anchor = 1; }
    if (k == Kind::Line) { sh.line = (int)deck.scheme[4]; sh.lineW = 19050; }
    if (k == Kind::Text) sh.autofit = 2;
    TextPara p;
    p.align = k == Kind::Text ? 0 : 1;
    p.runs.push_back(TextRun());
    sh.paras.push_back(p);
    const wchar_t* nm = L"Shape";
    for (auto& g : kShapes) if (g.k == k) nm = g.en;
    sh.name = k == Kind::Text ? L"TextBox" : nm;
    AssignIds(S(), sh);
    sh.name += Fmt(L" %d", sh.id - 1);
    S().shapes.push_back(sh);
    SetSel((int)S().shapes.size() - 1);
    Changed();
    UpdateUi();
    if (k == Kind::Text) BeginText(nullptr);
  }
  void AddPicture() {
    std::wstring p = OpenFileDlg(hwnd, tr(L"Images|*.png;*.jpg;*.jpeg;*.gif;*.bmp;*.tif;*.tiff|", L"图片|*.png;*.jpg;*.jpeg;*.gif;*.bmp;*.tif;*.tiff|"));
    if (p.empty()) return;
    bytes data;
    if (!ReadFileBytes(p, data)) return;
    auto bmp = LoadImageBytes(data);
    if (!bmp) { ErrorBox(hwnd, tr(L"Unsupported image.", L"不支持的图片格式。")); return; }
    std::string ext = SniffImageExt(data);
    if (ext != "png" && ext != "jpeg") { bytes png; EncodeImage(bmp.get(), L"image/png", png); data.swap(png); ext = "png"; }
    Snapshot();
    Shape sh;
    sh.kind = Kind::Picture;
    sh.image = data;
    sh.imageExt = ext;
    double w = bmp->GetWidth() * 9525.0, h = bmp->GetHeight() * 9525.0;  // 96 dpi
    double maxW = deck.cx * 0.8, maxH = deck.cy * 0.8;
    double k = std::min(1.0, std::min(maxW / w, maxH / h));
    sh.cx = (long long)(w * k);
    sh.cy = (long long)(h * k);
    sh.x = (deck.cx - sh.cx) / 2;
    sh.y = (deck.cy - sh.cy) / 2;
    AssignIds(S(), sh);
    sh.name = Fmt(L"Picture %d", sh.id - 1);
    S().shapes.push_back(sh);
    SetSel((int)S().shapes.size() - 1);
    Changed();
  }
  void AddTable(int rows, int cols) {
    if (editing) CommitText();
    if (rows < 1 || cols < 1 || rows > 50 || cols > 30) return;
    Snapshot();
    Shape sh = MakeTable(deck, rows, cols);
    AssignIds(S(), sh);
    sh.name = Fmt(L"Table %d", sh.id - 1);
    S().shapes.push_back(sh);
    SetSel((int)S().shapes.size() - 1);
    cr0 = cr1 = 0;
    cc0 = cc1 = 0;
    Changed();
    UpdateUi();
  }
  // Runs of the selection: whole shapes, or the selected table cells.
  template <class F> void ForRuns(F fn) {
    if (!Sel()) return;
    if (editing) CommitText();
    Snapshot();
    for (int i : sels) {
      Shape& s = S().shapes[i];
      auto apply = [&](std::vector<TextPara>& ps) {
        if (ps.empty()) { TextPara p; p.runs.emplace_back(); ps.push_back(p); }
        for (auto& p : ps) {
          if (p.runs.empty()) p.runs.emplace_back();
          for (auto& r : p.runs) fn(r, s);
        }
      };
      if (s.kind == Kind::Table) {
        auto& t = s.table;
        bool range = i == sel && cr0 >= 0;
        int r0 = range ? std::min(cr0, cr1) : 0, r1 = range ? std::max(cr0, cr1) : t.Rows() - 1, c0 = range ? std::min(cc0, cc1) : 0, c1 = range ? std::max(cc0, cc1) : t.Cols() - 1;
        for (int r = r0; r <= r1; r++) for (int c = c0; c <= c1; c++) apply(t.cells[r][c].paras);
      } else apply(s.paras);
    }
    FitSel();
    Changed();
    UpdateUi();
  }
  template <class F> void ForShape(F fn, bool fit = false) {
    if (!Sel()) return;
    if (editing) CommitText();
    Snapshot();
    for (int i : sels) fn(S().shapes[i]);
    if (fit) FitSel();
    Changed();
    UpdateUi();
  }
  int CurSize() {
    const TextRun* r = FirstRun();
    if (r && r->size) return r->size;
    Shape* s = Sel();
    return s ? (s->kind == Kind::Table ? 1800 : s->defSize) : 1800;
  }
  void DeleteSelection() {
    if (sels.empty()) return;
    Snapshot();
    std::vector<int> v = sels;
    std::sort(v.rbegin(), v.rend());
    for (int i : v) {
      int id = S().shapes[i].id;
      S().shapes.erase(S().shapes.begin() + i);
      auto& an = S().anims;
      an.erase(std::remove_if(an.begin(), an.end(), [&](const Anim& a) { return a.spid == id; }), an.end());
    }
    ClearSel();
    Changed();
    UpdateUi();
  }

  // ---- arrange
  void ZOrder(int how) {  // 0 front, 1 back, 2 forward, 3 backward
    if (!Sel()) return;
    Snapshot();
    auto& v = S().shapes;
    std::vector<int> idx = sels;
    std::sort(idx.begin(), idx.end());
    std::vector<Shape> picked;
    for (int i : idx) picked.push_back(v[i]);
    if (how == 0 || how == 1) {
      for (int k = (int)idx.size() - 1; k >= 0; k--) v.erase(v.begin() + idx[k]);
      int at = how == 0 ? (int)v.size() : 0;
      v.insert(v.begin() + at, picked.begin(), picked.end());
      sels.clear();
      for (size_t k = 0; k < picked.size(); k++) sels.push_back(at + (int)k);
    } else if (how == 2) {
      for (int k = (int)idx.size() - 1; k >= 0; k--) {
        int i = idx[k];
        if (i + 1 < (int)v.size() && !IsSel(i + 1)) { std::swap(v[i], v[i + 1]); std::replace(sels.begin(), sels.end(), i, i + 1); }
      }
    } else {
      for (int i : idx)
        if (i > 0 && !IsSel(i - 1)) { std::swap(v[i], v[i - 1]); std::replace(sels.begin(), sels.end(), i, i - 1); }
    }
    sel = sels.empty() ? -1 : sels.back();
    Changed();
  }
  void Align(int how) {
    if (sels.empty()) return;
    Snapshot();
    auto& v = S().shapes;
    long long l = LLONG_MAX, t = LLONG_MAX, r = LLONG_MIN, b = LLONG_MIN;
    if (sels.size() == 1) { l = 0; t = 0; r = deck.cx; b = deck.cy; }  // relative to the slide
    else for (int i : sels) { l = std::min(l, v[i].x); t = std::min(t, v[i].y); r = std::max(r, v[i].x + v[i].cx); b = std::max(b, v[i].y + v[i].cy); }
    if (how == P_DIST_H || how == P_DIST_V) {
      std::vector<int> o = sels;
      bool h = how == P_DIST_H;
      std::sort(o.begin(), o.end(), [&](int a, int c) { return h ? v[a].x < v[c].x : v[a].y < v[c].y; });
      if (o.size() >= 3) {
        long long total = 0;
        for (int i : o) total += h ? v[i].cx : v[i].cy;
        double gap = ((h ? r - l : b - t) - total) / (double)(o.size() - 1);
        double pos = (double)(h ? l : t);
        for (int i : o) {
          long long np = (long long)llround(pos);
          MoveShape(v[i], h ? np - v[i].x : 0, h ? 0 : np - v[i].y);
          pos += (h ? v[i].cx : v[i].cy) + gap;
        }
      } else if (o.size() == 1) {
        Shape& s = v[o[0]];
        if (h) MoveShape(s, (deck.cx - s.cx) / 2 - s.x, 0); else MoveShape(s, 0, (deck.cy - s.cy) / 2 - s.y);
      }
    } else
      for (int i : sels) {
        Shape& s = v[i];
        long long dx = 0, dy = 0;
        switch (how) {
          case P_ALIGN_L: dx = l - s.x; break;
          case P_ALIGN_C: dx = (l + r) / 2 - (s.x + s.cx / 2); break;
          case P_ALIGN_R: dx = r - (s.x + s.cx); break;
          case P_ALIGN_T: dy = t - s.y; break;
          case P_ALIGN_M: dy = (t + b) / 2 - (s.y + s.cy / 2); break;
          case P_ALIGN_B: dy = b - (s.y + s.cy); break;
        }
        MoveShape(s, dx, dy);
      }
    Changed();
  }
  void Group() {
    if (sels.size() < 2) return;
    Snapshot();
    auto& v = S().shapes;
    std::vector<int> idx = sels;
    std::sort(idx.begin(), idx.end());
    Shape g;
    g.kind = Kind::Group;
    std::set<int> ids;
    for (int i : idx) { g.kids.push_back(v[i]); ids.insert(v[i].id); }
    Bounds(g);
    for (int k = (int)idx.size() - 1; k >= 0; k--) v.erase(v.begin() + idx[k]);
    auto& an = S().anims;
    an.erase(std::remove_if(an.begin(), an.end(), [&](const Anim& a) { return ids.count(a.spid) != 0; }), an.end());
    int at = idx.back() - (int)idx.size() + 1;
    AssignIds(S(), g);
    // kids keep their ids (unique in the slide already); the group gets a fresh one
    g.name = Fmt(L"Group %d", g.id - 1);
    v.insert(v.begin() + at, g);
    SetSel(at);
    Changed();
  }
  void Ungroup() {
    Shape* s = Sel();
    if (!s || s->kind != Kind::Group || sels.size() != 1) return;
    Snapshot();
    auto& v = S().shapes;
    int at = sel;
    Shape g = v[at];
    v.erase(v.begin() + at);
    auto& an = S().anims;
    an.erase(std::remove_if(an.begin(), an.end(), [&](const Anim& a) { return a.spid == g.id; }), an.end());
    v.insert(v.begin() + at, g.kids.begin(), g.kids.end());
    sels.clear();
    for (size_t k = 0; k < g.kids.size(); k++) sels.push_back(at + (int)k);
    sel = sels.back();
    Changed();
  }

  // ---- tables
  void CellRange(Shape& t, int& r0, int& r1, int& c0, int& c1) {
    if (cr0 < 0) { r0 = 0; r1 = t.table.Rows() - 1; c0 = 0; c1 = t.table.Cols() - 1; return; }
    r0 = std::min(cr0, cr1); r1 = std::max(cr0, cr1); c0 = std::min(cc0, cc1); c1 = std::max(cc0, cc1);
    // include the full extent of merged cells
    for (int r = r0; r <= r1; r++)
      for (int c = c0; c <= c1; c++) {
        const TableCell& x = t.table.cells[r][c];
        r1 = std::max(r1, r + x.rowSpan - 1);
        c1 = std::max(c1, c + x.gridSpan - 1);
      }
    r1 = std::min(r1, t.table.Rows() - 1);
    c1 = std::min(c1, t.table.Cols() - 1);
  }
  void FitTable(Shape& t) {
    long long w = 0, h = 0;
    for (auto c : t.table.cols) w += c;
    for (auto r : t.table.rows) h += r;
    t.cx = w;
    t.cy = h;
    AutoFit(deck, t);
  }
  void TableRow(bool above) {
    Shape* t = SelTable();
    if (!t) return;
    if (!editing) Snapshot();
    auto& tb = t->table;
    int r = cr0 < 0 ? (above ? 0 : tb.Rows() - 1) : (above ? std::min(cr0, cr1) : std::max(cr0, cr1));
    int at = above ? r : r + 1;
    std::vector<TableCell> row = tb.cells[r];
    for (auto& c : row) {
      c.paras.clear();
      TextPara p; p.runs.push_back(TextRun()); c.paras.push_back(p);
      c.rowSpan = 1;
      c.vMerge = false;
    }
    // cells merged across the insertion point: extend
    for (int c = 0; c < tb.Cols(); c++)
      for (int rr = 0; rr < at; rr++)
        if (tb.cells[rr][c].rowSpan > 1 && rr + tb.cells[rr][c].rowSpan > at) { tb.cells[rr][c].rowSpan++; row[c].vMerge = true; }
    tb.cells.insert(tb.cells.begin() + at, row);
    tb.rows.insert(tb.rows.begin() + at, tb.rows[r]);
    cr0 = cr1 = at;
    cc0 = cc1 = std::max(0, cc0);
    FitTable(*t);
    Changed();
  }
  void TableCol(bool left) {
    Shape* t = SelTable();
    if (!t) return;
    Snapshot();
    auto& tb = t->table;
    int c = cc0 < 0 ? (left ? 0 : tb.Cols() - 1) : (left ? std::min(cc0, cc1) : std::max(cc0, cc1));
    int at = left ? c : c + 1;
    for (int r = 0; r < tb.Rows(); r++) {
      TableCell n = tb.cells[r][c];
      n.paras.clear();
      TextPara p; p.runs.push_back(TextRun()); n.paras.push_back(p);
      n.gridSpan = 1;
      n.hMerge = false;
      for (int cc = 0; cc < at; cc++)
        if (tb.cells[r][cc].gridSpan > 1 && cc + tb.cells[r][cc].gridSpan > at) { tb.cells[r][cc].gridSpan++; n.hMerge = true; }
      if (n.vMerge && !(r > 0)) n.vMerge = false;
      tb.cells[r].insert(tb.cells[r].begin() + at, n);
    }
    tb.cols.insert(tb.cols.begin() + at, tb.cols[c]);
    cc0 = cc1 = at;
    cr0 = cr1 = std::max(0, cr0);
    FitTable(*t);
    Changed();
  }
  void TableDelRows() {
    Shape* t = SelTable();
    if (!t) return;
    int r0, r1, c0, c1;
    CellRange(*t, r0, r1, c0, c1);
    if (cr0 < 0) return;
    auto& tb = t->table;
    if (r1 - r0 + 1 >= tb.Rows()) { Command(P_DEL_TABLE, 0, nullptr); return; }
    Snapshot();
    for (int r = r1; r >= r0; r--) {
      for (int c = 0; c < tb.Cols(); c++) {
        TableCell& x = tb.cells[r][c];
        if (x.rowSpan > 1 && r + 1 < tb.Rows()) {  // the next row takes over the merge origin
          TableCell& n = tb.cells[r + 1][c];
          n = TableCell(x);
          n.rowSpan = x.rowSpan - 1;
          n.vMerge = false;
        }
        if (x.vMerge) for (int rr = r - 1; rr >= 0; rr--) if (!tb.cells[rr][c].vMerge) { tb.cells[rr][c].rowSpan = std::max(1, tb.cells[rr][c].rowSpan - 1); break; }
      }
      tb.cells.erase(tb.cells.begin() + r);
      tb.rows.erase(tb.rows.begin() + r);
    }
    cr0 = cr1 = std::min(r0, tb.Rows() - 1);
    FitTable(*t);
    Changed();
  }
  void TableDelCols() {
    Shape* t = SelTable();
    if (!t) return;
    int r0, r1, c0, c1;
    CellRange(*t, r0, r1, c0, c1);
    if (cc0 < 0) return;
    auto& tb = t->table;
    if (c1 - c0 + 1 >= tb.Cols()) { Command(P_DEL_TABLE, 0, nullptr); return; }
    Snapshot();
    for (int c = c1; c >= c0; c--) {
      for (int r = 0; r < tb.Rows(); r++) {
        TableCell& x = tb.cells[r][c];
        if (x.gridSpan > 1 && c + 1 < tb.Cols()) {
          TableCell& n = tb.cells[r][c + 1];
          n = TableCell(x);
          n.gridSpan = x.gridSpan - 1;
          n.hMerge = false;
        }
        if (x.hMerge) for (int cc = c - 1; cc >= 0; cc--) if (!tb.cells[r][cc].hMerge) { tb.cells[r][cc].gridSpan = std::max(1, tb.cells[r][cc].gridSpan - 1); break; }
        tb.cells[r].erase(tb.cells[r].begin() + c);
      }
      tb.cols.erase(tb.cols.begin() + c);
    }
    cc0 = cc1 = std::min(c0, tb.Cols() - 1);
    FitTable(*t);
    Changed();
  }
  void TableMerge(bool merge) {
    Shape* t = SelTable();
    if (!t || cr0 < 0) return;
    int r0, r1, c0, c1;
    CellRange(*t, r0, r1, c0, c1);
    auto& tb = t->table;
    Snapshot();
    // undo existing merges inside the range
    std::vector<TextPara> text;
    for (int r = r0; r <= r1; r++)
      for (int c = c0; c <= c1; c++) {
        TableCell& x = tb.cells[r][c];
        if (!x.hMerge && !x.vMerge) for (auto& p : x.paras) if (!p.PlainText().empty() || text.empty()) text.push_back(p);
        if (!(r == r0 && c == c0)) { if (!x.hMerge && !x.vMerge) { x.paras.clear(); TextPara p; p.runs.push_back(TextRun()); x.paras.push_back(p); } }
        x.gridSpan = 1; x.rowSpan = 1; x.hMerge = false; x.vMerge = false;
      }
    if (merge && (r1 > r0 || c1 > c0)) {
      TableCell& o = tb.cells[r0][c0];
      std::vector<TextPara> keep;
      for (auto& p : text) if (!p.PlainText().empty()) keep.push_back(p);
      if (keep.empty()) keep = o.paras;
      o.paras = keep;
      o.gridSpan = c1 - c0 + 1;
      o.rowSpan = r1 - r0 + 1;
      for (int r = r0; r <= r1; r++)
        for (int c = c0; c <= c1; c++) {
          if (r == r0 && c == c0) continue;
          tb.cells[r][c].hMerge = c > c0;
          tb.cells[r][c].vMerge = r > r0;
        }
    }
    cr0 = cr1 = r0;
    cc0 = cc1 = c0;
    FitTable(*t);
    Changed();
  }
  void TableCells(std::function<void(TableCell&, int r, int c, int r0, int r1, int c0, int c1)> fn) {
    Shape* t = SelTable();
    if (!t) return;
    if (editing) CommitText();
    t = SelTable();
    Snapshot();
    int r0, r1, c0, c1;
    CellRange(*t, r0, r1, c0, c1);
    for (int r = r0; r <= r1; r++) for (int c = c0; c <= c1; c++) fn(t->table.cells[r][c], r, c, r0, r1, c0, c1);
    Changed();
    UpdateUi();
  }

  // ---- animations
  Anim* CurAnim() {
    Shape* s = Sel();
    if (!s || sels.size() != 1) return nullptr;
    if (lastAnim >= 0 && lastAnim < (int)S().anims.size() && S().anims[lastAnim].spid == s->id) return &S().anims[lastAnim];
    for (int k = (int)S().anims.size() - 1; k >= 0; k--) if (S().anims[k].spid == s->id) { lastAnim = k; return &S().anims[k]; }
    return nullptr;
  }
  void SetAnim(int effect, bool exit) {
    if (sels.empty()) return;
    if (editing) CommitText();
    Snapshot();
    for (int i : sels) {
      int id = S().shapes[i].id;
      auto& an = S().anims;
      if (effect == 0) {  // None: remove every effect of the shape
        an.erase(std::remove_if(an.begin(), an.end(), [&](const Anim& a) { return a.spid == id; }), an.end());
        lastAnim = -1;
        continue;
      }
      // replace the shape's effect of the same class, else add one
      int found = -1;
      for (int k = 0; k < (int)an.size(); k++) if (an[k].spid == id && an[k].exit == exit) found = k;
      if (found < 0) {
        Anim a;
        a.spid = id;
        a.exit = exit;
        a.trigger = AT_CLICK;
        an.push_back(a);
        found = (int)an.size() - 1;
      }
      Anim& a = an[found];
      a.effect = effect;
      a.preset = a.presetSub = 0;
      a.dur = effect == AE_APPEAR ? 0 : (effect == AE_FLY ? 500 : effect == AE_WIPE ? 500 : 500);
      if (effect == AE_FLY || effect == AE_WIPE) { if (a.dir != 1 && a.dir != 2 && a.dir != 4 && a.dir != 8) a.dir = 4; }
      if (i == sel) lastAnim = found;
    }
    Changed();
    UpdateUi();
  }
  void EditAnim(std::function<void(Anim&)> fn) {
    Anim* a = CurAnim();
    if (!a) return;
    Snapshot();
    a = CurAnim();
    fn(*a);
    Changed();
    UpdateUi();
  }
  void MoveAnim(int d) {
    Anim* a = CurAnim();
    if (!a) return;
    int k = (int)(a - &S().anims[0]);
    int j = k + d;
    if (j < 0 || j >= (int)S().anims.size()) return;
    Snapshot();
    std::swap(S().anims[k], S().anims[j]);
    lastAnim = j;
    Changed();
    UpdateUi();
  }

  // ---- transitions
  void SetTrans(std::function<void(Transition&)> fn, bool all = false) {
    if (editing) CommitText();
    Snapshot();
    if (all) for (auto& s : deck.slides) fn(s.trans);
    else fn(S().trans);
    Changed();
    UpdateUi();
  }

  // ---------------------------------------------------------------- slide ops
  void NewSlide(int layout) {
    if (editing) CommitText();
    CommitNotes();
    Snapshot();
    Slide ns = MakeSlide(deck, layout);
    int at = deck.slides.empty() ? 0 : cur + 1;
    if (!deck.slides.empty() && deck.layouts.empty()) { ns.bg = S().bg; ns.bg2 = S().bg2; ns.bgAng = S().bgAng; ns.bgImage = S().bgImage; }
    deck.slides.insert(deck.slides.begin() + at, ns);
    Changed();
    GoTo(at);
  }
  void DupSlide() { CommitNotes(); Snapshot(); deck.slides.insert(deck.slides.begin() + cur + 1, S()); Changed(); GoTo(cur + 1); }
  void DelSlide() {
    if (deck.slides.size() <= 1) return;
    CommitNotes();
    Snapshot();
    deck.slides.erase(deck.slides.begin() + cur);
    Changed();
    GoTo(std::min(cur, (int)deck.slides.size() - 1));
  }
  void MoveSlide(int d) {
    int j = cur + d;
    if (j < 0 || j >= (int)deck.slides.size()) return;
    CommitNotes();
    Snapshot();
    std::swap(deck.slides[cur], deck.slides[j]);
    Changed();
    GoTo(j);
  }
  void MoveSlideTo(int from, int to) {  // to = insertion index before removal
    if (from < 0 || from >= (int)deck.slides.size()) return;
    int dst = to > from ? to - 1 : to;
    if (dst == from || dst < 0 || dst >= (int)deck.slides.size()) return;
    Snapshot();
    Slide s = deck.slides[from];
    deck.slides.erase(deck.slides.begin() + from);
    deck.slides.insert(deck.slides.begin() + dst, s);
    Changed();
    GoTo(dst);
  }

  // ---------------------------------------------------------------- file
  bool LoadFile(const std::wstring& p) {
    bytes data;
    if (!ReadFileBytes(p, data)) { ReportError(hwnd, headless, tr(L"Cannot read the file.", L"无法读取文件。")); return false; }
    std::wstring err;
    Deck d;
    bool isOle = data.size() > 8 && data[0] == 0xD0 && data[1] == 0xCF;  // legacy .ppt / .dps: pptbin.cpp
    if (isOle ? !ReadPpt(data, d, &err) : !ReadPptx(data, d, &err)) { ReportError(hwnd, headless, err); return false; }
    deck = d;
    path = p;
    cur = 0;
    ClearSel();
    modified = false;
    undo.clear();
    redo.clear();
    if (!headless) { AddRecent(p); UpdateTitle(); GoTo(0); }
    return true;
  }
  bool ExportPng(const std::wstring& p, int slide) {
    int W = 1920, H = (int)(1920.0 * deck.cy / deck.cx);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits;
    HDC sdc = GetDC(nullptr);
    HBITMAP bmp = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HDC mdc = CreateCompatibleDC(sdc);
    HGDIOBJ ob = SelectObject(mdc, bmp);
    RECT r = {0, 0, W, H};
    RenderSlide(mdc, deck, deck.slides[slide], r, false);
    SelectObject(mdc, ob);
    DeleteDC(mdc);
    ReleaseDC(nullptr, sdc);
    Gdiplus::Bitmap gb(bmp, nullptr);
    bytes png;
    bool ok = EncodeImage(&gb, L"image/png", png) && WriteFileBytes(p, png);
    DeleteObject(bmp);
    return ok;
  }
  bool SaveTo(const std::wstring& p);
  bool Save(bool as) {
    std::wstring p = path;
    if (as || p.empty() || FileExt(p) != L"pptx") {
      std::wstring init = path.empty() ? std::wstring(tr(L"Presentation1", L"演示文稿1")) : ReplaceExt(FileName(path), L"pptx");
      p = SaveFileDlg(hwnd, tr(L"PowerPoint Presentation (*.pptx)|*.pptx|PDF (*.pdf)|*.pdf|PNG image of current slide (*.png)|*.png|",
                               L"PowerPoint 演示文稿 (*.pptx)|*.pptx|PDF (*.pdf)|*.pdf|当前幻灯片 PNG 图片 (*.png)|*.png|"), L"pptx", init);
      if (p.empty()) return false;
    }
    return SaveTo(p);
  }
  bool ConfirmClose() {
    if (editing) CommitText();
    CommitNotes();
    if (!modified) return true;
    int r = AskSave(hwnd, path.empty() ? tr(L"Presentation1", L"演示文稿1") : FileName(path));
    if (r == IDCANCEL) return false;
    if (r == IDYES) return Save(false);
    return true;
  }

  // ---------------------------------------------------------------- slide show
  void StartShow(int from, int presenter = -1) {
    if (editing) CommitText();
    CommitNotes();
    if (show && IsWindow(show)) return;
    if (presenter < 0) presenter = GetSettingInt(L"SlidesPresenter", 1) ? 1 : 0;
    HWND me = hwnd;
    show = StartSlideShow(hwnd, deck, std::max(0, std::min(from, (int)deck.slides.size() - 1)), presenter,
                          [me](int last) { if (IsWindow(me)) PostMessageW(me, WM_SHOWEND, (WPARAM)last, 0); });
  }

  // ---------------------------------------------------------------- edits in the ribbon
  double EditSeconds(HWND e, double def) {
    wchar_t b[64] = {0};
    GetWindowTextW(e, b, 63);
    std::wstring s = b;
    for (auto& c : s) if (c == L',') c = L'.';
    if (Trim(s).empty()) return def;
    return _wtof(s.c_str());
  }

  void Command(int id, int code, HWND ctl);
  void BuildRibbon();
  void Layout();
  bool Create(bool visible);
  void CanvasMouse(UINT m, WPARAM wp, int x, int y);
  void SorterMouse(UINT m, WPARAM wp, int x, int y);
  bool CanvasKey(WPARAM vk);
  void ContextMenu(int x, int y);
  static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
  static LRESULT CALLBACK CanvasProc(HWND, UINT, WPARAM, LPARAM);
  static LRESULT CALLBACK ThumbProc(HWND, UINT, WPARAM, LPARAM);
  static LRESULT CALLBACK EditSub(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
  static LRESULT CALLBACK RibbonEditSub(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
};

struct DeckPages : PageSource {
  SlidesWnd* w;
  explicit DeckPages(SlidesWnd* ww) : w(ww) {}
  int PageCount() override { return (int)w->deck.slides.size(); }
  SIZE PageSizeTw() override { return {(LONG)(w->deck.cx / 635), (LONG)(w->deck.cy / 635)}; }
  void RenderPage(HDC hdc, int page, const RECT& rc) override {
    if (page >= 0 && page < (int)w->deck.slides.size()) RenderSlide(hdc, w->deck, w->deck.slides[page], rc, false);
  }
};

bool SlidesWnd::SaveTo(const std::wstring& p) {
  if (editing) CommitText();
  CommitNotes();
  std::wstring ext = FileExt(p);
  if (ext == L"pdf") {
    DeckPages pg(this);
    std::wstring err;
    if (!ExportPdf(pg, p, path.empty() ? L"Presentation" : FileName(path), &err)) { ReportError(hwnd, headless, err); return false; }
    return true;
  }
  if (ext == L"png" && p.find(L"%d") != std::wstring::npos) {  // one image per slide: name%d.png
    for (int i = 0; i < (int)deck.slides.size(); i++)
      if (!ExportPng(Fmt(p.c_str(), i + 1), i)) { ReportError(hwnd, headless, tr(L"Could not save the image.", L"无法保存图片。")); return false; }
    return true;
  }
  if (ext == L"png") {
    if (!ExportPng(p, cur)) { ReportError(hwnd, headless, tr(L"Could not save the image.", L"无法保存图片。")); return false; }
    return true;
  }
  if (!WriteFileBytes(p, WritePptx(deck))) { ReportError(hwnd, headless, tr(L"Could not save the file.", L"无法保存文件。")); return false; }
  path = p;
  modified = false;
  if (!headless) { AddRecent(p); UpdateTitle(); }
  return true;
}

void SlidesWnd::Command(int id, int code, HWND ctl) {
  if (ctl && (ctl == sizeCombo || ctl == fontCombo)) {
    if ((code == CBN_SELENDOK || code == CBN_KILLFOCUS) && !updatingUi && Sel()) {
      wchar_t buf[LF_FACESIZE] = {0};
      int s = (int)SendMessageW(ctl, CB_GETCURSEL, 0, 0);
      if (code == CBN_SELENDOK && s >= 0) SendMessageW(ctl, CB_GETLBTEXT, s, (LPARAM)buf);
      else GetWindowTextW(ctl, buf, LF_FACESIZE);
      if (!buf[0]) return;
      if (ctl == sizeCombo) {
        int v = (int)(_wtof(buf) * 100);
        if (v < 100 || v > 400000 || v == CurSize()) return;
        ForRuns([&](TextRun& r, Shape& sh) { r.size = v; sh.fontScale = 1.0; });
      } else {
        std::wstring f = buf;
        ForRuns([&](TextRun& r, Shape&) { r.font = f; });
      }
      if (code == CBN_SELENDOK) SetFocus(canvas);
    }
    return;
  }
  if (ctl && ctl == notesEdit) {
    if (code == EN_CHANGE && !updatingUi) notesDirty = true;
    if (code == EN_KILLFOCUS) CommitNotes();
    return;
  }
  if (ctl && (ctl == tdurEdit || ctl == tafterEdit || ctl == adurEdit || ctl == adelayEdit)) {
    if (code != EN_KILLFOCUS || updatingUi) return;
    double v = EditSeconds(ctl, -1);
    if (v < 0 || v > 600) { UpdateUi(); return; }
    int ms = (int)llround(v * 1000);
    if (ctl == tdurEdit) { if (ms != S().trans.dur) SetTrans([&](Transition& t) { t.dur = std::max(10, ms); }); }
    else if (ctl == tafterEdit) { if (ms != S().trans.advAfter) SetTrans([&](Transition& t) { t.advAfter = ms; }); }
    else if (ctl == adurEdit) { Anim* a = CurAnim(); if (a && a->dur != ms) EditAnim([&](Anim& x) { x.dur = std::max(1, ms); }); }
    else { Anim* a = CurAnim(); if (a && a->delay != ms) EditAnim([&](Anim& x) { x.delay = ms; }); }
    return;
  }
  if (ctl && ctl == editor) return;
  if (id >= P_TR_BASE && id < P_TR_BASE + TR_COUNT) {
    int t = id - P_TR_BASE;
    SetTrans([&](Transition& tn) {
      if (tn.type != t) tn.dur = 0;
      tn.type = t;
      if (t == TR_ZOOM || t == TR_SPLIT) tn.dir = std::min(tn.dir, t == TR_ZOOM ? 1 : 3);
    });
    return;
  }
  if (id >= P_TDIR0 && id <= P_TDIR3) { int d = id - P_TDIR0; SetTrans([&](Transition& t) { t.dir = d; }); return; }
  if (id >= P_SHAPE_BASE && id < P_SHAPE_BASE + 40) { AddShape((Kind)(id - P_SHAPE_BASE)); return; }
  if (id >= P_TBL_SIZE && id < P_TBL_SIZE + (int)(sizeof(kTableSizes) / sizeof(kTableSizes[0]))) { AddTable(kTableSizes[id - P_TBL_SIZE].r, kTableSizes[id - P_TBL_SIZE].c); return; }
  if (id >= P_TSTYLE_BASE && id < P_TSTYLE_BASE + (int)TableStyles().size()) {
    if (Shape* t = SelTable()) {
      (void)t;
      Snapshot();
      SelTable()->table.styleId = TableStyles()[id - P_TSTYLE_BASE].id;
      Changed();
      UpdateUi();
    }
    return;
  }
  if (id >= P_SCHEME_BASE && id < P_SCHEME_BASE + (int)ColorSchemes().size()) {
    const SchemeInfo& si = ColorSchemes()[id - P_SCHEME_BASE];
    Snapshot();
    ApplyColorScheme(deck, std::vector<COLORREF>(si.c, si.c + 12), si.en);
    fillColor = deck.scheme[4];
    rb.SetColorBar(P_FILL, fillColor);
    Changed();
    InvalidateRect(thumbs, nullptr, FALSE);
    return;
  }
  switch (id) {
    case CMD_NEW_DOC: OpenWriter(L""); break;
    case CMD_NEW_SHEET: OpenSheet(L""); break;
    case CMD_NEW_SLIDES: OpenSlides(L""); break;
    case CMD_OPEN: OpenDialogAndRoute(hwnd); break;
    case CMD_HOME: ShowHome(); break;
    case CMD_SAVE: Save(false); break;
    case CMD_SAVEAS: Save(true); break;
    case CMD_EXPORT_PDF: {
      std::wstring init = path.empty() ? std::wstring(tr(L"Presentation1", L"演示文稿1")) + L".pdf" : ReplaceExt(FileName(path), L"pdf");
      std::wstring p = SaveFileDlg(hwnd, L"PDF (*.pdf)|*.pdf|", L"pdf", init);
      if (!p.empty() && SaveTo(p) && MessageBoxW(hwnd, tr(L"PDF exported. Open it now?", L"PDF 已导出，现在打开吗？"), L"QCOM-SmartDesk", MB_YESNO | MB_ICONINFORMATION) == IDYES) OpenPdf(p);
      break;
    }
    case P_PNG: {
      std::wstring p = SaveFileDlg(hwnd, L"PNG (*.png)|*.png|", L"png", Fmt(tr(L"Slide%d.png", L"幻灯片%d.png"), cur + 1));
      if (!p.empty()) SaveTo(p);
      break;
    }
    case CMD_PREVIEW: {
      wchar_t tmp[MAX_PATH];
      GetTempPathW(MAX_PATH, tmp);
      std::wstring p = std::wstring(tmp) + L"QCOM-SmartDesk_Preview_" + Fmt(L"%u", GetTickCount()) + L".pdf";
      if (SaveTo(p)) OpenPdf(p);
      break;
    }
    case CMD_PRINT: { DeckPages pg(this); PrintDocument(hwnd, pg, path.empty() ? L"Presentation" : FileName(path)); break; }
    case CMD_CLOSE: case CMD_EXIT: PostMessageW(hwnd, WM_CLOSE, 0, 0); break;
    case CMD_ABOUT: case CMD_LICENSE: HandleCommonHelp(hwnd, id); break;
    case CMD_PROPS: InfoBox(hwnd, Fmt(tr(L"Slides: %d\nSlide size: %.2f x %.2f in", L"幻灯片数：%d\n幻灯片大小：%.2f x %.2f 英寸"), (int)deck.slides.size(), deck.cx / 914400.0, deck.cy / 914400.0)); break;
    case CMD_UNDO:
      if (editing) { SendMessageW(editor, EM_UNDO, 0, 0); break; }
      if (GetFocus() == notesEdit) { SendMessageW(notesEdit, EM_UNDO, 0, 0); break; }
      CommitNotes();
      if (!undo.empty()) { redo.push_back(deck); deck = undo.back(); undo.pop_back(); ClearSel(); cur = std::min(cur, (int)deck.slides.size() - 1); Changed(); GoTo(cur); }
      break;
    case CMD_REDO: if (!redo.empty()) { undo.push_back(deck); deck = redo.back(); redo.pop_back(); ClearSel(); cur = std::min(cur, (int)deck.slides.size() - 1); Changed(); GoTo(cur); } break;
    case CMD_COPY: case CMD_CUT:
      if (editing) { SendMessageW(editor, id == CMD_COPY ? WM_COPY : WM_CUT, 0, 0); break; }
      if (GetFocus() == notesEdit) { SendMessageW(notesEdit, id == CMD_COPY ? WM_COPY : WM_CUT, 0, 0); break; }
      if (!sels.empty()) {
        g_shapeClip.clear();
        std::vector<int> v = sels;
        std::sort(v.begin(), v.end());
        for (int i : v) g_shapeClip.push_back(S().shapes[i]);
        if (id == CMD_CUT) DeleteSelection();
      }
      break;
    case CMD_PASTE:
      if (editing) { SendMessageW(editor, WM_PASTE, 0, 0); break; }
      if (GetFocus() == notesEdit) { SendMessageW(notesEdit, WM_PASTE, 0, 0); break; }
      if (!g_shapeClip.empty()) {
        Snapshot();
        sels.clear();
        for (auto sh : g_shapeClip) {
          MoveShape(sh, 182880, 182880);
          AssignIds(S(), sh);
          S().shapes.push_back(sh);
          sels.push_back((int)S().shapes.size() - 1);
        }
        sel = sels.back();
        Changed();
      } else if (IsClipboardFormatAvailable(CF_UNICODETEXT) && OpenClipboard(hwnd)) {
        HANDLE h = GetClipboardData(CF_UNICODETEXT);
        std::wstring t = h ? (const wchar_t*)GlobalLock(h) : L"";
        if (h) GlobalUnlock(h);
        CloseClipboard();
        if (!t.empty()) { AddShape(Kind::Text); SetWindowTextW(editor, t.c_str()); CommitText(); }
      }
      break;
    case CMD_DELETE: case P_DELSHAPE:
      if (sorter) { DelSlide(); break; }
      DeleteSelection();
      break;
    case CMD_SELALL:
      if (editing) { SendMessageW(editor, EM_SETSEL, 0, -1); break; }
      if (GetFocus() == notesEdit) { SendMessageW(notesEdit, EM_SETSEL, 0, -1); break; }
      sels.clear();
      for (int i = 0; i < (int)S().shapes.size(); i++) sels.push_back(i);
      sel = sels.empty() ? -1 : sels.back();
      InvalidateRect(canvas, nullptr, FALSE);
      UpdateUi();
      break;
    case P_NEW_TITLE: NewSlide(0); break;
    case P_NEWSLIDE: case P_NEW_CONTENT: NewSlide(1); break;
    case P_NEW_BLANK: NewSlide(2); break;
    case P_NEW_SECTION: NewSlide(3); break;
    case P_DUPSLIDE: DupSlide(); break;
    case P_DELSLIDE: DelSlide(); break;
    case P_UP: MoveSlide(-1); break;
    case P_DOWN: MoveSlide(1); break;
    case P_TEXTBOX: AddShape(Kind::Text); break;
    case P_RECT: AddShape(Kind::Rect); break;
    case P_ELLIPSE: AddShape(Kind::Ellipse); break;
    case P_ROUNDRECT: AddShape(Kind::RoundRect); break;
    case P_TRIANGLE: AddShape(Kind::Triangle); break;
    case P_ARROW: AddShape(Kind::Arrow); break;
    case P_LINE: AddShape(Kind::Line); break;
    case P_PICTURE: AddPicture(); break;
    case P_TABLE: AddTable(3, 3); break;
    case P_TABLE_DLG: {
      bool ok = false;
      std::wstring v = InputBox(hwnd, tr(L"Insert Table", L"插入表格"), tr(L"Number of rows x columns (e.g. 4 x 3):", L"行数 x 列数（例如 4 x 3）："), L"3 x 3", &ok);
      if (!ok) break;
      int r = 0, c = 0;
      if (swscanf(v.c_str(), L"%d %*[xX*,] %d", &r, &c) == 2 || swscanf(v.c_str(), L"%dx%d", &r, &c) == 2) AddTable(r, c);
      else ErrorBox(hwnd, tr(L"Please enter rows and columns, for example 4 x 3.", L"请输入行数和列数，例如 4 x 3。"));
      break;
    }
    case P_BOLD: { const TextRun* r = FirstRun(); bool on = !(r && r->b); ForRuns([&](TextRun& x, Shape&) { x.b = on; }); break; }
    case P_ITALIC: { const TextRun* r = FirstRun(); bool on = !(r && r->i); ForRuns([&](TextRun& x, Shape&) { x.i = on; }); break; }
    case P_UNDER: { const TextRun* r = FirstRun(); bool on = !(r && r->u); ForRuns([&](TextRun& x, Shape&) { x.u = on; }); break; }
    case P_COLOR: ForRuns([&](TextRun& r, Shape&) { r.color = (int)fontColor; }); break;
    case P_COLOR_PICK: if (PickColor(hwnd, fontColor)) { rb.SetColorBar(P_COLOR, fontColor); Command(P_COLOR, 0, nullptr); } break;
    case P_FILL:
      if (SelTable()) { Command(P_CELL_FILL, 0, nullptr); cellColor = fillColor; break; }
      ForShape([&](Shape& s) { if (s.kind == Kind::Text) s.kind = Kind::Rect; s.fill = (int)fillColor; s.fill2 = -1; });
      break;
    case P_FILL_PICK: if (PickColor(hwnd, fillColor)) { rb.SetColorBar(P_FILL, fillColor); Command(P_FILL, 0, nullptr); } break;
    case P_NOFILL: if (SelTable()) { Command(P_CELL_NOFILL, 0, nullptr); break; } ForShape([&](Shape& s) { s.fill = -1; s.fill2 = -1; }); break;
    case P_LINECOL: { COLORREF c = RGB(0, 0, 0); if (PickColor(hwnd, c)) ForShape([&](Shape& s) { if (s.kind == Kind::Text) s.kind = Kind::Rect; s.line = (int)c; }); break; }
    case P_NOLINE: ForShape([&](Shape& s) { s.line = -1; }); break;
    case P_LINEW: {
      bool ok = false;
      Shape* s = Sel();
      if (!s) break;
      std::wstring v = InputBox(hwnd, tr(L"Outline Weight", L"轮廓粗细"), tr(L"Line width in points:", L"线条宽度（磅）："), Fmt(L"%g", s->lineW / 12700.0), &ok);
      double pt = _wtof(v.c_str());
      if (ok && pt > 0 && pt < 200) ForShape([&](Shape& x) { x.lineW = (int)(pt * 12700); });
      break;
    }
    case P_ALEFT: case P_ACENTER: case P_ARIGHT: {
      int a = id - P_ALEFT;
      if (SelTable()) { TableCells([&](TableCell& c, int, int, int, int, int, int) { for (auto& p : c.paras) p.align = a; }); break; }
      ForShape([&](Shape& s) { for (auto& p : s.paras) p.align = a; }, true);
      break;
    }
    case P_VTOP: case P_VMID: case P_VBOT: {
      int a = id - P_VTOP;
      if (SelTable()) { TableCells([&](TableCell& c, int, int, int, int, int, int) { c.anchor = a; }); break; }
      ForShape([&](Shape& s) { s.anchor = a; });
      break;
    }
    case P_BULLETS: { bool on = !(Sel() && !Sel()->paras.empty() && Sel()->paras[0].bullet); ForShape([&](Shape& s) { for (auto& p : s.paras) p.bullet = on; }, true); break; }
    case P_GROW: case P_SHRINK: {
      static const int sizes[] = {800, 900, 1000, 1050, 1100, 1200, 1400, 1600, 1800, 2000, 2400, 2800, 3200, 3600, 4000, 4400, 4800, 5400, 6000, 6600, 7200, 8000, 8800, 9600};
      ForRuns([&](TextRun& r, Shape& sh) {
        int s = r.size ? r.size : (sh.kind == Kind::Table ? 1800 : sh.defSize), n = s;
        if (id == P_GROW) { for (int v : sizes) if (v > s) { n = v; break; } if (n == s) n = s + 800; }
        else { n = 100; for (int v : sizes) if (v < s) n = v; }
        r.size = n;
        sh.fontScale = 1.0;
      });
      break;
    }
    case P_FRONT: ZOrder(0); break;
    case P_BACK: ZOrder(1); break;
    case P_FORWARD: ZOrder(2); break;
    case P_BACKWARD: ZOrder(3); break;
    case P_ALIGN_L: case P_ALIGN_C: case P_ALIGN_R: case P_ALIGN_T: case P_ALIGN_M: case P_ALIGN_B: case P_DIST_H: case P_DIST_V: Align(id); break;
    case P_GROUP: Group(); break;
    case P_UNGROUP: Ungroup(); break;
    case P_ROT_R: case P_ROT_L: ForShape([&](Shape& s) { s.rot = ((s.rot + (id == P_ROT_R ? 5400000 : -5400000)) % 21600000 + 21600000) % 21600000; }); break;
    case P_FLIP_H: ForShape([&](Shape& s) { s.flipH = !s.flipH; }); break;
    case P_FLIP_V: ForShape([&](Shape& s) { s.flipV = !s.flipV; }); break;
    case P_GRAD_NONE: ForShape([&](Shape& s) { s.fill2 = -1; }); break;
    case P_GRAD_LIGHT: case P_GRAD_DARK: case P_GRAD_H: case P_GRAD_V: case P_GRAD_D:
      ForShape([&](Shape& s) {
        if (!IsGeometry(s.kind) && s.kind != Kind::Text) return;
        if (s.kind == Kind::Text) s.kind = Kind::Rect;
        if (s.fill < 0) s.fill = (int)fillColor;
        COLORREF c = (COLORREF)s.fill;
        if (id == P_GRAD_LIGHT) s.fill2 = (int)RGB(GetRValue(c) + (255 - GetRValue(c)) * 6 / 10, GetGValue(c) + (255 - GetGValue(c)) * 6 / 10, GetBValue(c) + (255 - GetBValue(c)) * 6 / 10);
        else if (id == P_GRAD_DARK) s.fill2 = (int)RGB(GetRValue(c) * 5 / 10, GetGValue(c) * 5 / 10, GetBValue(c) * 5 / 10);
        else if (s.fill2 < 0) s.fill2 = (int)RGB(GetRValue(c) + (255 - GetRValue(c)) * 6 / 10, GetGValue(c) + (255 - GetGValue(c)) * 6 / 10, GetBValue(c) + (255 - GetBValue(c)) * 6 / 10);
        if (id == P_GRAD_H) s.gradAng = 0;
        else if (id == P_GRAD_V) s.gradAng = 5400000;
        else if (id == P_GRAD_D) s.gradAng = 2700000;
      });
      break;
    case P_SHADOW: { bool on = !(Sel() && Sel()->shadow); ForShape([&](Shape& s) { s.shadow = on; }); break; }
    case P_AUTOFIT_NONE: case P_AUTOFIT_SHRINK: case P_AUTOFIT_RESIZE: { int a = id - P_AUTOFIT_NONE; ForShape([&](Shape& s) { s.autofit = a; if (a == 0) s.fontScale = 1.0; }, true); break; }
    case P_CROP:
      if (Sel() && Sel()->kind == Kind::Picture && sels.size() == 1) { cropMode = !cropMode; InvalidateRect(canvas, nullptr, FALSE); UpdateUi(); }
      break;
    case P_BG: case P_BG_ALL: {
      COLORREF c = S().bg >= 0 ? (COLORREF)S().bg : RGB(255, 255, 255);
      if (!PickColor(hwnd, c)) break;
      Snapshot();
      auto set = [&](Slide& s) { s.bg = (int)c; s.bg2 = -1; s.bgImage.clear(); };
      if (id == P_BG) set(S()); else for (auto& s : deck.slides) set(s);
      Changed();
      break;
    }
    case P_BG_GRAD: {
      COLORREF c = S().bg >= 0 ? (COLORREF)S().bg : RGB(255, 255, 255);
      if (!PickColor(hwnd, c)) break;
      COLORREF c2 = RGB(GetRValue(c) / 2, GetGValue(c) / 2, GetBValue(c) / 2);
      if (!PickColor(hwnd, c2)) break;
      Snapshot();
      S().bg = (int)c; S().bg2 = (int)c2; S().bgAng = 5400000; S().bgImage.clear();
      Changed();
      break;
    }
    case P_BG_PIC: {
      std::wstring p = OpenFileDlg(hwnd, tr(L"Images|*.png;*.jpg;*.jpeg;*.gif;*.bmp|", L"图片|*.png;*.jpg;*.jpeg;*.gif;*.bmp|"));
      if (p.empty()) break;
      bytes data;
      if (!ReadFileBytes(p, data)) break;
      auto bmp = LoadImageBytes(data);
      if (!bmp) { ErrorBox(hwnd, tr(L"Unsupported image.", L"不支持的图片格式。")); break; }
      std::string ext = SniffImageExt(data);
      if (ext != "png" && ext != "jpeg") { bytes png; EncodeImage(bmp.get(), L"image/png", png); data.swap(png); }
      Snapshot();
      S().bgImage = data;
      Changed();
      break;
    }
    case P_BG_RESET: Snapshot(); S().bg = -1; S().bg2 = -1; S().bgImage.clear(); Changed(); break;
    case P_HIDE_BG: Snapshot(); S().hideMaster = !S().hideMaster; Changed(); UpdateUi(); break;
    case P_HIDE_SLIDE: Snapshot(); S().hidden = !S().hidden; Changed(); UpdateUi(); break;
    case P_SIZE169: case P_SIZE43: {
      Snapshot();
      long long ncx = id == P_SIZE169 ? 12192000 : 9144000, ncy = 6858000;
      double kx = (double)ncx / deck.cx;
      auto fix = [&](std::vector<Shape>& v) { for (auto& sh : v) MapShape(sh, 0, 0, (double)deck.cx, (double)deck.cy, 0, 0, (double)ncx, (double)deck.cy); };
      for (auto& s : deck.slides) fix(s.shapes);
      for (auto& l : deck.layouts) { fix(l.base.shapes); fix(l.ph); }
      (void)kx;
      deck.cx = ncx;
      deck.cy = ncy;
      Changed();
      break;
    }
    // ---- transitions
    case P_TCLICK: SetTrans([&](Transition& t) { t.advClick = !t.advClick; }); break;
    case P_TAFTER_CHK: SetTrans([&](Transition& t) { t.advAfter = t.advAfter >= 0 ? -1 : std::max(0, (int)llround(EditSeconds(tafterEdit, 0) * 1000)); }); break;
    case P_TALL: { Transition t = S().trans; SetTrans([&](Transition& x) { x = t; }, true); break; }
    case P_TPREVIEW: case P_APREVIEW: StartShow(cur, 3); break;
    // ---- animations
    case P_AN_NONE: SetAnim(0, false); break;
    case P_AN_APPEAR: SetAnim(AE_APPEAR, false); break;
    case P_AN_FADE: SetAnim(AE_FADE, false); break;
    case P_AN_FLY: SetAnim(AE_FLY, false); break;
    case P_AN_WIPE: SetAnim(AE_WIPE, false); break;
    case P_AN_ZOOM: SetAnim(AE_ZOOM, false); break;
    case P_AX_APPEAR: SetAnim(AE_APPEAR, true); break;
    case P_AX_FADE: SetAnim(AE_FADE, true); break;
    case P_AX_FLY: SetAnim(AE_FLY, true); break;
    case P_AX_WIPE: SetAnim(AE_WIPE, true); break;
    case P_AX_ZOOM: SetAnim(AE_ZOOM, true); break;
    case P_ADIR_T: EditAnim([](Anim& a) { a.dir = 1; a.preset = 0; }); break;
    case P_ADIR_R: EditAnim([](Anim& a) { a.dir = 2; a.preset = 0; }); break;
    case P_ADIR_B: EditAnim([](Anim& a) { a.dir = 4; a.preset = 0; }); break;
    case P_ADIR_L: EditAnim([](Anim& a) { a.dir = 8; a.preset = 0; }); break;
    case P_ASTART_CLICK: EditAnim([](Anim& a) { a.trigger = AT_CLICK; }); break;
    case P_ASTART_WITH: EditAnim([](Anim& a) { a.trigger = AT_WITH; }); break;
    case P_ASTART_AFTER: EditAnim([](Anim& a) { a.trigger = AT_AFTER; }); break;
    case P_AEARLIER: MoveAnim(-1); break;
    case P_ALATER: MoveAnim(1); break;
    case P_AREMOVE: {
      Anim* a = CurAnim();
      if (!a) break;
      Snapshot();
      S().anims.erase(S().anims.begin() + (CurAnim() - &S().anims[0]));
      lastAnim = -1;
      Changed();
      UpdateUi();
      break;
    }
    // ---- tables
    case P_ROW_ABOVE: TableRow(true); break;
    case P_ROW_BELOW: TableRow(false); break;
    case P_COL_LEFT: TableCol(true); break;
    case P_COL_RIGHT: TableCol(false); break;
    case P_DEL_ROW: TableDelRows(); break;
    case P_DEL_COL: TableDelCols(); break;
    case P_DEL_TABLE: if (SelTable()) DeleteSelection(); break;
    case P_MERGE: TableMerge(true); break;
    case P_UNMERGE: TableMerge(false); break;
    case P_CELL_FILL: { COLORREF c = cellColor; TableCells([&](TableCell& x, int, int, int, int, int, int) { x.fill = (int)c; }); break; }
    case P_CELL_FILL_PICK: if (PickColor(hwnd, cellColor)) { rb.SetColorBar(P_CELL_FILL, cellColor); Command(P_CELL_FILL, 0, nullptr); } break;
    case P_CELL_NOFILL: TableCells([&](TableCell& x, int, int, int, int, int, int) { x.fill = -1; }); break;
    case P_BORDER_ALL: case P_BORDER_OUT: case P_BORDER_NONE: {
      int col = id == P_BORDER_NONE ? -1 : (int)RGB(0, 0, 0);
      bool outer = id == P_BORDER_OUT;
      TableCells([&](TableCell& x, int r, int c, int r0, int r1, int c0, int c1) {
        int rr = r + x.rowSpan - 1, ce = c + x.gridSpan - 1;
        if (!outer || c == c0) x.bL = col;
        if (!outer || ce >= c1) x.bR = col;
        if (!outer || r == r0) x.bT = col;
        if (!outer || rr >= r1) x.bB = col;
      });
      break;
    }
    case P_HDR_ROW: case P_BAND_ROW: case P_FIRST_COL: case P_LAST_ROW:
      if (SelTable()) {
        Snapshot();
        Table& t = SelTable()->table;
        if (id == P_HDR_ROW) t.firstRow = !t.firstRow;
        else if (id == P_BAND_ROW) t.bandRow = !t.bandRow;
        else if (id == P_FIRST_COL) t.firstCol = !t.firstCol;
        else t.lastRow = !t.lastRow;
        Changed();
        UpdateUi();
      }
      break;
    // ---- view / show
    case P_NOTES: showNotes = !showNotes; SetSettingInt(L"SlidesNotes", showNotes ? 1 : 0); Layout(); UpdateUi(); break;
    case P_SORTER: case P_NORMAL:
      if (editing) CommitText();
      CommitNotes();
      sorter = id == P_SORTER;
      ClearSel();
      Layout();
      InvalidateRect(canvas, nullptr, FALSE);
      UpdateStatus();
      UpdateUi();
      break;
    case P_USE_PRESENTER: SetSettingInt(L"SlidesPresenter", GetSettingInt(L"SlidesPresenter", 1) ? 0 : 1); UpdateUi(); break;
    case P_PRESENTER: StartShow(cur, 2); break;
    case P_SHOW: StartShow(0); break;
    case P_SHOW_CUR: StartShow(cur); break;
  }
}

void SlidesWnd::BuildRibbon() {
  const RbMenu layouts = {{P_NEW_TITLE, tr(L"Title Slide", L"标题幻灯片")}, {P_NEW_CONTENT, tr(L"Title and Content", L"标题和内容")},
                          {P_NEW_SECTION, tr(L"Section Header", L"节标题")}, {P_NEW_BLANK, tr(L"Blank", L"空白")}, {0, L""},
                          {P_DUPSLIDE, tr(L"Duplicate Slide", L"复制幻灯片")}};
  RbMenu shapes;
  for (auto& g : kShapes) shapes.push_back({P_SHAPE_BASE + (int)g.k, tr(g.en, g.zh)});
  const RbMenu sizes = {{P_SIZE169, tr(L"Widescreen (16:9)", L"宽屏 (16:9)")}, {P_SIZE43, tr(L"Standard (4:3)", L"标准 (4:3)")}};
  const RbMenu arrange = {{P_FRONT, tr(L"Bring to Front", L"置于顶层")}, {P_FORWARD, tr(L"Bring Forward", L"上移一层")}, {P_BACKWARD, tr(L"Send Backward", L"下移一层")},
                          {P_BACK, tr(L"Send to Back", L"置于底层")}, {0, L""}, {P_GROUP, tr(L"Group", L"组合")}, {P_UNGROUP, tr(L"Ungroup", L"取消组合")}};
  const RbMenu align = {{P_ALIGN_L, tr(L"Align Left", L"左对齐")}, {P_ALIGN_C, tr(L"Align Center", L"水平居中")}, {P_ALIGN_R, tr(L"Align Right", L"右对齐")},
                        {P_ALIGN_T, tr(L"Align Top", L"顶端对齐")}, {P_ALIGN_M, tr(L"Align Middle", L"垂直居中")}, {P_ALIGN_B, tr(L"Align Bottom", L"底端对齐")}, {0, L""},
                        {P_DIST_H, tr(L"Distribute Horizontally", L"横向分布")}, {P_DIST_V, tr(L"Distribute Vertically", L"纵向分布")}};
  const RbMenu rotate = {{P_ROT_R, tr(L"Rotate Right 90\u00B0", L"向右旋转 90\u00B0")}, {P_ROT_L, tr(L"Rotate Left 90\u00B0", L"向左旋转 90\u00B0")},
                         {P_FLIP_V, tr(L"Flip Vertical", L"垂直翻转")}, {P_FLIP_H, tr(L"Flip Horizontal", L"水平翻转")}};
  const RbMenu grad = {{P_GRAD_NONE, tr(L"No Gradient", L"无渐变")}, {0, L""}, {P_GRAD_LIGHT, tr(L"Light Variation", L"浅色变体")}, {P_GRAD_DARK, tr(L"Dark Variation", L"深色变体")}, {0, L""},
                       {P_GRAD_H, tr(L"Linear Right", L"线性向右")}, {P_GRAD_V, tr(L"Linear Down", L"线性向下")}, {P_GRAD_D, tr(L"Linear Diagonal", L"线性对角")}};
  const RbMenu autofit = {{P_AUTOFIT_NONE, tr(L"Do Not Autofit", L"不自动调整")}, {P_AUTOFIT_SHRINK, tr(L"Shrink Text on Overflow", L"溢出时缩排文字")},
                          {P_AUTOFIT_RESIZE, tr(L"Resize Shape to Fit Text", L"根据文字调整形状大小")}};
  const RbMenu outline = {{P_LINECOL, tr(L"Outline Color...", L"轮廓颜色...")}, {P_LINEW, tr(L"Weight...", L"粗细...")}, {P_NOLINE, tr(L"No Outline", L"无轮廓")}};
  RbMenu tables;
  for (int i = 0; i < (int)(sizeof(kTableSizes) / sizeof(kTableSizes[0])); i++) tables.push_back({P_TBL_SIZE + i, Fmt(tr(L"%d x %d Table", L"%d x %d 表格"), kTableSizes[i].c, kTableSizes[i].r)});
  tables.push_back({0, L""});
  tables.push_back({P_TABLE_DLG, tr(L"Insert Table...", L"插入表格...")});
  // ---- Home
  rb.Tab(tr(L"Home", L"开始"));
  rb.Group(tr(L"Clipboard", L"剪贴板"));
  rb.Large(CMD_PASTE, L"\uE77F", tr(L"Paste", L"粘贴"));
  rb.Small(CMD_CUT, L"\uE8C6", tr(L"Cut", L"剪切"));
  rb.Small(CMD_COPY, L"\uE8C8", tr(L"Copy", L"复制"));
  rb.Small(P_DELSHAPE, L"\uE74D", tr(L"Delete", L"删除"), tr(L"Delete the selected object", L"删除所选对象"));
  rb.Group(tr(L"Slides", L"幻灯片"));
  rb.Large(P_NEWSLIDE, L"\uE710", tr(L"New Slide", L"新建幻灯片"), tr(L"Add a slide with a title and content", L"添加带标题和内容的幻灯片"), RB_SPLIT, layouts);
  rb.Small(P_DUPSLIDE, L"\uE8C8", tr(L"Duplicate", L"复制"), tr(L"Duplicate the slide", L"复制幻灯片"));
  rb.Small(P_DELSLIDE, L"\uE74D", tr(L"Delete Slide", L"删除幻灯片"));
  rb.Group(tr(L"Font", L"字体"));
  fontCombo = rb.Combo(P_FONT, 140, true, tr(L"Font", L"字体"));
  HDC dc = GetDC(hwnd);
  LOGFONTW lf = {};
  lf.lfCharSet = DEFAULT_CHARSET;
  EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW* l, const TEXTMETRICW*, DWORD, LPARAM p) -> int {
    if (l->lfFaceName[0] != L'@' && SendMessageW((HWND)p, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)l->lfFaceName) == CB_ERR) SendMessageW((HWND)p, CB_ADDSTRING, 0, (LPARAM)l->lfFaceName);
    return 1;
  }, (LPARAM)fontCombo, 0);
  ReleaseDC(hwnd, dc);
  sizeCombo = rb.Combo(P_SIZE, 56, true, tr(L"Font size", L"字号"));
  for (auto s : {L"10", L"12", L"14", L"16", L"18", L"20", L"24", L"28", L"32", L"36", L"40", L"44", L"48", L"54", L"60", L"72", L"96"}) SendMessageW(sizeCombo, CB_ADDSTRING, 0, (LPARAM)s);
  rb.Icon(P_GROW, L"\uE8E8", tr(L"Increase Font Size", L"增大字号"));
  rb.Icon(P_SHRINK, L"\uE8E7", tr(L"Decrease Font Size", L"减小字号"));
  rb.Row();
  rb.Icon(P_BOLD, L"B", tr(L"Bold", L"加粗"), RB_TEXT | RB_BOLD);
  rb.Icon(P_ITALIC, L"I", tr(L"Italic", L"倾斜"), RB_TEXT | RB_ITALIC);
  rb.Icon(P_UNDER, L"U", tr(L"Underline", L"下划线"), RB_TEXT | RB_UNDER);
  rb.ColorSplit(P_COLOR, P_COLOR_PICK, L"\uE8D3", tr(L"Font Color", L"字体颜色"), &fontColor);
  rb.Group(tr(L"Paragraph", L"段落"));
  rb.Icon(P_BULLETS, L"\uE8FD", tr(L"Bullets", L"项目符号"));
  rb.Icon(P_VTOP, L"\uE74A", tr(L"Text at Top", L"文本顶端对齐"));
  rb.Icon(P_VMID, L"\uE8E3", tr(L"Text in Middle", L"文本垂直居中"));
  rb.Icon(P_VBOT, L"\uE74B", tr(L"Text at Bottom", L"文本底端对齐"));
  rb.Row();
  rb.Icon(P_ALEFT, L"\uE8E4", tr(L"Align Left", L"左对齐"));
  rb.Icon(P_ACENTER, L"\uE8E3", tr(L"Center", L"居中"));
  rb.Icon(P_ARIGHT, L"\uE8E2", tr(L"Align Right", L"右对齐"));
  rb.Icon(P_AUTOFIT, L"\uE740", tr(L"Autofit", L"自动调整"), 0, autofit);
  rb.Group(tr(L"Drawing", L"绘图"));
  rb.Large(0, L"\uE739", tr(L"Shapes", L"形状"), tr(L"Insert a shape", L"插入形状"), 0, shapes);
  rb.ColorSplit(P_FILL, P_FILL_PICK, L"\uE771", tr(L"Shape Fill", L"形状填充"), &fillColor, {{P_NOFILL, tr(L"No Fill", L"无填充")}});
  rb.Icon(P_LINECOL, L"\uE70F", tr(L"Shape Outline...", L"形状轮廓..."), 0, outline);
  rb.Icon(P_SHADOW, L"\uE81E", tr(L"Shadow", L"阴影"));
  rb.Row();
  rb.Icon(P_ARRANGE_DUMMY_FRONT, L"\uE74A", tr(L"Arrange", L"排列"), 0, arrange);
  rb.Icon(P_ALIGN, L"\uE8E3", tr(L"Align", L"对齐"), 0, align);
  rb.Icon(P_ROTATE, L"\uE7AD", tr(L"Rotate", L"旋转"), 0, rotate);
  // ---- Insert
  rb.Tab(tr(L"Insert", L"插入"));
  rb.Group(tr(L"Slides", L"幻灯片"));
  rb.Large(P_NEWSLIDE, L"\uE710", tr(L"New Slide", L"新建幻灯片"), tr(L"Add a slide with a title and content", L"添加带标题和内容的幻灯片"), RB_SPLIT, layouts);
  rb.Group(tr(L"Tables", L"表格"));
  rb.Large(P_TABLE, L"\uE80A", tr(L"Table", L"表格"), tr(L"Insert a table", L"插入表格"), RB_SPLIT, tables);
  rb.Group(tr(L"Images", L"图像"));
  rb.Large(P_PICTURE, L"\uEB9F", tr(L"Picture", L"图片"), tr(L"Insert a picture from a file", L"从文件插入图片"));
  rb.Group(tr(L"Illustrations", L"插图"));
  rb.Large(0, L"\uE739", tr(L"Shapes", L"形状"), tr(L"Insert a shape", L"插入形状"), 0, shapes);
  rb.Icon(P_RECT, L"\uE739", tr(L"Rectangle", L"矩形"));
  rb.Icon(P_ELLIPSE, L"\uEA3A", tr(L"Oval", L"椭圆"));
  rb.Icon(P_ARROW, L"\uE72A", tr(L"Arrow", L"箭头"));
  rb.Icon(P_SHAPE_BASE + (int)Kind::Star5, L"\u2606", tr(L"Star", L"星形"), RB_SYMBOL);
  rb.Row();
  rb.Icon(P_LINE, L"\uE738", tr(L"Line", L"直线"));
  rb.Icon(P_ROUNDRECT, L"\uE71A", tr(L"Rounded Rectangle", L"圆角矩形"));
  rb.Icon(P_TRIANGLE, L"\u25B3", tr(L"Triangle", L"三角形"), RB_SYMBOL);
  rb.Icon(P_SHAPE_BASE + (int)Kind::WedgeRect, L"\uE8BD", tr(L"Callout", L"标注"));
  rb.Group(tr(L"Text", L"文本"));
  rb.Large(P_TEXTBOX, L"\uE8D2", tr(L"Text Box", L"文本框"), tr(L"Insert a text box", L"插入文本框"));
  // ---- Design
  rb.Tab(tr(L"Design", L"设计"));
  rb.Group(tr(L"Variants", L"变体"));
  RbMenu schemes;
  for (int i = 0; i < (int)ColorSchemes().size(); i++) schemes.push_back({P_SCHEME_BASE + i, tr(ColorSchemes()[i].en, ColorSchemes()[i].zh)});
  rb.Large(0, L"\uE790", tr(L"Colors", L"颜色"), tr(L"Theme colours of the presentation", L"演示文稿的主题颜色"), 0, schemes);
  rb.Group(tr(L"Customize", L"自定义"));
  rb.Large(0, L"\uE7F4", tr(L"Slide Size", L"幻灯片大小"), nullptr, 0, sizes);
  rb.Large(P_BG, L"\uE771", tr(L"Format Background", L"设置背景格式"), tr(L"Background color of this slide", L"当前幻灯片的背景颜色"), RB_SPLIT,
           {{P_BG, tr(L"Solid Color (This Slide)...", L"纯色（当前幻灯片）...")}, {P_BG_ALL, tr(L"Solid Color (All Slides)...", L"纯色（全部幻灯片）...")},
            {P_BG_GRAD, tr(L"Gradient...", L"渐变...")}, {P_BG_PIC, tr(L"Picture...", L"图片...")}, {0, L""},
            {P_HIDE_BG, tr(L"Hide Background Graphics", L"隐藏背景图形")}, {P_BG_RESET, tr(L"Reset Background", L"重置背景")}});
  rb.Small(P_BG_ALL, L"\uE771", tr(L"Background for All", L"全部应用背景"));
  rb.Small(P_HIDE_BG, L"\uE7B3", tr(L"Hide Background Graphics", L"隐藏背景图形"));
  // ---- Transitions
  rb.Tab(tr(L"Transitions", L"切换"));
  rb.Group(tr(L"Preview", L"预览"));
  rb.Large(P_TPREVIEW, L"\uE768", tr(L"Preview", L"预览"), tr(L"Play this slide in the slide show", L"放映当前幻灯片"));
  rb.Group(tr(L"Transition to This Slide", L"切换到此幻灯片"));
  for (auto& t : kTrans) rb.Large(P_TR_BASE + t.type, t.glyph, tr(t.en, t.zh), nullptr, RB_SYMBOL);
  rb.Large(P_TOPTIONS, L"\uE713", tr(L"Effect Options", L"效果选项"), tr(L"Direction of the transition", L"切换效果的方向"));
  rb.SetMenuBuilder(P_TOPTIONS, [this](HMENU m) {
    int t = S().trans.type, d = S().trans.dir;
    auto add = [&](int k, const wchar_t* en, const wchar_t* zh) { AppendMenuW(m, MF_STRING | (d == k ? MF_CHECKED : 0), P_TDIR0 + k, tr(en, zh)); };
    if (t == TR_SPLIT) { add(0, L"Vertical Out", L"中央向左右展开"); add(1, L"Vertical In", L"左右向中央收缩"); add(2, L"Horizontal Out", L"中央向上下展开"); add(3, L"Horizontal In", L"上下向中央收缩"); }
    else if (t == TR_ZOOM) { add(0, L"In", L"放大"); add(1, L"Out", L"缩小"); }
    else if (t == TR_PUSH || t == TR_WIPE || t == TR_COVER || t == TR_UNCOVER) { add(0, L"From Right", L"自右侧"); add(1, L"From Bottom", L"自底部"); add(2, L"From Left", L"自左侧"); add(3, L"From Top", L"自顶部"); }
    else AppendMenuW(m, MF_STRING | MF_GRAYED, 0, tr(L"(no options)", L"（无选项）"));
  });
  rb.Group(tr(L"Timing", L"计时"));
  rb.Small(P_TALL, L"\uE8B3", tr(L"Apply To All", L"应用到全部"), tr(L"Use this transition and timing for every slide", L"所有幻灯片使用此切换和计时"));
  rb.Small(P_TCLICK, L"\uE962", tr(L"On Mouse Click", L"单击鼠标时"));
  rb.Small(P_TAFTER_CHK, L"\uE916", tr(L"After (s):", L"设置自动换片时间（秒）："));
  rb.Column();
  tdurEdit = rb.Edit(P_TDUR, 56, tr(L"Duration of the transition in seconds", L"切换持续时间（秒）"));
  rb.Row();
  tafterEdit = rb.Edit(P_TAFTER, 56, tr(L"Advance to the next slide after this many seconds", L"经过此秒数后切换到下一张"));
  // ---- Animations
  animTab = rb.Tab(tr(L"Animations", L"动画"));
  rb.Group(tr(L"Preview", L"预览"));
  rb.Large(P_APREVIEW, L"\uE768", tr(L"Preview", L"预览"), tr(L"Play this slide in the slide show", L"放映当前幻灯片"));
  rb.Group(tr(L"Entrance", L"进入"));
  rb.Large(P_AN_NONE, L"\u2715", tr(L"None", L"无"), tr(L"Remove the effects of the selected object", L"删除所选对象的动画"), RB_SYMBOL);
  rb.Large(P_AN_APPEAR, L"\u2726", tr(L"Appear", L"出现"), nullptr, RB_SYMBOL);
  rb.Large(P_AN_FADE, L"\u25D0", tr(L"Fade", L"淡入"), nullptr, RB_SYMBOL);
  rb.Large(P_AN_FLY, L"\u2197", tr(L"Fly In", L"飞入"), nullptr, RB_SYMBOL);
  rb.Large(P_AN_WIPE, L"\u25A4", tr(L"Wipe", L"擦除"), nullptr, RB_SYMBOL);
  rb.Large(P_AN_ZOOM, L"\u2295", tr(L"Zoom", L"缩放"), nullptr, RB_SYMBOL);
  rb.Group(tr(L"Exit", L"退出"));
  rb.Small(P_AX_APPEAR, L"\u2727", tr(L"Disappear", L"消失"), nullptr, RB_SYMBOL);
  rb.Small(P_AX_FADE, L"\u25D1", tr(L"Fade Out", L"淡出"), nullptr, RB_SYMBOL);
  rb.Small(P_AX_FLY, L"\u2198", tr(L"Fly Out", L"飞出"), nullptr, RB_SYMBOL);
  rb.Small(P_AX_WIPE, L"\u25A5", tr(L"Wipe Out", L"擦除退出"), nullptr, RB_SYMBOL);
  rb.Small(P_AX_ZOOM, L"\u2296", tr(L"Zoom Out", L"缩放退出"), nullptr, RB_SYMBOL);
  rb.Group(tr(L"Effect", L"效果"));
  rb.Large(P_AOPTIONS, L"\uE713", tr(L"Effect Options", L"效果选项"), tr(L"Direction of the effect", L"动画方向"), 0,
           {{P_ADIR_B, tr(L"From Bottom", L"自底部")}, {P_ADIR_L, tr(L"From Left", L"自左侧")}, {P_ADIR_R, tr(L"From Right", L"自右侧")}, {P_ADIR_T, tr(L"From Top", L"自顶部")}});
  rb.Group(tr(L"Timing", L"计时"));
  rb.Small(P_ASTART, L"\uE768", tr(L"Start", L"开始"), tr(L"When the effect starts", L"动画开始方式"), 0,
           {{P_ASTART_CLICK, tr(L"On Click", L"单击时")}, {P_ASTART_WITH, tr(L"With Previous", L"与上一动画同时")}, {P_ASTART_AFTER, tr(L"After Previous", L"上一动画之后")}});
  rb.Small(P_AEARLIER, L"\uE74A", tr(L"Move Earlier", L"向前移动"));
  rb.Small(P_ALATER, L"\uE74B", tr(L"Move Later", L"向后移动"));
  rb.Column();
  adurEdit = rb.Edit(P_ADUR, 56, tr(L"Duration of the effect in seconds", L"动画持续时间（秒）"));
  rb.Row();
  adelayEdit = rb.Edit(P_ADELAY, 56, tr(L"Delay before the effect in seconds", L"动画延迟（秒）"));
  rb.Row();
  rb.Icon(P_AREMOVE, L"\uE74D", tr(L"Remove This Effect", L"删除此动画"));
  // ---- Slide Show
  rb.Tab(tr(L"Slide Show", L"放映"));
  rb.Group(tr(L"Start Slide Show", L"开始放映幻灯片"));
  rb.Large(P_SHOW, L"\uE768", tr(L"From Beginning", L"从头开始"));
  rb.Large(P_SHOW_CUR, L"\uE714", tr(L"From Current Slide", L"从当前幻灯片开始"));
  rb.Large(P_PRESENTER, L"\uE7F4", tr(L"Presenter View", L"演示者视图"), tr(L"Current slide, next slide, notes and timer", L"当前幻灯片、下一张、备注和计时器"));
  rb.Group(tr(L"Set Up", L"设置"));
  rb.Small(P_USE_PRESENTER, L"\uE7F4", tr(L"Use Presenter View", L"使用演示者视图"), tr(L"Show the presenter view on this screen when a second monitor is connected", L"连接第二台显示器时在本屏幕显示演示者视图"));
  rb.Small(P_HIDE_SLIDE, L"\uED1A", tr(L"Hide Slide", L"隐藏幻灯片"));
  rb.Group(tr(L"Arrange", L"排列"));
  rb.Small(P_UP, L"\uE74A", tr(L"Move Slide Up", L"上移幻灯片"));
  rb.Small(P_DOWN, L"\uE74B", tr(L"Move Slide Down", L"下移幻灯片"));
  rb.Small(P_DELSLIDE, L"\uE74D", tr(L"Delete Slide", L"删除幻灯片"));
  // ---- Format (drawing tools)
  rb.Tab(tr(L"Shape Format", L"形状格式"));
  rb.Group(tr(L"Insert Shapes", L"插入形状"));
  rb.Large(0, L"\uE739", tr(L"Shapes", L"形状"), tr(L"Insert a shape", L"插入形状"), 0, shapes);
  rb.Large(P_TEXTBOX, L"\uE8D2", tr(L"Text Box", L"文本框"));
  rb.Group(tr(L"Shape Styles", L"形状样式"));
  rb.ColorSplit(P_FILL, P_FILL_PICK, L"\uE771", tr(L"Shape Fill", L"形状填充"), &fillColor, {{P_NOFILL, tr(L"No Fill", L"无填充")}});
  rb.Icon(P_GRAD, L"\uE790", tr(L"Gradient", L"渐变"), 0, grad);
  rb.Row();
  rb.Icon(P_LINECOL, L"\uE70F", tr(L"Shape Outline", L"形状轮廓"), 0, outline);
  rb.Icon(P_SHADOW, L"\uE81E", tr(L"Shadow", L"阴影"));
  rb.Group(tr(L"Arrange", L"排列"));
  rb.Small(P_FORWARD, L"\uE74A", tr(L"Bring Forward", L"上移一层"), nullptr, RB_SPLIT, {{P_FRONT, tr(L"Bring to Front", L"置于顶层")}});
  rb.Small(P_BACKWARD, L"\uE74B", tr(L"Send Backward", L"下移一层"), nullptr, RB_SPLIT, {{P_BACK, tr(L"Send to Back", L"置于底层")}});
  rb.Small(P_ALIGN, L"\uE8E3", tr(L"Align", L"对齐"), nullptr, 0, align);
  rb.Small(P_GROUP, L"\uF168", tr(L"Group", L"组合"), nullptr, RB_SPLIT, {{P_GROUP, tr(L"Group", L"组合")}, {P_UNGROUP, tr(L"Ungroup", L"取消组合")}});
  rb.Small(P_ROTATE, L"\uE7AD", tr(L"Rotate", L"旋转"), nullptr, 0, rotate);
  rb.Group(tr(L"Size", L"大小"));
  rb.Large(P_CROP, L"\uE7A8", tr(L"Crop", L"裁剪"), tr(L"Crop the picture: drag the black handles", L"裁剪图片：拖动黑色控点"));
  rb.Large(P_AUTOFIT, L"\uE740", tr(L"Autofit", L"自动调整"), nullptr, 0, autofit);
  // ---- Table
  tableTab = rb.Tab(tr(L"Table", L"表格"));
  rb.Group(tr(L"Table Style Options", L"表格样式选项"));
  rb.Small(P_HDR_ROW, L"\uE80A", tr(L"Header Row", L"标题行"));
  rb.Small(P_LAST_ROW, L"\uE80A", tr(L"Total Row", L"汇总行"));
  rb.Small(P_BAND_ROW, L"\uE80A", tr(L"Banded Rows", L"镶边行"));
  rb.Small(P_FIRST_COL, L"\uE80A", tr(L"First Column", L"第一列"));
  rb.Group(tr(L"Table Styles", L"表格样式"));
  RbMenu styles;
  for (int i = 0; i < (int)TableStyles().size(); i++) styles.push_back({P_TSTYLE_BASE + i, tr(TableStyles()[i].en, TableStyles()[i].zh)});
  rb.Large(P_TSTYLE, L"\uE80A", tr(L"Styles", L"样式"), tr(L"Table style", L"表格样式"), 0, styles);
  rb.ColorSplit(P_CELL_FILL, P_CELL_FILL_PICK, L"\uE771", tr(L"Shading", L"底纹"), &cellColor, {{P_CELL_NOFILL, tr(L"No Fill", L"无填充")}});
  rb.Icon(P_BORDERS, L"\uE80A", tr(L"Borders", L"边框"), 0, {{P_BORDER_ALL, tr(L"All Borders", L"所有框线")}, {P_BORDER_OUT, tr(L"Outside Borders", L"外侧框线")}, {P_BORDER_NONE, tr(L"No Border", L"无框线")}});
  rb.Group(tr(L"Rows & Columns", L"行和列"));
  rb.Large(P_DEL_ROW, L"\uE74D", tr(L"Delete", L"删除"), nullptr, 0, {{P_DEL_ROW, tr(L"Delete Rows", L"删除行")}, {P_DEL_COL, tr(L"Delete Columns", L"删除列")}, {P_DEL_TABLE, tr(L"Delete Table", L"删除表格")}});
  rb.Small(P_ROW_ABOVE, L"\uE70E", tr(L"Insert Above", L"在上方插入"));
  rb.Small(P_ROW_BELOW, L"\uE70D", tr(L"Insert Below", L"在下方插入"));
  rb.Small(P_COL_LEFT, L"\uE76B", tr(L"Insert Left", L"在左侧插入"));
  rb.Small(P_COL_RIGHT, L"\uE76C", tr(L"Insert Right", L"在右侧插入"));
  rb.Group(tr(L"Merge", L"合并"));
  rb.Small(P_MERGE, L"\uE8C1", tr(L"Merge Cells", L"合并单元格"));
  rb.Small(P_UNMERGE, L"\uE8C0", tr(L"Split Cells", L"拆分单元格"));
  // ---- View
  rb.Tab(tr(L"View", L"视图"));
  rb.Group(tr(L"Presentation Views", L"演示文稿视图"));
  rb.Large(P_NORMAL, L"\uE8A1", tr(L"Normal", L"普通"));
  rb.Large(P_SORTER, L"\uF0E2", tr(L"Slide Sorter", L"幻灯片浏览"));
  rb.Group(tr(L"Show", L"显示"));
  rb.Large(P_NOTES, L"\uE70B", tr(L"Notes", L"备注"), tr(L"Show or hide the speaker notes pane", L"显示或隐藏备注窗格"));
  rb.Group(tr(L"Export", L"导出"));
  rb.Large(P_PNG, L"\uEB9F", tr(L"Slide as Image", L"导出为图片"), tr(L"Save the current slide as PNG", L"将当前幻灯片保存为 PNG"));
  rb.Large(CMD_PREVIEW, L"\uE7C3", tr(L"Print Preview", L"打印预览"));
  frame.AddViewGroup();
  rb.SelectTab(0);
}

void SlidesWnd::Layout() {
  RECT rc;
  GetClientRect(hwnd, &rc);
  int tbh = frame.Layout(rc.right);
  SendMessageW(status, WM_SIZE, 0, 0);
  RECT sr;
  GetWindowRect(status, &sr);
  int sh = sr.bottom - sr.top;
  int tw = sorter ? 0 : Sc(hwnd, 210);
  int h = rc.bottom - tbh - sh;
  int nh = (showNotes && !sorter) ? std::min(Sc(hwnd, 110), h / 3) : 0;
  ShowWindow(thumbs, sorter ? SW_HIDE : SW_SHOW);
  SetWindowPos(thumbs, nullptr, 0, tbh, std::max(1, tw), h, SWP_NOZORDER);
  SetWindowPos(canvas, nullptr, tw, tbh, std::max<int>(10, rc.right - tw), std::max(10, h - nh), SWP_NOZORDER);
  if (notesEdit) {
    ShowWindow(notesEdit, nh ? SW_SHOW : SW_HIDE);
    if (nh) SetWindowPos(notesEdit, nullptr, tw + Sc(hwnd, 4), tbh + h - nh + Sc(hwnd, 2), std::max<int>(10, rc.right - tw - Sc(hwnd, 8)), nh - Sc(hwnd, 4), SWP_NOZORDER);
  }
}

bool SlidesWnd::Create(bool visible) {
  headless = !visible;
  if (IsChinese()) { deck.majorFont = L"\u7B49\u7EBF Light"; deck.minorFont = L"\u7B49\u7EBF"; }
  deck.slides.push_back(MakeSlide(deck, 0));
  showNotes = GetSettingInt(L"SlidesNotes", 1) != 0;
  hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, kSlidesClass, L"QCOM-SmartDesk Slides", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                         nullptr, nullptr, GetModuleHandleW(nullptr), this);
  if (!hwnd) return false;
  SetAppIcon(hwnd, 3);
  frame.Create(hwnd, DocKind::Slides, headless);
  frame.confirmClose = [this] { return ConfirmClose(); };
  frame.docPath = [this] { return path; };
  // shared services (services.h): AutoSave copies, recovery / templates, print preview
  frame.saveCopy = [this](const std::wstring& p) { return WriteFileBytes(p, WritePptx(deck)); };
  frame.adopt = [this](const std::wstring& p, bool dirty) { path = p; modified = dirty; UpdateTitle(); };
  frame.pages = [this]() -> PageSource* { return new DeckPages(this); };
  frame.fileMenu = [] {
    HMENU m = BuildFileMenu(true);
    InsertMenuW(m, CMD_PROPS, MF_BYCOMMAND | MF_STRING, P_PNG, tr(L"Export Slide as &Image...", L"将幻灯片导出为图片(&I)..."));
    return m;
  };
  BuildRibbon();
  for (HWND e : {tdurEdit, tafterEdit, adurEdit, adelayEdit}) if (e) SetWindowSubclass(e, RibbonEditSub, 2, (DWORD_PTR)this);
  thumbs = CreateWindowExW(0, kThumbClass, L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, hwnd, nullptr, nullptr, this);
  canvas = CreateWindowExW(0, kCanvasClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_TABSTOP, 0, 0, 10, 10, hwnd, nullptr, nullptr, this);
  editor = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN, 0, 0, 10, 10, canvas, (HMENU)21, nullptr, nullptr);
  SetWindowSubclass(editor, EditSub, 1, (DWORD_PTR)this);
  notesEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN, 0, 0, 10, 10, hwnd, (HMENU)22, nullptr, nullptr);
  SendMessageW(notesEdit, WM_SETFONT, (WPARAM)UiFont(Dpi(hwnd), 11), FALSE);
  status = CreateWindowExW(0, QCSD_STATUSCLASS, L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd, nullptr, nullptr, nullptr);
  int parts[2] = {Sc(hwnd, 260), -1};
  SendMessageW(status, SB_SETPARTS, 2, (LPARAM)parts);
  std::vector<ACCEL> acc = {
      {FCONTROL | FVIRTKEY, 'N', CMD_NEW_SLIDES}, {FCONTROL | FVIRTKEY, 'M', P_NEWSLIDE}, {FVIRTKEY, VK_F5, P_SHOW}, {FSHIFT | FVIRTKEY, VK_F5, P_SHOW_CUR},
      {FALT | FVIRTKEY, VK_F5, P_PRESENTER},
      {FCONTROL | FVIRTKEY, 'Z', CMD_UNDO}, {FCONTROL | FVIRTKEY, 'Y', CMD_REDO}, {FCONTROL | FVIRTKEY, 'C', CMD_COPY}, {FCONTROL | FVIRTKEY, 'X', CMD_CUT},
      {FCONTROL | FVIRTKEY, 'V', CMD_PASTE}, {FCONTROL | FVIRTKEY, 'B', P_BOLD}, {FCONTROL | FVIRTKEY, 'I', P_ITALIC}, {FCONTROL | FVIRTKEY, 'U', P_UNDER},
      {FCONTROL | FVIRTKEY, VK_OEM_6, P_GROW}, {FCONTROL | FVIRTKEY, VK_OEM_4, P_SHRINK}, {FCONTROL | FVIRTKEY, VK_UP, P_UP}, {FCONTROL | FVIRTKEY, VK_DOWN, P_DOWN},
      {FCONTROL | FVIRTKEY, 'E', P_ACENTER}, {FCONTROL | FVIRTKEY, 'L', P_ALEFT}, {FCONTROL | FVIRTKEY, 'R', P_ARIGHT}, {FCONTROL | FVIRTKEY, 'A', CMD_SELALL},
      {FCONTROL | FVIRTKEY, 'G', P_GROUP}, {FCONTROL | FSHIFT | FVIRTKEY, 'G', P_UNGROUP}, {FCONTROL | FVIRTKEY, 'D', P_DUPSLIDE_OR_SHAPE}};
  SetWindowAccel(hwnd, CommonAccel(acc));
  Layout();
  GoTo(0);
  UpdateTitle();
  UpdateStatus();
  if (!headless) SetTimer(hwnd, 7, 250, nullptr);  // repaints the animation badges when the ribbon tab changes
  return true;
}

void SlidesWnd::ContextMenu(int x, int y) {
  HMENU pm = CreatePopupMenu();
  Shape* s = Sel();
  AppendMenuStr(pm, CMD_CUT, tr(L"Cu&t", L"剪切(&T)"));
  AppendMenuStr(pm, CMD_COPY, tr(L"&Copy", L"复制(&C)"));
  AppendMenuStr(pm, CMD_PASTE, tr(L"&Paste", L"粘贴(&P)"));
  AppendMenuStr(pm, P_DELSHAPE, tr(L"&Delete", L"删除(&D)"));
  if (SelTable()) {
    AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
    AppendMenuStr(pm, P_ROW_ABOVE, tr(L"Insert Row Above", L"在上方插入行"));
    AppendMenuStr(pm, P_ROW_BELOW, tr(L"Insert Row Below", L"在下方插入行"));
    AppendMenuStr(pm, P_COL_LEFT, tr(L"Insert Column Left", L"在左侧插入列"));
    AppendMenuStr(pm, P_COL_RIGHT, tr(L"Insert Column Right", L"在右侧插入列"));
    AppendMenuStr(pm, P_DEL_ROW, tr(L"Delete Rows", L"删除行"));
    AppendMenuStr(pm, P_DEL_COL, tr(L"Delete Columns", L"删除列"));
    AppendMenuStr(pm, P_MERGE, tr(L"Merge Cells", L"合并单元格"));
    AppendMenuStr(pm, P_UNMERGE, tr(L"Split Cells", L"拆分单元格"));
    AppendMenuStr(pm, P_CELL_FILL_PICK, tr(L"Shading...", L"底纹..."));
  }
  AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
  if (sels.size() > 1) AppendMenuStr(pm, P_GROUP, tr(L"&Group", L"组合(&G)"));
  if (s && s->kind == Kind::Group) AppendMenuStr(pm, P_UNGROUP, tr(L"&Ungroup", L"取消组合(&U)"));
  AppendMenuStr(pm, P_FRONT, tr(L"Bring to Front", L"置于顶层"));
  AppendMenuStr(pm, P_BACK, tr(L"Send to Back", L"置于底层"));
  if (s && s->kind == Kind::Picture) AppendMenuStr(pm, P_CROP, tr(L"C&rop", L"裁剪(&R)"));
  if (s && s->kind != Kind::Table) {
    AppendMenuStr(pm, P_FILL_PICK, tr(L"Fill...", L"填充..."));
    AppendMenuStr(pm, P_LINECOL, tr(L"Outline...", L"轮廓..."));
    AppendMenuStr(pm, P_SHADOW, tr(L"Shadow", L"阴影"), MF_STRING | (s->shadow ? MF_CHECKED : 0));
  }
  AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
  AppendMenuStr(pm, P_BG, tr(L"Slide Background...", L"幻灯片背景..."));
  POINT p = {x, y};
  ClientToScreen(canvas, &p);
  TrackPopupMenu(pm, TPM_RIGHTBUTTON, p.x, p.y, 0, hwnd, nullptr);
  DestroyMenu(pm);
}

void SlidesWnd::SorterMouse(UINT m, WPARAM wp, int x, int y) {
  POINT pt = {x, y};
  (void)wp;
  if (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN) {
    SetFocus(canvas);
    int h = SorterHit(pt);
    if (h >= 0) { CommitNotes(); cur = h; UpdateStatus(); }
    InvalidateRect(canvas, nullptr, FALSE);
    if (m == WM_LBUTTONDOWN && h >= 0) { drag = 6; handle = h; dragStart = pt; sorterDrop = -1; SetCapture(canvas); }
    if (m == WM_RBUTTONDOWN) {
      HMENU pm = CreatePopupMenu();
      AppendMenuStr(pm, P_NEW_CONTENT, tr(L"&New Slide", L"新建幻灯片(&N)"));
      AppendMenuStr(pm, P_DUPSLIDE, tr(L"D&uplicate Slide", L"复制幻灯片(&U)"));
      AppendMenuStr(pm, P_DELSLIDE, tr(L"&Delete Slide", L"删除幻灯片(&D)"));
      AppendMenuStr(pm, P_HIDE_SLIDE, tr(L"&Hide Slide", L"隐藏幻灯片(&H)"), MF_STRING | (S().hidden ? MF_CHECKED : 0));
      ClientToScreen(canvas, &pt);
      TrackPopupMenu(pm, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
      DestroyMenu(pm);
    }
    return;
  }
  if (m == WM_LBUTTONDBLCLK) {
    int h = SorterHit(pt);
    if (h >= 0) { cur = h; Command(P_NORMAL, 0, nullptr); GoTo(h); }
    return;
  }
  if (m == WM_MOUSEMOVE && drag == 6) {
    if (abs(x - dragStart.x) + abs(y - dragStart.y) > Sc(hwnd, 6)) { sorterDrop = SorterHit(pt, true); InvalidateRect(canvas, nullptr, FALSE); }
    return;
  }
  if (m == WM_LBUTTONUP && drag == 6) {
    ReleaseCapture();
    drag = 0;
    if (sorterDrop >= 0) MoveSlideTo(handle, sorterDrop);
    sorterDrop = -1;
    InvalidateRect(canvas, nullptr, FALSE);
  }
}

void SlidesWnd::CanvasMouse(UINT m, WPARAM wp, int x, int y) {
  if (sorter) { SorterMouse(m, wp, x, y); return; }
  POINT pt = {x, y};
  double sc = Scale();
  bool multi = (wp & (MK_SHIFT | MK_CONTROL)) != 0;
  if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) {
    if (editing) CommitText();
    SetFocus(canvas);
    int h = HitHandle(pt);
    if (h >= 0 && !multi) {
      Snapshot();
      drag = h == 8 ? 3 : 2;
      handle = h;
      dragStart = pt;
      dragOrig = *Sel();
      SetCapture(canvas);
      return;
    }
    int hit = HitShape(pt);
    if (hit >= 0 && multi && m == WM_LBUTTONDOWN) { ToggleSel(hit); InvalidateRect(canvas, nullptr, FALSE); UpdateUi(); return; }
    if (hit < 0) {
      if (!multi) ClearSel();
      drag = 5;
      dragStart = dragNow = pt;
      SetCapture(canvas);
      InvalidateRect(canvas, nullptr, FALSE);
      UpdateUi();
      return;
    }
    Shape& hs = S().shapes[hit];
    if (hs.kind == Kind::Table) {
      bool wasSel = sel == hit && sels.size() == 1;
      RECT tr0 = ShapeRect(hs);
      int tol = Sc(hwnd, 5);
      bool onEdge = abs(x - tr0.left) <= tol || abs(x - tr0.right) <= tol || abs(y - tr0.top) <= tol || abs(y - tr0.bottom) <= tol;
      if (!wasSel) SetSel(hit);
      int r = -1, c = -1;
      if (!onEdge && CellAt(hs, pt, r, c)) {
        // column border inside the table: drag to resize the columns
        long long ex = 0;
        for (int k = 0; k + 1 < hs.table.Cols(); k++) {
          ex += hs.table.cols[k];
          int bx = tr0.left + (int)(ex * sc);
          if (wasSel && abs(x - bx) <= Sc(hwnd, 3)) {
            Snapshot();
            drag = 7; handle = k + 1; dragStart = pt; dragOrig = hs;
            SetCapture(canvas);
            return;
          }
        }
        cr0 = cr1 = r;
        cc0 = cc1 = c;
        InvalidateRect(canvas, nullptr, FALSE);
        UpdateUi();
        if (m == WM_LBUTTONDBLCLK || wasSel) {
          if (m == WM_LBUTTONDBLCLK) { BeginText(nullptr); return; }
          drag = 4;
          SetCapture(canvas);
          return;
        }
      }
      Snapshot();
      drag = 1;
      dragStart = pt;
      dragOrigs.clear();
      for (int i : sels) dragOrigs.push_back(S().shapes[i]);
      SetCapture(canvas);
      return;
    }
    if (!IsSel(hit)) SetSel(hit);
    else sel = hit;
    InvalidateRect(canvas, nullptr, FALSE);
    UpdateUi();
    if (m == WM_LBUTTONDBLCLK && sels.size() == 1) {
      if (S().shapes[hit].kind == Kind::Picture) { Command(P_CROP, 0, nullptr); return; }
      BeginText(nullptr);
      return;
    }
    // clicking an empty placeholder starts typing straight away
    if (sels.size() == 1 && !S().shapes[hit].HasText() && S().shapes[hit].phType != 0 && S().shapes[hit].kind == Kind::Text) { BeginText(nullptr); return; }
    Snapshot();
    drag = 1;
    dragStart = pt;
    dragOrigs.clear();
    for (int i : sels) dragOrigs.push_back(S().shapes[i]);
    SetCapture(canvas);
    return;
  }
  if (m == WM_MOUSEMOVE && drag) {
    long long dx = (long long)((x - dragStart.x) / sc), dy = (long long)((y - dragStart.y) / sc);
    if (drag == 5) { dragNow = pt; InvalidateRect(canvas, nullptr, FALSE); return; }
    if (drag == 4) {
      Shape* t = SelTable();
      int r, c;
      if (t && CellAt(*t, pt, r, c)) { cr1 = r; cc1 = c; InvalidateRect(canvas, nullptr, FALSE); }
      return;
    }
    if (drag == 1) {
      for (size_t k = 0; k < sels.size() && k < dragOrigs.size(); k++) {
        Shape s = dragOrigs[k];
        MoveShape(s, dx, dy);
        S().shapes[sels[k]] = s;
      }
      InvalidateRect(canvas, nullptr, FALSE);
      return;
    }
    Shape* sp = Sel();
    if (!sp) return;
    Shape& s = *sp;
    if (drag == 7) {
      int k = handle;
      long long a = dragOrig.table.cols[k - 1] + dx, b = dragOrig.table.cols[k] - dx, mn = 91440;
      if (a < mn) { b -= mn - a; a = mn; }
      if (b < mn) { a -= mn - b; b = mn; }
      s.table.cols[k - 1] = a;
      s.table.cols[k] = b;
      InvalidateRect(canvas, nullptr, FALSE);
      return;
    }
    if (drag == 3) {
      RECT r = ShapeRect(dragOrig);
      double cx = (r.left + r.right) / 2.0, cy = (r.top + r.bottom) / 2.0;
      double ang = atan2(y - cy, x - cx) * 180 / 3.14159265358979 + 90;
      if (GetKeyState(VK_SHIFT) < 0) ang = floor(ang / 15 + 0.5) * 15;
      int rot = (int)llround(ang * 60000);
      s.rot = ((rot % 21600000) + 21600000) % 21600000;
      InvalidateRect(canvas, nullptr, FALSE);
      return;
    }
    // resize: the mouse delta in the shape's own (unrotated) frame
    if (dragOrig.rot) {
      double a = -Rad(dragOrig.rot);
      double ldx = dx * cos(a) - dy * sin(a), ldy = dx * sin(a) + dy * cos(a);
      dx = (long long)ldx;
      dy = (long long)ldy;
    }
    long long l = dragOrig.x, t = dragOrig.y, r = dragOrig.x + dragOrig.cx, b = dragOrig.y + dragOrig.cy;
    if (handle == 0 || handle == 6 || handle == 7) l += dx;
    if (handle == 2 || handle == 3 || handle == 4) r += dx;
    if (handle == 0 || handle == 1 || handle == 2) t += dy;
    if (handle == 4 || handle == 5 || handle == 6) b += dy;
    if (cropMode && s.kind == Kind::Picture) {
      // the picture stays put, the frame moves over it
      double fw = dragOrig.cx / std::max(0.01, 1 - (dragOrig.crop[0] + dragOrig.crop[2]) / 100000.0);
      double fh = dragOrig.cy / std::max(0.01, 1 - (dragOrig.crop[1] + dragOrig.crop[3]) / 100000.0);
      int c[4] = {dragOrig.crop[0], dragOrig.crop[1], dragOrig.crop[2], dragOrig.crop[3]};
      if (l != dragOrig.x) c[0] += (int)((l - dragOrig.x) / fw * 100000);
      if (r != dragOrig.x + dragOrig.cx) c[2] -= (int)((r - dragOrig.x - dragOrig.cx) / fw * 100000);
      if (t != dragOrig.y) c[1] += (int)((t - dragOrig.y) / fh * 100000);
      if (b != dragOrig.y + dragOrig.cy) c[3] -= (int)((b - dragOrig.y - dragOrig.cy) / fh * 100000);
      for (int k = 0; k < 4; k++) c[k] = std::max(0, c[k]);
      if (c[0] + c[2] > 95000 || c[1] + c[3] > 95000) return;
      for (int k = 0; k < 4; k++) s.crop[k] = c[k];
      s.x = dragOrig.x + (long long)((c[0] - dragOrig.crop[0]) / 100000.0 * fw);
      s.y = dragOrig.y + (long long)((c[1] - dragOrig.crop[1]) / 100000.0 * fh);
      s.cx = (long long)(fw * (1 - (c[0] + c[2]) / 100000.0));
      s.cy = (long long)(fh * (1 - (c[1] + c[3]) / 100000.0));
      InvalidateRect(canvas, nullptr, FALSE);
      return;
    }
    bool corner = handle == 0 || handle == 2 || handle == 4 || handle == 6;
    if ((s.kind == Kind::Picture || GetKeyState(VK_SHIFT) < 0) && corner && dragOrig.cx > 0 && dragOrig.cy > 0) {
      double ar = (double)dragOrig.cx / dragOrig.cy;
      long long w = r - l;
      long long hh = (long long)(w / ar);
      if (handle == 0 || handle == 2) t = b - hh; else b = t + hh;
    }
    if (r < l) std::swap(l, r);
    if (b < t && s.kind != Kind::Line) std::swap(t, b);
    if (s.kind == Kind::Group || s.kind == Kind::Table) {
      Shape n = dragOrig;
      long long nb = std::max(t + 1, b);
      MapShape(n, (double)dragOrig.x, (double)dragOrig.y, (double)dragOrig.cx, (double)dragOrig.cy, (double)l, (double)t, (double)std::max(1LL, r - l), (double)(nb - t));
      s = n;
      if (s.kind == Kind::Group) Bounds(s);
    } else {
      s.x = l; s.y = t; s.cx = std::max(0LL, r - l); s.cy = s.kind == Kind::Line ? b - t : std::max(0LL, b - t);
      if (s.cy < 0) { s.cy = -s.cy; s.y = b; s.flipV = !dragOrig.flipV; }
      if (s.rot) {  // keep the opposite side in place for rotated shapes
        double oc_x = dragOrig.x + dragOrig.cx / 2.0, oc_y = dragOrig.y + dragOrig.cy / 2.0;
        double nc_x = s.x + s.cx / 2.0, nc_y = s.y + s.cy / 2.0;
        double ddx = nc_x - oc_x, ddy = nc_y - oc_y, a = Rad(s.rot);
        double rx = ddx * cos(a) - ddy * sin(a), ry = ddx * sin(a) + ddy * cos(a);
        s.x += (long long)(rx - ddx);
        s.y += (long long)(ry - ddy);
      }
    }
    InvalidateRect(canvas, nullptr, FALSE);
    return;
  }
  if (m == WM_MOUSEMOVE) {
    LPCWSTR cur = IDC_ARROW;
    int h = HitHandle(pt);
    if (h >= 0) {
      static LPCWSTR curs[8] = {IDC_SIZENWSE, IDC_SIZENS, IDC_SIZENESW, IDC_SIZEWE, IDC_SIZENWSE, IDC_SIZENS, IDC_SIZENESW, IDC_SIZEWE};
      cur = h == 8 ? IDC_HAND : curs[h];
    } else if (Shape* s = Sel()) {
      RECT r = ShapeRect(*s);
      POINT q = Unrotate(*s, pt);
      if (PtInRect(&r, q)) cur = IDC_SIZEALL;
      if (SelTable() && PtInRect(&r, pt)) {
        cur = IDC_IBEAM;
        long long ex = 0;
        for (int k = 0; k + 1 < s->table.Cols(); k++) {
          ex += s->table.cols[k];
          if (abs(x - (r.left + (int)(ex * sc))) <= Sc(hwnd, 3)) cur = IDC_SIZEWE;
        }
        int tol = Sc(hwnd, 5);
        if (abs(x - r.left) <= tol || abs(x - r.right) <= tol || abs(y - r.top) <= tol || abs(y - r.bottom) <= tol) cur = IDC_SIZEALL;
      }
    }
    SetCursor(LoadCursor(nullptr, cur));
    return;
  }
  if (m == WM_LBUTTONUP && drag) {
    ReleaseCapture();
    int d = drag;
    drag = 0;
    if (d == 5) {
      RECT band = {std::min(dragStart.x, dragNow.x), std::min(dragStart.y, dragNow.y), std::max(dragStart.x, dragNow.x), std::max(dragStart.y, dragNow.y)};
      if (band.right - band.left > 3 || band.bottom - band.top > 3) {
        for (int i = 0; i < (int)S().shapes.size(); i++) {
          RECT r = ShapeRect(S().shapes[i]);
          if (r.left >= band.left && r.right <= band.right && r.top >= band.top && r.bottom <= band.bottom && !IsSel(i)) { sels.push_back(i); sel = i; }
        }
      }
      InvalidateRect(canvas, nullptr, FALSE);
      UpdateUi();
      return;
    }
    if (d == 4) { UpdateUi(); return; }
    bool moved = false;
    if (d == 1) {
      for (size_t k = 0; k < sels.size() && k < dragOrigs.size(); k++)
        if (S().shapes[sels[k]].x != dragOrigs[k].x || S().shapes[sels[k]].y != dragOrigs[k].y) moved = true;
    } else if (Shape* s = Sel()) {
      moved = s->x != dragOrig.x || s->y != dragOrig.y || s->cx != dragOrig.cx || s->cy != dragOrig.cy || s->rot != dragOrig.rot || s->table.cols != dragOrig.table.cols;
    }
    if (moved) { if (d == 2 || d == 7) FitSel(); Changed(); }
    else if (!undo.empty()) undo.pop_back();
    return;
  }
  if (m == WM_RBUTTONDOWN) {
    int hit = HitShape(pt);
    if (hit >= 0 && !IsSel(hit)) { SetSel(hit); }
    if (hit < 0) ClearSel();
    if (hit >= 0 && S().shapes[hit].kind == Kind::Table) {
      int r, c;
      if (CellAt(S().shapes[hit], pt, r, c) && (cr0 < 0 || r < std::min(cr0, cr1) || r > std::max(cr0, cr1) || c < std::min(cc0, cc1) || c > std::max(cc0, cc1))) { cr0 = cr1 = r; cc0 = cc1 = c; }
    }
    InvalidateRect(canvas, nullptr, FALSE);
    UpdateUi();
    ContextMenu(x, y);
  }
}

bool SlidesWnd::CanvasKey(WPARAM vk) {
  if (sorter) {
    switch (vk) {
      case VK_LEFT: case VK_UP: cur = std::max(0, cur - (vk == VK_UP ? SorterCols() : 1)); break;
      case VK_RIGHT: case VK_DOWN: cur = std::min((int)deck.slides.size() - 1, cur + (vk == VK_DOWN ? SorterCols() : 1)); break;
      case VK_HOME: cur = 0; break;
      case VK_END: cur = (int)deck.slides.size() - 1; break;
      case VK_DELETE: DelSlide(); break;
      case VK_RETURN: Command(P_NORMAL, 0, nullptr); GoTo(cur); return true;
      default: return false;
    }
    InvalidateRect(canvas, nullptr, FALSE);
    UpdateStatus();
    return true;
  }
  Shape* s = Sel();
  bool ctrl = GetKeyState(VK_CONTROL) < 0;
  long long step = ctrl ? 12700 : 91440;
  switch (vk) {
    case VK_DELETE: Command(P_DELSHAPE, 0, nullptr); return true;
    case VK_ESCAPE:
      if (cropMode) { cropMode = false; InvalidateRect(canvas, nullptr, FALSE); UpdateUi(); return true; }
      ClearSel(); InvalidateRect(canvas, nullptr, FALSE); UpdateUi(); return true;
    case VK_F2: case VK_RETURN: if (s) BeginText(nullptr); return true;
    case VK_PRIOR: GoTo(cur - 1); return true;
    case VK_NEXT: GoTo(cur + 1); return true;
    case VK_TAB:
      if (!S().shapes.empty()) { SetSel(((sel < 0 ? -1 : sel) + (GetKeyState(VK_SHIFT) < 0 ? (int)S().shapes.size() - 1 : 1)) % (int)S().shapes.size()); InvalidateRect(canvas, nullptr, FALSE); UpdateUi(); }
      return true;
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
      if (!s) { if (vk == VK_UP || vk == VK_LEFT) GoTo(cur - 1); else GoTo(cur + 1); return true; }
      Snapshot();
      for (int i : sels) MoveShape(S().shapes[i], vk == VK_LEFT ? -step : vk == VK_RIGHT ? step : 0, vk == VK_UP ? -step : vk == VK_DOWN ? step : 0);
      Changed();
      return true;
  }
  return false;
}

LRESULT CALLBACK SlidesWnd::EditSub(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) {
  SlidesWnd* w = (SlidesWnd*)ref;
  if (m == WM_KEYDOWN && wp == VK_ESCAPE) { w->CommitText(); return 0; }
  if (m == WM_KEYDOWN && wp == VK_TAB && w->editCell) { w->NextCell(GetKeyState(VK_SHIFT) < 0); return 0; }
  if (m == WM_CHAR && wp == L'\t' && w->editCell) return 0;
  if (m == WM_GETDLGCODE) return DLGC_WANTALLKEYS | DefSubclassProc(h, m, wp, lp);
  if (m == WM_KILLFOCUS && w->editing) {
    LRESULT r = DefSubclassProc(h, m, wp, lp);
    w->CommitText();
    return r;
  }
  return DefSubclassProc(h, m, wp, lp);
}

LRESULT CALLBACK SlidesWnd::RibbonEditSub(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) {
  SlidesWnd* w = (SlidesWnd*)ref;
  if (m == WM_KEYDOWN && (wp == VK_RETURN || wp == VK_ESCAPE)) {
    if (wp == VK_ESCAPE) w->UpdateUi();
    SetFocus(w->canvas);
    return 0;
  }
  if (m == WM_CHAR && (wp == L'\r' || wp == 27)) return 0;
  return DefSubclassProc(h, m, wp, lp);
}

LRESULT CALLBACK SlidesWnd::CanvasProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  SlidesWnd* w = (SlidesWnd*)GetWindowLongPtrW(h, GWLP_USERDATA);
  if (m == WM_NCCREATE) { w = (SlidesWnd*)((CREATESTRUCTW*)lp)->lpCreateParams; SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w); }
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
      w->PaintCanvas(mdc);
      BitBlt(dc, 0, 0, rc.right, rc.bottom, mdc, 0, 0, SRCCOPY);
      SelectObject(mdc, ob);
      DeleteObject(bmp);
      DeleteDC(mdc);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: if (w->editing) w->CommitText(); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_MOUSEMOVE: case WM_LBUTTONUP: case WM_RBUTTONDOWN:
      w->CanvasMouse(m, wp, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
      return 0;
    case WM_CAPTURECHANGED:
      if (w->drag && (HWND)lp != h) { w->drag = 0; InvalidateRect(h, nullptr, FALSE); }
      return 0;
    case WM_SETCURSOR: if (LOWORD(lp) == HTCLIENT) return TRUE; break;
    case WM_MOUSEWHEEL:
      if (w->sorter) {
        RECT rc;
        GetClientRect(h, &rc);
        RECT last = w->SorterRect((int)w->deck.slides.size() - 1);
        int maxScroll = std::max(0, (int)(last.bottom + w->sorterScroll + Sc(w->hwnd, 40) - rc.bottom));
        w->sorterScroll = std::max(0, std::min(maxScroll, w->sorterScroll - GET_WHEEL_DELTA_WPARAM(wp)));
        InvalidateRect(h, nullptr, FALSE);
        return 0;
      }
      w->GoTo(w->cur + (GET_WHEEL_DELTA_WPARAM(wp) > 0 ? -1 : 1));
      return 0;
    case WM_GETDLGCODE: return DLGC_WANTALLKEYS | DLGC_WANTCHARS;
    case WM_KEYDOWN: if (w->CanvasKey(wp)) return 0; break;
    case WM_CHAR:
      if (wp >= 32 && w->Sel() && w->sels.size() == 1 && !w->sorter && GetKeyState(VK_CONTROL) >= 0) { wchar_t s[2] = {(wchar_t)wp, 0}; w->BeginText(s); }
      return 0;
    case WM_COMMAND: return SendMessageW(w->hwnd, m, wp, lp);
  }
  return DefWindowProcW(h, m, wp, lp);
}

LRESULT CALLBACK SlidesWnd::ThumbProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  SlidesWnd* w = (SlidesWnd*)GetWindowLongPtrW(h, GWLP_USERDATA);
  if (m == WM_NCCREATE) { w = (SlidesWnd*)((CREATESTRUCTW*)lp)->lpCreateParams; SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w); }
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
      w->PaintThumbs(mdc);
      BitBlt(dc, 0, 0, rc.right, rc.bottom, mdc, 0, 0, SRCCOPY);
      SelectObject(mdc, ob);
      DeleteObject(bmp);
      DeleteDC(mdc);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_MOUSEWHEEL: {
      RECT rc;
      GetClientRect(h, &rc);
      int maxScroll = std::max(0, (int)w->deck.slides.size() * w->ThumbH() - (int)rc.bottom + Sc(w->hwnd, 20));
      w->thumbScroll = std::max(0, std::min(maxScroll, w->thumbScroll - GET_WHEEL_DELTA_WPARAM(wp)));
      InvalidateRect(h, nullptr, FALSE);
      return 0;
    }
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: {
      POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      SetFocus(w->canvas);
      for (int i = 0; i < (int)w->deck.slides.size(); i++) {
        RECT r = w->ThumbRect(i);
        r.left = 0;
        r.bottom += Sc(w->hwnd, 12);
        if (PtInRect(&r, p)) { w->GoTo(i); break; }
      }
      if (m == WM_RBUTTONDOWN) {
        HMENU pm = CreatePopupMenu();
        AppendMenuStr(pm, P_NEW_CONTENT, tr(L"&New Slide", L"新建幻灯片(&N)"));
        AppendMenuStr(pm, P_DUPSLIDE, tr(L"D&uplicate Slide", L"复制幻灯片(&U)"));
        AppendMenuStr(pm, P_DELSLIDE, tr(L"&Delete Slide", L"删除幻灯片(&D)"));
        AppendMenuStr(pm, P_HIDE_SLIDE, tr(L"&Hide Slide", L"隐藏幻灯片(&H)"), MF_STRING | (w->S().hidden ? MF_CHECKED : 0));
        AppendMenuStr(pm, P_UP, tr(L"Move &Up", L"上移(&U)"));
        AppendMenuStr(pm, P_DOWN, tr(L"Move D&own", L"下移(&O)"));
        AppendMenuStr(pm, P_BG, tr(L"&Background...", L"背景(&B)..."));
        ClientToScreen(h, &p);
        TrackPopupMenu(pm, TPM_RIGHTBUTTON, p.x, p.y, 0, w->hwnd, nullptr);
        DestroyMenu(pm);
      }
      return 0;
    }
    case WM_LBUTTONDBLCLK: w->StartShow(w->cur); return 0;
  }
  return DefWindowProcW(h, m, wp, lp);
}

LRESULT CALLBACK SlidesWnd::Proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  SlidesWnd* w = (SlidesWnd*)GetWindowLongPtrW(h, GWLP_USERDATA);
  if (m == WM_NCCREATE) { w = (SlidesWnd*)((CREATESTRUCTW*)lp)->lpCreateParams; w->hwnd = h; SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w); }
  if (!w) return DefWindowProcW(h, m, wp, lp);
  switch (m) {
    case WM_CREATE: if (!w->headless) WindowOpened(); return 0;
    case WM_SIZE: if (w->canvas) w->Layout(); return 0;
    case WM_SETFOCUS: if (w->canvas) SetFocus(w->canvas); return 0;
    case WM_COMMAND:
      if (LOWORD(wp) == P_DUPSLIDE_OR_SHAPE) { if (w->Sel() && !w->sorter) { w->Command(CMD_COPY, 0, nullptr); w->Command(CMD_PASTE, 0, nullptr); } else w->DupSlide(); return 0; }
      if (LOWORD(wp) == P_ARRANGE_DUMMY_FRONT) { w->ZOrder(0); return 0; }
      w->Command(LOWORD(wp), HIWORD(wp), (HWND)lp);
      return 0;
    case WM_CTLCOLOREDIT:
      if ((HWND)lp == w->notesEdit) {
        SetTextColor((HDC)wp, Pal().inputText);
        SetBkColor((HDC)wp, Pal().input);
        return (LRESULT)CachedBrush(Pal().input);
      }
      break;
    case WM_TIMER:
      if (wp == 7 && w->rb.CurrentTab() != w->lastTab) { w->lastTab = w->rb.CurrentTab(); InvalidateRect(w->canvas, nullptr, FALSE); }
      return 0;
    case WM_SHOWEND:
      w->show = nullptr;
      w->GoTo((int)wp);
      SetForegroundWindow(h);
      return 0;
    case WM_DROPFILES: {
      wchar_t f[MAX_PATH * 2];
      HDROP d = (HDROP)wp;
      UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
      for (UINT i = 0; i < n; i++) if (DragQueryFileW(d, i, f, MAX_PATH * 2)) OpenAny(f, h);
      DragFinish(d);
      return 0;
    }
    case WM_CLOSE: if (!w->headless && !w->ConfirmClose()) return 0; DestroyWindow(h); return 0;
    case WM_DESTROY: {
      bool hl = w->headless;
      KillTimer(h, 7);
      if (w->show && IsWindow(w->show)) PostMessageW(w->show, WM_CLOSE, 0, 0);
      SetWindowLongPtrW(h, GWLP_USERDATA, 0);
      SetWindowLongPtrW(w->canvas, GWLP_USERDATA, 0);
      SetWindowLongPtrW(w->thumbs, GWLP_USERDATA, 0);
      RemoveWindowSubclass(w->editor, EditSub, 1);
      for (HWND e : {w->tdurEdit, w->tafterEdit, w->adurEdit, w->adelayEdit}) if (e) RemoveWindowSubclass(e, RibbonEditSub, 2);
      HFONT f = (HFONT)SendMessageW(w->editor, WM_GETFONT, 0, 0);
      if (f) DeleteObject(f);
      HFONT nf = (HFONT)SendMessageW(w->notesEdit, WM_GETFONT, 0, 0);
      if (nf) DeleteObject(nf);
      delete w;
      if (!hl) WindowClosed();
      return 0;
    }
  }
  return DefWindowProcW(h, m, wp, lp);
}

void RegisterSlides() {
  static bool done = false;
  if (done) return;
  WNDCLASSEXW wc = {sizeof(wc)};
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.lpfnWndProc = SlidesWnd::Proc;
  wc.lpszClassName = kSlidesClass;
  wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
  RegisterClassExW(&wc);
  wc.hbrBackground = nullptr;
  wc.style = CS_DBLCLKS;
  wc.lpfnWndProc = SlidesWnd::ThumbProc;
  wc.lpszClassName = kThumbClass;
  RegisterClassExW(&wc);
  wc.hCursor = nullptr;
  wc.lpfnWndProc = SlidesWnd::CanvasProc;
  wc.lpszClassName = kCanvasClass;
  RegisterClassExW(&wc);
  done = true;
}

}  // namespace

HWND OpenSlides(const std::wstring& path) {
  RegisterSlides();
  SlidesWnd* w = new SlidesWnd();
  if (!w->Create(true)) { delete w; return nullptr; }
  HWND h = w->hwnd;
  ShowDocWindow(h);
  if (!path.empty() && !w->LoadFile(path)) { DestroyWindow(h); return nullptr; }
  w->GoTo(0);
  UpdateWindow(h);
  return h;
}

int SlidesConvert(const std::wstring& in, const std::wstring& out) {
  RegisterSlides();
  SlidesWnd* w = new SlidesWnd();
  if (!w->Create(false)) { delete w; return 2; }
  int rc = 0;
  if (!w->LoadFile(in)) rc = 3;
  else if (!w->SaveTo(out)) rc = 4;
  DestroyWindow(w->hwnd);
  return rc;
}

}  // namespace qcsd
