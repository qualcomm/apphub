# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Sheet feature compatibility test against the reference spreadsheet app (needs it + pywin32 + openpyxl).

1. The reference app authors a workbook with charts, conditional formatting, data validation, AutoFilter,
   comments, hidden rows/columns, tab colour, print settings and dynamic-array formulas.
2. QCOM-SmartDesk converts it (xlsx -> xlsx, xlsx -> pdf); the reference app re-opens the QCOM-SmartDesk file and every
   feature is checked to have survived (so QCOM-SmartDesk both read and wrote it).
3. openpyxl authors a second workbook (chart / CF / DV / comment written by another producer),
   QCOM-SmartDesk converts it and the reference app checks the result.
usage: python tests/sheet_feature_test.py <QCOM-SmartDesk.exe> <work_dir>
"""
import os, sys, subprocess, time, zipfile
import pythoncom
import win32com.client as win32

exe, work = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
os.makedirs(work, exist_ok=True)
results = []
P = lambda n: os.path.join(work, n)


def check(name, ok, info=""):
    results.append((name, bool(ok)))
    print(("PASS " if ok else "FAIL ") + name + ("  " + str(info) if info != "" else ""))


def conv(src, dst):
    if os.path.exists(dst):
        os.remove(dst)
    r = subprocess.run([exe, "--convert", src, dst], capture_output=True, text=True, timeout=180)
    return r.returncode == 0 and os.path.exists(dst)


def excel():
    for attempt in range(2):
        try:
            xl = win32.DispatchEx("Excel.Application")
            xl.Visible = False
            xl.DisplayAlerts = False
            return xl
        except pythoncom.com_error:
            time.sleep(3)
    raise RuntimeError("spreadsheet app not available")


def rgb(r, g, b):
    return r + g * 256 + b * 65536


def build_excel_source(xl, path):
    wb = xl.Workbooks.Add()
    ws = wb.Worksheets(1)
    ws.Name = "Data"
    ws.Range("A1:C1").Value = ("Item", "Q1", "Q2")
    rows = [("x1", 10, 15), ("x2", 25, 20), ("x3", 30, 35), ("x4", 18, 40)]
    for i, r in enumerate(rows):
        ws.Range(f"A{i + 2}:C{i + 2}").Value = r
    ch = ws.Shapes.AddChart2(-1, 51, 300, 20, 360, 220).Chart  # xlColumnClustered
    ch.SetSourceData(ws.Range("A1:C5"))
    ch.HasTitle = True
    ch.ChartTitle.Text = "Quarterly"
    ch2 = ws.Shapes.AddChart2(-1, 5, 300, 260, 300, 200).Chart  # xlPie
    ch2.SetSourceData(ws.Range("A1:B5"))
    fc = ws.Range("B2:B5").FormatConditions.Add(1, 5, "=20")  # xlCellValue, xlGreater
    fc.Interior.Color = rgb(255, 199, 206)
    fc.Font.Bold = True
    ws.Range("C2:C5").FormatConditions.AddColorScale(3)
    ws.Range("B2:C5").FormatConditions.AddDatabar()
    dv = ws.Range("D2:D5").Validation
    dv.Add(3, 1, 1, "Yes,No,Maybe")  # list
    dv2 = ws.Range("E2:E5").Validation
    dv2.Add(1, 1, 1, "1", "100")  # whole between
    dv2.ErrorMessage = "1 to 100 only"
    ws.Range("A1:C5").AutoFilter(2, ">15")
    ws.Range("A2").AddComment("first item note")
    ws.Rows(8).Hidden = True
    ws.Columns("G").Hidden = True
    ws.Tab.Color = rgb(255, 0, 0)
    ws.Range("H1").Formula2 = "=SORT(B2:B5,1,-1)"
    ws.Range("I1").Formula2 = "=XLOOKUP(\"x3\",A2:A5,C2:C5)"
    ws.Range("I2").Formula2 = "=LET(a,2,b,a*5,a+b)"
    try:
        ps = ws.PageSetup
        ps.Orientation = 2
        ps.Zoom = False
        ps.FitToPagesWide = 1
        ps.FitToPagesTall = False
        ps.PrintTitleRows = "$1:$1"
        ps.PrintGridlines = True
    except Exception as e:  # PageSetup needs a printer driver
        print("note: PageSetup unavailable:", e)
    wb.SaveAs(path, 51)
    wb.Close(False)


def check_excel_file(xl, path, label, src_has_print=True):
    wb = xl.Workbooks.Open(path, 0, True)
    try:
        ws = wb.Worksheets(1)
        check(f"{label}: opens without repair", "Repaired" not in wb.Name and "修复" not in wb.Name, wb.Name)
        co = ws.ChartObjects()
        check(f"{label}: 2 charts", co.Count == 2, co.Count)
        if co.Count >= 1:
            c1 = co.Item(1).Chart
            check(f"{label}: chart1 clustered column", c1.ChartType == 51, c1.ChartType)
            check(f"{label}: chart1 title", c1.HasTitle and c1.ChartTitle.Text == "Quarterly", c1.ChartTitle.Text if c1.HasTitle else "")
            check(f"{label}: chart1 2 series", c1.SeriesCollection().Count == 2)
            f = c1.SeriesCollection(1).Formula
            check(f"{label}: series refs", "$B$2:$B$5" in f and "$A$2:$A$5" in f, f)
        if co.Count >= 2:
            check(f"{label}: chart2 pie", co.Item(2).Chart.ChartType == 5, co.Item(2).Chart.ChartType)
        check(f"{label}: CF on B2", ws.Range("B2").FormatConditions.Count >= 1)
        types = sorted(ws.Range("B2:C5").FormatConditions.Item(i).Type for i in range(1, ws.Range("B2:C5").FormatConditions.Count + 1))
        check(f"{label}: CF types (cellIs, colorScale, databar)", 1 in types and 3 in types and 4 in types, types)
        b3 = ws.Range("B3").DisplayFormat
        check(f"{label}: CF applied (B3=25 > 20 is bold)", bool(b3.Font.Bold), b3.Font.Bold)
        check(f"{label}: list validation", ws.Range("D3").Validation.Type == 3 and ws.Range("D3").Validation.Formula1 == "Yes,No,Maybe", ws.Range("D3").Validation.Formula1)
        v2 = ws.Range("E2").Validation
        check(f"{label}: whole validation", v2.Type == 1 and v2.Formula1 == "1" and v2.Formula2 == "100" and v2.ErrorMessage == "1 to 100 only")
        check(f"{label}: AutoFilter", ws.AutoFilterMode and ws.AutoFilter.Range.Address == "$A$1:$C$5", ws.AutoFilter.Range.Address if ws.AutoFilterMode else "")
        if ws.AutoFilterMode:
            flt = ws.AutoFilter.Filters(2)
            check(f"{label}: filter criteria", flt.On and flt.Criteria1 == ">15", flt.Criteria1 if flt.On else "off")
        check(f"{label}: filtered row hidden (x1=10)", ws.Rows(2).Hidden and not ws.Rows(3).Hidden)
        cm = ws.Range("A2").Comment
        check(f"{label}: comment", cm is not None and "first item note" in cm.Text() and cm.Text().count(":") <= 1, cm.Text() if cm else None)
        check(f"{label}: hidden row 8 / col G", ws.Rows(8).Hidden and ws.Columns("G").Hidden)
        check(f"{label}: tab colour", ws.Tab.Color == rgb(255, 0, 0), ws.Tab.Color)
        check(f"{label}: dynamic array SORT", ws.Range("H1").HasSpill and ws.Range("H2").Value == 25 and "SORT" in ws.Range("H1").Formula2, ws.Range("H1").Formula2)
        check(f"{label}: XLOOKUP / LET", ws.Range("I1").Value == 35 and ws.Range("I2").Value == 12, (ws.Range("I1").Value, ws.Range("I2").Value))
        if src_has_print:
            try:
                ps = ws.PageSetup
                check(f"{label}: print landscape + fit width + titles", ps.Orientation == 2 and ps.FitToPagesWide == 1 and ps.PrintTitleRows == "$1:$1",
                      (ps.Orientation, ps.FitToPagesWide, ps.PrintTitleRows))
                check(f"{label}: print gridlines", bool(ps.PrintGridlines))
            except Exception as e:
                print("note: PageSetup unavailable:", e)
    finally:
        wb.Close(False)


def build_openpyxl_source(path):
    from openpyxl import Workbook
    from openpyxl.chart import LineChart, BarChart, ScatterChart, Reference, Series
    from openpyxl.formatting.rule import CellIsRule, ColorScaleRule
    from openpyxl.styles import PatternFill, Font
    from openpyxl.worksheet.datavalidation import DataValidation
    from openpyxl.comments import Comment
    wb = Workbook()
    ws = wb.active
    ws.title = "P"
    ws.append(["k", "v", "w"])
    for i in range(1, 7):
        ws.append([i, i * i, 10 - i])
    lc = LineChart()
    lc.title = "Squares"
    lc.add_data(Reference(ws, min_col=2, min_row=1, max_row=7), titles_from_data=True)
    lc.set_categories(Reference(ws, min_col=1, min_row=2, max_row=7))
    ws.add_chart(lc, "E2")
    sc = ScatterChart()
    sc.title = "Scatter"
    s = Series(Reference(ws, min_col=3, min_row=2, max_row=7), Reference(ws, min_col=1, min_row=2, max_row=7), title="w")
    sc.series.append(s)
    ws.add_chart(sc, "E20")
    ws.conditional_formatting.add("B2:B7", CellIsRule(operator="lessThan", formula=["10"], fill=PatternFill(bgColor="FFC7CE", fill_type="solid"), font=Font(color="9C0006")))
    ws.conditional_formatting.add("C2:C7", ColorScaleRule(start_type="min", start_color="F8696B", end_type="max", end_color="63BE7B"))
    dv = DataValidation(type="decimal", operator="greaterThan", formula1="0", error="positive", showErrorMessage=True)
    dv.add("D2:D7")
    ws.add_data_validation(dv)
    ws["A1"].comment = Comment("header note", "py")
    wb.save(path)


def check_openpyxl_roundtrip(xl, path):
    wb = xl.Workbooks.Open(path, 0, True)
    try:
        ws = wb.Worksheets(1)
        co = ws.ChartObjects()
        check("openpyxl->QCOM-SmartDesk: 2 charts", co.Count == 2, co.Count)
        if co.Count == 2:
            types = [co.Item(1).Chart.ChartType, co.Item(2).Chart.ChartType]
            check("openpyxl->QCOM-SmartDesk: line + scatter", any(t in (4, 65) for t in types) and any(t in (-4169, 74) for t in types), types)
            check("openpyxl->QCOM-SmartDesk: line title", co.Item(1).Chart.ChartTitle.Text in ("Squares", "Scatter"))
        check("openpyxl->QCOM-SmartDesk: CF lessThan", ws.Range("B2").FormatConditions.Count == 1 and ws.Range("B2").FormatConditions(1).Operator == 6)
        check("openpyxl->QCOM-SmartDesk: CF colour scale", ws.Range("C2").FormatConditions.Count == 1 and ws.Range("C2").FormatConditions(1).Type == 3)
        v = ws.Range("D3").Validation
        check("openpyxl->QCOM-SmartDesk: decimal validation", v.Type == 2 and v.Operator == 5 and v.ErrorMessage == "positive")
        check("openpyxl->QCOM-SmartDesk: comment", ws.Range("A1").Comment is not None and "header note" in ws.Range("A1").Comment.Text())
    finally:
        wb.Close(False)


def check_openpyxl_reads(path):
    from openpyxl import load_workbook
    wb = load_workbook(path)
    ws = wb.worksheets[0]
    check("openpyxl reads QCOM-SmartDesk file: charts", len(ws._charts) == 2 or zipfile.ZipFile(path).namelist().count("xl/charts/chart2.xml") == 1)
    check("openpyxl reads QCOM-SmartDesk file: CF ranges", len(list(ws.conditional_formatting)) >= 2)
    check("openpyxl reads QCOM-SmartDesk file: validations", len(ws.data_validations.dataValidation) >= 2)
    check("openpyxl reads QCOM-SmartDesk file: autofilter", ws.auto_filter.ref == "A1:C5", ws.auto_filter.ref)
    check("openpyxl reads QCOM-SmartDesk file: hidden G", ws.column_dimensions["G"].hidden)


xl = excel()
try:
    src = P("feat_src.xlsx")
    build_excel_source(xl, src)
    check("XLSX source->QCOM-SmartDesk xlsx", conv(src, P("feat_q.xlsx")))
    check("XLSX source->QCOM-SmartDesk pdf", conv(src, P("feat_q.pdf")) and os.path.getsize(P("feat_q.pdf")) > 2000)
    check_excel_file(xl, src, "XLSX source (sanity)")
    check_excel_file(xl, P("feat_q.xlsx"), "QCOM-SmartDesk round trip")
    check_openpyxl_reads(P("feat_q.xlsx"))
    # second round trip: QCOM-SmartDesk reads its own output
    check("QCOM-SmartDesk->QCOM-SmartDesk xlsx", conv(P("feat_q.xlsx"), P("feat_q2.xlsx")))
    check_excel_file(xl, P("feat_q2.xlsx"), "QCOM-SmartDesk second round trip")
    build_openpyxl_source(P("py_src.xlsx"))
    check("openpyxl->QCOM-SmartDesk xlsx", conv(P("py_src.xlsx"), P("py_q.xlsx")))
    check_openpyxl_roundtrip(xl, P("py_q.xlsx"))
except Exception as e:
    import traceback
    traceback.print_exc()
    check("feature test", False, e)
finally:
    xl.Quit()

print(f"\n{sum(1 for _, ok in results if ok)} / {len(results)} checks passed")
sys.exit(0 if all(ok for _, ok in results) else 1)
