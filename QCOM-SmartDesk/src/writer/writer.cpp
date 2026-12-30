// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// QCOM-SmartDesk Writer: word processor built on the system RichEdit control.
//
// Editing happens in a RichEdit control (Draft / Web layout); the paginated Print Layout view,
// printing and PDF export render pages with EM_FORMATRANGE plus headers/footers, footnotes and
// columns from the document settings. Inline objects that RichEdit cannot store natively are
// friendly-name hyperlinks ("qcsd:fn:N" footnote references, "qcsd:cm:N" commented text, "qcsd:PAGE"
// fields); tracked changes use RichEdit's revised/deleted character states (docmodel.h).
#include "docmodel.h"
#include "wdialogs.h"
#include "spell.h"
#include "../common/app.h"
#include "../common/gfx.h"
#include "../common/frame.h"
#include "../common/theme.h"
#include "../common/services.h"
#include <richedit.h>
#include <richole.h>
#include <tom.h>
#include <commctrl.h>
#include <shellapi.h>
#include <commdlg.h>
#include <algorithm>
#include <memory>
#include <map>

namespace qcsd {

enum {
  W_BOLD = 1000, W_ITALIC, W_UNDER, W_STRIKE, W_SUPER, W_SUB, W_COLOR, W_HILITE, W_ALEFT, W_ACENTER, W_ARIGHT, W_AJUST,
  W_BULLET, W_NUMBER, W_INDENT, W_OUTDENT, W_FONT, W_SIZE, W_STYLE, W_FONTDLG, W_CLEARFMT, W_GROW, W_SHRINK,
  W_LS10, W_LS115, W_LS15, W_LS20, W_SPACEAFTER,
  W_INS_IMAGE = 1050, W_INS_TABLE, W_INS_PAGEBREAK, W_INS_DATE, W_INS_SYMBOL, W_PASTE_TEXT,
  W_PAPER_A4 = 1070, W_PAPER_LETTER, W_PAPER_A5, W_PAPER_B5, W_PORTRAIT, W_LANDSCAPE, W_MARGIN_NORMAL, W_MARGIN_NARROW, W_MARGIN_WIDE,
  W_WORDCOUNT = 1090, W_WRAPWIN,
  // headers/footers, references
  W_HEADER = 1100, W_FOOTER, W_PAGENUM_BC, W_PAGENUM_BR, W_PAGENUM_TR, W_PAGENUM_XY, W_PAGENUM_NONE, W_INS_PAGEFIELD,
  W_INS_TOC = 1110, W_UPDATE_TOC, W_REMOVE_TOC, W_INS_FOOTNOTE, W_EDIT_FOOTNOTE, W_NEXT_FOOTNOTE,
  // review
  W_INS_COMMENT = 1120, W_DEL_COMMENT, W_EDIT_COMMENT, W_PREV_COMMENT, W_NEXT_COMMENT, W_COMMENTS_PANE, W_DEL_ALL_COMMENTS,
  W_TRACK = 1130, W_ACCEPT, W_REJECT, W_ACCEPT_ALL, W_REJECT_ALL, W_PREV_CHANGE, W_NEXT_CHANGE,
  W_SPELL = 1140, W_SPELL_NEXT, W_SPELL_ADD, W_SPELL_IGNORE,
  W_SUGGEST = 1150,  // .. 1159 spelling suggestions in the context menu
  // layout / view / formatting
  W_VIEW_PRINT = 1170, W_VIEW_DRAFT, W_COLS1, W_COLS2, W_COLS3, W_COLSDLG, W_PARADLG, W_PAINTER,
  W_SB0 = 1180, W_SB6, W_SB12, W_SA0, W_SA6, W_SA12,
};

namespace {

const wchar_t* kWriterClass = L"QCSDWriterWnd";
const wchar_t* kPageViewClass = L"QCSDWriterPageView";
const wchar_t* kPaneClass = L"QCSDWriterCommentPane";
const DWORD kDeletedEffect = 0x00200000;  // RichEdit's (undocumented) \deleted character state

void StreamIn(HWND re, const std::string& data, UINT fmt) { ReStreamIn(re, data, fmt); }
std::string StreamOut(HWND re, UINT fmt) { return ReStreamOut(re, fmt); }
std::wstring GetReText(HWND re, bool raw = false) { return ReText(re, raw); }

const IID kIID_ITextDocument = {0x8CC497C0, 0xA1DF, 0x11CE, {0x80, 0x98, 0x00, 0xAA, 0x00, 0x47, 0xBE, 0x5D}};

// Saves selection, scroll position and event mask; suppresses redraw and notifications while
// the selection is moved around for inspection.
struct SelGuard {
  HWND re;
  CHARRANGE sel;
  POINT scroll;
  DWORD mask;
  explicit SelGuard(HWND r) : re(r) {
    SendMessageW(re, EM_EXGETSEL, 0, (LPARAM)&sel);
    SendMessageW(re, EM_GETSCROLLPOS, 0, (LPARAM)&scroll);
    mask = (DWORD)SendMessageW(re, EM_SETEVENTMASK, 0, 0);
    SendMessageW(re, WM_SETREDRAW, FALSE, 0);
  }
  ~SelGuard() {
    SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&sel);
    SendMessageW(re, EM_SETSCROLLPOS, 0, (LPARAM)&scroll);
    SendMessageW(re, WM_SETREDRAW, TRUE, 0);
    SendMessageW(re, EM_SETEVENTMASK, 0, mask);
    InvalidateRect(re, nullptr, FALSE);
  }
};

CHARFORMAT2W CfAt(HWND re, LONG a, LONG b) {
  CHARRANGE r = {a, b};
  SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&r);
  CHARFORMAT2W cf = {};
  cf.cbSize = sizeof(cf);
  SendMessageW(re, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
  return cf;
}
PARAFORMAT2 PfAt(HWND re, LONG cp) {
  CHARRANGE r = {cp, cp};
  SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&r);
  PARAFORMAT2 pf = {};
  pf.cbSize = sizeof(pf);
  SendMessageW(re, EM_GETPARAFORMAT, 0, (LPARAM)&pf);
  return pf;
}
LONG TextLen(HWND re) {
  GETTEXTLENGTHEX gl = {GTL_DEFAULT | GTL_NUMCHARS, 1200};
  return (LONG)SendMessageW(re, EM_GETTEXTLENGTHEX, (WPARAM)&gl, 0);
}
std::wstring NowIso() {
  SYSTEMTIME st;
  GetSystemTime(&st);
  return Fmt(L"%04d-%02d-%02dT%02d:%02d:%02dZ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}
// Link occurrences ("HYPERLINK \"<prefix>...\"") in the raw text: (instruction start cp, target).
std::vector<std::pair<LONG, std::wstring>> FindLinks(const std::wstring& raw, const wchar_t* prefix) {
  std::vector<std::pair<LONG, std::wstring>> out;
  std::wstring key = std::wstring(L"HYPERLINK \"") + prefix;
  size_t i = 0;
  while ((i = raw.find(key, i)) != std::wstring::npos) {
    size_t q = raw.find(L'"', i + 11);
    if (q == std::wstring::npos) break;
    out.push_back({(LONG)i, raw.substr(i + 11, q - i - 11)});
    i = q + 1;
  }
  return out;
}

struct WriterWnd;

// Paginates the RichEdit content: each page holds one or more segments (cp ranges) per column,
// plus the footnotes referenced from it; headers/footers come from the document settings.
struct RePages : PageSource {
  WriterWnd* w;
  std::vector<LONG> starts;  // first cp of each page
  struct Seg { LONG cp, end; int top, page, col; };
  std::vector<Seg> segs;
  std::vector<std::vector<int>> notes;  // footnote ids per page
  std::vector<int> noteH;               // twips reserved for the notes area per page
  std::vector<int> noteOrder;           // footnote ids in body order (display number = index + 1)
  int pages = 1;
  HDC dc = nullptr;
  std::map<std::string, int> noteHCache;
  explicit RePages(WriterWnd* ww) : w(ww) {}
  void BeginJob(HDC h) override;
  void EndJob() override;
  int PageCount() override { return std::max(1, pages); }
  SIZE PageSizeTw() override;
  void RenderPage(HDC hdc, int page, const RECT& rc) override;
  void Paginate(HDC h);
  int PageOfCp(LONG cp) const {
    int p = 0;
    for (size_t i = 0; i < starts.size(); i++) if (starts[i] <= cp) p = (int)i;
    return p;
  }
  int ColX(int col) const;
  int ColW() const;
  std::string NotesRtf(const std::vector<int>& ids);
  int NotesHeight(HDC h, const std::vector<int>& ids);
  void RenderAux(HDC hdc, const std::string& rtf, const RECT& rcTw, const RECT& page, bool measureOnly, int* usedH);
};

struct WriterWnd {
  HWND hwnd = nullptr, re = nullptr, status = nullptr;
  Frame frame;
  Ribbon& rb = frame.rb;
  HWND fontCombo = nullptr, sizeCombo = nullptr, styleCombo = nullptr;
  std::wstring path;
  Doc settings;  // page setup + metadata
  int zoom = 100;
  bool wrapWindow = false;
  bool headless = false;
  FINDREPLACEW fr = {};
  wchar_t findBuf[256] = {0}, replBuf[256] = {0};
  HWND findDlg = nullptr;
  COLORREF fontColor = RGB(192, 0, 0), hiliteColor = RGB(255, 255, 0);
  bool updatingUi = false;
  // rendering helper: hidden RichEdit for headers, footers and footnotes
  HWND aux = nullptr;
  // Print Layout view
  HWND pv = nullptr;
  bool printView = false;
  int pvY = 0;                       // scroll offset (px)
  std::unique_ptr<RePages> pvPages;
  std::vector<HBITMAP> pvCache;
  int pvZoomCached = 0;
  unsigned docVer = 1, pvVer = 0;
  // comments pane
  HWND pane = nullptr;
  bool paneOn = false;
  int paneY = 0, paneSel = -1;
  struct PaneItem { int id; RECT rc; };
  std::vector<PaneItem> paneItems;
  // review
  bool tracking = false;
  int myRev = 0;                     // index in settings.revs for this editing session
  std::wstring user = UserName();
  bool inEdit = false;               // re-entrancy guard for tracked edits
  Speller speller;
  bool spellOn = true;
  // format painter
  bool painterOn = false;
  CHARFORMAT2W painterCf = {};
  PARAFORMAT2 painterPf = {};
  WNDPROC reProc = nullptr;
  ENLINK pendingLink = {};

  std::wstring Title() {
    std::wstring n = path.empty() ? tr(L"Document1", L"文档1") : FileName(path);
    bool mod = re && SendMessageW(re, EM_GETMODIFY, 0, 0);
    return (mod ? L"* " : L"") + n + L" - QCOM-SmartDesk Writer";
  }
  void UpdateTitle() { if (hwnd) SetWindowTextW(hwnd, Title().c_str()); }

  int TextWidthTw() { return settings.pageW - settings.marL - settings.marR; }

  void ApplyLayout() {
    if (!re) return;
    static HDC refDc = CreateICW(L"DISPLAY", nullptr, nullptr, nullptr);
    SendMessageW(re, EM_SETTARGETDEVICE, wrapWindow ? 0 : (WPARAM)refDc, wrapWindow ? 0 : TextWidthTw());
    SendMessageW(re, EM_SETZOOM, zoom, 100);
    Resize();
  }

  void Resize() {
    if (!hwnd) return;
    RECT rc;
    GetClientRect(hwnd, &rc);
    int tbh = frame.Layout(rc.right);
    SendMessageW(status, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(status, &sr);
    int sh = sr.bottom - sr.top;
    int top = tbh, h = rc.bottom - tbh - sh;
    int dpi = Dpi(hwnd);
    int paneW = paneOn ? std::min<int>(Sc(hwnd, 300), rc.right / 2) : 0;
    if (pane) {
      ShowWindow(pane, paneOn ? SW_SHOWNA : SW_HIDE);
      if (paneOn) SetWindowPos(pane, nullptr, rc.right - paneW, top, paneW, h, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    int avail = rc.right - paneW;
    if (pv) {
      ShowWindow(pv, printView ? SW_SHOWNA : SW_HIDE);
      if (printView) { SetWindowPos(pv, nullptr, 0, top, avail, h, SWP_NOZORDER | SWP_NOACTIVATE); PvClamp(); }
    }
    ShowWindow(re, printView ? SW_HIDE : SW_SHOWNA);
    int pagePx = MulDiv(MulDiv(settings.pageW, dpi, 1440), zoom, 100) + GetSystemMetrics(SM_CXVSCROLL);
    int w = wrapWindow ? avail : std::min<int>(avail, pagePx);
    int x = (avail - w) / 2;
    SetWindowPos(re, nullptr, x, top, w, h, SWP_NOZORDER);
    RECT ir;
    GetClientRect(re, &ir);
    int ml = wrapWindow ? Sc(hwnd, 16) : MulDiv(MulDiv(settings.marL, dpi, 1440), zoom, 100);
    int mt = Sc(hwnd, 18);
    ir.left += std::min<int>(ml, std::max<int>(0, (ir.right - ir.left) / 4));
    ir.top += mt;
    ir.right -= wrapWindow ? Sc(hwnd, 16) : std::min<int>(MulDiv(MulDiv(settings.marR, dpi, 1440), zoom, 100), std::max<int>(0, (ir.right - ir.left) / 4));
    SendMessageW(re, EM_SETRECT, 0, (LPARAM)&ir);
    InvalidateRect(hwnd, nullptr, TRUE);
  }

  // ---------- formatting helpers ----------
  CHARFORMAT2W GetCf(DWORD& mask) {
    CHARFORMAT2W cf = {};
    cf.cbSize = sizeof(cf);
    SendMessageW(re, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    mask = cf.dwMask;
    return cf;
  }
  void SetCf(DWORD mask, DWORD effects, const CHARFORMAT2W* src = nullptr) {
    CHARFORMAT2W cf = src ? *src : CHARFORMAT2W{};
    cf.cbSize = sizeof(cf);
    cf.dwMask = mask;
    if (!src) cf.dwEffects = effects;
    SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    SetFocus(re);
  }
  void ToggleEffect(DWORD maskBit, DWORD effBit) {
    DWORD m;
    CHARFORMAT2W cf = GetCf(m);
    bool on = (m & maskBit) && (cf.dwEffects & effBit);
    SetCf(maskBit, on ? 0 : effBit);
  }
  void SetAlign(WORD a) {
    PARAFORMAT2 pf = {};
    pf.cbSize = sizeof(pf);
    pf.dwMask = PFM_ALIGNMENT;
    pf.wAlignment = a;
    SendMessageW(re, EM_SETPARAFORMAT, 0, (LPARAM)&pf);
    SetFocus(re);
  }
  void SetList(WORD numbering) {
    PARAFORMAT2 cur = {};
    cur.cbSize = sizeof(cur);
    SendMessageW(re, EM_GETPARAFORMAT, 0, (LPARAM)&cur);
    PARAFORMAT2 pf = {};
    pf.cbSize = sizeof(pf);
    pf.dwMask = PFM_NUMBERING | PFM_NUMBERINGSTYLE | PFM_NUMBERINGTAB | PFM_NUMBERINGSTART | PFM_OFFSET | PFM_STARTINDENT;
    bool off = cur.wNumbering == numbering;
    pf.wNumbering = off ? 0 : numbering;
    pf.wNumberingStyle = PFNS_PERIOD;
    pf.wNumberingStart = 1;
    pf.wNumberingTab = off ? 0 : 360;
    pf.dxStartIndent = off ? 0 : 360;
    pf.dxOffset = off ? 0 : 360;
    SendMessageW(re, EM_SETPARAFORMAT, 0, (LPARAM)&pf);
    SetFocus(re);
  }
  void Indent(int delta) {
    PARAFORMAT2 pf = {};
    pf.cbSize = sizeof(pf);
    SendMessageW(re, EM_GETPARAFORMAT, 0, (LPARAM)&pf);
    LONG cur = pf.dxStartIndent;
    pf = PARAFORMAT2{};
    pf.cbSize = sizeof(pf);
    pf.dwMask = PFM_STARTINDENT;
    pf.dxStartIndent = std::max<LONG>(0, cur + delta);
    SendMessageW(re, EM_SETPARAFORMAT, 0, (LPARAM)&pf);
    SetFocus(re);
  }
  void LineSpacing(int rule240) {
    PARAFORMAT2 pf = {};
    pf.cbSize = sizeof(pf);
    pf.dwMask = PFM_LINESPACING;
    pf.bLineSpacingRule = 5;  // dyLineSpacing / 20 = lines
    pf.dyLineSpacing = rule240 * 20 / 240;
    if (rule240 == 240) { pf.bLineSpacingRule = 0; pf.dyLineSpacing = 0; }
    SendMessageW(re, EM_SETPARAFORMAT, 0, (LPARAM)&pf);
    SetFocus(re);
  }
  void ApplyStyle(int idx) {
    // 0 Normal, 1 Title, 2..4 Heading 1..3: applied to whole paragraphs of the selection.
    CHARRANGE sel;
    SendMessageW(re, EM_EXGETSEL, 0, (LPARAM)&sel);
    LONG l1 = (LONG)SendMessageW(re, EM_EXLINEFROMCHAR, 0, sel.cpMin), l2 = (LONG)SendMessageW(re, EM_EXLINEFROMCHAR, 0, sel.cpMax);
    std::wstring txt = GetReText(re);
    LONG a = sel.cpMin, b = sel.cpMax;
    while (a > 0 && txt[a - 1] != L'\r') a--;
    while (b < (LONG)txt.size() && txt[b] != L'\r') b++;
    (void)l1; (void)l2;
    CHARRANGE pr = {a, b};
    SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&pr);
    int level = idx == 1 ? 10 : idx >= 2 ? idx - 1 : 0;
    CHARFORMAT2W cf = {};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_BOLD | CFM_SIZE | CFM_COLOR;
    cf.dwEffects = level ? CFE_BOLD : 0;
    if (level == 10) cf.dwEffects = 0;
    cf.yHeight = (level ? HeadingHalfPt(level) : settings.defHalfPt) * 10;
    cf.crTextColor = level == 10 ? RGB(0, 0, 0) : level ? RGB(31, 56, 100) : RGB(0, 0, 0);
    SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    PARAFORMAT2 pf = {};
    pf.cbSize = sizeof(pf);
    pf.dwMask = PFM_SPACEBEFORE | PFM_SPACEAFTER | PFM_KEEPNEXT;
    pf.dySpaceBefore = level ? 240 : 0;
    pf.dySpaceAfter = level ? 120 + HeadingCode(level) : 0;
    pf.wEffects = level ? PFE_KEEPNEXT : 0;
    SendMessageW(re, EM_SETPARAFORMAT, 0, (LPARAM)&pf);
    SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&sel);
    SetFocus(re);
  }

  void UpdateUi() {
    if (!re || updatingUi) return;
    updatingUi = true;
    DWORD m;
    CHARFORMAT2W cf = GetCf(m);
    rb.SetChecked(W_BOLD, (m & CFM_BOLD) && (cf.dwEffects & CFE_BOLD));
    rb.SetChecked(W_ITALIC, (m & CFM_ITALIC) && (cf.dwEffects & CFE_ITALIC));
    rb.SetChecked(W_UNDER, (m & CFM_UNDERLINE) && (cf.dwEffects & CFE_UNDERLINE));
    rb.SetChecked(W_STRIKE, (m & CFM_STRIKEOUT) && (cf.dwEffects & CFE_STRIKEOUT));
    rb.SetChecked(W_SUPER, (m & CFM_SUPERSCRIPT) && (cf.dwEffects & CFE_SUPERSCRIPT));
    rb.SetChecked(W_SUB, (m & CFM_SUBSCRIPT) && (cf.dwEffects & CFE_SUBSCRIPT));
    if (GetFocus() != fontCombo && GetFocus() != GetWindow(fontCombo, GW_CHILD))
      SetWindowTextW(fontCombo, (m & CFM_FACE) ? cf.szFaceName : L"");
    if (GetFocus() != sizeCombo && GetFocus() != GetWindow(sizeCombo, GW_CHILD)) {
      if (m & CFM_SIZE) {
        double pt = cf.yHeight / 20.0;
        SetWindowTextW(sizeCombo, (pt == (int)pt) ? Fmt(L"%d", (int)pt).c_str() : Fmt(L"%.1f", pt).c_str());
      } else SetWindowTextW(sizeCombo, L"");
    }
    PARAFORMAT2 pf = {};
    pf.cbSize = sizeof(pf);
    SendMessageW(re, EM_GETPARAFORMAT, 0, (LPARAM)&pf);
    rb.SetChecked(W_ALEFT, pf.wAlignment == PFA_LEFT);
    rb.SetChecked(W_ACENTER, pf.wAlignment == PFA_CENTER);
    rb.SetChecked(W_ARIGHT, pf.wAlignment == PFA_RIGHT);
    rb.SetChecked(W_AJUST, pf.wAlignment == PFA_JUSTIFY);
    rb.SetChecked(W_BULLET, pf.wNumbering == PFN_BULLET);
    rb.SetChecked(W_NUMBER, pf.wNumbering == PFN_ARABIC);
    int h = (pf.wEffects & PFE_KEEPNEXT) ? HeadingFromCode(pf.dySpaceAfter % 20) : 0;
    int style = h == 10 ? 1 : (h >= 1 && h <= 3) ? h + 1 : 0;
    SendMessageW(styleCombo, CB_SETCURSEL, style, 0);
    UpdatePageChecks();
    updatingUi = false;
  }

  void UpdateStatus() {
    std::wstring t = StripLinkInstructions(GetReText(re));
    int words = 0, chars = 0;
    bool inWord = false;
    for (wchar_t c : t) {
      bool cjk = (c >= 0x3400 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF);
      if (c != L'\r' && c != L'\n' && c != L' ' && c != L'\t') chars++;
      if (cjk) { words++; inWord = false; }
      else if (iswalnum(c) || c == L'\'' || c == L'-') { if (!inWord) { words++; inWord = true; } }
      else inWord = false;
    }
    RePages pg(this);
    HDC dc = GetDC(nullptr);
    pg.Paginate(dc);
    ReleaseDC(nullptr, dc);
    CHARRANGE sel;
    SendMessageW(re, EM_EXGETSEL, 0, (LPARAM)&sel);
    int curPage = 1;
    for (size_t i = 0; i < pg.starts.size(); i++) if (pg.starts[i] <= sel.cpMin) curPage = (int)i + 1;
    std::wstring s0 = Fmt(tr(L"Page %d of %d", L"第 %d 页，共 %d 页"), curPage, pg.PageCount());
    std::wstring s1 = Fmt(tr(L"%d words", L"%d 字"), words);
    std::wstring s2 = Fmt(tr(L"%d characters", L"%d 个字符"), chars);
    std::wstring s3 = Fmt(L"%d%%", zoom);
    if (tracking) s2 += tr(L"   Track Changes: On", L"   修订：开");
    SendMessageW(status, SB_SETTEXTW, 0, (LPARAM)s0.c_str());
    SendMessageW(status, SB_SETTEXTW, 1, (LPARAM)s1.c_str());
    SendMessageW(status, SB_SETTEXTW, 2, (LPARAM)s2.c_str());
    SendMessageW(status, SB_SETTEXTW, 3, (LPARAM)s3.c_str());
  }

  // ---------- file I/O ----------
  bool LoadFile(const std::wstring& p) {
    bytes data;
    if (!ReadFileBytes(p, data)) { ReportError(hwnd, headless, tr(L"Cannot read the file.", L"无法读取文件。")); return false; }
    std::wstring err;
    settings = Doc();
    bool isZip = data.size() > 4 && data[0] == 'P' && data[1] == 'K';
    bool isRtf = data.size() > 5 && memcmp(data.data(), "{\\rtf", 5) == 0;
    bool isOle = data.size() > 8 && data[0] == 0xD0 && data[1] == 0xCF && data[2] == 0x11 && data[3] == 0xE0;
    if (isZip || isOle) {
      Doc d;
      if (isOle ? !ReadDoc(data, d, &err) : !ReadDocx(data, d, &err)) { ReportError(hwnd, headless, err); return false; }  // .doc / .wps: docbin.cpp
      settings = d;
      settings.blocks.clear();
      std::string rtf = DocToRtf(d);
      StreamIn(re, rtf, SF_RTF);
    } else if (isRtf) {
      std::string rtf(data.begin(), data.end());
      Doc d;
      RtfToDoc(rtf, d);
      settings = d;
      settings.blocks.clear();
      StreamIn(re, rtf, SF_RTF);
    } else {
      std::wstring w = DecodeText(data);
      std::string u((const char*)w.data(), w.size() * 2);
      StreamIn(re, u, SF_TEXT | SF_UNICODE);
      CHARRANGE all = {0, -1};
      SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&all);
      CHARFORMAT2W cf = {};
      cf.cbSize = sizeof(cf);
      cf.dwMask = CFM_FACE | CFM_SIZE;
      wcscpy_s(cf.szFaceName, settings.defFont.c_str());
      cf.yHeight = settings.defHalfPt * 10;
      SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    }
    CHARRANGE z = {0, 0};
    SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&z);
    SendMessageW(re, EM_SETMODIFY, FALSE, 0);
    SendMessageW(re, EM_EMPTYUNDOBUFFER, 0, 0);
    path = p;
    tracking = settings.trackChanges;
    myRev = 0;
    docVer++;
    rb.SetChecked(W_TRACK, tracking);
    if (!settings.comments.empty() && !headless && !paneOn) { paneOn = true; rb.SetChecked(W_COMMENTS_PANE, true); }
    PaneRefresh();
    ApplyLayout();
    UpdateTitle();
    if (!headless) AddRecent(p);
    return true;
  }

  Doc CurrentDoc() {
    std::string rtf = StreamOut(re, SF_RTF);
    Doc d;
    RtfToDoc(rtf, d);
    d.CopyDecorations(settings);
    d.trackChanges = tracking;
    RenumberFootnotes(d);
    if (d.author.empty()) d.author = UserName();
    // RichEdit writes the default font into every run; keep the docx default sensible.
    d.defHalfPt = 22;
    return d;
  }

  bool SaveTo(const std::wstring& p) {
    std::wstring ext = FileExt(p);
    bool ok = false;
    if (ext == L"pdf") return ExportPdfTo(p);
    if (ext == L"rtf") ok = WriteFileBytes(p, RtfForExport(StreamOut(re, SF_RTF), settings));
    else if (ext == L"txt" || ext == L"md" || ext == L"log" || ext == L"csv") {
      std::wstring t = StripLinkInstructions(GetReText(re));
      std::wstring o;
      for (wchar_t c : t) { if (c == L'\r') o += L"\r\n"; else if (c == L'\v') o += L"\r\n"; else o += c; }
      std::string u = "\xEF\xBB\xBF" + U8(o);
      ok = WriteFileBytes(p, u);
    } else {
      bytes b = WriteDocx(CurrentDoc());
      ok = WriteFileBytes(p, b);
    }
    if (!ok) { ReportError(hwnd, headless, tr(L"Could not save the file.", L"无法保存文件。")); return false; }
    if (ext != L"txt" && ext != L"pdf") {
      path = p;
      SendMessageW(re, EM_SETMODIFY, FALSE, 0);
      UpdateTitle();
    }
    if (!headless) AddRecent(p);
    return true;
  }

  bool Save(bool as) {
    std::wstring p = path;
    if (as || p.empty() || (FileExt(p) != L"docx" && FileExt(p) != L"rtf")) {
      int idx = DefaultSaveFilterIndex(DocKind::Writer);  // File > Options default format
      const wchar_t* defExt = std::vector<const wchar_t*>{L"docx", L"rtf", L"txt", L"pdf"}[(idx - 1) & 3];
      std::wstring init = path.empty() ? std::wstring(tr(L"Document1", L"文档1")) : ReplaceExt(FileName(path), defExt);
      p = SaveFileDlg(hwnd, tr(L"Word Document (*.docx)|*.docx|Rich Text Format (*.rtf)|*.rtf|Plain Text (*.txt)|*.txt|PDF (*.pdf)|*.pdf|",
                               L"Word 文档 (*.docx)|*.docx|RTF 格式 (*.rtf)|*.rtf|纯文本 (*.txt)|*.txt|PDF (*.pdf)|*.pdf|"),
                      defExt, init, &idx);
      if (p.empty()) return false;
    }
    return SaveTo(p);
  }

  bool ExportPdfTo(const std::wstring& p) {
    RePages pg(this);
    std::wstring err;
    if (!ExportPdf(pg, p, path.empty() ? L"Document" : FileName(path), &err)) { ReportError(hwnd, headless, err); return false; }
    return true;
  }

  bool ConfirmClose() {
    if (!SendMessageW(re, EM_GETMODIFY, 0, 0)) return true;
    int r = AskSave(hwnd, path.empty() ? tr(L"Document1", L"文档1") : FileName(path));
    if (r == IDCANCEL) return false;
    if (r == IDYES) return Save(false);
    return true;
  }

  // ---------- insert ----------
  void InsertImageFile() {
    std::wstring p = OpenFileDlg(hwnd, tr(L"Images|*.png;*.jpg;*.jpeg;*.gif;*.bmp;*.tif;*.tiff|", L"图片|*.png;*.jpg;*.jpeg;*.gif;*.bmp;*.tif;*.tiff|"));
    if (p.empty()) return;
    bytes data;
    if (!ReadFileBytes(p, data)) return;
    InsertImageBytes(data);
  }
  void InsertImageBytes(bytes data) {
    std::string ext = SniffImageExt(data);
    auto bmp = LoadImageBytes(data);
    if (!bmp) { ErrorBox(hwnd, tr(L"Unsupported image.", L"不支持的图片格式。")); return; }
    if (ext != "png" && ext != "jpeg") {
      bytes png;
      EncodeImage(bmp.get(), L"image/png", png);
      data.swap(png);
      ext = "png";
    }
    int w = bmp->GetWidth() * 15, h = bmp->GetHeight() * 15;
    int maxW = TextWidthTw();
    if (w > maxW) { h = (int)((long long)h * maxW / w); w = maxW; }
    Doc d;
    d.defFont = settings.defFont;
    Block b;
    Run r;
    r.image = data;
    r.imageExt = ext;
    r.imgW = w;
    r.imgH = h;
    b.para.runs.push_back(r);
    d.blocks.push_back(b);
    std::string rtf = DocToRtf(d);
    // strip the trailing \par so the picture is inserted inline
    size_t k = rtf.rfind("\\par");
    if (k != std::string::npos) rtf.erase(k, 4);
    StreamIn(re, rtf, SF_RTF | SFF_SELECTION);
  }
  void InsertTable() {
    bool ok;
    std::wstring s = InputBox(hwnd, tr(L"Insert Table", L"插入表格"), tr(L"Rows x Columns (e.g. 3x4):", L"行 x 列（例如 3x4）："), L"3x3", &ok);
    if (!ok) return;
    int rows = 0, cols = 0;
    if (swscanf_s(s.c_str(), L"%d%*[xX*, ]%d", &rows, &cols) != 2 || rows < 1 || cols < 1 || rows > 200 || cols > 30) {
      ErrorBox(hwnd, tr(L"Please enter rows and columns like 3x4.", L"请按 3x4 的格式输入行数和列数。"));
      return;
    }
    Doc d;
    d.defFont = settings.defFont;
    d.pageW = settings.pageW; d.marL = settings.marL; d.marR = settings.marR;
    Block t;
    t.table = true;
    for (int r = 0; r < rows; r++) {
      TRow row;
      for (int c = 0; c < cols; c++) {
        TCell cell;
        cell.width = TextWidthTw() / cols;
        Para p;
        Run run;
        run.text = L"";
        run.p.halfPt = settings.defHalfPt;
        p.runs.push_back(run);
        cell.paras.push_back(p);
        row.cells.push_back(cell);
      }
      t.rows.push_back(row);
    }
    d.blocks.push_back(t);
    Block after;
    d.blocks.push_back(after);
    StreamIn(re, DocToRtf(d), SF_RTF | SFF_SELECTION);
  }
  void InsertPageBreak() {
    std::string rtf = "{\\rtf1\\ansi \\page }";
    StreamIn(re, rtf, SF_RTF | SFF_SELECTION);
  }
  void InsertDate() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t d[128], t[64];
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_LONGDATE, &st, nullptr, d, 128, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr, t, 64);
    std::wstring s = std::wstring(d) + L" " + t;
    TrackedReplaceSel(s);
  }

  void Modified() {
    docVer++;
    SendMessageW(re, EM_SETMODIFY, TRUE, 0);
    UpdateTitle();
    SetTimer(hwnd, 1, 700, nullptr);
    if (printView && pv) InvalidateRect(pv, nullptr, FALSE);
  }
  CHARRANGE Sel() {
    CHARRANGE s;
    SendMessageW(re, EM_EXGETSEL, 0, (LPARAM)&s);
    return s;
  }
  void SetSel(LONG a, LONG b) {
    CHARRANGE s = {a, b};
    SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&s);
  }

  // ======================= tracked changes =======================
  int MyRev() {
    if (myRev > 0 && myRev < (int)settings.revs.size()) return myRev;
    if (settings.revs.empty()) settings.revs.push_back(RevInfo());
    if (settings.revs.size() >= 250) return myRev = (int)settings.revs.size() - 1;
    settings.revs.push_back({user, NowIso()});
    return myRev = (int)settings.revs.size() - 1;
  }
  ITextDocument* Tom() {
    IRichEditOle* ole = nullptr;
    SendMessageW(re, EM_GETOLEINTERFACE, 0, (LPARAM)&ole);
    ITextDocument* doc = nullptr;
    if (ole) { ole->QueryInterface(kIID_ITextDocument, (void**)&doc); ole->Release(); }
    return doc;
  }
  struct RevSpan { LONG a, b; int kind, idx; };  // kind 1 insertion, 2 deletion
  std::vector<RevSpan> Revisions(LONG from = 0, LONG to = -1) {
    std::vector<RevSpan> out;
    LONG len = TextLen(re);
    if (to < 0 || to > len) to = len;
    ITextDocument* doc = Tom();
    ITextRange* r = nullptr;
    if (doc) doc->Range(from, from, &r);
    SelGuard g(re);
    LONG pos = from;
    while (pos < to) {
      LONG end = pos + 1;
      if (r) {
        r->SetRange(pos, pos);
        long dl = 0, e = 0;
        r->MoveEnd(tomCharFormat, 1, &dl);
        r->GetEnd(&e);
        if (e > pos) end = e;
      }
      if (end > to) end = to;
      CHARFORMAT2W cf = CfAt(re, pos, pos + 1);
      int kind = (cf.dwEffects & kDeletedEffect) ? 2 : (cf.dwEffects & CFE_REVISED) ? 1 : 0;
      if (kind) {
        if (!out.empty() && out.back().b == pos && out.back().kind == kind && out.back().idx == cf.bAnimation) out.back().b = end;
        else out.push_back({pos, end, kind, (int)cf.bAnimation});
      }
      pos = end;
    }
    if (r) r->Release();
    if (doc) doc->Release();
    return out;
  }
  void MarkInserted(LONG a, LONG b) {
    if (b <= a) return;
    CHARRANGE old = Sel();
    SetSel(a, b);
    CHARFORMAT2W cf = {};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_REVISED | CFM_ANIMATION;
    cf.dwEffects = CFE_REVISED;
    cf.bAnimation = (BYTE)MyRev();
    SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&old);
  }
  // Applies a revision state (0 none, 2 deleted) to [a,b) through RichEdit's own RTF.
  void SetRevState(LONG a, LONG b, int rev) {
    if (b <= a) return;
    SetSel(a, b);
    std::string rtf = StreamOut(re, SF_RTF | SFF_SELECTION);
    StreamIn(re, RtfSetRevision(rtf, rev, rev ? MyRev() : 0), SF_RTF | SFF_SELECTION);
  }
  // Tracked deletion: the user's own insertions vanish, other text is marked deleted.
  // Returns the end of the range after the operation (text before it is unchanged).
  LONG DeleteTracked(LONG a, LONG b) {
    inEdit = true;
    auto spans = Revisions(a, b);
    for (size_t i = spans.size(); i-- > 0;)
      if (spans[i].kind == 1 && spans[i].idx == MyRev()) {
        SetSel(spans[i].a, spans[i].b);
        SendMessageW(re, EM_REPLACESEL, TRUE, (LPARAM)L"");
        b -= spans[i].b - spans[i].a;
      }
    spans = Revisions(a, b);
    LONG cur = b;
    for (size_t i = spans.size() + 1; i-- > 0;) {  // gaps between existing deletions, back to front
      LONG gb = i < spans.size() ? spans[i].a : b;
      LONG ga = i > 0 ? spans[i - 1].b : a;
      if (i < spans.size() && spans[i].kind == 1) gb = spans[i].b;  // other authors' insertions get deleted too
      if (i > 0 && spans[i - 1].kind == 1) ga = spans[i - 1].a;
      if (gb > ga) SetRevState(ga, gb, 2);
      (void)cur;
    }
    inEdit = false;
    return b;
  }
  void TrackedReplaceSel(const std::wstring& s) {
    if (!tracking) { SendMessageW(re, EM_REPLACESEL, TRUE, (LPARAM)s.c_str()); return; }
    CHARRANGE sel = Sel();
    LONG at = sel.cpMin;
    if (sel.cpMax > sel.cpMin) at = DeleteTracked(sel.cpMin, sel.cpMax);
    SetSel(at, at);
    inEdit = true;
    SendMessageW(re, EM_REPLACESEL, TRUE, (LPARAM)s.c_str());
    inEdit = false;
    MarkInserted(at, Sel().cpMax);
  }
  // Backspace / Delete while tracking.
  void TrackedDelete(bool back, bool word) {
    CHARRANGE sel = Sel();
    if (sel.cpMax > sel.cpMin) {
      LONG e = DeleteTracked(sel.cpMin, sel.cpMax);
      SetSel(back ? sel.cpMin : e, back ? sel.cpMin : e);
      return;
    }
    LONG a = sel.cpMin, b = sel.cpMin;
    if (ITextDocument* doc = Tom()) {
      ITextSelection* ts = nullptr;
      doc->GetSelection(&ts);
      if (ts) {
        long dl = 0;
        if (back) ts->MoveLeft(word ? tomWord : tomCharacter, 1, tomExtend, &dl);
        else ts->MoveRight(word ? tomWord : tomCharacter, 1, tomExtend, &dl);
        long s = 0, e = 0;
        ts->GetStart(&s);
        ts->GetEnd(&e);
        a = s; b = e;
        ts->Release();
      }
      doc->Release();
    }
    if (b <= a) { SetSel(sel.cpMin, sel.cpMin); return; }
    LONG len = TextLen(re);
    if (!back && b >= len) { SetSel(a, a); return; }  // final paragraph mark
    LONG e = DeleteTracked(a, b);
    SetSel(back ? a : e, back ? a : e);
    Modified();
  }
  // Typed text: tracked insertion state, and never inherit a deletion from the neighbour.
  bool charFix = false;
  void BeforeChar() {
    CHARRANGE sel = Sel();
    if (tracking && sel.cpMax > sel.cpMin) {
      LONG e = DeleteTracked(sel.cpMin, sel.cpMax);
      SetSel(e, e);
    }
    DWORD m;
    CHARFORMAT2W cur = GetCf(m);  // insertion-point format = what the typed character gets
    charFix = (cur.dwEffects & kDeletedEffect) != 0;
    if (!tracking && !(cur.dwEffects & CFE_REVISED) && !cur.bAnimation) return;
    CHARFORMAT2W cf = {};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_REVISED | CFM_ANIMATION;
    cf.dwEffects = tracking ? CFE_REVISED : 0;
    cf.bAnimation = tracking ? (BYTE)MyRev() : 0;
    if (!tracking) { cf.dwMask |= CFM_COLOR; cf.dwEffects |= CFE_AUTOCOLOR; }
    SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
  }
  void AfterChar() {
    if (!charFix) return;
    charFix = false;
    CHARRANGE sel = Sel();
    if (sel.cpMin <= 0) return;
    inEdit = true;
    SetRevState(sel.cpMin - 1, sel.cpMin, 0);
    if (tracking) MarkInserted(sel.cpMin - 1, sel.cpMin);
    SetSel(sel.cpMin, sel.cpMin);
    inEdit = false;
  }
  void SelectSpan(LONG a, LONG b) {
    SetSel(a, b);
    SendMessageW(re, EM_SCROLLCARET, 0, 0);
    SetFocus(re);
  }
  void NextChange(bool fwd) {
    auto spans = Revisions();
    CHARRANGE sel = Sel();
    if (fwd) {
      for (auto& s : spans) if (s.a >= sel.cpMax || (s.a > sel.cpMin && sel.cpMax == sel.cpMin)) { SelectSpan(s.a, s.b); return; }
    } else {
      for (size_t i = spans.size(); i-- > 0;) if (spans[i].b <= sel.cpMin || spans[i].a < sel.cpMin) { if (spans[i].a < sel.cpMin) { SelectSpan(spans[i].a, spans[i].b); return; } }
    }
    InfoBox(hwnd, spans.empty() ? tr(L"The document contains no tracked changes.", L"文档中没有修订。") : tr(L"No more tracked changes in this direction.", L"此方向上没有更多修订。"));
  }
  void AcceptReject(bool accept, bool all) {
    auto spans = Revisions();
    CHARRANGE sel = Sel();
    std::vector<RevSpan> todo;
    for (auto& s : spans) {
      bool hit = all || (sel.cpMax > sel.cpMin ? (s.a < sel.cpMax && s.b > sel.cpMin) : (s.a <= sel.cpMin && s.b >= sel.cpMin));
      if (hit) todo.push_back(s);
    }
    if (todo.empty()) { NextChange(true); return; }
    inEdit = true;
    for (size_t i = todo.size(); i-- > 0;) {
      const RevSpan& s = todo[i];
      bool remove = (s.kind == 1) != accept;  // reject insertion / accept deletion
      if (remove) {
        SetSel(s.a, s.b);
        SendMessageW(re, EM_REPLACESEL, TRUE, (LPARAM)L"");
      } else if (s.kind == 1) {
        SetSel(s.a, s.b);
        CHARFORMAT2W cf = {};
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_REVISED | CFM_ANIMATION | CFM_COLOR;
        cf.dwEffects = CFE_AUTOCOLOR;
        SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
      } else SetRevState(s.a, s.b, 0);
    }
    inEdit = false;
    LONG at = todo.front().a;
    SetSel(at, at);
    Modified();
    if (!all) {
      auto rest = Revisions(at);
      if (!rest.empty()) SelectSpan(rest.front().a, rest.front().b);
    }
  }
  void ToggleTracking() {
    tracking = !tracking;
    settings.trackChanges = tracking;
    rb.SetChecked(W_TRACK, tracking);
    SendMessageW(re, EM_SETMODIFY, TRUE, 0);
    UpdateTitle();
    UpdateStatus();
  }

  // ======================= links (footnotes, comments) =======================
  // End of the visible result of the link whose result text starts at cp.
  LONG LinkEnd(LONG start, const std::wstring& raw) {
    LONG hi = (LONG)raw.size();
    size_t nx = raw.find(L"HYPERLINK \"", start);
    if (nx != std::wstring::npos) hi = std::min<LONG>(hi, (LONG)nx);
    size_t cr = raw.find(L'\r', start);
    if (cr != std::wstring::npos) hi = std::min<LONG>(hi, (LONG)cr);
    SelGuard g(re);
    auto isLink = [&](LONG b) {
      CHARFORMAT2W cf = CfAt(re, start, b);
      return (cf.dwMask & CFM_LINK) && (cf.dwEffects & CFE_LINK);
    };
    if (hi <= start || !isLink(start + 1)) return start;
    LONG lo = start + 1;  // [start, lo) is link
    while (lo < hi) {
      LONG mid = (lo + hi + 1) / 2;
      if (isLink(mid)) lo = mid; else hi = mid - 1;
    }
    return lo;
  }
  struct LinkPos { LONG inst, res, end; std::wstring target; };
  std::vector<LinkPos> Links(const wchar_t* prefix) {
    std::wstring raw = GetReText(re, true);
    std::vector<LinkPos> out;
    for (auto& l : FindLinks(raw, prefix)) {
      LONG res = l.first + 11 + (LONG)l.second.size() + 1;
      out.push_back({l.first, res, LinkEnd(res, raw), l.second});
    }
    return out;
  }
  // Footnote reference numbers follow the body order (DOCX numbering).
  void RenumberFootnoteRefs() {
    auto links = Links(L"qcsd:fn:");
    std::wstring raw = GetReText(re, true);
    std::vector<int> order;
    for (auto& l : links) { int id = QcsdLinkId(l.target, L"fn"); if (std::find(order.begin(), order.end(), id) == order.end()) order.push_back(id); }
    bool changed = false;
    CHARRANGE sel = Sel();
    inEdit = true;
    for (size_t i = links.size(); i-- > 0;) {
      int id = QcsdLinkId(links[i].target, L"fn");
      std::wstring want = std::to_wstring(std::find(order.begin(), order.end(), id) - order.begin() + 1);
      std::wstring cur = raw.substr(links[i].res, links[i].end - links[i].res);
      if (cur == want) continue;
      SetSel(links[i].inst, links[i].end);
      SendMessageW(re, EM_REPLACESEL, TRUE, (LPARAM)L"");
      ReInsertLink(re, links[i].target, want, true);
      LONG delta = (LONG)want.size() - (LONG)cur.size();
      if (sel.cpMin > links[i].end) { sel.cpMin += delta; sel.cpMax += delta; }
      changed = true;
    }
    inEdit = false;
    if (changed) SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&sel);
  }
  int LinkAtCaret(const wchar_t* prefix, LinkPos* out = nullptr) {
    CHARRANGE sel = Sel();
    for (auto& l : Links(prefix)) {
      if (sel.cpMin >= l.inst && sel.cpMin <= l.end && sel.cpMax <= l.end + 1) {
        if (out) *out = l;
        return _wtoi(l.target.c_str() + wcslen(prefix));
      }
    }
    return -1;
  }
  Note* NoteById(int id) { for (auto& n : settings.footnotes) if (n.id == id) return &n; return nullptr; }
  Comment* CommentById(int id) { for (auto& c : settings.comments) if (c.id == id) return &c; return nullptr; }

  void InsertFootnote() {
    std::vector<Para> paras;
    Doc ns = settings;
    ns.defHalfPt = 20;
    if (!NoteDialog(hwnd, tr(L"Insert Footnote", L"插入脚注"), tr(L"Footnote text:", L"脚注文本："), ns, paras)) return;
    int id = 1;
    for (auto& n : settings.footnotes) id = std::max(id, n.id + 1);
    Note n;
    n.id = id;
    n.paras = paras;
    settings.footnotes.push_back(n);
    CHARRANGE sel = Sel();
    SetSel(sel.cpMax, sel.cpMax);
    inEdit = true;
    CHARRANGE r = ReInsertLink(re, QcsdLinkFn(id), L"1", true);
    inEdit = false;
    if (tracking) MarkInserted(r.cpMin, r.cpMax);
    RenumberFootnoteRefs();
    Modified();
    SetFocus(re);
  }
  void EditFootnote(int id) {
    Note* n = NoteById(id);
    if (!n) {
      Note nn;
      nn.id = id;
      settings.footnotes.push_back(nn);
      n = &settings.footnotes.back();
    }
    Doc ns = settings;
    ns.defHalfPt = 20;
    std::vector<Para> paras = n->paras;
    if (!NoteDialog(hwnd, tr(L"Edit Footnote", L"编辑脚注"), tr(L"Footnote text:", L"脚注文本："), ns, paras)) return;
    NoteById(id)->paras = paras;
    Modified();
  }
  void NextFootnote() {
    CHARRANGE sel = Sel();
    auto links = Links(L"qcsd:fn:");
    for (auto& l : links) if (l.inst > sel.cpMin) { SelectSpan(l.res, l.end); return; }
    if (!links.empty()) SelectSpan(links[0].res, links[0].end);
    else InfoBox(hwnd, tr(L"The document contains no footnotes.", L"文档中没有脚注。"));
  }

  void InsertComment() {
    CHARRANGE sel = Sel();
    std::wstring raw = GetReText(re, true);
    LONG a = sel.cpMin, b = sel.cpMax;
    auto isWordCh = [](wchar_t c) { return iswalnum(c) || c == L'\'' || c == L'_' || (c >= 0x3400 && c <= 0x9FFF); };
    if (a == b) {
      while (a > 0 && a <= (LONG)raw.size() && isWordCh(raw[a - 1])) a--;
      while (b < (LONG)raw.size() && isWordCh(raw[b])) b++;
    }
    size_t cr = raw.find(L'\r', a);
    if (cr != std::wstring::npos && (LONG)cr < b) b = (LONG)cr;
    std::wstring part = b > a ? raw.substr(a, b - a) : L"";
    bool nested = part.find(L"HYPERLINK \"") != std::wstring::npos;
    for (auto& l : Links(L"qcsd:")) if (a < l.end && b > l.inst) nested = true;
    if (nested) { a = b = std::max(a, b); part.clear(); }
    std::vector<Para> paras;
    if (!NoteDialog(hwnd, tr(L"New Comment", L"新建批注"), Fmt(tr(L"Comment by %s:", L"%s 的批注："), user.c_str()), settings, paras)) return;
    int id = 0;
    for (auto& c : settings.comments) id = std::max(id, c.id + 1);
    Comment c;
    c.id = id;
    c.author = user;
    c.initials = user.substr(0, std::min<size_t>(2, user.size()));
    c.date = NowIso();
    c.paras = paras;
    settings.comments.push_back(c);
    inEdit = true;
    if (!part.empty() && Trim(StripLinkInstructions(part)) != L"") {
      SetSel(a, b);
      Doc frag;
      RtfToDoc(StreamOut(re, SF_RTF | SFF_SELECTION), frag);
      Para p;
      for (auto& blk : frag.blocks) if (!blk.table) for (auto& r : blk.para.runs) p.runs.push_back(r);
      for (auto& r : p.runs) if (r.image.empty() && !r.pageBreak) r.p.link = QcsdLinkCm(id);
      StreamIn(re, RunsToRtf(settings, p), SF_RTF | SFF_SELECTION);
    } else {
      SetSel(b, b);
      ReInsertLink(re, QcsdLinkCm(id), std::wstring(1, kCommentMark), false, kCommentShade);
    }
    inEdit = false;
    if (!paneOn) { paneOn = true; rb.SetChecked(W_COMMENTS_PANE, true); Resize(); }
    PaneRefresh();
    paneSel = id;
    Modified();
    SetFocus(re);
  }
  void SelectComment(int id) {
    for (auto& l : Links(L"qcsd:cm:"))
      if (QcsdLinkId(l.target, L"cm") == id) { SelectSpan(l.res, l.end); break; }
    paneSel = id;
    if (pane) InvalidateRect(pane, nullptr, FALSE);
  }
  void EditComment(int id) {
    Comment* c = CommentById(id);
    if (!c) return;
    std::vector<Para> paras = c->paras;
    if (!NoteDialog(hwnd, tr(L"Edit Comment", L"编辑批注"), Fmt(tr(L"Comment by %s:", L"%s 的批注："), c->author.c_str()), settings, paras)) return;
    CommentById(id)->paras = paras;
    PaneRefresh();
    Modified();
  }
  void DeleteComment(int id) {
    auto links = Links(L"qcsd:cm:");
    inEdit = true;
    for (size_t i = links.size(); i-- > 0;) {
      if (QcsdLinkId(links[i].target, L"cm") != id) continue;
      SetSel(links[i].inst, links[i].end);
      Doc frag;
      RtfToDoc(StreamOut(re, SF_RTF | SFF_SELECTION), frag);
      Para p;
      for (auto& blk : frag.blocks) if (!blk.table) for (auto& r : blk.para.runs) p.runs.push_back(r);
      std::wstring txt;
      for (auto& r : p.runs) { r.p.link.clear(); txt += r.text; }
      if (txt == std::wstring(1, kCommentMark) || txt.empty()) SendMessageW(re, EM_REPLACESEL, TRUE, (LPARAM)L"");
      else StreamIn(re, RunsToRtf(settings, p), SF_RTF | SFF_SELECTION);
    }
    inEdit = false;
    settings.comments.erase(std::remove_if(settings.comments.begin(), settings.comments.end(), [&](const Comment& c) { return c.id == id; }), settings.comments.end());
    if (paneSel == id) paneSel = -1;
    PaneRefresh();
    Modified();
  }
  int CurrentCommentId() {
    int id = LinkAtCaret(L"qcsd:cm:");
    if (id < 0) id = paneSel;
    return CommentById(id) ? id : -1;
  }
  void NextComment(bool fwd) {
    CHARRANGE sel = Sel();
    auto links = Links(L"qcsd:cm:");
    if (links.empty()) { InfoBox(hwnd, tr(L"The document contains no comments.", L"文档中没有批注。")); return; }
    if (fwd) {
      for (auto& l : links) if (l.inst > sel.cpMin) { SelectComment(QcsdLinkId(l.target, L"cm")); return; }
      SelectComment(QcsdLinkId(links[0].target, L"cm"));
    } else {
      for (size_t i = links.size(); i-- > 0;) if (links[i].end < sel.cpMin) { SelectComment(QcsdLinkId(links[i].target, L"cm")); return; }
      SelectComment(QcsdLinkId(links.back().target, L"cm"));
    }
  }
  std::vector<int> CommentOrder() {
    std::vector<int> ids;
    for (auto& l : FindLinks(GetReText(re, true), L"qcsd:cm:")) {
      int id = QcsdLinkId(l.second, L"cm");
      if (std::find(ids.begin(), ids.end(), id) == ids.end() && CommentById(id)) ids.push_back(id);
    }
    return ids;
  }

  // ======================= table of contents =======================
  struct ParaInfo { LONG a, b; int heading, toc; };
  std::vector<ParaInfo> ScanParas() {
    std::wstring raw = GetReText(re, true);
    std::vector<ParaInfo> out;
    SelGuard g(re);
    LONG a = 0;
    for (LONG i = 0; i < (LONG)raw.size(); i++) {
      if (raw[i] != L'\r') continue;
      PARAFORMAT2 pf = PfAt(re, a);
      int toc = (pf.dySpaceBefore % 20 == kTocTag) ? pf.dySpaceAfter % 20 : 0;
      int h = (!toc && (pf.wEffects & PFE_KEEPNEXT)) ? HeadingFromCode(pf.dySpaceAfter % 20) : 0;
      out.push_back({a, i, h, toc});
      a = i + 1;
    }
    if (a < (LONG)raw.size()) {
      PARAFORMAT2 pf = PfAt(re, a);
      int toc = (pf.dySpaceBefore % 20 == kTocTag) ? pf.dySpaceAfter % 20 : 0;
      int h = (!toc && (pf.wEffects & PFE_KEEPNEXT)) ? HeadingFromCode(pf.dySpaceAfter % 20) : 0;
      out.push_back({a, (LONG)raw.size(), h, toc});
    }
    return out;
  }
  // Visible paragraph text: no link instructions, footnote numbers or deleted text.
  std::wstring ParaPlain(const std::wstring& raw, LONG a, LONG b) {
    std::wstring s = raw.substr(a, b - a);
    for (;;) {
      size_t k = s.find(L"HYPERLINK \"qcsd:fn:");
      if (k == std::wstring::npos) break;
      size_t q = s.find(L'"', k + 11);
      size_t e = q == std::wstring::npos ? s.size() : q + 1;
      while (e < s.size() && iswdigit(s[e])) e++;
      s.erase(k, e - k);
    }
    s = StripLinkInstructions(s);
    std::wstring o;
    for (wchar_t c : s) if (c >= 32 && c != 0xFFF9 && c != 0xFFFA && c != 0xFFFB && c != kCommentMark) o += c; else if (c == L'\t' || c == L'\v') o += L' ';
    return Trim(o);
  }
  int FirstPageNo() const { return settings.pgNumStart > 0 ? settings.pgNumStart : 1; }
  Doc TocDoc(const std::vector<std::pair<int, std::wstring>>& entries) {
    Doc t;
    t.defFont = settings.defFont;
    t.defHalfPt = settings.defHalfPt;
    t.pageW = settings.pageW; t.marL = settings.marL; t.marR = settings.marR; t.cols = settings.cols;
    Block hb;
    hb.para.toc = 10;
    hb.para.before = 240;
    hb.para.after = 120;
    Run hr;
    hr.text = tr(L"Contents", L"目录");
    hr.p.halfPt = 32;
    hr.p.color = (int)RGB(47, 84, 150);
    hb.para.runs.push_back(hr);
    t.blocks.push_back(hb);
    for (auto& e : entries) {
      Block b;
      b.para.toc = e.first;
      b.para.indent = (e.first - 1) * 220;
      b.para.after = 100;
      Run r;
      r.text = e.second;
      r.p.halfPt = settings.defHalfPt;
      b.para.runs.push_back(r);
      t.blocks.push_back(b);
    }
    return t;
  }
  // Builds or refreshes the table of contents from Heading 1-3 paragraphs.
  void InsertToc(bool updateOnly) {
    for (int pass = 0; pass < 2; pass++) {
      auto paras = ScanParas();
      std::wstring raw = GetReText(re, true);
      int first = -1, last = -1;
      for (size_t i = 0; i < paras.size(); i++)
        if (paras[i].toc) { if (first < 0) first = (int)i; if (last == (int)i - 1 || last < 0) last = (int)i; }
      if (updateOnly && first < 0) { InfoBox(hwnd, tr(L"The document has no table of contents. Use Table of Contents > Insert first.", L"文档中没有目录。请先插入目录。")); return; }
      RePages pg(this);
      HDC dc = GetDC(nullptr);
      pg.Paginate(dc);
      ReleaseDC(nullptr, dc);
      std::vector<std::pair<int, std::wstring>> entries;
      for (size_t i = 0; i < paras.size(); i++) {
        const auto& p = paras[i];
        if (p.heading < 1 || p.heading > 3) continue;
        std::wstring t = ParaPlain(raw, p.a, p.b);
        if (t.empty()) continue;
        entries.push_back({p.heading, t + L"\t" + std::to_wstring(pg.PageOfCp(p.a) + FirstPageNo())});
      }
      if (entries.empty()) {
        InfoBox(hwnd, tr(L"No headings found. Apply the Heading 1-3 styles to the titles that should appear in the table of contents.",
                         L"未找到标题。请先为需要出现在目录中的标题应用“标题 1-3”样式。"));
        return;
      }
      Doc t = TocDoc(entries);
      std::string rtf = DocToRtf(t);
      rtf.insert(rtf.size() - 1, "\\par ");
      CHARRANGE sel = Sel();
      inEdit = true;
      LONG len = TextLen(re);
      if (first >= 0) {
        LONG a = paras[first].a, b = std::min<LONG>(paras[last].b + 1, len);
        if (pass == 1) {
          // second pass only when page numbers moved
          bool same = true;
          for (size_t k = 0; k < entries.size(); k++) {
            int pi = first + 1 + (int)k;
            std::wstring want = entries[k].second;
            std::replace(want.begin(), want.end(), L'\t', L' ');
            if (pi > last || ParaPlain(raw, paras[pi].a, paras[pi].b) != Trim(want)) { same = false; break; }
          }
          if (same) { inEdit = false; break; }
        }
        SetSel(a, b);
        StreamIn(re, rtf, SF_RTF | SFF_SELECTION);
        LONG delta = TextLen(re) - len;
        if (sel.cpMin >= b) { sel.cpMin += delta; sel.cpMax += delta; }
        else if (sel.cpMin >= a) sel.cpMin = sel.cpMax = a;
      } else {
        LONG at = sel.cpMin;
        for (auto& p : paras) if (p.a <= sel.cpMin && sel.cpMin <= p.b) at = p.a;
        SetSel(at, at);
        StreamIn(re, rtf, SF_RTF | SFF_SELECTION);
        sel.cpMin = sel.cpMax = at;
      }
      inEdit = false;
      SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&sel);
      Modified();
      updateOnly = true;  // second pass refreshes the page numbers
    }
    SetFocus(re);
  }
  void RemoveToc() {
    auto paras = ScanParas();
    LONG len = TextLen(re);
    int first = -1, last = -1;
    for (size_t i = 0; i < paras.size(); i++)
      if (paras[i].toc) { if (first < 0) first = (int)i; if (last == (int)i - 1 || last < 0) last = (int)i; }
    if (first < 0) return;
    SetSel(paras[first].a, std::min<LONG>(paras[last].b + 1, len));
    SendMessageW(re, EM_REPLACESEL, TRUE, (LPARAM)L"");
    Modified();
  }

  // ======================= headers / footers =======================
  void EditHeaderFooter(bool footer) {
    if (!HeaderFooterDialog(hwnd, settings, footer)) return;
    Modified();
  }
  static Run FieldRun(const wchar_t* link) { Run r; r.text = L"1"; r.p.link = link; return r; }
  void PageNumberPreset(int cmd) {
    auto strip = [](std::vector<Para>& ps) {
      for (auto& p : ps)
        p.runs.erase(std::remove_if(p.runs.begin(), p.runs.end(), [](const Run& r) { return r.p.link == L"qcsd:PAGE" || r.p.link == L"qcsd:NUMPAGES"; }), p.runs.end());
      if (ParasEmpty(ps)) ps.clear();
    };
    if (cmd == W_PAGENUM_NONE) {
      for (int i = 0; i < HF_COUNT; i++) { strip(settings.header[i]); strip(settings.footer[i]); }
      Modified();
      return;
    }
    Para p;
    p.align = cmd == W_PAGENUM_BR || cmd == W_PAGENUM_TR ? 2 : 1;
    if (cmd == W_PAGENUM_XY) {
      Run a, b, c;
      a.text = tr(L"Page ", L"第 ");
      b.text = tr(L" of ", L" 页，共 ");
      c.text = tr(L"", L" 页");
      p.runs = {a, FieldRun(L"qcsd:PAGE"), b, FieldRun(L"qcsd:NUMPAGES")};
      if (!c.text.empty()) p.runs.push_back(c);
    } else p.runs.push_back(FieldRun(L"qcsd:PAGE"));
    auto& target = cmd == W_PAGENUM_TR ? settings.header[HF_DEFAULT] : settings.footer[HF_DEFAULT];
    strip(target);
    target.push_back(p);
    Modified();
  }

  // ======================= paragraph formatting =======================
  // Calls fn for each paragraph touched by the selection; tag remainders (headings / TOC) survive.
  void ForEachSelPara(const std::function<void(const PARAFORMAT2& cur, PARAFORMAT2& set)>& fn) {
    CHARRANGE sel = Sel();
    auto paras = ScanParas();
    inEdit = true;
    SendMessageW(re, WM_SETREDRAW, FALSE, 0);
    for (auto& p : paras) {
      if (p.b < sel.cpMin || p.a > std::max(sel.cpMax - (sel.cpMax > sel.cpMin ? 1 : 0), sel.cpMin)) continue;
      PARAFORMAT2 cur = PfAt(re, p.a);
      PARAFORMAT2 set = {};
      set.cbSize = sizeof(set);
      fn(cur, set);
      if (set.dwMask & PFM_SPACEBEFORE) set.dySpaceBefore = set.dySpaceBefore / 20 * 20 + cur.dySpaceBefore % 20;
      if (set.dwMask & PFM_SPACEAFTER) set.dySpaceAfter = set.dySpaceAfter / 20 * 20 + cur.dySpaceAfter % 20;
      SendMessageW(re, EM_SETPARAFORMAT, 0, (LPARAM)&set);
    }
    SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&sel);
    SendMessageW(re, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(re, nullptr, TRUE);
    inEdit = false;
    Modified();
    SetFocus(re);
  }
  void ParagraphSettings() {
    PARAFORMAT2 pf = {};
    pf.cbSize = sizeof(pf);
    SendMessageW(re, EM_GETPARAFORMAT, 0, (LPARAM)&pf);
    ParaDlg d;
    d.align = pf.wAlignment == PFA_CENTER ? 1 : pf.wAlignment == PFA_RIGHT ? 2 : pf.wAlignment == PFA_JUSTIFY ? 3 : 0;
    d.left = pf.dxStartIndent + pf.dxOffset;
    d.first = -pf.dxOffset;
    d.right = pf.dxRightIndent;
    d.before = pf.dySpaceBefore / 20 * 20;
    d.after = pf.dySpaceAfter / 20 * 20;
    d.line = pf.bLineSpacingRule == 5 ? pf.dyLineSpacing * 240 / 20 : pf.bLineSpacingRule == 1 ? 360 : pf.bLineSpacingRule == 2 ? 480 : 240;
    if (!ParagraphDialog(hwnd, d)) return;
    ForEachSelPara([&](const PARAFORMAT2&, PARAFORMAT2& s) {
      s.dwMask = PFM_ALIGNMENT | PFM_STARTINDENT | PFM_OFFSET | PFM_RIGHTINDENT | PFM_SPACEBEFORE | PFM_SPACEAFTER | PFM_LINESPACING;
      static const WORD al[] = {PFA_LEFT, PFA_CENTER, PFA_RIGHT, PFA_JUSTIFY};
      s.wAlignment = al[d.align & 3];
      s.dxStartIndent = d.left + d.first;
      s.dxOffset = -d.first;
      s.dxRightIndent = d.right;
      s.dySpaceBefore = d.before;
      s.dySpaceAfter = d.after;
      s.bLineSpacingRule = d.line == 240 ? 0 : 5;
      s.dyLineSpacing = d.line == 240 ? 0 : d.line * 20 / 240;
    });
  }
  void QuickSpacing(int cmd) {
    bool before = cmd <= W_SB12;
    int v = (cmd == W_SB0 || cmd == W_SA0) ? 0 : (cmd == W_SB6 || cmd == W_SA6) ? 120 : 240;
    ForEachSelPara([&](const PARAFORMAT2&, PARAFORMAT2& s) {
      s.dwMask = before ? PFM_SPACEBEFORE : PFM_SPACEAFTER;
      (before ? s.dySpaceBefore : s.dySpaceAfter) = v;
    });
  }
  void StartPainter() {
    if (painterOn) { painterOn = false; rb.SetChecked(W_PAINTER, false); return; }
    CHARRANGE sel = Sel();
    {
      SelGuard g(re);
      painterCf = CfAt(re, sel.cpMin, sel.cpMin + 1);
    }
    painterPf = PARAFORMAT2{};
    painterPf.cbSize = sizeof(painterPf);
    SendMessageW(re, EM_GETPARAFORMAT, 0, (LPARAM)&painterPf);
    painterOn = true;
    rb.SetChecked(W_PAINTER, true);
    SetFocus(re);
  }
  void ApplyPainter() {
    painterOn = false;
    rb.SetChecked(W_PAINTER, false);
    CHARRANGE sel = Sel();
    if (sel.cpMax == sel.cpMin) {
      std::wstring raw = GetReText(re, true);
      LONG a = sel.cpMin, b = sel.cpMin;
      while (a > 0 && a <= (LONG)raw.size() && iswalnum(raw[a - 1])) a--;
      while (b < (LONG)raw.size() && iswalnum(raw[b])) b++;
      SetSel(a, b);
    }
    CHARFORMAT2W cf = painterCf;
    cf.cbSize = sizeof(cf);
    cf.dwMask = (CFM_ALL2 | CFM_BACKCOLOR) & ~(CFM_LINK | CFM_REVISED | CFM_REVAUTHOR | CFM_ANIMATION | CFM_HIDDEN | CFM_PROTECTED);
    cf.dwEffects &= ~(CFE_LINK | CFE_REVISED | CFE_HIDDEN | CFE_PROTECTED);
    SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    PARAFORMAT2 pf = painterPf;
    pf.dwMask = PFM_ALIGNMENT | PFM_STARTINDENT | PFM_OFFSET | PFM_RIGHTINDENT | PFM_SPACEBEFORE | PFM_SPACEAFTER | PFM_LINESPACING | PFM_KEEPNEXT | PFM_NUMBERING | PFM_NUMBERINGSTYLE | PFM_NUMBERINGTAB;
    SendMessageW(re, EM_SETPARAFORMAT, 0, (LPARAM)&pf);
    Modified();
  }

  // ======================= spelling =======================
  void ApplySpellOption() {
    rb.SetChecked(W_SPELL, spellOn);
    spellCacheVer = 0;
    InvalidateRect(re, nullptr, TRUE);
  }
  // Red wavy underlines for the misspelled words in the visible part of the editor
  // (ISpellChecker on the visible paragraphs, cached per document version).
  unsigned spellCacheVer = 0;
  LONG spellA = -1, spellB = -1;
  std::vector<std::pair<LONG, LONG>> spellErrs;
  void DrawSquiggles() {
    if (!spellOn || headless || !speller.Ready()) return;
    RECT fr;
    SendMessageW(re, EM_GETRECT, 0, (LPARAM)&fr);
    RECT cr;
    GetClientRect(re, &cr);
    POINTL tl = {fr.left, std::max<LONG>(cr.top, fr.top)}, br = {fr.right, cr.bottom};
    LONG a = (LONG)SendMessageW(re, EM_CHARFROMPOS, 0, (LPARAM)&tl), b = (LONG)SendMessageW(re, EM_CHARFROMPOS, 0, (LPARAM)&br);
    if (spellCacheVer != docVer || a < spellA || b > spellB) {
      std::wstring raw = GetReText(re, true);
      LONG pa = std::max<LONG>(0, a), pb = std::min<LONG>((LONG)raw.size(), b + 1);
      while (pa > 0 && raw[pa - 1] != L'\r') pa--;
      while (pb < (LONG)raw.size() && raw[pb] != L'\r') pb++;
      // check a little beyond the visible part so small scrolls reuse the result
      for (int k = 0; k < 20 && pb < (LONG)raw.size(); k++) { pb++; while (pb < (LONG)raw.size() && raw[pb] != L'\r') pb++; }
      spellErrs.clear();
      std::wstring part = raw.substr(pa, pb - pa);
      // hide link instructions from the checker (same length keeps positions)
      for (size_t k = 0; (k = part.find(L"HYPERLINK \"", k)) != std::wstring::npos;) {
        size_t q = part.find(L'"', k + 11);
        size_t e = q == std::wstring::npos ? part.size() : q + 1;
        for (size_t j = k; j < e; j++) part[j] = L' ';
        k = e;
      }
      for (auto& e : speller.Errors(part)) spellErrs.push_back({pa + e.first, pa + e.first + e.second});
      spellA = pa; spellB = pb; spellCacheVer = docVer;
    }
    if (spellErrs.empty()) return;
    HDC dc = GetDC(re);
    HPEN pen = CreatePen(PS_SOLID, std::max(1, Sc(hwnd, 1)), RGB(230, 20, 20));
    HGDIOBJ op = SelectObject(dc, pen);
    IntersectClipRect(dc, fr.left, cr.top, fr.right + Sc(hwnd, 4), cr.bottom);
    int amp = std::max(1, Sc(hwnd, 2)), step = std::max(2, Sc(hwnd, 2));
    ITextDocument* doc = Tom();
    for (auto& e : spellErrs) {
      if (e.second < a || e.first > b) continue;
      POINTL p1 = {}, p2 = {};
      SendMessageW(re, EM_POSFROMCHAR, (WPARAM)&p1, e.first);
      SendMessageW(re, EM_POSFROMCHAR, (WPARAM)&p2, e.second - 1);
      if (p2.y != p1.y || p2.x < p1.x) continue;
      // right edge of the last letter: position of the following character on the same line
      POINTL p3 = {};
      SendMessageW(re, EM_POSFROMCHAR, (WPARAM)&p3, e.second);
      LONG x2 = p3.y == p1.y && p3.x > p2.x ? p3.x : p2.x + Sc(hwnd, 6);
      // font size through TOM: moving the selection inside WM_PAINT would repaint forever
      float pt = 11;
      if (doc) {
        ITextRange* tr = nullptr;
        if (SUCCEEDED(doc->Range(e.first, e.first + 1, &tr)) && tr) {
          ITextFont* f = nullptr;
          if (SUCCEEDED(tr->GetFont(&f)) && f) { float v = 0; if (SUCCEEDED(f->GetSize(&v)) && v > 0 && v < 1000) pt = v; f->Release(); }
          tr->Release();
        }
      }
      int hpx = (int)(pt * Dpi(hwnd) / 72.0 * zoom / 100.0);
      int y = p1.y + hpx * 112 / 100;
      MoveToEx(dc, p1.x, y + amp, nullptr);
      int k = 0;
      for (LONG x = p1.x + step; x <= x2; x += step, k++) LineTo(dc, x, (k & 1) ? y + amp : y);
    }
    if (doc) doc->Release();
    SelectObject(dc, op);
    DeleteObject(pen);
    ReleaseDC(re, dc);
  }
  // Word at cp (letters, digits, apostrophes) in the raw text.
  bool WordAt(const std::wstring& raw, LONG cp, LONG& a, LONG& b) {
    auto isW = [](wchar_t c) { return iswalpha(c) || c == L'\''; };
    a = b = cp;
    while (a > 0 && a <= (LONG)raw.size() && isW(raw[a - 1])) a--;
    while (b < (LONG)raw.size() && isW(raw[b])) b++;
    while (a < b && raw[a] == L'\'') a++;
    while (b > a && raw[b - 1] == L'\'') b--;
    return b > a;
  }
  bool InLinkInstruction(const std::wstring& raw, LONG cp) {
    size_t k = raw.rfind(L"HYPERLINK \"", cp);
    if (k == std::wstring::npos) return false;
    size_t q = raw.find(L'"', k + 11);
    return q != std::wstring::npos && (LONG)q >= cp;
  }
  void SpellNext() {
    if (!speller.Ready()) { InfoBox(hwnd, tr(L"The Windows spell checker is not available.", L"Windows 拼写检查不可用。")); return; }
    std::wstring raw = GetReText(re, true);
    CHARRANGE sel = Sel();
    auto errs = speller.Errors(raw);
    for (int round = 0; round < 2; round++) {
      for (auto& e : errs) {
        if (round == 0 && e.first < sel.cpMax) continue;
        if (InLinkInstruction(raw, e.first)) continue;
        SelectSpan(e.first, e.first + e.second);
        POINTL pt = {};
        SendMessageW(re, EM_POSFROMCHAR, (WPARAM)&pt, e.first + e.second);
        POINT sp = {pt.x, pt.y + Sc(hwnd, 20)};
        ClientToScreen(re, &sp);
        ContextMenu(sp, true);
        return;
      }
    }
    InfoBox(hwnd, tr(L"The spelling check is complete.", L"拼写检查完成。"));
  }

  // ======================= context menu =======================
  void ContextMenu(POINT screen, bool fromSpell = false) {
    POINT cpt = screen;
    ScreenToClient(re, &cpt);
    CHARRANGE sel = Sel();
    if (!fromSpell && sel.cpMax == sel.cpMin) {
      POINTL pl = {cpt.x, cpt.y};
      LONG cp = (LONG)SendMessageW(re, EM_CHARFROMPOS, 0, (LPARAM)&pl);
      SetSel(cp, cp);
      sel = Sel();
    }
    std::wstring raw = GetReText(re, true);
    LONG wa = 0, wb = 0;
    std::wstring word;
    std::vector<std::wstring> sugg;
    bool wrong = false;
    if (spellOn && WordAt(raw, sel.cpMin, wa, wb) && (sel.cpMax == sel.cpMin || (sel.cpMin == wa && sel.cpMax == wb)) && !InLinkInstruction(raw, wa)) {
      word = raw.substr(wa, wb - wa);
      if (speller.IsWrong(word)) { wrong = true; sugg = speller.Suggest(word, 8); }
    }
    HMENU m = CreatePopupMenu();
    if (wrong) {
      for (size_t i = 0; i < sugg.size() && i < 10; i++) AppendMenuW(m, MF_STRING, W_SUGGEST + (UINT)i, sugg[i].c_str());
      if (sugg.empty()) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, tr(L"(no suggestions)", L"（无建议）"));
      AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
      AppendMenuW(m, MF_STRING, W_SPELL_IGNORE, tr(L"Ignore All", L"全部忽略"));
      AppendMenuW(m, MF_STRING, W_SPELL_ADD, tr(L"Add to Dictionary", L"添加到词典"));
      AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    }
    if (!fromSpell) {
      AppendMenuW(m, MF_STRING, CMD_CUT, tr(L"Cut", L"剪切"));
      AppendMenuW(m, MF_STRING, CMD_COPY, tr(L"Copy", L"复制"));
      AppendMenuW(m, MF_STRING, CMD_PASTE, tr(L"Paste", L"粘贴"));
      AppendMenuW(m, MF_STRING, W_PASTE_TEXT, tr(L"Paste as Plain Text", L"粘贴为纯文本"));
      AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
      AppendMenuW(m, MF_STRING, W_FONTDLG, tr(L"Font...", L"字体..."));
      AppendMenuW(m, MF_STRING, W_PARADLG, tr(L"Paragraph...", L"段落..."));
      AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
      int fn = LinkAtCaret(L"qcsd:fn:");
      if (fn >= 0) AppendMenuW(m, MF_STRING, W_EDIT_FOOTNOTE, tr(L"Edit Footnote...", L"编辑脚注..."));
      int cm = LinkAtCaret(L"qcsd:cm:");
      if (cm >= 0) {
        AppendMenuW(m, MF_STRING, W_EDIT_COMMENT, tr(L"Edit Comment...", L"编辑批注..."));
        AppendMenuW(m, MF_STRING, W_DEL_COMMENT, tr(L"Delete Comment", L"删除批注"));
      } else AppendMenuW(m, MF_STRING, W_INS_COMMENT, tr(L"New Comment", L"新建批注"));
      SelGuard* g = new SelGuard(re);
      CHARFORMAT2W cf = CfAt(re, sel.cpMin, std::max(sel.cpMax, sel.cpMin + 1));
      delete g;
      if (cf.dwEffects & (CFE_REVISED | kDeletedEffect)) {
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, W_ACCEPT, tr(L"Accept Change", L"接受修订"));
        AppendMenuW(m, MF_STRING, W_REJECT, tr(L"Reject Change", L"拒绝修订"));
      }
    }
    AllowDarkMode(hwnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, hwnd, nullptr);
    DestroyMenu(m);
    if (cmd >= W_SUGGEST && cmd < W_SUGGEST + 10 && cmd - W_SUGGEST < (int)sugg.size()) {
      SetSel(wa, wb);
      TrackedReplaceSel(sugg[cmd - W_SUGGEST]);
      Modified();
    } else if (cmd == W_SPELL_IGNORE || cmd == W_SPELL_ADD) {
      if (cmd == W_SPELL_ADD) speller.Add(word); else speller.Ignore(word);
      InvalidateRect(re, nullptr, TRUE);
    } else if (cmd) Command(cmd, 0, nullptr);
  }

  // ---------- find / replace ----------
  void OpenFind(bool replace) {
    if (findDlg) { SetFocus(findDlg); return; }
    fr = FINDREPLACEW{};
    fr.lStructSize = sizeof(fr);
    fr.hwndOwner = hwnd;
    fr.lpstrFindWhat = findBuf;
    fr.wFindWhatLen = 256;
    fr.lpstrReplaceWith = replBuf;
    fr.wReplaceWithLen = 256;
    fr.Flags = FR_DOWN;
    findDlg = replace ? ReplaceTextW(&fr) : FindTextW(&fr);
    SetModeless(findDlg);
  }
  bool FindNext(bool fromStart = false) {
    CHARRANGE sel;
    SendMessageW(re, EM_EXGETSEL, 0, (LPARAM)&sel);
    FINDTEXTEXW ft = {};
    bool down = (fr.Flags & FR_DOWN) != 0;
    ft.chrg.cpMin = fromStart ? 0 : (down ? sel.cpMax : sel.cpMin);
    ft.chrg.cpMax = down ? -1 : 0;
    ft.lpstrText = findBuf;
    DWORD flags = (down ? FR_DOWN : 0) | (fr.Flags & (FR_MATCHCASE | FR_WHOLEWORD));
    LONG r = (LONG)SendMessageW(re, EM_FINDTEXTEXW, flags, (LPARAM)&ft);
    if (r < 0) return false;
    SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&ft.chrgText);
    SendMessageW(re, EM_SCROLLCARET, 0, 0);
    return true;
  }
  void OnFindMsg() {
    if (fr.Flags & FR_DIALOGTERM) { findDlg = nullptr; SetModeless(nullptr); return; }
    if (fr.Flags & FR_FINDNEXT) {
      if (!FindNext()) InfoBox(findDlg, Fmt(tr(L"\"%s\" was not found.", L"未找到“%s”。"), findBuf));
    } else if (fr.Flags & FR_REPLACE) {
      CHARRANGE sel;
      SendMessageW(re, EM_EXGETSEL, 0, (LPARAM)&sel);
      std::wstring cur;
      if (sel.cpMax > sel.cpMin) {
        cur.resize(sel.cpMax - sel.cpMin + 1);
        SendMessageW(re, EM_GETSELTEXT, 0, (LPARAM)&cur[0]);
        cur.resize(wcslen(cur.c_str()));
      }
      bool match = (fr.Flags & FR_MATCHCASE) ? cur == findBuf : Lower(cur) == Lower(findBuf);
      if (match) SendMessageW(re, EM_REPLACESEL, TRUE, (LPARAM)replBuf);
      if (!FindNext()) InfoBox(findDlg, Fmt(tr(L"\"%s\" was not found.", L"未找到“%s”。"), findBuf));
    } else if (fr.Flags & FR_REPLACEALL) {
      int n = 0;
      fr.Flags |= FR_DOWN;
      CHARRANGE z = {0, 0};
      SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&z);
      while (FindNext() && n < 100000) { SendMessageW(re, EM_REPLACESEL, TRUE, (LPARAM)replBuf); n++; }
      InfoBox(findDlg, Fmt(tr(L"%d replacement(s) made.", L"已完成 %d 处替换。"), n));
    }
  }

  void PageSetup(int cmd) {
    int w = settings.pageW, h = settings.pageH;
    bool land = w > h;
    auto setPaper = [&](int pw, int ph) { settings.pageW = land ? ph : pw; settings.pageH = land ? pw : ph; };
    switch (cmd) {
      case W_PAPER_A4: setPaper(11906, 16838); break;
      case W_PAPER_LETTER: setPaper(12240, 15840); break;
      case W_PAPER_A5: setPaper(8391, 11906); break;
      case W_PAPER_B5: setPaper(10319, 14571); break;
      case W_PORTRAIT: settings.pageW = std::min(w, h); settings.pageH = std::max(w, h); break;
      case W_LANDSCAPE: settings.pageW = std::max(w, h); settings.pageH = std::min(w, h); break;
      case W_MARGIN_NORMAL: settings.marL = settings.marR = settings.marT = settings.marB = 1440; break;
      case W_MARGIN_NARROW: settings.marL = settings.marR = settings.marT = settings.marB = 720; break;
      case W_MARGIN_WIDE: settings.marL = settings.marR = 2880; settings.marT = settings.marB = 1440; break;
    }
    SendMessageW(re, EM_SETMODIFY, TRUE, 0);
    ApplyLayout();
    UpdateTitle();
  }

  void Command(int id, int code, HWND ctl) {
    if (ctl && ctl == fontCombo) {
      if (code == CBN_SELENDOK || code == CBN_KILLFOCUS) {
        if (updatingUi) return;
        wchar_t name[LF_FACESIZE] = {0};
        int sel = (int)SendMessageW(fontCombo, CB_GETCURSEL, 0, 0);
        if (code == CBN_SELENDOK && sel >= 0) SendMessageW(fontCombo, CB_GETLBTEXT, sel, (LPARAM)name);
        else GetWindowTextW(fontCombo, name, LF_FACESIZE);
        if (!name[0]) return;
        DWORD m;
        CHARFORMAT2W cur = GetCf(m);
        if ((m & CFM_FACE) && wcscmp(cur.szFaceName, name) == 0) return;
        CHARFORMAT2W cf = {};
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_FACE | CFM_CHARSET;
        cf.bCharSet = DEFAULT_CHARSET;
        wcscpy_s(cf.szFaceName, name);
        SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
        if (code == CBN_SELENDOK) SetFocus(re);
      }
      return;
    }
    if (ctl && ctl == sizeCombo) {
      if (code == CBN_SELENDOK || code == CBN_KILLFOCUS) {
        if (updatingUi) return;
        wchar_t buf[32] = {0};
        int sel = (int)SendMessageW(sizeCombo, CB_GETCURSEL, 0, 0);
        if (code == CBN_SELENDOK && sel >= 0) SendMessageW(sizeCombo, CB_GETLBTEXT, sel, (LPARAM)buf);
        else GetWindowTextW(sizeCombo, buf, 32);
        double pt = _wtof(buf);
        if (pt < 1 || pt > 1638) return;
        CHARFORMAT2W cf = {};
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_SIZE;
        cf.yHeight = (LONG)(pt * 20);
        SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
        if (code == CBN_SELENDOK) SetFocus(re);
      }
      return;
    }
    if (ctl && ctl == styleCombo) {
      if (code == CBN_SELENDOK && !updatingUi) ApplyStyle((int)SendMessageW(styleCombo, CB_GETCURSEL, 0, 0));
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
        std::wstring init = path.empty() ? std::wstring(tr(L"Document1", L"文档1")) + L".pdf" : ReplaceExt(FileName(path), L"pdf");
        std::wstring p = SaveFileDlg(hwnd, L"PDF (*.pdf)|*.pdf|", L"pdf", init);
        if (!p.empty() && ExportPdfTo(p)) {
          if (MessageBoxW(hwnd, tr(L"PDF exported. Open it now?", L"PDF 已导出，现在打开吗？"), L"QCOM-SmartDesk", MB_YESNO | MB_ICONINFORMATION) == IDYES) OpenPdf(p);
        }
        break;
      }
      case CMD_PREVIEW: {
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        std::wstring p = std::wstring(tmp) + L"QCOM-SmartDesk_Preview_" + Fmt(L"%u", GetTickCount()) + L".pdf";
        HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
        if (ExportPdfTo(p)) OpenPdf(p);
        SetCursor(old);
        break;
      }
      case CMD_PRINT: { RePages pg(this); PrintDocument(hwnd, pg, path.empty() ? L"Document" : FileName(path)); break; }
      case CMD_CLOSE: PostMessageW(hwnd, WM_CLOSE, 0, 0); break;
      case CMD_EXIT: PostMessageW(hwnd, WM_CLOSE, 0, 0); break;
      case CMD_ABOUT: case CMD_LICENSE: HandleCommonHelp(hwnd, id); break;
      case CMD_UNDO: SendMessageW(re, EM_UNDO, 0, 0); break;
      case CMD_REDO: SendMessageW(re, EM_REDO, 0, 0); break;
      case CMD_CUT: if (printView) SetView(0); SendMessageW(re, WM_CUT, 0, 0); break;
      case CMD_COPY: SendMessageW(re, WM_COPY, 0, 0); break;
      case CMD_PASTE: if (printView) SetView(0); SendMessageW(re, WM_PASTE, 0, 0); break;
      case W_PASTE_TEXT: if (printView) SetView(0); SendMessageW(re, EM_PASTESPECIAL, CF_UNICODETEXT, 0); break;
      case CMD_SELALL: { CHARRANGE a = {0, -1}; SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&a); break; }
      case CMD_FIND: OpenFind(false); break;
      case CMD_REPLACE: OpenFind(true); break;
      case CMD_ZOOMIN: zoom = std::min(500, zoom + 10); ApplyLayout(); UpdateStatus(); if (printView) PvRefresh(); break;
      case CMD_ZOOMOUT: zoom = std::max(20, zoom - 10); ApplyLayout(); UpdateStatus(); if (printView) PvRefresh(); break;
      case CMD_ZOOM100: zoom = 100; ApplyLayout(); UpdateStatus(); if (printView) PvRefresh(); break;
      case W_WRAPWIN: SetView(wrapWindow && !printView ? 0 : 2); break;
      case W_BOLD: ToggleEffect(CFM_BOLD, CFE_BOLD); break;
      case W_ITALIC: ToggleEffect(CFM_ITALIC, CFE_ITALIC); break;
      case W_UNDER: ToggleEffect(CFM_UNDERLINE, CFE_UNDERLINE); break;
      case W_STRIKE: ToggleEffect(CFM_STRIKEOUT, CFE_STRIKEOUT); break;
      case W_SUPER: ToggleEffect(CFM_SUPERSCRIPT, CFE_SUPERSCRIPT); break;
      case W_SUB: ToggleEffect(CFM_SUBSCRIPT, CFE_SUBSCRIPT); break;
      case W_COLOR: {
        if (!ctl && GetKeyState(VK_SHIFT) < 0 && !PickColor(hwnd, fontColor)) break;
        CHARFORMAT2W cf = {};
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_COLOR;
        cf.crTextColor = fontColor;
        SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
        SetFocus(re);
        break;
      }
      case W_COLOR + 500: if (PickColor(hwnd, fontColor)) { rb.SetColorBar(W_COLOR, fontColor); Command(W_COLOR, 0, (HWND)1); } break;
      case W_HILITE: {
        CHARFORMAT2W cf = {};
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_BACKCOLOR;
        cf.crBackColor = hiliteColor;
        SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
        SetFocus(re);
        break;
      }
      case W_HILITE + 500: if (PickColor(hwnd, hiliteColor)) { rb.SetColorBar(W_HILITE, hiliteColor); Command(W_HILITE, 0, nullptr); } break;
      case W_HILITE + 501: {
        CHARFORMAT2W cf = {};
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_BACKCOLOR;
        cf.dwEffects = CFE_AUTOBACKCOLOR;
        SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
        break;
      }
      case W_ALEFT: SetAlign(PFA_LEFT); break;
      case W_ACENTER: SetAlign(PFA_CENTER); break;
      case W_ARIGHT: SetAlign(PFA_RIGHT); break;
      case W_AJUST: SetAlign(PFA_JUSTIFY); break;
      case W_BULLET: SetList(PFN_BULLET); break;
      case W_NUMBER: SetList(PFN_ARABIC); break;
      case W_INDENT: Indent(360); break;
      case W_OUTDENT: Indent(-360); break;
      case W_LS10: LineSpacing(240); break;
      case W_LS115: LineSpacing(276); break;
      case W_LS15: LineSpacing(360); break;
      case W_LS20: LineSpacing(480); break;
      case W_GROW: case W_SHRINK: {
        DWORD m;
        CHARFORMAT2W cf = GetCf(m);
        LONG h = (m & CFM_SIZE) ? cf.yHeight : settings.defHalfPt * 10;
        static const double sizes[] = {8, 9, 10, 10.5, 11, 12, 14, 16, 18, 20, 22, 24, 26, 28, 36, 48, 72, 96};
        double pt = h / 20.0, np = pt;  // keep half points: 10.5 steps down to 10, not 9
        if (id == W_GROW) { for (double s : sizes) if (s > pt) { np = s; break; } if (np == pt) np = pt + 12; }
        else { np = 1; for (double s : sizes) if (s < pt) np = s; }
        CHARFORMAT2W c2 = {};
        c2.cbSize = sizeof(c2);
        c2.dwMask = CFM_SIZE;
        c2.yHeight = (LONG)(np * 20);
        SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&c2);
        break;
      }
      case W_FONTDLG: {
        DWORD m;
        CHARFORMAT2W cf = GetCf(m);
        LOGFONTW lf = {};
        HDC dc = GetDC(hwnd);
        lf.lfHeight = -MulDiv(cf.yHeight, GetDeviceCaps(dc, LOGPIXELSY), 1440);
        ReleaseDC(hwnd, dc);
        lf.lfWeight = (cf.dwEffects & CFE_BOLD) ? FW_BOLD : FW_NORMAL;
        lf.lfItalic = (cf.dwEffects & CFE_ITALIC) ? 1 : 0;
        lf.lfUnderline = (cf.dwEffects & CFE_UNDERLINE) ? 1 : 0;
        lf.lfStrikeOut = (cf.dwEffects & CFE_STRIKEOUT) ? 1 : 0;
        lf.lfCharSet = DEFAULT_CHARSET;
        wcscpy_s(lf.lfFaceName, cf.szFaceName);
        CHOOSEFONTW c = {sizeof(c)};
        c.hwndOwner = hwnd;
        c.lpLogFont = &lf;
        c.Flags = CF_SCREENFONTS | CF_EFFECTS | CF_INITTOLOGFONTSTRUCT;
        c.rgbColors = cf.crTextColor;
        if (ChooseFontW(&c)) {
          CHARFORMAT2W n = {};
          n.cbSize = sizeof(n);
          n.dwMask = CFM_FACE | CFM_SIZE | CFM_BOLD | CFM_ITALIC | CFM_UNDERLINE | CFM_STRIKEOUT | CFM_COLOR | CFM_CHARSET;
          wcscpy_s(n.szFaceName, lf.lfFaceName);
          n.yHeight = c.iPointSize * 2;
          n.bCharSet = lf.lfCharSet;
          n.dwEffects = (lf.lfWeight >= FW_BOLD ? CFE_BOLD : 0) | (lf.lfItalic ? CFE_ITALIC : 0) | (lf.lfUnderline ? CFE_UNDERLINE : 0) | (lf.lfStrikeOut ? CFE_STRIKEOUT : 0);
          n.crTextColor = c.rgbColors;
          SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&n);
        }
        break;
      }
      case W_CLEARFMT: {
        CHARFORMAT2W cf = {};
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_ALL2;
        cf.dwEffects = CFE_AUTOCOLOR | CFE_AUTOBACKCOLOR;
        wcscpy_s(cf.szFaceName, settings.defFont.c_str());
        cf.yHeight = settings.defHalfPt * 10;
        cf.bCharSet = DEFAULT_CHARSET;
        cf.wWeight = FW_NORMAL;
        SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
        break;
      }
      case W_INS_IMAGE: InsertImageFile(); break;
      case W_INS_TABLE: InsertTable(); break;
      case W_INS_PAGEBREAK: InsertPageBreak(); break;
      case W_INS_DATE: InsertDate(); break;
      case W_PAPER_A4: case W_PAPER_LETTER: case W_PAPER_A5: case W_PAPER_B5: case W_PORTRAIT: case W_LANDSCAPE:
      case W_MARGIN_NORMAL: case W_MARGIN_NARROW: case W_MARGIN_WIDE: PageSetup(id); break;
      case W_WORDCOUNT: {
        UpdateStatus();
        wchar_t a[128], b[128], c[128];
        SendMessageW(status, SB_GETTEXTW, 0, (LPARAM)a);
        SendMessageW(status, SB_GETTEXTW, 1, (LPARAM)b);
        SendMessageW(status, SB_GETTEXTW, 2, (LPARAM)c);
        InfoBox(hwnd, std::wstring(a) + L"\n" + b + L"\n" + c);
        break;
      }
      case CMD_PROPS: {
        bool ok;
        std::wstring t = InputBox(hwnd, tr(L"Document Properties", L"文档属性"), tr(L"Title:", L"标题："), settings.title, &ok);
        if (ok) { settings.title = t; SendMessageW(re, EM_SETMODIFY, TRUE, 0); UpdateTitle(); }
        break;
      }
      // ---- headers, footers, references
      case W_HEADER: EditHeaderFooter(false); break;
      case W_FOOTER: EditHeaderFooter(true); break;
      case W_PAGENUM_BC: case W_PAGENUM_BR: case W_PAGENUM_TR: case W_PAGENUM_XY: case W_PAGENUM_NONE: PageNumberPreset(id); break;
      case W_INS_TOC: InsertToc(false); break;
      case W_UPDATE_TOC: InsertToc(true); break;
      case W_REMOVE_TOC: RemoveToc(); break;
      case W_INS_FOOTNOTE: InsertFootnote(); break;
      case W_EDIT_FOOTNOTE: { int fid = LinkAtCaret(L"qcsd:fn:"); if (fid >= 0) EditFootnote(fid); break; }
      case W_NEXT_FOOTNOTE: NextFootnote(); break;
      // ---- review
      case W_INS_COMMENT: InsertComment(); break;
      case W_DEL_COMMENT: { int cid = CurrentCommentId(); if (cid >= 0) DeleteComment(cid); break; }
      case W_DEL_ALL_COMMENTS: {
        auto ids = CommentOrder();
        for (int cid : ids) DeleteComment(cid);
        settings.comments.clear();
        PaneRefresh();
        break;
      }
      case W_EDIT_COMMENT: { int cid = CurrentCommentId(); if (cid >= 0) EditComment(cid); break; }
      case W_PREV_COMMENT: NextComment(false); break;
      case W_NEXT_COMMENT: NextComment(true); break;
      case W_COMMENTS_PANE: paneOn = !paneOn; rb.SetChecked(W_COMMENTS_PANE, paneOn); PaneRefresh(); Resize(); break;
      case W_TRACK: ToggleTracking(); break;
      case W_ACCEPT: AcceptReject(true, false); break;
      case W_REJECT: AcceptReject(false, false); break;
      case W_ACCEPT_ALL: AcceptReject(true, true); break;
      case W_REJECT_ALL: AcceptReject(false, true); break;
      case W_PREV_CHANGE: NextChange(false); break;
      case W_NEXT_CHANGE: NextChange(true); break;
      case W_SPELL: spellOn = !spellOn; SetSettingInt(L"WriterSpellCheck", spellOn ? 1 : 0); ApplySpellOption(); break;
      case W_SPELL_NEXT: SpellNext(); break;
      // ---- layout / view
      case W_COLS1: case W_COLS2: case W_COLS3:
        settings.cols = id - W_COLS1 + 1;
        Modified();
        UpdatePageChecks();
        break;
      case W_COLSDLG: {
        ColumnsDlg cd;
        cd.cols = settings.cols;
        cd.space = settings.colSpace;
        if (ColumnsDialog(hwnd, cd)) { settings.cols = cd.cols; settings.colSpace = cd.space; Modified(); UpdatePageChecks(); }
        break;
      }
      case W_VIEW_PRINT: SetView(1); break;
      case W_VIEW_DRAFT: SetView(0); break;
      case W_PARADLG: ParagraphSettings(); break;
      case W_SB0: case W_SB6: case W_SB12: case W_SA0: case W_SA6: case W_SA12: QuickSpacing(id); break;
      case W_PAINTER: StartPainter(); break;
    }
  }

  void UpdatePageChecks() {
    const Doc& d = settings;
    int lo = std::min(d.pageW, d.pageH), hi = std::max(d.pageW, d.pageH);
    auto approx = [](int a, int b) { return std::abs(a - b) < 60; };
    rb.SetChecked(W_PORTRAIT, d.pageW <= d.pageH);
    rb.SetChecked(W_LANDSCAPE, d.pageW > d.pageH);
    rb.SetChecked(W_PAPER_A4, approx(lo, 11906) && approx(hi, 16838));
    rb.SetChecked(W_PAPER_LETTER, approx(lo, 12240) && approx(hi, 15840));
    rb.SetChecked(W_PAPER_A5, approx(lo, 8391) && approx(hi, 11906));
    rb.SetChecked(W_PAPER_B5, approx(lo, 10319) && approx(hi, 14571));
    rb.SetChecked(W_MARGIN_NORMAL, d.marL == 1440 && d.marR == 1440);
    rb.SetChecked(W_MARGIN_NARROW, d.marL == 720 && d.marR == 720);
    rb.SetChecked(W_MARGIN_WIDE, d.marL == 2880 && d.marR == 2880);
    rb.SetChecked(W_WRAPWIN, wrapWindow && !printView);
    rb.SetChecked(W_VIEW_PRINT, printView);
    rb.SetChecked(W_VIEW_DRAFT, !printView && !wrapWindow);
    rb.SetChecked(W_COLS1, d.cols <= 1);
    rb.SetChecked(W_COLS2, d.cols == 2);
    rb.SetChecked(W_COLS3, d.cols == 3);
    rb.SetChecked(W_TRACK, tracking);
    rb.SetChecked(W_COMMENTS_PANE, paneOn);
    rb.SetChecked(W_SPELL, spellOn);
    rb.SetChecked(W_PAINTER, painterOn);
  }

  // ======================= views =======================
  // 0 Draft (editing at page width), 1 Print Layout (paginated pages), 2 Web Layout (wrap to window)
  void SetView(int v) {
    CHARRANGE sel = Sel();
    bool wasPrint = printView;
    printView = v == 1;
    wrapWindow = v == 2;
    if (printView) {
      if (!pv) CreatePageView();
      PvRefresh();
      // show the page with the caret
      int pw, ph, gap;
      PvMetrics(pw, ph, gap);
      pvY = pvPages ? pvPages->PageOfCp(sel.cpMin) * (ph + gap) : 0;
    }
    ApplyLayout();
    UpdatePageChecks();
    if (printView) { PvClamp(); SetFocus(pv); InvalidateRect(pv, nullptr, FALSE); }
    else {
      SetFocus(re);
      if (wasPrint) SendMessageW(re, EM_SCROLLCARET, 0, 0);
    }
  }
  void PvMetrics(int& pw, int& ph, int& gap) {
    int dpi = Dpi(hwnd);
    pw = MulDiv(MulDiv(settings.pageW, dpi, 1440), zoom, 100);
    ph = MulDiv(MulDiv(settings.pageH, dpi, 1440), zoom, 100);
    gap = Sc(hwnd, 20);
  }
  void PvFreeCache() {
    for (auto b : pvCache) if (b) DeleteObject(b);
    pvCache.clear();
  }
  void PvEnsure() {
    if (!pvPages || pvVer != docVer) {
      pvPages = std::make_unique<RePages>(this);
      HDC dc = GetDC(nullptr);
      pvPages->Paginate(dc);
      ReleaseDC(nullptr, dc);
      pvVer = docVer;
      PvFreeCache();
    }
    if (pvZoomCached != zoom) { PvFreeCache(); pvZoomCached = zoom; }
    if ((int)pvCache.size() != pvPages->PageCount()) { PvFreeCache(); pvCache.assign(pvPages->PageCount(), nullptr); }
  }
  void PvRefresh() {
    if (!pv) return;
    pvVer = 0;
    PvEnsure();
    PvClamp();
    InvalidateRect(pv, nullptr, FALSE);
  }
  int PvTotalH() {
    int pw, ph, gap;
    PvMetrics(pw, ph, gap);
    int n = pvPages ? pvPages->PageCount() : 1;
    return gap + n * (ph + gap);
  }
  void PvClamp() {
    if (!pv) return;
    RECT rc;
    GetClientRect(pv, &rc);
    int total = PvTotalH();
    pvY = std::max(0, std::min(pvY, total - (int)rc.bottom));
    SCROLLINFO si = {sizeof(si), SIF_ALL};
    si.nMin = 0;
    si.nMax = total - 1;
    si.nPage = rc.bottom;
    si.nPos = pvY;
    SetScrollInfo(pv, SB_VERT, &si, TRUE);
  }
  HBITMAP PvPage(int i) {
    PvEnsure();
    if (i < 0 || i >= (int)pvCache.size()) return nullptr;
    if (pvCache[i]) return pvCache[i];
    int pw, ph, gap;
    PvMetrics(pw, ph, gap);
    HDC sdc = GetDC(nullptr);
    int sdpi = GetDeviceCaps(sdc, LOGPIXELSX);
    HDC m = CreateCompatibleDC(sdc);
    HBITMAP b = CreateCompatibleBitmap(sdc, pw, ph);
    HGDIOBJ old = SelectObject(m, b);
    RECT all = {0, 0, pw, ph};
    FillRect(m, &all, (HBRUSH)GetStockObject(WHITE_BRUSH));
    SetGraphicsMode(m, GM_ADVANCED);
    float z = zoom / 100.0f * Dpi(hwnd) / sdpi;
    XFORM xf = {z, 0, 0, z, 0, 0};
    SetWorldTransform(m, &xf);
    RECT page = {0, 0, MulDiv(settings.pageW, sdpi, 1440), MulDiv(settings.pageH, sdpi, 1440)};
    pvPages->RenderPage(m, i, page);
    ModifyWorldTransform(m, nullptr, MWT_IDENTITY);
    // text-area corner marks, as in the usual print layout
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(190, 190, 190));
    HGDIOBJ op = SelectObject(m, pen);
    auto tx = [&](int tw) { return MulDiv(tw, pw, settings.pageW); };
    auto ty = [&](int tw) { return MulDiv(tw, ph, settings.pageH); };
    int L = tx(settings.marL), R = tx(settings.pageW - settings.marR), T = ty(settings.marT), B = ty(settings.pageH - settings.marB);
    int k = Sc(hwnd, 12);
    POINT marks[4][3] = {{{L - k, T}, {L, T}, {L, T - k}}, {{R + k, T}, {R, T}, {R, T - k}}, {{L - k, B}, {L, B}, {L, B + k}}, {{R + k, B}, {R, B}, {R, B + k}}};
    for (auto& mk : marks) Polyline(m, mk, 3);
    SelectObject(m, op);
    DeleteObject(pen);
    SelectObject(m, old);
    DeleteDC(m);
    ReleaseDC(nullptr, sdc);
    pvCache[i] = b;
    return b;
  }
  int PvPageX(int cw, int pw, int gap) { return std::max(gap, (cw - pw) / 2); }
  void PvPaint(HDC hdc) {
    RECT rc;
    GetClientRect(pv, &rc);
    HDC m = CreateCompatibleDC(hdc);
    HBITMAP bb = CreateCompatibleBitmap(hdc, std::max<int>(1, rc.right), std::max<int>(1, rc.bottom));
    HGDIOBJ old = SelectObject(m, bb);
    FillSolid(m, rc, IsDarkTheme() ? RGB(48, 48, 48) : RGB(230, 230, 230));
    PvEnsure();
    int pw, ph, gap;
    PvMetrics(pw, ph, gap);
    int x = PvPageX(rc.right, pw, gap);
    int n = pvPages->PageCount();
    int firstVis = std::max(0, (pvY - gap) / (ph + gap));
    for (int i = firstVis; i < n; i++) {
      int y = gap + i * (ph + gap) - pvY;
      if (y > rc.bottom) break;
      RECT sh = {x + 3, y + 3, x + pw + 3, y + ph + 3};
      FillSolid(m, sh, IsDarkTheme() ? RGB(20, 20, 20) : RGB(180, 180, 180));
      HBITMAP pb = PvPage(i);
      HDC pdc = CreateCompatibleDC(m);
      HGDIOBJ po = SelectObject(pdc, pb);
      BitBlt(m, x, y, pw, ph, pdc, 0, 0, SRCCOPY);
      SelectObject(pdc, po);
      DeleteDC(pdc);
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, m, 0, 0, SRCCOPY);
    SelectObject(m, old);
    DeleteObject(bb);
    DeleteDC(m);
  }
  // Maps a point of the page view to a character position (through the Draft layout, which
  // wraps lines at the same width) and continues editing there.
  void PvEditAt(int x, int y) {
    PvEnsure();
    RECT rc;
    GetClientRect(pv, &rc);
    int pw, ph, gap;
    PvMetrics(pw, ph, gap);
    int py = y + pvY - gap;
    int page = std::max(0, std::min(pvPages->PageCount() - 1, py / (ph + gap)));
    double tw = (double)settings.pageW / pw;
    int ty = (int)((py - page * (ph + gap)) * tw), tx = (int)((x - PvPageX(rc.right, pw, gap)) * tw);
    const RePages::Seg* best = nullptr;
    int ncol = std::max(1, settings.cols);
    int col = std::max(0, std::min(ncol - 1, (tx - settings.marL) / std::max(1, pvPages->ColW() + settings.colSpace)));
    for (auto& s : pvPages->segs) {
      if (s.page != page) continue;
      if (!best) best = &s;
      if (s.col < col || (s.col == col && s.top <= ty)) best = &s;
    }
    SetView(0);
    if (!best) return;
    SetSel(best->cp, best->cp);
    SendMessageW(re, EM_SCROLLCARET, 0, 0);
    POINTL p0 = {};
    SendMessageW(re, EM_POSFROMCHAR, (WPARAM)&p0, best->cp);
    RECT er;
    SendMessageW(re, EM_GETRECT, 0, (LPARAM)&er);
    double s = Dpi(hwnd) / 1440.0 * zoom / 100.0;
    POINTL t = {er.left + (LONG)((tx - pvPages->ColX(best->col)) * s), p0.y + (LONG)((ty - best->top) * s)};
    RECT cr;
    GetClientRect(re, &cr);
    if (t.y > cr.bottom - 4) {
      // target below the visible part: scroll so that the segment start is at the top
      POINT sp;
      SendMessageW(re, EM_GETSCROLLPOS, 0, (LPARAM)&sp);
      sp.y += p0.y - er.top;
      SendMessageW(re, EM_SETSCROLLPOS, 0, (LPARAM)&sp);
      SendMessageW(re, EM_POSFROMCHAR, (WPARAM)&p0, best->cp);
      t.y = p0.y + (LONG)((ty - best->top) * s);
    }
    LONG cp = (LONG)SendMessageW(re, EM_CHARFROMPOS, 0, (LPARAM)&t);
    if (cp < best->cp) cp = best->cp;
    SetSel(cp, cp);
    SendMessageW(re, EM_SCROLLCARET, 0, 0);
  }
  void CreatePageView() {
    pv = CreateWindowExW(0, kPageViewClass, L"", WS_CHILD | WS_VSCROLL | WS_CLIPSIBLINGS, 0, 0, 10, 10, hwnd, (HMENU)2, GetModuleHandleW(nullptr), this);
    ThemeScrollbars(pv);
  }
  static LRESULT CALLBACK PvProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    WriterWnd* w = (WriterWnd*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
      w = (WriterWnd*)((CREATESTRUCTW*)lp)->lpCreateParams;
      SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w);
    }
    if (!w) return DefWindowProcW(h, m, wp, lp);
    switch (m) {
      case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        w->PvPaint(dc);
        EndPaint(h, &ps);
        return 0;
      }
      case WM_ERASEBKGND: return 1;
      case WM_SIZE: w->PvClamp(); InvalidateRect(h, nullptr, FALSE); return 0;
      case WM_VSCROLL: {
        SCROLLINFO si = {sizeof(si), SIF_ALL};
        GetScrollInfo(h, SB_VERT, &si);
        int line = Sc(h, 40);
        switch (LOWORD(wp)) {
          case SB_LINEUP: w->pvY -= line; break;
          case SB_LINEDOWN: w->pvY += line; break;
          case SB_PAGEUP: w->pvY -= si.nPage; break;
          case SB_PAGEDOWN: w->pvY += si.nPage; break;
          case SB_THUMBTRACK: case SB_THUMBPOSITION: w->pvY = si.nTrackPos; break;
          case SB_TOP: w->pvY = 0; break;
          case SB_BOTTOM: w->pvY = 1 << 30; break;
        }
        w->PvClamp();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
      }
      case WM_MOUSEWHEEL:
        if (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) { SendMessageW(w->hwnd, WM_COMMAND, GET_WHEEL_DELTA_WPARAM(wp) > 0 ? CMD_ZOOMIN : CMD_ZOOMOUT, 0); return 0; }
        w->pvY -= GET_WHEEL_DELTA_WPARAM(wp) * Sc(h, 120) / WHEEL_DELTA;
        w->PvClamp();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
      case WM_KEYDOWN: {
        RECT rc;
        GetClientRect(h, &rc);
        int step = 0;
        switch (wp) {
          case VK_UP: step = -Sc(h, 40); break;
          case VK_DOWN: step = Sc(h, 40); break;
          case VK_PRIOR: step = -rc.bottom; break;
          case VK_NEXT: step = rc.bottom; break;
          case VK_HOME: w->pvY = 0; break;
          case VK_END: w->pvY = 1 << 30; break;
          case VK_RETURN: case VK_F2: w->SetView(0); return 0;
        }
        w->pvY += step;
        w->PvClamp();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
      }
      case WM_CHAR:
        if (wp >= 32) { w->SetView(0); SendMessageW(w->re, WM_CHAR, wp, lp); }
        return 0;
      case WM_LBUTTONDOWN: SetFocus(h); return 0;
      case WM_LBUTTONDBLCLK: w->PvEditAt(GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp)); return 0;
      case WM_SETCURSOR: SetCursor(LoadCursor(nullptr, IDC_IBEAM)); return TRUE;
    }
    return DefWindowProcW(h, m, wp, lp);
  }
  static int GET_X_LPARAM_(LPARAM lp) { return (int)(short)LOWORD(lp); }
  static int GET_Y_LPARAM_(LPARAM lp) { return (int)(short)HIWORD(lp); }

  // ======================= comments pane =======================
  void PaneRefresh() {
    if (pane) InvalidateRect(pane, nullptr, FALSE);
  }
  static std::wstring ShortDate(const std::wstring& iso) {
    if (iso.size() < 10) return iso;
    std::wstring s = iso.substr(0, 10);
    if (iso.size() >= 16) s += L" " + iso.substr(11, 5);
    return s;
  }
  void PanePaint(HDC hdc) {
    RECT rc;
    GetClientRect(pane, &rc);
    HDC m = CreateCompatibleDC(hdc);
    HBITMAP bb = CreateCompatibleBitmap(hdc, std::max<int>(1, rc.right), std::max<int>(1, rc.bottom));
    HGDIOBJ old = SelectObject(m, bb);
    const Palette& P = Pal();
    FillSolid(m, rc, P.chrome);
    RECT edge = {0, 0, 1, rc.bottom};
    FillSolid(m, edge, P.separator);
    int dpi = Dpi(hwnd);
    HFONT f = UiFont(dpi, 9), fb = UiFont(dpi, 9, true), ft = UiFont(dpi, 11, true), fs = UiFont(dpi, 8);
    SetBkMode(m, TRANSPARENT);
    HGDIOBJ of = SelectObject(m, ft);
    SetTextColor(m, P.text);
    RECT tr0 = {Sc(hwnd, 14), Sc(hwnd, 10), rc.right - Sc(hwnd, 8), Sc(hwnd, 36)};
    auto ids = CommentOrder();
    std::wstring title = Fmt(tr(L"Comments (%d)", L"批注 (%d)"), (int)ids.size());
    DrawTextW(m, title.c_str(), -1, &tr0, DT_SINGLELINE | DT_VCENTER);
    int y = Sc(hwnd, 44) - paneY;
    paneItems.clear();
    int pad = Sc(hwnd, 10), x0 = Sc(hwnd, 10), x1 = rc.right - Sc(hwnd, 10);
    if (ids.empty()) {
      SelectObject(m, f);
      SetTextColor(m, P.textDim);
      RECT r = {x0 + pad, y, x1 - pad, y + Sc(hwnd, 80)};
      DrawTextW(m, tr(L"No comments. Select text and choose Review > New Comment (Ctrl+Alt+M).", L"没有批注。选择文本后单击“审阅 > 新建批注”（Ctrl+Alt+M）。"), -1, &r, DT_WORDBREAK);
    }
    for (int id : ids) {
      const Comment* c = CommentById(id);
      std::wstring body = ParasText(c->paras);
      if (body.empty()) body = tr(L"(empty)", L"（空）");
      SelectObject(m, f);
      RECT meas = {x0 + pad, 0, x1 - pad, 0};
      DrawTextW(m, body.c_str(), -1, &meas, DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
      int hBody = meas.bottom - meas.top;
      int hCard = pad + Sc(hwnd, 18) + Sc(hwnd, 16) + hBody + pad;
      RECT card = {x0, y, x1, y + hCard};
      bool sel = id == paneSel;
      FillRound(m, card, Sc(hwnd, 6), P.panel, sel ? AccentColor(1) : P.panelBorder);
      if (sel) { RECT bar = {x0, y + Sc(hwnd, 4), x0 + Sc(hwnd, 3), y + hCard - Sc(hwnd, 4)}; FillSolid(m, bar, AccentColor(1)); }
      SelectObject(m, fb);
      SetTextColor(m, P.text);
      RECT ra = {x0 + pad, y + pad, x1 - pad, y + pad + Sc(hwnd, 18)};
      DrawTextW(m, (c->author.empty() ? tr(L"Author", L"作者") : c->author.c_str()), -1, &ra, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
      SelectObject(m, fs);
      SetTextColor(m, P.textDim);
      RECT rd = {x0 + pad, y + pad + Sc(hwnd, 18), x1 - pad, y + pad + Sc(hwnd, 34)};
      DrawTextW(m, ShortDate(c->date).c_str(), -1, &rd, DT_SINGLELINE | DT_NOPREFIX);
      SelectObject(m, f);
      SetTextColor(m, P.text);
      RECT rb2 = {x0 + pad, y + pad + Sc(hwnd, 34), x1 - pad, y + hCard - pad};
      DrawTextW(m, body.c_str(), -1, &rb2, DT_WORDBREAK | DT_NOPREFIX);
      paneItems.push_back({id, card});
      y += hCard + Sc(hwnd, 8);
    }
    SelectObject(m, of);
    for (HFONT x : {f, fb, ft, fs}) DeleteObject(x);
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, m, 0, 0, SRCCOPY);
    SelectObject(m, old);
    DeleteObject(bb);
    DeleteDC(m);
  }
  int PaneHit(int x, int y) {
    for (auto& it : paneItems) if (x >= it.rc.left && x < it.rc.right && y >= it.rc.top && y < it.rc.bottom) return it.id;
    return -1;
  }
  static LRESULT CALLBACK PaneProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    WriterWnd* w = (WriterWnd*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
      w = (WriterWnd*)((CREATESTRUCTW*)lp)->lpCreateParams;
      SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w);
    }
    if (!w) return DefWindowProcW(h, m, wp, lp);
    switch (m) {
      case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        w->PanePaint(dc);
        EndPaint(h, &ps);
        return 0;
      }
      case WM_ERASEBKGND: return 1;
      case WM_SIZE: InvalidateRect(h, nullptr, FALSE); return 0;
      case WM_LBUTTONDOWN: {
        int id = w->PaneHit(GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp));
        if (id >= 0) w->SelectComment(id);
        return 0;
      }
      case WM_LBUTTONDBLCLK: {
        int id = w->PaneHit(GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp));
        if (id >= 0) w->EditComment(id);
        return 0;
      }
      case WM_RBUTTONUP: {
        int id = w->PaneHit(GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp));
        if (id >= 0) w->SelectComment(id);
        HMENU mm = CreatePopupMenu();
        if (id >= 0) {
          AppendMenuW(mm, MF_STRING, W_EDIT_COMMENT, tr(L"Edit Comment...", L"编辑批注..."));
          AppendMenuW(mm, MF_STRING, W_DEL_COMMENT, tr(L"Delete Comment", L"删除批注"));
          AppendMenuW(mm, MF_SEPARATOR, 0, nullptr);
        }
        AppendMenuW(mm, MF_STRING, W_INS_COMMENT, tr(L"New Comment", L"新建批注"));
        AppendMenuW(mm, MF_STRING, W_DEL_ALL_COMMENTS, tr(L"Delete All Comments", L"删除所有批注"));
        AppendMenuW(mm, MF_STRING, W_COMMENTS_PANE, tr(L"Hide Comments Pane", L"隐藏批注窗格"));
        POINT pt = {GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp)};
        ClientToScreen(h, &pt);
        AllowDarkMode(w->hwnd);
        int cmd = TrackPopupMenu(mm, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, w->hwnd, nullptr);
        DestroyMenu(mm);
        if (cmd) w->Command(cmd, 0, nullptr);
        return 0;
      }
      case WM_MOUSEWHEEL:
        w->paneY = std::max(0, w->paneY - GET_WHEEL_DELTA_WPARAM(wp) * Sc(h, 60) / WHEEL_DELTA);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
  }

  // ======================= RichEdit hooks =======================
  static LRESULT CALLBACK ReSub(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) {
    WriterWnd* w = (WriterWnd*)ref;
    LRESULT r = 0;
    if (w && w->ReHook(h, m, wp, lp, r)) return r;
    return DefSubclassProc(h, m, wp, lp);
  }
  bool ReHook(HWND h, UINT m, WPARAM wp, LPARAM lp, LRESULT& r) {
    if (inEdit) return false;
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    switch (m) {
      case WM_PAINT:
        r = DefSubclassProc(h, m, wp, lp);
        DrawSquiggles();
        return true;
      case WM_CHAR:
        if (tracking && (wp == 8 || wp == 127)) return r = 0, true;  // handled on WM_KEYDOWN
        if (wp >= 32 || wp == L'\r' || wp == L'\t') {
          BeforeChar();
          r = DefSubclassProc(h, m, wp, lp);
          AfterChar();
          return true;
        }
        return false;
      case WM_KEYDOWN:
        if (wp == VK_ESCAPE && painterOn) { painterOn = false; rb.SetChecked(W_PAINTER, false); return r = 0, true; }
        if (tracking && (wp == VK_BACK || wp == VK_DELETE) && GetKeyState(VK_SHIFT) >= 0) { TrackedDelete(wp == VK_BACK, ctrl); return r = 0, true; }
        if (wp == VK_APPS || (wp == VK_F10 && GetKeyState(VK_SHIFT) < 0)) {
          POINTL pt = {};
          SendMessageW(h, EM_POSFROMCHAR, (WPARAM)&pt, Sel().cpMax);
          POINT sp = {pt.x, pt.y + Sc(hwnd, 18)};
          ClientToScreen(h, &sp);
          ContextMenu(sp, false);
          return r = 0, true;
        }
        return false;
      case WM_CUT:
        if (!tracking) return false;
        SendMessageW(h, WM_COPY, 0, 0);
        {
          CHARRANGE s = Sel();
          if (s.cpMax > s.cpMin) { DeleteTracked(s.cpMin, s.cpMax); SetSel(s.cpMin, s.cpMin); Modified(); }
        }
        return r = 0, true;
      case WM_PASTE:
      case EM_PASTESPECIAL:
        if (!tracking) return false;
        {
          CHARRANGE s = Sel();
          LONG at = s.cpMin;
          if (s.cpMax > s.cpMin) at = DeleteTracked(s.cpMin, s.cpMax);
          SetSel(at, at);
          inEdit = true;
          r = DefSubclassProc(h, m, wp, lp);
          inEdit = false;
          MarkInserted(at, Sel().cpMax);
          Modified();
        }
        return true;
      case WM_CONTEXTMENU: {
        POINT sp = {GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp)};
        if (sp.x == -1 && sp.y == -1) {
          POINTL pt = {};
          SendMessageW(h, EM_POSFROMCHAR, (WPARAM)&pt, Sel().cpMax);
          sp = {pt.x, pt.y + Sc(hwnd, 18)};
          ClientToScreen(h, &sp);
        }
        ContextMenu(sp, false);
        return r = 0, true;
      }
      case WM_LBUTTONUP:
        if (painterOn) {
          r = DefSubclassProc(h, m, wp, lp);
          ApplyPainter();
          return true;
        }
        return false;
      case WM_SETCURSOR:
        if (painterOn && LOWORD(lp) == HTCLIENT) { SetCursor(LoadCursor(nullptr, IDC_CROSS)); return r = TRUE, true; }
        return false;
    }
    return false;
  }
  // Clicks on footnote references and commented text.
  void OnLink(ENLINK* el) {
    if (el->msg != WM_LBUTTONDBLCLK && el->msg != WM_LBUTTONUP) return;
    std::wstring raw = GetReText(re, true);
    LONG at = std::min<LONG>(el->chrg.cpMax, (LONG)raw.size());
    size_t k = raw.rfind(L"HYPERLINK \"qcsd:", at > 0 ? at - 1 : 0);
    if (k == std::wstring::npos) return;
    size_t q = raw.find(L'"', k + 11);
    if (q == std::wstring::npos) return;
    std::wstring target = raw.substr(k + 11, q - k - 11);
    int fn = QcsdLinkId(target, L"fn"), cm = QcsdLinkId(target, L"cm");
    if (el->msg == WM_LBUTTONDBLCLK) {
      if (fn >= 0) EditFootnote(fn);
      else if (cm >= 0) EditComment(cm);
    } else if (cm >= 0) {
      paneSel = cm;
      if (!paneOn) { paneOn = true; rb.SetChecked(W_COMMENTS_PANE, true); Resize(); }
      PaneRefresh();
    }
  }

  void BuildRibbon() {
    const RbMenu spacing = {{W_LS10, L"1.0"}, {W_LS115, L"1.15"}, {W_LS15, L"1.5"}, {W_LS20, L"2.0"}};
    // ---- Home
    rb.Tab(tr(L"Home", L"开始"));
    rb.Group(tr(L"Clipboard", L"剪贴板"));
    rb.Large(CMD_PASTE, L"\uE77F", tr(L"Paste", L"粘贴"), tr(L"Paste from the clipboard", L"从剪贴板粘贴"), RB_SPLIT,
             {{CMD_PASTE, tr(L"Paste", L"粘贴")}, {W_PASTE_TEXT, tr(L"Paste as Plain Text", L"粘贴为纯文本")}});
    rb.Small(CMD_CUT, L"\uE8C6", tr(L"Cut", L"剪切"));
    rb.Small(CMD_COPY, L"\uE8C8", tr(L"Copy", L"复制"));
    rb.Small(W_PASTE_TEXT, L"\uE8C1", tr(L"Paste Text", L"粘贴文本"), tr(L"Paste as plain text", L"粘贴为纯文本"));
    rb.Small(W_PAINTER, L"\uE771", tr(L"Format Painter", L"格式刷"), tr(L"Copy the formatting of the selection, then click or select text to apply it (Esc cancels)", L"复制所选内容的格式，然后单击或选择文本以应用（Esc 取消）"));
    rb.Group(tr(L"Font", L"字体"));
    fontCombo = rb.Combo(W_FONT, 150, true, tr(L"Font", L"字体"));
    sizeCombo = rb.Combo(W_SIZE, 56, true, tr(L"Font size", L"字号"));
    const wchar_t* sizes[] = {L"8", L"9", L"10", L"10.5", L"11", L"12", L"14", L"16", L"18", L"20", L"22", L"24", L"26", L"28", L"36", L"48", L"72"};
    for (auto s : sizes) SendMessageW(sizeCombo, CB_ADDSTRING, 0, (LPARAM)s);
    HDC dc = GetDC(hwnd);
    LOGFONTW lf = {};
    lf.lfCharSet = DEFAULT_CHARSET;
    EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW* l, const TEXTMETRICW*, DWORD, LPARAM p) -> int {
      if (l->lfFaceName[0] != L'@' && SendMessageW((HWND)p, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)l->lfFaceName) == CB_ERR)
        SendMessageW((HWND)p, CB_ADDSTRING, 0, (LPARAM)l->lfFaceName);
      return 1;
    }, (LPARAM)fontCombo, 0);
    ReleaseDC(hwnd, dc);
    rb.Icon(W_GROW, L"\uE8E8", tr(L"Increase Font Size", L"增大字号"));
    rb.Icon(W_SHRINK, L"\uE8E7", tr(L"Decrease Font Size", L"减小字号"));
    rb.Row();
    rb.Icon(W_BOLD, L"B", tr(L"Bold", L"加粗"), RB_TEXT | RB_BOLD);
    rb.Icon(W_ITALIC, L"I", tr(L"Italic", L"倾斜"), RB_TEXT | RB_ITALIC);
    rb.Icon(W_UNDER, L"U", tr(L"Underline", L"下划线"), RB_TEXT | RB_UNDER);
    rb.Icon(W_STRIKE, L"abc", tr(L"Strikethrough", L"删除线"), RB_TEXT | RB_STRIKE);
    rb.Icon(W_SUPER, L"x\u00B2", tr(L"Superscript", L"上标"), RB_TEXT);
    rb.Icon(W_SUB, L"x\u2082", tr(L"Subscript", L"下标"), RB_TEXT);
    rb.ColorSplit(W_COLOR, W_COLOR + 500, L"\uE8D3", tr(L"Font Color", L"字体颜色"), &fontColor);
    rb.ColorSplit(W_HILITE, W_HILITE + 500, L"\uE7E6", tr(L"Text Highlight Color", L"突出显示"), &hiliteColor,
                  {{W_HILITE + 501, tr(L"No Highlight", L"无突出显示")}});
    rb.Row();
    rb.Icon(W_FONTDLG, L"\uE8D2", tr(L"Font Settings...", L"字体设置..."));
    rb.Icon(W_CLEARFMT, L"\uE75C", tr(L"Clear Formatting", L"清除格式"));
    rb.Group(tr(L"Paragraph", L"段落"));
    rb.Icon(W_BULLET, L"\uE8FD", tr(L"Bullets", L"项目符号"));
    rb.Icon(W_NUMBER, L"1.", tr(L"Numbering", L"编号"), RB_TEXT);
    rb.Icon(W_OUTDENT, L"\uE72B", tr(L"Decrease Indent", L"减少缩进"));
    rb.Icon(W_INDENT, L"\uE72A", tr(L"Increase Indent", L"增加缩进"));
    rb.Icon(0, L"\u2195", tr(L"Line Spacing", L"行距"), RB_SYMBOL, spacing);
    rb.Row();
    rb.Icon(W_ALEFT, L"\uE8E4", tr(L"Align Left", L"左对齐"));
    rb.Icon(W_ACENTER, L"\uE8E3", tr(L"Center", L"居中"));
    rb.Icon(W_ARIGHT, L"\uE8E2", tr(L"Align Right", L"右对齐"));
    rb.Icon(W_AJUST, L"\uE700", tr(L"Justify", L"两端对齐"));
    rb.Icon(W_PARADLG, L"\uE8D2", tr(L"Paragraph Settings...", L"段落设置..."));
    rb.Group(tr(L"Styles", L"样式"));
    styleCombo = rb.Combo(W_STYLE, 112, false, tr(L"Paragraph style", L"段落样式"));
    const wchar_t* styles[] = {tr(L"Normal", L"正文"), tr(L"Title", L"标题"), tr(L"Heading 1", L"标题 1"), tr(L"Heading 2", L"标题 2"), tr(L"Heading 3", L"标题 3")};
    for (auto s : styles) SendMessageW(styleCombo, CB_ADDSTRING, 0, (LPARAM)s);
    rb.Group(tr(L"Editing", L"编辑"));
    rb.Small(CMD_FIND, L"\uE721", tr(L"Find", L"查找"));
    rb.Small(CMD_REPLACE, L"\uE8AB", tr(L"Replace", L"替换"));
    rb.Small(CMD_SELALL, L"\uE8B3", tr(L"Select All", L"全选"));
    // ---- Insert
    rb.Tab(tr(L"Insert", L"插入"));
    rb.Group(tr(L"Pages", L"页面"));
    rb.Large(W_INS_PAGEBREAK, L"\uE7C3", tr(L"Page Break", L"分页符"), tr(L"Start the next page at the cursor", L"在光标处开始新的一页"));
    rb.Group(tr(L"Tables", L"表格"));
    rb.Large(W_INS_TABLE, L"\uF0E2", tr(L"Table", L"表格"), tr(L"Insert a table", L"插入表格"));
    rb.Group(tr(L"Illustrations", L"插图"));
    rb.Large(W_INS_IMAGE, L"\uEB9F", tr(L"Picture", L"图片"), tr(L"Insert a picture from a file", L"从文件插入图片"));
    rb.Group(tr(L"Comments", L"批注"));
    rb.Large(W_INS_COMMENT, L"\uE90A", tr(L"Comment", L"批注"), tr(L"Add a comment to the selection", L"为所选内容添加批注"));
    rb.Group(tr(L"Header & Footer", L"页眉和页脚"));
    rb.Large(W_HEADER, L"\uE8A1", tr(L"Header", L"页眉"), tr(L"Edit the page header (also first-page header)", L"编辑页眉（包括首页页眉）"));
    rb.Large(W_FOOTER, L"\uE8A1", tr(L"Footer", L"页脚"), tr(L"Edit the page footer", L"编辑页脚"));
    rb.Large(0, L"#", tr(L"Page Number", L"页码"), tr(L"Insert page numbers", L"插入页码"), RB_SYMBOL,
             {{W_PAGENUM_BC, tr(L"Bottom of Page, Centered", L"页面底端，居中")}, {W_PAGENUM_BR, tr(L"Bottom of Page, Right", L"页面底端，右侧")},
              {W_PAGENUM_TR, tr(L"Top of Page, Right", L"页面顶端，右侧")}, {W_PAGENUM_XY, tr(L"Page X of Y (bottom)", L"第 X 页，共 Y 页（底端）")},
              {0, L""}, {W_PAGENUM_NONE, tr(L"Remove Page Numbers", L"删除页码")}});
    rb.Group(tr(L"Text", L"文本"));
    rb.Large(W_INS_DATE, L"\uE787", tr(L"Date & Time", L"日期和时间"), tr(L"Insert the current date and time", L"插入当前日期和时间"));
    // ---- Layout
    rb.Tab(tr(L"Layout", L"布局"));
    rb.Group(tr(L"Page Setup", L"页面设置"));
    rb.Large(0, L"\uE7C3", tr(L"Size", L"纸张大小"), tr(L"Paper size", L"纸张大小"), 0,
             {{W_PAPER_A4, L"A4 (210 x 297 mm)"}, {W_PAPER_LETTER, L"Letter (8.5 x 11 in)"}, {W_PAPER_A5, L"A5 (148 x 210 mm)"}, {W_PAPER_B5, L"B5 (182 x 257 mm)"}});
    rb.Large(0, L"\uE7AD", tr(L"Orientation", L"纸张方向"), tr(L"Portrait or landscape pages", L"纵向或横向页面"), 0,
             {{W_PORTRAIT, tr(L"Portrait", L"纵向")}, {W_LANDSCAPE, tr(L"Landscape", L"横向")}});
    rb.Large(0, L"\uE740", tr(L"Margins", L"页边距"), tr(L"Page margins", L"页边距"), 0,
             {{W_MARGIN_NORMAL, tr(L"Normal (2.54 cm)", L"普通 (2.54 厘米)")}, {W_MARGIN_NARROW, tr(L"Narrow (1.27 cm)", L"窄 (1.27 厘米)")},
              {W_MARGIN_WIDE, tr(L"Wide (5.08 cm)", L"宽 (5.08 厘米)")}});
    rb.Large(0, L"\uE8A9", tr(L"Columns", L"栏"), tr(L"Newspaper columns (Print Layout, print and PDF)", L"分栏（页面视图、打印和 PDF）"), 0,
             {{W_COLS1, tr(L"One", L"一栏")}, {W_COLS2, tr(L"Two", L"两栏")}, {W_COLS3, tr(L"Three", L"三栏")}, {0, L""}, {W_COLSDLG, tr(L"More Columns...", L"更多分栏...")}});
    rb.Group(tr(L"Paragraph", L"段落"));
    rb.Small(W_INDENT, L"\uE72A", tr(L"Increase Indent", L"增加缩进"));
    rb.Small(W_OUTDENT, L"\uE72B", tr(L"Decrease Indent", L"减少缩进"));
    rb.Small(0, L"\u2195", tr(L"Line Spacing", L"行距"), nullptr, RB_SYMBOL, spacing);
    rb.Small(0, L"\u2191", tr(L"Spacing Before", L"段前间距"), nullptr, RB_SYMBOL, {{W_SB0, L"0 pt"}, {W_SB6, L"6 pt"}, {W_SB12, L"12 pt"}});
    rb.Small(0, L"\u2193", tr(L"Spacing After", L"段后间距"), nullptr, RB_SYMBOL, {{W_SA0, L"0 pt"}, {W_SA6, L"6 pt"}, {W_SA12, L"12 pt"}});
    rb.Small(W_PARADLG, L"\uE8D2", tr(L"Paragraph...", L"段落..."), tr(L"Indents, spacing and alignment", L"缩进、间距和对齐方式"));
    // ---- References
    rb.Tab(tr(L"References", L"引用"));
    rb.Group(tr(L"Table of Contents", L"目录"));
    rb.Large(W_INS_TOC, L"\uE8FD", tr(L"Table of Contents", L"目录"), tr(L"Insert a table of contents built from Heading 1-3 (saved as a DOCX TOC field)", L"根据标题 1-3 插入目录（保存为 DOCX 目录域）"), RB_SPLIT,
             {{W_INS_TOC, tr(L"Insert Table of Contents", L"插入目录")}, {W_UPDATE_TOC, tr(L"Update Table", L"更新目录")}, {0, L""}, {W_REMOVE_TOC, tr(L"Remove Table of Contents", L"删除目录")}});
    rb.Small(W_UPDATE_TOC, L"\uE72C", tr(L"Update Table", L"更新目录"), tr(L"Refresh entries and page numbers", L"刷新目录项和页码"));
    rb.Group(tr(L"Footnotes", L"脚注"));
    rb.Large(W_INS_FOOTNOTE, L"\uE8C9", tr(L"Insert Footnote", L"插入脚注"), tr(L"Add a numbered note at the bottom of the page", L"在页面底端添加编号注释"));
    rb.Small(W_NEXT_FOOTNOTE, L"\uE74B", tr(L"Next Footnote", L"下一条脚注"));
    rb.Small(W_EDIT_FOOTNOTE, L"\uE70F", tr(L"Edit Footnote", L"编辑脚注"), tr(L"Edit the footnote at the cursor (or double-click its number)", L"编辑光标处的脚注（或双击脚注编号）"));
    // ---- Review
    rb.Tab(tr(L"Review", L"审阅"));
    rb.Group(tr(L"Proofing", L"校对"));
    rb.Large(W_SPELL_NEXT, L"\uF87B", tr(L"Spelling", L"拼写检查"), tr(L"Find the next misspelled word", L"查找下一个拼写错误"));
    rb.Small(W_SPELL, L"\uE8FB", tr(L"Check While Typing", L"键入时检查"), tr(L"Red wavy underlines for misspelled words", L"用红色波浪线标出拼写错误"));
    rb.Small(W_WORDCOUNT, L"\uE8EF", tr(L"Word Count", L"字数统计"), tr(L"Words, characters and pages", L"字数、字符数和页数"));
    rb.Group(tr(L"Comments", L"批注"));
    rb.Large(W_INS_COMMENT, L"\uE90A", tr(L"New Comment", L"新建批注"));
    rb.Small(W_DEL_COMMENT, L"\uE74D", tr(L"Delete", L"删除"), tr(L"Delete the selected comment", L"删除所选批注"), 0,
             {{W_DEL_COMMENT, tr(L"Delete", L"删除")}, {W_DEL_ALL_COMMENTS, tr(L"Delete All Comments", L"删除所有批注")}});
    rb.Small(W_PREV_COMMENT, L"\uE76B", tr(L"Previous", L"上一条"));
    rb.Small(W_NEXT_COMMENT, L"\uE76C", tr(L"Next", L"下一条"));
    rb.Large(W_COMMENTS_PANE, L"\uE8BD", tr(L"Show Comments", L"显示批注"), tr(L"Comments pane at the right", L"右侧批注窗格"));
    rb.Group(tr(L"Tracking", L"修订"));
    rb.Large(W_TRACK, L"\uE70F", tr(L"Track Changes", L"修订"), tr(L"Record insertions and deletions", L"记录插入和删除"));
    rb.Group(tr(L"Changes", L"更改"));
    rb.Large(W_ACCEPT, L"\uE8FB", tr(L"Accept", L"接受"), tr(L"Accept this change and move to the next", L"接受此修订并转到下一条"), RB_SPLIT,
             {{W_ACCEPT, tr(L"Accept and Move to Next", L"接受并移到下一条")}, {W_ACCEPT_ALL, tr(L"Accept All Changes", L"接受所有修订")}});
    rb.Large(W_REJECT, L"\uE711", tr(L"Reject", L"拒绝"), tr(L"Reject this change and move to the next", L"拒绝此修订并转到下一条"), RB_SPLIT,
             {{W_REJECT, tr(L"Reject and Move to Next", L"拒绝并移到下一条")}, {W_REJECT_ALL, tr(L"Reject All Changes", L"拒绝所有修订")}});
    rb.Small(W_PREV_CHANGE, L"\uE76B", tr(L"Previous", L"上一条"));
    rb.Small(W_NEXT_CHANGE, L"\uE76C", tr(L"Next", L"下一条"));
    rb.Group(tr(L"Find", L"查找"));
    rb.Large(CMD_FIND, L"\uE721", tr(L"Find", L"查找"));
    rb.Large(CMD_REPLACE, L"\uE8AB", tr(L"Replace", L"替换"));
    // ---- View
    rb.Tab(tr(L"View", L"视图"));
    rb.Group(tr(L"Views", L"视图"));
    rb.Large(W_VIEW_PRINT, L"\uE8A1", tr(L"Print Layout", L"页面视图"), tr(L"Pages with margins, headers, footers, footnotes and columns (double-click to edit)", L"显示页边距、页眉页脚、脚注和分栏的分页视图（双击编辑）"));
    rb.Large(W_VIEW_DRAFT, L"\uE8C4", tr(L"Draft", L"草稿"), tr(L"Continuous editing at page width", L"按页宽连续编辑"));
    rb.Large(W_WRAPWIN, L"\uE909", tr(L"Web Layout", L"Web 版式"), tr(L"Wrap text to the window", L"文本随窗口换行"));
    rb.Large(CMD_PREVIEW, L"\uE7C3", tr(L"Print Preview", L"打印预览"), tr(L"Show the paginated document as PDF", L"以 PDF 显示分页后的文档"));
    rb.Group(tr(L"Show", L"显示"));
    rb.Small(W_COMMENTS_PANE, L"\uE8BD", tr(L"Comments Pane", L"批注窗格"));
    rb.Group(tr(L"Zoom", L"缩放"));
    rb.Large(CMD_ZOOM100, L"\uE71E", L"100%", tr(L"Zoom to 100%", L"缩放到 100%"));
    rb.Small(CMD_ZOOMIN, L"\uE8A3", tr(L"Zoom In", L"放大"));
    rb.Small(CMD_ZOOMOUT, L"\uE71F", tr(L"Zoom Out", L"缩小"));
    frame.AddViewGroup();
    rb.SelectTab(0);
  }
  bool Create(bool show) {
    headless = !show;
    hwnd = CreateWindowExW(0, kWriterClass, L"QCOM-SmartDesk Writer", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                           CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, GetModuleHandleW(nullptr), this);
    if (!hwnd) return false;
    SetAppIcon(hwnd, 1);
    if (IsChinese()) { settings.defFont = L"Microsoft YaHei"; settings.defHalfPt = 21; }
    frame.Create(hwnd, DocKind::Writer, headless);
    frame.eraseBackground = false;
    frame.confirmClose = [this] { return ConfirmClose(); };
    frame.docPath = [this] { return path; };
    // shared services (services.h): AutoSave copies, recovery / templates, print preview, page setup
    frame.saveCopy = [this](const std::wstring& p) { return WriteFileBytes(p, WriteDocx(CurrentDoc())); };
    frame.adopt = [this](const std::wstring& p, bool dirty) { path = p; SendMessageW(re, EM_SETMODIFY, dirty, 0); UpdateTitle(); };
    frame.pages = [this]() -> PageSource* { return new RePages(this); };
    frame.pageSetup = [this](PageSetupInfo& ps, bool apply) {
      if (!apply) { ps.pageW = settings.pageW; ps.pageH = settings.pageH; ps.marL = settings.marL; ps.marR = settings.marR; ps.marT = settings.marT; ps.marB = settings.marB; return true; }
      settings.pageW = ps.pageW; settings.pageH = ps.pageH; settings.marL = ps.marL; settings.marR = ps.marR; settings.marT = ps.marT; settings.marB = ps.marB;
      SendMessageW(re, EM_SETMODIFY, TRUE, 0);
      ApplyLayout();
      UpdateTitle();
      return true;
    };
    BuildRibbon();
    re = CreateWindowExW(0, MSFTEDIT_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_NOHIDESEL | ES_SAVESEL | ES_SELECTIONBAR,
                         0, 0, 100, 100, hwnd, (HMENU)1, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(re, EM_SETEVENTMASK, 0, ENM_CHANGE | ENM_SELCHANGE | ENM_LINK);
    SendMessageW(re, EM_SETEDITSTYLE, SES_EXTENDBACKCOLOR, SES_EXTENDBACKCOLOR);
    SetWindowSubclass(re, ReSub, 1, (DWORD_PTR)this);
    spellOn = GetSettingInt(L"WriterSpellCheck", 1) != 0;
    if (!headless) ApplySpellOption();
    aux = CreateWindowExW(0, MSFTEDIT_CLASS, L"", WS_CHILD | ES_MULTILINE, 0, 0, 10, 10, hwnd, (HMENU)3, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(aux, EM_EXLIMITTEXT, 0, 0x7FFFFFF0);
    pane = CreateWindowExW(0, kPaneClass, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 10, 10, hwnd, (HMENU)4, GetModuleHandleW(nullptr), this);
    SendMessageW(re, EM_SETTYPOGRAPHYOPTIONS, TO_ADVANCEDTYPOGRAPHY, TO_ADVANCEDTYPOGRAPHY);
    SendMessageW(re, EM_EXLIMITTEXT, 0, 0x7FFFFFF0);
    SendMessageW(re, EM_SETUNDOLIMIT, 500, 0);
    CHARFORMAT2W cf = {};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_FACE | CFM_SIZE | CFM_CHARSET;
    cf.bCharSet = DEFAULT_CHARSET;
    wcscpy_s(cf.szFaceName, settings.defFont.c_str());
    cf.yHeight = settings.defHalfPt * 10;
    SendMessageW(re, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&cf);
    SendMessageW(re, EM_SETCHARFORMAT, SCF_DEFAULT, (LPARAM)&cf);
    status = CreateWindowExW(0, QCSD_STATUSCLASS, L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd, nullptr, nullptr, nullptr);
    int parts[4] = {Sc(hwnd, 160), Sc(hwnd, 280), Sc(hwnd, 420), -1};
    SendMessageW(status, SB_SETPARTS, 4, (LPARAM)parts);
    std::vector<ACCEL> acc = {
        {FCONTROL | FVIRTKEY, 'F', CMD_FIND}, {FCONTROL | FVIRTKEY, 'H', CMD_REPLACE}, {FCONTROL | FVIRTKEY, 'D', W_FONTDLG},
        {FCONTROL | FVIRTKEY, VK_RETURN, W_INS_PAGEBREAK}, {FCONTROL | FSHIFT | FVIRTKEY, 'V', W_PASTE_TEXT},
        {FCONTROL | FVIRTKEY, VK_OEM_PLUS, W_SUB}, {FCONTROL | FSHIFT | FVIRTKEY, VK_OEM_PLUS, W_SUPER},
        {FCONTROL | FVIRTKEY, 'L', W_ALEFT}, {FCONTROL | FVIRTKEY, 'E', W_ACENTER}, {FCONTROL | FVIRTKEY, 'R', W_ARIGHT},
        {FCONTROL | FVIRTKEY, 'J', W_AJUST}, {FCONTROL | FVIRTKEY, VK_ADD, CMD_ZOOMIN}, {FCONTROL | FVIRTKEY, VK_SUBTRACT, CMD_ZOOMOUT},
        {FCONTROL | FVIRTKEY, '0', CMD_ZOOM100}, {FCONTROL | FSHIFT | FVIRTKEY, VK_OEM_PERIOD, W_GROW}, {FCONTROL | FSHIFT | FVIRTKEY, VK_OEM_COMMA, W_SHRINK},
        {FCONTROL | FVIRTKEY, 'B', W_BOLD}, {FCONTROL | FVIRTKEY, 'I', W_ITALIC}, {FCONTROL | FVIRTKEY, 'U', W_UNDER},
        {FCONTROL | FALT | FVIRTKEY, 'F', W_INS_FOOTNOTE}, {FCONTROL | FALT | FVIRTKEY, 'M', W_INS_COMMENT},
        {FCONTROL | FSHIFT | FVIRTKEY, 'E', W_TRACK}, {FVIRTKEY, VK_F7, W_SPELL_NEXT}, {FCONTROL | FSHIFT | FVIRTKEY, 'C', W_PAINTER},
        {FCONTROL | FALT | FVIRTKEY, 'P', W_VIEW_PRINT}, {FCONTROL | FALT | FVIRTKEY, 'N', W_VIEW_DRAFT}, {FVIRTKEY, VK_F9, W_UPDATE_TOC}};
    SetWindowAccel(hwnd, CommonAccel(acc));
    ApplyLayout();
    UpdateTitle();
    return true;
  }

  static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
};

int RePages::ColW() const {
  const Doc& s = w->settings;
  int n = std::max(1, s.cols);
  return std::max(720, (s.pageW - s.marL - s.marR - (n - 1) * s.colSpace) / n);
}
int RePages::ColX(int col) const { return w->settings.marL + col * (ColW() + w->settings.colSpace); }

std::string RePages::NotesRtf(const std::vector<int>& ids) {
  std::vector<Para> ps;
  for (int id : ids) {
    const Note* n = w->settings.FindNote(id);
    std::vector<Para> np = n ? n->paras : std::vector<Para>();
    if (np.empty()) np.emplace_back();
    size_t k = std::find(noteOrder.begin(), noteOrder.end(), id) - noteOrder.begin();
    Run num;
    num.text = std::to_wstring(k + 1);
    num.p.sup = true;
    num.p.halfPt = 20;
    Run sp;
    sp.text = L" ";
    sp.p.halfPt = 20;
    np[0].runs.insert(np[0].runs.begin(), {num, sp});
    for (auto& p : np) { p.before = 0; p.after = 0; p.heading = 0; p.toc = 0; }
    ps.insert(ps.end(), np.begin(), np.end());
  }
  return ParasToRtf(w->settings, ps, 0, 0, 20);
}

// Draws (or measures) RTF in the helper RichEdit inside rcTw (twips, relative to the page).
void RePages::RenderAux(HDC hdc, const std::string& rtf, const RECT& rcTw, const RECT& page, bool measureOnly, int* usedH) {
  HWND aux = w->aux;
  StreamIn(aux, rtf, SF_RTF);
  FORMATRANGE fr = {};
  fr.hdc = fr.hdcTarget = hdc;
  fr.rcPage = page;
  fr.rc = {page.left + rcTw.left, page.top + rcTw.top, page.left + rcTw.right, page.top + rcTw.bottom};
  fr.chrg = {0, -1};
  SendMessageW(aux, EM_FORMATRANGE, measureOnly ? FALSE : TRUE, (LPARAM)&fr);
  if (usedH) *usedH = fr.rc.bottom - (page.top + rcTw.top);
  SendMessageW(aux, EM_FORMATRANGE, FALSE, 0);
}

int RePages::NotesHeight(HDC h, const std::vector<int>& ids) {
  if (ids.empty()) return 0;
  std::string key;
  for (int id : ids) key += std::to_string(id) + ",";
  auto it = noteHCache.find(key);
  if (it != noteHCache.end()) return it->second;
  const Doc& s = w->settings;
  int used = 0;
  RECT page = {0, 0, s.pageW, s.pageH};
  RECT rc = {s.marL, 0, s.pageW - s.marR, s.pageH};
  RenderAux(h, NotesRtf(ids), rc, page, true, &used);
  int total = used + 240;  // separator line and gap
  noteHCache[key] = total;
  return total;
}

void RePages::Paginate(HDC h) {
  starts.clear();
  notes.clear();
  noteH.clear();
  noteHCache.clear();
  HWND re = w->re;
  LONG len = TextLen(re);
  std::wstring text = GetReText(re, true);
  const Doc& s = w->settings;
  // footnote references in body order
  std::vector<std::pair<LONG, int>> refs;
  noteOrder.clear();
  for (auto& l : FindLinks(text, L"qcsd:fn:")) {
    int id = QcsdLinkId(l.second, L"fn");
    refs.push_back({l.first, id});
    if (std::find(noteOrder.begin(), noteOrder.end(), id) == noteOrder.end()) noteOrder.push_back(id);
  }
  FORMATRANGE fr = {};
  fr.hdc = fr.hdcTarget = h;
  fr.rcPage = {0, 0, s.pageW, s.pageH};
  // RichEdit's FORMATRANGE stops early after a table even when the page has room, so a
  // page is built from one or more segments, each continuing below the previous one.
  segs.clear();
  int ncol = std::max(1, s.cols), cw = ColW();
  LONG start = 0;
  int page = 0, col = 0, top = s.marT, bottom = s.pageH - s.marB, reserve = 0;
  int guard = 0;
  starts.push_back(0);
  notes.emplace_back();
  noteH.push_back(0);
  auto nextFrame = [&](LONG at, bool newPage) {
    if (!newPage && col + 1 < ncol) { col++; top = s.marT; return; }
    page++; col = 0; top = s.marT; reserve = 0;
    starts.push_back(at);
    notes.emplace_back();
    noteH.push_back(0);
  };
  auto format = [&](LONG a, LONG limit) {
    fr.chrg.cpMin = a;
    fr.chrg.cpMax = limit;
    fr.rc = {ColX(col), top, ColX(col) + cw, bottom - reserve};
    return (LONG)SendMessageW(re, EM_FORMATRANGE, FALSE, (LPARAM)&fr);
  };
  while (start < len && guard++ < 200000) {
    LONG limit = -1;
    size_t ff = text.find(L'\f', start);
    if (ff != std::wstring::npos) limit = (LONG)ff + 1;
    LONG next = format(start, limit);
    // footnotes referenced in this segment shrink the text area of the page
    for (int iter = 0; iter < 3 && next > start && !refs.empty(); iter++) {
      std::vector<int> ids = notes[page];
      for (auto& r : refs)
        if (r.first >= start && r.first < next && std::find(ids.begin(), ids.end(), r.second) == ids.end()) ids.push_back(r.second);
      if (ids.size() == notes[page].size()) break;
      int need = std::min(NotesHeight(h, ids), (s.pageH - s.marT - s.marB) / 2);
      if (need <= reserve) break;
      reserve = need;
      next = format(start, limit);
    }
    if (next <= start) {
      if (top == s.marT && col == 0 && reserve == 0) break;  // nothing fits even on an empty page
      nextFrame(start, false);
      continue;
    }
    for (auto& r : refs)
      if (r.first >= start && r.first < next && std::find(notes[page].begin(), notes[page].end(), r.second) == notes[page].end()) notes[page].push_back(r.second);
    noteH[page] = notes[page].empty() ? 0 : NotesHeight(h, notes[page]);
    segs.push_back({start, next, top, page, col});
    if (next >= len) break;
    bool hardBreak = (ff != std::wstring::npos && next == limit);
    int used = fr.rc.bottom + 60;  // table borders are drawn just below the reported height
    if (!hardBreak && used > top && (bottom - reserve) - used > 400) top = used;  // room left: continue in this column
    else nextFrame(next, hardBreak);
    start = next;
  }
  pages = page + 1;
  SendMessageW(re, EM_FORMATRANGE, FALSE, 0);
}
void RePages::BeginJob(HDC h) { dc = h; Paginate(h); }
void RePages::EndJob() { SendMessageW(w->re, EM_FORMATRANGE, FALSE, 0); }
SIZE RePages::PageSizeTw() { return {w->settings.pageW, w->settings.pageH}; }
void RePages::RenderPage(HDC hdc, int page, const RECT& rc) {
  const Doc& s = w->settings;
  int dx = GetDeviceCaps(hdc, LOGPIXELSX), dy = GetDeviceCaps(hdc, LOGPIXELSY);
  // rc may be offset (printable area origin); convert to twips relative to the DC origin.
  int ox = MulDiv(rc.left, 1440, dx), oy = MulDiv(rc.top, 1440, dy);
  RECT pageTw = {ox, oy, ox + s.pageW, oy + s.pageH};
  FORMATRANGE fr = {};
  fr.hdc = fr.hdcTarget = hdc;
  fr.rcPage = pageTw;
  int cw = ColW();
  for (auto& sg : segs) {
    if (sg.page != page) continue;
    fr.rc = {ox + ColX(sg.col), oy + sg.top, ox + ColX(sg.col) + cw, oy + s.pageH - s.marB};
    fr.chrg.cpMin = sg.cp;
    fr.chrg.cpMax = sg.end;
    SendMessageW(w->re, EM_FORMATRANGE, TRUE, (LPARAM)&fr);
  }
  SendMessageW(w->re, EM_FORMATRANGE, FALSE, 0);
  // header / footer (first-page variants when "different first page" is on)
  int slot = (page == 0 && s.titlePg) ? HF_FIRST : HF_DEFAULT;
  int pageNo = page + (s.pgNumStart > 0 ? s.pgNumStart : 1);
  int count = PageCount();
  if (!s.header[slot].empty()) {
    RECT r = {s.marL, s.hdrDist, s.pageW - s.marR, std::max(s.marT, s.hdrDist + 720)};
    RenderAux(hdc, ParasToRtf(s, s.header[slot], pageNo, count), r, pageTw, false, nullptr);
  }
  if (!s.footer[slot].empty()) {
    std::string rtf = ParasToRtf(s, s.footer[slot], pageNo, count);
    int hgt = 0;
    RECT m = {s.marL, 0, s.pageW - s.marR, s.pageH};
    RenderAux(hdc, rtf, m, pageTw, true, &hgt);
    int top = std::max(s.pageH / 2, s.pageH - s.ftrDist - hgt);
    RECT r = {s.marL, top, s.pageW - s.marR, s.pageH};
    RenderAux(hdc, rtf, r, pageTw, false, nullptr);
  }
  // footnotes at the bottom of the text area, below a short separator line
  if (page < (int)notes.size() && !notes[page].empty()) {
    int h = noteH[page];
    int y0 = s.pageH - s.marB - h;
    int lineY = y0 + 100;
    HPEN pen = CreatePen(PS_SOLID, std::max(1, MulDiv(10, dy, 1440)), RGB(0, 0, 0));
    HGDIOBJ op = SelectObject(hdc, pen);
    MoveToEx(hdc, MulDiv(ox + s.marL, dx, 1440), MulDiv(oy + lineY, dy, 1440), nullptr);
    LineTo(hdc, MulDiv(ox + s.marL + 2880, dx, 1440), MulDiv(oy + lineY, dy, 1440));
    SelectObject(hdc, op);
    DeleteObject(pen);
    RECT r = {s.marL, y0 + 240, s.pageW - s.marR, s.pageH};
    RenderAux(hdc, NotesRtf(notes[page]), r, pageTw, false, nullptr);
  }
}

LRESULT CALLBACK WriterWnd::Proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  static UINT findMsg = RegisterWindowMessageW(FINDMSGSTRINGW);
  WriterWnd* w = (WriterWnd*)GetWindowLongPtrW(h, GWLP_USERDATA);
  if (m == WM_NCCREATE) {
    w = (WriterWnd*)((CREATESTRUCTW*)lp)->lpCreateParams;
    w->hwnd = h;
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w);
  }
  if (!w) return DefWindowProcW(h, m, wp, lp);
  if (m == findMsg) { w->OnFindMsg(); return 0; }
  switch (m) {
    case WM_CREATE: if (!w->headless) WindowOpened(); return 0;
    case WM_SIZE: w->Resize(); return 0;
    case WM_ERASEBKGND: {
      RECT rc;
      GetClientRect(h, &rc);
      FillSolid((HDC)wp, rc, Pal().canvas);
      return 1;
    }
    case WM_SETFOCUS:
      if (w->printView && w->pv) SetFocus(w->pv);
      else if (w->re) SetFocus(w->re);
      return 0;
    case WM_COMMAND:
      if ((HWND)lp == w->re) {
        if (HIWORD(wp) == EN_CHANGE) { w->docVer++; w->UpdateTitle(); SetTimer(h, 1, 700, nullptr); }
        return 0;
      }
      w->Command(LOWORD(wp), HIWORD(wp), (HWND)lp);
      return 0;
    case WM_NOTIFY: {
      NMHDR* nm = (NMHDR*)lp;
      if (nm->hwndFrom == w->re && nm->code == EN_SELCHANGE) { w->UpdateUi(); SetTimer(h, 1, 700, nullptr); }
      if (nm->hwndFrom == w->re && nm->code == EN_LINK) {
        ENLINK* el = (ENLINK*)lp;
        if (el->msg == WM_LBUTTONDBLCLK || el->msg == WM_LBUTTONUP) { w->pendingLink = *el; PostMessageW(h, WM_APP + 7, 0, 0); }
      }
      return 0;
    }
    case WM_APP + 7: w->OnLink(&w->pendingLink); return 0;
    case WM_TIMER:
      if (wp == 1) {
        KillTimer(h, 1);
        w->UpdateStatus();
        if (w->spellOn && !w->printView) InvalidateRect(w->re, nullptr, FALSE);  // refresh squiggles
        if (w->paneOn) w->PaneRefresh();
        if (w->printView) w->PvRefresh();
      }
      return 0;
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
      RemoveWindowSubclass(w->re, ReSub, 1);
      w->PvFreeCache();
      if (w->pv) SetWindowLongPtrW(w->pv, GWLP_USERDATA, 0);
      if (w->pane) SetWindowLongPtrW(w->pane, GWLP_USERDATA, 0);
      SetWindowLongPtrW(h, GWLP_USERDATA, 0);
      delete w;
      if (!hl) WindowClosed();
      return 0;
    }
  }
  return DefWindowProcW(h, m, wp, lp);
}

void RegisterWriter() {
  static bool done = false;
  if (done) return;
  LoadLibraryW(L"Msftedit.dll");
  WNDCLASSEXW wc = {sizeof(wc)};
  wc.lpfnWndProc = WriterWnd::Proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kWriterClass;
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.hbrBackground = nullptr;
  RegisterClassExW(&wc);
  WNDCLASSEXW pc = {sizeof(pc)};
  pc.style = CS_DBLCLKS;
  pc.lpfnWndProc = WriterWnd::PvProc;
  pc.hInstance = GetModuleHandleW(nullptr);
  pc.lpszClassName = kPageViewClass;
  pc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  RegisterClassExW(&pc);
  pc.lpfnWndProc = WriterWnd::PaneProc;
  pc.lpszClassName = kPaneClass;
  RegisterClassExW(&pc);
  done = true;
}

}  // namespace

HWND OpenWriter(const std::wstring& path) {
  RegisterWriter();
  WriterWnd* w = new WriterWnd();
  if (!w->Create(true)) { delete w; return nullptr; }
  HWND h = w->hwnd;
  DragAcceptFiles(h, TRUE);
  ShowDocWindow(h);
  UpdateWindow(h);
  if (!path.empty() && !w->LoadFile(path)) { DestroyWindow(h); return nullptr; }
  w->UpdateStatus();
  w->UpdateUi();
  SetFocus(w->re);
  return h;
}

int WriterConvert(const std::wstring& in, const std::wstring& out) {
  RegisterWriter();
  WriterWnd* w = new WriterWnd();
  if (!w->Create(false)) { delete w; return 2; }
  HWND h = w->hwnd;
  int rc = 0;
  if (!w->LoadFile(in)) rc = 3;
  else if (!w->SaveTo(out)) rc = 4;
  DestroyWindow(h);
  return rc;
}

}  // namespace qcsd
