# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""PDF feature test (Acrobat-like features) driven through QCOM-SmartDesk --pdf-edit, verified with
independent PDF implementations: pypdf (strict parser, decryption, form fields, metadata) and
PDFium via pypdfium2 (the Chromium PDF engine: rendering incl. annotations / form widgets,
text, passwords), plus the Windows PDF engine (QCOM-SmartDesk --convert).

 A. text extraction (vs pypdf and PDFium)      F. encryption AES-256 / AES-128 / RC4 (both ways)
 B. find (positions vs PDFium)                  G. document properties
 C. outline / bookmarks                         H. compress / optimize on save
 D. annotations (create, edit, delete, flatten) I. edit existing text (replace a run)
 E. form filling (text, check, radio, combo, list)

usage: python tests/pdf_feature_test.py <QCOM-SmartDesk.exe> <dir with word.pdf, excel.pdf, ppt.pdf>
"""
import os, re, subprocess, sys, warnings
from collections import Counter
from PIL import Image, ImageChops
import pypdf
from pypdf.generic import NameObject
import pypdfium2 as pdfium

warnings.filterwarnings("ignore", category=DeprecationWarning)
exe, src = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
work = os.path.join(src, "feature_out")
os.makedirs(work, exist_ok=True)
results = []


def check(name, ok, info=""):
    results.append(bool(ok))
    print(("PASS " if ok else "FAIL ") + name + (f"  {info}" if info != "" else ""))
    return ok


def W(name):
    return os.path.join(work, name)


def run(*args):
    quiet = "--quiet-fail" in args
    args = [a for a in args if a != "--quiet-fail"]
    r = subprocess.run([exe, *args], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=300)
    if r.returncode and not quiet:
        print("   ", (r.stderr or r.stdout).strip()[:300])
    return r.returncode


def edit(inp, out, *ops):
    return run("--pdf-edit", inp, out, *ops) == 0


def dump(inp, kind, *pre):
    f = W("dump.txt")
    if os.path.exists(f):
        os.remove(f)
    if run("--pdf-edit", inp, W("dump_out.pdf"), *pre, f"dump-{kind}:{f}") != 0:
        return None
    return open(f, encoding="utf-8").read()


def render_q(pdf, tag):
    for f in os.listdir(work):
        if f.startswith(tag + "_") and f.endswith(".png"):
            os.remove(W(f))
    if run("--convert", pdf, W(tag + "_%d.png")) != 0:
        return []
    out, i = [], 1
    while os.path.exists(W(f"{tag}_{i}.png")):
        out.append(Image.open(W(f"{tag}_{i}.png")).convert("RGB"))
        i += 1
    return out


def render_p(pdf, page=0, password=None, scale=2):
    doc = pdfium.PdfDocument(pdf, password=password)
    try:
        doc.init_forms()
        pg = doc[page]
        im = pg.render(scale=scale, may_draw_forms=True, draw_annots=True).to_pil().convert("RGB")
        pg.close()
        return im
    finally:
        doc.close()


def pdfium_text(pdf, password=None):
    doc = pdfium.PdfDocument(pdf, password=password)
    try:
        out = []
        for i in range(len(doc)):
            tp = doc[i].get_textpage()
            out.append(tp.get_text_range())
            tp.close()
        return out
    finally:
        doc.close()


def region(im, x, y, w, h, page_w=612.0):
    s = im.size[0] / page_w
    return im.crop((int(x * s), int(y * s), int((x + w) * s) + 1, int((y + h) * s) + 1))


def count(im, pred):
    return sum(1 for p in im.getdata() if pred(p))


def words(s):
    return [w for w in re.split(r"\s+", s) if w]


def diff(a, b):
    if a.size != b.size:
        return 1e9
    h = ImageChops.difference(a, b).convert("L").histogram()
    return sum(h[40:]) / (a.size[0] * a.size[1])


word, excel, ppt = (os.path.join(src, n) for n in ("word.pdf", "excel.pdf", "ppt.pdf"))

# ---------------------------------------------------------------- A. text extraction
for f in (word, excel, ppt):
    q = dump(f, "text")
    pages = [p for p in re.split(r"=== page \d+ ===\n", q or "") if p != ""] if q else []
    ref = [p.extract_text() or "" for p in pypdf.PdfReader(f).pages]
    pdi = pdfium_text(f)
    ok = len(pages) == len(ref)
    worst = 1.0
    for qp, rp, dp in zip(pages, ref, pdi):
        qw, rw, dw = Counter(words(qp)), Counter(words(rp)), Counter(words(dp))
        for other in (rw, dw):
            common = sum((qw & other).values())
            worst = min(worst, common / max(1, sum(other.values())), common / max(1, sum(qw.values())))
    check(f"A text extraction {os.path.basename(f)} matches pypdf and PDFium", ok and worst >= 0.85, f"pages {len(pages)}/{len(ref)}, word overlap {worst:.2f}")
q = dump(word, "text") or ""
check("A text: CJK + Latin in reading order", "Test 标题" in q and "中文内容" in q and q.index("Heading One") < q.index("bullet one"))

# ---------------------------------------------------------------- B. find
f = W("find.txt")
run("--pdf-edit", word, W("dump_out.pdf"), f"dump-find:bullet:{f}")
lines = [l.split("\t") for l in open(f, encoding="utf-8").read().strip().split("\n") if l]
check("B find 'bullet' finds both bullets on page 1", len(lines) == 2 and all(l[0] == "1" for l in lines), lines)
doc = pdfium.PdfDocument(word)
tp = doc[0].get_textpage()
srch = tp.search("bullet", match_case=False)
pboxes = []
while True:
    r = srch.get_next()
    if not r:
        break
    i, n = r
    x0, y0, x1, y1 = tp.get_charbox(i)
    pboxes.append((x0, 792 - y1))
srch.close()
tp.close()
doc.close()
okpos = len(pboxes) == len(lines)
for l, pb in zip(lines, pboxes):
    x0, y0, x1, y1 = map(float, l[1].split(","))
    okpos = okpos and abs(x0 - pb[0]) < 2.5 and y0 - 3 < pb[1] < y1
check("B find: hit positions agree with PDFium character boxes", okpos, (lines, pboxes))

# ---------------------------------------------------------------- C. outline
w = pypdf.PdfWriter(clone_from=word)
top = w.add_outline_item(title="Chapter 1 第一章", page_number=0)
w.add_outline_item(title="Section 1.1", page_number=0, parent=top)
w.add_outline_item(title="Chapter 2", page_number=1)
w.write(W("outline.pdf"))
q = dump(W("outline.pdf"), "outline") or ""
check("C outline read (titles, levels, target pages)", q.strip().split("\n") == ["0\tChapter 1 第一章\t1", "1\tSection 1.1\t1", "0\tChapter 2\t2"], q)
edit(W("outline.pdf"), W("outline_rt.pdf"), "rotate:2:90")
ro = pypdf.PdfReader(W("outline_rt.pdf"))
flat_ol = []
def _walk(items):
    for it in items:
        if isinstance(it, list):
            _walk(it)
        else:
            flat_ol.append((it.title, ro.get_destination_page_number(it)))
_walk(ro.outline)
check("C outline survives editing (pypdf)", flat_ol == [("Chapter 1 第一章", 0), ("Section 1.1", 0), ("Chapter 2", 1)], flat_ol)

# ---------------------------------------------------------------- D. annotations
ann_ops = ["a-highlight:1:Heading One", "a-underline:1:bullet one", "a-strikeout:1:number two:FF0000", "a-squiggly:1:Centered",
           "a-note:1:400:100:Note text 中文", "a-square:1:300:400:120:60:0000FF:3", "a-circle:1:300:480:120:60:00A000:2",
           "a-ink:1:50,600;100,650;150,600|60,700;160,700:800080:2", "a-text:1:300:600:16:C00000:Text box 文本框"]
ok = edit(word, W("annots.pdf"), *ann_ops)
check("D annotations created", ok)
lst = [l.split("\t") for l in (dump(W("annots.pdf"), "annots") or "").strip().split("\n") if l]
kinds = [l[1] for l in lst]
check("D annotations listed back by QCOM-SmartDesk", kinds == ["Highlight", "Underline", "StrikeOut", "Squiggly", "Text", "Square", "Circle", "Ink", "FreeText"], kinds)
r = pypdf.PdfReader(W("annots.pdf"), strict=True)
pa = [a.get_object() for a in r.pages[0]["/Annots"]]
subs = [a["/Subtype"] for a in pa]
check("D pypdf (strict) reads the annotation dictionaries", subs.count("/Popup") == 1 and len(subs) == 10, subs)
check("D every comment has an appearance stream, author and date", all("/AP" in a and "/T" in a and "/M" in a for a in pa if a["/Subtype"] != "/Popup"))
check("D markup QuadPoints present", all(len(a["/QuadPoints"]) % 8 == 0 and len(a["/QuadPoints"]) >= 8 for a in pa if a["/Subtype"] in ("/Highlight", "/Underline", "/StrikeOut", "/Squiggly")))
check("D contents (Unicode)", any(a.get("/Contents") == "Note text 中文" for a in pa) and any(a.get("/Contents") == "Text box 文本框" for a in pa))
base_p, ann_p = render_p(word), render_p(W("annots.pdf"))
base_q, ann_q = render_q(word, "base")[0], render_q(W("annots.pdf"), "annq")[0]
want = {"Highlight": (255, 225, 0), "Underline": (0, 150, 60), "StrikeOut": (255, 0, 0), "Squiggly": (220, 0, 0), "Text": (255, 210, 0),
        "Square": (0, 0, 255), "Circle": (0, 160, 0), "Ink": (128, 0, 128), "FreeText": (192, 0, 0)}
for l in lst:
    x, y, ww, hh = map(float, l[4].split(","))
    c = want[l[1]]
    near = lambda p, c=c: all(abs(p[k] - c[k]) <= 12 for k in range(3))
    cp, cb = count(region(ann_p, x, y, ww, hh), near), count(region(base_p, x, y, ww, hh), near)
    cq = count(region(ann_q, x, y, ww, hh), near)
    check(f"D {l[1]} rendered by PDFium" + ("" if l[1] == "Text" else " and the Windows engine"), cp > 20 and cb == 0 and (l[1] == "Text" or cq > 40), (cp, cq, cb))
# annotations made by another program are read
w = pypdf.PdfWriter(clone_from=word)
from pypdf.annotations import FreeText, Text as PText
w.add_annotation(0, FreeText(text="Made by pypdf", rect=(50, 50, 200, 80)))
w.add_annotation(0, PText(text="pypdf note", rect=(300, 50, 320, 70)))
w.write(W("foreign.pdf"))
fl = dump(W("foreign.pdf"), "annots") or ""
check("D foreign annotations are listed", "Made by pypdf" in fl and "pypdf note" in fl, fl.strip())
# edit operations
edit(W("annots.pdf"), W("annots_ed.pdf"), "a-move:1:6:10:20", "a-contents:1:5:Changed note", "a-color:1:7:FF8800", "a-delete:1:1")
l2 = [l.split("\t") for l in (dump(W("annots_ed.pdf"), "annots") or "").strip().split("\n") if l]
k2 = [l[1] for l in l2]
sq = next((l for l in l2 if l[1] == "Square"), None)
check("D delete removes the comment", k2 == kinds[1:], k2)
check("D move shifts the rectangle by (10, 20)", sq and [float(v) for v in sq[4].split(",")][:2] == [310.0, 420.0], sq)
check("D contents edited", any(l[1] == "Text" and l[2] == "Changed note" for l in l2))
check("D color changed", any(l[1] == "Circle" and l[5] == "FF8800" for l in l2))
ed_p = render_p(W("annots_ed.pdf"))
orange = lambda p: abs(p[0] - 255) < 12 and abs(p[1] - 136) < 14 and p[2] < 20
check("D recolored oval rendered by PDFium", count(region(ed_p, 300, 480, 120, 60), orange) > 50)
blue = lambda p: p[2] > 230 and p[0] < 20 and p[1] < 20
check("D moved square rendered at the new place", count(region(ed_p, 300, 400, 6, 15), blue) == 0 and count(region(ed_p, 418, 470, 15, 10), blue) > 10)
r = pypdf.PdfReader(W("annots_ed.pdf"), strict=True)
check("D deleting a note removes its pop-up too", sum(1 for a in r.pages[0]["/Annots"] if a.get_object()["/Subtype"] == "/Popup") == 1 and edit(W("annots_ed.pdf"), W("annots_ed2.pdf"), "a-delete:1:4") and
      sum(1 for a in pypdf.PdfReader(W("annots_ed2.pdf")).pages[0]["/Annots"] if a.get_object()["/Subtype"] == "/Popup") == 0)
# flatten
edit(W("annots.pdf"), W("flat.pdf"), "flatten-annots")
r = pypdf.PdfReader(W("flat.pdf"), strict=True)
flat_q = render_q(W("flat.pdf"), "flat")[0]
check("D flatten: no annotations left", "/Annots" not in r.pages[0] or len(r.pages[0]["/Annots"]) == 0)
check("D flatten: appearance kept in the page content", count(region(flat_q, 300, 400, 120, 60), lambda p: p[2] > 230 and p[0] < 20) > 200 and count(region(flat_q, 400, 100, 20, 20), lambda p: p[0] > 240 and p[1] > 190 and p[2] < 30) > 50)

# ---------------------------------------------------------------- E. forms
def make_form(path):
    objs = {
        1: b"<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [5 0 R 6 0 R 7 0 R 8 0 R 11 0 R 12 0 R 13 0 R] /DR << /Font << /Helv 4 0 R >> >> /DA (/Helv 0 Tf 0 g) >> >>",
        2: b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        3: b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 14 0 R /Resources << /Font << /F1 4 0 R >> >> /Annots [5 0 R 6 0 R 7 0 R 9 0 R 10 0 R 11 0 R 12 0 R 13 0 R] >>",
        4: b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>",
        5: b"<< /Type /Annot /Subtype /Widget /FT /Tx /T (name) /Rect [150 700 400 722] /F 4 /DA (/Helv 12 Tf 0 0 1 rg) /MK << /BC [0 0 0] /BG [1 1 1] >> /P 3 0 R >>",
        6: b"<< /Type /Annot /Subtype /Widget /FT /Tx /T (comments) /Ff 4096 /Rect [150 560 450 680] /F 4 /DA (/Helv 10 Tf 0 g) /MK << /BC [0 0 0] >> /P 3 0 R >>",
        7: b"<< /Type /Annot /Subtype /Widget /FT /Btn /T (agree) /Rect [150 520 166 536] /F 4 /V /Off /AS /Off /MK << /BC [0 0 0] >> /AP << /N << /Yes 15 0 R /Off 16 0 R >> >> /P 3 0 R >>",
        8: b"<< /FT /Btn /Ff 49152 /T (color) /Kids [9 0 R 10 0 R] >>",
        9: b"<< /Type /Annot /Subtype /Widget /Parent 8 0 R /Rect [150 480 166 496] /F 4 /MK << /BC [0 0 0] >> /AP << /N << /red 17 0 R /Off 16 0 R >> >> /AS /Off /P 3 0 R >>",
        10: b"<< /Type /Annot /Subtype /Widget /Parent 8 0 R /Rect [200 480 216 496] /F 4 /MK << /BC [0 0 0] >> /AP << /N << /blue 17 0 R /Off 16 0 R >> >> /AS /Off /P 3 0 R >>",
        11: b"<< /Type /Annot /Subtype /Widget /FT /Ch /Ff 131072 /T (country) /Opt [(China) (France) [(de) (Germany)]] /Rect [150 440 300 460] /F 4 /DA (/Helv 11 Tf 0 g) /MK << /BC [0 0 0] >> /P 3 0 R >>",
        12: b"<< /Type /Annot /Subtype /Widget /FT /Ch /T (fruit) /Opt [(Apple) (Banana) (Cherry)] /Rect [150 360 300 420] /F 4 /DA (/Helv 11 Tf 0 g) /MK << /BC [0 0 0] >> /P 3 0 R >>",
        13: b"<< /Type /Annot /Subtype /Widget /FT /Tx /T (cn) /Rect [150 320 400 342] /F 4 /DA (/Helv 12 Tf 0 g) /MK << /BC [0 0 0] >> /P 3 0 R >>",
    }
    content = b"BT /F1 12 Tf 50 705 Td (Name:) Tj 0 -60 Td (Comments:) Tj 0 -105 Td (Agree:) Tj 0 -40 Td (Color:) Tj 0 -40 Td (Country:) Tj 0 -60 Td (Fruit:) Tj 0 -60 Td (Chinese:) Tj ET"
    objs[14] = b"<< /Length %d >>\nstream\n" % len(content) + content + b"\nendstream"
    ck, dot = b"0 0 0 RG 1 w 2 8 m 6 3 l 14 13 l S", b"0 0 0 rg 4 4 8 8 re f"
    objs[15] = b"<< /Type /XObject /Subtype /Form /BBox [0 0 16 16] /Length %d >>\nstream\n" % len(ck) + ck + b"\nendstream"
    objs[16] = b"<< /Type /XObject /Subtype /Form /BBox [0 0 16 16] /Length 0 >>\nstream\n\nendstream"
    objs[17] = b"<< /Type /XObject /Subtype /Form /BBox [0 0 16 16] /Length %d >>\nstream\n" % len(dot) + dot + b"\nendstream"
    out, offs = b"%PDF-1.7\n", {}
    for n in sorted(objs):
        offs[n] = len(out)
        out += b"%d 0 obj\n" % n + objs[n] + b"\nendobj\n"
    x, N = len(out), max(objs) + 1
    out += b"xref\n0 %d\n0000000000 65535 f \n" % N + b"".join(b"%010d 00000 n \n" % offs[n] for n in range(1, N))
    out += b"trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (N, x)
    open(path, "wb").write(out)


make_form(W("form.pdf"))
fields0 = dump(W("form.pdf"), "fields") or ""
check("E form fields listed (names, types)", [l.split("\t")[:2] for l in fields0.strip().split("\n")] ==
      [["name", "Tx"], ["comments", "Tx"], ["agree", "Btn"], ["color", "Btn"], ["country", "Ch"], ["fruit", "Ch"], ["cn", "Tx"]], fields0)
values = {"name": "John Smith", "comments": "Line one of a long comment that should wrap onto the next line.\nSecond paragraph", "agree": "Yes",
          "color": "blue", "country": "de", "fruit": "Banana", "cn": "中文姓名 Zhang"}
ok = edit(W("form.pdf"), W("form_filled.pdf"), *[f"fill:{k}:{v}" for k, v in values.items()])
r = pypdf.PdfReader(W("form_filled.pdf"), strict=True)
got = {k: v.get("/V") for k, v in r.get_fields().items()}
exp = dict(values, agree="/Yes", color="/blue")
check("E filled values read by pypdf", ok and got == exp, got)
check("E radio / check box appearance states", [a.get_object().get("/AS") for a in r.pages[0]["/Annots"]][2:5] == ["/Yes", "/Off", "/blue"])
fp0, fp1 = render_p(W("form.pdf")), render_p(W("form_filled.pdf"))
fq1 = render_q(W("form_filled.pdf"), "formq")[0]
dark = lambda p: max(p) < 110
blue_t = lambda p: p[2] > 150 and p[0] < 90 and p[1] < 90
hl = lambda p: abs(p[0] - 153) < 12 and abs(p[1] - 191) < 12 and abs(p[2] - 219) < 12
areas = {"text field (blue)": ((152, 702, 248, 18), blue_t), "multi-line text": ((152, 562, 296, 116), dark), "check box": ((151, 521, 14, 14), dark),
         "radio button": ((201, 481, 14, 14), dark), "combo box": ((152, 442, 146, 16), dark), "list box selection": ((152, 362, 146, 56), hl), "CJK text": ((152, 322, 246, 18), dark)}
for name, ((x, y, ww, hh), pred) in areas.items():
    yy = 792 - y - hh
    a, b, c = count(region(fp0, x, yy, ww, hh), pred), count(region(fp1, x, yy, ww, hh), pred), count(region(fq1, x, yy, ww, hh), pred)
    check(f"E {name} value shown by PDFium and the Windows engine", b - a >= 50 and c > 40, (a, b, c))
check("E unselected radio stays off", count(region(fp1, 151, 792 - 495, 14, 14), dark) == 0)
ok = edit(W("form_filled.pdf"), W("form_refilled.pdf"), "fill:name:Jane", "fill:agree:Off", "fill:color:red")
got = {k: v.get("/V") for k, v in pypdf.PdfReader(W("form_refilled.pdf")).get_fields().items()}
check("E re-filling a filled form", ok and got["name"] == "Jane" and got["agree"] == "/Off" and got["color"] == "/red" and got["fruit"] == "Banana", got)

# ---------------------------------------------------------------- F. encryption
for m in ("aes256", "aes128", "rc4"):
    out = W(f"enc_{m}.pdf")
    ok = edit(word, out, f"password:user123:owner456:{m}", "title:Secret 机密")
    r = pypdf.PdfReader(out)
    good = ok and r.is_encrypted and r.decrypt("user123") != 0 and "Heading One" in r.pages[0].extract_text() and r.metadata.title == "Secret 机密"
    check(f"F {m}: pypdf decrypts with the user password", good)
    check(f"F {m}: pypdf accepts the owner password, rejects a wrong one", pypdf.PdfReader(out).decrypt("owner456") != 0 and pypdf.PdfReader(out).decrypt("bad") == 0)
    try:
        t = pdfium_text(out, password="user123")[0]
    except Exception as e:
        t = str(e)
    refused = False
    try:
        pdfium.PdfDocument(out).close()
    except Exception:
        refused = True
    check(f"F {m}: PDFium opens it with the password only", "Heading One" in t and refused)
    check(f"F {m}: QCOM-SmartDesk reopens it with user / owner password, refuses a wrong one",
          run("--pdf-edit", out, W("x.pdf"), "inpassword:user123") == 0 and run("--pdf-edit", out, W("x.pdf"), "inpassword:owner456") == 0 and
          run("--pdf-edit", out, W("x.pdf"), "inpassword:bad", "--quiet-fail") != 0 and run("--pdf-edit", out, W("x.pdf"), "--quiet-fail") != 0)
    edit(out, W("reenc.pdf"), "inpassword:user123", "text:1:50:50:12:000000:again")
    r = pypdf.PdfReader(W("reenc.pdf"))
    check(f"F {m}: editing keeps the password protection", r.is_encrypted and r.decrypt("user123") != 0 and r.decrypt("owner456") != 0)
    edit(out, W("plain.pdf"), "inpassword:user123", "decrypt")
    check(f"F {m}: security can be removed", not pypdf.PdfReader(W("plain.pdf")).is_encrypted)
for alg in ("AES-256", "AES-256-R5", "AES-128", "RC4-128", "RC4-40"):
    w = pypdf.PdfWriter(clone_from=word)
    w.encrypt("user123", "owner456", algorithm=alg)
    p = W(f"py_{alg}.pdf")
    w.write(p)
    t = dump(p, "text", "inpassword:user123") or ""
    t2 = dump(p, "text", "inpassword:owner456") or ""
    check(f"F pypdf-encrypted {alg} opened and decrypted by QCOM-SmartDesk", "Heading One" in t and "Heading One" in t2)

# ---------------------------------------------------------------- G. properties
edit(word, W("props.pdf"), "title:QCOM-SmartDesk 属性测试", "author:Author Name", "subject:Subject line", "keywords:pdf, qcom-smartdesk")
md = pypdf.PdfReader(W("props.pdf"), strict=True).metadata
check("G document properties written", md.title == "QCOM-SmartDesk 属性测试" and md.author == "Author Name" and md.subject == "Subject line" and md.get("/Keywords") == "pdf, qcom-smartdesk", dict(md))
info = dump(W("props.pdf"), "info") or ""
check("G document properties read back", "Title\tQCOM-SmartDesk 属性测试" in info and "Author\tAuthor Name" in info, info.strip())

# ---------------------------------------------------------------- H. compress
for f in (word, ppt, excel):
    n = os.path.basename(f)
    edit(f, W("plain_" + n), "title:x")
    edit(f, W("small_" + n), "title:x", "compress")
    a, b = os.path.getsize(W("plain_" + n)), os.path.getsize(W("small_" + n))
    ok = True
    try:
        rr = pypdf.PdfReader(W("small_" + n), strict=True)
        ok = len(rr.pages) == len(pypdf.PdfReader(f).pages) and rr.trailer.get("/Root") is not None
    except Exception as e:
        ok = False
        print("   ", e)
    ra, rb = render_q(f, "co"), render_q(W("small_" + n), "cs")
    worst = max((diff(x, y) for x, y in zip(ra, rb)), default=1)
    check(f"H compress {n}: smaller, valid, identical rendering", ok and b < a and len(ra) == len(rb) and worst < 0.001, f"{a} -> {b} bytes, diff {worst:.5f}")
edit(word, W("small_enc.pdf"), "compress", "password:pw")
r = pypdf.PdfReader(W("small_enc.pdf"))
check("H compress + encryption", r.is_encrypted and r.decrypt("pw") != 0 and "Heading One" in r.pages[0].extract_text())

# ---------------------------------------------------------------- I. edit existing text
ok = edit(word, W("replaced.pdf"), "replace-text:1:Heading One:Heading Uno", "replace-text:1:bullet two:second bullet 第二")
t = pypdf.PdfReader(W("replaced.pdf"), strict=True).pages[0].extract_text()
check("I replaced text removed from the page content (pypdf)", ok and "Heading One" not in t and "bullet two" not in t and "bullet one" in t and "Normal text" in t)
o, rq = render_q(word, "io")[0], render_q(W("replaced.pdf"), "ir")[0]
d = ImageChops.difference(o, rq).convert("L").point(lambda v: 255 if v > 60 else 0).getbbox()
s = o.size[0] / 612
check("I only the edited lines changed", d and d[1] / s > 140 and d[3] / s < 235, [round(v / s) for v in d] if d else None)
ink = lambda im: count(region(im, 85, 150, 200, 22), lambda p: max(p) < 120)
check("I new text drawn with a similar size", 0.6 < ink(rq) / max(1, ink(o)) < 1.6, (ink(o), ink(rq)))

print(f"\n{sum(results)} / {len(results)} checks passed")
sys.exit(0 if all(results) else 1)
