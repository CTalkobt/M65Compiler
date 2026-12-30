#include "OptLevelHint.hpp"
#include <iostream>
#include "Logger.hpp"
#include <functional>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <cstdio>
#include "BasicEmitter.hpp"
#include "PETSCIIEncoder.hpp"
#include "BasicPreprocessor.hpp"
#include "BasicDocGenerator.hpp"
#include "BasicValidator.hpp"
#include "SymbolExpressionEvaluator.hpp"
#include "BasicMinifier.hpp"
#include "BasicTooling.hpp"
#include "Version.hpp"
#include "BasicStructured.hpp"
#include "BasicDecompiler.hpp"
#include "BasicLister.hpp"
#include "BasicDataLoader.hpp"
#include "BasicFormatter.hpp"
#include "BasicCompiler.hpp"
#include <filesystem>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <sys/wait.h>
#include <csignal>
#include <unistd.h>
#include <iterator>
#include "SelfPath.hpp"

namespace fs = std::filesystem;

struct Options {
    std::string inputFile;
    std::string outputFile;
    std::string symbolFile;
    std::string labelTableFile;
    std::string docsFile;
    std::vector<std::string> includePaths;                       // -I, searched in order (#1198)
    std::vector<std::pair<std::string, std::string>> defines;    // -D NAME[=VALUE] (#1197)
    uint16_t loadAddress = 0x2001;
    uint16_t lineIncrement = 10;
    bool verbose = false;
    int verbosity = 0;
    bool showVersion = false;
    bool showHelp = false;
    bool listTokens = false;
    bool generateDocs = false;
    bool preserveSpaces = false;
    bool validateOnly = false;  // Check-only mode (no compilation)
    bool strictValidation = false;  // Treat warnings as errors
    bool minify = false;  // Code minification (remove comments, whitespace)
    bool dryRun = false;  // Don't write files, just report actions
    bool watchMode = false;  // Monitor file changes and recompile
    bool generateSourceMap = false;  // Generate source map
    std::string sourceMapFile;  // Output file for source map
    bool launchEmulator = false;  // Run the program in xemu afterwards
    std::string emulatorPath;     // xemu-xmega65 binary ("" searches PATH)
    bool listing = false;         // --list: BASIC lines next to their source
    bool decompile = false;       // --decompile: .prg -> basic45 source
    std::string convert;          // --convert=basic7: another dialect's .prg -> BASIC 65 source
    bool ntsc = false;            // --ntsc: the source machine's timing (TEMPO, PLAY)
    bool keepNames = false;       // --keep-names: no variable renaming
    std::string diskImage;        // --disk: add the program to this image
    std::string diskName;         // --disk-name: its name there
    std::vector<std::string> linkFiles;   // --link: C / asm / .o45 to link in
    std::string linkLib;                  // --lib: the C library for --link
    std::string mapFile;                  // --map: ln45's -M map of the --link / --compile build (#595)
    unsigned linkAlign = 256;             // --link-align=N: where the --link code starts (a power of 2)
    std::string stackPage;                // --stack-page: ln45's, for the --link / --compile build
    std::vector<std::string> ovlArgs;     // ln45's overlay options, for the --link / --compile build (#685)
    std::string ovlName;                  // --overlay-name: the overlay file's name on disk
    char encoding = 'u';                  // --encoding: strings without a prefix
    bool report = false;                  // --report: memory use
    bool send = false;                    // --send: to a MEGA65 (etherload / m65)
    std::string sendCmd;                  // --send-cmd: the command, {prg} = the program
    bool format = false;                  // --format: rewrite the source, do not build
    bool outputGiven = false;             // -o was given
    bool c64 = false;                     // --c64: the C64's BASIC V2 (#1312)
    bool loadGiven = false;               // --load was given
    bool dataLoader = false;              // --data-loader: machine code as a DATA loader (#370)
    DataLoaderOptions loader;             // its options
    int loaderStart = -1;                 // --start
    bool compile = false;                 // --compile: machine code (#369)
    std::string asmFile;                  // --asm: --compile's assembly, kept
    int optLevel = 2;                     // -O<n> for --compile
    bool speed = false;                   // --speed / -Ospeed: -O3, the RAM float routines
    bool lineNumbers = false;             // --compile --line-numbers: lines recorded for errors, EL (#483)
    bool checks = false;                  // --compile --checks: the program's values and flow checked (#489)
    int bank = 0;                         // --compile --bank=N: arrays and string variables in bank N (#580)
    bool debug = false;                   // -g: <output>.dbg, the debug information of the linked code (#1201)
    std::string importMap;                // --import-map: REM PRAGMA IMPORT's map file
};

class SymbolTable {
public:
    SymbolTable() : evaluator(nullptr) {}

    void loadFromFile(const std::string& filename) {
        std::ifstream file(filename);
        if (!file) {
            std::cerr << "Warning: Could not open symbol file: " << filename << std::endl;
            return;
        }

        // Initialize evaluator if not already done
        if (!evaluator) {
            evaluator = std::make_unique<SymbolExpressionEvaluator>();
        }

        std::string line;
        while (std::getline(file, line)) {
            if (line.empty() || line[0] == ';' || line[0] == '#') continue;

            std::istringstream iss(line);
            std::string name;
            uint16_t addr;

            if (iss >> std::hex >> addr >> name) {
                symbols[name] = addr;
                // Also add to evaluator for expression evaluation
                if (evaluator) {
                    evaluator->addSymbol(name, addr);
                }
            }
        }
    }

    void addSymbol(const std::string& name, uint16_t addr) {
        if (!evaluator) evaluator = std::make_unique<SymbolExpressionEvaluator>();
        symbols[name] = addr;
        evaluator->addSymbol(name, addr);
    }
    bool has(const std::string& name) const { return symbols.count(name) > 0; }
    bool empty() const { return symbols.empty(); }

    std::string substitute(const std::string& text) const {
        std::string result = text;
        size_t pos = 0;

        while ((pos = result.find('{', pos)) != std::string::npos) {
            size_t end = result.find('}', pos);
            if (end == std::string::npos) break;

            std::string expr = result.substr(pos + 1, end - pos - 1);
            std::string replacement;

            // Try to evaluate as expression if evaluator is available
            if (evaluator) {
                int value = evaluator->evaluateExpression(expr);
                if (value >= 0) {
                    // Successfully evaluated expression
                    replacement = std::to_string(value);
                } else {
                    // Not a valid expression, try simple symbol lookup
                    auto it = symbols.find(expr);
                    if (it != symbols.end()) {
                        replacement = std::to_string(it->second);
                    } else {
                        // Not found, skip this substitution
                        pos = end + 1;
                        continue;
                    }
                }
            } else {
                // No evaluator, do simple symbol lookup
                auto it = symbols.find(expr);
                if (it != symbols.end()) {
                    replacement = std::to_string(it->second);
                } else {
                    pos = end + 1;
                    continue;
                }
            }

            // Replace the {expr} with the result
            result.replace(pos, end - pos + 1, replacement);
            pos += replacement.length();
        }

        return result;
    }

private:
    std::unordered_map<std::string, uint16_t> symbols;
    std::unique_ptr<SymbolExpressionEvaluator> evaluator;
};


static void printUsage(const char* progName) {
    std::cout << "Usage: " << progName << " [options] <input.bas> [-o <output.prg>]" << std::endl;
    std::cout << "       " << progName << " --compile [options] <input.bas|program.prg> [-o <output.prg>]" << std::endl;
    std::cout << "       " << progName << " --decompile <program.prg> [-o <output.bas>]" << std::endl;
    std::cout << "       " << progName << " --convert=<dialect> <program.prg|listing.txt> [-o <output.bas>]" << std::endl;
    std::cout << "Label-Based BASIC 65 Compiler — Source uses labels, not line numbers" << std::endl;
    std::cout << "Options:" << std::endl;
    std::cout << "  -o <file>           Output file (default: the input name with .prg)" << std::endl;
    std::cout << "  --symbols <f>       Symbol file (ln45 -m map) for {name} substitution" << std::endl;
    std::cout << "  --load <addr>       Load address in hex (default: 0x2001, MEGA65 BASIC 65)" << std::endl;
    std::cout << "  --increment <n>     Line numbers n, 2n, 3n, ... (default: 10)" << std::endl;
    std::cout << "  --label-table <f>   Write label, line number and address to file" << std::endl;
    std::cout << "  --list              Print the BASIC lines next to their source lines" << std::endl;
    std::cout << "  --keep-names        Do not rename variables longer than two characters" << std::endl;
    std::cout << "  --report            Print the memory use (program, linked code, variables)" << std::endl;
    std::cout << "  --watch             Rebuild when a source file changes (and restart --emulator)" << std::endl;
    std::cout << "  --send              Send the program to a MEGA65 and run it (etherload or m65)" << std::endl;
    std::cout << "  --send-cmd <cmd>    The command for --send; {prg} is the program file" << std::endl;
    std::cout << "  --format            Print the source re-indented, keywords in lower case (-o: to a file)" << std::endl;
    std::cout << "  --encoding <e>      Strings without a prefix: upper (default), petscii (mixed" << std::endl;
    std::cout << "                      case), screencode, ascii; p\"..\" s\"..\" a\"..\" choose per string" << std::endl;
    std::cout << "  --docs <f>          Generate markdown documentation to file" << std::endl;
    std::cout << "  -I <path>           Add include search path for #include (each -I adds one, searched in order)" << std::endl;
    std::cout << "  -D NAME[=VALUE]     Define a preprocessor macro (#define NAME VALUE; VALUE 1 when omitted)" << std::endl;
    std::cout << "  --minify            Minify output (remove comments, join lines)" << std::endl;
    std::cout << "  --preserve-spaces   Keep the spaces between keywords and operands as written" << std::endl;
    std::cout << "  --validate          Validate only (no compilation)" << std::endl;
    std::cout << "  --strict            Treat validation warnings as errors" << std::endl;
    std::cout << "  --dry-run           Don't write files, report actions only" << std::endl;
    std::cout << "  --source-map <f>    Write a JSON map of BASIC lines to source lines" << std::endl;
    std::cout << "  --disk <image>      Also add the program to a disk image (created if missing)" << std::endl;
    std::cout << "  --disk-name <name>  Its name on the disk (default: the output file name)" << std::endl;
    std::cout << "  --emulator          Run the program in xemu (xemu-xmega65) afterwards" << std::endl;
    std::cout << "  --emulator-path <f> The xemu-xmega65 binary (default: found on PATH)" << std::endl;
    std::cout << "  --link <file>       Link a C (.c), assembly (.s45) or object (.o45) file" << std::endl;
    std::cout << "                      after the program; SYS {name} calls its function name" << std::endl;
    std::cout << "  --lib <file>        The C library for --link (default: c45.lib)" << std::endl;
    std::cout << "  --map <file>        Write the link map of a --link or --compile build (ln45 -M: symbols," << std::endl;
    std::cout << "                      call graph, calls through pointers, base-page blocks)" << std::endl;
    std::cout << "  --link-align=N      Start the --link code at a multiple of N (a power of 2; default 256," << std::endl;
    std::cout << "                      1: right after the program)" << std::endl;
    std::cout << "  --stack-page=P      The CPU stack of a --link / --compile build in page P ($17: $1700-$17FF)" << std::endl;
    std::cout << "                      or 'basic' (BASIC's own page-1 stack): ln45 --stack-page" << std::endl;
    std::cout << "  --overlay-store=R, --overlay-staging=B, --overlay-name=N, --overlay-region=R," << std::endl;
    std::cout << "  --pack-overlays, --overlay-fast-stubs, --overlay-no-load, --overlay-depth=N" << std::endl;
    std::cout << "                      The code overlays of a --link / --compile build (ln45's options): their" << std::endl;
    std::cout << "                      files next to the output (.ov1, ...), and with --disk on the disk" << std::endl;
    std::cout << "  --c64               The C64's (and C64 Ultimate's) BASIC V2 (--machine c64): its tokens only," << std::endl;
    std::cout << "                      $80-$CB (BASIC 65's other keywords are errors), loaded at $0801;" << std::endl;
    std::cout << "                      with --decompile, a C64 program's V2 tokens" << std::endl;
    std::cout << "  --decompile         Turn a BASIC .prg into basic45 source (also for a .prg input)" << std::endl;
    std::cout << "  --compile           Compile the program to machine code (a .prg run with RUN); the" << std::endl;
    std::cout << "                      input can also be a tokenized BASIC 65 .prg. -O0 .. -O4 (default -O2)" << std::endl;
    std::cout << "  --asm <file>        --compile: also write the generated ca45 assembly" << std::endl;
    std::cout << "  --import-map FILE   --compile: REM PRAGMA IMPORT's map file (an exporting program's <name>.map)" << std::endl;
    std::cout << "  --speed, -Ospeed    --compile: -O3 and float + - * / and comparisons by RAM routines" << std::endl;
    std::cout << "                      (faster than the ROM's; its rounding fixes, see the docs)" << std::endl;
    std::cout << "  --line-numbers      --compile: record the running line for error messages (IN line) and EL" << std::endl;
    std::cout << "  --bank=N            --compile: arrays and string variables in bank N (1, 4, 5), not the program's heap" << std::endl;
    std::cout << "  --checks            --compile: check values, subscripts and flow as the interpreter (else undefined)" << std::endl;
    std::cout << "  -g                  --compile, compiled procs, --link: also write <output>.dbg, the debug" << std::endl;
    std::cout << "                      information (source lines, procs, variables) for dbg45 (ln45 -g)" << std::endl;
    std::cout << "  --convert=<dialect> Another BASIC's program (a .prg, or a text listing) as BASIC 65 basic45" << std::endl;
    std::cout << "                      source: keywords renamed, statements rewritten, warnings for the rest;" << std::endl;
    std::cout << "                      basic7 (C128 BASIC 7.0), basic35 (C16 / Plus/4 BASIC 3.5), simons" << std::endl;
    std::cout << "                      (C64 Simons' BASIC and TSB), tsbneo (TSBneo: AT(row, column)), basic8" << std::endl;
    std::cout << "                      (C128 BASIC 8: BASIC 7.0 and its @ graphics commands)" << std::endl;
    std::cout << "  --ntsc, --pal       --convert: the source machine's timing (TEMPO, SOUND; default --pal)" << std::endl;
    std::cout << "  --data-loader       The input (machine code: a .prg, or a binary with --load-at) as a" << std::endl;
    std::cout << "                      BASIC program that POKEs it from DATA lines and SYSes it; -o x.bas" << std::endl;
    std::cout << "                      or -o - writes the source. With --hex, --checksum, --per-line <n>," << std::endl;
    std::cout << "                      --start <line>, --increment <n>, --no-sys, --load-at <addr>" << std::endl;
    std::cout << "  --list-tokens       List all supported BASIC keywords and exit" << std::endl;
    std::cout << "  -v, --verbose       Log to stderr ([basic45:INFO] ...): files, addresses, steps;" << std::endl;
    std::cout << "                      -vv ... -vvvv more detail, -v0 off" << std::endl;
    std::cout << "  --version           Show version" << std::endl;
    std::cout << "  -h, --help          Show this help" << std::endl;
}

// a hex address: 2001, $2001 or 0x2001 (-1 if it is not one, or above $FFFF)
static int32_t parseHexAddress(const std::string& s) {
    std::string v = s;
    if (!v.empty() && v[0] == '$') v = v.substr(1);
    else if (v.size() > 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) v = v.substr(2);
    if (v.empty() || v.size() > 4 || v.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return -1;
    return (int32_t)std::stoul(v, nullptr, 16);
}

static Options parseArgs(int argc, char* argv[]) {
    Options opts;

    // the options that take a value: one given last, with none, is an error (#636)
    static const char* const valued[] = {
        "-o", "--symbols", "--load", "--machine", "--load-at", "--per-line", "--start", "--label-table", "--increment",
        "--docs", "-I", "-D", "--source-map", "--emulator-path", "--asm", "--import-map", "--convert", "--disk",
        "--disk-name", "--link", "--lib", "--map", "--send-cmd", "--encoding"};
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (i + 1 >= argc)
            for (const char* v : valued)
                if (arg == v) {
                    std::cerr << "basic45: " << arg << " needs a value (basic45 --help)" << std::endl;
                    exit(1);
                }

        if (arg == "-o" && i + 1 < argc) {
            opts.outputFile = argv[++i];
            opts.outputGiven = true;
        } else if (arg == "--symbols" && i + 1 < argc) {
            opts.symbolFile = argv[++i];
        } else if (arg == "--load" && i + 1 < argc) {
            int32_t a = parseHexAddress(argv[++i]);
            if (a < 0) { std::cerr << "basic45: --load takes a hex address (2001, $2001, 0x2001)" << std::endl; exit(1); }
            opts.loadAddress = (uint16_t)a;
            opts.loadGiven = true;
        } else if (arg == "--c64" || arg == "--machine=c64" || (arg == "--machine" && i + 1 < argc && std::string(argv[i + 1]) == "c64")) {
            if (arg == "--machine") ++i;
            opts.c64 = true;
        } else if (arg == "--data-loader") {
            opts.dataLoader = true;
        } else if (arg == "--load-at" && i + 1 < argc) {
            opts.loader.loadAt = parseHexAddress(argv[++i]);
            if (opts.loader.loadAt < 0) { std::cerr << "basic45: --load-at takes a hex address (7000, $7000, 0x7000)" << std::endl; exit(1); }
        } else if (arg == "--per-line" && i + 1 < argc) {
            opts.loader.perLine = std::atoi(argv[++i]);
        } else if (arg == "--start" && i + 1 < argc) {
            opts.loaderStart = std::atoi(argv[++i]);
        } else if (arg == "--hex") {
            opts.loader.hex = true;
        } else if (arg == "--checksum") {
            opts.loader.checksum = true;
        } else if (arg == "--no-sys") {
            opts.loader.sys = false;
        } else if (arg == "--verbose" || Logger::parseFlag(arg, opts.verbosity)) {
            if (arg == "--verbose") opts.verbosity = std::max(opts.verbosity, 1);
            Logger::setLevel(opts.verbosity);   // -v ... -vvvv, -v0
            opts.verbose = Logger::isEnabled(LogLevel::INFO);
        } else if (arg == "--label-table" && i + 1 < argc) {
            opts.labelTableFile = argv[++i];
        } else if (arg == "--increment" && i + 1 < argc) {
            std::string v = argv[++i];
            char* end = nullptr;
            long n = std::strtol(v.c_str(), &end, 10);
            if (v.empty() || *end || n < 1 || n > 63999) {
                std::cerr << "basic45: --increment takes a line number step from 1 to 63999, not '" << v << "'" << std::endl;
                exit(1);
            }
            opts.lineIncrement = (int)n;
        } else if (arg == "--docs" && i + 1 < argc) {
            opts.docsFile = argv[++i];
            opts.generateDocs = true;
        } else if (arg == "-I" && i + 1 < argc) {
            opts.includePaths.push_back(argv[++i]);
        } else if (arg.size() > 2 && arg.compare(0, 2, "-I") == 0) {
            opts.includePaths.push_back(arg.substr(2));
        } else if ((arg == "-D" && i + 1 < argc) || (arg.size() > 2 && arg.compare(0, 2, "-D") == 0)) {
            // -D NAME, -DNAME: the value 1 (as cc45); -D NAME=VALUE: VALUE (may be empty)
            std::string d = arg == "-D" ? argv[++i] : arg.substr(2);
            const size_t eq = d.find('=');
            std::string name = d.substr(0, eq), value = eq == std::string::npos ? "1" : d.substr(eq + 1);
            if (name.empty() || !(std::isalpha((unsigned char)name[0]) || name[0] == '_') ||
                !std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; })) {
                std::cerr << "basic45: -D" << d << ": not a macro name (basic45 --help)" << std::endl;
                exit(1);
            }
            opts.defines.emplace_back(name, value);
        } else if (arg == "--minify") {
            opts.minify = true;
        } else if (arg == "--preserve-spaces") {
            opts.preserveSpaces = true;
        } else if (arg == "--validate") {
            opts.validateOnly = true;
        } else if (arg == "--strict") {
            opts.strictValidation = true;
        } else if (arg == "--dry-run") {
            opts.dryRun = true;
        } else if (arg == "--watch") {
            opts.watchMode = true;
        } else if (arg == "--source-map" && i + 1 < argc) {
            opts.sourceMapFile = argv[++i];
            opts.generateSourceMap = true;
        } else if (arg == "--emulator") {
            opts.launchEmulator = true;
        } else if (arg == "--emulator-path" && i + 1 < argc) {
            opts.emulatorPath = argv[++i];
        } else if (arg == "--list") {
            opts.listing = true;
        } else if (arg == "--keep-names") {
            opts.keepNames = true;
        } else if (arg == "--decompile") {
            opts.decompile = true;
        } else if (arg == "--compile") {
            opts.compile = true;
        } else if (arg == "--asm" && i + 1 < argc) {
            opts.asmFile = argv[++i];
        } else if (arg.size() == 3 && arg[0] == '-' && arg[1] == 'O' && arg[2] >= '0' && arg[2] <= '4') {
            opts.optLevel = arg[2] - '0';
        } else if (arg == "--import-map" && i + 1 < argc) {
            opts.importMap = argv[++i];
        } else if (arg == "--line-numbers") {
            opts.lineNumbers = true;
        } else if (arg == "--checks") {
            opts.checks = true;
        } else if (arg == "-g") {
            opts.debug = true;
        } else if (arg.compare(0, 7, "--bank=") == 0) {
            std::string n = arg.substr(7);
            if (n != "0" && n != "1" && n != "4" && n != "5") {
                std::cerr << "basic45: --bank=" << n << ": the bank is 0 (the program's heap), 1, 4 or 5" << std::endl;
                exit(1);
            }
            opts.bank = n[0] - '0';
        } else if (arg == "--speed" || arg == "-Ospeed") {
            opts.speed = true;
            opts.optLevel = 3;
        } else if (arg.compare(0, 2, "-O") == 0) {
            // (another -O: ignored, said so, #1004)
            std::string hint = optLevelSuggestion(arg.substr(2), false);
            std::cerr << "basic45: warning: unknown optimization level '" << arg << "' ignored ("
                      << (hint.empty() ? std::string("--compile takes -O0 to -O4, -Ospeed") : "did you mean " + hint + "?")
                      << ")" << std::endl;
        } else if (arg.rfind("--convert=", 0) == 0 || (arg == "--convert" && i + 1 < argc)) {
            opts.convert = arg == "--convert" ? argv[++i] : arg.substr(10);
            if (opts.convert != "basic7" && opts.convert != "basic35" && opts.convert != "simons" && opts.convert != "tsbneo" && opts.convert != "basic8") {
                std::cerr << "basic45: --convert=" << opts.convert << ": not a dialect it converts (basic7, basic35, simons, tsbneo, basic8)"
                          << std::endl;
                exit(1);
            }
            opts.decompile = true;
        } else if (arg == "--ntsc") {
            opts.ntsc = true;
        } else if (arg == "--pal") {
            opts.ntsc = false;
        } else if (arg == "--disk" && i + 1 < argc) {
            opts.diskImage = argv[++i];
        } else if (arg == "--disk-name" && i + 1 < argc) {
            opts.diskName = argv[++i];
        } else if (arg == "--link" && i + 1 < argc) {
            opts.linkFiles.push_back(argv[++i]);
        } else if (arg == "--lib" && i + 1 < argc) {
            opts.linkLib = argv[++i];
        } else if (arg == "--map" && i + 1 < argc) {
            opts.mapFile = argv[++i];
        } else if (arg.rfind("--link-align=", 0) == 0) {
            std::string v = arg.substr(13);
            char* e = nullptr;
            unsigned long n = std::strtoul(v.c_str(), &e, 0);
            if (v.empty() || *e || n == 0 || n > 0x8000 || (n & (n - 1))) {
                std::cerr << "basic45: --link-align: a power of 2 from 1 to 32768, not '" << v << "'" << std::endl;
                exit(1);
            }
            opts.linkAlign = (unsigned)n;
        } else if (arg.rfind("--stack-page=", 0) == 0) {
            opts.stackPage = arg.substr(13);
        } else if (arg.rfind("--overlay-store=", 0) == 0 || arg.rfind("--overlay-staging=", 0) == 0 ||
                   arg.rfind("--overlay-region=", 0) == 0 || arg.rfind("--overlay-depth=", 0) == 0 ||
                   arg == "--pack-overlays" || arg == "--overlay-fast-stubs" || arg == "--overlay-no-load") {
            opts.ovlArgs.push_back(arg);   // (ln45's, checked there, #685)
        } else if (arg.rfind("--overlay-name=", 0) == 0) {
            opts.ovlName = arg.substr(15);
        } else if (arg == "--send") {
            opts.send = true;
        } else if (arg == "--send-cmd" && i + 1 < argc) {
            opts.send = true;
            opts.sendCmd = argv[++i];
        } else if (arg == "--format") {
            opts.format = true;
        } else if (arg == "--report") {
            opts.report = true;
        } else if (arg == "--encoding" && i + 1 < argc) {
            std::string e = argv[++i];
            opts.encoding = BasicEmitter::encodingFromName(e);
            if (!opts.encoding) {
                std::cerr << "basic45: unknown encoding '" << e << "' (upper, petscii, screencode, ascii)" << std::endl;
                exit(1);
            }
        } else if (arg == "--list-tokens") {
            opts.listTokens = true;
        } else if (standardFlag(arg) == StdFlag::Version) {
            opts.showVersion = true;
        } else if (standardFlag(arg) == StdFlag::Help) {
            opts.showHelp = true;
        } else if (arg[0] != '-') {
            opts.inputFile = arg;
        }
    }

    // a .prg input is decompiled (not the machine code of --data-loader, nor
    // a program to --compile)
    bool prgInput = opts.inputFile.size() > 4 && opts.inputFile.compare(opts.inputFile.size() - 4, 4, ".prg") == 0;
    if (!opts.dataLoader && !opts.compile && prgInput)
        opts.decompile = true;

    if (opts.outputFile.empty() && !opts.inputFile.empty()) {
        opts.outputFile = opts.inputFile;
        size_t dot = opts.outputFile.rfind('.');
        if (dot != std::string::npos) {
            opts.outputFile = opts.outputFile.substr(0, dot);
        }
        opts.outputFile += opts.decompile ? ".bas" : opts.dataLoader ? "-loader.prg"
                         : opts.compile && prgInput ? "-compiled.prg" : ".prg";
    }

    return opts;
}

static std::string readFile(const std::string& filename) {
    std::ifstream file(filename);
    if (!file) {
        std::cerr << "Error: Could not open file: " << filename << std::endl;
        exit(1);
    }

    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

static std::vector<uint8_t> readBinary(const std::string& filename) {
    std::ifstream file(filename, std::ios::binary);
    if (!file) {
        std::cerr << "Error: Could not open file: " << filename << std::endl;
        exit(1);
    }
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

static void writeFile(const std::string& filename, const std::vector<uint8_t>& data) {
    std::ofstream file(filename, std::ios::binary);
    if (!file) {
        std::cerr << "Error: Could not open file for writing: " << filename << std::endl;
        exit(1);
    }

    file.write(reinterpret_cast<const char*>(data.data()), data.size());
    if (!file) {
        std::cerr << "Error: Could not write file: " << filename << std::endl;
        exit(1);
    }
}

// The directory of this executable (the other tools are next to it)
static std::string toolDir(const char* argv0) {
    std::error_code ec;
    std::string s = selfpath::exePath(argv0);   // (#503)
    fs::path self = !s.empty() ? fs::path(s) : fs::absolute(argv0, ec);
    return self.parent_path().string();
}

static std::string shellQuote(const std::string& s) {
    std::string q = "'";
    for (char c : s) { if (c == '\'') q += "'\\''"; else q += c; }
    return q + "'";
}

// Run a command; its standard output (and error, merged) in *out
static int runCommand(const std::string& cmd, std::string* out) {
    FILE* p = popen((cmd + " 2>&1").c_str(), "r");
    if (!p) return -1;
    char buf[512];
    std::string text;
    while (fgets(buf, sizeof buf, p)) text += buf;
    int rc = pclose(p);
    if (out) *out = text;
    return WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
}

static void printTokens() {
    BasicTokenizer tokenizer;
    const auto& keywords = tokenizer.getKeywords();
    const auto& escapeKeywords = tokenizer.getEscapeKeywords();

    std::vector<std::pair<uint8_t, std::string>> sorted;
    for (const auto& kw : keywords) {
        sorted.push_back({kw.second, kw.first});
    }
    std::sort(sorted.begin(), sorted.end());

    std::cout << (BasicTokenizer::basicV2() ? "C64 BASIC V2 Keywords (total: " : "MEGA65 BASIC 65 Single-byte Keywords (total: ") << sorted.size() << ")" << std::endl;
    std::cout << std::endl;

    int col = 0;
    for (const auto& token : sorted) {
        printf("0x%02X %-12s  ", token.first, token.second.c_str());
        col++;
        if (col % 4 == 0) {
            std::cout << std::endl;
        }
    }
    if (col % 4 != 0) {
        std::cout << std::endl;
    }

    std::cout << std::endl;
    std::cout << "MEGA65 BASIC 65 Two-byte Keywords (0xFE + escape byte, total: " << escapeKeywords.size() << ")" << std::endl;
    std::cout << std::endl;

    std::vector<std::pair<uint8_t, std::string>> escapeSorted;
    for (const auto& kw : escapeKeywords) {
        escapeSorted.push_back({kw.second, kw.first});
    }
    std::sort(escapeSorted.begin(), escapeSorted.end());

    col = 0;
    for (const auto& token : escapeSorted) {
        printf("0xFE%02X %-14s  ", token.first, token.second.c_str());
        col++;
        if (col % 3 == 0) {
            std::cout << std::endl;
        }
    }
    if (col % 3 != 0) {
        std::cout << std::endl;
    }

    std::vector<std::pair<uint8_t, std::string>> ceSorted;
    for (const auto& kw : tokenizer.getCeKeywords()) ceSorted.push_back({kw.second, kw.first});
    std::sort(ceSorted.begin(), ceSorted.end());
    std::cout << std::endl;
    std::cout << "MEGA65 BASIC 65 Two-byte Functions (0xCE + byte, total: " << ceSorted.size() << ")" << std::endl;
    std::cout << std::endl;
    col = 0;
    for (const auto& token : ceSorted) {
        printf("0xCE%02X %-14s  ", token.first, token.second.c_str());
        if (++col % 3 == 0) std::cout << std::endl;
    }
    if (col % 3 != 0) std::cout << std::endl;
}


// Code overlays of the --link / --compile build (#685): ln45's options, its
// files written in the build's directory tmp (ovl.ov1, ...), with the name
// the program loads them by (--overlay-name, else the output's, as ln45's
// default for it)
static std::string overlayName(const Options& opts) {
    if (!opts.ovlName.empty()) return opts.ovlName;
    std::string base = fs::path(opts.outputFile).stem().string();
    for (char& c : base) c = (char)std::toupper((unsigned char)c);
    return base.substr(0, 12) + ".OV1";
}

static std::string overlayLinkArgs(const Options& opts, const fs::path& tmp) {
    std::string a;
    for (const auto& o : opts.ovlArgs) a += " " + shellQuote(o);
    a += " " + shellQuote("--overlay-name=" + overlayName(opts));
    a += " " + shellQuote("--overlay-out=" + (tmp / "ovl.ov1").string());
    return a;
}

// The overlay files the link wrote (none: the program has no overlays),
// copied next to the output (<output>.ov1, ..., .ovd); their names on disk
static std::vector<std::pair<std::string, std::string>> overlayFiles;   // path, name

static bool collectOverlays(const Options& opts, const fs::path& tmp) {
    overlayFiles.clear();
    fs::path out = fs::path(opts.outputFile);
    std::string name = overlayName(opts);
    std::error_code ec;
    for (char d = '1'; d <= '9'; d++) {
        fs::path from = tmp / (std::string("ovl.ov") + d);
        if (!fs::exists(from)) break;
        fs::path to = fs::path(out).replace_extension(std::string(".ov") + d);
        fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
        if (ec) { std::cerr << "basic45: could not write " << to.string() << ": " << ec.message() << std::endl; return false; }
        std::string n = name;
        n.back() = (char)(n.back() + (d - '1'));
        overlayFiles.push_back({to.string(), n});
    }
    if (fs::exists(tmp / "ovl.ovd")) {
        fs::path to = fs::path(out).replace_extension(".ovd");
        fs::copy_file(tmp / "ovl.ovd", to, fs::copy_options::overwrite_existing, ec);
        if (ec) { std::cerr << "basic45: could not write " << to.string() << ": " << ec.message() << std::endl; return false; }
    }
    if (overlayFiles.empty() && !opts.ovlArgs.empty())
        std::cerr << "basic45: warning: overlay options given, but the linked code has no overlays "
                  << "(#pragma cc45 overlay(name))" << std::endl;
    return true;
}

// -g (#1201): what the compiled code's debug information needs from the
// build: each BASIC line's source (file, line), the variables' source names
// (the renames reversed: PL$ -> PLAYER$), and the procs as functions: a
// record each, .dbg_var "srcfunc NAME FIRST LAST FILE" (the code of those
// lines of the file; ln45 -g makes the functions of them)
struct BasicDebugInfo {
    std::map<int, std::pair<std::string, int>> lineSource;
    std::map<std::string, std::string> varSource;
    std::string funcs;
};

// The link's <prog>.dbg (ln45 -g) next to the output: <output>.dbg
static bool keepDebugFile(const Options& opts, const fs::path& linked) {
    fs::path from = fs::path(linked).replace_extension(".dbg");
    fs::path to = fs::path(opts.outputFile).replace_extension(".dbg");
    std::error_code ec;
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        std::cerr << "basic45: -g: cannot write " << to.string() << ": " << ec.message() << std::endl;
        return false;
    }
    if (opts.verbose) Logger::stream(LogLevel::INFO) << "Debug information: " << to.string() << std::endl;
    return true;
}

// The link's output in the temporary directory tmp: prog.prg (with -g the
// output's name, which the debug file names as its program)
static fs::path linkedName(const Options& opts, const fs::path& tmp, const char* plain) {
    std::string out = fs::path(opts.outputFile).filename().string();
    return opts.debug && !out.empty() && out != "-" ? tmp / out : tmp / plain;
}

// --compile (#369): the tokenized program to machine code: basic45's IR,
// cc45's passes and code generator, ca45, ln45 -basic with c45.lib. The
// program is replaced by the linked one. where(n): the source of BASIC line n
static bool compileToMachineCode(const Options& opts, const char* argv0, std::vector<uint8_t>& binary,
                                 const std::function<std::string(int)>& where,
                                 const std::vector<BasicChainOptions::LinkSym>& linkSyms = {},
                                 const std::string& asmBlocks = "", const BasicDebugInfo* debugInfo = nullptr) {
    std::string name = fs::path(opts.inputFile).filename().string();
    BasicChainOptions chain;
    chain.importMap = opts.importMap;
    chain.sourceDir = fs::path(opts.inputFile).parent_path().string();
    chain.lineNumbers = opts.lineNumbers;
    chain.checks = opts.checks;
    chain.bank = opts.bank;
    chain.linkSyms = linkSyms;
    chain.debug = opts.debug;
    if (opts.debug && debugInfo) {
        chain.lineSource = debugInfo->lineSource;
        chain.varSource = debugInfo->varSource;
    }
    auto ir = compileBasicToIR(binary, name, opts.speed, &chain);
    for (const auto& [line, msg] : ir.warnings) std::cerr << where(line) << ": warning: " << msg << std::endl;
    if (!ir.ok) {
        for (const auto& [line, msg] : ir.errors)
            std::cerr << where(line) << ": error: " << msg << std::endl;
        std::cerr << "Compilation failed: " << ir.errors.size() << " error(s)" << std::endl;
        return false;
    }
    std::string asmText;
    try {
        asmText = basicIRToAssembly(ir.module, opts.optLevel, name);
    } catch (const std::exception& e) {
        std::cerr << "basic45: --compile: the code generator failed: " << e.what() << std::endl;
        return false;
    }
    if (opts.debug && debugInfo) asmText += debugInfo->funcs;
    // REM PRAGMA EXPORT: <output>.map, for the programs it loads to import
    if (!ir.exportMap.empty()) {
        fs::path mp = fs::path(opts.outputFile).replace_extension(".map");
        std::ofstream m(mp);
        if (!m) { std::cerr << "Error: Could not write " << mp.string() << std::endl; return false; }
        m << ir.exportMap;
    }
    if (!opts.asmFile.empty()) {
        std::ofstream a(opts.asmFile);
        if (!a) { std::cerr << "Error: Could not write " << opts.asmFile << std::endl; return false; }
        a << asmText;
    }
    std::string tools = toolDir(argv0);
    fs::path tmp = fs::temp_directory_path() / ("basic45_compile_" + std::to_string(getpid()));
    fs::create_directories(tmp);
    {
        std::ofstream a(tmp / "prog.s45");
        a << asmText;
    }
    std::string log;
    auto step = [&](const std::string& cmd, const std::string& what) {
        if (opts.verbose) Logger::stream(LogLevel::INFO) << "  " << cmd << std::endl;
        if (runCommand(cmd, &log) != 0) {
            std::cerr << "basic45: " << what << " failed:\n" << log;
            return false;
        }
        return true;
    };
    std::string lib = opts.linkLib;
    if (lib.empty()) {
        for (const char* rel : {"/../lib/build/c45.lib", "/../lib/cc45/c45.lib"})
            if (fs::exists(tools + rel)) { lib = tools + rel; break; }
        if (lib.empty()) lib = "c45.lib";   // ln45 searches CC45_LIB
    }
    std::string obj = (tmp / "prog.o45").string(), prg = linkedName(opts, tmp, "prog.prg").string();
    // --link: the C files, assembly files and objects, and the asm blocks,
    // linked with the program (its functions are called directly)
    std::string extra;
    bool ok = true;
    if (!asmBlocks.empty()) {
        std::ofstream as(tmp / "inline.s45");
        as << "; basic45: the program's asm blocks and incbin data\n" << asmBlocks;
        as.close();
        std::string o = (tmp / "inline.o45").string();
        ok = step(shellQuote(tools + "/ca45") + " -c " + shellQuote((tmp / "inline.s45").string()) + " -o " + shellQuote(o),
                  "assembling the asm blocks");
        extra += " " + shellQuote(o);
    }
    for (size_t i = 0; ok && i < opts.linkFiles.size(); i++) {
        const std::string& f = opts.linkFiles[i];
        std::string ext = fs::path(f).extension().string();
        std::string o = (tmp / ("link" + std::to_string(i) + ".o45")).string();
        if (ext == ".c")
            ok = step(shellQuote(tools + "/cc45") + " -c -O2 " + shellQuote(f) + " -o " + shellQuote(o), "compiling " + f);
        else if (ext == ".s45" || ext == ".s" || ext == ".asm")
            ok = step(shellQuote(tools + "/ca45") + " -c " + shellQuote(f) + " -o " + shellQuote(o), "assembling " + f);
        else
            o = f;
        extra += " " + shellQuote(o);
    }
    ok = ok && step(shellQuote(tools + "/ca45") + " -c " + shellQuote((tmp / "prog.s45").string()) + " -o " + shellQuote(obj),
                   "assembling the compiled program") &&
              // (a 1 KB share for the CPU stack: the run time's functions are statically
              // allocated, nothing recurses; the heap, arrays and strings, gets the rest)
              step(shellQuote(tools + "/ln45") + " -basic --stack-size=1024" + (opts.debug ? " -g" : "") +
                       overlayLinkArgs(opts, tmp) +
                       (opts.stackPage.empty() ? std::string() : " --stack-page=" + shellQuote(opts.stackPage)) +
                       (opts.mapFile.empty() ? std::string() : " -M " + shellQuote(opts.mapFile)) + " -o " +
                       shellQuote(prg) + " " + shellQuote(obj) + extra + " " + shellQuote(lib),
                   "linking the compiled program");
    if (ok) binary = readBinary(prg);
    ok = ok && (!opts.debug || keepDebugFile(opts, prg));
    ok = ok && collectOverlays(opts, tmp);
    if (!getenv("BASIC45_KEEP_TMP")) fs::remove_all(tmp);
    if (ok && opts.verbose) Logger::stream(LogLevel::INFO) << "Compiled: " << binary.size() << " bytes" << std::endl;
    return ok;
}


// One build of the program from the lowered source: symbol substitution,
// minify, validation (with messages at their source lines) and emission
struct Build {
    std::unique_ptr<BasicValidator> validator;
    std::unique_ptr<BasicEmitter> emitter;
    std::vector<int> minOrigin;     // after minify: line -> lowered line (empty: identity)
    std::vector<uint8_t> binary;
    std::string text;               // the text given to the parser
    bool ok = false;
};

static int basic45Main(int argc, char* argv[]);

// (an error a tokenizer throws, e.g. a BASIC 65 keyword under --c64, #1312:
// a message, not an abort)
int main(int argc, char* argv[]) {
    try {
        return basic45Main(argc, argv);
    } catch (const std::exception& e) {
        std::string file;
        for (int i = 1; i < argc; i++)
            if (argv[i][0] != '-' && (i == 1 || std::string(argv[i - 1]) != "-o")) { file = argv[i]; break; }
        std::cerr << (file.empty() ? "basic45" : file) << ": error: " << e.what() << std::endl;
        return 1;
    }
}

static int basic45Main(int argc, char* argv[]) {
    Logger::setTool("basic45");
    Options opts = parseArgs(argc, argv);
    // --c64 (#1312): BASIC V2's tokens, loaded at $0801
    if (opts.c64) {
        BasicTokenizer::setBasicV2(true);
        if (!opts.loadGiven) opts.loadAddress = 0x0801;
    }

    if (opts.listTokens) {
        printTokens();
        return 0;
    }

    if (opts.showVersion) {
        std::cout << suiteVersionString("basic45") << std::endl;
        return 0;
    }

    if (opts.showHelp || opts.inputFile.empty()) {
        printUsage(argv[0]);
        return opts.showHelp ? 0 : 1;
    }

    // --watch: rebuild (this program again, without --watch) whenever the
    // source, an included file, a linked file or incbin/datainc data changes
    if (opts.watchMode) {
        std::vector<std::string> args;
        for (int i = 1; i < argc; i++) {
            std::string a = argv[i];
            if (a == "--watch" || a == "--emulator" || a == "--send") continue;
            if (a == "--send-cmd" || a == "--emulator-path") { i++; continue; }
            args.push_back(a);
        }
        std::string self = selfpath::exePath(argv[0]);
        if (self.empty()) self = argv[0];
        std::string cmd = shellQuote(self);
        for (const auto& a : args) cmd += " " + shellQuote(a);
        auto watched = [&]() {
            std::set<std::string> files = {opts.inputFile};
            for (const auto& f : opts.linkFiles) files.insert(f);
            if (!opts.symbolFile.empty()) files.insert(opts.symbolFile);
            try {
                BasicPreprocessor pp;
                for (const auto& dir : opts.includePaths) pp.addIncludePath(dir);
                for (const auto& [n, v] : opts.defines) pp.predefine(n, v);
                std::string text = pp.preprocess(readFile(opts.inputFile), opts.inputFile);
                for (const auto& f : pp.getIncludedFiles()) files.insert(f);
                std::regex data(R"re(^\s*(?:[A-Za-z_]\w*\s*:\s*)?(?:incbin|datainc)\s+"([^"]+)")re", std::regex::icase);
                std::istringstream in(text);
                std::string l;
                std::smatch dm;
                while (std::getline(in, l))
                    if (std::regex_search(l, dm, data))
                        files.insert((fs::path(opts.inputFile).parent_path() / dm[1].str()).string());
            } catch (...) {}
            return files;
        };
        auto stamp = [](const std::set<std::string>& files) {
            std::map<std::string, fs::file_time_type> t;
            for (const auto& f : files) {
                std::error_code e;
                t[f] = fs::last_write_time(f, e);
            }
            return t;
        };
        int xemuPid = -1;
        while (true) {
            auto files = watched();
            auto before = stamp(files);
            std::cout << "--- building " << opts.inputFile << std::endl;
            int rc = system(cmd.c_str());
            bool ok = WIFEXITED(rc) && WEXITSTATUS(rc) == 0;
            if (ok && opts.launchEmulator) {
                if (xemuPid > 0) { kill(xemuPid, SIGTERM); waitpid(xemuPid, nullptr, 0); }
                xemuPid = EmulatorLauncher::launchAsync(opts.outputFile, opts.emulatorPath, opts.diskImage);
            }
            if (ok && opts.send) {
                std::string sc = opts.sendCmd;
                std::vector<std::string> sendArgs = {"--send"};
                if (!sc.empty()) sendArgs = {"--send-cmd", sc};
                std::string c2 = cmd;
                for (const auto& a : sendArgs) c2 += " " + shellQuote(a);
                rc = system(c2.c_str());
            }
            std::cout << "--- watching " << files.size() << " file(s); Ctrl-C to stop" << std::endl;
            while (stamp(watched()) == before) {
                if (xemuPid > 0 && waitpid(xemuPid, nullptr, WNOHANG) == xemuPid) xemuPid = -1;
                usleep(500000);
            }
        }
    }

    // --format: the source re-laid out (standard output, or -o)
    // --data-loader: the machine code as a BASIC loader (DATA lines, POKE,
    // SYS); written as source (-o x.bas, -o -) or built as any program
    std::string loaderSource;
    uint32_t loaderAddr = 0, loaderCount = 0;
    if (opts.dataLoader) {
        if (opts.inputFile.empty()) { std::cerr << "basic45: --data-loader needs the machine-code program" << std::endl; return 1; }
        if (!opts.linkFiles.empty()) { std::cerr << "basic45: --data-loader and --link do not go together" << std::endl; return 1; }
        auto lower = [](std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; };
        std::string in = lower(opts.inputFile);
        opts.loader.isPrg = in.size() > 4 && in.compare(in.size() - 4, 4, ".prg") == 0;
        opts.loader.name = fs::path(opts.inputFile).filename().string();
        opts.loader.increment = opts.lineIncrement ? opts.lineIncrement : 10;
        opts.loader.start = opts.loaderStart >= 0 ? opts.loaderStart : opts.loader.increment;
        auto r = makeDataLoader(readBinary(opts.inputFile), opts.loader);
        if (!r.ok) { std::cerr << opts.inputFile << ": error: " << r.error << std::endl; return 1; }
        loaderAddr = r.address;
        loaderCount = r.count;
        if (loaderAddr < 0x2000)
            std::cerr << opts.inputFile << ": warning: the code goes to $" << std::hex << loaderAddr << std::dec
                      << ", below $2000: BASIC 65's system and screen memory" << std::endl;
        std::string out = lower(opts.outputFile);
        if (opts.outputFile == "-" || (out.size() > 4 && out.compare(out.size() - 4, 4, ".bas") == 0)) {
            if (opts.outputFile == "-") { std::cout << r.source; return 0; }
            std::ofstream f(opts.outputFile);
            if (!f) { std::cerr << "Error: Could not write " << opts.outputFile << std::endl; return 1; }
            f << r.source;
            return 0;
        }
        loaderSource = r.source;
    }

    if (opts.format) {
        std::string formatted = formatBasic(readFile(opts.inputFile));
        if (!opts.outputGiven || opts.outputFile == "-") {
            std::cout << formatted;
        } else {
            std::ofstream out(opts.outputFile);
            if (!out) { std::cerr << "Error: Could not write " << opts.outputFile << std::endl; return 1; }
            out << formatted;
        }
        return 0;
    }

    // --decompile: a tokenized program back to basic45 source
    if (opts.decompile) {
        BasicDecompileOptions dopts;
        if (opts.convert == "basic7") dopts.source = BasicSource::V7;
        if (opts.convert == "basic35") dopts.source = BasicSource::V35;
        if (opts.convert == "basic8") dopts.source = BasicSource::B8;
        if (opts.convert == "simons" || opts.convert == "tsbneo") dopts.source = BasicSource::SIMONS;
        dopts.tsbneo = opts.convert == "tsbneo";
        // the dialect's tokens and its machine's BASIC start
        const CbmBasic cbm = dopts.source == BasicSource::V35 ? CbmBasic::V35
                           : dopts.source == BasicSource::SIMONS ? CbmBasic::SIMONS
                           : dopts.source == BasicSource::B8 ? CbmBasic::B8 : CbmBasic::V7;
        // (BASIC 8 moves BASIC's start above its own code: its programs load at $7001)
        const uint16_t start = cbm == CbmBasic::V35 ? 0x1001 : cbm == CbmBasic::SIMONS ? 0x0801 : cbm == CbmBasic::B8 ? 0x7001 : 0x1C01;
        const char* dialectName = cbm == CbmBasic::V35 ? "BASIC 3.5's" : cbm == CbmBasic::SIMONS ? "the C64's"
                                : cbm == CbmBasic::B8 ? "BASIC 8's" : "BASIC 7.0's";
        dopts.ntsc = opts.ntsc;
        bool isPrg = opts.inputFile.size() > 4 && (opts.inputFile.compare(opts.inputFile.size() - 4, 4, ".prg") == 0 ||
                                                   opts.inputFile.compare(opts.inputFile.size() - 4, 4, ".PRG") == 0);
        std::vector<uint8_t> prg;
        if (dopts.source != BasicSource::B65 && !isPrg) {
            // a text listing: tokenized as the dialect first
            std::vector<std::string> cw;
            prg = crunchCbm(readFile(opts.inputFile), start, cw, cbm, dopts.tsbneo);
            for (const auto& w : cw) std::cerr << opts.inputFile << ": warning: " << w << std::endl;
        } else {
            prg = readBinary(opts.inputFile);
        }
        if (dopts.source != BasicSource::B65 && prg.size() >= 2 && (prg[0] | (prg[1] << 8)) != start)
            std::cerr << opts.inputFile << ": warning: loads at $" << std::hex << (prg[0] | (prg[1] << 8)) << ", not "
                      << dialectName << " $" << start << std::dec << std::endl;
        if (opts.c64 && dopts.source == BasicSource::B65 && prg.size() >= 2 && (prg[0] | (prg[1] << 8)) != 0x0801)
            std::cerr << opts.inputFile << ": warning: loads at $" << std::hex << (prg[0] | (prg[1] << 8))
                      << ", not the C64's $801" << std::dec << std::endl;
        auto r = decompileBasic(prg, dopts);
        for (const auto& w : r.warnings) std::cerr << opts.inputFile << ": warning: " << w << std::endl;
        if (!r.ok) {
            std::cerr << opts.inputFile << ": error: " << r.error << std::endl;
            return 1;
        }
        if (opts.outputFile == "-") {
            std::cout << r.source;
        } else {
            std::ofstream out(opts.outputFile);
            if (!out) { std::cerr << "Error: Could not write " << opts.outputFile << std::endl; return 1; }
            out << r.source;
            if (opts.verbose) Logger::stream(LogLevel::INFO) << "Source written to: " << opts.outputFile << std::endl;
        }
        return 0;
    }

    // --compile of a tokenized BASIC 65 program
    if (opts.compile) {
        std::string in = opts.inputFile;
        for (auto& c : in) c = (char)std::tolower((unsigned char)c);
        if (in.size() > 4 && in.compare(in.size() - 4, 4, ".prg") == 0) {
            auto binary = readBinary(opts.inputFile);
            if (!compileToMachineCode(opts, argv[0], binary, [&](int line) {
                    return opts.inputFile + ": line " + std::to_string(line); }))
                return 1;
            writeFile(opts.outputFile, binary);
            return 0;
        }
    }

    if (opts.verbose) {
        Logger::stream(LogLevel::INFO) << "Input:  " << opts.inputFile << std::endl;
        Logger::stream(LogLevel::INFO) << "Output: " << opts.outputFile << std::endl;
        Logger::stream(LogLevel::INFO) << "Load:   $" << std::hex << opts.loadAddress << std::dec << std::endl;
        if (opts.lineIncrement != 10) {
            Logger::stream(LogLevel::INFO) << "Line increment: " << opts.lineIncrement << std::endl;
        }
    }

    std::string originalSource = opts.dataLoader ? loaderSource : readFile(opts.inputFile);
    std::string sourceCode;

    // Preprocess (handle #include, #define, #ifdef, etc.)
    BasicPreprocessor preprocessor;
    for (const auto& dir : opts.includePaths) preprocessor.addIncludePath(dir);
    for (const auto& [n, v] : opts.defines) preprocessor.predefine(n, v);
    try {
        sourceCode = preprocessor.preprocess(originalSource, opts.inputFile);
        if (opts.verbose && !preprocessor.getIncludedFiles().empty()) {
            Logger::stream(LogLevel::INFO) << "Included files: " << preprocessor.getIncludedFiles().size() << std::endl;
        }
    } catch (const std::exception& e) {
        std::cerr << "Preprocessor error: " << e.what() << std::endl;
        return 1;
    }

    // Block IF / proc / call (BasicStructured)
    // (--compile: the whole program compiled, a compiled proc an ordinary one;
    // else the compiled procs cut out, compiled below and linked, #577)
    BasicStructuredResult lowered = lowerBasicStructured(sourceCode, [&](int line) {
        auto o = preprocessor.getLineOrigin(line);
        return o.first.empty() ? opts.inputFile : o.first;
    }, opts.compile ? BasicLowerMode::Compiled : BasicLowerMode::Interpreted);
    // (the lowered text a build parses: the program's, or the compiled procs')
    const std::vector<int>* buildOrigin = &lowered.origin;
    auto preOrigin = [&](int loweredLine) -> std::pair<std::string, int> {
        if (loweredLine < 1 || loweredLine > (int)buildOrigin->size()) return {"", 0};
        auto o = preprocessor.getLineOrigin((*buildOrigin)[loweredLine - 1]);
        if (o.first.empty()) o.first = opts.inputFile;
        return o;
    };
    if (!lowered.errors.empty()) {
        for (const auto& [line, msg] : lowered.errors) {
            auto o = preprocessor.getLineOrigin(line);
            std::cerr << (o.first.empty() ? opts.inputFile : o.first) << ":" << (o.second ? o.second : line)
                      << ":1: error: " << msg << std::endl;
        }
        return 1;
    }

    SymbolTable symbols;
    if (!opts.symbolFile.empty()) {
        symbols.loadFromFile(opts.symbolFile);
        if (opts.verbose) {
            Logger::stream(LogLevel::INFO) << "Symbols loaded from: " << opts.symbolFile << std::endl;
        }
    }

    // --link: SYS {name} calls the C (or asm) function name through a thunk
    // (__bas_name, which enters crt0's __basic_call)
    // Labels SYS calls directly (no C thunk): the asm blocks' and the labels
    // of linked assembly files
    std::set<std::string> directLabels = lowered.asmLabels;
    directLabels.insert(lowered.dataLabels.begin(), lowered.dataLabels.end());
    for (const auto& f : opts.linkFiles) {
        std::string ext = fs::path(f).extension().string();
        if (ext != ".s45" && ext != ".s" && ext != ".asm") continue;
        std::ifstream in(f);
        std::string l;
        std::regex lab(R"(^\s*([A-Za-z_]\w*):)");
        std::smatch lm;
        while (std::getline(in, l))
            if (std::regex_search(l, lm, lab)) directLabels.insert(lm[1].str());
    }
    // (the compiled procs: SYS {__bas_mixed}, their entry, #577)
    if (!lowered.compiledProcs.empty()) directLabels.insert("__bas_mixed");
    const bool linking = !opts.linkFiles.empty() || !lowered.asmText.empty() || !lowered.compiledProcs.empty();

    std::vector<std::string> sysTargets;
    std::string programText = lowered.text;
    // --compile with --link or asm blocks (#369): the program is linked with
    // the code (no thunks, no second pass): each {name} becomes the number
    // $1000000 + k, which the compiler makes the symbol's address (a SYS's C
    // function: a direct call)
    const bool compileLink = opts.compile && linking;
    if ((!opts.ovlArgs.empty() || !opts.ovlName.empty()) && !linking && !opts.compile) {
        std::cerr << "basic45: the overlay options need --link or --compile (code overlays are linked code)" << std::endl;
        return 1;
    }
    if (!opts.mapFile.empty() && !linking && !opts.compile)
        std::cerr << "basic45: warning: --map needs --link or --compile (nothing is linked: no map written)" << std::endl;
    if (opts.debug && !linking && !opts.compile)
        std::cerr << "basic45: warning: -g needs --compile, a compiled proc or --link (nothing is linked: no .dbg written)"
                  << std::endl;
    std::vector<BasicChainOptions::LinkSym> linkSyms;
    if (compileLink) {
        // {name}, and (as without --compile) {a op b}: a symbol or a number,
        // + - * / %, a symbol or a number (#636)
        std::regex ref(R"((\bsys\s*)?\{([^{}"\n]*)\})", std::regex::icase);
        std::regex plain(R"([A-Za-z_]\w*)");
        std::regex binop(R"(^\s*([A-Za-z_]\w*|0[xX][0-9a-fA-F]+|\d+)\s*([-+*/%])\s*([A-Za-z_]\w*|0[xX][0-9a-fA-F]+|\d+)\s*$)");
        PETSCIIEncoder petscii;
        std::string out;
        size_t last = 0;
        // a symbol's number ($1000000 + its index)
        auto symNumber = [&](const std::string& name, bool cfunc) {
            bool label = directLabels.count(name) > 0;
            BasicChainOptions::LinkSym ls;
            ls.symbol = label || name[0] == '_' ? name : "_" + name;
            ls.cfunc = cfunc && !label;
            size_t k = 0;
            while (k < linkSyms.size() && !(linkSyms[k].symbol == ls.symbol && linkSyms[k].cfunc == ls.cfunc)) k++;
            if (k == linkSyms.size()) linkSyms.push_back(ls);
            char hex[16];
            std::snprintf(hex, sizeof hex, "$%X", 0x1000000u + (unsigned)k);
            return std::string(hex);
        };
        for (auto it = std::sregex_iterator(programText.begin(), programText.end(), ref); it != std::sregex_iterator(); ++it) {
            const auto& m = *it;
            size_t lineStart = programText.rfind('\n', m.position(0));
            lineStart = lineStart == std::string::npos ? 0 : lineStart + 1;
            std::string before = programText.substr(lineStart, m.position(0) - lineStart);
            size_t first = before.find_first_not_of(" \t");
            if (first != std::string::npos && (before[first] == '\'' || before.compare(first, 3, "REM") == 0 ||
                                               before.compare(first, 3, "rem") == 0))
                continue;
            if (std::count(before.begin(), before.end(), '"') % 2) continue;
            std::string name = m[2].str();
            std::vector<uint8_t> esc;
            if (petscii.escapeBytes(name, esc)) continue;     // ({clear}: an escape, not a symbol)
            std::string text;
            std::smatch bm;
            if (std::regex_match(name, plain)) {
                text = symNumber(name, m[1].matched);
            } else if (std::regex_match(name, bm, binop)) {
                // the operation in BASIC: a symbol is its address (as {name}),
                // / the whole quotient, % MOD (% alone is BASIC's binary prefix)
                auto operand = [&](const std::string& o) {
                    if (std::isalpha((unsigned char)o[0]) || o[0] == '_') return symNumber(o, false);
                    return std::to_string(std::stoul(o, nullptr, o.size() > 1 && (o[1] == 'x' || o[1] == 'X') ? 16 : 10));
                };
                if (!std::isalpha((unsigned char)bm[1].str()[0]) && bm[1].str()[0] != '_' &&
                    !std::isalpha((unsigned char)bm[3].str()[0]) && bm[3].str()[0] != '_')
                    continue;   // (numbers alone: the symbol table's substitution, below)
                std::string a = operand(bm[1].str()), b = operand(bm[3].str());
                char op = bm[2].str()[0];
                text = op == '/' ? "int(" + a + "/" + b + ")" : op == '%' ? "mod(" + a + "," + b + ")"
                                                                            : "(" + a + op + b + ")";
            } else {
                continue;
            }
            out += programText.substr(last, m.position(0) - last) + m[1].str() + text;
            last = m.position(0) + m.length(0);
        }
        out += programText.substr(last);
        programText = out;
    }
    if (linking && !compileLink) {
        std::regex sysRef(R"((\bsys\s*)\{([A-Za-z_]\w*)\})", std::regex::icase);
        std::string out;
        auto begin = std::sregex_iterator(programText.begin(), programText.end(), sysRef);
        size_t last = 0;
        for (auto it = begin; it != std::sregex_iterator(); ++it) {
            const auto& m = *it;
            // not in a comment line (' or REM) or inside a string
            size_t lineStart = programText.rfind('\n', m.position(0));
            lineStart = lineStart == std::string::npos ? 0 : lineStart + 1;
            std::string before = programText.substr(lineStart, m.position(0) - lineStart);
            size_t first = before.find_first_not_of(" \t");
            if (first != std::string::npos && (before[first] == '\'' || before.compare(first, 3, "REM") == 0))
                continue;
            if (std::count(before.begin(), before.end(), '"') % 2) continue;
            std::string name = m[2].str();
            if (directLabels.count(name)) continue;   // assembly: SYS {label} calls it directly
            if (std::find(sysTargets.begin(), sysTargets.end(), name) == sysTargets.end())
                sysTargets.push_back(name);
            out += programText.substr(last, m.position(0) - last);
            out += m[1].str() + "{__bas_" + name + "}";
            last = m.position(0) + m.length(0);
        }
        out += programText.substr(last);
        programText = out;
    }

    // quiet: no messages (the second build of --link repeats the first's).
    // unitText: the compiled procs' text instead of the program's (#577)
    auto build = [&](const SymbolTable& syms, bool quiet = false, const std::string* unitText = nullptr) -> Build {
        Build b;
        std::string text = unitText ? *unitText : syms.empty() ? programText : syms.substitute(programText);
        if (opts.minify && !unitText) {
            BasicMinifier minifier;
            text = minifier.minify(text);
            b.minOrigin = minifier.origins();
        }
        b.text = text;
        b.validator = std::make_unique<BasicValidator>(opts.inputFile);
        std::vector<int> minOrigin = b.minOrigin;
        b.validator->setOrigin([&preOrigin, minOrigin](int line) {
            int l = line;
            if (!minOrigin.empty()) l = (line >= 1 && line <= (int)minOrigin.size()) ? minOrigin[line - 1] : 0;
            return preOrigin(l);
        });
        // --c64 (#1312): a BASIC 65 keyword, at its line (as the validator's
        // errors), before the validator's tokenizer meets it
        if (BasicTokenizer::basicV2()) {
            BasicTokenizer t;
            std::istringstream lines(text);
            std::string ln;
            int n = 0, bad = 0;
            while (std::getline(lines, ln)) {
                ++n;
                try { t.tokenize(ln); } catch (const std::exception& e) {
                    int l = n;
                    if (!minOrigin.empty()) l = (n >= 1 && n <= (int)minOrigin.size()) ? minOrigin[n - 1] : 0;
                    auto o = preOrigin(l);
                    if (!quiet) std::cerr << (o.first.empty() ? opts.inputFile : o.first) << ":" << (o.second ? o.second : n)
                                          << ":1: error: " << e.what() << std::endl;
                    bad++;
                }
            }
            if (bad) {
                if (!quiet) std::cerr << "Compilation failed: " << bad << " error(s), 0 warning(s)" << std::endl;
                return b;
            }
        }
        b.validator->analyze(text, opts.lineIncrement);
        if (b.validator->hasErrors()) {
            if (!quiet) b.validator->printErrors();
            int errorCount = b.validator->getErrorCount();
            int warningCount = b.validator->getWarningCount();
            if (errorCount > 0 || (opts.strictValidation && warningCount > 0)) {
                if (!quiet) std::cerr << "Compilation failed: " << errorCount << " error(s), "
                                      << warningCount << " warning(s)" << std::endl;
                return b;
            }
        }
        b.emitter = std::make_unique<BasicEmitter>(opts.loadAddress, opts.lineIncrement);
        b.emitter->setRenameVariables(!opts.keepNames);
        b.emitter->setEncoding(opts.encoding);
        if (opts.preserveSpaces) b.emitter->setPreserveSpaces(true);
        b.binary = b.emitter->emitFromLabels(b.validator->getParser());
        int errors = 0, warnings = 0;
        for (const auto& d : b.emitter->getDiagnostics()) {
            int l = d.sourceLine;
            if (!b.minOrigin.empty()) l = (l >= 1 && l <= (int)b.minOrigin.size()) ? b.minOrigin[l - 1] : 0;
            auto o = preOrigin(l);
            if (!quiet) std::cerr << (o.first.empty() ? opts.inputFile : o.first) << ":" << (o.second ? o.second : 1)
                      << ":1: " << (d.error ? "error" : "warning") << ": " << d.message << std::endl;
            (d.error ? errors : warnings)++;
        }
        // procs never called; labels never used (a note, with -v)
        {
            const auto& refs = b.validator->getParser().getReferencedLabels();
            std::set<std::string> procNames;
            for (const auto& [name, line] : unitText ? decltype(lowered.procs){} : lowered.procs) {
                procNames.insert(LabelBasedSourceParser::upper(name));
                if (!refs.count(LabelBasedSourceParser::upper(name))) {
                    auto o = preprocessor.getLineOrigin(line);
                    if (!quiet) std::cerr << (o.first.empty() ? opts.inputFile : o.first) << ":" << (o.second ? o.second : line)
                              << ":1: warning: proc " << name << " is never called" << std::endl;
                    warnings++;
                }
            }
            if (opts.verbose && !quiet)
                for (const auto& sl : b.validator->getParser().getSourceLines()) {
                    if (sl.label.empty() || sl.label.compare(0, 2, "__") == 0) continue;
                    std::string u = LabelBasedSourceParser::upper(sl.label);
                    if (refs.count(u) || procNames.count(u)) continue;
                    int l = sl.sourceLineNum;
                    if (!b.minOrigin.empty()) l = (l >= 1 && l <= (int)b.minOrigin.size()) ? b.minOrigin[l - 1] : 0;
                    auto o = preOrigin(l);
                    std::cerr << (o.first.empty() ? opts.inputFile : o.first) << ":" << (o.second ? o.second : 1)
                              << ":1: note: label " << sl.label << " is not used" << std::endl;
                }
        }
        if (errors > 0 || (opts.strictValidation && warnings > 0)) {
            if (!quiet) std::cerr << "Compilation failed: " << errors << " error(s), " << warnings << " warning(s)" << std::endl;
            return b;
        }
        b.ok = true;
        return b;
    };

    // The source (file, line) of a line of a build's parsed text
    auto originOf = [&](const Build& b, int line) {
        int l = line;
        if (!b.minOrigin.empty()) l = (line >= 1 && line <= (int)b.minOrigin.size()) ? b.minOrigin[line - 1] : 0;
        return preOrigin(l);
    };

    // -g (#1201): the compiled code's debug information from a build: each
    // BASIC line's source, the renames, and the procs (ranges: their input
    // lines) as functions of their bodies' lines (the proc line's code is
    // the GOTO around the proc, which the code before it runs; a compiled
    // proc's, in the compiled procs' program, its entry: the parameters read)
    auto debugInfoOf = [&](const Build& b, const std::vector<BasicStructuredResult::ProcRange>& ranges) {
        BasicDebugInfo d;
        for (const auto& el : b.emitter->getEmittedLines()) {
            if (!el.sourceLine) continue;
            auto o = originOf(b, el.sourceLine);
            // (./inc.bas as inc.bas: an editor's full path ends with it)
            if (o.second) d.lineSource[el.lineNumber] = {fs::path(o.first).lexically_normal().string(), o.second};
        }
        for (const auto& [from, to] : b.emitter->getVariableMap()) d.varSource[to] = from;
        for (const auto& p : ranges) {
            auto f = preprocessor.getLineOrigin(p.first), l = preprocessor.getLineOrigin(p.last);
            if (f.first.empty()) f.first = opts.inputFile;
            if (l.first.empty()) l.first = opts.inputFile;
            int first = f.second + 1;
            if (f.first != l.first || !f.second || first > l.second) continue;
            d.funcs += ".dbg_var \"srcfunc " + p.name + " " + std::to_string(first) + " " + std::to_string(l.second) +
                       " " + fs::path(f.first).lexically_normal().string() + "\"\n";
        }
        return d;
    };

    // Every symbol not yet known as $FFFF (the most digits): the program
    // built before the link, its code placed after it
    auto placeholderSymbols = [&]() {
        SymbolTable placeholder;
        if (!opts.symbolFile.empty()) placeholder.loadFromFile(opts.symbolFile);
        std::regex braces(R"(\{([^}]*)\})");
        std::regex ident(R"([A-Za-z_]\w*)");
        PETSCIIEncoder petscii;
        for (auto it = std::sregex_iterator(programText.begin(), programText.end(), braces);
             it != std::sregex_iterator(); ++it) {
            std::string inner = (*it)[1].str();
            std::vector<uint8_t> esc;
            if (petscii.escapeBytes(inner, esc)) continue;
            for (auto jt = std::sregex_iterator(inner.begin(), inner.end(), ident);
                 jt != std::sregex_iterator(); ++jt)
                if (!placeholder.has(jt->str())) placeholder.addSymbol(jt->str(), 0xFFFF);
        }
        return placeholder;
    };

    // The compiled procs (#577): their text built (tokenized) and compiled
    // with --compile's compiler as one program (BasicChainOptions::mixed):
    // its assembly, linked after the interpreted program
    auto compileProcs = [&](std::string& asmOut) -> bool {
        buildOrigin = &lowered.compiledOrigin;
        struct Restore { const std::vector<int>*& o; const std::vector<int>* v; ~Restore() { o = v; } } restore{buildOrigin, &lowered.origin};
        Build u = build(symbols, false, &lowered.compiledText);
        if (!u.ok) return false;
        std::map<int, int> sourceOf;   // BASIC line -> parsed text line
        for (const auto& el : u.emitter->getEmittedLines()) sourceOf[el.lineNumber] = el.sourceLine;
        auto where = [&](int line) {
            auto it = sourceOf.find(line);
            if (it == sourceOf.end() || !it->second) return opts.inputFile + ": line " + std::to_string(line);
            auto o = originOf(u, it->second);
            return (o.first.empty() ? opts.inputFile : o.first) + ":" + std::to_string(o.second ? o.second : 1) + ":1";
        };
        std::string name = fs::path(opts.inputFile).filename().string();
        BasicChainOptions chain;
        chain.sourceDir = fs::path(opts.inputFile).parent_path().string();
        chain.lineNumbers = opts.lineNumbers;
        chain.checks = opts.checks;
        chain.bank = opts.bank;
        chain.mixed = true;
        BasicDebugInfo dbgInfo;
        if (opts.debug) {
            dbgInfo = debugInfoOf(u, lowered.compiledProcRanges);
            chain.debug = true;
            chain.lineSource = dbgInfo.lineSource;
            chain.varSource = dbgInfo.varSource;
        }
        auto ir = compileBasicToIR(u.binary, name, opts.speed, &chain);
        for (const auto& [line, msg] : ir.warnings) std::cerr << where(line) << ": warning: " << msg << std::endl;
        if (!ir.ok) {
            for (const auto& [line, msg] : ir.errors) std::cerr << where(line) << ": error: " << msg << std::endl;
            std::cerr << "Compilation failed: " << ir.errors.size() << " error(s) in the compiled procs" << std::endl;
            return false;
        }
        try {
            asmOut = basicIRToAssembly(ir.module, opts.optLevel, name);
        } catch (const std::exception& e) {
            std::cerr << "basic45: the compiled procs: the code generator failed: " << e.what() << std::endl;
            return false;
        }
        asmOut += dbgInfo.funcs;
        if (!opts.asmFile.empty()) {
            std::ofstream a(opts.asmFile);
            if (!a) { std::cerr << "Error: Could not write " << opts.asmFile << std::endl; return false; }
            a << asmOut;
        }
        return true;
    };

    if (opts.validateOnly) {
        // the program's own checks (labels, blocks, statements) also with
        // --link or asm / incbin blocks: their symbols stand in as $FFFF
        // (only what needs the link is left out; #636)
        Build b = linking && !compileLink ? build(placeholderSymbols()) : build(symbols);
        if (!b.ok) return 1;
        std::string procsAsm;
        if (!lowered.compiledProcs.empty() && !compileProcs(procsAsm)) return 1;
        if (opts.verbose) Logger::stream(LogLevel::INFO) << "Validation successful" << std::endl;
        return 0;
    }

    Build result;
    std::vector<uint8_t> binary;
    uint32_t codeStart = 0, codeEnd = 0;   // the linked code (and data), if any
    if (!linking || compileLink) {
        result = build(symbols);
        if (!result.ok) return 1;
        binary = result.binary;
        // the loaded code must not overwrite the loader (BASIC's program text)
        uint32_t basicEnd = opts.loadAddress + (uint32_t)binary.size() - 2;
        if (opts.dataLoader && loaderAddr < basicEnd && loaderAddr + loaderCount > opts.loadAddress) {
            std::cerr << opts.inputFile << ": error: the code ($" << std::hex << loaderAddr << "-$"
                      << loaderAddr + loaderCount - 1 << ") would overwrite the loader ($" << opts.loadAddress
                      << "-$" << basicEnd - 1 << ")" << std::dec << std::endl;
            return 1;
        }
    } else {
        // Pass 1: every symbol not yet known as $FFFF (the most digits), to
        // place the code after the program
        Build first = build(placeholderSymbols());
        if (!first.ok) return 1;
        uint32_t basicEnd = opts.loadAddress + (uint32_t)first.binary.size() - 2;
        uint32_t codeBase = (basicEnd + opts.linkAlign - 1) & ~(opts.linkAlign - 1);   // (--link-align)

        // The thunks, the linked files, the library
        std::string tools = toolDir(argv[0]);
        fs::path tmp = fs::temp_directory_path() / ("basic45_link_" + std::to_string(getpid()));
        fs::create_directories(tmp);
        std::vector<std::string> objects;
        {
            std::ofstream th(tmp / "thunks.s45");
            th << "; basic45 --link: a thunk per SYS {name} target\n";
            th << ".extern __basic_call\n.extern ___bc_target\n";
            // (the compiled procs' program has its own: __bas_mixed calls it)
            if (lowered.compiledProcs.empty()) {
                th << "; main is not needed (the program is BASIC); a C main overrides this\n";
                th << ".weak _main\n";
                th << ".segment \"code\"\n_main:\n    rts\n";
            } else {
                th << ".extern _main\n.segment \"code\"\n";
            }
            // (the entries BASIC calls, with the ROM at $C000 mapped in:
            // in the "init" sub-segment, which ln45 places first, below
            // $C000, #1090)
            th << ".segment \"init\"\n";
            if (!lowered.compiledProcs.empty()) {
                // the compiled procs (#577): their entry (the compiled
                // program's main) and the block a CALL writes: the proc's
                // number and the result's kind, the result's POINTER, the
                // parameters' (data: written before the first call fills BSS)
                th << "; the compiled procs: " << lowered.compiledProcs.size() << "\n"
                   << ".global __bas_mixed, __bas_psel, __bas_pkind, __bas_pres, __bas_parg\n"
                   // (a run-time error in the proc: its message, then its number
                   // the exit status at $FD, which comes back in A for the
                   // CALL's RREG: the program ends)
                   << ".global __bas_mixon\n"
                   << "__bas_mixed:\n    pha\n    lda #<_main\n    sta ___bc_target\n"
                   << "    lda #>_main\n    sta ___bc_target + 1\n    pla\n    jsr __basic_call\n"
                   // (X: a string result's length, #680)
                   << "    lda $FE\n    bne @ok\n    lda $FD\n    rts\n@ok:\n    lda #0\n    ldx __bas_plen\n    rts\n"
                   << ".global __bas_plen\n"
                   << ".segment \"data\"\n__bas_mixon: .byte 1\n__bas_plen: .byte 0\n"
                   << "__bas_psel: .byte 0\n__bas_pkind: .byte 0\n__bas_pres: .word 0\n__bas_parg:";
                for (size_t k = 0; k < std::max<size_t>(lowered.compiledArgs, 1); k++) th << (k ? ", 0" : " .word 0");
                th << "\n.segment \"init\"\n";
            }
            for (const auto& n : sysTargets) {
                std::string target = n[0] == '_' ? n : "_" + n;
                th << ".extern " << target << "\n.global __bas_" << n << "\n__bas_" << n << ":\n"
                   << "    pha\n    lda #<" << target << "\n    sta ___bc_target\n"
                   << "    lda #>" << target << "\n    sta ___bc_target + 1\n"
                   << "    pla\n    jmp __basic_call\n";
            }
        }
        std::string log;
        auto step = [&](const std::string& cmd, const std::string& what) {
            if (opts.verbose) Logger::stream(LogLevel::INFO) << "  " << cmd << std::endl;
            if (runCommand(cmd, &log) != 0) {
                std::cerr << "basic45: " << what << " failed:\n" << log;
                return false;
            }
            return true;
        };
        if (!step(shellQuote(tools + "/ca45") + " -c " + shellQuote((tmp / "thunks.s45").string()) +
                  " -o " + shellQuote((tmp / "thunks.o45").string()), "assembling the thunks"))
            return 1;
        objects.push_back((tmp / "thunks.o45").string());
        if (!lowered.compiledProcs.empty()) {
            std::string procsAsm;
            if (!compileProcs(procsAsm)) return 1;
            std::ofstream ps(tmp / "procs.s45");
            ps << procsAsm;
            ps.close();
            if (!step(shellQuote(tools + "/ca45") + " -c " + shellQuote((tmp / "procs.s45").string()) +
                      " -o " + shellQuote((tmp / "procs.o45").string()), "assembling the compiled procs"))
                return 1;
            objects.push_back((tmp / "procs.o45").string());
        }
        if (!lowered.asmText.empty()) {
            // asm blocks and incbin data
            std::ofstream as(tmp / "inline.s45");
            as << "; basic45: the program's asm blocks and incbin data\n" << lowered.asmText;
            as.close();
            if (!step(shellQuote(tools + "/ca45") + " -c " + shellQuote((tmp / "inline.s45").string()) +
                      " -o " + shellQuote((tmp / "inline.o45").string()), "assembling the asm blocks"))
                return 1;
            objects.push_back((tmp / "inline.o45").string());
        }
        for (size_t i = 0; i < opts.linkFiles.size(); i++) {
            const std::string& f = opts.linkFiles[i];
            std::string ext = fs::path(f).extension().string();
            std::string o = (tmp / ("link" + std::to_string(i) + ".o45")).string();
            if (ext == ".c") {
                if (!step(shellQuote(tools + "/cc45") + " -c -O2 " + shellQuote(f) + " -o " + shellQuote(o),
                          "compiling " + f)) return 1;
            } else if (ext == ".s45" || ext == ".s" || ext == ".asm") {
                if (!step(shellQuote(tools + "/ca45") + " -c " + shellQuote(f) + " -o " + shellQuote(o),
                          "assembling " + f)) return 1;
            } else {
                o = f;
            }
            objects.push_back(o);
        }
        std::string lib = opts.linkLib;
        if (lib.empty()) {
            for (const char* rel : {"/../lib/build/c45.lib", "/../lib/cc45/c45.lib"})
                if (fs::exists(tools + rel)) { lib = tools + rel; break; }
            if (lib.empty()) lib = "c45.lib";   // ln45 searches CC45_LIB
        }
        char base[8];
        snprintf(base, sizeof base, "%04X", codeBase);
        std::string codePrg = linkedName(opts, tmp, "code.prg").string();
        std::string cmd = shellQuote(tools + "/ln45") + " -prg -m -t " + base + (opts.debug ? " -g" : "") + " -o " +
                          shellQuote(codePrg);
        // (--map with --compile: the compiled program's link writes it, below)
        if (!opts.mapFile.empty() && !opts.compile) cmd += " -M " + shellQuote(opts.mapFile);
        if (!opts.stackPage.empty() && !opts.compile) cmd += " --stack-page=" + shellQuote(opts.stackPage);
        cmd += overlayLinkArgs(opts, tmp);
        for (const auto& o : objects) cmd += " " + shellQuote(o);
        cmd += " " + shellQuote(lib);
        if (!step(cmd, "linking")) return 1;

        // The symbol map: "  0000203a _name"
        SymbolTable linked;
        if (!opts.symbolFile.empty()) linked.loadFromFile(opts.symbolFile);
        std::istringstream map(log);
        std::string mline;
        std::regex mapLine(R"(^\s+([0-9a-fA-F]{8})\s+(\S+)\s*$)");
        std::smatch mm;
        while (std::getline(map, mline))
            if (std::regex_match(mline, mm, mapLine)) {
                std::string name = mm[2].str();
                unsigned long v = std::stoul(mm[1].str(), nullptr, 16);
                linked.addSymbol(name, (uint16_t)v);
                // {name} may leave out C's leading underscore
                if (name.size() > 1 && name[0] == '_' && !linked.has(name.substr(1)))
                    linked.addSymbol(name.substr(1), (uint16_t)v);
            }
        auto code = readBinary(codePrg);
        if (opts.debug && !keepDebugFile(opts, codePrg)) return 1;
        if (!collectOverlays(opts, tmp)) return 1;
        if (!getenv("BASIC45_KEEP_TMP")) fs::remove_all(tmp);
        if (code.size() < 2) { std::cerr << "basic45: the linked code is empty" << std::endl; return 1; }
        uint32_t imageBase = code[0] | (code[1] << 8);

        // Pass 2: the real addresses; the program can only get shorter
        result = build(linked, true);
        if (!result.ok) { build(linked); return 1; }
        binary = result.binary;
        uint32_t end = opts.loadAddress + (uint32_t)binary.size() - 2;
        if (end > imageBase) {
            std::cerr << "basic45: the program ($" << std::hex << end << ") overlaps the linked code ($"
                      << imageBase << ")" << std::dec << std::endl;
            return 1;
        }
        binary.insert(binary.end(), imageBase - end, 0x00);
        binary.insert(binary.end(), code.begin() + 2, code.end());
        codeStart = imageBase;
        codeEnd = imageBase + (uint32_t)code.size() - 2;
        if (opts.verbose) {
            Logger::stream(LogLevel::INFO) << "Linked code at $" << std::hex << imageBase << "-$"
                      << imageBase + code.size() - 3 << std::dec << std::endl;
            for (const auto& n : sysTargets)
                Logger::stream(LogLevel::INFO) << "  SYS {" << n << "}: thunk __bas_" << n << std::endl;
        }
    }

    // --compile: machine code
    if (opts.compile) {
        BasicDebugInfo dbgInfo;
        if (opts.debug) dbgInfo = debugInfoOf(result, lowered.procRanges);
        std::map<int, int> sourceOf;   // BASIC line -> parsed text line
        for (const auto& el : result.emitter->getEmittedLines()) sourceOf[el.lineNumber] = el.sourceLine;
        if (!compileToMachineCode(opts, argv[0], binary, [&](int line) {
                auto it = sourceOf.find(line);
                if (it == sourceOf.end() || !it->second) return opts.inputFile + ": line " + std::to_string(line);
                auto o = originOf(result, it->second);
                return (o.first.empty() ? opts.inputFile : o.first) + ":" + std::to_string(o.second ? o.second : 1) +
                       ":1: (line " + std::to_string(line) + ")";
            }, linkSyms, lowered.asmText, opts.debug ? &dbgInfo : nullptr))
            return 1;
    }

    // Dry-run mode: report actions without writing files
    if (opts.dryRun) {
        DryRunMode dryRun;
        dryRun.reportAction("write", opts.outputFile + " (" + std::to_string(binary.size()) + " bytes)");
        if (!opts.labelTableFile.empty()) dryRun.reportAction("write", opts.labelTableFile);
        if (opts.generateDocs && !opts.docsFile.empty()) dryRun.reportAction("write", opts.docsFile);
        if (opts.generateSourceMap && !opts.sourceMapFile.empty()) dryRun.reportAction("write", opts.sourceMapFile);
        if (!opts.diskImage.empty()) dryRun.reportAction("add to", opts.diskImage);
        std::cout << dryRun.simulateCompile(opts.inputFile, result.text, binary.size());
        return 0;
    }

    // Write compiled output
    writeFile(opts.outputFile, binary);

    if (!opts.labelTableFile.empty()) {
        result.emitter->outputLabelTable(opts.labelTableFile);
        if (opts.verbose) {
            Logger::stream(LogLevel::INFO) << "Label table written to: " << opts.labelTableFile << std::endl;
        }
    }

    // Source lines, read once per file (for --list and the source map)
    std::map<std::string, std::vector<std::string>> fileLines;
    auto sourceText = [&](const std::string& file, int line) -> std::string {
        auto it = fileLines.find(file);
        if (it == fileLines.end()) {
            std::vector<std::string> lines;
            std::ifstream in(file);
            std::string l;
            while (std::getline(in, l)) lines.push_back(l);
            it = fileLines.insert({file, lines}).first;
        }
        if (line < 1 || line > (int)it->second.size()) return "";
        std::string s = it->second[line - 1];
        size_t b = s.find_first_not_of(" \t");
        return b == std::string::npos ? "" : s.substr(b);
    };

    // --report: memory use (BASIC 65: program text in bank 0 up to $F6FF,
    // scalar variables at $F700-$FEFF (256), arrays and strings in bank 1)
    if (opts.report) {
        size_t basicBytes = result.binary.size() - 2;
        uint32_t basicEnd = opts.loadAddress + (uint32_t)basicBytes;
        uint32_t end = codeEnd ? codeEnd : basicEnd;
        printf("BASIC program   $%04X-$%04X  %5zu bytes, %zu lines\n", opts.loadAddress, basicEnd - 1, basicBytes,
               result.emitter->getEmittedLines().size());
        if (codeEnd)
            printf("Linked code     $%04X-$%04X  %5u bytes (C, asm, incbin)\n", codeStart, codeEnd - 1, codeEnd - codeStart);
        printf("Free to $F6FF                %5d bytes\n", (int)0xF700 - (int)end);
        printf("Longest line    %u: %zu characters listed (160 can be edited)\n",
               result.emitter->getLongestLineNumber(), result.emitter->getLongestLine());
        printf("Variables       %zu scalar (of 256, bank 0 $F700-$FEFF), %zu arrays (bank 1)\n",
               result.emitter->getScalarCount(), result.emitter->getArrayCount());
    }

    // The variables renamed to short names
    const auto& vars = result.emitter->getVariableMap();
    if (!vars.empty() && (opts.listing || opts.verbose)) {
        // (--listing asks for it on stdout; -v logs it)
        std::ostream& vo = opts.listing ? std::cout : Logger::stream(LogLevel::INFO);
        vo << "Variables:";
        for (const auto& [from, to] : vars) vo << " " << from << "->" << to;
        vo << std::endl;
    }

    if (opts.listing) {
        for (const auto& el : result.emitter->getEmittedLines()) {
            auto o = el.sourceLine ? originOf(result, el.sourceLine) : std::pair<std::string, int>{"", 0};
            char head[64];
            snprintf(head, sizeof head, "%5u  $%04X  ", el.lineNumber, el.address);
            std::string where = o.second ? fs::path(o.first).filename().string() + ":" + std::to_string(o.second) : "";
            std::cout << head;
            printf("%-16s", where.c_str());
            std::cout << "  " << (o.second ? sourceText(o.first, o.second) : ":") << std::endl;
        }
    }

    if (opts.generateDocs && !opts.docsFile.empty()) {
        BasicDocGenerator docGen;
        docGen.setLabelLines(result.validator->getParser().getLabelMap());
        std::string docs = docGen.generateMarkdown(originalSource, opts.inputFile);
        std::ofstream docFile(opts.docsFile);
        if (docFile) {
            docFile << docs;
            if (opts.verbose) {
                Logger::stream(LogLevel::INFO) << "Documentation written to: " << opts.docsFile << std::endl;
            }
        } else {
            std::cerr << "Warning: Could not write documentation file: " << opts.docsFile << std::endl;
        }
    }

    // Source map: each BASIC line and the source line it came from
    if (opts.generateSourceMap && !opts.sourceMapFile.empty()) {
        SourceMapGenerator mapGen;
        mapGen.setFile(opts.outputFile);
        for (const auto& el : result.emitter->getEmittedLines()) {
            if (!el.sourceLine) continue;
            auto o = originOf(result, el.sourceLine);
            if (!o.second) continue;
            mapGen.addMapping({el.lineNumber, (uint16_t)o.second, o.first, sourceText(o.first, o.second)});
        }
        std::ofstream mapFile(opts.sourceMapFile);
        if (mapFile) {
            mapFile << mapGen.generateJSON();
            if (opts.verbose) {
                Logger::stream(LogLevel::INFO) << "Source map written to: " << opts.sourceMapFile << std::endl;
            }
        } else {
            std::cerr << "Warning: Could not write source map file: " << opts.sourceMapFile << std::endl;
        }
    }

    // --disk: the program onto a disk image (disk45), created if missing
    if (!opts.diskImage.empty()) {
        std::string tools = toolDir(argv[0]);
        std::string disk45 = shellQuote(tools + "/disk45");
        std::string name = opts.diskName;
        if (name.empty()) name = fs::path(opts.outputFile).stem().string();
        if (name.size() > 16) name = name.substr(0, 16);
        std::string log;
        if (!fs::exists(opts.diskImage)) {
            std::string label = name;
            if (runCommand(disk45 + " create " + shellQuote(opts.diskImage) + " -n " + shellQuote(label), &log) != 0) {
                std::cerr << "basic45: could not create " << opts.diskImage << ":\n" << log;
                return 1;
            }
        }
        runCommand(disk45 + " remove " + shellQuote(opts.diskImage) + " " + shellQuote(name), &log);
        if (runCommand(disk45 + " add " + shellQuote(opts.diskImage) + " " + shellQuote(opts.outputFile) + " " +
                       shellQuote(name), &log) != 0) {
            std::cerr << "basic45: could not add the program to " << opts.diskImage << ":\n" << log;
            return 1;
        }
        if (opts.verbose) Logger::stream(LogLevel::INFO) << "Added \"" << name << "\" to " << opts.diskImage << std::endl;
        // the code overlays, by the name the program loads them by (#685)
        for (const auto& [path, oname] : overlayFiles) {
            runCommand(disk45 + " remove " + shellQuote(opts.diskImage) + " " + shellQuote(oname), &log);
            if (runCommand(disk45 + " add " + shellQuote(opts.diskImage) + " " + shellQuote(path) + " " + shellQuote(oname),
                           &log) != 0) {
                std::cerr << "basic45: could not add " << oname << " to " << opts.diskImage << ":\n" << log;
                return 1;
            }
            if (opts.verbose) Logger::stream(LogLevel::INFO) << "Added \"" << oname << "\" to " << opts.diskImage << std::endl;
        }
    }

    // --send: to a MEGA65 (mega65-tools etherload over Ethernet, or m65 over
    // the serial/JTAG link), or the --send-cmd command
    if (opts.send) {
        std::string cmd = opts.sendCmd;
        if (cmd.empty()) {
            if (!EmulatorLauncher::findOnPath("etherload").empty()) cmd = "etherload -r {prg}";
            else if (!EmulatorLauncher::findOnPath("m65").empty()) cmd = "m65 -F -r {prg}";
        }
        if (cmd.empty()) {
            std::cerr << "basic45: --send: no etherload or m65 on PATH (--send-cmd \"<command> {prg}\")" << std::endl;
            return 1;
        }
        size_t at;
        while ((at = cmd.find("{prg}")) != std::string::npos) cmd.replace(at, 5, shellQuote(opts.outputFile));
        std::cout << "Sending: " << cmd << std::endl;
        int rc = system(cmd.c_str());
        if (!(WIFEXITED(rc) && WEXITSTATUS(rc) == 0)) {
            std::cerr << "basic45: --send failed" << std::endl;
            return 1;
        }
    }

    // Run it in xemu
    if (opts.launchEmulator) {
        EmulatorLauncher launcher;
        if (!launcher.launch(opts.outputFile, opts.emulatorPath, opts.diskImage)) {
            std::cerr << "Warning: Could not launch emulator" << std::endl;
        }
    }

    if (opts.verbose) {
        Logger::stream(LogLevel::INFO) << "Generated " << binary.size() << " bytes" << std::endl;
    }

    return 0;
}
