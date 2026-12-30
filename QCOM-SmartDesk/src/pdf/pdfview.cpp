// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// QCOM-SmartDesk PDF viewer and editor. Pages are rendered with the Windows built-in PDF engine
// (Windows.Data.Pdf); editing (text, drawing, shapes, highlight, white-out, images, page
// rotation / deletion / reordering / insertion / extraction) uses QCOM-SmartDesk's own PDF object
// model (pdfdoc.h) and writes a complete new PDF on save.
#include "../common/app.h"
#include "../common/gfx.h"
#include "../common/frame.h"
#include "../common/theme.h"
#include "pdfdoc.h"
#include "pdfmarks.h"
#include "pdfannot.h"
#include "pdfcrypt.h"
#include "pdftext.h"
#include <unknwn.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shcore.h>
#include <windowsx.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.Data.Pdf.h>
#include <thread>
#include <map>
#include <set>
#include <memory>
#include <algorithm>
#include <cmath>

#pragma comment(lib, "windowsapp.lib")
#pragma comment(lib, "shcore.lib")

namespace qcsd {

enum {
  F_PREV = 4000, F_NEXT, F_FIRST, F_LAST, F_FITW, F_FITP, F_PAGEBOX, F_PNG, F_ROT,
  // tools
  T_SELECT = 4100, T_TEXT, T_PEN, T_HILITE, T_RECT, T_ELLIPSE, T_LINE, T_ARROW, T_WHITEOUT, T_IMAGE,
  // properties
  E_COLOR = 4150, E_COLORPICK, E_FONT, E_SIZE, E_BOLD, E_WIDTH, E_DELETE,
  // pages
  G_ROTL = 4200, G_ROTR, G_DELETE, G_UP, G_DOWN, G_BLANK, G_INSERT, G_EXTRACT, G_DELRANGE,
  // edit existing text
  T_EDITTEXT = 4110,
  // view: navigation pane, find
  V_SIDE = 4300, V_THUMBS, V_BOOKMARKS, V_COMMENTS, V_FIND, V_FINDNEXT, V_FINDPREV, V_FIND_CLOSE, V_FIND_CASE, V_FIND_WORD, V_HLFIELDS,
  // annotations (comments)
  A_HILITE = 4400, A_UNDERLINE, A_STRIKE, A_SQUIGGLY, A_NOTE, A_INK, A_SQUARE, A_CIRCLE, A_FREETEXT, A_DELETE, A_EDIT, A_COLOR, A_FLATTEN,
  // protect / document
  S_PROTECT = 4500, S_UNPROTECT, S_COMPRESS,
  // thumbnails
  TH_SELALL = 4550, TH_EXTRACT,
};

namespace {

using namespace winrt;
using namespace winrt::Windows::Data::Pdf;
using namespace winrt::Windows::Storage;
using namespace winrt::Windows::Storage::Streams;

const wchar_t* kPdfClass = L"QCSDPdfWnd";
const wchar_t* kViewClass = L"QCSDPdfView";
const wchar_t* kSideClass = L"QCSDPdfSide";
const wchar_t* kThumbClass = L"QCSDPdfThumbs";
const wchar_t* kFindClass = L"QCSDPdfFind";
const wchar_t* kDlgClass = L"QCSDPdfDlg";
const UINT WM_COMMIT_EDIT = WM_APP + 21;

// WinRT async operations are completed with .get() on a multithreaded-apartment helper
// thread so the UI (STA) thread never blocks inside the apartment.
template <class F> void OnMta(F&& f) {
  static CO_MTA_USAGE_COOKIE keep = nullptr;  // keeps the MTA (and objects living in it) alive between calls
  if (!keep) CoIncrementMTAUsage(&keep);
  std::thread t([&]() {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    try { f(); } catch (...) {}
    winrt::uninit_apartment();
  });
  t.join();
}

struct PdfDoc {
  PdfDocument doc{nullptr};
  std::vector<SIZE> sizes;  // DIPs (1/96 in)
  PdfDoc() = default;
  PdfDoc(PdfDoc&& o) noexcept : doc(std::move(o.doc)), sizes(std::move(o.sizes)) { o.doc = nullptr; }
  PdfDoc& operator=(PdfDoc&& o) noexcept { Release(); doc = std::move(o.doc); o.doc = nullptr; sizes = std::move(o.sizes); return *this; }
  ~PdfDoc() { Release(); }
  void Release() { if (doc) OnMta([&]() { doc = nullptr; }); }
  // Loads from memory, so the file on disk is never locked and can be overwritten on save.
  bool Open(const std::string& data, const std::wstring& password, HRESULT& hr) {
    hr = S_OK;
    bool ok = false;
    OnMta([&]() {
      try {
        InMemoryRandomAccessStream st;
        DataWriter w(st);
        w.WriteBytes(winrt::array_view<const uint8_t>((const uint8_t*)data.data(), (const uint8_t*)data.data() + data.size()));
        w.StoreAsync().get();
        w.DetachStream();
        st.Seek(0);
        PdfDocument nd = password.empty() ? PdfDocument::LoadFromStreamAsync(st).get() : PdfDocument::LoadFromStreamAsync(st, password).get();
        std::vector<SIZE> ns;
        for (uint32_t i = 0; i < nd.PageCount(); i++) {
          auto s = nd.GetPage(i).Size();
          ns.push_back({(LONG)std::lround(s.Width), (LONG)std::lround(s.Height)});
        }
        doc = nd;
        sizes = ns;
        ok = true;
      } catch (winrt::hresult_error const& e) { hr = e.code(); }
    });
    return ok;
  }
  // Renders page to a 32-bit GDI+ bitmap of the given pixel width.
  std::unique_ptr<Gdiplus::Bitmap> Render(int page, int width) {
    std::unique_ptr<Gdiplus::Bitmap> out;
    if (!doc || page < 0 || page >= (int)sizes.size()) return out;
    OnMta([&]() {
      InMemoryRandomAccessStream st;
      PdfPageRenderOptions opt;
      opt.DestinationWidth((uint32_t)std::max(16, width));
      opt.BackgroundColor(winrt::Windows::UI::Color{255, 255, 255, 255});
      doc.GetPage((uint32_t)page).RenderToStreamAsync(st, opt).get();
      st.Seek(0);
      IStream* is = nullptr;
      if (SUCCEEDED(CreateStreamOverRandomAccessStream(winrt::get_unknown(st), IID_PPV_ARGS(&is)))) {
        Gdiplus::Bitmap* b = Gdiplus::Bitmap::FromStream(is);
        if (b && b->GetLastStatus() == Gdiplus::Ok) {
          out.reset(new Gdiplus::Bitmap(b->GetWidth(), b->GetHeight(), PixelFormat32bppRGB));
          Gdiplus::Graphics g(out.get());
          g.DrawImage(b, 0, 0, b->GetWidth(), b->GetHeight());
        }
        delete b;
        is->Release();
      }
    });
    return out;
  }
};

struct PdfPages : PageSource {
  PdfDoc* d;
  explicit PdfPages(PdfDoc* doc) : d(doc) {}
  int PageCount() override { return (int)d->sizes.size(); }
  SIZE PageSizeTw() override { return d->sizes.empty() ? SIZE{11906, 16838} : SIZE{d->sizes[0].cx * 15, d->sizes[0].cy * 15}; }
  void RenderPage(HDC hdc, int page, const RECT& rc) override {
    SIZE s = d->sizes[page];
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    double k = std::min((double)w / s.cx, (double)h / s.cy);
    int pw = (int)(s.cx * k), ph = (int)(s.cy * k);
    auto bmp = d->Render(page, std::min(pw, 3000));
    if (!bmp) return;
    Gdiplus::BitmapData bd;
    Gdiplus::Rect r(0, 0, bmp->GetWidth(), bmp->GetHeight());
    if (bmp->LockBits(&r, Gdiplus::ImageLockModeRead, PixelFormat32bppRGB, &bd) != Gdiplus::Ok) return;
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = bmp->GetWidth();
    bi.bmiHeader.biHeight = -(LONG)bmp->GetHeight();
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    SetStretchBltMode(hdc, HALFTONE);
    StretchDIBits(hdc, rc.left + (w - pw) / 2, rc.top + (h - ph) / 2, pw, ph, 0, 0, bmp->GetWidth(), bmp->GetHeight(), bd.Scan0, &bi, DIB_RGB_COLORS, SRCCOPY);
    bmp->UnlockBits(&bd);
  }
};

// Parses "1,3-5", "all", "odd", "even" (1-based) into 0-based page indices.
std::vector<int> ParsePages(const std::wstring& spec, int n) {
  std::vector<int> out;
  std::wstring s = Lower(Trim(spec));
  if (s.empty()) return out;
  if (s == L"all" || s == L"*") { for (int i = 0; i < n; i++) out.push_back(i); return out; }
  if (s == L"odd") { for (int i = 0; i < n; i += 2) out.push_back(i); return out; }
  if (s == L"even") { for (int i = 1; i < n; i += 2) out.push_back(i); return out; }
  size_t p = 0;
  while (p < s.size()) {
    size_t e = s.find_first_of(L",;", p);
    std::wstring part = Trim(s.substr(p, e == std::wstring::npos ? std::wstring::npos : e - p));
    p = e == std::wstring::npos ? s.size() : e + 1;
    if (part.empty()) continue;
    size_t d = part.find(L'-');
    int a, b;
    if (d == std::wstring::npos) a = b = _wtoi(part.c_str());
    else {
      a = d == 0 ? 1 : _wtoi(part.substr(0, d).c_str());
      std::wstring rest = Trim(part.substr(d + 1));
      b = rest.empty() ? n : _wtoi(rest.c_str());
    }
    if (a < 1 || b < 1) return {};
    int step = a <= b ? 1 : -1;
    for (int i = a;; i += step) { if (i <= n) out.push_back(i - 1); else return {}; if (i == b) break; }
  }
  return out;
}


// ---------------------------------------------------------------- small modal form dialog

struct DlgField {
  enum Kind { Text, Password, Combo, Check, Multiline, Label };
  std::wstring label, value;
  Kind kind = Text;
  std::vector<std::wstring> options;  // Combo
  int sel = 0;                        // Combo
  bool checked = false;               // Check
  HWND ctl = nullptr;
};

struct DlgState { bool ok = false, done = false; };

LRESULT CALLBACK DlgProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  DlgState* st = (DlgState*)GetWindowLongPtrW(h, GWLP_USERDATA);
  switch (m) {
    case WM_COMMAND:
      if (st && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) { st->ok = LOWORD(w) == IDOK; st->done = true; }
      return 0;
    case WM_CLOSE: if (st) st->done = true; return 0;
  }
  return DefWindowProcW(h, m, w, l);
}

// Shows label + control rows; returns true on OK (values written back into 'f').
bool FieldsDialog(HWND owner, const std::wstring& title, std::vector<DlgField>& f, int width = 440) {
  static bool reg = false;
  if (!reg) {
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = DlgProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kDlgClass;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    reg = true;
  }
  DlgState st;
  int d = Dpi(owner);
  auto S = [&](int v) { return MulDiv(v, d, 96); };
  RECT orc, work;
  MONITORINFO mi = {sizeof(mi)};
  if (GetMonitorInfoW(MonitorFromWindow(owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTONEAREST), &mi)) work = mi.rcWork;
  else SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  GetWindowRect(owner ? owner : GetDesktopWindow(), &orc);
  int y, lw, cw, W, H, ww, wh;
  std::vector<int> rowY, rowH;
  for (;;) {  // the dialog is scaled down as a whole when it would not fit the monitor's work area
    y = S(12); lw = S(130);
    {  // label column wide enough for the longest label (up to 45 % of the dialog), so no label wraps into a second, clipped line
      HDC sdc = GetDC(nullptr);
      HFONT mf = UiFont(d), omf = (HFONT)SelectObject(sdc, mf);
      int need = 0;
      for (auto& x : f)
        if (x.kind != DlgField::Check && x.kind != DlgField::Label && !x.label.empty()) {
          SIZE sz = {};
          GetTextExtentPoint32W(sdc, x.label.c_str(), (int)x.label.size(), &sz);
          need = std::max<int>(need, sz.cx + S(14));
        }
      lw = std::max(lw, std::min(need, S(width) * 45 / 100));
      cw = S(width) - lw - S(36);
      rowY.clear();
      rowH.clear();
      for (auto& x : f) {
        int rh = x.kind == DlgField::Multiline ? S(96) : x.kind == DlgField::Label ? S(22) : S(32);
        if (x.kind == DlgField::Check) {  // long check box texts wrap onto more lines instead of being cut off
          RECT tr_ = {0, 0, cw - S(24), 0};
          DrawTextW(sdc, x.label.c_str(), -1, &tr_, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
          rh = std::max(rh, (int)tr_.bottom + S(10));
        }
        rowY.push_back(y);
        rowH.push_back(rh);
        y += rh;
      }
      SelectObject(sdc, omf);
      DeleteObject(mf);
      ReleaseDC(nullptr, sdc);
    }
    W = S(width); H = y + S(84);
    RECT adj = {0, 0, W, H};
    AdjustWindowRectEx(&adj, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    ww = adj.right - adj.left; wh = adj.bottom - adj.top;
    if ((ww <= work.right - work.left && wh <= work.bottom - work.top) || d <= 48) break;
    d = d * 15 / 16;
  }
  ww = std::min<int>(ww, work.right - work.left);
  wh = std::min<int>(wh, work.bottom - work.top);
  int px = std::max<int>(work.left, std::min<int>((orc.left + orc.right - ww) / 2, work.right - ww));
  int py = std::max<int>(work.top, std::min<int>((orc.top + orc.bottom - wh) / 2, work.bottom - wh));
  HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, kDlgClass, title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU, px, py, ww, wh,
                           owner, nullptr, GetModuleHandleW(nullptr), nullptr);
  SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)&st);
  HFONT font = UiFont(d);
  HWND first = nullptr;
  for (size_t i = 0; i < f.size(); i++) {
    DlgField& x = f[i];
    int ry = rowY[i];
    HWND lbl = nullptr;
    switch (x.kind) {
      case DlgField::Label:
        x.ctl = CreateWindowW(L"STATIC", x.label.c_str(), WS_CHILD | WS_VISIBLE | SS_NOPREFIX | SS_ENDELLIPSIS, S(12), ry, W - S(24), S(20), h, nullptr, nullptr, nullptr);
        break;
      case DlgField::Check:
        x.ctl = CreateWindowW(L"BUTTON", x.label.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX | BS_MULTILINE, S(12) + lw, ry, cw, rowH[i] - S(8), h, nullptr, nullptr, nullptr);
        SendMessageW(x.ctl, BM_SETCHECK, x.checked ? BST_CHECKED : BST_UNCHECKED, 0);
        break;
      case DlgField::Combo:
        lbl = CreateWindowW(L"STATIC", x.label.c_str(), WS_CHILD | WS_VISIBLE, S(12), ry + S(4), lw - S(6), S(20), h, nullptr, nullptr, nullptr);
        x.ctl = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, S(12) + lw, ry, cw, S(200), h, nullptr, nullptr, nullptr);
        for (auto& o : x.options) SendMessageW(x.ctl, CB_ADDSTRING, 0, (LPARAM)o.c_str());
        SendMessageW(x.ctl, CB_SETCURSEL, x.sel, 0);
        break;
      default: {
        lbl = CreateWindowW(L"STATIC", x.label.c_str(), WS_CHILD | WS_VISIBLE, S(12), ry + S(4), lw - S(6), S(20), h, nullptr, nullptr, nullptr);
        DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL;
        if (x.kind == DlgField::Password) style |= ES_PASSWORD;
        if (x.kind == DlgField::Multiline) style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL;
        std::wstring v;
        for (wchar_t c : x.value) { if (c == L'\n') v += L"\r\n"; else if (c != L'\r') v += c; }
        x.ctl = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", v.c_str(), style, S(12) + lw, ry, cw, x.kind == DlgField::Multiline ? S(88) : S(24), h, nullptr, nullptr, nullptr);
        break;
      }
    }
    if (lbl) SendMessageW(lbl, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageW(x.ctl, WM_SETFONT, (WPARAM)font, TRUE);
    if (!first && x.kind != DlgField::Label) first = x.ctl;
  }
  HWND ok = CreateWindowW(L"BUTTON", tr(L"OK", L"确定"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, W - S(184), H - S(44), S(80), S(28), h, (HMENU)IDOK, nullptr, nullptr);
  HWND ca = CreateWindowW(L"BUTTON", tr(L"Cancel", L"取消"), WS_CHILD | WS_VISIBLE | WS_TABSTOP, W - S(94), H - S(44), S(80), S(28), h, (HMENU)IDCANCEL, nullptr, nullptr);
  SendMessageW(ok, WM_SETFONT, (WPARAM)font, TRUE);
  SendMessageW(ca, WM_SETFONT, (WPARAM)font, TRUE);
  if (owner) EnableWindow(owner, FALSE);
  ShowWindow(h, SW_SHOW);
  SetFocus(first ? first : ok);
  if (first && GetWindowLongW(first, GWL_STYLE) & ES_AUTOHSCROLL) SendMessageW(first, EM_SETSEL, 0, -1);
  MSG msg;
  while (!st.done && GetMessageW(&msg, nullptr, 0, 0)) {
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { st.done = true; continue; }
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && (GetParent(msg.hwnd) == h || msg.hwnd == h)) {
      bool multi = (GetWindowLongW(msg.hwnd, GWL_STYLE) & ES_MULTILINE) && GetKeyState(VK_CONTROL) >= 0;
      wchar_t cls[16] = {};
      GetClassNameW(msg.hwnd, cls, 16);
      if (!multi || lstrcmpiW(cls, L"Edit") != 0) { if (msg.hwnd == ca) st.done = true; else { st.ok = true; st.done = true; } continue; }
    }
    if (!IsDialogMessageW(h, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
  }
  if (st.ok) {
    for (auto& x : f) {
      if (x.kind == DlgField::Check) x.checked = SendMessageW(x.ctl, BM_GETCHECK, 0, 0) == BST_CHECKED;
      else if (x.kind == DlgField::Combo) x.sel = (int)SendMessageW(x.ctl, CB_GETCURSEL, 0, 0);
      else if (x.kind != DlgField::Label) {
        int n = GetWindowTextLengthW(x.ctl);
        std::wstring s(n, L'\0');
        GetWindowTextW(x.ctl, s.data(), n + 1);
        std::wstring o;
        for (wchar_t c : s) if (c != L'\r') o += c;
        x.value = o;
      }
    }
  }
  if (owner) { EnableWindow(owner, TRUE); SetActiveWindow(owner); }
  DestroyWindow(h);
  DeleteObject(font);
  return st.ok;
}

// Installed font family closest to a PDF font name ("ABCDEF+Calibri-Bold" -> "Calibri").
std::wstring MapPdfFont(const pdf::TextRun& r, const std::wstring& text) {
  bool cjk = false;
  for (wchar_t c : text) if (c >= 0x2E80) cjk = true;
  std::wstring n = U16(r.font);
  size_t cut = n.find_first_of(L",-");
  std::wstring base = cut == std::wstring::npos ? n : n.substr(0, cut);
  for (const wchar_t* suf : {L"PSMT", L"MT", L"PS"}) {
    size_t l = wcslen(suf);
    if (base.size() > l && base.compare(base.size() - l, l, suf) == 0) { base.resize(base.size() - l); break; }
  }
  std::wstring spaced;  // "TimesNewRoman" -> "Times New Roman"
  for (size_t i = 0; i < base.size(); i++) {
    if (i && iswupper(base[i]) && iswlower(base[i - 1])) spaced += L' ';
    spaced += base[i];
  }
  std::wstring low = Lower(base);
  if (low == L"helvetica" || low == L"arial") return cjk ? L"Microsoft YaHei" : L"Arial";
  if (low.find(L"times") == 0) return cjk ? L"SimSun" : L"Times New Roman";
  if (low.find(L"courier") == 0) return L"Courier New";
  if (low == L"simsun" || low.find(L"song") != std::wstring::npos) return L"SimSun";
  if (low == L"simhei" || low.find(L"hei") != std::wstring::npos) return L"SimHei";
  if (low.find(L"yahei") != std::wstring::npos) return L"Microsoft YaHei";
  if (low.find(L"kai") != std::wstring::npos) return L"KaiTi";
  for (const std::wstring& c : {base, spaced}) if (!c.empty() && FontInstalled(c)) return c;
  if (cjk) return r.serif ? L"SimSun" : L"Microsoft YaHei";
  return r.mono ? L"Courier New" : r.serif ? L"Times New Roman" : L"Arial";
}

struct EPage {
  pdf::Page pg;
  std::vector<PdfMark> marks;
};

// Undo state: pages (with marks) plus every object the editor replaced (annotations, fields).
struct UState {
  std::vector<EPage> ep;
  std::map<int, pdf::P> objs;
  pdf::P root;
};

bool IsMarkupTool(int t) { return t == A_HILITE || t == A_UNDERLINE || t == A_STRIKE || t == A_SQUIGGLY; }
bool IsTool(int t) { return (t >= T_SELECT && t <= T_WHITEOUT) || t == T_EDITTEXT || (t >= A_HILITE && t <= A_FREETEXT); }
AnnotKind MarkupKind(int t) { return t == A_UNDERLINE ? AnnotKind::Underline : t == A_STRIKE ? AnnotKind::StrikeOut : t == A_SQUIGGLY ? AnnotKind::Squiggly : AnnotKind::Highlight; }

struct PdfWnd {
  HWND hwnd = nullptr, view = nullptr, status = nullptr, pageBox = nullptr;
  HWND fontCombo = nullptr, sizeCombo = nullptr, widthCombo = nullptr;
  Frame frame;
  Ribbon& rb = frame.rb;
  PdfDoc doc;
  std::wstring path, password;
  std::string fileData;  // bytes of the opened file (input of the editor model)
  double zoom = 1.0;     // device px per DIP (before DPI)
  int fitMode = 1;       // 0 none, 1 width, 2 page
  int scrollY = 0, scrollX = 0;
  std::map<int, std::pair<int, std::unique_ptr<Gdiplus::Bitmap>>> cache;  // page -> (width, bitmap)
  bool headless = false;

  // ---- editor state ----
  std::unique_ptr<pdf::Document> model;
  std::vector<EPage> ep;
  std::vector<UState> undo, redo;
  bool dirty = false;
  int tool = T_SELECT;
  COLORREF textColor = RGB(0, 0, 0), drawColor = RGB(220, 30, 30), hlColor = RGB(255, 225, 0);
  std::wstring fontName = L"Microsoft YaHei";
  float fontSize = 14, lineW = 2;
  bool bold = false;
  int selPage = -1, selIdx = -1, clickPage = -1;
  // drag: 0 none, 1 move, 2 resize, 3 create, 4 pan
  int dragMode = 0, dragPage = -1;
  POINT dragStart = {};
  int dragScrollX = 0, dragScrollY = 0;
  bool dragPushed = false;
  PdfMark dragOrig, creating;
  // inline text editing
  HWND editBox = nullptr;
  HFONT editFont = nullptr;
  int editPage = -1, editIdx = -1;
  PdfMark editMark;
  bool committing = false;
  int editAnnot = 0;  // inline editor target: 0 a mark, -1 a new text box, > 0 a free-text annotation
  int editReplaceRun = -1;  // edit-text tool: run being replaced (page = editPage)
  pdf::TextRun editRun;

  // ---- navigation pane ----
  HWND side = nullptr, thumbWnd = nullptr, tree = nullptr, clist = nullptr;
  bool showSide = false;
  int sideMode = 0;  // 0 pages, 1 bookmarks, 2 comments
  int sideW = 0;
  int thumbScroll = 0, thumbAnchor = -1, thumbDrag = 0, thumbDropAt = -1, thumbPress = -1;
  POINT thumbDown = {};
  std::set<int> thumbSel;
  bool thumbFocus = false;
  std::map<int, std::pair<int, std::unique_ptr<Gdiplus::Bitmap>>> thumbs;
  std::vector<pdf::OutlineItem> outline;
  struct Comment { int page; AnnotInfo a; };
  std::vector<Comment> comments;
  // ---- find ----
  HWND findBar = nullptr, findEdit = nullptr, findLabel = nullptr, findCase = nullptr, findWord = nullptr;
  HFONT uiFont = nullptr;
  std::wstring findQuery;
  bool findMatchCase = false, findWholeWord = false, hitsValid = false;
  struct Hit { int page, a, b; };
  std::vector<Hit> hits;
  int hitIdx = -1;
  // ---- text, annotations, forms ----
  std::map<int, std::shared_ptr<pdf::PageText>> texts;
  struct TSel { int page = -1, a = -1, b = -1; bool Valid() const { return page >= 0 && a >= 0 && b >= 0; } } tsel;
  std::map<int, std::vector<AnnotInfo>> annots;
  int annPage = -1, annNum = 0, annIndex = -1;  // selected annotation
  POINT annDragPt = {};
  std::vector<FormField> fields;
  bool fieldsValid = false, hlFields = true;
  HWND formEdit = nullptr;
  HFONT formFont = nullptr;
  int formField = -1, formWidget = -1;
  int hoverRun = -1, hoverPage = -1;
  COLORREF ulColor = RGB(0, 150, 60), soColor = RGB(220, 0, 0), noteColor = RGB(255, 210, 0);
  // ---- save options ----
  int secMode = 0;  // 0 keep the file's security, 1 none, 2 newSec
  std::unique_ptr<pdf::Security> newSec;
  bool compressSave = GetSettingInt(L"PdfCompress", 0) != 0;
  bool infoSet = false;
  std::vector<std::pair<std::string, std::wstring>> info;

  double Scale() { return zoom * Dpi(hwnd) / 96.0; }
  // Page size in PDF points as displayed. Windows.Data.Pdf reports sizes scaled by the
  // display DPI in DPI-aware processes, so the model (when loaded) is the reference.
  void PagePt(int i, double& w, double& h) {
    if (model && i >= 0 && i < (int)ep.size()) { model->DisplaySize(ep[i].pg, w, h); return; }
    w = doc.sizes[i].cx * 0.75;
    h = doc.sizes[i].cy * 0.75;
  }
  double K(int i) {  // device px per PDF point on page i
    double w, h;
    PagePt(i, w, h);
    return w > 0 ? (int)(doc.sizes[i].cx * Scale()) / w : Scale() * 96.0 / 72.0;
  }
  int Gap() { return Sc(hwnd, 12); }
  int PageTop(int i) {
    int y = Gap();
    for (int k = 0; k < i; k++) y += (int)(doc.sizes[k].cy * Scale()) + Gap();
    return y;
  }
  int TotalH() { return doc.sizes.empty() ? 0 : PageTop((int)doc.sizes.size()); }
  int MaxW() { int w = 0; for (auto& s : doc.sizes) w = std::max(w, (int)(s.cx * Scale())); return w + 2 * Gap(); }
  RECT PageRc(int i) {
    RECT rc;
    GetClientRect(view, &rc);
    double sc = Scale();
    int w = (int)(doc.sizes[i].cx * sc), h = (int)(doc.sizes[i].cy * sc);
    int top = PageTop(i) - scrollY;
    int left = std::max(Gap(), (std::max<int>(rc.right, MaxW()) - w) / 2) - scrollX;
    return {left, top, left + w, top + h};
  }
  int PageAt(POINT p, bool nearest = false) {
    for (int i = 0; i < (int)doc.sizes.size(); i++) {
      RECT r = PageRc(i);
      if (PtInRect(&r, p)) return i;
      if (nearest && p.y < r.bottom + Gap() / 2) return i;
    }
    return nearest && !doc.sizes.empty() ? (int)doc.sizes.size() - 1 : -1;
  }
  Gdiplus::PointF ToPage(int i, POINT p) {
    RECT r = PageRc(i);
    double k = K(i);
    return Gdiplus::PointF((float)((p.x - r.left) / k), (float)((p.y - r.top) / k));
  }
  int CurrentPage() {
    RECT rc;
    GetClientRect(view, &rc);
    int mid = scrollY + rc.bottom / 3;
    for (int i = 0; i < (int)doc.sizes.size(); i++) if (PageTop(i + 1) > mid) return i;
    return std::max(0, (int)doc.sizes.size() - 1);
  }
  // Page that page commands act on: the last clicked page when it is visible, else the current one.
  int OpPage() {
    if (clickPage >= 0 && clickPage < (int)doc.sizes.size()) {
      RECT rc, r = PageRc(clickPage), x;
      GetClientRect(view, &rc);
      if (IntersectRect(&x, &rc, &r)) return clickPage;
    }
    return CurrentPage();
  }
  void ApplyFit() {
    if (doc.sizes.empty() || !fitMode) return;
    RECT rc;
    GetClientRect(view, &rc);
    double dpi = Dpi(hwnd) / 96.0;
    int maxW = 0, maxH = 0;
    for (auto& s : doc.sizes) { maxW = std::max<int>(maxW, s.cx); maxH = std::max<int>(maxH, s.cy); }
    double zw = (rc.right - 2 * Gap()) / (maxW * dpi);
    double zp = std::min(zw, (rc.bottom - 2 * Gap()) / (maxH * dpi));
    zoom = std::max(0.1, fitMode == 1 ? zw : zp);
  }
  void UpdateScroll() {
    RECT rc;
    GetClientRect(view, &rc);
    SCROLLINFO si = {sizeof(si), SIF_ALL | SIF_DISABLENOSCROLL};
    si.nMax = std::max(0, TotalH());
    si.nPage = rc.bottom;
    scrollY = std::max(0, std::min(scrollY, std::max(0, TotalH() - (int)rc.bottom)));
    si.nPos = scrollY;
    SetScrollInfo(view, SB_VERT, &si, TRUE);
    si.nMax = std::max(0, MaxW());
    si.nPage = rc.right;
    scrollX = std::max(0, std::min(scrollX, std::max(0, MaxW() - (int)rc.right)));
    si.nPos = scrollX;
    SetScrollInfo(view, SB_HORZ, &si, TRUE);
  }
  const wchar_t* ToolHint() {
    switch (tool) {
      case T_TEXT: return tr(L"Click on the page to add text", L"在页面上单击以添加文字");
      case T_PEN: return tr(L"Drag to draw (signatures, notes)", L"拖动鼠标绘制（签名、批注）");
      case T_HILITE: return tr(L"Drag over text to highlight it", L"在文字上拖动以突出显示");
      case T_RECT: case T_ELLIPSE: case T_LINE: case T_ARROW: return tr(L"Drag to draw the shape", L"拖动鼠标绘制形状");
      case T_WHITEOUT: return tr(L"Drag to cover (erase) content with white", L"拖动鼠标用白色覆盖（擦除）内容");
      case T_EDITTEXT: return tr(L"Click a line of text to edit it", L"单击一行文字以编辑");
      case A_HILITE: case A_UNDERLINE: case A_STRIKE: case A_SQUIGGLY: return tr(L"Drag over text to mark it up (comment)", L"在文字上拖动以添加标记注释");
      case A_NOTE: return tr(L"Click to place a sticky note", L"单击以放置便笺");
      case A_INK: return tr(L"Drag to draw (pencil comment)", L"拖动鼠标绘制（铅笔注释）");
      case A_SQUARE: case A_CIRCLE: return tr(L"Drag to draw the shape comment", L"拖动鼠标绘制形状注释");
      case A_FREETEXT: return tr(L"Click to add a text box comment", L"单击以添加文本框注释");
    }
    if (annPage >= 0) return tr(L"Comment selected: drag to move, Del to delete, double-click to edit", L"已选择注释：拖动可移动，Del 删除，双击编辑");
    if (tsel.Valid()) return tr(L"Text selected: Ctrl+C to copy, or choose Highlight / Underline / Strikethrough", L"已选择文字：Ctrl+C 复制，或选择高亮/下划线/删除线");
    if (selIdx >= 0) return tr(L"Drag to move, drag the corner to resize, Del to delete, double-click text to edit", L"拖动可移动，拖动角点可缩放，Del 删除，双击文字可编辑");
    return dirty ? tr(L"Modified", L"已修改") : L"";
  }
  void UpdateStatus() {
    if (!status) return;
    int n = (int)doc.sizes.size();
    std::wstring s = n ? Fmt(tr(L"Page %d of %d", L"第 %d 页，共 %d 页"), CurrentPage() + 1, n) : L"";
    SendMessageW(status, SB_SETTEXTW, 0, (LPARAM)s.c_str());
    std::wstring z = Fmt(L"%d%%", (int)(zoom * 100 + 0.5));
    SendMessageW(status, SB_SETTEXTW, 1, (LPARAM)z.c_str());
    SendMessageW(status, SB_SETTEXTW, 2, (LPARAM)ToolHint());
    if (GetFocus() != pageBox) SetWindowTextW(pageBox, n ? std::to_wstring(CurrentPage() + 1).c_str() : L"");
    rb.SetChecked(F_FITW, fitMode == 1);
    rb.SetChecked(F_FITP, fitMode == 2);
    rb.SetChecked(V_HLFIELDS, hlFields);
    rb.SetChecked(S_COMPRESS, compressSave);
    if (n && thumbWnd && IsWindowVisible(thumbWnd) && CurrentPage() != lastThumbCur) {
      lastThumbCur = CurrentPage();
      if (!thumbDrag) ThumbEnsureVisible(lastThumbCur);
      InvalidateRect(thumbWnd, nullptr, FALSE);
    }
  }
  int lastThumbCur = -1;
  void UpdateTitle() {
    if (headless || !hwnd) return;
    std::wstring t = path.empty() ? std::wstring(tr(L"Untitled", L"未命名")) : FileName(path);
    SetWindowTextW(hwnd, ((dirty ? L"*" : L"") + t + L" - QCOM-SmartDesk PDF").c_str());
  }
  void Relayout() {
    ApplyFit();
    cache.clear();
    UpdateScroll();
    InvalidateRect(view, nullptr, FALSE);
    UpdateStatus();
  }
  void GoPage(int i) {
    if (doc.sizes.empty()) return;
    i = std::max(0, std::min((int)doc.sizes.size() - 1, i));
    scrollY = PageTop(i) - Gap();
    UpdateScroll();
    InvalidateRect(view, nullptr, FALSE);
    UpdateStatus();
  }
  void SetZoom(double z) {
    CommitEdit();
    int page = CurrentPage();
    int off = scrollY - PageTop(page);
    double old = zoom;
    zoom = std::max(0.1, std::min(8.0, z));
    fitMode = 0;
    cache.clear();
    scrollY = PageTop(page) + (int)(off * zoom / old);
    UpdateScroll();
    InvalidateRect(view, nullptr, FALSE);
    UpdateStatus();
  }

  // ------------------------------------------------------------ painting
  void Paint(HDC dc) {
    RECT rc;
    GetClientRect(view, &rc);
    HBRUSH bg = CreateSolidBrush(RGB(82, 86, 89));
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    Gdiplus::Graphics g(dc);
    for (int i = 0; i < (int)doc.sizes.size(); i++) {
      RECT pr = PageRc(i);
      int w = pr.right - pr.left, h = pr.bottom - pr.top;
      if (pr.top > rc.bottom) break;
      if (pr.bottom < 0) continue;
      FillRect(dc, &pr, (HBRUSH)GetStockObject(WHITE_BRUSH));
      auto it = cache.find(i);
      if (it == cache.end() || it->second.first != w) {
        auto b = doc.Render(i, w);
        cache[i] = {w, std::move(b)};
        for (auto c = cache.begin(); c != cache.end();) { if (abs(c->first - i) > 6) c = cache.erase(c); else ++c; }
        it = cache.find(i);
      }
      g.ResetTransform();
      g.SetSmoothingMode(Gdiplus::SmoothingModeNone);
      if (it != cache.end() && it->second.second) g.DrawImage(it->second.second.get(), pr.left, pr.top, w, h);
      if (i < (int)ep.size()) PaintMarks(g, i, pr);
    }
    if (doc.sizes.empty()) {
      SetBkMode(dc, TRANSPARENT);
      SetTextColor(dc, RGB(220, 220, 220));
      HFONT f = UiFont(Dpi(hwnd), 12);
      HGDIOBJ of = SelectObject(dc, f);
      DrawTextW(dc, tr(L"Open a PDF file (Ctrl+O) or drop it here.", L"打开 PDF 文件 (Ctrl+O) 或将文件拖放到这里。"), -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      SelectObject(dc, of);
      DeleteObject(f);
    }
  }
  void PaintMarks(Gdiplus::Graphics& g, int i, const RECT& pr) {
    float k = (float)K(i);
    g.ResetTransform();
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    g.TranslateTransform((float)pr.left, (float)pr.top);
    g.ScaleTransform(k, k);
    Gdiplus::Region clip(Gdiplus::RectF(0, 0, (pr.right - pr.left) / k, (pr.bottom - pr.top) / k));
    g.SetClip(&clip);
    auto& marks = ep[i].marks;
    for (int j = 0; j < (int)marks.size(); j++) {
      if (editBox && editPage == i && editIdx == j) continue;
      DrawMark(g, marks[j]);
    }
    if (dragMode == 3 && dragPage == i) DrawMark(g, creating);
    PaintOverlay(g, i, k);
    g.ResetClip();
    if (selPage == i && selIdx >= 0 && selIdx < (int)marks.size() && !(editBox && editIdx == selIdx)) {
      Gdiplus::RectF b = marks[selIdx].Bounds();
      Gdiplus::Pen pen(Gdiplus::Color(255, 0, 120, 215), 1 / k);
      pen.SetDashStyle(Gdiplus::DashStyleDash);
      g.DrawRectangle(&pen, b);
      float hs = 7 / k;
      Gdiplus::SolidBrush wb(Gdiplus::Color(255, 255, 255, 255));
      Gdiplus::Pen hp(Gdiplus::Color(255, 0, 120, 215), 1.2f / k);
      g.FillRectangle(&wb, b.X + b.Width - hs / 2, b.Y + b.Height - hs / 2, hs, hs);
      g.DrawRectangle(&hp, b.X + b.Width - hs / 2, b.Y + b.Height - hs / 2, hs, hs);
    }
    g.ResetTransform();
  }


  void PaintOverlay(Gdiplus::Graphics& g, int i, float k) {
    using namespace Gdiplus;
    // fillable form fields
    if (hlFields && fieldsValid) {
      SolidBrush fb(Color(48, 70, 130, 255));
      for (auto& f : fields) {
        if (f.ReadOnly() || f.IsPush() || f.type == "Sig") continue;
        for (auto& w : f.widgets) if (w.page == i) g.FillRectangle(&fb, w.rect);
      }
    } else if (hlFields && !fieldsValid && model) {
      Fields();
      if (!fields.empty()) InvalidateRect(view, nullptr, FALSE);
    }
    pdf::PageText* t = nullptr;
    auto rects = [&](int a, int b, const Brush& br) {
      if (!t) t = Text(i);
      if (!t) return;
      for (auto& r : pdf::RangeRects(*t, a, b)) g.FillRectangle(&br, r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0);
    };
    // search hits
    if (!hits.empty()) {
      SolidBrush hb(Color(80, 255, 190, 0)), cb(Color(130, 255, 110, 0));
      for (int h = 0; h < (int)hits.size(); h++) if (hits[h].page == i && h != hitIdx) rects(hits[h].a, hits[h].b, hb);
      if (hitIdx >= 0 && hitIdx < (int)hits.size() && hits[hitIdx].page == i) rects(hits[hitIdx].a, hits[hitIdx].b, cb);
    }
    // text selection
    if (tsel.Valid() && tsel.page == i && !(hitIdx >= 0 && hitIdx < (int)hits.size() && hits[hitIdx].page == i && hits[hitIdx].a == tsel.a && hits[hitIdx].b == tsel.b)) {
      SolidBrush sb(Color(90, 0, 110, 230));
      rects(tsel.a, tsel.b, sb);
    }
    // edit-text tool: run under the mouse
    if (tool == T_EDITTEXT && hoverPage == i && hoverRun >= 0) {
      if (!t) t = Text(i);
      if (t && hoverRun < (int)t->runs.size()) {
        const pdf::TextRun& r = t->runs[hoverRun];
        Pen p(Color(255, 0, 120, 215), 1.2f / k);
        g.DrawRectangle(&p, r.x0 - 1, r.y0 - 1, r.x1 - r.x0 + 2, r.y1 - r.y0 + 2);
      }
    }
    // selected comment
    if (annPage == i) {
      if (AnnotInfo* a = SelAnnot()) {
        RectF b = a->rect;
        if (dragMode == 6 || dragMode == 7) {
          Gdiplus::PointF q = ToPage(i, annDragPt), q0 = ToPage(i, dragStart);
          if (dragMode == 6) { b.X += q.X - q0.X; b.Y += q.Y - q0.Y; }
          else { b.Width = std::max(4.0f, b.Width + q.X - q0.X); b.Height = std::max(4.0f, b.Height + q.Y - q0.Y); }
        }
        b.Inflate(1.5f, 1.5f);
        Pen pen(Color(255, 0, 120, 215), 1.2f / k);
        pen.SetDashStyle(DashStyleDash);
        g.DrawRectangle(&pen, b);
        if (AnnResizable(*a)) {
          float hs = 7 / k;
          SolidBrush wb(Color(255, 255, 255, 255));
          Pen hp(Color(255, 0, 120, 215), 1.2f / k);
          g.FillRectangle(&wb, b.X + b.Width - hs / 2, b.Y + b.Height - hs / 2, hs, hs);
          g.DrawRectangle(&hp, b.X + b.Width - hs / 2, b.Y + b.Height - hs / 2, hs, hs);
        }
      }
    }
  }

  // ------------------------------------------------------------ loading / saving
  bool LoadFile(const std::wstring& p, const std::wstring& pw0 = L"") {
    HRESULT hr;
    wchar_t full[MAX_PATH * 2];
    GetFullPathNameW(p.c_str(), MAX_PATH * 2, full, nullptr);
    bytes b;
    if (!ReadFileBytes(full, b)) { ReportError(hwnd, headless, tr(L"Cannot read the file.", L"无法读取文件。")); return false; }
    std::string data(b.begin(), b.end());
    PdfDoc d;
    std::wstring pw = pw0;
    bool ok = d.Open(data, pw0, hr);
    while (!ok && hr == HRESULT_FROM_WIN32(ERROR_WRONG_PASSWORD) && !headless) {
      bool go;
      pw = InputBox(hwnd, tr(L"Password Required", L"需要密码"), tr(L"This PDF is protected. Password:", L"此 PDF 受密码保护。密码："), L"", &go);
      if (!go) return false;
      ok = d.Open(data, pw, hr);
    }
    if (!ok) {
      // The Windows engine rejected it (damaged file, or an encryption it does not support such
      // as AES-256 R6): open it with the QCOM-SmartDesk parser and render a decrypted / repaired copy.
      auto m = std::make_unique<pdf::Document>();
      std::string fixed;
      bool loaded = m->Load(data, nullptr, U8(pw));
      while (!loaded && m->needPassword && !headless) {
        bool go;
        pw = InputBox(hwnd, tr(L"Password Required", L"需要密码"), m->encrypted && !pw.empty() ? tr(L"Incorrect password. Password:", L"密码不正确。密码：") : tr(L"This PDF is protected. Password:", L"此 PDF 受密码保护。密码："), L"", &go);
        if (!go) return false;
        m = std::make_unique<pdf::Document>();
        loaded = m->Load(data, nullptr, U8(pw));
      }
      if (loaded && m->Save(fixed) && d.Open(fixed, L"", hr)) {
        ok = true;
        if (!m->encrypted) data = fixed;  // repaired copy; encrypted files keep their bytes (and password)
      }
    }
    if (!ok) { ReportError(hwnd, headless, Fmt(tr(L"Cannot open the PDF file (0x%08X).", L"无法打开 PDF 文件 (0x%08X)。"), (unsigned)hr)); return false; }
    doc = std::move(d);
    fileData.swap(data);
    password = pw;
    path = full;
    model.reset();
    ep.clear();
    undo.clear();
    redo.clear();
    dirty = false;
    selPage = selIdx = -1;
    cache.clear();
    scrollY = scrollX = 0;
    fitMode = 1;
    secMode = 0;
    newSec.reset();
    infoSet = false;
    info.clear();
    ClearDerived();
    hits.clear();
    hitIdx = -1;
    hitsValid = false;
    thumbSel.clear();
    if (!headless) {
      AddRecent(path);
      EnsureModel(true);  // text, outline, comments and form fields need the object model
      UpdateTitle();
      Relayout();
      outline = model ? model->Outline() : std::vector<pdf::OutlineItem>();
      if (!outline.empty() && !GetSettingInt(L"PdfSideClosed", 0)) { showSide = true; sideMode = 1; }
      else if (!showSide && GetSettingInt(L"PdfSide", 0)) showSide = true;
      FillOutline();
      RefreshComments();
      SetSideMode(sideMode);
      Layout();
      if (!Fields().empty()) SendMessageW(status, SB_SETTEXTW, 2, (LPARAM)tr(L"This document contains form fields: click a field to fill it in.", L"此文档包含表单域：单击表单域即可填写。"));
    }
    return true;
  }
  // Caches derived from the page objects (invalid after any rebuild).
  void ClearDerived() {
    texts.clear();
    annots.clear();
    fields.clear();
    fieldsValid = false;
    thumbs.clear();
    hitsValid = false;
    hits.clear();
    hitIdx = -1;
    tsel = TSel();
    hoverRun = hoverPage = -1;
  }
  // Creates the editable object model on first use.
  bool modelFailed = false;
  bool EnsureModel(bool quiet = false) {
    if (model) return true;
    if (doc.sizes.empty() || (quiet && modelFailed)) return false;
    auto m = std::make_unique<pdf::Document>();
    std::string err;
    if (!m->Load(fileData, &err, U8(password))) {
      modelFailed = true;
      if (quiet) return false;
      if (m->needPassword || m->locked)
        ReportError(hwnd, headless, tr(L"This PDF is encrypted with a method QCOM-SmartDesk cannot decrypt, so it can be viewed and printed, but not edited.",
                                       L"此 PDF 使用 QCOM-SmartDesk 无法解密的方式加密，只能查看和打印，不能编辑。"));
      else ReportError(hwnd, headless, tr(L"This PDF cannot be edited: its structure could not be read.", L"无法编辑此 PDF：无法读取文件结构。") + std::wstring(L"\n") + U16(err));
      return false;
    }
    ep.clear();
    for (auto& p : m->pages) ep.push_back({p, {}});
    model = std::move(m);
    if (ep.size() != doc.sizes.size()) Rebuild();
    return true;
  }
  std::vector<pdf::Page> PageList(bool flatten) {
    std::vector<pdf::Page> out;
    for (auto& e : ep) {
      pdf::Page p = e.pg;
      if (flatten && !e.marks.empty()) FlattenMarks(*model, p, e.marks);
      out.push_back(p);
    }
    return out;
  }
  // Re-renders the document from the model after page-level changes.
  bool Rebuild() {
    std::string s;
    HRESULT hr;
    if (!model->Save(s, PageList(false))) return false;
    PdfDoc d;
    if (!d.Open(s, L"", hr)) { ReportError(hwnd, headless, Fmt(tr(L"Rendering the edited document failed (0x%08X).", L"渲染编辑后的文档失败 (0x%08X)。"), (unsigned)hr)); return false; }
    doc = std::move(d);
    if (selPage >= (int)ep.size()) selPage = selIdx = -1;
    ClearDerived();
    if (annPage >= (int)ep.size()) annPage = -1;
    if (!headless) { Relayout(); RefreshComments(); if (thumbWnd) InvalidateRect(thumbWnd, nullptr, FALSE); }
    return true;
  }
  const pdf::Security* SaveSecurity() {
    if (secMode == 2) return newSec.get();
    if (secMode == 0 && model && model->encrypted && model->security() && !model->security()->key.empty()) return model->security();
    return nullptr;
  }
  // forRender: plain (unencrypted) output for printing / image export.
  bool Build(std::string& out, const std::vector<int>* only = nullptr, bool forRender = false) {
    if (!model) { if (only) { if (!EnsureModel()) return false; } else { out = fileData; return true; } }
    std::vector<pdf::Page> all = PageList(true), list;
    if (only) for (int i : *only) list.push_back(all[i]);
    pdf::SaveOptions so;
    if (!forRender) {
      so.compress = compressSave;
      so.security = SaveSecurity();
      so.setInfo = infoSet;
      so.info = info;
    }
    return model->Save(out, only ? list : all, so);
  }
  bool WriteTo(const std::wstring& target, const std::string& data) {
    std::wstring tmp = target + L".qcsdtmp";
    if (!WriteFileBytes(tmp, data)) return false;
    if (!MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { DeleteFileW(tmp.c_str()); return false; }
    return true;
  }
  bool SaveTo(const std::wstring& target) {
    CommitEdit();
    std::string s;
    if (!Build(s) || !WriteTo(target, s)) {
      ReportError(hwnd, headless, tr(L"Could not save the PDF file. It may be open in another program or read-only.", L"无法保存 PDF 文件。文件可能被其他程序占用或为只读。"));
      return false;
    }
    path = target;
    dirty = false;
    if (!headless) { AddRecent(path); UpdateTitle(); UpdateStatus(); }
    return true;
  }
  bool SaveAs() {
    std::wstring p = SaveFileDlg(hwnd, L"PDF (*.pdf)|*.pdf|", L"pdf", path.empty() ? L"document.pdf" : FileName(path));
    return !p.empty() && SaveTo(p);
  }
  bool Save() {
    if (!dirty) return true;
    return path.empty() ? SaveAs() : SaveTo(path);
  }
  bool ConfirmClose() {
    CommitEdit();
    if (!dirty) return true;
    int r = AskSave(hwnd, FileName(path));
    if (r == IDCANCEL) return false;
    if (r == IDYES) return Save();
    return true;
  }
  // A temporary rendering of the current state (with marks), for printing and image export.
  bool Snapshot(PdfDoc& out) {
    bool marks = false;
    for (auto& e : ep) marks |= !e.marks.empty();
    if (!model || !marks) return false;
    std::string s;
    HRESULT hr;
    return Build(s, nullptr, true) && out.Open(s, L"", hr);
  }
  bool SavePng(const std::wstring& out, int page) {
    if (page < 0 || page >= (int)doc.sizes.size()) return false;
    PdfDoc snap;
    PdfDoc* d = Snapshot(snap) ? &snap : &doc;
    auto b = d->Render(page, (int)(d->sizes[page].cx * 2));
    bytes png;
    return b && EncodeImage(b.get(), L"image/png", png) && WriteFileBytes(out, png);
  }

  // ------------------------------------------------------------ undo
  UState Snap() {
    UState s;
    s.ep = ep;
    if (model) { s.objs = model->Overrides(); s.root = model->root; }
    return s;
  }
  void MarkDirty() { if (!dirty) { dirty = true; UpdateTitle(); } }
  void PushUndo() {
    undo.push_back(Snap());
    if (undo.size() > 100) undo.erase(undo.begin());
    redo.clear();
    if (!dirty) { dirty = true; UpdateTitle(); }
  }
  static bool SameStructure(const std::vector<EPage>& a, const std::vector<EPage>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++) if (a[i].pg.dict != b[i].pg.dict) return false;
    return true;
  }
  void UndoRedo(bool isUndo) {
    CommitEdit();
    auto& from = isUndo ? undo : redo;
    auto& to = isUndo ? redo : undo;
    if (from.empty()) return;
    to.push_back(Snap());
    UState s = from.back();
    from.pop_back();
    bool same = SameStructure(s.ep, ep) && (!model || (s.objs == model->Overrides() && s.root == model->root));
    ep = s.ep;
    if (model) { model->RestoreOverrides(s.objs); if (s.root) model->root = s.root; }
    selPage = selIdx = -1;
    annPage = -1;
    dirty = true;
    UpdateTitle();
    if (!same) Rebuild();
    else InvalidateRect(view, nullptr, FALSE);
    UpdateStatus();
  }

  // ------------------------------------------------------------ marks
  PdfMark* Sel() { return selPage >= 0 && selPage < (int)ep.size() && selIdx >= 0 && selIdx < (int)ep[selPage].marks.size() ? &ep[selPage].marks[selIdx] : nullptr; }
  void Select(int page, int idx) {
    selPage = page;
    selIdx = idx;
    if (PdfMark* m = Sel()) SyncFromMark(*m);
    InvalidateRect(view, nullptr, FALSE);
    UpdateStatus();
  }
  COLORREF& ToolColor() {
    switch (tool) {
      case T_HILITE: case A_HILITE: return hlColor;
      case T_TEXT: case A_FREETEXT: return textColor;
      case A_UNDERLINE: return ulColor;
      case A_STRIKE: case A_SQUIGGLY: return soColor;
      case A_NOTE: return noteColor;
      default: return drawColor;
    }
  }
  void SyncFromMark(const PdfMark& m) {
    if (m.kind == PdfMark::Text) {
      fontName = m.font;
      fontSize = m.size;
      bold = m.bold;
      textColor = m.color;
      SetWindowTextW(fontCombo, fontName.c_str());
      SetWindowTextW(sizeCombo, U16(pdf::Num(fontSize, 1)).c_str());
    } else if (m.kind == PdfMark::Highlight) hlColor = m.color;
    else if (m.kind != PdfMark::Whiteout && m.kind != PdfMark::Image) {
      drawColor = m.color;
      lineW = m.width;
      SetWindowTextW(widthCombo, U16(pdf::Num(lineW, 1)).c_str());
    }
    UpdateToolUi(&m);
  }
  void UpdateToolUi(const PdfMark* m = nullptr) {
    for (int t = T_SELECT; t <= T_WHITEOUT; t++) rb.SetChecked(t, tool == t);
    for (int t = A_HILITE; t <= A_FREETEXT; t++) rb.SetChecked(t, tool == t);
    rb.SetChecked(T_EDITTEXT, tool == T_EDITTEXT);
    rb.SetChecked(E_BOLD, bold);
    COLORREF c = m ? m->color : ToolColor();
    rb.SetColorBar(E_COLOR, c);
  }
  void SetTool(int t) {
    CommitEdit();
    if (t != T_SELECT && !EnsureModel()) t = T_SELECT;
    tool = t;
    if (t != T_SELECT) { selIdx = selPage = -1; annPage = -1; }
    if (!IsMarkupTool(t)) tsel = TSel();
    hoverRun = -1;
    UpdateToolUi();
    InvalidateRect(view, nullptr, FALSE);
    UpdateStatus();
  }
  template <class F> void EditSel(F&& f) {
    PdfMark* m = Sel();
    if (!m) return;
    PushUndo();
    f(*Sel());
    InvalidateRect(view, nullptr, FALSE);
  }
  PdfMark NewMark(PdfMark::Kind k) {
    PdfMark m;
    m.kind = k;
    m.width = lineW;
    m.color = k == PdfMark::Highlight ? hlColor : k == PdfMark::Text ? textColor : drawColor;
    m.font = fontName;
    m.size = fontSize;
    m.bold = bold;
    return m;
  }
  void AddMark(int page, PdfMark m) {
    PushUndo();
    ep[page].marks.push_back(std::move(m));
    Select(page, (int)ep[page].marks.size() - 1);
  }
  void DeleteSel() {
    if (!Sel()) return;
    PushUndo();
    ep[selPage].marks.erase(ep[selPage].marks.begin() + selIdx);
    selIdx = -1;
    InvalidateRect(view, nullptr, FALSE);
    UpdateStatus();
  }
  void InsertImage() {
    if (!EnsureModel() || doc.sizes.empty()) return;
    std::wstring f = OpenFileDlg(hwnd, tr(L"Images|*.png;*.jpg;*.jpeg;*.gif;*.bmp;*.tif;*.tiff|", L"图片|*.png;*.jpg;*.jpeg;*.gif;*.bmp;*.tif;*.tiff|"));
    if (f.empty()) return;
    auto data = std::make_shared<bytes>();
    std::unique_ptr<Gdiplus::Bitmap> bmp;
    if (!ReadFileBytes(f, *data) || !(bmp = LoadImageBytes(*data))) { ErrorBox(hwnd, tr(L"The image could not be read.", L"无法读取图片。")); return; }
    int page = OpPage();
    PdfMark m = NewMark(PdfMark::Image);
    m.img = data;
    m.imgW = (int)bmp->GetWidth();
    m.imgH = (int)bmp->GetHeight();
    double pwd, phd;
    PagePt(page, pwd, phd);
    float pw = (float)pwd, ph = (float)phd;
    float w = m.imgW * 0.75f, h = m.imgH * 0.75f;  // 96 dpi
    float k = std::min({1.0f, pw * 0.5f / w, ph * 0.5f / h});
    m.w = w * k;
    m.h = h * k;
    m.x = (pw - m.w) / 2;
    m.y = (ph - m.h) / 2;
    tool = T_SELECT;
    UpdateToolUi();
    AddMark(page, m);
  }

  // ------------------------------------------------------------ inline text editing
  void BeginEdit(int page, int idx, const PdfMark& m, int annot = 0, int replaceRun = -1) {
    CommitEdit();
    CommitForm();
    editAnnot = annot;
    editReplaceRun = replaceRun;
    editPage = page;
    editIdx = idx;
    editMark = m;
    float k = (float)K(page);
    if (editFont) DeleteObject(editFont);
    editFont = CreateFontW(-(int)std::lround(m.size * k), 0, 0, 0, m.bold ? FW_BOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, m.font.c_str());
    editBox = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_AUTOHSCROLL | ES_AUTOVSCROLL | ES_WANTRETURN, 0, 0, 10, 10, view, (HMENU)(INT_PTR)9001, nullptr, nullptr);
    SendMessageW(editBox, WM_SETFONT, (WPARAM)editFont, FALSE);
    SendMessageW(editBox, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    std::wstring t;
    for (wchar_t c : m.text) { if (c == L'\n') t += L"\r\n"; else if (c != L'\r') t += c; }
    SetWindowTextW(editBox, t.c_str());
    SetWindowSubclass(editBox, [](HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) -> LRESULT {
      PdfWnd* w = (PdfWnd*)ref;
      if (msg == WM_KEYDOWN && (wp == VK_ESCAPE || (wp == VK_RETURN && GetKeyState(VK_CONTROL) < 0))) { PostMessageW(w->view, WM_COMMIT_EDIT, 0, 0); return 0; }
      if (msg == WM_CHAR && (wp == 27 || (wp == 10 && GetKeyState(VK_CONTROL) < 0))) return 0;
      if (msg == WM_KILLFOCUS) PostMessageW(w->view, WM_COMMIT_EDIT, 0, 0);
      return DefSubclassProc(h, msg, wp, lp);
    }, 1, (DWORD_PTR)this);
    PositionEdit();
    SetFocus(editBox);
    SendMessageW(editBox, EM_SETSEL, 0, -1);
    InvalidateRect(view, nullptr, FALSE);
  }
  void PositionEdit() {
    if (!editBox) return;
    int len = GetWindowTextLengthW(editBox);
    std::wstring t(len, L'\0');
    GetWindowTextW(editBox, t.data(), len + 1);
    PdfMark m = editMark;
    m.text = t + L"W";
    LayoutTextMark(m);
    RECT r = PageRc(editPage);
    double k = K(editPage);
    int x = r.left + (int)std::lround(m.x * k) - 2, y = r.top + (int)std::lround(m.y * k) - 2;
    SetWindowPos(editBox, HWND_TOP, x, y, (int)(m.w * k) + Sc(hwnd, 12), (int)(m.h * k) + Sc(hwnd, 8), SWP_NOACTIVATE);
  }
  void CommitEdit() {
    if (!editBox || committing) return;
    committing = true;
    int len = GetWindowTextLengthW(editBox);
    std::wstring t(len, L'\0');
    GetWindowTextW(editBox, t.data(), len + 1);
    std::wstring norm;
    for (size_t i = 0; i < t.size(); i++) { if (t[i] == L'\r') { norm += L'\n'; if (i + 1 < t.size() && t[i + 1] == L'\n') i++; } else norm += t[i]; }
    while (!norm.empty() && norm.back() == L'\n') norm.pop_back();
    HWND e = editBox;
    editBox = nullptr;
    DestroyWindow(e);
    int page = editPage, idx = editIdx;
    int annot = editAnnot, run = editReplaceRun;
    editAnnot = 0;
    editReplaceRun = -1;
    if (page >= 0 && page < (int)ep.size() && (annot || run >= 0)) {
      bool empty = Trim(norm).empty();
      PdfMark m = editMark;
      std::wstring orig = m.text;
      m.text = norm;
      LayoutTextMark(m);
      if (annot == -1 && !empty) {
        NewAnnot na;
        na.kind = AnnotKind::FreeText;
        na.rect = Gdiplus::RectF(m.x - 2, m.y - 1, m.w + 6, m.h + 3);
        na.font = m.font;
        na.fontSize = m.size;
        na.color = m.color;
        na.text = norm;
        editPage = editIdx = -1;
        committing = false;
        NewAnnotation(page, na);
        SetTool(T_SELECT);
        SetFocus(view);
        return;
      }
      if (annot > 0 && norm != orig) {
        annPage = page;
        annNum = annot;
        Gdiplus::RectF r(m.x - 2, m.y - 1, m.w + 6, m.h + 3);
        AnnotEdit([&] {
          if (empty) return DeleteAnnot(*model, ep[page].pg, annot, -1);
          return SetAnnotContents(*model, ep[page].pg, annot, norm) && (ResizeAnnot(*model, ep[page].pg, annot, r) || true);
        });
        if (empty) annPage = -1;
      }
      if (run >= 0 && norm != orig) ReplaceRun(page, run, editRun, m, empty);
      editPage = editIdx = -1;
      committing = false;
      if (GetFocus() == nullptr || GetFocus() == hwnd) SetFocus(view);
      InvalidateRect(view, nullptr, FALSE);
      UpdateStatus();
      return;
    }
    if (page >= 0 && page < (int)ep.size()) {
      bool empty = Trim(norm).empty();
      if (idx >= 0 && idx < (int)ep[page].marks.size()) {
        if (norm != ep[page].marks[idx].text) {
          PushUndo();
          if (empty) { ep[page].marks.erase(ep[page].marks.begin() + idx); selIdx = -1; }
          else { ep[page].marks[idx].text = norm; LayoutTextMark(ep[page].marks[idx]); Select(page, idx); }
        }
      } else if (!empty) {
        PdfMark m = editMark;
        m.text = norm;
        LayoutTextMark(m);
        AddMark(page, m);
      }
    }
    editPage = editIdx = -1;
    committing = false;
    if (GetFocus() == nullptr || GetFocus() == hwnd) SetFocus(view);
    InvalidateRect(view, nullptr, FALSE);
    UpdateStatus();
  }

  // ------------------------------------------------------------ page operations
  bool PageOpReady() {
    CommitEdit();
    return EnsureModel() && !ep.empty();
  }
  void RotatePages(const std::vector<int>& idx, int delta) {
    PushUndo();
    for (int i : idx) {
      EPage& e = ep[i];
      if (!e.marks.empty()) { FlattenMarks(*model, e.pg, e.marks); e.marks.clear(); }
      model->Rotate(e.pg, delta);
    }
    selIdx = -1;
    Rebuild();
  }
  void DeletePages(std::vector<int> idx) {
    std::sort(idx.begin(), idx.end());
    idx.erase(std::unique(idx.begin(), idx.end()), idx.end());
    if (idx.empty()) return;
    if (idx.size() >= ep.size()) { ErrorBox(hwnd, tr(L"A PDF must keep at least one page.", L"PDF 至少要保留一页。")); return; }
    PushUndo();
    for (int k = (int)idx.size() - 1; k >= 0; k--) ep.erase(ep.begin() + idx[k]);
    thumbSel.clear();
    selIdx = selPage = -1;
    clickPage = std::min(idx[0], (int)ep.size() - 1);
    Rebuild();
    GoPage(clickPage);
  }
  void MovePage(int from, int to) {
    if (from < 0 || to < 0 || from >= (int)ep.size() || to >= (int)ep.size() || from == to) return;
    PushUndo();
    EPage e = ep[from];
    ep.erase(ep.begin() + from);
    ep.insert(ep.begin() + to, e);
    selIdx = selPage = -1;
    clickPage = to;
    Rebuild();
    GoPage(to);
  }
  void InsertBlank(int at) {
    double w = 595.28, h = 841.89;
    if (!ep.empty()) model->DisplaySize(ep[std::max(0, std::min(at - 1, (int)ep.size() - 1))].pg, w, h);
    PushUndo();
    EPage e;
    e.pg = model->MakeBlank(w, h);
    ep.insert(ep.begin() + at, e);
    clickPage = at;
    Rebuild();
    GoPage(at);
  }
  bool InsertFile(const std::wstring& file, int at) {
    bytes b;
    pdf::Document other;
    if (!ReadFileBytes(file, b) || !other.Load(std::string(b.begin(), b.end()))) {
      if (other.needPassword) { ReportError(hwnd, headless, tr(L"Pages cannot be inserted from an encrypted PDF.", L"无法从加密的 PDF 插入页面。")); return false; }
      ReportError(hwnd, headless, tr(L"The PDF file to insert could not be read.", L"无法读取要插入的 PDF 文件。"));
      return false;
    }
    if (other.locked) { ReportError(hwnd, headless, tr(L"Pages cannot be inserted from an encrypted PDF.", L"无法从加密的 PDF 插入页面。")); return false; }
    std::vector<pdf::Page> pages = model->Absorb(other);
    PushUndo();
    at = std::max(0, std::min(at, (int)ep.size()));
    for (size_t i = 0; i < pages.size(); i++) ep.insert(ep.begin() + at + i, EPage{pages[i], {}});
    clickPage = at;
    Rebuild();
    if (!headless) GoPage(at);
    return true;
  }
  void Extract() {
    if (!PageOpReady()) return;
    bool go;
    std::wstring spec = InputBox(hwnd, tr(L"Extract Pages", L"提取页面"), tr(L"Pages to extract (e.g. 1-3,5):", L"要提取的页面（例如 1-3,5）："), std::to_wstring(OpPage() + 1), &go);
    if (!go) return;
    std::vector<int> idx = ParsePages(spec, (int)ep.size());
    if (idx.empty()) { ErrorBox(hwnd, tr(L"Invalid page range.", L"页码范围无效。")); return; }
    std::wstring p = SaveFileDlg(hwnd, L"PDF (*.pdf)|*.pdf|", L"pdf", ReplaceExt(FileName(path), L"") + L"_extract.pdf");
    if (p.empty()) return;
    std::string s;
    if (!Build(s, &idx) || !WriteTo(p, s)) ErrorBox(hwnd, tr(L"Could not save the PDF file.", L"无法保存 PDF 文件。"));
    else if (MessageBoxW(hwnd, tr(L"Pages extracted. Open the new file?", L"页面已提取。是否打开新文件？"), L"QCOM-SmartDesk", MB_YESNO | MB_ICONINFORMATION) == IDYES) OpenPdf(p);
  }


  // ------------------------------------------------------------ derived page data
  pdf::PageText* Text(int i) {
    if (i < 0 || i >= (int)doc.sizes.size() || !EnsureModel(true) || i >= (int)ep.size()) return nullptr;
    auto it = texts.find(i);
    if (it == texts.end()) it = texts.emplace(i, std::make_shared<pdf::PageText>(pdf::ExtractText(*model, ep[i].pg))).first;
    return it->second.get();
  }
  std::vector<AnnotInfo>* Annots(int i) {
    if (i < 0 || i >= (int)doc.sizes.size() || !EnsureModel(true) || i >= (int)ep.size()) return nullptr;
    auto it = annots.find(i);
    if (it == annots.end()) it = annots.emplace(i, ListAnnots(*model, ep[i].pg)).first;
    return &it->second;
  }
  std::vector<FormField>& Fields() {
    if (!fieldsValid) {
      fields.clear();
      if (model) {
        std::vector<pdf::Page> pl;
        for (auto& e : ep) pl.push_back(e.pg);
        fields = ListFields(*model, pl);
      }
      fieldsValid = true;
    }
    return fields;
  }
  AnnotInfo* SelAnnot() {
    if (annPage < 0) return nullptr;
    auto* list = Annots(annPage);
    if (!list) return nullptr;
    for (auto& a : *list) if (a.num == annNum && (annNum || a.index == annIndex)) return &a;
    return nullptr;
  }
  void SelectAnnot(int page, int num, int index = -1) {
    annPage = page;
    annNum = num;
    annIndex = index;
    if (page >= 0) { selIdx = selPage = -1; tsel = TSel(); }
    if (AnnotInfo* a = SelAnnot()) if (a->hasColor) rb.SetColorBar(E_COLOR, a->color);
    InvalidateRect(view, nullptr, FALSE);
    if (clist) InvalidateRect(clist, nullptr, FALSE);
    UpdateStatus();
  }
  int HitAnnotAt(int page, POINT p) {
    auto* list = Annots(page);
    if (!list) return -1;
    Gdiplus::PointF q = ToPage(page, p);
    float tol = (float)(Sc(hwnd, 3) / K(page));
    for (int j = (int)list->size() - 1; j >= 0; j--) {
      const AnnotInfo& a = (*list)[j];
      if (a.widget || a.link || a.hidden) continue;
      if (HitAnnot(a, q.X, q.Y, tol)) return j;
    }
    return -1;
  }
  bool AnnResizable(const AnnotInfo& a) { return a.editable && (a.kind == AnnotKind::Square || a.kind == AnnotKind::Circle || a.kind == AnnotKind::FreeText); }
  bool HitAnnHandle(POINT p) {
    AnnotInfo* a = SelAnnot();
    if (!a || !AnnResizable(*a)) return false;
    RECT r = PageRc(annPage);
    double k = K(annPage);
    int hx = r.left + (int)((a->rect.X + a->rect.Width) * k), hy = r.top + (int)((a->rect.Y + a->rect.Height) * k);
    return abs(p.x - hx) <= Sc(hwnd, 6) && abs(p.y - hy) <= Sc(hwnd, 6);
  }
  // Applies an annotation change made through 'f' (returns false = nothing changed) with undo.
  template <class F> bool AnnotEdit(F&& f) {
    if (!model) return false;
    UState before = Snap();
    if (!f()) return false;
    undo.push_back(before);
    if (undo.size() > 100) undo.erase(undo.begin());
    redo.clear();
    if (!dirty) { dirty = true; UpdateTitle(); }
    int page = annPage, num = annNum;
    Rebuild();
    annPage = page;
    annNum = num;
    InvalidateRect(view, nullptr, FALSE);
    UpdateStatus();
    return true;
  }
  int NewAnnotation(int page, const NewAnnot& na) {
    int num = 0;
    AnnotEdit([&] { num = AddAnnot(*model, ep[page].pg, na); return num > 0; });
    if (num) SelectAnnot(page, num);
    return num;
  }
  void DeleteSelAnnot() {
    AnnotInfo* a = SelAnnot();
    if (!a) return;
    int page = annPage, num = a->num, idx = a->index;
    AnnotEdit([&] { return DeleteAnnot(*model, ep[page].pg, num, idx); });
    annPage = -1;
    InvalidateRect(view, nullptr, FALSE);
  }
  bool EditAnnotText(int page, int num) {
    auto* list = Annots(page);
    if (!list) return false;
    AnnotInfo a;
    for (auto& x : *list) if (x.num == num) a = x;
    if (!a.num) return false;
    if (a.kind == AnnotKind::FreeText && a.editable) {
      PdfMark m;
      m.kind = PdfMark::Text;
      FreeTextStyle(*model, num, m.font, m.size, m.color);
      m.text = a.contents;
      m.x = a.rect.X + 2;
      m.y = a.rect.Y + 1;
      LayoutTextMark(m);
      BeginEdit(page, -1, m, num);
      return true;
    }
    std::vector<DlgField> f(2);
    f[0].kind = DlgField::Label;
    f[0].label = AnnotKindName(a) + (a.author.empty() ? L"" : L"  \u00B7  " + a.author) + (a.date.empty() ? L"" : L"  \u00B7  " + FormatPdfDate(a.date));
    f[1].kind = DlgField::Multiline;
    f[1].label = tr(L"Comment:", L"注释内容：");
    f[1].value = a.contents;
    if (!FieldsDialog(hwnd, tr(L"Edit Comment", L"编辑注释"), f)) return false;
    if (f[1].value == a.contents) return false;
    std::wstring t = f[1].value;
    annPage = page;
    annNum = num;
    return AnnotEdit([&] { return SetAnnotContents(*model, ep[page].pg, num, t); });
  }
  void RecolorSelAnnot(COLORREF c) {
    AnnotInfo* a = SelAnnot();
    if (!a || !a->editable) return;
    int page = annPage, num = a->num;
    AnnotEdit([&] { return SetAnnotColor(*model, ep[page].pg, num, c); });
  }
  COLORREF AnnotToolColor(int t) {
    switch (t) {
      case A_HILITE: return hlColor;
      case A_UNDERLINE: return ulColor;
      case A_STRIKE: case A_SQUIGGLY: return soColor;
      case A_NOTE: return noteColor;
      case A_FREETEXT: return textColor;
      default: return drawColor;
    }
  }
  void MarkupSelection(int toolId) {
    if (!tsel.Valid()) return;
    pdf::PageText* t = Text(tsel.page);
    if (!t) return;
    NewAnnot na;
    na.kind = MarkupKind(toolId);
    na.color = AnnotToolColor(toolId);
    for (auto& r : pdf::RangeRects(*t, tsel.a, tsel.b)) na.quads.push_back(Gdiplus::RectF(r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0));
    na.text = pdf::RangeText(*t, tsel.a, tsel.b);
    if (na.text.size() > 200) na.text = na.text.substr(0, 200) + L"\u2026";
    int page = tsel.page;
    tsel = TSel();
    if (!na.quads.empty()) NewAnnotation(page, na);
  }
  void CreateNote(int page, Gdiplus::PointF q) {
    std::vector<DlgField> f(1);
    f[0].kind = DlgField::Multiline;
    f[0].label = tr(L"Note:", L"便笺内容：");
    if (!FieldsDialog(hwnd, tr(L"Sticky Note", L"便笺"), f)) return;
    NewAnnot na;
    na.kind = AnnotKind::Note;
    na.rect = Gdiplus::RectF(q.X - 10, q.Y - 10, 20, 20);
    na.color = noteColor;
    na.text = f[0].value;
    NewAnnotation(page, na);
  }

  // ------------------------------------------------------------ forms
  bool WidgetAt(int page, POINT p, int& fi, int& wi) {
    if (!model) return false;
    auto& fs = Fields();
    Gdiplus::PointF q = ToPage(page, p);
    for (int i = 0; i < (int)fs.size(); i++)
      for (int k = 0; k < (int)fs[i].widgets.size(); k++)
        if (fs[i].widgets[k].page == page && fs[i].widgets[k].rect.Contains(q)) { fi = i; wi = k; return true; }
    return false;
  }
  bool SetField(int fi, const std::wstring& value) {
    auto& fs = Fields();
    if (fi < 0 || fi >= (int)fs.size()) return false;
    FormField f = fs[fi];
    if (f.value == value && !f.IsCheck()) return false;
    UState before = Snap();
    std::vector<pdf::Page> pl;
    for (auto& e : ep) pl.push_back(e.pg);
    if (!SetFieldValue(*model, pl, f, value)) return false;
    undo.push_back(before);
    redo.clear();
    if (!dirty) { dirty = true; UpdateTitle(); }
    Rebuild();
    return true;
  }
  bool FormClick(int page, POINT p) {
    int fi, wi;
    if (!WidgetAt(page, p, fi, wi)) return false;
    FormField f = Fields()[fi];
    if (f.ReadOnly() || f.IsPush() || f.type == "Sig") return true;
    if (f.IsCheck()) { SetField(fi, f.value.empty() || f.value == L"Off" ? L"Yes" : L"Off"); return true; }
    if (f.IsRadio()) { std::wstring on = U16(f.widgets[wi].onState); if (!on.empty() && on != f.value) SetField(fi, on); return true; }
    if (f.type == "Ch") {
      HMENU m = CreatePopupMenu();
      for (size_t i = 0; i < f.options.size() && i < 500; i++) AppendMenuW(m, MF_STRING | (f.options[i].first == f.value ? MF_CHECKED : 0), 1 + i, f.options[i].second.c_str());
      RECT r = PageRc(page);
      double k = K(page);
      POINT sp = {r.left + (int)(f.widgets[wi].rect.X * k), r.top + (int)((f.widgets[wi].rect.Y + f.widgets[wi].rect.Height) * k)};
      ClientToScreen(view, &sp);
      int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, sp.x, sp.y, 0, hwnd, nullptr);
      DestroyMenu(m);
      if (c > 0) SetField(fi, f.options[c - 1].first);
      return true;
    }
    if (f.type == "Tx") { BeginFormEdit(fi, wi); return true; }
    return false;
  }
  void BeginFormEdit(int fi, int wi) {
    CommitForm();
    FormField& f = Fields()[fi];
    const FormWidget& w = f.widgets[wi];
    formField = fi;
    formWidget = wi;
    double k = K(w.page);
    RECT r = PageRc(w.page);
    float fs = f.fontSize > 0 ? f.fontSize : std::min(12.0f, std::max(6.0f, w.rect.Height * 0.62f));
    if (formFont) DeleteObject(formFont);
    formFont = CreateFontW(-(int)std::lround(fs * k), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Arial");
    DWORD style = WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL;
    if (f.Multiline()) style = WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN;
    if (f.Password()) style |= ES_PASSWORD;
    if (f.quadding == 1) style |= ES_CENTER;
    else if (f.quadding == 2) style |= ES_RIGHT;
    std::wstring t;
    for (wchar_t c : f.value) { if (c == L'\n') t += L"\r\n"; else if (c != L'\r') t += c; }
    formEdit = CreateWindowExW(0, L"EDIT", t.c_str(), style, r.left + (int)(w.rect.X * k), r.top + (int)(w.rect.Y * k), std::max(20, (int)(w.rect.Width * k)), std::max(12, (int)(w.rect.Height * k)), view,
                               (HMENU)(INT_PTR)9002, nullptr, nullptr);
    SendMessageW(formEdit, WM_SETFONT, (WPARAM)formFont, FALSE);
    if (f.maxLen > 0) SendMessageW(formEdit, EM_SETLIMITTEXT, f.maxLen, 0);
    SetWindowSubclass(formEdit, [](HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) -> LRESULT {
      PdfWnd* w = (PdfWnd*)ref;
      bool multi = (GetWindowLongW(h, GWL_STYLE) & ES_MULTILINE) != 0;
      if (msg == WM_KEYDOWN && wp == VK_ESCAPE) { w->CancelForm(); return 0; }
      if (msg == WM_KEYDOWN && ((wp == VK_RETURN && (!multi || GetKeyState(VK_CONTROL) < 0)) || wp == VK_TAB)) {
        bool tab = wp == VK_TAB, back = GetKeyState(VK_SHIFT) < 0;
        PostMessageW(w->view, WM_COMMIT_EDIT, tab ? (back ? 3 : 2) : 1, 0);
        return 0;
      }
      if (msg == WM_CHAR && (wp == 27 || wp == 9 || (wp == L'\r' && (!multi || GetKeyState(VK_CONTROL) < 0)) || wp == 10)) return 0;
      if (msg == WM_KILLFOCUS) PostMessageW(w->view, WM_COMMIT_EDIT, 1, 0);
      return DefSubclassProc(h, msg, wp, lp);
    }, 1, (DWORD_PTR)this);
    SetFocus(formEdit);
    SendMessageW(formEdit, EM_SETSEL, 0, -1);
  }
  void CancelForm() {
    if (!formEdit) return;
    HWND e = formEdit;
    formEdit = nullptr;
    DestroyWindow(e);
    SetFocus(view);
  }
  // next: 0 none, 1 following field, -1 previous field
  void CommitForm(int next = 0) {
    if (!formEdit) return;
    int len = GetWindowTextLengthW(formEdit);
    std::wstring t(len, L'\0');
    GetWindowTextW(formEdit, t.data(), len + 1);
    std::wstring norm;
    for (wchar_t c : t) if (c != L'\r') norm += c;
    HWND e = formEdit;
    formEdit = nullptr;
    DestroyWindow(e);
    int fi = formField;
    int count = (int)Fields().size();
    SetField(fi, norm);
    if (next && count) {
      auto& fs = Fields();
      for (int step = 1; step <= count; step++) {
        int j = ((fi + next * step) % count + count) % count;
        if (fs[j].type == "Tx" && !fs[j].ReadOnly() && !fs[j].widgets.empty()) {
          GoPageIfHidden(fs[j].widgets[0].page);
          BeginFormEdit(j, 0);
          return;
        }
      }
    }
    SetFocus(view);
  }
  void GoPageIfHidden(int page) {
    RECT rc, r = PageRc(page), x;
    GetClientRect(view, &rc);
    if (!IntersectRect(&x, &rc, &r)) GoPage(page);
  }

  // ------------------------------------------------------------ text selection / copy
  void CopySelection() {
    if (!tsel.Valid()) return;
    pdf::PageText* t = Text(tsel.page);
    if (!t) return;
    std::wstring s = pdf::RangeText(*t, tsel.a, tsel.b);
    if (s.empty() || !OpenClipboard(hwnd)) return;
    EmptyClipboard();
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
    if (g) {
      memcpy(GlobalLock(g), s.c_str(), (s.size() + 1) * sizeof(wchar_t));
      GlobalUnlock(g);
      SetClipboardData(CF_UNICODETEXT, g);
    }
    CloseClipboard();
  }
  void SelectAllText() {
    int page = OpPage();
    pdf::PageText* t = Text(page);
    if (!t || t->glyphs.empty()) return;
    tsel = {page, 0, (int)t->glyphs.size() - 1};
    InvalidateRect(view, nullptr, FALSE);
  }
  void SelectWord(int page, int g) {
    pdf::PageText* t = Text(page);
    if (!t) return;
    auto word = [&](int i) { return i >= 0 && i < (int)t->glyphs.size() && !t->glyphs[i].space && !t->glyphs[i].u.empty() && (iswalnum(t->glyphs[i].u[0]) || t->glyphs[i].u[0] > 0x2E80); };
    int a = g, b = g;
    if (word(g)) {
      while (word(a - 1) && t->glyphs[a - 1].run == t->glyphs[g].run) a--;
      while (word(b + 1) && t->glyphs[b + 1].run == t->glyphs[g].run) b++;
    }
    tsel = {page, a, b};
  }

  // ------------------------------------------------------------ edit existing text
  // White-out over the original run plus the new text as a mark with matched font, size and position.
  // The original glyphs are removed from the content stream (falls back to a white-out box when
  // the run cannot be rewritten, e.g. text inside a form XObject).
  void ReplaceRun(int page, int runIdx, const pdf::TextRun& run, const PdfMark& m, bool empty) {
    PushUndo();
    pdf::PageText* t = Text(page);
    bool removed = t && runIdx >= 0 && runIdx < (int)t->runs.size() && pdf::RemoveRuns(*model, ep[page].pg, *t, {runIdx});
    if (!removed) {
      PdfMark wo = NewMark(PdfMark::Whiteout);
      float pad = 0.06f * run.size;
      wo.x = run.x0 - 0.5f;
      wo.y = run.y0 - pad;
      wo.w = run.x1 - run.x0 + 1.0f;
      wo.h = run.y1 - run.y0 + 2 * pad;
      ep[page].marks.push_back(wo);
    }
    if (!empty) ep[page].marks.push_back(m);
    texts.erase(page);
    if (removed) Rebuild();
  }
  PdfMark RunMark(const pdf::TextRun& run, const std::wstring& text) {
    PdfMark m;
    m.kind = PdfMark::Text;
    m.text = text;
    m.font = MapPdfFont(run, text);
    m.bold = run.bold;
    m.italic = run.italic;
    m.size = std::max(2.0f, run.size);
    m.color = RGB((run.color >> 16) & 0xFF, (run.color >> 8) & 0xFF, run.color & 0xFF);
    m.x = run.x0;
    m.y = run.baseline - TextMarkAscent(m) * m.size;
    LayoutTextMark(m);
    return m;
  }
  void EditRunAt(int page, Gdiplus::PointF q) {
    pdf::PageText* t = Text(page);
    if (!t) return;
    int r = pdf::RunAt(*t, q.X, q.Y);
    if (r < 0) return;
    const pdf::TextRun run = t->runs[r];
    std::wstring text = pdf::RangeText(*t, run.first, run.first + run.count - 1);
    PdfMark m = RunMark(run, text);
    editRun = run;
    BeginEdit(page, -1, m, 0, r);
  }
  void Navigate(int page, double userTop) {
    if (page < 0 || page >= (int)doc.sizes.size()) return;
    double y = 0;
    if (userTop >= 0 && model && page < (int)ep.size()) {
      std::string dm = model->DisplayMatrix(ep[page].pg);
      double m[6] = {1, 0, 0, -1, 0, 0};
      sscanf(dm.c_str(), "%lf %lf %lf %lf %lf %lf", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]);
      // display (x, y) -> user: X = a x + c y + e, Y = b x + d y + f; the target is a user Y
      if (std::fabs(m[3]) > 0.5) y = (userTop - m[5]) / m[3];       // 0 / 180 degrees
      else if (std::fabs(m[1]) > 0.5) y = 0;                          // 90 / 270: Y maps to display x
      double w, h;
      PagePt(page, w, h);
      y = std::max(0.0, std::min(h, y));
    }
    scrollY = PageTop(page) - Gap() + (int)(y * K(page));
    UpdateScroll();
    InvalidateRect(view, nullptr, FALSE);
    UpdateStatus();
  }
  // Scrolls so that a display rectangle of a page is visible.
  void Reveal(int page, const Gdiplus::RectF& r) {
    RECT rc;
    GetClientRect(view, &rc);
    double k = K(page);
    int top = PageTop(page) + (int)(r.Y * k), bottom = PageTop(page) + (int)((r.Y + r.Height) * k);
    if (top < scrollY + Gap() || bottom > scrollY + rc.bottom - Gap()) scrollY = top - rc.bottom / 3;
    UpdateScroll();
    InvalidateRect(view, nullptr, FALSE);
    UpdateStatus();
  }

  // ------------------------------------------------------------ find
  void ShowFind(bool on) {
    if (!findBar) return;
    ShowWindow(findBar, on ? SW_SHOW : SW_HIDE);
    Layout();
    if (on) {
      if (tsel.Valid()) {
        pdf::PageText* t = Text(tsel.page);
        if (t) {
          std::wstring s = pdf::RangeText(*t, tsel.a, tsel.b);
          if (!s.empty() && s.size() < 100 && s.find(L'\n') == std::wstring::npos) SetWindowTextW(findEdit, s.c_str());
        }
      }
      SetFocus(findEdit);
      SendMessageW(findEdit, EM_SETSEL, 0, -1);
    } else {
      hits.clear();
      hitIdx = -1;
      SetFocus(view);
      InvalidateRect(view, nullptr, FALSE);
    }
  }
  bool RunSearch() {
    int len = GetWindowTextLengthW(findEdit);
    std::wstring q(len, L'\0');
    GetWindowTextW(findEdit, q.data(), len + 1);
    bool mc = SendMessageW(findCase, BM_GETCHECK, 0, 0) == BST_CHECKED, ww = SendMessageW(findWord, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (hitsValid && q == findQuery && mc == findMatchCase && ww == findWholeWord) return false;
    findQuery = q;
    findMatchCase = mc;
    findWholeWord = ww;
    hits.clear();
    hitIdx = -1;
    hitsValid = true;
    if (Trim(q).empty()) return true;
    HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    for (int i = 0; i < (int)doc.sizes.size(); i++) {
      pdf::PageText* t = Text(i);
      if (!t) break;
      for (auto& h : pdf::FindText(*t, q, mc, ww)) hits.push_back({i, h.first, h.second});
    }
    SetCursor(old);
    return true;
  }
  void FindStep(int dir) {
    if (!findBar) return;
    if (!IsWindowVisible(findBar)) { ShowFind(true); return; }
    bool fresh = RunSearch();
    if (hits.empty()) {
      SetWindowTextW(findLabel, Trim(findQuery).empty() ? L"" : tr(L"No matches", L"无匹配项"));
      InvalidateRect(view, nullptr, FALSE);
      if (!Trim(findQuery).empty() && !model) SetWindowTextW(findLabel, tr(L"Text is not available", L"无法读取文本"));
      return;
    }
    if (fresh || hitIdx < 0) {
      int cur = CurrentPage();
      hitIdx = 0;
      for (int i = 0; i < (int)hits.size(); i++) if (hits[i].page >= cur) { hitIdx = i; break; }
      if (dir < 0 && !fresh) hitIdx = (hitIdx - 1 + (int)hits.size()) % (int)hits.size();
    } else hitIdx = (hitIdx + dir + (int)hits.size()) % (int)hits.size();
    const Hit& h = hits[hitIdx];
    tsel = {h.page, h.a, h.b};
    if (pdf::PageText* t = Text(h.page)) {
      auto rs = pdf::RangeRects(*t, h.a, h.b);
      if (!rs.empty()) Reveal(h.page, Gdiplus::RectF(rs[0].x0, rs[0].y0, rs[0].x1 - rs[0].x0, rs[0].y1 - rs[0].y0));
    }
    SetWindowTextW(findLabel, Fmt(tr(L"%d of %d", L"第 %d 个，共 %d 个"), hitIdx + 1, (int)hits.size()).c_str());
    InvalidateRect(view, nullptr, FALSE);
  }

  // ------------------------------------------------------------ navigation pane
  void SetSideMode(int mode) {
    sideMode = mode;
    if (!side) return;
    ShowWindow(thumbWnd, mode == 0 ? SW_SHOW : SW_HIDE);
    ShowWindow(tree, mode == 1 ? SW_SHOW : SW_HIDE);
    ShowWindow(clist, mode == 2 ? SW_SHOW : SW_HIDE);
    if (mode == 2) RefreshComments();
    InvalidateRect(side, nullptr, TRUE);
    rb.SetChecked(V_SIDE, showSide);
    rb.SetChecked(V_THUMBS, showSide && mode == 0);
    rb.SetChecked(V_BOOKMARKS, showSide && mode == 1);
    rb.SetChecked(V_COMMENTS, showSide && mode == 2);
  }
  void ShowSide(bool on, int mode = -1) {
    showSide = on;
    SetSettingInt(L"PdfSide", on ? 1 : 0);
    if (!on) SetSettingInt(L"PdfSideClosed", 1);
    else SetSettingInt(L"PdfSideClosed", 0);
    if (mode >= 0) sideMode = mode;
    SetSideMode(sideMode);
    Layout();
  }
  void FillOutline() {
    if (!tree) return;
    SendMessageW(tree, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(tree);
    std::vector<HTREEITEM> parents;
    for (size_t i = 0; i < outline.size(); i++) {
      const auto& o = outline[i];
      TVINSERTSTRUCTW ins = {};
      ins.hParent = o.level > 0 && o.level <= (int)parents.size() ? parents[o.level - 1] : TVI_ROOT;
      ins.hInsertAfter = TVI_LAST;
      ins.item.mask = TVIF_TEXT | TVIF_PARAM;
      std::wstring t = o.title.empty() ? L"\u2014" : o.title;
      ins.item.pszText = t.data();
      ins.item.lParam = (LPARAM)i;
      HTREEITEM h = TreeView_InsertItem(tree, &ins);
      if ((int)parents.size() > o.level) parents.resize(o.level);
      parents.push_back(h);
    }
    // expand items flagged open
    std::function<void(HTREEITEM)> expand = [&](HTREEITEM h) {
      for (; h; h = TreeView_GetNextSibling(tree, h)) {
        TVITEMW it = {TVIF_PARAM};
        it.hItem = h;
        TreeView_GetItem(tree, &it);
        if ((size_t)it.lParam < outline.size() && outline[it.lParam].open) TreeView_Expand(tree, h, TVE_EXPAND);
        expand(TreeView_GetChild(tree, h));
      }
    };
    expand(TreeView_GetRoot(tree));
    if (outline.empty()) {
      TVINSERTSTRUCTW ins = {};
      ins.hParent = TVI_ROOT;
      ins.item.mask = TVIF_TEXT | TVIF_PARAM;
      std::wstring t = tr(L"(This document has no bookmarks)", L"（此文档没有书签）");
      ins.item.pszText = t.data();
      ins.item.lParam = -1;
      TreeView_InsertItem(tree, &ins);
    }
    SendMessageW(tree, WM_SETREDRAW, TRUE, 0);
  }
  void OnBookmark(int idx) {
    if (idx < 0 || idx >= (int)outline.size()) return;
    const auto& o = outline[idx];
    for (int i = 0; i < (int)ep.size(); i++)
      if (o.pageNum && ep[i].pg.orig == o.pageNum) { Navigate(i, o.top); return; }
  }
  void RefreshComments() {
    if (!clist) return;
    comments.clear();
    if (model) {
      for (int i = 0; i < (int)ep.size(); i++) {
        auto* list = Annots(i);
        if (!list) continue;
        for (auto& a : *list) if (!a.widget && !a.link) comments.push_back({i, a});
      }
    }
    SendMessageW(clist, WM_SETREDRAW, FALSE, 0);
    SendMessageW(clist, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < comments.size(); i++) SendMessageW(clist, LB_ADDSTRING, 0, (LPARAM)i);
    if (comments.empty()) SendMessageW(clist, LB_ADDSTRING, 0, (LPARAM)-1);
    SendMessageW(clist, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(clist, nullptr, TRUE);
  }
  void OnCommentClick(int i, bool edit) {
    if (i < 0 || i >= (int)comments.size()) return;
    const Comment& c = comments[i];
    SelectAnnot(c.page, c.a.num, c.a.index);
    Reveal(c.page, c.a.rect);
    if (edit && c.a.num) EditAnnotText(c.page, c.a.num);
  }
  std::vector<int> TargetPages() {
    if (thumbFocus && !thumbSel.empty()) return std::vector<int>(thumbSel.begin(), thumbSel.end());
    return {OpPage()};
  }
  void MovePagesTo(std::vector<int> sel, int at) {
    std::sort(sel.begin(), sel.end());
    if (sel.empty()) return;
    std::vector<EPage> out;
    std::set<int> s(sel.begin(), sel.end());
    for (int i = 0; i < at && i < (int)ep.size(); i++) if (!s.count(i)) out.push_back(ep[i]);
    int first = (int)out.size();
    for (int i : sel) out.push_back(ep[i]);
    for (int i = at; i < (int)ep.size(); i++) if (!s.count(i)) out.push_back(ep[i]);
    bool same = true;
    for (size_t i = 0; i < out.size(); i++) if (out[i].pg.dict != ep[i].pg.dict || out[i].marks.size() != ep[i].marks.size()) same = false;
    if (same) return;
    PushUndo();
    ep = out;
    selIdx = selPage = -1;
    thumbSel.clear();
    for (int k = 0; k < (int)sel.size(); k++) thumbSel.insert(first + k);
    clickPage = first;
    Rebuild();
    GoPage(first);
  }

  // ------------------------------------------------------------ protection / properties
  void Protect() {
    if (!PageOpReady()) return;
    std::vector<DlgField> f(5);
    f[0].kind = DlgField::Combo;
    f[0].label = tr(L"Encryption:", L"加密方式：");
    f[0].options = {L"AES-256", L"AES-128", L"RC4-128"};
    f[1].kind = DlgField::Password;
    f[1].label = tr(L"Open password:", L"打开密码：");
    f[2].kind = DlgField::Password;
    f[2].label = tr(L"Confirm password:", L"确认密码：");
    f[3].kind = DlgField::Password;
    f[3].label = tr(L"Permissions password:", L"权限密码：");
    f[4].kind = DlgField::Check;
    f[4].label = tr(L"Allow printing and copying without the permissions password", L"无需权限密码即可打印和复制");
    f[4].checked = true;
    for (;;) {
      if (!FieldsDialog(hwnd, tr(L"Encrypt with Password", L"使用密码加密"), f)) return;
      if (f[1].value.empty()) { ErrorBox(hwnd, tr(L"Enter a password to open the document.", L"请输入打开文档的密码。")); continue; }
      if (f[1].value != f[2].value) { ErrorBox(hwnd, tr(L"The passwords do not match.", L"两次输入的密码不一致。")); f[2].value.clear(); continue; }
      break;
    }
    const char* methods[] = {"aes256", "aes128", "rc4"};
    newSec = std::make_unique<pdf::Security>();
    int32_t perms = f[4].checked ? -4 : (int32_t)0xFFFFF7E8u;  // print (bits 3, 12) and copy (bit 5) cleared
    std::string owner = U8(f[3].value);
    if (owner.empty() && !f[4].checked) {  // restrictions need an owner password different from the open password
      static const char* hex = "0123456789abcdef";
      for (unsigned char c : pdf::RandomBytes(16)) { owner += hex[c >> 4]; owner += hex[c & 15]; }
    }
    newSec->Create(methods[std::clamp(f[0].sel, 0, 2)], U8(f[1].value), owner, pdf::RandomBytes(16), perms);
    secMode = 2;
    MarkDirty();
    UpdateStatus();
    InfoBox(hwnd, tr(L"The document will be encrypted when you save it.", L"保存文档时将对其加密。"));
  }
  void Unprotect() {
    if (!PageOpReady()) return;
    if (!SaveSecurity()) { InfoBox(hwnd, tr(L"This document is not encrypted.", L"此文档未加密。")); return; }
    secMode = 1;
    newSec.reset();
    MarkDirty();
    UpdateStatus();
    InfoBox(hwnd, tr(L"The password protection will be removed when you save the document.", L"保存文档时将移除密码保护。"));
  }
  std::wstring SecurityText() {
    const pdf::Security* s = model ? SaveSecurity() : nullptr;
    if (!s) return tr(L"None", L"无");
    return s->R >= 5 ? L"AES-256" : s->stmF == pdf::Cipher::AESV2 ? L"AES-128" : Fmt(L"RC4-%d", s->lengthBytes * 8);
  }
  void Properties() {
    if (doc.sizes.empty()) return;
    EnsureModel(true);
    auto cur = [&](const char* k) {
      for (auto& kv : info) if (kv.first == k) return kv.second;
      return model ? model->InfoText(k) : std::wstring();
    };
    std::vector<DlgField> f(9);
    f[0].kind = DlgField::Label;
    f[0].label = path;
    f[1].kind = DlgField::Label;
    f[1].label = Fmt(tr(L"Pages: %d    Page size: %.1f x %.1f mm    Size: %.1f KB", L"页数：%d    页面大小：%.1f x %.1f 毫米    文件大小：%.1f KB"), (int)doc.sizes.size(),
                     doc.sizes[0].cx * 25.4 / 96, doc.sizes[0].cy * 25.4 / 96, fileData.size() / 1024.0);
    f[2].kind = DlgField::Label;
    f[2].label = std::wstring(tr(L"Producer: ", L"PDF 制作程序：")) + (model ? model->InfoText("Producer") : L"") + L"    " + tr(L"Security: ", L"安全性：") + SecurityText();
    const char* keys[] = {"Title", "Author", "Subject", "Keywords", "Creator"};
    const wchar_t* en[] = {L"Title:", L"Author:", L"Subject:", L"Keywords:", L"Application:"};
    const wchar_t* zh[] = {L"标题：", L"作者：", L"主题：", L"关键词：", L"应用程序："};
    for (int i = 0; i < 5; i++) {
      f[3 + i].label = tr(en[i], zh[i]);
      f[3 + i].value = cur(keys[i]);
    }
    f[8].kind = DlgField::Check;
    f[8].label = tr(L"Optimize (compress) the file when saving", L"保存时优化（压缩）文件");
    f[8].checked = compressSave;
    if (!FieldsDialog(hwnd, tr(L"Document Properties", L"文档属性"), f, 520)) return;
    if (f[8].checked != compressSave) {
      compressSave = f[8].checked;
      SetSettingInt(L"PdfCompress", compressSave);
      rb.SetChecked(S_COMPRESS, compressSave);
    }
    if (!model) return;
    std::vector<std::pair<std::string, std::wstring>> ni;
    bool changed = false;
    for (int i = 0; i < 5; i++) {
      ni.push_back({keys[i], f[3 + i].value});
      if (f[3 + i].value != cur(keys[i])) changed = true;
    }
    if (!changed) return;
    MarkDirty();
    info = ni;
    infoSet = true;
  }

  bool FocusEdit() {
    HWND f = GetFocus();
    if (!f) return false;
    wchar_t cls[16] = {};
    GetClassNameW(f, cls, 16);
    return lstrcmpiW(cls, L"Edit") == 0;
  }
  void Command(int id, int code, HWND ctl) {
    if (ctl && ctl == pageBox) return;
    if (ctl && ctl == findEdit) return;
    if (ctl && (ctl == fontCombo || ctl == sizeCombo || ctl == widthCombo)) {
      if (code != CBN_SELENDOK && code != CBN_KILLFOCUS) return;
      wchar_t buf[128] = {};
      int s = (int)SendMessageW(ctl, CB_GETCURSEL, 0, 0);
      if (code == CBN_SELENDOK && s >= 0) SendMessageW(ctl, CB_GETLBTEXT, s, (LPARAM)buf);
      else GetWindowTextW(ctl, buf, 128);
      std::wstring v = Trim(buf);
      if (v.empty()) return;
      PdfMark* m = Sel();
      if (ctl == fontCombo) {
        fontName = v;
        if (m && m->kind == PdfMark::Text && m->font != v) EditSel([&](PdfMark& x) { x.font = v; LayoutTextMark(x); });
      } else if (ctl == sizeCombo) {
        float f = (float)_wtof(v.c_str());
        if (f < 2 || f > 500) return;
        fontSize = f;
        if (m && m->kind == PdfMark::Text && std::fabs(m->size - f) > 0.01f) EditSel([&](PdfMark& x) { x.size = f; LayoutTextMark(x); });
      } else {
        float f = (float)_wtof(v.c_str());
        if (f <= 0 || f > 72) return;
        lineW = f;
        if (m && m->kind != PdfMark::Text && m->kind != PdfMark::Image && m->kind != PdfMark::Whiteout && m->kind != PdfMark::Highlight && std::fabs(m->width - f) > 0.01f)
          EditSel([&](PdfMark& x) { x.width = f; });
      }
      if (code == CBN_SELENDOK) SetFocus(view);
      return;
    }
    switch (id) {
      case CMD_NEW_DOC: OpenWriter(L""); break;
      case CMD_NEW_SHEET: OpenSheet(L""); break;
      case CMD_NEW_SLIDES: OpenSlides(L""); break;
      case CMD_OPEN: {
        std::wstring p = OpenFileDlg(hwnd, L"PDF (*.pdf)|*.pdf|");
        if (!p.empty()) { if (doc.sizes.empty()) LoadFile(p); else OpenPdf(p); }
        break;
      }
      case CMD_SAVE: if (!doc.sizes.empty()) Save(); break;
      case CMD_SAVEAS: if (!doc.sizes.empty()) SaveAs(); break;
      case CMD_HOME: ShowHome(); break;
      case CMD_PRINT:
        if (!doc.sizes.empty()) {
          CommitEdit();
          PdfDoc snap;
          PdfPages pg(Snapshot(snap) ? &snap : &doc);
          PrintDocument(hwnd, pg, FileName(path));
        }
        break;
      case F_PNG: {
        if (doc.sizes.empty()) break;
        CommitEdit();
        std::wstring p = SaveFileDlg(hwnd, L"PNG (*.png)|*.png|", L"png", ReplaceExt(FileName(path), L"") + Fmt(L"_p%d.png", OpPage() + 1));
        if (!p.empty() && !SavePng(p, OpPage())) ErrorBox(hwnd, tr(L"Could not save the image.", L"无法保存图片。"));
        break;
      }
      case CMD_CLOSE: case CMD_EXIT: PostMessageW(hwnd, WM_CLOSE, 0, 0); break;
      case CMD_ABOUT: case CMD_LICENSE: HandleCommonHelp(hwnd, id); break;
      case CMD_ZOOMIN: SetZoom(zoom * 1.2); break;
      case CMD_ZOOMOUT: SetZoom(zoom / 1.2); break;
      case CMD_ZOOM100: SetZoom(1.0); break;
      case F_FITW: CommitEdit(); fitMode = 1; Relayout(); break;
      case F_FITP: CommitEdit(); fitMode = 2; Relayout(); break;
      case F_PREV: GoPage(CurrentPage() - 1); break;
      case F_NEXT: GoPage(CurrentPage() + 1); break;
      case F_FIRST: GoPage(0); break;
      case F_LAST: GoPage((int)doc.sizes.size() - 1); break;
      case CMD_PROPS: CommitEdit(); Properties(); break;
      // ---- edit
      case CMD_UNDO: if (FocusEdit()) SendMessageW(GetFocus(), EM_UNDO, 0, 0); else UndoRedo(true); break;
      case CMD_REDO: UndoRedo(false); break;
      case E_DELETE: if (FocusEdit()) SendMessageW(GetFocus(), WM_KEYDOWN, VK_DELETE, 0); else if (SelAnnot()) DeleteSelAnnot(); else DeleteSel(); break;
      case CMD_COPY: if (FocusEdit()) SendMessageW(GetFocus(), WM_COPY, 0, 0); else CopySelection(); break;
      case CMD_CUT: if (FocusEdit()) SendMessageW(GetFocus(), WM_CUT, 0, 0); break;
      case CMD_PASTE: if (FocusEdit()) SendMessageW(GetFocus(), WM_PASTE, 0, 0); break;
      case CMD_SELALL:
        if (FocusEdit()) SendMessageW(GetFocus(), EM_SETSEL, 0, -1);
        else if (thumbFocus) { thumbSel.clear(); for (int i = 0; i < (int)doc.sizes.size(); i++) thumbSel.insert(i); InvalidateRect(thumbWnd, nullptr, FALSE); }
        else SelectAllText();
        break;
      case TH_SELALL: thumbSel.clear(); for (int i = 0; i < (int)doc.sizes.size(); i++) thumbSel.insert(i); thumbFocus = true; InvalidateRect(thumbWnd, nullptr, FALSE); break;
      case TH_EXTRACT: CommitEdit(); Extract(); break;
      case V_SIDE: ShowSide(!showSide); break;
      case V_THUMBS: ShowSide(!(showSide && sideMode == 0), 0); break;
      case V_BOOKMARKS: ShowSide(!(showSide && sideMode == 1), 1); break;
      case V_COMMENTS: ShowSide(!(showSide && sideMode == 2), 2); break;
      case V_FIND: if (!doc.sizes.empty()) { CommitEdit(); ShowFind(true); } break;
      case V_FINDNEXT: FindStep(1); break;
      case V_FINDPREV: FindStep(-1); break;
      case V_FIND_CLOSE: ShowFind(false); break;
      case V_FIND_CASE: case V_FIND_WORD: hitsValid = false; break;
      case V_HLFIELDS: hlFields = !hlFields; rb.SetChecked(V_HLFIELDS, hlFields); InvalidateRect(view, nullptr, FALSE); break;
      case A_HILITE: case A_UNDERLINE: case A_STRIKE: case A_SQUIGGLY:
        if (tsel.Valid()) { CommitEdit(); MarkupSelection(id); }
        else if (!doc.sizes.empty()) SetTool(id);
        break;
      case A_NOTE: case A_INK: case A_SQUARE: case A_CIRCLE: case A_FREETEXT: case T_EDITTEXT:
        if (!doc.sizes.empty()) SetTool(id);
        break;
      case A_DELETE: DeleteSelAnnot(); break;
      case A_EDIT: if (SelAnnot()) EditAnnotText(annPage, annNum); break;
      case A_COLOR: {
        AnnotInfo* a = SelAnnot();
        if (!a) break;
        COLORREF c = a->color;
        if (PickColor(hwnd, c)) RecolorSelAnnot(c);
        break;
      }
      case A_FLATTEN: {
        if (!PageOpReady()) break;
        if (MessageBoxW(hwnd, tr(L"Flatten all comments into the page content? They can no longer be edited as comments afterwards.", L"将所有注释合并到页面内容中？合并后将无法再作为注释编辑。"), L"QCOM-SmartDesk", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) break;
        int n = 0;
        AnnotEdit([&] { for (auto& e : ep) n += FlattenAnnots(*model, e.pg); return n > 0; });
        annPage = -1;
        break;
      }
      case S_PROTECT: CommitEdit(); Protect(); break;
      case S_UNPROTECT: CommitEdit(); Unprotect(); break;
      case S_COMPRESS: compressSave = !compressSave; SetSettingInt(L"PdfCompress", compressSave); rb.SetChecked(S_COMPRESS, compressSave); if (model) MarkDirty(); break;
      case T_SELECT: case T_TEXT: case T_PEN: case T_HILITE: case T_RECT: case T_ELLIPSE: case T_LINE: case T_ARROW: case T_WHITEOUT:
        if (id == T_HILITE && tsel.Valid()) { CommitEdit(); MarkupSelection(A_HILITE); break; }
        if (!doc.sizes.empty()) SetTool(id);
        break;
      case T_IMAGE: CommitEdit(); InsertImage(); break;
      case E_COLOR: {
        if (AnnotInfo* a = SelAnnot()) { COLORREF c = a->color; if (PickColor(hwnd, c)) RecolorSelAnnot(c); break; }
        if (PdfMark* m = Sel()) { COLORREF c = m->kind == PdfMark::Highlight ? hlColor : m->kind == PdfMark::Text ? textColor : drawColor; if (m->color != c) EditSel([&](PdfMark& x) { x.color = c; }); UpdateToolUi(Sel()); }
        break;
      }
      case E_COLORPICK: {
        if (AnnotInfo* a = SelAnnot()) { COLORREF c = a->color; if (PickColor(hwnd, c)) RecolorSelAnnot(c); break; }
        if (IsTool(tool) && tool >= A_HILITE) {
          COLORREF* t = tool == A_HILITE ? &hlColor : tool == A_UNDERLINE ? &ulColor : (tool == A_STRIKE || tool == A_SQUIGGLY) ? &soColor : tool == A_NOTE ? &noteColor : tool == A_FREETEXT ? &textColor : &drawColor;
          COLORREF c = *t;
          if (PickColor(hwnd, c)) { *t = c; rb.SetColorBar(E_COLOR, c); }
          break;
        }
        PdfMark* m = Sel();
        COLORREF& target = m ? (m->kind == PdfMark::Highlight ? hlColor : m->kind == PdfMark::Text ? textColor : drawColor) : ToolColor();
        COLORREF c = target;
        if (!PickColor(hwnd, c)) break;
        target = c;
        if (m && m->kind != PdfMark::Whiteout && m->kind != PdfMark::Image) EditSel([&](PdfMark& x) { x.color = c; });
        UpdateToolUi(Sel());
        break;
      }
      case E_BOLD:
        bold = !bold;
        if (PdfMark* m = Sel()) if (m->kind == PdfMark::Text) EditSel([&](PdfMark& x) { x.bold = bold; LayoutTextMark(x); });
        UpdateToolUi(Sel());
        break;
      // ---- pages
      case G_ROTL: case G_ROTR: if (PageOpReady()) RotatePages(TargetPages(), id == G_ROTL ? -90 : 90); break;
      case F_ROT: if (PageOpReady()) { std::vector<int> all; for (int i = 0; i < (int)ep.size(); i++) all.push_back(i); RotatePages(all, 90); } break;
      case G_DELETE: if (PageOpReady()) DeletePages(TargetPages()); break;
      case G_DELRANGE: {
        if (!PageOpReady()) break;
        bool go;
        std::wstring spec = InputBox(hwnd, tr(L"Delete Pages", L"删除页面"), tr(L"Pages to delete (e.g. 2,4-6):", L"要删除的页面（例如 2,4-6）："), std::to_wstring(OpPage() + 1), &go);
        if (!go) break;
        std::vector<int> idx = ParsePages(spec, (int)ep.size());
        if (idx.empty()) ErrorBox(hwnd, tr(L"Invalid page range.", L"页码范围无效。"));
        else DeletePages(idx);
        break;
      }
      case G_UP: if (PageOpReady()) MovePage(OpPage(), OpPage() - 1); break;
      case G_DOWN: if (PageOpReady()) MovePage(OpPage(), OpPage() + 1); break;
      case G_BLANK: if (PageOpReady()) InsertBlank(OpPage() + 1); break;
      case G_INSERT: {
        if (!PageOpReady()) break;
        std::wstring f = OpenFileDlg(hwnd, L"PDF (*.pdf)|*.pdf|", tr(L"Insert Pages from PDF", L"从 PDF 插入页面"));
        if (!f.empty()) InsertFile(f, OpPage() + 1);
        break;
      }
      case G_EXTRACT: CommitEdit(); Extract(); break;
    }
  }

  void Layout() {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int tbh = frame.Layout(rc.right);
    SendMessageW(status, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(status, &sr);
    int h = rc.bottom - tbh - (sr.bottom - sr.top);
    int sw = showSide && side ? std::min(sideW, (int)rc.right / 2) : 0;
    if (side) {
      if (sw) SetWindowPos(side, nullptr, 0, tbh, sw, h, SWP_NOZORDER | SWP_SHOWWINDOW);
      else ShowWindow(side, SW_HIDE);
    }
    int fh = findBar && IsWindowVisible(findBar) ? FindBarH() : 0;
    if (fh) SetWindowPos(findBar, nullptr, sw, tbh, rc.right - sw, fh, SWP_NOZORDER);
    SetWindowPos(view, nullptr, sw, tbh + fh, rc.right - sw, h - fh, SWP_NOZORDER);
  }

  bool Create(bool show) {
    headless = !show;
    hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, kPdfClass, L"QCOM-SmartDesk PDF", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                           nullptr, nullptr, GetModuleHandleW(nullptr), this);
    if (!hwnd) return false;
    SetAppIcon(hwnd, 4);
    frame.Create(hwnd, DocKind::Pdf, headless);
    frame.confirmClose = [this] { return ConfirmClose(); };
    frame.docPath = [this] { return path; };
    frame.fileMenu = [] {
      HMENU file = CreatePopupMenu();
      HMENU nw = CreatePopupMenu();
      AppendMenuStr(nw, CMD_NEW_DOC, tr(L"&Document", L"文字文档(&D)"));
      AppendMenuStr(nw, CMD_NEW_SHEET, tr(L"&Spreadsheet", L"表格(&S)"));
      AppendMenuStr(nw, CMD_NEW_SLIDES, tr(L"&Presentation", L"演示文稿(&P)"));
      AppendMenuW(file, MF_POPUP, (UINT_PTR)nw, tr(L"&New", L"新建(&N)"));
      AppendMenuStr(file, CMD_OPEN, tr(L"&Open...\tCtrl+O", L"打开(&O)...\tCtrl+O"));
      AppendMenuStr(file, CMD_HOME, tr(L"&Home (Start Page)", L"首页(&H)"));
      AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
      AppendMenuStr(file, CMD_SAVE, tr(L"&Save\tCtrl+S", L"保存(&S)\tCtrl+S"));
      AppendMenuStr(file, CMD_SAVEAS, tr(L"Save &As...\tCtrl+Shift+S", L"另存为(&A)...\tCtrl+Shift+S"));
      AppendMenuStr(file, G_EXTRACT, tr(L"E&xtract Pages...", L"提取页面(&X)..."));
      AppendMenuStr(file, F_PNG, tr(L"Export Page as &Image...", L"将页面导出为图片(&I)..."));
      AppendMenuStr(file, CMD_PROPS, tr(L"P&roperties...", L"属性(&R)..."));
      AppendMenuStr(file, S_PROTECT, tr(L"Encr&ypt with Password...", L"使用密码加密(&Y)..."));
      AppendMenuStr(file, CMD_PRINT, tr(L"&Print...\tCtrl+P", L"打印(&P)...\tCtrl+P"));
      AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
      AppendMenuStr(file, CMD_CLOSE, tr(L"&Close\tCtrl+W", L"关闭(&C)\tCtrl+W"));
      return file;
    };
    // ---- Home
    rb.Tab(tr(L"Home", L"开始"));
    rb.Group(tr(L"File", L"文件"));
    rb.Large(CMD_OPEN, L"\uE8E5", tr(L"Open", L"打开"), tr(L"Open a PDF file", L"打开 PDF 文件"));
    rb.Small(CMD_SAVE, L"\uE74E", tr(L"Save", L"保存"));
    rb.Small(CMD_SAVEAS, L"\uE792", tr(L"Save As", L"另存为"));
    rb.Small(CMD_PRINT, L"\uE749", tr(L"Print", L"打印"));
    rb.Group(tr(L"Navigate", L"导航"));
    rb.Icon(F_FIRST, L"\uE892", tr(L"First Page", L"首页"));
    rb.Icon(F_PREV, L"\uE76B", tr(L"Previous Page", L"上一页"));
    pageBox = rb.Edit(F_PAGEBOX, 44, tr(L"Page number (Enter to go)", L"页码（按 Enter 跳转）"));
    rb.Icon(F_NEXT, L"\uE76C", tr(L"Next Page", L"下一页"));
    rb.Icon(F_LAST, L"\uE893", tr(L"Last Page", L"末页"));
    rb.Row();
    rb.Icon(CMD_ZOOMOUT, L"\uE71F", tr(L"Zoom Out", L"缩小"));
    rb.Icon(CMD_ZOOMIN, L"\uE8A3", tr(L"Zoom In", L"放大"));
    rb.Icon(F_FITW, L"\uE9A6", tr(L"Fit Width", L"适合宽度"));
    rb.Icon(F_FITP, L"\uE740", tr(L"Fit Page", L"适合页面"));
    rb.Icon(CMD_ZOOM100, L"1:1", tr(L"Actual Size", L"实际大小"), RB_TEXT);
    rb.Icon(V_FIND, L"\uE721", tr(L"Find", L"查找"));
    rb.Icon(V_SIDE, L"\uE700", tr(L"Navigation Pane (thumbnails, bookmarks, comments)", L"导航窗格（缩略图、书签、注释）"));
    rb.Group(tr(L"Tools", L"工具"));
    rb.Large(T_SELECT, L"\uE7C9", tr(L"Select", L"选择"), tr(L"Select / move objects (Esc)", L"选择/移动对象 (Esc)"));
    rb.Large(T_TEXT, L"\uE8D2", tr(L"Add Text", L"添加文字"));
    rb.Large(T_PEN, L"\uE70F", tr(L"Draw", L"绘制"), tr(L"Draw / sign with the pen", L"用画笔绘制/签名"));
    rb.Large(A_HILITE, L"\uE7E6", tr(L"Highlight", L"高亮"), tr(L"Highlight selected text (comment)", L"高亮所选文字（注释）"));
    rb.Large(A_NOTE, L"\uE70B", tr(L"Sticky Note", L"便笺"), tr(L"Add a sticky note comment", L"添加便笺注释"));
    rb.Group(tr(L"Pages", L"页面"));
    rb.Small(G_ROTL, L"\u21BA", tr(L"Rotate Left", L"向左旋转"), nullptr, RB_SYMBOL);
    rb.Small(G_ROTR, L"\u21BB", tr(L"Rotate Right", L"向右旋转"), nullptr, RB_SYMBOL);
    rb.Small(G_DELETE, L"\uE74D", tr(L"Delete Page", L"删除页面"));
    // ---- Edit
    rb.Tab(tr(L"Edit", L"编辑"));
    rb.Group(tr(L"Undo", L"撤销"));
    rb.Large(CMD_UNDO, L"\uE7A7", tr(L"Undo", L"撤销"));
    rb.Small(CMD_REDO, L"\uE7A6", tr(L"Redo", L"恢复"));
    rb.Small(E_DELETE, L"\uE74D", tr(L"Delete", L"删除"), tr(L"Delete the selected object (Del)", L"删除所选对象 (Del)"));
    rb.Group(tr(L"Annotate", L"注释"));
    rb.Large(T_SELECT, L"\uE7C9", tr(L"Select", L"选择"), tr(L"Select / move objects (Esc)", L"选择/移动对象 (Esc)"));
    rb.Large(T_EDITTEXT, L"\uE70F", tr(L"Edit Text", L"编辑文字"), tr(L"Edit existing text: click a line of text and retype it", L"编辑现有文字：单击一行文字后重新输入"));
    rb.Large(T_TEXT, L"\uE8D2", tr(L"Add Text", L"添加文字"));
    rb.Large(T_PEN, L"\uE70F", tr(L"Draw", L"绘制"), tr(L"Draw / sign with the pen", L"用画笔绘制/签名"));
    rb.Small(T_HILITE, L"\uE7E6", tr(L"Highlight Area", L"区域突出显示"), tr(L"Highlight an area (flattened into the page)", L"突出显示区域（合并到页面）"));
    rb.Small(T_WHITEOUT, L"\uE75C", tr(L"White-out", L"白色覆盖"), tr(L"Cover (erase) page content", L"覆盖（擦除）页面内容"));
    rb.Small(T_IMAGE, L"\uEB9F", tr(L"Image", L"图片"), tr(L"Insert an image", L"插入图片"));
    rb.Icon(T_RECT, L"\uE739", tr(L"Rectangle", L"矩形"));
    rb.Icon(T_ELLIPSE, L"\uEA3A", tr(L"Oval", L"椭圆"));
    rb.Row();
    rb.Icon(T_LINE, L"\uE738", tr(L"Line", L"直线"));
    rb.Icon(T_ARROW, L"\uE72A", tr(L"Arrow", L"箭头"));
    rb.Group(tr(L"Properties", L"属性"));
    fontCombo = rb.Combo(E_FONT, 130, true, tr(L"Font", L"字体"));
    sizeCombo = rb.Combo(E_SIZE, 50, true, tr(L"Font size", L"字号"));
    rb.Row();
    rb.ColorSplit(E_COLOR, E_COLORPICK, L"\uE790", tr(L"Color (apply to the selection)", L"颜色（应用于所选对象）"), nullptr);
    rb.Icon(E_BOLD, L"B", tr(L"Bold", L"加粗"), RB_TEXT | RB_BOLD);
    widthCombo = rb.Combo(E_WIDTH, 50, true, tr(L"Line width (pt)", L"线条粗细（磅）"));
    HDC dc = GetDC(hwnd);
    LOGFONTW lf = {};
    lf.lfCharSet = DEFAULT_CHARSET;
    EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW* l, const TEXTMETRICW*, DWORD, LPARAM p) -> int {
      if (l->lfFaceName[0] != L'@' && SendMessageW((HWND)p, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)l->lfFaceName) == CB_ERR) SendMessageW((HWND)p, CB_ADDSTRING, 0, (LPARAM)l->lfFaceName);
      return 1;
    }, (LPARAM)fontCombo, 0);
    ReleaseDC(hwnd, dc);
    SetWindowTextW(fontCombo, fontName.c_str());
    for (auto s : {L"8", L"9", L"10", L"11", L"12", L"14", L"16", L"18", L"20", L"24", L"28", L"32", L"36", L"48", L"72"}) SendMessageW(sizeCombo, CB_ADDSTRING, 0, (LPARAM)s);
    SetWindowTextW(sizeCombo, L"14");
    for (auto s : {L"0.5", L"1", L"1.5", L"2", L"3", L"4", L"6", L"8", L"12"}) SendMessageW(widthCombo, CB_ADDSTRING, 0, (LPARAM)s);
    SetWindowTextW(widthCombo, L"2");
    // ---- Comment (real PDF annotations)
    rb.Tab(tr(L"Comment", L"注释"));
    rb.Group(tr(L"Text Markup", L"文本标记"));
    rb.Large(A_HILITE, L"\uE7E6", tr(L"Highlight", L"高亮"), tr(L"Highlight text: select text, then click (or drag over text)", L"高亮文字：先选择文字再单击（或在文字上拖动）"));
    rb.Small(A_UNDERLINE, L"U", tr(L"Underline", L"下划线"), tr(L"Underline text", L"为文字添加下划线"), RB_TEXT | RB_UNDER);
    rb.Small(A_STRIKE, L"S", tr(L"Strikethrough", L"删除线"), tr(L"Strike through text", L"为文字添加删除线"), RB_TEXT | RB_STRIKE);
    rb.Small(A_SQUIGGLY, L"~", tr(L"Squiggly", L"波浪线"), tr(L"Squiggly underline", L"波浪下划线"), RB_TEXT);
    rb.Group(tr(L"Comment", L"注释"));
    rb.Large(A_NOTE, L"\uE70B", tr(L"Sticky Note", L"便笺"), tr(L"Click on the page to add a note", L"在页面上单击以添加便笺"));
    rb.Large(A_FREETEXT, L"\uE8D2", tr(L"Text Box", L"文本框"), tr(L"Click on the page to type a text box comment", L"在页面上单击以输入文本框注释"));
    rb.Small(A_INK, L"\uE70F", tr(L"Pencil", L"铅笔"), tr(L"Freehand drawing comment", L"手绘注释"));
    rb.Small(A_SQUARE, L"\uE739", tr(L"Rectangle", L"矩形"), tr(L"Rectangle comment", L"矩形注释"));
    rb.Small(A_CIRCLE, L"\uEA3A", tr(L"Oval", L"椭圆"), tr(L"Oval comment", L"椭圆注释"));
    rb.Group(tr(L"Manage", L"管理"));
    rb.Large(V_COMMENTS, L"\uE8BD", tr(L"Comment List", L"注释列表"), tr(L"Show all comments in the navigation pane", L"在导航窗格中显示所有注释"));
    rb.Small(A_EDIT, L"\uE70F", tr(L"Edit Comment", L"编辑注释"));
    rb.Small(A_COLOR, L"\uE790", tr(L"Comment Color", L"注释颜色"));
    rb.Small(A_DELETE, L"\uE74D", tr(L"Delete Comment", L"删除注释"));
    rb.Small(A_FLATTEN, L"\uE8A5", tr(L"Flatten Comments", L"合并注释"), tr(L"Merge all comments into the page content", L"将所有注释合并到页面内容"));
    rb.Group(tr(L"Forms", L"表单"));
    rb.Large(V_HLFIELDS, L"\uE8B3", tr(L"Highlight Fields", L"突出显示表单域"), tr(L"Show fillable form fields", L"显示可填写的表单域"));
    // ---- Protect
    rb.Tab(tr(L"Protect", L"保护"));
    rb.Group(tr(L"Security", L"安全性"));
    rb.Large(S_PROTECT, L"\uE72E", tr(L"Encrypt", L"加密"), tr(L"Protect the document with a password (AES-256 / AES-128 / RC4)", L"使用密码保护文档（AES-256 / AES-128 / RC4）"));
    rb.Large(S_UNPROTECT, L"\uE785", tr(L"Remove Security", L"删除安全性"), tr(L"Save without password protection", L"保存时不使用密码保护"));
    rb.Group(tr(L"Document", L"文档"));
    rb.Large(CMD_PROPS, L"\uE946", tr(L"Properties", L"属性"), tr(L"Title, author, subject, keywords", L"标题、作者、主题、关键词"));
    rb.Large(S_COMPRESS, L"\uE7B8", tr(L"Optimize on Save", L"保存时优化"), tr(L"Compress the file (object streams, Flate) when saving", L"保存时压缩文件（对象流、Flate）"));
    // ---- Pages
    rb.Tab(tr(L"Pages", L"页面"));
    rb.Group(tr(L"Rotate", L"旋转"));
    rb.Large(G_ROTL, L"\u21BA", tr(L"Rotate Left", L"向左旋转"), tr(L"Rotate the page left", L"向左旋转页面"), RB_SYMBOL);
    rb.Large(G_ROTR, L"\u21BB", tr(L"Rotate Right", L"向右旋转"), tr(L"Rotate the page right", L"向右旋转页面"), RB_SYMBOL);
    rb.Small(F_ROT, L"\uE7AD", tr(L"Rotate All Pages", L"旋转所有页面"));
    rb.Group(tr(L"Arrange", L"排列"));
    rb.Small(G_UP, L"\uE74A", tr(L"Move Page Up", L"上移页面"));
    rb.Small(G_DOWN, L"\uE74B", tr(L"Move Page Down", L"下移页面"));
    rb.Group(tr(L"Insert", L"插入"));
    rb.Large(G_BLANK, L"\uE710", tr(L"Blank Page", L"空白页"), tr(L"Insert a blank page after this page", L"在当前页后插入空白页"));
    rb.Large(G_INSERT, L"\uE8F4", tr(L"From PDF", L"从 PDF 插入"), tr(L"Insert pages from another PDF", L"从其他 PDF 插入页面"));
    rb.Group(tr(L"Delete & Extract", L"删除和提取"));
    rb.Large(G_DELETE, L"\uE74D", tr(L"Delete Page", L"删除页面"));
    rb.Small(G_DELRANGE, L"\uE74D", tr(L"Delete Pages...", L"删除多个页面..."));
    rb.Small(G_EXTRACT, L"\uE8B7", tr(L"Extract Pages...", L"提取页面..."));
    rb.Small(F_PNG, L"\uEB9F", tr(L"Page as Image...", L"导出为图片..."));
    // ---- View
    rb.Tab(tr(L"View", L"视图"));
    rb.Group(tr(L"Zoom", L"缩放"));
    rb.Large(CMD_ZOOM100, L"\uE71E", tr(L"Actual Size", L"实际大小"));
    rb.Large(F_FITW, L"\uE9A6", tr(L"Fit Width", L"适合宽度"));
    rb.Large(F_FITP, L"\uE740", tr(L"Fit Page", L"适合页面"));
    rb.Small(CMD_ZOOMIN, L"\uE8A3", tr(L"Zoom In", L"放大"));
    rb.Small(CMD_ZOOMOUT, L"\uE71F", tr(L"Zoom Out", L"缩小"));
    rb.Group(tr(L"Go To", L"转到"));
    rb.Small(F_FIRST, L"\uE892", tr(L"First Page", L"首页"));
    rb.Small(F_PREV, L"\uE76B", tr(L"Previous Page", L"上一页"));
    rb.Small(F_NEXT, L"\uE76C", tr(L"Next Page", L"下一页"));
    rb.Small(F_LAST, L"\uE893", tr(L"Last Page", L"末页"));
    rb.Group(tr(L"Panes", L"窗格"));
    rb.Large(V_SIDE, L"\uE700", tr(L"Navigation Pane", L"导航窗格"), tr(L"Show or hide the navigation pane", L"显示或隐藏导航窗格"));
    rb.Small(V_THUMBS, L"\uE8A9", tr(L"Page Thumbnails", L"页面缩略图"));
    rb.Small(V_BOOKMARKS, L"\uE8A4", tr(L"Bookmarks", L"书签"));
    rb.Small(V_COMMENTS, L"\uE8BD", tr(L"Comments", L"注释"));
    rb.Large(V_FIND, L"\uE721", tr(L"Find", L"查找"), tr(L"Find text in the document", L"在文档中查找文字"));
    frame.AddViewGroup();
    rb.SelectTab(0);
    UpdateToolUi();
    SetWindowSubclass(pageBox, [](HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) -> LRESULT {
      PdfWnd* w = (PdfWnd*)ref;
      if (m == WM_KEYDOWN && wp == VK_RETURN) {
        wchar_t b[16];
        GetWindowTextW(h, b, 16);
        w->GoPage(_wtoi(b) - 1);
        SetFocus(w->view);
        return 0;
      }
      if (m == WM_CHAR && wp == L'\r') return 0;
      return DefSubclassProc(h, m, wp, lp);
    }, 1, (DWORD_PTR)this);
    view = CreateWindowExW(0, kViewClass, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | WS_CLIPCHILDREN, 0, 0, 10, 10, hwnd, nullptr, nullptr, this);
    status = CreateWindowExW(0, QCSD_STATUSCLASS, L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd, nullptr, nullptr, nullptr);
    CreatePanels();
    int parts[3] = {Sc(hwnd, 200), Sc(hwnd, 280), -1};
    SendMessageW(status, SB_SETPARTS, 3, (LPARAM)parts);
    std::vector<ACCEL> acc = {{FCONTROL | FVIRTKEY, VK_ADD, CMD_ZOOMIN}, {FCONTROL | FVIRTKEY, VK_OEM_PLUS, CMD_ZOOMIN}, {FCONTROL | FVIRTKEY, VK_SUBTRACT, CMD_ZOOMOUT},
                              {FCONTROL | FVIRTKEY, VK_OEM_MINUS, CMD_ZOOMOUT}, {FCONTROL | FVIRTKEY, '0', CMD_ZOOM100}, {FCONTROL | FVIRTKEY, '1', F_FITP}, {FCONTROL | FVIRTKEY, '2', F_FITW},
                              {FCONTROL | FVIRTKEY, 'Z', CMD_UNDO}, {FCONTROL | FVIRTKEY, 'Y', CMD_REDO},
                              {FCONTROL | FVIRTKEY, 'C', CMD_COPY}, {FCONTROL | FVIRTKEY, 'X', CMD_CUT}, {FCONTROL | FVIRTKEY, 'V', CMD_PASTE}, {FCONTROL | FVIRTKEY, 'A', CMD_SELALL},
                              {FCONTROL | FVIRTKEY, 'F', V_FIND}, {FVIRTKEY, VK_F3, V_FINDNEXT}, {FSHIFT | FVIRTKEY, VK_F3, V_FINDPREV}, {FVIRTKEY, VK_F4, V_SIDE},
                              {FCONTROL | FSHIFT | FVIRTKEY, 'H', A_HILITE}};
    SetWindowAccel(hwnd, CommonAccel(acc));
    Layout();
    return true;
  }


  // ------------------------------------------------------------ navigation pane windows
  int SideHeader() { return Sc(hwnd, 30); }
  // Thumbnail item rectangles (image part) in thumbWnd client coordinates, scrolled.
  std::vector<RECT> ThumbRects(int* total = nullptr) {
    std::vector<RECT> out;
    RECT rc;
    GetClientRect(thumbWnd, &rc);
    int m = Sc(hwnd, 16), lab = Sc(hwnd, 20), gap = Sc(hwnd, 10);
    int tw = std::max(Sc(hwnd, 30), (int)rc.right - 2 * m);
    int y = gap;
    for (auto& s : doc.sizes) {
      double asp = s.cx > 0 ? (double)s.cy / s.cx : 1.4;
      int w = tw, h = (int)(tw * asp);
      if (h > tw * 3 / 2) { h = tw * 3 / 2; w = (int)(h / asp); }
      int x = (rc.right - w) / 2;
      out.push_back({x, y - thumbScroll, x + w, y + h - thumbScroll});
      y += h + lab + gap;
    }
    if (total) *total = y;
    return out;
  }
  void ThumbScrollInfo() {
    if (!thumbWnd) return;
    int total = 0;
    ThumbRects(&total);
    RECT rc;
    GetClientRect(thumbWnd, &rc);
    thumbScroll = std::max(0, std::min(thumbScroll, total - (int)rc.bottom));
    SCROLLINFO si = {sizeof(si), SIF_ALL};
    si.nMax = total;
    si.nPage = rc.bottom;
    si.nPos = thumbScroll;
    SetScrollInfo(thumbWnd, SB_VERT, &si, TRUE);
  }
  int ThumbAt(POINT p, bool forDrop = false) {
    auto rs = ThumbRects();
    for (int i = 0; i < (int)rs.size(); i++) {
      RECT r = rs[i];
      if (forDrop) { if (p.y < (r.top + r.bottom) / 2) return i; continue; }
      r.bottom += Sc(hwnd, 20);
      InflateRect(&r, Sc(hwnd, 6), Sc(hwnd, 4));
      if (PtInRect(&r, p)) return i;
    }
    return forDrop ? (int)rs.size() : -1;
  }
  void ThumbEnsureVisible(int i) {
    auto rs = ThumbRects();
    if (i < 0 || i >= (int)rs.size()) return;
    RECT rc;
    GetClientRect(thumbWnd, &rc);
    if (rs[i].top < 0) thumbScroll += rs[i].top - Sc(hwnd, 8);
    else if (rs[i].bottom + Sc(hwnd, 22) > rc.bottom) thumbScroll += rs[i].bottom + Sc(hwnd, 22) - rc.bottom;
    ThumbScrollInfo();
    InvalidateRect(thumbWnd, nullptr, FALSE);
  }
  void PaintThumbs(HDC dc) {
    RECT rc;
    GetClientRect(thumbWnd, &rc);
    const Palette& pal = Pal();
    FillSolid(dc, rc, pal.chrome);
    auto rs = ThumbRects();
    int cur = doc.sizes.empty() ? -1 : CurrentPage();
    HFONT f = UiFont(Dpi(hwnd), 9);
    HGDIOBJ of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    Gdiplus::Graphics g(dc);
    COLORREF acc = AccentColor(4);
    for (int i = 0; i < (int)rs.size(); i++) {
      RECT r = rs[i];
      if (r.bottom + Sc(hwnd, 24) < 0) continue;
      if (r.top > rc.bottom) break;
      bool sel = thumbSel.count(i) != 0;
      if (sel) {
        RECT s = {r.left - Sc(hwnd, 6), r.top - Sc(hwnd, 6), r.right + Sc(hwnd, 6), r.bottom + Sc(hwnd, 20)};
        FillRound(dc, s, Sc(hwnd, 4), Blend(pal.chrome, acc, 28), Blend(pal.chrome, acc, 60));
      }
      int w = r.right - r.left;
      auto it = thumbs.find(i);
      if (it == thumbs.end() || it->second.first != w) {
        thumbs[i] = {w, doc.Render(i, w)};
        it = thumbs.find(i);
      }
      FillSolid(dc, r, RGB(255, 255, 255));
      if (it->second.second) g.DrawImage(it->second.second.get(), (INT)r.left, (INT)r.top, (INT)w, (INT)(r.bottom - r.top));
      HBRUSH br = CreateSolidBrush(i == cur ? acc : Blend(pal.chrome, pal.text, 35));
      RECT fr = r;
      InflateRect(&fr, 1, 1);
      FrameRect(dc, &fr, br);
      if (i == cur) { InflateRect(&fr, 1, 1); FrameRect(dc, &fr, br); }
      DeleteObject(br);
      RECT lr = {r.left - Sc(hwnd, 10), r.bottom + Sc(hwnd, 2), r.right + Sc(hwnd, 10), r.bottom + Sc(hwnd, 18)};
      SetTextColor(dc, i == cur ? acc : pal.text);
      DrawTextW(dc, std::to_wstring(i + 1).c_str(), -1, &lr, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    }
    if (thumbDrag == 2 && thumbDropAt >= 0) {
      int y;
      if (thumbDropAt < (int)rs.size()) y = rs[thumbDropAt].top - Sc(hwnd, 6);
      else y = rs.empty() ? 0 : rs.back().bottom + Sc(hwnd, 22);
      RECT lr = {Sc(hwnd, 6), y - Sc(hwnd, 2), rc.right - Sc(hwnd, 6), y + Sc(hwnd, 1)};
      FillSolid(dc, lr, acc);
    }
    // drop far-away bitmaps
    if (!rs.empty()) {
      int first = -1, last = -1;
      for (int i = 0; i < (int)rs.size(); i++) if (rs[i].bottom >= 0 && rs[i].top <= rc.bottom) { if (first < 0) first = i; last = i; }
      for (auto c = thumbs.begin(); c != thumbs.end();) { if (first >= 0 && (c->first < first - 20 || c->first > last + 20)) c = thumbs.erase(c); else ++c; }
    }
    SelectObject(dc, of);
    DeleteObject(f);
  }
  void ThumbMenu(POINT sp) {
    HMENU pm = CreatePopupMenu();
    int n = (int)thumbSel.size();
    AppendMenuStr(pm, G_ROTL, n > 1 ? tr(L"Rotate Pages Left", L"向左旋转页面") : tr(L"Rotate Page Left", L"向左旋转页面"));
    AppendMenuStr(pm, G_ROTR, n > 1 ? tr(L"Rotate Pages Right", L"向右旋转页面") : tr(L"Rotate Page Right", L"向右旋转页面"));
    AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
    AppendMenuStr(pm, G_BLANK, tr(L"Insert Blank Page After", L"在后面插入空白页"));
    AppendMenuStr(pm, G_INSERT, tr(L"Insert Pages from PDF...", L"从 PDF 插入页面..."));
    AppendMenuStr(pm, TH_EXTRACT, tr(L"Extract Pages...", L"提取页面..."));
    AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
    AppendMenuStr(pm, G_DELETE, n > 1 ? Fmt(tr(L"Delete %d Pages\tDel", L"删除 %d 页\tDel"), n) : std::wstring(tr(L"Delete Page\tDel", L"删除页面\tDel")));
    AppendMenuStr(pm, TH_SELALL, tr(L"Select All Pages\tCtrl+A", L"选择所有页面\tCtrl+A"));
    int cmd = TrackPopupMenu(pm, TPM_RETURNCMD | TPM_RIGHTBUTTON, sp.x, sp.y, 0, hwnd, nullptr);
    DestroyMenu(pm);
    thumbFocus = true;
    if (cmd == G_BLANK || cmd == G_INSERT) { if (!thumbSel.empty()) clickPage = *thumbSel.rbegin(); thumbFocus = false; }
    if (cmd) Command(cmd, 0, nullptr);
    thumbFocus = true;
  }
  static LRESULT CALLBACK ThumbProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    PdfWnd* w = (PdfWnd*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) { w = (PdfWnd*)((CREATESTRUCTW*)lp)->lpCreateParams; SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w); }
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
      case WM_SIZE: w->thumbs.clear(); w->ThumbScrollInfo(); InvalidateRect(h, nullptr, FALSE); return 0;
      case WM_VSCROLL: {
        SCROLLINFO si = {sizeof(si), SIF_ALL};
        GetScrollInfo(h, SB_VERT, &si);
        switch (LOWORD(wp)) {
          case SB_LINEUP: w->thumbScroll -= Sc(w->hwnd, 40); break;
          case SB_LINEDOWN: w->thumbScroll += Sc(w->hwnd, 40); break;
          case SB_PAGEUP: w->thumbScroll -= (int)si.nPage; break;
          case SB_PAGEDOWN: w->thumbScroll += (int)si.nPage; break;
          case SB_THUMBTRACK: case SB_THUMBPOSITION: w->thumbScroll = si.nTrackPos; break;
        }
        w->ThumbScrollInfo();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
      }
      case WM_MOUSEWHEEL:
        w->thumbScroll -= GET_WHEEL_DELTA_WPARAM(wp) * Sc(w->hwnd, 90) / 120;
        w->ThumbScrollInfo();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
      case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: {
        SetFocus(h);
        w->CommitEdit();
        w->thumbFocus = true;
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int i = w->ThumbAt(p);
        if (i < 0) { if (m != WM_RBUTTONDOWN) { w->thumbSel.clear(); InvalidateRect(h, nullptr, FALSE); } return 0; }
        bool ctrl = (wp & MK_CONTROL) != 0, shift = (wp & MK_SHIFT) != 0;
        if (m == WM_RBUTTONDOWN) { if (!w->thumbSel.count(i)) { w->thumbSel = {i}; w->thumbAnchor = i; } }
        else if (shift && w->thumbAnchor >= 0) {
          if (!ctrl) w->thumbSel.clear();
          for (int k = std::min(i, w->thumbAnchor); k <= std::max(i, w->thumbAnchor); k++) w->thumbSel.insert(k);
        } else if (ctrl) {
          if (w->thumbSel.count(i)) w->thumbSel.erase(i); else w->thumbSel.insert(i);
          w->thumbAnchor = i;
        } else {
          if (!w->thumbSel.count(i)) w->thumbSel = {i};
          w->thumbAnchor = i;
          w->thumbPress = i;
          w->thumbDrag = 1;
          w->thumbDown = p;
          SetCapture(h);
        }
        w->clickPage = i;
        if (m != WM_RBUTTONDOWN) w->GoPage(i);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
      }
      case WM_MOUSEMOVE:
        if (w->thumbDrag) {
          POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
          if (w->thumbDrag == 1 && (abs(p.y - w->thumbDown.y) > Sc(w->hwnd, 5) || abs(p.x - w->thumbDown.x) > Sc(w->hwnd, 5))) w->thumbDrag = 2;
          if (w->thumbDrag == 2) {
            RECT rc;
            GetClientRect(h, &rc);
            if (p.y < 0) { w->thumbScroll -= Sc(w->hwnd, 20); w->ThumbScrollInfo(); }
            else if (p.y > rc.bottom) { w->thumbScroll += Sc(w->hwnd, 20); w->ThumbScrollInfo(); }
            w->thumbDropAt = w->ThumbAt(p, true);
            SetCursor(LoadCursor(nullptr, IDC_SIZENS));
            InvalidateRect(h, nullptr, FALSE);
          }
        }
        return 0;
      case WM_LBUTTONUP: {
        int drag = w->thumbDrag, at = w->thumbDropAt;
        w->thumbDrag = 0;
        w->thumbDropAt = -1;
        if (GetCapture() == h) ReleaseCapture();
        if (drag == 2 && at >= 0 && w->PageOpReady()) w->MovePagesTo(std::vector<int>(w->thumbSel.begin(), w->thumbSel.end()), at);
        else if (drag == 1 && !(wp & (MK_CONTROL | MK_SHIFT))) { w->thumbSel = {w->thumbPress}; }
        InvalidateRect(h, nullptr, FALSE);
        return 0;
      }
      case WM_CAPTURECHANGED: if ((HWND)lp != h && w->thumbDrag) { w->thumbDrag = 0; w->thumbDropAt = -1; InvalidateRect(h, nullptr, FALSE); } return 0;
      case WM_RBUTTONUP: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (w->ThumbAt(p) < 0) return 0;
        ClientToScreen(h, &p);
        w->ThumbMenu(p);
        return 0;
      }
      case WM_KEYDOWN: {
        int n = (int)w->doc.sizes.size();
        if (!n) return 0;
        int cur = w->thumbAnchor >= 0 ? w->thumbAnchor : w->CurrentPage();
        if (wp == VK_DELETE) { w->Command(G_DELETE, 0, nullptr); return 0; }
        int nx = wp == VK_UP || wp == VK_LEFT ? cur - 1 : wp == VK_DOWN || wp == VK_RIGHT ? cur + 1 : wp == VK_HOME ? 0 : wp == VK_END ? n - 1 : -2;
        if (nx == -2) return 0;
        nx = std::clamp(nx, 0, n - 1);
        if (GetKeyState(VK_SHIFT) < 0) w->thumbSel.insert(nx); else w->thumbSel = {nx};
        w->thumbAnchor = nx;
        w->GoPage(nx);
        w->ThumbEnsureVisible(nx);
        return 0;
      }
      case WM_GETDLGCODE: return DLGC_WANTARROWS;
    }
    return DefWindowProcW(h, m, wp, lp);
  }
  void PaintSide(HDC dc) {
    RECT rc;
    GetClientRect(side, &rc);
    const Palette& pal = Pal();
    FillSolid(dc, rc, pal.chrome);
    int hh = SideHeader();
    const wchar_t* names[3] = {tr(L"Pages", L"页面"), tr(L"Bookmarks", L"书签"), tr(L"Comments", L"注释")};
    int tw = (rc.right - Sc(hwnd, 4)) / 3;
    HFONT f = UiFont(Dpi(hwnd), 9);
    HGDIOBJ of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    for (int i = 0; i < 3; i++) {
      RECT r = {i * tw, 0, (i + 1) * tw, hh};
      SetTextColor(dc, i == sideMode ? pal.text : pal.textDim);
      DrawTextW(dc, names[i], -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
      if (i == sideMode) { RECT u = {r.left + Sc(hwnd, 10), hh - Sc(hwnd, 3), r.right - Sc(hwnd, 10), hh}; FillSolid(dc, u, AccentColor(4)); }
    }
    RECT sep = {rc.right - 1, 0, rc.right, rc.bottom};
    FillSolid(dc, sep, pal.separator);
    RECT hs = {0, hh, rc.right - 1, hh + 1};
    FillSolid(dc, hs, pal.separator);
    SelectObject(dc, of);
    DeleteObject(f);
  }
  void LayoutSide() {
    if (!side) return;
    RECT rc;
    GetClientRect(side, &rc);
    int hh = SideHeader() + 1, w = rc.right - Sc(hwnd, 4);
    for (HWND c : {thumbWnd, tree, clist}) SetWindowPos(c, nullptr, 0, hh, std::max(0, w), std::max(0, (int)rc.bottom - hh), SWP_NOZORDER | SWP_NOACTIVATE);
  }
  void DrawComment(const DRAWITEMSTRUCT* d) {
    const Palette& pal = Pal();
    RECT r = d->rcItem;
    bool sel = (d->itemState & ODS_SELECTED) != 0;
    int idx = (int)(INT_PTR)d->itemData;
    FillSolid(d->hDC, r, sel ? Blend(pal.chrome, AccentColor(4), 25) : pal.chrome);
    SetBkMode(d->hDC, TRANSPARENT);
    if (idx < 0 || idx >= (int)comments.size()) {
      SetTextColor(d->hDC, pal.textDim);
      RECT t = r;
      InflateRect(&t, -Sc(hwnd, 8), 0);
      DrawTextW(d->hDC, tr(L"(No comments)", L"（没有注释）"), -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
      return;
    }
    const Comment& c = comments[idx];
    RECT sw = {r.left + Sc(hwnd, 8), r.top + Sc(hwnd, 8), r.left + Sc(hwnd, 20), r.top + Sc(hwnd, 20)};
    FillSolid(d->hDC, sw, c.a.hasColor ? c.a.color : RGB(160, 160, 160));
    RECT t1 = {r.left + Sc(hwnd, 26), r.top + Sc(hwnd, 4), r.right - Sc(hwnd, 6), r.top + Sc(hwnd, 22)};
    std::wstring head = AnnotKindName(c.a) + L"  \u00B7  " + Fmt(tr(L"Page %d", L"第 %d 页"), c.page + 1);
    if (!c.a.author.empty()) head += L"  \u00B7  " + c.a.author;
    SetTextColor(d->hDC, pal.text);
    HFONT b = UiFont(Dpi(hwnd), 9, true);
    HGDIOBJ of = SelectObject(d->hDC, b);
    DrawTextW(d->hDC, head.c_str(), -1, &t1, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(d->hDC, of);
    DeleteObject(b);
    RECT t2 = {t1.left, t1.bottom, t1.right, r.bottom - Sc(hwnd, 4)};
    std::wstring body = c.a.contents;
    for (auto& ch : body) if (ch == L'\r' || ch == L'\n') ch = L' ';
    if (body.empty()) body = FormatPdfDate(c.a.date);
    SetTextColor(d->hDC, pal.textDim);
    DrawTextW(d->hDC, body.c_str(), -1, &t2, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS | DT_NOPREFIX | DT_EDITCONTROL);
    RECT ln = {r.left, r.bottom - 1, r.right, r.bottom};
    FillSolid(d->hDC, ln, pal.separator);
  }
  static LRESULT CALLBACK SideProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    PdfWnd* w = (PdfWnd*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) { w = (PdfWnd*)((CREATESTRUCTW*)lp)->lpCreateParams; SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w); }
    if (!w) return DefWindowProcW(h, m, wp, lp);
    static bool sizing = false;
    switch (m) {
      case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); w->PaintSide(dc); EndPaint(h, &ps); return 0; }
      case WM_ERASEBKGND: return 1;
      case WM_SIZE: w->LayoutSide(); InvalidateRect(h, nullptr, FALSE); return 0;
      case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT rc;
        GetClientRect(h, &rc);
        if (p.x >= rc.right - Sc(w->hwnd, 5)) { sizing = true; SetCapture(h); return 0; }
        if (p.y < w->SideHeader()) {
          int tw = (rc.right - Sc(w->hwnd, 4)) / 3;
          w->SetSideMode(std::clamp((int)(p.x / std::max(1, tw)), 0, 2));
        }
        return 0;
      }
      case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (sizing) {
          RECT prc;
          GetClientRect(w->hwnd, &prc);
          w->sideW = std::clamp((int)p.x, Sc(w->hwnd, 120), std::max(Sc(w->hwnd, 160), (int)prc.right / 2));
          SetSettingInt(L"PdfSideWidth", MulDiv(w->sideW, 96, Dpi(w->hwnd)));
          w->Layout();
        }
        return 0;
      }
      case WM_LBUTTONUP: if (sizing) { sizing = false; ReleaseCapture(); } return 0;
      case WM_SETCURSOR: {
        POINT p;
        GetCursorPos(&p);
        ScreenToClient(h, &p);
        RECT rc;
        GetClientRect(h, &rc);
        if ((HWND)wp == h && p.x >= rc.right - Sc(w->hwnd, 5)) { SetCursor(LoadCursor(nullptr, IDC_SIZEWE)); return TRUE; }
        break;
      }
      case WM_NOTIFY: {
        NMHDR* n = (NMHDR*)lp;
        if (n->hwndFrom == w->tree) {
          if (n->code == TVN_SELCHANGEDW) {
            NMTREEVIEWW* tv = (NMTREEVIEWW*)lp;
            if (tv->action != TVC_UNKNOWN) w->OnBookmark((int)tv->itemNew.lParam);
          } else if (n->code == NM_CLICK) {
            TVHITTESTINFO ht = {};
            GetCursorPos(&ht.pt);
            ScreenToClient(w->tree, &ht.pt);
            HTREEITEM it = TreeView_HitTest(w->tree, &ht);
            if (it && (ht.flags & TVHT_ONITEM) && it == TreeView_GetSelection(w->tree)) {
              TVITEMW ti = {TVIF_PARAM};
              ti.hItem = it;
              TreeView_GetItem(w->tree, &ti);
              w->OnBookmark((int)ti.lParam);
            }
          }
        }
        return 0;
      }
      case WM_MEASUREITEM: { MEASUREITEMSTRUCT* mi = (MEASUREITEMSTRUCT*)lp; mi->itemHeight = Sc(w->hwnd, 50); return TRUE; }
      case WM_DRAWITEM: { DRAWITEMSTRUCT* d = (DRAWITEMSTRUCT*)lp; if (d->hwndItem == w->clist && d->itemID != (UINT)-1) w->DrawComment(d); return TRUE; }
      case WM_COMMAND:
        if ((HWND)lp == w->clist) {
          int sel = (int)SendMessageW(w->clist, LB_GETCURSEL, 0, 0);
          int idx = sel >= 0 ? (int)SendMessageW(w->clist, LB_GETITEMDATA, sel, 0) : -1;
          if (HIWORD(wp) == LBN_SELCHANGE) w->OnCommentClick(idx, false);
          else if (HIWORD(wp) == LBN_DBLCLK) w->OnCommentClick(idx, true);
        }
        return 0;
      case WM_CONTEXTMENU:
        if ((HWND)wp == w->clist) {
          POINT sp = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}, cp = sp;
          ScreenToClient(w->clist, &cp);
          LRESULT hit = SendMessageW(w->clist, LB_ITEMFROMPOINT, 0, MAKELPARAM(cp.x, cp.y));
          int item = HIWORD(hit) ? -1 : LOWORD(hit);
          int idx = item >= 0 ? (int)SendMessageW(w->clist, LB_GETITEMDATA, item, 0) : -1;
          if (idx < 0 || idx >= (int)w->comments.size()) return 0;
          SendMessageW(w->clist, LB_SETCURSEL, item, 0);
          w->OnCommentClick(idx, false);
          HMENU pm = CreatePopupMenu();
          AppendMenuStr(pm, A_EDIT, tr(L"Edit Comment...", L"编辑注释..."));
          AppendMenuStr(pm, A_COLOR, tr(L"Color...", L"颜色..."));
          AppendMenuStr(pm, A_DELETE, tr(L"Delete Comment", L"删除注释"));
          int cmd = TrackPopupMenu(pm, TPM_RETURNCMD | TPM_RIGHTBUTTON, sp.x, sp.y, 0, w->hwnd, nullptr);
          DestroyMenu(pm);
          if (cmd) w->Command(cmd, 0, nullptr);
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
  }
  // ------------------------------------------------------------ find bar
  int FindBarH() { return Sc(hwnd, 36); }
  void LayoutFind() {
    if (!findBar) return;
    RECT rc;
    GetClientRect(findBar, &rc);
    int h = Sc(hwnd, 26), y = (rc.bottom - h) / 2, x = Sc(hwnd, 8);
    auto place = [&](HWND c, int w) { SetWindowPos(c, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE); x += w + Sc(hwnd, 6); };
    place(findEdit, Sc(hwnd, 230));
    place(GetDlgItem(findBar, V_FINDPREV), Sc(hwnd, 30));
    place(GetDlgItem(findBar, V_FINDNEXT), Sc(hwnd, 30));
    place(findCase, Sc(hwnd, 100));
    place(findWord, Sc(hwnd, 110));
    int closeW = Sc(hwnd, 30);
    int lw = std::max(0, (int)rc.right - x - closeW - Sc(hwnd, 10));
    SetWindowPos(findLabel, nullptr, x, y + Sc(hwnd, 4), lw, h - Sc(hwnd, 4), SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(GetDlgItem(findBar, V_FIND_CLOSE), nullptr, rc.right - closeW - Sc(hwnd, 6), y, closeW, h, SWP_NOZORDER | SWP_NOACTIVATE);
  }
  static LRESULT CALLBACK FindProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    PdfWnd* w = (PdfWnd*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) { w = (PdfWnd*)((CREATESTRUCTW*)lp)->lpCreateParams; SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w); }
    if (!w) return DefWindowProcW(h, m, wp, lp);
    switch (m) {
      case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        FillSolid(dc, rc, Pal().panel);
        RECT b = {0, rc.bottom - 1, rc.right, rc.bottom};
        FillSolid(dc, b, Pal().separator);
        EndPaint(h, &ps);
        return 0;
      }
      case WM_ERASEBKGND: return 1;
      case WM_SIZE: w->LayoutFind(); return 0;
      case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN:
        SetTextColor((HDC)wp, Pal().text);
        SetBkColor((HDC)wp, Pal().panel);
        return (LRESULT)CachedBrush(Pal().panel);
      case WM_COMMAND:
        if (LOWORD(wp) == V_FINDNEXT || LOWORD(wp) == V_FINDPREV || LOWORD(wp) == V_FIND_CLOSE) { w->Command(LOWORD(wp), 0, nullptr); return 0; }
        if ((HWND)lp == w->findCase || (HWND)lp == w->findWord) { w->hitsValid = false; return 0; }
        if ((HWND)lp == w->findEdit && HIWORD(wp) == EN_CHANGE) { w->hitsValid = false; return 0; }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
  }
  void CreatePanels() {
    sideW = Sc(hwnd, (int)GetSettingInt(L"PdfSideWidth", 210));
    side = CreateWindowExW(0, kSideClass, L"", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 10, 10, hwnd, nullptr, nullptr, this);
    thumbWnd = CreateWindowExW(0, kThumbClass, L"", WS_CHILD | WS_VSCROLL | WS_TABSTOP, 0, 0, 10, 10, side, nullptr, nullptr, this);
    tree = CreateWindowExW(0, WC_TREEVIEWW, L"", WS_CHILD | WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT | TVS_INFOTIP, 0, 0, 10, 10, side, nullptr, nullptr, nullptr);
    clist = CreateWindowExW(0, L"LISTBOX", L"", WS_CHILD | WS_VSCROLL | WS_TABSTOP | LBS_OWNERDRAWFIXED | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 0, 0, 10, 10, side, nullptr, nullptr, nullptr);
    uiFont = UiFont(Dpi(hwnd), 9);
    SendMessageW(tree, WM_SETFONT, (WPARAM)uiFont, FALSE);
    TreeView_SetBkColor(tree, Pal().chrome);
    TreeView_SetTextColor(tree, Pal().text);
    TreeView_SetItemHeight(tree, Sc(hwnd, 24));
    ThemeScrollbars(thumbWnd);
    ThemeScrollbars(tree);
    ThemeScrollbars(clist);
    findBar = CreateWindowExW(0, kFindClass, L"", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 10, 10, hwnd, nullptr, nullptr, this);
    findEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 10, 10, findBar, nullptr, nullptr, nullptr);
    SendMessageW(findEdit, EM_SETCUEBANNER, TRUE, (LPARAM)tr(L"Find in document", L"在文档中查找"));
    HWND prev = CreateWindowW(L"BUTTON", L"\u25B2", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10, findBar, (HMENU)(INT_PTR)V_FINDPREV, nullptr, nullptr);
    HWND next = CreateWindowW(L"BUTTON", L"\u25BC", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10, findBar, (HMENU)(INT_PTR)V_FINDNEXT, nullptr, nullptr);
    findCase = CreateWindowW(L"BUTTON", tr(L"Match case", L"区分大小写"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0, 10, 10, findBar, (HMENU)(INT_PTR)V_FIND_CASE, nullptr, nullptr);
    findWord = CreateWindowW(L"BUTTON", tr(L"Whole words", L"全字匹配"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0, 10, 10, findBar, (HMENU)(INT_PTR)V_FIND_WORD, nullptr, nullptr);
    findLabel = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 0, 0, 10, 10, findBar, nullptr, nullptr, nullptr);
    HWND close = CreateWindowW(L"BUTTON", L"\u2715", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10, findBar, (HMENU)(INT_PTR)V_FIND_CLOSE, nullptr, nullptr);
    for (HWND c : {findEdit, prev, next, findCase, findWord, findLabel, close}) SendMessageW(c, WM_SETFONT, (WPARAM)uiFont, FALSE);
    SetWindowSubclass(findEdit, [](HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) -> LRESULT {
      PdfWnd* w = (PdfWnd*)ref;
      if (msg == WM_KEYDOWN && wp == VK_RETURN) { w->FindStep(GetKeyState(VK_SHIFT) < 0 ? -1 : 1); return 0; }
      if (msg == WM_KEYDOWN && wp == VK_ESCAPE) { w->ShowFind(false); return 0; }
      if (msg == WM_CHAR && (wp == L'\r' || wp == 27)) return 0;
      return DefSubclassProc(h, msg, wp, lp);
    }, 1, (DWORD_PTR)this);
  }

  // ------------------------------------------------------------ mouse
  int HitHandle(POINT p) {
    PdfMark* m = Sel();
    if (!m) return 0;
    RECT r = PageRc(selPage);
    Gdiplus::RectF b = m->Bounds();
    double k = K(selPage);
    int hx = r.left + (int)((b.X + b.Width) * k), hy = r.top + (int)((b.Y + b.Height) * k);
    return abs(p.x - hx) <= Sc(hwnd, 6) && abs(p.y - hy) <= Sc(hwnd, 6);
  }
  int HitMarkAt(int page, POINT p) {
    if (page < 0 || page >= (int)ep.size()) return -1;
    Gdiplus::PointF q = ToPage(page, p);
    float tol = (float)(Sc(hwnd, 4) / K(page));
    auto& ms = ep[page].marks;
    for (int j = (int)ms.size() - 1; j >= 0; j--) if (HitMark(ms[j], q.X, q.Y, tol)) return j;
    return -1;
  }
  void MouseDown(POINT p, bool dbl) {
    SetFocus(view);
    CommitEdit();
    CommitForm();
    thumbFocus = false;
    int page = PageAt(p);
    if (page >= 0) clickPage = page;
    dragMode = 0;
    dragPushed = false;
    dragStart = p;
    annDragPt = p;
    if (tool == T_SELECT || page < 0) {
      if (Sel() && HitHandle(p)) { dragMode = 2; dragPage = selPage; dragOrig = *Sel(); SetCapture(view); return; }
      if (SelAnnot() && HitAnnHandle(p)) { dragMode = 7; dragPage = annPage; SetCapture(view); return; }
      int hit = HitMarkAt(page, p);
      if (hit >= 0) {
        annPage = -1;
        tsel = TSel();
        Select(page, hit);
        if (dbl && ep[page].marks[hit].kind == PdfMark::Text) { BeginEdit(page, hit, ep[page].marks[hit]); return; }
        dragMode = 1;
        dragPage = page;
        dragOrig = ep[page].marks[hit];
        SetCapture(view);
        return;
      }
      if (page >= 0) {
        int ai = HitAnnotAt(page, p);
        if (ai >= 0) {
          AnnotInfo a = (*Annots(page))[ai];
          SelectAnnot(page, a.num, a.index);
          if (dbl && a.num) { EditAnnotText(page, a.num); return; }
          if (a.num && a.kind != AnnotKind::Highlight && a.kind != AnnotKind::Underline && a.kind != AnnotKind::StrikeOut && a.kind != AnnotKind::Squiggly) {
            dragMode = 6;
            dragPage = page;
            SetCapture(view);
          }
          return;
        }
        if (FormClick(page, p)) { annPage = -1; return; }
        pdf::PageText* t = Text(page);
        Gdiplus::PointF q = ToPage(page, p);
        int g = t ? pdf::GlyphAt(*t, q.X, q.Y, false) : -1;
        if (g >= 0) {
          if (selIdx >= 0) { selIdx = selPage = -1; }
          annPage = -1;
          if (dbl) SelectWord(page, g);
          else if (GetKeyState(VK_SHIFT) < 0 && tsel.Valid() && tsel.page == page) tsel.b = g;
          else tsel = {page, g, g};
          dragMode = dbl ? 0 : 5;
          dragPage = page;
          if (dragMode) SetCapture(view);
          InvalidateRect(view, nullptr, FALSE);
          UpdateStatus();
          return;
        }
      }
      bool had = selIdx >= 0 || annPage >= 0 || tsel.Valid();
      selIdx = selPage = -1;
      annPage = -1;
      tsel = TSel();
      if (had) { InvalidateRect(view, nullptr, FALSE); UpdateStatus(); }
      dragMode = 4;  // pan
      dragScrollX = scrollX;
      dragScrollY = scrollY;
      SetCapture(view);
      return;
    }
    if (!model && !EnsureModel()) { SetTool(T_SELECT); return; }
    Gdiplus::PointF q = ToPage(page, p);
    if (IsMarkupTool(tool)) {
      pdf::PageText* t = Text(page);
      int g = t ? pdf::GlyphAt(*t, q.X, q.Y, true) : -1;
      if (g < 0) return;
      tsel = {page, g, g};
      dragMode = 5;
      dragPage = page;
      SetCapture(view);
      InvalidateRect(view, nullptr, FALSE);
      return;
    }
    if (tool == A_NOTE) { CreateNote(page, q); return; }
    if (tool == T_EDITTEXT) { EditRunAt(page, q); return; }
    if (tool == A_FREETEXT) {
      PdfMark m = NewMark(PdfMark::Text);
      m.x = q.X;
      m.y = q.Y - m.size * 0.6f;
      LayoutTextMark(m);
      annPage = -1;
      BeginEdit(page, -1, m, -1);
      return;
    }
    if (tool == T_TEXT) {
      int hit = HitMarkAt(page, p);
      if (hit >= 0 && ep[page].marks[hit].kind == PdfMark::Text) { Select(page, hit); BeginEdit(page, hit, ep[page].marks[hit]); return; }
      PdfMark m = NewMark(PdfMark::Text);
      m.x = q.X;
      m.y = q.Y - m.size * 0.6f;
      LayoutTextMark(m);
      selIdx = -1;
      BeginEdit(page, -1, m);
      return;
    }
    if (tool == A_INK || tool == A_SQUARE || tool == A_CIRCLE) {
      creating = NewMark(tool == A_INK ? PdfMark::Ink : tool == A_SQUARE ? PdfMark::Rect : PdfMark::Ellipse);
      creating.color = drawColor;
    } else {
      static const PdfMark::Kind kinds[] = {PdfMark::Ink, PdfMark::Highlight, PdfMark::Rect, PdfMark::Ellipse, PdfMark::Line, PdfMark::Arrow, PdfMark::Whiteout};
      if (tool < T_PEN || tool > T_WHITEOUT) return;
      creating = NewMark(kinds[tool - T_PEN]);
    }
    creating.x = q.X;
    creating.y = q.Y;
    if (creating.kind == PdfMark::Ink) creating.strokes.push_back({q});
    dragMode = 3;
    dragPage = page;
    SetCapture(view);
    InvalidateRect(view, nullptr, FALSE);
  }
  void MouseMove(POINT p) {
    if (!dragMode) {
      if (tool == T_EDITTEXT) {
        int page = PageAt(p), r = -1;
        if (page >= 0) {
          pdf::PageText* t = Text(page);
          Gdiplus::PointF q = ToPage(page, p);
          r = t ? pdf::RunAt(*t, q.X, q.Y) : -1;
        }
        if (r != hoverRun || page != hoverPage) { hoverRun = r; hoverPage = page; InvalidateRect(view, nullptr, FALSE); }
      }
      return;
    }
    if (dragMode == 4) {
      scrollX = dragScrollX - (p.x - dragStart.x);
      scrollY = dragScrollY - (p.y - dragStart.y);
      UpdateScroll();
      InvalidateRect(view, nullptr, FALSE);
      UpdateStatus();
      return;
    }
    if (dragMode == 5) {
      pdf::PageText* t = Text(dragPage);
      if (!t) return;
      RECT r = PageRc(dragPage);
      POINT c = {std::clamp<LONG>(p.x, r.left, r.right), std::clamp<LONG>(p.y, r.top, r.bottom)};
      Gdiplus::PointF q = ToPage(dragPage, c);
      int g = pdf::GlyphAt(*t, q.X, q.Y, true);
      if (g >= 0 && g != tsel.b) { tsel.b = g; InvalidateRect(view, nullptr, FALSE); }
      return;
    }
    if (dragMode == 6 || dragMode == 7) { annDragPt = p; InvalidateRect(view, nullptr, FALSE); return; }
    Gdiplus::PointF q = ToPage(dragPage, p), q0 = ToPage(dragPage, dragStart);
    if (dragMode == 1 || dragMode == 2) {
      if (!dragPushed) {
        if (abs(p.x - dragStart.x) < 2 && abs(p.y - dragStart.y) < 2) return;
        PushUndo();
        dragPushed = true;
      }
      PdfMark* m = Sel();
      if (!m) return;
      *m = dragOrig;
      if (dragMode == 1) OffsetMark(*m, q.X - q0.X, q.Y - q0.Y);
      else {
        Gdiplus::RectF g = dragOrig.Geo();
        float nw = std::max(4.0f, g.Width + (q.X - q0.X)), nh = std::max(4.0f, g.Height + (q.Y - q0.Y));
        if (dragOrig.kind == PdfMark::Image || dragOrig.kind == PdfMark::Text) {  // keep proportions
          float s = std::max(nw / std::max(1.0f, g.Width), nh / std::max(1.0f, g.Height));
          nw = g.Width * s;
          nh = g.Height * s;
        }
        if (dragOrig.kind == PdfMark::Line || dragOrig.kind == PdfMark::Arrow) {
          // move the end point
          m->w = dragOrig.w + (q.X - q0.X);
          m->h = dragOrig.h + (q.Y - q0.Y);
        } else ResizeMark(*m, g, Gdiplus::RectF(g.X, g.Y, nw, nh));
      }
      InvalidateRect(view, nullptr, FALSE);
      return;
    }
    if (dragMode == 3) {
      if (creating.kind == PdfMark::Ink) {
        auto& s = creating.strokes.back();
        if (s.empty() || std::fabs(s.back().X - q.X) + std::fabs(s.back().Y - q.Y) > 0.6f / (float)K(dragPage) + 0.3f) s.push_back(q);
      } else {
        creating.w = q.X - creating.x;
        creating.h = q.Y - creating.y;
        if (GetKeyState(VK_SHIFT) < 0 && creating.kind != PdfMark::Line && creating.kind != PdfMark::Arrow) {
          float d = std::max(std::fabs(creating.w), std::fabs(creating.h));
          creating.w = creating.w < 0 ? -d : d;
          creating.h = creating.h < 0 ? -d : d;
        }
      }
      InvalidateRect(view, nullptr, FALSE);
    }
  }
  void MouseUp() {
    if (GetCapture() == view) ReleaseCapture();
    int mode = dragMode;
    dragMode = 0;
    if (mode == 5) {
      if (IsMarkupTool(tool)) MarkupSelection(tool);
      InvalidateRect(view, nullptr, FALSE);
      UpdateStatus();
      return;
    }
    if (mode == 6 || mode == 7) {
      AnnotInfo* a = SelAnnot();
      Gdiplus::PointF q = ToPage(dragPage, annDragPt), q0 = ToPage(dragPage, dragStart);
      float dx = q.X - q0.X, dy = q.Y - q0.Y;
      if (a && (std::fabs(dx) > 0.5f || std::fabs(dy) > 0.5f) && (abs(annDragPt.x - dragStart.x) > 2 || abs(annDragPt.y - dragStart.y) > 2)) {
        int page = annPage, num = a->num;
        Gdiplus::RectF r = a->rect;
        r.Width = std::max(4.0f, r.Width + dx);
        r.Height = std::max(4.0f, r.Height + dy);
        if (mode == 6) AnnotEdit([&] { return MoveAnnot(*model, ep[page].pg, num, dx, dy); });
        else AnnotEdit([&] { return ResizeAnnot(*model, ep[page].pg, num, r); });
      }
      InvalidateRect(view, nullptr, FALSE);
      return;
    }
    if (mode == 3) {
      PdfMark m = creating;
      bool ok;
      if (m.kind == PdfMark::Ink) ok = !m.strokes.empty() && !m.strokes[0].empty();
      else if (m.kind == PdfMark::Line || m.kind == PdfMark::Arrow) ok = std::hypot(m.w, m.h) >= 3;
      else {
        Gdiplus::RectF g = m.Geo();
        m.x = g.X; m.y = g.Y; m.w = g.Width; m.h = g.Height;
        ok = g.Width >= 2 && g.Height >= 2;
      }
      if (ok && (tool == A_INK || tool == A_SQUARE || tool == A_CIRCLE)) {
        NewAnnot na;
        na.kind = tool == A_INK ? AnnotKind::Ink : tool == A_SQUARE ? AnnotKind::Square : AnnotKind::Circle;
        na.color = m.color;
        na.width = m.width;
        na.ink = m.strokes;
        na.rect = Gdiplus::RectF(m.x, m.y, m.w, m.h);
        int page = dragPage;
        if (tool != A_INK) { tool = T_SELECT; UpdateToolUi(); }
        NewAnnotation(page, na);
        if (tool == A_INK) annPage = -1;
      } else if (ok) {
        AddMark(dragPage, m);
        if (tool != T_PEN && tool != T_HILITE) { tool = T_SELECT; UpdateToolUi(Sel()); }
        else { selIdx = -1; }
      }
      InvalidateRect(view, nullptr, FALSE);
      UpdateStatus();
    }
  }
  bool SetCursorFor(POINT p) {
    LPCWSTR c = IDC_ARROW;
    if (tool == T_TEXT || tool == A_FREETEXT || IsMarkupTool(tool)) c = IDC_IBEAM;
    else if (tool == T_EDITTEXT) c = hoverRun >= 0 ? IDC_IBEAM : IDC_ARROW;
    else if (tool != T_SELECT) c = IDC_CROSS;
    else if (dragMode == 4) c = IDC_HAND;
    else if (dragMode == 5) c = IDC_IBEAM;
    else if (Sel() && HitHandle(p)) c = IDC_SIZENWSE;
    else if (SelAnnot() && HitAnnHandle(p)) c = IDC_SIZENWSE;
    else {
      int page = PageAt(p);
      int fi, wi;
      if (HitMarkAt(page, p) >= 0) c = IDC_SIZEALL;
      else if (page >= 0 && HitAnnotAt(page, p) >= 0) c = IDC_HAND;
      else if (page >= 0 && WidgetAt(page, p, fi, wi)) c = Fields()[fi].type == "Tx" && !Fields()[fi].ReadOnly() ? IDC_IBEAM : IDC_HAND;
      else if (page >= 0) {
        pdf::PageText* t = model ? Text(page) : nullptr;
        Gdiplus::PointF q = ToPage(page, p);
        if (t && pdf::GlyphAt(*t, q.X, q.Y, false) >= 0) c = IDC_IBEAM;
      }
    }
    SetCursor(LoadCursor(nullptr, c));
    return true;
  }

  static LRESULT CALLBACK ViewProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    PdfWnd* w = (PdfWnd*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) { w = (PdfWnd*)((CREATESTRUCTW*)lp)->lpCreateParams; SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w); }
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
        w->Paint(mdc);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mdc, 0, 0, SRCCOPY);
        SelectObject(mdc, ob);
        DeleteObject(bmp);
        DeleteDC(mdc);
        EndPaint(h, &ps);
        return 0;
      }
      case WM_ERASEBKGND: return 1;
      case WM_SIZE: if (w->fitMode) w->Relayout(); else { w->UpdateScroll(); InvalidateRect(h, nullptr, FALSE); } w->PositionEdit(); return 0;
      case WM_VSCROLL: case WM_HSCROLL: {
        bool v = m == WM_VSCROLL;
        SCROLLINFO si = {sizeof(si), SIF_ALL};
        GetScrollInfo(h, v ? SB_VERT : SB_HORZ, &si);
        int& pos = v ? w->scrollY : w->scrollX;
        int line = Sc(w->hwnd, 40);
        switch (LOWORD(wp)) {
          case SB_LINEUP: pos -= line; break;
          case SB_LINEDOWN: pos += line; break;
          case SB_PAGEUP: pos -= (int)si.nPage; break;
          case SB_PAGEDOWN: pos += (int)si.nPage; break;
          case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = si.nTrackPos; break;
        }
        w->UpdateScroll();
        InvalidateRect(h, nullptr, FALSE);
        w->UpdateStatus();
        w->PositionEdit();
        return 0;
      }
      case WM_MOUSEWHEEL: {
        int d = GET_WHEEL_DELTA_WPARAM(wp);
        if (GetKeyState(VK_CONTROL) < 0) { w->SetZoom(w->zoom * (d > 0 ? 1.1 : 1 / 1.1)); return 0; }
        w->scrollY -= d * Sc(w->hwnd, 100) / 120;
        w->UpdateScroll();
        InvalidateRect(h, nullptr, FALSE);
        w->UpdateStatus();
        w->PositionEdit();
        return 0;
      }
      case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: w->MouseDown({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}, m == WM_LBUTTONDBLCLK); return 0;
      case WM_MOUSEMOVE: w->MouseMove({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}); return 0;
      case WM_LBUTTONUP: w->MouseUp(); return 0;
      case WM_CAPTURECHANGED: if ((HWND)lp != h && w->dragMode) w->MouseUp(); return 0;
      case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) { POINT p; GetCursorPos(&p); ScreenToClient(h, &p); return w->SetCursorFor(p); }
        break;
      case WM_COMMAND:
        if ((HWND)lp == w->editBox && HIWORD(wp) == EN_CHANGE) w->PositionEdit();
        return 0;
      case WM_COMMIT_EDIT: if (wp) w->CommitForm(wp == 2 ? 1 : wp == 3 ? -1 : 0); else w->CommitEdit(); return 0;
      case WM_CTLCOLOREDIT:
        if ((HWND)lp == w->formEdit) {
          SetTextColor((HDC)wp, RGB(0, 0, 0));
          SetBkColor((HDC)wp, RGB(255, 255, 255));
          return (LRESULT)GetStockObject(WHITE_BRUSH);
        }
        if ((HWND)lp == w->editBox) {
          SetTextColor((HDC)wp, w->editMark.color);
          SetBkColor((HDC)wp, RGB(255, 255, 255));
          return (LRESULT)GetStockObject(WHITE_BRUSH);
        }
        break;
      case WM_KEYDOWN: {
        bool shift = GetKeyState(VK_SHIFT) < 0;
        if (PdfMark* sel = w->Sel()) {
          float step = shift ? 10.0f : 1.0f;
          float dx = wp == VK_LEFT ? -step : wp == VK_RIGHT ? step : 0, dy = wp == VK_UP ? -step : wp == VK_DOWN ? step : 0;
          if (dx || dy) { w->PushUndo(); OffsetMark(*w->Sel(), dx, dy); InvalidateRect(h, nullptr, FALSE); return 0; }
          if (wp == VK_DELETE || wp == VK_BACK) { w->DeleteSel(); return 0; }
          if ((wp == VK_RETURN || wp == VK_F2) && sel->kind == PdfMark::Text) { w->BeginEdit(w->selPage, w->selIdx, *sel); return 0; }
        }
        if (w->annPage >= 0 && (wp == VK_DELETE || wp == VK_BACK)) { w->DeleteSelAnnot(); return 0; }
        if (w->annPage >= 0 && (wp == VK_RETURN || wp == VK_F2)) { w->EditAnnotText(w->annPage, w->annNum); return 0; }
        if (wp == VK_ESCAPE) {
          if (w->findBar && IsWindowVisible(w->findBar)) { w->ShowFind(false); return 0; }
          if (w->tool != T_SELECT) w->SetTool(T_SELECT);
          else { w->annPage = -1; w->tsel = TSel(); w->Select(-1, -1); }
          return 0;
        }
        switch (wp) {
          case VK_DOWN: w->scrollY += Sc(w->hwnd, 40); break;
          case VK_UP: w->scrollY -= Sc(w->hwnd, 40); break;
          case VK_NEXT: case VK_SPACE: w->GoPage(w->CurrentPage() + 1); return 0;
          case VK_PRIOR: w->GoPage(w->CurrentPage() - 1); return 0;
          case VK_HOME: w->GoPage(0); return 0;
          case VK_END: w->GoPage((int)w->doc.sizes.size() - 1); return 0;
          case VK_LEFT: w->scrollX -= Sc(w->hwnd, 40); break;
          case VK_RIGHT: w->scrollX += Sc(w->hwnd, 40); break;
          default: return 0;
        }
        w->UpdateScroll();
        InvalidateRect(h, nullptr, FALSE);
        w->UpdateStatus();
        return 0;
      }
      case WM_RBUTTONUP: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int page = w->PageAt(p);
        if (page >= 0) w->clickPage = page;
        int hit = w->model ? w->HitMarkAt(page, p) : -1;
        if (hit >= 0) w->Select(page, hit);
        int ah = hit < 0 && page >= 0 && w->model ? w->HitAnnotAt(page, p) : -1;
        if (ah >= 0) { AnnotInfo a = (*w->Annots(page))[ah]; w->SelectAnnot(page, a.num, a.index); }
        bool inSel = false;
        if (hit < 0 && ah < 0 && w->tsel.Valid() && w->tsel.page == page) {
          if (pdf::PageText* t = w->Text(page)) {
            Gdiplus::PointF q = w->ToPage(page, p);
            for (auto& r : pdf::RangeRects(*t, w->tsel.a, w->tsel.b)) if (q.X >= r.x0 - 2 && q.X <= r.x1 + 2 && q.Y >= r.y0 - 2 && q.Y <= r.y1 + 2) inSel = true;
          }
        }
        HMENU pm = CreatePopupMenu();
        if (hit >= 0) {
          AppendMenuStr(pm, E_DELETE, tr(L"Delete Object\tDel", L"删除对象\tDel"));
          AppendMenuStr(pm, E_COLORPICK, tr(L"Color...", L"颜色..."));
          AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
        }
        if (ah >= 0) {
          AppendMenuStr(pm, A_EDIT, tr(L"Edit Comment...\tEnter", L"编辑注释...\tEnter"));
          AppendMenuStr(pm, A_COLOR, tr(L"Comment Color...", L"注释颜色..."));
          AppendMenuStr(pm, A_DELETE, tr(L"Delete Comment\tDel", L"删除注释\tDel"));
          AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
        }
        if (inSel) {
          AppendMenuStr(pm, CMD_COPY, tr(L"Copy\tCtrl+C", L"复制\tCtrl+C"));
          AppendMenuStr(pm, A_HILITE, tr(L"Highlight Text", L"高亮文本"));
          AppendMenuStr(pm, A_UNDERLINE, tr(L"Underline Text", L"文本下划线"));
          AppendMenuStr(pm, A_STRIKE, tr(L"Strikethrough Text", L"文本删除线"));
          AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
        }
        AppendMenuStr(pm, T_TEXT, tr(L"Add Text", L"添加文字"));
        AppendMenuStr(pm, A_NOTE, tr(L"Add Sticky Note", L"添加便笺"));
        AppendMenuStr(pm, T_IMAGE, tr(L"Insert Image...", L"插入图片..."));
        AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
        AppendMenuStr(pm, G_ROTL, tr(L"Rotate Page Left", L"向左旋转页面"));
        AppendMenuStr(pm, G_ROTR, tr(L"Rotate Page Right", L"向右旋转页面"));
        AppendMenuStr(pm, G_BLANK, tr(L"Insert Blank Page After", L"在后面插入空白页"));
        AppendMenuStr(pm, G_INSERT, tr(L"Insert Pages from PDF...", L"从 PDF 插入页面..."));
        AppendMenuStr(pm, G_DELETE, tr(L"Delete Page", L"删除页面"));
        ClientToScreen(h, &p);
        int cmd = TrackPopupMenu(pm, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, w->hwnd, nullptr);
        DestroyMenu(pm);
        if (cmd) w->Command(cmd, 0, nullptr);
        return 0;
      }
    }
    return DefWindowProcW(h, m, wp, lp);
  }

  static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    PdfWnd* w = (PdfWnd*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) { w = (PdfWnd*)((CREATESTRUCTW*)lp)->lpCreateParams; w->hwnd = h; SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w); }
    if (!w) return DefWindowProcW(h, m, wp, lp);
    switch (m) {
      case WM_CREATE: if (!w->headless) WindowOpened(); return 0;
      case WM_SIZE: if (w->view) w->Layout(); return 0;
      case WM_SETFOCUS: if (w->view) SetFocus(w->editBox ? w->editBox : w->view); return 0;
      case WM_COMMAND: w->Command(LOWORD(wp), HIWORD(wp), (HWND)lp); return 0;
      case WM_CLOSE: if (!w->headless && !w->ConfirmClose()) return 0; DestroyWindow(h); return 0;
      case WM_DROPFILES: {
        wchar_t f[MAX_PATH * 2];
        HDROP d = (HDROP)wp;
        UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; i++) if (DragQueryFileW(d, i, f, MAX_PATH * 2)) OpenAny(f, h);
        DragFinish(d);
        return 0;
      }
      case WM_DESTROY: {
        bool hl = w->headless;
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        SetWindowLongPtrW(w->view, GWLP_USERDATA, 0);
        if (w->editFont) DeleteObject(w->editFont);
        if (w->formFont) DeleteObject(w->formFont);
        if (w->uiFont) DeleteObject(w->uiFont);
        for (HWND c : {w->side, w->thumbWnd, w->findBar}) if (c) SetWindowLongPtrW(c, GWLP_USERDATA, 0);
        delete w;
        if (!hl) WindowClosed();
        return 0;
      }
    }
    return DefWindowProcW(h, m, wp, lp);
  }
};

void RegisterPdf() {
  static bool done = false;
  if (done) return;
  WNDCLASSEXW wc = {sizeof(wc)};
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.lpfnWndProc = PdfWnd::Proc;
  wc.lpszClassName = kPdfClass;
  wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
  RegisterClassExW(&wc);
  wc.style = CS_DBLCLKS;
  wc.lpfnWndProc = PdfWnd::ViewProc;
  wc.lpszClassName = kViewClass;
  wc.hbrBackground = nullptr;
  wc.hCursor = nullptr;
  RegisterClassExW(&wc);
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.lpfnWndProc = PdfWnd::ThumbProc;
  wc.lpszClassName = kThumbClass;
  RegisterClassExW(&wc);
  wc.style = 0;
  wc.lpfnWndProc = PdfWnd::SideProc;
  wc.lpszClassName = kSideClass;
  RegisterClassExW(&wc);
  wc.lpfnWndProc = PdfWnd::FindProc;
  wc.lpszClassName = kFindClass;
  RegisterClassExW(&wc);
  done = true;
}

// ---------------------------------------------------------------- command-line editing

std::vector<std::wstring> SplitN(const std::wstring& s, size_t n) {  // first n-1 fields, then the rest
  std::vector<std::wstring> out;
  size_t p = 0;
  while (out.size() + 1 < n) {
    size_t e = s.find(L':', p);
    if (e == std::wstring::npos) break;
    out.push_back(s.substr(p, e - p));
    p = e + 1;
  }
  out.push_back(s.substr(p));
  return out;
}

bool ParseColor(const std::wstring& s, COLORREF& c) { return ParseHex(U8(Trim(s)), c); }

int RunEdit(PdfWnd* w, const std::vector<std::wstring>& ops) {
  if (!w->EnsureModel()) return 6;
  for (const std::wstring& op : ops) {
    size_t colon = op.find(L':');
    std::wstring name = Lower(op.substr(0, colon)), arg = colon == std::wstring::npos ? L"" : op.substr(colon + 1);
    int n = (int)w->ep.size();
    auto fail = [&](const wchar_t* why) { fwprintf(stderr, L"invalid operation \"%ls\": %ls\n", op.c_str(), why); return 7; };
    auto pageOf = [&](const std::wstring& s) { int p = _wtoi(s.c_str()) - 1; return p >= 0 && p < n ? p : -1; };
    auto f = [](const std::wstring& s) { return (float)_wtof(s.c_str()); };
    if (name == L"rotate") {
      auto a = SplitN(arg, 2);
      std::vector<int> idx = ParsePages(a[0], n);
      int deg = a.size() > 1 ? _wtoi(a[1].c_str()) : 90;
      if (idx.empty() || deg % 90) return fail(L"rotate:PAGES:DEGREES");
      w->RotatePages(idx, deg);
    } else if (name == L"delete") {
      std::vector<int> idx = ParsePages(arg, n);
      if (idx.empty() || (int)idx.size() >= n) return fail(L"delete:PAGES (at least one page must remain)");
      w->DeletePages(idx);
    } else if (name == L"extract" || name == L"keep") {
      std::vector<int> idx = ParsePages(arg, n);
      if (idx.empty()) return fail(L"extract:PAGES");
      std::vector<EPage> keep;
      for (int i : idx) keep.push_back(w->ep[i]);
      w->ep = keep;
      w->Rebuild();
    } else if (name == L"move") {
      auto a = SplitN(arg, 2);
      int from = pageOf(a.front()), to = a.size() > 1 ? pageOf(a[1]) : -1;
      if (from < 0 || to < 0) return fail(L"move:FROM:TO");
      w->MovePage(from, to);
    } else if (name == L"blank") {
      int at = arg.empty() ? n : _wtoi(arg.c_str()) - 1;
      if (at < 0 || at > n) return fail(L"blank:POSITION");
      w->InsertBlank(at);
    } else if (name == L"insert") {
      int at = n;
      std::wstring file = arg;
      auto a = SplitN(arg, 2);
      if (a.size() == 2 && !a[0].empty() && std::all_of(a[0].begin(), a[0].end(), iswdigit)) { at = _wtoi(a[0].c_str()) - 1; file = a[1]; }
      if (at < 0 || at > n) return fail(L"insert:[POSITION:]FILE");
      if (!w->InsertFile(file, at)) return 8;
    } else if (name == L"text") {
      auto a = SplitN(arg, 6);  // page:x:y:size:color:text
      if (a.size() < 6 || pageOf(a[0]) < 0) return fail(L"text:PAGE:X:Y:SIZE:RRGGBB:TEXT");
      PdfMark m = w->NewMark(PdfMark::Text);
      m.x = f(a[1]);
      m.y = f(a[2]);
      m.size = std::max(2.0f, f(a[3]));
      if (!a[4].empty() && !ParseColor(a[4], m.color)) return fail(L"bad color");
      for (size_t i = 0; i < a[5].size(); i++) {
        if (a[5][i] == L'\\' && i + 1 < a[5].size() && a[5][i + 1] == L'n') { m.text += L'\n'; i++; }
        else m.text += a[5][i];
      }
      LayoutTextMark(m);
      w->ep[pageOf(a[0])].marks.push_back(m);
    } else if (name == L"rect" || name == L"ellipse" || name == L"highlight" || name == L"whiteout" || name == L"line" || name == L"arrow") {
      auto a = SplitN(arg, 7);  // page:x:y:w:h[:color[:width]]
      if (a.size() < 5 || pageOf(a[0]) < 0) return fail(L"SHAPE:PAGE:X:Y:W:H[:RRGGBB[:WIDTH]]");
      PdfMark::Kind k = name == L"rect" ? PdfMark::Rect : name == L"ellipse" ? PdfMark::Ellipse : name == L"highlight" ? PdfMark::Highlight
                      : name == L"whiteout" ? PdfMark::Whiteout : name == L"line" ? PdfMark::Line : PdfMark::Arrow;
      PdfMark m = w->NewMark(k);
      m.x = f(a[1]); m.y = f(a[2]); m.w = f(a[3]); m.h = f(a[4]);
      if (a.size() > 5 && !a[5].empty() && !ParseColor(a[5], m.color)) return fail(L"bad color");
      if (a.size() > 6) m.width = std::max(0.1f, f(a[6]));
      w->ep[pageOf(a[0])].marks.push_back(m);
    } else if (name == L"image") {
      auto a = SplitN(arg, 6);  // page:x:y:w:h:file
      if (a.size() < 6 || pageOf(a[0]) < 0) return fail(L"image:PAGE:X:Y:W:H:FILE");
      PdfMark m = w->NewMark(PdfMark::Image);
      m.img = std::make_shared<bytes>();
      if (!ReadFileBytes(a[5], *m.img) || !LoadImageBytes(*m.img)) return fail(L"cannot read image");
      m.x = f(a[1]); m.y = f(a[2]); m.w = f(a[3]); m.h = f(a[4]);
      w->ep[pageOf(a[0])].marks.push_back(m);
    } else if (name == L"inpassword") {
      // handled before loading
    } else if (name == L"password" || name == L"encrypt") {
      auto a = SplitN(arg, 3);  // user[:owner[:aes256|aes128|rc4]]
      std::string method = a.size() > 2 ? U8(Lower(Trim(a[2]))) : "aes256";
      if (a[0].empty() || (method != "aes256" && method != "aes128" && method != "rc4")) return fail(L"password:USER[:OWNER[:aes256|aes128|rc4]]");
      w->newSec = std::make_unique<pdf::Security>();
      w->newSec->Create(method, U8(a[0]), a.size() > 1 ? U8(a[1]) : "", pdf::RandomBytes(16));
      w->secMode = 2;
    } else if (name == L"decrypt") {
      w->secMode = 1;
    } else if (name == L"compress") {
      w->compressSave = true;
    } else if (name == L"title" || name == L"author" || name == L"subject" || name == L"keywords") {
      std::string key = name == L"title" ? "Title" : name == L"author" ? "Author" : name == L"subject" ? "Subject" : "Keywords";
      bool found = false;
      for (auto& kv : w->info) if (kv.first == key) { kv.second = arg; found = true; }
      if (!found) w->info.push_back({key, arg});
      w->infoSet = true;
    } else if (name == L"a-highlight" || name == L"a-underline" || name == L"a-strikeout" || name == L"a-squiggly") {
      auto a = SplitN(arg, 3);  // page:text[:color]
      int pg = pageOf(a.front());
      if (pg < 0 || a.size() < 2) return fail(L"a-highlight:PAGE:TEXT[:RRGGBB]");
      pdf::PageText* t = w->Text(pg);
      auto hits = t ? pdf::FindText(*t, a[1]) : std::vector<std::pair<int, int>>();
      if (hits.empty()) return fail(L"text not found on the page");
      int tid = name == L"a-highlight" ? A_HILITE : name == L"a-underline" ? A_UNDERLINE : name == L"a-strikeout" ? A_STRIKE : A_SQUIGGLY;
      COLORREF c = w->AnnotToolColor(tid);
      if (a.size() > 2 && !a[2].empty() && !ParseColor(a[2], c)) return fail(L"bad color");
      NewAnnot na;
      na.kind = MarkupKind(tid);
      na.color = c;
      for (auto& r : pdf::RangeRects(*t, hits[0].first, hits[0].second)) na.quads.push_back(Gdiplus::RectF(r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0));
      na.text = a[1];
      if (!AddAnnot(*w->model, w->ep[pg].pg, na)) return fail(L"could not add the annotation");
    } else if (name == L"a-note") {
      auto a = SplitN(arg, 5);  // page:x:y:text[:color]  (text may not contain ':' unless last)
      if (a.size() < 4 || pageOf(a[0]) < 0) return fail(L"a-note:PAGE:X:Y:TEXT");
      NewAnnot na;
      na.kind = AnnotKind::Note;
      na.rect = Gdiplus::RectF(f(a[1]), f(a[2]), 20, 20);
      na.color = w->noteColor;
      na.text = a[3];
      if (a.size() > 4) { if (!ParseColor(a[4], na.color)) na.text += L":" + a[4]; }
      AddAnnot(*w->model, w->ep[pageOf(a[0])].pg, na);
    } else if (name == L"a-square" || name == L"a-circle") {
      auto a = SplitN(arg, 7);  // page:x:y:w:h[:color[:width]]
      if (a.size() < 5 || pageOf(a[0]) < 0) return fail(L"a-square:PAGE:X:Y:W:H[:RRGGBB[:WIDTH]]");
      NewAnnot na;
      na.kind = name == L"a-square" ? AnnotKind::Square : AnnotKind::Circle;
      na.rect = Gdiplus::RectF(f(a[1]), f(a[2]), f(a[3]), f(a[4]));
      na.color = w->drawColor;
      if (a.size() > 5 && !a[5].empty() && !ParseColor(a[5], na.color)) return fail(L"bad color");
      if (a.size() > 6) na.width = std::max(0.1f, f(a[6]));
      AddAnnot(*w->model, w->ep[pageOf(a[0])].pg, na);
    } else if (name == L"a-ink") {
      auto a = SplitN(arg, 4);  // page:x,y;x,y|x,y;...[:color[:width]]
      if (a.size() < 2 || pageOf(a[0]) < 0) return fail(L"a-ink:PAGE:X,Y;X,Y|X,Y...[:RRGGBB[:WIDTH]]");
      NewAnnot na;
      na.kind = AnnotKind::Ink;
      na.color = w->drawColor;
      std::vector<Gdiplus::PointF> stroke;
      std::wstring s = a[1] + L"|";
      std::wstring tok;
      for (wchar_t c : s) {
        if (c == L';' || c == L'|') {
          size_t comma = tok.find(L',');
          if (comma != std::wstring::npos) stroke.push_back(Gdiplus::PointF(f(tok.substr(0, comma)), f(tok.substr(comma + 1))));
          tok.clear();
          if (c == L'|' && !stroke.empty()) { na.ink.push_back(stroke); stroke.clear(); }
        } else tok += c;
      }
      if (a.size() > 2 && !a[2].empty() && !ParseColor(a[2], na.color)) return fail(L"bad color");
      if (a.size() > 3) na.width = std::max(0.1f, f(a[3]));
      if (na.ink.empty() || !AddAnnot(*w->model, w->ep[pageOf(a[0])].pg, na)) return fail(L"no points");
    } else if (name == L"a-text") {
      auto a = SplitN(arg, 6);  // page:x:y:size:color:text
      if (a.size() < 6 || pageOf(a[0]) < 0) return fail(L"a-text:PAGE:X:Y:SIZE:RRGGBB:TEXT");
      PdfMark m;
      m.kind = PdfMark::Text;
      m.font = w->fontName;
      m.size = std::max(2.0f, f(a[3]));
      m.x = f(a[1]);
      m.y = f(a[2]);
      if (!a[4].empty() && !ParseColor(a[4], m.color)) return fail(L"bad color");
      for (size_t i = 0; i < a[5].size(); i++) {
        if (a[5][i] == L'\\' && i + 1 < a[5].size() && a[5][i + 1] == L'n') { m.text += L'\n'; i++; }
        else m.text += a[5][i];
      }
      LayoutTextMark(m);
      NewAnnot na;
      na.kind = AnnotKind::FreeText;
      na.rect = Gdiplus::RectF(m.x - 2, m.y - 1, m.w + 6, m.h + 3);
      na.font = m.font;
      na.fontSize = m.size;
      na.color = m.color;
      na.text = m.text;
      AddAnnot(*w->model, w->ep[pageOf(a[0])].pg, na);
    } else if (name == L"a-delete" || name == L"a-move" || name == L"a-contents" || name == L"a-color") {
      auto a = SplitN(arg, 4);  // page:index[:...]
      int pg = a.size() >= 2 ? pageOf(a.front()) : -1;
      std::vector<AnnotInfo> list = pg >= 0 ? ListAnnots(*w->model, w->ep[pg].pg) : std::vector<AnnotInfo>();
      std::vector<AnnotInfo> cs;
      for (auto& x : list) if (!x.widget && !x.link) cs.push_back(x);
      int idx = a.size() >= 2 ? _wtoi(a[1].c_str()) - 1 : -1;
      if (idx < 0 || idx >= (int)cs.size()) return fail(L"a-delete|a-move|a-contents|a-color:PAGE:INDEX[:...] (INDEX is 1-based among the page's comments)");
      bool ok = true;
      if (name == L"a-delete") ok = DeleteAnnot(*w->model, w->ep[pg].pg, cs[idx].num, cs[idx].index);
      else if (name == L"a-move") ok = a.size() >= 4 && MoveAnnot(*w->model, w->ep[pg].pg, cs[idx].num, f(a[2]), f(a[3]));
      else if (name == L"a-contents") ok = a.size() >= 3 && SetAnnotContents(*w->model, w->ep[pg].pg, cs[idx].num, a.size() > 3 ? a[2] + L":" + a[3] : a[2]);
      else { COLORREF c; ok = a.size() >= 3 && ParseColor(a[2], c) && SetAnnotColor(*w->model, w->ep[pg].pg, cs[idx].num, c); }
      if (!ok) return fail(L"the comment could not be changed");
    } else if (name == L"flatten-annots") {
      for (auto& e : w->ep) FlattenAnnots(*w->model, e.pg);
    } else if (name == L"fill") {
      auto a = SplitN(arg, 2);  // name:value
      if (a.size() < 2) return fail(L"fill:FIELD:VALUE");
      auto& fs = w->Fields();
      int fi = -1;
      for (int i = 0; i < (int)fs.size(); i++) if (fs[i].name == a[0]) fi = i;
      if (fi < 0) return fail(L"no such form field");
      std::vector<pdf::Page> pl;
      for (auto& e : w->ep) pl.push_back(e.pg);
      if (!SetFieldValue(*w->model, pl, fs[fi], a[1])) return fail(L"the field cannot be set");
      w->fieldsValid = false;
    } else if (name == L"replace-text") {
      auto a = SplitN(arg, 3);  // page:old:new
      int pg = pageOf(a.front());
      if (pg < 0 || a.size() < 3 || a[1].empty()) return fail(L"replace-text:PAGE:OLD:NEW");
      pdf::PageText* t = w->Text(pg);
      auto hits = t ? pdf::FindText(*t, a[1], true) : std::vector<std::pair<int, int>>();
      if (hits.empty()) return fail(L"text not found on the page");
      int ri = t->glyphs[hits[0].first].run;
      const pdf::TextRun run = t->runs[ri];
      std::wstring text = pdf::RangeText(*t, run.first, run.first + run.count - 1);
      size_t at = text.find(a[1]);
      if (at == std::wstring::npos) return fail(L"the text spans several runs");
      text.replace(at, a[1].size(), a[2]);
      w->ReplaceRun(pg, ri, run, w->RunMark(run, text), Trim(text).empty());
    } else if (name.rfind(L"dump-", 0) == 0) {
      std::wstring file = arg, query;
      if (name == L"dump-find") { auto a = SplitN(arg, 2); if (a.size() < 2) return fail(L"dump-find:TEXT:FILE"); query = a[0]; file = a[1]; }
      std::wstring o;
      if (name == L"dump-text") {
        for (int i = 0; i < n; i++) { pdf::PageText* t = w->Text(i); o += Fmt(L"=== page %d ===\n", i + 1) + (t ? t->text : L"") + L"\n"; }
      } else if (name == L"dump-annots") {
        for (int i = 0; i < n; i++)
          for (auto& x : ListAnnots(*w->model, w->ep[i].pg)) {
            std::wstring c = x.contents;
            for (auto& ch : c) if (ch == L'\n' || ch == L'\r' || ch == L'\t') ch = L' ';
            o += Fmt(L"%d\t%hs\t%s\t%s\t%.1f,%.1f,%.1f,%.1f\t%s\n", i + 1, x.subtype.c_str(), c.c_str(), x.author.c_str(), x.rect.X, x.rect.Y, x.rect.Width, x.rect.Height, ColorHex(x.color).c_str());
          }
      } else if (name == L"dump-fields") {
        for (auto& fd : w->Fields()) o += Fmt(L"%s\t%hs\t%s\t%d\t%d\n", fd.name.c_str(), fd.type.c_str(), fd.value.c_str(), fd.flags, fd.widgets.empty() ? 0 : fd.widgets[0].page + 1);
      } else if (name == L"dump-outline") {
        for (auto& ol : w->model->Outline()) {
          int pi = 0;
          for (int i = 0; i < n; i++) if (w->ep[i].pg.orig == ol.pageNum && ol.pageNum) pi = i + 1;
          o += Fmt(L"%d\t%s\t%d\n", ol.level, ol.title.c_str(), pi);
        }
      } else if (name == L"dump-find") {
        for (int i = 0; i < n; i++) {
          pdf::PageText* t = w->Text(i);
          if (!t) continue;
          for (auto& h : pdf::FindText(*t, query))
            for (auto& r : pdf::RangeRects(*t, h.first, h.second)) o += Fmt(L"%d\t%.1f,%.1f,%.1f,%.1f\n", i + 1, r.x0, r.y0, r.x1, r.y1);
        }
      } else if (name == L"dump-info") {
        for (const char* k : {"Title", "Author", "Subject", "Keywords", "Producer"}) o += U16(k) + L"\t" + w->model->InfoText(k) + L"\n";
        o += L"Encrypted\t" + w->SecurityText() + L"\n";
      } else return fail(L"unknown dump");
      std::string u = U8(o);
      if (!WriteFileBytes(file, u)) return fail(L"cannot write the dump file");
    } else return fail(L"unknown operation");
  }
  return 0;
}

}  // namespace

HWND OpenPdf(const std::wstring& path) {
  RegisterPdf();
  PdfWnd* w = new PdfWnd();
  if (!w->Create(true)) { delete w; return nullptr; }
  HWND h = w->hwnd;
  ShowDocWindow(h);
  if (!path.empty() && !w->LoadFile(path)) { DestroyWindow(h); return nullptr; }
  UpdateWindow(h);
  return h;
}

int PdfConvert(const std::wstring& in, const std::wstring& out) {
  RegisterPdf();
  PdfWnd* w = new PdfWnd();
  if (!w->Create(false)) { delete w; return 2; }
  int rc = 0;
  if (!w->LoadFile(in)) rc = 3;
  else if (FileExt(out) == L"png") {
    if (out.find(L"%d") != std::wstring::npos) { for (int i = 0; i < (int)w->doc.sizes.size() && !rc; i++) if (!w->SavePng(Fmt(out.c_str(), i + 1), i)) rc = 4; }
    else if (!w->SavePng(out, 0)) rc = 4;
  } else if (FileExt(out) == L"pdf") {
    // rewrite (repairs damaged files, removes unused objects)
    std::string s;
    if (!w->EnsureModel() || !w->model->Save(s) || !WriteFileBytes(out, s)) rc = 4;
  } else rc = 5;
  DestroyWindow(w->hwnd);
  return rc;
}

int PdfEdit(const std::wstring& in, const std::wstring& out, const std::vector<std::wstring>& ops) {
  RegisterPdf();
  PdfWnd* w = new PdfWnd();
  if (!w->Create(false)) { delete w; return 2; }
  int rc = 0;
  std::wstring pw;
  for (auto& op : ops) if (Lower(op.substr(0, 11)) == L"inpassword:") pw = op.substr(11);
  if (!w->LoadFile(in, pw)) rc = 3;
  else if ((rc = RunEdit(w, ops)) == 0) {
    std::string s;
    if (!w->Build(s) || !WriteFileBytes(out, s)) rc = 4;
  }
  DestroyWindow(w->hwnd);
  return rc;
}

}  // namespace qcsd
