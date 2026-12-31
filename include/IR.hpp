#pragma once

// IR (Intermediate Representation) for cc45.
// Simple 3-address code with virtual registers.
// See doc/architecture/ir.md for the human-readable text format specification.

#include <cstdint>
#include <map>
#include <set>
#include <list>
#include <string>
#include <vector>
#include <memory>
#include <ostream>

namespace ir {

// ============================================================================
// Types
// ============================================================================

enum class Type : uint8_t {
    VOID,
    I8,
    I16,
    I32,
    I_N,    // Arbitrary-width integer (byte count from vregSizes/operand)
    PTR,
    F32,    // CBM 40-bit float (5 bytes: exponent + 4-byte mantissa)
};

inline int typeSize(Type t) {
    switch (t) {
        case Type::VOID: return 0;
        case Type::I8:   return 1;
        case Type::I16:  return 2;
        case Type::I32:  return 4;
        case Type::I_N:  return 0; // Must use vregSizes lookup
        case Type::PTR:  return 2;
        case Type::F32:  return 5; // CBM 40-bit float
    }
    return 0;
}

// ============================================================================
// Opcodes
// ============================================================================

enum class Op : uint8_t {
    CONST,          // %d = const <type> <val>
    ADD, SUB, MUL, DIV, MOD, // binary arithmetic
    MUL_U, DIV_U, MOD_U,
    AND, OR, XOR, LSL, LSR, ASR, // binary bitwise
    SHL, SHR,
    NEG, NOT,       // unary
    CMP_EQ, CMP_NE, CMP_LT, CMP_LE, CMP_GT, CMP_GE, // comparison (signed)
    CMP_LTU, CMP_LEU, CMP_GTU, CMP_GEU,             // comparison (unsigned)
    LOAD,           // %d = load <type> <addr>
    STORE,          // store <type> <val>, <addr>
    LOAD_ZP,        // %d = load_zp <type> <zpAddr>
    STORE_ZP,       // store_zp <type> <val>, <zpAddr>

    // Address computation
    ADDR_GLOBAL,    // %d = addr_global @name        (address of global/static)
    ADDR_LOCAL,     // %d = addr_local <frameOffset>  (address of stack local)
    ADDR_LABEL,     // %d = addr_label @label         (address of local label)
    ADDR_UPLEVEL,   // %d = addr_uplevel <levels>, <frameOffset> (access parent frame)
    ADDR_ELEM,      // %d = addr_elem <base>, <index>, <elemSize>

    // Type conversion
    SEXT,           // %d = sext <srcType> <src> to <destType>  (sign-extend)
    ZEXT,           // %d = zext <srcType> <src> to <destType>  (zero-extend)
    TRUNC,          // %d = trunc <srcType> <src> to <destType> (truncate)

    // Bitfield access
    BFEXT,          // %d = bfext <src>, offset, width
    BFINS,          // %d = bfins <dest>, <src>, offset, width

    // Register/memory movement
    COPY,           // %d = copy <type> <src>
    DEREF,          // %d = deref <ptr>  (read pointer value for indirect store target)

    // Control flow
    BR,             // br <label>
    BR_COND,        // br_cond <cond>, <trueLabel>, <falseLabel>
    BR_INDIRECT,    // br_indirect <funcPtr>  (computed goto)
    SWITCH,         // switch <val>, <defaultLabel>, [case1: label1, ...]
    RET,            // ret <val>  (or ret void)
    RET_VOID,       // ret void

    // Calls
    CALL,           // %d = call @name(<args...>) -> <type>
    CALL_INDIRECT,  // %d = call_indirect <funcPtr>(<args...>) -> <type>
    CALL_VOID,      // call_void @name(<args...>)

    // Special
    ASM_INLINE,     // asm("...")
    VA_START,       // %d = va_start(lastParamName) — compute stack addr past last named param
    TRAMPOLINE,     // %d = trampoline <target>, <link>
    VEC_BIN,        // vec_bin <ptrA>, <ptrB|scalar>: args = ptrR, op (0 + 1 - 2 & 3 | 4 ^),
                    // element size (1/2), count, B is a scalar, unrolled
    CPU_REG_READ,   // %d = cpu_reg_read <regName>
    CPU_REG_WRITE,  // cpu_reg_write <regName>, <val>
    CPU_FLAG_READ,  // %d = cpu_flag_read <flagName>
    CPU_FLAG_WRITE, // cpu_flag_write <flagName>, <val>
    PHI,            // %d = phi [<val1>, <label1>], [<val2>, <label2>], ...
    GET_FP,         // %d = get_fp
    NOP,

    // Float operations (CBM ROM via MAP)
    FADD,           // %d = fadd %a, %b
    FSUB,           // %d = fsub %a, %b
    FMUL,           // %d = fmul %a, %b
    FDIV,           // %d = fdiv %a, %b
    FCMP,           // %d = fcmp %a, %b  (returns -1, 0, 1)
    FNEG,           // %d = fneg %a
    FTOI,           // %d = ftoi %a  (float → int)
    ITOF,           // %d = itof %a  (int → float)
    FCONST,         // %d = fconst <5-byte CBM float>

    // Far pointers (T __far *p, #68): a 32-bit address (28 bits used)
    FAR_LOAD,       // %d = far_load <type> <addr32>
    FAR_STORE,      // far_store <type> <val>, <addr32>
    // Near pointers (T __near *p): an 8-bit offset into the base page
    NEAR_LOAD,      // %d = near_load <type> <offset8>
    NEAR_STORE,     // near_store <type> <val>, <offset8>
    NEAR_ADDR,      // %d = near_addr <offset8>  (its 16-bit address: B page)
    // __striped arrays (#767): byte k of element i at sym + elemOffset +
    // k * stride + i (asmText: sym; stride: the element count)
    STRIPED_LOAD,   // %d = striped_load <type> <index>
    STRIPED_STORE,  // striped_store <type> <val>, <index>
    MARK,           // mark "<directive>": a tag for ca45, no code (__budget's block, #773)
    // __assume(...) (#768): assume <v>, args {lo, hi, signed}: v's value is
    // in [lo, hi] from here until v is next written. No code; the optimizer
    // reads it and runPasses removes it (code generation never sees one)
    ASSUME,
};

// ============================================================================
// Operand
// ============================================================================

enum class OperandKind : uint8_t {
    NONE,
    VREG,       // virtual register: %N
    IMM,        // immediate constant
    GLOBAL,     // global symbol: @name
    LABEL,      // block label: .label
    FRAME_RELATIVE, // offset relative to a frame pointer
};

struct Operand {
    OperandKind kind = OperandKind::NONE;
    Type type = Type::VOID;
    uint32_t vregId = 0;
    int64_t immVal = 0;
    std::string name;
    uint8_t byteWidth = 0; // For I_N: actual byte count (3,5,6,8,16,etc.)

    static Operand none() { return {}; }
    static Operand vreg(uint32_t id, Type t) { Operand o; o.kind = OperandKind::VREG; o.vregId = id; o.type = t; return o; }
    static Operand vregN(uint32_t id, int bytes) { Operand o; o.kind = OperandKind::VREG; o.vregId = id; o.type = Type::I_N; o.byteWidth = bytes; return o; }
    static Operand imm(int64_t val, Type t) { Operand o; o.kind = OperandKind::IMM; o.immVal = val; o.type = t; return o; }
    static Operand global(const std::string& name) { Operand o; o.kind = OperandKind::GLOBAL; o.name = name; o.type = Type::PTR; return o; }
    static Operand label(const std::string& name) { Operand o; o.kind = OperandKind::LABEL; o.name = name; o.type = Type::PTR; return o; }
    // ADDR_UPLEVEL's target: a variable (vreg id) of an enclosing function
    // (name), in that function's frame. Not a VREG: passes walking this
    // function's operands took it for one of its own vregs of the same
    // number (its type, its liveness: a nested function's static link was
    // allocated one byte when the parent's vreg of that number was a char)
    static Operand parentVar(uint32_t id, const std::string& fn) {
        Operand o; o.kind = OperandKind::FRAME_RELATIVE; o.vregId = id; o.name = fn; o.type = Type::PTR; return o;
    }

    bool isNone() const { return kind == OperandKind::NONE; }
    bool isVreg() const { return kind == OperandKind::VREG; }
    bool isImm() const { return kind == OperandKind::IMM; }
};

// ============================================================================
// Instruction
// ============================================================================

struct SourceLoc {
    std::string file;
    int line = 0;
    int column = 0;

    bool valid() const { return line > 0; }
};

enum class CallConv : uint8_t {
    STACK,      // standard right-to-left push
    ZP,         // parameters in zero-page block
    STATIC,     // static activation record (Phase 1: no address sharing)
};

struct Inst {
    Op op = Op::NOP;
    Operand dest;               // result register (NONE for void/stores/branches)
    Operand src1;               // first operand
    Operand src2;               // second operand (NONE for unary ops)
    Type resultType = Type::VOID;
    uint8_t resultByteWidth = 0; // For I_N: actual byte count

    // ADDR_ELEM, or a LOAD/STORE with a fused one, whose base is a global:
    // bytes added to it (a[i + c] as element i of a + c*stride)
    int elemOffset = 0;
    // STRIPED_LOAD / STRIPED_STORE: the distance between an element's bytes
    int stride = 0;
    // ADD / SUB of a far pointer and an offset (#1140): the result stays in
    // the pointer's 16 MB segment, so the carry may stop at byte 2 (byte 3
    // kept); not set with -ffar-span / #pragma cc45 far_span
    bool inSeg = false;
    // A LOAD's type-based alias class (#1351): the C type of a non-volatile
    // scalar it reads (1 short, 2 int, 3 long, 4 long long, 5 float,
    // 6 double, 7 a pointer, 8 a byte -- a char, which may read any object);
    // 0 for anything else -- a union member, a bit-field, a volatile or an
    // untyped access -- which may read any object. Under -fstrict-aliasing a
    // load of one class (1-7) does not read an object of another. A STORE's:
    // the object it writes, alike (0: any; set for an assignment through an
    // address, LICM's loads kept apart from it)
    uint8_t aliasClass = 0;

    // For CALL/CALL_INDIRECT: argument list and convention
    std::vector<Operand> args;
    CallConv callConv = CallConv::STACK;
    bool isRegparm = false;  // first param passed in A/AX
    bool isTailCall = false; // tail call optimization (replace JSR with JMP)
    // CALL_INDIRECT: the pointer's parameter slots (IRBuilder::ptrSigKey),
    // "" when not known (an unprototyped pointer, a virtual call): ln45 then
    // assumes it can call any function whose address is used
    std::string callSig;

    // For SWITCH: case values and labels
    std::vector<std::pair<int64_t, std::string>> switchCases;

    // For PHI: incoming values with block labels
    std::vector<std::pair<Operand, std::string>> phiIncoming;

    // For ASM_INLINE: raw assembly string
    std::string asmText;

    SourceLoc loc;
    // An inlined function's instruction: the call's location in the function
    // it was inlined into (the outermost call when inlines nest)
    SourceLoc callLoc;
};

// ============================================================================
// Function and Module
// ============================================================================

struct Block {
    std::string label;
    std::vector<Inst> insts;
    bool cold = false;      // not expected to run (__unlikely): placed at the function's end
};

struct Function {
    std::string name;
    Type returnType = Type::VOID;
    CallConv conv = CallConv::STACK;
    std::vector<Type> paramTypes;
    std::vector<std::string> paramNames;
    bool isVariadic = false;
    std::string ptrSig;      // its parameter slots, as a pointer to it is called (IRBuilder::ptrSigKey)
    bool isStatic = false;
    bool isWeak = false;
    bool isMethod = false;   // a struct method (weak): every unit that calls it has its own copy
    // #pragma cc45 optimize(off): compiled as written (no IR pass, no
    // inlining in or of it, ca45's passes left out with .noopt_start/_end)
    bool noOptimize = false;
    bool isInterrupt = false;
    bool isNaked = false;
    bool isRegparm = false;
    bool retCarry = false;   // __carry (#770): its bool result is the carry flag, not A
    bool retRegs = false;    // __regs (#770): its struct result is in A, X, Y, Z, not through __sret
    // __budget(...) (#773): its limits (0: none), ca45 checks them on its code
    long budgetCycles = 0, budgetBytes = 0;
    long budgetStack = 0, budgetZp = 0;   // (#773: stack = n, zp = n)
    long budgetTotal = 0;                 // (#773: total_bytes = n)
    bool budgetExact = false;
    std::string budgetFile;
    int budgetLine = 0, budgetColumn = 0;
    bool isFar = false;      // __far: emitted in the "far" text segment
    int bank = -1;           // __bank(n) (#69): "far.n", kept in bank n
    std::string section;     // __section("NAME") (Issue #70): emitted in the text segment "sect.NAME"
    bool isNested = false;
    bool coldAtEnd = false;  // the cold blocks are the last ones (optimizeBlockReorder)
    // symbols this function needs without a relocation (ca45 .ref): the
    // printf conversion hooks its format strings use
    std::set<std::string> asmRefs;
    bool isRecurse = false;      // opt-out of static allocation (SAC)
    // cc45 would inline it into its callers in its own file (its automatic
    // inlining's rule: -fmax-inline-ir-size, no asm, labels, static locals
    // ...): ln45 inlines it into other files' code by the same rule (#1056)
    bool inlineCandidate = false;
    // noinline, __far, optimize(off), a budget or an __inline_var: never
    // copied into a caller, on the IR either (StaticInline, #1345)
    bool noInline = false;
    // #pragma cc45 optimize(...) in effect at the definition: catalog name -> on/off
    std::map<std::string, bool> optOverrides;
    // The SAC entry copies the parameters through __zp_args / __sac_args and
    // a list (smaller) rather than lda / sta (faster): -fzp-args, CodegenStage
    // decides (#359)
    bool argLists = true;
    // Variables in instruction operands (#776): -finline-vars, a pragma
    // (#pragma cc45 optimize(no-inline-vars)) wins; decided by cc45cg
    bool inlineVars = false;
    // __inline_var (#776): the variables the source asks to be kept in
    // instruction operands, by vreg: their names and where each is declared
    // (the code generator's warning names why where it cannot)
    std::map<uint32_t, std::string> askedVarNames;
    std::map<uint32_t, SourceLoc> askedVarLocs;
    // Labels whose address (&&label) is used from data, e.g. a static
    // table for goto *: their blocks are kept and get a global alias
    // (labelAlias()) the data can refer to
    std::set<std::string> addressTakenLabels;
    std::string labelAlias(const std::string& label) const { return name + "__lbl_" + label; }
    // __builtin_return_address(0): the entry code copies the return address
    // to __zp_scratch3, and the first instruction stores it to this slot
    int retAddrSlot = -1;
    int align = 1;          // __attribute__((aligned(N))): code address alignment
    int staticLinkVreg = -1; // vreg holding the static link to parent frame
    int declLine = 0;                   // source line of function declaration
    std::string declFile;               // its file and column (cl45's diagnostics)
    int declColumn = 0;

    std::vector<Block> blocks;
    uint32_t nextVreg = 0;             // counter for allocating vRegs
    std::set<uint32_t> localSlotVregs; // vRegs that are direct local/param slots
    std::map<uint32_t, int> vregOffsets; // vregId -> final frame offset
    std::map<uint32_t, Type> vregTypes;
    std::map<uint32_t, int> vregSizes;
    // __assume's facts (#768) for values defined once: vreg -> bits known 0
    // (KnownBits starts from them)
    std::map<uint32_t, uint64_t> assumedZero;
    std::map<uint32_t, int> vregAlign;  // locals with _Alignas / aligned (> 1)
 // override sizes for array vRegs (bytes)
    std::map<std::string, uint32_t> localNames; // name (without _l_ or _p_ prefix) -> vregId
    // Debug information (#202): the C type of each local / parameter, as a
    // debug type descriptor (u16, s8, char, *u8, [4]u8, struct:pt ...)
    std::map<std::string, std::string> debugTypes;
    std::vector<std::string> localNamesOrder; // preserves declaration order of local variables
    std::set<uint32_t> memoryVregs;    // vRegs that MUST be in memory (e.g. volatile or address-taken)
    std::set<uint32_t> volatileVregs;  // those of them declared volatile: every read is a read (#659)
    std::set<uint32_t> sretBufVregs;   // hidden buffers a called function returns a float / struct to (#1013)
    // pointer variables (T *p, T not volatile nor a struct with a volatile
    // member) whose target a load can be forwarded from a store (#825)
    std::set<uint32_t> plainPtrVregs;
    // restrict pointer parameters (Issue #77): what one points to is reached
    // only through it (and pointers made from it) while the function runs
    std::set<uint32_t> restrictVregs;
    std::set<uint32_t> registerVregs;  // vRegs declared with 'register' keyword (prefer ZP allocation)
    std::set<uint32_t> registerXVregs; // vRegs marked for X-register residency (loop counters, etc)
    std::set<uint32_t> registerYVregs; // vRegs marked for Y-register residency (nested loop counters)
    std::set<uint32_t> registerZVregs; // vRegs marked for Z-register residency (deeply nested loop counters)

    // Phase 2, Phase 3: Original leaf status (before IR optimization/inlining)
    // Computed from original AST before any IR optimizations
    bool originalIsLeaf = true;         // true if original code had no function calls
    std::set<std::string> originalCallees;  // functions called in original code (before inlining)

    uint32_t allocVreg() { return nextVreg++; }

    struct VarInfo {
        std::string name;
        Type type;
        int size = 0;
    };
};

struct Module {
    std::string sourceFile;
    // Debug information (#202): globals and statics (their C names, symbols
    // and types) and the layouts of the structs / unions they use, for
    // IRCodeGen's .dbg_var / .dbg_type directives
    struct DebugGlobal {
        std::string name, symbol, type;
        std::string function;   // a function's static local: the function; else ""
        bool fileStatic = false;
    };
    std::vector<DebugGlobal> debugGlobals;
    std::vector<std::string> debugTypes;
    bool saveZP = true;
    // + - * / and comparisons of floats by the RAM routines (float_fast.s45:
    // __ffast_*), not the ROM's (cc45 -ffast-float / -Ospeed, basic45 --speed)
    bool fastFloat = false;
    // A float passed as a variadic (or unprototyped) argument: link the
    // %f-aware printf (_printf_float), and sprintf (_sprintf_float)
    bool floatVarArg = false;
    bool floatSprintfArg = false;
    // scanf/fscanf/sscanf given a float pointer, or a v*scanf call (its
    // arguments are not visible): with float code, the %f-aware scanf
    bool floatScanfArg = false;
    bool callsVscanf = false;
    // asm("...") statements at file scope, in source order: passed to the
    // assembler at module level
    std::vector<std::string> fileAsm;
    // pack45 streams the file unpacks where the stream is visible (#666,
    // UnpackFormats.hpp): the format, where. cc45 records them for ln45
    // (cc45.unpackfmt.*); cl45's mega65-unpack-format
    struct UnpackSite { int format = 0; std::string file; int line = 0, column = 0; std::string what; };
    std::vector<UnpackSite> unpackSites;
    int setBP = -1;  // -1 = don't emit; 0-255 = emit LDA #N; TAB in startup
    // CPU stack: -1 = crt0 default (16-bit stack topped at $BFFF), 0 = keep
    // the ROM's 8-bit page-1 stack (-fno-stack16), else the stack's top byte
    int stackTop = -1;
    std::set<std::string> asmRefs;   // .ref needed outside any function
    std::string overlay;    // -foverlay=name: the code is in that code overlay (.overlay)
    int stackSize = -1;     // -fstack-size=N / #pragma cc45 stack_size(N): __stack_size (-1: ln45's default)
    int bssFill = -1;       // -fbss-fill=V: crt0 fills BSS with V (-1: ln45's default, 0)
    int maxUnrollBytes = -1;   // #pragma cc45 max_unroll_bytes (last one in the file); -1 = -fmax-unroll-bytes
    std::list<Function> functions;
    std::vector<std::string> externs;
    std::map<std::string, int> zpExterns;   // extern __zp globals: name -> size (0: unknown)
    std::map<std::string, int> externSizes;  // extern arrays of a known size: their bytes (#549: abs,y)
    // __pure / __attribute__((pure)) functions: 1; __attribute__((const)):
    // 2 (calls with the same arguments give the same result; Issue #76)
    std::map<std::string, int> pureFunctions;
    // __carry functions declared or defined here ("_name", #770): a call's
    // result is the carry flag
    std::set<std::string> carryFunctions;
    std::set<std::string> regsFunctions;   // __regs (#770): a struct result in A, X, Y, Z (names with "_")
    // globals declared volatile ("_name"): CSE never reuses a load of one (#320)
    std::set<std::string> volatileGlobals;

    // Global variable declarations (for ADDR_GLOBAL references)
    struct GlobalVar {
        std::string name;
        Type type;
        int size = 0;           // total bytes (may differ from typeSize for arrays)
        bool isConst = false;
        bool isStatic = false;
        bool hasInitValue = false;
        int64_t initValue = 0;
        std::vector<int64_t> initList;
        std::vector<std::string> initLabels; // symbolic labels for pointer array elements (e.g. string literals)
        std::vector<std::string> vtableMethodNames; // Phase 3: function names for vtable entries
        int addressSpace = 0;   // Phase 97: 0=default(__abs), 1=__zp, 2=__far
        int align = 1;          // _Alignas / __attribute__((aligned)) / aligned struct type
        // Constant initializer laid out byte by byte (structs, nested arrays):
        // initBytes covers the whole object; initWords are 2-byte addresses
        // (labels) and initStrings string literal text, at their offsets
        struct ImageString { std::string value, escMask; int encoding = 0; };
        bool hasImage = false;
        std::vector<uint8_t> initBytes;
        std::map<int, std::string> initWords;
        std::map<int, ImageString> initStrings;
        // __noescape (Issue #301): read-only, its address used only by this
        // object's code: kept with the code (an overlay's, or __far)
        bool noescape = false;
        // __section("NAME") (Issue #70): ln45 places it in the section NAME
        // (no storage here; an initial value is copied there at startup)
        std::string section;
        // __bank(n) (#69): kept in bank n, in the text sub-segment "bank.n"
        int bank = -1;
        // a 4-byte far address: initLabels[0] as a .dword (a banked object's)
        bool farLabel = false;
    };
    std::vector<GlobalVar> globals;
    // #pragma section("NAME"[, address]): the sections the file declares
    // (-1: no address here, ln45 --section gives it)
    std::map<std::string, long> sections;

    struct StringLiteral {
        std::string label;
        std::string value;
        std::string escMask;  // per byte: '.', 'n', 'r', 'x' (see Token::escMask)
        int encoding = 0;
        bool isAscii = false;
        bool wide = false;    // 16-bit characters (L"...")
        // #pragma cc45 noescape_strings / a __noescape object's: kept with the
        // code of the function using it (an overlay's, or in "far" for a
        // __far function's)
        bool noescape = false;
        bool far = false;
    };
    std::vector<StringLiteral> strings;
};

class Printer {
public:
    static std::string operandStr(const Operand& op);
    static void print(std::ostream& out, const Inst& inst);
    static void print(std::ostream& out, const Function& fn);
    static void print(std::ostream& out, const Module& mod);
};

const char* opName(Op op);
const char* typeName(Type t);

} // namespace ir
