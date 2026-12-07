// ln45's link-time code generation (#1051, #1052): see LtoRegen.hpp
#include "LtoRegen.hpp"
#include "AsmDiag.hpp"
#include "BuildId.hpp"
#include "O45Reader.hpp"
#include "O45Types.hpp"
#include "cc45cg.hpp"
#include <sstream>

namespace lto {

Outcome load(const std::string& name, const std::vector<uint8_t>& data, Unit& unit, std::ostream& diag) {
    O45File obj;
    std::string err;
    if (!O45Reader::read(data, obj, err)) return Outcome::NO_RECORD;   // (ln45 reports it as it reads it)
    std::vector<std::vector<uint8_t>> payloads;
    for (const auto& o : obj.options)
        if (o.type == OPT_IR) payloads.push_back(o.data);
    if (payloads.empty()) return Outcome::NO_RECORD;

    unit = Unit();
    unit.name = name;
    std::vector<uint8_t> stream = o45DecodeIr(payloads);
    if (stream.empty() || !irser::read(stream, unit.record, err)) {
        diag << "ln45: " << name << ": the IR record cannot be read" << (err.empty() ? "" : ": " + err)
             << std::endl;
        return Outcome::FAILED;
    }
    if (unit.record.buildId != toolchainBuildId()) return Outcome::OTHER_BUILD;

    std::istringstream as(unit.record.assemblerArgs);
    for (std::string a; as >> a;) {
        if (ca45obj::applyOption(a, unit.settings, err) == ca45obj::Option::APPLIED) continue;
        diag << "ln45: " << name << ": the IR record's assembler option '" << a << "' is not one of ca45's" << std::endl;
        return Outcome::FAILED;
    }
    ca45obj::addDefaults(unit.settings);
    return Outcome::REGENERATED;
}

bool generate(const Unit& unit, const ProgramFacts* facts, std::vector<uint8_t>& out, std::ostream& diag) {
    const std::string asmName = unit.name + " (lto)";
    // loop rotation's trial assemblies, in this process
    cc45cg::SizeTrial trial = [&](const std::vector<std::string>& texts, std::vector<cc45cg::TrialResult>& res) {
        res.clear();
        for (const auto& text : texts) {
            std::vector<uint8_t> bytes;
            std::ostringstream quiet;   // (cc45's trials are quiet too)
            O45File t;
            std::string e;
            if (!ca45obj::assemble(text, asmName, unit.settings, bytes, quiet) || !O45Reader::read(bytes, t, e))
                return false;
            cc45cg::TrialResult r;
            for (const auto& x : t.exports)
                if ((x.segment & 0x7F) == SEG_TEXT) r.starts[x.name] = x.offset;
            r.textSize = (uint32_t)t.textBody.size();
            res.push_back(std::move(r));
        }
        return true;
    };

    // (generate changes the module: loop rotation; each round starts from the record's)
    ir::Module module = unit.record.module;
    std::string text;
    try {
        text = cc45cg::generate(module, unit.record.opts, facts, trial, nullptr, nullptr);
    } catch (const cc45cg::Error& e) {
        // (where in the source: ln45: <file>:<line>:)
        if (e.line > 0 && !e.file.empty())
            diag << "ln45: " << e.file << ":" << e.line << ": error: " << e.what() << " (link-time code generation of "
                 << unit.name << ")" << std::endl;
        else
            diag << "ln45: " << unit.name << ": link-time code generation: " << e.what() << std::endl;
        return false;
    } catch (const std::exception& e) {
        diag << "ln45: " << unit.name << ": link-time code generation: " << e.what() << std::endl;
        return false;
    }
    // ca45's messages on the code: its warnings are cc45's own, which cc45
    // showed when it compiled the same source (#1067), so not again (and not
    // once per round); an error names the source line, as cc45's do
    std::ostringstream msgs;
    if (!ca45obj::assemble(text, asmName, unit.settings, out, msgs)) {
        std::istringstream in(asmdiag::annotate(text, msgs.str()));
        for (std::string l; std::getline(in, l);)
            if (!l.empty()) diag << "ln45: " << l << std::endl;
        diag << "ln45: " << unit.name << ": the code generated at link time does not assemble" << std::endl;
        return false;
    }
    return true;
}

}  // namespace lto
