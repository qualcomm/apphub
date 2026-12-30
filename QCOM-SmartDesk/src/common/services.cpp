// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// AutoSave + crash recovery, string settings and the Options dialog.
#include "services.h"
#include "frame.h"
#include "forms.h"
#include "theme.h"
#include <shlobj.h>
#include <algorithm>
#include <map>

namespace qcsd {

// ------------------------------------------------------------------ settings

std::wstring UserName() {
  std::wstring n = GetSettingStr(L"UserName");
  if (!n.empty()) return n;
  wchar_t buf[256];
  DWORD sz = 256;
  if (GetUserNameW(buf, &sz)) return buf;
  return L"QCOM-SmartDesk";
}

// ------------------------------------------------------------------ AutoSave

namespace {

std::wstring g_session;  // "<pid>-<tick>"
HANDLE g_lock = INVALID_HANDLE_VALUE;
HWND g_timerWnd = nullptr;
int g_counter = 0;
struct Saved { std::wstring file, manifest; };
std::map<HWND, Saved> g_saved;

std::wstring KnownDir(REFKNOWNFOLDERID id) {
  PWSTR p = nullptr;
  std::wstring r;
  if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &p)) && p) r = p;
  CoTaskMemFree(p);
  return r;
}

void EnsureDir(const std::wstring& d) { SHCreateDirectoryExW(nullptr, d.c_str(), nullptr); }

const wchar_t* KindExt(DocKind k) {
  switch (k) {
    case DocKind::Writer: return L"docx";
    case DocKind::Sheet: return L"xlsx";
    case DocKind::Slides: return L"pptx";
    case DocKind::Pdf: return L"pdf";
    default: return L"bin";
  }
}

std::wstring NowText() {
  SYSTEMTIME st;
  GetLocalTime(&st);
  return Fmt(L"%04d-%02d-%02d %02d:%02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}

std::wstring ReadManifestValue(const std::wstring& text, const wchar_t* key) {
  std::wstring k = std::wstring(key) + L"=";
  size_t p = 0;
  while (p < text.size()) {
    size_t e = text.find(L'\n', p);
    if (e == std::wstring::npos) e = text.size();
    std::wstring line = text.substr(p, e - p);
    if (!line.empty() && line.back() == L'\r') line.pop_back();
    if (line.rfind(k, 0) == 0) return line.substr(k.size());
    p = e + 1;
  }
  return L"";
}

bool SessionAlive(const std::wstring& session) {
  if (session == g_session) return true;
  std::wstring lock = RecoveryDir() + L"\\" + session + L".lock";
  if (GetFileAttributesW(lock.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
  // a crashed session's lock handle is gone: the file can be deleted (delete-on-close normally removed it already)
  if (DeleteFileW(lock.c_str())) return false;
  return GetLastError() == ERROR_SHARING_VIOLATION || GetLastError() == ERROR_ACCESS_DENIED;
}

LRESULT CALLBACK TimerProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_TIMER && w == 1) { AutoSaveNow(); return 0; }
  return DefWindowProcW(h, m, w, l);
}

void ArmTimer() {
  if (!g_timerWnd) return;
  KillTimer(g_timerWnd, 1);
  int min = AutoSaveMinutes();
  wchar_t env[32];
  if (GetEnvironmentVariableW(L"QCOM_SMARTDESK_AUTOSAVE_SECONDS", env, 32) && _wtoi(env) > 0) { SetTimer(g_timerWnd, 1, (UINT)_wtoi(env) * 1000u, nullptr); return; }  // tests
  if (min > 0) SetTimer(g_timerWnd, 1, (UINT)min * 60000u, nullptr);
}

void RemoveSaved(HWND h) {
  auto it = g_saved.find(h);
  if (it == g_saved.end()) return;
  DeleteFileW(it->second.file.c_str());
  DeleteFileW(it->second.manifest.c_str());
  g_saved.erase(it);
}

}  // namespace

std::wstring RecoveryDir() {
  wchar_t env[MAX_PATH * 2];
  if (GetEnvironmentVariableW(L"QCOM_SMARTDESK_RECOVERY_DIR", env, MAX_PATH * 2)) return env;  // tests
  std::wstring d = KnownDir(FOLDERID_LocalAppData);
  if (d.empty()) {
    wchar_t t[MAX_PATH];
    GetTempPathW(MAX_PATH, t);
    d = t;
  }
  d += L"\\QCOM-SmartDesk\\Recovery";
  return d;
}

int AutoSaveMinutes() {
  DWORD v = GetSettingInt(L"AutoSaveMinutes", 5);
  return v > 120 ? 120 : (int)v;
}

void SetAutoSaveMinutes(int minutes) {
  SetSettingInt(L"AutoSaveMinutes", (DWORD)std::max(0, std::min(120, minutes)));
  ArmTimer();
}

void StartAutoSave() {
  if (!g_session.empty()) return;
  g_session = Fmt(L"%u-%u", GetCurrentProcessId(), GetTickCount());
  std::wstring dir = RecoveryDir();
  EnsureDir(dir);
  g_lock = CreateFileW((dir + L"\\" + g_session + L".lock").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                       FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
  WNDCLASSW wc = {0};
  wc.lpfnWndProc = TimerProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"QCSDAutoSave";
  RegisterClassW(&wc);
  g_timerWnd = CreateWindowExW(0, L"QCSDAutoSave", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
  ArmTimer();
}

void StopAutoSave() {
  std::vector<HWND> keys;
  for (auto& kv : g_saved) keys.push_back(kv.first);
  for (HWND h : keys) RemoveSaved(h);
  if (g_timerWnd) { KillTimer(g_timerWnd, 1); DestroyWindow(g_timerWnd); g_timerWnd = nullptr; }
  if (g_lock != INVALID_HANDLE_VALUE) { CloseHandle(g_lock); g_lock = INVALID_HANDLE_VALUE; }
}

void AutoSaveForget(HWND doc) { RemoveSaved(doc); }

void AutoSaveNow() {
  if (g_session.empty()) return;
  static bool busy = false;
  if (busy) return;
  busy = true;
  std::wstring dir = RecoveryDir();
  EnsureDir(dir);
  for (HWND h : DocWindows()) {
    Frame* f = FrameOf(h);
    if (!f || !f->saveCopy) continue;
    if (!f->Dirty()) { RemoveSaved(h); continue; }  // saved since the last copy
    auto it = g_saved.find(h);
    Saved s;
    if (it != g_saved.end()) s = it->second;
    else {
      std::wstring base = dir + L"\\" + g_session + Fmt(L"_%d", ++g_counter);
      s.file = base + L"." + KindExt(f->kind());
      s.manifest = base + L".qcsdr";
    }
    std::wstring tmp = s.file + L".tmp";
    if (!f->saveCopy(tmp)) { DeleteFileW(tmp.c_str()); continue; }
    if (!MoveFileExW(tmp.c_str(), s.file.c_str(), MOVEFILE_REPLACE_EXISTING)) { DeleteFileW(tmp.c_str()); continue; }
    std::wstring orig = f->docPath ? f->docPath() : L"";
    std::wstring m = L"path=" + orig + L"\ntitle=" + f->TabTitle() + Fmt(L"\nkind=%d\n", (int)f->kind()) + L"time=" + NowText() + L"\n";
    std::string u = U8(m);
    WriteFileBytes(s.manifest, u);
    g_saved[h] = s;
  }
  busy = false;
}

std::vector<RecoveryItem> PendingRecovery() {
  std::vector<RecoveryItem> v;
  std::wstring dir = RecoveryDir();
  WIN32_FIND_DATAW fd;
  HANDLE fh = FindFirstFileW((dir + L"\\*.qcsdr").c_str(), &fd);
  if (fh == INVALID_HANDLE_VALUE) return v;
  std::map<std::wstring, bool> alive;
  do {
    std::wstring name = fd.cFileName;
    size_t us = name.find(L'_');
    if (us == std::wstring::npos) continue;
    std::wstring session = name.substr(0, us);
    if (!alive.count(session)) alive[session] = SessionAlive(session);
    if (alive[session]) continue;
    RecoveryItem it;
    it.manifest = dir + L"\\" + name;
    bytes b;
    if (!ReadFileBytes(it.manifest, b)) continue;
    std::wstring t = U16(std::string(b.begin(), b.end()));
    it.original = ReadManifestValue(t, L"path");
    it.title = ReadManifestValue(t, L"title");
    it.time = ReadManifestValue(t, L"time");
    it.kind = (DocKind)_wtoi(ReadManifestValue(t, L"kind").c_str());
    it.file = it.manifest.substr(0, it.manifest.rfind(L'.')) + L"." + KindExt(it.kind);
    if (GetFileAttributesW(it.file.c_str()) == INVALID_FILE_ATTRIBUTES) { DeleteFileW(it.manifest.c_str()); continue; }
    v.push_back(it);
  } while (FindNextFileW(fh, &fd));
  FindClose(fh);
  std::sort(v.begin(), v.end(), [](const RecoveryItem& a, const RecoveryItem& b) { return a.time > b.time; });
  return v;
}

HWND OpenRecovered(const RecoveryItem& it) {
  HWND h = nullptr;
  switch (it.kind) {
    case DocKind::Writer: h = OpenWriter(it.file); break;
    case DocKind::Sheet: h = OpenSheet(it.file); break;
    case DocKind::Slides: h = OpenSlides(it.file); break;
    case DocKind::Pdf: h = OpenPdf(it.file); break;
    default: break;
  }
  if (!h) return nullptr;
  RemoveRecent(it.file);
  Frame* f = FrameOf(h);
  if (f && f->adopt) f->adopt(it.original, true);
  if (f && f->saveCopy) AutoSaveNow();  // protected by this session before the orphan copy is removed
  DeleteFileW(it.file.c_str());
  DeleteFileW(it.manifest.c_str());
  return h;
}

void ShowRecoveryDialog(HWND owner) {
  std::vector<RecoveryItem> items = PendingRecovery();
  if (items.empty()) {
    InfoBox(owner, tr(L"There are no documents to recover.", L"没有需要恢复的文档。"));
    return;
  }
  enum { ID_LIST = 300, ID_OPEN, ID_OPENALL, ID_SAVEAS, ID_DELETE };
  Form f(owner, tr(L"Document Recovery", L"文档恢复"), 620, 360);
  f.Label(tr(L"QCOM-SmartDesk was not closed normally. These documents were saved automatically and can be recovered:",
             L"QCOM-SmartDesk 上次未正常关闭。以下文档已自动保存，可以恢复："), 16, 12, 590, 36);
  HWND lv = f.Add(WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL, 16, 52, 588, 236, ID_LIST);
  ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
  struct Col { const wchar_t* t; int w; } cols[] = {{tr(L"Document", L"文档"), 170}, {tr(L"Original location", L"原始位置"), 260}, {tr(L"Saved at", L"保存时间"), 140}};
  for (int i = 0; i < 3; i++) {
    LVCOLUMNW c = {LVCF_TEXT | LVCF_WIDTH};
    c.pszText = (LPWSTR)cols[i].t;
    c.cx = f.S(cols[i].w);
    ListView_InsertColumn(lv, i, &c);
  }
  auto fill = [&]() {
    ListView_DeleteAllItems(lv);
    for (int i = 0; i < (int)items.size(); i++) {
      LVITEMW li = {LVIF_TEXT};
      li.iItem = i;
      std::wstring t = items[i].title.empty() ? FileName(items[i].file) : items[i].title;
      li.pszText = &t[0];
      ListView_InsertItem(lv, &li);
      std::wstring o = items[i].original.empty() ? std::wstring(tr(L"(not saved before)", L"（从未保存）")) : items[i].original;
      ListView_SetItemText(lv, i, 1, &o[0]);
      std::wstring tm = items[i].time;
      ListView_SetItemText(lv, i, 2, &tm[0]);
    }
    if (!items.empty()) ListView_SetItemState(lv, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
  };
  fill();
  f.Button(tr(L"&Open", L"打开(&O)"), 16, 304, 100, 30, ID_OPEN, true);
  f.Button(tr(L"Open &All", L"全部打开(&A)"), 124, 304, 100, 30, ID_OPENALL);
  f.Button(tr(L"&Save As...", L"另存为(&S)..."), 232, 304, 100, 30, ID_SAVEAS);
  f.Button(tr(L"&Delete", L"删除(&D)"), 340, 304, 100, 30, ID_DELETE);
  f.Button(tr(L"Close", L"关闭"), 504, 304, 100, 30, IDCANCEL);
  std::vector<RecoveryItem> toOpen;
  auto selected = [&]() { return ListView_GetNextItem(lv, -1, LVNI_SELECTED); };
  f.onProc = [&](UINT m, WPARAM, LPARAM l, bool* handled) -> LRESULT {
    if (m == WM_NOTIFY && ((NMHDR*)l)->idFrom == ID_LIST && ((NMHDR*)l)->code == NM_DBLCLK) { *handled = true; PostMessageW(f.hwnd, WM_COMMAND, ID_OPEN, 0); }
    return 0;
  };
  f.onCommand = [&](int id, int) {
    int i = selected();
    switch (id) {
      case ID_OPEN: case IDOK:
        if (i >= 0) { toOpen.push_back(items[i]); items.erase(items.begin() + i); }
        if (items.empty()) f.End(IDOK); else fill();
        break;
      case ID_OPENALL: toOpen.insert(toOpen.end(), items.begin(), items.end()); items.clear(); f.End(IDOK); break;
      case ID_SAVEAS: {
        if (i < 0) break;
        const RecoveryItem& it = items[i];
        std::wstring ext = FileExt(it.file);
        std::wstring init = it.original.empty() ? (it.title.empty() ? L"Recovered" : it.title) : ReplaceExt(FileName(it.original), ext);
        std::wstring flt = Fmt(L"%s (*.%s)|*.%s|", tr(L"Document", L"文档"), ext.c_str(), ext.c_str());
        std::wstring p = SaveFileDlg(f.hwnd, flt.c_str(), ext.c_str(), init);
        if (p.empty()) break;
        if (!CopyFileW(it.file.c_str(), p.c_str(), FALSE)) { ErrorBox(f.hwnd, tr(L"Could not save the file.", L"无法保存文件。")); break; }
        DeleteFileW(it.file.c_str());
        DeleteFileW(it.manifest.c_str());
        items.erase(items.begin() + i);
        if (items.empty()) f.End(IDOK); else fill();
        break;
      }
      case ID_DELETE:
        if (i < 0) break;
        if (MessageBoxW(f.hwnd, tr(L"Delete the recovered copy of this document? This cannot be undone.", L"删除此文档的恢复副本吗？此操作无法撤销。"), L"QCOM-SmartDesk",
                        MB_YESNO | MB_ICONWARNING) != IDYES)
          break;
        DeleteFileW(items[i].file.c_str());
        DeleteFileW(items[i].manifest.c_str());
        items.erase(items.begin() + i);
        if (items.empty()) f.End(IDOK); else fill();
        break;
    }
  };
  f.Run(lv);
  for (auto& it : toOpen) OpenRecovered(it);
}

// ------------------------------------------------------------------ Options

int DefaultSaveFilterIndex(DocKind kind) {
  int v = (int)GetSettingInt(kind == DocKind::Writer ? L"DefaultSaveWriter" : kind == DocKind::Sheet ? L"DefaultSaveSheet" : L"DefaultSaveSlides", 0);
  return v + 1;
}

void ShowOptionsDialog(HWND owner) {
  enum { ID_LANG = 400, ID_THEME, ID_TABS, ID_AUTOSAVE, ID_MINUTES, ID_SPIN, ID_FMT_W, ID_FMT_S, ID_USER, ID_RIBBON, ID_RECDIR };
  Form f(owner, tr(L"QCOM-SmartDesk Options", L"QCOM-SmartDesk 选项"), 520, 476);
  int y = 14;
  f.Group(tr(L"General", L"常规"), 12, y, 496, 150);
  f.Label(tr(L"User name (comments, revisions, document author):", L"用户名（批注、修订、文档作者）："), 26, y + 26, 470);
  f.Edit(GetSettingStr(L"UserName", UserName()), 26, y + 48, 300, ID_USER);
  f.Label(tr(L"Language:", L"界面语言："), 26, y + 86, 110);
  f.Combo(140, y + 82, 186, ID_LANG, {tr(L"Follow Windows", L"跟随 Windows"), L"中文", L"English"}, GetLanguageSetting());
  f.Label(tr(L"Theme:", L"主题："), 26, y + 118, 110);
  f.Combo(140, y + 114, 186, ID_THEME, {tr(L"Follow Windows", L"跟随 Windows"), tr(L"Light", L"浅色"), tr(L"Dark", L"深色")}, (int)GetThemeMode());
  f.Check(tr(L"Open documents as tabs", L"以标签形式打开文档"), 344, y + 84, 160, ID_TABS, TabsEnabled());
  f.Check(tr(L"Collapse the ribbon", L"折叠功能区"), 344, y + 116, 160, ID_RIBBON, GetSettingInt(L"RibbonCollapsed", 0) != 0);
  y += 162;
  f.Group(tr(L"Save", L"保存"), 12, y, 496, 196);
  int min = AutoSaveMinutes();
  f.Check(tr(L"Save AutoRecover information every", L"自动保存恢复信息，间隔"), 26, y + 26, 270, ID_AUTOSAVE, min > 0);
  f.Edit(Fmt(L"%d", min > 0 ? min : 5), 300, y + 25, 50, ID_MINUTES, ES_NUMBER);
  HWND spin = f.Add(UPDOWN_CLASSW, L"", UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS, 0, 0, 0, 0, ID_SPIN);
  SendMessageW(spin, UDM_SETBUDDY, (WPARAM)f.ctl[ID_MINUTES], 0);
  SendMessageW(spin, UDM_SETRANGE32, 1, 120);
  f.Label(tr(L"minutes", L"分钟"), 360, y + 29, 80);
  f.Label(tr(L"AutoRecover file location:", L"自动恢复文件位置："), 26, y + 60, 300);
  f.Edit(RecoveryDir(), 26, y + 82, 468, ID_RECDIR, ES_AUTOHSCROLL | ES_READONLY);
  f.Label(tr(L"Default format for Writer documents:", L"文字文档默认保存格式："), 26, y + 122, 230);
  f.Combo(262, y + 118, 232, ID_FMT_W, {tr(L"Word Document (*.docx)", L"Word 文档 (*.docx)"), tr(L"Rich Text Format (*.rtf)", L"RTF 格式 (*.rtf)"),
                                        tr(L"Plain Text (*.txt)", L"纯文本 (*.txt)"), L"PDF (*.pdf)"}, DefaultSaveFilterIndex(DocKind::Writer) - 1);
  f.Label(tr(L"Default format for Sheet workbooks:", L"表格默认保存格式："), 26, y + 158, 230);
  f.Combo(262, y + 154, 232, ID_FMT_S, {tr(L"Excel Workbook (*.xlsx)", L"Excel 工作簿 (*.xlsx)"), tr(L"CSV (comma delimited) (*.csv)", L"CSV（逗号分隔）(*.csv)"),
                                        tr(L"Text (tab delimited) (*.txt)", L"文本（制表符分隔）(*.txt)"), L"PDF (*.pdf)"}, DefaultSaveFilterIndex(DocKind::Sheet) - 1);
  y += 208;
  f.Button(tr(L"OK", L"确定"), 300, y + 4, 100, 30, IDOK, true);
  f.Button(tr(L"Cancel", L"取消"), 408, y + 4, 100, 30, IDCANCEL);
  f.onCommand = [&](int id, int code) {
    if (id == ID_AUTOSAVE && code == BN_CLICKED) { f.Enable(ID_MINUTES, f.Checked(ID_AUTOSAVE)); f.Enable(ID_SPIN, f.Checked(ID_AUTOSAVE)); }
    if (id == IDOK) f.End(IDOK);
  };
  f.Enable(ID_MINUTES, min > 0);
  f.Enable(ID_SPIN, min > 0);
  if (f.Run(f.ctl[ID_USER]) != IDOK) return;
  std::wstring user = Trim(f.Text(ID_USER));
  SetSettingStr(L"UserName", user);
  int minutes = f.Checked(ID_AUTOSAVE) ? std::max(1, std::min(120, _wtoi(f.Text(ID_MINUTES).c_str()))) : 0;
  SetAutoSaveMinutes(minutes);
  SetSettingInt(L"DefaultSaveWriter", (DWORD)std::max(0, f.Sel(ID_FMT_W)));
  SetSettingInt(L"DefaultSaveSheet", (DWORD)std::max(0, f.Sel(ID_FMT_S)));
  bool tabs = f.Checked(ID_TABS);
  bool ribbon = f.Checked(ID_RIBBON);
  int theme = std::max(0, f.Sel(ID_THEME)), lang = std::max(0, f.Sel(ID_LANG));
  if (ribbon != (GetSettingInt(L"RibbonCollapsed", 0) != 0)) {
    SetSettingInt(L"RibbonCollapsed", ribbon ? 1 : 0);
    for (HWND h : DocWindows())
      if (Frame* fr = FrameOf(h)) fr->rb.SetCollapsed(ribbon);
  }
  if (tabs != TabsEnabled()) SetTabsEnabled(tabs, owner);
  if (theme != (int)GetThemeMode()) SetThemeMode((ThemeMode)theme);
  if (lang != GetLanguageSetting()) ChangeLanguage(owner, lang);  // asks to restart
}

}  // namespace qcsd
