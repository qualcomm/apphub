// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// "New from template": built-in templates generated in code (Writer: resume, letter, report,
// meeting minutes; Sheet: budget, invoice, weekly schedule; Slides: four themed decks) and user
// templates (.dotx / .xltx / .potx and documents in %APPDATA%\QCOM-SmartDesk\Templates), all opened as
// new untitled documents.
#include "services.h"
#include "frame.h"
#include "forms.h"
#include "gfx.h"
#include "theme.h"
#include "../writer/docmodel.h"
#include "../sheet/sheet.h"
#include "../slides/slides.h"
#include <shlobj.h>
#include <shellapi.h>
#include <algorithm>

namespace qcsd {

bytes WriteXlsx(Workbook& wb);  // sheet/xlsx.cpp

namespace {

// ------------------------------------------------------------------ Writer templates

Run R(const std::wstring& t, bool b = false, int halfPt = 0, int color = -1, bool i = false) {
  Run r;
  r.text = t;
  r.p.b = b;
  r.p.i = i;
  r.p.halfPt = halfPt;
  r.p.color = color;
  return r;
}
Block P(std::vector<Run> runs, int align = 0, int heading = 0, int after = 120, int list = 0) {
  Block b;
  b.para.runs = std::move(runs);
  b.para.align = align;
  b.para.heading = heading;
  b.para.after = after;
  b.para.list = list;
  if (list) b.para.numId = list;
  return b;
}
Block H(const std::wstring& t, int level, int color = -1) { return P({R(t, true, 0, color)}, 0, level, 80); }

Doc WriterTemplate(int idx) {
  Doc d;
  d.defFont = IsChinese() ? L"Microsoft YaHei" : L"Calibri";
  const int accent = (int)RGB(0x1F, 0x4E, 0x79);
  auto& b = d.blocks;
  if (idx == 0) {  // resume
    b.push_back(P({R(tr(L"Your Name", L"姓名"), true, 56, accent)}, 0, 10, 60));
    b.push_back(P({R(tr(L"City, Country  \u00B7  +1 555 0100  \u00B7  name@example.com  \u00B7  linkedin.com/in/yourname",
                        L"城市  \u00B7  138 0000 0000  \u00B7  name@example.com  \u00B7  个人主页"), false, 20, (int)RGB(0x59, 0x59, 0x59))}, 0, 0, 240));
    b.push_back(H(tr(L"Profile", L"个人简介"), 1, accent));
    b.push_back(P({R(tr(L"Results-driven professional with five years of experience in product development. Replace this text with a short summary of your strengths and goals.",
                        L"拥有五年产品开发经验，注重结果。请用简短的文字介绍你的优势和职业目标。"))}));
    b.push_back(H(tr(L"Experience", L"工作经历"), 1, accent));
    b.push_back(P({R(tr(L"Senior Engineer", L"高级工程师"), true), R(tr(L"  \u2014  Company Name, 2021 \u2013 Present", L"  \u2014  公司名称，2021 年至今"), false, 0, -1, true)}, 0, 0, 60));
    b.push_back(P({R(tr(L"Led a team of six engineers to deliver the flagship product on schedule.", L"带领 6 人团队按期交付核心产品。"))}, 0, 0, 40, 1));
    b.push_back(P({R(tr(L"Reduced build times by 40% by redesigning the release pipeline.", L"重构发布流程，构建时间缩短 40%。"))}, 0, 0, 160, 1));
    b.push_back(P({R(tr(L"Engineer", L"工程师"), true), R(tr(L"  \u2014  Previous Company, 2018 \u2013 2021", L"  \u2014  上一家公司，2018 \u2013 2021"), false, 0, -1, true)}, 0, 0, 60));
    b.push_back(P({R(tr(L"Describe your responsibilities and achievements here.", L"在此描述你的职责和成绩。"))}, 0, 0, 160, 1));
    b.push_back(H(tr(L"Education", L"教育背景"), 1, accent));
    b.push_back(P({R(tr(L"B.Sc. Computer Science", L"计算机科学 学士"), true), R(tr(L"  \u2014  University Name, 2014 \u2013 2018", L"  \u2014  大学名称，2014 \u2013 2018"))}));
    b.push_back(H(tr(L"Skills", L"技能"), 1, accent));
    b.push_back(P({R(tr(L"Project management \u00B7 C++ \u00B7 Python \u00B7 Data analysis \u00B7 English (fluent)", L"项目管理 \u00B7 C++ \u00B7 Python \u00B7 数据分析 \u00B7 英语（熟练）"))}, 0, 0, 120, 1));
  } else if (idx == 1) {  // letter
    b.push_back(P({R(tr(L"Your Name", L"你的姓名"), true, 28)}, 2, 0, 0));
    b.push_back(P({R(tr(L"Street Address\vCity, ZIP Code\vPhone \u00B7 Email", L"街道地址\v城市，邮编\v电话 \u00B7 邮箱"))}, 2, 0, 360));
    SYSTEMTIME st;
    GetLocalTime(&st);
    b.push_back(P({R(IsChinese() ? Fmt(L"%d 年 %d 月 %d 日", st.wYear, st.wMonth, st.wDay)
                                 : Fmt(L"%s %d, %d", std::vector<const wchar_t*>{L"January", L"February", L"March", L"April", L"May", L"June", L"July", L"August", L"September", L"October", L"November", L"December"}[st.wMonth - 1], st.wDay, st.wYear))},
                  0, 0, 240));
    b.push_back(P({R(tr(L"Recipient Name\vTitle\vCompany\vStreet Address\vCity, ZIP Code", L"收件人姓名\v职务\v公司\v街道地址\v城市，邮编"))}, 0, 0, 240));
    b.push_back(P({R(tr(L"Dear Recipient Name,", L"尊敬的收件人："))}, 0, 0, 160));
    b.push_back(P({R(tr(L"Type the body of your letter here. State the purpose of the letter in the first paragraph and give the details in the following paragraphs.",
                        L"在此输入信函正文。第一段说明写信的目的，后面的段落给出具体内容。"))}, 3, 0, 160));
    b.push_back(P({R(tr(L"Thank you for your time and consideration. I look forward to hearing from you.", L"感谢您抽出宝贵时间，期待您的回复。"))}, 3, 0, 360));
    b.push_back(P({R(tr(L"Sincerely,", L"此致\v敬礼"))}, 0, 0, 600));
    b.push_back(P({R(tr(L"Your Name", L"你的姓名"), true)}, 0, 0, 0));
  } else if (idx == 2) {  // report
    b.push_back(P({R(tr(L"Report Title", L"报告标题"), true, 56, accent)}, 0, 10, 60));
    b.push_back(P({R(tr(L"Subtitle \u00B7 Department \u00B7 Date", L"副标题 \u00B7 部门 \u00B7 日期"), false, 24, (int)RGB(0x59, 0x59, 0x59))}, 0, 0, 360));
    b.push_back(H(tr(L"1. Executive Summary", L"1. 摘要"), 1, accent));
    b.push_back(P({R(tr(L"Summarize the purpose, key findings and recommendations of the report in a few sentences.", L"用几句话概括报告的目的、主要发现和建议。"))}, 3));
    b.push_back(H(tr(L"2. Background", L"2. 背景"), 1, accent));
    b.push_back(P({R(tr(L"Describe the context and the questions this report answers.", L"介绍报告的背景以及要回答的问题。"))}, 3));
    b.push_back(H(tr(L"3. Findings", L"3. 主要发现"), 1, accent));
    b.push_back(P({R(tr(L"The table below summarizes the results.", L"下表汇总了结果。"))}));
    Block t;
    t.table = true;
    const wchar_t* hdr[] = {tr(L"Metric", L"指标"), tr(L"Target", L"目标"), tr(L"Actual", L"实际"), tr(L"Status", L"状态")};
    TRow hr;
    for (auto h : hdr) {
      TCell c;
      c.width = 2250;
      c.shade = RGB(0x1F, 0x4E, 0x79);
      Para p;
      p.runs.push_back(R(h, true, 0, (int)RGB(255, 255, 255)));
      c.paras.push_back(p);
      hr.cells.push_back(c);
    }
    t.rows.push_back(hr);
    for (int r = 0; r < 3; r++) {
      TRow row;
      const wchar_t* vals[3][4] = {{tr(L"Revenue", L"收入"), L"100", L"108", tr(L"Ahead", L"超出")},
                                   {tr(L"Customers", L"客户数"), L"500", L"470", tr(L"Behind", L"落后")},
                                   {tr(L"Satisfaction", L"满意度"), L"90%", L"92%", tr(L"On track", L"达标")}};
      for (int c = 0; c < 4; c++) {
        TCell cell;
        cell.width = 2250;
        if (r % 2 == 1) cell.shade = RGB(0xDE, 0xEA, 0xF6);
        Para p;
        p.runs.push_back(R(vals[r][c]));
        cell.paras.push_back(p);
        row.cells.push_back(cell);
      }
      t.rows.push_back(row);
    }
    b.push_back(t);
    b.push_back(H(tr(L"4. Recommendations", L"4. 建议"), 1, accent));
    b.push_back(P({R(tr(L"First recommendation", L"第一条建议"))}, 0, 0, 40, 2));
    b.push_back(P({R(tr(L"Second recommendation", L"第二条建议"))}, 0, 0, 40, 2));
    b.push_back(P({R(tr(L"Third recommendation", L"第三条建议"))}, 0, 0, 160, 2));
    b.push_back(H(tr(L"5. Conclusion", L"5. 结论"), 1, accent));
    b.push_back(P({R(tr(L"Close with the main message of the report.", L"总结报告的核心观点。"))}, 3));
  } else {  // meeting minutes
    b.push_back(P({R(tr(L"Meeting Minutes", L"会议纪要"), true, 48, accent)}, 0, 10, 120));
    b.push_back(P({R(tr(L"Date: ", L"日期："), true), R(tr(L"YYYY-MM-DD   ", L"YYYY-MM-DD   ")), R(tr(L"Time: ", L"时间："), true), R(L"10:00 \u2013 11:00   "),
                   R(tr(L"Location: ", L"地点："), true), R(tr(L"Room 1", L"会议室 1"))}, 0, 0, 60));
    b.push_back(P({R(tr(L"Attendees: ", L"参会人员："), true), R(tr(L"Name 1, Name 2, Name 3", L"姓名 1、姓名 2、姓名 3"))}, 0, 0, 240));
    b.push_back(H(tr(L"Agenda", L"议程"), 1, accent));
    for (int i = 1; i <= 3; i++) b.push_back(P({R(Fmt(tr(L"Agenda item %d", L"议题 %d"), i))}, 0, 0, 40, 2));
    b.push_back(H(tr(L"Discussion", L"讨论内容"), 1, accent));
    b.push_back(P({R(tr(L"Summarize the discussion and the decisions made.", L"记录讨论要点和做出的决定。"))}));
    b.push_back(H(tr(L"Action Items", L"待办事项"), 1, accent));
    Block t;
    t.table = true;
    const wchar_t* hdr[] = {tr(L"Action", L"事项"), tr(L"Owner", L"负责人"), tr(L"Due date", L"截止日期")};
    for (int r = 0; r < 4; r++) {
      TRow row;
      for (int c = 0; c < 3; c++) {
        TCell cell;
        cell.width = c == 0 ? 4600 : 2200;
        if (r == 0) cell.shade = RGB(0xDE, 0xEA, 0xF6);
        Para p;
        p.runs.push_back(R(r == 0 ? hdr[c] : L"", r == 0));
        cell.paras.push_back(p);
        row.cells.push_back(cell);
      }
      t.rows.push_back(row);
    }
    b.push_back(t);
    b.push_back(P({R(tr(L"Next meeting: ", L"下次会议："), true), R(tr(L"date and time", L"日期和时间"))}, 0, 0, 120));
  }
  for (auto& blk : b)
    if (!blk.table && blk.para.heading)
      for (auto& r : blk.para.runs)
        if (r.p.halfPt == 0) r.p.halfPt = HeadingHalfPt(blk.para.heading);
  return d;
}

// ------------------------------------------------------------------ Sheet templates

struct SheetBuilder {
  Workbook& wb;
  int sh = 0;
  void Set(int r, int c, const std::wstring& v, const CellStyle* st = nullptr) {
    wb.SetInput(sh, r, c, v);
    if (st) wb.sheets[sh].At(r, c).style = wb.StyleIndex(*st);
  }
  void Style(int r, int c, const CellStyle& st) { wb.sheets[sh].At(r, c).style = wb.StyleIndex(st); }
};

Workbook SheetTemplate(int idx) {
  Workbook wb;
  wb.sheets.resize(1);
  SheetBuilder b{wb, 0};
  Sheet& s = wb.sheets[0];
  CellStyle title;
  title.b = true;
  title.sizePt = 18;
  title.color = (int)RGB(0x1F, 0x4E, 0x79);
  CellStyle head;
  head.b = true;
  head.fill = (int)RGB(0x1F, 0x4E, 0x79);
  head.color = (int)RGB(255, 255, 255);
  head.border = true;
  head.align = 2;
  CellStyle text;
  text.border = true;
  CellStyle money = text;
  money.fmt = L"#,##0.00";
  CellStyle total = money;
  total.b = true;
  total.fill = (int)RGB(0xDE, 0xEA, 0xF6);
  CellStyle totalLbl = text;
  totalLbl.b = true;
  totalLbl.fill = total.fill;
  if (idx == 0) {  // monthly budget
    s.name = tr(L"Budget", L"预算");
    b.Set(0, 0, tr(L"Monthly Budget", L"月度预算"), &title);
    b.Set(1, 0, tr(L"Month:", L"月份："));
    b.Set(1, 1, tr(L"January", L"一月"));
    const wchar_t* h[] = {tr(L"Category", L"类别"), tr(L"Budget", L"预算"), tr(L"Actual", L"实际"), tr(L"Difference", L"差额")};
    for (int c = 0; c < 4; c++) b.Set(3, c, h[c], &head);
    const wchar_t* cats[] = {tr(L"Housing", L"住房"), tr(L"Utilities", L"水电煤"), tr(L"Groceries", L"食品"), tr(L"Transport", L"交通"),
                             tr(L"Insurance", L"保险"), tr(L"Entertainment", L"娱乐"), tr(L"Savings", L"储蓄"), tr(L"Other", L"其他")};
    int budget[] = {1500, 200, 600, 250, 150, 200, 500, 100}, actual[] = {1500, 185, 640, 210, 150, 260, 500, 75};
    for (int i = 0; i < 8; i++) {
      int r = 4 + i;
      b.Set(r, 0, cats[i], &text);
      b.Set(r, 1, Fmt(L"%d", budget[i]), &money);
      b.Set(r, 2, Fmt(L"%d", actual[i]), &money);
      b.Set(r, 3, Fmt(L"=B%d-C%d", r + 1, r + 1), &money);
    }
    b.Set(12, 0, tr(L"Total", L"合计"), &totalLbl);
    for (int c = 1; c < 4; c++) b.Set(12, c, Fmt(L"=SUM(%s5:%s12)", ColName(c).c_str(), ColName(c).c_str()), &total);
    b.Set(14, 0, tr(L"Income", L"收入"));
    b.Set(14, 1, L"4000", &money);
    b.Set(15, 0, tr(L"Balance", L"结余"));
    b.Set(15, 1, L"=B15-C13", &total);
    s.colW[0] = 150;
    for (int c = 1; c < 4; c++) s.colW[c] = 110;
    s.freezeRows = 4;
  } else if (idx == 1) {  // invoice
    s.name = tr(L"Invoice", L"发票");
    CellStyle big = title;
    big.sizePt = 24;
    b.Set(0, 0, tr(L"INVOICE", L"发票"), &big);
    b.Set(1, 0, tr(L"Your Company Name", L"公司名称"));
    b.Set(2, 0, tr(L"Street Address, City", L"公司地址"));
    CellStyle lbl;
    lbl.b = true;
    b.Set(0, 3, tr(L"Invoice No.", L"发票号"), &lbl);
    b.Set(0, 4, L"INV-0001");
    b.Set(1, 3, tr(L"Date", L"日期"), &lbl);
    CellStyle date;
    date.fmt = L"yyyy-mm-dd";
    date.align = 3;
    b.Set(1, 4, L"=TODAY()", &date);
    b.Set(4, 0, tr(L"Bill To:", L"付款方："), &lbl);
    b.Set(5, 0, tr(L"Customer Name", L"客户名称"));
    b.Set(6, 0, tr(L"Customer Address", L"客户地址"));
    const wchar_t* h[] = {tr(L"Description", L"项目"), tr(L"Quantity", L"数量"), tr(L"Unit Price", L"单价"), tr(L"Amount", L"金额")};
    for (int c = 0; c < 4; c++) b.Set(8, c, h[c], &head);
    const wchar_t* items[] = {tr(L"Consulting services", L"咨询服务"), tr(L"Software license", L"软件许可"), tr(L"Support (hours)", L"技术支持（小时）")};
    int qty[] = {10, 1, 5};
    int price[] = {120, 499, 80};
    CellStyle num = text;
    num.align = 3;
    for (int i = 0; i < 6; i++) {
      int r = 9 + i;
      b.Set(r, 0, i < 3 ? items[i] : L"", &text);
      b.Set(r, 1, i < 3 ? Fmt(L"%d", qty[i]) : L"", &num);
      b.Set(r, 2, i < 3 ? Fmt(L"%d", price[i]) : L"", &money);
      b.Set(r, 3, Fmt(L"=B%d*C%d", r + 1, r + 1), &money);
    }
    b.Set(15, 2, tr(L"Subtotal", L"小计"), &totalLbl);
    b.Set(15, 3, L"=SUM(D10:D15)", &total);
    b.Set(16, 2, tr(L"Tax rate", L"税率"), &totalLbl);
    CellStyle pct = total;
    pct.fmt = L"0%";
    b.Set(16, 3, L"0.08", &pct);
    b.Set(17, 2, tr(L"Tax", L"税额"), &totalLbl);
    b.Set(17, 3, L"=D16*D17", &total);
    CellStyle grand = total;
    grand.sizePt = 13;
    grand.fill = (int)RGB(0x1F, 0x4E, 0x79);
    grand.color = (int)RGB(255, 255, 255);
    CellStyle grandL = grand;
    grandL.fmt = L"General";
    b.Set(18, 2, tr(L"Total Due", L"应付总额"), &grandL);
    b.Set(18, 3, L"=D16+D18", &grand);
    b.Set(20, 0, tr(L"Thank you for your business!", L"感谢惠顾！"), &lbl);
    s.colW[0] = 220;
    s.colW[1] = 80;
    s.colW[2] = 100;
    s.colW[3] = 110;
    s.colW[4] = 100;
  } else {  // weekly schedule
    s.name = tr(L"Schedule", L"日程");
    b.Set(0, 0, tr(L"Weekly Schedule", L"每周日程表"), &title);
    b.Set(1, 0, tr(L"Week of:", L"周次："));
    const wchar_t* days[] = {tr(L"Time", L"时间"), tr(L"Monday", L"星期一"), tr(L"Tuesday", L"星期二"), tr(L"Wednesday", L"星期三"),
                             tr(L"Thursday", L"星期四"), tr(L"Friday", L"星期五"), tr(L"Saturday", L"星期六"), tr(L"Sunday", L"星期日")};
    for (int c = 0; c < 8; c++) b.Set(3, c, days[c], &head);
    CellStyle time = text;
    time.b = true;
    time.fill = (int)RGB(0xDE, 0xEA, 0xF6);
    time.align = 2;
    CellStyle slot = text;
    slot.wrap = true;
    for (int i = 0; i < 12; i++) {
      int r = 4 + i;
      b.Set(r, 0, Fmt(L"%d:00", 8 + i), &time);
      for (int c = 1; c < 8; c++) b.Style(r, c, slot);
      s.rowH[r] = 30;
    }
    b.Set(4, 1, tr(L"Team meeting", L"团队例会"), &slot);
    b.Set(8, 3, tr(L"Project review", L"项目评审"), &slot);
    s.colW[0] = 70;
    for (int c = 1; c < 8; c++) s.colW[c] = 100;
    s.freezeRows = 4;
    s.freezeCols = 1;
  }
  wb.Recalc();
  return wb;
}

// ------------------------------------------------------------------ Slides templates

struct Theme { const wchar_t* en; const wchar_t* zh; COLORREF bg, title, text, accent, accent2; };
const Theme kThemes[] = {
    {L"Ocean", L"海洋", RGB(255, 255, 255), RGB(0x1F, 0x4E, 0x79), RGB(0x26, 0x26, 0x26), RGB(0x2E, 0x75, 0xB6), RGB(0x9D, 0xC3, 0xE6)},
    {L"Midnight", L"午夜", RGB(0x1E, 0x22, 0x2B), RGB(255, 255, 255), RGB(0xD9, 0xDE, 0xE8), RGB(0xF4, 0xB1, 0x83), RGB(0x40, 0x48, 0x5A)},
    {L"Fresh", L"清新", RGB(0xF4, 0xF9, 0xF1), RGB(0x38, 0x57, 0x23), RGB(0x30, 0x30, 0x30), RGB(0x70, 0xAD, 0x47), RGB(0xC5, 0xE0, 0xB4)},
    {L"Sunset", L"日落", RGB(0xFF, 0xF8, 0xF0), RGB(0x84, 0x3C, 0x0C), RGB(0x3A, 0x2A, 0x20), RGB(0xED, 0x7D, 0x31), RGB(0xFF, 0xD9, 0x66)},
};

sl::Deck SlidesTemplate(int idx) {
  using namespace sl;
  const Theme& t = kThemes[idx % 4];
  Deck d;
  auto bar = [&](Slide& s, long long x, long long y, long long cx, long long cy, COLORREF c) {
    Shape r;
    r.kind = Kind::Rect;
    r.x = x; r.y = y; r.cx = cx; r.cy = cy;
    r.fill = (int)c;
    r.line = -1;
    r.name = L"Accent";
    s.shapes.insert(s.shapes.begin(), r);
  };
  auto style = [&](Slide& s) {
    s.bg = t.bg == RGB(255, 255, 255) ? -1 : (int)t.bg;
    for (auto& sh : s.shapes) {
      if (sh.kind != Kind::Text) continue;
      sh.defColor = (int)((sh.phType == 1 || sh.phType == 3) ? t.title : t.text);
    }
  };
  auto setText = [&](Shape& sh, const std::vector<std::wstring>& paras) {
    std::vector<TextPara> ps;
    for (auto& s : paras) {
      TextPara p = sh.paras.empty() ? TextPara() : sh.paras[0];
      p.runs.clear();
      TextRun r;
      r.text = s;
      if (sh.phType == 1 || sh.phType == 3) r.font = d.majorFont;
      p.runs.push_back(r);
      ps.push_back(p);
    }
    sh.paras = ps;
  };
  long long W = d.cx, Hh = d.cy;
  Slide s1 = MakeSlide(d, 0);
  setText(s1.shapes[0], {tr(L"Presentation Title", L"演示文稿标题")});
  setText(s1.shapes[1], {tr(L"Subtitle \u00B7 Presenter \u00B7 Date", L"副标题 \u00B7 演讲人 \u00B7 日期")});
  style(s1);
  bar(s1, 0, Hh - Hh / 12, W, Hh / 12, t.accent);
  bar(s1, W / 2 - W / 12, Hh * 29 / 64, W / 6, Hh / 90, t.accent);
  Slide s2 = MakeSlide(d, 1);
  setText(s2.shapes[0], {tr(L"Agenda", L"议程")});
  setText(s2.shapes[1], {tr(L"Introduction", L"简介"), tr(L"Key points", L"要点"), tr(L"Results", L"成果"), tr(L"Next steps", L"下一步计划")});
  style(s2);
  bar(s2, 0, 0, W / 60, Hh, t.accent);
  bar(s2, W * 5 / 72, Hh * 13 / 54, W * 31 / 36, Hh / 200, t.accent2);
  Slide s3 = MakeSlide(d, 3);
  setText(s3.shapes[0], {tr(L"Section Title", L"章节标题")});
  setText(s3.shapes[1], {tr(L"Section description", L"章节说明")});
  style(s3);
  bar(s3, 0, 0, W, Hh, t.accent2);
  for (auto& sh : s3.shapes) if (sh.kind == Kind::Rect) { sh.cx = W / 3; sh.x = 0; }
  bar(s3, W / 3, 0, W / 120, Hh, t.accent);
  for (auto& sh : s3.shapes) if (sh.kind == Kind::Text) { sh.x = W * 2 / 5; sh.cx = W * 8 / 15; }
  Slide s4 = MakeSlide(d, 1);
  setText(s4.shapes[0], {tr(L"Thank You", L"谢谢")});
  setText(s4.shapes[1], {tr(L"Questions and discussion", L"提问与讨论")});
  s4.shapes[1].paras[0].bullet = false;
  s4.shapes[1].paras[0].align = 1;
  s4.shapes[0].paras[0].align = 1;
  style(s4);
  bar(s4, 0, Hh - Hh / 12, W, Hh / 12, t.accent);
  d.slides = {s1, s2, s3, s4};
  return d;
}

std::wstring TempPath(const wchar_t* ext) {
  wchar_t tmp[MAX_PATH];
  GetTempPathW(MAX_PATH, tmp);
  static int n = 0;
  return std::wstring(tmp) + Fmt(L"QCOM-SmartDesk_Template_%u_%d.%s", GetCurrentProcessId(), ++n, ext);
}

COLORREF KindAccent(DocKind k) { return AccentColor(k == DocKind::Writer ? 1 : k == DocKind::Sheet ? 2 : 3); }

// Thumbnail of a built-in template (slides: real rendering; documents and sheets: stylised page).
HBITMAP Thumb(DocKind kind, int idx, int w, int h, const std::wstring& label) {
  HDC sdc = GetDC(nullptr);
  HDC dc = CreateCompatibleDC(sdc);
  HBITMAP bmp = CreateCompatibleBitmap(sdc, w, h);
  HGDIOBJ ob = SelectObject(dc, bmp);
  RECT rc = {0, 0, w, h};
  FillSolid(dc, rc, RGB(0xF3, 0xF3, 0xF3));
  if (kind == DocKind::Slides && idx >= 0) {
    sl::Deck d = SlidesTemplate(idx);
    int sh = w * 9 / 16;
    RECT r = {0, (h - sh) / 2, w, (h - sh) / 2 + sh};
    sl::RenderSlide(dc, d, d.slides[0], r, false);
  } else {
    COLORREF acc = KindAccent(kind);
    RECT page = {w / 8, 4, w - w / 8, h - 4};
    FillSolid(dc, page, RGB(255, 255, 255));
    FrameRect(dc, &page, CachedBrush(RGB(0xC8, 0xC8, 0xC8)));
    int x0 = page.left + 8, x1 = page.right - 8, y = page.top + 10;
    if (idx < 0) {  // user template / browse: generic page with a "+"
      HFONT f = CreateFontW(-h / 3, 0, 0, 0, FW_LIGHT, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
      HGDIOBJ of = SelectObject(dc, f);
      SetBkMode(dc, TRANSPARENT);
      SetTextColor(dc, acc);
      DrawTextW(dc, label.c_str(), -1, &page, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      SelectObject(dc, of);
      DeleteObject(f);
    } else if (kind == DocKind::Writer) {
      RECT t = {x0, y, x0 + (x1 - x0) * 3 / 5, y + 7};
      FillSolid(dc, t, acc);
      y += 16;
      for (int i = 0; i < 9; i++) {
        bool head = (idx != 1) && (i % 4 == 0);
        RECT l = {x0, y, head ? x0 + (x1 - x0) / 2 : (i % 4 == 3 ? x0 + (x1 - x0) * 2 / 3 : x1), y + (head ? 4 : 3)};
        if (idx == 1 && i < 2) { l.left = x0 + (x1 - x0) / 2; }
        FillSolid(dc, l, head ? Blend(acc, RGB(255, 255, 255), 20) : RGB(0xB0, 0xB0, 0xB0));
        y += head ? 9 : 7;
      }
      if (idx == 2 || idx == 3) {
        RECT tb = {x0, y + 2, x1, y + 22};
        FillSolid(dc, tb, RGB(0xDE, 0xEA, 0xF6));
        RECT th = {x0, y + 2, x1, y + 7};
        FillSolid(dc, th, acc);
      }
    } else {
      RECT t = {x0, y, x0 + (x1 - x0) / 2, y + 6};
      FillSolid(dc, t, acc);
      y += 14;
      int cols = idx == 2 ? 6 : 4, rows = idx == 2 ? 10 : 8;
      int cw = (x1 - x0) / cols, rh = std::max<int>(4, (page.bottom - 10 - y) / (rows + 1));
      for (int r = 0; r <= rows; r++)
        for (int c = 0; c < cols; c++) {
          RECT cell = {x0 + c * cw, y + r * rh, x0 + (c + 1) * cw, y + (r + 1) * rh};
          if (r == 0) FillSolid(dc, cell, acc);
          else if ((idx == 2 && c == 0) || (idx != 2 && r == rows)) FillSolid(dc, cell, RGB(0xDE, 0xEA, 0xF6));
          FrameRect(dc, &cell, CachedBrush(RGB(0xD0, 0xD0, 0xD0)));
        }
    }
  }
  SelectObject(dc, ob);
  DeleteDC(dc);
  ReleaseDC(nullptr, sdc);
  return bmp;
}

}  // namespace

std::vector<std::wstring> BuiltinTemplateNames(DocKind kind) {
  switch (kind) {
    case DocKind::Writer: return {tr(L"Resume", L"个人简历"), tr(L"Letter", L"信函"), tr(L"Report", L"报告"), tr(L"Meeting Minutes", L"会议纪要")};
    case DocKind::Sheet: return {tr(L"Monthly Budget", L"月度预算"), tr(L"Invoice", L"发票"), tr(L"Weekly Schedule", L"每周日程表")};
    case DocKind::Slides: {
      std::vector<std::wstring> v;
      for (auto& t : kThemes) v.push_back(Fmt(tr(L"%s Theme", L"%s主题"), tr(t.en, t.zh)));
      return v;
    }
    default: return {};
  }
}

bool WriteBuiltinTemplate(DocKind kind, int index, const std::wstring& path) {
  if (index < 0 || index >= (int)BuiltinTemplateNames(kind).size()) return false;
  switch (kind) {
    case DocKind::Writer: return WriteFileBytes(path, WriteDocx(WriterTemplate(index)));
    case DocKind::Sheet: { Workbook wb = SheetTemplate(index); return WriteFileBytes(path, WriteXlsx(wb)); }
    case DocKind::Slides: return WriteFileBytes(path, sl::WritePptx(SlidesTemplate(index)));
    default: return false;
  }
}

std::wstring UserTemplateDir() {
  PWSTR p = nullptr;
  std::wstring r;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_CREATE, nullptr, &p)) && p) r = p;
  CoTaskMemFree(p);
  r += L"\\QCOM-SmartDesk\\Templates";
  SHCreateDirectoryExW(nullptr, r.c_str(), nullptr);
  return r;
}

HWND OpenAsUntitled(const std::wstring& file) {
  auto recent = GetRecent();
  bool wasRecent = false;
  for (auto& r : recent) if (Lower(r) == Lower(file)) wasRecent = true;
  HWND h = nullptr;
  switch (DetectKind(file)) {
    case DocKind::Writer: h = OpenWriter(file); break;
    case DocKind::Sheet: h = OpenSheet(file); break;
    case DocKind::Slides: h = OpenSlides(file); break;
    default:
      ErrorBox(nullptr, Fmt(tr(L"QCOM-SmartDesk cannot open this type of file:\n%s", L"QCOM-SmartDesk 无法打开此类型的文件：\n%s"), file.c_str()));
      return nullptr;
  }
  if (!h) return nullptr;
  if (!wasRecent) {
    wchar_t full[MAX_PATH * 2];
    GetFullPathNameW(file.c_str(), MAX_PATH * 2, full, nullptr);
    RemoveRecent(full);
  }
  if (Frame* f = FrameOf(h)) if (f->adopt) f->adopt(L"", false);
  return h;
}

HWND NewFromTemplate(DocKind kind, int index) {
  const wchar_t* ext = kind == DocKind::Writer ? L"docx" : kind == DocKind::Sheet ? L"xlsx" : L"pptx";
  std::wstring tmp = TempPath(ext);
  if (!WriteBuiltinTemplate(kind, index, tmp)) return nullptr;
  HWND h = OpenAsUntitled(tmp);
  DeleteFileW(tmp.c_str());
  return h;
}

void ShowTemplateGallery(HWND owner, DocKind kind) {
  enum { ID_CAT = 500, ID_LIST, ID_BROWSE, ID_FOLDER, ID_INFO };
  struct Item { DocKind kind; int builtin; std::wstring file, name; };
  std::vector<Item> items;
  int cat = kind == DocKind::Sheet ? 1 : kind == DocKind::Slides ? 2 : kind == DocKind::Writer ? 0 : 0;
  Form f(owner, tr(L"New from Template", L"从模板新建"), 760, 520);
  f.Label(tr(L"Category:", L"类别："), 16, 18, 80);
  f.Combo(100, 14, 220, ID_CAT, {tr(L"Documents (Writer)", L"文字文档"), tr(L"Spreadsheets (Sheet)", L"表格"), tr(L"Presentations (Slides)", L"演示文稿")}, cat);
  f.Add(L"STATIC", Fmt(tr(L"User templates: %s", L"用户模板：%s"), UserTemplateDir().c_str()), SS_LEFT | SS_NOPREFIX | SS_PATHELLIPSIS, 336, 18, 410, 20, ID_INFO);
  HWND lv = f.Add(WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_ICON | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_AUTOARRANGE, 16, 48, 728, 410, ID_LIST);
  ListView_SetExtendedListViewStyle(lv, LVS_EX_DOUBLEBUFFER);
  int tw = f.S(176), th = f.S(112);
  HIMAGELIST il = ImageList_Create(tw, th, ILC_COLOR32, 16, 8);
  ListView_SetImageList(lv, il, LVSIL_NORMAL);
  ListView_SetIconSpacing(lv, tw + f.S(24), th + f.S(48));
  auto fill = [&]() {
    ListView_DeleteAllItems(lv);
    ImageList_RemoveAll(il);
    items.clear();
    DocKind k = cat == 0 ? DocKind::Writer : cat == 1 ? DocKind::Sheet : DocKind::Slides;
    items.push_back({k, -2, L"", tr(L"Blank", L"空白")});
    auto names = BuiltinTemplateNames(k);
    for (int i = 0; i < (int)names.size(); i++) items.push_back({k, i, L"", names[i]});
    // user templates
    const wchar_t* pats[3][4] = {{L"*.dotx", L"*.dotm", L"*.docx", L"*.doc"}, {L"*.xltx", L"*.xltm", L"*.xlsx", L"*.xls"}, {L"*.potx", L"*.potm", L"*.pptx", L"*.ppt"}};
    for (auto pat : pats[cat]) {
      WIN32_FIND_DATAW fd;
      HANDLE fh = FindFirstFileW((UserTemplateDir() + L"\\" + pat).c_str(), &fd);
      if (fh == INVALID_HANDLE_VALUE) continue;
      do {
        std::wstring n = fd.cFileName;
        if (FileExt(n) != std::wstring(pat).substr(2)) continue;  // *.doc also matches .docx
        items.push_back({k, -1, UserTemplateDir() + L"\\" + n, ReplaceExt(n, L"").substr(0, n.size() - FileExt(n).size() - 1)});
      } while (FindNextFileW(fh, &fd));
      FindClose(fh);
    }
    for (int i = 0; i < (int)items.size(); i++) {
      HBITMAP b = Thumb(k, items[i].builtin, tw, th, items[i].builtin == -2 ? L"" : L"\u2605");
      int img = ImageList_Add(il, b, nullptr);
      DeleteObject(b);
      LVITEMW li = {LVIF_TEXT | LVIF_IMAGE};
      li.iItem = i;
      li.iImage = img;
      li.pszText = &items[i].name[0];
      ListView_InsertItem(lv, &li);
    }
    ListView_SetItemState(lv, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
  };
  fill();
  f.Button(tr(L"&Browse...", L"浏览(&B)..."), 16, 474, 110, 30, ID_BROWSE);
  f.Button(tr(L"Open &Folder", L"打开文件夹(&F)"), 134, 474, 120, 30, ID_FOLDER);
  f.Button(tr(L"&Create", L"创建(&C)"), 536, 474, 100, 30, IDOK, true);
  f.Button(tr(L"Cancel", L"取消"), 644, 474, 100, 30, IDCANCEL);
  Item chosen{DocKind::Unknown, -3, L"", L""};
  f.onProc = [&](UINT m, WPARAM, LPARAM l, bool* handled) -> LRESULT {
    if (m == WM_NOTIFY && ((NMHDR*)l)->idFrom == ID_LIST && ((NMHDR*)l)->code == NM_DBLCLK) { *handled = true; PostMessageW(f.hwnd, WM_COMMAND, IDOK, 0); }
    return 0;
  };
  f.onCommand = [&](int id, int code) {
    if (id == ID_CAT && code == CBN_SELCHANGE) { cat = std::max(0, f.Sel(ID_CAT)); fill(); }
    if (id == ID_FOLDER) ShellExecuteW(nullptr, L"open", UserTemplateDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (id == ID_BROWSE) {
      std::wstring p = OpenFileDlg(f.hwnd, tr(L"Templates (*.dotx;*.xltx;*.potx)|*.dotx;*.dotm;*.xltx;*.xltm;*.potx;*.potm|Documents|*.docx;*.doc;*.xlsx;*.xls;*.pptx;*.ppt|All files (*.*)|*.*|",
                                              L"模板 (*.dotx;*.xltx;*.potx)|*.dotx;*.dotm;*.xltx;*.xltm;*.potx;*.potm|文档|*.docx;*.doc;*.xlsx;*.xls;*.pptx;*.ppt|所有文件 (*.*)|*.*|"));
      if (!p.empty()) { chosen = {DocKind::Unknown, -1, p, L""}; f.End(IDOK); }
    }
    if (id == IDOK) {
      int i = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
      if (i >= 0 && i < (int)items.size()) { chosen = items[i]; f.End(IDOK); }
    }
  };
  int r = f.Run(lv);
  ImageList_Destroy(il);
  if (r != IDOK) return;
  if (chosen.builtin == -2) {
    if (chosen.kind == DocKind::Writer) OpenWriter(L"");
    else if (chosen.kind == DocKind::Sheet) OpenSheet(L"");
    else OpenSlides(L"");
  } else if (chosen.builtin >= 0) NewFromTemplate(chosen.kind, chosen.builtin);
  else if (!chosen.file.empty()) OpenAsUntitled(chosen.file);
}

}  // namespace qcsd
