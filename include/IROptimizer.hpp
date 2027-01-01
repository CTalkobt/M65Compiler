#pragma once
#include "IR.hpp"
#include <functional>
#include <map>
#include <set>
#include <ostream>

namespace ir {
    // Trace stream for IR optimizer logging (-Roptir)
    // When non-null, optimization passes report actions to this stream
    extern std::ostream* optTrace;

    // Per-function switch consulted by every pass: (function, catalog name of
    // the pass) -> run it on this function? Unset: run on every function.
    extern std::function<bool(const Function&, const char*)> passEnabled;

    // The IR passes and the steps after them, in cc45's order (#1056): each
    // pass on a function when its #pragma cc45 optimize(...) says so, else
    // when fileOn(the catalog name) does. linkTime: ln45 on the functions
    // that took inlined code (no pass that changes a static function by its
    // callers, no purity inference: the module holds only those functions)
    struct PassConfig {
        std::function<bool(const char*)> fileOn;
        int unrollMaxBytes = 128;
        std::ostream* trace = nullptr;
        bool log = false;
        bool linkTime = false;
    };
    void runPasses(Module& mod, const PassConfig& cfg);

    // Run Common Subexpression Elimination and Copy Propagation on the IR Module
    void optimizeCSE(Module& mod);

    // Run Loop-Invariant Code Motion: hoist invariant computations out of loops
    void optimizeLICM(Module& mod);

    // Algebraic simplification: eliminate identity/annihilator/idempotent patterns
    void optimizeAlgebraic(Module& mod);
    void optimizeIncrementSink(Module& mod);
    void optimizeLoadOpSink(Module& mod);
    void markColdLoopArms(Module& mod);
    void optimizeExitPeel(Module& mod);

    // ADDR_ELEM fusion: merge single-use ADDR_ELEM into following LOAD/STORE
    void optimizeAddrElemFusion(Module& mod);
    // *p++: the access uses p, the increment moves after it
    void optimizePostIncrementSink(Module& mod);

    // COPY chain elimination: resolve transitive copies, remove dead COPYs
    void optimizeCopyChains(Module& mod);

    // Parameter narrowing: an int/long parameter of a static function whose
    // every call passes a value that fits in fewer bytes gets that type
    void optimizeParamNarrowing(Module& mod);
    void optimizeConstArgs(Module& mod);   // #823: a static function's parameter every call passes the same constant for
    void optimizeConstVariables(Module& mod);   // #823: a variable assigned one constant before any read: that constant

    // Type narrowing: replace wide ops with I8 when result is truncated
    void optimizeTypeNarrowing(Module& mod);
    // Known bits / demanded bits (#1352, WidthNarrowing.cpp): an operation at
    // the narrowest width its result is read at and can have bits in
    void optimizeKnownBits(Module& mod);
    void optimizeAssumeFacts(Module& mod);   // __assume's facts (#768)

    // Branch folding and dead block elimination
    void optimizeBranchFold(Module& mod);

    // Loop unrolling: fully unroll counted for loops whose unrolled code is
    // estimated to fit unrollMaxBytes (-fmax-unroll-bytes)
    extern int unrollMaxBytes;
    void optimizeLoopUnroll(Module& mod);

    // Remove pure instructions whose temporary result is never used
    // A leaf function's pointer parameters used twice or more: a register
// variable (ZP) copy, so dereferences use the pointer in place
void leafPointerParamsToZp(Module& mod);
// A ZP-convention leaf function keeps its parameters in the ZP parameter
// block where the caller put them (nothing it runs can overwrite it)
bool paramsStayInZp(const Function& fn);
// inline asm of only sei / cli / clc / sec / cld / sed / clv: no block overwritten
bool asmIsInert(const std::string& text);
void removeDeadTemps(Module& mod);
void removeDeadLocalStores(Module& mod);
// a[x + c] with a global base: element x of the base + c*stride (after the passes)
void foldElemIndexOffset(Module& mod);
// a load / store through add ptr @g, c: at @g+c itself (a member of a global
// struct, a constant-index element; after the passes)
void foldGlobalOffsetAccess(Module& mod);
// x / c and x % c in one block: one divide, x % c = x - (x / c) * c (#352)
void optimizeShareDivMod(Module& mod);
// p[c] through a far pointer: the access at p with the byte offset c (its
// Z index; c >= 256: p + (c & $FF00) shared by the accesses in a block)
void forwardGlobalStores(Module& mod);   // #841: a load of @g+o of what a store in the block wrote there
void foldFarOffset(Module& mod);
// p[-k] (k 1..255) as (p - 256)[256 - k]: one p - 256 per pointer in a block
// for every such access, read with ldy #256-k (#545)
void foldNegOffset(Module& mod);
// a commutative operation whose second operand is the instruction just
// before's result: that operand first (it is still in A/X, #350)
void orderCommutativeOperands(Module& mod);
// const / pure functions of the module, inferred (-fipa-pure-const)
void inferPurity(Module& mod);
// the cold blocks (__unlikely branches) moved to the function's end
// (loop: given, only the loops whose test block it names, #1166)
std::set<std::string> optimizeLoopRotation(Module& mod, const std::function<bool(const Function&)>& on,
                                           const std::function<bool(const Function&, const std::string&)>& loop = nullptr);
// The blocks of a function in __budget(cycles = n) code: the function's
// or a block's (only cycles: code as -O2's, #1166; the innermost budget
// with one limit decides)
std::set<std::string> speedBudgetBlocks(const Function& fn);
void optimizeBlockReorder(Module& mod);
// The blocks (indices) inside a loop of fn: the natural loops of its back
// edges (a branch to a block at or before the branch's, as cc45 lays out
// structured code)
std::set<size_t> loopBlocks(const Function& fn);
// The largest value of each for-loop counter (a constant start, step and
// bound) in each block of its body, where nothing else writes it
std::map<size_t, std::map<uint32_t, int64_t>> forCounterMax(const Function& fn);
bool loopLatchStepsByCarry(const Function& fn, const std::string& head);
// The natural loops of fn by header block (a back edge's target dominates
// its source; a rotated loop's header is its test): the blocks of every back
// edge's loop to that header (#827). Unlike loopBlocks, a block jumping into
// the loop's test from outside is not in it
std::map<size_t, std::set<size_t>> naturalLoops(const Function& fn);

    // Strength reduction: replace expensive ops with cheaper equivalents
    // (MUL by power-of-2 → LSL, DIV_U by power-of-2 → LSR, MOD_U by power-of-2 → AND)
    void optimizeStrengthReduction(Module& mod);
    void optimizeLoopStrengthReduction(Module& mod);
    // a byte array filled with a constant in a counted loop: memset (#1244)
    void optimizeLoopFill(Module& mod);
    // a counted loop's counter alone counted down to 0
    void optimizeLoopCountDown(Module& mod);
    // a byte array's index stepped by a loop-invariant amount: a pointer stepped, tested against &a[K] (#1244)
    void optimizeLoopPointerBound(Module& mod);
    // p[i] in a loop stepping p, i invariant: i's offset added to p before it (#1272)
    void optimizeLoopIndexFold(Module& mod);
    // b[x + j] in a loop, x invariant: (b + x)[j], b + x before the loop (#1338)
    void optimizeAddrElemSplit(Module& mod);
}
