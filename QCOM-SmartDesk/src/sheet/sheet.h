// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Spreadsheet model, formula engine and number formatting.
#pragma once
#include "../common/util.h"
#include <unordered_map>
#include <map>
#include <set>

namespace qcsd {

constexpr int kMaxRows = 1048576, kMaxCols = 16384;

struct CellStyle {
  bool b = false, i = false, u = false, strike = false, wrap = false, border = false;
  int color = -1, fill = -1;     // COLORREF or -1
  int align = 0;                 // 0 general, 1 left, 2 center, 3 right
  int valign = 2;                // 0 top, 1 center, 2 bottom
  int sizePt = 11;
  std::wstring font;             // empty = default
  std::wstring fmt = L"General"; // number format code
  bool operator==(const CellStyle& o) const {
    return b == o.b && i == o.i && u == o.u && strike == o.strike && wrap == o.wrap && border == o.border && color == o.color &&
           fill == o.fill && align == o.align && valign == o.valign && sizePt == o.sizePt && font == o.font && fmt == o.fmt;
  }
};

struct Value {
  enum Type { Empty, Num, Str, Bool, Err } t = Empty;
  double n = 0;
  std::wstring s;  // string value or error text ("#DIV/0!")
  static Value Number(double d) { Value v; v.t = Num; v.n = d; return v; }
  static Value Text(const std::wstring& s) { Value v; v.t = Str; v.s = s; return v; }
  static Value Boolean(bool b) { Value v; v.t = Bool; v.n = b ? 1 : 0; return v; }
  static Value Error(const wchar_t* e) { Value v; v.t = Err; v.s = e; return v; }
};

struct Cell {
  std::wstring input;  // literal as typed, or "=FORMULA"
  Value v;             // constant value or computed result
  int style = 0;
  int spillRows = 0, spillCols = 0;  // dynamic-array anchor: extent of the spilled result (0 = none)
  bool IsFormula() const { return !input.empty() && input[0] == L'='; }
};

struct Merge { int r1, c1, r2, c2; };
struct RangeRef { int r1 = 0, c1 = 0, r2 = 0, c2 = 0; bool Has(int r, int c) const { return r >= r1 && r <= r2 && c >= c1 && c <= c2; } };

inline uint64_t CellKey(int r, int c) { return ((uint64_t)(uint32_t)r << 20) | (uint32_t)c; }

// ---- charts (DrawingML) ----
enum ChartType { CH_COLUMN, CH_BAR, CH_LINE, CH_PIE, CH_AREA, CH_SCATTER };
struct ChartSeries {
  std::wstring name, nameRef;    // literal name / reference to the name cell (e.g. Sheet1!$B$1)
  std::wstring catRef, valRef;   // categories (x values for scatter) / values
  int color = -1;                // COLORREF, -1 = automatic palette
  std::vector<std::wstring> cacheCat;  // cached data from the file (used when references cannot be resolved)
  std::vector<double> cacheVal;
};
struct Chart {
  int type = CH_COLUMN;
  int grouping = 0;              // 0 clustered/standard, 1 stacked, 2 percent stacked
  std::wstring title, xTitle, yTitle;
  int legendPos = 1;             // 0 none, 1 right, 2 bottom, 3 top, 4 left
  bool majorGrid = true;
  int col = 0, row = 0, dx = 0, dy = 0;  // top-left anchor cell + offset (px at 96 DPI)
  int w = 480, h = 288;          // size in px
  std::vector<ChartSeries> series;
};

// ---- conditional formatting ----
enum CfType { CFR_CELL, CFR_TEXT, CFR_DUP, CFR_UNIQUE, CFR_TOP, CFR_AVERAGE, CFR_SCALE, CFR_BAR, CFR_EXPR, CFR_BLANK, CFR_NOTBLANK };
enum CfOp { CFO_BETWEEN, CFO_NOTBETWEEN, CFO_EQ, CFO_NE, CFO_GT, CFO_LT, CFO_GE, CFO_LE };
struct CfStyle {
  int fill = -1, color = -1;     // COLORREF or -1
  bool b = false, i = false, u = false, strike = false;
  bool Empty() const { return fill < 0 && color < 0 && !b && !i && !u && !strike; }
};
struct CfRule {
  std::vector<RangeRef> ranges;  // sqref
  int type = CFR_CELL;
  int op = CFO_GT;               // CFR_CELL operator; CFR_TEXT: 0 contains, 1 notContains, 2 beginsWith, 3 endsWith
  std::wstring f1, f2;           // operands (formulas without '=' or constants); CFR_TEXT: the text
  int rank = 10;                 // CFR_TOP
  bool bottom = false, percent = false;  // CFR_TOP; CFR_AVERAGE uses bottom = below average
  CfStyle style;
  // colour scale (2 or 3 points) / data bar: cfvo type 0 min, 1 max, 2 num, 3 percent, 4 percentile
  int points = 2;
  int vt[3] = {0, 4, 1};
  double vv[3] = {0, 50, 0};
  int colors[3] = {0x6B69F8, 0x84EBFF, 0x7BBE63};  // COLORREF (red, yellow, green)
  int priority = 1;
  bool stopIfTrue = false;
};
// Result of evaluating conditional formats for one cell.
struct CfResult {
  CfStyle style;
  int scaleColor = -1;           // background from a colour scale
  double bar = -1;               // data bar length 0..1 (-1 = none)
  int barColor = 0;
};

// ---- data validation ----
enum DvType { DV_ANY, DV_WHOLE, DV_DECIMAL, DV_LIST, DV_DATE, DV_TIME, DV_TEXTLEN, DV_CUSTOM };
struct Validation {
  std::vector<RangeRef> ranges;
  int type = DV_ANY;
  int op = CFO_BETWEEN;
  std::wstring f1, f2;           // formulas/constants; list: "\"a,b,c\"" literal or range reference
  bool allowBlank = true, inCellDropdown = true, showError = true, showPrompt = true;
  int errStyle = 0;              // 0 stop, 1 warning, 2 information
  std::wstring errTitle, error, promptTitle, prompt;
};

// ---- AutoFilter ----
struct FilterCol {
  int col = 0;                   // offset from the first column of the filter range
  int kind = 0;                  // 0 none, 1 value list, 2 custom condition(s)
  std::vector<std::wstring> values;  // kind 1: displayed texts that stay visible
  bool blanks = false;           // kind 1: show blanks
  int op1 = CFO_EQ, op2 = -1;    // kind 2: operators (-1 none); text may use * ? wildcards
  std::wstring v1, v2;
  bool andOp = true;
};
struct AutoFilter {
  bool on = false;
  RangeRef ref;
  std::vector<FilterCol> cols;
  int sortCol = -1;              // absolute column of the last sort (-1 none)
  bool sortDesc = false;
  FilterCol* Find(int off) { for (auto& f : cols) if (f.col == off) return &f; return nullptr; }
};

struct CellComment { std::wstring author, text; bool visible = false; };

struct PrintSetup {
  int orientation = 0;           // 0 automatic (by width), 1 portrait, 2 landscape
  int paper = 9;                 // 9 A4, 1 Letter, 8 A3, 5 Legal
  int fitW = 0, fitH = 0;        // fit to N pages wide / tall (0 = not constrained); both 0 => scale
  int scale = 100;
  bool fitToPage = false;
  int repeatR1 = -1, repeatR2 = -1;  // rows repeated at the top of every page
  bool gridLines = false, headings = false, centerH = false;
};

struct Sheet {
  std::wstring name;
  std::unordered_map<uint64_t, Cell> cells;
  std::unordered_map<uint64_t, Value> spill;  // values of cells covered by a dynamic-array result
  std::map<int, int> colW, rowH;  // pixels at 96 DPI
  std::set<int> hidRows, hidCols;
  std::vector<Merge> merges;
  int freezeRows = 0, freezeCols = 0;
  int defColW = 64, defRowH = 20;
  bool showGrid = true;
  int tabColor = -1;
  std::vector<Chart> charts;
  std::vector<CfRule> condFmts;
  std::vector<Validation> validations;
  AutoFilter filter;
  std::map<uint64_t, CellComment> comments;
  PrintSetup print;

  Cell* Get(int r, int c) { auto it = cells.find(CellKey(r, c)); return it == cells.end() ? nullptr : &it->second; }
  const Cell* Get(int r, int c) const { auto it = cells.find(CellKey(r, c)); return it == cells.end() ? nullptr : &it->second; }
  Cell& At(int r, int c) { return cells[CellKey(r, c)]; }
  int ColW(int c) const { if (!hidCols.empty() && hidCols.count(c)) return 0; auto it = colW.find(c); return it == colW.end() ? defColW : it->second; }
  int RowH(int r) const { if (!hidRows.empty() && hidRows.count(r)) return 0; auto it = rowH.find(r); return it == rowH.end() ? defRowH : it->second; }
  int RawColW(int c) const { auto it = colW.find(c); return it == colW.end() ? defColW : it->second; }
  int RawRowH(int r) const { auto it = rowH.find(r); return it == rowH.end() ? defRowH : it->second; }
  void UsedRange(int& maxR, int& maxC) const;  // -1 when empty
  const Merge* MergeAt(int r, int c) const;
  // Value shown in a cell: its own value, or the spilled value of a dynamic array (nullptr when empty).
  const Value* ValueAt(int r, int c) const;
  const Validation* ValidationAt(int r, int c) const;
  // Sheet-pixel position of the top-left corner of a cell (96 DPI, hidden rows/cols have no size).
  long long ColPos(int c) const;
  long long RowPos(int r) const;
  void ChartRect(const Chart& ch, long long& x, long long& y) const { x = ColPos(ch.col) + ch.dx; y = RowPos(ch.row) + ch.dy; }
  void SetChartPos(Chart& ch, long long x, long long y) const;  // re-anchors to the cell under (x, y)
};

struct Workbook {
  std::vector<Sheet> sheets;
  std::vector<CellStyle> styles{CellStyle()};
  int active = 0;
  std::wstring defFont = L"Calibri";
  bool spillChanged = false;  // set during Recalc when a spilled range changes
  int StyleIndex(const CellStyle& s);
  int FindSheet(const std::wstring& name) const;
  void Recalc();
  // Sets a cell from user input (parses numbers, dates, booleans, formulas).
  void SetInput(int sheet, int r, int c, const std::wstring& input);
  // Evaluates a formula (without '=') on a sheet using the cached cell values (no recalculation).
  Value Eval(int sheet, const std::wstring& formula);
  // Values of a reference such as "Sheet1!$B$2:$B$9" or "B2:B9" (row-major). false when invalid.
  bool RefValues(int sheet, const std::wstring& ref, std::vector<Value>& out, int* rows = nullptr, int* cols = nullptr);
  // Conditional formatting for one cell; call PrepareCf(sheet) once before a batch of EvalCf calls.
  void PrepareCf(int sheet);
  bool EvalCf(int sheet, int r, int c, CfResult& out);
  // Data validation check of an input; returns false and the message when rejected.
  bool CheckValidation(int sheet, int r, int c, const std::wstring& input, std::wstring* msg);
  bool ListItems(int sheet, const Validation& dv, std::vector<std::wstring>& items);
  std::wstring DisplayText(int sheet, int r, int c);  // formatted text of a cell
  // Re-applies the AutoFilter of a sheet (hides rows that fail the criteria).
  void ApplyFilter(int sheet);
  bool RowPassesFilter(int sheet, int r, int skipCol = -1);

  // conditional formatting caches (PrepareCf)
  struct CfCache { double mn = 0, mx = 0, avg = 0, thr = 0; bool ok = false; std::map<std::wstring, int> counts; };
  std::vector<CfCache> cfCache;
  int cfSheet = -1;
};

// ---- A1 helpers ----
std::wstring ColName(int c);                     // 0 -> A
std::wstring CellName(int r, int c);             // (0,0) -> A1
bool ParseCellRef(const std::wstring& s, int& r, int& c);   // "B3"
bool ParseRange(const std::wstring& s, int& r1, int& c1, int& r2, int& c2);
// "A1:B3 D5" <-> ranges (also accepts whole rows "$1:$2" and columns "A:B")
bool ParseSqref(const std::wstring& s, std::vector<RangeRef>& out);
std::wstring SqrefText(const std::vector<RangeRef>& rs);
std::wstring RangeText(const RangeRef& r, bool absolute = false);
// Converts a formula between the file form (_xlfn./_xlws./_xlpm. prefixes) and the display form.
std::wstring FormulaFromFile(const std::wstring& f);
std::wstring FormulaToFile(const std::wstring& f);
bool ParseDateText(const std::wstring& s, double& serial);  // date and/or time text -> serial
std::wstring QuoteSheetName(const std::wstring& name);      // 'My Sheet' when quoting is needed

// ---- values ----
std::wstring FormatValue(const Value& v, const std::wstring& fmt, bool* negRed = nullptr);
std::wstring ValueToEditText(const Cell& c);
bool ParseNumber(const std::wstring& s, double& out, std::wstring* fmtHint = nullptr);
double DateSerial(int y, int m, int d);
void SerialToDate(double serial, int& y, int& m, int& d);

// ---- formula rewriting ----
// Moves relative references by (dr, dc) (copy / fill semantics).
std::wstring ShiftFormula(const std::wstring& f, int dr, int dc);
// Adjusts references after inserting (n > 0) or deleting (n < 0) rows/columns at index 'at'.
std::wstring AdjustFormula(const std::wstring& f, bool rows, int at, int n);

}  // namespace qcsd
