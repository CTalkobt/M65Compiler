#include "OptimizationCatalog.hpp"
#include <sstream>
#include <algorithm>
#include <cctype>

std::vector<OptimizationInfo> OptimizationCatalog::catalog_;
bool OptimizationCatalog::initialized_ = false;

const std::vector<OptimizationInfo>& OptimizationCatalog::getAllOptimizations() {
    if (!initialized_) {
        initializeCatalog();
        initialized_ = true;
    }
    return catalog_;
}

const OptimizationInfo* OptimizationCatalog::getOptimization(const std::string& name) {
    auto& opts = getAllOptimizations();
    auto it = std::find_if(opts.begin(), opts.end(),
        [&name](const OptimizationInfo& o) { return o.name == name; });
    return it != opts.end() ? &(*it) : nullptr;
}

std::vector<OptimizationInfo> OptimizationCatalog::getOptimizationsAtLevel(int level) {
    std::vector<OptimizationInfo> result;
    auto& opts = getAllOptimizations();
    for (const auto& opt : opts) {
        if (opt.enabledAtLevel <= level &&
            (opt.disabledAtLevel == -1 || opt.disabledAtLevel > level)) {
            result.push_back(opt);
        }
    }
    return result;
}

std::vector<OptimizationInfo> OptimizationCatalog::getOptimizationsByCategory(OptimizationCategory category) {
    std::vector<OptimizationInfo> result;
    auto& opts = getAllOptimizations();
    for (const auto& opt : opts) {
        if (opt.category == category || opt.category == OptimizationCategory::BOTH) {
            result.push_back(opt);
        }
    }
    return result;
}

const OptimizationInfo* OptimizationCatalog::find(const std::string& userName) {
    auto norm = [](std::string n) {
        if (n.rfind("-f", 0) == 0) n = n.substr(2);
        for (auto& c : n) c = (c == '_') ? '-' : (char)std::tolower((unsigned char)c);
        return n;
    };
    std::string n = norm(userName);
    for (const auto& o : getAllOptimizations()) {
        if (norm(o.kebabName()) == n || norm(o.name) == n) return &o;
    }
    return nullptr;
}

bool OptimizationCatalog::isEnabledAtLevel(const std::string& name, int level) {
    auto opt = getOptimization(name);
    if (!opt) return false;
    return opt->enabledAtLevel <= level &&
           (opt->disabledAtLevel == -1 || opt->disabledAtLevel > level);
}

void OptimizationCatalog::initializeCatalog() {
    // Level 0: No optimizations (baseline)
    // Level 1: Basic constant folding and dead code elimination
    catalog_.push_back({
        "ConstantFolding", "Constant Folding",
        "Evaluate constant expressions at compile time",
        OptimizationCategory::BOTH, 1, -1, "-fconstant-folding", false, 5
    });

    catalog_.push_back({
        "DeadCodeElimination", "Dead Code Elimination",
        "Remove unreachable code and dead statements",
        OptimizationCategory::SPACE, 1, -1, "-fdead-code-elimination", true, 3
    });

    // Level 2: Function analysis and inlining
    catalog_.push_back({
        "InlineSmallFunctions", "Inline Small Functions",
        "Inline functions < 20 bytes to eliminate call overhead",
        OptimizationCategory::SPEED, 2, -1, "-finline-small-functions", true, 2
    });

    catalog_.push_back({
        "LoopIdioms", "Loop Idioms",
        "Copy and fill loops of arrays as memmove / memset calls (only with -floop-idioms: the call's setup "
        "often costs what the loop does, #323)",
        OptimizationCategory::SPACE, 10, -1, "-floop-idioms", true, 2
    });

    catalog_.push_back({
        "SacSlotSharing", "SAC Slot Sharing",
        "Static-allocation locals never live at the same time share their storage (a liveness of each "
        "function's code; #324)",
        OptimizationCategory::SPACE, 1, -1, "-fsac-slot-sharing", true, 3
    });

    catalog_.push_back({
        "FrameSlotSharing", "Frame Slot Sharing",
        "A stack-frame function's locals never live at the same time share their frame bytes (an "
        "interference graph of their liveness, coloured; #65)",
        OptimizationCategory::SPACE, 1, -1, "-fframe-slot-sharing", true, 3
    });

    catalog_.push_back({
        "ZpArgs", "Parameter Copy Lists",
        "A static-allocation function's entry copies its parameters into its storage through __zp_args / "
        "__sac_args and a list (3 bytes a parameter; about 300 cycles a call more) instead of lda / sta: "
        "on at -O1, -O2 and -Os, off from -O3 / -Ospeed (#359); the ZP convention's at -Os only (#1369: "
        "the copies inline were faster and, without __zp_args linked, smaller in most programs)",
        OptimizationCategory::SPACE, 1, 3, "-fzp-args", false, 2
    });

    catalog_.push_back({
        "InlineVars", "Variables in Instruction Operands",
        "In a static-allocation function, a pointer a loop indexes (p[i], p not changed) is kept in the "
        "address of each instruction that reads or writes through it (lda $nnnn,y, the address stored "
        "there on entry) instead of a base-page pointer (lda (p),y: 2 cycles more an access): "
        "on at -O2 and -O3, off at -Os (the stores on entry make the code larger) (#776)",
        OptimizationCategory::SPEED, 2, -1, "-finline-vars", false, 2
    });

    catalog_.push_back({
        "FloatCopyCall", "Float Copy Calls",
        "A file with many copies of a float between places outside the base page makes them calls of "
        "__f32cpy with the two addresses after the jsr (7 bytes, not an 11-byte loop; about 140 cycles "
        "a copy more; those with a base-page side __f32ldaz ... with it as one byte, 4 to 6 bytes, #1003): "
        "on at -O1, -O2 and -Os, off from -O3 / -Ospeed (#485); a copy inside a loop stays a loop except at -Os (#1403)",
        OptimizationCategory::SPACE, 1, 3, "-ffloat-copy-call", false, 2
    });

    catalog_.push_back({
        "TailCallOptimization", "Tail Call Optimization",
        "Convert tail calls to jumps (JSR + RTS → JMP)",
        OptimizationCategory::BOTH, 2, -1, "-ftail-call-optimization", true, 4
    });

    // Level 3: Strength reduction and algebraic simplification
    catalog_.push_back({
        "StrengthReduction", "Strength Reduction",
        "Replace multiply/divide by powers of 2 with bit shifts",
        OptimizationCategory::BOTH, 1, -1, "-fstrength-reduction", false, 3
    });

    catalog_.push_back({
        "AlgebraicSimplify", "Algebraic Simplification",
        "Eliminate identity/annihilator patterns (a*1=a, a*0=0)",
        OptimizationCategory::BOTH, 1, -1, "-falgebraic-simplify", false, 2
    });

    // Level 4: Loop optimizations
    catalog_.push_back({
        "LoopUnrolling", "Loop Unrolling",
        "Fully unroll counted for loops whose unrolled code fits -fmax-unroll-bytes",
        OptimizationCategory::SPEED, 4, -1, "-floop-unrolling", true, 5
    });

    catalog_.push_back({
        "LoopInterchange", "Loop Interchange",
        "Swap nested loops so the row address of a[j][i] is computed once per row",
        OptimizationCategory::SPEED, 4, -1, "-floop-interchange", true, 4
    });

    catalog_.push_back({
        "LICM", "Loop-Invariant Code Motion",
        "Hoist loop-invariant computations outside loops",
        OptimizationCategory::SPEED, 1, -1, "-floop-invariant-code-motion", true, 3
    });

    catalog_.push_back({
        "LoopStrengthReduction", "Loop Strength Reduction",
        "Replace g[i] (element size 1 or not a power of 2) and i * K in a loop over i with a variable stepped by i's step times the size",
        OptimizationCategory::BOTH, 1, -1, "-floop-strength-reduction", true, 3
    });

    catalog_.push_back({
        "LoopPointerBound", "Loop Pointer Bound",
        "An array's index stepped by a loop-invariant amount and tested against a constant: a pointer stepped and tested against the element's address (a counted loop's against its end with !=; else the loop as written kept for a step past $FFFF; off at -Os)",
        OptimizationCategory::SPEED, 2, -1, "-floop-pointer-bound", true, 3
    });

    catalog_.push_back({
        "AutoStriped", "Auto Striped",
        "A static array of 2 to 256 elements of 2 bytes or more, used only as a[i] (a[i].m) and sizeof, with a run-time index: kept as if declared __striped, one plane per byte (no index doubling)",
        OptimizationCategory::BOTH, 2, -1, "-fauto-striped", true, 3
    });

    catalog_.push_back({
        "LoopIndexFold", "Loop Index Fold",
        "A pointer a loop steps by a constant, read in it only as p[i] with one i the loop does not change: i's offset added to p before the loop, the reads p itself (off at -Os)",
        OptimizationCategory::SPEED, 2, -1, "-floop-index-fold", true, 3
    });

    catalog_.push_back({
        "AddrElemSplit", "Address Element Split",
        "b[x + j] in a loop where b and x do not change: (b + x)[j], with b + x computed before the loop (a byte j can then be the Y index; #1338)",
        OptimizationCategory::SPEED, 2, -1, "-faddr-elem-split", true, 3
    });

    catalog_.push_back({
        "StaticInline", "Static Function Inlining (IR)",
        "A static function called once in its file (or a ConstArgClone copy called at most twice), up to 200 IR instructions, spliced into its caller after ConstArgs (#1345)",
        OptimizationCategory::SPEED, 2, -1, "-fstatic-inline", true, 3
    });

    catalog_.push_back({
        "ScalarPromotion", "Scalar Promotion",
        "A scalar at a constant offset from a pointer a loop does not change (s->bitcnt), read and written in the loop, kept in a temp for it: stored back where something may read it, loaded again where something may write it (#1351)",
        OptimizationCategory::SPEED, 2, -1, "-fscalar-promotion", true, 3
    });

    catalog_.push_back({
        "StrictAliasing", "Strict Aliasing",
        "C's type rules for memory: a load of one type (short, int, long, float, a pointer) does not read an object of another; a char reads anything. Lets ScalarPromotion keep a value across loads of other types (#1351). Off at -Os; -fno-strict-aliasing for code that reads an object through a pointer to another type",
        OptimizationCategory::SPEED, 2, -1, "-fstrict-aliasing", true, 3
    });

    catalog_.push_back({
        "KnownBits", "Known-Bits Width Narrowing",
        "An integer operation done at the narrowest width (8 or 16 bits) that both the bits its uses read and the bits it can have allow: (int)(val & ((1L << n) - 1)) in 16 bits; comparisons of values with high bytes known 0 on the low bytes; x & m dropped when m keeps every bit x can have (#1352)",
        OptimizationCategory::SPEED, 2, -1, "-fknown-bits", true, 3
    });

    catalog_.push_back({
        "ExitPeel", "Loop Exit Peeling",
        "A while loop whose header only tests, entered after a store to a local its exit reads: the way past the loop (not entered) gets its own test and a copy of the exit block, where the local is the stored value, the store moving into the loop's way (puff2's bits(): bitbuf shifted, not a long made from it; off at -Os and with -g; #1345)",
        OptimizationCategory::SPEED, 2, -1, "-fpeel-loop-exits", true, 3
    });

    catalog_.push_back({
        "IncrementSink", "Post-Increment Sinking",
        "x++ whose old value is read after it (t = x; x = t + 1; ...t...): the update moved after the old value's last use in the block, so the two share one location (#1353)",
        OptimizationCategory::SPEED, 1, -1, "-fsink-increments", true, 3
    });

    catalog_.push_back({
        "LoopUnrollSmall", "Small Loop Unrolling",
        "A counted loop of at most 4 passes (AES's 4 x 4 state) unrolled when the copies are estimated to fit twice -fmax-unroll-bytes; -floop-unrolling (from -O4) unrolls every loop that fits (off at -Os; #1345)",
        OptimizationCategory::SPEED, 2, -1, "-floop-unroll-small", true, 3
    });

    catalog_.push_back({
        "ConstArgClone", "Constant Argument Clone",
        "A function other files may call, called in this file with the same constant for a parameter in every call: those calls go to a static copy that has the constant (ConstArgs); the function stays for other files (off at -Os; #1345)",
        OptimizationCategory::SPEED, 2, -1, "-fconst-arg-clone", true, 3
    });

    catalog_.push_back({
        "LoopFill", "Loop Fill",
        "A counted loop filling a global byte array of more than 256 bytes with a constant (16 bytes or more) is one memset, a DMA fill job (off at -Os)",
        OptimizationCategory::SPEED, 1, -1, "-floop-fill", true, 3
    });

    catalog_.push_back({
        "LoopCountDown", "Loop Count-Down",
        "A counted loop whose variable is only its counter (read nowhere but its test and step, unused after the loop) counts its trips down to 0: dec / bne",
        OptimizationCategory::BOTH, 1, -1, "-floop-count-down", true, 3
    });

    catalog_.push_back({
        "ColdLoopArms", "Cold Loop Arms",
        "An if's arm inside a loop that holds a loop of its own, entered only from its test: placed after the expected code, so the path that skips it falls through and the loop closes with a short branch (sieve's outer loop; off at -Os; #1407)",
        OptimizationCategory::SPEED, 2, -1, "-fcold-loop-arms", true, 3
    });

    catalog_.push_back({
        "LoadOpSink", "Load-Operation Sinking",
        "y = (load p) op m on bytes, m computed earlier in the block and read only there: m's computation moved down to the load, so m is in A at the op and the byte is read in place (and (p),y), not m through a temporary (sieve_bit's flags[k / 8] &= ~bitv[k & 7]; #1345)",
        OptimizationCategory::BOTH, 1, -1, "-fsink-load-ops", true, 3
    });

    catalog_.push_back({
        "CountDownByte", "Count-Down Byte Counter",
        "A loop LoopCountDown counts down whose int variable runs at most 255 trips: the counter a byte (dec / bne, not a 16-bit decrement and test; off with -g, where the debugger reads the variable's two bytes; #1345)",
        OptimizationCategory::BOTH, 1, -1, "-fcount-down-byte", true, 3
    });

    // Level 5: Advanced inlining and devirtualization
    catalog_.push_back({
        "CrossFunctionInlining", "Cross-Function Inlining",
        "Inline functions with 1-3 call sites (Phase 86-87)",
        OptimizationCategory::SPACE, 5, -1, "-fcross-function-inlining", true, 3
    });

    catalog_.push_back({
        "Devirtualization", "Devirtualization",
        "Replace single-implementation virtual calls with direct calls",
        OptimizationCategory::BOTH, 5, -1, "-fdevirtualization", true, 2
    });

    // Level 6: CSE and copy propagation
    catalog_.push_back({
        "CommonSubexprElim", "Common Subexpression Elimination",
        "Eliminate redundant subexpression computations",
        OptimizationCategory::SPEED, 1, -1, "-fcse", true, 4
    });

    catalog_.push_back({
        "CopyPropagation", "Copy Propagation",
        "Replace copies with original values to reduce moves",
        OptimizationCategory::BOTH, 1, -1, "-fcopy-propagation", true, 2
    });

    // Level 7: Branch and jump optimizations
    catalog_.push_back({
        "BranchInversion", "Branch Inversion",
        "Invert branch conditions to eliminate jumps (BRA + inverted branch)",
        OptimizationCategory::SPACE, 7, -1, "-fbranch-inversion", false, 2
    });

    catalog_.push_back({
        "BranchFolding", "Branch Folding",
        "Eliminate unreachable code via conditional branches",
        OptimizationCategory::SPACE, 1, -1, "-fbranch-folding", true, 3
    });

    catalog_.push_back({
        "JumpOptimization", "Jump Optimization",
        "Convert JMP to BRA for backward branches, eliminate no-op jumps",
        OptimizationCategory::SPACE, 7, -1, "-fjump-optimization", false, 2
    });

    // Level 8: Memory and register optimizations
    catalog_.push_back({
        "RedundantLoadElim", "Redundant Load Elimination",
        "Eliminate redundant memory loads via reverse store-forwarding",
        OptimizationCategory::SPEED, 8, -1, "-fredundant-load-elimination", true, 3
    });

    catalog_.push_back({
        "DeadStoreElim", "Dead Store Elimination",
        "Eliminate stores whose values are never used",
        OptimizationCategory::SPACE, 8, -1, "-fdead-store-elimination", true, 2
    });

    catalog_.push_back({
        "SeqExtract", "Sequence Extraction",
        "A run of 4 instructions repeated in a function becomes a routine called with BSR",
        OptimizationCategory::SPACE, 8, -1, "-fseq-extract", true, 2
    });

    catalog_.push_back({
        "LoopRegisters", "Loop Registers",
        "A loop's byte counters and values kept in X, Y or Z, whichever its code leaves free (#827)",
        OptimizationCategory::SPEED, 8, -1, "-floop-registers", true, 1
    });

    catalog_.push_back({
        "FramePointerOpt", "Frame Pointer Optimization",
        "Lazy frame pointer initialization (SAC mode)",
        OptimizationCategory::SPACE, 8, -1, "-fframe-pointer-optimization", true, 2
    });

    // Level 9: Aggressive interprocedural optimizations
    catalog_.push_back({
        "CoOptimization", "Co-Optimization",
        "Coordinated optimization of related function groups",
        OptimizationCategory::BOTH, 9, -1, "-fco-optimization", true, 3
    });

    catalog_.push_back({
        "ProcedureInlining", "Procedure Inlining",
        "Aggressive inlining of functions (recursive calls, larger sizes)",
        OptimizationCategory::SPEED, 9, -1, "-fprocedure-inlining", true, 5
    });

    catalog_.push_back({
        "InterproceduralOpt", "Interprocedural Optimization",
        "Cross-module optimization hints and analysis",
        OptimizationCategory::BOTH, 9, -1, "-finterprocedural-optimization", true, 4
    });

    catalog_.push_back({
        "TypeNarrowing", "Type Narrowing",
        "Compute in 8 bits when only the low byte of a wider operation is used",
        OptimizationCategory::BOTH, 1, -1, "-ftype-narrowing", false, 2
    });

    catalog_.push_back({
        "AssumeFacts", "Assumed Facts",
        "Use __assume(...)'s facts: a variable's top bits known 0, a wide variable whose values fit a byte read in fewer bytes",
        OptimizationCategory::BOTH, 1, -1, "-fassume-facts", false, 2
    });

    catalog_.push_back({
        "ConstArgs", "Constant Arguments",
        "A static function's parameter every call passes the same constant (an integer, a global's address) for is that constant in its body",
        OptimizationCategory::BOTH, 1, -1, "-fconst-args", false, 2
    });

    catalog_.push_back({
        "ParamNarrowing", "Parameter Narrowing",
        "A static function's int/long parameter gets the narrower type every call's argument fits in",
        OptimizationCategory::BOTH, 1, -1, "-fparam-narrowing", false, 2
    });

    catalog_.push_back({
        "AddrElemFusion", "Address Fusion",
        "Fuse a single-use array element address into its load or store",
        OptimizationCategory::BOTH, 1, -1, "-faddr-elem-fusion", false, 2
    });

    catalog_.push_back({
        "PostIncrementSink", "Post-increment Sinking",
        "*p++ through the pointer itself; ++/-- of variables updated in place",
        OptimizationCategory::BOTH, 1, -1, "-fpost-increment-sink", false, 2
    });

    catalog_.push_back({
        "LoopRotation", "Loop Rotation",
        "A for / while loop's test is placed after its body, entered by a branch: one branch less an iteration",
        OptimizationCategory::SPEED, 1, -1, "-frotate-loops", false, 1
    });

    catalog_.push_back({
        "BlockReordering", "Block Reordering",
        "The branch __unlikely / __likely says is not expected to run is placed at the function's end",
        OptimizationCategory::SPEED, 1, -1, "-freorder-blocks", false, 1
    });

    catalog_.push_back({
        "PurityInference", "Purity Inference",
        "A function that reads only its arguments and locals, always returns and calls only pure / const functions is pure / const",
        OptimizationCategory::BOTH, 1, -1, "-fipa-pure-const", false, 2
    });

    catalog_.push_back({
        "Builtin", "Library Builtins",
        "strlen / strcmp / strncmp / strcpy of string literals folded or compared inline (-fno-builtin: always the library)",
        OptimizationCategory::BOTH, 0, -1, "-fbuiltin", false, 3
    });

    // What is implemented, and where
    struct Impl { const char* name; OptimizationImpl impl; const char* asmFlag; int level; };
    static const Impl impls[] = {
        {"ConstantFolding",      OptimizationImpl::ALWAYS_ON, "", 0},
        {"DeadCodeElimination",  OptimizationImpl::ALWAYS_ON, "", 0},
        {"FramePointerOpt",      OptimizationImpl::ALWAYS_ON, "", 0},
        {"InlineSmallFunctions", OptimizationImpl::BUILDER,   "", 2},
        {"Devirtualization",     OptimizationImpl::BUILDER,   "", 0},
        {"Builtin",              OptimizationImpl::BUILDER,   "", 0},
        {"SacSlotSharing",       OptimizationImpl::BUILDER,   "", 1},
        {"FrameSlotSharing",     OptimizationImpl::BUILDER,   "", 1},
        {"ZpArgs",               OptimizationImpl::BUILDER,   "", 1},
        {"InlineVars",           OptimizationImpl::BUILDER,   "", 2},
        {"FloatCopyCall",        OptimizationImpl::BUILDER,   "", 1},
        {"LoopIdioms",           OptimizationImpl::BUILDER,   "", 10},   // (only with -floop-idioms)
        {"AutoStriped",          OptimizationImpl::BUILDER,   "", 2},
        {"StrengthReduction",    OptimizationImpl::IR_PASS,   "", 1},
        {"AlgebraicSimplify",    OptimizationImpl::IR_PASS,   "", 1},
        {"ConstArgs",            OptimizationImpl::IR_PASS,   "", 1},
        {"ParamNarrowing",       OptimizationImpl::IR_PASS,   "", 1},
        {"TypeNarrowing",        OptimizationImpl::IR_PASS,   "", 1},
        {"AssumeFacts",          OptimizationImpl::IR_PASS,   "", 1},
        {"BranchFolding",        OptimizationImpl::IR_PASS,   "", 1},
        {"CommonSubexprElim",    OptimizationImpl::IR_PASS,   "", 1},
        {"LICM",                 OptimizationImpl::IR_PASS,   "", 1},
        {"LoopStrengthReduction", OptimizationImpl::IR_PASS,  "", 1},
        {"LoopFill",             OptimizationImpl::IR_PASS,   "", 1},
        {"LoopPointerBound",     OptimizationImpl::IR_PASS,   "", 2},
        {"LoopCountDown",        OptimizationImpl::IR_PASS,   "", 1},
        {"LoopIndexFold",        OptimizationImpl::IR_PASS,   "", 2},
        {"ConstArgClone",        OptimizationImpl::IR_PASS,   "", 2},
        {"LoopUnrollSmall",      OptimizationImpl::IR_PASS,   "", 2},
        {"StaticInline",         OptimizationImpl::IR_PASS,   "", 2},
        {"ScalarPromotion",      OptimizationImpl::IR_PASS,   "", 2},
        {"StrictAliasing",       OptimizationImpl::IR_PASS,   "", 2},
        {"KnownBits",            OptimizationImpl::IR_PASS,   "", 2},
        {"IncrementSink",        OptimizationImpl::IR_PASS,   "", 1},
        {"ExitPeel",             OptimizationImpl::IR_PASS,   "", 2},
        {"CountDownByte",        OptimizationImpl::IR_PASS,   "", 1},
        {"LoadOpSink",           OptimizationImpl::IR_PASS,   "", 1},
        {"ColdLoopArms",         OptimizationImpl::IR_PASS,   "", 2},
        {"AddrElemSplit",        OptimizationImpl::IR_PASS,   "", 2},
        {"CopyPropagation",      OptimizationImpl::IR_PASS,   "", 1},
        {"AddrElemFusion",       OptimizationImpl::IR_PASS,   "", 1},
        {"PostIncrementSink",    OptimizationImpl::IR_PASS,   "", 1},
        {"LoopRotation",         OptimizationImpl::IR_PASS,   "", 1},
        {"BlockReordering",      OptimizationImpl::IR_PASS,   "", 1},
        {"PurityInference",      OptimizationImpl::IR_PASS,   "", 1},
        {"LoopInterchange",      OptimizationImpl::AST_PASS,  "", 4},
        {"LoopUnrolling",        OptimizationImpl::IR_PASS,   "", 4},
        // ca45 runs these at its default level whatever cc45's -O level
        {"TailCallOptimization", OptimizationImpl::ASM_PASS, "TailCall", 0},
        {"BranchInversion",      OptimizationImpl::ASM_PASS, "BranchInvert", 0},
        {"JumpOptimization",     OptimizationImpl::ASM_PASS, "JmpBra", 0},
        {"RedundantLoadElim",    OptimizationImpl::ASM_PASS, "RedundantLoad", 0},
        {"DeadStoreElim",        OptimizationImpl::ASM_PASS, "DeadStore", 0},
        {"SeqExtract",           OptimizationImpl::ASM_PASS, "SeqExtract", 0},
        {"LoopRegisters",        OptimizationImpl::ASM_PASS, "LoopRegs", 0},
    };
    for (const auto& im : impls) {
        for (auto& o : catalog_) {
            if (o.name == im.name) {
                o.impl = im.impl;
                o.asmFlag = im.asmFlag;
                o.enabledAtLevel = im.level;
            }
        }
    }
}

std::string OptimizationCatalog::getDocumentation() {
    std::ostringstream doc;
    doc << "=== MEGA65 C Compiler: Optimization Catalog ===\n\n";
    doc << "Optimization Levels: -O0 (none) through -O9 (aggressive)\n\n";

    auto& opts = getAllOptimizations();

    int currentLevel = -1;
    for (const auto& opt : opts) {
        if (opt.enabledAtLevel != currentLevel) {
            currentLevel = opt.enabledAtLevel;
            doc << "\n--- Level " << currentLevel << " Optimizations ---\n";
        }

        doc << "\n" << opt.displayName << " (" << opt.flag << ")\n";
        doc << "  Category: ";
        switch (opt.category) {
            case OptimizationCategory::SPACE: doc << "Space"; break;
            case OptimizationCategory::SPEED: doc << "Speed"; break;
            case OptimizationCategory::BOTH: doc << "Both"; break;
        }
        doc << "\n  Benefit: ~" << opt.estimatedBenefit << "%\n";
        doc << "  Description: " << opt.description << "\n";
    }

    doc << "\n\n=== Usage ===\n";
    doc << "cc45 input.c -O2                              # Use level 2 optimizations\n";
    doc << "cc45 input.c -O3 -fno-loop-invariant-code-motion  # Level 3 but disable LICM\n";
    doc << "cc45 input.c -O0 -fconstant-folding          # Start at 0, enable only constant folding\n";
    doc << "#pragma cc45 optimize(none)                   # Disable optimization (function level)\n";
    doc << "#pragma cc45 optimize(speed)                  # Speed-focused (function level)\n";
    doc << "#pragma cc45 optimize(space)                  # Space-focused (function level)\n";

    return doc.str();
}
