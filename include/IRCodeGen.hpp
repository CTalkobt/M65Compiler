#pragma once
#include "Target.hpp"
#include "CodegenOptions.hpp"
#include <cstdlib>
#include "IR.hpp"
#include "KnownBits.hpp"
#include "VRegAllocator.hpp"
#include "MachineState.hpp"
#include "O45Types.hpp"
#include "ProgramFacts.hpp"
#include <ostream>
#include <map>
#include <string>
#include <vector>

class IRCodeGen {
public:
    IRCodeGen(std::ostream& out);

    // Generate assembly for the entire module.
    // relocMode: true = .o45 (emit .global/.extern, no startup stub)
    //            false = PRG (emit .org + startup stub)
    // prgBase: load address for PRG mode (default 0x2000), ignored if relocMode=true
    // sacDebugMode: true = emit runtime debug output for SAC AR buffers (function entry/exit, AR addr, param values)
    void generate(const ir::Module& mod, const CodegenOptions& opts);

    // Set the line-to-file mapping from Lexer for proper source file attribution in .loc directives
    void setLineToFileMap(const std::map<int, std::pair<std::string, int>>& map) {
        lineToFileMap_ = map;
    }
    // cppcheck-suppress danglingLifetime
    void setFunctionMap(const std::map<std::string, const ir::Function*>* map) {
        if (map) functionMap_ = *map;
        else functionMap_.clear();
    }

    // Phase 51: Set specialized (constant) parameters for functions
    // Maps function name → parameter index → constant value
    // Used during code generation to skip parameter loading for constant parameters
    void setSpecializedParams(const std::map<std::string, std::map<int, int64_t>>& params) {
        specializedParams_ = params;
    }

    // Phase 51: Check if a function is a zero-alloc leaf
    // Returns true if ALL parameters are constant (no AR needed)
    bool isZeroAllocLeaf(const std::string& funcName, const ir::Function& fn) const;

    // Phase 51: Get constant value for a parameter (if it's specialized)
    bool getParameterConstant(const std::string& funcName, int paramIdx, int64_t& outValue) const {
        auto it = specializedParams_.find(funcName);
        if (it == specializedParams_.end()) return false;
        auto pit = it->second.find(paramIdx);
        if (pit == it->second.end()) return false;
        outValue = pit->second;
        return true;
    }

    // floats through pointers by __f32ldp / __f32stp calls (-ffloat-copy-call, objects only)
    // the float copy loops between places outside the base page as calls of
    // __f32cpy with the addresses after the jsr, when there are enough of them
    // to pay for it (#485)
    // (always: every such copy a call, whatever their count saves: -ffloat-copy-call=always, #1008)
    static std::string callF32Copies(const std::string& text, bool always, const CodegenOptions& opts);

private:
    std::ostream& out_;
    uint32_t zeroPageStart_ = 0x08;

    // Assembly emission helpers
    void emit(const std::string& line, const std::string& reason = "");
    void emitOptimized(const std::string& line, const std::string& reason = "");  // Phase 97.5: emit with .zp suffix
    void emitLabel(const std::string& label);
    void emitComment(const std::string& text);
    void emitBlank();
    void emitStackCleanup(int frameSize);

    // Debug metadata emission
    void emitDebugVar(const std::string& kind, const std::string& scope, const std::string& name,
                      const std::string& type, const std::string& loc);
    std::string debugLocation(const ir::Function& fn, uint32_t vregId);
    std::vector<std::string> pendingDebugVars_;   // a function's .dbg_var lines, until its endproc
    void flushDebugVars();

    // SAC debug output emission (runtime AR buffer debugging)
    void emitSACDebugEnter(const std::string& funcName, int arSize);
    void emitSACDebugExit(const std::string& funcName);

    // Codegen reasoning trace (enabled by -Rcodegen)
    bool emitReasons_ = false;
    // BSS adjacency for SAC blocks (ln45 moves them): inBss_ while the
    // current segment is bss; bssBoundaryClean_ while nothing but a SAC
    // block's trailing pad (or nothing at all) precedes the next BSS item
    bool inBss_ = false;
    bool bssBoundaryClean_ = true;

    // Module-level emission
    void emitStartupStub(const ir::Module& mod);
    void emitGlobals(const ir::Module& mod, bool relocMode);
    // __noescape objects (Issue #301): the segment each is kept in, "code"
    // (an overlay object's: in the overlay) or "far" (used only by __far
    // functions); the others stay in "data"
    std::map<std::string, std::string> noescapeSeg_;
    void placeNoescape(const ir::Module& mod);
    // calls that pass the address of data kept with the code: caller ->
    // callee ("icall" through a pointer) -> the first such call's line, for
    // ln45 to check the callee cannot reach another overlay (cc45.nesc.*)
    std::map<std::pair<std::string, std::string>, int> noescapeCalls_;
    void emitStrings(const ir::Module& mod);
    void emitFunction(const ir::Function& fn, bool relocMode, bool isMainWithZPSave = false);
    // emitFunction, then the stores to vreg pool registers the function never
    // reads removed (pruneDeadPoolStores)
    void emitFunctionPruned(const ir::Function& fn, bool relocMode, bool nestedInModule);
    static std::string pruneDeadPoolStores(const std::string& text, int poolEnd = 0x80);
    // a load of X right before a ZP-convention call (X is not an argument):
    // removed (Issue #296); the calls are marked by a comment line
    static constexpr const char* kXFreeCall = "(X is not an argument of the next call)";
    static std::string pruneDeadLdx(const std::string& text);
    // the flags of a dropped load restored at a label, when the code there
    // sets them before reading them (Issue #297)
    static constexpr const char* kFlagRestore = "(N/Z of a dropped load, for the code at the label)";
    static std::string pruneDeadFlagRestores(const std::string& text);
    void emitInst(const ir::Inst& inst);
    void emitInstBody(const ir::Inst& inst);

    // Check if frame-relative addressing is used after the current instruction
    bool frameAddrUsedAfterCall() const;

    // vReg frame slot management (per-function)
    std::map<uint32_t, int> vregOffset_;  // vregId → frame offset
    std::map<std::string, std::map<uint32_t, int>> frameOffsetsByFn_;  // function -> vreg -> frame offset
    std::map<uint32_t, ir::Type> vregType_; // vregId → type
    int frameSize_ = 0;
    int labelCounter_ = 0;
    // __budget (#773): the loops' bounds, .loopbound N, "@label", emitted at
    // the function's end (no line between a loop's label and its code, and
    // the label's name a string, no reference to it: ca45's optimizer is left
    // as it was); the block whose label is being emitted
    std::vector<std::string> loopBounds_;
    std::string curBlockLabel_;

    void resetFrame();

    // ZP allocator for frame address tracking
    struct ZPReg { bool inUse = false; };
    std::vector<ZPReg> zpRegs_;
    // Zero-page layout (the program owns its whole relocated base page):
    //   $06-$07 static chain, $08-$0F scratch, $10-$2F ZP parameters / stack-call
    //   argument staging, $30-$7F vreg pool, $80-$F1 base-page blocks and
    //   __zp variables, $F2-$F5 32-bit temp, $F6-$FC library temps, $FD-$FE
    //   frame pointer
    static constexpr int ZP_POOL_START = 0x30;
    // functions' own base-page blocks (.zar): written at $80, placed by ln45
    // above the part of the pool the program uses
    // (the target's: include/Target.hpp, set by generate)
    int ZAR_START = 0x80, ZAR_END = 0xF2;
    static constexpr int ZAR_MAX = 16;
    int ZP_POOL_SLOTS = (0x80 - 0x30) / 2;
    int ZP_TEMP32 = 0xF2;
    int ZP_LIBTEMP = 0xF6;
    uint32_t zeroPageAvail_ = 248;  // Available ZP space (usually $08-$FF)
    int frameAddrZPIndex_ = -1;  // allocated ZP index for frame address (2 bytes), -1 if not allocated
    bool frameAddrCacheValid_ = true;  // Frame pointer cache valid flag (invalidated after function calls)

    int allocateZP(int size);
    void freeZP(int index, int size);
    std::string zpAddr(int index) const;  // Return ZP address string like "$08"
    void loadFrameAddr(int offset = 0);  // Load frame address into A:X, using cache if available

    // Describe a vReg for codegen reasoning comments
    std::string vregDesc(uint32_t vregId);
    // Load a vReg value into A (I8) or A:X (I16) or A:X:Y:Z (I32)
    void loadVreg(uint32_t vregId);
    // Load only A from an I8 vReg (no ldx #0 zero-extension). Falls back to loadVreg for non-I8.
    void loadVregA(uint32_t vregId);
    // Store from A / A:X / A:X:Y:Z into a vReg frame slot
    void storeVreg(uint32_t vregId);
    // Load any operand into A:X
    void loadOperand(const ir::Operand& op);
    // Load only A from an operand (I8 only, no ldx #0)
    void loadOperandA(const ir::Operand& op);
    // Get a memory operand string for src2 in binary ops (for simulated ops like add.16)
    // Returns "#imm" for immediates, "$ZZ" for ZP vRegs, "symbol, s" for frame vRegs.
    // If the vReg is in A:X, spills it to __zp_scratch first and returns the ZP addr.
    std::string widenMemOperand(const ir::Operand& op, const std::string& mem, int nb);
    std::string src2MemOperand(const ir::Operand& op);

    // Emit inline address calculation: result = base + index*stride
    // Result is returned in A:X and optionally stored to destZP (if non-empty)
    // baseStr can be "#symbol" (immediate) or memory operand
    // indexOp is the array index (can be immediate, operand, or vReg)
    // destZP is optional destination ZP address (e.g., "__zp_scratch"); if empty, result stays in A:X
    // a byte of a global array at a 16-bit index: __zp_scratch = the base's
    // low byte, its high byte plus the index's; Y the index's low byte (#1244)
    bool emitElemHiY(const ir::Operand& base, const ir::Operand& index, int stride, int elemOffset);
    void emitArrayElemAddr(const std::string& baseStr, const ir::Operand& indexOp, int stride,
                           const std::string& destZP = "");


    // Bug #3 fix: Allocate register variables to zero page
    // Called during emitFunction to ensure register variables get ZP allocation
    // even though prescanFunction is skipped (to avoid Bug #179 frame conflicts)
    void allocateRegisterVariablesZP(const ir::Function& fn);

    // String pool
    std::map<std::string, std::string> stringPool_;
    int stringCount_ = 0;

    // Current function metadata
    std::string currentFunctionName_;  // name of function being emitted
    bool currentFunctionUseSAC_ = false;  // whether current function uses SAC
    bool relocMode_ = false;
    // What __zp_scratch holds after a fused element load: base + offset +
    // index*stride (the next load of the same array and index reuses it)
    struct ElemCache { bool valid = false; std::string base; uint32_t index = 0; int stride = 0; int offset = 0; };
    ElemCache elemCache_;
    bool elemCacheSurvives(const ir::Inst& inst);
    int elemAddrFromCache(const ir::Inst& inst);
    // set by emit() when a line names __zp_scratch or calls: a compare or
    // branch that emitted none keeps elemCache_
    bool scratchTouched_ = false;
    // branch-target references per label of the current function (the
    // cache carries into a block only from its single conditional branch)
    std::map<std::string, int> labelRefs_;
    int skipBlocks_ = 0;   // blocks emitted with the one before (emitPtrWalkLoop)
    // Push a 16-bit value with PHW #, which stores its operand's high byte
    // at SP+1: the bytes swapped, so the stack holds it little-endian (as
    // push .ax); a symbol's address as the opcode and >sym, <sym
    void pushWordConst(int v);
    // A global array's address as an immediate operand, plus a constant
    // offset (an element access folded by foldElemIndexOffset)
    std::string globalBase(const ir::Operand& base, int offset);
    void copyTemp32ToScratch2();
    void pushWordAddr(const std::string& sym);
    std::set<uint32_t> regVregs_;   // the function's register variables (declared, and a leaf's pointer locals)
    // -ffunction-sections: each variable, string and SAC block is a .split
    // section too (ca45 makes each function one), so ln45 can drop them
    bool functionSections_ = false;
    bool div1Fix_ = false;
    std::string textSeg_ = "code";     // the text segment of the function being emitted ("far": __far)
    void emitSplit(const std::string& name) {
        if (functionSections_ && relocMode_) emit(".split \"" + name + "\"");
    }
    bool zpCallMode_ = false;
    bool staticAllocMode_ = false;  // -fstaticalloc (SAC)
    bool sacDebugMode_ = false;  // -fsac-debug (emit runtime debug output for SAC)
    bool useStackParams_ = false;  // frame pointer setup required for current function

    // Frame management
    int localFrameSize_ = 0;
    // Emit `op` (lda/sta) on byte `i` of a 5-byte F32 vreg wherever it lives
    void emitF32Byte(const std::string& op, uint32_t vregId, int i);
    // Absolute base (ZP "$xx" or SAC symbol) of an F32 vreg; false if it lives in a stack frame
    bool f32AbsBase(uint32_t vregId, std::string& base);
    std::string sacSymbol(uint32_t vregId) const;
    CodegenOptions opts_;   // (generate's: #1026, no state outside them)
    const std::map<std::string, std::set<std::string>>& zpPlan() const { return opts_.zpPlan; }
    // Byte k of an operand as an instruction operand that needs no code
    // first (#imm, a constant vreg, ZP, a SAC symbol); "" when it has none
    std::string directByte(const ir::Operand& op, int k) const;
    bool directTest(const ir::Operand& op) const;
    // A vreg's own storage as an absolute/ZP base ("$30", "_f__local_3"); ""
    // for registers and stack frames
    std::string directBase(uint32_t vregId) const;
    // 5-byte copy between absolute locations as a Y-indexed loop (the assembler
    // optimizer mis-tracks unrolled absolute copies)
    void emitF32CopyAbs(const std::string& src, const std::string& dst);
    // Copy between an F32 vreg and an absolute location, either direction
    void emitF32VregToAbs(uint32_t vregId, const std::string& dst);
    void emitF32AbsToVreg(const std::string& src, uint32_t vregId);
    bool savedCallerFP_ = false;  // prologue pushed the caller's $FD/$FE
    // the software stack (softStack) and arguments on page 1 (a variadic
    // function with a frame): the frame offset of 2 bytes past the frame
    // holding the first argument's address (-1: none)
    int softArgSlot_ = -1;
    std::map<uint32_t, int> vregSizes_; // override sizes for array vRegs

    // Register allocator
    VRegAllocator alloc_;
    int currentInstIdx_ = 0;  // tracks position during emission

    // Track which vRegs are direct local slots (from params/VariableDeclaration)
    // vs computed addresses (from LOAD/ADDR_*). STORE to a slot = direct write.
    // STORE to a non-slot = indirect write through pointer.
    std::set<uint32_t> localSlotVregs_;

    // Track which vRegs are function parameters (for SAC parameter addressing)
    // Parameters always use FP-relative addressing, never AR-relative
    std::set<uint32_t> parameterVregs_;

    // Track vregs defined by CONST instructions (for direct-address store optimization)
    // Phase 1: Keep for backward compatibility; paralleled by MachineState tracking
    std::map<uint32_t, int64_t> vregConstVal_;
    // CONST vregs only used as STORE addresses — skip emission and frame allocation
    std::set<uint32_t> suppressedVregs_;
    std::set<uint32_t> multiDefVregs_;  // vregs with more than one definition (never constants)
    std::map<uint32_t, long> indexBound_;  // values never negative: an upper bound (#1173)
    bool indexNoWrap(uint32_t vreg, int stride) const;
    // (hasIdx: + idx * scale, idx a for-loop counter whose largest value
    // keeps the access within (p),255: Y = idx * scale + offset)
    // (idx2 / scale2: a second index, the row of a 2D element reached
    // through a pointer, (*p)[j][i]: Y = (j * scale2 + i * scale) + offset)
    struct FoldedAddr { uint32_t base; int offset; bool hasIdx = false; uint32_t idx = 0; int scale = 1;
                        uint32_t idx2 = 0; int scale2 = 0; };
    // The row addresses of such folds (addr_elem p, j, scale2): not emitted,
    // their one use the folded element's
    std::set<uint32_t> chainSkip_;
    // x & C (16/32-bit, C's bits in one byte k) used only by the next
    // == / != 0 in its block: not computed; the compare tests byte k of x
    // with and #C>>8k (CRC32's crc & 0x80000000, #1345)
    struct ByteTest { ir::Operand x; int k; int mask; };
    std::map<uint32_t, ByteTest> byteTests_;
    std::map<uint32_t, FoldedAddr> foldedAddrs_;  // vreg = base + offset, used only as load/store address
    // An element address of a global used only as load/store addresses, its
    // index in the base page (#318): each access is base+off,y (Y = the
    // index: a byte one, or index * stride in an array of at most 256 bytes)
    // (inlinePtr, #776: base a pointer kept in the address of each access,
    // lda $nnnn,y, the address stored there on entry: inlineSites_)
    struct ElemY { ir::Operand base; int elemOffset; ir::Operand index; int stride; bool inlinePtr = false; };
    std::map<uint32_t, ElemY> elemAbsY_;
    std::set<uint32_t> zextSkip_;   // ZEXTs whose one use is such an index (not emitted)
    // Variables in instruction operands (#776): each access through a pointer
    // kept in its address, its label (lda.abs $0000,y after it); the pointer
    // each label's address is stored from on entry, in order
    std::map<const ir::Inst*, std::string> inlineSites_;
    std::vector<std::pair<ir::Operand, std::string>> inlineSetup_;
    bool inlineVarsHere(const ir::Function& fn);
    // why the function's code cannot keep variables in instruction operands
    // ("": it can); and why it cannot keep its __inline_var ones (the options
    // too: -O0, -fno-inline-vars)
    std::string inlineVarsWhyNot(const ir::Function& fn) const;
    std::string askedVarsWhyNot(const ir::Function& fn) const;
    // an __inline_var not kept in instruction operands: the warning, at its
    // declaration (once each: asmWarnings_)
    void askedVarWarning(const ir::Function& fn, uint32_t vreg, const std::string& why);
    std::vector<std::string> asmWarnings_;
    std::set<std::string> asmWarned_;
    std::string elemYOperand(const ElemY& e);   // Y set, the operand (name+off)
    std::map<uint32_t, ir::Operand> truncAlias_;
    // #1132: a byte TRUNC of (sym & 255) or (sym >> 8), sym an address:
    // the TRUNC loads #<sym / #>sym; the AND / SHR (its one use) is not emitted
    std::map<uint32_t, std::string> addrByte_;
    std::set<uint32_t> addrByteSkip_;
    // #1244: t = a + b used only by t < a (or t < b), the add's carry: the
    // compare (its dest the key) adds the low and high bytes and leaves C,
    // the add (addCarrySkip_) not emitted
    struct AddCarry { ir::Operand a, b; };
    std::map<uint32_t, AddCarry> addCarry_;
    std::map<uint32_t, uint32_t> addCarrySkip_;   // the add's dest -> its compare's
    std::string addCarryByte(const ir::Operand& op, int k);
    // (u8)(x >> 8k), x a variable read where it is kept (its shift's one use
    // the TRUNC just after): lda x+k, the shift not emitted
    std::map<uint32_t, std::pair<ir::Operand, int>> varByte_;   // TRUNC dest -> (x, k)
    std::map<uint32_t, uint32_t> varByteSkip_;                  // shift dest -> TRUNC dest
    // A byte ZEXT used once by a 16-bit add/sub, and/xor or compare: not
    // emitted; the use reads the byte where it lives and 0 above it
    std::map<uint32_t, ir::Operand> zextAlias_;
    // a byte or int widened to a long only to be shifted left by a constant
    // next (#550): the ZEXT not emitted, the SHL builds the result's bytes
    // in its destination from the source's (zext32Shl_: ZEXT dest -> source)
    std::map<uint32_t, ir::Operand> zext32Shl_;
    // a ZEXT to 32 bits whose one use is a multiply by a byte constant right
    // after it (#585): __mul16y32 takes the source in A/X (ZEXT dest -> source)
    std::map<uint32_t, ir::Operand> zext32Mul_;
    // 32-bit constants added to a value in Q (adcq has no immediate form):
    // value -> label, one per file, in the data segment after the functions
    std::map<uint32_t, std::string> q32Lits_;
    // a 32-bit value just computed in Q (inst's, not stored yet) and a
    // constant added to it next, its one use: clc; adcq <constant>, the sum
    // stored; false: nothing emitted
    bool addConstInQ(const ir::Inst& inst);
    // the bits of the function's values known to be 0 (#350; #348's
    // zero-extended longs among them): byte-wise operations, no carries
    // where none can happen
    ir::KnownBits kb_;
    // A long loaded from a global whose one use is the next instruction (an
    // add, sub, compare or store): the load is not emitted, the use reads
    // the global (loadVreg, directBase, src2MemOperand)
    std::map<uint32_t, std::string> globalLoadAlias_;
    // A call's argument computed where the call wants it: the vreg kept in
    // its parameter slot ($10-$2F), not copied there (findArgTargets)
    std::map<uint32_t, int> argTargets_;
    void findArgTargets(const ir::Function& fn);
    // A value computed for its one use, a store into a local with a ZP home
    // (zarVregs_): kept in that home, the store not emitted
    std::map<uint32_t, int> storeTargets_;
    void findStoreTargets(const ir::Function& fn);
    // The same for a long kept in a leaf function's register pool (regVregs_,
    // #1242): the temporary -> the local, the allocator giving it the local's
    // bytes (VRegAllocator::setHomeShareVregs), its store not emitted
    std::map<uint32_t, uint32_t> poolTargets_;
    std::set<const ir::Inst*> carryShiftSkip_;   // shifts emitted early for an and #1's carry (#1345)
    void findPoolTargets(const ir::Function& fn);
    // a long shifted by 1-3 on its own base-page bytes: aslq / lsrq / asrq $xx
    // there, Q not loaded (#1242); false: not that case, nothing emitted
    bool emitQShiftInPlace(const ir::Inst& inst, const char* qmn);
    bool emitWShiftInPlace(const ir::Inst& inst);
    bool emitWShiftXorInPlace(const ir::Inst& inst);
    bool emitByteHiMergeInPlace(const ir::Inst& inst, bool check = false);
    std::set<std::string> plainExterns_;    // imported data not on the base page
    std::set<std::string> volatileGlobals_; // globals declared volatile (mod.volatileGlobals)
    // Values put together from bytes of others (a | b << 8 | (long)c << 16):
    // the OR at the root loads each byte from where it lives; the ZEXT /
    // SHL / SHR / AND / TRUNC / OR in between are not emitted
    struct ByteSrc { int kind = 0; uint32_t vreg = 0; int byte = 0; };  // 0 zero, 1 a byte of vreg, 2 constant byte
    struct ByteJoin { std::vector<ByteSrc> bytes; std::set<uint32_t> nodes; };
    std::map<uint32_t, ByteJoin> byteJoins_;     // root dest vreg
    std::set<uint32_t> byteJoinSkip_;            // nodes not emitted
    std::map<uint32_t, ByteJoin> findByteJoins(const ir::Function& fn) const;
    std::map<uint32_t, int> zpParams_;   // parameters used in the ZP parameter block (a leaf function)
    std::map<uint32_t, int> zarVregs_;   // variables in the function's own base-page block
    // the block's locals never live together share its bytes (#65): each
    // shared one -> the others at its bytes (the -Ralloc report)
    std::map<uint32_t, std::vector<uint32_t>> zarShared_;
    void shareZarBlock(const ir::Function& fn);
    std::map<uint32_t, uint32_t> storeTargetOwner_;   // findStoreTargets: the temporary -> the local stored to
    // #657: in a static-allocation function a local has a fixed address, so a
    // load or store through &local + c (a member of a local struct, an
    // element of a local array at a constant index) is one of <symbol>+c,
    // not of a pointer built first. localDirect_: the address vreg and that
    // operand; localDirectSkip_: the addr_local / add that then compute
    // nothing anyone reads
    std::map<uint32_t, std::string> localDirect_;
    std::set<uint32_t> localDirectSkip_;
    void findLocalDirect(const ir::Function& fn);
    int zarSize_ = 0;
    int zarPlanLimit_ = ZAR_END - ZAR_START;   // a planned block's bytes (below the file's __zp variables)  // byte TRUNC stored as is: the STORE reads its source's low byte
    std::string foldedPtr(uint32_t addrVreg, const std::string& scratch, int& yOff);
    void foldedY(uint32_t addrVreg, int n);   // Y = the folded address's offset n (its index's * scale + n)

    // Track which functions use SAC (Static Allocation Convention)
    // Used to emit .global declarations for __ar symbols in preamble
    std::set<std::string> sacFunctions_;
    std::set<std::string> recursiveFunctions_;  // on a call cycle within the module
    // functions whose only cycle is a direct call of themselves, kept in static
    // allocation: the static bytes live across each self-call pushed before
    // it and pulled after (#1013)
    std::set<std::string> selfRecSac_;
    std::map<uint32_t, std::pair<int, int>> sacOff_;   // a SAC function's slots: offset in <fn>__ar, size
    // (#1013 step 2) the locals whose address a self-call is given: the call
    // gets a second buffer of each (copied in before, back after; saved around
    // every self-call), function -> locals; and where the buffers are
    std::map<std::string, std::set<uint32_t>> selfRecBuf_;
    std::map<uint32_t, std::pair<int, int>> srtOff_;    // local -> its buffer's offset in <fn>__ar, size
    std::map<uint32_t, uint32_t> selfAddrOf_;           // an ADDR_LOCAL's vreg -> the local
    bool inSelfCall_ = false;          // (emitting a self-call wrapped in the saves)
    bool emitSelfCall(const ir::Inst& inst);
    // #pragma weak functions (not methods): the link may replace the body, so
    // a call from this unit is an ordinary call to it, as from another (#357)
    std::set<std::string> weakDefaults_;
    int dataAlign_ = 1, bssAlign_ = 1;  // largest .align emitted in data / bss
    int textAlign_ = 1;                 // largest function alignment
    static std::string stringDirective(const std::string& value, const std::string& escMask, int encoding);

    // Track parameter names for each function (for SAC naming consistency)
    // Maps function name → vector of parameter names
    std::map<std::string, std::vector<std::string>> functionParameterNames_;
    // a static ZP-convention function's parameters its body never reads: a
    // direct call leaves their slots unwritten (#841)
    std::map<std::string, std::vector<bool>> unreadParams_;
    std::map<std::string, std::vector<ir::Type>> functionParameterTypes_;  // (same unit)
    std::set<std::string> emittedLabelRefs_;  // @labels named by the emitted code (this function)
    int skipInsts_ = 0;                      // instructions emitted with the one before (g += c)
    // a load of a __zp byte whose uses are all one-bit tests of a branch, in
    // a function that leaves the byte alone: not emitted, the tests bbs on
    // the byte (vreg -> the global)
    std::map<uint32_t, std::string> zpBitAlias_;
    bool skipBrIndirect_ = false;            // the next BR_INDIRECT was emitted as jmp (table,x)
    std::set<std::string> smallGlobals_;      // globals of at most 256 bytes (not __zp/__far)
    // An element of a small global array: Y = index * stride (a byte offset
    // fits), returns the operand "name+off" for name+off,y (false: not small)
    bool arrayYOk(const ir::Operand& base, const ir::Operand& index, int stride, int elemOffset, int elemSize) const;
    bool zpPtrByteIndex(const ir::Operand& base, const ir::Operand& index, int stride, int elemOffset,
                        std::string& zp) const;
    bool ptrByteY(const ir::Operand& base, const ir::Operand& index, int stride, int elemOffset,
                  std::string& operand) const;
    bool smallArrayY(const ir::Operand& base, const ir::Operand& index, int stride, int elemOffset,
                     int elemSize, std::string& operand);

    // SAC constant parameter optimization: track which parameters always receive the same constant
    // Maps function_name → parameter_index → constant_value (optional)
    // If a parameter has an entry, all call sites pass that constant; -1 means no constant
    struct ConstParamInfo {
        bool isConstant = false;
        int64_t value = 0;
    };
    std::map<std::string, std::map<int, ConstParamInfo>> sacConstParams_;

    // SAC leaf function optimization: functions that don't call any other functions
    // Leaf functions can use simpler SAC code (no need for recursive AR setup)
    // Maps function_name → is_leaf (true if function makes no CALL/CALL_VOID instructions)
    std::set<std::string> leafFunctions_;

    // SAC zero-alloc leaf functions: leaf functions with only constant params and no locals
    // These skip AR allocation entirely for maximum code reduction (4-12 bytes per function)
    // Maps function_name → has_no_alloc_needed
    std::set<std::string> zeroAllocLeaves_;

    // Analyze function calls to detect constant parameters (pre-pass before code generation)
    void analyzeConstantParameters(const ir::Module& mod);

    // Detect which functions are leaves (don't call other functions)
    void detectLeafFunctions(const ir::Module& mod);

    // Detect zero-alloc leaves (leaf + no locals + all constant params)
    void detectZeroAllocLeaves(const ir::Function& fn);

    // Phase 78: SMC (Self-Modifying Code) parameter optimization
    // Track parameter access patterns to embed parameters in instruction immediates
    std::map<std::string, std::map<int, O45SACParam>> functionSMCMetadata_;  // funcName → paramID → metadata
    uint32_t currentInstructionOffset_ = 0;  // Byte offset during code generation
    std::vector<std::string> currentFunctionParams_;  // Current function's parameter names
    bool trackSMCOffsetsEnabled_ = false;  // Enable SMC offset tracking for current function

    // Helper to record a parameter access for SMC analysis
    void recordParameterAccess(int paramID, uint32_t accessSize) {
        if (!trackSMCOffsetsEnabled_) return;
        if (paramID < 0 || paramID >= (int)currentFunctionParams_.size()) return;

        auto& metadata = functionSMCMetadata_[currentFunctionName_][paramID];
        metadata.accessCount++;
        metadata.accessOffsets.push_back(currentInstructionOffset_);
        if (accessSize > 0 && accessSize <= 4) {
            metadata.accessSizes.push_back((uint8_t)accessSize);
        }
    }

    // Phase 1: MachineState-based helpers for constant queries
    // Returns true if a vreg's value is a known constant and optionally retrieves it
    bool vregIsConst(uint32_t vregId, int64_t* outVal = nullptr) const;
    // Track which register holds a vreg's value (if it's a constant or in a register)
    RegId findVregInRegister(uint32_t vregId) const;
    // Update MachineState when a constant is loaded into a register
    void updateMachineStateForLoad(uint32_t vregId, RegId destReg);

    // Phase 2: MachineState-based helpers for memory queries
    // Returns true if a ZP location holds a known constant
    bool zpIsConst(uint8_t addr, int64_t* outVal = nullptr) const;
    // Returns true if a stack offset holds a known constant
    bool stackIsConst(uint8_t offset, int64_t* outVal = nullptr) const;
    // Returns true if an absolute address holds a known constant
    bool absMemIsConst(uint16_t addr, int64_t* outVal = nullptr) const;
    // Update MachineState after loading from a ZP location
    void updateZPFromLoad(uint8_t addr, RegId destReg);
    // Update MachineState after loading from a stack offset
    void updateStackFromLoad(uint8_t offset, RegId destReg);
    // Check if a register already holds a specific ZP value
    bool regHoldsZPValue(RegId r, uint8_t zpAddr) const;

    // Phase 3: MachineState-based helpers for range queries
    // Returns true if a vreg is known to be within [lo..hi]
    bool vregInRange(uint32_t vregId, int64_t lo, int64_t hi) const;
    // Returns true if a ZP location is known to be within [lo..hi]
    bool zpInRange(uint8_t addr, int64_t lo, int64_t hi) const;
    // Check if a comparison instruction is redundant given a known value
    // outAlwaysTrue: set to true if condition is always true, false if always false
    bool compareCanBeEliminated(const ir::Inst& cmp, int64_t val, bool& outAlwaysTrue) const;
    // Update range after CONST emission (exact constant = range [val,val])
    void updateRangeFromConstant(uint32_t vregId, int64_t val);
    // Update range from detected loop bounds
    void updateRangeFromLoop(uint32_t vregId, int64_t lo, int64_t hi);

    // Phase 4: Register capability tracking for smart register selection
    // Query if a register can perform a specific operation
    bool registerCanDoALU(RegId r) const;
    // Query if a register can be incremented/decremented
    bool registerCanIncrement(RegId r) const;
    // Query if a register can do shift operations
    bool registerCanShift(RegId r) const;
    // Get priority score for register (higher = prefer when equal cost)
    int getRegisterPriority(RegId r) const;

    // Phase 5: Memory operation optimization helpers
    // Check if a memory location can be directly incremented (inc $addr instead of load/inc/store)
    bool memLocationCanDirectIncrement(uint32_t vregId) const;
    // Check if a memory location can be directly shifted (asl $addr instead of load/asl/store)
    bool memLocationCanDirectShift(uint32_t vregId) const;

    // Phase 5a: Smart register selection and memory operation infrastructure
    // Select best register to load a value based on next operation's requirements
    RegId selectLoadDestinationReg(uint32_t vregId, ir::Type type);
    // Find best register given next operation type (ALU/shift/inc/etc)
    RegId findBestRegisterForLoad(uint32_t vregId, ir::Type type, const ir::Inst* nextOp);
    // Check if direct inc/dec is safe and beneficial
    bool canUseDirectMemIncrement(uint32_t vregId) const;
    // Check if direct shift is safe and beneficial
    bool canUseDirectMemShift(uint32_t vregId, ir::Op shiftOp) const;
    // Cost-benefit: should we prefer direct memory operation?
    bool shouldPreferMemoryOp(uint32_t vregId, ir::Op opType) const;
    // Check if a register can perform a given operation
    bool canRegPerformOp(RegId r, ir::Op op) const;
    // Get register selection priority (lower = prefer)
    int getRegisterSelectPriority(RegId r) const;
    // Emit direct memory increment: inc/dec at vReg location
    void emitDirectMemIncrement(uint32_t vregId, ir::Op opType);
    // Emit direct memory shift: asl/lsr/etc at vReg location
    void emitDirectMemShift(uint32_t vregId, ir::Op shiftOp);
    // Update MachineState after direct memory operation
    void updateMachineStateAfterMemOp(uint32_t vregId);
    // Record which register holds a vreg's value (for store forwarding)
    void recordVregInRegister(uint32_t vregId, RegId reg);
    // Clear register tracking when clobbered
    void clearRegTracking(RegId reg);

    // Source location tracking for .loc directives
    int lastLocLine_ = -1;
public:
    // the source line code was last generated for (an error's place: cc45cg::Error)
    int lastLocLine() const { return lastLocLine_; }
    const std::string& lastLocFile() const { return lastLocFile_; }
private:
    std::string lastLocFile_;
    std::string sourceFile_; // module source file for function declaration .loc
    std::map<int, std::pair<std::string, int>> lineToFileMap_; // Maps abs line to (filename, lineOffset)
    std::map<std::string, const ir::Function*> functionMap_;
    MachineState ms_;        // register/flag value tracking for codegen optimizations

    // Store-then-load cache: storeVreg leaves the value in A (and X); a load
    // of the same vreg emitted right after it (no instruction in between) is
    // dropped, as far as the registers and the N/Z flags stay as the load
    // would leave them. emitSeq_ counts emitted instructions and labels;
    // flagReg_ is the register the N/Z flags reflect ('A', 'X', 'Y', 'Z' or 0).
    uint64_t emitSeq_ = 0;
    // after a far store of bytes from where they are (#1128): its pointer's
    // base-page bytes, what A and Z hold, valid while emitSeq_ == farSeq_
    // (the next far store right after it: lda of the same byte not again,
    // Z stepped by inz)
    uint64_t farSeq_ = ~0ull;
    std::string farBp_, farA_;
    int farZ_ = -1;
    // the last "jsr <address>" emitted: where it starts in out_ and emitSeq_
    // after it; a return with nothing emitted since makes it a jmp when the
    // function's return is a plain rts (plainReturn_; #1122)
    std::streampos jsrPos_ = -1;
    uint64_t jsrSeq_ = ~0ull;
    bool plainReturn_ = false;
    // __carry (#770): the function's returns set the carry themselves (no
    // epilogue code after them: carryInRet_), else A holds the result through
    // the epilogue and a cmp #1 before its rts sets it. carryPending_: the
    // vreg (+1) whose value the carry already is, for the return that follows
    bool carryInRet_ = false;
    uint32_t carryPending_ = 0;
    // a __carry call's result (vreg + 1) only compared with 0 by the next
    // instruction, itself branched on or returned: the compare reads C (#770)
    uint32_t carryCmp_ = 0;
    int vregUseCount(uint32_t v) const;
    // a direct call of a __carry function (#770)
    bool callsCarry(const ir::Inst& inst) const;
    // the instruction after inst (NOPs skipped) is a return of inst's result,
    // its only use, in a function whose returns set the carry (#770)
    bool nextReturnsCarry(const ir::Inst& inst) const;
    bool tailJump();
    // the operand of the last "sta" and emitSeq_ after it: an "lda" of it
    // right after is not emitted, A holds it (#1121)
    std::string staOperand_;
    uint64_t staSeq_ = ~0ull;
    // #485: the places known to hold the same float as each other (5-byte
    // copies only), valid while emitSeq_ == f32EqSeq_ (nothing emitted since
    // the last copy but directives, comments and a label only the block before
    // reaches); a copy between two of them is left out
    std::set<std::string> f32Eq_;
    uint64_t f32EqSeq_ = ~0ull;
    char flagReg_ = 0;
    struct StoreCache { uint32_t vreg = UINT32_MAX; uint64_t seq = ~0ULL; bool xValid = true; } storeCache_;  // xValid: X holds the high byte (stored with stx)
    // A:X = A:X * c (16 bits) by shifts and adds when that is no bigger than
    // the hardware multiplier's 24 bytes (xZero: X is known 0, a byte value);
    // false: the caller multiplies
    bool emitMulAXConst(long c, bool xZero, const std::string& why, int limit = 22);
    // ir::forCounterMax of the function being emitted: a for-loop counter's
    // largest value in each block (a byte counter times a stride kept a byte)
    std::map<size_t, std::map<uint32_t, int64_t>> counterMax_;
    bool justStored(uint32_t vregId) const { return !opts_.isOff(CodegenOptions::STORECACHE) && storeCache_.vreg == vregId && storeCache_.seq == emitSeq_; }
    // A dropped load would have set N/Z from this register ('A' or 'X'): a
    // conditional branch or a label (fall through) gets ora #0 / inx+dex first
    char staleFlags_ = 0;
    void restoreFlags();
    void noteEmitted(const std::string& line);
    void storeVregEmit(uint32_t vregId);

    // Phase 97.5: Track which symbols are in __zp address space
    // Maps symbol name → addressSpace (1 for __zp, 0 for normal)
    std::map<std::string, int> symbolAddressSpace_;

    // __zp globals (relocatable output): ln45 places them in the program's
    // base page. Each has a placeholder base-page address in this module
    // (above the functions' .zar blocks); ca45 .zpsym relocates operands in
    // its range against the variable's symbol (zpLink_: a static one's is
    // file-unique)
    struct ZpPlace { int addr = 0, size = 0; };
    std::map<std::string, ZpPlace> zpPlace_;
    std::map<std::string, std::string> zpLink_;
    void placeZpGlobals(const ir::Module& mod);
    std::string zpLinkName(const std::string& name) const {
        auto it = zpLink_.find(name);
        return it == zpLink_.end() ? name : it->second;
    }
    // __section variables (Issue #70): no storage here; ln45 places each
    // object's part of a section and defines the symbols. sectPlace_: the
    // variable's section and offset in this object's part; sectLink_: a
    // static one's file-unique symbol
    struct SectPlace { std::string section; int offset = 0, size = 0; };
    std::map<std::string, SectPlace> sectPlace_;
    std::map<std::string, std::string> sectLink_;
    std::map<std::string, int> sectSize_;            // this object's bytes of each section
    void placeSections(const ir::Module& mod);
    std::string sectLinkName(const std::string& name) const {
        auto it = sectLink_.find(name);
        return it == sectLink_.end() ? name : it->second;
    }
    std::string rewriteSectNames(const std::string& line) const;
    // a line with __zp globals' names as base-page operands replaced by
    // their placeholders (and a static one's name by its symbol elsewhere)
    std::string rewriteZpOperands(const std::string& line) const;

    // Value-role tracking: which register holds each byte of the current
    // multi-byte value being constructed. Set by CONST/load/ALU emitters,
    // read by storeVreg to pick the right frame store op (stax.fp vs staz.fp).
    static constexpr int8_t VB_NONE = -1;
    int8_t valueByte_[4] = { VB_NONE, VB_NONE, VB_NONE, VB_NONE };
    void clearValueRoles() { valueByte_[0] = valueByte_[1] = valueByte_[2] = valueByte_[3] = VB_NONE; }

    // Store-forwarding: track which vreg's result is currently live in A:X
    // from the most recent instruction. -1 = unknown/not in AX.
    int32_t resultInAX_ = -1;

    // Phase 5a: Track which vreg's value each register holds (for store forwarding)
    // regHoldsVreg_[r] = vregId (-1 if unknown/multiple/clobbered)
    // Indexed by RegId: 0=A, 1=X, 2=Y, 3=Z, 4=SP
    int32_t regHoldsVreg_[5] = {-1, -1, -1, -1, -1};

    // Next block label for no-op branch elimination
    std::string nextBlockLabel_;

    // Track last CMP instruction for fused compare-and-branch
    struct LastCmp {
        ir::Op op = ir::Op::NOP;
        uint32_t destVreg = 0;
        bool valid = false;
        // For BBS/BBR single-bit branch optimization
        std::string bbsZpAddr;  // non-empty = use BBS/BBR instead of flags
        int bbsBitN = -1;       // bit number (0-7)
        bool bbsClear = false;  // true when the bit is clear (bbr), not set
        // a branch on a flag (#820): 'N' (bmi / bpl) or 'V' (bvs / bvc), true
        // when it is set (flagSet) or clear; 0 = the op's carry / zero branch
        char flagBranch = 0;
        bool flagSet = true;
    } lastCmp_;
    // the instruction after inst (NOPs, which emit nothing, skipped) is a
    // BR_COND on inst's result: the flags inst leaves can be branched on
    bool nextBranchesOn(const ir::Inst& inst) const;
    // a vreg defined once by ADDR_GLOBAL: its global's name, else ""
    std::string globalAddrOf(uint32_t vreg) const;
    // a vreg only ever an argument of stack-convention calls whose arguments
    // are all pushed inline (phw #sym): its ADDR_GLOBAL need not load it
    bool onlyPushedArg(uint32_t vreg) const;
    bool byteOnlyUses(const ir::Inst& inst) const;

    // Current function, block, and instruction index for peephole lookahead
    const ir::Function* currentFn_ = nullptr;
    // __budget's preference for its code (#1166): 1 size (only bytes = n,
    // as -Os), 2 speed (only cycles = n, as -O2), 0 the file's; a budget
    // with both limits keeps the one around it. The function's, and its
    // blocks' as their .budget / .endbudget tags are emitted
    int fnBudgetPref_ = 0;
    std::vector<int> budgetPrefs_;
    static int budgetPrefOf(long cycles, long bytes, int around) {
        if (bytes > 0 && cycles <= 0) return 1;
        if (cycles > 0 && bytes <= 0) return 2;
        return around;
    }
    int budgetPref() const { return budgetPrefs_.empty() ? fnBudgetPref_ : budgetPrefs_.back(); }
    // the target (Target.hpp) and whether its CPU is a 6502 (#1427)
    const cc45target::Target& tgt() const { return cc45target::byNameOrDefault(opts_.target); }
    bool cpu6502() const { return cc45target::is6502(tgt()); }
    // multiplies as calls here (CodegenOptions::mulCall's values): a size
    // preference calls (unless -fno-mul-call), a speed one leaves -Os's
    // a target with a software stack (Target::softStackPtr; the C64's
    // __csp at $8E/$8F, from $A000 down: crt0_c64): frames there, not on the
    // 6502's 256-byte page 1;
    // -fhw-stack-frames (CC45_HW_STACK_FRAMES=1) keeps them on page 1
    bool softStack() const {
        if (!tgt().softStackPtr) return false;
        const char* e = std::getenv("CC45_HW_STACK_FRAMES");
        return !(e && *e == '1');
    }
    int mulCallNow() const {
        if (cpu6502()) return 1;   // (the 6502: no hardware multiplier, the library's __mul16 always)
        return mulCallPref();
    }
    // the multiply-call preference without the C64's rule: 1 = calls
    // (-fmul-call, a size budget), 2 = -Os's calls (a speed budget's code
    // -1), 0 = never, -1 = outside loops
    int mulCallPref() const {
        int m = opts_.mulCall, p = budgetPref();
        if (p == 1) return m == 0 ? 0 : 1;
        if (p == 2) return m == 2 ? -1 : m;
        return m;
    }
    // #1368: the C64 (no multiplier) expands a constant factor into shifts
    // and adds up to this many bytes: speed first (64) unless calls are
    // preferred (-Os, -fmul-call, a size budget), then only when no bigger
    // than the call
    int c64MulInlineLimit(bool byteFactor) const {
        return mulCallPref() > 0 ? (byteFactor ? 5 : 11) : 64;
    }
    const ir::Module* currentModule_ = nullptr;
    // 5-byte floats read and written in place (planF32Aliases): a vreg whose
    // only definition is a float constant (its value in data, f32Konst_), or a
    // load of a global used once by the next float operation, or a float
    // operation's result stored once right after it: the vreg is that symbol;
    // the instructions in f32Skip_ emit nothing
    std::map<uint32_t, std::string> f32Alias_;
    // a vreg whose only definition is a float constant 2^k (|k| <= 127): k;
    // x * 2^k and x / 2^k adjust x's exponent (__f32scale, #1011)
    std::map<uint32_t, int> f32Pow2_;
    std::set<const ir::Inst*> f32Skip_;
    // an FCMP whose result only the next comparison with a constant reads,
    // turned into a boolean (0/1): the routine (__float_eq ... __float_ge)
    // and that comparison (skipped; its result the routine's A)
    std::map<const ir::Inst*, std::pair<std::string, const ir::Inst*>> fcmpBool_;
    std::set<std::string> fcmpBoolExt_;   // those declared (.extern) so far
    std::map<std::string, int> fcmpBoolCount_;   // the module's candidates per kind
    bool f32PtrCall_ = false, f32PtrLdOn_ = false, f32PtrStOn_ = false;
    std::set<const ir::Inst*> f32PtrInsts_;   // those with the pointer in A/X (the counts)
    void emitF32PtrCall(const std::string& name);
    std::vector<std::pair<const ir::Inst*, const char*>> findFcmpBools(const ir::Function& fn) const;
    std::map<std::string, std::string> f32Konst_;            // the 5 bytes (hex) -> label
    std::vector<std::pair<std::string, std::string>> f32KonstList_;   // label, the 5 bytes (hex)
    void planF32Aliases(const ir::Function& fn);
    void emitF32Indirect(bool load, const std::string& zpPair, uint32_t vregId);
    void emitF32Konsts();
    // the float routine name: __float_<op>, or __ffast_<op> (Module::fastFloat)
    bool fastFloat_ = false;
    std::string floatOp(const char* op) const { return std::string(fastFloat_ ? "__ffast_" : "__float_") + op; }
    bool vregUsedOutside(uint32_t id, const ir::Inst* a, const ir::Inst* b) const;
    // Instructions consumed by a fused sequence: emitInst skips them up to
    // and including this one
    const ir::Inst* skipThrough_ = nullptr;
    // an int's x + c whose one use is the far store that follows: added byte
    // by byte as it is stored ([p],z; #348)
    const ir::Inst* farAddPending_ = nullptr;
    // LOAD t = [p]; t2 = t +/- v; STORE t2 -> [p] done in place through the
    // pointer already set up (zpPair, yOff): true when emitted
    bool tryFusedRMW(const ir::Inst& load, const std::string& zpPair, int yOff);
    size_t currentBlockIdx_ = 0;
    std::set<size_t> loopBlocks_;   // the current function's blocks inside a loop (ir::loopBlocks)
    // #827: the innermost loop (1..n) each block of the current function is
    // in, for the loops whose byte values ca45 may keep in a register
    // (.loop / .loop_vars); empty when no loop has candidates
    std::map<size_t, int> blockLoop_;
    void planLoopRegisters(const ir::Function& fn);
    // a striped element updated in place (#1272): a[i] = a[i] op v, the
    // element's read used only by the op, the op's value only by the store
    // to the same element: op -> its read and store (emitted at the op),
    // the read and the store skipped
    struct StripedRmw { const ir::Inst* load; const ir::Inst* store; };
    std::map<const ir::Inst*, StripedRmw> stripedRmw_;
    std::set<const ir::Inst*> stripedSkip_;
    void planStripedRmw(const ir::Function& fn);
    // AES's xtime (#1345): r = (x << 1) ^ ((x >>a 7) & K), the four next to
    // each other, each step's value used once: lda x / asl / bcc / eor #K at
    // the xor (its operand x and K), the shift, the sign and the and skipped
    std::map<const ir::Inst*, std::pair<ir::Operand, int>> xtime_;
    std::set<const ir::Inst*> xtimeSkip_;
    // x = (x << 1) ^ K on a long in the base page, one pass a byte (#1383): the XOR done by the shift
    std::set<const ir::Inst*> shlXorSkip_;
    // the C64's last library division (its quotient and remainder in the
    // work bytes): a / b then a % b reads the other (#1398)
    const ir::Inst* lastLibDiv_ = nullptr;
    void planXtime(const ir::Function& fn);
    // A byte load right before its one use, an xor / and / or / add of it
    // (#1345): the op reads the byte itself, eor (p),y, with the other
    // operand in A -- when Y is set without A (ldy #k, ldy i)
    std::map<const ir::Inst*, const ir::Inst*> loadOp_;
    std::set<const ir::Inst*> loadOpSkip_;
    void planLoadOp(const ir::Function& fn);
    bool loadOpAddr(uint32_t addr, std::string& zp, std::string& ldy);
    bool ptrComputed(uint32_t v) const;
    bool globalElemInZp(uint32_t v) const;
    bool emitPtrWalkLoop(const ir::Function& fn, const ir::Block& block);
    void emitStripedRmw(const ir::Inst& op, const StripedRmw& r);
    // #1052: a function's base-page candidates (zpCandidatesOf), with their
    // uses and loads/stores through them; and each function's, as found
    // (zpCandidates(): cc45cg::zpCandidates gives them to ln45)
    std::vector<uint32_t> zpCandidatesOf(const ir::Function& fn, const std::set<uint32_t>& addressed,
                                         std::map<uint32_t, int>& uses, std::map<uint32_t, int>& derefs);
    std::vector<ZpCandidate> zpCands_;
    size_t currentInstInBlock_ = 0; // index within current block's inst vector

    // Peek at the next instruction in the current block (or null if at end)
    const ir::Inst* peekNextInst() const;
    bool yAccessLater() const;

    // Per-function clobber analysis
    struct FuncClobbers {
        uint8_t regs = 0;   // bit 0=A, 1=X, 2=Y, 3=Z
        uint8_t flags = 0;  // bit 0=C, 1=N, 2=Z, 3=V
        bool isLeaf = true;
    };
    FuncClobbers computeFuncClobbers(const ir::Function& fn);
    std::map<std::string, FuncClobbers> functionClobberInfo_;  // pre-computed clobber info including callee unions
    // #607: what each function's emitted instructions change (measured from
    // the text as it is written, the function's own instructions only: calls
    // count by the estimate). Where that is more than the estimate said, the
    // estimate was wrong: clobberFixes() gives what to add, and the module is
    // generated again with it (setClobberOverrides), so the attributes
    // declared and the registers cc45 itself keeps across a call are right.
    std::map<std::string, FuncClobbers> measured_;
    std::map<std::string, FuncClobbers> clobberOverrides_;
    std::string measureFn_;                    // the function being emitted ("" outside one)
    void measureLine(const std::string& line);
public:
    void setClobberOverrides(const std::map<std::string, std::pair<uint8_t, uint8_t>>& o) {
        clobberOverrides_.clear();
        for (const auto& [n, rf] : o) { FuncClobbers f; f.regs = rf.first; f.flags = rf.second; clobberOverrides_[n] = f; }
    }
    // the base-page candidates every function had (#1052), in the order of
    // their records: ln45's choice under link-time code generation
    const std::vector<ZpCandidate>& zpCandidates() const { return zpCands_; }
    // function -> (registers, flags) its code changes beyond what was assumed
    std::map<std::string, std::pair<uint8_t, uint8_t>> clobberFixes() const;
    // cl45 (#199): the stack frame of each function that has one (bytes),
    // and no warning of its own about recursion (the linter's rule reports it)
    void setLintMode(bool on) { lintMode_ = on; }
    // -Ralloc (#248): "; @alloc" comments after each function: where its
    // parameters, locals and temporaries are, and why
    void setAllocReport(bool on) { allocReport_ = on; }
    const std::map<std::string, int>& frameSizes() const { return frameSizes_; }
    const std::set<std::string>& selfRecSac() const { return selfRecSac_; }
    // the warnings of the code generated (an __inline_var it could not keep
    // in instruction operands, #776): for cc45 to show (ln45 does not: cc45
    // has shown them)
    const std::vector<std::string>& warnings() const { return asmWarnings_; }
private:
    bool lintMode_ = false;
    bool allocReport_ = false;
    int sacBlockBytes_ = 0;      // the SAC block's size as emitted (before #324's sharing)
    void emitAllocReport(const ir::Function& fn, bool useSAC, bool fnZp);
    std::map<std::string, int> frameSizes_;
public:
private:
    // functions with a call in their IR (an operator method, a runtime
    // routine: not a FunctionCall of the source): not leaves (#608)
    std::set<std::string> irCallers_;

    // Phase 2: Fine-grained register invalidation tracking
    // Maps function name → clobber mask for selective invalidation at call sites
    std::map<std::string, int> functionClobberMasks_;
    // the module's functions that read __builtin_return_address(0): a call
    // to one is never a tail jump (ca45 .noopt_start / .noopt_end around it)
    std::set<std::string> retAddrFns_;
    // #552: shared routines for repeated multiply shapes in this object:
    // __mulc_K (A = a byte -> A/X = A * K) and __rowcol_K (A = j, Y = i ->
    // A/X = i * K + j), K a byte constant not a power of 2, used where a
    // shape occurs at least twice in the module (weak: one per object)
    std::set<long> mulcUse_, rowcolUse_;
    void countMulShapes(const ir::Module& mod);
    void emitMulShapeRoutines();
    void emitJsr(const std::string& target, const std::string& fn);
    // Phase 2: Fine-grained flag clobber tracking
    // Maps function name → flag clobber mask (bits: 0=C, 1=N, 2=Z, 3=V)
    std::map<std::string, int> functionFlagClobberMasks_;

    // Phase 51: Specialized parameters for cross-file optimization
    // Maps function name → parameter index → constant value
    // Used to skip parameter initialization for constant parameters
    std::map<std::string, std::map<int, int64_t>> specializedParams_;
};
