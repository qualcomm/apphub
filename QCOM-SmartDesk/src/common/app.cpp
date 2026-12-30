// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
#include "app.h"
#include "frame.h"
#include "zip.h"
#include "cfb.h"

namespace qcsd {

DocKind DetectKind(const std::wstring& path) {
  std::wstring ext = FileExt(path);
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
  uint8_t head[8] = {0};
  DWORD rd = 0;
  if (h != INVALID_HANDLE_VALUE) { ReadFile(h, head, 8, &rd, nullptr); CloseHandle(h); }
  if (rd >= 4 && memcmp(head, "%PDF", 4) == 0) return DocKind::Pdf;
  if (rd >= 5 && memcmp(head, "{\\rtf", 5) == 0) return DocKind::Writer;
  if (rd >= 2 && head[0] == 'P' && head[1] == 'K') {
    bytes data;
    if (ReadFileBytes(path, data)) {
      ZipReader z;
      if (z.Open(data)) {
        std::string ct = z.ReadText("[Content_Types].xml");
        if (ct.find("wordprocessingml") != std::string::npos || z.Has("word/document.xml")) return DocKind::Writer;
        if (ct.find("spreadsheetml") != std::string::npos || z.Has("xl/workbook.xml")) return DocKind::Sheet;
        if (ct.find("presentationml") != std::string::npos || z.Has("ppt/presentation.xml")) return DocKind::Slides;
      }
    }
  }
  if (rd >= 8 && head[0] == 0xD0 && head[1] == 0xCF && head[2] == 0x11 && head[3] == 0xE0) {  // OLE2: legacy binary documents
    bytes data;
    CfbReader cfb;
    if (ReadFileBytes(path, data) && cfb.Open(data)) {
      if (cfb.Has(L"WordDocument")) return DocKind::Writer;
      if (cfb.Has(L"Workbook") || cfb.Has(L"Book")) return DocKind::Sheet;
      if (cfb.Has(L"PowerPoint Document")) return DocKind::Slides;
    }
  }
  if (ext == L"docx" || ext == L"docm" || ext == L"dotx" || ext == L"doc" || ext == L"wps" || ext == L"wpt" || ext == L"rtf" ||
      ext == L"txt" || ext == L"md" || ext == L"log" || ext == L"ini")
    return DocKind::Writer;
  if (ext == L"xlsx" || ext == L"xlsm" || ext == L"xltx" || ext == L"xls" || ext == L"et" || ext == L"ett" || ext == L"csv" || ext == L"tsv")
    return DocKind::Sheet;
  if (ext == L"pptx" || ext == L"pptm" || ext == L"potx" || ext == L"ppsx" || ext == L"ppt" || ext == L"dps" || ext == L"dpt")
    return DocKind::Slides;
  if (ext == L"pdf") return DocKind::Pdf;
  return DocKind::Unknown;
}

bool OpenAny(const std::wstring& path, HWND owner) {
  switch (DetectKind(path)) {
    case DocKind::Writer: return OpenWriter(path) != nullptr;
    case DocKind::Sheet: return OpenSheet(path) != nullptr;
    case DocKind::Slides: return OpenSlides(path) != nullptr;
    case DocKind::Pdf: return OpenPdf(path) != nullptr;
    default:
      ErrorBox(owner, Fmt(tr(L"QCOM-SmartDesk cannot open this type of file:\n%s", L"QCOM-SmartDesk 无法打开此类型的文件：\n%s"), path.c_str()));
      return false;
  }
}

const wchar_t* AllFilesFilter() {
  return tr(L"All supported files|*.docx;*.docm;*.dotx;*.doc;*.wps;*.rtf;*.txt;*.md;*.xlsx;*.xlsm;*.xltx;*.xls;*.et;*.csv;*.tsv;*.pptx;*.pptm;*.potx;*.ppsx;*.ppt;*.dps;*.pdf|"
            L"Documents (*.docx;*.doc;*.wps;*.rtf;*.txt)|*.docx;*.docm;*.dotx;*.doc;*.wps;*.rtf;*.txt;*.md|Spreadsheets (*.xlsx;*.xls;*.et;*.csv)|*.xlsx;*.xlsm;*.xltx;*.xls;*.et;*.csv;*.tsv|"
            L"Presentations (*.pptx;*.ppt;*.dps)|*.pptx;*.pptm;*.potx;*.ppsx;*.ppt;*.dps|PDF (*.pdf)|*.pdf|All files (*.*)|*.*|",
            L"所有支持的文件|*.docx;*.docm;*.dotx;*.doc;*.wps;*.rtf;*.txt;*.md;*.xlsx;*.xlsm;*.xltx;*.xls;*.et;*.csv;*.tsv;*.pptx;*.pptm;*.potx;*.ppsx;*.ppt;*.dps;*.pdf|"
            L"文字文档 (*.docx;*.doc;*.wps;*.rtf;*.txt)|*.docx;*.docm;*.dotx;*.doc;*.wps;*.rtf;*.txt;*.md|表格 (*.xlsx;*.xls;*.et;*.csv)|*.xlsx;*.xlsm;*.xltx;*.xls;*.et;*.csv;*.tsv|"
            L"演示文稿 (*.pptx;*.ppt;*.dps)|*.pptx;*.pptm;*.potx;*.ppsx;*.ppt;*.dps|PDF (*.pdf)|*.pdf|所有文件 (*.*)|*.*|");
}

void OpenDialogAndRoute(HWND owner) {
  std::wstring p = OpenFileDlg(owner, AllFilesFilter());
  if (!p.empty()) OpenAny(p, owner);
}

static const char* ArchName() {
#if defined(_M_ARM64EC)
  return "ARM64EC";
#elif defined(_M_ARM64)
  return "ARM64";
#elif defined(_M_X64)
  return "x64";
#else
  return "x86";
#endif
}

static const wchar_t* kLicense =
    L"BSD 3-Clause License\n\nCopyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.\n\n"
    L"Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:\n\n"
    L"1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.\n\n"
    L"2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation and/or other materials provided with the distribution.\n\n"
    L"3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products derived from this software without specific prior written permission.\n\n"
    L"THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS \"AS IS\" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. "
    L"IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) "
    L"HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.\n\n"
    L"SPDX-License-Identifier: BSD-3-Clause";

void ShowAbout(HWND owner) {
  std::wstring s = Fmt(L"QCOM-SmartDesk %s (%S)\n\n", QCOM_SMARTDESK_VERSION_W, ArchName());
  s += tr(L"Writer, Sheet, Slides and PDF Viewer for Windows.\nOpens and saves DOCX, XLSX and PPTX files and exports PDF.\n\n",
          L"适用于 Windows 的文字、表格、演示和 PDF 阅读器。\n可打开并保存 DOCX、XLSX、PPTX 文件，并可导出 PDF。\n\n");
  s += L"Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.\n";
  s += tr(L"Licensed under the BSD 3-Clause License. File > License shows the full text.",
          L"依据 BSD 3-Clause 许可证授权。完整条款见“文件 > 许可证”。");
  MessageBoxW(owner, s.c_str(), tr(L"About QCOM-SmartDesk", L"关于 QCOM-SmartDesk"), MB_ICONINFORMATION);
}

static void ShowLicense(HWND owner) { MessageBoxW(owner, kLicense, tr(L"License", L"许可证"), MB_OK); }

// ---- message loop ----
static HWND g_modeless = nullptr;
void SetWindowAccel(HWND top, HACCEL acc) { SetPropW(top, L"QCSDAccel", acc); }
void SetModeless(HWND dlg) { g_modeless = dlg; }
int RunLoop() {
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    if (IsRestartMessage(msg)) { RestartApp(GetActiveWindow()); continue; }
    if (g_modeless && IsWindow(g_modeless) && IsDialogMessageW(g_modeless, &msg)) continue;
    HWND top = GetAncestor(msg.hwnd, GA_ROOT);
    HACCEL a = top ? (HACCEL)GetPropW(top, L"QCSDAccel") : nullptr;
    if (a && TranslateAcceleratorW(top, a, &msg)) continue;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return (int)msg.wParam;
}

void AppendMenuStr(HMENU m, int id, const std::wstring& text, UINT flags) { AppendMenuW(m, flags, id, text.c_str()); }

HMENU BuildFileMenu(bool canSave) {
  HMENU m = CreatePopupMenu();
  HMENU nw = CreatePopupMenu();
  AppendMenuStr(nw, CMD_NEW_DOC, tr(L"&Document", L"文字文档(&D)"));
  AppendMenuStr(nw, CMD_NEW_SHEET, tr(L"&Spreadsheet", L"表格(&S)"));
  AppendMenuStr(nw, CMD_NEW_SLIDES, tr(L"&Presentation", L"演示文稿(&P)"));
  AppendMenuW(nw, MF_SEPARATOR, 0, nullptr);
  AppendMenuStr(nw, CMD_NEW_TEMPLATE, tr(L"From &Template...", L"从模板新建(&T)..."));
  AppendMenuW(m, MF_POPUP, (UINT_PTR)nw, tr(L"&New", L"新建(&N)"));
  AppendMenuStr(m, CMD_OPEN, tr(L"&Open...\tCtrl+O", L"打开(&O)...\tCtrl+O"));
  AppendMenuStr(m, CMD_HOME, tr(L"&Home (Start Page)", L"首页(&H)"));
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  if (canSave) {
    AppendMenuStr(m, CMD_SAVE, tr(L"&Save\tCtrl+S", L"保存(&S)\tCtrl+S"));
    AppendMenuStr(m, CMD_SAVEAS, tr(L"Save &As...\tCtrl+Shift+S", L"另存为(&A)...\tCtrl+Shift+S"));
    AppendMenuStr(m, CMD_EXPORT_PDF, tr(L"&Export as PDF...", L"导出为 PDF(&E)..."));
    AppendMenuStr(m, CMD_PROPS, tr(L"P&roperties...", L"属性(&R)..."));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuStr(m, CMD_PREVIEW, tr(L"Print Pre&view", L"打印预览(&V)"));
  }
  AppendMenuStr(m, CMD_PRINT, tr(L"&Print...\tCtrl+P", L"打印(&P)...\tCtrl+P"));
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuStr(m, CMD_CLOSE, tr(L"&Close\tCtrl+W", L"关闭(&C)\tCtrl+W"));
  return m;
}

HMENU BuildHelpMenu() {
  HMENU m = CreatePopupMenu();
  AppendMenuStr(m, CMD_LICENSE, tr(L"&License", L"许可证(&L)"));
  AppendMenuStr(m, CMD_ABOUT, tr(L"&About QCOM-SmartDesk", L"关于 QCOM-SmartDesk(&A)"));
  return m;
}

HACCEL CommonAccel(const std::vector<ACCEL>& extra) {
  std::vector<ACCEL> a = extra;
  std::vector<ACCEL> base = {
      {FCONTROL | FVIRTKEY, 'N', CMD_NEW_DOC}, {FCONTROL | FVIRTKEY, 'O', CMD_OPEN}, {FCONTROL | FVIRTKEY, 'S', CMD_SAVE},
      {FCONTROL | FSHIFT | FVIRTKEY, 'S', CMD_SAVEAS}, {FCONTROL | FVIRTKEY, 'P', CMD_PRINT}, {FCONTROL | FVIRTKEY, 'W', CMD_CLOSE},
      {FVIRTKEY, VK_F12, CMD_SAVEAS}, {FCONTROL | FVIRTKEY, VK_F4, CMD_CLOSE}, {FCONTROL | FVIRTKEY, VK_F1, CMD_RIBBON_TOGGLE},
      {FALT | FVIRTKEY, 'F', CMD_FILE_MENU}, {FCONTROL | FVIRTKEY, VK_TAB, CMD_NEXT_DOC}, {FCONTROL | FSHIFT | FVIRTKEY, VK_TAB, CMD_PREV_DOC}};
  a.insert(a.end(), base.begin(), base.end());
  return CreateAcceleratorTableW(a.data(), (int)a.size());
}

int AskSave(HWND owner, const std::wstring& name) {
  std::wstring m = Fmt(tr(L"Do you want to save changes to \"%s\"?", L"是否保存对“%s”的更改？"), name.c_str());
  return MessageBoxW(owner, m.c_str(), L"QCOM-SmartDesk", MB_YESNOCANCEL | MB_ICONWARNING);
}

void SetAppIcon(HWND h, int kind) {
  HINSTANCE hi = GetModuleHandleW(nullptr);
  HICON big = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(101 + kind), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
  HICON sm = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(101 + kind), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
  if (big) SendMessageW(h, WM_SETICON, ICON_BIG, (LPARAM)big);
  if (sm) SendMessageW(h, WM_SETICON, ICON_SMALL, (LPARAM)sm);
}

// Called by module windows for CMD_LICENSE via their default handler.
void HandleCommonHelp(HWND h, int id) {
  if (id == CMD_LICENSE) ShowLicense(h);
  else if (id == CMD_ABOUT) ShowAbout(h);
}

}  // namespace qcsd
