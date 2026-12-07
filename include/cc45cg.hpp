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
};

// The module's assembly. The module is changed (loop rotation, the
// functions' argLists). facts: nullptr in cc45; trial: empty for none;
// trace: -Roptir's rotation lines; result: for cl45 (opts.lint)
std::string generate(ir::Module& module, const CodegenOptions& opts, const ProgramFacts* facts,
                     const SizeTrial& sizeTrial, std::ostream* trace, Result* result);

}  // namespace cc45cg
