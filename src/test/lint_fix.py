#!/usr/bin/env python3
"""Lint fixes (#1218) for test_lint_fixes.sh.

  lint_fix.py apply FINDINGS.json SRC OUT N   the N-th finding's fix applied to SRC (N: its index; "layout": every
                                              mega65-style-* fix, one per line) -> OUT; exit 3 when it has none
  lint_fix.py count FINDINGS.json [RULE]      the findings (of RULE) with a fix
  lint_fix.py rules FINDINGS.json             "index rule" of each finding with a fix
  lint_fix.py sarif FINDINGS.json SARIF       exit 0 when the SARIF's fixes are the JSON's (same edits, same order)
"""
import json
import sys


def load(p):
    with open(p) as f:
        return json.load(f)


def offset(lines, line, col):
    # (1-based line and column; a line past the last: the end of the text)
    if line > len(lines):
        return sum(len(l) for l in lines)
    return sum(len(l) for l in lines[:line - 1]) + col - 1


def apply(text, edits):
    lines = text.splitlines(keepends=True)
    spans = sorted(((offset(lines, e["line"], e["column"]), offset(lines, e["endLine"], e["endColumn"]), e["text"])
                    for e in edits), reverse=True)
    for a, b, t in spans:
        text = text[:a] + t + text[b:]
    return text


def main(a):
    fs = load(a[1])
    if a[0] == "apply":
        text = open(a[2]).read()
        if a[4] == "layout":
            seen, edits = set(), []
            for f in fs:
                if f["rule"].startswith("mega65-style-") and "fix" in f:
                    for e in f["fix"]["edits"]:
                        if (e["line"], e["column"]) not in seen:
                            seen.add((e["line"], e["column"]))
                            edits.append(e)
        else:
            f = fs[int(a[4])]
            if "fix" not in f:
                return 3
            edits = f["fix"]["edits"]
        with open(a[3], "w") as o:
            o.write(apply(text, edits))
        return 0
    if a[0] == "count":
        print(sum(1 for f in fs if "fix" in f and (len(a) < 3 or f["rule"] == a[2])))
        return 0
    if a[0] == "rules":
        for i, f in enumerate(fs):
            if "fix" in f:
                print(i, f["rule"])
        return 0
    if a[0] == "sarif":
        res = load(a[2])["runs"][0]["results"]
        if len(res) != len(fs):
            return 1
        for f, r in zip(fs, res):
            if ("fix" in f) != ("fixes" in r):
                return 1
            if "fix" not in f:
                continue
            fx = r["fixes"][0]
            reps = fx["artifactChanges"][0]["replacements"]
            got = [{"line": x["deletedRegion"]["startLine"], "column": x["deletedRegion"]["startColumn"],
                    "endLine": x["deletedRegion"]["endLine"], "endColumn": x["deletedRegion"]["endColumn"],
                    "text": x["insertedContent"]["text"]} for x in reps]
            if fx["description"]["text"] != f["fix"]["description"] or got != f["fix"]["edits"]:
                return 1
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
