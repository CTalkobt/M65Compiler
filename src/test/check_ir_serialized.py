#!/usr/bin/env python3
"""check_ir_serialized.py — every field of the IR and of CodegenOptions is in
the LTO record (#1102).

With link-time code generation ln45 generates code again from the IR cc45
serialized (src/main/IRSerializer.cpp). A field added to one of the structs
below and not written and read there is lost: an LTO build then silently
differs from cc45's. This reads each struct's member declarations from its
header and wants each member named (".<member>") both in the struct's writer
(put) and in its reader (get), or listed in NOT_SERIALIZED with the reason.
Exit 0 when all are; 1 with the missing ones named.
"""
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
SER = os.path.join(ROOT, "src/main/IRSerializer.cpp")

# struct (as the header nests it) -> (header, the serializer's function whose
# body holds its fields: put(Out&, const <this>&) / get(In&, <this>&))
STRUCTS = {
    "Operand": ("include/IR.hpp", "ir::Operand"),
    "SourceLoc": ("include/IR.hpp", "ir::SourceLoc"),
    "Inst": ("include/IR.hpp", "ir::Inst"),
    "Block": ("include/IR.hpp", "ir::Function"),            # (written with its function)
    "Function": ("include/IR.hpp", "ir::Function"),
    "Module": ("include/IR.hpp", "ir::Module"),
    "Module::DebugGlobal": ("include/IR.hpp", "ir::Module"),
    "Module::UnpackSite": ("include/IR.hpp", "ir::Module"),
    "Module::StringLiteral": ("include/IR.hpp", "ir::Module"),
    "Module::GlobalVar": ("include/IR.hpp", "ir::Module::GlobalVar"),
    "Module::GlobalVar::ImageString": ("include/IR.hpp", "ir::Module::GlobalVar"),
    "CodegenOptions": ("include/CodegenOptions.hpp", "CodegenOptions"),
}

# members left out on purpose: "Struct::member": why
NOT_SERIALIZED = {
    # set by ln45 on its copy of a record's options when it generates the
    # code itself (LTO): it is never in a record (#776)
    "CodegenOptions::linkTime": "set by ln45 at link time, never recorded",
}


def strip_comments(t):
    t = re.sub(r"/\*.*?\*/", " ", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def struct_body(text, path):
    """The text of struct path (A::B: B nested in A) between its braces."""
    body = text
    for name in path.split("::"):
        m = re.search(r"\bstruct\s+" + re.escape(name) + r"\s*\{", body)
        if not m:
            return None
        at, depth = m.end(), 1
        i = at
        while depth:
            if i >= len(body):
                return None
            depth += {"{": 1, "}": -1}.get(body[i], 0)
            i += 1
        body = body[at:i - 1]
    return body


def members(body):
    """The data members declared at the top level of a struct body."""
    # (nested struct / class / enum bodies and function bodies are dropped)
    flat, depth, i = [], 0, 0
    while i < len(body):
        c = body[i]
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                flat.append(";")   # (end of a nested definition / function)
        elif depth == 0:
            flat.append(c)
        i += 1
    names = []
    for decl in "".join(flat).split(";"):
        d = " ".join(decl.split())
        if not d or "(" in d or re.match(r"(struct|class|enum|using|typedef|friend|static|public|private|protected)\b", d):
            continue
        d = re.sub(r"^(public|private|protected)\s*:\s*", "", d)
        # (the declarators: a type, then names separated by commas, each maybe "= init")
        d = re.sub(r"<[^<>]*(<[^<>]*>[^<>]*)*>", "<>", d)        # (template arguments: no commas)
        d = re.sub(r"=\s*[^,]*", "", d)                          # (initializers)
        d = re.sub(r"\[[^\]]*\]", "", d)
        parts = [p.strip() for p in d.split(",")]
        first = parts[0].split()
        if len(first) < 2:
            continue
        for p in [first[-1]] + parts[1:]:
            p = p.strip("*& ")
            if re.fullmatch(r"[A-Za-z_]\w*", p):
                names.append(p)
    return names


def function_body(text, sig):
    m = re.search(sig, text)
    if not m:
        return None
    i = text.index("{", m.end())
    depth, j = 1, i + 1
    while depth:
        depth += {"{": 1, "}": -1}.get(text[j], 0)
        j += 1
    return text[i:j]


def main():
    ser = strip_comments(open(SER).read())
    missing, bad = [], []
    for path, (header, fn) in STRUCTS.items():
        text = strip_comments(open(os.path.join(ROOT, header)).read())
        body = struct_body(text, path)
        if body is None:
            bad.append(f"struct {path} not found in {header}")
            continue
        put = function_body(ser, r"void put\(Out& o, const " + re.escape(fn) + r"& \w+\)")
        get = function_body(ser, r"void get\(In& i, " + re.escape(fn) + r"& \w+\)")
        if put is None or get is None:
            bad.append(f"{fn}: no put / get in IRSerializer.cpp")
            continue
        for m in members(body):
            key = f"{path}::{m}"
            if key in NOT_SERIALIZED:
                continue
            pat = re.compile(r"\." + re.escape(m) + r"\b")
            where = [w for w, b in (("written", put), ("read", get)) if not pat.search(b)]
            if where:
                missing.append(f"{key} ({header}): not {' nor '.join(where)} in IRSerializer.cpp")
    for k in NOT_SERIALIZED:
        p, m = k.rsplit("::", 1)
        if p not in STRUCTS or m not in members(struct_body(strip_comments(
                open(os.path.join(ROOT, STRUCTS[p][0])).read()), p) or ""):
            bad.append(f"NOT_SERIALIZED names {k}, which is no member (remove it)")
    for x in bad + missing:
        print("check_ir_serialized: " + x)
    if missing:
        print("check_ir_serialized: write and read the field in src/main/IRSerializer.cpp (and raise its "
              "format), or add it to NOT_SERIALIZED in this script with the reason it is not needed")
    return 1 if missing or bad else 0


if __name__ == "__main__":
    sys.exit(main())
