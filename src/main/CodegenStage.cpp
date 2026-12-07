#include "SacSlotShare.hpp"
#include "Logger.hpp"
#include <cstdlib>
#include "IR.hpp"
#include "CodegenStage.hpp"
#include "AST.hpp"
#include "IRBuilder.hpp"
#include "IRCodeGen.hpp"
#include "FunctionAnalyzer.hpp"
#include "IROptimizer.hpp"
#include "OptimizationCatalog.hpp"
#include "CLint.hpp"
#include <iostream>
#include <sstream>
#include <fstream>
#include <memory>
#include <algorithm>

Stage::Result CodegenStage::execute() {
    if (verboseLevel_ >= 1) {
        Logger::stream(LogLevel::INFO) << "Generating IR (level " << optimizationLevel_ << ")..." << std::endl;
    }

    try {
        // Phase 1: Configure IRBuilder with compilation settings
        configureIRBuilder();

        // Phase 2: Generate IR from AST
        generateIR();

        // Phase 4: IR-level optimizations (8 passes)
        optimizeIR();

        // Phase 5: Apply inlining decisions
        if (inlineFunctions_ || optimizationLevel_ >= 2) {
            applyInlining();
        }

        // Phase 6: Dead code elimination
        eliminateDeadCode();

        // Phase 7: Generate final assembly IR
        generateAssembly();
        if (lint_ && irModule_) clint::runFrames(*lint_, *irModule_, frames_, selfRec_);

        if (verboseLevel_ >= 1) {
            Logger::stream(LogLevel::INFO) << "IR generation complete." << std::endl;
        }

        return {true};

    } catch (const std::exception& e) {
        return {false, e.what(), 127};  // Exit code 127-168: code generation error
    }
}

void CodegenStage::configureIRBuilder() {
    if (verboseLevel_ >= 2) {
        Logger::stream(LogLevel::DEBUG) << "Configuring IRBuilder..." << std::endl;
    }

    // IRBuilder configuration will be done within generate phase
    // This phase prepares any builder-level settings
}

void CodegenStage::generateIR() {
    if (verboseLevel_ >= 2) {
        Logger::stream(LogLevel::DEBUG) << "Generating IR from AST..." << std::endl;
    }

    if (!ast_) return;

    // Create IRBuilder and generate IR from the AST
    IRBuilder builder;

    // Configure builder for this compilation
    builder.zpCallMode = zpCallMode_;
    builder.staticAllocMode = staticAlloc_;
    // -finline-functions forces inlining; -f[no-]inline-small-functions or the
    // -O level (2 and up) decide otherwise
    builder.inlineFunctions = optOverrides_.count("InlineSmallFunctions")
        ? optOverrides_.at("InlineSmallFunctions")
        : (inlineFunctions_ || optOn("InlineSmallFunctions"));
    builder.devirtualize = optOn("Devirtualization");
    builder.foldStringBuiltins = optOn("Builtin");
    // (a byte compared inline is 8-12 bytes of code, more for an array in a
    // stack frame: at -O2 / -Os only s[0] == 0, no larger than the call;
    // -O3 and up, for speed, up to 8 bytes, and strcpy of a literal as memcpy)
    builder.stringCompareInlineBytes = optimizationLevel_ >= 3 ? 8 : 1;
    builder.strcpyLiteralAsMemcpy = optimizationLevel_ >= 3;
    builder.loopIdioms = optOn("LoopIdioms");
    builder.futureWarnings = futureWarnings_;
    builder.maxInlineIRSize = maxInlineIRSize_;
    builder.maxUnrollBytes = maxUnrollBytes_;
    builder.allowImplicitFunctionDecl = allowImplicitFuncDecl_;

    // Phase 102: Pass typedef mappings from parser
    builder.setTypedefMappings(typedefMappings_);
    if (!sourceFile_.empty()) builder.setSourceInfo(sourceFile_);

    if (lint_)
        builder.lintReport = [this](const std::string& id, const std::string& file, int line, int col,
                                    const std::string& msg) { lint_->report(id, file, line, col, msg); };

    // Generate IR from AST
    builder.generate(*ast_);

    // Print warnings
    const auto& warnings = builder.getWarnings();
    for (size_t i = 0; i < warnings.size(); i++) {
        if (!builder.warningAlreadyPrinted(i)) std::cerr << warnings[i] << std::endl;
    }

    if (builder.hasErrors()) {
        for (const auto& err : builder.getErrors()) {
            std::cerr << err << std::endl;
        }
        errorsPrinted_ = true;
        throw std::runtime_error(builder.getErrors().front());
    }

    // Get the generated module
    irModule_ = std::make_unique<ir::Module>(builder.getModule());
    // A #pragma cc45 no_stack16 / stack_top in the source wins over the flag
    if (irModule_->stackTop < 0) irModule_->stackTop = stackTop_;
    if (irModule_->bssFill < 0) irModule_->bssFill = bssFill_;
    if (fastFloat_) irModule_->fastFloat = true;
    if (irModule_->stackSize < 0) irModule_->stackSize = stackSize_;
    if (irModule_->overlay.empty()) irModule_->overlay = overlay_;
    for (const auto& s : unpackSites_) irModule_->unpackSites.push_back({s.format, s.file, s.line, s.column, s.what});
    // cl45: the rules on the IR as written (before any pass)
    if (lint_) {
        lint_->staticAlloc = staticAlloc_;
        clint::runIR(*lint_, *irModule_, *ast_);
    }

    if (verboseLevel_ >= 2) {
        Logger::stream(LogLevel::DEBUG) << "IR generated successfully" << std::endl;
    }
}

bool CodegenStage::optOn(const std::string& name) const {
    auto it = optOverrides_.find(name);
    if (it != optOverrides_.end()) return it->second;
    return OptimizationCatalog::isEnabledAtLevel(name, optimizationLevel_);
}

// The IR passes of IROptimizer.cpp, in order. Each runs on a function when its
// #pragma cc45 optimize(...) override says so, else when -f/-fno-/the -O level
// enables it (all are on from -O1).
void CodegenStage::optimizeIR() {
    if (verboseLevel_ >= 2) {
        Logger::stream(LogLevel::DEBUG) << "Optimizing IR..." << std::endl;
    }
    if (!irModule_) return;

    struct Pass { const char* name; void (*run)(ir::Module&); };
    static const Pass passes[] = {
        {"LoopUnrolling",     ir::optimizeLoopUnroll},   // first: its constants feed the others
        // before TypeNarrowing, which then computes on the narrowed bytes
        // a static function's parameters every call passes the same constant for (#823)
        {"ConstArgs",         ir::optimizeConstArgs},
        {"ParamNarrowing",    ir::optimizeParamNarrowing},
        {"StrengthReduction", ir::optimizeStrengthReduction},
        {"AlgebraicSimplify", ir::optimizeAlgebraic},
        {"TypeNarrowing",     ir::optimizeTypeNarrowing},
        {"BranchFolding",     ir::optimizeBranchFold},
        // a variable assigned one constant before any read: the constant (#823)
        {"AlgebraicSimplify", ir::optimizeConstVariables},
        {"CommonSubexprElim", ir::optimizeCSE},
        // (after CSE: x / 3 and x % 3 of one x, one divide)
        {"StrengthReduction", ir::optimizeShareDivMod},
        {"LICM",              ir::optimizeLICM},
        // after LICM: g[r] hoisted out of an inner loop is reduced in the outer one
        {"LoopStrengthReduction", ir::optimizeLoopStrengthReduction},
        {"CopyPropagation",   ir::optimizeCopyChains},
        // again: copies merged (a ?: result's definitions are one vreg now),
        // and the copies its narrowing leaves
        {"TypeNarrowing",     ir::optimizeTypeNarrowing},
        {"CopyPropagation",   ir::optimizeCopyChains},
        {"AddrElemFusion",    ir::optimizeAddrElemFusion},
        // again: constants the passes above made visible (a char divided by
        // a constant: the promoted divisor became a constant only now)
        {"StrengthReduction", ir::optimizeStrengthReduction},
        // and again: a char's x & x is (zext x) & (zext x), the same operand
        // only after TypeNarrowing / CSE
        {"AlgebraicSimplify", ir::optimizeAlgebraic},
    };

    ir::optTrace = traceIROpt_ ? &std::cerr : nullptr;
    ir::unrollMaxBytes = irModule_->maxUnrollBytes >= 0 ? irModule_->maxUnrollBytes : maxUnrollBytes_;
    ir::passEnabled = [this](const ir::Function& fn, const char* name) {
        auto it = fn.optOverrides.find(name);
        if (it != fn.optOverrides.end()) return it->second;
        return optOn(name);
    };
    // first: which functions are const / pure (the passes use it)
    if (optOn("PurityInference") || std::any_of(irModule_->functions.begin(), irModule_->functions.end(),
            [](const ir::Function& f) { auto it = f.optOverrides.find("PurityInference");
                                        return it != f.optOverrides.end() && it->second; }))
        ir::inferPurity(*irModule_);
    bool ranAny = false;
    for (const auto& p : passes) {
        bool any = optOn(p.name);
        for (const auto& fn : irModule_->functions) {
            auto it = fn.optOverrides.find(p.name);
            if (it != fn.optOverrides.end() && it->second) any = true;
        }
        if (!any) continue;
        if (verboseLevel_ >= 2) Logger::stream(LogLevel::DEBUG) << p.name << std::endl;
        p.run(*irModule_);
        ranAny = true;
    }
    // What the passes left unused (part of dead-code elimination, always on)
    if (ranAny) ir::removeDeadTemps(*irModule_);
    // a leaf function's pointer parameters in ZP registers (allocation, always on)
    ir::leafPointerParamsToZp(*irModule_);
    // after it, so *p++ on such a parameter uses its ZP register
    if (optOn("PostIncrementSink") || std::any_of(irModule_->functions.begin(), irModule_->functions.end(),
            [](const ir::Function& f) { auto it = f.optOverrides.find("PostIncrementSink");
                                        return it != f.optOverrides.end() && it->second; }))
        ir::optimizePostIncrementSink(*irModule_);
    // what the sinking left unused (the old value of x++ as a statement)
    if (ranAny) ir::removeDeadTemps(*irModule_);
    // a[x + c] as element x of a shifted base (after the passes: CSE does not
    // see the offset), then the add it leaves unused
    if (ranAny && !getenv("CC45_NO_ELEM_OFFSET")) {
        ir::foldElemIndexOffset(*irModule_);
        ir::removeDeadTemps(*irModule_);
    }
    // g.y and a[3] at their addresses (after the passes: they see the add)
    if (ranAny) {
        ir::foldGlobalOffsetAccess(*irModule_);
        // (at the addresses it leaves: stores into other bytes keep a value, #841)
        ir::forwardGlobalStores(*irModule_);
        ir::foldFarOffset(*irModule_);
        ir::foldNegOffset(*irModule_);
        ir::removeDeadTemps(*irModule_);
        ir::orderCommutativeOperands(*irModule_);
    }
    // last: the blocks __unlikely / __likely say are cold at the end (loop
    // rotation follows in generateAssembly)
    ir::optimizeBlockReorder(*irModule_);
    ir::passEnabled = nullptr;
    ir::optTrace = nullptr;
}

void CodegenStage::applyInlining() {
    if (verboseLevel_ >= 2) {
        Logger::stream(LogLevel::DEBUG) << "Applying inlining decisions..." << std::endl;
    }

    if (!irModule_ || !analyzer_) return;

    // Apply inlining decisions based on function characteristics
    const auto& characteristics = analyzer_->getAllCharacteristics();

    // Count inlining candidates
    int inlineCount = 0;
    for (const auto& [funcName, chars] : characteristics) {
        // Leaf functions < 10 bytes are primary inlining candidates
        if (chars.isLeaf && chars.estimatedCodeSize < 10) {
            inlineCount++;
        }
        // Small functions < 20 bytes with low complexity are secondary candidates
        else if (chars.estimatedCodeSize < 20 &&
                 chars.loopCount == 0 && chars.branchCount <= 1) {
            inlineCount++;
        }
    }

    if (verboseLevel_ >= 2 && inlineCount > 0) {
        Logger::stream(LogLevel::DEBUG) << "Found " << inlineCount << " inlining candidates." << std::endl;
    }
}

void CodegenStage::eliminateDeadCode() {
    if (verboseLevel_ >= 2) {
        Logger::stream(LogLevel::DEBUG) << "Eliminating dead code..." << std::endl;
    }

    if (!irModule_) return;

    // Final DCE pass to remove unused functions and variables
    // This is separate from IR optimization DCE because it operates at a
    // different granularity (module-level functions vs IR instructions)

    if (verboseLevel_ >= 3) {
        Logger::stream(LogLevel::DEEP) << "Dead code elimination complete." << std::endl;
    }
}

// The code generator's options from cc45's environment (#1026: the code
// generator reads none itself): the switches cc45's options set (-fmul-call,
// -fno-zp-locals, -fzp-locals-max, -fzp-plan) and the CC45_NO_* ones of
// cc45.md. ln45's plan (CC45_ZP_PLAN): "fn <function> <storage symbol>..."
// lines, every function ln45 planned (perhaps with none); a file that cannot
// be read is a warning (the local rule then)
static CodegenOptions codegenOptionsFromEnvironment() {
    CodegenOptions o;
    if (const char* m = getenv("CC45_MUL_CALL")) o.mulCall = m[0] != '0' ? 1 : 0;
    o.zpLocals = !getenv("CC45_NO_ZP_LOCALS");
    if (const char* m = getenv("CC45_ZP_LOCALS_MAX")) o.zpLocalsMax = std::max(0, atoi(m));
    o.opmark = getenv("CC45_OPMARK") != nullptr;
    static const std::pair<const char*, CodegenOptions::Step> steps[] = {
        {"CC45_NO_LOCAL_DIRECT", CodegenOptions::LOCAL_DIRECT}, {"CC45_NO_F32EQ", CodegenOptions::F32EQ},
        {"CC45_NO_F32CPZ", CodegenOptions::F32CPZ}, {"CC45_NO_F32LD", CodegenOptions::F32LD},
        {"CC45_NO_MUL_SHAPES", CodegenOptions::MUL_SHAPES}, {"CC45_NO_F32PTR", CodegenOptions::F32PTR},
        {"CC45_NO_SELFREC_SAC", CodegenOptions::SELFREC_SAC}, {"CC45_NO_POOL_PRUNE", CodegenOptions::POOL_PRUNE},
        {"CC45_NO_LOOP_REGS", CodegenOptions::LOOP_REGS}, {"CC45_NO_KNOWN_BITS", CodegenOptions::KNOWN_BITS},
        {"CC45_NO_ZP_POINTERS", CodegenOptions::ZP_POINTERS}, {"CC45_NO_ZP_PARAMS", CodegenOptions::ZP_PARAMS},
        {"CC45_NO_CONST_ADDR", CodegenOptions::CONST_ADDR}, {"CC45_NO_STORECACHE", CodegenOptions::STORECACHE},
        {"CC45_NO_INPLACE", CodegenOptions::INPLACE},
    };
    for (const auto& [name, step] : steps)
        if (getenv(name)) o.off |= step;
    if (const char* path = getenv("CC45_ZP_PLAN"); path && *path) {
        std::ifstream in(path);
        if (!in) {
            std::cerr << "cc45: warning: cannot read the base-page plan '" << path << "' (-fzp-plan): ignored" << std::endl;
        } else {
            uint32_t h = 2166136261u;
            for (std::string line; std::getline(in, line); ) {
                for (unsigned char c : line + "\n") h = (h ^ c) * 16777619u;
                std::istringstream ls(line);
                std::string kw, fnName, sym;
                if (!(ls >> kw >> fnName) || kw != "fn") continue;
                auto& vars = o.zpPlan[fnName];
                while (ls >> sym) vars.insert(sym);
            }
            o.zpPlanHash = h;
        }
    }
    return o;
}

void CodegenStage::generateAssembly() {
    if (verboseLevel_ >= 2) {
        Logger::stream(LogLevel::DEBUG) << "Generating assembly..." << std::endl;
    }

    if (!irModule_) return;

    // CC45_DUMP_IR=1: print the optimized IR to stderr (debugging aid)
    if (const char* d = getenv("CC45_DUMP_IR"); d && *d && *d != '0') ir::Printer::print(std::cerr, *irModule_);

    // Generate assembly text for a module
    CodegenOptions opts = codegenOptionsFromEnvironment();
    opts.relocMode = objectOnly_;       // (relocatable for -c / .o45, standalone for -S)
    opts.zpCall = zpCallMode_;
    opts.emitReasons = emitReasons_;    // (-Rcodegen: why each instruction)
    opts.staticAlloc = staticAlloc_;
    opts.prgBase = prgBase_;
    opts.functionSections = functionSections_;
    opts.div1Fix = div1Fix_;
    opts.f32PtrCall = objectOnly_ && optOn("FloatCopyCall");
    auto gen = [&](const ir::Module& mod) {
        // #607: a function whose code changes a register or flag the
        // estimate of it did not have (what its .reg_clobbers / .flag_clobbers
        // declare, and what cc45 keeps in registers across a call of it) is
        // generated again with what was measured, until nothing is missing
        std::string out;
        std::map<std::string, std::pair<uint8_t, uint8_t>> clobberOverrides;
        for (int round = 0; round < 4; round++) {
            std::ostringstream ss;
            IRCodeGen codegen(ss);
            if (round == 3)   // (it did not settle: everything, for the functions in question)
                for (auto& o : clobberOverrides) o.second = {0x0F, 0x0F};
            codegen.setClobberOverrides(clobberOverrides);
            codegen.setLintMode(lint_ != nullptr);
            codegen.setAllocReport(allocReport_ && !lint_);
            codegen.generate(mod, opts);
            out = ss.str();
            if (lint_) { frames_ = codegen.frameSizes(); selfRec_ = codegen.selfRecSac(); }
            auto fixes = codegen.clobberFixes();
            if (fixes.empty()) break;
            if (getenv("CC45_CLOBBER_TRACE"))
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
        if (staticAlloc_ && optOn("SacSlotSharing")) out = shareSacSlots(out);
        // many float copies as calls of __f32cpy (#485)
        if (objectOnly_ && optOn("FloatCopyCall")) out = IRCodeGen::callF32Copies(out, floatCopyCallAlways_, opts);
        return out;
    };

    // Parameter copy lists (#359): a pragma, then -fzp-args / -fno-zp-args,
    // then the level (off from -O3 / -Ospeed: the copies inline, faster)
    for (auto& fn : irModule_->functions) {
        auto it = fn.optOverrides.find("ZpArgs");
        fn.argLists = it != fn.optOverrides.end() ? it->second : optOn("ZpArgs");
    }

    // Loop rotation (#138): forced for the functions -frotate-loops / a
    // pragma names; otherwise (on from -O1, not -Os) kept for a function only
    // when its code is no larger, both ways assembled by ca45 (and the file's
    // code no larger as a whole)
    std::set<std::string> forced, trial;
    for (const auto& fn : irModule_->functions) {
        if (fn.noOptimize) continue;    // (#pragma cc45 optimize(off))
        // (a pragma, then -f / -fno-, decide outright; otherwise the level)
        auto it = fn.optOverrides.find("LoopRotation");
        auto g = optOverrides_.find("LoopRotation");
        if (it != fn.optOverrides.end()) {
            if (it->second) forced.insert(fn.name);
        } else if (g != optOverrides_.end()) {
            if (g->second) forced.insert(fn.name);
        } else if (optOn("LoopRotation")) {
            trial.insert(fn.name);
        }
    }
    ir::optTrace = traceIROpt_ ? &std::cerr : nullptr;
    if (!forced.empty())
        ir::optimizeLoopRotation(*irModule_, [&](const ir::Function& f) { return forced.count(f.name) > 0; });
    ir::optTrace = nullptr;
    std::string base = gen(*irModule_);
    irOutput_ = base;
    if (!trial.empty() && sizeTrial_ && !lint_) {
        ir::Module rot = *irModule_;
        auto rotated = ir::optimizeLoopRotation(rot, [&](const ir::Function& f) { return trial.count(f.name) > 0; });
        // each function's code bytes: from its start (its name, or its SAC
        // entry) to the next function's, the last to the end of the code
        auto sizesOf = [&](const TrialResult& r) {
            std::map<std::string, uint32_t> start, size;
            std::set<uint32_t> starts;
            for (const auto& fn : irModule_->functions) {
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
        std::vector<TrialResult> res;
        std::string text1 = rotated.empty() ? std::string() : gen(rot);
        if (!rotated.empty() && sizeTrial_({base, text1}, res) && res.size() == 2) {
            auto s0 = sizesOf(res[0]), s1 = sizesOf(res[1]);
            std::set<std::string> keep;
            for (const auto& f : rotated) {
                bool k = s0.count(f) && s1.count(f) && s1[f] <= s0[f];
                if (k) keep.insert(f);
                if (traceIROpt_)
                    std::cerr << "[rotate] " << f << ": " << (k ? "kept" : "undone") << " ("
                              << s0[f] << " -> " << s1[f] << " bytes)" << std::endl;
            }
            std::string cand;
            uint32_t candSize = 0;
            if (keep.size() == rotated.size()) {
                cand = text1;
                candSize = res[1].textSize;
            } else if (!keep.empty()) {
                ir::Module mix = *irModule_;
                for (auto& fn : mix.functions)
                    if (keep.count(fn.name))
                        for (const auto& rf : rot.functions)
                            if (rf.name == fn.name) { fn = rf; break; }
                cand = gen(mix);
                std::vector<TrialResult> rc;
                if (sizeTrial_({cand}, rc) && rc.size() == 1) candSize = rc[0].textSize;
                else cand.clear();
            }
            // (and the file's code no larger as a whole)
            if (!cand.empty() && candSize <= res[0].textSize) irOutput_ = cand;
            else if (!cand.empty() && traceIROpt_)
                std::cerr << "[rotate] the file: undone (" << res[0].textSize << " -> " << candSize << " bytes)" << std::endl;
        }
    }

    if (allocReport_) irOutput_ = finishAllocReport(irOutput_, std::cerr);

    if (verboseLevel_ >= 2) {
        Logger::stream(LogLevel::DEBUG) << "Generated " << irOutput_.size()
                 << " bytes of assembly." << std::endl;
    }
}

// -Ralloc (#248): IRCodeGen's "; @alloc" lines in the final assembly, with
// what SacSlotShare made of the static slots (the labels of a group on one
// .res: a slot sharing its bytes; cc45.sacsize.<f>: the block's size after
// it), written to err and kept in the assembly as "; alloc:" comments
std::string CodegenStage::finishAllocReport(const std::string& text, std::ostream& err) {
    std::vector<std::string> lines;
    {
        std::istringstream in(text);
        for (std::string l; std::getline(in, l);) lines.push_back(l);
    }
    auto trim = [](const std::string& t) {
        size_t a = t.find_first_not_of(" \t"), b = t.find_last_not_of(" \t");
        return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
    };
    std::map<std::string, std::vector<std::string>> shares;   // a slot: the others on its .res
    std::map<std::string, int> sacSize;
    std::vector<std::string> pending;
    for (const auto& l : lines) {
        std::string c = trim(l);
        if (c.empty() || c[0] == ';') continue;
        if (c.back() == ':' && c.find_first_of(" \t") == std::string::npos) {
            // (a SAC slot: SacSlotShare groups only those; the block's own
            // label, _f__ar, sits before its first slot)
            if (c.find("__local_") != std::string::npos) pending.push_back(c.substr(0, c.size() - 1));
            continue;
        }
        if (c.rfind(".res ", 0) == 0 && pending.size() > 1)
            for (const auto& a : pending)
                for (const auto& b : pending) if (a != b) shares[a].push_back(b);
        if (c.rfind("cc45.sacsize.", 0) == 0) {
            size_t eq = c.find('=');
            if (eq != std::string::npos) sacSize[trim(c.substr(13, eq - 13))] = std::atoi(c.c_str() + eq + 1);
        }
        pending.clear();
    }
    const std::string tag = "; @alloc ";
    // a slot's variable as the report names it (its line: "  <who> <kind> <n> <slot> ...")
    std::map<std::string, std::string> whoOf;
    for (const auto& l : lines) {
        if (l.rfind(tag + "  ", 0) != 0) continue;
        std::istringstream f(l.substr(tag.size()));
        std::string who, kind, n, where;
        if (f >> who >> kind >> n >> where) whoOf[where] = who;
    }
    std::ostringstream o;
    for (size_t i = 0; i < lines.size(); i++) {
        std::string l = lines[i];
        if (l.rfind(tag, 0) == 0) {
            std::string t = l.substr(tag.size());
            if (t.rfind("  ", 0) != 0) {
                // the function's line: the static block's size after sharing
                std::string fn = t.substr(0, t.find(':'));
                size_t at = t.find(", static ");
                auto z = sacSize.find(fn);
                if (at != std::string::npos && z != sacSize.end()) {
                    size_t num = at + 9, end = t.find(' ', num);
                    int before = std::atoi(t.c_str() + num);
                    if (z->second != before)
                        t = t.substr(0, num) + std::to_string(z->second) + " bytes (" + std::to_string(before) +
                            " before sharing)" + t.substr(t.find(" bytes", end) + 6);
                }
            } else {
                for (const auto& [slot, others] : shares) {
                    size_t at = t.find(slot);
                    if (at == std::string::npos) continue;
                    size_t e = at + slot.size();
                    if (e < t.size() && (std::isalnum((unsigned char)t[e]) || t[e] == '_')) continue;
                    std::string with;
                    for (const auto& w : others) {
                        auto nm = whoOf.find(w);
                        with += (with.empty() ? "" : ", ") + (nm != whoOf.end() ? nm->second : w);
                    }
                    t += "; its bytes shared with " + with + " (never live together, #324)";
                    break;
                }
            }
            err << t << "\n";
            l = "; alloc: " + t;
        }
        o << l;
        if (i + 1 < lines.size() || (!text.empty() && text.back() == '\n')) o << "\n";
    }
    return o.str();
}
