// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Writer dialogs and RichEdit helpers (see wdialogs.h).
#include "wdialogs.h"
#include <commctrl.h>
#include <functional>
#include <algorithm>
#include <cmath>

namespace qcsd {

// ============================ RichEdit helpers ============================
namespace {
struct ReStreamCtx { const std::string* in; size_t pos; std::string* out; };
DWORD CALLBACK InCb(DWORD_PTR c, LPBYTE buf, LONG cb, LONG* pcb) {
  ReStreamCtx* s = (ReStreamCtx*)c;
  size_t n = std::min<size_t>(cb, s->in->size() - s->pos);
  memcpy(buf, s->in->data() + s->pos, n);
  s->pos += n;
  *pcb = (LONG)n;
  return 0;
}
DWORD CALLBACK OutCb(DWORD_PTR c, LPBYTE buf, LONG cb, LONG* pcb) {
  ReStreamCtx* s = (ReStreamCtx*)c;
  s->out->append((const char*)buf, cb);
  *pcb = cb;
  return 0;
}
}  // namespace

void ReStreamIn(HWND re, const std::string& data, UINT fmt) {
  ReStreamCtx s = {&data, 0, nullptr};
  EDITSTREAM es = {(DWORD_PTR)&s, 0, InCb};
  SendMessageW(re, EM_STREAMIN, fmt, (LPARAM)&es);
}
std::string ReStreamOut(HWND re, UINT fmt) {
  std::string out;
  ReStreamCtx s = {nullptr, 0, &out};
  EDITSTREAM es = {(DWORD_PTR)&s, 0, OutCb};
  SendMessageW(re, EM_STREAMOUT, fmt, (LPARAM)&es);
  return out;
}
std::wstring ReText(HWND re, bool raw) {
  GETTEXTLENGTHEX gl = {GTL_DEFAULT | GTL_NUMCHARS, 1200};
  LONG n = (LONG)SendMessageW(re, EM_GETTEXTLENGTHEX, (WPARAM)&gl, 0) + 64;
  std::wstring s(n + 1, 0);
  GETTEXTEX gt = {(DWORD)((n + 1) * sizeof(wchar_t)), raw ? 4u : (DWORD)GT_DEFAULT, 1200, nullptr, nullptr};
  LONG got = (LONG)SendMessageW(re, EM_GETTEXTEX, (WPARAM)&gt, (LPARAM)&s[0]);
  s.resize(std::max<LONG>(0, got));
  return s;
}

CHARRANGE ReInsertLink(HWND re, const std::wstring& link, const std::wstring& text, bool sup, int shade) {
  CHARRANGE sel;
  SendMessageW(re, EM_EXGETSEL, 0, (LPARAM)&sel);
  CHARFORMAT2W cf = {};
  cf.cbSize = sizeof(cf);
  SendMessageW(re, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
  int halfPt = cf.yHeight > 0 ? cf.yHeight / 10 : 22;
  std::string rtf = "{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0\\fnil\\fcharset" + std::to_string((int)cf.bCharSet) + " " + WideToRtfText(cf.szFaceName) + ";}}";
  rtf += "{\\colortbl ;\\red0\\green0\\blue1;";
  if (shade >= 0) rtf += FmtA("\\red%d\\green%d\\blue%d;", GetRValue(shade), GetGValue(shade), GetBValue(shade));
  rtf += "}";
  rtf += "{\\field{\\*\\fldinst{HYPERLINK \"" + WideToRtfText(link) + "\"}}{\\fldrslt{\\f0" + FmtA("\\fs%d\\cf1", halfPt);
  if (shade >= 0) rtf += "\\highlight2";
  if (sup) rtf += "\\super";
  rtf += " " + WideToRtfText(text) + "}}}}";
  ReStreamIn(re, rtf, SF_RTF | SFF_SELECTION);
  CHARRANGE after;
  SendMessageW(re, EM_EXGETSEL, 0, (LPARAM)&after);
  // Typing continues with the surrounding format, not superscript / link colour.
  CHARFORMAT2W tf = cf;
  tf.cbSize = sizeof(tf);
  tf.dwMask = CFM_SUPERSCRIPT | CFM_COLOR | CFM_BACKCOLOR | CFM_LINK;
  tf.dwEffects = (cf.dwEffects & (CFE_AUTOCOLOR | CFE_AUTOBACKCOLOR));
  SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&tf);
  return {sel.cpMin, after.cpMax};
}

bool ParasEmpty(const std::vector<Para>& ps) {
  for (auto& p : ps)
    for (auto& r : p.runs)
      if (!r.image.empty() || r.pageBreak || !Trim(r.text).empty()) return false;
  return true;
}

std::vector<Para> ReGetParas(HWND re) {
  Doc d;
  RtfToDoc(ReStreamOut(re, SF_RTF), d);
  std::vector<Para> ps;
  for (auto& b : d.blocks) {
    if (!b.table) ps.push_back(b.para);
    else for (auto& r : b.rows) for (auto& c : r.cells) for (auto& p : c.paras) ps.push_back(p);
  }
  if (ParasEmpty(ps)) ps.clear();
  return ps;
}

void ReSetParas(HWND re, const Doc& settings, const std::vector<Para>& ps) {
  ReStreamIn(re, ParasToRtf(settings, ps), SF_RTF);
  SendMessageW(re, EM_SETMODIFY, FALSE, 0);
}

// ============================ form framework ============================
namespace {

struct Form {
  HWND h = nullptr;
  HFONT font = nullptr;
  int dpi = 96;
  bool done = false, ok = false;
  std::function<void(int id, int code, HWND ctl)> onCommand;
  std::function<bool()> onOk;  // validation; false keeps the dialog open
  std::vector<HWND> ctls;

  int S(int v) const { return MulDiv(v, dpi, 96); }
  HWND Add(HWND c) { SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE); ctls.push_back(c); return c; }
  HWND Label(const std::wstring& t, int x, int y, int w, int hh = 20) {
    return Add(CreateWindowW(L"STATIC", t.c_str(), WS_CHILD | WS_VISIBLE, S(x), S(y), S(w), S(hh), h, nullptr, nullptr, nullptr));
  }
  HWND Edit(const std::wstring& t, int x, int y, int w, int id = 0) {
    return Add(CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", t.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, S(x), S(y), S(w), S(24), h, (HMENU)(INT_PTR)id, nullptr, nullptr));
  }
  HWND Button(int id, const std::wstring& t, int x, int y, int w, bool def = false) {
    return Add(CreateWindowW(L"BUTTON", t.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | (def ? BS_DEFPUSHBUTTON : 0), S(x), S(y), S(w), S(26), h, (HMENU)(INT_PTR)id, nullptr, nullptr));
  }
  HWND Check(int id, const std::wstring& t, int x, int y, int w, bool on) {
    HWND c = Add(CreateWindowW(L"BUTTON", t.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, S(x), S(y), S(w), S(22), h, (HMENU)(INT_PTR)id, nullptr, nullptr));
    SendMessageW(c, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
    return c;
  }
  HWND Combo(int id, int x, int y, int w, const std::vector<std::wstring>& items, int sel) {
    HWND c = Add(CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, S(x), S(y), S(w), S(240), h, (HMENU)(INT_PTR)id, nullptr, nullptr));
    for (auto& s : items) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)s.c_str());
    SendMessageW(c, CB_SETCURSEL, sel, 0);
    return c;
  }
  HWND Rich(int id, int x, int y, int w, int hh) {
    HWND c = Add(CreateWindowExW(WS_EX_CLIENTEDGE, MSFTEDIT_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | ES_NOHIDESEL,
                                 S(x), S(y), S(w), S(hh), h, (HMENU)(INT_PTR)id, nullptr, nullptr));
    SendMessageW(c, EM_SETEVENTMASK, 0, ENM_SELCHANGE | ENM_CHANGE);
    SendMessageW(c, EM_SETLANGOPTIONS, 0, SendMessageW(c, EM_GETLANGOPTIONS, 0, 0) | IMF_SPELLCHECKING);
    return c;
  }
  static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Form* f = (Form*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!f) return DefWindowProcW(h, m, w, l);
    switch (m) {
      case WM_COMMAND: {
        int id = LOWORD(w);
        if (id == IDOK) { if (!f->onOk || f->onOk()) { f->ok = true; f->done = true; } return 0; }
        if (id == IDCANCEL) { f->done = true; return 0; }
        if (f->onCommand) f->onCommand(id, HIWORD(w), (HWND)l);
        return 0;
      }
      case WM_CLOSE: f->done = true; return 0;
    }
    return DefWindowProcW(h, m, w, l);
  }
  void Create(HWND owner, const std::wstring& title, int w, int hh) {
    static bool reg = false;
    if (!reg) {
      WNDCLASSW wc = {0};
      wc.lpfnWndProc = Proc;
      wc.hInstance = GetModuleHandleW(nullptr);
      wc.lpszClassName = L"QCSDWriterForm";
      wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
      wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
      RegisterClassW(&wc);
      reg = true;
    }
    LoadLibraryW(L"Msftedit.dll");
    dpi = Dpi(owner);
    RECT orc, work;
    MONITORINFO mi = {sizeof(mi)};
    if (GetMonitorInfoW(MonitorFromWindow(owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTONEAREST), &mi)) work = mi.rcWork;
    else SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    GetWindowRect(owner ? owner : GetDesktopWindow(), &orc);
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    int W = 0, H = 0;
    // scale the whole form down when it would not fit the monitor's work area
    for (;;) {
      RECT r = {0, 0, S(w), S(hh)};
      AdjustWindowRectEx(&r, style, FALSE, WS_EX_DLGMODALFRAME);
      W = r.right - r.left;
      H = r.bottom - r.top;
      if ((W <= work.right - work.left && H <= work.bottom - work.top) || dpi <= 48) break;
      dpi = dpi * 15 / 16;
    }
    W = std::min<int>(W, work.right - work.left);
    H = std::min<int>(H, work.bottom - work.top);
    font = UiFont(dpi);
    int px = std::max<int>(work.left, std::min<int>((orc.left + orc.right - W) / 2, work.right - W));
    int py = std::max<int>(work.top, std::min<int>((orc.top + orc.bottom - H) / 2, work.bottom - H));
    h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"QCSDWriterForm", title.c_str(), style, px, py, W, H, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)this);
  }
  bool Run(HWND owner, HWND focus) {
    if (owner) EnableWindow(owner, FALSE);
    ShowWindow(h, SW_SHOW);
    SetFocus(focus ? focus : h);
    MSG msg;
    while (!done && GetMessageW(&msg, nullptr, 0, 0)) {
      if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && (msg.hwnd == h || GetParent(msg.hwnd) == h)) { done = true; continue; }
      wchar_t cls[32] = {0};
      GetClassNameW(msg.hwnd, cls, 32);
      bool rich = _wcsicmp(cls, MSFTEDIT_CLASS) == 0;
      if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && !rich && (msg.hwnd == h || GetParent(msg.hwnd) == h)) {
        wchar_t c2[32] = {0};
        GetClassNameW(msg.hwnd, c2, 32);
        if (_wcsicmp(c2, L"BUTTON") != 0) { SendMessageW(h, WM_COMMAND, IDOK, 0); continue; }
      }
      if (rich && msg.message == WM_KEYDOWN && (msg.wParam == VK_RETURN || (msg.wParam == VK_TAB && GetKeyState(VK_CONTROL) < 0))) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        continue;
      }
      if (!IsDialogMessageW(h, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    if (owner) { EnableWindow(owner, TRUE); SetActiveWindow(owner); }
    DestroyWindow(h);
    DeleteObject(font);
    return ok;
  }
  std::wstring Text(HWND c) {
    int n = GetWindowTextLengthW(c);
    std::wstring s(n + 1, 0);
    GetWindowTextW(c, &s[0], n + 1);
    s.resize(n);
    return s;
  }
};

std::wstring FmtNum(double v) {
  wchar_t b[32];
  swprintf_s(b, L"%.2f", v);
  std::wstring s = b;
  while (!s.empty() && s.back() == L'0') s.pop_back();
  if (!s.empty() && s.back() == L'.') s.pop_back();
  return s.empty() ? L"0" : s;
}
bool ParseNum(const std::wstring& s, double& v) {
  wchar_t* end = nullptr;
  std::wstring t = Trim(s);
  v = wcstod(t.c_str(), &end);
  return end && end != t.c_str();
}
// Centimetres in the Chinese UI, inches otherwise (the usual defaults per locale).
bool UseCm() { return IsChinese() || GetSettingInt(L"WriterUnitsCm", 0) != 0; }
double TwToUnit(int tw) { return UseCm() ? tw / 1440.0 * 2.54 : tw / 1440.0; }
int UnitToTw(double v) { return (int)std::lround(UseCm() ? v / 2.54 * 1440.0 : v * 1440.0); }
const wchar_t* UnitName() { return UseCm() ? tr(L"cm", L"厘米") : tr(L"in", L"英寸"); }

void SetParaAlign(HWND re, WORD a) {
  PARAFORMAT2 pf = {};
  pf.cbSize = sizeof(pf);
  pf.dwMask = PFM_ALIGNMENT;
  pf.wAlignment = a;
  SendMessageW(re, EM_SETPARAFORMAT, 0, (LPARAM)&pf);
}

}  // namespace

// ============================ header / footer ============================
bool HeaderFooterDialog(HWND owner, Doc& s, bool startInFooter) {
  enum { ID_SLOT = 300, ID_FIRSTPG, ID_HDR, ID_FTR, ID_PAGE, ID_PAGES, ID_LEFT, ID_CENTER, ID_RIGHT, ID_CLEAR, ID_HDIST, ID_FDIST };
  Form f;
  f.Create(owner, tr(L"Header & Footer", L"页眉和页脚"), 640, 470);
  std::vector<Para> hdr[HF_COUNT], ftr[HF_COUNT];
  for (int i = 0; i < HF_COUNT; i++) { hdr[i] = s.header[i]; ftr[i] = s.footer[i]; }
  int slot = HF_DEFAULT;
  f.Label(tr(L"Edit:", L"编辑："), 14, 16, 60);
  HWND slotCb = f.Combo(ID_SLOT, 76, 12, 220, {tr(L"Header/footer of all pages", L"所有页的页眉/页脚"), tr(L"First page header/footer", L"首页页眉/页脚")}, 0);
  HWND firstChk = f.Check(ID_FIRSTPG, tr(L"Different first page", L"首页不同"), 318, 14, 200, s.titlePg);
  f.Label(tr(L"Header", L"页眉"), 14, 50, 200);
  HWND hre = f.Rich(ID_HDR, 14, 70, 612, 110);
  f.Label(tr(L"Footer", L"页脚"), 14, 190, 200);
  HWND fre = f.Rich(ID_FTR, 14, 210, 612, 110);
  f.Button(ID_PAGE, tr(L"Page Number", L"页码"), 14, 330, 112);
  f.Button(ID_PAGES, tr(L"Page Count", L"总页数"), 132, 330, 112);
  f.Button(ID_LEFT, tr(L"Left", L"左对齐"), 262, 330, 80);
  f.Button(ID_CENTER, tr(L"Center", L"居中"), 348, 330, 80);
  f.Button(ID_RIGHT, tr(L"Right", L"右对齐"), 434, 330, 80);
  f.Button(ID_CLEAR, tr(L"Clear", L"清除"), 546, 330, 80);
  f.Label(Fmt(tr(L"Header from top (%s):", L"页眉顶端距离（%s）："), UnitName()), 14, 378, 210);
  HWND hd = f.Edit(FmtNum(TwToUnit(s.hdrDist)), 226, 374, 70, ID_HDIST);
  f.Label(Fmt(tr(L"Footer from bottom (%s):", L"页脚底端距离（%s）："), UnitName()), 318, 378, 220);
  HWND fd = f.Edit(FmtNum(TwToUnit(s.ftrDist)), 540, 374, 70, ID_FDIST);
  f.Label(tr(L"Tip: page number fields are shown shaded; they are updated when printing and in Print Layout.",
             L"提示：页码域以灰色底纹显示，打印和页面视图中会自动更新。"), 14, 410, 612, 20);
  f.Button(IDOK, tr(L"OK", L"确定"), 444, 436, 88, true);
  f.Button(IDCANCEL, tr(L"Cancel", L"取消"), 538, 436, 88);
  HWND lastRe = startInFooter ? fre : hre;
  auto load = [&]() {
    ReSetParas(hre, s, hdr[slot]);
    ReSetParas(fre, s, ftr[slot]);
  };
  auto store = [&]() {
    hdr[slot] = ReGetParas(hre);
    ftr[slot] = ReGetParas(fre);
  };
  load();
  f.onCommand = [&](int id, int code, HWND ctl) {
    if ((id == ID_HDR || id == ID_FTR) && code == EN_SETFOCUS) lastRe = ctl;
    if (id == ID_SLOT && code == CBN_SELCHANGE) {
      store();
      slot = (int)SendMessageW(slotCb, CB_GETCURSEL, 0, 0) == 1 ? HF_FIRST : HF_DEFAULT;
      if (slot == HF_FIRST) SendMessageW(firstChk, BM_SETCHECK, BST_CHECKED, 0);
      load();
    }
    if (id == ID_PAGE || id == ID_PAGES) {
      SetFocus(lastRe);
      ReInsertLink(lastRe, id == ID_PAGE ? L"qcsd:PAGE" : L"qcsd:NUMPAGES", id == ID_PAGE ? L"1" : L"1", false, kFieldShade);
    }
    if (id == ID_LEFT || id == ID_CENTER || id == ID_RIGHT) {
      SetFocus(lastRe);
      SetParaAlign(lastRe, id == ID_LEFT ? PFA_LEFT : id == ID_CENTER ? PFA_CENTER : PFA_RIGHT);
    }
    if (id == ID_CLEAR) { SetFocus(lastRe); SetWindowTextW(lastRe, L""); }
  };
  f.onOk = [&]() {
    double a, b;
    if (!ParseNum(f.Text(hd), a) || !ParseNum(f.Text(fd), b) || a < 0 || b < 0 || UnitToTw(a) > s.pageH / 3 || UnitToTw(b) > s.pageH / 3) {
      ErrorBox(f.h, tr(L"Please enter valid distances.", L"请输入有效的距离。"));
      return false;
    }
    store();
    for (int i = 0; i < HF_COUNT; i++) { s.header[i] = hdr[i]; s.footer[i] = ftr[i]; }
    s.titlePg = SendMessageW(firstChk, BM_GETCHECK, 0, 0) == BST_CHECKED;
    s.hdrDist = UnitToTw(a);
    s.ftrDist = UnitToTw(b);
    return true;
  };
  return f.Run(owner, lastRe);
}

// ============================ paragraph ============================
bool ParagraphDialog(HWND owner, ParaDlg& d) {
  Form f;
  f.Create(owner, tr(L"Paragraph", L"段落"), 420, 330);
  f.Label(tr(L"Alignment:", L"对齐方式："), 16, 18, 150);
  HWND al = f.Combo(0, 180, 14, 220, {tr(L"Left", L"左对齐"), tr(L"Centered", L"居中"), tr(L"Right", L"右对齐"), tr(L"Justified", L"两端对齐")}, d.align & 3);
  f.Label(Fmt(tr(L"Indent left (%s):", L"左缩进（%s）："), UnitName()), 16, 58, 160);
  HWND li = f.Edit(FmtNum(TwToUnit(d.left)), 180, 54, 80);
  f.Label(Fmt(tr(L"Indent right (%s):", L"右缩进（%s）："), UnitName()), 16, 90, 160);
  HWND ri = f.Edit(FmtNum(TwToUnit(d.right)), 180, 86, 80);
  f.Label(Fmt(tr(L"First line (%s, - = hanging):", L"首行（%s，负数为悬挂）："), UnitName()), 16, 122, 165);
  HWND fi = f.Edit(FmtNum(TwToUnit(d.first)), 180, 118, 80);
  f.Label(tr(L"Spacing before (pt):", L"段前间距（磅）："), 16, 162, 160);
  HWND sb = f.Edit(FmtNum(d.before / 20.0), 180, 158, 80);
  f.Label(tr(L"Spacing after (pt):", L"段后间距（磅）："), 16, 194, 160);
  HWND sa = f.Edit(FmtNum(d.after / 20.0), 180, 190, 80);
  f.Label(tr(L"Line spacing:", L"行距："), 16, 230, 160);
  const int lines[] = {240, 276, 360, 480, 600, 720};
  int lsel = 0;
  for (int i = 0; i < 6; i++) if (std::abs(lines[i] - d.line) < 6) lsel = i;
  HWND ls = f.Combo(0, 180, 226, 120, {tr(L"Single", L"单倍"), L"1.15", tr(L"1.5 lines", L"1.5 倍"), tr(L"Double", L"2 倍"), L"2.5", tr(L"Triple", L"3 倍")}, lsel);
  f.Button(IDOK, tr(L"OK", L"确定"), 224, 288, 86, true);
  f.Button(IDCANCEL, tr(L"Cancel", L"取消"), 318, 288, 86);
  f.onOk = [&]() {
    double l, r, fl, b, a;
    if (!ParseNum(f.Text(li), l) || !ParseNum(f.Text(ri), r) || !ParseNum(f.Text(fi), fl) || !ParseNum(f.Text(sb), b) || !ParseNum(f.Text(sa), a) ||
        b < 0 || a < 0 || b > 1584 || a > 1584 || l < -20 || r < -20) {
      ErrorBox(f.h, tr(L"Please enter valid numbers.", L"请输入有效的数字。"));
      return false;
    }
    d.align = (int)SendMessageW(al, CB_GETCURSEL, 0, 0);
    d.left = UnitToTw(l);
    d.right = UnitToTw(r);
    d.first = UnitToTw(fl);
    d.before = (int)std::lround(b) * 20;  // whole points keep the tag remainders intact
    d.after = (int)std::lround(a) * 20;
    d.line = lines[std::max(0, (int)SendMessageW(ls, CB_GETCURSEL, 0, 0))];
    return true;
  };
  return f.Run(owner, al);
}

// ============================ note / comment text ============================
bool NoteDialog(HWND owner, const std::wstring& title, const std::wstring& prompt, const Doc& s, std::vector<Para>& paras) {
  Form f;
  f.Create(owner, title, 480, 270);
  f.Label(prompt, 14, 12, 450);
  HWND re = f.Rich(100, 14, 36, 452, 182);
  ReSetParas(re, s, paras);
  f.Button(IDOK, tr(L"OK", L"确定"), 284, 230, 88, true);
  f.Button(IDCANCEL, tr(L"Cancel", L"取消"), 378, 230, 88);
  f.onOk = [&]() { paras = ReGetParas(re); return true; };
  CHARRANGE end = {-1, -1};
  SendMessageW(re, EM_EXSETSEL, 0, (LPARAM)&end);
  return f.Run(owner, re);
}

// ============================ columns ============================
bool ColumnsDialog(HWND owner, ColumnsDlg& d) {
  Form f;
  f.Create(owner, tr(L"Columns", L"分栏"), 360, 170);
  f.Label(tr(L"Number of columns:", L"栏数："), 16, 20, 170);
  HWND n = f.Combo(0, 196, 16, 140, {L"1", L"2", L"3", L"4"}, std::max(0, std::min(3, d.cols - 1)));
  f.Label(Fmt(tr(L"Spacing (%s):", L"间距（%s）："), UnitName()), 16, 60, 170);
  HWND sp = f.Edit(FmtNum(TwToUnit(d.space)), 196, 56, 80);
  f.Label(tr(L"Columns appear in Print Layout, print and PDF.", L"分栏在页面视图、打印和 PDF 中显示。"), 16, 94, 330);
  f.Button(IDOK, tr(L"OK", L"确定"), 160, 128, 86, true);
  f.Button(IDCANCEL, tr(L"Cancel", L"取消"), 254, 128, 86);
  f.onOk = [&]() {
    double v;
    if (!ParseNum(f.Text(sp), v) || v < 0 || UnitToTw(v) > 2880) { ErrorBox(f.h, tr(L"Please enter a valid spacing.", L"请输入有效的间距。")); return false; }
    d.cols = (int)SendMessageW(n, CB_GETCURSEL, 0, 0) + 1;
    d.space = UnitToTw(v);
    return true;
  };
  return f.Run(owner, n);
}

}  // namespace qcsd
