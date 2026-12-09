// ln45's link-time code generation (#1051, #1052): see LtoRegen.hpp
#include "LtoRegen.hpp"
#include "AsmDiag.hpp"
#include "BuildId.hpp"
#include "O45Reader.hpp"
#include "O45Types.hpp"
#include "IRInline.hpp"
#include "IROptimizer.hpp"
#include "cc45cg.hpp"
#include <chrono>
#include <cctype>
#include <map>
#include <sstream>

namespace lto {

Work& work() {
    static Work w;
    return w;
}

// (adds the time from its making to its end to work().seconds)
namespace {
struct Timed {
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    ~Timed() { work().seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); }
};
}  // namespace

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

// loop rotation's trial assemblies, in this process
static cc45cg::SizeTrial trialOf(const Unit& unit, const std::string& asmName) {
    return [&unit, asmName](const std::vector<std::string>& texts, std::vector<cc45cg::TrialResult>& res) {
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
}

// Inlines in mod (unit's module, or a copy) the calls of callees: the IR
// spliced in, the names the copied code uses made externs, the IR passes run
// again on the functions that took code. pairs gets (caller, callee); returns
// the number of calls inlined
static int inlineInto(ir::Module& mod, const Unit& unit, const std::vector<Unit*>& units,
                      const std::map<std::string, const ir::Function*>& callees,
                      const std::map<std::string, ir::Function>& body, const std::map<std::string, int>& owner,
                      std::set<std::pair<std::string, std::string>>& pairs) {
    int done = 0;
    std::set<std::string> changed;
    for (auto& f : mod.functions) {
        // (which callees: for the report)
        std::set<std::string> called;
        for (const auto& b : f.blocks)
            for (const auto& in : b.insts)
                if ((in.op == ir::Op::CALL || in.op == ir::Op::CALL_VOID) &&
                    in.src1.kind == ir::OperandKind::GLOBAL && callees.count(in.src1.name))
                    called.insert(in.src1.name);
        int n = ir::inlineCalls(f, callees);
        if (n == 0) continue;
        done += n;
        changed.insert(f.name);
        for (const auto& c : called) pairs.insert({f.name, c});
    }
    if (changed.empty()) return 0;
    // what the copied code names that this module does not define: its
    // externs, with what the callee's module knew of them (a __zp
    // variable, a known size, volatile)
    std::set<std::string> defined;
    for (const auto& f : mod.functions) defined.insert(f.name);
    for (const auto& g : mod.globals) defined.insert(g.name);
    for (const auto& s : mod.strings) defined.insert(s.label);
    std::set<std::string> ext(mod.externs.begin(), mod.externs.end());
    for (const auto& [caller, callee] : pairs) {
        if (!changed.count(caller) || !body.count(callee)) continue;
        const ir::Module& from = units[owner.at(callee)]->record.module;
        std::set<std::string> names(body.at(callee).asmRefs.begin(), body.at(callee).asmRefs.end());
        for (const auto& b : body.at(callee).blocks)
            for (const auto& in : b.insts) {
                for (const ir::Operand* o : {&in.dest, &in.src1, &in.src2})
                    if (o->kind == ir::OperandKind::GLOBAL) names.insert(ir::operandSymbol(o->name));
                for (const auto& a : in.args)
                    if (a.kind == ir::OperandKind::GLOBAL) names.insert(ir::operandSymbol(a.name));
            }
        for (const auto& n : names) {
            if (defined.count(n)) continue;
            // (a constant address, `store i8 %4, @$A0D2`, is no symbol: no
            // .extern for it, which would not assemble; found by #1095)
            if (n.empty() || !(std::isalpha((unsigned char)n[0]) || n[0] == '_' || n[0] == '.')) continue;
            if (ext.insert(n).second) mod.externs.push_back(n);
            if (auto z = from.zpExterns.find(n); z != from.zpExterns.end()) mod.zpExterns[n] = z->second;
            if (auto z = from.externSizes.find(n); z != from.externSizes.end()) mod.externSizes[n] = z->second;
            for (const auto& g : from.globals)
                if (g.name == n) {
                    if (g.addressSpace == 1) mod.zpExterns[n] = g.size;
                    else if (g.size > 0) mod.externSizes[n] = g.size;
                }
            if (from.volatileGlobals.count(n)) mod.volatileGlobals.insert(n);
        }
    }
    // the IR passes again on those functions, as the file had them: in a
    // module of their own (the others' code stays as cc45 made it)
    ir::Module part = mod;
    part.functions.remove_if([&](const ir::Function& f) { return !changed.count(f.name); });
    const auto& on = unit.record.opts.irPassesOn;
    ir::PassConfig cfg;
    cfg.fileOn = [&](const char* name) { return on.count(name) > 0; };
    cfg.unrollMaxBytes = unit.record.opts.irUnrollBytes;
    cfg.linkTime = true;
    ir::runPasses(part, cfg);
    auto src = part.functions.begin();
    for (auto& f : mod.functions)
        if (changed.count(f.name)) f = std::move(*src++);
    return done;
}

int inlineAcross(std::vector<Unit*>& units, ProgramFacts& facts, const std::vector<std::string>& farObjects) {
    // the objects ln45 --far-object makes far (by file name or a function it defines)
    auto isFar = [&](const Unit& u) {
        std::string f = u.name;
        size_t lp = f.rfind('(');
        if (lp != std::string::npos && f.back() == ')') f = f.substr(lp + 1, f.size() - lp - 2);
        else if (f.rfind('/') != std::string::npos) f = f.substr(f.rfind('/') + 1);
        for (const auto& want : farObjects) {
            if (f == want || f == want + ".o45") return true;
            for (const auto& fn : u.record.module.functions)
                if (!fn.isStatic && !fn.isWeak && fn.name == want) return true;
        }
        return false;
    };
    // each function another unit can call: its unit (several: none)
    std::map<std::string, int> owner;
    for (size_t u = 0; u < units.size(); u++)
        for (const auto& f : units[u]->record.module.functions) {
            if (f.isStatic || f.blocks.empty()) continue;
            auto it = owner.find(f.name);
            if (it == owner.end()) owner[f.name] = (int)u;
            else it->second = -1;
            if (f.isWeak || f.isMethod) owner[f.name] = -1;
        }
    // the callees as they are before any inlining (copies: the units change)
    std::map<std::string, ir::Function> body;
    for (const auto& [name, u] : owner) {
        if (u < 0 || isFar(*units[u])) continue;
        const ir::Module& m = units[u]->record.module;
        for (const auto& f : m.functions) {
            if (f.name != name) continue;
            if (!f.inlineCandidate || !ir::crossInlinable(m, f, 1 << 20)) break;
            body[name] = f;
            break;
        }
    }
    int total = 0;
    for (size_t u = 0; u < units.size(); u++) {
        int limit = units[u]->record.opts.linkInlineSize;
        if (limit <= 0) continue;
        std::map<std::string, const ir::Function*> callees;
        for (const auto& [name, f] : body)
            if (owner[name] != (int)u && units[owner[name]]->record.module.overlay == units[u]->record.module.overlay)
                callees[name] = &f;
        if (callees.empty()) continue;
        ir::Module& mod = units[u]->record.module;
        if (units[u]->record.opts.linkInlineNoGrow) {
            // -Os (#1086): each callee kept only when the object's code is no
            // larger with it, measured: generated and assembled both ways
            // (one callee at a time, on what the ones before it kept)
            auto sizeOf = [&](const ir::Module& m) -> long {
                Timed timed;
                work().sizeTrials++;
                ir::Module copy = m;
                std::vector<cc45cg::TrialResult> res;
                try {
                    std::string text = cc45cg::generate(copy, units[u]->record.opts, nullptr,
                                                        trialOf(*units[u], units[u]->name + " (lto)"), nullptr, nullptr);
                    if (!trialOf(*units[u], units[u]->name + " (lto)")({text}, res) || res.empty()) return -1;
                } catch (const std::exception&) {
                    return -1;
                }
                return (long)res[0].textSize;
            };
            long best = sizeOf(mod);
            std::map<std::string, const ir::Function*> kept;
            for (const auto& [name, f] : callees) {
                bool called = false;
                for (const auto& fn : mod.functions)
                    for (const auto& b : fn.blocks)
                        for (const auto& in : b.insts)
                            if ((in.op == ir::Op::CALL || in.op == ir::Op::CALL_VOID) &&
                                in.src1.kind == ir::OperandKind::GLOBAL && in.src1.name == name)
                                called = true;
                if (!called) continue;
                auto with = kept;
                with[name] = f;
                ir::Module m = mod;
                std::set<std::pair<std::string, std::string>> unused;
                inlineInto(m, *units[u], units, with, body, owner, unused);
                long s = sizeOf(m);
                if (best >= 0 && s >= 0 && s <= best) { kept = std::move(with); best = s; }
                else facts.inlineDeclined.emplace_back(units[u]->name, name, s >= 0 && best >= 0 ? (int)(s - best) : 0);
            }
            callees = std::move(kept);
            if (callees.empty()) continue;
        }
        total += inlineInto(mod, *units[u], units, callees, body, owner, facts.inlinedCalls);
    }
    facts.inlinedCount += total;
    return total;
}

bool candidates(const Unit& unit, std::vector<ZpCandidate>& out, std::ostream& diag) {
    try {
        out = cc45cg::zpCandidates(unit.record.module, unit.record.opts, unit.record.rotated);
    } catch (const std::exception& e) {
        diag << "ln45: " << unit.name << ": link-time code generation: " << e.what() << std::endl;
        return false;
    }
    return true;
}

bool generate(const Unit& unit, const ProgramFacts* facts, std::vector<uint8_t>& out, std::ostream& diag) {
    Timed timed;
    work().generations++;
    const std::string asmName = unit.name + " (lto)";
    cc45cg::SizeTrial trial = trialOf(unit, asmName);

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
