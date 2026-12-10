// The back end's reports of link-time code generation (#1052): the facts ln45
// used (--lto-report) and an object's IR record (nm45 / objdump45 --ir).
// Kept apart from cc45cg.cpp, so the tools that only print link no code generator.
#include "cc45cg.hpp"
#include "BuildId.hpp"
#include "IRSerializer.hpp"
#include "O45Reader.hpp"
#include "O45Types.hpp"
#include <iomanip>

void cc45cg::printFacts(const ProgramFacts& facts, std::ostream& out) {
    out << "# link-time code generation (ln45 --lto-report): the base-page blocks chosen for this program\n";
    out << "area: $" << std::hex << std::setw(2) << std::setfill('0') << facts.zpAreaStart << std::dec
        << std::setfill(' ') << ", " << facts.zpAreaBytes << " bytes\n";
    uint32_t chosenValue = 0;
    for (const auto& [f, vars] : facts.zpBlocks) {
        out << "\nfn " << f;
        auto at = facts.zpPlaced.find(f);
        if (at != facts.zpPlaced.end())
            out << "  block $" << std::hex << at->second.first << std::dec << ", " << at->second.second << " bytes";
        else if (vars.empty())
            out << "  no block";
        out << "\n";
        // (the candidates of f: chosen first, then those left out)
        for (int chosen = 1; chosen >= 0; chosen--)
            for (const auto& [sym, value] : facts.zpValue) {
                if (sym.compare(0, f.size(), f) != 0 || sym.size() <= f.size() + 2 || sym.compare(f.size(), 2, "__") != 0)
                    continue;
                std::string rest = sym.substr(f.size() + 2);
                if (rest.rfind("local_", 0) != 0 && rest.rfind("param_", 0) != 0) continue;
                if ((vars.count(sym) != 0) != (chosen == 1)) continue;
                out << "  " << (chosen ? "+ " : "- ") << sym << "  saves about " << value << " bytes\n";
                if (chosen) chosenValue += value;
            }
    }
    out << "\n# + chosen, - left out (the area or a block active together with it had no room)\n";
    out << "# chosen: about " << chosenValue << " bytes of code saved\n";
    // B6 (#1055)
    out << "\n# calls made in the callee's calling convention (no thunk): " << facts.convCalls.size() << "\n";
    for (const auto& [caller, callee] : facts.convCalls) {
        auto c = facts.zpConv.find(callee);
        out << "call " << caller << " -> " << callee
            << (c == facts.zpConv.end() ? "" : c->second ? "  (ZP convention)" : "  (stack convention)") << "\n";
    }
    // B7 (#1056)
    out << "\n# calls inlined from another object: " << facts.inlinedCount << "\n";
    for (const auto& [caller, callee] : facts.inlinedCalls) out << "inline " << callee << " into " << caller << "\n";
    // (-Os objects: the callees whose inlining would make the code larger, #1086)
    for (const auto& [object, callee, more] : facts.inlineDeclined)
        out << "keep the calls of " << callee << " in " << object << " (-Os: inlined, " << more << " bytes more)\n";
    // B5 (#1054)
    out << "\n# functions on a call cycle across objects, given a stack frame: " << facts.frameFns.size() << "\n";
    for (const auto& f : facts.frameFns) out << "frame " << f << "\n";
    // #1104 (the times change from link to link: the report's last lines)
    out << "\n# work: " << facts.ltoObjects << " object(s) with IR, their code generated " << facts.generations
        << " time(s) in " << facts.rounds << " base-page round(s)";
    if (facts.sizeTrials) out << ", " << facts.sizeTrials << " more to measure -Os inlining";
    if (!facts.generations) out << " (linked as cc45 made them: nothing chosen changes their code)";
    out << "\n" << std::fixed << std::setprecision(3) << "time: " << facts.generateSeconds << " s generating and assembling, "
        << facts.ltoSeconds << " s in link-time code generation\n";
    out.unsetf(std::ios::floatfield);
}

bool cc45cg::printIrRecord(const std::vector<uint8_t>& object, std::ostream& out, std::string& error) {
    O45File obj;
    if (!O45Reader::read(object, obj, error)) return false;
    std::vector<std::vector<uint8_t>> payloads;
    for (const auto& o : obj.options)
        if (o.type == OPT_IR) payloads.push_back(o.data);
    if (payloads.empty()) {
        error = "no IR record (compiled at -O0 or with -fno-lto)";
        return false;
    }
    std::vector<uint8_t> stream = o45DecodeIr(payloads);
    irser::Record rec;
    if (stream.empty() || !irser::read(stream, rec, error)) {
        if (error.empty()) error = "the IR record cannot be read";
        return false;
    }
    const CodegenOptions& o = rec.opts;
    out << "; IR record (OPT_IR): format " << irser::FORMAT << ", " << stream.size() << " bytes\n";
    out << "; toolchain build " << rec.buildId
        << (rec.buildId == toolchainBuildId() ? " (this one: ln45 generates its code again)"
                                              : " (another one: ln45 links its machine code)") << "\n";
    out << "; ca45 arguments: " << (rec.assemblerArgs.empty() ? "(none)" : rec.assemblerArgs) << "\n";
    out << "; code generation: " << (o.zpCall ? "ZP convention" : "stack convention")
        << (o.staticAlloc ? ", static allocation" : "") << (o.functionSections ? ", function sections" : "")
        << (o.zpLocals ? "" : ", -fno-zp-locals")
        << (o.zpLocalsMax >= 0 ? ", -fzp-locals-max=" + std::to_string(o.zpLocalsMax) : std::string())
        << (o.zpPlan.empty() ? "" : ", -fzp-plan") << "\n";
    ir::Printer::print(out, rec.module);
    return true;
}
