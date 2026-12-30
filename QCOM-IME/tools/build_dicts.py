#!/usr/bin/env python3
# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause

"""Rebuild QCOM-IME dictionaries from the upstream tables in third_party/.

Standard library only. Output (written to ../data):
    dict.txt     pinyin     (rime-ice: 8105 + base + ext)
    wubi.txt     wubi 86    (rime-wubi: wubi86)
    wubi98.txt   wubi 98    (yanhuacuo/98wubi-tables)
    assoc.txt    likely continuations of committed text, split from rime-ice base phrases

Line format of assoc.txt: prefix<TAB>continuations separated by spaces, most frequent first.

Line format of the others: code<TAB>word<TAB>weight. The same (code, word) pair seen more than once
keeps the largest weight; first-seen order is preserved.
The wubi 98 table has no weights: candidates of one code are listed in priority order, so wubi98.txt weights
are generated to decrease with the line number.

Usage:  python tools/build_dicts.py [--check]
        --check  rebuild into memory and compare with data/*.txt; exit 1 on difference.
"""
import hashlib
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TP = os.path.join(ROOT, "third_party")
DATA = os.path.join(ROOT, "data")


def read_rime(path, code_re, strip_spaces):
    """Yield (code, word, weight) from a Rime *.dict.yaml (body starts after a line '...')."""
    started = False
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if line == "...":
                started = True
                continue
            if not started or not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) < 2:
                continue
            word, code = parts[0], parts[1]
            if strip_spaces:
                code = code.replace(" ", "")
            if not code_re.fullmatch(code):
                continue
            weight = int(parts[2]) if len(parts) > 2 and parts[2].isdigit() else 1
            yield code, word, weight


def build(sources, code_re, strip_spaces):
    rows = {}
    for rel in sources:
        for code, word, weight in read_rime(os.path.join(TP, rel), code_re, strip_spaces):
            key = (code, word)
            rows[key] = max(rows.get(key, 0), weight)
    return "".join("%s\t%s\t%d\n" % (c, w, wt) for (c, w), wt in rows.items())


def build_ordered(source):
    """A UTF-16 table of "word<TAB>code" lines; the line order within one code is the candidate priority."""
    with open(os.path.join(TP, source), encoding="utf-16") as f:
        pairs = [line.split("\t") for line in f.read().splitlines()]
    rows = dict.fromkeys((p[1], p[0]) for p in pairs if len(p) == 2 and re.fullmatch(r"[a-z]{1,4}", p[1]))
    return "".join("%s\t%s\t%d\n" % (c, w, 1000000 + 20 * (len(rows) - i)) for i, (c, w) in enumerate(rows))


def build_assoc(source, min_weight=200, top=9):
    """A phrase such as 中国人民 offers 国人民 after 中, 人民 after 中国, and so on."""
    table = {}
    for _, word, weight in read_rime(os.path.join(TP, source), re.compile(r"[a-z]+"), True):
        if not 2 <= len(word) <= 8 or weight < min_weight:
            continue
        for cut in range(1, min(len(word), 5)):
            head, tail = word[:cut], word[cut:]
            if len(tail) <= 4:
                tails = table.setdefault(head, {})
                tails[tail] = max(weight, tails.get(tail, 0))
    return "".join("%s\t%s\n" % (head, " ".join(sorted(tails, key=lambda t: -tails[t])[:top]))
                   for head, tails in table.items())


JOBS = [
    ("dict.txt", ["rime-ice/8105.dict.yaml", "rime-ice/base.dict.yaml", "rime-ice/ext.dict.yaml"],
     re.compile(r"[a-z]+"), True),
    ("wubi.txt", ["rime-wubi/wubi86.dict.yaml"], re.compile(r"[a-z]{1,4}"), False),
]


def main():
    check = "--check" in sys.argv
    bad = 0
    outputs = [(out, lambda s=sources, c=code_re, p=strip: build(s, c, p)) for out, sources, code_re, strip in JOBS]
    outputs.append(("wubi98.txt", lambda: build_ordered("yanhuacuo-98wubi-tables/wubi98.txt")))
    outputs.append(("assoc.txt", lambda: build_assoc("rime-ice/base.dict.yaml")))
    for out, make in outputs:
        text = make().encode("utf-8")
        digest = hashlib.sha256(text).hexdigest()
        path = os.path.join(DATA, out)
        if check:
            same = os.path.exists(path) and open(path, "rb").read() == text
            print("%-11s %s  %s" % (out, "OK  " if same else "DIFF", digest[:16]))
            bad += not same
        else:
            os.makedirs(DATA, exist_ok=True)
            with open(path, "wb") as f:
                f.write(text)
            print("%-11s %9d bytes  %d lines  sha256=%s" % (out, len(text), text.count(b"\n"), digest[:16]))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
