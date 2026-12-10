#!/usr/bin/env python3
"""split_tu.py — a C file as one file per function (#1095).

Most test programs are one file, so the link-time passes that act across
files (inlining across files, call cycles across files under static
allocation, calls between conventions) barely run on them. This splits a
test program into parts that compile separately and link to the same
program:

    split_tu.py --cc "CC FLAGS" SRC OUTDIR    prints the parts' paths, one per line

The source is preprocessed first (CC -E, the same flags: cc45's pragmas are
then __asm__(".directive") statements, and no macro or #if hides a
definition). Each part is the whole translation unit, in order, with:

  - every function of the file but the part's own as its prototype
  - the file-scope objects defined in part 0 (the data part) only, declared
    extern (no initializer; an array's size from its initializer) elsewhere
  - `static` taken off the file's functions and objects (each part's code
    reaches the others'; the names are the file's: a clash with the
    library's is a link error, not a silent change)
  - a directive for the next definition (.recurse_next, .weak_next) where
    that definition is; a stateful one (.signed_default, .optimize,
    .encoding, .overlay, ...) in every part; any other file-scope asm, and
    a directive for the program (.crt_*, .stack_*, .no_stack16, ...) in
    main's part (the data part when the file has no main)
  - what the system headers declare and define, as it is

Code from the system headers (lib/include) is copied into every part as
it is; only the file's own (and its local headers') items are split.

Exit 3, with "SKIP: reason" on stderr, when the file is not split: fewer
than two functions, something the splitter does not handle, or a comment
`split_tu: whole: <reason>` in the source (a test whose check only one file
can give; the reason's first line is logged).
"""
import argparse, os, re, shlex, subprocess, sys

def skip(why):
    print("SKIP: " + why, file=sys.stderr)
    sys.exit(3)

# ---------------------------------------------------------------- tokens
TOKEN_RE = re.compile(r'''
    (?P<line>^\#[^\n]*)                                   # #line markers
  | (?P<ws>[ \t\r\n]+)
  | (?P<comment>/\*.*?\*/|//[^\n]*)
  | (?P<str>(?:[LuUpsa@]|u8)?"(?:\\.|[^"\\\n])*")
  | (?P<chr>(?:[LuUpsa@]|u8)?'(?:\\.|[^'\\\n])*')
  | (?P<ident>[A-Za-z_$][A-Za-z_0-9$]*)
  | (?P<num>\.?[0-9](?:[eEpP][+-]|[A-Za-z0-9_.])*)
  | (?P<punct>->|\+\+|--|<<=|>>=|<<|>>|<=|>=|==|!=|&&|\|\||\.\.\.|::|[-+*/%&|^~!=<>?:;,.(){}\[\]#@])
''', re.S | re.M | re.X)

class Tok:
    __slots__ = ("kind", "text")
    def __init__(self, kind, text):
        self.kind, self.text = kind, text
    def __repr__(self):
        return self.text

def tokenize(src):
    toks, pos = [], 0
    while pos < len(src):
        m = TOKEN_RE.match(src, pos)
        if not m:
            skip("cannot read the preprocessed source at %r" % src[pos:pos + 20])
        kind = m.lastgroup
        toks.append(Tok(kind, m.group()))
        pos = m.end()
    return toks

def sig(toks):
    """the significant tokens (no whitespace, comments, #line)"""
    return [t for t in toks if t.kind not in ("ws", "comment", "line")]

def text(toks):
    return "".join(t.text for t in toks)

# ---------------------------------------------------------------- items
class Item:
    def __init__(self, toks, kind, origin):
        self.toks, self.kind, self.origin = toks, kind, origin   # kind: line func decl asm
        self.name = None

def tag_head(s):
    """s ends with a struct / union / enum head: struct [attributes] [tag]
    [attributes] (struct __attribute__((packed)) S {)"""
    k = len(s) - 1
    while k >= 0:
        if s[k].text == ")":                 # __attribute__((...)), __aligned(4)...
            d = 0
            while k >= 0:
                d += s[k].text == ")"
                d -= s[k].text == "("
                k -= 1
                if d == 0:
                    break
            # (only an attribute's: f(void) of struct S f(void) { is a function's)
            if k < 0 or s[k].kind != "ident" or not (s[k].text.startswith("__") or s[k].text == "_Alignas"):
                return False
            k -= 1
        elif s[k].text in ("struct", "union", "enum"):
            return True
        elif s[k].kind == "ident":
            k -= 1
        else:
            return False
    return False

def knr_header(s):
    """s (to a ';') is an old-style definition's header so far: a declarator
    name(identifiers) followed by parameter declarations (f (a, b) int a;)"""
    for k in range(1, len(s)):
        if s[k].text == "(" and s[k - 1].kind == "ident" and s[k - 1].text not in SPEC_WORDS:
            j, names = k + 1, 0
            while j < len(s) and ((s[j].kind == "ident" and s[j].text not in SPEC_WORDS) or s[j].text == ","):
                names += s[j].kind == "ident"
                j += 1
            # (f(void) __attribute__((...)); is a declaration)
            return names > 0 and j + 1 < len(s) and s[j].text == ")" and \
                s[j + 1].text not in (";", ",", "=", "(", "[", "__attribute__", "__attribute", "__asm__", "asm", "__asm")
        if s[k].text in ("(", "=", "{"):
            return False
    return False

def split_items(toks):
    """file-scope items: a #line marker, a declaration (to its ';') or a
    function definition (to its body's '}')"""
    items, cur, depth, origin = [], [], 0, ""
    i = 0
    def prev_sig():
        for t in reversed(cur):
            if t.kind not in ("ws", "comment", "line"):
                return t
        return None
    def prev_sig2():
        n = 0
        for t in reversed(cur):
            if t.kind not in ("ws", "comment", "line"):
                n += 1
                if n == 2:
                    return t
        return None
    body_start = None    # index in cur of a function body's '{'
    while i < len(toks):
        t = toks[i]
        if depth == 0 and t.kind == "line" and not sig(cur):
            if cur:
                items.append(Item(cur, "ws", origin))
                cur = []
            m = re.match(r'#\s*(?:line\s+)?\d+\s+"([^"]*)"', t.text)
            if m:
                origin = m.group(1)
            items.append(Item([t], "line", origin))
            i += 1
            continue
        if t.kind == "line":
            m = re.match(r'#\s*(?:line\s+)?\d+\s+"([^"]*)"', t.text)
            if m and depth == 0:
                origin = m.group(1)
        cur.append(t)
        if t.kind == "punct":
            if t.text in "([{":
                if t.text == "{" and depth == 0:
                    # a function body: after a declarator's ')' (or K&R
                    # parameter declarations, or attributes), no '=' before
                    s = sig(cur[:-1])
                    has_eq = any(x.text == "=" for x in top_level(s))
                    p, p2 = prev_sig2(), None
                    ps = s[-1] if s else None
                    is_type = ps is not None and (tag_head(s) or ps.text == ":")  # enum E : type {
                    if not has_eq and not is_type and any(x.text == "(" for x in s) and \
                       not any(x.text == "typedef" for x in top_level(s)):
                        body_start = len(cur) - 1
                depth += 1
            elif t.text in ")]}":
                depth -= 1
                if depth < 0:
                    skip("unbalanced brackets")
                if t.text == "}" and depth == 0 and body_start is not None:
                    items.append(Item(cur, "func", origin))
                    items[-1].body = body_start
                    cur, body_start = [], None
            elif t.text == ";" and depth == 0 and knr_header(sig(cur)):
                pass                             # a K&R parameter declaration: the body follows
            elif t.text == ";" and depth == 0:
                s = sig(cur)
                kind = "asm" if s and s[0].text in ("asm", "__asm__", "__asm") else "decl"
                items.append(Item(cur, kind, origin))
                cur = []
        i += 1
    if sig(cur):
        skip("text after the last declaration")
    if cur:
        items.append(Item(cur, "ws", origin))
    return items

def top_level(s):
    """the tokens of s at bracket depth 0"""
    out, d = [], 0
    for t in s:
        if t.text in ("(", "[", "{"):
            if d == 0: out.append(t)
            d += 1
        elif t.text in (")", "]", "}"):
            d -= 1
            if d == 0: out.append(t)
        elif d == 0:
            out.append(t)
    return out

# ---------------------------------------------------------------- declarators
SPEC_WORDS = set("""void char short int long float double signed unsigned _Bool _Complex _Imaginary
const volatile static extern register auto inline __inline __inline__ restrict __restrict __restrict__
_Atomic _Noreturn _Thread_local typedef __far __near __zp __bit __bits __striped __interrupt __naked
__fastcall__ __fastcall __noescape __pure __int128 __fixed8_8 __fixed16_16 __signed__ __signed
__const __volatile__ __volatile __extension__ __thread __cdecl""".split())
SPEC_WITH_ARGS = set("""__attribute__ __attribute _Alignas __section __bank __fixed __int __uint __regparm
__cpu __flags typeof __typeof__ __typeof __declspec __bcd _Alignof __aligned""".split())

def skip_parens(s, i):
    """s[i] is '(' (or '[' / '{'): the index after its match"""
    d = 0
    while i < len(s):
        if s[i].text in ("(", "[", "{"): d += 1
        elif s[i].text in (")", "]", "}"):
            d -= 1
            if d == 0: return i + 1
        i += 1
    return i

def parse_specifiers(s, typedefs):
    """index of the first token after the declaration specifiers"""
    i, saw_type = 0, False
    while i < len(s):
        t = s[i]
        if t.text in SPEC_WORDS:
            if t.text not in ("const", "volatile", "static", "extern", "register", "auto", "inline",
                              "__inline", "__inline__", "typedef", "restrict", "__far", "__near", "__zp",
                              "__interrupt", "__naked", "__fastcall__", "__noescape", "__pure"):
                saw_type = True
            i += 1
        elif t.text in SPEC_WITH_ARGS or (t.kind == "ident" and t.text.startswith("__") and not saw_type and
                                          i + 1 < len(s) and s[i + 1].text == "(" and t.text not in typedefs):
            i += 1
            if i < len(s) and s[i].text == "(":
                i = skip_parens(s, i)
            if t.text in ("__fixed", "__int", "__uint", "typeof", "__typeof__", "__typeof", "__bcd"):
                saw_type = True
        elif t.text in ("struct", "union", "enum"):
            saw_type = True
            i += 1
            while i < len(s) and s[i].text in ("__attribute__",):
                i = skip_parens(s, i + 1)
            if i < len(s) and s[i].kind == "ident":
                i += 1
            if i < len(s) and s[i].text == ":":          # enum E : type
                i += 1
                while i < len(s) and s[i].kind == "ident" and s[i].text in SPEC_WORDS:
                    i += 1
            if i < len(s) and s[i].text == "{":
                i = skip_parens(s, i)
        elif t.kind == "ident" and t.text in typedefs and not saw_type:
            saw_type = True
            i += 1
        elif t.kind == "ident" and t.text.startswith("__") and not saw_type and t.text not in typedefs:
            i += 1                                       # an unknown keyword (__likely...)
        else:
            break
    return i

def declarators(s, start):
    """[(first index, end index)] of the comma-separated declarators"""
    out, i, b = [], start, start
    d = 0
    while i < len(s):
        x = s[i].text
        if x in ("(", "[", "{"): d += 1
        elif x in (")", "]", "}"): d -= 1
        elif d == 0 and x == ",":
            out.append((b, i)); b = i + 1
        elif d == 0 and x == ";":
            break
        i += 1
    if i > b:
        out.append((b, i))
    return out

def declarator_name(s, b, e):
    """(name index, is_function) of a declarator s[b:e]"""
    i = b
    while i < e:
        t = s[i]
        if t.kind == "ident" and t.text not in SPEC_WORDS and t.text not in SPEC_WITH_ARGS:
            j = i + 1
            return i, (j < e and s[j].text == "(")
        if t.text in SPEC_WITH_ARGS and i + 1 < e and s[i + 1].text == "(":
            i = skip_parens(s, i + 1)
            continue
        if t.text == "[":
            return None, False
        i += 1
    return None, False

# ---------------------------------------------------------------- the parts
STATEFUL = (".signed_default", ".unsigned_default", ".optimize", ".encoding", ".max_inline_ir_size",
            ".max_unroll_bytes", ".overlay", ".cc45_section")
NEXT = (".recurse_next", ".weak_next")

def asm_directive(item):
    s = sig(item.toks)
    strs = [t.text for t in s if t.kind == "str"]
    if len(strs) != 1:
        return None
    m = re.match(r'"(\.[a-z_0-9]+)', strs[0])
    return m.group(1) if m else None

def array_count(s, b, e):
    """an extern declarator for s[b:e] (an object with an initializer):
    the initializer gone, an empty first dimension given its size from the
    initializer when it can be counted (else left empty)"""
    eq = None
    d = 0
    for i in range(b, e):
        x = s[i].text
        if x in ("(", "[", "{"): d += 1
        elif x in (")", "]", "}"): d -= 1
        elif x == "=" and d == 0:
            eq = i; break
    decl = s[b:eq if eq is not None else e]
    if eq is None:
        return text_sig(decl)
    init = s[eq + 1:e]
    # the first '[' ']' of the declarator, empty
    for k in range(len(decl) - 1):
        if decl[k].text == "[" and decl[k + 1].text == "]":
            n = None
            multi = k + 2 < len(decl) and decl[k + 2].text == "["
            if init and init[0].text == "{":
                inner = init[1:-1]
                if True:
                    elems, dd, cur_empty = 0, 0, True
                    for t in inner:
                        if t.text in ("(", "[", "{"): dd += 1
                        elif t.text in (")", "]", "}"): dd -= 1
                        if dd == 0 and t.text == ",":
                            if not cur_empty: elems += 1
                            cur_empty = True
                        else:
                            cur_empty = False
                    if not cur_empty: elems += 1
                    designated = any(x.text in ("[", ".") for x in first_of_elems(inner))
                    braced = all(x.text == "{" for x in first_of_elems(inner))
                    if not designated and (not multi or braced):
                        n = elems
            elif init and all(t.kind == "str" for t in init) and not multi:
                total = 0
                for t in init:
                    m = re.match(r'(L|u8|u|U|p|s|a|@)?"(.*)"$', t.text, re.S)
                    # (cc45's encodings, p s a @: a byte a character as
                    # plain; L u U wide: not counted)
                    if m.group(1) not in (None, "u8", "p", "s", "a", "@"):
                        total = None; break
                    total += c_strlen(m.group(2))
                if total is not None:
                    n = total + 1
            if n is not None:
                return text_sig(decl[:k + 1]) + str(n) + text_sig(decl[k + 1:])
            break
    return text_sig(decl)

def first_of_elems(inner):
    out, d, first = [], 0, True
    for t in inner:
        if first and d == 0:
            out.append(t); first = False
        if t.text in ("(", "[", "{"): d += 1
        elif t.text in (")", "]", "}"): d -= 1
        elif d == 0 and t.text == ",":
            first = True
    return out

def c_strlen(body):
    n, i = 0, 0
    while i < len(body):
        if body[i] == "\\":
            i += 1
            c = body[i] if i < len(body) else ""
            if c == "x":
                i += 1
                while i < len(body) and body[i] in "0123456789abcdefABCDEF": i += 1
            elif c in "01234567":
                k = 0
                while i < len(body) and body[i] in "01234567" and k < 3: i += 1; k += 1
            else:
                i += 1
            n += 1
        else:
            n += 1; i += 1
    return n

def text_sig(toks):
    out = []
    for t in toks:
        if out and (t.kind in ("ident", "num") and out[-1][-1:].isalnum() or
                    t.kind in ("ident", "num") and out[-1][-1:] in "_$" or
                    t.kind == "str" and out[-1][-1:] == '"'):
            out.append(" ")
        out.append(t.text)
    return "".join(out)

def without_static(toks):
    """the item's tokens with `static` (a file-scope storage class: at
    bracket depth 0, before the initializer or the body) taken off"""
    out, d, done = [], 0, False
    for t in toks:
        if not done:
            if t.text in ("(", "["): d += 1
            elif t.text in (")", "]"): d -= 1
            elif d == 0 and t.text in ("{", "=", ";"): done = True
            elif d == 0 and t.text == "static":
                out.append(Tok("ws", " "))
                continue
        out.append(t)
    return out

def lead(toks):
    """the whitespace and #line markers an item starts with (a marker's line ended)"""
    out = []
    for t in toks:
        if t.kind not in ("ws", "comment", "line"):
            break
        out.append(t.text)
    r = "".join(out)
    if r and not r.endswith("\n") and "#" in r:
        r += "\n"
    return r

def prototype(item):
    """a function definition as its declaration"""
    toks = without_static(item.toks[:item.body])
    s = sig(toks)
    # K&R parameter declarations: a ';' at depth 0 in the header
    if any(t.text == ";" for t in top_level(s)):
        st = parse_specifiers(s, set())
        ni, _ = declarator_name(s, st, len(s))
        if ni is None:
            skip("an old-style definition the splitter does not read")
        j = ni + 1
        if j < len(s) and s[j].text == "(":
            return lead(item.toks) + text_sig(s[:j]) + "();"
        skip("an old-style definition the splitter does not read")
    return text(toks).rstrip() + ";"

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", required=True, help="the compiler and its flags, as one string")
    ap.add_argument("--sysdir", action="append", default=[], help="a system header directory")
    ap.add_argument("src")
    ap.add_argument("outdir")
    a = ap.parse_args()
    os.makedirs(a.outdir, exist_ok=True)
    # a test that checks what only one file can give says so in its source:
    # a comment `split_tu: whole: <reason>` (the reason is logged)
    m = re.search(r"split_tu:\s*whole:\s*([^\n*]*)", open(a.src, encoding="latin-1").read())
    if m:
        skip("the file asks to be built whole: " + m.group(1).strip())
    base = os.path.splitext(os.path.basename(a.src))[0]
    pre = os.path.join(a.outdir, base + ".i")
    r = subprocess.run(shlex.split(a.cc) + ["-E", a.src, "-o", pre],
                       stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    if r.returncode != 0:
        skip("does not preprocess: " + r.stderr.strip()[:200])
    src = open(pre, encoding="latin-1").read()
    toks = tokenize(src)
    items = split_items(toks)

    def is_system(origin):
        o = origin.replace("\\", "/")
        return "/lib/include/" in o or "/include/cc45/" in o or any(o.startswith(d) for d in a.sysdir)

    # typedef names (in order: a header's too), the kinds of the file's items
    typedefs = set()
    funcs, has_main = [], False
    for it in items:
        if it.kind == "func":
            if is_system(it.origin):
                continue
            s = sig(it.toks[:it.body])
            st = parse_specifiers(s, typedefs)
            ni, isf = declarator_name(s, st, len(s))
            if ni is None:
                skip("a function definition whose name the splitter does not find: " + text_sig(s)[:80])
            it.name = s[ni].text
            funcs.append(it)
            if it.name == "main": has_main = True
        elif it.kind == "decl":
            s = sig(it.toks)
            st = parse_specifiers(s, typedefs)
            ds = declarators(s, st)
            it.objects = []    # (b, e) of each object declarator
            if s and s[0].text == "using" and len(s) > 1 and s[1].kind == "ident":
                typedefs.add(s[1].text)          # cc45's `using name = type;`
                continue
            # (typedef anywhere among the specifiers: __extension__ typedef ...)
            if any(t.text == "typedef" for t in s[:st]):
                for b, e in ds:
                    ni, _ = declarator_name(s, b, e)
                    if ni is not None: typedefs.add(s[ni].text)
                continue
            if any(t.text in ("extern",) for t in s[:st]) and not any(t.text == "=" for t in top_level(s)):
                continue
            if s and s[0].text in ("_Static_assert", "static_assert"):
                continue
            for b, e in ds:
                ni, isf = declarator_name(s, b, e)
                if ni is not None and not isf:
                    it.objects.append((b, e))
            it.spec_end = st
    if len(funcs) < 2:
        skip("%d function(s) in the file: nothing to split" % len(funcs))
    if len({f.name for f in funcs}) != len(funcs):
        skip("a function defined twice (#if alternatives the splitter cannot tell apart)")

    def part_text(own):
        """own: the function item of the part, or None for the data part"""
        out = []
        n = len(items)
        for k, it in enumerate(items):
            if it.kind in ("line", "ws"):
                out.append(text(it.toks)); continue
            if is_system(it.origin):
                out.append(text(it.toks)); continue
            if it.kind == "asm":
                d = asm_directive(it)
                if d in NEXT:
                    # with the next definition
                    nxt = next((x for x in items[k + 1:] if x.kind in ("func", "decl", "asm")), None)
                    if nxt is None: continue
                    if nxt.kind == "func" and nxt is own: out.append(text(it.toks))
                    elif nxt.kind == "decl" and own is None: out.append(text(it.toks))
                    elif nxt.kind not in ("func", "decl"): out.append(text(it.toks))
                    continue
                if d in STATEFUL:
                    out.append(text(it.toks)); continue
                home = (own is not None and own.name == "main") if has_main else own is None
                if home:
                    out.append(text(it.toks))
                continue
            if it.kind == "func":
                if it is own:
                    out.append(text(without_static(it.toks)))
                else:
                    out.append(prototype(it))
                continue
            # a declaration
            if not getattr(it, "objects", None):
                out.append(text(without_static(it.toks)) if it.kind == "decl" else text(it.toks))
                continue
            if own is None:
                out.append(text(without_static(it.toks)))
                continue
            s = sig(without_static(it.toks))
            st = parse_specifiers(s, typedefs)
            specs = [t for t in s[:st] if t.text not in ("static", "extern")]
            ds = declarators(s, st)
            decls = [array_count(s, b, e) for b, e in ds]
            out.append(lead(it.toks) + "extern " + text_sig(specs) + " " + ", ".join(decls) + ";")
        return "".join(out)

    paths = []
    p = os.path.join(a.outdir, base + "__data.c")
    open(p, "w", encoding="latin-1").write(part_text(None))
    paths.append(p)
    for f in funcs:
        p = os.path.join(a.outdir, "%s__%s.c" % (base, f.name))
        open(p, "w", encoding="latin-1").write(part_text(f))
        paths.append(p)
    print("\n".join(paths))

if __name__ == "__main__":
    main()
