#pragma once
#include "O45Types.hpp"   // (ZpMask)
#include <stdexcept>
#include <vector>
#include <string>
#include <set>
#include <map>
#include "SymbolSuggester.hpp"
#include <deque>
#include <memory>
#include <cstdint>
#include "AssemblerToken.hpp"
#include "AssemblerTypes.hpp"
#include "MachineState.hpp"
#include <array>
#include <bitset>
#include "AssemblerOpcodeDatabase.hpp"
#include "AssemblerOptimizer.hpp"

class M65Emitter;  // forward declaration for SimOpEmitFn

struct Instruction {
    std::string mnemonic;
    AddressingMode mode;
    std::string operand;
    int operandTokenIndex = -1;
    std::string bitBranchTarget;
    int bitBranchTokenIndex = -1;     // bbr/bbs: the target expression's first token
    std::vector<std::string> callArgs;
    std::vector<int> callArgTokens;   // token index of each call argument's expression
    int procParamSize = 0;
    bool forceMode = false;
};

struct Directive {
    std::string name;
    std::vector<std::string> arguments;
    std::string varName;
    enum VarType { NONE, ASSIGN, INC, DEC } varType = NONE;
    int tokenIndex = -1;
    // NAME = expr: its value in the last pass-2 iteration (a name defined
    // twice changes the symbol each time; this one's value is what settles, #946)
    bool equSeen = false;
    uint32_t equLast = 0;
    std::vector<int> argTokenIndices;  // token position of each argument (generic directives)
    int valueTokenIndex = -1;          // token after the first top-level comma (.fill/.res/.space value)
};

// An error about a statement of an #include'd file: the file it names
// (ca45 prints it in place of the main source's name)
// Errors pass 2 found (formatted diagnostics, one per line of source)
struct AsmDiagnostics : std::runtime_error {
    std::vector<std::string> lines;
    explicit AsmDiagnostics(const std::vector<std::string>& l)
        : std::runtime_error(l.empty() ? std::string() : l.front()), lines(l) {}
};

struct AsmFileError : std::runtime_error {
    std::string file;
    AsmFileError(const std::string& f, const std::string& msg) : std::runtime_error(msg), file(f) {}
};

class AssemblerParser {
public:
    friend class AssemblerOptimizer;
    friend class AssemblerSimulatedOps;
    friend class AssemblerGenerator;
    friend std::vector<uint8_t> emitO45(AssemblerParser&, const std::string&);
    // a name as an operand's tokens (code put in after parsing: its index)
    int addNameToken(const std::string& name);
    // a label put in after parsing (its value set as pass 2 lays it out)
    void addLabel(const std::string& name, const std::string& segment, uint32_t value) {
        Symbol& s = symbolTable[name];
        s.value = value;
        s.isAddress = true;
        s.size = 2;
        s.segment = segment;
    }
    AssemblerParser(const std::vector<AssemblerToken>& tokens);
    AssemblerParser(const std::vector<AssemblerToken>& tokens, const std::map<std::string, uint32_t>& predefinedSymbols);
    void setSourceFile(const std::string& filename) { currentSourceFile_ = filename; }
    // the lexer's files() (an #include's tokens name theirs in messages)
    void setTokenFiles(const std::vector<std::string>& files) { tokenFiles_ = files; }
    // AssemblerLexer::badNumbers(): reported as errors by pass1 (#363)
    void setBadNumbers(const std::vector<std::pair<AssemblerToken, std::string>>& b) { badNumbers_ = b; }
    std::vector<std::pair<AssemblerToken, std::string>> badNumbers_;
    // the file a message about line `line` names: the include file of the
    // token being parsed there, else currentSourceFile_
    std::string fileForLine(int line) const;
    std::string includeFileOf(const AssemblerToken& t) const {
        return t.file > 0 && t.file < (int)tokenFiles_.size() ? tokenFiles_[t.file] : std::string();
    }
    // the file a message about a token names (its #include's, else the source's)
    std::string tokenFile(const AssemblerToken& t) const {
        std::string f = includeFileOf(t);
        return f.empty() ? currentSourceFile_ : f;
    }
    void pass1();
    bool optimize();
    bool verboseOptimizer = false;
    bool reportBudget = false;   // -Rbudget: each __budget's values, as notes (#773)
    bool optSize = false;        // -Os: code size over speed (loop registers, __inline_var, #1206)
    bool budgetsToLink = false;  // every __budget left to ln45 (its link-time code generation, #773)
    bool skipOptimize = false;   // pass 2 lays the code out only (__budget exact's padding put in, #773)
    int budgetPadRounds = 0;     // (__budget exact: the times the code was padded and laid out again)
    std::vector<std::string> callTimeFiles;   // --call-times=FILE: objects and libraries whose routines' times exact's padding uses (#1185)
    bool traceMachState = false;
    bool enableExperimental = false;
    int seqExtractCounter = 0;   // SeqExtract routine names, unique over pass 2 iterations
    int tailDedupCounter = 0;    // tail-dedup label names, likewise (a name reused by a later
                                 // iteration redirected the earlier jumps to it)
    bool warnOverflow = false;   // Warn on immediate/address value overflows (default: off)
    bool functionSections = false; // .function_sections / -ffunction-sections: write a section table
    bool div1Fix = false;          // .div1_fix: run-time 32-bit div/mod check a divisor of 1 (the core's divider, #795)
    bool warnUnderflow = false;  // Warn on negative values (underflows) (default: off)
    // The CPU the code is for (#384): ca45 --cpu, a .cpu directive. On the
    // 6502 (6510) only its instructions, none of the optimizer's 45GS02 ones
    // (BSR, BRA, the Z register, quad), no 16-bit branches, no simulated
    // instructions; nop is allowed ($EA)
    bool cpu6502 = false;
    bool undocNoted_ = false;   // (the optimizer's note for undocumented instructions, once)
    // a CPU name: true (and is6502 set) for one ca45 knows: 6502 / 6510, 45gs02 / 4510
    static bool cpuByName(const std::string& name, bool& is6502);
    // .cpu 6502: the lines whose instructions the 6502 does not have (diagnostics)
    std::vector<std::string> check6502();
    // ca45 --target=c64: 45GS02 instructions lowered to the 6502's (the Z
    // register a base-page byte, $02), out-of-range branches as the opposite
    // branch over a jmp (Assembler6502Lower.cpp). Plain --cpu 6502 / .cpu 6502
    // assemble 6502 code as written.
    bool lower6502_ = false;
    bool lower6502();
    // -fundocumented (#1241): once the layout settles, pairs of 6502 instructions become one undocumented
    // instruction (lda+tax -> lax, dec+cmp -> dcp, x -= n -> sbx, ...)
    bool undocPeep6502_ = false;
    bool peepUndoc6502();
    bool relaxBranches6502();
    std::vector<std::string> check6502Expansions();
    int optimizationLevel = 2;  // 0=none, 1=basic, 2=default, 3=aggressive
    OptimizationFlags optFlags = OptimizationFlags::fromLevel(2);  // Named optimization flags
    std::vector<uint8_t> pass2(bool isPrg = false);
    uint32_t getZPStart() const;
    uint16_t getSpBase() const;
    uint8_t getScratchZP() const;
    uint32_t getPC() const { return pc; }
    uint32_t getFirstOrgAddress() const { return firstOrgAddress; }
    uint8_t getFramePointerZP() const { return framePointerZP; }
    bool hasFramePointer() const { return framePointerZP != 0; }
    bool getSACMode() const { return sacMode; }
    Symbol* resolveSymbol(const std::string& name, const std::string& scopePrefix = "");
    // A bit branch's target (bbr0 $12,target): a symbol or a number ($2010,
    // %..., decimal); false while a symbol is not defined
    bool bitBranchTargetValue(const std::string& target, const std::string& scopePrefix, uint32_t& value, int tokenIndex = -1);
    // The proc's frame-pointer variable: cc45 emits ".var cc45.fp" (a name no C
    // identifier can take); hand-written assembly may use ".var _fp"
    Symbol* resolveFrameVar(const std::string& scopePrefix);
    bool hasErrors() const { return !errors.empty(); }
    const std::vector<std::string>& getErrors() const { return errors; }
    void addError(const std::string& msg) { errors.push_back(msg); }
    // (once: generation runs several passes, each adding its warnings again, #1067)
    void addWarning(const std::string& msg) { if (warningSeen_.insert(msg).second) warnings.push_back(msg); }
    const std::vector<std::string>& getWarnings() const { return warnings; }
    // al45 (lint mode): the warnings that are lint rules, recorded with their
    // rule id and not added to the warnings
    struct LintNote { std::string id, file; int line, col; std::string message; };
    bool lintMode = false;
    std::vector<LintNote> lintNotes;
    const std::vector<AssemblerToken>& getTokens() const { return tokens; }
    // an operand's value (false: it cannot be evaluated)
    bool lintEval(int tokenIndex, const std::string& scopePrefix, uint32_t& out) {
        if (tokenIndex < 0 || tokenIndex >= (int)tokens.size()) return false;
        try { out = evaluateExpressionAt(tokenIndex, scopePrefix); } catch (...) { return false; }
        return true;
    }
    // ... as that statement sees it: its local (@) label scope and its address (*)
    struct Statement;
    bool lintEvalAt(const Statement& s, int tokenIndex, uint32_t& out) {
        std::string keepScope = currentLocalScope_;
        uint32_t keepPc = pc;
        currentLocalScope_ = s.localLabelScope;
        pc = s.address;
        bool ok = lintEval(tokenIndex, s.scopePrefix, out);
        currentLocalScope_ = keepScope;
        pc = keepPc;
        return ok;
    }
    std::string lintTokenFile(const AssemblerToken& t) const { return tokenFile(t); }
    // an operand naming a relocatable symbol (a label of a segment, BSS, an
    // .extern): its value is not an address until linked
    bool lintRelocatable(int tokenIndex, const std::string& scopePrefix) {
        for (int i = tokenIndex; i >= 0 && i < (int)tokens.size(); i++) {
            const auto& t = tokens[i];
            if (t.type == AssemblerTokenType::NEWLINE || t.type == AssemblerTokenType::END_OF_FILE ||
                t.type == AssemblerTokenType::COMMA)
                break;
            if (t.type != AssemblerTokenType::IDENTIFIER) continue;
            if (isRelocatableSymbol(scopePrefix + t.value) || isRelocatableSymbol(t.value) ||
                isRelocatableSymbolIn(t.value, scopePrefix) || externIndex.count(t.value))
                return true;
        }
        return false;
    }

    // an operand naming a symbol whose code may be elsewhere: an .extern, or
    // a weak symbol (another object's definition replaces this one)
    bool lintExternal(int tokenIndex) {
        for (int i = tokenIndex; i >= 0 && i < (int)tokens.size(); i++) {
            const auto& t = tokens[i];
            if (t.type == AssemblerTokenType::NEWLINE || t.type == AssemblerTokenType::END_OF_FILE ||
                t.type == AssemblerTokenType::COMMA)
                break;
            if (t.type == AssemblerTokenType::IDENTIFIER && (externIndex.count(t.value) || weakSymbols.count(t.value)))
                return true;
        }
        return false;
    }

    // .global / .extern symbol tracking (for .o45 output)
    const std::set<std::string>& getGlobalSymbols() const { return globalSymbols; }
    const std::set<std::string>& getWeakSymbols() const { return weakSymbols; }
    bool isWeakSymbol(const std::string& name) const { return weakSymbols.count(name) > 0; }
    const std::vector<std::string>& getExternSymbols() const { return externSymbols; }
    bool isGlobalSymbol(const std::string& name) const { return globalSymbols.count(name) > 0; }
    bool isExternSymbol(const std::string& name) const { return externIndex.count(name) > 0; }
    // How the expression at a token uses symbols resolved at link time
    // (.extern): 0 not at all, 1 in a form a relocation can hold (sym,
    // sym + n, n + sym, sym - n, and < or > of those), 2 in another form.
    // name: the first such symbol. weakUsed (if given): the weak absolute
    // symbols of this object (.weak x / x = value) the expression uses,
    // which the assembler takes at their value here
    int linkTimeUse(int tokenIndex, const std::string& scopePrefix, std::string& name,
                    std::set<std::string>* weakUsed = nullptr);
    // The text of token i ("" if out of range)
    std::string tokenText(int i) const { return (i >= 0 && i < (int)tokens.size()) ? tokens[i].value : ""; }
    // Returns true if the symbol's final address is not yet known (extern or in a non-org'd segment like BSS)
    bool isRelocatableSymbol(const std::string& name) const;
    bool isRelocatableSymbolIn(const std::string& name, const std::string& scopePrefix);
    // A label of the "zp" segment: a base-page address the linker places in
    // the program's base page (operands keep their base-page modes)
    bool operandNamesRelocatable(int index, const std::string& scopePrefix);
    bool isZpSegmentSymbolIn(const std::string& name, const std::string& scopePrefix);
    // The relocatable segments an operand's value moves with, from index to
    // the operand's end: for each segment of the labels it names, how many
    // times the segment's base the value holds (0: a constant there, as a
    // difference of two of its labels; 1: relocated against it). Empty for
    // a symbol plus or minus numbers (no need to work it out).
    std::map<std::string, int> segmentMultiples(int index, const std::string& scopePrefix);
    // NAME = expr (#861): the segment of the label expr is plus or minus
    // constants (the equate is then that label's kind: relocated, absolute
    // addressing), "" for a constant; any other use of a relocatable label an
    // error (throw: report). Sets NAME's segment and isAddress; true when changed.
    bool setEquateSegment(const std::string& name, int index, const std::string& scopePrefix, bool report);
    // The "zp" segment label a base-page operand names (its byte relocated
    // in the program's base page), "" for none (or a constant, zp_end-ptr)
    std::string zpSegmentOperand(int index, const std::string& scopePrefix);
    uint32_t getExternIndex(const std::string& name) const;

    bool isPass1() const { return isPass1_; }
    bool areAddressesFinalized() const { return addressesFinalized_; }
    void finalizeAddresses() { addressesFinalized_ = true; }

    // Helper for detecting SAC AR symbol relocations (e.g., _main:__ar+2)
    struct ArRelocation {
        bool isArReloc = false;
        std::string arSymbol;     // e.g., "_main__ar"
        int32_t addend = 0;       // e.g., 2 (for offset)
    };
    ArRelocation tryParseArRelocation(const std::string& operand) const;

    // Symbol suggestion helper (for fuzzy matching on undefined symbols)
    void updateSymbolSuggestions();
    std::string getSuggestionForSymbol(const std::string& undefined) const;

    // Overflow/Underflow checking helpers (Phase 1.3 — gated by flags)
    void checkImmediateOverflow(uint32_t value, int line, int col);
    void checkAddressOverflow(uint32_t address, AddressingMode mode, int line, int col);
    void checkImmediateUnderflow(int32_t value, int line, int col);
    void checkAddressUnderflow(int32_t address, int line, int col);

    struct ProcContext {
        std::string name;
        int totalParamSize;
        std::map<std::string, int> localArgs;

        // Function attribute metadata (ZP calling convention)
        ZpMask zpUsesMask;              // (#360: the addresses themselves)
        ZpMask zpClobbersMask;
        ZpMask zpReleaseMask;
        uint8_t regClobbersMask = 0;   // bit 0=A, 1=X, 2=Y, 3=Z
        uint8_t flagClobbersMask = 0;  // bit 0=C, 1=N, 2=Z, 3=V
        uint8_t funcFlags = 0;         // bit 0=leaf, bit 1=interrupt-safe
        uint16_t frameSize = 0;        // activation record / frame size in bytes (Phase 2)
        bool hasFuncAttrs = false;     // true if any .zp_*/reg_*/flag_* directive was used
        bool unnamed = false;          // bare `proc` (no name): its attributes reach no symbol
        bool warnedUnnamed = false;
        std::map<int, int64_t> paramConstants;  // parameter index → constant value (.param_const directives)
        std::vector<int> paramSizes;   // parameter index → size in bytes (.param_sizes directive)
        // .zar start, len: base-page bytes start..start+len-1 are this
        // function's own (linker-placed): operands there are relocated
        // against <name>__zar
        int zarStart = -1;
        int zarLen = 0;
    };

    // Function attribute metadata (for .o45 export)
    const std::multimap<uint32_t, std::shared_ptr<ProcContext>>& getProcedures() const { return procedures; }

    // .zpsym name, start, len: base-page bytes start..start+len-1 stand for
    // the linker-placed variable name (cc45 __zp globals): in an object,
    // operands there are relocated against it
    struct ZpSym { std::string name; int start = 0, len = 0; };
    std::vector<ZpSym> zpSyms;
    int bpTop = -1;   // .bptop: the object's register-pool end (-1: from its operands)
    int bpIndex = 0;  // .bpindex N: the bytes indexed base-page operands reach (0: all above)
    std::vector<std::pair<int, int>> bpReserve;   // .bpreserve lo, hi: base-page bytes the object keeps (#1075)
    const ZpSym* zpSymAt(uint32_t v) const {
        for (const auto& z : zpSyms) if (v >= (uint32_t)z.start && v < (uint32_t)(z.start + z.len)) return &z;
        return nullptr;
    }

    // Array metadata (for expr array indexing)
    struct ArrayInfo {
        uint32_t elementSize;
        std::vector<uint32_t> dimensions;
        std::vector<uint32_t> strides;  // stride[i] = product(dimensions[i+1..]) * elementSize
    };
    const ArrayInfo* getArrayInfo(const std::string& name) const {
        auto it = arrayInfos.find(name);
        return it != arrayInfos.end() ? &it->second : nullptr;
    }

    // Segment info accessors (for .o45 output)
    struct SegmentView {
        std::string name;
        uint32_t startAddress;
        uint32_t endAddress; // startAddress + size
        uint32_t size;
    };
    std::vector<SegmentView> getSegmentViews() const;
    const std::map<std::string, Symbol>& getSymbolTable() const { return symbolTable; }

    // Source-level line map (for debug info)
    struct LineEntry {
        uint32_t address;
        std::string file;
        int line;
        std::string segment;   // the segment the address is in
    };
    const std::vector<LineEntry>& getLineMap() const { return lineMap_; }

private:
    bool isPass1_ = true; // Flag to indicate if we are in pass 1 of assembly
    bool addressesFinalized_ = false; // Flag to prevent symbol address updates after pass2
    std::vector<AssemblerToken> tokens;
    size_t pos;
    uint32_t pc;
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
    std::set<std::string> warningSeen_;
    uint32_t firstOrgAddress = 0xFFFFFFFF;
    std::map<std::string, Symbol> symbolTable;
    SymbolSuggester symbolSuggester_;  // For fuzzy matching on undefined symbols
    std::vector<std::string> scopeStack;
    int nextScopeId = 0;
    std::string currentLocalScope_; // last non-@ label for auto-scoping @ labels

    std::shared_ptr<ProcContext> currentProc;
    // (by address; procs of different segments can share one: a multimap)
    std::multimap<uint32_t, std::shared_ptr<ProcContext>> procedures;
    uint8_t framePointerZP = 0; // 0 = disabled; when set, stack ops use ($FP),Y
    bool sacMode = false; // When true, FP contains AR address directly (use direct addressing)

    struct Segment {
        std::string name;
        uint32_t pc = 0;
        uint32_t startAddress = 0xFFFFFFFF;
        bool hasOrg = false;
    };
    std::map<std::string, std::shared_ptr<Segment>> segments;
    std::shared_ptr<Segment> currentSegment;
    std::vector<std::shared_ptr<Segment>> segmentOrder;
    std::vector<std::string> segmentStack;
    std::vector<std::string> requestedSegmentOrder;

    // .global / .extern / .weak tracking
    std::set<std::string> globalSymbols;         // symbols declared with .global
    // #864: where pass 1 defined each name (a label, an equate, a .var, a
    // .const, a proc): a proc may not take a name defined otherwise, nor an
    // equate / .var a proc's (uses resolved to the proc's code, silently)
    struct NameDef { std::string kind; int line = 0; };
    std::map<std::string, NameDef> nameDefs_;
    std::set<int> zpYWarned_;                    // operand tokens already warned for zp → absolute
    std::set<std::string> weakSymbols;           // symbols declared with .weak
    std::vector<std::string> externSymbols;      // symbols declared with .extern (ordered)
public:
    // The procs with a .zar block, where it is declared (#716: ca45 -c warns
    // when the block's size, cc45.zarsize.<proc>, is not exported)
    struct ZarBlock { std::string proc, file; int line; };
    std::vector<ZarBlock> zarBlocks;
    std::vector<std::string> binaryFiles;   // .binary / .incbin / .import binary files read (-MD)
private:
    std::map<std::string, uint32_t> externIndex; // name -> index in externSymbols

    std::map<std::string, ArrayInfo> arrayInfos;

    // Source-level debug tracking
    std::string currentSourceFile_;
    std::vector<std::string> tokenFiles_;
    int currentSourceLine_ = 0;
    std::vector<LineEntry> lineMap_;

public:
    struct Statement {
        enum Type { NONE, INSTRUCTION, DIRECTIVE, EXPR, BASIC_UPSTART, MUL, DIV, STACK_INC, STACK_DEC, STACK_INC8, STACK_DEC8,
                    ADD16, SUB16, AND16, ORA16, EOR16, CMP16, LDW, STW, SWAP, ZERO,
                    NEG16, NOT16, CHKZERO8, CHKZERO16, CHKNONZERO8, CHKNONZERO16, BRANCH16, SELECT, CALL,
                    PTRSTACK, PTRDEREF, LDWF, STWF, INCF, DECF, PHW_STACK, ASW, ROW, ASR16, LSL16, LSR16, ROL16, ROR16, ABS16,
                    ADDS16, SUBS16, CMP_S16, NEG_S16, ABS_S16, ASR_S16, LSL_S16, LSR_S16, ROL_S16, ROR_S16, SXT8,
                    LDA_STACK, STA_STACK,
                    LDX_STACK, LDY_STACK, LDZ_STACK,
                    STX_STACK, STY_STACK, STZ_STACK,
                    LDAX, LDAY, LDAZ, STAX, STAY, STAZ, FILL, COPY, PUSH, POP,
                    MUL_S16, MUL_S32, DIV_S16, DIV_S32, MOD16, MOD_S16, MOD32, MOD_S32,
                    LDA_FP, STA_FP, LDAX_FP, STAX_FP, LDAY_FP, STAY_FP, LDAZ_FP, STAZ_FP, LDAXYZ_FP, STAXYZ_FP, LEAX_FP, MOVE_FP, INC_FP, DEC_FP, INC16_FP, DEC16_FP,
                    LDA_PARAM, STA_PARAM, LDX_PARAM, STX_PARAM, LDY_PARAM, STY_PARAM, LDZ_PARAM, STZ_PARAM, LDAX_PARAM, STAX_PARAM, LDAY_PARAM, STAY_PARAM, LDAZ_PARAM, STAZ_PARAM, LDAXYZ_PARAM, STAXYZ_PARAM, LEAX_PARAM,
                    LDA_LOCAL, STA_LOCAL, LDX_LOCAL, STX_LOCAL, LDY_LOCAL, STY_LOCAL, LDZ_LOCAL, STZ_LOCAL, LDAX_LOCAL, STAX_LOCAL, LDAY_LOCAL, STAY_LOCAL, LDAZ_LOCAL, STAZ_LOCAL, LDAXYZ_LOCAL, STAXYZ_LOCAL, LEAX_LOCAL,
                    BFEXT, BFEXT16, BFEXT32, BFINS, BFINS_SP, BFINS_IND, BFINS16, BFINS16_SP, BFINS16_IND, BFINS32, BFINS32_SP, BFINS32_IND,
                    ADD32, SUB32, AND32, ORA32, EOR32, CMP32, NEG32, NOT32, ABS32,
                    LSL32, LSR32, ROL32, ROR32, ASR32, SXT16,
                    ADDS32, SUBS32, CMP_S32, NEG_S32, ABS_S32,
                    ASR_S32, LSL_S32, LSR_S32, ROL_S32, ROR_S32,
                    STRUCT_ELEM } type = NONE;
        Instruction instr;
        Directive dir;
        std::string label;
        uint32_t address = 0;
        int size = 0;
        int line = 0;
        int bpIndex = 0;             // .bpindex in force (0: an indexed operand reaches any byte above it)
        std::string scopePrefix;
        std::string localLabelScope; // auto-scope for @ label resolution
        std::string segmentName;
        std::shared_ptr<ProcContext> procCtx;

        // EXPR specific
        std::string exprTarget;
        int exprTokenIndex = -1;

        // BASIC_UPSTART specific
        int basicUpstartTokenIndex = -1;
        bool operandIsExpr = false;   // simulated-op operand is an expression (instr.operand is set to its value before emitting)
        int basicUpstartDigits = 4;   // decimal digits of the SYS address (the stub is 8 + digits bytes)

        // MUL specific
        int mulWidth = 8;
        // mul.16 .AX, b whose b the optimizer stored into the multiplier's
        // second argument ($D774) itself: the expansion does not copy it (#1272)
        bool mulArg2Set = false;

        // the assembly file it is in when not the main source (an #include's)
        std::string asmFile;
        // Source-level debug info (set by .loc directive)
        std::string sourceFile;
        int sourceLine = 0;

        bool deleted = false;
        bool seqRoutine = false;   // part of a routine SeqExtract made (not extracted again)
        bool noOpt = false;        // between .noopt_start and .noopt_end: no pass changes it
        bool hyperTrap = false;    // a hypervisor trap ($D640-$D67F write) or the instruction after it (#1245)
        bool selfModified = false; // a store writes into it (sta lbl+1): left as written, #394
        bool lowered6502 = false;  // --target=c64: a 6502 sequence lower6502() wrote (noOpt each pass)
        bool noSeqExtract = false; // between .opt NoSeqExtract and .opt SeqExtract (#394)
        bool reportedLoopInline = false; // -Roptimizer said SeqExtract left its loop inline
        bool reportedDead = false; // -Roptimizer has reported it left out after a return (#365)
        int padFillFrom = -1;      // (.pad, __budget exact's, #773) its bytes from here on: filler, not code
        std::vector<std::pair<uint32_t, uint32_t>> padLoops;   // (.pad) its delay loops: a dex's offset, its times
        std::vector<uint8_t> bytes; // Captured machine code for listing

        // Branch offset resolved during pass2 convergence — used by generator
        int32_t resolvedBranchOffset = 0;
        bool hasBranchOffset = false;

        // Simulated op dispatch: set at parse time, used for both sizing and emission
        using SimOpEmitFn = void(*)(AssemblerParser*, M65Emitter&, Statement*);
        SimOpEmitFn emitFn = nullptr;

        bool isSimulatedOp() const { return emitFn != nullptr; }

        bool is16BitOp() const {
            switch (type) {
                case ADD16: case SUB16: case AND16: case ORA16: case EOR16:
                case CMP16: case NEG16: case NOT16: case ABS16:
                case ADDS16: case SUBS16: case CMP_S16: case NEG_S16: case ABS_S16:
                case ASR16: case LSL16: case LSR16: case ROL16: case ROR16:
                case ASR_S16: case LSL_S16: case LSR_S16: case ROL_S16: case ROR_S16:
                case LDW: case STW: case LDAX: case LDAY: case LDAZ:
                case STAX: case STAY: case STAZ:
                    return true;
                default:
                    return false;
            }
        }
    };
    std::deque<std::unique_ptr<Statement>> statements;
    // What A, X, Y and Z held at a branch to a local label, by the label (the
    // optimizer's last pass 2 sweep, for a backward branch: the next sweep
    // starts the label with it; AssemblerOptimizer)
    // (reset: the last label before the branch that reset everything; code:
    // a fingerprint of the statements from it to the branch, which must be
    // the same where the next sweep uses the registers: a later pass of the
    // sweep may have removed what set them)
    struct BranchRegs {
        const Statement* branch = nullptr;
        const Statement* reset = nullptr;
        size_t code = 0;
        std::array<ValueInfo, 4> regs;
        // the base-page bytes each holds too (stored from it, or the same
        // constant: #350, a ?: result stored on both paths)
        std::array<std::bitset<256>, 4> stored;
    };
    std::map<std::string, BranchRegs> branchRegs;

private:
    void switchSegment(const std::string& name);

    const AssemblerToken& peek() const;
    const AssemblerToken& advance();
    bool match(AssemblerTokenType type);
    const AssemblerToken& expect(AssemblerTokenType type, const std::string& message);

    // Error reporting helpers — ensure all errors have file:line:col format
    void errorAt(int line, int col, const std::string& msg);
    [[noreturn]] void throwAt(int line, int col, const std::string& msg);
    void errorAtStmt(const Statement* stmt, const std::string& msg);

    int calculateInstructionSize(const Instruction& instr, uint32_t currentAddr = 0, const std::string& scopePrefix = "", const Statement* stmt = nullptr);
    int calculateDirectiveSize(const Directive& dir, uint32_t currentAddr = 0, const Statement* stmt = nullptr);
    void warnUnknownDirective(const AssemblerToken& tok);
    std::set<std::string> warnedDirectives_;
    int calculateExprSize(int tokenIndex, const std::string& scopePrefix = "");
    uint32_t evaluateExpressionAt(int index, const std::string& scopePrefix = "");
    bool exprSymbolsDefined(int index, const std::string& scopePrefix) const;
    void resolveExprOperand(Statement* s);
    uint32_t orgAddress(Statement* s);
    void emitExpressionCode(std::vector<uint8_t>& binary, const std::string& target, int tokenIndex, const std::string& scopePrefix = "");
    void emitMulCode(std::vector<uint8_t>& binary, int width, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitDivCode(std::vector<uint8_t>& binary, int width, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitStackIncDecCode(std::vector<uint8_t>& binary, bool isInc, int tokenIndex, const std::string& scopePrefix = "");
    void emitStackIncDec8Code(std::vector<uint8_t>& binary, bool isInc, int tokenIndex, const std::string& scopePrefix = "");
    void emitAddSub16Code(std::vector<uint8_t>& binary, bool isAdd, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitBitwise16Code(std::vector<uint8_t>& binary, const std::string& mnemonic, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitCMP16Code(std::vector<uint8_t>& binary, const std::string& src1, int tokenIndex, const std::string& scopePrefix = "");
    void emitCMP_S16Code(std::vector<uint8_t>& binary, const std::string& src1, int tokenIndex, const std::string& scopePrefix = "");
    void emitLDWCode(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "", bool forceStack = false);
    void emitSTWCode(std::vector<uint8_t>& binary, const std::string& src, int tokenIndex, const std::string& scopePrefix = "", bool forceStack = false);
    void emitLDA_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitSTA_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitLDX_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitLDY_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitLDZ_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitSTX_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitSTY_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitSTZ_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitSwapCode(std::vector<uint8_t>& binary, const std::string& r1, int tokenIndex, const std::string& scopePrefix = "");
    void emitZeroCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitNegNot16Code(std::vector<uint8_t>& binary, bool isNeg, const std::string& operand, int tokenIndex, const std::string& scopePrefix = "");
    void emitABS16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitChkZeroCode(std::vector<uint8_t>& binary, bool is16, bool isInverse, int tokenIndex, const std::string& scopePrefix = "");
    void emitBranch16Code(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitSelectCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitPtrStackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitPtrDerefCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitFillCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "", bool forceStack = false);
    void emitMoveCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "", bool forceStack = false);
    void emitFlatMemoryCode(std::vector<uint8_t>& binary, const std::string& mnemonic, int tokenIndex, const std::string& scopePrefix = "");
    void emitPHWStackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitASWCode(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitROWCode(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitLSL16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitLSR16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitROL16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitROR16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitASR16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitSXT8Code(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitSXT16Code(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitAddSub32Code(std::vector<uint8_t>& binary, bool isAdd, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitBitwise32Code(std::vector<uint8_t>& binary, const std::string& mnemonic, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitCMP32Code(std::vector<uint8_t>& binary, const std::string& src1, int tokenIndex, const std::string& scopePrefix = "");
    void emitCMP_S32Code(std::vector<uint8_t>& binary, const std::string& src1, int tokenIndex, const std::string& scopePrefix = "");
    void emitNegNot32Code(std::vector<uint8_t>& binary, bool isNeg, const std::string& operand, int tokenIndex, const std::string& scopePrefix = "");
    void emitABS32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitLSL32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitLSR32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitROL32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitROR32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitASR32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitPushPopCode(std::vector<uint8_t>& binary, bool isPush, int tokenIndex, const std::string& scopePrefix = "");
    void emitMulS16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitMulS32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitDivS16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitDivS32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitMod16Code(std::vector<uint8_t>& binary, bool isSigned, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    void emitMod32Code(std::vector<uint8_t>& binary, bool isSigned, const std::string& dest, int tokenIndex, const std::string& scopePrefix = "");
    bool isStackRelativeOperand(int tokenIndex, uint32_t& offset, const std::string& scopePrefix, const Statement* stmt = nullptr);

    // Frame-pointer pseudo-ops
    void emitLDA_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitSTA_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitLDAX_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitSTAX_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitLDAY_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitSTAY_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitLDAZ_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitSTAZ_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitLDAXYZ_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitSTAXYZ_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitLEAX_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");
    void emitMOVE_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix = "");

    // Bitfield pseudo-ops
    void emitBFExtCode(std::vector<uint8_t>& binary, bool is16, int tokenIndex, const std::string& scopePrefix = "");
    void emitBFInsCode(std::vector<uint8_t>& binary, bool is16, int mode, int tokenIndex, const std::string& scopePrefix = "");

    struct FrameAccessInfo {
        bool isFrame = false;
        uint16_t fpOff = 0;
        uint16_t yOff = 0;
    };
    FrameAccessInfo resolveFrameAccess(int tokenIndex, const std::string& scopePrefix);

    uint32_t moveDmaFirstCopyAddr_ = 0xFFFFFFFF;
    uint32_t moveDmaListAddr_      = 0xFFFFFFFF;
    uint32_t fillDmaFirstFillAddr_ = 0xFFFFFFFF;
    uint32_t fillDmaListAddr_      = 0xFFFFFFFF;
};
