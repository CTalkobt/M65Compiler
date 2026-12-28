#include "cc45cg.hpp"
#include "IRCodeGen.hpp"
#include "IROptimizer.hpp"
#include "SacSlotShare.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <sstream>

std::string cc45cg::generate(ir::Module& module, const CodegenOptions& optsIn, const ProgramFacts* facts,
                             const SizeTrial& sizeTrial, std::ostream* trace, Result* result,
                             const std::set<std::string>* rotations) {
    // the program's base-page blocks (B3, #1052): the -fzp-plan path, with
    // the link's choice (an object compiled with -fzp-plan takes it instead;
    // zpPlanHash 0: no plan records, the blocks are the link's own)
    CodegenOptions factOpts;
    if (facts) {
        factOpts = optsIn;
        factOpts.zpPlan = facts->zpBlocks;
        factOpts.zpPlanHash = 0;
    }
    const CodegenOptions& opts = facts ? factOpts : optsIn;
    // B6 (#1055): a direct call is made in its callee's convention (ln45
    // knows every function's, from its object): no thunk between them. The
    // call's arguments are the same IR in both conventions (a struct by value
    // the address of a copy); only callConv chooses slots or pushes. A
    // __regparm call keeps its own form
    if (facts && !facts->frameFns.empty())
        for (auto& fn : module.functions)
            if (facts->frameFns.count(fn.name)) fn.isRecurse = true;
    if (facts && !facts->zpConv.empty())
        for (auto& fn : module.functions)
            for (auto& blk : fn.blocks)
                for (auto& inst : blk.insts) {
                    if ((inst.op != ir::Op::CALL && inst.op != ir::Op::CALL_VOID) || inst.isRegparm ||
                        inst.src1.kind != ir::OperandKind::GLOBAL)
                        continue;
                    auto c = facts->zpConv.find(inst.src1.name);
                    if (c != facts->zpConv.end()) inst.callConv = c->second ? ir::CallConv::ZP : ir::CallConv::STACK;
                }
    std::vector<ZpCandidate> lastCands;   // (the base-page candidates of gen's last code, #1052)
    std::vector<std::string> warnings;    // (every generation's, once each)
    std::set<std::string> warned;
    auto gen = [&](const ir::Module& mod) {
        // #607: a function whose code changes a register or flag the
        // estimate of it did not have (what its .reg_clobbers / .flag_clobbers
        // declare, and what cc45 keeps in registers across a call of it) is
        // generated again with what was measured, until nothing is missing
        std::string out;
        lastCands.clear();
        std::map<std::string, std::pair<uint8_t, uint8_t>> clobberOverrides;
        for (int round = 0; round < 4; round++) {
            std::ostringstream ss;
            IRCodeGen codegen(ss);
            if (round == 3)   // (it did not settle: everything, for the functions in question)
                for (auto& o : clobberOverrides) o.second = {0x0F, 0x0F};
            codegen.setClobberOverrides(clobberOverrides);
            codegen.setLintMode(opts.lint);
            codegen.setAllocReport(opts.allocReport && !opts.lint);
            try {
                codegen.generate(mod, opts);
            } catch (const Error&) {
                throw;
            } catch (const std::exception& e) {
                throw Error(e.what(), codegen.lastLocFile(), std::max(codegen.lastLocLine(), 0));
            }
            out = ss.str();
            lastCands = codegen.zpCandidates();
            for (const auto& w : codegen.warnings())
                if (warned.insert(w).second) warnings.push_back(w);
            if (opts.lint && result) { result->frames = codegen.frameSizes(); result->selfRec = codegen.selfRecSac(); }
            auto fixes = codegen.clobberFixes();
            if (fixes.empty()) break;
            if (opts.clobberTrace)
                for (const auto& f : fixes)
                    std::cerr << "clobbers of " << f.first << ": the code changes more than estimated (regs "
                              << (int)f.second.first << ", flags " << (int)f.second.second << ")\n";
            for (const auto& f : fixes) {
                auto& o = clobberOverrides[f.first];
                o.first |= f.second.first;
                o.second |= f.second.second;
            }
        }
        // SAC locals never live at the same time share their storage (#324)
        if (opts.staticAlloc && opts.sacSlotSharing) out = shareSacSlots(out);
        // many float copies as calls of __f32cpy (#485)
        if (opts.relocMode && opts.floatCopyCall) out = IRCodeGen::callF32Copies(out, opts.floatCopyCallAlways, opts);
        return out;
    };

    // Parameter copy lists (#359): a pragma, then -fzp-args / -fno-zp-args,
    // then the level (off from -O3 / -Ospeed: the copies inline, faster)
    for (auto& fn : module.functions) {
        auto it = fn.optOverrides.find("ZpArgs");
        fn.argLists = it != fn.optOverrides.end() ? it->second : opts.zpArgs;
        auto iv = fn.optOverrides.find("InlineVars");   // (#776: likewise)
        fn.inlineVars = iv != fn.optOverrides.end() ? iv->second : opts.inlineVars;
    }

    // Loop rotation (#138): forced for the functions -frotate-loops / a
    // pragma names; otherwise (on from -O1, not -Os) kept for a function only
    // when its code is no larger, both ways assembled by ca45 (and the file's
    // code no larger as a whole)
    std::set<std::string> forced, trial;
    // (-Os: the loops of a function's __budget(cycles = n) blocks tried as
    // -O2's, only those, #1166)
    std::map<std::string, std::set<std::string>> onlyLoops;
    auto loopOn = [&](const ir::Function& f, const std::string& head) {
        auto it = onlyLoops.find(f.name);
        if (it != onlyLoops.end()) return it->second.count(head) > 0;
        // (a loop whose latch's carry branch is its way round, unrotated:
        // faster on the whole, #1272 -- not under a cycle budget, which
        // counts the longest path: the carry's, a bra more a pass unrotated)
        bool budget = f.budgetCycles > 0;
        for (const auto& b : f.blocks)
            for (const auto& i : b.insts)
                if (i.op == ir::Op::MARK && i.asmText.compare(0, 8, ".budget ") == 0) budget = true;
        return budget || !ir::loopLatchStepsByCarry(f, head);
    };
    for (const auto& fn : module.functions) {
        if (fn.noOptimize) continue;    // (#pragma cc45 optimize(off))
        // (a pragma, then -f / -fno-, decide outright; otherwise the level)
        auto it = fn.optOverrides.find("LoopRotation");
        if (it != fn.optOverrides.end()) {
            if (it->second) forced.insert(fn.name);
        } else if (opts.loopRotation == CodegenOptions::ROTATE_ALWAYS) {
            forced.insert(fn.name);
        } else if (opts.loopRotation == CodegenOptions::ROTATE_IF_SMALLER) {
            trial.insert(fn.name);
        } else if (opts.loopRotation == CodegenOptions::ROTATE_OFF_OS) {
            // (-Os: __budget(cycles = n) code as -O2's, the function's or a block's, #1166)
            auto heads = ir::speedBudgetBlocks(fn);
            if (!heads.empty()) { trial.insert(fn.name); onlyLoops[fn.name] = std::move(heads); }
        }
    }
    ir::optTrace = trace;
    if (!forced.empty())
        ir::optimizeLoopRotation(module, [&](const ir::Function& f) { return forced.count(f.name) > 0; });
    ir::optTrace = nullptr;
    std::string base = gen(module);
    std::string output = base;
    std::vector<ZpCandidate> outCands = lastCands;
    std::set<std::string> outRotated;
    if (rotations && !trial.empty() && !opts.lint) {
        // (decided before: those rotated, as the trials kept them)
        ir::Module rot = module;
        auto done = ir::optimizeLoopRotation(rot, [&](const ir::Function& f) {
            return trial.count(f.name) > 0 && rotations->count(f.name) > 0;
        }, loopOn);
        if (!done.empty()) {
            output = gen(rot);
            outCands = lastCands;
            outRotated.insert(done.begin(), done.end());
        }
    } else if (!trial.empty() && sizeTrial && !opts.lint) {
        ir::Module rot = module;
        auto rotated = ir::optimizeLoopRotation(rot, [&](const ir::Function& f) { return trial.count(f.name) > 0; }, loopOn);
        // each function's code bytes: from its start (its name, or its SAC
        // entry) to the next function's, the last to the end of the code
        auto sizesOf = [&](const cc45cg::TrialResult& r) {
            std::map<std::string, uint32_t> start, size;
            std::set<uint32_t> starts;
            for (const auto& fn : module.functions) {
                uint32_t at = UINT32_MAX;
                for (const std::string& n : {fn.name, fn.name + "__sac"}) {
                    auto it = r.starts.find(n);
                    if (it != r.starts.end()) at = std::min(at, it->second);
                }
                if (at != UINT32_MAX) { start[fn.name] = at; starts.insert(at); }
            }
            for (const auto& [n, at] : start) {
                auto next = starts.upper_bound(at);
                size[n] = (next == starts.end() ? r.textSize : *next) - at;
            }
            return size;
        };
        std::vector<cc45cg::TrialResult> res;
        std::string text1 = rotated.empty() ? std::string() : gen(rot);
        std::vector<ZpCandidate> cands1 = lastCands, candCands;
        if (!rotated.empty() && sizeTrial({base, text1}, res) && res.size() == 2) {
            auto s0 = sizesOf(res[0]), s1 = sizesOf(res[1]);
            std::set<std::string> keep;
            for (const auto& f : rotated) {
                bool k = s0.count(f) && s1.count(f) && s1[f] <= s0[f];
                if (k) keep.insert(f);
                if (trace)
                    *trace << "[rotate] " << f << ": " << (k ? "kept" : "undone") << " ("
                              << s0[f] << " -> " << s1[f] << " bytes)" << std::endl;
            }
            std::string cand;
            uint32_t candSize = 0;
            if (keep.size() == rotated.size()) {
                cand = text1;
                candCands = cands1;
                candSize = res[1].textSize;
            } else if (!keep.empty()) {
                ir::Module mix = module;
                for (auto& fn : mix.functions)
                    if (keep.count(fn.name))
                        for (const auto& rf : rot.functions)
                            if (rf.name == fn.name) { fn = rf; break; }
                cand = gen(mix);
                candCands = lastCands;
                std::vector<cc45cg::TrialResult> rc;
                if (sizeTrial({cand}, rc) && rc.size() == 1) candSize = rc[0].textSize;
                else cand.clear();
            }
            // (and the file's code no larger as a whole)
            if (!cand.empty() && candSize <= res[0].textSize) {
                output = cand;
                outCands = candCands;
                outRotated = keep;
            }
            else if (!cand.empty() && trace)
                *trace << "[rotate] the file: undone (" << res[0].textSize << " -> " << candSize << " bytes)" << std::endl;
        }
    }

    if (result) {
        result->zpCandidates = std::move(outCands);
        result->rotated = std::move(outRotated);
        result->warnings = std::move(warnings);
    }
    return output;
}

std::vector<ZpCandidate> cc45cg::zpCandidates(ir::Module module, const CodegenOptions& opts,
                                              const std::set<std::string>& rotated) {
    // (the code as cc45 made it, without the program's facts: the
    // candidates of its records; its loop rotations, without the trials)
    Result r;
    CodegenOptions o = opts;
    o.lint = false;
    generate(module, o, nullptr, SizeTrial(), nullptr, &r, &rotated);
    std::stable_sort(r.zpCandidates.begin(), r.zpCandidates.end(),
                     [](const ZpCandidate& a, const ZpCandidate& b) { return a.sym < b.sym; });
    return r.zpCandidates;
}
