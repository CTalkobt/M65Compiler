// ln45's link-time code generation (#1051): see LtoRegen.hpp
#include "LtoRegen.hpp"
#include "BuildId.hpp"
#include "Ca45Object.hpp"
#include "IRSerializer.hpp"
#include "O45Reader.hpp"
#include "O45Types.hpp"
#include "cc45cg.hpp"
#include <sstream>

namespace lto {

Outcome regenerate(const std::string& name, std::vector<uint8_t>& data, std::ostream& diag) {
    O45File obj;
    std::string err;
    if (!O45Reader::read(data, obj, err)) return Outcome::NO_RECORD;   // (ln45 reports it as it reads it)
    std::vector<std::vector<uint8_t>> payloads;
    for (const auto& o : obj.options)
        if (o.type == OPT_IR) payloads.push_back(o.data);
    if (payloads.empty()) return Outcome::NO_RECORD;

    irser::Record rec;
    std::vector<uint8_t> stream = o45DecodeIr(payloads);
    if (stream.empty() || !irser::read(stream, rec, err)) {
        diag << "ln45: " << name << ": the IR record (cc45 -flto) cannot be read" << (err.empty() ? "" : ": " + err)
             << std::endl;
        return Outcome::FAILED;
    }
    if (rec.buildId != toolchainBuildId()) return Outcome::OTHER_BUILD;

    // ca45's settings, as cc45 ran it for this object
    ca45obj::Settings settings;
    {
        std::istringstream as(rec.assemblerArgs);
        for (std::string a; as >> a;) {
            if (ca45obj::applyOption(a, settings, err) == ca45obj::Option::APPLIED) continue;
            diag << "ln45: " << name << ": the IR record's assembler option '" << a << "' is not one of ca45's" << std::endl;
            return Outcome::FAILED;
        }
        ca45obj::addDefaults(settings);
    }
    const std::string asmName = name + " (lto)";

    // loop rotation's trial assemblies, in this process
    cc45cg::SizeTrial trial = [&](const std::vector<std::string>& texts, std::vector<cc45cg::TrialResult>& out) {
        out.clear();
        for (const auto& text : texts) {
            std::vector<uint8_t> bytes;
            std::ostringstream quiet;   // (cc45's trials are quiet too)
            O45File t;
            std::string e;
            if (!ca45obj::assemble(text, asmName, settings, bytes, quiet) || !O45Reader::read(bytes, t, e)) return false;
            cc45cg::TrialResult r;
            for (const auto& x : t.exports)
                if ((x.segment & 0x7F) == SEG_TEXT) r.starts[x.name] = x.offset;
            r.textSize = (uint32_t)t.textBody.size();
            out.push_back(std::move(r));
        }
        return true;
    };

    std::string text;
    try {
        text = cc45cg::generate(rec.module, rec.opts, nullptr, trial, nullptr, nullptr);
    } catch (const std::exception& e) {
        diag << "ln45: " << name << ": link-time code generation: " << e.what() << std::endl;
        return Outcome::FAILED;
    }
    std::vector<uint8_t> out;
    if (!ca45obj::assemble(text, asmName, settings, out, diag)) {
        diag << "ln45: " << name << ": the code generated at link time does not assemble" << std::endl;
        return Outcome::FAILED;
    }
    data = std::move(out);
    return Outcome::REGENERATED;
}

}  // namespace lto
