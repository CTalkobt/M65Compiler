import * as fs from 'fs';
import * as path from 'path';

// The tables in data/ (scripts/gen-data.mjs makes all but c-keywords.json)

export interface KeywordInfo { name: string; type: string; description: string }
export interface OpcodeMode {
  mode: string; opcode: number; bytes: string; cycles40: number | null;
  /** the 6502's (6510's) too, and its cycles at 1 MHz */
  on6502?: boolean; cycles6502?: number;
}
export interface MachineSymbol { name: string; address: number; description: string }
/**
 * The CPU an assembly source is for (#1309): '45gs02', '6502' (.cpu 6502 /
 * --cpu 6502: its documented instructions only), or 'c64' (--target=c64: the
 * 45GS02's code that ca45 lowers to the 6502's, so all of it, the 6502's
 * cycles where an instruction is the 6502's own)
 */
export type Cpu = '45gs02' | '6502' | 'c64';
export interface OpcodeInfo {
  mnemonic: string; description: string; flags: string[]; modes: OpcodeMode[];
  simulated?: boolean; syntax?: string;
}
export interface DirectiveInfo { name: string; description: string; syntax: string; example?: string }
export interface FunctionInfo {
  name: string; header: string; signature: string; doc: string;
  /** not in the C64's library (lib/build/c64/c64.lib; #1425) */
  mega65Only?: boolean;
}
export interface PragmaInfo { name: string; syntax: string; description: string }

export interface ReferenceData {
  keywords: Map<string, KeywordInfo>;
  opcodes: Map<string, OpcodeInfo>;       // lower-case mnemonic
  directives: Map<string, DirectiveInfo>; // lower-case, without the dot
  functions: Map<string, FunctionInfo>;
  pragmas: PragmaInfo[];
  /** lib/symbols' names by machine: mega65, c64 */
  machineSymbols: Map<string, MachineSymbol[]>;
}

function load<T>(dir: string, file: string, key: string): T[] {
  try {
    const p = path.join(dir, file);
    if (!fs.existsSync(p)) return [];
    const v = JSON.parse(fs.readFileSync(p, 'utf-8'))[key];
    return Array.isArray(v) ? v : [];
  } catch (err) {
    console.error(`[data] ${file}: ${err}`);
    return [];
  }
}

/** data/ beside the server (dist/data in the extension, ../data in the package) */
export function findDataDir(serverDir: string): string {
  for (const d of [path.join(serverDir, 'data'), path.join(serverDir, '..', 'data')]) {
    if (fs.existsSync(path.join(d, 'opcodes.json'))) return d;
  }
  return path.join(serverDir, '..', 'data');
}

export function loadReferenceData(dir: string): ReferenceData {
  const data: ReferenceData = {
    keywords: new Map(), opcodes: new Map(), directives: new Map(), functions: new Map(), pragmas: [],
    machineSymbols: new Map(),
  };
  try {
    const p = path.join(dir, 'machine-symbols.json');
    if (fs.existsSync(p)) {
      const m = JSON.parse(fs.readFileSync(p, 'utf-8')).machines || {};
      for (const k of Object.keys(m)) if (Array.isArray(m[k])) data.machineSymbols.set(k, m[k]);
    }
  } catch (err) {
    console.error(`[data] machine-symbols.json: ${err}`);
  }
  for (const k of load<KeywordInfo>(dir, 'c-keywords.json', 'keywords')) data.keywords.set(k.name, k);
  for (const o of load<OpcodeInfo>(dir, 'opcodes.json', 'opcodes')) data.opcodes.set(o.mnemonic.toLowerCase(), o);
  for (const d of load<DirectiveInfo>(dir, 'directives.json', 'directives')) data.directives.set(d.name.toLowerCase(), d);
  for (const f of load<FunctionInfo>(dir, 'stdlib-functions.json', 'functions')) data.functions.set(f.name, f);
  data.pragmas = load<PragmaInfo>(dir, 'pragmas.json', 'pragmas');
  console.error(`[data] ${data.keywords.size} keywords, ${data.opcodes.size} instructions, ${data.directives.size} directives, ` +
    `${data.functions.size} library functions, ${data.pragmas.length} pragmas`);
  return data;
}

export function isAsm(languageId: string, uri: string): boolean {
  return languageId === 'm65-asm' || /\.(s45|asm|inc|s)$/i.test(uri);
}

/** The word at a column: identifiers, .directives, @local labels, add.16 */
export function wordAt(line: string, column: number): { word: string; start: number; end: number } | null {
  const ch = /[A-Za-z0-9_.@]/;
  let start = Math.min(column, line.length);
  let end = start;
  while (start > 0 && ch.test(line[start - 1])) start--;
  while (end < line.length && ch.test(line[end])) end++;
  if (start === end) return null;
  return { word: line.substring(start, end), start, end };
}

/**
 * The CPU of an assembly source: its .cpu directive, else --cpu / --target
 * in the project's asflags, else the 45GS02
 */
export function cpuOf(text: string, asflags: string[]): Cpu {
  const d = /^[ \t]*(?:[A-Za-z_@][\w.]*:)?[ \t]*\.cpu[ \t]+"?_?([A-Za-z0-9]+)/im.exec(text);
  if (d) {
    const n = d[1].toLowerCase();
    if (n === '6502' || n === '6510') return '6502';
    if (n === '45gs02' || n === '4510' || n === 'm65') return '45gs02';
  }
  let cpu: Cpu = '45gs02';
  for (let i = 0; i < asflags.length; i++) {
    const a = asflags[i];
    const v = a === '--cpu' ? asflags[i + 1] ?? '' : a.startsWith('--cpu=') ? a.slice(6) : null;
    if (v !== null) { if (v === '6502' || v === '6510') return '6502'; continue; }
    const t = a === '--target' ? asflags[i + 1] ?? '' : a.startsWith('--target=') ? a.slice(9) : null;
    if (t === 'c64' || t === 'c64u') cpu = 'c64';
  }
  return cpu;
}

/** The machine a CPU's code runs on: its ROM and I/O names */
/** a library function's hover text; under --target=c64 one the C64's library lacks says so (#1425) */
export function functionMarkdown(f: FunctionInfo, c64: boolean): string {
  const note = c64 && f.mega65Only ? '\n\n(MEGA65 only): not in the C64\'s library (--target=c64)' : '';
  return `\`\`\`c\n${f.signature}\n\`\`\`\n${f.doc ? f.doc + '\n\n' : ''}<${f.header}>${note}`;
}

export function machineOf(cpu: Cpu): string {
  return cpu === '45gs02' ? 'mega65' : 'c64';
}

/** The instruction for the CPU: undefined where the 6502 has none of its modes */
export function opcodeFor(o: OpcodeInfo, cpu: Cpu): OpcodeInfo | undefined {
  if (cpu !== '6502') return o;
  if (o.simulated) return undefined;
  const modes = o.modes.filter((m) => m.on6502);
  if (!modes.length) return undefined;
  // (the 6502's NOP is ca45's EOM: the same opcode, $EA)
  return o.mnemonic === 'EOM' ? { ...o, mnemonic: 'NOP', description: 'No operation', modes } : { ...o, modes };
}

export function opcodeMarkdown(o: OpcodeInfo, cpu: Cpu = '45gs02'): string {
  let s = `**${o.mnemonic}**${o.simulated ? ' (ca45 simulated instruction)' : ''} — ${o.description}`;
  if (o.syntax) s += `\n\n\`${o.syntax}\``;
  if (o.flags.length) s += `\n\nFlags: ${o.flags.join(' ')}`;
  if (cpu === '45gs02') {
    if (o.modes.length) {
      s += '\n\n| mode | bytes | cycles (40 MHz) |\n|---|---|---|\n';
      s += o.modes.map((m) => `| ${m.mode || '(implied)'} | ${m.bytes} | ${m.cycles40 ?? ''} |`).join('\n');
    }
    return s;
  }
  if (o.modes.length) {
    s += '\n\n| mode | bytes | cycles (6510) |\n|---|---|---|\n';
    s += o.modes.map((m) => `| ${m.mode || '(implied)'} | ${m.on6502 ? m.bytes : '(lowered)'} | ${m.on6502 ? m.cycles6502 ?? '' : ''} |`).join('\n');
  }
  if (cpu === 'c64' && (o.simulated || o.modes.some((m) => !m.on6502)))
    s += '\n\n(lowered): not the 6502\'s; ca45 --target=c64 writes it as several 6502 instructions (the Z register is $02)';
  return s;
}

/** A machine symbol's hover */
export function machineSymbolMarkdown(s: MachineSymbol, machine: string): string {
  const hex = '$' + s.address.toString(16).toUpperCase().padStart(4, '0');
  return `**${s.name}** = ${hex}${s.description ? ' — ' + s.description : ''}\n\n(${machine === 'c64' ? 'C64' : 'MEGA65'} symbols, lib/symbols/${machine}.sym)`;
}

/** The identifier at a column: C names; in assembly also @local labels and dotted names (cc45.bptop) */
export function identAt(line: string, column: number, asm: boolean): string | null {
  const ch = asm ? /[A-Za-z0-9_.@]/ : /[A-Za-z0-9_]/;
  let start = Math.min(column, line.length);
  let end = start;
  while (start > 0 && ch.test(line[start - 1])) start--;
  while (end < line.length && ch.test(line[end])) end++;
  let w = line.substring(start, end).replace(/^\.+|\.+$/g, '');
  if (!w || /^\d/.test(w)) return null;
  if (asm && w.startsWith('.') ) w = w.slice(1);
  return w;
}
