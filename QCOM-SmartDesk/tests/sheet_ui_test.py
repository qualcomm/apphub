# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Interactive test of the Sheet features through the real window: drives QCOM-SmartDesk Sheet with
WM_COMMAND / keyboard messages and fills its dialogs (chart, conditional formatting, AutoFilter,
data validation, comment, hide rows/columns, tab colour, page setup, freeze panes, cell style,
number format dialog, dynamic-array formula, find & replace), saves, and checks the saved file in
the reference spreadsheet app (COM) plus on-screen pixels of the chart.
usage: python tests/sheet_ui_test.py <QCOM-SmartDesk.exe> <workdir>"""
import ctypes, ctypes.wintypes as wt, os, subprocess, sys, time
import win32api, win32con, win32gui, win32process
import win32com.client as win32
from PIL import Image

exe, work = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
os.makedirs(work, exist_ok=True)
doc = os.path.join(work, "ui_sheet.xlsx")
results = []


def check(name, ok, info=""):
    results.append(bool(ok))
    print(("PASS " if ok else "FAIL ") + name + (f"  {info}" if info != "" else ""))


# ---- source workbook (plain data written by openpyxl)
from openpyxl import Workbook
wb = Workbook()
ws = wb.active
ws.title = "Data"
ws.append(["Item", "Q1", "Q2"])
for r in [("x1", 10, 15), ("x2", 25, 20), ("x3", 30, 35), ("x4", 18, 40)]:
    ws.append(list(r))
for i in range(7, 12):  # row 6 stays empty so the current region of A1 is A1:C5
    ws.cell(row=i, column=1, value=f"r{i}")
wb.save(doc)

# command ids (src/sheet/sheetwnd.cpp)
CMD_SAVE, CMD_REPLACE = 104, 137
S_CHART_COL, S_CF_GT, S_CF_SCALE_GYR, S_CF_BAR_BLUE = 2100, 2120, 2130, 2134
S_FILTER, S_VALIDATION = 2150, 2153
S_HIDE_ROWS, S_HIDE_COLS, S_COMMENT_NEW, S_FREEZE_ROW, S_NUMFMT_DLG = 2160, 2162, 2164, 2170, 2172
S_PAGE_LANDSCAPE, S_FIT_WIDTH, S_PRINT_GRID = 2192, 2195, 2198
S_STYLE_HEADING1, S_TABCOLOR_RED = 2311, 2401

user32 = ctypes.windll.user32
proc = subprocess.Popen([exe, doc])
time.sleep(5)


def proc_windows(cls=None, title=None):
    out = []
    def cb(h, _):
        if not win32gui.IsWindowVisible(h):
            return True
        if win32process.GetWindowThreadProcessId(h)[1] != proc.pid:
            return True
        if cls and win32gui.GetClassName(h) != cls:
            return True
        if title and title not in win32gui.GetWindowText(h):
            return True
        out.append(h)
        return True
    win32gui.EnumWindows(cb, None)
    return out


def wait_dialog(title, timeout=5):
    t = time.time()
    while time.time() - t < timeout:
        ds = proc_windows("#32770", title)
        if ds:
            time.sleep(0.2)
            return ds[0]
        time.sleep(0.1)
    return 0


top = proc_windows("QCSDSheetWnd")
if not top:
    print("no window"); proc.kill(); sys.exit(1)
hwnd = top[0]
grid = win32gui.FindWindowEx(hwnd, 0, "QCSDSheetGrid", None)
namebox = win32gui.GetDlgItem(hwnd, 10)
cmd = lambda c: win32gui.SendMessage(hwnd, win32con.WM_COMMAND, c, 0)
post = lambda c: win32gui.PostMessage(hwnd, win32con.WM_COMMAND, c, 0)


def select(ref):
    win32gui.SendMessage(namebox, win32con.WM_SETTEXT, 0, ref)
    win32gui.SendMessage(namebox, win32con.WM_KEYDOWN, win32con.VK_RETURN, 0)
    time.sleep(0.05)


def dlg_text(d, cid, text):
    win32gui.SendMessage(win32gui.GetDlgItem(d, cid), win32con.WM_SETTEXT, 0, text)


def dlg_combo(d, cid, idx):
    c = win32gui.GetDlgItem(d, cid)
    win32gui.SendMessage(c, win32con.CB_SETCURSEL, idx, 0)
    win32gui.SendMessage(d, win32con.WM_COMMAND, (win32con.CBN_SELCHANGE << 16) | cid, c)


def get_text(h):
    buf = win32gui.PyMakeBuffer(1024 * 2)
    n = win32gui.SendMessage(h, win32con.WM_GETTEXT, 1024, buf)
    return buf.tobytes()[:n * 2].decode("utf-16-le", "replace")


def dlg_ok(d, cid=1):
    win32gui.PostMessage(d, win32con.WM_COMMAND, cid, 0)
    time.sleep(0.4)


def type_into_cell(ref, text):
    select(ref)
    win32gui.SendMessage(grid, win32con.WM_CHAR, ord(text[0]), 0)
    ed = win32gui.FindWindowEx(grid, 0, "Edit", None)
    for ch in text[1:]:
        win32gui.SendMessage(ed, win32con.WM_CHAR, ord(ch), 0)
    win32gui.SendMessage(ed, win32con.WM_KEYDOWN, win32con.VK_RETURN, 0)
    time.sleep(0.1)


try:
    # chart from A1:C5
    select("A1:C5")
    cmd(S_CHART_COL)
    time.sleep(0.5)
    # on-screen chart: palette blue (68,114,196) pixels inside the grid
    l, t, r, b = win32gui.GetClientRect(grid)
    hdc = user32.GetDC(grid)
    gdi32 = ctypes.windll.gdi32
    blue = 0
    for y in range(0, b, 4):
        for x in range(0, r, 4):
            c = gdi32.GetPixel(hdc, x, y)
            if c == (68 | (114 << 8) | (196 << 16)):
                blue += 1
    user32.ReleaseDC(grid, hdc)
    check("chart drawn on screen", blue > 20, blue)
    # colour scale + data bar (no dialog), greater-than rule (dialog)
    select("B2:B5"); cmd(S_CF_SCALE_GYR)
    select("C2:C5"); cmd(S_CF_BAR_BLUE)
    select("B2:C5"); post(S_CF_GT)
    d = wait_dialog("Conditional Formatting") or wait_dialog("条件格式")
    check("CF dialog opened", d != 0)
    if d:
        dlg_text(d, 101, "20")
        dlg_combo(d, 103, 5)  # Bold
        dlg_ok(d)
    # AutoFilter + custom filter Q1 > 15 through the header drop-down
    select("A1"); cmd(S_FILTER)
    select("B1")
    win32gui.PostMessage(grid, win32con.WM_SYSKEYDOWN, win32con.VK_DOWN, 0)
    d = wait_dialog("Filter") or wait_dialog("筛选")
    check("filter drop-down opened", d != 0)
    if d:
        dlg_ok(d, 204)  # Custom Filter...
        d2 = wait_dialog("Custom AutoFilter") or wait_dialog("自定义自动筛选")
        check("custom filter dialog opened", d2 != 0)
        if d2:
            dlg_combo(d2, 101, 2)  # is greater than
            dlg_text(d2, 102, "15")
            dlg_ok(d2)
    # list validation on D2:D5
    select("D2:D5"); post(S_VALIDATION)
    d = wait_dialog("Data Validation") or wait_dialog("数据验证")
    check("validation dialog opened", d != 0)
    if d:
        dlg_combo(d, 101, 3)
        dlg_text(d, 104, "Yes,No")
        dlg_text(d, 115, "Pick Yes or No")
        dlg_ok(d)
    # rejected input keeps the cell empty (error box answered with Cancel)
    select("D3")
    win32gui.SendMessage(grid, win32con.WM_CHAR, ord("Z"), 0)
    ed = win32gui.FindWindowEx(grid, 0, "Edit", None)
    win32gui.PostMessage(ed, win32con.WM_KEYDOWN, win32con.VK_RETURN, 0)
    time.sleep(0.6)
    err = proc_windows("#32770", "QCOM-SmartDesk")
    check("invalid entry rejected with message", len(err) > 0)
    for e in err:
        win32gui.PostMessage(e, win32con.WM_COMMAND, win32con.IDCANCEL, 0)
    time.sleep(0.3)
    type_into_cell("D4", "Yes")
    # comment
    select("A2"); post(S_COMMENT_NEW)
    d = wait_dialog("Comment") or wait_dialog("批注")
    check("comment dialog opened", d != 0)
    if d:
        dlg_text(d, 101, "UI comment")
        dlg_ok(d)
    # hide row 8 and column G, tab colour, page setup, freeze, style
    select("A8"); cmd(S_HIDE_ROWS)
    select("G1"); cmd(S_HIDE_COLS)
    cmd(S_TABCOLOR_RED)
    cmd(S_PAGE_LANDSCAPE); cmd(S_FIT_WIDTH); cmd(S_PRINT_GRID)
    cmd(S_FREEZE_ROW)
    select("A1:C1"); cmd(S_STYLE_HEADING1)
    # number format dialog: Currency
    select("C2:C5"); post(S_NUMFMT_DLG)
    d = wait_dialog("Format Cells") or wait_dialog("设置单元格格式")
    check("number format dialog opened", d != 0)
    if d:
        lb = win32gui.GetDlgItem(d, 101)
        win32gui.SendMessage(lb, win32con.LB_SETCURSEL, 2, 0)
        win32gui.SendMessage(d, win32con.WM_COMMAND, (win32con.LBN_SELCHANGE << 16) | 101, lb)
        time.sleep(0.1)
        code = get_text(win32gui.GetDlgItem(d, 107))
        check("currency code built", "#,##0.00" in code, code)
        dlg_ok(d)
    # dynamic array formula typed into F1
    type_into_cell("F1", "=SORT(B2:B5,1,-1)")
    # find & replace x4 -> y4 (modeless dialog)
    post(CMD_REPLACE)
    d = wait_dialog("Find and Replace") or wait_dialog("查找和替换")
    check("find & replace dialog opened", d != 0)
    if d:
        dlg_text(d, 101, "x4")
        dlg_text(d, 102, "y4")
        win32gui.SendMessage(d, win32con.WM_COMMAND, 112, 0)  # Replace All
        status = win32gui.GetWindowText(win32gui.GetDlgItem(d, 113))
        check("replace all reports 1", "1" in status, status)
        win32gui.SendMessage(d, win32con.WM_COMMAND, win32con.IDCANCEL, 0)
    cmd(CMD_SAVE)
    time.sleep(1)
    title = win32gui.GetWindowText(hwnd)
    check("saved (title not modified)", not title.startswith("*"), title)
finally:
    win32gui.PostMessage(hwnd, win32con.WM_CLOSE, 0, 0)
    time.sleep(1.5)
    if proc.poll() is None:
        for e in proc_windows("#32770"):
            win32gui.PostMessage(e, win32con.WM_COMMAND, 7, 0)  # IDNO: do not save
        time.sleep(1)
    if proc.poll() is None:
        proc.kill()

# ---- verify in XLSX
xl = win32.DispatchEx("Excel.Application")
xl.Visible = False
xl.DisplayAlerts = False
try:
    book = xl.Workbooks.Open(doc, 0, True)
    sh = book.Worksheets(1)
    co = sh.ChartObjects()
    check("XLSX: chart present", co.Count == 1, co.Count)
    if co.Count:
        ch = co.Item(1).Chart
        check("XLSX: clustered column with 2 series", ch.ChartType == 51 and ch.SeriesCollection().Count == 2)
    types = sorted(sh.Range("B2:C5").FormatConditions.Item(i).Type for i in range(1, sh.Range("B2:C5").FormatConditions.Count + 1))
    check("XLSX: CF scale + bar + cellIs", 1 in types and 3 in types and 4 in types, types)
    check("XLSX: CF bold applied to B3 (25 > 20)", bool(sh.Range("B3").DisplayFormat.Font.Bold))
    check("XLSX: AutoFilter range", sh.AutoFilterMode and sh.AutoFilter.Range.Address == "$A$1:$C$5", sh.AutoFilter.Range.Address if sh.AutoFilterMode else "")
    if sh.AutoFilterMode:
        f = sh.AutoFilter.Filters(2)
        check("XLSX: filter Q1 > 15", f.On and f.Criteria1 == ">15", f.Criteria1 if f.On else "off")
    check("XLSX: x1 row hidden by filter", sh.Rows(2).Hidden and not sh.Rows(3).Hidden)
    v = sh.Range("D2").Validation
    check("XLSX: list validation", v.Type == 3 and v.Formula1 == "Yes,No" and v.ErrorMessage == "Pick Yes or No", v.Formula1)
    check("XLSX: invalid value not stored, valid stored", sh.Range("D3").Value is None and sh.Range("D4").Value == "Yes")
    cm = sh.Range("A2").Comment
    check("XLSX: comment", cm is not None and "UI comment" in cm.Text())
    check("XLSX: row 8 and column G hidden", sh.Rows(8).Hidden and sh.Columns("G").Hidden)
    check("XLSX: tab colour red", sh.Tab.Color == 255, sh.Tab.Color)
    ps = sh.PageSetup
    check("XLSX: landscape, fit 1 page wide, gridlines", ps.Orientation == 2 and ps.FitToPagesWide == 1 and ps.PrintGridlines)
    check("XLSX: Heading 1 style (bold 15pt)", sh.Range("A1").Font.Bold and sh.Range("A1").Font.Size == 15)
    check("XLSX: currency format", "#,##0.00" in sh.Range("C3").NumberFormat, sh.Range("C3").NumberFormat)
    check("XLSX: dynamic array spill", sh.Range("F1").HasSpill and sh.Range("F2").Value == 25, sh.Range("F1").Formula2)
    check("XLSX: replaced text", sh.Range("A5").Value == "y4", sh.Range("A5").Value)
    book.Close(False)
finally:
    xl.Quit()
from openpyxl import load_workbook
check("freeze top row saved", load_workbook(doc).worksheets[0].freeze_panes == "A2", load_workbook(doc).worksheets[0].freeze_panes)

# ---- second session: insert a row at the top, everything attached to cells must move down
S_INS_ROW = 2060
proc = subprocess.Popen([exe, doc])
time.sleep(5)
top = proc_windows("QCSDSheetWnd")
hwnd = top[0] if top else 0
try:
    if hwnd:
        namebox = win32gui.GetDlgItem(hwnd, 10)
        select("A1")
        cmd(S_INS_ROW)
        cmd(CMD_SAVE)
        time.sleep(1)
finally:
    if hwnd:
        win32gui.PostMessage(hwnd, win32con.WM_CLOSE, 0, 0)
    time.sleep(1.5)
    if proc.poll() is None:
        proc.kill()
xl = win32.DispatchEx("Excel.Application")
xl.Visible = False
xl.DisplayAlerts = False
try:
    book = xl.Workbooks.Open(doc, 0, True)
    sh = book.Worksheets(1)
    check("insert row: comment moved to A3", sh.Range("A3").Comment is not None and sh.Range("A2").Comment is None)
    check("insert row: filter range moved", sh.AutoFilterMode and sh.AutoFilter.Range.Address == "$A$2:$C$6", sh.AutoFilter.Range.Address if sh.AutoFilterMode else "")
    check("insert row: validation moved", sh.Range("D5").Validation.Type == 3)
    check("insert row: CF moved", sh.Range("B3").FormatConditions.Count >= 1 and sh.Range("B2").FormatConditions.Count == 0)
    check("insert row: hidden row moved to 9", sh.Rows(9).Hidden and not sh.Rows(8).Hidden)
    if sh.ChartObjects().Count:
        f = sh.ChartObjects().Item(1).Chart.SeriesCollection(1).Formula
        check("insert row: chart series refs moved", "$B$3:$B$6" in f, f)
    check("insert row: spill formula moved", sh.Range("F2").HasSpill, sh.Range("F2").Formula2)
    book.Close(False)
finally:
    xl.Quit()

print(f"\n{sum(results)} / {len(results)} checks passed")
sys.exit(0 if all(results) else 1)
