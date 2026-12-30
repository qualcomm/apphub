// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// GDI+ helpers, printing and PDF export shared by all modules.
#pragma once
#include "util.h"
#include <objidl.h>
#include <gdiplus.h>
#include <memory>

namespace qcsd {

void GdiplusStartupOnce();
std::unique_ptr<Gdiplus::Bitmap> LoadImageBytes(const bytes& data);
bool EncodeImage(Gdiplus::Image* img, const wchar_t* mime, bytes& out, long quality = 90);  // "image/png", "image/jpeg"
std::string SniffImageExt(const bytes& data);  // "png", "jpeg", "gif", "bmp" or ""
bool PngSize(const bytes& data, int& w, int& h);

// A document that can be paginated. Sizes in twips (1/1440 inch).
struct PageSource {
  virtual ~PageSource() {}
  virtual void BeginJob(HDC) {}  // called with the target DC before PageCount()
  virtual void EndJob() {}
  virtual int PageCount() = 0;
  virtual SIZE PageSizeTw() = 0;
  // Draw page 'page' into hdc. rc is the full page rectangle in device pixels.
  virtual void RenderPage(HDC hdc, int page, const RECT& rc) = 0;
};

bool PrintDocument(HWND owner, PageSource& src, const std::wstring& title);
// Writes a PDF. Uses the "Microsoft Print to PDF" driver (vector, selectable text);
// falls back to a built-in raster PDF writer when that printer is unavailable.
bool ExportPdf(PageSource& src, const std::wstring& path, const std::wstring& title, std::wstring* err = nullptr);
bool WriteRasterPdf(PageSource& src, const std::wstring& path, int dpi = 150);

}  // namespace qcsd
