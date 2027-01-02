#include "LinkerLog.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <cstdlib>
#include <fstream>
#include <vector>
#include <string>
#include <sstream>
#include <unistd.h>
#include <sys/stat.h>
#include <cctype>
#include <iterator>
#include <map>
#include <set>
#include "O45Reader.hpp"
#include "LtoRegen.hpp"
#include "cc45cg.hpp"
#include "Logger.hpp"
#include "O45Linker.hpp"
#include "O45Archive.hpp"
#include "Version.hpp"
#include "SelfPath.hpp"
#include "Target.hpp"

// An ifstream opens a directory but throws on the first read.
static bool isDirectory(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

static void printUsage(const char* progName) {
    std::cout << "Usage: " << progName << " [options] <file1.o45> [file2.o45 ...] [-l lib.lib ...]" << std::endl;
    std::cout << "Options:" << std::endl;
    std::cout << "  -o <file>      Output filename (default: a.out, or a.prg if -prg)" << std::endl;
    std::cout << "  -prg           Output as PRG with 2-byte load address header" << std::endl;
    std::cout << "  -basic         Output as PRG with BASIC SYS stub (loads at $2001, code at $200D;" << std::endl;
    std::cout << "                 --target=c64: $0801, code at $080D)" << std::endl;
    std::cout << "  --target=NAME  The machine: mega65 (default) or c64 (CC45_TARGET when not given): the" << std::endl;
    std::cout << "                 BASIC stub, -prg's address, the RAM's end; objects of another target refused" << std::endl;
    std::cout << "  -t <addr>      Set text segment base address (hex: 2000, $2000 or 0x2000)" << std::endl;
    std::cout << "  -d <addr>      Set data segment base address (hex; default: after text)" << std::endl;
    std::cout << "  -b <addr>      Set BSS segment base address (hex; default: after data)" << std::endl;
    std::cout << "  -z <addr>      Set zero page base address (hex; default: 02)" << std::endl;
    std::cout << "  -L <dir>       Add library search path" << std::endl;
    std::cout << "  -l <lib.lib>   Link against a library archive (selective linking)" << std::endl;
    std::cout << "  -m             Print linker map (symbol addresses) after linking" << std::endl;
    std::cout << "  -M <file>      Write detailed linker map file (segments, objects, symbols)" << std::endl;
    std::cout << "  -g             Write the debug information to <output>.dbg (JSON: lines, functions," << std::endl;
    std::cout << "                 variables, types; for a debugger)" << std::endl;
    std::cout << "  --no-dbgmon    With -g and --target=c64: leave out dbg45's monitor (c64/dbgmon.s45, which" << std::endl;
    std::cout << "                 debugging on a C64 Ultimate needs: dbg45 --u64)" << std::endl;
    std::cout << "  --no-thunks    Error on calling convention mismatches (no thunk generation)" << std::endl;
    std::cout << "  --no-sac-overlay  Give every static-allocation function its own storage" << std::endl;
    std::cout << "  --no-gc        Keep every library member pulled in, also those only dropped code" << std::endl;
    std::cout << "                 needed or whose weak definition lost (default: drop them)" << std::endl;
    std::cout << "  --print-gc     List the library members dropped" << std::endl;
    std::cout << "  --gc-inputs    Drop the unreached sections of the input objects too (roots: the" << std::endl;
    std::cout << "                 startup code, .keep sections, -u symbols; cc45 -ffunction-sections)" << std::endl;
    std::cout << "  -u <sym>       Keep <sym> and what it reaches" << std::endl;
    std::cout << "  --bss-fill=V   Byte crt0 fills BSS with at startup (default $00; $FF, 0xFF or decimal)" << std::endl;
    std::cout << "  --stack-size=N The CPU stack's share below __stack_top; malloc's heap ends there" << std::endl;
    std::cout << "                 (default 4096; $1000, 0x1000 or decimal)" << std::endl;
    std::cout << "  --stack-page=P The CPU stack in page P ($02-$FF: $17 is $1700-$17FF, from $17FF down;" << std::endl;
    std::cout << "                 0x17 or decimal), below the program or above it, or 'basic': BASIC's" << std::endl;
    std::cout << "                 own page-1 stack (the caller's). Overrides __stack_top. Default: the" << std::endl;
    std::cout << "                 16-bit stack from __stack_top ($CFFF; cc45 -fstack-top) down" << std::endl;
    std::cout << "  --section NAME=ADDR, --section=NAME=ADDR" << std::endl;
    std::cout << "                 The address of section NAME (cc45 __section variables; overrides #pragma section)" << std::endl;
    std::cout << "  --ram-top=ADDR End of the RAM a C program may use in bank 0 (default $C000: $C000-$CFFF" << std::endl;
    std::cout << "                 reads as ROM in C65 mode); for a program that maps RAM there itself" << std::endl;
    std::cout << "  --overlay-store=ADDR[-END][,ADDR-END...]" << std::endl;
    std::cout << "                        Where code overlays are kept in far memory (default $50000: bank 5):" << std::endl;
    std::cout << "                        chip RAM $10000-$5FFFF or attic RAM $8000000-$87FFFFF (copied" << std::endl;
    std::cout << "                        overlays only); a file per 64 KB bank used (.ov1, .ov2, ...)" << std::endl;
    std::cout << "  --overlay-staging=BANK  The chip RAM bank the attic RAM's files are loaded into before" << std::endl;
    std::cout << "                        they are copied up (default 5; only at start)" << std::endl;
    std::cout << "  --overlay-name=NAME   The overlay file's name on disk (default: the output's, .OV1)" << std::endl;
    std::cout << "  --overlay-out=PATH    Where to write the overlay file (default: the output's, .ov1;" << std::endl;
    std::cout << "                        its description for nm45/objdump45 next to it, .ovd)" << std::endl;
    std::cout << "  --overlay-region=ADDR-END, ADDR+SIZE" << std::endl;
    std::cout << "                        Copied overlays run at ADDR (an address, or a symbol the program" << std::endl;
    std::cout << "                        defines: _mod_area+6280), not below the stack; the largest must fit" << std::endl;
    std::cout << "  --overlay-no-load     The program loads the overlay files itself (no loader at start:" << std::endl;
    std::cout << "                        chip RAM stores, not packed)" << std::endl;
    std::cout << "  --overlay-depth=N     Calls through overlays nested at most N deep (1-255, default 32;" << std::endl;
    std::cout << "                        4 bytes each)" << std::endl;
    std::cout << "  --overlay-map         Map overlays into a window of 8 KB blocks (MAP) instead of copying them" << std::endl;
    std::cout << "  --far-object=NAME[,NAME...]  An object's code into the automatic mapped overlays, as" << std::endl;
    std::cout << "                        __far functions are (an archive member or file name, or a text symbol" << std::endl;
    std::cout << "                        the object defines)" << std::endl;
    std::cout << "  --overlay-fast-stubs  Overlay call stubs of 21 bytes (default 6: jsr __ovl_calli and the data)," << std::endl;
    std::cout << "                        a few cycles faster per call" << std::endl;
    std::cout << "  --pack-overlays       Write the overlay files packed (pack45's format; <unpack.h>): the" << std::endl;
    std::cout << "                        program's __ovl_init unpacks them at start" << std::endl;
    std::cout << "  --zp-plan-out=FILE    Write the program-wide choice of base-page block variables, for a" << std::endl;
    std::cout << "                        second build with cc45 -fzp-plan=FILE" << std::endl;
    std::cout << "  --no-lto              Link every object's machine code (no link-time code generation: by" << std::endl;
    std::cout << "                        default an object with IR, cc45's from -O1, has its code generated" << std::endl;
    std::cout << "                        again, the base-page blocks chosen for this program)" << std::endl;
    std::cout << "  --lto-report=FILE     What link-time code generation chose: each function's base-page" << std::endl;
    std::cout << "                        variables, what each saves, where the blocks went" << std::endl;
    std::cout << "  -Rbudget       A note for each __budget the link checks and is met: its longest path's cycles" << std::endl;
    std::cout << "                 and its code's bytes (cc45's -Rbudget)" << std::endl;
    std::cout << "  -Wthunk        Warn (but still generate thunks) on convention mismatches" << std::endl;
    std::cout << "  -Wno-override  No warning when the program's own definition of a library function" << std::endl;
    std::cout << "                 takes a library object's call (a program's putchar for printf)" << std::endl;
    std::cout << "  -Woverride     That warning (the default; undoes an earlier -Wno-override)" << std::endl;
    std::cout << "  -v             Log to stderr ([ln45:INFO] ...): the cross-module analysis and" << std::endl;
    std::cout << "                 informational warnings (unused global symbols, SAC overlay)" << std::endl;
    std::cout << "  -vv            As -v, plus the call graph's calls through pointers (DEBUG)" << std::endl;
    std::cout << "  -vvv, -vvvv    As -vv, plus every relocation record and patch (DEEP); -v0 off" << std::endl;
    std::cout << "  -V, --version  Print the version" << std::endl;
    std::cout << "  -?, -h, --help Display this help message" << std::endl;
}

// -t/-d/-b/-z: hex, written 2000, $2000 or 0x2000 (#366)
static uint32_t parseAddr(const std::string& opt, const std::string& s) {
    std::string v = s;
    if (!v.empty() && v[0] == '$') v = v.substr(1);
    else if (v.size() > 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) v = v.substr(2);
    unsigned long a = 0;
    try { size_t used = 0; a = std::stoul(v, &used, 16); if (used != v.size() || a > 0xFFFFFFF) throw 0; }
    catch (...) {
        std::cerr << "ln45: error: invalid address '" << s << "' for " << opt << " (hex: 2000, $2000, 0x2000)" << std::endl;
        std::exit(1);
    }
    return (uint32_t)a;
}

int main(int argc, char** argv) {
    Logger::setTool("ln45");
    int verbosity = 0;
    std::string outputFile;
    bool outputSet = false;
    bool isPrg = false;
    std::vector<std::pair<uint32_t, uint32_t>> ovlStores;   // code overlays: --overlay-store, --overlay-name, --overlay-out
    std::string ovlName, ovlOut;
    bool ovlMap = false;
    bool ovlNoLoad = false;   // --overlay-no-load (#689)
    int ovlDepth = 32;        // --overlay-depth (#689)
    // --overlay-region (#685): its start, an address or a symbol, and its
    // end (inclusive) or its size (+SIZE)
    std::string ovlRegion, ovlRegionSym;
    uint32_t ovlRegionAddr = 0, ovlRegionEnd = 0, ovlRegionSize = 0;
    std::string zpPlanOut;   // --zp-plan-out: the program-wide base-page plan (#304)
    bool ovlFastStubs = false;
    std::vector<std::string> farObjects;   // --far-object   // --overlay-fast-stubs: 21-byte overlay call stubs (#332)
    bool packOverlays = false;   // --pack-overlays: the overlay files packed (#345)
    int ovlStaging = 5;   // --overlay-staging: the bank attic RAM's files are loaded into first
    bool isBasic = false;
    bool printMap = false;
    int bssFill = -1;
    int stackSize = -1;
    int stackPage = O45Linker::STACK_PAGE_NONE;   // --stack-page
    std::map<std::string, uint32_t> sectionAddrs;   // --section NAME=ADDR
    uint32_t ramTop = 0xC000;   // bank 0 reads as RAM below $C000 in C65 mode (the target's, Target.hpp)
    bool ramTopSet = false;
    const cc45target::Target* target = cc45target::fromEnvironment();   // --target (CC45_TARGET, else mega65)
    bool gcObjects = true, printGc = false, gcInputs = false, budgetNotes = false;
    std::vector<std::string> keepSyms;
    std::string mapFile;
    bool debugFile = false;   // -g: <output>.dbg
    bool noDbgmon = false;    // --no-dbgmon: no dbg45 monitor in a -g C64 program
    uint32_t textBase = 0x2000; // sensible MEGA65 default
    bool textBaseSet = false;
    uint32_t dataBase = 0; bool dataBaseSet = false;
    uint32_t bssBase = 0;  bool bssBaseSet = false;
    uint32_t zpBase = 0;   bool zpBaseSet = false;
    std::vector<std::string> inputFiles;
    std::vector<std::string> libFiles;
    std::vector<std::string> libSearchPaths;
    O45Linker::ThunkMode thunkMode = O45Linker::THUNK_AUTO;
    bool warnOverride = true;
    bool sacOverlay = true;
    bool lto = true;           // --no-lto: link every object's machine code (#1051)
    std::string ltoReport;     // --lto-report=FILE: the facts link-time code generation used (#1052)

    // Add paths from CC45_LIB environment variable
    if (const char* envLib = std::getenv("CC45_LIB")) {
        std::string s(envLib);
        size_t pos = 0, found;
        while ((found = s.find(':', pos)) != std::string::npos) {
            if (found > pos) libSearchPaths.push_back(s.substr(pos, found - pos));
            pos = found + 1;
        }
        if (pos < s.size()) libSearchPaths.push_back(s.substr(pos));
    }

    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (standardFlag(arg) == StdFlag::Version) { std::cout << suiteVersionString("ln45") << std::endl; return 0; }
        else if (standardFlag(arg) == StdFlag::Help) { printUsage(argv[0]); return 0; }
        else if (arg == "-o" && i + 1 < argc) { outputFile = argv[++i]; outputSet = true; }
        else if (arg == "-prg") { isPrg = true; }
        else if (arg == "-basic") { isBasic = true; isPrg = true; }
        else if (arg == "-m") { printMap = true; }
        else if (arg == "-M" && i + 1 < argc) { mapFile = argv[++i]; }
        else if (arg == "-g") { debugFile = true; }
        else if (arg == "-L" && i + 1 < argc) { libSearchPaths.push_back(argv[++i]); }
        else if (arg == "-l" && i + 1 < argc) { libFiles.push_back(argv[++i]); }
        else if (arg == "-t" && i + 1 < argc) { textBase = parseAddr(arg, argv[++i]); textBaseSet = true; }
        else if (arg == "-d" && i + 1 < argc) { dataBase = parseAddr(arg, argv[++i]); dataBaseSet = true; }
        else if (arg == "-b" && i + 1 < argc) { bssBase = parseAddr(arg, argv[++i]); bssBaseSet = true; }
        else if (arg == "-z" && i + 1 < argc) { zpBase = parseAddr(arg, argv[++i]); zpBaseSet = true; }
        else if (arg == "--no-thunks") { thunkMode = O45Linker::THUNK_ERROR; }
        else if (arg == "--no-dbgmon") { noDbgmon = true; }
        else if (arg == "--no-lto") { lto = false; }
        else if (arg.rfind("--lto-report=", 0) == 0) { ltoReport = arg.substr(13); }
        else if (arg == "--no-sac-overlay") { sacOverlay = false; }
        else if (arg == "--no-gc") { gcObjects = false; }
        else if (arg == "--gc-inputs") { gcInputs = true; }
        else if (arg == "-u" && i + 1 < argc) { keepSyms.push_back(argv[++i]); }
        else if (arg == "--print-gc") { printGc = true; }
        else if (Logger::parseFlag(arg, verbosity)) { Logger::setLevel(verbosity); }
        else if (arg.rfind("--section", 0) == 0 && (arg.size() == 9 || arg[9] == '=')) {
            // --section NAME=ADDR / --section=NAME=ADDR: a section's address (cc45 __section)
            std::string v = arg.size() > 9 ? arg.substr(10) : (i + 1 < argc ? argv[++i] : "");
            size_t eq = v.find('=');
            std::string name = eq == std::string::npos ? "" : v.substr(0, eq), a = eq == std::string::npos ? "" : v.substr(eq + 1);
            unsigned long av = 0;
            try {
                size_t used = 0;
                if (!a.empty() && a[0] == '$') { av = std::stoul(a.substr(1), &used, 16); used++; }
                else av = std::stoul(a, &used, 0);
                if (name.empty() || used != a.size() || av > 0xFFFF) throw 0;
            } catch (...) {
                std::cerr << "ln45: error: invalid --section '" << v << "' (NAME=ADDR, ADDR $0000-$FFFF: $0800, 0x800, 2048)" << std::endl;
                return 1;
            }
            sectionAddrs[name] = (uint32_t)av;
        }
        else if (arg.rfind("--stack-size=", 0) == 0) {
            std::string v = arg.substr(13);
            int base = 10;
            if (!v.empty() && v[0] == '$') { v = v.substr(1); base = 16; }
            else if (v.size() > 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) { v = v.substr(2); base = 16; }
            unsigned long sv = 0;
            try { size_t used = 0; sv = std::stoul(v, &used, base); if (used != v.size() || sv > 0xFFFF) throw 0; }
            catch (...) { std::cerr << "ln45: error: invalid --stack-size value '" << arg.substr(13) << "' (0-65535, $1000, 0x1000)" << std::endl; return 1; }
            stackSize = (int)sv;
        }
        else if (arg.rfind("--stack-page=", 0) == 0) {
            std::string v = arg.substr(13);
            if (v == "basic" || v == "BASIC") stackPage = O45Linker::STACK_PAGE_BASIC;
            else {
                std::string d = v;
                int base = 10;
                if (!d.empty() && d[0] == '$') { d = d.substr(1); base = 16; }
                else if (d.size() > 2 && d[0] == '0' && (d[1] == 'x' || d[1] == 'X')) { d = d.substr(2); base = 16; }
                unsigned long pv = 0;
                try { size_t used = 0; pv = std::stoul(d, &used, base); if (d.empty() || used != d.size() || pv < 2 || pv > 0xFF) throw 0; }
                catch (...) {
                    std::cerr << "ln45: error: invalid --stack-page value '" << v << "' (a page $02-$FF: $17, 0x17 or 23 for "
                              << "$1700-$17FF; or 'basic' for BASIC's page-1 stack)" << std::endl;
                    return 1;
                }
                stackPage = (int)pv;
            }
        }
        else if (arg.rfind("--ram-top=", 0) == 0) {
            std::string v = arg.substr(10);
            int base = 10;
            if (!v.empty() && v[0] == '$') { v = v.substr(1); base = 16; }
            else if (v.size() > 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) { v = v.substr(2); base = 16; }
            unsigned long rv = 0;
            try { size_t used = 0; rv = std::stoul(v, &used, base); if (used != v.size() || rv == 0 || rv > 0x10000) throw 0; }
            catch (...) { std::cerr << "ln45: error: invalid --ram-top value '" << arg.substr(10) << "' (1-65536, $C000, 0xC000)" << std::endl; return 1; }
            ramTop = (uint32_t)rv;
            ramTopSet = true;
        }
        else if ((arg == "--target" && i + 1 < argc) || arg.rfind("--target=", 0) == 0) {
            std::string n = arg == "--target" ? std::string(argv[++i]) : arg.substr(9);
            target = cc45target::byName(n);
            if (!target) {
                std::cerr << "ln45: error: unknown target '" << n << "' (" << cc45target::names() << ")" << std::endl;
                return 1;
            }
        }
        else if (arg.rfind("--overlay-store=", 0) == 0) {
            // ADDR (to its bank's end) or ADDR-END, then (a second file) the
            // next bank's ADDR-END: each range in one bank of $10000-$5FFFF
            auto num = [](std::string v, unsigned long& out) {
                int base = 10;
                if (!v.empty() && v[0] == '$') { v = v.substr(1); base = 16; }
                else if (v.size() > 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) { v = v.substr(2); base = 16; }
                try { size_t used = 0; out = std::stoul(v, &used, base); return used == v.size() && !v.empty(); }
                catch (...) { return false; }
            };
            std::string all = arg.substr(16), why;
            ovlStores.clear();
            for (size_t p = 0; why.empty() && p <= all.size(); ) {
                size_t c = all.find(',', p);
                std::string r = all.substr(p, c == std::string::npos ? std::string::npos : c - p);
                p = c == std::string::npos ? all.size() + 1 : c + 1;
                size_t d = r.find('-', 1);
                unsigned long a = 0, e = 0;
                if (!num(r.substr(0, d), a) || (d != std::string::npos && !num(r.substr(d + 1), e))) { why = "not an address"; break; }
                if (d == std::string::npos) e = a | 0xFFFF;
                bool chip = a >= 0x10000 && e <= 0x5FFFF, attic = a >= 0x8000000 && e <= 0x87FFFFF;
                if (e < a || (!chip && !attic))
                    why = "chip RAM above bank 0, $10000-$5FFFF, or attic RAM, $8000000-$87FFFFF";
                else ovlStores.push_back({(uint32_t)a, (uint32_t)e});
            }
            if (!why.empty()) {
                std::cerr << "ln45: error: invalid --overlay-store value '" << all << "' (" << why << ")" << std::endl;
                return 1;
            }
        }
        else if (arg.rfind("--overlay-staging=", 0) == 0) {
            std::string v = arg.substr(18);
            int base = 10;
            if (!v.empty() && v[0] == '$') { v = v.substr(1); base = 16; }
            else if (v.size() > 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) { v = v.substr(2); base = 16; }
            unsigned long sv = 0;
            try { size_t used = 0; sv = std::stoul(v, &used, base); if (used != v.size()) throw 0; }
            catch (...) { sv = 0xFFFFFFFF; }
            if (sv > 5) sv = (sv & 0xFFFF) == 0 && sv <= 0x50000 ? sv >> 16 : 0;
            if (sv < 1 || sv > 5) {
                std::cerr << "ln45: error: invalid --overlay-staging value '" << arg.substr(18)
                          << "' (a chip RAM bank: 1-5, or $40000, 0x50000)" << std::endl;
                return 1;
            }
            ovlStaging = (int)sv;
        }
        else if (arg.rfind("--overlay-name=", 0) == 0) { ovlName = arg.substr(15); }
        else if (arg == "--overlay-map") { ovlMap = true; }
        else if (arg == "--overlay-no-load") { ovlNoLoad = true; }
        else if (arg.rfind("--overlay-depth=", 0) == 0) {
            std::string v = arg.substr(16);
            char* e = nullptr;
            long n = std::strtol(v.c_str(), &e, 10);
            if (v.empty() || *e || n < 1 || n > 255) {
                std::cerr << "ln45: error: invalid --overlay-depth value '" << v << "' (1-255)" << std::endl;
                return 1;
            }
            ovlDepth = (int)n;
        }
        else if (arg.rfind("--overlay-region=", 0) == 0) {
            // ADDR-END or ADDR+SIZE; ADDR a number ($C000, 0xC000, C000: hex,
            // as -t) or a symbol (anything else: _mod_area)
            ovlRegion = arg.substr(17);
            auto num = [](std::string v, unsigned long& out, int base) {
                if (!v.empty() && v[0] == '$') { v = v.substr(1); base = 16; }
                else if (v.size() > 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) { v = v.substr(2); base = 16; }
                try { size_t used = 0; out = std::stoul(v, &used, base); return used == v.size() && !v.empty(); }
                catch (...) { return false; }
            };
            size_t cut = ovlRegion.find_first_of("-+", 1);
            std::string a = ovlRegion.substr(0, cut), why;
            unsigned long av = 0, ev = 0;
            ovlRegionSym.clear();
            if (!num(a, av, 16)) {
                bool ident = !a.empty() && !std::isdigit((unsigned char)a[0]);
                for (char c : a) ident = ident && (std::isalnum((unsigned char)c) || c == '_' || c == '.');
                if (!ident) why = "'" + a + "' is neither an address nor a symbol";
                else ovlRegionSym = a;
            }
            if (why.empty() && cut == std::string::npos)
                why = ovlRegionSym.empty() ? "give its end or its size: " + a + "-END or " + a + "+SIZE"
                                           : "give its size: " + a + "+SIZE";
            else if (why.empty() && ovlRegion[cut] == '+') {
                // (a size: decimal, or $ / 0x hex)
                if (!num(ovlRegion.substr(cut + 1), ev, 10) || ev == 0 || ev > 0x10000) why = "a size from 1 to 65536";
                else ovlRegionSize = (uint32_t)ev;
            } else if (why.empty()) {
                if (!ovlRegionSym.empty()) why = "the end of a region at a symbol: its size, " + a + "+SIZE";
                else if (!num(ovlRegion.substr(cut + 1), ev, 16) || ev < av) why = "END is an address after ADDR";
                else ovlRegionEnd = (uint32_t)ev;
            }
            if (why.empty() && ovlRegionSym.empty()) {
                ovlRegionAddr = (uint32_t)av;
                if (!ovlRegionEnd) ovlRegionEnd = ovlRegionAddr + ovlRegionSize - 1;
                if (ovlRegionEnd > 0xFFFF) why = "in bank 0: $0000-$FFFF";
            }
            if (!why.empty()) {
                std::cerr << "ln45: error: invalid --overlay-region value '" << ovlRegion << "' (" << why << ")" << std::endl;
                return 1;
            }
        }
        else if (arg.rfind("--zp-plan-out=", 0) == 0) { zpPlanOut = arg.substr(14); }
        else if (arg == "--overlay-fast-stubs") { ovlFastStubs = true; }
        else if (arg.rfind("--far-object=", 0) == 0) {
            std::string v = arg.substr(13);
            for (size_t p0 = 0; p0 <= v.size();) {
                size_t c = v.find(',', p0);
                if (c == std::string::npos) c = v.size();
                if (c > p0) farObjects.push_back(v.substr(p0, c - p0));
                p0 = c + 1;
            }
        }
        else if (arg == "--pack-overlays") { packOverlays = true; }
        else if (arg.rfind("--overlay-out=", 0) == 0) { ovlOut = arg.substr(14); }
        else if (arg.rfind("--bss-fill=", 0) == 0) {
            std::string v = arg.substr(11);
            int base = 10;
            if (!v.empty() && v[0] == '$') { v = v.substr(1); base = 16; }
            else if (v.size() > 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) { v = v.substr(2); base = 16; }
            unsigned long fv = 0;
            try { size_t used = 0; fv = std::stoul(v, &used, base); if (used != v.size() || fv > 255) throw 0; }
            catch (...) { std::cerr << "ln45: error: invalid --bss-fill value '" << arg.substr(11) << "' (a byte: 0-255, $FF, 0xFF)" << std::endl; return 1; }
            bssFill = (int)fv;
        }
        else if (arg == "-Rbudget") { budgetNotes = true; }
        else if (arg == "-Wthunk") { thunkMode = O45Linker::THUNK_WARN; }
        else if (arg == "-Wno-override") { warnOverride = false; }
        else if (arg == "-Woverride") { warnOverride = true; }
        else if (arg.length() > 4 && arg.substr(arg.length() - 4) == ".lib") { libFiles.push_back(arg); }
        else inputFiles.push_back(arg);
    }

    if (inputFiles.empty()) {
        std::cerr << "ln45: no input files" << std::endl;
        printUsage(argv[0]);
        return 1;
    }

    // Auto-detect PRG from output filename
    if (!isPrg && outputSet && outputFile.length() >= 4 &&
        outputFile.substr(outputFile.length() - 4) == ".prg") {
        isPrg = true;
    }

    if (!outputSet) {
        outputFile = isPrg ? "a.prg" : "a.out";
    }

    if (!target) {
        std::cerr << "ln45: error: CC45_TARGET: unknown target '" << getenv("CC45_TARGET") << "' ("
                  << cc45target::names() << ")" << std::endl;
        return 1;
    }
    if (!ramTopSet) ramTop = target->ramTop;
    // If -basic, code starts after the 12-byte BASIC stub (10 SYS nnnn): $200D
    // after $2001 on the MEGA65, $080D after $0801 on the C64
    if (isBasic && !textBaseSet) {
        textBase = target->basicStart + 12;
    } else if (isPrg && !textBaseSet) {
        textBase = target->prgBase;
    }

    // Load all input objects
    O45Linker linker;
    linker.setTextBase(textBase);
    linker.setBasePageLayout(target->poolEnd, target->zarHi);
    linker.setCpu6502(target->cpu == cc45target::Cpu::M6502);   // (the C64's KERNAL keeps $90-$FA)
    // a C64 program with -g: dbg45's monitor (#1308), which a C64 Ultimate's
    // debugging needs (its REST API has no CPU monitor)
    if (debugFile && !noDbgmon && target->cpu == cc45target::Cpu::M6502) linker.addRequired("___dbgmon_init");
    if (dataBaseSet) linker.setDataBase(dataBase);
    if (bssBaseSet)  linker.setBssBase(bssBase);
    if (zpBaseSet)   linker.setZpBase(zpBase);
    linker.setThunkMode(thunkMode);
    linker.setWarnOverride(warnOverride);
    linker.setSacOverlay(sacOverlay);
    linker.setGcObjects(gcObjects);
    linker.setBudgetNotes(budgetNotes);
    linker.setGcInputs(gcInputs);
    for (const auto& k : keepSyms) linker.addKeepSymbol(k);
    if (bssFill >= 0) linker.setBssFill((uint8_t)bssFill);
    if (stackSize >= 0) linker.setStackSize((uint16_t)stackSize);
    if (stackPage != O45Linker::STACK_PAGE_NONE) linker.setStackPage(stackPage, ramTop);
    for (const auto& [n, a] : sectionAddrs) linker.setSectionAddr(n, a);
    // Code overlays: the file name the program loads them from (by default
    // the output's base name, upper case: PETSCII letters, with .OV1) and
    // where that file is written (the output's path with .ov1)
    {
        std::string base = outputFile;
        size_t sl = base.find_last_of('/');
        if (sl != std::string::npos) base = base.substr(sl + 1);
        size_t dot = base.find_last_of('.');
        if (dot != std::string::npos && dot > 0) base = base.substr(0, dot);
        if (ovlName.empty()) {   // (16 characters at most: 12 of the base name)
            for (char& c : base) c = (char)std::toupper((unsigned char)c);
            ovlName = base.substr(0, 12) + ".OV1";
        }
        if (ovlOut.empty()) {
            ovlOut = outputFile;
            size_t d = ovlOut.find_last_of('.'), s2 = ovlOut.find_last_of('/');
            if (d != std::string::npos && (s2 == std::string::npos || d > s2)) ovlOut = ovlOut.substr(0, d);
            ovlOut += ".ov1";
        }
        if (ovlName.size() > 16) {
            std::cerr << "ln45: error: overlay file name '" << ovlName << "' is longer than 16 characters (--overlay-name)" << std::endl;
            return 1;
        }
        linker.setOverlayFileName(ovlName);
        if (!ovlStores.empty()) linker.setOverlayStores(ovlStores);
        linker.setOverlayMap(ovlMap);
        if (!zpPlanOut.empty()) linker.setZpPlanOut(zpPlanOut);
        linker.setOverlayFastStubs(ovlFastStubs);
        for (const auto& f : farObjects) linker.addFarObject(f);
        linker.setPackOverlays(packOverlays);
        if (ovlNoLoad && packOverlays) {
            std::cerr << "ln45: error: --overlay-no-load with --pack-overlays: the program loads the files as they "
                      << "are (no loader unpacks them)" << std::endl;
            return 1;
        }
        if (ovlNoLoad)
            for (const auto& r : ovlStores)
                if (r.first >= 0x8000000) {
                    std::cerr << "ln45: error: --overlay-no-load with an attic RAM store: the program loads the files "
                              << "itself, into chip RAM (no loader copies them up)" << std::endl;
                    return 1;
                }
        linker.setOverlayNoLoad(ovlNoLoad);
        linker.setOverlayDepth(ovlDepth);
        linker.setOverlayStaging(ovlStaging);
    }

    lto::Stats ltoStats;
    ProgramFacts ltoFacts;   // (what link-time code generation used: --lto-report)
    // the inputs, read first: link-time code generation makes the objects
    // with IR again for the whole program, in rounds (B3, #1052)
    std::vector<std::pair<std::string, std::vector<uint8_t>>> objInputs;   // name, bytes
    std::vector<std::string> timeFiles;   // (the inputs, in order: their routines' times, #1185)
    std::vector<std::pair<std::string, Ar45Archive>> libInputs;
    struct LtoRef { bool lib; size_t input, member; lto::Unit unit; };
    std::vector<LtoRef> ltoUnits;
    for (const auto& filename : inputFiles) {
        if (isDirectory(filename)) {
            std::cerr << "ln45: " << filename << ": is a directory" << std::endl;
            return 1;
        }
        std::ifstream in(filename, std::ios::binary);
        if (!in.is_open()) {
            std::cerr << "ln45: cannot open " << filename << std::endl;
            return 1;
        }
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)),
                                   std::istreambuf_iterator<char>());
        in.close();

        // link-time code generation (#1051): an object with its IR (cc45 -flto)
        // has its code generated again
        if (lto) {
            lto::Unit unit;
            switch (lto::load(filename, data, unit, std::cerr)) {
                case lto::Outcome::FAILED: return 1;
                case lto::Outcome::REGENERATED:
                    ltoUnits.push_back({false, objInputs.size(), 0, std::move(unit)});
                    break;
                case lto::Outcome::OTHER_BUILD: ltoStats.otherBuild.push_back(filename); break;
                case lto::Outcome::NO_RECORD: break;
            }
        }
        objInputs.push_back({filename, std::move(data)});
        timeFiles.push_back(filename);
    }

    // Last, the standard library directories next to this executable: the
    // build tree's bin/../lib/build, an installed tree's bin/../lib/cc45
    {
        std::string base = selfpath::exeDir(argv[0]);   // (#503)
        if (!base.empty()) {
            libSearchPaths.push_back(base + "../lib/build");
            libSearchPaths.push_back(base + "../lib/cc45");
        }
    }

    // Load libraries
    for (const auto& libname : libFiles) {
        // Try the path as given first, then search CC45_LIB, -L and the
        // standard library directories
        std::string resolvedLib = libname;
        {
            // A directory of the library's name is not the library
            std::ifstream test(resolvedLib, std::ios::binary);
            if (!test.is_open() || isDirectory(resolvedLib)) {
                bool found = false;
                for (const auto& dir : libSearchPaths) {
                    std::string candidate = dir + "/" + libname;
                    std::ifstream t(candidate, std::ios::binary);
                    if (t.is_open() && !isDirectory(candidate)) { resolvedLib = candidate; found = true; break; }
                }
                if (!found) {
                    if (isDirectory(libname)) {
                        std::cerr << "ln45: " << libname << ": is a directory" << std::endl;
                        return 1;
                    }
                    std::cerr << "ln45: cannot find library " << libname << std::endl;
                    return 1;
                }
            }
        }
        std::ifstream in(resolvedLib, std::ios::binary);
        if (!in.is_open()) {
            std::cerr << "ln45: cannot open library " << resolvedLib << std::endl;
            return 1;
        }
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)),
                                   std::istreambuf_iterator<char>());
        in.close();

        Ar45Archive lib;
        std::string err;
        if (!Ar45Reader::read(data, lib, err)) {
            std::cerr << "ln45: " << libname << ": " << err << std::endl;
            return 1;
        }

        // (a member with its IR, cc45 -flto: its code generated again, as an object's)
        if (lto)
            for (size_t mi = 0; mi < lib.members.size(); mi++) {
                std::string mname = libname + "(" + lib.members[mi].name + ")";
                lto::Unit unit;
                switch (lto::load(mname, lib.members[mi].data, unit, std::cerr)) {
                    case lto::Outcome::FAILED: return 1;
                    case lto::Outcome::REGENERATED: ltoUnits.push_back({true, libInputs.size(), mi, std::move(unit)}); break;
                    case lto::Outcome::OTHER_BUILD: ltoStats.otherBuild.push_back(mname); break;
                    case lto::Outcome::NO_RECORD: break;
                }
            }
        libInputs.push_back({libname, std::move(lib)});
        timeFiles.push_back(resolvedLib);
    }
    // (exact budgets in the code generated again: the routines' times of the
    // inputs, as cc45 gave ca45 the library's, #1185)
    for (auto& u : ltoUnits) u.unit.settings.callTimeFiles = timeFiles;
    if (!ltoStats.otherBuild.empty())
        std::cerr << "ln45: warning: " << ltoStats.otherBuild.size() << " object"
                  << (ltoStats.otherBuild.size() == 1 ? "" : "s") << " ("  << ltoStats.otherBuild[0]
                  << (ltoStats.otherBuild.size() == 1 ? "" : ", ...")
                  << (ltoStats.otherBuild.size() == 1 ? ") carries" : ") carry")
                  << " IR from another build of the toolchain: linked as compiled, without link-time code "
                     "generation (compile again with this cc45)" << std::endl;

    // B7 (#1056): small functions inlined across the objects with IR, in
    // their IR, before any code is generated from it
    auto ltoStart = std::chrono::steady_clock::now();   // (#1104: the report's time)
    ProgramFacts inlined;
    // (CC45_NO_LTO_INLINE=1: not, for comparing code with and without it)
    if (!ltoUnits.empty() && !getenv("CC45_NO_LTO_INLINE")) {
        std::vector<lto::Unit*> us;
        for (auto& u : ltoUnits) us.push_back(&u.unit);
        if (int n = lto::inlineAcross(us, inlined, farObjects))
            LOG_INFO("ln45", "link-time code generation: " << n << " call(s) inlined from other objects");
    }

    // The inputs into a linker, the objects with IR generated with the facts
    // (nullptr: as cc45 made them)
    O45Linker configured = linker;
    auto build = [&](const ProgramFacts* facts, O45Linker& into) {
        into = configured;
        // (without facts the code is the object's own: the record holds what
        // cc45 generated it from, #1051)
        std::vector<std::vector<uint8_t>> made;
        std::map<size_t, size_t> objMade;                       // input -> unit
        std::map<std::pair<size_t, size_t>, size_t> memberMade;  // (library, member) -> unit
        if (facts) {
            // (the units at once, in worker processes: #1110)
            std::vector<const lto::Unit*> us;
            for (const auto& u : ltoUnits) us.push_back(&u.unit);
            if (!lto::generateAll(us, facts, made, std::cerr)) return false;
            for (size_t u = 0; u < ltoUnits.size(); u++)
                (ltoUnits[u].lib ? memberMade[{ltoUnits[u].input, ltoUnits[u].member}] : objMade[ltoUnits[u].input]) = u;
        }
        for (size_t i = 0; i < objInputs.size(); i++) {
            auto m = objMade.find(i);
            const auto& data = m != objMade.end() ? made[m->second] : objInputs[i].second;
            O45File obj;
            std::string err;
            if (!O45Reader::read(data, obj, err)) {
                std::cerr << "ln45: " << objInputs[i].first << ": " << err << std::endl;
                return false;
            }
            into.addObject(objInputs[i].first, obj);
        }
        for (size_t l = 0; l < libInputs.size(); l++) {
            Ar45Archive lib = libInputs[l].second;
            for (size_t mi = 0; mi < lib.members.size(); mi++) {
                auto m = memberMade.find({l, mi});
                if (m != memberMade.end()) lib.members[mi].data = made[m->second];
            }
            into.addLibrary(libInputs[l].first, lib);
        }
        return true;
    };
    if (ltoUnits.empty()) {
        if (!build(nullptr, linker)) return 1;
    } else {
        // B3 (#1052): the base-page blocks chosen for exactly this link. The
        // code as cc45 made it gives the candidates (cc45.zc.*) and the
        // register pool's end; the greedy pass of --zp-plan-out chooses in
        // memory; the code is generated with the choice. When that code uses
        // more of the register pool (the area then starts higher), the choice
        // is made again for the smaller area: each round only shrinks it
        std::set<std::string> ltoNames;
        for (const auto& u : ltoUnits) ltoNames.insert(u.unit.name);
        configured.setLtoInputs(ltoNames);
        // the candidates: cc45's analysis over each object's IR (#1052)
        {
            std::map<std::string, std::vector<ZpCandidate>> cands;
            for (const auto& u : ltoUnits)
                if (!lto::candidates(u.unit, cands[u.unit.name], std::cerr)) return 1;
            configured.setZpCandidates(std::move(cands));
        }
        O45Linker asMade;
        if (!build(nullptr, asMade)) return 1;
        ProgramFacts facts;
        facts.inlinedCalls = inlined.inlinedCalls;
        facts.inlinedCount = inlined.inlinedCount;
        facts.inlineDeclined = inlined.inlineDeclined;
        // B5 (#1054): the static-allocation functions on a call cycle across
        // objects that have IR get a stack frame, as cc45 gives one to a
        // function on a cycle within a file (and no base-page block); one
        // without IR on the cycle keeps the link's error
        {
            std::set<std::string> irFns;
            for (const auto& u : ltoUnits)
                for (const auto& fn : u.unit.record.module.functions) irFns.insert(fn.name);
            // (the functions with IR a link of that code finds on a cycle,
            // not yet given a frame)
            auto onCycle = [&](const O45Linker& made) {
                O45Linker probe = made;
                std::ostringstream quiet;
                std::string probeErr;
                probe.setWarningStream(&quiet);
                probe.setZpPlanOut("");
                probe.link(probeErr, false);
                std::set<std::string> fns;
                for (const auto& f : probe.recursiveSacFunctions())
                    if (irFns.count(f) && !facts.frameFns.count(f)) fns.insert(f);
                return fns;
            };
            for (const auto& f : onCycle(asMade)) facts.frameFns.insert(f);
            // a call inlined from another object can put its caller on a
            // cycle: a tail call to the callee was no recursion, a call the
            // callee makes is (#1095: pr103052 split one function per file).
            // The code with the inlining is linked, and the functions it
            // finds on a cycle get a frame too, until there are no more
            for (int round = 0; facts.inlinedCount > 0 && round < 8; round++) {
                O45Linker withInlining;
                if (!build(&facts, withInlining)) return 1;
                std::set<std::string> more = onCycle(withInlining);
                if (more.empty()) break;
                facts.frameFns.insert(more.begin(), more.end());
            }
            if (!facts.frameFns.empty()) {
                LOG_INFO("ln45", "link-time code generation: " << facts.frameFns.size()
                                     << " function(s) on a call cycle across objects given a stack frame");
                std::map<std::string, std::vector<ZpCandidate>> cands;
                for (const auto& u : ltoUnits) {
                    if (!lto::candidates(u.unit, cands[u.unit.name], std::cerr)) return 1;
                    auto& v = cands[u.unit.name];
                    v.erase(std::remove_if(v.begin(), v.end(),
                                           [&](const ZpCandidate& c) { return facts.frameFns.count(c.fn) != 0; }),
                            v.end());
                }
                configured.setZpCandidates(std::move(cands));
                // (the code as made, but with frames: what the rounds start from)
                if (!build(&facts, asMade)) return 1;
            }
        }
        uint32_t floor = 0x30;
        for (int round = 0; round < 4; round++) {
            facts.rounds = round + 1;
            O45Linker probe = asMade;
            std::ostringstream quiet;
            std::string probeErr;
            probe.setWarningStream(&quiet);
            probe.setZpPlanOut("");
            probe.setZpChoice(floor);
            probe.link(probeErr, false);   // (an error: the real link reports it)
            facts.zpBlocks = probe.zpPlan();
            facts.zpValue = probe.zpPlanValues();
            facts.zpAreaStart = probe.zpAreaStart();
            facts.zpAreaBytes = probe.zpPlanArea();
            // B6 (#1055): each function's convention; the calls the code as
            // made bridges with a thunk are made in the callee's convention
            facts.zpConv = probe.funcConventions();
            facts.convCalls = probe.thunkedCalls();
            // (no function with candidates and no call bridged: the code
            // would be the code as made)
            if (facts.zpBlocks.empty() && facts.convCalls.empty() && facts.inlinedCount == 0 && facts.frameFns.empty()) {
                linker = asMade;
                break;
            }
            if (!build(&facts, linker)) return 1;
            // the area the code made with the choice leaves
            O45Linker check = linker;
            std::ostringstream quiet2;
            check.setWarningStream(&quiet2);
            check.setZpPlanOut("");
            if (check.link(probeErr, false).empty() || check.zpAreaStart() <= probe.zpAreaStart()) break;
            floor = check.zpAreaStart();
            LOG_INFO("ln45", "link-time code generation: the register pool reaches $" << std::hex << floor << std::dec
                                 << ": the base-page blocks chosen again");
        }
        ltoStats.regenerated = (int)ltoUnits.size();
        ltoFacts = facts;
        ltoFacts.ltoObjects = (int)ltoUnits.size();
        ltoFacts.generations = lto::work().generations;
        ltoFacts.sizeTrials = lto::work().sizeTrials;
        ltoFacts.generateSeconds = lto::work().seconds;
        ltoFacts.ltoSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - ltoStart).count();
    }
    if (lto) LOG_INFO("ln45", "link-time code generation: " << ltoStats.regenerated << " object(s)");

    // Link (we always add the header ourselves in ln45_main)
    std::string linkErr;
    // --overlay-region at a symbol (#685): a first link finds where it is
    // (the overlays' place changes no other address), the second puts the
    // region there
    if (!ovlRegion.empty() && !ovlRegionSym.empty()) {
        O45Linker probe = linker;
        std::ostringstream quiet;
        probe.setWarningStream(&quiet);
        probe.setOverlayRegion(textBase, 0xFFFF, true);
        if (probe.link(linkErr, false).empty()) {
            std::cerr << "ln45: link error: " << linkErr << std::endl;
            return 1;
        }
        const auto& syms = probe.getSymbolMap();
        auto it = syms.find(ovlRegionSym);
        if (it == syms.end() && ovlRegionSym[0] != '_') {   // (a C name without its underscore)
            ovlRegionSym = "_" + ovlRegionSym;
            it = syms.find(ovlRegionSym);
        }
        if (it == syms.end()) {
            std::cerr << "ln45: error: --overlay-region: the program defines no symbol '" << ovlRegion.substr(0, ovlRegion.find('+'))
                      << "'" << std::endl;
            return 1;
        }
        ovlRegionAddr = it->second;
        ovlRegionEnd = ovlRegionAddr + ovlRegionSize - 1;
        if (ovlRegionEnd > 0xFFFF) {
            std::cerr << "ln45: error: --overlay-region: " << ovlRegionSym << " ($" << std::hex << ovlRegionAddr << std::dec
                      << ") is not in bank 0" << std::endl;
            return 1;
        }
    }
    if (!ovlRegion.empty()) linker.setOverlayRegion(ovlRegionAddr, ovlRegionEnd);
    auto binary = linker.link(linkErr, false);
    if (binary.empty()) {
        std::cerr << "ln45: link error: " << linkErr << std::endl;
        return 1;
    }
    // __budget (#773): the limits the objects left to the link
    for (const auto& n : linker.budgetNoteList()) std::cerr << n << std::endl;
    if (!linker.budgetErrors().empty()) {
        for (const auto& e : linker.budgetErrors()) std::cerr << e << std::endl;
        return 1;
    }
    if (!ltoReport.empty()) {
        std::ofstream rep(ltoReport);
        if (!rep) {
            std::cerr << "ln45: error: cannot write the LTO report '" << ltoReport << "'" << std::endl;
            return 1;
        }
        if (ltoUnits.empty())
            rep << "# link-time code generation (ln45 --lto-report): no object with IR in this link"
                << (lto ? "" : " (--no-lto)") << "\n";
        else {
            ltoFacts.zpPlaced = linker.zpBlocksPlaced();
            // (the calls still bridged: a caller in an object without IR)
            for (const auto& c : linker.thunkedCalls()) ltoFacts.convCalls.erase(c);
            cc45cg::printFacts(ltoFacts, rep);
        }
    }
    if (!ovlRegionSym.empty() && linker.getSymbolMap().at(ovlRegionSym) != ovlRegionAddr) {
        std::cerr << "ln45: error: --overlay-region: " << ovlRegionSym << " moved between the two links ($" << std::hex
                  << ovlRegionAddr << ", then $" << linker.getSymbolMap().at(ovlRegionSym) << std::dec << "); give its address"
                  << std::endl;
        return 1;
    }

    // (--print-gc asks for them; -v logs them)
    if (printGc) {
        for (const auto& n : linker.discardedObjects())
            std::cerr << "ln45: dropped " << n << " (nothing live references it)" << std::endl;
        for (const auto& n : linker.discardedSectionNames())
            std::cerr << "ln45: dropped section " << n << std::endl;
    } else if (Logger::isEnabled(LogLevel::INFO)) {
        for (const auto& n : linker.discardedObjects())
            ln45info() << "dropped " << n << " (nothing live references it)" << std::endl;
        for (const auto& n : linker.discardedSectionNames())
            ln45info() << "dropped section " << n << std::endl;
    }

    // A C program (crt0's private base page) must end below the top of bank
    // 0's RAM ($C000: $C000-$CFFF reads as ROM in C65 mode, writes go to
    // RAM), with either stack: the 8-bit stack (__stack_top = 0) or a stack
    // top set anywhere does not change that. The 16-bit CPU stack grows down
    // from __stack_top towards the end of the program (BSS and the private
    // base page): make sure there is room
    {
        const auto& syms = linker.getSymbolMap();
        if (linker.ramC000() && target == &cc45target::mega65())
            ramTop = std::max<uint32_t>(ramTop, 0xD000);   // (crt0 maps the ROM at $C000 out, #1020, #1090)
        // (an object of another target: cc45 --target exports cc45.target.NAME)
        size_t nTargets;
        const cc45target::Target* const* allTargets = cc45target::all(nTargets);
        for (size_t ti = 0; ti < nTargets; ti++) {
            const cc45target::Target* t = allTargets[ti];
            if (t == target || !syms.count(std::string("cc45.target.") + t->name)) continue;
            std::cerr << "ln45: error: an object was compiled for --target=" << t->name << ", the program is linked for "
                      << target->name << " (ln45 --target=" << t->name << ", or compile it for " << target->name << ")"
                      << std::endl;
            return 1;
        }
        auto st = syms.find("__stack_top");
        auto zp = syms.find("__zp_page");
        uint32_t end = 0;
        auto be = syms.find("__bss_end");
        if (be != syms.end()) end = be->second;
        if (zp != syms.end() && zp->second + 0x100 > end) end = zp->second + 0x100;
        auto zpi = syms.find("__zp_page_isr");
        if (zpi != syms.end() && zpi->second != 0 && zpi->second + 0x100 > end) end = zpi->second + 0x100;
        auto hex = [](uint32_t v) { std::ostringstream o; o << "$" << std::hex << std::uppercase << v; return o.str(); };
        // (why bank 0's RAM ends there: crt0 maps the ROM at $C000 out, so
        // the I/O at $D000 is next; without crt0 that ROM)
        const std::string whyTop = target != &cc45target::mega65() ? std::string(target->ramTopWhy)
                                 : ramTop >= 0xD000 ? "$D000-$DFFF is I/O" : "$C000-$CFFF reads as ROM in C65 mode";
        if (zp != syms.end()) {
            if (stackPage < 0 && st != syms.end() && st->second != 0 && st->second >= ramTop) {
                std::cerr << "ln45: error: the CPU stack top " << hex(st->second) << " is above the end of bank 0's RAM "
                          << hex(ramTop - 1) << " (" << whyTop << "; cc45 -fstack-top=ADDR "
                          << "at most " << hex(ramTop - 1) << ", or ln45 --ram-top=ADDR for a program that maps RAM there)"
                          << std::endl;
                return 1;
            }
            if (end > ramTop) {
                std::cerr << "ln45: error: program ends at " << hex(end) << ", above the end of bank 0's RAM "
                          << hex(ramTop - 1) << " (" << whyTop << "): make it smaller, or move code "
                          << "into overlays (#pragma cc45 overlay) or __far functions" << std::endl;
                return 1;
            }
        }
        if (stackPage >= 0 && st != syms.end() && st->second != 0) {
            // --stack-page: a page of its own, below the program or above
            // it; only an overlap with the program (from $2001, or a lower
            // -t / -d) or its base page is an error, and there is no
            // warning about the room left (that is the default stack's)
            uint32_t lo = st->second & ~0xFFu, hi = st->second;
            uint32_t start = std::min<uint32_t>(textBase, target->basicStart);
            if (dataBaseSet) start = std::min(start, dataBase);
            if (hi >= ramTop) {
                std::cerr << "ln45: error: the CPU stack page " << hex(lo) << "-" << hex(hi) << " (--stack-page) is above the end "
                          << "of bank 0's RAM " << hex(ramTop - 1) << " (" << whyTop << ")" << std::endl;
                return 1;
            }
            if (end > 0 && lo < end && hi >= start) {
                std::cerr << "ln45: error: the CPU stack page " << hex(lo) << "-" << hex(hi) << " (--stack-page) overlaps the "
                          << "program (" << hex(start) << "-" << hex(end - 1) << ")" << std::endl;
                return 1;
            }
            for (auto p : {zp, zpi})
                if (p != syms.end() && p->second != 0 && (p->second & ~0xFFu) == lo) {
                    std::cerr << "ln45: error: the CPU stack page " << hex(lo) << "-" << hex(hi) << " (--stack-page) is the "
                              << "program's base page (" << p->first << ")" << std::endl;
                    return 1;
                }
        } else if (st != syms.end() && st->second != 0) {
            if (end > 0 && end > st->second) {
                std::cerr << "ln45: error: program ends at " << hex(end) << ", above the CPU stack top "
                          << hex(st->second) << " (cc45 -fstack-top=ADDR, at most " << hex(ramTop - 1)
                          << "; or make the program smaller)" << std::endl;
                return 1;
            }
            // a stack share chosen (--stack-size, cc45 -fstack-size; basic45
            // links with one): the program must end below it, or the stack
            // overwrites its last variables (#467); the default share is the
            // heap's limit only
            auto ss = syms.find("__stack_size");
            uint32_t share = ss != syms.end() ? ss->second : 0;
            if (end > 0 && linker.stackSizeChosen() && share > 0 && st->second + 1 > share &&
                end > st->second + 1 - share) {
                uint32_t lo = st->second + 1 - share;
                std::cerr << "ln45: error: program ends at " << hex(end) << ", inside the " << share
                          << "-byte stack share (" << hex(lo) << "-" << hex(st->second)
                          << "): make the program smaller, or the share smaller (--stack-size, cc45 -fstack-size)"
                          << std::endl;
                return 1;
            }
            if (end > 0 && st->second + 1 - end < 0x200) {
                std::cerr << "ln45: warning: only " << (st->second + 1 - end)
                          << " bytes left for the CPU stack between the program end ($"
                          << std::hex << std::uppercase << end << ") and $" << st->second
                          << std::dec << std::endl;
            }
        }
        // malloc's automatic heap runs from the program end to __stack_size
        // below __stack_top ($C000 with the 8-bit stack): say when a program
        // that uses it leaves (almost) nothing for it
        auto hp = syms.find("__heap_ptr");
        auto hs = syms.find("__heap_start"), he = syms.find("__heap_end");
        bool autoHeap = (hs == syms.end() || hs->second == 0) && (he == syms.end() || he->second == 0);
        if (hp != syms.end() && autoHeap) {
            uint32_t top = st != syms.end() ? st->second : 0;
            auto ss = syms.find("__stack_size");
            uint32_t size = ss != syms.end() ? ss->second : 0x1000;
            uint32_t heapEnd = top ? (top + 1 > size ? top + 1 - size : 0) : 0xC000;
            uint32_t end = 0;
            auto be = syms.find("__bss_end");
            if (be != syms.end()) end = be->second;
            auto zp = syms.find("__zp_page");
            if (zp != syms.end() && zp->second + 0x100 > end) end = zp->second + 0x100;
            end = (end + 1) & ~1u;
            if (end + 4 > heapEnd) {
                std::cerr << "ln45: warning: no heap: the program ends at $" << std::hex << std::uppercase << end
                          << ", at or above the heap's end $" << heapEnd << std::dec;
                if (top) std::cerr << " (" << size << " bytes below the CPU stack top for the stack)";
                std::cerr << "; malloc returns NULL. A smaller stack share (--stack-size, cc45 -fstack-size)"
                             " or a heap elsewhere (__heap_start/__heap_end) makes room" << std::endl;
            } else if (heapEnd - end < 0x400) {
                std::cerr << "ln45: warning: only " << (heapEnd - end) << " bytes for the heap between the program end ($"
                          << std::hex << std::uppercase << end << ") and $" << heapEnd << std::dec << std::endl;
            }
        }
    }

    // Prepend PRG load address header and optional BASIC SYS stub
    if (isPrg) {
        std::vector<uint8_t> prgData;

        if (isBasic) {
            // BASIC's program text: $2001 on the MEGA65, $0801 on the C64
            uint16_t basicBase = (uint16_t)target->basicStart;

            // 2-byte PRG load address for BASIC
            prgData.push_back((uint8_t)(basicBase & 0xFF));
            prgData.push_back((uint8_t)(basicBase >> 8));

            // BASIC stub: 10 SYS <textBase>
            std::string addrStr = std::to_string(textBase);
            // No padding — real BASIC SYS tokens don't pad

            uint16_t nextLine = basicBase + 2 + 2 + 1 + (uint16_t)addrStr.length() + 1;
            prgData.push_back((uint8_t)(nextLine & 0xFF));
            prgData.push_back((uint8_t)(nextLine >> 8));
            prgData.push_back(0x0A); prgData.push_back(0x00); // line number 10
            prgData.push_back(0x9E); // SYS token
            for (char c : addrStr) {
                prgData.push_back((uint8_t)c);
            }
            prgData.push_back(0x00); // end of BASIC line
            prgData.push_back(0x00); prgData.push_back(0x00); // end of BASIC program

            // The image is linked for its addresses (the code at textBase,
            // $200D right after the stub unless -t moves it; data below it
            // with -d): pad the file up to its start so it loads there
            uint32_t stubEnd = basicBase + (uint32_t)(prgData.size() - 2);
            uint32_t imageBase = linker.imageBase();
            if (imageBase < stubEnd) {
                std::cerr << "ln45: error: " << (imageBase < textBase ? "-d $" : "-t $")
                          << std::hex << std::uppercase << imageBase
                          << " overlaps the BASIC stub at $" << basicBase << "-$" << (stubEnd - 1) << std::dec
                          << " (with -basic the program must start at or after $" << std::hex << stubEnd
                          << std::dec << ")" << std::endl;
                return 1;
            }
            prgData.insert(prgData.end(), imageBase - stubEnd, 0x00);
        } else {
            // Plain PRG: just 2-byte load address header (the image's
            // start), no BASIC stub
            prgData.push_back((uint8_t)(linker.imageBase() & 0xFF));
            prgData.push_back((uint8_t)(linker.imageBase() >> 8));
        }

        // Append the linked binary
        prgData.insert(prgData.end(), binary.begin(), binary.end());
        binary = std::move(prgData);
    }

    // Write output
    std::ofstream out(outputFile, std::ios::binary);
    if (!out.is_open()) {
        std::cerr << "ln45: cannot write " << outputFile << std::endl;
        return 1;
    }
    out.write(reinterpret_cast<const char*>(binary.data()), binary.size());
    out.close();

    // Code overlays: their files (a second bank's: the path's last
    // character counted up, prog.ov2) and their description
    if (linker.hasOverlays()) {
        const auto& files = linker.overlayFiles();
        if (files.size() > 1 && (ovlOut.empty() || ovlOut.back() < '0' || ovlOut.back() + (int)files.size() - 1 > '9')) {
            std::cerr << "ln45: error: " << files.size() << " overlay files: --overlay-out ('" << ovlOut
                      << "') must end in a digit the others count up from (as the default .ov1)" << std::endl;
            return 1;
        }
        size_t total = 0;
        for (size_t i = 0; i < files.size(); i++) {
            std::string path = ovlOut;
            path.back() = (char)(path.back() + i);
            std::ofstream of(path, std::ios::binary);
            if (!of.is_open()) {
                std::cerr << "ln45: cannot write " << path << std::endl;
                return 1;
            }
            of.write(reinterpret_cast<const char*>(files[i].data()), files[i].size());
            total += files[i].size();
        }
        // the description (never loaded) next to them: the same path with .ovd
        std::string descOut = ovlOut;
        size_t d = descOut.find_last_of('.'), s2 = descOut.find_last_of('/');
        if (d != std::string::npos && (s2 == std::string::npos || d > s2)) descOut = descOut.substr(0, d);
        descOut += ".ovd";
        std::ofstream df(descOut, std::ios::binary);
        if (!df.is_open()) {
            std::cerr << "ln45: cannot write " << descOut << std::endl;
            return 1;
        }
        const auto& desc = linker.overlayDescription();
        df.write(reinterpret_cast<const char*>(desc.data()), desc.size());
        if (files.size() == 1)
            std::cout << "Code overlays: " << ovlOut << " (" << total << " bytes; loaded as " << ovlName
                      << "), described in " << descOut << std::endl;
        else {
            std::string last = ovlName, lastPath = ovlOut;
            last.back() = (char)(last.back() + files.size() - 1);
            lastPath.back() = (char)(lastPath.back() + files.size() - 1);
            std::cout << "Code overlays: " << ovlOut << " - " << lastPath << " (" << files.size() << " files, "
                      << total << " bytes; loaded as " << ovlName << " - " << last << "), described in " << descOut << std::endl;
        }
    }

    std::cout << "Linked " << inputFiles.size() << " object"
              << (inputFiles.size() > 1 ? "s" : "")
              << " to " << outputFile << " (" << binary.size() << " bytes)" << std::endl;

    // Print map if requested
    if (printMap) {
        std::cout << std::endl << "Symbol map:" << std::endl;
        for (const auto& [name, addr] : linker.getSymbolMap()) {
            printf("  %08x %s\n", addr, name.c_str());
        }
    }

    // -g: the debug information next to the program, <output>.dbg
    if (debugFile) {
        std::string dbgOut = outputFile;
        size_t d = dbgOut.find_last_of('.'), s2 = dbgOut.find_last_of('/');
        if (d != std::string::npos && (s2 == std::string::npos || d > s2)) dbgOut = dbgOut.substr(0, d);
        dbgOut += ".dbg";
        std::ofstream df(dbgOut);
        if (!df.is_open()) {
            std::cerr << "ln45: cannot write " << dbgOut << std::endl;
            return 1;
        }
        std::string prog = outputFile.substr(outputFile.find_last_of('/') == std::string::npos ? 0 : outputFile.find_last_of('/') + 1);
        linker.writeDebugFile(df, prog);
        std::cout << "Debug information: " << dbgOut << std::endl;
    }

    // Write detailed map file if requested
    if (!mapFile.empty()) {
        std::ofstream mf(mapFile);
        if (!mf.is_open()) {
            std::cerr << "ln45: cannot write map file " << mapFile << std::endl;
            return 1;
        }
        linker.writeMap(mf);
        mf.close();
        std::cout << "Map file: " << mapFile << std::endl;
    }

    return 0;
}
