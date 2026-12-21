// ln45's link-time code generation (#1051, #1052): see LtoRegen.hpp
#include "LtoRegen.hpp"
#include "AsmDiag.hpp"
#include "BuildId.hpp"
#include "O45Reader.hpp"
#include "O45Types.hpp"
#include "IRInline.hpp"
#include "IROptimizer.hpp"
#include "cc45cg.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <functional>
#include <map>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>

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
// #1110: the jobs of a link's code generation, in worker processes (fork: the
// back end and the assembler are used as cc45 uses them, one at a time in a
// process, and each job's result is the bytes it returns, so the output is
// the same as one after another). CC45_LTO_JOBS=N sets how many at once
// (1: in this process), else one per core
int jobs() {
    if (const char* e = getenv("CC45_LTO_JOBS")) {
        int n = atoi(e);
        if (n >= 1) return n;
    }
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n >= 1 ? (int)std::min(n, 64L) : 1;
}

bool writeAll(int fd, const void* data, size_t len) {
    const char* p = static_cast<const char*>(data);
    while (len) {
        ssize_t w = write(fd, p, len);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return false;
        p += w;
        len -= (size_t)w;
    }
    return true;
}

// run(i) for i in [0, n), its result a string: in up to jobs() workers, the
// larger jobs (weight) first, each to the least loaded worker. false: a worker
// failed (why, in diag)
bool parallel(size_t n, const std::vector<size_t>& weight, const std::function<std::string(size_t)>& run,
              std::vector<std::string>& out, std::ostream& diag) {
    out.assign(n, std::string());
    size_t workers = std::min((size_t)jobs(), n);
    if (workers <= 1) {
        for (size_t i = 0; i < n; i++) out[i] = run(i);
        return true;
    }
    std::vector<size_t> order(n);
    for (size_t i = 0; i < n; i++) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return weight[a] > weight[b]; });
    std::vector<std::vector<size_t>> share(workers);
    std::vector<size_t> load(workers, 0);
    for (size_t i : order) {
        size_t w = (size_t)(std::min_element(load.begin(), load.end()) - load.begin());
        share[w].push_back(i);
        load[w] += weight[i] + 1;
    }
    std::cout.flush();
    std::cerr.flush();
    std::vector<pid_t> pids;
    std::vector<int> fds;
    for (size_t w = 0; w < workers; w++) {
        int pfd[2];
        if (pipe(pfd) != 0) break;
        pid_t pid = fork();
        if (pid < 0) { close(pfd[0]); close(pfd[1]); break; }
        if (pid == 0) {
            close(pfd[0]);
            for (size_t i : share[w]) {
                std::string r = run(i);
                uint64_t head[2] = {i, r.size()};
                if (!writeAll(pfd[1], head, sizeof head) || !writeAll(pfd[1], r.data(), r.size())) _exit(2);
            }
            _exit(0);
        }
        close(pfd[1]);
        pids.push_back(pid);
        fds.push_back(pfd[0]);
    }
    // (a worker that could not be started: its jobs here)
    std::vector<bool> got(n, false);
    for (size_t w = pids.size(); w < workers; w++)
        for (size_t i : share[w]) { out[i] = run(i); got[i] = true; }
    bool ok = true;
    for (size_t w = 0; w < pids.size(); w++) {
        FILE* f = fdopen(fds[w], "rb");
        uint64_t head[2];
        while (f && fread(head, sizeof head, 1, f) == 1) {
            if (head[0] >= n) { ok = false; break; }
            std::string r(head[1], '\0');
            if (head[1] && fread(&r[0], head[1], 1, f) != 1) { ok = false; break; }
            out[head[0]] = std::move(r);
            got[head[0]] = true;
        }
        if (f) fclose(f); else close(fds[w]);
        int status = 0;
        while (waitpid(pids[w], &status, 0) < 0 && errno == EINTR) {}
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            diag << "ln45: link-time code generation: a worker process ended ("
                 << (WIFSIGNALED(status) ? "signal " + std::to_string(WTERMSIG(status))
                                         : "status " + std::to_string(WEXITSTATUS(status)))
                 << ")" << std::endl;
            ok = false;
        }
    }
    for (size_t i = 0; ok && i < n; i++)
        if (!got[i]) {
            diag << "ln45: link-time code generation: a worker process gave no result" << std::endl;
            ok = false;
        }
    return ok;
}

// (a unit's IR instructions: how long its code takes to make, roughly)
size_t weightOf(const Unit& u) {
    size_t n = 0;
    for (const auto& f : u.record.module.functions)
        for (const auto& b : f.blocks) n += b.insts.size();
    return n;
}
}  // namespace

Outcome load(const std::string& name, const std::vector<uint8_t>& data, Unit& unit, std::ostream& diag) {
    O45File obj;
    std::string err;
    if (!O45Reader::read(data, obj, err)) return Outcome::NO_RECORD;   // (ln45 reports it as it reads it)
    std::vector<std::vector<uint8_t>> payloads;
    for (const auto& o : obj.options)
        if (o.type == OPT_IR) payloads.push_back(o.data);
    if (payloads.empty()) return Outcome::NO_RECORD;

    return loadRecord(name, o45DecodeIr(payloads), unit, diag);
}

Outcome loadRecord(const std::string& name, const std::vector<uint8_t>& stream, Unit& unit, std::ostream& diag,
                   bool anyBuild) {
    std::string err;
    unit = Unit();
    unit.name = name;
    if (stream.empty() || !irser::read(stream, unit.record, err)) {
        diag << "ln45: " << name << ": the IR record cannot be read" << (err.empty() ? "" : ": " + err)
             << std::endl;
        return Outcome::FAILED;
    }
    if (!anyBuild && unit.record.buildId != toolchainBuildId()) return Outcome::OTHER_BUILD;

    std::istringstream as(unit.record.assemblerArgs);
    for (std::string a; as >> a;) {
        if (ca45obj::applyOption(a, unit.settings, err) == ca45obj::Option::APPLIED) continue;
        diag << "ln45: " << name << ": the IR record's assembler option '" << a << "' is not one of ca45's" << std::endl;
        return Outcome::FAILED;
    }
    ca45obj::addDefaults(unit.settings);
    // (__budget: checked by the link, on the code as linked, #773)
    unit.settings.budgetsToLink = true;
    unit.settings.reportBudget = false;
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
    // each unit's callees from other objects
    std::vector<std::map<std::string, const ir::Function*>> calleesOf(units.size());
    std::vector<size_t> trial;   // the -Os units with callees: measured first
    for (size_t u = 0; u < units.size(); u++) {
        int limit = units[u]->record.opts.linkInlineSize;
        if (limit <= 0) continue;
        for (const auto& [name, f] : body)
            if (owner[name] != (int)u && units[owner[name]]->record.module.overlay == units[u]->record.module.overlay)
                calleesOf[u][name] = &f;
        if (!calleesOf[u].empty() && units[u]->record.opts.linkInlineNoGrow) trial.push_back(u);
    }
    // -Os (#1086): each callee kept only when the object's code is no larger
    // with it, measured: generated and assembled both ways (one callee at a
    // time, on what the ones before it kept). The units' trials are
    // independent (each on its own module, the other objects as they were
    // before any inlining), so they run in the worker processes at once
    // (#1110); a result: the callees kept, then the ones declined with the
    // bytes more, a line each
    std::vector<std::string> trialRes;
    {
        std::vector<size_t> weight;
        for (size_t u : trial) weight.push_back(weightOf(*units[u]) * calleesOf[u].size());
        int trialsBefore = work().sizeTrials;
        double secondsBefore = work().seconds;
        auto start = std::chrono::steady_clock::now();
        std::ostringstream err;
        auto measure = [&](size_t t) {
            size_t u = trial[t];
            int countBefore = work().sizeTrials;
            const ir::Module& mod = units[u]->record.module;
            auto sizeOf = [&](const ir::Module& m) -> long {
                work().sizeTrials++;
                ir::Module copy = m;
                std::vector<cc45cg::TrialResult> res;
                try {
                    CodegenOptions lo = units[u]->record.opts;
                    lo.linkTime = true;
                    std::string text = cc45cg::generate(copy, lo, nullptr,
                                                        trialOf(*units[u], units[u]->name + " (lto)"), nullptr, nullptr);
                    if (!trialOf(*units[u], units[u]->name + " (lto)")({text}, res) || res.empty()) return -1;
                } catch (const std::exception&) {
                    return -1;
                }
                return (long)res[0].textSize;
            };
            std::ostringstream out;
            long best = sizeOf(mod);
            std::map<std::string, const ir::Function*> kept;
            std::ostringstream declined;
            for (const auto& [name, f] : calleesOf[u]) {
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
                else declined << "- " << name << " " << (s >= 0 && best >= 0 ? (int)(s - best) : 0) << "\n";
            }
            for (const auto& [name, f] : kept) out << "+ " << name << "\n";
            out << declined.str() << "# " << (work().sizeTrials - countBefore) << "\n";
            return out.str();
        };
        if (!parallel(trial.size(), weight, measure, trialRes, err)) {
            // (a worker failed: measured here instead)
            for (size_t t = 0; t < trial.size(); t++) trialRes[t] = measure(t);
        }
        // (the trials: counted from the results, the time as waited for)
        work().sizeTrials = trialsBefore;
        for (const auto& r : trialRes) {
            size_t at = r.rfind("# ");
            if (at != std::string::npos) work().sizeTrials += atoi(r.c_str() + at + 2);
        }
        work().seconds = secondsBefore + std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    }
    int total = 0;
    size_t next = 0;
    for (size_t u = 0; u < units.size(); u++) {
        auto& callees = calleesOf[u];
        if (callees.empty()) continue;
        ir::Module& mod = units[u]->record.module;
        if (next < trial.size() && trial[next] == u) {
            std::map<std::string, const ir::Function*> kept;
            std::istringstream in(trialRes[next++]);
            for (std::string tag, name; in >> tag && tag != "#";) {
                in >> name;
                if (tag == "+") kept[name] = callees.at(name);
                else {
                    int more = 0;
                    in >> more;
                    facts.inlineDeclined.emplace_back(units[u]->name, name, more);
                }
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
        CodegenOptions lo = unit.record.opts;
        lo.linkTime = true;   // (#776)
        text = cc45cg::generate(module, lo, facts, trial, nullptr, nullptr);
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

bool generateAll(const std::vector<const Unit*>& units, const ProgramFacts* facts,
                 std::vector<std::vector<uint8_t>>& made, std::ostream& diag) {
    made.assign(units.size(), {});
    if (std::min((size_t)jobs(), units.size()) <= 1) {
        for (size_t u = 0; u < units.size(); u++)
            if (!generate(*units[u], facts, made[u], diag)) return false;
        return true;
    }
    // (each result: a byte, 1 for the object, 0 for the messages of a failure)
    Timed timed;
    std::vector<size_t> weight;
    for (const auto* u : units) weight.push_back(weightOf(*u));
    std::vector<std::string> res;
    bool ok = parallel(units.size(), weight, [&](size_t u) {
        std::vector<uint8_t> bytes;
        std::ostringstream msgs;
        double before = work().seconds;
        bool good = generate(*units[u], facts, bytes, msgs);
        work().seconds = before;   // (the parent counts the time it waited)
        return good ? "\1" + std::string(bytes.begin(), bytes.end()) : "\0" + msgs.str();
    }, res, diag);
    work().generations += (int)units.size();
    if (!ok) return false;
    // (the messages of every unit that failed, in the units' order)
    bool good = true;
    for (size_t u = 0; u < units.size(); u++) {
        if (!res[u].empty() && res[u][0] == '\1') {
            made[u].assign(res[u].begin() + 1, res[u].end());
            continue;
        }
        diag << (res[u].empty() ? std::string() : res[u].substr(1));
        good = false;
    }
    return good;
}

}  // namespace lto
