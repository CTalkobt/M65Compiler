#pragma once
// What IRCodeGen generates with besides the IR (#1026, link-time code
// generation's stage B1): cc45's options and the CC45_* switches, in one
// value the caller gives. The code generator reads no environment and keeps
// no state between modules, so it can run in ln45 (several modules, one
// process) as it runs in cc45. cc45 fills it (CodegenStage:
// codegenOptionsFromEnvironment); a field added here goes into the IR record
// with the rest (doc/architecture/link-time-codegen.md, B.4).
#include <cstdint>
#include <map>
#include <set>
#include <string>

struct CodegenOptions {
    // the code's form
    bool relocMode = false;         // relocatable (cc45 -c and the one-step build) or standalone (-S)
    bool zpCall = false;            // the ZP calling convention (-fzpcall)
    bool staticAlloc = false;       // static allocation (SAC)
    bool emitReasons = false;       // -Rcodegen: why each instruction
    bool sacDebug = false;
    uint32_t zpStart = 0x08;
    uint32_t prgBase = 0x2000;
    std::string target = "mega65";  // --target (Target.hpp): the machine, for ln45's code generation too
    bool functionSections = false;  // -ffunction-sections
    bool div1Fix = false;           // -fdiv1-fix (#795)
    bool f32PtrCall = false;        // floats through a pointer as calls (float-copy-call)

    // multiplies as calls of __mul16 / __mul32 (CC45_MUL_CALL: -fmul-call,
    // -Os, -fno-mul-call): -1 outside loops only, 0 never, 1 always, 2 always
    // as -Os's (a __budget(cycles = n) code's as -1, #1166; IRCodeGen::mulCallNow)
    int mulCall = -1;

    // base-page blocks: -fno-zp-locals (CC45_NO_ZP_LOCALS), -fzp-locals-max
    // (CC45_ZP_LOCALS_MAX, -1: the default), ln45's plan (-fzp-plan: "fn"
    // lines, every function planned, and a hash of the file, #1026)
    bool zpLocals = true;
    int zpLocalsMax = -1;
    std::map<std::string, std::set<std::string>> zpPlan;
    uint32_t zpPlanHash = 0;   // (with zpPlan: the plan file's hash; 0: ln45's choice, ProgramFacts, B3)

    bool opmark = false;            // CC45_OPMARK: "; @op" before each IR instruction's code
    bool clobberTrace = false;      // CC45_CLOBBER_TRACE: the clobber rounds' findings on stderr (#607)

    // the code generator's optimizations (OptimizationCatalog's names, from
    // -f / -fno- and the -O level; a function's #pragma cc45 optimize(...)
    // in its IR wins)
    bool zpArgs = true;             // ZpArgs: parameter copy lists (#359)
    bool inlineVars = false;        // InlineVars: variables in instruction operands (#776)
    // __inline_var (#776): honoured whatever InlineVars is (-Os's off), except
    // with -fno-inline-vars given (ASKED_OFF; -Os's own off is not) or at -O0
    enum AskedVars { ASKED_ON, ASKED_OFF, ASKED_O0 };
    AskedVars askedVars = ASKED_ON;
    // (ROTATE_OFF_OS: off as -Os's, which a __budget(cycles = n) function's
    // code leaves for the trial, #1166)
    enum Rotation { ROTATE_OFF, ROTATE_IF_SMALLER, ROTATE_ALWAYS, ROTATE_OFF_OS };
    Rotation loopRotation = ROTATE_OFF;   // LoopRotation (#138): if smaller is the level's, -frotate-loops always
    bool sacSlotSharing = false;    // SacSlotSharing (#324)
    bool frameSlotSharing = false;  // FrameSlotSharing (#65)
    bool floatCopyCall = false;     // FloatCopyCall (#485)
    bool floatCopyCallAlways = false;   // -ffloat-copy-call=always
    // link-time inlining (#1056, LTO stage B7): calls in this object of small
    // functions from other objects are inlined by ln45 when they have at most
    // this many IR instructions (-fmax-inline-ir-size with InlineSmallFunctions,
    // -O2; 0: none). Not used by cc45 itself
    int linkInlineSize = 0;
    // and for the IR passes ln45 then runs on the functions that took inlined
    // code: the catalog names on for this file (-f / -fno- and the -O level),
    // and -fmax-unroll-bytes (or the file's #pragma)
    std::set<std::string> irPassesOn;
    int irUnrollBytes = 128;
    // -Os (#1086): ln45 inlines a function of another object into this one's
    // code only where the code is no larger with it (measured: the object's
    // code generated and assembled both ways). Not used by cc45 itself
    bool linkInlineNoGrow = false;
    // cl45 (no output; the frames read) and -Ralloc (the report in the assembly)
    bool lint = false;
    bool allocReport = false;

    // code-generation steps turned off for comparing code with and without
    // one (the CC45_NO_* switches of cc45.md; not options)
    enum Step : uint32_t {
        LOCAL_DIRECT = 1u << 0, F32EQ = 1u << 1, F32CPZ = 1u << 2, F32LD = 1u << 3,
        MUL_SHAPES = 1u << 4, F32PTR = 1u << 5, SELFREC_SAC = 1u << 6, POOL_PRUNE = 1u << 7,
        LOOP_REGS = 1u << 8, KNOWN_BITS = 1u << 9, ZP_POINTERS = 1u << 10, ZP_PARAMS = 1u << 11,
        CONST_ADDR = 1u << 12, STORECACHE = 1u << 13, INPLACE = 1u << 14,
        TAIL_CALL = 1u << 15,   // a call before the return as jmp (#1122; -fno-tail-call-optimization)
        COALESCE = 1u << 16,    // copy-related temporaries in one pool slot (#1353)
    };
    uint32_t off = 0;
    bool isOff(Step s) const { return (off & s) != 0; }
};
