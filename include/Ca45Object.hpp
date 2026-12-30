#pragma once
// ca45's assembly of a source into a relocatable object (.o45), as a function
// (#1051): ca45 -c runs it, and so does ln45 for the code it generates again
// from an object's IR record (link-time code generation), so the two assemble
// alike. The options are ca45's own (applyOption), parsed in one place.
#include "AssemblerOptimizer.hpp"
#include "AssemblerParser.hpp"
#include "Preprocessor.hpp"
#include <cstdint>
#include <map>
#include <memory>
#include <ostream>
#include <string>
#include <vector>

namespace ca45obj {

// What the assembly depends on, from ca45's options
struct Settings {
    int optimizationLevel = 2;
    OptimizationFlags optFlags = OptimizationFlags::fromLevel(2);
    bool functionSections = false;
    bool cpu6502 = false;
    bool lower6502 = false;   // --target=c64: 45GS02 code lowered to the 6502's
    bool undocumented = false;   // -fundocumented: the lowered code may use the stable undocumented opcodes (#1241)
    bool warnOverflow = false;
    bool warnUnderflow = false;
    bool verboseOptimizer = false;
    bool reportBudget = false;   // -Rbudget (#773)
    bool optSize = false;        // -Os: code size over speed where the optimizer chooses
    bool budgetsToLink = false;  // (ln45's link-time code generation) every __budget left to the link's check
    std::vector<std::string> callTimeFiles;   // --call-times=FILE (#1185)
    bool traceMachState = false;
    bool enableExperimental = false;
    bool lintMode = false;
    std::map<std::string, uint32_t> predefinedSymbols;     // -D (numbers)
    std::map<std::string, std::string> initialSymbols;     // -D (the preprocessor's)
    std::vector<std::string> includePaths;                 // -I
};

enum class Option { APPLIED, OTHER, BAD };

// One of ca45's assembly options (-O, -P, -D, -I, -ffunction-sections,
// -Woverflow / -Wunderflow, -Roptimizer, -Rmachstate, --experimental):
// APPLIED; OTHER: not one of them; BAD: one, but wrong (why, in error)
Option applyOption(const std::string& arg, Settings& s, std::string& error);

// The symbols ca45 defines unless -D did (cc45.zeroPageStart, __sp_base)
void addDefaults(Settings& s);

// A source parsed (pass 1). The preprocessor is kept for its dependencies
struct Unit {
    Preprocessor preprocessor{false};
    std::unique_ptr<AssemblerParser> parser;
};

// Preprocess, expand the macros, lex, pass 1. false: an error, written to diag
// as ca45 writes it
bool parse(Unit& unit, const std::string& source, const std::string& inputFile, const Settings& s, std::ostream& diag);

// Pass 2 and the object, after parse: the checks of ca45 -c (a call to an
// undefined symbol: an error; a .zar block without its size: a warning) to
// diag. Empty: an error
std::vector<uint8_t> object(AssemblerParser& parser, const std::string& inputFile, std::ostream& diag);

// An exception from the assembly, written as ca45 writes it
void reportException(const std::exception& e, const std::string& inputFile, std::ostream& diag);

// The whole of it: source text to object, its warnings and errors to diag.
// false: an error
bool assemble(const std::string& source, const std::string& inputFile, const Settings& s, std::vector<uint8_t>& o45,
              std::ostream& diag);

}  // namespace ca45obj
