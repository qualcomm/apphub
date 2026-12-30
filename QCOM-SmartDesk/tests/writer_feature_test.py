# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""Writer feature test against the reference word processor (needs it + pywin32 + pypdf).

The reference app creates a document with headers/footers (PAGE / NUMPAGES, different first page), a TOC,
footnotes, comments, tracked changes and two columns. QCOM-SmartDesk converts it (docx -> docx / pdf);
the QCOM-SmartDesk file is opened in the reference app again and every feature is checked; the PDF text is checked
for page numbers, header text and footnotes.
usage: python tests/writer_feature_test.py <QCOM-SmartDesk.exe> <work_dir>
"""
import os, sys, subprocess, time, zipfile, re
import win32com.client as win32

exe, work = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
os.makedirs(work, exist_ok=True)
TAG = str(os.getpid())
P = lambda n: os.path.join(work, n.replace(".", "_" + TAG + ".", 1))  # unique names: the app may still hold old files
results = []


def check(name, ok, info=""):
    results.append((name, bool(ok)))
    print(("PASS " if ok else "FAIL ") + name + ("  " + str(info) if info else ""), flush=True)


def conv(src, dst):
    if os.path.exists(dst):
        os.remove(dst)
    r = subprocess.run([exe, "--convert", src, dst], capture_output=True, timeout=180)
    return r.returncode == 0 and os.path.exists(dst)


def word_app():
    for attempt in range(2):
        try:
            w = win32.DispatchEx("Word.Application")
            w.Visible = False
            w.DisplayAlerts = 0
            return w
        except Exception:
            if attempt:
                raise
            time.sleep(3)


def pdf_text(path):
    from pypdf import PdfReader
    r = PdfReader(path)
    return [p.extract_text() or "" for p in r.pages]


def build_source(word, path):
    if os.path.exists(path):
        os.remove(path)
    d = word.Documents.Add()
    sel = word.Selection
    rng = d.Content
    # body: 3 headings, text, footnotes, a comment and a tracked change
    paras = [("Heading 1", "Introduction"), (None, "First paragraph with a note."), ("Heading 2", "Details"),
             (None, "Second paragraph mentions qcom-smartdesk and more text."), ("Heading 1", "Conclusion"), (None, "Last words here.")]
    for style, text in paras:
        sel.Style = d.Styles(-2 if style == "Heading 1" else -3 if style == "Heading 2" else -1)
        sel.TypeText(text)
        sel.TypeParagraph()
    # page break before Conclusion so the TOC has different page numbers
    concl = d.Paragraphs(5).Range
    concl.InsertBefore("")
    r = d.Paragraphs(5).Range
    r.Collapse(1)
    r.InsertBreak(7)
    # footnotes
    p2 = d.Paragraphs(2).Range
    p2.MoveEnd(1, -2)
    p2.Collapse(0)
    d.Footnotes.Add(Range=p2).Range.Text = "Footnote from DOCX."
    p4 = d.Paragraphs(4).Range
    p4.MoveEnd(1, -1)
    p4.Collapse(0)
    d.Footnotes.Add(Range=p4).Range.Text = "Second note."
    # comment on "qcom-smartdesk"
    f = d.Content
    f.Find.Execute("qcom-smartdesk")
    d.Comments.Add(f, "Check this name")
    # header / footer with fields, different first page
    sec = d.Sections(1)
    sec.PageSetup.DifferentFirstPageHeaderFooter = True
    h = sec.Headers(1).Range
    h.Text = "Running header "
    h.Collapse(0)
    h.Fields.Add(h, 33)  # wdFieldPage
    fr = sec.Footers(1).Range
    fr.Text = "Page "
    fr.Collapse(0)
    fr.Fields.Add(fr, 33)
    fr = sec.Footers(1).Range
    fr.Collapse(0)
    fr.InsertAfter(" of ")
    fr = sec.Footers(1).Range
    fr.Collapse(0)
    fr.Fields.Add(fr, 26)  # wdFieldNumPages
    sec.Headers(2).Range.Text = "First page header"  # wdHeaderFooterFirstPage
    # TOC at the top
    top = d.Range(0, 0)
    top.InsertParagraphBefore()
    top = d.Range(0, 0)
    d.TablesOfContents.Add(top, True, 1, 3)
    # tracked change: insertion + deletion in the last paragraph
    d.TrackRevisions = True
    last = d.Paragraphs(d.Paragraphs.Count - 1).Range
    last.Collapse(1)
    last.InsertAfter("Inserted text. ")
    lw = d.Content
    lw.Find.Execute("words")
    lw.Delete()
    d.TrackRevisions = False
    d.SaveAs2(path, 16)
    d.Close(False)


def main():
    word = word_app()
    try:
        src = P("wf_src.docx")
        build_source(word, src)
        check("DOCX source created", os.path.exists(src))
        out = P("wf_q.docx")
        check("QCOM-SmartDesk converts docx -> docx", conv(src, out))
        z = zipfile.ZipFile(out)
        names = z.namelist()
        doc = z.read("word/document.xml").decode("utf-8")
        check("  footnotes.xml written", "word/footnotes.xml" in names)
        check("  comments.xml written", "word/comments.xml" in names)
        check("  header parts written", any(n.startswith("word/header") for n in names) and any(n.startswith("word/footer") for n in names))
        check("  TOC field written", 'TOC \\o' in doc, re.findall(r"TOC[^<]*", doc)[:1])
        check("  w:ins / w:del written", "<w:ins " in doc and "<w:del " in doc)
        d = word.Documents.Open(out, False, True, False)
        try:
            sec = d.Sections(1)
            ht = sec.Headers(1).Range.Text
            check("DOCX: header text kept", "Running header" in ht, repr(ht))
            check("DOCX: header PAGE field", any(f.Type == 33 for f in sec.Headers(1).Range.Fields), [f.Type for f in sec.Headers(1).Range.Fields])
            ft = sec.Footers(1).Range
            check("DOCX: footer PAGE+NUMPAGES fields", sorted(f.Type for f in ft.Fields) == [26, 33], [f.Type for f in ft.Fields])
            check("DOCX: different first page", bool(sec.PageSetup.DifferentFirstPageHeaderFooter))
            check("DOCX: first page header", "First page header" in sec.Headers(2).Range.Text, repr(sec.Headers(2).Range.Text))
            check("DOCX: footnotes", d.Footnotes.Count == 2 and "Footnote from DOCX" in d.Footnotes(1).Range.Text,
                  [d.Footnotes(i + 1).Range.Text for i in range(d.Footnotes.Count)])
            check("DOCX: comment", d.Comments.Count == 1 and "Check this name" in d.Comments(1).Range.Text and d.Comments(1).Scope.Text == "qcom-smartdesk",
                  [(c.Range.Text, c.Scope.Text) for c in d.Comments])
            kinds = sorted(r.Type for r in d.Revisions)
            check("DOCX: tracked insertion + deletion", 1 in kinds and 2 in kinds, [(r.Type, r.Range.Text) for r in d.Revisions])
            check("DOCX: TOC recognised", d.TablesOfContents.Count == 1, d.TablesOfContents.Count)
            if d.TablesOfContents.Count:
                toc = d.TablesOfContents(1)
                toc.Update()
                check("  TOC updates in DOCX", "Conclusion" in toc.Range.Text and "Details" in toc.Range.Text, repr(toc.Range.Text[:120]))
        finally:
            d.Close(False)
        pdf = P("wf_q.pdf")
        check("QCOM-SmartDesk converts docx -> pdf", conv(src, pdf))
        pages = pdf_text(pdf)
        allt = "\n".join(pages)
        check("PDF: first page header on page 1", "First page header" in pages[0], pages[0][:200])
        check("PDF: running header with page number on page 2", len(pages) > 1 and re.search(r"Running header\s*2", pages[1]) is not None, pages[1][:200] if len(pages) > 1 else "")
        n = len(pages)
        # page 1 uses the (empty) first-page footer, as the reference app does
        check("PDF: footer Page X of N", n > 1 and all(re.search(r"Page\s*%d\s*of\s*%d" % (i + 1, n), pages[i]) for i in range(1, n)) and "Page 1 of" not in pages[0], [p[-60:] for p in pages])
        check("PDF: footnote text at page bottom", "Footnote from DOCX." in allt and "Second note." in allt)
        check("PDF: TOC entries", "Introduction" in pages[0] and "Conclusion" in pages[0])
        # RTF export for other applications keeps footnotes, header/footer fields
        rtf = P("wf_q.rtf")
        check("QCOM-SmartDesk converts docx -> rtf", conv(src, rtf))
        raw = open(rtf, "rb").read().decode("latin-1")
        check("  RTF has no internal qcsd: links", "qcsd:" not in raw)
        d = word.Documents.Open(rtf, False, True, False)
        try:
            check("reference app reads DOCX: RTF footnotes", d.Footnotes.Count == 2 and "Second note." in d.Footnotes(2).Range.Text, d.Footnotes.Count)
            check("reference app reads DOCX: RTF header/footer", "Running header" in d.Sections(1).Headers(1).Range.Text and
                  sorted(f.Type for f in d.Sections(1).Footers(1).Range.Fields) == [26, 33], d.Sections(1).Headers(1).Range.Text)
        finally:
            d.Close(False)
        # columns: DOCX -> QCOM-SmartDesk -> DOCX
        d = word.Documents.Add()
        d.Content.Text = ("Column text " * 400)
        d.PageSetup.TextColumns.SetCount(2)
        d.SaveAs2(P("wf_cols.docx"), 16)
        d.Close(False)
        check("QCOM-SmartDesk converts columns doc", conv(P("wf_cols.docx"), P("wf_cols_q.docx")))
        d = word.Documents.Open(P("wf_cols_q.docx"), False, True, False)
        check("DOCX: two columns kept", d.PageSetup.TextColumns.Count == 2, d.PageSetup.TextColumns.Count)
        d.Close(False)
    finally:
        word.Quit()
    print(f"\n{sum(1 for _, ok in results if ok)} / {len(results)} checks passed")
    return 0 if all(ok for _, ok in results) else 1


if __name__ == "__main__":
    sys.exit(main())
