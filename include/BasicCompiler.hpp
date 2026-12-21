#pragma once
// basic45 --compile (#369): a tokenized BASIC 65 program to cc45's IR
// (ir::Module), which cc45's IR passes and IRCodeGen make into ca45 assembly.
// The program's statements become the function main; its variables globals
// (floats, 16-bit integers, strings); BASIC's arithmetic the float runtime of
// the library (the BASIC 65 ROM's routines); PRINT, the strings and the
// errors lib/stdlib_asm/basic_rt.s45 and lib/stdlib_asm/basic_str.s45.
// See doc/bin/basic45.md (Compiling).

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ir { struct Module; }

// Chaining (DLOAD / LOAD, #369): REM PRAGMA IMPORT's map file when the
// pragma names none (basic45 --import-map), and where the pragma's names
// are found (the source's directory)
struct BasicChainOptions {
    std::string importMap;
    std::string sourceDir;
    // --line-numbers: each line that can raise an error records its number
    // (the messages' " IN line", EL); off: neither (#483)
    bool lineNumbers = false;
    // --checks: the checks of the program's own values and flow (?ILLEGAL
    // QUANTITY, ?BAD SUBSCRIPT, ?SYNTAX ERROR when run, RETURN without GOSUB,
    // ...); off: none, undefined behaviour instead (#489)
    bool checks = false;
    // --bank=N (#580): the arrays and the string variables in bank N (1, 4
    // or 5; lib/stdlib_asm/basic_bank.s45), not on the program's heap; 0: there
    int bank = 0;
    // --link (#369): the program's {name} references, each written as the
    // number $1000000 + its index (BASIC 65 has no such number): the
    // object's symbol (C's _name, an assembly label as it is) and whether
    // it is a SYS's C function (a direct call: SYS's A, X, Y its first three
    // parameters, its result in A / X for RREG)
    struct LinkSym {
        std::string symbol;
        bool cfunc = false;
    };
    std::vector<LinkSym> linkSyms;
    // basic45's compiled procs in an interpreted program (#577): the
    // program is their bodies, each starting with a line IMPORT p, q, ...
    // (its parameters). main runs the one __bas_psel names (1, 2, ... in
    // the order of the IMPORT lines), its parameters read first from the
    // interpreter's variables whose POINTERs are in __bas_parg; RETURN expr
    // writes the result to the one in __bas_pres (__bas_pkind: 0 none, 1 a
    // float, 2 an integer) and returns, as does END. RETURN alone is a
    // GOSUB's
    bool mixed = false;
    // -g (#1201): debug information. Each BASIC line's source (file, line),
    // the instructions' locations (the line table; a line not here keeps its
    // BASIC line number, of sourceName); the variables as debug variables
    // (ir::Module::debugGlobals) under their source names: varSource maps a
    // name as the program has it (upper case, $ / %: PL$) to the source's
    // (PLAYER$, basic45's rename), a name not in it is its own; lower case
    bool debug = false;
    std::map<int, std::pair<std::string, int>> lineSource;
    std::map<std::string, std::string> varSource;
};

struct BasicCompileResult {
    bool ok = false;
    // REM PRAGMA EXPORT: the map file's text (empty: no export)
    std::string exportMap;
    // BASIC line number (0: none), message
    std::vector<std::pair<int, std::string>> errors;
    // BASIC line number, message: what compiles but differs from the interpreter
    std::vector<std::pair<int, std::string>> warnings;
    std::shared_ptr<ir::Module> module;
};

// prg: a tokenized BASIC 65 program (its load address first). speed
// (--speed): + - * / and comparisons of floats by the RAM routines
// (float_fast.s45), not the ROM's
BasicCompileResult compileBasicToIR(const std::vector<uint8_t>& prg, const std::string& sourceName,
                                    bool speed = false, const BasicChainOptions* chain = nullptr);

// The module as ca45 assembly (relocatable: ca45 -c, then ln45 -basic with
// c45.lib): cc45's IR passes at -O<optLevel>, then IRCodeGen. Throws on an
// error of the code generator.
std::string basicIRToAssembly(std::shared_ptr<ir::Module> module, int optLevel, const std::string& sourceName);
