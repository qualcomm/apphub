// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
#include "../src/sheet/sheet.h"
#include <cstdio>
#include <cmath>

using namespace qcsd;

static void SheetFeatureTests(int& pass, int& fail);
static void SheetFeatureTests2(Workbook& wb, int& pass, int& fail);

int SheetUnitTests(int& pass, int& fail) {
  auto check = [&](bool c, const char* what) { if (c) pass++; else { fail++; printf("FAIL sheet: %s\n", what); } };
  Workbook wb;
  wb.sheets.resize(2);
  wb.sheets[0].name = L"Sheet1";
  wb.sheets[1].name = L"Data";
  auto set = [&](int sh, const wchar_t* ref, const wchar_t* v) { int r, c; ParseCellRef(ref, r, c); wb.SetInput(sh, r, c, v); };
  auto val = [&](int sh, const wchar_t* ref) { int r, c; ParseCellRef(ref, r, c); const Cell* x = wb.sheets[sh].Get(r, c); return x ? x->v : Value(); };
  set(0, L"A1", L"10"); set(0, L"A2", L"20"); set(0, L"A3", L"30.5"); set(0, L"B1", L"hello");
  set(0, L"C1", L"=SUM(A1:A3)");
  set(0, L"C2", L"=AVERAGE(A1:A3)*2");
  set(0, L"C3", L"=IF(A1>5,\"big\",\"small\")&\"!\"");
  set(0, L"C4", L"=A1/0");
  set(0, L"C5", L"=C1+Data!A1");
  set(1, L"A1", L"100");
  set(0, L"C6", L"=C6+1");
  set(0, L"C7", L"=VLOOKUP(20,A1:B3,1,FALSE)");
  set(0, L"C8", L"=COUNTIF(A1:A3,\">15\")");
  set(0, L"C9", L"=ROUND(2.345,2)");
  set(0, L"C10", L"=UPPER(B1)&LEN(B1)");
  set(0, L"C11", L"=SUM(A:A)");
  set(0, L"C12", L"=2^3+-1");
  set(0, L"C13", L"=DATE(2024,3,1)-DATE(2024,2,1)");
  wb.Recalc();
  check(val(0, L"C1").n == 60.5, "SUM");
  check(val(0, L"C2").n == 60.5 / 3 * 2, "AVERAGE");
  check(val(0, L"C3").s == L"big!", "IF/concat");
  check(val(0, L"C4").s == L"#DIV/0!", "div0");
  check(val(0, L"C5").n == 160.5, "cross-sheet");
  check(val(0, L"C6").t == Value::Err, "circular");
  check(val(0, L"C7").n == 20, "VLOOKUP");
  check(val(0, L"C8").n == 2, "COUNTIF");
  check(fabs(val(0, L"C9").n - 2.35) < 1e-12, "ROUND");
  check(val(0, L"C10").s == L"HELLO5", "UPPER/LEN");
  check(val(0, L"C11").n == 60.5, "whole column");
  check(val(0, L"C12").n == 7, "power/unary");
  check(val(0, L"C13").n == 29, "DATE");
  check(ShiftFormula(L"A1+$B$2+B$3+Sheet1!C4", 1, 1) == L"B2+$B$2+C$3+Sheet1!D5", "ShiftFormula");
  check(AdjustFormula(L"SUM(A1:A10)", true, 4, 2) == L"SUM(A1:A12)", "AdjustFormula insert");
  check(AdjustFormula(L"A5", true, 4, -1) == L"#REF!", "AdjustFormula delete");
  check(FormatValue(Value::Number(1234.5), L"#,##0.00") == L"1,234.50", "fmt thousands");
  check(FormatValue(Value::Number(0.256), L"0.0%") == L"25.6%", "fmt percent");
  check(FormatValue(Value::Number(DateSerial(2024, 1, 5)), L"yyyy-mm-dd") == L"2024-01-05", "fmt date");
  check(FormatValue(Value::Number(DateSerial(2024, 1, 5)), L"yyyy\"年\"m\"月\"d\"日\"") == L"2024年1月5日", "fmt cn date");
  check(FormatValue(Value::Number(-5), L"0.00;[Red](0.00)") == L"(5.00)", "fmt neg section");
  check(FormatValue(Value::Number(1.0 / 3), L"General") == L"0.3333333333", "general");
  check(DateSerial(1900, 3, 1) == 61, "serial");
  SheetFeatureTests(pass, fail);
  return 0;
}

// Dynamic arrays, newer functions, conditional formatting, validation, AutoFilter.
static void SheetFeatureTests(int& pass, int& fail) {
  auto check = [&](bool c, const char* what) { if (c) pass++; else { fail++; printf("FAIL sheet-feature: %s\n", what); } };
  Workbook wb;
  wb.sheets.resize(1);
  wb.sheets[0].name = L"T";
  Sheet& s = wb.sheets[0];
  auto set = [&](const wchar_t* ref, const wchar_t* v) { int r, c; ParseCellRef(ref, r, c); wb.SetInput(0, r, c, v); };
  auto val = [&](const wchar_t* ref) { int r, c; ParseCellRef(ref, r, c); const Value* x = s.ValueAt(r, c); return x ? *x : Value(); };
  auto approx = [](double a, double b, double eps = 1e-6) { return fabs(a - b) < eps; };
  const wchar_t* nums[] = {L"3", L"1", L"2", L"3", L"5"};
  const wchar_t* txt[] = {L"c", L"a", L"b", L"c", L"e"};
  for (int i = 0; i < 5; i++) { wb.SetInput(0, i, 0, nums[i]); wb.SetInput(0, i, 1, txt[i]); }
  set(L"C1", L"=SUM(E2:E4)");  // reads a spilled range produced later in evaluation order
  set(L"D1", L"=SORT(A1:A5)");
  set(L"E1", L"=UNIQUE(A1:A5)");
  set(L"F1", L"=FILTER(B1:B5,A1:A5>2)");
  set(L"G1", L"=SEQUENCE(3,2,10,5)");
  set(L"I1", L"=XLOOKUP(2,A1:A5,B1:B5)");
  set(L"I2", L"=XLOOKUP(9,A1:A5,B1:B5,\"none\")");
  set(L"I3", L"=XMATCH(5,A1:A5)");
  set(L"I4", L"=IFS(A1>5,\"x\",A1>2,\"y\")");
  set(L"I5", L"=SWITCH(B2,\"a\",1,\"b\",2,0)");
  set(L"I6", L"=MAXIFS(A1:A5,B1:B5,\"c\")");
  set(L"I7", L"=MINIFS(A1:A5,A1:A5,\">1\")");
  set(L"I8", L"=AVERAGEIFS(A1:A5,B1:B5,\"<>a\")");
  set(L"I9", L"=COUNTIFS(A1:A5,\">=2\",B1:B5,\"c\")");
  set(L"I10", L"=NETWORKDAYS(DATE(2024,1,1),DATE(2024,1,31))");
  set(L"I11", L"=EOMONTH(DATE(2024,1,15),1)");
  set(L"I12", L"=EDATE(DATE(2024,1,31),1)");
  set(L"I13", L"=DATEDIF(DATE(2020,5,10),DATE(2024,3,9),\"Y\")*10000+DATEDIF(DATE(2020,5,10),DATE(2024,3,9),\"M\")*100+DATEDIF(DATE(2020,5,10),DATE(2024,3,9),\"MD\")");
  set(L"I14", L"=PMT(0.05/12,60,10000)");
  set(L"I15", L"=FV(0.005,10,-200,-500,1)");
  set(L"I16", L"=PV(0.08/12,240,500)");
  set(L"I17", L"=NPV(0.1,-10000,3000,4200,6800)");
  set(L"I18", L"=IRR({-70000,12000,15000,18000,21000,26000})");
  set(L"I19", L"=LET(x,2,y,x*3,x+y)");
  set(L"I20", L"=TEXTBEFORE(\"a-b-c\",\"-\",2)&\"|\"&TEXTAFTER(\"a-b-c\",\"-\",-1)");
  set(L"I21", L"=CHAR(65)&CODE(\"a\")");
  set(L"I22", L"=DATEVALUE(\"2024-03-01\")");
  set(L"I23", L"=TIMEVALUE(\"6:00 PM\")");
  set(L"I24", L"=MROUND(10,3)*100+EVEN(1.5)*10+ODD(2)");
  set(L"I25", L"=SUMPRODUCT((A1:A5>2)*A1:A5)");
  set(L"I26", L"=SUM(SEQUENCE(4))");
  set(L"I27", L"=ROUNDUP(2.341,2)+ROUNDDOWN(-2.349,2)");
  set(L"I28", L"=XLOOKUP(\"b*\",B1:B5,A1:A5,,2)");
  set(L"J1", L"=SEQUENCE(2)");
  set(L"J2", L"x");
  wb.Recalc();
  check(val(L"D1").n == 1 && val(L"D2").n == 2 && val(L"D5").n == 5, "SORT spill");
  check(val(L"E4").n == 5 && val(L"E5").t == Value::Empty, "UNIQUE spill");
  check(val(L"F1").s == L"c" && val(L"F3").s == L"e" && val(L"F4").t == Value::Empty, "FILTER");
  check(val(L"G1").n == 10 && val(L"H1").n == 15 && val(L"G3").n == 30, "SEQUENCE 2D");
  check(val(L"C1").n == 8, "spilled range read before producer");
  check(val(L"I1").s == L"b" && val(L"I2").s == L"none", "XLOOKUP");
  check(val(L"I3").n == 5, "XMATCH");
  check(val(L"I4").s == L"y" && val(L"I5").n == 1, "IFS/SWITCH");
  check(val(L"I6").n == 3 && val(L"I7").n == 2 && approx(val(L"I8").n, 3.25) && val(L"I9").n == 2, "MAXIFS/MINIFS/AVERAGEIFS/COUNTIFS");
  check(val(L"I10").n == 23, "NETWORKDAYS");
  check(val(L"I11").n == DateSerial(2024, 2, 29) && val(L"I12").n == DateSerial(2024, 2, 29), "EOMONTH/EDATE");
  check(val(L"I13").n == 3 * 10000 + 45 * 100 + 28, "DATEDIF");
  check(approx(val(L"I14").n, -188.7123364, 1e-6), "PMT");
  check(approx(val(L"I15").n, 2581.403374, 1e-5), "FV");
  check(approx(val(L"I16").n, -59777.15, 0.01), "PV");
  check(approx(val(L"I17").n, 1188.44, 0.01), "NPV");
  check(approx(val(L"I18").n, 0.0866309, 1e-6), "IRR + array constant");
  check(val(L"I19").n == 8, "LET");
  check(val(L"I20").s == L"a-b|c", "TEXTBEFORE/TEXTAFTER");
  check(val(L"I21").s == L"A97", "CHAR/CODE");
  check(val(L"I22").n == DateSerial(2024, 3, 1) && approx(val(L"I23").n, 0.75), "DATEVALUE/TIMEVALUE");
  check(val(L"I24").n == 900 + 20 + 3, "MROUND/EVEN/ODD");
  check(val(L"I25").n == 11, "SUMPRODUCT with array condition");
  check(val(L"I26").n == 10, "SUM over array");
  check(approx(val(L"I27").n, 2.35 - 2.34), "ROUNDUP/ROUNDDOWN");
  check(val(L"I28").n == 2, "XLOOKUP wildcard");
  check(val(L"J1").s == L"#SPILL!", "#SPILL! when blocked");
  double d;
  check(ParseDateText(L"Jan 5, 2024", d) && d == DateSerial(2024, 1, 5), "date text en");
  check(ParseDateText(L"2024\u5E741\u67085\u65E5", d) && d == DateSerial(2024, 1, 5), "date text cn");
  check(FormulaToFile(L"XLOOKUP(1,A:A,B:B)+SORT(A1:A3)") == L"_xlfn.XLOOKUP(1,A:A,B:B)+_xlfn._xlws.SORT(A1:A3)", "FormulaToFile prefixes");
  check(FormulaToFile(L"LET(x,1,x+1)") == L"_xlfn.LET(_xlpm.x,1,_xlpm.x+1)", "FormulaToFile LET");
  check(FormulaFromFile(L"_xlfn._xlws.SORT(A1:A3)+_xlfn.LET(_xlpm.x,1,_xlpm.x)") == L"SORT(A1:A3)+LET(x,1,x)", "FormulaFromFile");
  check(FormatValue(Value::Number(1.5), L"# ?/?") == L"1 1/2" && FormatValue(Value::Number(1.0 / 3), L"# ??/??") == L"1/3" &&
            FormatValue(Value::Number(0.75), L"?/4") == L"3/4" && FormatValue(Value::Number(-2.25), L"# ?/4") == L"-2 1/4",
        "fraction formats");
  check(FormulaToFile(L"IF(A1=\"SORT(\",1,2)") == L"IF(A1=\"SORT(\",1,2)" && FormulaToFile(L"'Sheet 2'!A1+SUM(A1)") == L"'Sheet 2'!A1+SUM(A1)", "FormulaToFile leaves strings/sheets");
  check(QuoteSheetName(L"My Sheet") == L"'My Sheet'" && QuoteSheetName(L"Data") == L"Data" && QuoteSheetName(L"A1") == L"'A1'", "QuoteSheetName");
  std::vector<RangeRef> rs;
  check(ParseSqref(L"A1:B2 D4 $3:$4", rs) && rs.size() == 3 && rs[1].r1 == 3 && rs[2].c2 == kMaxCols - 1 && SqrefText(rs) == L"A1:B2 D4 3:4", "sqref");
  SheetFeatureTests2(wb, pass, fail);
}

static void SheetFeatureTests2(Workbook& wb, int& pass, int& fail) {
  auto check = [&](bool c, const char* what) { if (c) pass++; else { fail++; printf("FAIL sheet-feature: %s\n", what); } };
  Sheet& s = wb.sheets[0];
  auto set = [&](const wchar_t* ref, const wchar_t* v) { int r, c; ParseCellRef(ref, r, c); wb.SetInput(0, r, c, v); };
  auto approx = [](double a, double b, double eps = 1e-6) { return fabs(a - b) < eps; };
  const wchar_t* nums[] = {L"3", L"1", L"2", L"3", L"5"};
  // ---- conditional formatting
  auto rule = [&](int type, const wchar_t* sq) { CfRule r; r.type = type; ParseSqref(sq, r.ranges); r.style.fill = RGB(255, 0, 0); r.priority = (int)s.condFmts.size() + 1; return r; };
  CfRule r1 = rule(CFR_CELL, L"A1:A5"); r1.op = CFO_GT; r1.f1 = L"2"; s.condFmts.push_back(r1);
  CfRule r2 = rule(CFR_EXPR, L"B1:B5"); r2.f1 = L"$A1>2"; s.condFmts.push_back(r2);
  CfRule r3 = rule(CFR_TEXT, L"B1:B5"); r3.op = 0; r3.f1 = L"E"; r3.style.fill = -1; r3.style.b = true; s.condFmts.push_back(r3);
  CfRule r4 = rule(CFR_DUP, L"K1:K5"); s.condFmts.push_back(r4);
  CfRule r5 = rule(CFR_SCALE, L"L1:L5"); r5.colors[0] = RGB(0, 0, 0); r5.colors[1] = RGB(255, 255, 255); s.condFmts.push_back(r5);
  CfRule r6 = rule(CFR_BAR, L"L1:L5"); s.condFmts.push_back(r6);
  CfRule r7 = rule(CFR_TOP, L"L1:L5"); r7.rank = 1; s.condFmts.push_back(r7);
  CfRule r8 = rule(CFR_CELL, L"M1"); r8.op = CFO_BETWEEN; r8.f1 = L"1"; r8.f2 = L"3"; s.condFmts.push_back(r8);
  for (int i = 0; i < 5; i++) { wb.SetInput(0, i, 10, nums[i]); wb.SetInput(0, i, 11, std::to_wstring(i * 10)); }
  set(L"M1", L"3");
  wb.Recalc();
  CfResult cr;
  auto cf = [&](const wchar_t* ref) { int r, c; ParseCellRef(ref, r, c); return wb.EvalCf(0, r, c, cr); };
  check(cf(L"A1") && cr.style.fill == RGB(255, 0, 0) && !cf(L"A2"), "CF cell value");
  check(cf(L"B1") && !cf(L"B2"), "CF expression relative");
  check(cf(L"B5") && cr.style.b, "CF text contains");
  check(cf(L"K1") && !cf(L"K3"), "CF duplicates");
  check(cf(L"L1") && cr.scaleColor == (int)RGB(0, 0, 0) && approx(cr.bar, 0.1), "CF scale/bar min");
  check(cf(L"L5") && cr.scaleColor == (int)RGB(255, 255, 255) && cr.bar == 1 && cr.style.fill == RGB(255, 0, 0), "CF scale/bar/top max");
  check(cf(L"M1"), "CF between");
  // ---- data validation
  Validation v1; v1.type = DV_WHOLE; v1.op = CFO_BETWEEN; v1.f1 = L"1"; v1.f2 = L"10"; ParseSqref(L"N1", v1.ranges); s.validations.push_back(v1);
  Validation v2; v2.type = DV_LIST; v2.f1 = L"\"x,y\""; ParseSqref(L"N2", v2.ranges); s.validations.push_back(v2);
  Validation v3; v3.type = DV_LIST; v3.f1 = L"$A$1:$A$5"; ParseSqref(L"N3", v3.ranges); s.validations.push_back(v3);
  Validation v4; v4.type = DV_TEXTLEN; v4.op = CFO_LE; v4.f1 = L"3"; v4.error = L"too long"; ParseSqref(L"N4", v4.ranges); s.validations.push_back(v4);
  auto ok = [&](const wchar_t* ref, const wchar_t* in) { int r, c; ParseCellRef(ref, r, c); return wb.CheckValidation(0, r, c, in, nullptr); };
  check(ok(L"N1", L"5") && !ok(L"N1", L"11") && !ok(L"N1", L"2.5") && !ok(L"N1", L"abc"), "DV whole between");
  check(ok(L"N2", L"Y") && !ok(L"N2", L"z"), "DV list literal");
  check(ok(L"N3", L"5") && !ok(L"N3", L"4"), "DV list range");
  std::wstring msg;
  check(!wb.CheckValidation(0, 3, 13, L"abcd", &msg) && msg == L"too long" && ok(L"N4", L"abc"), "DV text length + message");
  // ---- AutoFilter
  s.filter.on = true;
  ParseRange(L"A1:B5", s.filter.ref.r1, s.filter.ref.c1, s.filter.ref.r2, s.filter.ref.c2);
  FilterCol fc; fc.col = 1; fc.kind = 1; fc.values = {L"C"};
  s.filter.cols = {fc};
  wb.ApplyFilter(0);
  check(s.hidRows == std::set<int>({1, 2, 4}), "filter by values");
  FilterCol f2; f2.col = 0; f2.kind = 2; f2.op1 = CFO_GT; f2.v1 = L"2";
  s.filter.cols = {f2};
  wb.ApplyFilter(0);
  check(s.hidRows == std::set<int>({1, 2}) && s.RowH(1) == 0 && s.RowH(3) > 0, "filter by condition");
  FilterCol f3; f3.col = 1; f3.kind = 2; f3.op1 = CFO_EQ; f3.v1 = L"*b*"; f3.op2 = CFO_EQ; f3.v2 = L"e"; f3.andOp = false;
  s.filter.cols = {f3};
  wb.ApplyFilter(0);
  check(s.hidRows == std::set<int>({1, 3}), "filter wildcard OR");
  s.filter.on = false;
  s.hidRows.clear();
  // ---- geometry
  s.colW[1] = 100;
  s.hidCols.insert(2);
  check(s.ColPos(3) == 64 + 100 && s.ColW(2) == 0 && s.RawColW(2) == 64, "column positions with hidden");
  Chart ch;
  s.SetChartPos(ch, 64 + 100 + 10, 45);
  check(ch.col == 3 && ch.dx == 10 && ch.row == 2 && ch.dy == 5, "chart anchor");
}
