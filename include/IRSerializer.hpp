#pragma once
// The IR record of an object (#1026, link-time code generation's stage B2;
// doc/architecture/link-time-codegen.md B.3): a module's optimized IR and
// the code generator's options, as bytes, and back. cc45 -flto writes them
// in the .o45 (OPT_IR); ln45 reads them and generates the code again.
//
// Every field of ir::Module (and of what it holds) and of CodegenOptions is
// written: a field added to one of them goes here too, in write and read
// (the round trip, test_lto.sh, finds one that does not: the programs built
// from the record differ).
#include "CodegenOptions.hpp"
#include "IR.hpp"
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace irser {

// The stream's format; another format is not read
constexpr uint32_t FORMAT = 14;   // (14: Inst::aliasClass, #1351; 2: the rotations kept, #1052; 3: Inst::inSeg, #1140; 4: __budget, #773; 5: __assume, #768;
                                 // 6: __budget's stack and zp; 7: its total_bytes; 8: __carry, #770; 9: __regs, #770; 10: inlineVars, #776;
                                 // 11: __inline_var, #776; 12: CodegenOptions::target, the C64 target;
                                 // 13: Function::noInline, #1345)

// What a record holds: the toolchain build that wrote it (ln45 uses a record
// only from its own: toolchainBuildId()), ca45's arguments for the object
// (-P passes, -ffunction-sections: the code assembled as cc45 assembled it),
// the code generator's options and the module
struct Record {
    std::string buildId;
    std::string assemblerArgs;
    CodegenOptions opts;
    ir::Module module;
    // the functions whose loop rotation cc45 kept (its trials, #138): the
    // code as cc45 made it, without the trials (cc45cg::zpCandidates, #1052)
    std::set<std::string> rotated;
};

std::vector<uint8_t> write(const ir::Module& module, const CodegenOptions& opts, const std::string& buildId,
                           const std::string& assemblerArgs, const std::set<std::string>& rotated = {});

// Read back. false (and why, in error): not a record of this format, or damaged
// (validate's checks included)
bool read(const std::vector<uint8_t>& data, Record& record, std::string& error);

// What the code generator assumes of the IR cc45 builds, checked on a module
// read (#1114): enums in range, virtual registers below nextVreg, branch,
// switch and phi labels blocks of the function, the operands an instruction
// needs, as many parameter names as types. Throws std::runtime_error (why)
void validate(const ir::Module& module);

}  // namespace irser
