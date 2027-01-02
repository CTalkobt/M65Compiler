import { strict as assert } from 'assert';
import { test, describe } from 'node:test';
import { spawn } from 'child_process';
import * as fs from 'fs';
import * as os from 'os';
import * as path from 'path';
import { fileURLToPath, pathToFileURL } from 'url';
import { parseDiagnostics } from './diagnostics/parseDiagnostics';
import { WorkspaceIndex } from './indexer/workspaceIndex';
import { includeDirs, resolveFlags, resolveSettings, resolveTool, withTarget } from './config';
import { cpuOf, identAt, loadReferenceData, opcodeFor, wordAt } from './providers/data';
import { CompletionProvider } from './providers/completion';
import { CSymbolScanner } from './indexer/cSymbolScanner';
import { AsmSymbolScanner } from './indexer/asmSymbolScanner';
import { SymbolKind } from './indexer/symbolTypes';
import { cleanC } from './indexer/text';
import { TypeResolver } from './providers/cTypes';
import { DocumentSymbolProvider } from './providers/documentSymbol';
import { ReferencesProvider } from './providers/references';
import { HoverProvider } from './providers/hover';
import { asmLineFor, compileToAssembly, parseLintJson, runLint, runTool } from './diagnostics/runTool';
import { TextDocument } from 'vscode-languageserver-textdocument';

const PKG = path.join(__dirname, '..');
const ROOT = path.join(PKG, '..', '..', '..');

describe('cc45 / ca45 output', () => {
  test('skips the source excerpt and suggestions; one "Compilation error" copy', () => {
    const out = [
      '/tmp/x/a.c:2:33: error: Expected \';\' after return expression.',
      ' 1 | #include "h.h"',
      ' 2 | int f(void) { return fromhdr(1) }',
      '   |                                 ^',
      '',
      'Suggestions:',
      '  • Did you forget a semicolon?',
      'Compilation error: /tmp/x/a.c:2:33: error: Expected \';\' after return expression.',
    ].join('\n');
    const d = parseDiagnostics(out);
    assert.equal(d.length, 1);
    assert.equal(d[0].file, '/tmp/x/a.c');
    assert.equal(d[0].line, 2);
    assert.equal(d[0].column, 33);
  });

  test('ca45\'s "file: line N:" form and cc45\'s bare warnings', () => {
    const d = parseDiagnostics("m.s45: line 2: 'ldq' does not support addressing mode 'abs,X'\n12: warning: unknown __attribute__((x)) ignored\n");
    assert.equal(d.length, 2);
    assert.deepEqual([d[0].file, d[0].line, d[0].severity], ['m.s45', 2, 'error']);
    assert.deepEqual([d[1].file, d[1].line, d[1].severity], ['', 12, 'warning']);
  });

  test('log and summary lines are not errors', () => {
    assert.equal(parseDiagnostics('[cc45:INFO] compiling\nAssembled to m.bin (4 bytes)\n').length, 0);
  });
});

describe('workspace index', () => {
  test('globs', () => {
    assert.ok(WorkspaceIndex.globToRegex('**/node_modules/**').test('a/node_modules/b/c.h'));
    assert.ok(WorkspaceIndex.globToRegex('**/node_modules/**').test('node_modules/b.h'));
    assert.ok(WorkspaceIndex.globToRegex('build/*.c').test('build/x.c'));
    assert.ok(!WorkspaceIndex.globToRegex('build/*.c').test('build/a/x.c'));
  });

  test('a file indexed, excluded directories not', () => {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'm65idx-'));
    fs.mkdirSync(path.join(dir, 'node_modules'));
    fs.writeFileSync(path.join(dir, 'a.c'), 'int add_one(int x) { return x + 1; }\n');
    fs.writeFileSync(path.join(dir, 'node_modules', 'b.c'), 'int hidden(void) { return 0; }\n');
    fs.writeFileSync(path.join(dir, 'c.s45'), 'loop:\n    bra loop\n');
    const idx = new WorkspaceIndex(dir);
    idx.scanWorkspace();
    assert.equal(idx.findDefinitions('add_one').length, 1);
    assert.equal(idx.findDefinitions('add_one')[0].location.uri, pathToFileURL(path.join(dir, 'a.c')).toString());
    assert.equal(idx.findDefinitions('hidden').length, 0);
    assert.equal(idx.findDefinitions('loop').length, 1);
    fs.writeFileSync(path.join(dir, 'a.c'), 'int renamed(int x) { return x; }\n');
    idx.indexFile(path.join(dir, 'a.c'));
    assert.equal(idx.findDefinitions('add_one').length, 0);
    assert.equal(idx.findDefinitions('renamed').length, 1);
    fs.rmSync(dir, { recursive: true, force: true });
  });
});

describe('settings', () => {
  test('${workspaceFolder} expanded; a missing default falls back', () => {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'm65cfg-'));
    fs.mkdirSync(path.join(dir, 'bin'));
    fs.writeFileSync(path.join(dir, 'bin', 'cc45'), '');
    assert.equal(resolveTool('${workspaceFolder}/bin/cc45', 'cc45', dir), path.join(dir, 'bin', 'cc45'));
    assert.equal(resolveTool('bin/cc45', 'cc45', dir), path.join(dir, 'bin', 'cc45'));
    assert.equal(resolveTool('/no/such/cc45', 'cc45', dir), '/no/such/cc45');   // (an explicit path is kept: its error names it)
    fs.rmSync(dir, { recursive: true, force: true });
  });

  // the project's arguments (#1209)
  test('cflags / asflags: expanded, -I from the workspace, the server\'s own dropped', () => {
    const ws = '/w/proj';
    assert.deepEqual(resolveFlags(['-I', 'include', '-Ilib/inc', '-I${workspaceFolder}/gen', '-DFOO=1', '-O2'], ws),
      ['-I', '/w/proj/include', '-I/w/proj/lib/inc', '-I/w/proj/gen', '-DFOO=1', '-O2']);
    assert.deepEqual(resolveFlags(['-I/abs/inc', '-c', '-S', '-E', '-o', 'x.o45', '-oy.o45', ' -DX '], ws), ['-I/abs/inc', '-DX']);
    assert.deepEqual(resolveFlags('-Iinc  -DA=2', ws), ['-I/w/proj/inc', '-DA=2']);   // (one string)
    assert.deepEqual(resolveFlags(undefined, ws), []);
    assert.deepEqual(resolveFlags([3 as unknown as string, '-DB'], ws), ['-DB']);
    const home = process.env.HOME || '';
    assert.deepEqual(resolveFlags(['-I~/m65/inc'], ws), ['-I' + path.join(home, 'm65/inc')]);
    assert.deepEqual(includeDirs(['-I', '/a', '-I/b', '-DC', '-O2']), ['/a', '/b']);
    const r = resolveSettings({ cflags: ['-Iinc'], asflags: ['-DY'] }, ws);
    assert.deepEqual([r.cflags, r.asflags], [['-I/w/proj/inc'], ['-DY']]);
    assert.deepEqual(resolveSettings({}, ws).cflags, []);
  });

  // m65.target: the C64 (cc45 --target=c64)
  test('target: --target=c64 first in both flag lists; mega65 or a flag of its own unchanged', () => {
    const ws = '/w/proj';
    const r = resolveSettings({ target: 'c64', cflags: ['-DX'], asflags: [] }, ws);
    assert.deepEqual([r.cflags, r.asflags], [['--target=c64', '-DX'], ['--target=c64']]);
    assert.deepEqual(resolveSettings({ target: 'mega65', cflags: ['-DX'] }, ws).cflags, ['-DX']);
    assert.deepEqual(withTarget('c64', ['--target=mega65']), ['--target=mega65']);
    assert.deepEqual(withTarget(undefined, ['-O2']), ['-O2']);
  });

  const cc45 = path.join(ROOT, 'bin', 'cc45');
  const ca45 = path.join(ROOT, 'bin', 'ca45');
  const noTools = !fs.existsSync(cc45) || !fs.existsSync(ca45) ? 'needs bin/cc45 and bin/ca45' : false;
  test('cflags / asflags reach cc45, -S and ca45: another include folder, a define', { skip: noTools, timeout: 30000 }, async () => {
    const ws = fs.mkdtempSync(path.join(os.tmpdir(), 'm65flags-'));
    try {
      fs.mkdirSync(path.join(ws, 'inc'));
      fs.mkdirSync(path.join(ws, 'src'));
      fs.writeFileSync(path.join(ws, 'inc', 'proj.h'), 'int helper(int a);\n');
      const file = path.join(ws, 'src', 'a.c');
      const text = '#include "proj.h"\n#ifndef BOARD\n#error BOARD not defined\n#endif\nint f(void) { return helper(BOARD); }\n';
      fs.writeFileSync(file, text);
      const without = await runTool('c', cc45, file, text);
      assert.ok(without.diagnostics.some((d) => d.severity === 'error'), JSON.stringify(without));
      const flags = resolveFlags(['-Iinc', '-DBOARD=3'], ws);
      const withFlags = await runTool('c', cc45, file, text, flags);
      assert.deepEqual(withFlags.diagnostics.filter((d) => d.severity === 'error'), [], JSON.stringify(withFlags));
      const asm = await compileToAssembly(cc45, file, text, flags);
      assert.ok(asm.asmPath && !asm.error, JSON.stringify(asm));
      const s = path.join(ws, 'src', 'b.s45');
      const st = '.ifndef BANK\n.error "BANK not defined"\n.endif\n    lda #BANK\n    rts\n';
      fs.writeFileSync(s, st);
      assert.ok((await runTool('asm', ca45, s, st)).diagnostics.some((d) => d.severity === 'error'));
      assert.deepEqual((await runTool('asm', ca45, s, st, resolveFlags(['-DBANK=1'], ws))).diagnostics.filter((d) => d.severity === 'error'), []);
    } finally {
      fs.rmSync(ws, { recursive: true, force: true });
    }
  });
});

describe('reference data', () => {
  const data = loadReferenceData(path.join(PKG, 'data'));
  test('the quad instructions in the book\'s modes only', () => {
    const ldq = data.opcodes.get('ldq')!;
    assert.deepEqual(ldq.modes.map((m) => m.mode), ['zp', 'abs', '(zp),Z', '[zp],Z']);
    assert.ok(data.opcodes.get('asrq')!.modes.every((m) => m.bytes.startsWith('42 42 ')));
    assert.equal(data.opcodes.get('lda')!.modes.find((m) => m.mode === '#imm')!.bytes, 'A9');
  });
  test('library functions, directives, pragmas', () => {
    assert.match(data.functions.get('printf')!.signature, /printf\(/);
    assert.equal(data.functions.get('dma_copy_far')!.header, 'dma.h');
    assert.ok(data.directives.has('byte') && data.directives.has('segment'));
    assert.ok(data.pragmas.some((p) => p.name === 'cc45 overlay'));
    assert.match(data.keywords.get('int')!.description, /Unsigned unless/);
  });
  test('the 6502\'s instructions and cycles; the CPU of a source (#1309)', () => {
    let modes = 0;
    const mn: string[] = [];
    for (const o of data.opcodes.values()) {
      const f = opcodeFor(o, '6502');
      if (!f) continue;
      mn.push(f.mnemonic);
      modes += new Set(f.modes.map((m) => m.opcode)).size;
    }
    assert.equal(mn.length, 56);
    assert.equal(modes, 151);
    assert.ok(mn.includes('NOP') && !mn.includes('LDZ') && !mn.includes('BRA') && !mn.includes('MAP'));
    const lda = opcodeFor(data.opcodes.get('lda')!, '6502')!;
    assert.ok(!lda.modes.some((m) => m.mode.endsWith('Z')));
    assert.equal(lda.modes.find((m) => m.mode === '(zp),Y')!.cycles6502, 5);
    assert.equal(cpuOf('  .cpu 6510\n lda #1', []), '6502');
    assert.equal(cpuOf('  .cpu _45gs02\n', ['--cpu', '6502']), '45gs02');
    assert.equal(cpuOf('', ['--cpu=6502']), '6502');
    assert.equal(cpuOf('', ['--target=c64']), 'c64');
    assert.equal(cpuOf('; .cpu 6502 in a comment\n', []), '45gs02');
    assert.equal(data.machineSymbols.get('c64')!.find((x) => x.name === 'CHROUT')!.address, 0xFFD2);
  });
  test('completion and hover by CPU (#1309)', () => {
    const ws = fs.mkdtempSync(path.join(os.tmpdir(), 'lsp-cpu-'));
    try {
      const index = new WorkspaceIndex(ws);
      let flags: string[] = [];
      const comp = new CompletionProvider(data, index, () => flags);
      const hov = new HoverProvider(data, index, () => undefined, () => flags);
      const doc = (text: string) => TextDocument.create(pathToFileURL(path.join(ws, 'a.s45')).toString(), 'm65-asm', 1, text);
      const labels = (text: string, line: number, ch: number) =>
        comp.onCompletion({ textDocument: { uri: '' }, position: { line, character: ch } }, doc(text)).map((i) => i.label);
      assert.ok(labels(' ld', 0, 3).includes('ldz'));
      assert.ok(!labels(' .cpu 6502\n ld', 1, 3).includes('ldz'));
      assert.ok(labels(' .cpu 6502\n ld', 1, 3).includes('ldy'));
      flags = ['--cpu', '6502'];
      assert.ok(!labels(' br', 0, 3).includes('bra'));
      flags = ['--target=c64'];
      assert.ok(labels(' br', 0, 3).includes('bra'));
      assert.ok(labels(' jsr CHR', 0, 8).includes('CHROUT'));
      flags = [];
      assert.ok(labels(' jsr CHR', 0, 8).includes('CHROUT'));     // (the MEGA65's KERNAL too)
      const h = (text: string, line: number, ch: number) =>
        (hov.onHover({ textDocument: { uri: '' }, position: { line, character: ch } }, doc(text))?.contents as { value: string })?.value ?? '';
      assert.match(h(' .cpu 6502\n lda #1', 1, 2), /cycles \(6510\)/);
      assert.doesNotMatch(h(' .cpu 6502\n lda #1', 1, 2), /\(zp\),Z/);
      assert.match(h(' .cpu 6502\n ldz #1', 1, 2), /not a 6502 instruction/);
      assert.match(h(' .cpu 6502\n nop', 1, 2), /\*\*NOP\*\*/);
      assert.match(h(' lda #1', 0, 2), /40 MHz/);
      flags = ['--target=c64'];
      assert.match(h(' ldz #1', 0, 2), /lowered/);
      assert.match(h(' jsr CHROUT', 0, 7), /\$FFD2/);
      // the C64's library (#1425): a MEGA65-only function left out of C completion, and said so on hover
      const cdoc = (text: string) => TextDocument.create(pathToFileURL(path.join(ws, 'a.c')).toString(), 'c', 1, text);
      const cLabels = (text: string, ch: number) =>
        comp.onCompletion({ textDocument: { uri: '' }, position: { line: 0, character: ch } }, cdoc(text)).map((i) => i.label);
      const cHover = (text: string, ch: number) =>
        (hov.onHover({ textDocument: { uri: '' }, position: { line: 0, character: ch } }, cdoc(text))?.contents as { value: string })?.value ?? '';
      assert.ok(data.functions.get('bob_init')!.mega65Only && !data.functions.get('printf')!.mega65Only);
      assert.ok(!cLabels('bob_in', 6).includes('bob_init'));
      assert.ok(cLabels('print', 5).includes('printf'));
      assert.match(cHover('bob_init();', 3), /MEGA65 only/);
      assert.doesNotMatch(cHover('printf();', 3), /MEGA65 only/);
      flags = [];
      assert.ok(cLabels('bob_in', 6).includes('bob_init'));
      assert.doesNotMatch(cHover('bob_init();', 3), /MEGA65 only/);
    } finally {
      fs.rmSync(ws, { recursive: true, force: true });
    }
  });
  test('words', () => {
    assert.equal(wordAt('    lda.abs $12', 6)!.word, 'lda.abs');
    assert.equal(wordAt('  .byte 1', 4)!.word, '.byte');
  });
});

const C_SRC = `#include <stdio.h>
#define MAX 10
#define vic ((volatile struct regs *)0xD000)
/* a node of the list */
struct node {
    struct node *next;
    int v, w[3];
    unsigned char flags : 3;
    union { int i; char c; };          /* anonymous: i and c are node's */
    struct inner { int deep; } in;
    int (*cmp)(const void *, const void *);
    __fastcall__ int size();
};
typedef struct { int x, y; } point_t;
typedef struct node node_t, *node_p;
struct regs { unsigned char border, bg; };
enum colour { RED, GREEN = 5, BLUE };
static struct node head, *tail;
extern int count;
int proto(int a);
// adds one
static int add(int a, int b) {
    struct node *n = &head;
    point_t pt;
    return a + b; /* { not a brace } */
}
`;

describe('C scanner', () => {
  const r = new CSymbolScanner().scan('file:///t.c', C_SRC);
  const by = (n: string) => r.symbols.find((s) => s.name === n);
  test('functions, prototypes, variables, macros, enums', () => {
    assert.equal(by('add')!.kind, SymbolKind.Function);
    assert.equal(by('add')!.isDefinition, true);
    assert.equal(by('add')!.location.range.start.line, 21);
    assert.equal(by('add')!.fullRange!.end.line, 25);
    assert.equal(by('proto')!.isDefinition, false);
    assert.equal(by('count')!.scope, 'extern');
    assert.equal(by('head')!.kind, SymbolKind.Variable);
    assert.equal(by('tail')!.kind, SymbolKind.Variable);
    assert.equal(by('MAX')!.kind, SymbolKind.Constant);
    assert.deepEqual(by('colour')!.children!.map((c) => c.name), ['RED', 'GREEN', 'BLUE']);
    assert.ok(!by('n') && !by('pt'));   // (locals are not the file's)
  });
  test('structs: members, methods, anonymous members, typedefs', () => {
    const node = r.types.aggregates.find((a) => a.tag === 'node')!;
    assert.deepEqual(node.members.map((m) => m.name), ['next', 'v', 'w', 'flags', 'i', 'c', 'in', 'cmp', 'size']);
    assert.deepEqual(node.members.find((m) => m.name === 'next'), { ...node.members.find((m) => m.name === 'next')!, base: 'struct node', ptr: 1 });
    assert.equal(node.members.find((m) => m.name === 'size')!.method, true);
    assert.equal(node.members.find((m) => m.name === 'in')!.base, 'struct inner');
    assert.ok(r.types.aggregates.find((a) => a.tag === 'inner'));
    assert.ok(r.types.aggregates.find((a) => a.tag === 'point_t'));
    assert.deepEqual(r.types.typedefs.get('point_t'), { base: 'struct point_t', ptr: 0 });
    assert.deepEqual(r.types.typedefs.get('node_p'), { base: 'struct node', ptr: 1 });
    assert.deepEqual(r.types.vars.get('tail'), { base: 'struct node', ptr: 1 });
    assert.equal(by('node')!.children!.length, 9);
  });
});

describe('scanner speed', () => {
  test('a file of #defines and long blank runs scans in linear time', () => {
    const src = Array.from({ length: 4000 }, (_, i) => `#define G_${i} (BASE + ${i})`).join('\n') +
      '\n' + ' '.repeat(20000) + '\nint x;\n';
    const t = Date.now();
    const r = new CSymbolScanner().scan('file:///g.h', src);
    assert.equal(r.symbols.length, 4001);
    assert.ok(Date.now() - t < 1000, `${Date.now() - t} ms`);
  });
});

describe('assembly scanner', () => {
  test('procs with their labels, macros, constants, externs', () => {
    const src = '.extern _malloc\nSIZE = 8 ; bytes\nproc _f\n@loop:\n    dex\n    bne @loop\n    rts\nendproc\n.macro mov16 d, s\n.endmacro\ntop:\n';
    const syms = new AsmSymbolScanner().scanFile('file:///t.s45', src);
    const f = syms.find((s) => s.name === '_f')!;
    assert.deepEqual(f.children!.map((c) => c.name), ['@loop']);
    assert.equal(f.fullRange!.end.line, 7);
    assert.equal(syms.find((s) => s.name === 'SIZE')!.kind, SymbolKind.Constant);
    assert.ok(syms.find((s) => s.name === 'mov16'));
    assert.equal(syms.find((s) => s.name === '_malloc')!.isDefinition, false);
    const outline = new DocumentSymbolProvider().onDocumentSymbol(TextDocument.create('file:///t.s45', 'm65-asm', 1, src));
    assert.deepEqual(outline.map((d) => d.name), ['SIZE', '_f', 'mov16', 'top']);
  });
});

describe('member completion', () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'm65types-'));
  fs.writeFileSync(path.join(dir, 't.c'), C_SRC);
  const idx = new WorkspaceIndex(dir);
  idx.scanWorkspace();
  const site = (text: string) => {
    const doc = C_SRC + text;
    const types = new CSymbolScanner().scan('file:///x.c', doc).types;
    return new TypeResolver(idx, types).memberSite(cleanC(doc), doc.length);
  };
  test('variables, parameters, chains, typedefs, casts, macros', () => {
    assert.equal(site('void g(struct node *p) { p->')!.agg.tag, 'node');
    assert.equal(site('void g(node_t *p) { p->ne')!.prefix, 'ne');
    assert.equal(site('void g(node_p p) { p->next->')!.agg.tag, 'node');
    assert.equal(site('void g(struct node *p) { p->in.')!.agg.tag, 'inner');
    assert.equal(site('void g(void) { head.next[1].')!.agg.tag, 'node');
    assert.equal(site('void g(void) { point_t q; q.')!.agg.tag, 'point_t');
    assert.equal(site('void g(void *v) { ((struct regs *)v)->')!.agg.tag, 'regs');
    assert.equal(site('void g(struct node **pp) { (*pp)->')!.agg.tag, 'node');
    assert.equal(site('void g(void) { vic->')!.agg.tag, 'regs');
    assert.equal(site('void g(void) { int k; k.'), null);
    assert.equal(site('void g(void) { x = 1.'), null);
    const m = new TypeResolver(idx, new CSymbolScanner().scan('file:///x.c', C_SRC).types);
    const doc = C_SRC + 'void g(struct node *p) { p->flags = 1; }';
    assert.equal(m.memberAt(cleanC(doc), doc.lastIndexOf('flags'), 'flags')!.member.decl, 'unsigned char flags : 3');
  });
  test('references by name, not in comments or strings; hover comments', () => {
    fs.writeFileSync(path.join(dir, 'u.c'), 'int use(void) { /* add */ return add(1, 2) + add(3, 4); } char *s = "add";\n');
    idx.scanWorkspace();
    const doc = TextDocument.create(pathToFileURL(path.join(dir, 't.c')).toString(), 'c', 1, C_SRC);
    const refs = new ReferencesProvider(idx, () => undefined).onReferences(
      { textDocument: { uri: doc.uri }, position: { line: 21, character: 12 }, context: { includeDeclaration: true } }, doc);
    assert.equal(refs.length, 3, JSON.stringify(refs));
    assert.equal(refs.filter((r) => r.uri.endsWith('u.c')).length, 2);
    const lines = C_SRC.split('\n');
    assert.equal(HoverProvider.commentAbove(lines, 4), 'a node of the list');
    assert.equal(HoverProvider.commentAbove(lines, 21), 'adds one');
    fs.rmSync(dir, { recursive: true, force: true });
  });
  test('identifiers', () => {
    assert.equal(identAt('a.b', 0, false), 'a');
    assert.equal(identAt('  jmp @loop', 8, true), '@loop');
    assert.equal(identAt('  lda cc45.bptop', 9, true), 'cc45.bptop');
  });
});

describe('C to assembly', () => {
  test('a C line\'s .loc: that line, else the next, else the one before', () => {
    const asm = '.loc "/w/a.c", 3\n lda #1\n.loc "/w/a.c", 7\n rts\n.loc "/w/b.c", 5\n';
    assert.equal(asmLineFor(asm, '/w/a.c', 2), 0);
    assert.equal(asmLineFor(asm, '/w/a.c', 4), 2);
    assert.equal(asmLineFor(asm, '/w/a.c', 9), 2);
  });
});

// the linters (#199): cl45 / al45's JSON, run on the text being edited
describe('linters', () => {
  const cl45 = path.join(ROOT, 'bin', 'cl45');
  const al45 = path.join(ROOT, 'bin', 'al45');
  const skip = !fs.existsSync(cl45) || !fs.existsSync(al45) ? 'needs bin/cl45 and bin/al45' : false;

  test('findings from JSON; anything else gives none', () => {
    const f = parseLintJson('[\n {"file": "a.c", "line": 3, "column": 0, "severity": "info", "rule": "mega65-x", "message": "m"}\n]\n');
    assert.deepEqual(f, [{ file: 'a.c', line: 3, column: 1, severity: 'note', message: 'm', rule: 'mega65-x' }]);
    assert.deepEqual(parseLintJson('a.c:1:1: error: no'), []);
    assert.deepEqual(parseLintJson('{}'), []);
  });

  test('a finding\'s fix (#1218); a malformed one is left out', () => {
    const fix = { description: 'Remove the load', edits: [{ line: 4, column: 1, endLine: 5, endColumn: 1, text: '' }] };
    const f = parseLintJson(JSON.stringify([{ file: 'a.s', line: 4, column: 1, severity: 'info', rule: 'mega65-redundant-load', message: 'm', fix }]));
    assert.deepEqual(f[0].fix, fix);
    const bad = parseLintJson(JSON.stringify([{ file: 'a.s', line: 4, column: 1, severity: 'info', rule: 'r', message: 'm',
      fix: { description: 'x', edits: [{ line: 0, column: 1, endLine: 1, endColumn: 1, text: '' }] } }]));
    assert.equal(bad.length, 1);
    assert.equal(bad[0].fix, undefined);
  });

  test('cl45 on unsaved text, its .cc45-lint.yml, a file that does not compile', { skip, timeout: 30000 }, async () => {
    const ws = fs.mkdtempSync(path.join(os.tmpdir(), 'm65lint-'));
    try {
      const file = path.join(ws, 'a.c');
      fs.writeFileSync(file, 'void f(void) { }\n');
      const text = 'void f(void) {\n    *(unsigned char *)0xD020 = 1;\n}\n';
      let r = await runLint('c', cl45, file, text);
      assert.equal(r.diagnostics.length, 1, JSON.stringify(r));
      assert.equal(r.diagnostics[0].rule, 'mega65-io-not-volatile');
      assert.equal(r.diagnostics[0].line, 2);
      assert.equal(r.diagnostics[0].file, file);
      assert.deepEqual(fs.readdirSync(ws), ['a.c']);   // (no copy left)
      // the project's configuration is the document's, not the copy's
      fs.writeFileSync(path.join(ws, '.cc45-lint.yml'), 'c_checks:\n  enabled: ["-mega65-io-not-volatile"]\n');
      r = await runLint('c', cl45, file, text);
      assert.deepEqual(r.diagnostics, []);
      fs.rmSync(path.join(ws, '.cc45-lint.yml'));
      assert.deepEqual((await runLint('c', cl45, file, 'void f(void) { int x = }\n')).diagnostics, []);
      assert.deepEqual((await runLint('c', path.join(ws, 'no-cl45'), file, text)).diagnostics, []);
    } finally {
      fs.rmSync(ws, { recursive: true, force: true });
    }
  });

  test('al45 on assembly', { skip, timeout: 30000 }, async () => {
    const ws = fs.mkdtempSync(path.join(os.tmpdir(), 'm65lint-'));
    try {
      const file = path.join(ws, 'a.s45');
      const text = 'start:\n    lda $10,y\n    rts\n';
      fs.writeFileSync(file, text);
      const r = await runLint('asm', al45, file, text);
      assert.ok(r.diagnostics.length > 0 && r.diagnostics.every((d) => /^mega65-/.test(d.rule ?? '') && d.file === file), JSON.stringify(r));
    } finally {
      fs.rmSync(ws, { recursive: true, force: true });
    }
  });
});

// the server itself, over stdio (needs bin/cc45, bin/ca45 and npm run build)
describe('language server', () => {
  const server = path.join(PKG, 'dist', 'server.js');
  const cc45 = path.join(ROOT, 'bin', 'cc45');
  const skip = !fs.existsSync(server) || !fs.existsSync(cc45) ? 'needs npm run build and bin/cc45' : false;

  test('diagnostics of unsaved text, hover, completion, definition', { skip, timeout: 30000 }, async () => {
    const ws = fs.mkdtempSync(path.join(os.tmpdir(), 'm65lsp-'));
    fs.writeFileSync(path.join(ws, 'h.h'), 'int helper(int a);\n');
    fs.writeFileSync(path.join(ws, 'a.c'), '#include "h.h"\nint helper(int a) { return a + 1; }\n');
    fs.writeFileSync(path.join(ws, 'b.s45'), 'start:\n    lda #1\n    bra start\n');
    fs.mkdirSync(path.join(ws, 'inc'));
    fs.writeFileSync(path.join(ws, 'inc', 'proj.h'), 'int board(int a);\n');
    const srv = spawn('node', [server, '--stdio'], { cwd: ws });
    let buf = Buffer.alloc(0);
    let id = 0;
    const pending = new Map<number, (r: unknown) => void>();
    const diags = new Map<string, { range: { start: { line: number } }; message: string; code?: string; source?: string }[]>();
    srv.stdout.on('data', (d: Buffer) => {
      buf = Buffer.concat([buf, d]);
      for (;;) {
        const h = buf.indexOf('\r\n\r\n');
        if (h < 0) break;
        const len = Number(/Content-Length: (\d+)/.exec(buf.subarray(0, h).toString())![1]);
        if (buf.length < h + 4 + len) break;
        const msg = JSON.parse(buf.subarray(h + 4, h + 4 + len).toString());
        buf = buf.subarray(h + 4 + len);
        if (msg.id !== undefined && pending.has(msg.id)) { pending.get(msg.id)!(msg.result); pending.delete(msg.id); }
        else if (msg.id !== undefined) send({ jsonrpc: '2.0', id: msg.id, result: [{ cc45Path: cc45, ca45Path: path.join(ROOT, 'bin', 'ca45'), cflags: ['-Iinc', '-DBOARD=3'] }] });
        else if (msg.method === 'textDocument/publishDiagnostics') diags.set(msg.params.uri, msg.params.diagnostics);
      }
    });
    const send = (m: object) => { const s = JSON.stringify(m); srv.stdin.write(`Content-Length: ${Buffer.byteLength(s)}\r\n\r\n${s}`); };
    const req = <T>(method: string, params: object) => new Promise<T>((r) => { const i = ++id; pending.set(i, r as (x: unknown) => void); send({ jsonrpc: '2.0', id: i, method, params }); });
    const uri = (f: string) => pathToFileURL(path.join(ws, f)).toString();
    const until = async (f: () => boolean) => { for (let i = 0; i < 100 && !f(); i++) await new Promise((r) => setTimeout(r, 100)); };
    try {
      await req('initialize', { processId: process.pid, rootUri: pathToFileURL(ws).toString(), capabilities: { workspace: { configuration: true } } });
      send({ jsonrpc: '2.0', method: 'initialized', params: {} });
      // the buffer differs from a.c on disk: a missing ';' on line 3
      const text = '#include "h.h"\nint helper(int a) { return a + 1; }\nint main(void) { int x = helper(2) return x; }\n';
      send({ jsonrpc: '2.0', method: 'textDocument/didOpen', params: { textDocument: { uri: uri('a.c'), languageId: 'c', version: 1, text } } });
      send({ jsonrpc: '2.0', method: 'textDocument/didOpen', params: { textDocument: { uri: uri('b.s45'), languageId: 'm65-asm', version: 1, text: fs.readFileSync(path.join(ws, 'b.s45'), 'utf-8') } } });
      await until(() => (diags.get(uri('a.c'))?.length ?? 0) > 0 && diags.has(uri('b.s45')));
      const ad = diags.get(uri('a.c'))!;
      assert.equal(ad.length, 1, JSON.stringify(ad));
      assert.equal(ad[0].range.start.line, 2);
      // (nothing from ca45; al45 has a word on the loop's lda #1)
      assert.ok(diags.get(uri('b.s45'))!.every((d) => d.source === 'al45'), JSON.stringify(diags.get(uri('b.s45'))));
      assert.deepEqual(fs.readdirSync(ws).sort(), ['a.c', 'b.s45', 'h.h', 'inc']);   // (no copies left)

      // m65.cflags (#1209): a header in the project's include folder, a define
      send({ jsonrpc: '2.0', method: 'textDocument/didOpen', params: { textDocument: { uri: uri('q.c'), languageId: 'c', version: 1,
        text: '#include "proj.h"\n#ifndef BOARD\n#error no BOARD\n#endif\nint g(void) { return board(BOARD); }\n' } } });
      await until(() => diags.has(uri('q.c')));
      assert.deepEqual(diags.get(uri('q.c'))!.filter((d) => d.source === 'cc45'), [], JSON.stringify(diags.get(uri('q.c'))));

      const hov = await req<{ contents: { value: string } }>('textDocument/hover', { textDocument: { uri: uri('b.s45') }, position: { line: 1, character: 5 } });
      assert.match(hov.contents.value, /\*\*LDA\*\*/);
      const comp = await req<{ label: string }[]>('textDocument/completion', { textDocument: { uri: uri('a.c') }, position: { line: 2, character: 27 } });
      assert.ok(comp.some((c) => c.label === 'helper'));
      const def = await req<{ uri: string; range: { start: { line: number } } }[]>('textDocument/definition', { textDocument: { uri: uri('a.c') }, position: { line: 2, character: 28 } });
      assert.ok(def.some((d) => d.uri === uri('a.c') && d.range.start.line === 1), JSON.stringify(def));

      // a linter's finding with its rule, beside none from the compiler (#199)
      if (fs.existsSync(path.join(ROOT, 'bin', 'cl45'))) {
        send({ jsonrpc: '2.0', method: 'textDocument/didOpen', params: { textDocument: { uri: uri('l.c'), languageId: 'c', version: 1,
          text: 'void poke(void) {\n    *(unsigned char *)0xD020 = 1;\n}\n' } } });
        await until(() => (diags.get(uri('l.c'))?.length ?? 0) > 0);
        const ld = diags.get(uri('l.c'))!;
        assert.equal(ld.length, 1, JSON.stringify(ld));
        assert.equal(ld[0].code, 'mega65-io-not-volatile');
        assert.equal(ld[0].source, 'cl45');
        assert.equal(ld[0].range.start.line, 1);
      }

      // a finding's fix as a quick fix (#1218): from the diagnostic's data, or
      // the published one when a client sends no data back
      if (fs.existsSync(path.join(ROOT, 'bin', 'al45'))) {
        send({ jsonrpc: '2.0', method: 'textDocument/didOpen', params: { textDocument: { uri: uri('r.s45'), languageId: 'm65-asm', version: 1,
          text: 'start:\n    lda #0\n    lda #0\n    sta $d020\n    rts\n' } } });
        await until(() => (diags.get(uri('r.s45')) ?? []).some((d) => d.code === 'mega65-redundant-load'));
        const rd = diags.get(uri('r.s45'))!.find((d) => d.code === 'mega65-redundant-load')! as unknown as { data?: unknown };
        type Action = { title: string; kind: string; edit: { changes: Record<string, { range: { start: { line: number; character: number }; end: { line: number } }; newText: string }[]> } };
        for (const d of [rd, { ...rd, data: undefined }]) {
          const acts = await req<Action[]>('textDocument/codeAction', { textDocument: { uri: uri('r.s45') },
            range: (d as unknown as { range: object }).range, context: { diagnostics: [d] } });
          assert.equal(acts.length, 1, JSON.stringify(acts));
          assert.equal(acts[0].title, 'Remove the load');
          assert.equal(acts[0].kind, 'quickfix');
          assert.deepEqual(acts[0].edit.changes[uri('r.s45')],
            [{ range: { start: { line: 2, character: 0 }, end: { line: 3, character: 0 } }, newText: '' }]);
        }
      }

      // a .c file another editor opens as 'cpp' is still C
      send({ jsonrpc: '2.0', method: 'textDocument/didOpen', params: { textDocument: { uri: uri('p.c'), languageId: 'cpp', version: 1,
        text: 'int main(void) { return 0 }\n' } } });
      await until(() => (diags.get(uri('p.c'))?.length ?? 0) > 0);
      assert.equal(diags.get(uri('p.c'))![0].source, 'cc45', JSON.stringify(diags.get(uri('p.c'))));

      // the outline, references, members of a library struct, the assembly
      const syms = await req<{ name: string }[]>('textDocument/documentSymbol', { textDocument: { uri: uri('a.c') } });
      assert.deepEqual(syms.map((x) => x.name), ['helper', 'main']);
      const refs = await req<{ uri: string }[]>('textDocument/references', { textDocument: { uri: uri('a.c') }, position: { line: 1, character: 5 }, context: { includeDeclaration: true } });
      assert.ok(refs.some((r) => r.uri === uri('h.h')) && refs.filter((r) => r.uri === uri('a.c')).length === 2, JSON.stringify(refs));
      const vtext = '#include <mega65.h>\nvoid f(void) { vic4->bor }\n';
      send({ jsonrpc: '2.0', method: 'textDocument/didOpen', params: { textDocument: { uri: uri('v.c'), languageId: 'c', version: 1, text: vtext } } });
      // (the library's headers are indexed after the workspace)
      let members: { label: string }[] = [];
      for (let i = 0; i < 50 && members.length === 0; i++) {
        members = await req<{ label: string }[]>('textDocument/completion', { textDocument: { uri: uri('v.c') }, position: { line: 1, character: 24 }, context: { triggerKind: 1 } });
        if (members.length === 0) await new Promise((r) => setTimeout(r, 100));
      }
      assert.ok(members.some((x) => x.label === 'border') && members.every((x) => x.label.startsWith('bor')), JSON.stringify(members));
      const vh = await req<{ contents: { value: string } }>('textDocument/hover', { textDocument: { uri: uri('v.c') }, position: { line: 1, character: 17 } });
      assert.match(vh.contents.value, /struct vic4_regs/);
      assert.match(vh.contents.value, /<mega65\.h>/);
      // (with the error: cc45's message; corrected: the assembly)
      const bad = await req<{ error?: string }>('m65/assembly', { uri: uri('a.c'), line: 1 });
      assert.match(bad.error ?? '', /Expected ';'/);
      send({ jsonrpc: '2.0', method: 'textDocument/didChange', params: { textDocument: { uri: uri('a.c'), version: 2 },
        contentChanges: [{ text: text.replace('helper(2) return', 'helper(2); return') }] } });
      const asm = await req<{ uri: string; line: number }>('m65/assembly', { uri: uri('a.c'), line: 1 });
      assert.ok(asm.uri && asm.uri.endsWith('/a.s45'), JSON.stringify(asm));
      const asmLines = fs.readFileSync(fileURLToPath(asm.uri), 'utf-8').split('\n');
      assert.match(asmLines[asm.line], /\.loc ".*a\.c", 2/);
      const back = await req<{ uri: string; line: number }>('m65/source', { uri: asm.uri, line: asm.line + 1 });
      assert.deepEqual(back, { uri: uri('a.c'), line: 1 });
    } finally {
      srv.kill();
      fs.rmSync(ws, { recursive: true, force: true });
    }
  });
});
