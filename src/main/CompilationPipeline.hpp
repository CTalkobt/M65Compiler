#pragma once
#include <string>
#include <vector>
#include <map>
#include <cstdint>
#include <memory>
#include "Stage.hpp"

namespace clint { struct Context; }

// Compilation configuration
struct CompilationConfig {
    // Input/output
    std::string inputFile;
    std::string outputFile;

    // cl45: lint the file (the front end and the code generator run; nothing is written)
    clint::Context* lint = nullptr;

    // Compilation flags
    bool assemblyOnly = false;  // -S: stop after codegen
    bool objectOnly = false;    // -c: stop after assembly
    bool preprocessOnly = false;  // -E: stop after preprocessing
    bool saveTemps = false;     // --save-temps: keep intermediates
    bool lto = false;           // the object carries its IR for ln45 to generate the code again (#1026; on from -O1, -fno-lto)
    bool noLtoLink = false;     // -fno-lto: the one-step build links with ln45 --no-lto (#1052)

    // Optimization
    int optimizationLevel = 2;
    bool emitIR = false;        // --emit-ir: write IR text dump
    bool emitReasons = false;   // -Rcodegen: annotate assembly
    bool allocReport = false;   // -Ralloc: where each variable is placed, and why (#248)
    int maxInlineIRSize = 11;   // -fmax-inline-ir-size: max IR instructions for inlining
    int maxUnrollBytes = 128;   // -fmax-unroll-bytes: largest code an unrolled loop may take
    bool signedDefault = false; // -fsigned-default: plain char/short/int/long are signed (standard C)
    bool unsignedChar = false;  // -funsigned-char: plain char stays unsigned even with -fsigned-default
    // -f<name> / -fno-<name> for the optimizations of OptimizationCatalog:
    // catalog name -> on/off (overrides the -O level's default)
    std::map<std::string, bool> optOverrides;
    bool futureWarnings = false; // --future: warn when an unimplemented optimization is requested
    bool traceIROpt = false;     // -Roptir: report IR optimizer actions to stderr
    bool budgetReport = false;   // -Rbudget: ca45 reports each __budget's values (#773)

    // Calling conventions
    bool zpCallMode = true;     // ZP parameter convention (default); -fno-zpcall selects stack parameters
    bool staticAllocMode = true;
    int stackTop = -1;
    int stackSize = -1;
    std::string overlayName;        // -foverlay=name: the code goes in that code overlay
    bool debugFile = false;         // -g: the one-step build's ln45 writes <program>.dbg
    std::vector<std::string> linkerArgs;   // -Wl,a,b / -Xlinker a: passed to the one-step build's ln45
    std::vector<std::string> callTimeFiles;   // --call-times=FILE: routines' times for exact budgets (#1185)
    bool functionSections = false;  // -ffunction-sections: ca45 writes a section per function         // -fstack-size=N: the CPU stack's share below __stack_top (-1: ln45's default, 4096)
    bool floatCopyCallAlways = false;   // -ffloat-copy-call=always: the copy calls whatever the file's count (#1008)
    bool assumeCheck = false;           // -fassume-check: each __assume tested at run time (#768)
    bool osNoInlineVars = false;        // InlineVars off by -Os, not -fno-inline-vars (__inline_var still honoured, #776)
    bool optSize = false;               // -Os: ca45 -Os too (in the IR record's assembler options, #1206)
    bool undocumented = false;   // -fundocumented: --target=c64's code may use the stable undocumented opcodes (#1241)
    bool osNoRotate = false;            // loop rotation off by -Os, not -fno-rotate-loops (a cycles budget's trial, #1166)
    bool farSpan = false;          // -ffar-span: far pointer arithmetic carries into byte 3 (#1140)
    bool div1Fix = false;          // -fdiv1-fix: 32-bit div / mod check a run-time divisor of 1 (#795)
    int fastFloat = -1;         // -ffast-float=N (0, 1; -fno-fast-float: 0); -1: -Ospeed's choice (1)
    int bssFill = -1;           // -fbss-fill=V (-1 = not set: ln45's --bss-fill or 0)          // -fno-stack16 (0) / -fstack-top=ADDR; -1 = 16-bit stack at $BFFF
    bool inlineSmallFunctions = false;

    // Language conformance
    bool allowImplicitFunctionDecl = false;  // -fimplicit-function-declaration: warn instead of error

    // Verbose output
    int verboseLevel = 0;

    // Includes and defines
    std::vector<std::string> includePaths;
    std::map<std::string, std::string> symbols;

    // Linking
    std::vector<std::string> libraryPaths;
    uint32_t prgBase = 0x2000;
    std::string target;         // --target (Target.hpp); "": CC45_TARGET's, else mega65
    bool prgBaseSet = false;    // --prg-base: a plain PRG at prgBase (else a BASIC-startable PRG)

    // Pragmas from CLI
    std::vector<std::string> cliPragmas;

    // Tool directory (directory containing cc45/ca45/ln45 binaries)
    std::string toolDir;
};

// Compilation result
struct CompilationResult {
    bool success = false;
    int exitCode = 0;
    std::string error;
    bool errorPrinted = false;   // the stage already printed its diagnostics
    std::string outputFile;
    std::vector<std::string> dependencies;   // the files the source read (-MD)
};

// Main compilation pipeline orchestrator
class CompilationPipeline {
public:
    explicit CompilationPipeline(const CompilationConfig& config)
        : config_(config) {}

    // Execute the full compilation pipeline
    CompilationResult compile();

private:
    CompilationConfig config_;

    // Determine which stages to run based on config
    std::vector<std::unique_ptr<Stage>> buildPipelineStages();

    // Determine output file if not set
    void deriveOutputFiles();

    // Load source file
    std::string loadSourceFile(const std::string& filename);

    // Helper to run a stage
    Stage::Result runStage(Stage& stage);
};
