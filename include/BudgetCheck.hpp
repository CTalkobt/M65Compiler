#pragma once
// __budget(cycles = n, bytes = n, exact) (#773): ca45's check of the limits
// on the code emitted.
//
// cc45 marks a budgeted function with .budget 0, cycles, bytes, exact, line,
// column, "file" after its .proc, and a budgeted block with .budget N, ...
// before its code and .endbudget N after it. Once a segment's bytes and relocations are
// final (O45Emitter, so ln45's link-time code generation is checked too),
// every path from a marker is followed through the machine code: to an
// .endbudget of its number, or to a return. Its cycles are the longest
// path's (CpuCycles.hpp, 40 MHz; an unknown page crossing counted), its bytes
// the instructions the paths reach (the code of what it calls not counted).
// A call to code of the same object adds the callee's longest path.
// Phase 1: a loop, a call or jump to another object or an absolute address,
// an indirect jump and `exact` are errors that say so.
#include <cstdint>
#include <string>
#include <vector>

class AssemblerParser;
struct O45Reloc;

namespace budget {

struct Segment {
    std::string name;                        // the assembler's segment
    uint32_t base = 0;                       // its address in the assembler's space
    const std::vector<uint8_t>* body = nullptr;
    const std::vector<O45Reloc>* relocs = nullptr;   // offsets within body
};

// Errors (one per line: "file:line:col: error: ...") are thrown as
// AsmDiagnostics; with parser.reportBudget each budget's values are
// added to the parser's warnings as notes
void check(AssemblerParser& parser, const std::vector<Segment>& segments, const std::vector<std::string>& imports);

}  // namespace budget
