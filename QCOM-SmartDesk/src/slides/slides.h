// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Presentation model (EMU coordinates, like PresentationML).
#pragma once
#include "../common/util.h"
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace qcsd {
namespace sl {

constexpr long long kEmuPerInch = 914400;

struct TextRun {
  std::wstring text;  // '\v' = line break
  bool b = false, i = false, u = false;
  int size = 0;        // hundredths of a point; 0 = shape default
  int color = -1;      // COLORREF or -1 = default
  std::wstring font;   // empty = theme font
};

struct TextPara {
  std::vector<TextRun> runs;
  int align = 0;       // 0 left, 1 center, 2 right, 3 justify
  int level = 0;
  bool bullet = false;
  std::wstring PlainText() const { std::wstring s; for (auto& r : runs) s += r.text; return s; }
};

// Geometry presets. Keep the order: values are only used in memory, the file format uses the
// DrawingML preset names (see PresetName / PresetKind).
enum class Kind {
  Text, Rect, RoundRect, Ellipse, Triangle, Arrow, Line, Picture,
  Diamond, Pentagon, Hexagon, Octagon, Star5, Star4, Chevron, HomePlate, Parallelogram, Trapezoid, RtTriangle,
  LeftArrow, UpArrow, DownArrow, LeftRightArrow, Plus, Heart, WedgeRect, WedgeRoundRect, WedgeEllipse, Cloud,
  Table, Group,
};
const char* PresetName(Kind k);             // "rect", "star5", ...
Kind PresetKind(const std::string& prst);   // Kind::Rect for unknown presets
bool IsGeometry(Kind k);                    // drawn from a preset outline (not text / line / picture / table / group)

// Table (graphicFrame / a:tbl). Colours: -2 = from the table style, -1 = none, otherwise COLORREF.
struct TableCell {
  std::vector<TextPara> paras;
  int fill = -2;
  int bL = -2, bR = -2, bT = -2, bB = -2;   // border colours
  int gridSpan = 1, rowSpan = 1;
  bool hMerge = false, vMerge = false;     // covered by a merged neighbour
  int anchor = 0;                          // 0 top, 1 middle, 2 bottom
  std::wstring PlainText() const { std::wstring s; for (size_t i = 0; i < paras.size(); i++) { if (i) s += L"\n"; s += paras[i].PlainText(); } return s; }
};
struct Table {
  std::vector<long long> cols, rows;        // EMU
  std::vector<std::vector<TableCell>> cells; // [row][col]
  std::string styleId;                      // "{GUID}" of a built-in table style ("" = none)
  bool firstRow = true, bandRow = true, firstCol = false, lastRow = false, lastCol = false, bandCol = false;
  int Rows() const { return (int)rows.size(); }
  int Cols() const { return (int)cols.size(); }
};

struct Shape {
  Kind kind = Kind::Text;
  long long x = 0, y = 0, cx = 0, cy = 0;
  int fill = -1, line = -1;   // COLORREF or -1 = none
  int lineW = 12700;          // EMU
  int anchor = 0;             // 0 top, 1 middle, 2 bottom
  int defSize = 1800;         // default text size (1/100 pt)
  int defColor = 0;           // default text colour
  double fontScale = 1.0;     // normAutofit
  int phType = 0;             // 0 none, 1 title, 2 body, 3 centred title, 4 subtitle, 5 other placeholder
  bool flipH = false, flipV = false;
  int rot = 0;                // 60000ths of a degree
  std::vector<TextPara> paras;
  bytes image;
  std::string imageExt;       // png / jpeg
  std::wstring name;
  // ---- additions ----
  int id = 0;                 // cNvPr id, unique in the slide (animations refer to it)
  int fill2 = -1;             // second gradient stop (>= 0 => linear gradient fill -> fill2)
  int gradAng = 5400000;      // gradient angle, 60000ths of a degree (90 deg = top to bottom)
  bool shadow = false;        // outer shadow
  int autofit = 0;            // 0 none, 1 shrink text on overflow (normAutofit), 2 resize shape to fit text (spAutoFit)
  int crop[4] = {0, 0, 0, 0}; // picture crop l, t, r, b in 1/1000 percent (a:srcRect)
  std::vector<std::pair<std::string, int>> adj;  // preset adjust values (name, value) in file order; empty = defaults
  std::string phName, phIdx;  // placeholder type / idx as in the file ("" = not a placeholder)
  std::vector<Shape> kids;    // Kind::Group: children in slide coordinates
  Table table;                // Kind::Table
  bool HasText() const { for (auto& p : paras) for (auto& r : p.runs) if (!r.text.empty()) return true; return false; }
};

// Slide transition (p:transition). dir: 0 left, 1 up, 2 right, 3 down = direction of the motion
// (PresentationML "From Right" = 0). Split: 0 vertical out, 1 vertical in, 2 horizontal out, 3 horizontal in.
// Zoom: 0 in, 1 out.
enum TransType { TR_NONE, TR_FADE, TR_PUSH, TR_WIPE, TR_SPLIT, TR_COVER, TR_UNCOVER, TR_ZOOM, TR_CUT, TR_COUNT };
struct Transition {
  int type = TR_NONE;
  int dir = 0;
  int dur = 0;           // ms, 0 = default for the type
  bool advClick = true;
  int advAfter = -1;     // ms, -1 = off
};
int DefaultTransitionMs(int type);

// Animation effect (p:timing). effect = PresentationML preset id: 1 appear, 2 fly, 10 fade, 22 wipe, 53 zoom.
// dir (fly/wipe, presetSubtype): 1 from top, 2 from right, 4 from bottom, 8 from left.
enum AnimEffect { AE_APPEAR = 1, AE_FLY = 2, AE_FADE = 10, AE_WIPE = 22, AE_ZOOM = 53 };
enum AnimTrigger { AT_CLICK, AT_WITH, AT_AFTER };
struct Anim {
  int spid = 0;
  int effect = AE_FADE;
  bool exit = false;
  int dir = 4;
  int dur = 500;     // ms
  int delay = 0;     // ms
  int trigger = AT_CLICK;
  int preset = 0, presetSub = 0;  // original preset of an imported effect we play approximately (0 = use effect)
};

struct Slide {
  std::vector<Shape> shapes;
  int bg = -1;  // COLORREF or -1 = inherited (layout / master) or white
  std::wstring notes;
  // ---- additions ----
  int bg2 = -1, bgAng = 5400000;  // gradient background (bg -> bg2)
  bytes bgImage;                  // picture background (stretched)
  Transition trans;
  std::vector<Anim> anims;        // main sequence, in order
  int layout = -1;                // index into Deck::layouts (-1 = none)
  std::string layoutType;         // wanted layout type for new slides ("title", "obj", "blank", "secHead")
  bool hideMaster = false;        // showMasterSp="0"
  bool hidden = false;            // show="0"
};

// A layout of an imported package: master + layout decoration (non-placeholder shapes,
// background) is drawn under every slide that uses it; the parts themselves are kept verbatim.
struct Layout {
  std::string part;        // "ppt/slideLayouts/slideLayout1.xml"
  std::string type;        // "title", "obj", "blank", "secHead", ...
  std::wstring name;
  Slide base;              // background + decoration shapes (master first, then layout)
  std::vector<Shape> ph;   // placeholder geometry (for new slides)
};

struct Deck {
  long long cx = 12192000, cy = 6858000;  // 16:9 (13.333 x 7.5 in)
  std::vector<Slide> slides;
  std::wstring majorFont = L"Calibri Light", minorFont = L"Calibri";
  // ---- additions ----
  // theme colour scheme: dk1 lt1 dk2 lt2 accent1..6 hlink folHlink
  std::vector<COLORREF> scheme = {RGB(0, 0, 0), RGB(255, 255, 255), RGB(0x44, 0x54, 0x6A), RGB(0xE7, 0xE6, 0xE6), RGB(0x44, 0x72, 0xC4), RGB(0xED, 0x7D, 0x31),
                                  RGB(0xA5, 0xA5, 0xA5), RGB(0xFF, 0xC0, 0x00), RGB(0x5B, 0x9B, 0xD5), RGB(0x70, 0xAD, 0x47), RGB(0x05, 0x63, 0xC1), RGB(0x95, 0x4F, 0x72)};
  std::wstring schemeName = L"Default";
  std::vector<Layout> layouts;            // only for imported packages
  // parts kept verbatim (masters, layouts, themes, their media); shared, so undo snapshots stay cheap
  std::shared_ptr<const std::map<std::string, bytes>> keep;
  std::map<std::string, std::string> keepTypes;  // part -> content type
  std::vector<std::pair<std::string, std::string>> masters;  // (sldMasterId id, master part) of kept masters
  std::string defaultTextStyle;           // original <p:defaultTextStyle> xml
};

bool ReadPptx(const bytes& data, Deck& deck, std::wstring* err);
bytes WritePptx(const Deck& deck);
bool ReadPpt(const bytes& data, Deck& deck, std::wstring* err);  // PowerPoint 97-2003 / .dps binary (pptbin.cpp)

// Rendering: draws slide into the device rectangle rc (keeps aspect ratio of the caller's rc).
struct RenderOpts {
  bool hints = false;                 // editor: placeholder prompts
  const std::vector<char>* visible = nullptr;  // per top-level shape (nullptr = all visible)
  int only = -1;                      // >= 0: draw only this shape, no background / layout
};
void RenderSlide(HDC dc, const Deck& deck, const Slide& s, const RECT& rc, bool editorHints = false);
void RenderSlideEx(HDC dc, const Deck& deck, const Slide& s, const RECT& rc, const RenderOpts& o);
// Lays out the text of a shape; used for hit-testing the text editor overlay height.
int FontPx(int sizeHundredths, double pxPerEmu);
// Text height (EMU) of a shape's text at fontScale 1.0 * scale, for autofit.
long long MeasureTextEmu(const Deck& deck, const Shape& sh, double scale);
// Applies the autofit rule of a shape (fontScale / height) and grows table rows to fit their text.
void AutoFit(const Deck& deck, Shape& sh);
// Table cell geometry (EMU, relative to the shape), honouring merges.
RECT CellRectEmu(const Shape& sh, int r, int c);
// Effective look of a table cell from the table style + explicit formatting.
struct CellLook { int fill; int border[4]; int text; bool bold; };
CellLook TableCellLook(const Deck& deck, const Table& t, int r, int c);
struct TableStyleInfo { const char* id; const wchar_t* en; const wchar_t* zh; };
const std::vector<TableStyleInfo>& TableStyles();
// Layout helpers used by the editor
Slide MakeSlide(const Deck& deck, int layout);  // 0 title, 1 title+content, 2 blank, 3 section header
void DefaultText(const Deck& deck, Shape& sh);
Shape MakeTable(const Deck& deck, int rows, int cols);
int NextShapeId(const Slide& s);
// Theme colour schemes offered in the Design tab.
struct SchemeInfo { const wchar_t* en; const wchar_t* zh; COLORREF c[12]; };
const std::vector<SchemeInfo>& ColorSchemes();
void ApplyColorScheme(Deck& d, const std::vector<COLORREF>& scheme, const std::wstring& name);

// Slide show (show.cpp): full screen show, optional presenter view.
// presenter: 0 off, 1 on when a second monitor exists, 2 presenter view now (also on one monitor),
// 3 preview of slide 'from' (its transition from black and all its animations, then closes).
// onEnd receives the index of the slide shown last.
HWND StartSlideShow(HWND owner, const Deck& deck, int from, int presenter, std::function<void(int)> onEnd);

}  // namespace sl
}  // namespace qcsd
