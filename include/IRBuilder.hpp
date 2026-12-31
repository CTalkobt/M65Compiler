#pragma once
#include "FarPointer.hpp"
#include "AST.hpp"
#include "ConstEval.hpp"
#include "IR.hpp"
#include "TypeSystem.hpp"
#include "SourceLocationTracker.hpp"
#include "LintFix.hpp"
#include <map>
#include <functional>
#include <set>
#include <string>
#include <vector>
#include <deque>

// (the context of ConstEval, cc45's constant evaluator: sizes and alignments)
class IRBuilder : public ASTVisitor, public ConstEvalContext {
public:
    // the library's ZP-convention routines (C names), read from the library
    // by the pipeline (CompilationPipeline.cpp, #374)
    static void setLibraryZpRoutines(std::set<std::string> names);

    IRBuilder();

    void generate(TranslationUnit& unit);
    void setSourceInfo(const std::string& filename);
    void emitWarning(const std::string& warning);
    // cl45 (#199): a rule's finding, where the builder knows an expression's
    // type; set in lint mode only. A warning cc45 gives itself that a rule
    // covers goes through lintOr (to the rule in lint mode, else as before).
    // (hint: what the fix is, CLint makes its edits from the text; #1218)
    std::function<void(const std::string& id, const std::string& file, int line, int col, const std::string& msg,
                       const lint::FixHint& hint)> lintReport;
    void lintOr(const std::string& id, const std::string& file, int line, int col, const std::string& msg, bool note = false,
                const lint::FixHint& hint = {});
    void setExternalUsedVars(const std::set<std::string>& vars) { externalUsedVars_ = vars; }
    const ir::Module& getModule() const { return module_; }
    ir::Module& getModule() { return module_; }
    SourceLocationTracker& getSourceTracker() { return sourceTracker_; }
    const SourceLocationTracker& getSourceTracker() const { return sourceTracker_; }
    bool hasErrors() const { return !errors_.empty(); }
    const std::vector<std::string>& getErrors() const { return errors_; }
    const std::vector<std::string>& getWarnings() const { return warnings_; }
    bool warningAlreadyPrinted(size_t i) const { return printedWarnings_.count(i) > 0; }

    bool zpCallMode = false;
    bool staticAllocMode = false;  // -fstaticalloc (SAC)
    bool inlineFunctions = false;
    int maxInlineIRSize = 11;  // -fmax-inline-ir-size / #pragma cc45 max_inline_ir_size
    int maxUnrollBytes = 128;  // -fmax-unroll-bytes / #pragma cc45 max_unroll_bytes: largest unrolled code
    bool devirtualize = true;
    bool loopIdioms = false;     // -f[no-]loop-idioms: copy / fill loops as memmove / memset (#323)    // -f[no-]devirtualization: single-implementation virtual calls -> direct calls
    bool futureWarnings = false; // --future: warn when #pragma cc45 optimize(...) names an unimplemented optimization
    bool allowImplicitFunctionDecl = false;  // -fimplicit-function-declaration
    bool assumeCheck = false;   // -fassume-check: each __assume tested, a trap when false (#768)
    // -ffar-span / #pragma cc45 far_span (#1140): far pointer ± n carries
    // through all 32 bits; otherwise the result stays in the pointer's 16 MB
    // segment (ir::Inst::inSeg)
    bool farSpan = false;
    bool foldStringBuiltins = true;          // -fno-builtin: strlen("..") etc. from the library
    // -f[no-]auto-striped (#1272; on at -O2 / -O3 / -Os): a static array
    // used only as a[i] (a[i].m) and sizeof, with a run-time index, kept as
    // if declared __striped (IRBuilderStriped.cpp: scanAutoStriped)
    bool autoStriped = false;
    std::ostream* autoStripedTrace = nullptr;   // -Roptir: "[auto-striped] ..." lines
    int stringCompareInlineBytes = 1;        // strcmp(x, "lit") == 0 inline up to this many bytes compared (-O3: 8)
    bool strcpyLiteralAsMemcpy = false;      // strcpy(d, "lit") as memcpy (-O3: faster, 8 bytes more a call)

    // ASTVisitor interface
    void visit(IntegerLiteral& node) override;
    void visit(FloatLiteral& node) override;
    void visit(StringLiteral& node) override;
    void visit(VariableReference& node) override;
    void visit(Assignment& node) override;
    void visit(BinaryOperation& node) override;
    void visit(UnaryOperation& node) override;
    void visit(ConditionalExpression& node) override;
    void visit(GenericSelection& node) override;
    void visit(InitializerList& node) override;
    void visit(ArrayAccess& node) override;
    void visit(FunctionCall& node) override;
    void visit(MemberAccess& node) override;
    void visit(CastExpression& node) override;
    void visit(CompoundLiteral& node) override;
    void visit(AlignofExpression& node) override;
    void visit(SizeofExpression& node) override;
    void visit(VariableDeclaration& node) override;
    void visit(ReturnStatement& node) override;
    void visit(BreakStatement& node) override;
    void visit(ContinueStatement& node) override;
    void visit(SwitchContinueStatement& node) override;
    void visit(GotoStatement& node) override;
    void visit(LabelledStatement& node) override;
    void visit(ExpressionStatement& node) override;
    void evalForEffect(Expression* e);              // (#1230)
    bool readsVolatile(Expression* e);
    bool nameVolatile(const std::string& name);
    bool pointsToVolatile(Expression* p);
    bool memberVolatile(MemberAccess& m);
    void visit(IfStatement& node) override;
    void visit(WhileStatement& node) override;
    void visit(DoWhileStatement& node) override;
    void visit(ForStatement& node) override;
    void visit(RepeatStatement& node) override;
    void visit(SwitchStatement& node) override;
    void visit(CaseStatement& node) override;
    void visit(DefaultStatement& node) override;
    void visit(AsmStatement& node) override;
    void visit(StaticAssert& node) override;
    void visit(EnumDefinition& node) override;
    void visit(StructDefinition& node) override;
    void visit(CompoundStatement& node) override;
    void visit(StatementExpression& node) override;
    void visit(FunctionDeclaration& node) override;
    void visit(BuiltinVaStart& node) override;
    void visit(BuiltinVaArg& node) override;
    void visit(CpuRegisterAccess& node) override;
    void visit(CpuFlagAccess& node) override;
    void visit(BitSelect& node) override;
    // __bit / __bits (#204): the operand's integer type (VOID after an
    // error), and a write: op "=" or op= with rhs, or ++/-- (rhs null; post:
    // the value is the old field), the operand read once and written once
    ir::Type bitSelectUnit(BitSelect& node);
    // _Bool (and __bit): a value converted to it is 0 or 1 (C11 6.3.1.2)
    static bool isBoolType(const std::string& t) { return t == "_Bool" || t == "bool" || t == "__bit"; }
    ir::Operand emitBoolConvert(ir::Operand v, const ir::SourceLoc& sl);
    bool nonNullAddress(Expression& e) override;   // (ConstEvalContext)
    bool numericAddress(UnaryOperation& addr, int64_t& out) override;   // offsetof (#639)
    // Fixed point (#72, IRBuilderFixed.cpp): __fixed(I, F), named __fixedI_F;
    // a type's code is (bits << 8) | F, 0 when not fixed
    static int fixedFracOf(const std::string& typeName);   // its code (0: not fixed)
    static std::string fixedTypeName(int code);
    static int fixedCombine(int a, int b);                  // two operands' type (-1: needs a cast)
    int fixedFrac(Expression* e);                           // e's type's code (0: not fixed)
    bool fixedConstRaw(Expression* e, int code, int64_t& raw);
    ir::Operand fixedOp(ir::Op op, ir::Operand a, ir::Operand b, ir::Type t, const ir::SourceLoc& sl);
    ir::Operand fixedShiftDown(ir::Operand v, int n, ir::Type t, const ir::SourceLoc& sl);
    ir::Operand fixedValue(Expression* e, int code, const ir::SourceLoc& sl);
    ir::Operand fixedTo(ir::Operand raw, int code, ir::Type t, bool isSigned, const ir::SourceLoc& sl);
    bool emitFixedBinary(BinaryOperation& node);
    void fixedConvertTo(std::unique_ptr<Expression>& e, const std::string& targetType, int ptr);
    // BCD (#771, IRBuilderFixed.cpp)
    int bcdDigits(Expression* e);
    bool bcdConstRaw(Expression* e, int digits, int64_t& raw);
    void bcdCall(const char* fn, Expression& at, std::vector<std::unique_ptr<Expression>*> args);
    ir::Operand bcdValue(Expression* e, int digits);
    bool emitBcdBinary(BinaryOperation& node);
    bool emitBcdCast(CastExpression& node);
    bool emitBcdUnary(UnaryOperation& node);
    void bcdConvertTo(std::unique_ptr<Expression>& e, const std::string& targetType, int ptr);
    const FunctionDeclaration* returningFunction();         // the function (or the inlined one) a return is of
    bool returnsBool();                                     // the function (or the inlined one) returns _Bool
    std::map<std::string, std::vector<bool>> functionParamBool_;   // its _Bool parameters
    // __bit variables at file scope (#73): each a bit of a hidden static byte
    // (__bitvarsN, __zbitvarsN for __zp __bit ones), read and written as
    // __bit(byte, n)
    struct BitVar { std::string byte; int bit; };
    std::map<std::string, BitVar> bitVars_;
    std::set<const VariableDeclaration*> packedBitDecls_;
    void packBitVariables(TranslationUnit& tu);
    const BitVar* bitVarOf(Expression* e);
    std::unique_ptr<BitSelect> bitVarSelect(const BitVar& b, ASTNode& at);
    // String functions on literals (#78): a literal's bytes as stored (its
    // encoding applied, no terminator); a const array / pointer that holds
    // one (locals by vreg, file-scope by name)
    bool literalBytes(Expression* e, std::vector<uint8_t>& out);
    std::vector<uint8_t> encodeLiteral(const StringLiteral& s) const;
    std::map<uint32_t, std::vector<uint8_t>> constStrVregs_;
    std::map<std::string, std::vector<uint8_t>> constStrGlobals_;
    void noteConstString(VariableDeclaration& node);
    // strlen / strcmp / strncmp / strcpy of literals: folded or rewritten
    // (true: lastValue_ is the call's value)
    bool foldStringCall(FunctionCall& node, const std::string& declaredName);
    // strcmp(x, "lit") / strncmp(x, "lit", n): as byte compares (x[0] == 'l'
    // && ... ), true when equal; nullptr when not that kind of call
    std::unique_ptr<Expression> stringEqualsExpr(Expression* call);
    // stridx(s, "a", "b", ...) (#79): the candidates' trie as ?: of byte
    // compares on s (inline, -O3)
    std::unique_ptr<Expression> stridxTrie(Expression* s, const std::vector<std::vector<uint8_t>>& cands, ASTNode& at);
    void emitBitSelectWrite(BitSelect& node, const std::string& op, Expression* rhs, bool post, ASTNode& at);
    void visit(LabelAddressExpression& node) override;
    void visit(TranslationUnit& node) override;
    void scanNoOptimize(TranslationUnit& node);
    void checkGlobalRedeclarations(TranslationUnit& node);
    void checkFunctionRedeclarations(TranslationUnit& node);

    void emitConditionBranches(Expression* cond, const std::string& trueLabel,
                               const std::string& falseLabel, ir::SourceLoc sl);

    // Phase 102: Typedef resolution interface
    void registerAllStructDefinitions(TranslationUnit& unit);
    std::string resolveTypedefToStruct(const std::string& typedefName);
    void registerTypedefToStruct(const std::string& typedefName, const std::string& structName);
    void setTypedefMappings(const std::map<std::string, std::string>& typedefToBaseType);

private:
    struct FunctionScope {
        ir::Function* func = nullptr;
        ir::Block* block = nullptr;
        std::map<std::string, ir::Operand> locals;
        std::map<std::string, ir::Type> localTypes;
        std::map<std::string, std::string> localTypeNames;
        std::map<std::string, bool> localSigned;
        std::map<std::string, bool> localPlainUnsigned;
        std::map<std::string, bool> localConst;
        std::map<std::string, bool> localPointsToConst;
        std::map<std::string, bool> localRegister;
        std::map<std::string, ir::Type> localPointedToType;
        std::map<std::string, std::vector<int>> localArrayDims;
        std::map<std::string, std::string> localPointedToTypeName;
        std::map<std::string, int> localPtrLevel;
        std::set<std::string> uplevelNames;
        std::set<uint32_t> usedVregs;
        std::map<std::string, ir::SourceLoc> localDeclLocs;
    };
    std::deque<FunctionScope> functionStack_;

    ir::Module module_;
    SourceLocationTracker sourceTracker_;  // Phase 113: Tracks source locations for DWARF
    ir::Function* currentFunc_ = nullptr;
    ir::Block* currentBlock_ = nullptr;

    // Last expression result (for chaining expression evaluation)
    ir::Operand lastValue_;
    bool computeAddressOnly_ = false;
    bool weakNextFunction_ = false;
    std::map<std::string, bool> optOverrides_;  // #pragma cc45 optimize(...): for the functions that follow
    bool recurseNextFunction_ = false;  // #pragma cc45 recurse

    // Variable tracking: name → allocated vReg (address operand for locals)
    std::map<std::string, ir::Operand> locals_;
    std::map<std::string, ir::Type> localTypes_;
    std::map<std::string, ir::Type> globalTypes_;
    std::map<std::string, std::string> localTypeNames_;
    std::map<std::string, std::string> globalTypeNames_;
    std::map<std::string, bool> localSigned_;  // true if variable was declared signed
    std::map<std::string, bool> globalSigned_; // true if global variable was declared signed
    // a variable's base type written short (#1351's alias classes): 1, 0
    // another spelling; not in the map: not known
    std::map<std::string, int8_t> localShort_, globalShort_;
    int8_t accessShort(Expression* e);
    void noteShort(std::map<std::string, int8_t>& m, const std::string& name, int8_t v);
    // variables of a plain integer type, unsigned only by cc45's default
    // (VariableDeclaration::isPlainUnsigned): ConstantFolder warns about
    // them, so the "unsigned < 0" warning here skips them
    std::map<std::string, bool> localPlainUnsigned_;
    std::map<std::string, bool> globalPlainUnsigned_;
    bool plainUnsignedVar(Expression* e, std::string& name);
    std::map<std::string, bool> localConst_;       // true if variable itself is const
    std::map<std::string, bool> localPointsToConst_; // true if pointed-to data is const (const int *p)
    std::map<std::string, bool> localRegister_;
    std::map<std::string, bool> globalRegister_;
    std::map<std::string, ir::Type> localPointedToType_; // for pointers: the type of *ptr
    std::map<std::string, std::string> localPointedToTypeName_; // for pointers: the type name of *ptr
    std::map<std::string, int64_t> localConstPtrValue_; // constant pointer value (for propagation)
    // the body being built (a function's, an inlined one's) and, per body, the
    // variables it may change after their declaration ("": any), #581
    ASTNode* ptrScanBody_ = nullptr;
    std::map<ASTNode*, std::set<std::string>> ptrWrites_;
    bool pointerNeverChanges(const std::string& name);
    std::map<std::string, ir::Type> globalPointedToType_; // for global pointers
    std::map<std::string, std::string> globalPointedToTypeName_; // for global pointers: the type name of *ptr
    std::map<std::string, std::vector<int>> localArrayDims_; // for stride computation
    std::map<std::string, std::vector<int>> globalArrayDims_; // for stride computation
    std::map<std::string, int> localPtrLevel_;   // declared pointer level (arrays: of the element)
    // In a nested function: the enclosing functions' variables whose types
    // are in the local type maps (they have no locals_ entry: reached through
    // the static chain)
    std::set<std::string> uplevelNames_;
    std::map<std::string, std::vector<int>> paramArrayDims_;  // int a[][M] parameter: {0, M}
    std::map<std::string, std::vector<ir::Operand>> paramVlaDims_;  // run-time inner dims (slots)
    std::map<std::string, std::string> vlaSizeVars_;  // variable-length array -> its size variable
    std::vector<std::unique_ptr<FunctionDeclaration>> vlaAllocaProtos_;  // kept alive
    // Blocks with variable-length arrays: the saved SP and the loop depth
    struct VlaBlock { ir::Operand spSlot; size_t loopDepth; };
    std::vector<VlaBlock> vlaBlocks_;
    void restoreVlaStack(const ir::Operand& spSlot);
    void releaseVlasForJump(size_t depth);
    std::map<std::string, int> globalPtrLevel_;

    // Unused variable tracking
    std::set<uint32_t> usedVregs_;
    std::set<uint32_t> setVregs_;   // locals assigned to (x = ..., x op= ...): "set but not used"
    std::map<std::string, ir::SourceLoc> localDeclLocs_;
    void resetFunctionLocalState();
    // Block scope: the bindings of the names a block's declarations shadow,
    // restored when it ends ({ int a = 5; { int a = 7; } a; })
    std::vector<std::function<void()>> saveShadowed(Statement* decls, bool list);
    // (IRBuilderLoopIdiom.cpp) a copy / fill loop as memmove / memset calls
    bool tryLoopIdiom(ForStatement& node);
    std::set<std::string> volatileNames_;   // variables declared volatile (loop idioms leave them)
    std::set<std::string> volatilePointeeNames_;   // pointers to volatile (volatile T *p; #1230)
    // by function: vRegs holding a volatile read made for its effect alone
    // (REG(x); (void)*p; #1230), whose loads the dead-code pass keeps
    std::map<std::string, std::set<uint32_t>> effectReadVregs_;
    void restoreShadowed(std::vector<std::function<void()>>& r);
    // Struct/union and float returns use a caller-allocated result buffer passed
    // as a hidden first parameter "__sret" (the callee also returns it in AX).
    ir::Operand sretCallBuffer(const std::string& fname, ir::Operand& buf, const ir::SourceLoc& sl);
    void sretCallResult(const std::string& fname, const ir::Operand& buf, const ir::Operand& addr, const ir::SourceLoc& sl);
    // The address of a value with none (a small struct returned in
    // registers): stored into a hidden local first; an address as it is
    ir::Operand addressOfValue(const ir::Operand& v, const ir::SourceLoc& sl);
    void emitMethodCall(const std::string& mangledName, std::vector<ir::Operand> args, const ir::SourceLoc& sl,
                        const ir::Operand* sretBuf = nullptr, const ir::Operand* sretAddr = nullptr);
    std::map<std::string, std::shared_ptr<FuncPtrSignature>> fnPtrSigs_;  // function-pointer variables
    std::map<std::string, std::shared_ptr<FuncPtrSignature>> fnPtrPointeeSigs_;  // fp *p: what *p is (#1341)
    std::map<std::string, std::vector<int>> paramAggSizes_;  // per function: by-copy aggregate param sizes (0 = scalar)
    std::set<std::string> aggCopyParams_;  // current function's by-copy aggregate params
    ir::Operand evalArgument(Expression* arg, int aggSize, const ir::SourceLoc& sl);
    int paramAggSize(const std::string& fname, size_t index);
    static constexpr int ZP_PARAM_BYTES = 32;  // ZP convention parameter block ($10-$2F)
    std::set<std::string> fastcallFunctions_;
    static int zpParamBytes(const std::vector<ir::Type>& types);
    bool usesZpConv(const std::string& fname);
    bool usesZpConvSig(const FuncPtrSignature& sig);
    // A function's address as a value (#1335): in a stack-convention file a
    // ZP-convention function's is its s2z thunk's (__thunk_s2z_<label>),
    // unless it goes where the ZP convention is expected (rawFnValue_: an
    // argument of a library ZP routine, a __fastcall__ pointer)
    std::string fnValueLabel(const std::string& name, const std::string& label);
    bool rawFnValue_ = false;
    // rawFnValue_ for a scope: exactly v where a value's destination type is
    // known (a declaration, an assignment, a call's argument, a struct member:
    // a plain pointer there is not raw whatever encloses it, #1341); else v
    // or the enclosing scope's (a cast to a __fastcall__ pointer)
    struct RawFnValue {
        bool& f; bool old;
        RawFnValue(bool& flag, bool v, bool exact = true) : f(flag), old(flag) { f = exact ? v : (v || old); }
        ~RawFnValue() { f = old; }
    };
    // the function-pointer signature of an lvalue (a variable, a struct
    // member, an element of an array of them), nullptr when not known
    std::shared_ptr<FuncPtrSignature> lvalueFpSig(Expression* e);
    // Functions the unit declares or defines at file scope (a call without a
    // prototype to one of the library's ZP assembly routines uses the ZP
    // convention only when the unit has no function of that name)
    std::set<std::string> unitFunctionNames_;
    std::set<std::string> unitDefinedFunctions_;  // functions with a body in this unit
    std::map<std::string, int> unitCallCounts_;   // direct calls of each name in this unit (#1345)
    // printf("text") as a statement -> putstr / puts (no formatter linked)
    void simplifyPrintfCall(FunctionCall& call);
    // printf-family calls: the conversion hooks their format strings need
    void noteFormatNeeds(FunctionCall& call);
    void needAllFormats();
    void needAllScanFormats();
    std::set<std::string> stackCalledFunctions_;  // stack-mode: callees called with the stack convention
    static bool isLibraryZpRoutine(const std::string& fname);
    static std::set<std::string> libraryZpRoutines_;   // (setLibraryZpRoutines)
    std::map<std::string, std::string> staticRenames_;  // static function -> module-unique symbol
    std::string staticFunctionName(const std::string& name);
    std::string resolvedFunctionName(const std::string& name) const;
    std::string staticAddressLabel(Expression* e);
    // Link-time constant addresses (label + offset) for static initializers
    bool constAddress(Expression* e, std::string& label, int& off);
    bool constLvalue(Expression* e, std::string& label, int& off);
    bool arrayShape(Expression* e, int& elemSize, std::vector<int>& dims);
    int pointeeStride(Expression* e);
    // Compile-time value of a constant expression (ConstEval): a float's,
    // or an integer's as its type says ((signed char)200 is -56); an
    // integer context truncates a float. For static initializers and case
    // labels
    bool evalConstFloat(Expression* e, double& out);
    bool evalConstInt(Expression* e, int64_t& out);
    // __assume(e) (#768): its facts as assume instructions (and with
    // -fassume-check its test first)
    void emitAssume(FunctionCall& node);
    // sizeof as a compile-time constant (not of a variable-length array or
    // a struct with run-time member sizes): a static initializer's value
    bool constSizeof(SizeofExpression& node, int64_t& out);
    int64_t staticSizeof(SizeofExpression& node);
    int alignofValue(AlignofExpression& node);
    // ConstEvalContext
    bool sizeOf(SizeofExpression& node, int64_t& out) override { return constSizeof(node, out); }
    bool alignOf(AlignofExpression& node, int64_t& out) override { out = alignofValue(node); return true; }
    // _Complex support (complex types are struct _Complex_float/_Complex_int)
    std::string complexKindOf(Expression* e);
    bool isAggCopyParam(Expression* e);
    int complexTemp_ = 0;
    std::set<std::string> nestedLabelAddrs_;  // &&label taken inside nested functions
    std::unique_ptr<Expression> cloneSimpleExpr(Expression* e);
    void toComplex(std::unique_ptr<Expression>& e, const std::string& kind);
    bool wideLLLiteral(Expression* e);   // an LL constant beyond a 32-bit signed long (#338)
    std::string wideKindOf(Expression* e);
    void toWide(std::unique_ptr<Expression>& e, const std::string& kind, bool braced);
    void narrowWide(std::unique_ptr<Expression>& e, ir::Type t, bool toBool = false);
    bool currentFuncReturnsStruct();
    static ir::Type regsType(int size);
    bool inlineParamAssigned(Statement* body, const std::string& name);
    bool evalConstComplex(Expression* e, double& re, double& im);
    // C library math functions known without a prototype (as GCC knows its
    // builtins): float signatures registered before the translation unit
    void declareBuiltinPrototypes();
    std::vector<std::unique_ptr<FunctionDeclaration>> builtinProtos_;
    std::set<std::string> builtinProtoNames_;  // not yet declared by the program
    // __builtin_memcpy etc. (#891): the library function the call became
    // ("memcpy") declared as its header does, on the first such call when the
    // program has not declared it; false for a name without a known signature
    bool declareBuiltinLibFunction(const std::string& name);
    std::set<std::string> lazyBuiltinDecls_;   // declared so, for __builtin_ calls only
    // Constant initializer of an aggregate/array global laid out as bytes
    // (struct layout, nested braces, brace elision, designators); false if
    // some element isn't a link-time constant
    // Every __vt member (struct objects with virtual methods, also in arrays
    // and nested members) of an object of this type: (offset, vtable symbol)
    void collectVtableSlots(const std::string& type, int ptrLevel, const std::vector<int>& dims, int base,
                            std::vector<std::pair<int, std::string>>& out);
    // A global/static object: put its __vt pointers in the initial image
    void addVtableWords(ir::Module::GlobalVar& gv, const std::string& type, int ptrLevel, const std::vector<int>& dims);
    bool buildInitImage(ir::Module::GlobalVar& gv, const std::string& type, int ptrLevel,
                        const std::vector<int>& dims, Expression* init);
    struct InitImageCtx;
    bool applyMemberDefaults(InitImageCtx& c, const std::string& type, int ptrLevel, const std::vector<int>& dims);
    bool initLocalAggregate(const ir::Operand& vreg, const std::string& type, int ptr,
                            const std::vector<int>& dims, Expression* init, const ir::SourceLoc& sl);
    bool initObject(InitImageCtx& c, int off, const std::string& type, int ptr, std::vector<int> dims, Expression* e);
    bool initElement(InitImageCtx& c, int off, const std::string& type, int ptr, std::vector<int> dims,
                     InitializerList& list, size_t& idx);
    bool fillAggregate(InitImageCtx& c, int off, const std::string& type, int ptr, std::vector<int> dims,
                       InitializerList& list, size_t& idx, bool braced);
    bool initScalar(InitImageCtx& c, int off, const std::string& type, int ptr, int bitWidth, int bitOffset,
                    Expression* e);
    int objectSize(const std::string& type, int ptr, const std::vector<int>& dims);
    std::set<std::string> methodsEmitted_;  // structs whose methods were lowered
    std::map<std::string, int> sretSize_;      // function name -> result size
    std::set<std::string> sretFloat_;          // ... of which return float/double
    ir::Operand sretDest_;                      // destination for the next sret call
    bool sretDestSet_ = false;
    // Aggregates (struct/union) whose size is not 1, 2 or 4 bytes are copied
    // by address rather than as a scalar value; returns that size, else 0.
    int aggregateBlockSize(const std::string& typeName, int pointerLevel);
    // A function's or function pointer's parameters as ln45 matches calls
    // through pointers: each slot's size ("2_4", "v" after a variadic one)
    std::string ptrSigKey(const std::vector<std::pair<std::string, int>>& params, bool variadic);
    std::string fpSigKey(const FuncPtrSignature* sig);   // "" for none or an unprototyped one
    ir::Operand emitAddressOf(Expression* expr);
    ir::Operand emitPtrOffset(const ir::Operand& base, int offset, const ir::SourceLoc& sl);
    void emitBlockCopy(const ir::Operand& dst, const ir::Operand& src, int size, const ir::SourceLoc& sl);
    // Evaluate an aggregate-valued expression into the memory at dst
    void emitAggregateInto(Expression* expr, const ir::Operand& dst, int size, const ir::SourceLoc& sl,
                           bool dstMayAlias = false);
    // results of && / || (already 0/1), by function: vreg numbers are each
    // function's own (a set of numbers alone said a vreg of a later function
    // was 0/1: x && p took a pointer p as its own truth value)
    std::set<std::pair<const ir::Function*, uint32_t>> boolVregs_;
    bool isBooleanValue(const ir::Operand& v) const;
    bool isBoolExpr(Expression* e);   // a comparison, !, _Bool (#932)
    std::set<std::string> reportedUnused_;  // location keys of warnings already issued (unused names, x < 0)
    // __inline_var (#776): a local or parameter of a byte or pointer type
    // recorded on the function (askedVarNames / askedVarLocs); otherwise a
    // warning naming why (once per declaration)
    void askInlineVar(const std::string& name, const std::string& type, int ptrLevel, bool isArray, bool isVolatile,
                      bool notLocal, const ir::SourceLoc& at, const ir::Operand& vreg);
    // a function with an __inline_var parameter or local (not inlined: its
    // variables are its own code's)
    static bool hasInlineVar(FunctionDeclaration& fd);
    std::set<std::string> externalUsedVars_;
    std::set<std::string> maybeUnused_;   // [[maybe_unused]] names of the function being lowered (#803)

    // Track signedness of last expression result (for comparison op selection)
    bool lastValueSigned_ = false;
    std::set<std::string> currentFuncParams_;

    // String encoding pragma support
    enum class StringEncoding { PETSCII = 0, ASCII = 1, SCREENCODE = 2 };
    StringEncoding currentStringEncoding_ = StringEncoding::PETSCII;
    // A literal's encoding (0 PETSCII, 1 ASCII, 2 screen codes): its @/a/p/s
    // prefix, else the current #pragma encoding
    int stringEncodingOf(const StringLiteral& s) const {
        if (s.isAscii) return 1;
        if (s.prefixEncoding >= 0) return s.prefixEncoding;
        return (int)currentStringEncoding_;
    }

    // Struct layout tracking
    struct IRMemberInfo {
        std::string type;
        int pointerLevel = 0;
        bool isSigned = false;
        bool isConst = false;
        bool isVolatile = false;   // (#825)
        int encoding = -1;         // (#778)
        int8_t isShort = -1;       // (#1351; -1 not known)
        int offset = 0;
        int size = 0;
        std::vector<int> arrayDims;
        int bitWidth = 0;    // 0 = not a bitfield; >0 = width in bits
        int bitOffset = 0;   // bit offset within storage unit
        std::shared_ptr<FuncPtrSignature> funcPtrSig;   // a function pointer member's signature
        std::shared_ptr<Expression> defaultValue;       // the member's default value, a literal (#810)
    };
    struct IRStructInfo {
        std::string name;
        bool isUnion = false;
        std::map<std::string, IRMemberInfo> members;
        std::vector<std::string> memberOrder;
        int totalSize = 0;
        int align = 1;       // largest member / declared alignment (cc45 packs otherwise)
        int naturalAlign = 1; // alignment as a member of an __unpacked struct
        std::string parent;  // the struct it inherits from (struct D : B), or ""
    };
    std::map<std::string, IRStructInfo> structs_;
    // Members' default values (#810)
    std::shared_ptr<Expression> memberDefaultLiteral(const StructMember& m);
    void collectDefaultSlots(const std::string& type, int ptrLevel, const std::vector<int>& dims, int base,
                             std::vector<std::pair<int, const IRMemberInfo*>>& out);
    void addMemberDefaults(ir::Module::GlobalVar& gv, const std::string& type, int ptrLevel, const std::vector<int>& dims);
    // Debug information (#202): a variable's type as a debug type descriptor
    // (u8 s16 char bool f40 void, *T, [N]T, struct:NAME / union:NAME); the
    // structs and unions named, whose layouts generate() writes
    std::string debugType(const std::string& type, int ptrLevel, const std::vector<int>& dims, bool isSigned);
    std::set<std::string> debugStructs_;
    void buildDebugTypes();
    const IRStructInfo* structOf(const std::string& type);  // struct/union or typedef of one
    // no part of an object of this type is volatile (a struct: none of its
    // members, nested ones too; #825)
    bool typeHasNoVolatile(const std::string& type, int ptrLevel, int depth = 0);
    const IRMemberInfo* arrayMemberOf(MemberAccess* ma);
    std::shared_ptr<FuncPtrSignature> callSignature(FunctionCall& node, std::string& calleeName);
    // Alignment of a type (an aligned struct's alignment; 1 otherwise: cc45 packs)
    int typeAlign(const std::string& type, int ptrLevel);
    void checkStaticInitNames(Expression* e);   // undeclared names in a static initializer
    // Natural alignment of a type, as an __unpacked struct aligns its members:
    // a 1/2/4-byte scalar or pointer its size, a struct its naturalAlign
    int naturalAlign(const std::string& type, int ptrLevel);
    // Value of an _Alignas / aligned expression (a constant or _Alignof(type))
    int alignValue(Expression* e);

    // Phase 102: Typedef to struct mapping for resolving typedef'd struct types
    std::map<std::string, std::string> typedefToStruct_; // typedef name → struct name (e.g., "digi_system_t" → "struct digi_system")

    // Break/continue label stack
    struct LoopLabels {
        std::string breakLabel;
        std::string continueLabel;
    };
    std::vector<LoopLabels> loopStack_;
    // building the initializer of a __noescape object: its string literals
    // are kept with it (Issue #301)
    bool initNoescape_ = false;
    // building a static/global initializer: a literal's address is stored
    // there, so it stays resident unless the object is __noescape itself
    bool inStaticInit_ = false;
    struct NoescapeInit {
        bool& flag; bool& init; bool saved, savedInit;
        NoescapeInit(bool& f, bool& i, bool on) : flag(f), init(i), saved(f), savedInit(i) { flag = on; init = true; }
        ~NoescapeInit() { flag = saved; init = savedInit; }
    };
    std::string sectionGlobal(const VariableDeclaration& node);   // __section (Issue #70)
    bool noescapeGlobal(const VariableDeclaration& node);
    int coldDepth_ = 0;     // > 0: building the branch of an if not expected to run
    size_t loopBase_ = 0;   // loopStack_ entries of the function being built (inlined bodies too)

    // Switch tracking
    struct SwitchCtx {
        std::string breakLabel;
        std::string defaultLabel;
        ir::Operand expr;
        struct CaseEntry {
            int64_t minVal;
            int64_t maxVal;  // == minVal for single cases
            bool isRange;
            std::string label;
        };
        std::vector<CaseEntry> cases;
        bool hasDefault = false;
        // continue <value> / continue default in the body: the selector is a
        // slot the statement stores a new value into before jumping back to
        // the dispatch (dispatchLabel)
        bool hasSwitchContinue = false;
        ir::Operand selSlot;
        std::string dispatchLabel;
    };
    std::vector<SwitchCtx> switchStack_;

    // Label generation
    int nextLabel_ = 0;
    std::string newLabel(const std::string& prefix = "L");

    // Track called function names for extern resolution
    std::set<std::string> calledFunctions_;
    std::set<std::string> definedFunctions_;
    std::map<std::string, ir::Type> functionReturnTypes_;
    std::map<std::string, bool> functionReturnSigned_;  // Signedness of return type
    std::map<std::string, std::vector<ir::Type>> functionParamTypes_;
    std::map<std::string, std::vector<bool>> functionParamSigned_;
    std::set<std::string> variadicFunctions_;
    std::set<std::string> regparmFunctions_;
    std::set<std::string> structReturningFunctions_;  // Functions that return struct by value
    ir::Operand structReturnPtr_;  // Hidden return pointer parameter for current function (-1 if none)

    // Inline function support: store AST nodes for inline-eligible functions
    std::map<std::string, FunctionDeclaration*> inlineCandidates_;
    std::set<std::string> alwaysInlineNames_;   // always_inline: bypass size limits
    std::set<std::string> noInlineNames_;       // noinline: never expand
    std::map<std::string, bool> carryDecl_;     // __carry or not, as first declared (#770)
    std::map<std::string, bool> regsDecl_;      // __regs or not, as first declared (#770)
    int budgetBlocks_ = 0;                      // __budget blocks so far: their numbers (#773)
    std::set<std::string> noOptimizeNames_;     // #pragma cc45 optimize(off): as written
    std::set<std::string> warnedRecursiveInline_;
    void warnRecursiveForcedInline(const std::string& name, ASTNode& at);
    std::map<std::string, FunctionDeclaration*> allFunctions_;
    std::map<std::string, bool> parsedStructIsFinal_; // struct name → isFinal
    std::set<std::string> inlineExpansionStack_;  // recursion guard
    static constexpr int INLINE_MAX_STMTS = 20;   // max body statements for auto-inline
    ir::Operand inlineReturnTarget_;               // vreg for inlined return value
    std::string inlineReturnLabel_;                // merge label for inlined returns
    std::string inlineSourceFunc_;                 // callee function name during inline expansion (for asm rewriting)
    ir::SourceLoc inlineCallLoc_;                  // the outermost inlined call's location (emit gives it to the body's instructions)

    // Track function parameter info for const-qualification warnings
    struct ParamInfo { bool isConst = false; int pointerLevel = 0; };
    std::map<std::string, std::vector<ParamInfo>> funcParamInfo_;

    // Error and warning reporting
    std::vector<std::string> errors_;
    std::vector<std::string> warnings_;
    std::set<size_t> printedWarnings_;  // indices emitted immediately by emitWarning

    friend class CaseCollector;

    // Helper: emit an instruction to the current block
    void emit(ir::Inst inst);
    void forwardJsrRegisters(ir::Inst& asmInst);

    // Helper: create a new block and make it current
    ir::Block& startBlock(const std::string& label);

    // Helper: allocate a new vReg
    ir::Operand allocVreg(ir::Type t);

    struct IRTypeInfo {
        ir::Type type = ir::Type::VOID;
        std::string typeName; // Original C type name (e.g. "struct Point")
        bool isSigned = false;
        ir::Type pointedToType = ir::Type::VOID; // if type == PTR
        int totalSize = 0;
        // a pointer's levels down to typeName (1: it points at a typeName;
        // 0: not known), so *p of a char ** is a char *, and **p a char
        int ptrDepth = 0;
    };
    bool completePointee(const IRTypeInfo& ti, const std::string& file, int line, int col);

    IRTypeInfo getExprTypeInfo(Expression* expr);
    uint8_t aliasClassOf(Expression* e, ir::Type t);   // a load's (#1351)
    // cl45: a wider integer stored in a narrower one without a cast
    // (mega65-implicit-narrowing); what: "'c'" or "the initializer of 'c'"
    IRTypeInfo condArmInfo(Expression* e);   // a ?: operand's type (#612)
    void lintNarrowing(const IRTypeInfo& to, Expression* value, const ASTNode& at, const std::string& what);
    lint::FixHint signedHint(const std::string& name) const;
    struct LintPos { std::string file; int line = 0, col = 0; };
    std::map<std::string, LintPos> lintParamAt_;   // a plain parameter's name: where it is declared
    // cl45: / % >> of plain (unsigned) operands that standard C computes signed
    void lintPlainArith(BinaryOperation& node);
    std::set<std::string> lintPlainParams_;   // the function's plain (unsigned by default) parameters
    std::set<const void*> lintSeen_;   // nodes already judged (a function can be lowered twice)
    bool signedDefault_ = false;       // the function being built was parsed under signed_default (#612)
    static IRTypeInfo fixedInfo(int code);   // a fixed-point type's (IRBuilderFixed.cpp)
    static IRTypeInfo bcdInfo(int digits);   // a BCD type's (#771)
    // Far pointers (#68, IRBuilderFar.cpp): what a far pointer reaches
    struct FarElem {
        std::string type;
        int ptrLevel = 0;
        bool isSigned = false;
        std::vector<int> dims;   // an array member
        int bitWidth = 0;
        int bitOffset = 0;
        bool near = false;       // reached through a near pointer (base page)
    };
    bool farUsed_ = false;            // a far pointer type was seen (mapType)
    // __bank(n) variables (#69): reached as far objects through a hidden
    // 4-byte address (a static global of this file, .dword <sym>)
    struct BankedVar {
        std::string ref;      // the hidden address's symbol
        FarElem elem;
    };
    std::map<std::string, BankedVar> bankedVars_;
    void declareBanked(VariableDeclaration& node);
    std::string farTempName_;         // the hidden far pointer of one operation
    std::string farTypeOf(Expression* e);
    FarElem farPointeeOf(const std::string& farType);
    int farElemSize(const FarElem& el);
    IRTypeInfo farElemInfo(const FarElem& el);
    ir::Operand farValue(Expression* e, bool near = false);
    ir::Operand farOffset(const ir::Operand& base, const ir::Operand& offset, bool subtract, ASTNode& at,
                          bool near = false);
    ir::Operand farScaled(Expression* index, int size, ASTNode& at, bool near = false);
    bool farLvalue(Expression* e, FarElem& el, ir::Operand* addr);
    bool farExprTypeInfo(Expression* e, IRTypeInfo& out);
    bool farError(ASTNode& at, const std::string& msg);
    bool emitFarRead(Expression& e);
    ir::Type farMoveType(const FarElem& el);
    ir::Operand farLoadValue(const FarElem& el, const ir::Operand& a, ASTNode& at);
    void farStoreValue(const FarElem& el, const ir::Operand& a, ir::Operand v, ASTNode& at);
    void farCopy(const ir::Operand& p, const ir::Operand& a, bool toFar, int size, bool near, ASTNode& at);
    void farDmaCopy(const ir::Operand& dst, const ir::Operand& src, int size, ASTNode& at);
    std::string farHiddenLocal(const FarElem& el, ASTNode& at);
    std::unique_ptr<Expression> farRef(const std::string& name, ASTNode& at);
    std::string farAggregateIn(const FarElem& el, const ir::Operand& a, ASTNode& at);
    void farUpdate(const FarElem& el, const ir::Operand& a, const std::string& op,
                   std::unique_ptr<Expression>& value, ASTNode& at);
    std::unique_ptr<Expression> farTempRef(const ir::Operand& v, ir::Type t, const std::string& typeName,
                                           int ptrLevel, bool sg, ASTNode& at);
    std::unique_ptr<Expression> farTempRefOnce(const ir::Operand& a, const FarElem& el, ASTNode& at);
    bool emitFarAssign(Assignment& node);
    bool emitFarIncDec(UnaryOperation& node);
    // __striped arrays (#767, IRBuilderStriped.cpp): an array of N <= 256
    // elements of static storage kept as one N-byte plane per byte of the
    // element: byte k of a[i] at a + k * N + i
    struct StripedArray {
        int n = 0;              // elements
        std::string type;       // the element's
        int ptrLevel = 0;
        bool isSigned = false;
    };
    std::map<std::string, StripedArray> striped_;       // by symbol (_g, _f__local_x)
    std::map<std::string, std::string> stripedGlobal_; // a file-scope array's name -> symbol
    struct StripedRef {
        std::string sym;
        int n = 0;
        int off = 0;            // the byte of the element the object starts at
        FarElem el;             // its type (near: unused)
        int ixOff = 0;          // a[i + c] / a[i - c]: c added to each plane's address, i the index (#1272)
    };
    void declareStriped(VariableDeclaration& node, ir::Module::GlobalVar* gv, const std::string& sym);
    // -fauto-striped: the declarations whose every use allows striping
    // (scanAutoStriped), and those striped (for the errors' hint)
    std::set<const VariableDeclaration*> autoStripeOk_;
    std::set<const VariableDeclaration*> autoStripeWhole_;
    std::map<const VariableDeclaration*, std::string> autoStripeWhy_;   // why the scan left one out (-Roptir)   // an element used whole (a[i], not a[i].m)
    std::set<std::string> autoStripedNames_;
    void scanAutoStriped(TranslationUnit& unit);
    bool autoStripeFits(VariableDeclaration& node, const ir::Module::GlobalVar* gv, std::string& why);
    void autoStripe(VariableDeclaration& node, const ir::Module::GlobalVar* gv);
    std::string stripedSym(Expression* e);
    bool stripedLvalue(Expression* e, StripedRef& r, ir::Operand* index);
    bool stripedAggregate(const FarElem& el);
    int stripedSize(const FarElem& el);
    ir::Type stripedMoveType(const FarElem& el);
    ir::Operand stripedLoad(const StripedRef& r, const ir::Operand& index, int off, ir::Type t, ASTNode& at);
    bool surelyIntExpr(Expression* e, bool& isSigned);   // an integer of known signedness (stripedUpdate's direct form, #1272)
    void stripedStore(const StripedRef& r, const ir::Operand& index, int off, ir::Type t, const ir::Operand& v, ASTNode& at);
    std::string stripedCopyIn(const StripedRef& r, const ir::Operand& index, ASTNode& at);
    void stripedCopyOut(const StripedRef& r, const ir::Operand& index, const ir::Operand& from, ASTNode& at);
    bool stripedError(ASTNode& at, const std::string& msg);
    bool emitStripedRead(Expression& e);
    bool emitStripedAssign(Assignment& node);
    bool emitStripedIncDec(UnaryOperation& node);
    void stripedUpdate(const StripedRef& r, const ir::Operand& index, const std::string& op,
                       std::unique_ptr<Expression>& value, ASTNode& at);
    bool emitFarArith(BinaryOperation& node);
    bool emitNearCast(CastExpression& node);
    void nearConvertTo(std::unique_ptr<Expression>& e, const std::string& targetType, int ptr);
    // nullptr (C23, #799) converted to a type that is no pointer (nor _Bool): an error
    void nullptrCheck(Expression* e, const std::string& targetType, int ptr, bool funcPtr = false);
    // enum class (#812): a value converts to or from an integer (or another
    // enum) only by a cast; its operators are the comparisons with its own type
    std::string enumClassOf(Expression* e);   // e's enum class type ("enum E"), or ""
    void enumClassCheck(Expression* e, const std::string& targetType, int ptr, bool funcPtr = false);
    void enumClassOpCheck(Expression& node, const std::string& op, Expression* a, Expression* b);
    std::set<const void*> enumClassReported_;
    // Character encodings (#778): a local's or parameter's, a global's (0
    // __petscii, 1 __ascii, 2 __screen; -1 or absent a plain char)
    std::map<std::string, int> localEnc_, globalEnc_;
    int exprEncoding(Expression* e);
    // e converted to a type of encoding 'to': an error when both are known and differ
    void encodingCheck(Expression* e, int to, const std::string& what);
    void encodingCmpCheck(Expression& node, Expression* a, Expression* b);
    void markStaticLinkProvider();
    // GCC vectors (struct __vec_<T>_<s|u>_<n> { T e[n]; })
    std::string vecOfType(const std::string& typeName, int ptrLevel);
    std::string vecOf(Expression* e);
    std::string vecOf(Expression* e, const IRTypeInfo& ti);
    void vecElem(const std::string& vn, std::string& type, bool& isSigned, int& count);
    std::string vecMaskType(const std::string& vn);
    std::string vecTemp(const ir::Operand& v, ir::Type t, const std::string& typeName, int ptrLevel, bool sg);
    std::string vecOperand(Expression* e, bool isVec, const std::string& et, bool sg);
public:
    using VecIndex = std::function<std::unique_ptr<Expression>()>;  // a fresh element index expression
private:
    void vecResult(const std::string& rn, const std::function<std::unique_ptr<Expression>(const VecIndex&)>& elem, ASTNode& at);
    void emitVectorBinary(BinaryOperation& node);
    std::string vecResultArray(const std::string& rn, ASTNode& at);
    void vecResultValue(const std::string& rn, const std::string& res, ASTNode& at);
    void emitVectorUnary(UnaryOperation& node);
    void emitVectorShuffle(FunctionCall& node);
    void vecSubscript(ArrayAccess& node);
    std::vector<std::unique_ptr<ASTNode>> vecNodes_;  // AST built for vector operations (kept alive)
    int vecTempCount_ = 0;
    // Structs with run-time member sizes: hidden locals with each member's
    // offset and the size; variables of such a type are pointers to alloca'd
    // storage (vmVars_: variable -> struct name)
    struct VmStruct {
        std::string sizeVar;
        std::map<std::string, std::string> offsetVar;
        std::map<std::string, std::vector<std::string>> memberDims;  // "" = constant dimension
    };
    std::map<std::string, VmStruct> vmStructs_;
    std::map<std::string, std::string> vmVars_;
    ir::Operand vmCopySize_;
    bool inVmVarLoad_ = false;
    std::string vmStructOf(Expression* e);
    bool registeringStructs_ = false;  // registerAllStructDefinitions pre-pass
    int ptrArrayRowSize(Expression* e);
    std::map<std::string, int> declaredAlign_;  // variable -> declared alignment
    // a block-scope static's global name, per declaration (#828: two in one
    // function with the same name are two variables: _f__local_g, _f__local_g__2)
    std::map<const void*, std::string> staticLocalName_;
    std::map<std::string, int> funcAlign_;      // function -> __attribute__((aligned))
    std::map<std::string, std::vector<int>> globalPtrArrayDims_;  // global T (*p)[M] -> {0, M}
    void keepStaticLink(ir::Function* f);
    void addUplevelChain(ir::Inst& inst, int levels);

    // Helper: map C type to IR type
    ir::Type mapType(const std::string& typeName, int ptrLevel);

    // Helper: get size for a type (using unified TypeSystem)
    int getTypeSize(const std::string& typeName, int ptrLevel);

    // Helper: source location from AST node
    ir::SourceLoc loc(ASTNode& node);
    ir::SourceLoc declLoc(ASTNode& node);  // loc() plus the node's own file and column, for diagnostics

    // Helper: emit explicit or implicit cast
    ir::Operand emitCast(ir::Operand src, ir::Type targetType, bool isSigned);

    // Helper: normalize struct/union names
    std::string getAggregateName(const std::string& type);

    // Helper: recursively find a member in a struct/union, returning its info and total offset
    IRMemberInfo* findStructMember(const std::string& sName, const std::string& memberName, int& accumulatedOffset);
    bool rangeArrayShape(Expression* e, std::string& elemType, int& elemPtr, std::vector<int>& dims);   // (#809)
    std::set<const VariableDeclaration*> rangeForChecked_;
};
