# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
# Runs every automated test against one build. usage: sh tests/run_all.sh <arch> [suite...]
# Needs a reference office suite (word processor, spreadsheet, presentation) + Python with pywin32, Pillow, pypdf.
A=${1:-arm64}; shift
E=build/$A/QCOM-SmartDesk.exe; W=tests/run_$A
SUITES=${*:-"unit compat sheet sheetui writer writerui slides pdf pdfui pdffeat pdfuifeat legacy services"}
mkdir -p $W
for s in $SUITES; do
  echo "## $s"
  case $s in
    unit) powershell -ExecutionPolicy Bypass -File tests/run_tests.ps1 2>&1 | grep -E "passed|FAIL|error" ;;
    compat) python -W ignore tests/compat_test.py $E $W/compat 2>&1 | grep -E "^FAIL|checks passed" ;;
    sheet) python -W ignore tests/sheet_feature_test.py $E $W/sheet 2>&1 | grep -E "^FAIL|checks passed" ;;
    sheetui) python -W ignore tests/sheet_ui_test.py $E $W/sheetui 2>&1 | grep -E "^FAIL|checks passed" ;;
    writer) [ -f tests/writer_feature_test.py ] && python -W ignore tests/writer_feature_test.py $E $W/writer 2>&1 | grep -E "^FAIL|passed" ;;
    writerui) [ -f tests/writer_ui_test.py ] && python -W ignore tests/writer_ui_test.py $E $W/writerui 2>&1 | grep -E "^FAIL|passed" ;;
    slides) [ -f tests/slides_feature_test.py ] && python -W ignore tests/slides_feature_test.py $E $W/slides 2>&1 | grep -E "^FAIL|passed" ;;
    pdf) python -W ignore tests/pdf_edit_test.py $E tests/pdfedit 2>&1 | grep -E "^FAIL|checks passed" ;;
    pdfui) python -W ignore tests/pdf_ui_test.py $E tests/pdfedit/word.pdf $W/pdfui 2>&1 | grep -E "^FAIL|checks passed" ;;
    pdffeat) python -W ignore tests/pdf_feature_test.py $E tests/pdfedit 2>&1 | grep -E "^FAIL|passed" ;;
    pdfuifeat) python -W ignore tests/pdf_ui_feature_test.py $E tests/pdfedit $W/pdfuifeat 2>&1 | grep -E "^FAIL|passed" ;;
    legacy) python -W ignore tests/legacy_feature_test.py $E $W/legacy 2>&1 | grep -E "^FAIL|checks passed" ;;
    services) python -W ignore tests/services_feature_test.py $E $W/services 2>&1 | grep -E "^FAIL|checks passed" ;;
  esac
done
