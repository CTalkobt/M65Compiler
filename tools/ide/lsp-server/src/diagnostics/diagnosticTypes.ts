export interface ParsedDiagnostic {
  file: string;
  line: number;
  column: number;
  severity: 'error' | 'warning' | 'note';
  message: string;
  /** a linter's finding: its rule (mega65-...) */
  rule?: string;
  /** what would satisfy the rule (#1218): al45 / cl45's "fix" */
  fix?: LintFix;
}

/** A finding's fix as the linters write it: 1-based lines and columns, the end exclusive */
export interface LintFix {
  description: string;
  edits: { line: number; column: number; endLine: number; endColumn: number; text: string }[];
}

export interface DiagnosticRunResult {
  uri: string;
  diagnostics: ParsedDiagnostic[];
  generationId: number;
}
