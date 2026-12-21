#pragma once
// The back end as a library (#1026, link-time code generation's stage B1;
// doc/architecture/link-time-codegen.md B.5): a module's optimized IR to
// ca45 assembly, as cc45 makes it -- IRCodeGen with the clobber rounds
// (#607), the loop-rotation trials (#138), SAC slot sharing (#324) and the
// float-copy calls (#485). cc45 calls it (CodegenStage), ln45 will with the
// program's facts. It reads no environment: everything is in the options.
#include "CodegenOptions.hpp"
#include "IR.hpp"
#include "ProgramFacts.hpp"
#include <functional>
#include <map>
#include <stdexcept>
#include <ostream>
#include <set>
#include <string>
#include <vector>

namespace cc45cg {

// One trial assembly (loop rotation): where each exported code symbol starts,
// and the code's size
struct TrialResult { std::map<std::string, uint32_t> starts; uint32_t textSize = 0; };
// Assembles the texts as the object would be (cc45: ca45 processes);
// false: no trial (the rotations are then not kept)
using SizeTrial = std::function<bool(const std::vector<std::string>&, std::vector<TrialResult>&)>;

// What cl45 reads of the code generated
struct Result {
    std::map<std::string, int> frames;   // function -> bytes of its stack frame
    std::set<std::string> selfRec;       // functions that call themselves kept in static allocation
    std::vector<ZpCandidate> zpCandidates;   // the base-page candidates of the code returned (#1052)
    std::set<std::string> rotated;           // the functions whose loop rotation was kept (the trials)
    std::vector<std::string> warnings;       // the code generator's warnings, once each (#776: __inline_var)
};

// An error of the code generator, with the source line it was generating
// code for (none: line 0); what() is the message as cc45 reports it
struct Error : std::runtime_error {
    std::string file;
    int line = 0;
    Error(const std::string& what, std::string f, int l) : std::runtime_error(what), file(std::move(f)), line(l) {}
};

// The module's assembly (an error: Error). The module is changed (loop rotation, the
// functions' argLists). facts: nullptr in cc45; trial: empty for none;
// trace: -Roptir's rotation lines; result: for cl45 (opts.lint)
// rotations: the loop rotations to keep, decided before (cc45's, in its IR
// record): no trials
std::string generate(ir::Module& module, const CodegenOptions& opts, const ProgramFacts* facts,
                     const SizeTrial& sizeTrial, std::ostream* trace, Result* result,
                     const std::set<std::string>* rotations = nullptr);

// B3 step 1 (#1052): each function's base-page candidates in the module's
// IR, as cc45's own analysis finds them (IRCodeGen::zpCandidatesOf), in the
// order of the cc45.zc.* records (by storage symbol): what ln45 chooses from
// (rotated: the loop rotations cc45 kept, as its record says)
std::vector<ZpCandidate> zpCandidates(ir::Module module, const CodegenOptions& opts, const std::set<std::string>& rotated);

// What link-time code generation knew of the program (ln45 --lto-report)
void printFacts(const ProgramFacts& facts, std::ostream& out);

// An object's IR record (OPT_IR): its header (format, toolchain build, ca45's
// arguments, the code generator's main options) and its IR, printed as
// CC45_DUMP_IR prints it (nm45 --ir, objdump45 --ir). false: why, in error
// (no record: "no IR record")
bool printIrRecord(const std::vector<uint8_t>& object, std::ostream& out, std::string& error);

}  // namespace cc45cg
