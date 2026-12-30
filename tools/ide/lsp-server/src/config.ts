import * as fs from 'fs';
import * as path from 'path';

/** The m65.* settings (VS Code's names; other editors send the same object) */
export interface M65Settings {
  cc45Path?: string;
  ca45Path?: string;
  cl45Path?: string;
  al45Path?: string;
  lint?: { enabled?: boolean };
  diagnostics?: { debounceMs?: number };
  indexer?: { exclude?: string[] };
  /** the project's own arguments for cc45 / cl45 and ca45 / al45 (#1209): -I, -D, ... */
  cflags?: string[] | string;
  asflags?: string[] | string;
  /** the machine (cc45 --target): "mega65" (the default) or "c64" */
  target?: string;
}

export interface ResolvedSettings {
  cc45Path: string;
  ca45Path: string;
  /** the linters (#199): cl45 beside cc45, al45 beside ca45 unless set */
  cl45Path: string;
  al45Path: string;
  lint: boolean;
  debounceMs: number;
  exclude: string[];
  /** the project's arguments, expanded (resolveFlags) */
  cflags: string[];
  asflags: string[];
}

export const DEFAULT_EXCLUDE = ['node_modules', '.git', 'bin', 'obj', 'build'];

function onPath(name: string): string | null {
  for (const d of (process.env.PATH || '').split(path.delimiter)) {
    if (!d) continue;
    const p = path.join(d, name);
    try {
      if (fs.statSync(p).isFile()) return p;
    } catch { /* not here */ }
  }
  return null;
}

/**
 * A tool's path: the setting (${workspaceFolder} and ~ expanded, relative to
 * the workspace), else the workspace's bin/<tool>, else <tool> on the PATH.
 */
export function resolveTool(setting: string | undefined, tool: string, workspace: string): string {
  const expand = (p: string) => {
    let s = p.replace(/\$\{workspaceFolder\}|\$\{workspaceRoot\}/g, workspace);
    if (s.startsWith('~/')) s = path.join(process.env.HOME || '', s.slice(2));
    return path.isAbsolute(s) ? s : path.join(workspace, s);
  };
  if (setting && setting.trim()) {
    const p = expand(setting.trim());
    if (fs.existsSync(p)) return p;
    // (the default setting names the workspace's bin/; a workspace without
    // one uses the installed tool)
    if (!/\$\{workspace(Folder|Root)\}\/bin\//.test(setting) && setting.trim() !== `bin/${tool}`) return p;
  }
  const local = path.join(workspace, 'bin', tool);
  if (fs.existsSync(local)) return local;
  return onPath(tool) || local;
}

/** the arguments the server gives the tools itself: a project's are dropped */
const OWN_FLAGS = new Set(['-c', '-S', '-E']);

/**
 * A project's arguments for the tools (m65.cflags / m65.asflags, #1209): a
 * list (or one string, split at spaces); ${workspaceFolder} expanded in each,
 * ~/ at the start of a path; an -I folder not absolute taken from the
 * workspace (the tools run in the file's folder). Arguments that would change
 * what the server runs (-c, -S, -E, -o and its file) are dropped.
 */
export function resolveFlags(s: string[] | string | undefined | null, workspace: string): string[] {
  const list = Array.isArray(s) ? s.filter((a): a is string => typeof a === 'string')
    : typeof s === 'string' ? s.trim().split(/\s+/) : [];
  const home = (p: string) => (p.startsWith('~/') ? path.join(process.env.HOME || '', p.slice(2)) : p);
  const dir = (p: string) => { const h = home(p); return path.isAbsolute(h) ? h : path.join(workspace, h); };
  const out: string[] = [];
  for (let i = 0; i < list.length; i++) {
    const a = list[i].trim().replace(/\$\{workspaceFolder\}|\$\{workspaceRoot\}/g, workspace);
    if (!a) continue;
    if (OWN_FLAGS.has(a)) continue;
    if (a === '-o') { i++; continue; }
    if (a.startsWith('-o')) continue;
    if (a === '-I') {
      if (i + 1 < list.length) out.push('-I', dir(list[++i].trim().replace(/\$\{workspaceFolder\}|\$\{workspaceRoot\}/g, workspace)));
      continue;
    }
    if (a.startsWith('-I')) { out.push('-I' + dir(a.slice(2))); continue; }
    out.push(home(a));
  }
  return out;
}

/** the -I folders of a project's arguments (resolveFlags'), for the index */
export function includeDirs(flags: string[]): string[] {
  const out: string[] = [];
  for (let i = 0; i < flags.length; i++) {
    if (flags[i] === '-I' && i + 1 < flags.length) out.push(flags[++i]);
    else if (flags[i].startsWith('-I') && flags[i].length > 2) out.push(flags[i].slice(2));
  }
  return out;
}

/** A linter's path: the setting, else beside its compiler (they are links to it), else as any tool */
function resolveLinter(setting: string | undefined, tool: string, beside: string, workspace: string): string {
  if (setting && setting.trim()) return resolveTool(setting, tool, workspace);
  const p = path.join(path.dirname(beside), tool);
  return fs.existsSync(p) ? p : resolveTool(undefined, tool, workspace);
}

export function resolveSettings(s: M65Settings | undefined | null, workspace: string): ResolvedSettings {
  const d = s?.diagnostics?.debounceMs;
  const cc45Path = resolveTool(s?.cc45Path, 'cc45', workspace);
  const ca45Path = resolveTool(s?.ca45Path, 'ca45', workspace);
  return {
    cc45Path,
    ca45Path,
    cl45Path: resolveLinter(s?.cl45Path, 'cl45', cc45Path, workspace),
    al45Path: resolveLinter(s?.al45Path, 'al45', ca45Path, workspace),
    lint: s?.lint?.enabled !== false,
    debounceMs: typeof d === 'number' && d >= 0 ? d : 500,
    exclude: Array.isArray(s?.indexer?.exclude) ? s!.indexer!.exclude! : DEFAULT_EXCLUDE,
    cflags: withTarget(s?.target, resolveFlags(s?.cflags, workspace)),
    asflags: withTarget(s?.target, resolveFlags(s?.asflags, workspace)),
  };
}

/** m65.target: --target=<name> first, unless the flags name a target themselves */
export function withTarget(target: string | undefined, flags: string[]): string[] {
  const t = typeof target === 'string' ? target.trim() : '';
  if (!t || t === 'mega65' || flags.some((a) => a.startsWith('--target'))) return flags;
  return ['--target=' + t, ...flags];
}
