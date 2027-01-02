#include "Target.hpp"
#include "SacSlotShare.hpp"
#include "Logger.hpp"
#include <cstdlib>
#include "IR.hpp"
#include "CodegenStage.hpp"
#include "AST.hpp"
#include "IRBuilder.hpp"
#include "IRCodeGen.hpp"
#include "cc45cg.hpp"
#include "IRSerializer.hpp"
#include "BuildId.hpp"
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
    // -O3 and up, for speed, up to 8 bytes; strcpy of a literal as memcpy at
    // -O3, and at -O2 on the MEGA65 but not -Os: 8 bytes more a call, its DMA
    // copy 4 times as fast for 31 bytes, dhrystone 2 bytes smaller, strcpy
    // no longer linked (#1370; the C64's memcpy is a loop no faster)
    builder.stringCompareInlineBytes = optimizationLevel_ >= 3 ? 8 : 1;
    builder.strcpyLiteralAsMemcpy = optimizationLevel_ >= 3 ||
        (optimizationLevel_ == 2 && cc45target::byNameOrDefault(target_).hasDma && !getenv("CC45_OPT_SIZE"));
    builder.loopIdioms = optOn("LoopIdioms");
    builder.autoStriped = optOn("AutoStriped");
    builder.autoStripedTrace = traceIROpt_ ? &std::cerr : nullptr;
    builder.futureWarnings = futureWarnings_;
    builder.maxInlineIRSize = maxInlineIRSize_;
    builder.maxUnrollBytes = maxUnrollBytes_;
    builder.allowImplicitFunctionDecl = allowImplicitFuncDecl_;
    builder.assumeCheck = assumeCheck_;
    builder.farSpan = farSpan_;

    // Phase 102: Pass typedef mappings from parser
    builder.setTypedefMappings(typedefMappings_);
    if (!sourceFile_.empty()) builder.setSourceInfo(sourceFile_);

    if (lint_)
        builder.lintReport = [this](const std::string& id, const std::string& file, int line, int col,
                                    const std::string& msg, const lint::FixHint& hint) {
            lint_->report(id, file, line, col, msg, hint);
        };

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

    ir::PassConfig cfg;
    cfg.fileOn = [this](const char* name) { return optOn(name); };
    cfg.unrollMaxBytes = irModule_->maxUnrollBytes >= 0 ? irModule_->maxUnrollBytes : maxUnrollBytes_;
    cfg.trace = traceIROpt_ ? &std::cerr : nullptr;
    cfg.log = verboseLevel_ >= 2;
    ir::runPasses(*irModule_, cfg);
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
    if (const char* m = getenv("CC45_MUL_CALL")) o.mulCall = m[0] == 's' ? 2 : m[0] != '0' ? 1 : 0;
    o.linkInlineNoGrow = getenv("CC45_OPT_SIZE") != nullptr;   // (-Os: ln45's inlining no larger, #1086)
    o.zpLocals = !getenv("CC45_NO_ZP_LOCALS");
    if (const char* m = getenv("CC45_ZP_LOCALS_MAX")) o.zpLocalsMax = std::max(0, atoi(m));
    o.opmark = getenv("CC45_OPMARK") != nullptr;
    o.clobberTrace = getenv("CC45_CLOBBER_TRACE") != nullptr;
    static const std::pair<const char*, CodegenOptions::Step> steps[] = {
        {"CC45_NO_LOCAL_DIRECT", CodegenOptions::LOCAL_DIRECT}, {"CC45_NO_F32EQ", CodegenOptions::F32EQ},
        {"CC45_NO_F32CPZ", CodegenOptions::F32CPZ}, {"CC45_NO_F32LD", CodegenOptions::F32LD},
        {"CC45_NO_MUL_SHAPES", CodegenOptions::MUL_SHAPES}, {"CC45_NO_F32PTR", CodegenOptions::F32PTR},
        {"CC45_NO_SELFREC_SAC", CodegenOptions::SELFREC_SAC}, {"CC45_NO_POOL_PRUNE", CodegenOptions::POOL_PRUNE},
        {"CC45_NO_LOOP_REGS", CodegenOptions::LOOP_REGS}, {"CC45_NO_KNOWN_BITS", CodegenOptions::KNOWN_BITS},
        {"CC45_NO_ZP_POINTERS", CodegenOptions::ZP_POINTERS}, {"CC45_NO_ZP_PARAMS", CodegenOptions::ZP_PARAMS},
        {"CC45_NO_CONST_ADDR", CodegenOptions::CONST_ADDR}, {"CC45_NO_STORECACHE", CodegenOptions::STORECACHE},
        {"CC45_NO_INPLACE", CodegenOptions::INPLACE}, {"CC45_NO_TAIL_CALL", CodegenOptions::TAIL_CALL},
        {"CC45_NO_COALESCE", CodegenOptions::COALESCE},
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
            o.zpPlanHash = h ? h : 1;   // (0: the link's own choice, ProgramFacts)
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
    opts.target = target_;
    opts.functionSections = functionSections_;
    opts.div1Fix = div1Fix_;
    opts.f32PtrCall = objectOnly_ && optOn("FloatCopyCall");
    // (#1369: the ZP convention's only at -Os or with -fzp-args: at -O1 /
    // -O2 the copies inline are faster and, with __zp_args no longer
    // linked, smaller in 10 of the 11 benchmarks on the MEGA65, and the
    // C64's; the stack convention's __sac_args lists as before)
    opts.zpArgs = optOn("ZpArgs") && (optOverrides_.count("ZpArgs") || getenv("CC45_OPT_SIZE") || !zpCallMode_);
    opts.inlineVars = optOn("InlineVars");
    {
        // __inline_var (#776): honoured unless -fno-inline-vars was given
        // (-Os's own off is not that) or nothing is optimized (-O0)
        auto iv = optOverrides_.find("InlineVars");
        opts.askedVars = optimizationLevel_ == 0 ? CodegenOptions::ASKED_O0
                       : iv != optOverrides_.end() && !iv->second && !osNoInlineVars_ ? CodegenOptions::ASKED_OFF
                       : CodegenOptions::ASKED_ON;
    }
    {
        auto g = optOverrides_.find("LoopRotation");   // (-frotate-loops / -fno-rotate-loops, then the level)
        opts.loopRotation = g != optOverrides_.end() ? (g->second ? CodegenOptions::ROTATE_ALWAYS
                                                      : osNoRotate_ ? CodegenOptions::ROTATE_OFF_OS : CodegenOptions::ROTATE_OFF)
                          : optOn("LoopRotation") ? CodegenOptions::ROTATE_IF_SMALLER : CodegenOptions::ROTATE_OFF;
    }
    if (!optOn("TailCallOptimization")) opts.off |= CodegenOptions::TAIL_CALL;
    opts.sacSlotSharing = optOn("SacSlotSharing");
    opts.frameSlotSharing = optOn("FrameSlotSharing");
    opts.floatCopyCall = optOn("FloatCopyCall");
    opts.floatCopyCallAlways = floatCopyCallAlways_;
    {
        bool inl = optOverrides_.count("InlineSmallFunctions") ? optOverrides_.at("InlineSmallFunctions")
                                                               : (inlineFunctions_ || optOn("InlineSmallFunctions"));
        opts.linkInlineSize = inl ? maxInlineIRSize_ : 0;
        if (inl) {
            for (const auto& o : OptimizationCatalog::getAllOptimizations())
                if (optOn(o.name)) opts.irPassesOn.insert(o.name);
            opts.irUnrollBytes = irModule_->maxUnrollBytes >= 0 ? irModule_->maxUnrollBytes : maxUnrollBytes_;
        }
    }
    opts.lint = lint_ != nullptr;
    opts.allocReport = allocReport_;
    // the IR record: the module as generation receives it (generation
    // changes it), written after, with the loop rotations kept (#1052)
    const bool record = lto_ && objectOnly_ && !lint_;
    ir::Module recModule;
    if (record) recModule = *irModule_;
    cc45cg::Result r;
    irOutput_ = cc45cg::generate(*irModule_, opts, nullptr, sizeTrial_, traceIROpt_ ? &std::cerr : nullptr, &r);
    if (record) {
        // (the record without what only annotates cc45's assembly: -Rcodegen,
        // -Ralloc, CC45_OPMARK, the clobber trace; the code is the same, and
        // the object as without them)
        CodegenOptions rec = opts;
        rec.emitReasons = rec.allocReport = rec.opmark = rec.clobberTrace = false;
        irRecord_ = irser::write(recModule, rec, toolchainBuildId(), ltoAsmArgs_, r.rotated);
    }
    if (lint_) { frames_ = r.frames; selfRec_ = r.selfRec; }
    else for (const auto& w : r.warnings) std::cerr << w << std::endl;   // (#776: __inline_var's)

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
