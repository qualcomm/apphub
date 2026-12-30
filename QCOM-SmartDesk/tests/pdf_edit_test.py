# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
"""PDF editor regression test.

1. Round trip: every input PDF is rewritten by QCOM-SmartDesk (--convert a.pdf b.pdf); all pages of
   both files are rendered and must be pixel-identical (within anti-aliasing noise).
2. Edit operations (--pdf-edit): page rotate / delete / move / insert / extract / blank and
   flattened marks (text incl. Chinese, shapes, highlight, white-out, image) are applied and
   verified by rendering: page counts, page sizes and pixel colours at the marked positions.
3. Optional: if pypdf is installed, the edited PDFs are re-read in strict mode as an
   independent parser check.
usage: python tests/pdf_edit_test.py <QCOM-SmartDesk.exe> <dir with input PDFs>
"""
import glob, os, subprocess, sys
from PIL import Image, ImageChops

exe, src = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
work = os.path.join(src, "out")
os.makedirs(work, exist_ok=True)
results = []


def check(name, ok, info=""):
    results.append(ok)
    print(("PASS " if ok else "FAIL ") + name + (f"  {info}" if info != "" else ""))
    return ok


def run(*args):
    r = subprocess.run([exe, *args], capture_output=True, text=True, timeout=300)
    if r.returncode:
        print("   ", r.stderr.strip() or r.stdout.strip())
    return r.returncode == 0


def render(pdf, tag):
    for f in glob.glob(os.path.join(work, tag + "_*.png")):
        os.remove(f)
    if not run("--convert", pdf, os.path.join(work, tag + "_%d.png")):
        return []
    n = len(glob.glob(os.path.join(work, tag + "_*.png")))
    return [Image.open(os.path.join(work, f"{tag}_{i}.png")).convert("RGB") for i in range(1, n + 1)]


def diff(a, b):
    if a.size != b.size:
        return 1e9
    d = ImageChops.difference(a, b).convert("L")
    hist = d.histogram()
    return sum(hist[40:]) / (a.size[0] * a.size[1])  # fraction of clearly different pixels


inputs = sorted(f for f in glob.glob(os.path.join(src, "*.pdf")))
image_file = os.path.join(work, "stamp.png")
img = Image.new("RGBA", (120, 60), (0, 0, 0, 0))
for x in range(120):
    for y in range(60):
        if (x // 10 + y // 10) % 2 == 0:
            img.putpixel((x, y), (0, 90, 200, 255))
img.save(image_file)

# ---------------------------------------------------------------- 1. round trip
for f in inputs:
    name = os.path.basename(f)
    rt = os.path.join(work, "rt_" + name)
    ok = run("--convert", f, rt)
    a, b = render(f, "a"), render(rt, "b") if ok else []
    worst = max((diff(x, y) for x, y in zip(a, b)), default=1)
    check(f"round trip {name}", ok and len(a) == len(b) and len(a) > 0 and worst < 0.001, f"pages {len(a)}/{len(b)}, diff {worst:.5f}")

# damaged file: broken startxref offset and truncated tail -> rebuilt by scanning
for f in inputs[:3]:
    data = open(f, "rb").read()
    k = data.rfind(b"startxref")
    bad = os.path.join(work, "broken_" + os.path.basename(f))
    open(bad, "wb").write(data[:k] + b"startxref\n999999999\n%%EOF\n")
    fixed = os.path.join(work, "fixed_" + os.path.basename(f))
    ok = run("--pdf-edit", bad, fixed, "text:1:20:20:10:000000:repaired")
    a, b = render(f, "a"), render(fixed, "b") if ok else []
    check(f"repair damaged {os.path.basename(f)}", ok and len(a) == len(b), f"{len(a)}/{len(b)}")

# ---------------------------------------------------------------- 2. edit operations
base = next((f for f in inputs if os.path.basename(f) == "word.pdf"), inputs[0])
orig = render(base, "o")
n = len(orig)
other = next((f for f in inputs if f != base), base)
n_other = len(render(other, "x"))


def px(im, x_pt, y_pt, scale):
    return im.getpixel((int(x_pt * scale), int(y_pt * scale)))


# page structure
out = os.path.join(work, "pages.pdf")
ok = run("--pdf-edit", base, out, "rotate:1:90", "blank:2", f"insert:{other}", "move:1:2")
pages = render(out, "p") if ok else []
check("page ops: count", len(pages) == n + 1 + n_other, f"{len(pages)} vs {n + 1 + n_other}")
if len(pages) > 2:
    w0, h0 = orig[0].size
    check("page ops: rotated page is now page 2 and landscape", abs(pages[1].size[0] / pages[1].size[1] - h0 / w0) < 0.02, pages[1].size)
    blank = pages[0].convert("L").point(lambda v: 255 if v > 250 else 0)
    check("page ops: blank page is page 1, white, same size as its neighbour", blank.getextrema() == (255, 255) and pages[0].size == pages[1].size, pages[0].size)
out = os.path.join(work, "extract.pdf")
ok = run("--pdf-edit", base, out, f"extract:{n},1")
ex = render(out, "e") if ok else []
check("extract: reversed order", len(ex) == 2 and diff(ex[0], orig[-1]) < 0.001 and diff(ex[1], orig[0]) < 0.001)
if n > 1:
    out = os.path.join(work, "delete.pdf")
    ok = run("--pdf-edit", base, out, "delete:1")
    de = render(out, "d") if ok else []
    check("delete page 1", len(de) == n - 1 and diff(de[0], orig[1]) < 0.001)

# marks
out = os.path.join(work, "marks.pdf")
ok = run("--pdf-edit", base, out,
         "whiteout:1:300:20:200:60",
         "rect:1:40:300:150:80:FF0000:4",
         "highlight:1:40:420:200:30:FFE000",
         "ellipse:1:300:300:120:80:00A000:3",
         "line:1:40:520:210:0:0000FF:6",
         "arrow:1:300:450:150:60:800080:3",
         "text:1:40:600:28:C00000:QCOM-SmartDesk 编辑测试 Edit",
         f"image:1:320:600:120:60:{image_file}",
         "rotate:2:90", "text:2:30:30:24:0000FF:Rotated page text")
mk = render(out, "m") if ok else []
if check("marks: rendered", len(mk) == n):
    im = mk[0]
    sc = im.size[0] / 612.0  # word.pdf is US Letter (612 x 792 pt)
    def at(x, y): return px(im, x, y, sc)
    check("whiteout is white", all(c > 245 for c in at(400, 50)), at(400, 50))
    r = at(40, 340)
    check("rectangle left edge red", r[0] > 180 and r[1] < 90 and r[2] < 90, r)
    h = at(140, 435)
    check("highlight yellow-ish", h[2] < 200 and h[0] > 200 and h[1] > 180, h)
    e = at(300, 340)
    check("ellipse left edge green", e[1] > 100 and e[0] < 100, e)
    l = at(150, 520)
    check("line blue", l[2] > 180 and l[0] < 80, l)
    i1, i2 = at(325, 605), at(335, 605)
    check("image pixels (opaque blue / transparent)", i1[2] > 150 and i1[0] < 60 and min(i2) > 200 or (i2[2] > 150 and min(i1) > 200), (i1, i2))
    # text: some dark red pixels in its band
    band = im.crop((int(40 * sc), int(600 * sc), int(400 * sc), int(630 * sc)))
    reds = sum(1 for p in band.getdata() if p[0] > 150 and p[1] < 80 and p[2] < 80)
    check("text drawn", reds > 200, reds)
    # page 2 rotated: text in top-left corner of the displayed page
    p2 = mk[1]
    band = p2.crop((int(30 * sc), int(30 * sc), int(250 * sc), int(55 * sc)))
    blues = sum(1 for p in band.getdata() if p[2] > 150 and p[0] < 80)
    check("text on rotated page at display position", blues > 150 and p2.size[0] > p2.size[1], (blues, p2.size))
    # untouched areas equal
    same = diff(im.crop((0, int(700 * sc), im.size[0], im.size[1])), orig[0].crop((0, int(700 * sc), im.size[0], im.size[1])))
    check("untouched area unchanged", same < 0.001, f"{same:.5f}")

# re-edit an edited file (incremental robustness)
out2 = os.path.join(work, "marks2.pdf")
check("edit an edited file", run("--pdf-edit", out, out2, "delete:1", "text:1:50:50:12:000000:again") and len(render(out2, "r")) == n - 1)

# ---------------------------------------------------------------- 3. independent parser
try:
    import pypdf
    for f, pages_expected in [("marks.pdf", n), ("pages.pdf", n + 1 + n_other), ("extract.pdf", 2)]:
        try:
            r = pypdf.PdfReader(os.path.join(work, f), strict=True)
            txt = r.pages[-1 if f == "extract.pdf" else 0].extract_text() or ""
            check(f"pypdf (strict) reads {f}", len(r.pages) == pages_expected, f"{len(r.pages)} pages")
        except Exception as e:
            check(f"pypdf (strict) reads {f}", False, e)
    r = pypdf.PdfReader(os.path.join(work, "marks.pdf"), strict=True)
    check("original text still extractable after editing", "Heading One" in (r.pages[0].extract_text() or ""))
    check("page 2 /Rotate 90", r.pages[1].get("/Rotate") == 90)
except ImportError:
    print("skip pypdf check (pip install pypdf)")

print(f"\n{sum(results)} / {len(results)} checks passed")
sys.exit(0 if all(results) else 1)
