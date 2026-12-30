#include "CompilationPipeline.hpp"
#include "AsmDiag.hpp"
#include "Logger.hpp"
#include "Stage.hpp"
#include "PreprocessStage.hpp"
#include "ParseStage.hpp"
#include "Parser.hpp"  // Phase 102: For TypeAlias definition
#include "OptimizeStage.hpp"
#include "CodegenStage.hpp"
#include "AssemblyStage.hpp"
#include "LinkingStage.hpp"
#include "CLint.hpp"
#include "UnpackFormats.hpp"
#include "OptimizationCatalog.hpp"
#include "O45Reader.hpp"
#include "O45Archive.hpp"
#include "IRBuilder.hpp"
#include "CcTemp.hpp"
#include <iterator>
#include <thread>
#include <cstdio>
#include <iostream>
#include <fstream>
#include <sstream>
#include <cstdlib>
#include <unistd.h>
#include <sys/stat.h>
#include <stdexcept>
#include "Target.hpp"

// from to to (rename, or a copy across file systems)
static bool moveFile(const std::string& from, const std::string& to) {
    if (std::rename(from.c_str(), to.c_str()) == 0) return true;
    std::ifstream in(from, std::ios::binary);
    std::ofstream out(to, std::ios::binary);
    if (!in || !out) return false;
    out << in.rdbuf();
    out.close();
    if (!out) return false;
    std::remove(from.c_str());
    return true;
}


// The library's routines that use the ZP convention in both libraries (#374):
// the exports c45_stack.lib (the stack-convention library, where only the
// assembly routines and __fastcall__ functions are ZP) marks zp_call, by
// their C names. From the build tree, an installed tree, then CC45_LIB, as
// ln45 finds the library; empty when there is none. (key_pressed is
// __regparm: its argument is in A, so a call without its declaration cannot
// work in either convention.)
static std::set<std::string> libraryZpRoutines(const std::string& toolDir) {
    std::vector<std::string> candidates;
    for (const char* dir : {"../lib/build/", "../lib/cc45/"}) candidates.push_back(toolDir + dir + "c45_stack.lib");
    if (const char* env = std::getenv("CC45_LIB")) {
        std::string s(env);
        size_t pos = 0;
        while (pos <= s.size()) {
            size_t c = s.find(':', pos);
            std::string d = s.substr(pos, c == std::string::npos ? std::string::npos : c - pos);
            if (!d.empty()) candidates.push_back(d + "/c45_stack.lib");
            if (c == std::string::npos) break;
            pos = c + 1;
        }
    }
    std::set<std::string> names;
    for (const auto& path : candidates) {
        std::ifstream in(path, std::ios::binary);
        if (!in) continue;
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        Ar45Archive lib;
        std::string err;
        if (!Ar45Reader::read(data, lib, err)) continue;
        for (const auto& m : lib.members) {
            O45File obj;
            if (!O45Reader::read(m.data, obj, err)) continue;
            for (const auto& e : obj.exports) {
                if (!e.hasFuncAttr || !(e.funcAttr.flags & FUNC_FLAG_ZP_CONV) || e.segmentId() != SEG_TEXT) continue;
                if (e.name.size() < 2 || e.name[0] != '_' || e.name[1] == '_') continue;   // C names only
                std::string n = e.name.substr(1);
                if (n != "key_pressed") names.insert(n);
            }
        }
        Logger::stream(LogLevel::DEBUG) << "library ZP routines: " << names.size() << " from " << path << std::endl;
        for (const auto& n : names) Logger::stream(LogLevel::TRACE) << "library ZP routine: " << n << std::endl;
        break;
    }
    return names;
}

std::string CompilationPipeline::loadSourceFile(const std::string& filename) {
    // An ifstream opens a directory and reads it as an empty file
    struct stat st;
    if (stat(filename.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
        throw std::runtime_error("Input file is a directory: " + filename);
    }
    std::ifstream file(filename);
    if (!file.is_open()) {
        throw std::runtime_error("Failed to open input file: " + filename);
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

void CompilationPipeline::deriveOutputFiles() {
    if (config_.outputFile.empty()) {
        std::string base = config_.inputFile;
        size_t dot = base.rfind('.');
        if (dot != std::string::npos) base = base.substr(0, dot);

        if (config_.preprocessOnly) {
            // cp45 / cc45 -E: standard output, as cpp and gcc -E (#726;
            // it was <input>.prg)
        } else if (config_.objectOnly) {
            config_.outputFile = base + ".o45";
        } else if (config_.assemblyOnly) {
            config_.outputFile = base + ".s45";
        } else {
            // a program: a.prg, as a C compiler's a.out (#726)
            config_.outputFile = "a.prg";
        }
    } else {
        // Infer output type from extension when -o is used
        size_t dot = config_.outputFile.rfind('.');
        if (dot != std::string::npos) {
            std::string ext = config_.outputFile.substr(dot);
            if (ext == ".s" || ext == ".s45") {
                config_.assemblyOnly = true;
            } else if (ext == ".o45") {
                config_.objectOnly = true;
            }
        }
    }
}

Stage::Result CompilationPipeline::runStage(Stage& stage) {
    if (config_.verboseLevel >= 2) {
        Logger::stream(LogLevel::DEBUG) << "Stage: " << stage.getName() << std::endl;
    }
    return stage.execute();
}

CompilationResult CompilationPipeline::compile() {
    CompilationResult result;

    try {
        // Derive output files if not specified
        deriveOutputFiles();
        result.outputFile = config_.outputFile;

        // Load source file
        std::string sourceRaw = loadSourceFile(config_.inputFile);

        if (config_.verboseLevel >= 1) {
            Logger::stream(LogLevel::INFO) << "Compiling " << config_.inputFile << " (O"
                     << config_.optimizationLevel << ")..." << std::endl;
        }

        // the machine (--target, else CC45_TARGET, else mega65; Target.hpp)
        const cc45target::Target* target = config_.target.empty() ? cc45target::fromEnvironment()
                                                                  : cc45target::byName(config_.target);
        if (!target) {
            result.success = false;
            result.exitCode = 1;
            result.error = std::string("CC45_TARGET: unknown target '") + (getenv("CC45_TARGET") ? getenv("CC45_TARGET") : "") +
                           "' (" + cc45target::names() + ")";
            return result;
        }
        config_.target = target->name;
        if (target->cpu == cc45target::Cpu::M6502)
            std::cerr << "cc45: warning: --target=" << target->name << " is work in progress: ca45 lowers the 45GS02 "
                      << "code to the 6502's (larger and slower); no far memory" << std::endl;

        // Add config-dependent predefined macros
        auto symbols = config_.symbols;
        // (the target's: __C64__ in place of __MEGA65__ / __45GS02__, which
        // the preprocessor then leaves out; -DC64U: __C64U__ too)
        if (target != &cc45target::mega65()) {
            symbols[target->predefine] = "1";
            if (target == &cc45target::c64() && symbols.count("C64U")) symbols["__C64U__"] = "1";
        }
        if (config_.staticAllocMode) {
            symbols["__CC45_STATIC_ALLOC__"] = "1";
        }
        // the calling convention: __CC45_ZPCALL__ (the default) or
        // __CC45_STACK__ (-fno-zpcall)
        symbols[config_.zpCallMode ? "__CC45_ZPCALL__" : "__CC45_STACK__"] = "1";

        // Stage 1: Preprocess
        PreprocessStage preprocessStage(config_.inputFile, sourceRaw,
                                       config_.verboseLevel,
                                       config_.includePaths, symbols);
        auto preprocessResult = runStage(preprocessStage);
        if (!preprocessResult.success) {
            result.success = false;
            result.exitCode = preprocessResult.exitCode;
            result.error = preprocessResult.error;
            return result;
        }
        std::string preprocessedSource = preprocessStage.getPreprocessedSource();
        result.dependencies = preprocessStage.getDependencies();
        if (config_.lint) {
            std::vector<clint::Context::Pragma> ps;
            for (const auto& lp : preprocessStage.getLintPragmas()) ps.push_back({lp.file, lp.line, lp.id, lp.restore});
            config_.lint->addPragmas(ps);
        }

        if (config_.preprocessOnly) {
            // (no -o, or -o -: standard output, #726)
            if (config_.outputFile.empty() || config_.outputFile == "-") {
                std::cout << preprocessedSource << std::flush;
            } else {
                std::ofstream out(config_.outputFile);
                if (!out) {
                    result.success = false;
                    result.exitCode = 1;
                    result.error = "Cannot write " + config_.outputFile;
                    return result;
                }
                out << preprocessedSource;
            }
            result.success = true;
            return result;
        }

        // Stage 2: Parse
        ParseStage parseStage(preprocessedSource, config_.verboseLevel, config_.inputFile);
        parseStage.setSignedDefault(config_.signedDefault);
        parseStage.setUnsignedChar(config_.unsignedChar);
        auto parseResult = runStage(parseStage);
        if (!parseResult.success) {
            result.success = false;
            result.exitCode = parseResult.exitCode;
            result.error = parseResult.error;
            return result;
        }
        auto ast = parseStage.getAST();
        if (config_.lint && ast) clint::runAST(*config_.lint, *ast);   // (before folding: casts are still casts)
        // the pack45 streams it unpacks where they are visible (#666): beside
        // the source or in an include directory
        std::vector<unpackfmt::Site> unpackSites;
        if (ast) unpackSites = unpackfmt::find(*ast, config_.includePaths);

        // Phase 102: Extract typedef information for IR generation
        // Build typedef mappings for struct/union types from parseStage
        std::map<std::string, std::string> typedefMappings;
        const auto& typedefInfo = parseStage.getTypedefInfo();
        for (const auto& [typedefName, typeInfo] : typedefInfo) {
            const auto& [baseType, pointerLevel] = typeInfo;
            // Only register struct/union typedefs
            if (baseType.find("struct ") == 0 || baseType.find("union ") == 0) {
                typedefMappings[typedefName] = baseType;
            }
        }

        // Stage 3: Optimize
        OptimizeStage optimizeStage(ast, config_.optimizationLevel,
                                   config_.verboseLevel, config_.inlineSmallFunctions);
        optimizeStage.setOptOverrides(config_.optOverrides);
        optimizeStage.setTraceIROpt(config_.traceIROpt);
        optimizeStage.setLint(config_.lint);
        auto optimizeResult = runStage(optimizeStage);
        if (!optimizeResult.success) {
            result.success = false;
            result.exitCode = optimizeResult.exitCode;
            result.error = optimizeResult.error;
            return result;
        }
        auto analyzer = optimizeStage.getFunctionAnalyzer();

        // Stage 4: Codegen
        // (--save-temps keeps it in the current directory; else in cc45's
        // private temp directory, removed when cc45 exits or is stopped, #367)
        std::string tempAsmFile = config_.saveTemps ? "temp_" + std::to_string(getpid()) + ".s45" : cctemp::path("temp.s45");
        // which undeclared calls go to the library's ZP routines (#374)
        IRBuilder::setLibraryZpRoutines(libraryZpRoutines(config_.toolDir));
        CodegenStage codegenStage(ast, analyzer, config_.optimizationLevel,
                                 config_.verboseLevel, config_.inlineSmallFunctions,
                                 config_.staticAllocMode, config_.zpCallMode, config_.saveTemps,
                                 config_.allowImplicitFunctionDecl,
                                 // relocatable for an object, and for a program (ln45
                                 // links it with crt0); standalone only for -S
                                 !config_.assemblyOnly, config_.prgBase);

        // Phase 102: Pass typedef mappings to codegen stage
        codegenStage.setTypedefMappings(typedefMappings);
        codegenStage.setMaxInlineIRSize(config_.maxInlineIRSize);
        codegenStage.setMaxUnrollBytes(config_.maxUnrollBytes);
        codegenStage.setSourceFile(config_.inputFile);
        codegenStage.setStackTop(config_.stackTop);
        codegenStage.setUnpackSites(unpackSites);
        codegenStage.setFunctionSections(config_.functionSections);
        codegenStage.setDiv1Fix(config_.div1Fix);
        codegenStage.setFarSpan(config_.farSpan);
        codegenStage.setFloatCopyCallAlways(config_.floatCopyCallAlways);
        codegenStage.setOsNoRotate(config_.osNoRotate);
        codegenStage.setTarget(config_.target);
        codegenStage.setOsNoInlineVars(config_.osNoInlineVars);
        codegenStage.setAssumeCheck(config_.assumeCheck);
        codegenStage.setBssFill(config_.bssFill);
        codegenStage.setFastFloat(config_.fastFloat == 1);
        codegenStage.setStackSize(config_.stackSize);
        codegenStage.setOverlay(config_.overlayName);
        codegenStage.setEmitReasons(config_.emitReasons);
        codegenStage.setAllocReport(config_.allocReport);
        codegenStage.setOptOverrides(config_.optOverrides);
        codegenStage.setFutureWarnings(config_.futureWarnings);
        codegenStage.setTraceIROpt(config_.traceIROpt);
        codegenStage.setLint(config_.lint);

        // -f/-fno- of the optimizations ca45 implements: forwarded as -P<name>/-PNo<name>
        bool needRelocatable = config_.objectOnly || !config_.assemblyOnly;
        std::string asmArgs;
        for (const auto& [name, on] : config_.optOverrides) {
            const OptimizationInfo* o = OptimizationCatalog::getOptimization(name);
            if (o && o->impl == OptimizationImpl::ASM_PASS)
                asmArgs += std::string(asmArgs.empty() ? "" : " ") + (on ? "-P" : "-PNo") + o->asmFlag;
        }
        // -ffunction-sections: a section per function (ln45 drops unused ones)
        if (config_.functionSections && needRelocatable)
            asmArgs += std::string(asmArgs.empty() ? "" : " ") + "-ffunction-sections";
        if (config_.budgetReport) asmArgs += std::string(asmArgs.empty() ? "" : " ") + "-Rbudget";   // (#773)
        // -Os: ca45's own choices of size over speed (loop registers); an
        // option, not the environment, so the IR record carries it to ln45's
        // assembly of the code made at the link (#1206)
        if (config_.optSize) asmArgs += std::string(asmArgs.empty() ? "" : " ") + "-Os";
        // the target (ca45 --target: its CPU, the 45GS02 code lowered to the
        // 6502's; in the IR record, for ln45's assembly too)
        if (config_.target != "mega65")
            asmArgs += std::string(asmArgs.empty() ? "" : " ") + "--target=" + config_.target;
        // -fundocumented (#1241): the 6502 code may use the stable undocumented opcodes
        if (config_.undocumented) asmArgs += std::string(asmArgs.empty() ? "" : " ") + "-fundocumented";
        codegenStage.setLto(config_.lto && needRelocatable, asmArgs);
        // __budget (#773): with link-time code generation the code that runs is
        // made at the link, so ln45 checks every budget there, once
        if (config_.lto && needRelocatable) asmArgs += std::string(asmArgs.empty() ? "" : " ") + "--budget-at-link";
        // (exact budgets: the times of the routines of the libraries and
        // objects the program links, the standard library last, #1185)
        {
            auto addTimes = [&](const std::string& f) {
                if (f.empty() || f[0] == '-' || f.find(' ') != std::string::npos || access(f.c_str(), R_OK) != 0) return;
                asmArgs += std::string(asmArgs.empty() ? "" : " ") + "--call-times=" + f;
            };
            for (const auto& f : config_.callTimeFiles) {
                if (access(f.c_str(), R_OK) != 0) throw std::runtime_error("--call-times=" + f + ": cannot be read");
                addTimes(f);
            }
            for (const auto& f : config_.linkerArgs) {   // (-Wl,b.o45: an object the program links)
                size_t n = f.size();
                if ((n > 4 && f.compare(n - 4, 4, ".o45") == 0) || (n > 4 && f.compare(n - 4, 4, ".lib") == 0)) addTimes(f);
            }
            std::string lib = config_.zpCallMode ? "c45.lib" : "c45_stack.lib";
            for (const char* dir : {"../lib/build/", "../lib/cc45/"}) {
                std::string path = config_.toolDir + dir + lib;
                if (access(path.c_str(), R_OK) == 0) { addTimes(path); break; }
            }
        }
        // Trial assemblies (loop rotation, #138), at once, as the assembly
        // stage would run ca45: where each text's exported code symbols start;
        // the objects are kept, and the one of the text codegen keeps is the
        // output (no assembly of it again)
        std::vector<std::pair<std::string, std::string>> trialObjects;   // text, object
        int trialCount = 0;
        codegenStage.setSizeTrial([&](const std::vector<std::string>& texts,
                                      std::vector<CodegenStage::TrialResult>& out) {
            std::vector<std::string> stems;
            std::vector<std::thread> runs;
            std::vector<int> rcs(texts.size(), -1);
            for (size_t k = 0; k < texts.size(); k++) {
                std::string stem = cctemp::path("trial" + std::to_string(trialCount++));
                stems.push_back(stem);
                std::ofstream f(stem + ".s45");
                f << texts[k];
                if (!f) return false;
            }
            // (ca45 run without a shell, so it is stopped with cc45)
            std::vector<std::string> extra;
            {
                std::istringstream as(asmArgs);
                for (std::string a; as >> a;) extra.push_back(a);
            }
            for (size_t k = 0; k < texts.size(); k++)
                runs.emplace_back([&, k] {
                    std::vector<std::string> argv{config_.toolDir + "ca45", stems[k] + ".s45", "-c", "-o", stems[k] + ".o45"};
                    argv.insert(argv.end(), extra.begin(), extra.end());
                    // (its messages kept: the kept trial's are shown, #1067)
                    rcs[k] = cctemp::run(argv, stems[k] + ".err");
                });
            for (auto& t : runs) t.join();
            bool ok = true;
            out.clear();
            for (size_t k = 0; k < texts.size(); k++) {
                remove((stems[k] + ".s45").c_str());
                if (config_.saveTemps) {   // (--save-temps: the trial's assembly kept too, #946)
                    std::string kept = "temp_" + std::to_string(getpid()) + ".trial" +
                                       std::to_string(trialCount - texts.size() + k) + ".s45";
                    std::ofstream kf(kept);
                    kf << texts[k];
                    if (kf) std::cerr << "cc45: kept " << kept << std::endl;
                }
                std::ifstream in(stems[k] + ".o45", std::ios::binary);
                std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                in.close();
                O45File obj;
                std::string err;
                if (rcs[k] != 0 || data.empty() || !O45Reader::read(data, obj, err)) {
                    remove((stems[k] + ".o45").c_str());
                    remove((stems[k] + ".err").c_str());
                    ok = false;
                    continue;
                }
                CodegenStage::TrialResult r;
                for (const auto& e : obj.exports)
                    if ((e.segment & 0x7F) == SEG_TEXT) r.starts[e.name] = e.offset;
                r.textSize = (uint32_t)obj.textBody.size();
                out.push_back(std::move(r));
                trialObjects.push_back({texts[k], stems[k] + ".o45"});
            }
            return ok;
        });
        auto dropTrials = [&](const std::string& keep) {
            for (const auto& [t, o] : trialObjects) {
                std::string err = o.substr(0, o.size() - 4) + ".err";
                // ca45's warnings on the object that is the output: shown as
                // the assembly stage shows them (#1067)
                if (o == keep) {
                    std::ifstream ef(err);
                    std::stringstream msgs;
                    msgs << ef.rdbuf();
                    std::cerr << asmdiag::annotate(t, msgs.str()) << std::flush;
                }
                remove(err.c_str());
                if (o != keep) remove(o.c_str());
            }
        };

        auto codegenResult = runStage(codegenStage);
        if (!codegenResult.success) {
            result.success = false;
            result.exitCode = codegenResult.exitCode;
            result.error = codegenResult.error;
            result.errorPrinted = codegenStage.errorsPrinted();
            remove(tempAsmFile.c_str());
            dropTrials("");
            return result;
        }
        if (config_.lint) {       // cl45: nothing is assembled or written
            result.success = true;
            return result;
        }
        std::string irOutput = codegenStage.getIROutput();
        // a trial assembled this very text (with the same options): its object
        std::string trialObject;
        if (needRelocatable && !config_.saveTemps)
            for (const auto& [t, o] : trialObjects)
                if (t == irOutput) { trialObject = o; break; }
        dropTrials(trialObject);

        // Write assembly to temp file
        std::ofstream asmFile(tempAsmFile);
        asmFile << irOutput;
        asmFile.close();

        if (config_.assemblyOnly) {
            // -S: the assembly is the output. Write it directly (a rename of the
            // temp file fails across filesystems and for /dev/null)
            remove(tempAsmFile.c_str());
            if (config_.outputFile == "-") {      // (standard output, #754)
                std::cout << irOutput << std::flush;
                result.success = true;
                return result;
            }
            std::ofstream out(config_.outputFile);
            out << irOutput;
            if (!out) {
                result.success = false;
                result.exitCode = 253;
                result.error = "Cannot write " + config_.outputFile;
                return result;
            }
            result.success = true;
            return result;
        }

        // Stage 5: Assembly
        std::string objectFile = config_.objectOnly ? config_.outputFile :
                                cctemp::path("temp.o45");
        // Always use relocatable mode (-c) when producing .o45 for linker
        AssemblyStage asmStage(irOutput, objectFile, config_.verboseLevel,
                              needRelocatable, config_.toolDir);
        asmStage.setExtraArgs(asmArgs);
        asmStage.setKeepTemp(config_.saveTemps);
        Stage::Result asmResult{true};
        if (!trialObject.empty() && moveFile(trialObject, objectFile)) {
            if (config_.verboseLevel >= 1) Logger::stream(LogLevel::INFO) << "Assembled (a trial's object)." << std::endl;
        } else {
            if (!trialObject.empty()) remove(trialObject.c_str());
            asmResult = runStage(asmStage);
        }
        if (!config_.saveTemps) remove(tempAsmFile.c_str());

        if (!asmResult.success) {
            result.success = false;
            result.exitCode = asmResult.exitCode;
            result.error = asmResult.error;
            return result;
        }

        // -flto (#1026): the module's IR record in the object (OPT_IR), for
        // ln45 to generate its code again knowing the whole program
        if (!codegenStage.irRecord().empty()) {
            std::ifstream in(objectFile, std::ios::binary);
            std::vector<uint8_t> obj((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            in.close();
            std::ofstream out;
            if (o45InsertOptions(obj, OPT_IR, o45EncodeIr(codegenStage.irRecord())))
                out.open(objectFile, std::ios::binary | std::ios::trunc);
            if (out) out.write(reinterpret_cast<const char*>(obj.data()), (std::streamsize)obj.size());
            if (!out) {
                result.success = false;
                result.exitCode = 253;
                result.error = "Cannot add the IR record (-flto) to " + objectFile;
                return result;
            }
        }

        if (config_.objectOnly) {
            result.success = true;
            return result;
        }

        // Stage 6: Linking
        // Convert prgBase to hex string for linker's -t flag
        char prgBaseHex[16];
        snprintf(prgBaseHex, sizeof(prgBaseHex), "%x", config_.prgBase);
        LinkingStage linkStage(objectFile, config_.outputFile, config_.verboseLevel,
                              config_.prgBaseSet ? std::string(prgBaseHex) : std::string(),
                              config_.libraryPaths, config_.toolDir, config_.zpCallMode);
        linkStage.setGcInputs(config_.functionSections);
        linkStage.setDebugFile(config_.debugFile);
        {
            // (the target: ln45's stub, memory map and object check)
            auto la = config_.linkerArgs;
            if (config_.target != "mega65") la.insert(la.begin(), "--target=" + config_.target);
            linkStage.setLinkerArgs(la);
            linkStage.setTarget(config_.target);
        }
        linkStage.setNoLto(config_.noLtoLink);
        linkStage.setBudgetNotes(config_.budgetReport);
        auto linkResult = runStage(linkStage);
        remove(objectFile.c_str());

        if (!linkResult.success) {
            result.success = false;
            result.exitCode = linkResult.exitCode;
            result.error = linkResult.error;
            return result;
        }

        result.success = true;
        result.exitCode = 0;
        return result;

    } catch (const std::exception& e) {
        result.success = false;
        result.exitCode = 253;  // Exit code 253-255: internal/pipeline error
        result.error = std::string("Pipeline error: ") + e.what();
        return result;
    }
}
