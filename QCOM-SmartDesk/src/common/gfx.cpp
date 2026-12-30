// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
#include "gfx.h"
#include "services.h"
#include <commdlg.h>
#include <winspool.h>
#include <algorithm>
#include <cmath>

#pragma comment(lib, "gdiplus.lib")

namespace qcsd {

void GdiplusStartupOnce() {
  static ULONG_PTR token = 0;
  if (!token) {
    Gdiplus::GdiplusStartupInput in;
    Gdiplus::GdiplusStartup(&token, &in, nullptr);
  }
}

std::unique_ptr<Gdiplus::Bitmap> LoadImageBytes(const bytes& data) {
  GdiplusStartupOnce();
  if (data.empty()) return nullptr;
  HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, data.size());
  if (!g) return nullptr;
  memcpy(GlobalLock(g), data.data(), data.size());
  GlobalUnlock(g);
  IStream* st = nullptr;
  if (CreateStreamOnHGlobal(g, TRUE, &st) != S_OK) { GlobalFree(g); return nullptr; }
  Gdiplus::Bitmap* tmp = Gdiplus::Bitmap::FromStream(st);
  std::unique_ptr<Gdiplus::Bitmap> res;
  if (tmp && tmp->GetLastStatus() == Gdiplus::Ok) {
    // Copy so the stream can be released.
    res.reset(new Gdiplus::Bitmap(tmp->GetWidth(), tmp->GetHeight(), PixelFormat32bppARGB));
    Gdiplus::Graphics gr(res.get());
    gr.DrawImage(tmp, 0, 0, tmp->GetWidth(), tmp->GetHeight());
  }
  delete tmp;
  st->Release();
  return res;
}

static bool EncoderClsid(const wchar_t* mime, CLSID* clsid) {
  UINT num = 0, size = 0;
  Gdiplus::GetImageEncodersSize(&num, &size);
  if (!size) return false;
  std::vector<uint8_t> buf(size);
  auto* info = (Gdiplus::ImageCodecInfo*)buf.data();
  Gdiplus::GetImageEncoders(num, size, info);
  for (UINT i = 0; i < num; i++)
    if (wcscmp(info[i].MimeType, mime) == 0) { *clsid = info[i].Clsid; return true; }
  return false;
}

bool EncodeImage(Gdiplus::Image* img, const wchar_t* mime, bytes& out, long quality) {
  GdiplusStartupOnce();
  CLSID clsid;
  if (!img || !EncoderClsid(mime, &clsid)) return false;
  IStream* st = nullptr;
  if (CreateStreamOnHGlobal(nullptr, TRUE, &st) != S_OK) return false;
  Gdiplus::EncoderParameters ep;
  ep.Count = 1;
  ep.Parameter[0].Guid = Gdiplus::EncoderQuality;
  ep.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
  ep.Parameter[0].NumberOfValues = 1;
  ep.Parameter[0].Value = &quality;
  bool ok = img->Save(st, &clsid, wcscmp(mime, L"image/jpeg") == 0 ? &ep : nullptr) == Gdiplus::Ok;
  if (ok) {
    HGLOBAL g = nullptr;
    GetHGlobalFromStream(st, &g);
    STATSTG ss;
    st->Stat(&ss, STATFLAG_NONAME);
    out.resize((size_t)ss.cbSize.QuadPart);
    memcpy(out.data(), GlobalLock(g), out.size());
    GlobalUnlock(g);
  }
  st->Release();
  return ok;
}

std::string SniffImageExt(const bytes& d) {
  if (d.size() > 8 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G') return "png";
  if (d.size() > 3 && d[0] == 0xFF && d[1] == 0xD8) return "jpeg";
  if (d.size() > 6 && d[0] == 'G' && d[1] == 'I' && d[2] == 'F') return "gif";
  if (d.size() > 2 && d[0] == 'B' && d[1] == 'M') return "bmp";
  return "";
}
bool PngSize(const bytes& d, int& w, int& h) {
  if (d.size() < 24 || SniffImageExt(d) != "png") return false;
  w = (d[16] << 24) | (d[17] << 16) | (d[18] << 8) | d[19];
  h = (d[20] << 24) | (d[21] << 16) | (d[22] << 8) | d[23];
  return true;
}

// Fits a page of size tw (twips) into a printable device page; returns rect in DC coordinates.
static RECT FitPage(HDC dc, SIZE tw) {
  int pw = GetDeviceCaps(dc, PHYSICALWIDTH), ph = GetDeviceCaps(dc, PHYSICALHEIGHT);
  int ox = GetDeviceCaps(dc, PHYSICALOFFSETX), oy = GetDeviceCaps(dc, PHYSICALOFFSETY);
  int dx = GetDeviceCaps(dc, LOGPIXELSX), dy = GetDeviceCaps(dc, LOGPIXELSY);
  if (pw <= 0) { pw = GetDeviceCaps(dc, HORZRES); ph = GetDeviceCaps(dc, VERTRES); ox = oy = 0; }
  double w = tw.cx * (double)dx / 1440.0, h = tw.cy * (double)dy / 1440.0;
  double s = std::min(1.0, std::min(pw / w, ph / h));
  if (w * s > pw * 1.01 || h * s > ph * 1.01 || s < 0.999) s = std::min(pw / w, ph / h);
  int rw = (int)(w * s), rh = (int)(h * s);
  RECT r;
  r.left = (pw - rw) / 2 - ox;
  r.top = (ph - rh) / 2 - oy;
  // Portrait text documents keep the top-left anchored when they fit exactly.
  r.right = r.left + rw;
  r.bottom = r.top + rh;
  return r;
}

static void ApplyOrientation(HDC dc, HGLOBAL hdm, SIZE tw) {
  if (!hdm) return;
  DEVMODEW* dm = (DEVMODEW*)GlobalLock(hdm);
  if (!dm) return;
  bool wantLand = tw.cx > tw.cy;
  dm->dmFields |= DM_ORIENTATION;
  dm->dmOrientation = wantLand ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
  ResetDCW(dc, dm);
  GlobalUnlock(hdm);
}

static bool RunJob(HDC dc, PageSource& src, const std::wstring& title, const wchar_t* output, int from, int to) {
  DOCINFOW di = {sizeof(di)};
  di.lpszDocName = title.c_str();
  di.lpszOutput = output;
  if (StartDocW(dc, &di) <= 0) return false;
  src.BeginJob(dc);
  if (to < 0 || to >= src.PageCount()) to = src.PageCount() - 1;
  bool ok = true;
  for (int p = from; p <= to && ok; p++) {
    if (StartPage(dc) <= 0) { ok = false; break; }
    RECT rc = FitPage(dc, src.PageSizeTw());
    SaveDC(dc);
    src.RenderPage(dc, p, rc);
    RestoreDC(dc, -1);
    if (EndPage(dc) <= 0) ok = false;
  }
  src.EndJob();
  if (ok) EndDoc(dc); else AbortDoc(dc);
  return ok;
}

bool PrintDocument(HWND owner, PageSource& src, const std::wstring& title) {
  // QCOM-SmartDesk print dialog with preview (printui.cpp); QCOM_SMARTDESK_CLASSIC_PRINT=1 selects the system dialog below.
  if (!GetEnvironmentVariableW(L"QCOM_SMARTDESK_CLASSIC_PRINT", nullptr, 0)) return PrintDialogEx(owner, src, title);
  int n = src.PageCount();
  PRINTDLGW pd = {sizeof(pd)};
  pd.hwndOwner = owner;
  pd.Flags = PD_RETURNDC | PD_NOSELECTION | PD_USEDEVMODECOPIESANDCOLLATE;
  pd.nMinPage = 1;
  pd.nMaxPage = (WORD)std::max(1, n);
  pd.nFromPage = 1;
  pd.nToPage = (WORD)std::max(1, n);
  pd.nCopies = 1;
  if (!PrintDlgW(&pd)) return false;
  ApplyOrientation(pd.hDC, pd.hDevMode, src.PageSizeTw());
  int from = 0, to = -1;
  if (pd.Flags & PD_PAGENUMS) { from = pd.nFromPage - 1; to = pd.nToPage - 1; }
  bool ok = RunJob(pd.hDC, src, title, nullptr, from, to);
  DeleteDC(pd.hDC);
  if (pd.hDevMode) GlobalFree(pd.hDevMode);
  if (pd.hDevNames) GlobalFree(pd.hDevNames);
  if (!ok) ErrorBox(owner, tr(L"Printing failed.", L"打印失败。"));
  return ok;
}

bool ExportPdf(PageSource& src, const std::wstring& path, const std::wstring& title, std::wstring* err) {
  wchar_t full[MAX_PATH * 2];
  GetFullPathNameW(path.c_str(), MAX_PATH * 2, full, nullptr);
  DeleteFileW(full);
  const wchar_t* printer = L"Microsoft Print to PDF";
  HANDLE hp = nullptr;
  bool done = false;
  if (OpenPrinterW((LPWSTR)printer, &hp, nullptr)) {
    LONG sz = DocumentPropertiesW(nullptr, hp, (LPWSTR)printer, nullptr, nullptr, 0);
    std::vector<uint8_t> dmb(sz > 0 ? sz : sizeof(DEVMODEW));
    DEVMODEW* dm = (DEVMODEW*)dmb.data();
    if (sz > 0 && DocumentPropertiesW(nullptr, hp, (LPWSTR)printer, dm, nullptr, DM_OUT_BUFFER) == IDOK) {
      SIZE tw = src.PageSizeTw();
      bool land = tw.cx > tw.cy;
      double wmm = (land ? tw.cy : tw.cx) / 1440.0 * 25.4;
      dm->dmFields |= DM_ORIENTATION | DM_PAPERSIZE;
      dm->dmOrientation = land ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
      dm->dmPaperSize = (fabs(wmm - 215.9) < 3) ? DMPAPER_LETTER : DMPAPER_A4;
      if (land && tw.cx * 1.0 / tw.cy > 1.5) dm->dmPaperSize = DMPAPER_A4;
      DocumentPropertiesW(nullptr, hp, (LPWSTR)printer, dm, dm, DM_IN_BUFFER | DM_OUT_BUFFER);
      HDC dc = CreateDCW(L"WINSPOOL", printer, nullptr, dm);
      if (dc) {
        done = RunJob(dc, src, title, full, 0, -1);
        DeleteDC(dc);
      }
    }
    ClosePrinter(hp);
  }
  if (done) {
    // The spooler writes the file asynchronously; wait until it is complete.
    LONGLONG last = -1;
    int stable = 0;
    for (int i = 0; i < 600; i++) {
      WIN32_FILE_ATTRIBUTE_DATA fa;
      if (GetFileAttributesExW(full, GetFileExInfoStandard, &fa)) {
        LONGLONG s = ((LONGLONG)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
        HANDLE h = CreateFileW(full, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        bool unlocked = h != INVALID_HANDLE_VALUE;
        if (unlocked) CloseHandle(h);
        if (s > 0 && s == last && unlocked) { if (++stable >= 3) return true; }
        else stable = 0;
        last = s;
      }
      Sleep(50);
    }
  }
  if (WriteRasterPdf(src, full)) return true;
  if (err) *err = tr(L"Could not write the PDF file.", L"无法写入 PDF 文件。");
  return false;
}

// ---- built-in raster PDF writer (JPEG pages) ----
bool WriteRasterPdf(PageSource& src, const std::wstring& path, int dpi) {
  GdiplusStartupOnce();
  SIZE tw = src.PageSizeTw();
  HDC screen = GetDC(nullptr);
  src.BeginJob(screen);
  int n = src.PageCount();
  int sdpi = GetDeviceCaps(screen, LOGPIXELSX);
  (void)dpi;
  int pw = MulDiv(tw.cx, sdpi, 1440) * 2, ph = MulDiv(tw.cy, sdpi, 1440) * 2;
  std::string pdf = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
  std::vector<size_t> offs;
  auto obj = [&](const std::string& body) { offs.push_back(pdf.size()); pdf += FmtA("%d 0 obj\n", (int)offs.size()) + body + "\nendobj\n"; };
  std::vector<bytes> jpgs;
  for (int p = 0; p < n; p++) {
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = pw;
    bi.bmiHeader.biHeight = -ph;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HDC mdc = CreateCompatibleDC(screen);
    HGDIOBJ old = SelectObject(mdc, bmp);
    RECT rc = {0, 0, pw, ph};
    FillRect(mdc, &rc, (HBRUSH)GetStockObject(WHITE_BRUSH));
    SetGraphicsMode(mdc, GM_ADVANCED);
    XFORM xf = {2, 0, 0, 2, 0, 0};
    SetWorldTransform(mdc, &xf);
    RECT half = {0, 0, pw / 2, ph / 2};
    src.RenderPage(mdc, p, half);
    ModifyWorldTransform(mdc, nullptr, MWT_IDENTITY);
    SelectObject(mdc, old);
    DeleteDC(mdc);
    Gdiplus::Bitmap gb(bmp, nullptr);
    bytes j;
    EncodeImage(&gb, L"image/jpeg", j, 88);
    DeleteObject(bmp);
    jpgs.push_back(std::move(j));
  }
  src.EndJob();
  ReleaseDC(nullptr, screen);
  double wpt = tw.cx / 20.0, hpt = tw.cy / 20.0;
  obj("<< /Type /Catalog /Pages 2 0 R >>");
  std::string kids;
  for (int p = 0; p < n; p++) kids += FmtA("%d 0 R ", 3 + p * 3);
  obj(FmtA("<< /Type /Pages /Count %d /Kids [%s] >>", n, kids.c_str()));
  for (int p = 0; p < n; p++) {
    obj(FmtA("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %.2f %.2f] /Resources << /XObject << /Im0 %d 0 R >> >> /Contents %d 0 R >>", wpt, hpt, 5 + p * 3, 4 + p * 3));
    std::string cs = FmtA("q %.2f 0 0 %.2f 0 0 cm /Im0 Do Q", wpt, hpt);
    obj(FmtA("<< /Length %d >>\nstream\n", (int)cs.size()) + cs + "\nendstream");
    std::string im = FmtA("<< /Type /XObject /Subtype /Image /Width %d /Height %d /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode /Length %d >>\nstream\n", pw, ph, (int)jpgs[p].size());
    im.append((const char*)jpgs[p].data(), jpgs[p].size());
    im += "\nendstream";
    obj(im);
  }
  size_t xref = pdf.size();
  pdf += FmtA("xref\n0 %d\n0000000000 65535 f \n", (int)offs.size() + 1);
  for (size_t o : offs) pdf += FmtA("%010d 00000 n \n", (int)o);
  pdf += FmtA("trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n", (int)offs.size() + 1, (int)xref);
  return WriteFileBytes(path, pdf);
}

}  // namespace qcsd
