#include <iostream>
#include "Logger.hpp"
#include "AsmMacro.hpp"
#include <set>
#include <regex>
#include <string>
#include <vector>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <thread>
#include <chrono>
#include <sys/stat.h>
#include <pwd.h>
#include <unistd.h>
#include <cctype>
#include <filesystem>
#include <map>
#include "AssemblerLexer.hpp"
#include "AssemblerParser.hpp"
#include "Preprocessor.hpp"
#include "AssemblerGenerator.hpp"
#include "M65Emitter.hpp"
#include "O45Emitter.hpp"
#include "Version.hpp"
#include "Diagnostic.hpp"
#include "AsmLint.hpp"
#include "AsmStyle.hpp"
#include "Lint.hpp"
#include "DepFile.hpp"

// Phase 4.1: Load configuration from config file
static std::vector<std::string> loadConfigFile(const std::string& configPath) {
    std::vector<std::string> args;
    std::ifstream file(configPath);
    if (!file.is_open()) {
        return args;
    }

    std::string line;
    while (std::getline(file, line)) {
        // Trim whitespace
        size_t start = line.find_first_not_of(" \t\r\n");
        size_t end = line.find_last_not_of(" \t\r\n");

        // Skip empty lines and comments
        if (start == std::string::npos || line[start] == '#') {
            continue;
        }

        line = line.substr(start, end - start + 1);
        if (!line.empty()) {
            args.push_back(line);
        }
    }
    file.close();
    return args;
}

// Phase 4.1: Get home directory
static std::string getHomeDirectory() {
    const char* home = std::getenv("HOME");
    if (home) {
        return std::string(home);
    }

    struct passwd* pw = getpwuid(getuid());
    if (pw) {
        return std::string(pw->pw_dir);
    }

    return "";
}

// Phase 4.1: Get config file path (~/.config/m65/ca45.conf)
static std::string getConfigFilePath() {
    std::string home = getHomeDirectory();
    if (home.empty()) {
        return "";
    }
    return home + "/.config/m65/ca45.conf";
}

// Phase 4.2: Get project config file path (.ca45rc in current directory)
static std::string getProjectConfigFilePath() {
    return ".ca45rc";
}

// al45's own help (#641: it printed ca45's, which names none of its options)
static void printHelpLint() {
    std::cout << "Usage: al45 [options] <input_file.s45>\n"
                 "The assembly linter: ca45's front end over a file, MEGA65 rules, no output file.\n"
                 "  -c                  Lint as a relocatable object (what ca45 -c assembles): the profile is cc45\n"
                 "  --checks=LIST       Rules on or off: globs, '-' removes (--checks=mega65-*,-mega65-unused-label);\n"
                 "                      the style rules are off until named: --checks='mega65-style-*' (af45 lays a\n"
                 "                      file out as they describe)\n"
                 "  --disable=ID[,ID]   Rules off\n"
                 "  --severity=ID=LEVEL A rule's level: off, info, warning, error\n"
                 "  --profile=P         cc45 or standalone\n"
                 "  --config=FILE       This configuration, not ~/.config/m65/cc45-lint.yml and .cc45-lint.yml\n"
                 "  --format=F          text (default), json or sarif\n"
                 "  --list-rules        The rules: id, level in force, profile, summary\n"
                 "  --explain=ID        A rule in full\n"
                 "  --suggest-clobbers  Each proc's .reg_clobbers / .flag_clobbers as its code has them\n"
                 "  -I -D --cpu         As ca45\n"
                 "  -v ... -vvvv        Log to stderr\n"
                 "  -?, -h, --help      This help; -V, --version: the version\n"
                 "Exit status 1 when a finding is an error. See doc/bin/al45.md.\n";
}

static void printHelpGeneral() {
    std::cout << "ca45 — 45GS02 Assembler for MEGA65\n\n";
    std::cout << "Usage: ca45 [options] <input_file.s>\n\n";
    std::cout << "Options by category:\n";
    std::cout << "  Input/Output:    -c, -o, -L, -l, --dry-run, --source-map, --watch, --cpu\n";
    std::cout << "  Optimization:    -O, -P, --experimental\n";
    std::cout << "  Debugging:       -v ... -vvvv, -Roptimizer, -Rmachstate, --emulator\n";
    std::cout << "  Preprocessor:    -D, -I\n";
    std::cout << "  Diagnostics:     -Woverflow, -Wunderflow\n";
    std::cout << "  General:         -?, -V\n\n";
    std::cout << "Configuration (precedence: CLI > Environment > Project > Global):\n";
    std::cout << "  Global:  ~/.config/m65/ca45.conf (default settings)\n";
    std::cout << "  Project: .ca45rc in current directory (per-project overrides)\n";
    std::cout << "  Env:     CA45_OPTIMIZE, CA45_WARNINGS environment variables\n";
    std::cout << "  CLI:     Command-line arguments (highest priority)\n";
    std::cout << "  Format:  One option per line, comments start with #\n\n";
    std::cout << "Environment variables:\n";
    std::cout << "  CA45_OPTIMIZE=<level>  Set optimization level (0, 1, 2, 3)\n";
    std::cout << "  CA45_WARNINGS=<list>   Warning flags separated by commas or colons (overflow,underflow)\n";
    std::cout << "  CC45_INCLUDE=<paths>   Colon-separated include search paths\n\n";
    std::cout << "Use --help=<section> for detailed help. Example: ca45 --help=input-output\n";
    std::cout << "Available sections: input-output, optimization, debugging, preprocessor, diagnostics\n";
}

static void printHelpInputOutput() {
    std::cout << "Input/Output Options:\n\n";
    std::cout << "  -c                 Produce relocatable .o45 object file instead of binary\n";
    std::cout << "  -ffunction-sections  With -c: a section per proc (and per .split), so ln45 can\n";
    std::cout << "                     drop the unused ones (as .function_sections in the source)\n";
    std::cout << "                     Default: produces flat binary (.bin)\n\n";
    std::cout << "  -o <filename>      Specify output filename\n";
    std::cout << "                     Default: out.bin (or out.o45 with -c)\n";
    std::cout << "                     If filename ends in .prg, a 2-byte load address header is added\n";
    std::cout << "                     Example: ca45 -o program.prg input.s45\n\n";
    std::cout << "  -L <filename>      Generate assembly listing file\n";
    std::cout << "                     Useful for inspecting generated code and symbol table\n";
    std::cout << "                     Example: ca45 -L listing.txt input.s45\n\n";
    std::cout << "  -l <level>         Output level, 1 or 2\n";
    std::cout << "                     1 = Binary (default)\n";
    std::cout << "                     2 = Expanded Assembly to the -o file instead of a binary\n\n";
    std::cout << "  --dry-run          Validate assembly without generating output\n";
    std::cout << "                     Useful for checking syntax and finding errors\n";
    std::cout << "                     Reports symbol count, instruction count, and size estimates\n";
    std::cout << "                     Example: ca45 --dry-run input.s45\n\n";
    std::cout << "  --source-map <file> Generate source-to-address mapping file\n";
    std::cout << "                     Maps binary addresses back to source lines for debugging\n";
    std::cout << "                     Shows address, source location, and original source code\n";
    std::cout << "                     Example: ca45 --source-map map.txt input.s45\n\n";
    std::cout << "  --cpu <name>       The CPU the code is for: 45gs02 (default; 4510) or 6502 (6510)\n";
    std::cout << "                     6502: only its instructions (others are errors), and none of the\n";
    std::cout << "                     optimizer's 45GS02 rewrites (JSR -> BSR, JMP -> BRA, 16-bit branches)\n";
    std::cout << "                     A .cpu directive in the source overrides it\n";
    std::cout << "                     Example: ca45 --cpu 6502 -o c64.prg input.s\n\n";
    std::cout << "  --emulator          Launch emulator with assembled output\n";
    std::cout << "                     Automatically detects available emulator (VICE, etc.)\n";
    std::cout << "                     Output file must be .prg format for emulator loading\n";
    std::cout << "                     Example: ca45 --emulator -o program.prg input.s45\n\n";
    std::cout << "  --emulator-path <path>\n";
    std::cout << "                     Path to emulator executable (overrides auto-detection)\n";
    std::cout << "                     Example: ca45 --emulator --emulator-path /usr/bin/x64 input.s45\n\n";
    std::cout << "  --watch            Watch input file for changes and reassemble automatically\n";
    std::cout << "                     Useful for continuous development workflow\n";
    std::cout << "                     Checks for changes every second\n";
    std::cout << "                     Example: ca45 --watch -o program.bin input.s45\n";
}

static void printHelpOptimization() {
    std::cout << "Optimization Options:\n\n";
    std::cout << "  -O<level>          Optimization level (default: -O2)\n";
    // (#731: the levels said 1 = basic, 3 = aggressive; only 0 differs)
    std::cout << "                     0 = none (no optimization)\n";
    std::cout << "                     1, 2, 3 = every pass (the same passes at each; any other\n";
    std::cout << "                     -O<n> is -O2); -P / -PNo pick passes\n";
    std::cout << "                     Example: ca45 -O3 input.s45\n\n";
    std::cout << "  -P<OptName>        Enable individual optimization (after -O level)\n";
    std::cout << "  -PNo<OptName>      Disable individual optimization (-PNoNoOpBra: the NoOpBra pass)\n";
    std::cout << "                     Options: RedundantLoad, DeadStore, TailCall, JmpBra,\n";
    std::cout << "                     CmpElimination, BranchInvert, JSRRelocate, QuadMove, etc.\n";
    std::cout << "                     Example: ca45 -O2 -PNoRedundantLoad input.s45\n\n";
    std::cout << "  --experimental     Enable experimental optimizations (none at present)\n";
}

static void printHelpDebugging() {
    std::cout << "Debugging Options:\n\n";
    std::cout << "  -v                 Log to stderr ([ca45:INFO] ...): the phases\n";
    std::cout << "                     (preprocessing, lexing, parsing)\n";
    std::cout << "  -vv, -vvv          More detail (DEBUG, DEEP); cumulative, -v0 off\n";
    std::cout << "  -vvvv              Also every token (TRACE)\n\n";
    std::cout << "  -Roptimizer        Report optimizer actions to stderr\n";
    std::cout << "                     Shows which optimizations are applied\n";
    std::cout << "                     Example: ca45 -Roptimizer input.s45 2>&1 | grep -i elim\n\n";
    std::cout << "  -Rmachstate        Trace MachineState register/flag tracking\n";
    std::cout << "                     Low-level debugging of optimizer state\n";
}

static void printHelpPreprocessor() {
    std::cout << "Preprocessor Options:\n\n";
    std::cout << "  -D<name>=<value>   Define a symbol (visible to assembler)\n";
    std::cout << "                     Example: ca45 -DMY_CONST=42 input.s45\n";
    std::cout << "                     Hex values: -DADDR=$2000, binary: -DMASK=%11110000\n\n";
    std::cout << "  -D<name>           Define a symbol with value 1\n";
    std::cout << "                     Example: ca45 -DDEBUG_MODE input.s45\n\n";
    std::cout << "  -MD                Also write a make dependency file: the output, the source and every file\n";
    std::cout << "                     it #include's / .include's or .binary's (named as the output, .d;\n";
    std::cout << "                     -MF <file> another name)\n\n";
    std::cout << "  -I<path>           Add include search path\n";
    std::cout << "                     Searched in order for .include directives\n";
    std::cout << "                     Example: ca45 -Ilib/ -Iinclude/ input.s45\n";
    std::cout << "                     Can be used multiple times\n\n";
    std::cout << "  CC45_INCLUDE       Environment variable for include paths (colon-separated)\n";
    std::cout << "                     Example: CC45_INCLUDE=lib/:include/ ca45 input.s45\n";
}

static void printHelpDiagnostics() {
    std::cout << "Diagnostic Warnings:\n\n";
    std::cout << "  -Woverflow         Warn when immediate or address values overflow\n";
    std::cout << "                     Default: silent (values silently truncate)\n";
    std::cout << "                     Shows: original value and truncated result\n";
    std::cout << "                     Example: ca45 -Woverflow input.s45\n\n";
    std::cout << "  -Wunderflow        Warn when negative values are used in addresses\n";
    std::cout << "                     Default: silent\n";
    std::cout << "                     Example: ca45 -Wunderflow input.s45\n";
}

static time_t getFileModificationTime(const std::string& filename) {
    struct stat stat_buf;
    if (stat(filename.c_str(), &stat_buf) == 0) {
        return stat_buf.st_mtime;
    }
    return 0;
}

static bool launchEmulatorWithBinary(const std::string& binaryPath, const std::string& customEmulatorPath) {
    // Phase 3.3: Launch emulator with assembled binary
    std::string emuPath = customEmulatorPath;

    // If no custom path, try common emulator locations
    if (emuPath.empty()) {
        const char* candidates[] = {
            "x64",           // VICE C64 emulator
            "x64sc",         // VICE C64 (SuperCPU mode)
            "mega65",        // MEGA65 emulator
            "mega65_emu",    // Alternative MEGA65 name
            "/usr/bin/x64",  // Linux typical path
            "/usr/local/bin/x64"
        };
        for (const char* candidate : candidates) {
            // Simple existence check - would need to use stat() for robust check
            std::string cmd = std::string("which ") + candidate + " >/dev/null 2>&1";
            if (system(cmd.c_str()) == 0) {
                emuPath = candidate;
                break;
            }
        }
    }

    if (emuPath.empty()) {
        std::cerr << "Warning: No emulator found. Set path with --emulator-path <path>" << std::endl;
        return false;
    }

    // Build command to launch emulator with binary
    std::string cmd = emuPath + " \"" + binaryPath + "\" 2>/dev/null &";
    int result = system(cmd.c_str());

    if (result == 0) {
        std::cout << "Launching emulator: " << emuPath << std::endl;
        return true;
    }
    return false;
}

// The source files of the statements, for the map and the listing (#381):
// a statement's line is a line of its own file (Statement::asmFile, an
// #include's / .include's; empty for the main source), so its text is read
// from that file, not from the preprocessed source (where an include's lines
// are in the middle and the main file's numbers no longer match)
class SourceFiles {
public:
    explicit SourceFiles(const std::string& mainFile) : mainFile_(mainFile) {
        namespace fs = std::filesystem;
        std::error_code ec;
        mainDir_ = fs::absolute(fs::path(mainFile), ec).parent_path();
    }
    const std::string& file(const AssemblerParser::Statement& st) const {
        return st.asmFile.empty() ? mainFile_ : st.asmFile;
    }
    // the file's name as the map shows it: relative to the main source's directory
    std::string display(const std::string& f) {
        namespace fs = std::filesystem;
        auto it = names_.find(f);
        if (it != names_.end()) return it->second;
        std::error_code ec;
        fs::path abs = fs::absolute(fs::path(f), ec);
        std::string name = f;
        if (!ec) {
            fs::path rel = abs.lexically_normal().lexically_relative(mainDir_.lexically_normal());
            if (!rel.empty() && *rel.begin() != "..") name = rel.generic_string();
            else name = abs.lexically_normal().generic_string();
        }
        return names_[f] = name;
    }
    // line n (from 1) of the file, "" when there is none
    const std::string& line(const std::string& f, int n) {
        static const std::string none;
        auto it = lines_.find(f);
        if (it == lines_.end()) {
            std::vector<std::string> v;
            std::ifstream in(f);
            std::string l;
            while (std::getline(in, l)) {
                if (!l.empty() && l.back() == '\r') l.pop_back();
                v.push_back(l);
            }
            it = lines_.emplace(f, std::move(v)).first;
        }
        return n > 0 && n <= (int)it->second.size() ? it->second[n - 1] : none;
    }
private:
    std::string mainFile_;
    std::filesystem::path mainDir_;
    std::map<std::string, std::vector<std::string>> lines_;
    std::map<std::string, std::string> names_;
};

static void writeSymbolTable(std::ofstream& out, const AssemblerParser& parser) {
    std::map<std::string, Symbol> sortedSymbols = parser.getSymbolTable();
    for (const auto& [name, sym] : sortedSymbols) {
        out << std::setw(32) << std::left << std::setfill(' ') << name << " ";
        out << std::hex << std::setw(8) << std::right << std::setfill('0') << sym.value;
        if (sym.isConstant) out << " (CONST)";
        else if (sym.isVariable) out << " (VAR)";
        else if (sym.isAddress) out << " (ADDR)";
        out << "\n";
    }
}

// Each row: the address, file:line (the file relative to the main source's
// directory), the line's text
static void writeSourceMap(const std::string& filename, const AssemblerParser& parser, const std::string& mainFile) {
    std::ofstream out(filename);
    if (!out.is_open()) return;
    SourceFiles files(mainFile);

    out << "Source Map — Binary Address to Source Line Mapping\n";
    out << "=====================================================\n\n";

    for (const auto& stmt : parser.statements) {
        if (stmt->deleted || stmt->bytes.empty()) continue;

        out << std::hex << std::setw(8) << std::setfill('0') << stmt->address << std::dec << "  ";
        if (stmt->line <= 0) {
            out << "(no line info)\n";
            continue;
        }
        const std::string& f = files.file(*stmt);
        out << files.display(f) << ":" << stmt->line << "  ";

        std::string srcLine = files.line(f, stmt->line);
        size_t start = srcLine.find_first_not_of(" \t");
        srcLine = start == std::string::npos ? std::string() : srcLine.substr(start);
        if (srcLine.length() > 60) srcLine = srcLine.substr(0, 57) + "...";
        out << srcLine << "\n";
    }

    out << "\n\nSymbol Table\n";
    out << "============\n";
    writeSymbolTable(out, parser);
}

static void writeListing(const std::string& filename, const AssemblerParser& parser, const std::string& mainFile) {
    std::ofstream out(filename);
    if (!out.is_open()) return;
    SourceFiles files(mainFile);

    out << "ca45 Assembly Listing\n";
    out << "====================\n\n";

    std::string lastFile;
    for (const auto& stmt : parser.statements) {
        if (stmt->deleted) continue;

        if (stmt->type == AssemblerParser::Statement::DIRECTIVE && (stmt->dir.name == "segment" || stmt->dir.name == "code" || stmt->dir.name == "data" || stmt->dir.name == "bss")) {
            out << "\nSegment: " << stmt->segmentName << "\n";
        }
        // an included file's lines: a heading where the file changes
        const std::string& f = files.file(*stmt);
        if (stmt->line > 0 && f != lastFile) {
            if (!lastFile.empty()) out << "\nFile: " << files.display(f) << "\n";
            lastFile = f;
        }

        // a routine SeqExtract made: its name on a line of its own (#394)
        if (stmt->seqRoutine && !stmt->label.empty())
            out << std::hex << std::setw(8) << std::setfill('0') << stmt->address << ":" << std::string(23, ' ')
                << stmt->label << ":   ; repeated code moved here by SeqExtract\n";

        out << std::hex << std::setw(8) << std::setfill('0') << stmt->address << ": ";

        // Bytes (up to 4 bytes per line to match common listing formats)
        size_t byteCount = stmt->bytes.size();
        for (size_t i = 0; i < 4; ++i) {
            if (i < byteCount) {
                out << std::hex << std::setw(2) << std::setfill('0') << (int)stmt->bytes[i] << " ";
            } else {
                out << "   ";
            }
        }

        // (SeqExtract's work: what was emitted, as the source line no longer says)
        bool seqCall = stmt->type == AssemblerParser::Statement::INSTRUCTION && stmt->instr.mnemonic == "bsr" &&
                       stmt->instr.operand.compare(0, 7, "__seqx_") == 0;
        if (stmt->seqRoutine && stmt->instr.mnemonic == "rts") out << "          rts";
        else if (stmt->line > 0) out << "  " << files.line(f, stmt->line);
        if (seqCall) out << "    ; bsr " << stmt->instr.operand << ": this instruction and the 3 after it (SeqExtract)";
        out << "\n";

        // Extra bytes
        if (byteCount > 4) {
            for (size_t i = 4; i < byteCount; i += 4) {
                out << "          "; // indentation (8 hex chars + ": ")
                for (size_t j = 0; j < 4; ++j) {
                    if (i + j < byteCount) {
                        out << std::hex << std::setw(2) << std::setfill('0') << (int)stmt->bytes[i + j] << " ";
                    } else {
                        out << "   ";
                    }
                }
                out << "\n";
            }
        }
    }

    out << "\nSymbol Table\n";
    out << "============\n";
    writeSymbolTable(out, parser);
}

int main(int argc, char** argv) {
    // al45: ca45 as the assembly linter (a symlink, chosen by program name;
    // #64, #199, doc/architecture/lint.md)
    std::string programName = argv[0];
    if (programName.find_last_of("/\\") != std::string::npos)
        programName = programName.substr(programName.find_last_of("/\\") + 1);
    // af45: the formatter (#611): a program of its own over the same files
    if (programName == "af45") return asmstyle::formatterMain(argc, argv);
    const bool lintMode = programName == "al45";
    Logger::setTool(lintMode ? "al45" : "ca45");
    lint::Engine lintEngine;
    std::vector<std::string> lintCli;
    std::string lintFormat = "text", lintConfigFile, lintExplain;
    bool lintList = false, lintSuggest = false;
    if (lintMode) asmlint::registerRules(lintEngine);
    std::string input_file;
    std::string output_file;
    bool depFile = false;            // -MD: a make dependency file
    std::string depFilePath;         // -MF FILE (else the output's name with .d)
    std::string listing_file;
    bool outputSet = false;
    bool relocMode = false;
    bool functionSections = false;
    bool verboseOptimizer = false;
    bool traceMachState = false;
    bool enableExperimental = false;
    bool warnOverflow = false;   // Phase 1.3: warn on value overflows (default: off)
    bool warnUnderflow = false;  // Phase 1.3: warn on negative values (default: off)
    bool dryRun = false;         // Phase 3.1: validate without generating output
    std::string sourceMapFile;   // Phase 3.2: source map output file
    bool launchEmulator = false; // Phase 3.3: launch emulator after assembly
    std::string emulatorPath;    // Phase 3.3: path to emulator executable
    bool watchMode = false;      // Phase 3.4: watch file for changes and reassemble
    bool cpu6502 = false;        // --cpu 6502 (#384); a .cpu directive in the source wins
    int optimizationLevel = 2;  // Default to -O2
    OptimizationFlags optFlags = OptimizationFlags::fromLevel(2);  // Default to -O2
    int verboseLevel = 0;
    int listingLevel = 1;
    std::map<std::string, uint32_t> predefinedSymbols;
    std::map<std::string, std::string> initialSymbols;
    std::vector<std::string> includePaths;

    // Add paths from CC45_INCLUDE environment variable
    if (const char* envInc = std::getenv("CC45_INCLUDE")) {
        std::string s(envInc);
        size_t pos = 0, found;
        while ((found = s.find(':', pos)) != std::string::npos) {
            if (found > pos) includePaths.push_back(s.substr(pos, found - pos));
            pos = found + 1;
        }
        if (pos < s.size()) includePaths.push_back(s.substr(pos));
    }

    // Phase 4.1: Load config from ~/.config/m65/ca45.conf
    std::vector<std::string> globalConfigArgs = loadConfigFile(getConfigFilePath());

    // Phase 4.2: Load project config from .ca45rc (overrides global config)
    std::vector<std::string> projectConfigArgs = loadConfigFile(getProjectConfigFilePath());

    // Phase 4.3: Load environment variables (override precedence)
    // CA45_OPTIMIZE: Override optimization level (-O0, -O1, -O2, -O3)
    // CA45_WARNINGS: Add warning flags (-Woverflow, -Wunderflow)
    std::vector<std::string> envArgs;

    if (const char* envOptimize = std::getenv("CA45_OPTIMIZE")) {
        envArgs.push_back(std::string("-O") + envOptimize);
    }
    if (const char* envWarnings = std::getenv("CA45_WARNINGS")) {
        std::string warnings(envWarnings);
        size_t pos = 0, found;
        while ((found = warnings.find_first_of(",:", pos)) != std::string::npos) {   // "overflow,underflow" or "overflow:underflow"
            if (found > pos) {
                std::string warning = warnings.substr(pos, found - pos);
                envArgs.push_back("-W" + warning);
            }
            pos = found + 1;
        }
        if (pos < warnings.size()) {
            envArgs.push_back("-W" + warnings.substr(pos));
        }
    }

    // Build combined argument list: global config + project config + env vars + CLI args
    // (later args override earlier ones)
    std::vector<std::string> allArgs;
    allArgs.push_back(argv[0]); // program name
    for (const auto& arg : globalConfigArgs) {
        allArgs.push_back(arg);
    }
    for (const auto& arg : projectConfigArgs) {
        allArgs.push_back(arg);
    }
    for (const auto& arg : envArgs) {
        allArgs.push_back(arg);
    }
    for (int i = 1; i < argc; ++i) {
        allArgs.push_back(argv[i]);
    }

    for (int i = 1; i < (int)allArgs.size(); ++i) {
        std::string arg = allArgs[i];
        if (standardFlag(arg) == StdFlag::Version) {
            std::cout << suiteVersionString(lintMode ? "al45" : "ca45") << std::endl;
            return 0;
        } else if (standardFlag(arg) == StdFlag::Help) {
            if (lintMode) printHelpLint(); else printHelpGeneral();
            return 0;
        } else if (arg.substr(0, 7) == "--help=") {
            std::string section = arg.substr(7);
            if (section == "input-output" || section == "io") {
                printHelpInputOutput();
            } else if (section == "optimization" || section == "opt") {
                printHelpOptimization();
            } else if (section == "debugging" || section == "debug") {
                printHelpDebugging();
            } else if (section == "preprocessor" || section == "prep") {
                printHelpPreprocessor();
            } else if (section == "diagnostics" || section == "diag" || section == "warnings") {
                printHelpDiagnostics();
            } else {
                std::cerr << "Unknown help section: " << section << std::endl;
                std::cerr << "Available sections: input-output, optimization, debugging, preprocessor, diagnostics" << std::endl;
                return 1;
            }
            return 0;
        } else if (lintMode && (arg.rfind("--checks=", 0) == 0 || arg.rfind("--disable=", 0) == 0 ||
                                arg.rfind("--profile=", 0) == 0 || arg.rfind("--severity=", 0) == 0)) {
            lintCli.push_back(arg);
        } else if (lintMode && arg.rfind("--format=", 0) == 0) {
            lintFormat = arg.substr(9);
            if (lintFormat != "text" && lintFormat != "json" && lintFormat != "sarif") {
                std::cerr << "al45: --format=text, json or sarif" << std::endl;
                return 1;
            }
        } else if (lintMode && arg.rfind("--config=", 0) == 0) {
            lintConfigFile = arg.substr(9);
        } else if (lintMode && arg == "--list-rules") {
            lintList = true;
        } else if (lintMode && arg == "--suggest-clobbers") {
            lintSuggest = true;
        } else if (lintMode && arg.rfind("--explain=", 0) == 0) {
            lintExplain = arg.substr(10);
        } else if (arg == "-c") {
            relocMode = true;
        } else if (arg == "-MD") {
            depFile = true;
        } else if (arg == "-MF" && i + 1 < (int)allArgs.size()) {
            depFilePath = allArgs[++i];
        } else if (arg == "-ffunction-sections") {
            functionSections = true;
        } else if (arg == "-o" && i + 1 < (int)allArgs.size()) {
            output_file = allArgs[++i];
            outputSet = true;
        } else if (arg == "-L" && i + 1 < (int)allArgs.size()) {
            listing_file = allArgs[++i];
        } else if (arg == "-l" && i + 1 < (int)allArgs.size()) {
            const std::string& lv = allArgs[++i];
            if (lv.empty() || lv.find_first_not_of("0123456789") != std::string::npos) {
                std::cerr << "ca45: -l takes a listing level (1 or 2), not '" << lv
                          << "' (the listing file is -L <file>)" << std::endl;
                return 1;
            }
            // (3 was accepted and behaved as 1, #635)
            if (lv != "1" && lv != "2") {
                std::cerr << "ca45: -l takes a listing level (1 or 2), not '" << lv
                          << "': 1 the binary, 2 the expanded assembly (the listing file is -L <file>)" << std::endl;
                return 1;
            }
            listingLevel = std::stoi(lv);
        } else if (arg == "-Roptimizer") {
            verboseOptimizer = true;
        } else if (arg == "-Rmachstate") {
            traceMachState = true;
        } else if (arg == "--experimental") {
            enableExperimental = true;
        } else if (arg.substr(0, 2) == "-O") {
            std::string levelStr = arg.substr(2);
            if (!levelStr.empty() && levelStr[0] >= '0' && levelStr[0] <= '3') {
                optimizationLevel = levelStr[0] - '0';
            } else {
                optimizationLevel = 2;  // -O defaults to O2
            }
            optFlags = OptimizationFlags::fromLevel(optimizationLevel);
        } else if (arg.substr(0, 2) == "-P") {
            // Named optimization flags: -P<Name> to enable, -PNo<Name> to disable.
            // The whole name first: NoOpBra is a pass of its own (-PNoOpBra
            // enables it, -PNoNoOpBra disables it, #635); then "No" + a name
            auto setFlag = [&](const std::string& n, bool enable) -> bool {
                // IR-level optimizations
                if (n == "StrengthReduction") optFlags.strengthReduction = enable;
                else if (n == "AlgebraicSimplify") optFlags.algebraicSimplify = enable;
                else if (n == "TypeNarrowing") optFlags.typeNarrowing = enable;
                else if (n == "BranchFold") optFlags.branchFold = enable;
                else if (n == "CSE") optFlags.cse = enable;
                else if (n == "LICM") optFlags.licm = enable;
                else if (n == "CopyChains") optFlags.copyChains = enable;
                else if (n == "AddrElemFusion") optFlags.addrElemFusion = enable;
                // Assembler-level optimizations
                else if (n == "JSRRelocate") optFlags.jsrRelocate = enable;
                else if (n == "TailCall") optFlags.tailCall = enable;
                else if (n == "BranchInvert") optFlags.branchInvert = enable;
                else if (n == "JmpBra") optFlags.jmpBra = enable;
                else if (n == "NoOpBra") optFlags.noOpBra = enable;
                else if (n == "CmpElimination") optFlags.cmpElimination = enable;
                else if (n == "RedundantLoad") optFlags.redundantLoad = enable;
                else if (n == "DeadStore") optFlags.deadStore = enable;
                else if (n == "TailDedup") optFlags.tailDedup = enable;
                else if (n == "PreserveXSP") optFlags.preserveXSP = enable;
                else if (n == "SeqExtract") optFlags.seqExtract = enable;
                else if (n == "StoreLoadPair") optFlags.storeLoadPair = enable;
                else if (n == "FCmpOpt") optFlags.fcmpOpt = enable;
                else if (n == "TSXRedundant") optFlags.tsxRedundant = enable;
                else if (n == "QuadMove") optFlags.quadMove = enable;
                else if (n == "LoopRegs") optFlags.loopRegs = enable;
                else return false;
                return true;
            };
            std::string flagName = arg.substr(2);
            if (!setFlag(flagName, true) && flagName.substr(0, 2) == "No")
                setFlag(flagName.substr(2), false);
        } else if (arg == "-Woverflow" || arg == "--warn-overflow") {
            warnOverflow = true;  // Phase 1.3: enable overflow warnings
        } else if (arg == "-Wunderflow" || arg == "--warn-underflow") {
            warnUnderflow = true;  // Phase 1.3: enable underflow warnings
        } else if (arg == "--dry-run") {
            dryRun = true;  // Phase 3.1: validate without generating output
        } else if (arg == "--source-map" && i + 1 < (int)allArgs.size()) {
            sourceMapFile = allArgs[++i];  // Phase 3.2: generate source map
        } else if (arg == "--emulator") {
            launchEmulator = true;  // Phase 3.3: launch emulator after assembly
        } else if (arg == "--emulator-path" && i + 1 < (int)allArgs.size()) {
            emulatorPath = allArgs[++i];  // Phase 3.3: custom emulator path
        } else if ((arg == "--cpu" && i + 1 < (int)allArgs.size()) || arg.rfind("--cpu=", 0) == 0) {
            std::string name = arg == "--cpu" ? allArgs[++i] : arg.substr(6);
            if (!AssemblerParser::cpuByName(name, cpu6502)) {
                std::cerr << "ca45: error: unknown CPU '" << name << "' (6502, 6510, 45gs02, 4510)" << std::endl;
                return 1;
            }
        } else if (arg == "--watch") {
            watchMode = true;  // Phase 3.4: watch file for changes
        } else if (Logger::parseFlag(arg, verboseLevel)) {
            Logger::setLevel(verboseLevel);   // -v ... -vvvv, -v0
        } else if (arg.substr(0, 2) == "-I") {
            includePaths.push_back(arg.substr(2));
        } else if (arg.substr(0, 2) == "-D") {
            std::string define = arg.substr(2);
            size_t eq = define.find('=');
            if (eq != std::string::npos) {
                std::string name = define.substr(0, eq);
                std::string valStr = define.substr(eq + 1);
                initialSymbols[name] = valStr;
                uint32_t val = 0;
                // ($hex, %binary or decimal; a std::stoul exception ended ca45, #728)
                std::string digits = valStr;
                int base = 10;
                if (!digits.empty() && digits[0] == '$') { digits = digits.substr(1); base = 16; }
                else if (!digits.empty() && digits[0] == '%') { digits = digits.substr(1); base = 2; }
                size_t used = 0;
                try { val = (uint32_t)std::stoul(digits, &used, base); } catch (...) { used = 0; }
                if (digits.empty() || used != digits.size()) {
                    std::cerr << (lintMode ? "al45" : "ca45") << ": error: -D" << name << "=" << valStr
                              << ": the value must be a number ($hex, %binary or decimal)" << std::endl;
                    return 1;
                }
                predefinedSymbols[name] = val;
            } else {
                initialSymbols[define] = "1";
                predefinedSymbols[define] = 1;
            }
        } else if (lintMode && arg.size() > 1 && arg[0] == '-') {
            // (as cl45, #708: ca45 takes such an argument as the input file's name)
            std::cerr << "al45: warning: unknown option '" << arg << "' ignored" << std::endl;
        } else if (arg.size() > 1 && arg[0] == '-') {
            // (it was taken as the input file's name, silently, #729)
            std::cerr << "ca45: error: unknown option '" << arg << "' (ca45 --help)" << std::endl;
            return 1;
        } else if (!input_file.empty() && !lintMode) {
            // (the last one won, #729)
            std::cerr << "ca45: error: more than one input file ('" << input_file << "', '" << arg
                      << "'): ca45 assembles one file" << std::endl;
            return 1;
        } else {
            input_file = arg;
        }
    }

    if (!outputSet) {
        output_file = relocMode ? "out.o45" : "out.bin";
    }

    if (predefinedSymbols.find("cc45.zeroPageStart") == predefinedSymbols.end()) {
        predefinedSymbols["cc45.zeroPageStart"] = 0x02;
    }
    if (predefinedSymbols.find("__sp_base") == predefinedSymbols.end()) {
        predefinedSymbols["__sp_base"] = 0x0101;
    }

    // al45: the configuration (files, then the command line), --list-rules, --explain
    if (lintMode) {
        std::string err;
        std::string dir = input_file.empty() ? "." : input_file.substr(0, input_file.find_last_of('/') == std::string::npos
                                                                            ? 0 : input_file.find_last_of('/'));
        if (dir.empty()) dir = ".";
        bool ok = lintConfigFile.empty() ? lintEngine.config.loadDefaults(dir, err)
                                         : lintEngine.config.loadFile(lintConfigFile, err);
        for (const auto& a : lintCli) ok = ok && lintEngine.config.applyOption(a, err);
        lintEngine.config.printWarnings(std::cerr, "al45");
        if (!ok) {
            std::cerr << "al45: error: " << err << std::endl;
            return 1;
        }
        {   // (the style rules' options: columns, regular expressions)
            asmstyle::Options so;
            if (!asmstyle::optionsFrom(lintEngine.config, so, err)) {
                std::cerr << "al45: error: " << err << std::endl;
                return 1;
            }
        }
        lintEngine.config.addPatternRules(lintEngine);   // (user-written rules, #765)
        for (const auto& f : lintEngine.config.sources) LOG_INFO("al45", "configuration " << f);
        if (!lintEngine.config.profile.empty()) lintEngine.profile = lintEngine.config.profile;
        if (!lintExplain.empty()) {
            if (!lintEngine.explain(std::cout, lintExplain)) {
                std::cerr << "al45: no rule '" << lintExplain << "' (--list-rules)" << std::endl;
                return 1;
            }
            return 0;
        }
        if (lintList) {
            lintEngine.listRules(std::cout);
            return 0;
        }
        // (the code as written: no optimizer pass; addressing modes as ca45 resolves them)
        optimizationLevel = 0;
        optFlags = OptimizationFlags::fromLevel(0);
    }

    if (input_file.empty()) {
        if (lintMode) {
            std::cerr << "Usage: al45 [options] <input_file.s45>" << std::endl;
            return 1;
        }
        std::cerr << "Usage: ca45 [options] <input_file.s>" << std::endl;
        std::cerr << "Use -? for a list of options." << std::endl;
        return 1;
    }

    std::ifstream file(input_file);
    if (!file.is_open()) {
        std::cerr << "Failed to open input file: " << input_file << std::endl;
        return 1;
    }

    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string sourceRaw = buffer.str();

    LOG_INFO("ca45", "Preprocessing " << input_file << "...");

    Preprocessor preprocessor(false);
    std::string source;
    try {
        source = preprocessor.process(sourceRaw, initialSymbols, includePaths, input_file);
    } catch (const PreprocessError& e) {
        // at its line: a missing #include / .include file at the line naming it
        std::cerr << formatDiagnostic(e.file, e.line, 1, Severity::Error, e.message) << std::endl;
        return 1;
    } catch (const std::exception& e) {
        std::cerr << formatDiagnostic(input_file, 1, 1, Severity::Error, e.what()) << std::endl;
        return 1;
    }
    // .macro ... .endmacro
    {
        std::string expanded, merr;
        if (!expandAsmMacros(source, input_file, expanded, merr)) {
            std::cerr << "ca45: error: " << merr << std::endl;
            return 1;
        }
        source = std::move(expanded);
    }

    LOG_INFO("ca45", "Lexing " << input_file << "...");

    AssemblerLexer lexer(source);
    std::vector<AssemblerToken> tokens = lexer.tokenize();
    // (the files of #include'd lines, for messages)
    const std::vector<std::string> tokenFiles = lexer.files();

    if (Logger::isEnabled(LogLevel::TRACE))
        for (const auto& token : tokens)
            LOG_TRACE("ca45", "Token: " << token.typeToString() << " (" << token.value << ") at " << token.line << ":" << token.column);

    AssemblerParser parser(tokens, predefinedSymbols); if (functionSections) parser.functionSections = true;
    // -MD: the output's dependencies (the source, its includes, the binary files)
    auto writeDeps = [&]() -> bool {
        if (!depFile) return true;
        std::vector<std::string> deps{input_file};
        deps.insert(deps.end(), preprocessor.dependencies.begin(), preprocessor.dependencies.end());
        deps.insert(deps.end(), parser.binaryFiles.begin(), parser.binaryFiles.end());
        std::string err;
        if (depfile::write(depFilePath.empty() ? depfile::defaultPath(output_file) : depFilePath, output_file, deps, err))
            return true;
        std::cerr << "ca45: error: " << err << std::endl;
        return false;
    };
    parser.cpu6502 = cpu6502;
    parser.setSourceFile(input_file);
    parser.setTokenFiles(tokenFiles);
    parser.setBadNumbers(lexer.badNumbers());
    parser.verboseOptimizer = verboseOptimizer;
    parser.traceMachState = traceMachState;
    parser.enableExperimental = enableExperimental;
    parser.warnOverflow = warnOverflow;    // Phase 1.3
    parser.warnUnderflow = warnUnderflow;  // Phase 1.3
    parser.optimizationLevel = optimizationLevel;
    parser.optFlags = optFlags;
    parser.lintMode = lintMode;
    try {
        parser.pass1();

        if (parser.hasErrors()) {
            for (const auto& err : parser.getErrors()) {
                std::cerr << err << std::endl;
            }
            return 1;
        }

        // al45: the addresses resolved (pass 2, no optimizer, no output),
        // then the rules; ca45's other warnings as they are
        if (lintMode) {
            // (as -c: what pass 2's iterations record about forward references
            // is not reported; pass 1 found the errors)
            parser.pass2(false);
            for (const auto& w : parser.getWarnings()) std::cerr << w << std::endl;
            if (lintEngine.config.profile.empty()) lintEngine.profile = asmlint::defaultProfile(parser, relocMode);
            asmlint::run(lintEngine, parser, input_file, lintSuggest);
            lintEngine.write(std::cout, lintFormat, "al45");
            return lintEngine.anyError() ? 1 : 0;
        }

        // Phase 3.1: Dry-run mode - validate without generating output
        if (dryRun) {
            parser.pass2(false);  // Run optimizer and resolve addresses
            auto symbols = parser.getSymbolTable();
            int totalInstructions = 0;
            uint32_t totalBytes = 0;
            for (const auto& stmt : parser.statements) {
                if (!stmt->deleted) {
                    if (stmt->bytes.size() > 0) totalInstructions++;
                    totalBytes += stmt->bytes.size();
                }
            }
            std::cout << "Validation successful (dry-run mode)\n";
            std::cout << "  Symbols: " << symbols.size() << "\n";
            std::cout << "  Instructions: " << totalInstructions << "\n";
            std::cout << "  Total size: " << totalBytes << " bytes\n";
            return 0;
        }

        if (relocMode) {
            // Relocatable object mode: produce .o45 file
            parser.pass2(false);
            // A call/jump to a symbol that is neither defined nor .extern would
            // silently assemble to $0000 (and the optimizer may even turn it into
            // a branch): report it
            {
                int undefinedTargets = 0;
                for (const auto& st : parser.statements) {
                    if (st->deleted || st->type != AssemblerParser::Statement::INSTRUCTION) continue;
                    std::string mn = st->instr.mnemonic;
                    for (auto& ch : mn) ch = (char)std::tolower((unsigned char)ch);
                    if (mn != "jsr" && mn != "jmp" && mn != "bsr") continue;
                    const std::string& op = st->instr.operand;
                    if (op.empty() || !(std::isalpha((unsigned char)op[0]) || op[0] == '_')) continue;
                    bool plain = true;
                    for (char ch : op) if (!(std::isalnum((unsigned char)ch) || ch == '_' || ch == '.')) { plain = false; break; }
                    if (!plain) continue;
                    if (parser.isExternSymbol(op) || parser.resolveSymbol(op, st->scopePrefix)) continue;
                    std::cerr << (st->sourceFile.empty() ? input_file : st->sourceFile) << ":"
                              << (st->sourceLine ? st->sourceLine : st->line)
                              << ": error: undefined symbol '" << op << "' (" << mn
                              << "); declare it .extern if another object defines it" << std::endl;
                    undefinedTargets++;
                }
                if (undefinedTargets) return 1;
            }
            // a .zar block without its size exported: ln45 would reserve no
            // bytes for it, and other blocks could take them (#716)
            for (const auto& z : parser.zarBlocks) {
                std::string sz = "cc45.zarsize." + z.proc;
                const auto& symtab = parser.getSymbolTable();
                auto it = symtab.find(sz);
                bool exported = it != symtab.end() && it->second.segment != "__extern__" && it->second.value > 0 &&
                                (parser.isGlobalSymbol(sz) || parser.isWeakSymbol(sz));
                if (!exported)
                    std::cerr << (z.file.empty() ? input_file : z.file) << ":" << z.line << ": warning: the .zar block of '"
                              << z.proc << "' has no size: export it (.global " << sz << " / " << sz
                              << " = <bytes>), or ln45 reserves no base-page bytes for it" << std::endl;
            }
            auto o45 = emitO45(parser);
            if (!o45.empty()) {
                std::ofstream out(output_file, std::ios::binary);
                out.write(reinterpret_cast<const char*>(o45.data()), o45.size());
                std::cout << "Object file: " << output_file << " (" << o45.size() << " bytes)" << std::endl;
                if (!writeDeps()) return 1;
                if (!listing_file.empty()) {
                    writeListing(listing_file, parser, input_file);
                    std::cout << "Listing generated to " << listing_file << std::endl;
                }
                // Phase 3.2: Generate source map if requested
                if (!sourceMapFile.empty()) {
                    writeSourceMap(sourceMapFile, parser, input_file);
                    std::cout << "Source map generated to " << sourceMapFile << std::endl;
                }
            }
        } else if (listingLevel == 2) {
            parser.pass2(false); // Run optimizer and resolve addresses
            std::ofstream out(output_file);
            M65Emitter e(out, predefinedSymbols["cc45.zeroPageStart"]);
            AssemblerGenerator::generate(&parser, e);
            std::cout << "Expanded listing generated to " << output_file << std::endl;
            // Phase 3.2: Generate source map if requested
            if (!sourceMapFile.empty()) {
                writeSourceMap(sourceMapFile, parser, input_file);
                std::cout << "Source map generated to " << sourceMapFile << std::endl;
            }
        } else {
            bool isPrg = false;
            if (output_file.length() >= 4 && output_file.substr(output_file.length() - 4) == ".prg") {
                isPrg = true;
            }
            auto binary = parser.pass2(isPrg);
            // A flat program is not linked: a .extern symbol it uses (and
            // does not define) would stay $0000 — a jsr $0000 that crashes
            {
                const auto& symtab = parser.getSymbolTable();
                std::regex ident(R"([A-Za-z_][A-Za-z0-9_.]*)");
                std::set<std::string> reported;
                int unresolved = 0;
                auto check = [&](const std::string& text, const AssemblerParser::Statement* st) {
                    for (auto it = std::sregex_iterator(text.begin(), text.end(), ident);
                         it != std::sregex_iterator(); ++it) {
                        std::string name = it->str();
                        if (!parser.isExternSymbol(name) || reported.count(name)) continue;
                        auto sy = symtab.find(name);
                        if (sy != symtab.end() && sy->second.segment != "__extern__") continue;   // defined here
                        reported.insert(name);
                        unresolved++;
                        std::cerr << (st->sourceFile.empty() ? input_file : st->sourceFile) << ":"
                                  << (st->sourceLine ? st->sourceLine : st->line)
                                  << ": error: '" << name << "' is .extern but no linker resolves it in a flat "
                                  << "program (it would be $0000): assemble with -c and link with ln45" << std::endl;
                    }
                };
                for (const auto& st : parser.statements) {
                    if (st->deleted) continue;
                    if (st->type == AssemblerParser::Statement::INSTRUCTION) {
                        std::string op = st->instr.operand;
                        if (op.empty()) op = parser.tokenText(st->instr.operandTokenIndex);
                        check(op, st.get());
                    } else if (st->type == AssemblerParser::Statement::DIRECTIVE) {
                        if (st->dir.name == "extern" || st->dir.name == "global" || st->dir.name == "weak") continue;
                        for (const auto& a : st->dir.arguments) if (a.empty() || a[0] != '"') check(a, st.get());
                    }
                }
                if (unresolved) return 1;
            }
            if (!binary.empty()) {
                std::ofstream out(output_file, std::ios::binary);
                out.write(reinterpret_cast<const char*>(binary.data()), binary.size());
                std::cout << "Assembled to " << output_file << " (" << binary.size() << " bytes)" << std::endl;
                if (!writeDeps()) return 1;
                if (!listing_file.empty()) {
                    writeListing(listing_file, parser, input_file);
                    std::cout << "Listing generated to " << listing_file << std::endl;
                }
                // Phase 3.2: Generate source map if requested
                if (!sourceMapFile.empty()) {
                    writeSourceMap(sourceMapFile, parser, input_file);
                    std::cout << "Source map generated to " << sourceMapFile << std::endl;
                }
                // Phase 3.3: Launch emulator if requested
                if (launchEmulator && isPrg) {
                    launchEmulatorWithBinary(output_file, emulatorPath);
                } else if (launchEmulator && !isPrg) {
                    std::cerr << "Warning: Emulator launch requires .prg output (use -o program.prg)" << std::endl;
                }
            }
        }
        for (const auto& w : parser.getWarnings()) std::cerr << w << std::endl;
    } catch (const AsmDiagnostics& e) {
        for (const auto& l : e.lines) std::cerr << l << std::endl;   // (each at its line)
        return 1;
    } catch (const AsmFileError& e) {
        std::cerr << e.file << ": " << e.what() << std::endl;   // (a line of an #include'd file)
        return 1;
    } catch (const std::exception& e) {
        // (a message that already names its file and line is not given the
        // file's name again: "t.s45: t.s45:2:1: error: ...", #730)
        std::string m = e.what();
        size_t nl = m.find('\n');
        std::string firstLine = m.substr(0, nl);
        bool located = firstLine.find(": error: ") != std::string::npos || firstLine.find(": warning: ") != std::string::npos;
        std::cerr << (located ? "" : input_file + ": ") << m << std::endl;
        return 1;
    }

    // Phase 3.4: Watch mode - monitor file for changes and reassemble
    if (watchMode && !input_file.empty() && !dryRun) {
        std::cout << "\n[Watch mode enabled] Monitoring " << input_file << " for changes..." << std::endl;
        std::cout << "Press Ctrl+C to exit watch mode\n" << std::endl;

        time_t lastModTime = getFileModificationTime(input_file);
        int changeCount = 0;

        while (true) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            time_t currentModTime = getFileModificationTime(input_file);

            if (currentModTime > lastModTime) {
                lastModTime = currentModTime;
                changeCount++;

                std::cout << "\n[" << changeCount << "] File changed, reassembling..." << std::endl;

                // Re-read and re-assemble
                try {
                    std::ifstream file(input_file);
                    if (!file.is_open()) {
                        std::cerr << "Error: Cannot open " << input_file << std::endl;
                        continue;
                    }

                    std::stringstream buffer;
                    buffer << file.rdbuf();
                    std::string sourceRaw = buffer.str();

                    Preprocessor preprocessor(false);
                    std::string source = preprocessor.process(sourceRaw, initialSymbols, includePaths, input_file);
                    {
                        std::string expanded, merr;
                        if (!expandAsmMacros(source, input_file, expanded, merr)) throw std::runtime_error(merr);
                        source = std::move(expanded);
                    }

                    AssemblerLexer lexer(source);
                    std::vector<AssemblerToken> tokens = lexer.tokenize();

                    AssemblerParser parser(tokens, predefinedSymbols); if (functionSections) parser.functionSections = true;
    parser.cpu6502 = cpu6502;
                    parser.setTokenFiles(lexer.files());
                    parser.setBadNumbers(lexer.badNumbers());
                    parser.setSourceFile(input_file);
                    parser.verboseOptimizer = verboseOptimizer;
                    parser.traceMachState = traceMachState;
                    parser.enableExperimental = enableExperimental;
                    parser.warnOverflow = warnOverflow;
                    parser.warnUnderflow = warnUnderflow;
                    parser.optimizationLevel = optimizationLevel;
                    parser.optFlags = optFlags;

                    parser.pass1();
                    if (parser.hasErrors()) {
                        for (const auto& err : parser.getErrors()) {
                            std::cerr << err << std::endl;
                        }
                        continue;
                    }

                    bool isPrg = output_file.length() >= 4 && output_file.substr(output_file.length() - 4) == ".prg";
                    auto binary = parser.pass2(isPrg);

                    if (!binary.empty()) {
                        std::ofstream out(output_file, std::ios::binary);
                        out.write(reinterpret_cast<const char*>(binary.data()), binary.size());
                        std::cout << "✓ Reassembled to " << output_file << " (" << binary.size() << " bytes)" << std::endl;
                    }
                } catch (const std::exception& e) {
                    std::cerr << "Error during reassembly: " << e.what() << std::endl;
                }
            }
        }
    }

    return 0;
}
