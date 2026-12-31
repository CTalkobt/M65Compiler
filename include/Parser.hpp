#pragma once
#include <vector>
#include <memory>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include "Token.hpp"
#include "AST.hpp"
#include "ConstEval.hpp"
#include "StructLayout.hpp"

// (the context of ConstEval in constant expressions: enum constants, sizes)
class Parser : public ConstEvalContext {
    // Phase 102: Define TypeAlias before public methods that use it
    // This struct must be defined early so public methods can reference it
public:
    struct TypeAlias {
        std::string baseType;
        int pointerLevel;
        bool isSigned;
        bool isFunctionPointer = false;
        std::shared_ptr<FuncPtrSignature> funcPtrSig;
        std::vector<int> arrayDims;
        // typedef int T[n] in a function: the hidden variable holding each
        // run-time dimension ("" for a constant one)
        std::vector<std::string> vlaDimVars;
        bool isFunctionType = false;   // typedef void fn(int): a function type (a parameter: its pointer)
        // volatile anywhere in it (typedef volatile T V, typedef volatile T *VP): a
        // variable or pointer target of the type is volatile (#825)
        bool isVolatile = false;
        int encoding = -1;             // typedef __screen char scr_t; (#778)
        bool isShort = false;          // typedef short s16 (#1351: short and int are other alias classes)
    };

    Parser(const std::vector<Token>& tokens);
    std::unique_ptr<TranslationUnit> parse();

    // Plain char/short/int/long are signed (standard C) instead of cc45's
    // unsigned default. Set by -fsigned-default; toggled by #pragma cc45
    // signed_default / unsigned_default.
    bool signedDefault = false;
    bool unsignedChar = false;  // -funsigned-char: plain char unsigned regardless of signedDefault

    // Phase 102: Get typedef information for IR generation
    const std::map<std::string, TypeAlias>& getTypedefs() const { return typedefs; }
    const std::map<std::string, StructDefinition*>& getStructDefinitions() const { return structs; }

private:
    std::vector<Token> tokens;
    // Insert tokens at 'at' (a declaration split in two: int f(void), g(void);).
    // tokens has spare capacity reserved by the constructor, so references to
    // tokens held by callers stay valid; beyond it this is an error.
    void insertTokens(size_t at, const std::vector<Token>& v);
    void unparenName(size_t at);
    // using Name = type-name; (#798): rewritten in place to the typedef it is
    // the same as (typedef type-name with Name at its declarator's place);
    // true when it was, pos then at the typedef
    bool rewriteUsingAlias();
    // if / switch (init; cond) and if (T x = e) (#805): after the '(', the
    // initializer statement (nullptr when there is none), pos at the condition
    std::unique_ptr<Statement> parseConditionInit();
    std::unique_ptr<Statement> wrapConditionInit(std::unique_ptr<Statement> init, std::unique_ptr<Statement> st, const Token& at);
    size_t pos;

    const Token& peek() const;
    const Token& advance();
    bool match(TokenType type);
    const Token& expect(TokenType type, const std::string& message);

    template<typename T>
    std::unique_ptr<T> setPos(std::unique_ptr<T> node, const Token& token) {
        node->line = token.line;
        node->column = token.column;
        node->sourceFile = token.sourceFile;
        return node;
    }

    int inStructMethod_ = 0;  // >0 while parsing a non-static struct method body
    std::unique_ptr<FunctionDeclaration> parseFunctionDeclaration();
    std::unique_ptr<CompoundStatement> parseCompoundStatement();
    std::unique_ptr<Statement> parseStatement();
    std::unique_ptr<Statement> parseVariableDeclaration(bool isVolatile, bool isConst = false, bool isStatic = false, bool isRegister = false, bool isStriped = false);
    std::unique_ptr<Statement> parseVariableDeclarationImpl(bool isVolatile, bool isConst, bool isStatic, bool isRegister, bool isStriped);
    // Character encodings (#778): one read by tryParseAttribute, waiting for
    // parseTypeSpecifier; the type parseVariableDeclaration read
    int pendingEncoding_ = -1;
    int varDeclEncoding_ = -1;
    bool varDeclShort_ = false, varDeclTyped_ = false;   // (#1351)
    static int encodingOf(const std::string& word);   // __petscii 0, __ascii 1, __screen 2, else -1
    bool isEncodingAt(size_t i) const {
        return i < tokens.size() && tokens[i].type == TokenType::ATTRIBUTE && encodingOf(tokens[i].value) >= 0;
    }
    std::unique_ptr<StaticAssert> parseStaticAssert();
    std::unique_ptr<EnumDefinition> parseEnumDefinition();
    std::unique_ptr<StructDefinition> parseStructDefinition(bool isUnion = false);
    std::unique_ptr<Expression> parseExpression();
    std::unique_ptr<Expression> parseConditional();
    std::unique_ptr<Expression> parseLogicalOr();
    std::unique_ptr<Expression> parseLogicalAnd();
    std::unique_ptr<Expression> parseBitwiseOr();
    std::unique_ptr<Expression> parseBitwiseXor();
    std::unique_ptr<Expression> parseBitwiseAnd();
    std::unique_ptr<Expression> parseEquality();
    std::unique_ptr<Expression> parseRelational();
    std::unique_ptr<Expression> parseShift();
    std::unique_ptr<Expression> parseAdditive();
    std::unique_ptr<Expression> parseMultiplicative();
    std::unique_ptr<Expression> parseUnary();
    std::unique_ptr<Expression> parsePrimary();
    std::unique_ptr<Expression> parseGenericSelection();
    std::unique_ptr<Expression> parseInitializerList();
    void parseTypedef();
    // Declarations of the hidden variables of a typedef's run-time dimensions
    std::vector<std::unique_ptr<Statement>> typedefVlaDecls_;
    int typedefVlaCounter_ = 0;
    bool tryParseAttribute();  // parse __attribute__((...)), returns true if found
    // the width of a bitfield of type `type` (0 only unnamed); an error if out of range
    int parseBitfieldWidth(const std::string& type, const std::string& name, bool unnamed);
    bool pendingAlwaysInline_ = false;  // set by always_inline, consumed by next function declaration
    // __attribute__((aligned(N))): consumed by the declaration it belongs to
    // (variable, struct member or struct type) as if _Alignas(N) were written
    int pendingAlign_ = 0;
    int takePendingAlign() { int a = pendingAlign_; pendingAlign_ = 0; return a; }
    // __noescape (__attribute__((noescape))) seen in the declaration
    bool pendingNoescape_ = false;
    // __pure / pure (1), const (2) seen on a function declaration
    int pendingPurity_ = 0;
    bool takePendingNoescape() { bool n = pendingNoescape_; pendingNoescape_ = false; return n; }
    // __inline_var (__attribute__((inline_var)), #776) seen in the declaration
    bool pendingInlineVar_ = false;
    bool takePendingInlineVar() { bool n = pendingInlineVar_; pendingInlineVar_ = false; return n; }
    // (on a function: a warning, the attribute dropped)
    void dropInlineVarOnFunction(const std::string& file, int line, int col, const std::string& name);
    // __section("NAME") (__attribute__((cc45_section("NAME")))) or GCC's
    // section("NAME") seen in the declaration (Issue #70); the sections the
    // file declares (#pragma section: .cc45_section NAME [address])
    std::string pendingSection_;
    int pendingBank_ = -1;                  // __bank(n) (#69)
    size_t pendingBankTok_ = 0;
    int takePendingBank();                  // a variable's / function's (and checked)
    std::map<std::string, int> functionBanks_;   // a function's __bank (its prototype's)
    bool pendingSectionStrict_ = false;     // __section: the section must be declared
    size_t pendingSectionTok_ = 0;          // (its messages point at it)
    std::set<std::string> sections_;
    // the pending section for a variable: its name ("" none; GCC's
    // section("x") of an undeclared x is ignored); where no variable can
    // be placed (a function, a member, a type) __section is an error
    std::string takePendingSection(bool variable);
    // a function's section: its own __section, or one an earlier declaration
    // of it gave (a function in a section is not inlined: its code runs there)
    std::map<std::string, std::string> functionSections_;
    void applyFunctionSection(FunctionDeclaration& f);
    // #pragma cc45 noescape_strings (until escape_strings): string literals
    // in functions stay with their code (Issue #301)
    bool noescapeStrings_ = false;
    // __jsr / __jsr_raw / __jmp: once a unit uses one, the register bytes
    // (lib/stdlib_asm/cbm_args.s45) are declared at its start; a target
    // named by a function is checked at the end (declared, not defined here)
    bool usesJsr_ = false;
    std::vector<std::pair<std::string, Token>> jsrTargets_;
    std::unique_ptr<Expression> parseJsr();
    // __attribute__((alias("target"))): the declared name is another name
    // for target; later uses of it are read as target
    // Declared variables' types, for typeof(name)
    // an expression's type: arrayDims for an array (not yet decayed); known
    // false when it could not be worked out (typeof gives int, auto an error)
    struct DeclType {
        std::string type; int ptrLevel = 0; bool isSigned = false;
        std::vector<int> arrayDims; bool known = true;
        bool literal = false;   // an unsuffixed constant: takes the other operand's signedness
    };
    std::map<std::string, DeclType> declTypes_;
    // default arguments (#808): each parameter's default as its tokens (empty:
    // none), by function (a method by its mangled name); a call with fewer
    // arguments gets the rest inserted as written, so they are evaluated at
    // the call. lastParamDefaults_: the last parameter list's
    std::map<std::string, std::vector<std::vector<Token>>> funcDefaults_;
    std::vector<std::vector<Token>> lastParamDefaults_;
    int methodDecl_ = 0;   // parsing a struct's method (registered by its mangled name)
    void registerDefaults(const std::string& fname, const Token& at);
    void fillDefaultArgs(const std::string& fname, FunctionCall& call);
    // functions' results by name (typeof(f(x)), auto, #811)
    std::map<std::string, DeclType> funcReturns_;
    // typeof(expression) / auto (#811): the type of an expression as C gives
    // it (the usual arithmetic conversions with cc45's signedness, a call's
    // result, a member, an element, pointer arithmetic)
    DeclType typeofExpr(Expression* e);
    DeclType promoteType(DeclType t) const;
    DeclType arithType(DeclType l, DeclType r) const;
    static DeclType decayType(DeclType t) {
        if (!t.arrayDims.empty()) { t.arrayDims.erase(t.arrayDims.begin()); if (t.arrayDims.empty()) t.ptrLevel++; else t.known = false; }
        return t;
    }
    // auto x = e (C23) is rewritten to __auto_type x = e (GCC), a typedef of
    // int whose declaration takes the initializer's type (#811)
    bool rewriteAuto();
    void deduceAutoType(VariableDeclaration& decl, const Token& at, std::string& type, bool& isSigned,
                        int& basePtrLevel, int& ptrLevel);
    // A file-scope declaration's type once its 'signed'/'unsigned' (taken
    // before parseVariableDeclaration) is applied (#707)
    void noteDeclType(const VariableDeclaration& vd) {
        declTypes_[vd.name] = {vd.type, vd.pointerLevel, vd.isSigned, vd.arrayDims};
    }
    std::string pendingAlias_;
    // __attribute__((vector_size(N))) / ((mode(M))): applied by
    // applyVectorMode to the declared type
    int pendingVectorSize_ = 0;
    std::string pendingMode_;
    void applyVectorMode(std::string& type, int ptrLevel, bool& isSigned);
    std::set<std::string> vectorTypes_;
    std::map<std::string, std::string> aliasNames_;
    void applyAlias(std::string& declName) {
        if (pendingAlias_.empty()) return;
        aliasNames_[declName] = pendingAlias_;
        declName = pendingAlias_;
        pendingAlias_.clear();
    }
    bool pendingNoInline_ = false;
    // __carry / __attribute__((carry)) (#770), taken by the function
    bool pendingCarry_ = false;
    Token pendingCarryAt_;
    // __regs / __attribute__((regs)) (#770): a small struct result in A, X, Y, Z
    bool pendingRegs_ = false;
    Token pendingRegsAt_;
    void applyCarry(FunctionDeclaration& f);
    // a __carry no function took (a pointer's, a variable's): an error
    void unusedCarry();
    // __budget(...) (#773): read by tryParseAttribute, taken by the function
    // or the block it is in front of; a prototype's is kept for the definition
    BudgetSpec pendingBudget_;
    std::map<std::string, BudgetSpec> protoBudgets_;
    void parseBudgetArgs();
    void rewriteBudget();
    std::string resolveComplexType(); // consume type after COMPLEX token, return struct name
    std::string resolveIntNType(bool isSigned); // consume (N) after __int/__uint, return type name
    std::shared_ptr<FuncPtrSignature> parseFuncPtrParams(const std::string& returnType, int returnPtrLevel, bool returnIsSigned);

    // Unified type specifier parsing — replaces 15+ inline type-matching blocks
    struct TypeSpec {
        std::string name;       // "int", "long", "float", "struct Foo", "struct _Complex_float"
        bool isSigned = false;
        bool isUnsigned = false;
        bool isConst = false;
        bool isVolatile = false;
        bool isShort = false;   // written short (named "int"; #1351's alias classes tell them apart)
        int pointerLevel = 0;
        std::vector<int> arrayDims;  // from typedef
        std::vector<std::string> vlaDimVars;  // run-time typedef dimensions (see TypeAlias)
        bool isFunctionPointer = false;
        std::shared_ptr<FuncPtrSignature> funcPtrSig;
        bool valid = false;     // true if a type was successfully parsed
        bool fromTypedef = false; // signedness came from a typedef
        bool fnPtrAlias = false;  // a function pointer's typedef (typedef int (*fp)(int))
        bool fnTypeAlias = false; // a function type's typedef (typedef int fn(int))
        int addressSpace = 0;   // Phase 97: AddressSpace (0=DEFAULT, 1=ZP, 2=ABS, 3=FAR)
        int encoding = -1;      // __petscii 0, __ascii 1, __screen 2 (#778)
        bool farAfterType = false;  // __far after the base type (T __far *: a far pointer)
        int starsParsed = 0;    // '*'s after the type consumed here
        int farInner = -1;      // T * __far *: the levels before the far '*' (#990; -1: none)
        bool lastStarConst = false; // a const after the last of them (T *const)
        bool baseConst = false;     // a const before the first of them (const T *)
        bool lastStarRestrict = false; // a restrict after the last of them (T *restrict)
        bool lastStarVolatile = false; // a volatile after the last of them (T *volatile)
    };
    std::unique_ptr<Expression> parseCommaExpression();   // expression , expression ...
    TypeSpec parseTypeSpecifier();    // consume type keywords + qualifiers, return TypeSpec
    TypeSpec parseTypeSpecifierRaw(); // parseTypeSpecifier without the signedness default
    static int farInnerOf(const TypeSpec& ts) {   // a far pointer's pointee's own levels (#990)
        return ts.farInner >= 0 ? ts.farInner : ts.pointerLevel - ts.starsParsed;
    }
    static bool farPointer(std::string& type, int& ptrLevel, int& addressSpace, bool& isSigned,
                           int inner = 0);  // T __far * (#68); inner: T's own pointer levels (#990)
    bool isTypeStartToken() const;   // peek: does current token start a type?
    bool isTypeStartAt(size_t look) const; // lookahead version

    std::map<std::string, TypeAlias> typedefs;
    // A struct, union or enum tag as a type name (#807: P p; for struct P p;),
    // while no ordinary identifier (variable, function, parameter, enumerator)
    // of that name is visible: the visible tags and their types ("struct P"),
    // the file-scope ordinary names (a tag of one of them is never a type),
    // the tags a block's declarations hid (restored at its end), and the tags
    // used as types so far (hiding one is warned about)
    std::map<std::string, std::string> tagTypes_;
    std::set<std::string> fileOrdinary_;
    std::vector<std::vector<std::pair<std::string, std::string>>> tagScopes_;
    std::set<std::string> tagUsedAsType_;
    size_t ordinarySeen_ = 0;   // the top-level declarations noted so far
    void declareTag(const std::string& name, const std::string& type);
    void hideTag(const std::string& name, bool fileScope, const ASTNode* at = nullptr);
    void noteFileOrdinary(Statement* st);
    TypeAlias typedefOf(const std::string& name);   // a typedef or a visible tag
    static constexpr const char* BIT_BUILTIN = "__bit(";   // the builtin __bit(v, n)'s token (not the type)
    std::map<std::string, int> enumConstants;
    // E::A (#812): every enumerator by its enum's name; an enum class's only so
    std::map<std::string, int> scopedEnumConstants_;
    // a plain enum's enumerators with an underlying type (C23: they have the
    // enum's type; enum E : long { A = 0x12345 }): their literals' cast type
    std::map<std::string, std::pair<std::string, bool>> enumConstTypes_;
    // at tokens[look] after 'enum': [class|struct] [name] [: type] then '{' or
    // ';' (a definition or a declaration); the index of that '{' / ';', or 0
    size_t enumHeadEnd(size_t look) const;
    // Block scopes inside functions: the enum constants a declaration hid or
    // an enumerator replaced there, with their previous values (none: the
    // name was no enum constant), restored when the scope ends
    std::vector<std::vector<std::pair<std::string, std::optional<int>>>> enumScopes_;
    void hideEnumConstant(const std::string& name);     // a local declaration's name
    void setEnumConstant(const std::string& name, int value);
    // constexpr variables (#804): their values as cast literals, scoped as the
    // enum constants are (a block's end restores what it hid)
    std::map<std::string, std::shared_ptr<Expression>> constexprVals_;
    std::vector<std::vector<std::pair<std::string, std::shared_ptr<Expression>>>> constexprScopes_;
    void setConstexpr(const std::string& name, std::shared_ptr<Expression> value);
    // the specifiers before token 'at' have constexpr; signSpec: 1 signed, 0
    // unsigned among them (a file-scope declaration's, applied after), -1 neither
    bool declIsConstexpr(size_t at, int& signSpec) const;
    void registerConstexpr(VariableDeclaration& d, int signSpec);
    // [[attr, ...]] (C23, #803): rewritten by the constructor to what cc45
    // takes already, _Noreturn and __attribute__((...))
    void rewriteStdAttributes();
    // nodiscard / warn_unused_result, deprecated and unused from the attributes
    // of the declaration being parsed (#803)
    std::optional<std::string> pendingNodiscard_, pendingDeprecated_;
    bool pendingUnused_ = false;
    std::map<std::string, std::string> nodiscardFns_;   // a function: its message ("" none)
    std::map<std::string, std::string> deprecated_;     // a function or variable: its message
    std::vector<std::vector<std::pair<std::string, std::optional<std::string>>>> deprecatedScopes_;
    // the declaration of name takes the pending attributes; true when unused was among them
    bool takeDeclAttrs(const std::string& name, bool isFunction);
    void clearDeclAttrs() { pendingNodiscard_.reset(); pendingDeprecated_.reset(); pendingUnused_ = false; }
    // The objects a block declares (#859: a second declaration in the same
    // scope is an error, unless both are extern). A function body's outermost
    // block shares the parameters' scope (sharesParent).
    struct LocalDecl { std::string file; int line = 0, column = 0; bool isExtern = false; };
    struct LocalScope { std::map<std::string, LocalDecl> names; bool sharesParent = false; };
    std::vector<LocalScope> localScopes_;
    bool nextBlockIsFunctionBody_ = false;
    void declareLocal(const std::string& name, const LocalDecl& d);
    void declareLocals(Statement* st);   // a declaration or a group of them
    std::unique_ptr<Statement> parseRangeFor(const Token& startToken);   // for (decl : a) (#809)
    int rangeForCount_ = 0;
    // Constructors (#814): the struct tags that have one, and their
    // parameters (without 'this'); while one is parsed, its struct and the
    // struct's parent
    std::map<std::string, int> ctorParams_;
    std::string ctorParse_, ctorBase_;
    int ctorTemp_ = 0;
    std::string ctorTagOf(const std::string& typeName);
    bool argTokens(size_t i, std::vector<Token>& args, size_t& after);
    std::vector<Token> ctorCallTokens(const std::string& tag, const std::vector<Token>& obj,
                                      const std::vector<Token>& args, const Token& at);
    std::unique_ptr<Statement> tryCtorDeclaration(bool fileScope);
    void parseFrom(std::vector<Token> toks, const Token& at, const std::function<void()>& fn);
    static Token synthToken(const Token& at, TokenType type, const std::string& value);
    // Namespaces (#813): the one the parser is in, the segments each
    // 'namespace' opened, the namespaces seen ("a", "a::b") and the members
    // ("a::b::x" -> "a__b__x")
    std::vector<std::string> nsPath_;
    std::vector<int> nsOpen_;
    std::set<std::string> nsKnown_;
    std::map<std::string, std::string> nsMembers_;
    std::string nsJoin(size_t n, const std::string& sep) const;
    bool isLocalName(const std::string& name) const;
    std::string nsLookup(const std::string& qual) const;
    bool isNamespace(const std::string& qual) const;
    void nsDeclaration();
    struct EnumScope {
        Parser& p;
        explicit EnumScope(Parser& parser) : p(parser) {
            p.enumScopes_.emplace_back(); p.constexprScopes_.emplace_back(); p.deprecatedScopes_.emplace_back();
            p.localScopes_.emplace_back(); p.tagScopes_.emplace_back();
        }
        ~EnumScope();
    };
    // Byte sizes of declared variables with known scalar/array types (sizeof var
    // in constant expressions such as array dimensions)
    std::map<std::string, long> varByteSizes;
    // a variable's shape for sizeof x[i] / sizeof *p in constant expressions
    struct VarShape { std::string type; int ptrLevel = 0; std::vector<int> dims; };
    std::map<std::string, VarShape> varShapes_;
    void recordVarSize(const std::string& name, const std::string& type, int ptrLevel, const std::vector<int>& dims);
    // Evaluate an integer constant expression (ConstEval); false if it isn't one
    bool evalConstInt(Expression* e, long& out);
    bool evalArrayDim(Expression* e, long& out, bool member = false);
    // ConstEvalContext: enum constants, sizeof / _Alignof as far as the
    // declarations so far say
    bool identifier(VariableReference& node, ConstValue& out) override;
    bool sizeOf(SizeofExpression& node, int64_t& out) override;
    bool alignOf(AlignofExpression& node, int64_t& out) override;
    // offsetof in a constant expression: &((T *)0)->m (#639)
    bool numericAddress(UnaryOperation& addr, int64_t& out) override;
    // A struct's or union's layout as typeByteSize computes it (false when a
    // member's size is not known)
    bool structLayoutOf(StructDefinition* def, StructLayout::Result& r, int depth = 0);
    // The member name of def (its anonymous members' and parent's too): its
    // offset and declaration
    const StructMember* findLayoutMember(StructDefinition* def, const std::string& name, int64_t& off, int depth = 0);
    // The struct or union a type names (through typedefs); null if none
    StructDefinition* aggregateOf(const std::string& type);
    int initListLength(const InitializerList& il);
    // Size of a scalar/pointer type in bytes; -1 for aggregates and unknowns
    static int scalarTypeSize(const std::string& type, int ptrLevel);
    // Size of any type known so far (scalars, enums, typedefs, structs and
    // unions laid out as IRBuilder does); -1 when it is not known. natAlign /
    // declAlign: its alignment as an __unpacked struct's member / declared one
    int typeByteSize(const std::string& type, int ptrLevel, int* natAlign = nullptr,
                     int* declAlign = nullptr, int depth = 0);
    std::set<std::string> enumNames;
    bool isTypedef(const std::string& name) const;

    int anonymousAggregateCount = 0;
    std::string currentFunctionName;
    FunctionDeclaration* currentFunction = nullptr;
    std::map<std::string, std::string> nestedFunctionMap;
    std::vector<std::unique_ptr<StructDefinition>> pendingDefinitions;
    std::map<std::string, StructDefinition*> structs; // Phase 3: track parsed struct defs for inheritance
    void flushPending(TranslationUnit& unit);
    bool isFunctionDeclaration();
};
