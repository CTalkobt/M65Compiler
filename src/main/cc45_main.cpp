#include "OptLevelHint.hpp"
#include "Lint.hpp"
#include "CLint.hpp"
#include "CompilerLog.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <cstdlib>
#include <cstdio>
#include <unistd.h>
#include "SelfPath.hpp"
#include <fstream>
#include <sstream>
#include <csignal>
#include <cctype>
#include "ConfigLoader.hpp"
#include "CompilationPipeline.hpp"
#include "Lexer.hpp"
#include "Parser.hpp"
#include "AST.hpp"
#include "ConstantFolder.hpp"
#include "FunctionAnalyzer.hpp"
#include "OptimizationSelector.hpp"
#include "InlineSelector.hpp"
#include "CallGraphAnalyzer.hpp"
#include "DevirtualizationDetector.hpp"
#include "CoOptimizationSelector.hpp"
#include "DevirtualizationHints.hpp"
#include "CoOptimizationApplier.hpp"
#include "LoopOptimizer.hpp"
#include "LoopInterchange.hpp"
#include "Preprocessor.hpp"
#include "AssemblerLexer.hpp"
#include "AssemblerParser.hpp"
#include "AssemblerGenerator.hpp"
#include "M65Emitter.hpp"
#include "IRBuilder.hpp"
#include "IRCodeGen.hpp"
#include "IROptimizer.hpp"
#include "OptimizationCatalog.hpp"
#include "Version.hpp"
#include "Diagnostic.hpp"
#include "O45Reader.hpp"
#include "O45Writer.hpp"
#include "HookIntegration.hpp"
#include "AdaptiveLearnerIntegration.hpp"
#include "TemplateOptimizationSystem.hpp"
#include "DepFile.hpp"
#include "Target.hpp"

class ASTPrinter : public ASTVisitor {
public:
    int indent = 0;
    void printIndent() { for (int i = 0; i < indent; i++) std::cout << "  "; }
    void visit(IntegerLiteral& node) override { printIndent(); std::cout << "IntegerLiteral: " << node.value << std::endl; }
    void visit(FloatLiteral& node) override { printIndent(); std::cout << "FloatLiteral: " << node.value << std::endl; }
    void visit(StringLiteral& node) override { printIndent(); std::cout << "StringLiteral: \"" << node.value << "\"" << std::endl; }
    void visit(VariableReference& node) override { printIndent(); std::cout << "VariableReference: " << node.name << std::endl; }
    void visit(Assignment& node) override {
        printIndent(); std::cout << "Assignment: " << node.op << std::endl;
        indent++;
        node.target->accept(*this);
        node.expression->accept(*this);
        indent--;
    }
    void visit(BinaryOperation& node) override {
        printIndent(); std::cout << "BinaryOperation: " << node.op << std::endl;
        indent++;
        node.left->accept(*this);
        node.right->accept(*this);
        indent--;
    }
    void visit(UnaryOperation& node) override {
        printIndent(); std::cout << "UnaryOperation: " << node.op << std::endl;
        indent++;
        node.operand->accept(*this);
        indent--;
    }
    void visit(FunctionCall& node) override {
        printIndent(); std::cout << "FunctionCall: " << node.name << std::endl;
        indent++;
        for (auto& arg : node.arguments) arg->accept(*this);
        indent--;
    }
    void visit(MemberAccess& node) override {
        printIndent(); std::cout << "MemberAccess: " << (node.isArrow ? "->" : ".") << node.memberName << std::endl;
        indent++;
        node.structExpr->accept(*this);
        indent--;
    }
    void visit(ConditionalExpression& node) override {
        printIndent(); std::cout << "ConditionalExpression:" << std::endl;
        indent++;
        printIndent(); std::cout << "Condition:" << std::endl;
        indent++;
        node.condition->accept(*this);
        indent--;
        printIndent(); std::cout << "Then:" << std::endl;
        indent++;
        if (node.thenExpr) node.thenExpr->accept(*this);
        else { printIndent(); std::cout << "(elvis: condition)" << std::endl; }
        indent--;
        printIndent(); std::cout << "Else:" << std::endl;
        indent++;
        node.elseExpr->accept(*this);
        indent--;
        indent--;
    }
    void visit(GenericSelection& node) override {
        printIndent(); std::cout << "GenericSelection:" << std::endl;
        indent++;
        printIndent(); std::cout << "Control:" << std::endl;
        indent++;
        node.control->accept(*this);
        indent--;
        printIndent(); std::cout << "Associations:" << std::endl;
        indent++;
        for (auto& assoc : node.associations) {
            printIndent();
            if (assoc.isDefault) std::cout << "default:";
            else {
                std::cout << assoc.typeName;
                for (int i = 0; i < assoc.pointerLevel; i++) std::cout << "*";
                std::cout << ":";
            }
            std::cout << std::endl;
            indent++;
            assoc.result->accept(*this);
            indent--;
        }
        indent--;
        indent--;
    }
    void visit(InitializerList& node) override {
        printIndent(); std::cout << "InitializerList:" << std::endl;
        indent++;
        for (auto& elem : node.elements) elem->accept(*this);
        indent--;
    }
    void visit(ArrayAccess& node) override {
        printIndent(); std::cout << "ArrayAccess:" << std::endl;
        indent++;
        printIndent(); std::cout << "Array:" << std::endl;
        indent++;
        node.arrayExpr->accept(*this);
        indent--;
        printIndent(); std::cout << "Index:" << std::endl;
        indent++;
        node.indexExpr->accept(*this);
        indent--;
        indent--;
    }
    void visit(CastExpression& node) override {
        printIndent(); std::cout << "CastExpression: (" << node.targetType;
        for (int i = 0; i < node.pointerLevel; i++) std::cout << "*";
        std::cout << ")" << std::endl;
        indent++;
        node.expression->accept(*this);
        indent--;
    }
    void visit(CompoundLiteral& node) override {
        printIndent(); std::cout << "CompoundLiteral: (" << node.targetType;
        for (int i = 0; i < node.pointerLevel; i++) std::cout << "*";
        if (!node.arrayDims.empty()) { std::cout << "["; for (int d : node.arrayDims) std::cout << d; std::cout << "]"; }
        std::cout << ")" << std::endl;
        indent++;
        node.initializer->accept(*this);
        indent--;
    }
    void visit(AlignofExpression& node) override {
        printIndent(); std::cout << "Alignof: " << node.typeName;
        for (int i = 0; i < node.pointerLevel; i++) std::cout << "*";
        std::cout << std::endl;
    }
    void visit(VariableDeclaration& node) override {
        printIndent(); std::cout << "VariableDeclaration: " << node.name << " (" << node.type;
        for (int i = 0; i < node.pointerLevel; ++i) std::cout << "*";
        std::cout << ")" << std::endl;
        if (node.initializer) {
            indent++;
            node.initializer->accept(*this);
            indent--;
        }
    }

    void visit(ReturnStatement& node) override {
        printIndent(); std::cout << "ReturnStatement" << std::endl;
        if (node.expression) {
            indent++;
            node.expression->accept(*this);
            indent--;
        }
    }
    void visit(BreakStatement& node) override {
        printIndent(); std::cout << "BreakStatement"; if (node.levels > 1) std::cout << " " << node.levels; std::cout << std::endl;
    }
    void visit(ContinueStatement&) override {
        printIndent(); std::cout << "ContinueStatement" << std::endl;
    }
    void visit(SwitchContinueStatement& node) override {
        printIndent(); std::cout << "SwitchContinueStatement";
        if (node.target) {
            std::cout << ":" << std::endl;
            indent++;
            node.target->accept(*this);
            indent--;
        } else {
            std::cout << " (default)" << std::endl;
        }
    }
    void visit(GotoStatement& node) override {
        printIndent(); std::cout << "GotoStatement: " << node.label;
        if (node.target) {
            std::cout << " *";
            indent++; node.target->accept(*this); indent--;
        }
        std::cout << std::endl;
    }
    void visit(LabelledStatement& node) override {
        printIndent(); std::cout << "Label: " << node.label << ":" << std::endl;
        indent++;
        node.statement->accept(*this);
        indent--;
    }
    void visit(SizeofExpression& node) override {
        printIndent(); std::cout << "Sizeof: ";
        if (node.isType) {
            std::cout << node.typeName;
            for (int i = 0; i < node.pointerLevel; i++) std::cout << "*";
        } else {
            std::cout << "expr" << std::endl;
            indent++;
            node.expression->accept(*this);
            indent--;
        }
        std::cout << std::endl;
    }
    void visit(ExpressionStatement& node) override {
        printIndent(); std::cout << "ExpressionStatement" << std::endl;
        indent++;
        node.expression->accept(*this);
        indent--;
    }
    void visit(IfStatement& node) override {
        printIndent(); std::cout << "IfStatement" << (node.hint > 0 ? " (likely)" : node.hint < 0 ? " (unlikely)" : "") << std::endl;
        indent++;
        printIndent(); std::cout << "Condition:" << std::endl;
        indent++;
        node.condition->accept(*this);
        indent--;
        printIndent(); std::cout << "Then:" << std::endl;
        indent++;
        node.thenBranch->accept(*this);
        indent--;
        if (node.elseBranch) {
            printIndent(); std::cout << "Else:" << std::endl;
            indent++;
            node.elseBranch->accept(*this);
            indent--;
        }
        indent--;
    }
    void visit(WhileStatement& node) override {
        printIndent(); std::cout << "WhileStatement" << std::endl;
        indent++;
        printIndent(); std::cout << "Condition:" << std::endl;
        indent++;
        node.condition->accept(*this);
        indent--;
        printIndent(); std::cout << "Body:" << std::endl;
        indent++;
        node.body->accept(*this);
        indent--;
        indent--;
    }
    void visit(DoWhileStatement& node) override {
        printIndent(); std::cout << "DoWhileStatement" << std::endl;
        indent++;
        printIndent(); std::cout << "Body:" << std::endl;
        indent++;
        node.body->accept(*this);
        indent--;
        printIndent(); std::cout << "Condition:" << std::endl;
        indent++;
        node.condition->accept(*this);
        indent--;
        indent--;
    }
    void visit(ForStatement& node) override {
        printIndent(); std::cout << "ForStatement" << std::endl;
        if (node.initializer) {
            printIndent(); std::cout << "Initializer:" << std::endl;
            indent++;
            node.initializer->accept(*this);
            indent--;
        }
        if (node.condition) {
            printIndent(); std::cout << "Condition:" << std::endl;
            indent++;
            node.condition->accept(*this);
            indent--;
        }
        if (node.increment) {
            printIndent(); std::cout << "Increment:" << std::endl;
            indent++;
            node.increment->accept(*this);
            indent--;
        }
        printIndent(); std::cout << "Body:" << std::endl;
        indent++;
        node.body->accept(*this);
        indent--;
    }
    void visit(RepeatStatement& node) override {
        printIndent(); std::cout << "RepeatStatement: count=" << node.count;
        if (!node.varName.empty()) std::cout << " var=" << node.varType << " " << node.varName;
        std::cout << std::endl;
        indent++; node.body->accept(*this); indent--;
    }
    void visit(SwitchStatement& node) override {
        printIndent(); std::cout << "SwitchStatement" << std::endl;
        indent++;
        printIndent(); std::cout << "Expression:" << std::endl;
        indent++;
        node.expression->accept(*this);
        indent--;
        printIndent(); std::cout << "Body:" << std::endl;
        indent++;
        node.body->accept(*this);
        indent--;
        indent--;
    }
    void visit(CaseStatement& node) override {
        printIndent(); std::cout << "CaseStatement" << (node.rangeEnd ? " (range)" : "") << ": " << std::endl;
        indent++;
        node.value->accept(*this);
        if (node.rangeEnd) { printIndent(); std::cout << "..." << std::endl; node.rangeEnd->accept(*this); }
        indent--;
    }
    void visit(DefaultStatement&) override {
        printIndent(); std::cout << "DefaultStatement" << std::endl;
    }
    void visit(AsmStatement& node) override {
        printIndent(); std::cout << "AsmStatement: " << node.code << std::endl;
    }
    void visit(StaticAssert& node) override {
        printIndent(); std::cout << "StaticAssert: " << node.message << std::endl;
    }
    void visit(EnumDefinition& node) override {
        printIndent(); std::cout << "EnumDefinition: " << node.name << std::endl;
        indent++;
        for (const auto& enumerator : node.enumerators) {
            printIndent();
            std::cout << enumerator.first << " = " << enumerator.second << std::endl;
        }
        indent--;
    }
    void visit(StructDefinition& node) override {
        printIndent(); std::cout << (node.isUnion ? "UnionDefinition: " : "StructDefinition: ") << node.name << std::endl;
        indent++;
        for (const auto& member : node.members) {
            std::string ptrs = "";
            for (int i = 0; i < member.pointerLevel; i++) ptrs += "*";
            printIndent(); 
            if (member.isAnonymous) std::cout << "(Anonymous) ";
            std::cout << "Member: " << member.name << " (" << member.type << ptrs << ")" << std::endl;
        }
        indent--;
    }
    void visit(CompoundStatement& node) override {
        printIndent(); std::cout << "CompoundStatement" << std::endl;
        indent++;
        for (auto& stmt : node.statements) stmt->accept(*this);
        indent--;
    }
    void visit(BuiltinVaStart& node) override {
        printIndent(); std::cout << "BuiltinVaStart: last=" << node.lastParamName << std::endl;
        indent++; node.ap->accept(*this); indent--;
    }
    void visit(BuiltinVaArg& node) override {
        printIndent(); std::cout << "BuiltinVaArg: " << node.typeName << std::endl;
        indent++; node.ap->accept(*this); indent--;
    }
    void visit(CpuRegisterAccess& node) override {
        printIndent(); std::cout << "CpuRegisterAccess: " << node.regName << std::endl;
    }
    void visit(CpuFlagAccess& node) override {
        printIndent(); std::cout << "CpuFlagAccess: " << node.flagName << std::endl;
    }
    void visit(BitSelect& node) override {
        printIndent(); std::cout << "BitSelect: " << node.lo << ".." << node.hi << std::endl;
        indent++; node.operand->accept(*this); indent--;
    }
    void visit(LabelAddressExpression& node) override {
        printIndent(); std::cout << "LabelAddressExpression: &&" << node.label << std::endl;
    }
    void visit(FunctionDeclaration& node) override {
        printIndent(); std::cout << "FunctionDeclaration: " << node.name << " (" << (node.isSigned ? "signed " : "") << node.returnType << ")";
        if (node.isNoreturn) std::cout << " [noreturn]";
        if (node.isVariadic) std::cout << " [variadic]";
        if (node.isNested) std::cout << " [nested]";
        std::cout << std::endl;
        indent++;
        for (const auto& param : node.parameters) {
            std::string ptrs = "";
            for (int i = 0; i < param.pointerLevel; i++) ptrs += "*";
            printIndent(); std::cout << "Parameter: " << param.name << " (" << (param.isSigned ? "signed " : "") << param.type << ptrs << ")" << std::endl;
        }
        if (node.body) node.body->accept(*this);
        indent--;
    }
    void visit(TranslationUnit& node) override {
        printIndent(); std::cout << "TranslationUnit" << std::endl;
        indent++;
        for (auto& decl : node.topLevelDecls) if (decl) decl->accept(*this);
        indent--;
    }
};

int main(int argc, char** argv) {
    // A reader that closes its end of a pipe (cc45 -Roptir ... | grep -q)
    // makes a write fail instead of ending cc45 before it removes its
    // temporary files (the loop-rotation trial objects)
    signal(SIGPIPE, SIG_IGN);
    std::string programName = argv[0];
    size_t lastSlash = programName.find_last_of("/\\");
    if (lastSlash != std::string::npos) programName = programName.substr(lastSlash + 1);

    // Load configuration from ~/.config/m65/<program>.conf
    std::vector<std::string> configTokens = ConfigLoader::loadConfig(programName);
    std::vector<std::string> allArgs;
    for (const auto& tok : configTokens) allArgs.push_back(tok);
    for (int i = 1; i < argc; ++i) allArgs.push_back(std::string(argv[i]));

    // Parse arguments
    CompilationConfig config;
    config.preprocessOnly = (programName == "cp45");
    // cl45: cc45 as the C linter (a symlink, chosen by program name; #199,
    // doc/architecture/lint.md)
    const bool lintMode = programName == "cl45";
    int ltoFlag = -1;              // -flto 1, -fno-lto 0, neither -1 (on from -O1, #1052)
    std::string zpBlockOption;     // -fzp-locals-max / -fno-zp-locals given (no effect with LTO)
    Logger::setTool(programName == "cp45" ? "cp45" : lintMode ? "cl45" : "cc45");
    lint::Engine lintEngine;
    clint::Context lintCtx;
    std::vector<std::string> lintCli;
    std::string lintFormat = "text", lintConfigFile, lintExplain;
    bool lintList = false;
    if (lintMode) {
        lintEngine.lang = "c";
        lintEngine.profile = "cc45";
        clint::registerRules(lintEngine);
        lintCtx.engine = &lintEngine;
    }
    std::vector<std::string> includePaths;   // CC45_INCLUDE, then the library's headers
    std::vector<std::string> userIncludes;   // -I, searched before those (#977)
    std::string systemInclude;      // the library's headers (cl45: not the project's code)
    std::map<std::string, std::string> symbols;
    bool outputFileSet = false;
    bool depFile = false;            // -MD: a make dependency file
    std::string depFilePath;         // -MF FILE (else the output's name with .d)

    // Add paths from CC45_INCLUDE environment variable
    if (const char* envInc = std::getenv("CC45_INCLUDE")) {
        std::string s(envInc);
        size_t pos = 0, found;
        while ((found = s.find(':', pos)) != std::string::npos) {
            if (found > pos) includePaths.push_back(s.substr(pos, found - pos));
            pos = found + 1;
        }
        if (pos < s.size()) includePaths.push_back(s.substr(pos));
    }

    // Add default system include path
    {
        // (the program's directory: also when started from PATH, #503)
        std::string baseDir = selfpath::exeDir(argv[0]);
        // The system headers, after CC45_INCLUDE: the build tree's
        // bin/../lib/include, else an installed tree's bin/../include/cc45
        // (make install's PREFIX/include/cc45 next to PREFIX/bin)
        std::string sysInc = baseDir + "../lib/include";
        for (const char* rel : {"../lib/include", "../include/cc45"}) {
            std::string dir = baseDir + rel;
            if (access((dir + "/stdio.h").c_str(), R_OK) == 0) { sysInc = dir; break; }
        }
        includePaths.push_back(sysInc);
        systemInclude = sysInc;
        config.toolDir = baseDir;
    }

    std::vector<std::string> requestedOpts;  // catalog optimizations named by -f flags
    bool ospeedFastFloat = false;            // -Ospeed: -ffast-float unless chosen
    // Parse all arguments
    for (size_t i = 0; i < allArgs.size(); ++i) {
        std::string arg = allArgs[i];
        if (standardFlag(arg) == StdFlag::Version) {
            std::cout << suiteVersionString(programName == "cp45" ? "cp45" : lintMode ? "cl45" : "cc45") << std::endl;
            return 0;
        } else if (lintMode && standardFlag(arg) == StdFlag::Help) {
            std::cout << "Usage: cl45 [options] <input_file.c>\n"
                         "The C linter: cc45's front end and code generator over a file, MEGA65 rules, no output file.\n"
                         "  --checks=LIST       Rules on or off: globs, '-' removes (--checks=-*,mega65-signedness)\n"
                         "  --disable=ID[,ID]   Rules off\n"
                         "  --severity=ID=LEVEL A rule's level: off, info, warning, error\n"
                         "  --profile=P         cc45 (linked with c45.lib; the default) or standalone\n"
                         "  --config=FILE       This configuration, not ~/.config/m65/cc45-lint.yml and .cc45-lint.yml\n"
                         "  --format=F          text (default), json or sarif\n"
                         "  --list-rules        The rules: id, default level, profile, summary\n"
                         "  --explain=ID        A rule in full\n"
                         "  -I -D -O<n> -f...   As cc45 (the file is linted as it would be compiled)\n"
                         "  -v ... -vvvv        Log to stderr\n"
                         "Exit status 1 when a finding is an error. See doc/bin/cl45.md.\n";
            return 0;
        } else if (lintMode && (arg.rfind("--checks=", 0) == 0 || arg.rfind("--disable=", 0) == 0 ||
                                arg.rfind("--profile=", 0) == 0 || arg.rfind("--severity=", 0) == 0)) {
            lintCli.push_back(arg);
        } else if (lintMode && arg.rfind("--format=", 0) == 0) {
            lintFormat = arg.substr(9);
            if (lintFormat != "text" && lintFormat != "json" && lintFormat != "sarif") {
                std::cerr << "cl45: --format=text, json or sarif" << std::endl;
                return 1;
            }
        } else if (lintMode && arg.rfind("--config=", 0) == 0) {
            lintConfigFile = arg.substr(9);
        } else if (lintMode && arg == "--list-rules") {
            lintList = true;
        } else if (lintMode && arg.rfind("--explain=", 0) == 0) {
            lintExplain = arg.substr(10);
        } else if (standardFlag(arg) == StdFlag::Help) {
            // Phase 5.1: Dynamic program name in help output
            std::string inputType = (programName == "cp45") ? "<input_file.c>" : "[options] <input_file.c>";
            std::cout << "Usage: " << programName << " " << inputType << std::endl;
            if (programName != "cp45") {
                std::cout << "  -E             Preprocess only" << std::endl;
                std::cout << "  -S             Generate assembly only" << std::endl;
                std::cout << "  -g             With -o prog.prg: also write prog.dbg, the debug information (ln45 -g)" << std::endl;
            std::cout << "  -Wl,a,b        With -o prog.prg: pass a and b to ln45 (-Wl,--section,SCREEN=0x800 or -Wl,-m); -Xlinker a passes one" << std::endl;
                std::cout << "  -c             Generate object file only" << std::endl;
            } else {
                std::cout << "  (cp45 performs C preprocessing)" << std::endl;
            }
            std::cout << "  -o <file>      Output filename" << std::endl;
            if (programName != "cp45") {
                std::cout << "  -O0..9         Optimization level" << std::endl;
            }
            std::cout << "  -v ... -vvvv   Log to stderr ([" << (programName == "cp45" ? "cp45" : "cc45") << ":INFO] ...): phases (-v), pass activity (-vv)," << std::endl;
            std::cout << "                 internals (-vvv), tokens (-vvvv); ca45/ln45 run at the same level; -v0 off" << std::endl;
            std::cout << "  -I<path>       Include path" << std::endl;
            std::cout << "  -D<name>=<val> Define symbol" << std::endl;
            std::cout << "  -MD            Also write a make dependency file: the output, the source and every file it" << std::endl;
            std::cout << "                 #include's or #embed's (named as the output, .d; -MF <file> another name)" << std::endl;
            std::cout << "  -V, --version  Print the version" << std::endl;
            if (programName != "cp45") {
                std::cout << "  -fzpcall       ZP parameter calling convention (default)" << std::endl;
                std::cout << "  -fno-zpcall    Stack parameter calling convention" << std::endl;
                std::cout << "  -fno-stack16   Keep the ROM's 8-bit CPU stack on page 1 (default: 16-bit stack topped at $CFFF)" << std::endl;
                std::cout << "  -fstack16      The 16-bit CPU stack (default)" << std::endl;
                std::cout << "  -fstack-top=ADDR  Top byte of the 16-bit CPU stack (e.g. 0x9FFF or $9FFF)" << std::endl;
                std::cout << "  -fstack-size=N    Bytes kept for the stack below its top; the heap ends there" << std::endl;
                std::cout << "                 (default 4096; 0x1000 or $1000 too)" << std::endl;
                std::cout << "  -fbss-fill=V   Byte crt0 fills BSS with at startup (default $00; e.g. $FF to find" << std::endl;
                std::cout << "                 code that relies on uninitialized data)" << std::endl;
                std::cout << "  -fstaticalloc  Use static allocation (default)" << std::endl;
                std::cout << "  -fundocumented --target=c64: peepholes may use the 6502's undocumented opcodes (LAX, DCP, SBX, ...)" << std::endl;
                std::cout << "  -fhw-stack-frames  --target=c64: frames on the 6502's 256-byte stack, not the software stack" << std::endl;
                std::cout << "  -fno-staticalloc  Parameters and locals of every function in a stack frame" << std::endl;
                std::cout << "  -foverlay=NAME Code of this file in the overlay NAME (#pragma cc45 overlay(NAME))" << std::endl;
                std::cout << "  -ffunction-sections  A section per function and variable, so ln45 drops what is not reached" << std::endl;
                std::cout << "  -fdiv1-fix     32-bit / and % check a run-time divisor of 1 (the MEGA65's divider is one low" << std::endl;
                std::cout << "                 then for a dividend over $88000000, mega65-core #987); off by default" << std::endl;
                std::cout << "  -ffar-span     Far pointer arithmetic carries through all 32 bits (#pragma cc45 far_span);" << std::endl;
                std::cout << "                 by default an object reached through a far pointer stays in one 16 MB segment" << std::endl;
                std::cout << "  -fno-zp-locals  No base-page blocks ($80-$F1) for pointer variables of functions" << std::endl;
                std::cout << "                 that make calls (for call chains that do not fit there)" << std::endl;
                std::cout << "  -fzp-locals-max=N  Bytes of such a block (default 16; 0 = none)" << std::endl;
                std::cout << "  -fzp-plan=FILE     The blocks' variables as ln45 --zp-plan-out chose them program-wide" << std::endl;
                std::cout << "  -fno-lto       No link-time code generation: the object is only its machine code (by" << std::endl;
                std::cout << "                 default from -O1 it keeps its IR too, and ln45 generates its code" << std::endl;
                std::cout << "                 again for the program it links: the base-page blocks chosen for it)" << std::endl;
                std::cout << "  -fmul-call     Multiplies as calls of the library's __mul16/__mul32 (smaller," << std::endl;
                std::cout << "                 slower; -Os = -O2 -fmul-call)" << std::endl;
                std::cout << "  -ffloat-copy-call=auto|always|never  float copies as calls: when the file's copies pay for the" << std::endl;
                std::cout << "                 helpers (auto, -O1 to -Os), always (a program linking them anyway), never" << std::endl;
                std::cout << "  -ffast-float=N 1: float + - * / and comparisons by RAM routines, not the ROM's" << std::endl;
                std::cout << "                 (faster, about 1 KB; -Ospeed = -O3 -ffast-float=1); 0: off." << std::endl;
                std::cout << "                 -ffast-float alone is =1 (deprecated spelling)" << std::endl;
                std::cout << "  -finline-functions  Inline small functions" << std::endl;
                std::cout << "  -fmax-inline-ir-size=N  Max IR instructions for an inlined function (default 11)" << std::endl;
                std::cout << "  -fmax-unroll-bytes=N    Max estimated code bytes of an unrolled loop (default 128)" << std::endl;
                std::cout << "  -fsigned-default  Plain char/short/int/long are signed (standard C); default is unsigned" << std::endl;
                std::cout << "  -funsigned-char   With -fsigned-default, keep plain char unsigned" << std::endl;
                std::cout << "  -fsigned-char     With -fsigned-default, make plain char signed" << std::endl;
                std::cout << "  -fimplicit-function-declaration  Allow calls of undeclared functions, with a warning" << std::endl;
                std::cout << "                 (default: an error)" << std::endl;
                std::cout << "  -fassume-check Test each __assume(e) at run time: __builtin_trap() when e is false" << std::endl;
                std::cout << "  -f<opt> / -fno-<opt>  Enable / disable an optimization (e.g. -fno-cse,"
                          << " -floop-invariant-code-motion; see doc/architecture/optimizations.md)" << std::endl;
                std::cout << "  --future       Warn when an optimization that is not implemented yet is requested" << std::endl;
                std::cout << "  -floop-idioms  Copy and fill loops of arrays as memmove / memset calls (off by default)" << std::endl;
                std::cout << "  -floop-fill    A counted loop filling a byte array with a constant as one memset" << std::endl;
                std::cout << "                 (DMA; on from -O1, not at -Os)" << std::endl;
                std::cout << "  -fpeel-loop-exits  A while loop's way past it (not entered) with its own copy of the exit" << std::endl;
                std::cout << "                 (from -O2, not at -Os or with -g)" << std::endl;
                std::cout << "  -fcount-down-byte  A counted-down int loop of at most 255 trips counts in a byte" << std::endl;
                std::cout << "  -fsink-load-ops    (load p) op m on bytes: m made just before the load, the byte read in place" << std::endl;
                std::cout << "  -fcold-loop-arms   An if's arm in a loop that holds a loop: after the expected code" << std::endl;
                std::cout << "                 (from -O2; not with -Os)" << std::endl;
                std::cout << "  -floop-pointer-bound  An array's index stepped by an invariant: a pointer and its bound" << std::endl;
                std::cout << "                 (from -O2, not at -Os)" << std::endl;
                std::cout << "  -floop-index-fold  p[i] in a loop stepping p, i invariant: i's offset added to p before it" << std::endl;
                std::cout << "                 (from -O2, not at -Os)" << std::endl;
                std::cout << "  -faddr-elem-split  b[x + j] in a loop, b and x invariant: b + x computed before it" << std::endl;
                std::cout << "  -fconst-arg-clone  a static copy of a function called with one constant loop bound" << std::endl;
                std::cout << "  -floop-unroll-small  unroll loops of at most 4 passes (-O2)" << std::endl;
                std::cout << "  -fstatic-inline    inline a static function called once (IR, -O2)" << std::endl;
                std::cout << "  -fscalar-promotion keep a field read and written in a loop in a temp (IR, -O2)" << std::endl;
                std::cout << "  -fstrict-aliasing  C's type rules for memory: a load of one type does not read" << std::endl;
                std::cout << "                     another's object (-O2, not -Os); -fno-strict-aliasing to opt out" << std::endl;
                std::cout << "  -fknown-bits       integer operations at the width known and demanded bits allow (IR, -O2)" << std::endl;
                std::cout << "  -fsink-increments  a post-increment after its old value's last use, one location for both (IR, -O1)" << std::endl;
                std::cout << "  -fauto-striped A static array used only as a[i] / a[i].m (run-time indexes) kept" << std::endl;
                std::cout << "                 as __striped: one plane per byte (from -O2, and at -Os)" << std::endl;
                std::cout << "  -floop-count-down  A counted loop whose variable only counts, counted down to 0" << std::endl;
                std::cout << "                 at the bottom (dec / bne; on from -O1)" << std::endl;
                std::cout << "  -Roptir        Report IR optimizer actions to stderr" << std::endl;
                std::cout << "  -Rbudget       Report each __budget's cycles and bytes (notes; ca45 -Rbudget)" << std::endl;
                std::cout << "  --call-times=FILE  The routines' times of an object or library, for exact budgets that\n"
                             "                 call them (-Wl, objects and libraries and the standard library: always)" << std::endl;
                std::cout << "  -Rcodegen      With -S: the reason for each instruction as a comment" << std::endl;
                std::cout << "  -Ralloc        Where each parameter, local and temporary is placed, and why (stderr; with -S also as comments)" << std::endl;
                std::cout << "  --pragma <p>   Accepted, no effect (as --emit-ir)" << std::endl;
                std::cout << "  --prg-base <a> PRG load address (hex)" << std::endl;
                std::cout << "  --target=NAME  The machine: mega65 (default) or c64 (CC45_TARGET when not given;\n"
                             "                 -DC64U: the C64 Ultimate's features in the library). c64: work in\n"
                             "                 progress: ca45 lowers the 45GS02 code to the 6502's" << std::endl;
                std::cout << "  --save-temps   Keep the assembly given to ca45 (temp_<pid>.s45) and the loop-rotation trials' (temp_<pid>.trialN.s45)" << std::endl;
            }
            std::cout << "Configuration: See ~/.config/m65/" << programName << ".conf or doc/bin/CONFIGURATION.md" << std::endl;
            return 0;
        } else if (arg == "-c") {
            config.objectOnly = true;
        } else if (arg == "-S") {
            config.assemblyOnly = true;
        } else if (arg == "-E") {
            config.preprocessOnly = true;
        } else if (arg == "--save-temps" || arg == "-save-temps") {   // (GCC's spelling too)
            config.saveTemps = true;
        } else if (arg == "-o" && i + 1 < allArgs.size()) {
            config.outputFile = allArgs[++i];
            outputFileSet = true;
        } else if (arg == "-MD") {
            depFile = true;
        } else if (arg == "-MF" && i + 1 < allArgs.size()) {
            depFilePath = allArgs[++i];
        } else if (arg == "-fzpcall") {
            config.zpCallMode = true;
        } else if (arg == "-fno-zpcall") {
            config.zpCallMode = false;
        } else if (arg == "-fno-stack16") {
            config.stackTop = 0;
        } else if (arg == "-fstack16") {
            config.stackTop = -1;
        } else if (arg.rfind("-fstack-top=", 0) == 0) {
            std::string v = arg.substr(12);
            int base = 10;
            if (!v.empty() && v[0] == '$') { v = v.substr(1); base = 16; }
            else if (v.size() > 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) { v = v.substr(2); base = 16; }
            try { config.stackTop = (int)(std::stoul(v, nullptr, base) & 0xFFFF); }
            catch (...) { std::cerr << "cc45: error: invalid -fstack-top value '" << arg.substr(12) << "'" << std::endl; return 1; }
        } else if (arg.rfind("-Wl,", 0) == 0) {
            // -Wl,a,b: ln45 options of a one-step build, split at the commas
            std::string rest = arg.substr(4), item;
            std::stringstream ws(rest);
            while (std::getline(ws, item, ',')) if (!item.empty()) config.linkerArgs.push_back(item);
        } else if (arg == "-Xlinker" && i + 1 < allArgs.size()) {
            config.linkerArgs.push_back(allArgs[++i]);
        } else if (arg == "-g") {
            config.debugFile = true;   // (one-step build: ln45 -g writes <program>.dbg)
            // (a variable's store moved to the loop's way: the debugger
            // would show it unset before the loop, #1345; -fpeel-loop-exits
            // still takes it)
            config.optOverrides.emplace("ExitPeel", false);
            // (a counted-down int's counter a byte: the debugger reads two)
            config.optOverrides.emplace("CountDownByte", false);
        } else if (arg == "-ffunction-sections") {
            config.functionSections = true;
        } else if (arg == "-fno-function-sections") {
            config.functionSections = false;
        } else if (arg == "-fundocumented") {
            config.undocumented = true;   // (#1241: --target=c64's peepholes may use LAX, DCP, SBX, ...)
        } else if (arg == "-fno-undocumented") {
            config.undocumented = false;
        } else if (arg == "-fdiv1-fix") {
            config.div1Fix = true;       // (#795: the core's divider and a divisor of 1)
        } else if (arg == "-fno-div1-fix") {
            config.div1Fix = false;
        } else if (arg == "-ffar-span") {
            config.farSpan = true;       // (#1140: far pointer ± n carries into byte 3)
        } else if (arg == "-fno-far-span") {
            config.farSpan = false;
        } else if (arg.rfind("-foverlay=", 0) == 0) {
            config.overlayName = arg.substr(10);
            bool ok = !config.overlayName.empty();
            for (char ch : config.overlayName) if (!std::isalnum((unsigned char)ch) && ch != '_') ok = false;
            if (!ok) { std::cerr << "cc45: error: invalid -foverlay name '" << config.overlayName << "' (letters, digits, _)" << std::endl; return 1; }
        } else if (arg.rfind("-fstack-size=", 0) == 0) {
            std::string v = arg.substr(13);
            int base = 10;
            if (!v.empty() && v[0] == '$') { v = v.substr(1); base = 16; }
            else if (v.size() > 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) { v = v.substr(2); base = 16; }
            unsigned long sv = 0;
            try { size_t used = 0; sv = std::stoul(v, &used, base); if (used != v.size() || sv > 0xFFFF) throw 0; }
            catch (...) { std::cerr << "cc45: error: invalid -fstack-size value '" << arg.substr(13) << "' (0-65535, $1000, 0x1000)" << std::endl; return 1; }
            config.stackSize = (int)sv;
        } else if (arg.rfind("-fbss-fill=", 0) == 0) {
            std::string v = arg.substr(11);
            int base = 10;
            if (!v.empty() && v[0] == '$') { v = v.substr(1); base = 16; }
            else if (v.size() > 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) { v = v.substr(2); base = 16; }
            unsigned long fv = 0;
            try { size_t used = 0; fv = std::stoul(v, &used, base); if (used != v.size() || fv > 255) throw 0; }
            catch (...) { std::cerr << "cc45: error: invalid -fbss-fill value '" << arg.substr(11) << "' (a byte: 0-255, $FF, 0xFF)" << std::endl; return 1; }
            config.bssFill = (int)fv;
        } else if (arg == "-fhw-stack-frames" || arg == "-fno-hw-stack-frames") {
            // --target=c64: functions' frames on the 6502's page 1 (256
            // bytes, with the KERNAL's) instead of the software stack
            setenv("CC45_HW_STACK_FRAMES", arg[2] == 'h' ? "1" : "0", 1);
        } else if (arg == "-fstaticalloc") {
            config.staticAllocMode = true;
        } else if (arg == "-fno-staticalloc") {
            config.staticAllocMode = false;
        } else if (arg == "-fmul-call") {
            // multiplies as calls of __mul16 / __mul32 (smaller, slower)
            setenv("CC45_MUL_CALL", "1", 1);
        } else if (arg == "-ffast-float" || arg.rfind("-ffast-float=", 0) == 0) {
            // =1 (and the deprecated bare form): + - * / and comparisons of
            // floats by the RAM routines (float_fast.s45); =0: off (#614)
            std::string lv = arg.size() > 13 ? arg.substr(13) : "1";
            if (lv != "0" && lv != "1") {
                std::cerr << "Error: -ffast-float=" << lv << ": the level is 0 or 1" << std::endl;
                return 1;
            }
            config.fastFloat = lv[0] - '0';
        } else if (arg.rfind("-ffloat-copy-call=", 0) == 0) {
            // auto: the file's copies as calls when they save more than the
            // helpers' code; always: whatever they save (a program that links
            // the helpers anyway); never: -fno-float-copy-call (#1008)
            std::string v = arg.substr(18);
            if (v == "auto") { config.optOverrides["FloatCopyCall"] = true; config.floatCopyCallAlways = false; }
            else if (v == "always") { config.optOverrides["FloatCopyCall"] = true; config.floatCopyCallAlways = true; }
            else if (v == "never") { config.optOverrides["FloatCopyCall"] = false; config.floatCopyCallAlways = false; }
            else {
                std::cerr << "Error: -ffloat-copy-call=" << v << ": auto, always or never" << std::endl;
                return 1;
            }
        } else if (arg == "-fno-fast-float") {
            config.fastFloat = 0;
        } else if (arg == "-fno-mul-call") {
            // (inline everywhere; without either, calls outside loops)
            setenv("CC45_MUL_CALL", "0", 1);
        } else if (arg == "-fno-zp-locals") {
            // no base-page blocks ($80-$F1) for pointer variables of functions that make calls
            setenv("CC45_NO_ZP_LOCALS", "1", 1);
            zpBlockOption = arg;
        } else if (arg == "-fzp-locals") {
            unsetenv("CC45_NO_ZP_LOCALS");
        } else if (arg.rfind("-fzp-plan=", 0) == 0) {
            // ln45's program-wide choice of base-page block variables (#304)
            setenv("CC45_ZP_PLAN", arg.substr(10).c_str(), 1);
        } else if (arg.rfind("-fzp-locals-max=", 0) == 0) {
            // bytes of a function's base-page block (default 16)
            setenv("CC45_ZP_LOCALS_MAX", arg.substr(16).c_str(), 1);
            zpBlockOption = "-fzp-locals-max";
        } else if (arg == "--target" || arg.rfind("--target=", 0) == 0) {
            // the machine (Target.hpp): mega65 or c64 (C64 target, phase 0)
            if (arg == "--target" && i + 1 >= allArgs.size()) {
                std::cerr << programName << ": error: --target needs a name (" << cc45target::names() << ")" << std::endl;
                return 1;
            }
            std::string n = arg == "--target" ? allArgs[++i] : arg.substr(9);
            if (!cc45target::byName(n)) {
                std::cerr << programName << ": error: unknown target '" << n << "' (" << cc45target::names() << ")" << std::endl;
                return 1;
            }
            config.target = cc45target::byName(n)->name;
        } else if (arg == "--prg-base" && i + 1 < allArgs.size()) {
            // hex: 3000, 0x3000 or $3000 (an uncaught std::stoul exception
            // ended cc45 on $3000, #722)
            std::string v = allArgs[++i];
            std::string digits = !v.empty() && v[0] == '$' ? v.substr(1) : v;
            size_t used = 0;
            unsigned long a = 0;
            try { a = std::stoul(digits, &used, 16); } catch (...) { used = 0; }
            if (digits.empty() || used != digits.size() || a > 0xFFFF) {
                std::cerr << "cc45: error: invalid --prg-base value '" << v << "' (a hex address: 3000, 0x3000 or $3000)" << std::endl;
                return 1;
            }
            config.prgBase = (uint32_t)a;
            config.prgBaseSet = true;
        } else if (arg == "-fassume-check" || arg == "-fno-assume-check") {
            // each __assume(e) tested: __builtin_trap() when e is false (#768)
            config.assumeCheck = arg == "-fassume-check";
        } else if (arg == "-fimplicit-function-declaration") {
            config.allowImplicitFunctionDecl = true;
        } else if (arg == "-fno-implicit-function-declaration") {
            config.allowImplicitFunctionDecl = false;
        } else if (arg == "-finline-functions") {
            config.inlineSmallFunctions = true;
        } else if (arg == "-fsigned-default") {
            config.signedDefault = true;
        } else if (arg == "-fno-signed-default") {
            config.signedDefault = false;
        } else if (arg == "-funsigned-char") {
            config.unsignedChar = true;
        } else if (arg == "-fsigned-char") {
            config.unsignedChar = false;
        } else if (arg.rfind("-fmax-unroll-bytes=", 0) == 0) {
            std::string sizeStr = arg.substr(19);
            try {
                config.maxUnrollBytes = std::stoi(sizeStr);
            } catch (...) {
                std::cerr << "Invalid size for -fmax-unroll-bytes: " << sizeStr << std::endl;
            }
        } else if (arg.rfind("-fmax-inline-ir-size=", 0) == 0) {
            std::string sizeStr = arg.substr(21);
            try {
                config.maxInlineIRSize = std::stoi(sizeStr);
            } catch (...) {
                std::cerr << "Invalid IR size for -fmax-inline-ir-size: " << sizeStr << std::endl;
            }
        } else if (arg == "--pragma" && i + 1 < allArgs.size()) {
            config.cliPragmas.push_back(allArgs[++i]);
        } else if (arg == "--emit-ir") {
            config.emitIR = true;
        } else if (arg == "-Rcodegen") {
            config.emitReasons = true;
        } else if (arg == "-Ralloc") {
            config.allocReport = true;
        } else if (arg == "-Roptir") {
            config.traceIROpt = true;
        } else if (arg.rfind("--call-times=", 0) == 0 && arg.size() > 13) {
            config.callTimeFiles.push_back(arg.substr(13));   // (#1185)
        } else if (arg == "-Rbudget") {
            config.budgetReport = true;
        } else if (arg == "--future") {
            config.futureWarnings = true;
        } else if (arg.substr(0, 2) == "-O") {
            std::string levelStr = arg.substr(2);
            if (!levelStr.empty() && levelStr[0] >= '0' && levelStr[0] <= '9') {
                config.optimizationLevel = levelStr[0] - '0';
                if (levelStr.size() > 1)   // (-O2x, -O10: the first digit, #1004)
                    std::cerr << programName << ": warning: unknown optimization level '" << arg << "' (using -O"
                              << levelStr[0] << ")" << std::endl;
            } else if (levelStr == "s" || levelStr == "size") {
                // -Os: -O2, and code size over speed (multiplies as calls, no
                // loop rotation unless -frotate-loops)
                config.optimizationLevel = 2;
                setenv("CC45_MUL_CALL", "s", 1);   // (as 1; "s": -Os's, which a cycles budget's code leaves, #1166)
                setenv("CC45_OPT_SIZE", "1", 1);   // (ln45 inlines into it only where no larger, #1086)
                config.optSize = true;             // (ca45 -Os: code size over speed there too, #1206)
                if (config.optOverrides.emplace("LoopRotation", false).second) config.osNoRotate = true;
                // (larger: the stores on entry, #776; __inline_var still honoured)
                if (config.optOverrides.emplace("InlineVars", false).second) config.osNoInlineVars = true;
                // (memset and its DMA job linked in: larger unless the
                // program uses them anyway; -floop-fill takes them, #1244)
                config.optOverrides.emplace("LoopFill", false);
                // (the loop twice: its pointer form and as written, #1244)
                config.optOverrides.emplace("LoopPointerBound", false);
                // (the offset's add before the loop: larger, #1272)
                config.optOverrides.emplace("LoopIndexFold", false);
                // (a second copy of the function, #1345)
                config.optOverrides.emplace("ConstArgClone", false);
                // (larger: the copies, #1345)
                config.optOverrides.emplace("LoopUnrollSmall", false);
                // (larger: the exit block's copy, #1345)
                config.optOverrides.emplace("ExitPeel", false);
                // (larger: a jump into the arm and one back, #1407)
                config.optOverrides.emplace("ColdLoopArms", false);
                config.optOverrides.emplace("StaticInline", false);
                // (C's type rules for memory: only where asked, #1351)
                config.optOverrides.emplace("StrictAliasing", false);
            } else if (levelStr == "speed") {
                // -Ospeed: -O3 and -ffast-float (unless -fno-fast-float)
                config.optimizationLevel = 3;
                ospeedFastFloat = true;
            } else {
                // -O alone, or a level of another compiler's: -O0, said so
                // (it turned every optimization off silently, #1004)
                config.optimizationLevel = 0;
                std::string hint = optLevelSuggestion(levelStr);
                if (levelStr.empty())
                    std::cerr << programName << ": warning: '-O' without a level is -O0 here (gcc and clang take it as -O1)"
                              << std::endl;
                else
                    std::cerr << programName << ": warning: unknown optimization level '" << arg << "' (using -O0"
                              << (hint.empty() ? std::string("; the levels: -O0 to -O9, -Os, -Osize, -Ospeed")
                                               : "; did you mean " + hint + "?")
                              << ")" << std::endl;
            }
        } else if (Logger::parseFlag(arg, config.verboseLevel)) {
            // -v ... -vvvv (cumulative), -v0: Logger.hpp
        } else if (arg == "-I" && i + 1 < allArgs.size()) {
            userIncludes.push_back(allArgs[++i]);
        } else if (arg.substr(0, 2) == "-I") {
            userIncludes.push_back(arg.substr(2));
        } else if (arg.substr(0, 2) == "-D") {
            // -DNAME[=V], or -D NAME[=V] as GCC takes it (#723: -D alone
            // defined an empty name and NAME became the input file)
            std::string def = arg.substr(2);
            if (def.empty()) {
                if (i + 1 >= allArgs.size()) {
                    std::cerr << programName << ": error: -D needs a macro name" << std::endl;
                    return 1;
                }
                def = allArgs[++i];
            }
            size_t eq = def.find('=');
            std::string name = eq == std::string::npos ? def : def.substr(0, eq);
            if (name.empty()) {
                std::cerr << programName << ": error: -D" << def << ": no macro name" << std::endl;
                return 1;
            }
            symbols[name] = eq == std::string::npos ? "1" : def.substr(eq + 1);
        } else if (arg == "-flto" || arg == "-fno-lto") {
            // the IR in the object, for ln45's link-time code generation
            // (#1026; on by default from -O1, #1052)
            ltoFlag = arg == "-flto" ? 1 : 0;
        } else if (arg.size() > 2 && arg.compare(0, 2, "-f") == 0) {
            // -f<optimization> / -fno-<optimization> (OptimizationCatalog)
            bool enable = arg.compare(0, 5, "-fno-") != 0;
            std::string name = enable ? arg.substr(2) : arg.substr(5);
            if (const OptimizationInfo* o = OptimizationCatalog::find(name)) {
                config.optOverrides[o->name] = enable;
                if (o->name == std::string("LoopRotation")) config.osNoRotate = false;   // (-f / -fno- wins over -Os's, #1166)
                if (o->name == std::string("InlineVars")) config.osNoInlineVars = false;   // (#776: likewise)
                // (-fno-loop-unrolling: no unrolling at all, -O2's small loops' either; #1345)
                if (o->name == std::string("LoopUnrolling") && !enable) config.optOverrides["LoopUnrollSmall"] = false;
                requestedOpts.push_back(o->name);
            } else {
                std::cerr << programName << ": warning: unknown option '" << arg << "' ignored" << std::endl;
            }
        } else if (arg.size() > 1 && arg[0] == '-') {
            std::cerr << programName << ": warning: unknown option '" << arg << "' ignored" << std::endl;
        } else {
            config.inputFile = arg;
        }
    }

    if (ospeedFastFloat && config.fastFloat < 0) config.fastFloat = 1;

    // --future: a requested optimization that is not implemented (any order of
    // --future and the -f flags); -fno-<always on> cannot take effect
    for (const auto& n : requestedOpts) {
        const OptimizationInfo* o = OptimizationCatalog::getOptimization(n);
        if (!o) continue;
        if (!o->implemented()) {
            if (config.futureWarnings)
                std::cerr << programName << ": warning: optimization '" << o->kebabName()
                          << "' is not implemented yet; -f" << (config.optOverrides[n] ? "" : "no-")
                          << o->kebabName() << " has no effect" << std::endl;
        } else if (o->impl == OptimizationImpl::ALWAYS_ON && !config.optOverrides[n]) {
            std::cerr << programName << ": warning: '" << o->kebabName()
                      << "' is part of code generation and cannot be disabled" << std::endl;
        }
    }

    // cl45: the configuration (files, then the command line), --list-rules, --explain
    if (lintMode) {
        std::string dir = ".";
        size_t sl = config.inputFile.find_last_of('/');
        if (sl != std::string::npos) dir = config.inputFile.substr(0, sl);
        std::string err;
        bool ok = lintConfigFile.empty() ? lintEngine.config.loadDefaults(dir, err)
                                         : lintEngine.config.loadFile(lintConfigFile, err);
        for (const auto& a : lintCli) ok = ok && lintEngine.config.applyOption(a, err);
        lintEngine.config.printWarnings(std::cerr, "cl45");
        if (!ok) {
            std::cerr << "cl45: error: " << err << std::endl;
            return 1;
        }
        Logger::setLevel(config.verboseLevel);
        for (const auto& f : lintEngine.config.sources) LOG_INFO("cl45", "configuration " << f);
        if (!lintEngine.config.profile.empty()) lintEngine.profile = lintEngine.config.profile;
        if (!lintExplain.empty()) {
            if (!lintEngine.explain(std::cout, lintExplain)) {
                std::cerr << "cl45: no rule '" << lintExplain << "' (--list-rules)" << std::endl;
                return 1;
            }
            return 0;
        }
        if (lintList) {
            lintEngine.listRules(std::cout);
            return 0;
        }
        // (the system headers by name: the search list holds the -I
        // directories too, a project's headers)
        lintCtx.systemDirs.push_back(systemInclude);
        // (and a CC45_INCLUDE directory that holds the library's headers: a
        // copy of them, as in the Docker image, is not the project's code; #630)
        if (const char* envInc = std::getenv("CC45_INCLUDE")) {
            std::stringstream dirs(envInc);
            std::string d;
            while (std::getline(dirs, d, ':'))
                if (!d.empty() && access((d + "/stdio.h").c_str(), R_OK) == 0 &&
                    access((d + "/mega65.h").c_str(), R_OK) == 0)
                    lintCtx.systemDirs.push_back(d);
        }
        for (auto& d : lintCtx.systemDirs) if (!d.empty() && d.back() != '/') d += '/';
        config.lint = &lintCtx;
        config.objectOnly = true;      // (as a file is compiled for a program: relocatable)
        config.assemblyOnly = false;
        config.preprocessOnly = false;
    }

    // cc45 -E without -o: a.out (cp45 prints to standard output, #726)
    if (config.preprocessOnly && !outputFileSet && programName != "cp45" && !lintMode)
        config.outputFile = "a.out";

    // -o - is standard output for text (-E, -S); an object or a program is
    // binary: refused rather than written to a terminal or to a file named "-" (#754)
    if (!lintMode && config.outputFile == "-" && !config.preprocessOnly && !config.assemblyOnly) {
        std::cerr << programName << ": error: -o - (standard output) is only for -E and -S; "
                  << (config.objectOnly ? "an object" : "a program") << " needs a file name" << std::endl;
        return 1;
    }

    if (config.inputFile.empty()) {
        // Phase 5.1: Dynamic program name in error message
        std::cerr << "Usage: " << programName << " [options] <input_file.c>" << std::endl;
        return 1;
    }

    // Set compilation config. The search order (after the including file's
    // directory), as GCC's: -I, then CC45_INCLUDE (as CPATH), then the
    // library's headers, so a program's -I header can stand for one of the
    // library's (#977; -I came last)
    config.includePaths = userIncludes;
    config.includePaths.insert(config.includePaths.end(), includePaths.begin(), includePaths.end());
    config.symbols = symbols;

    // Link-time code generation (#1052): on from -O1 (the object keeps its
    // IR, ln45 generates its code again for the program); -O0 is the code as
    // written, -fno-lto none (and the one-step build links with ln45 --no-lto)
    {
        bool forObject = !config.assemblyOnly && !config.preprocessOnly && !lintMode;
        if (ltoFlag == 1 && config.optimizationLevel == 0 && forObject)
            std::cerr << programName << ": warning: -flto has no effect at -O0 (the object is the code as written)"
                      << std::endl;
        config.lto = ltoFlag != 0 && config.optimizationLevel >= 1 && !lintMode;
        config.noLtoLink = ltoFlag == 0;
        if (config.lto && forObject && !zpBlockOption.empty())
            std::cerr << programName << ": warning: " << zpBlockOption
                      << " has no effect with LTO (the link chooses the blocks); -fno-lto to keep it" << std::endl;
    }

    // Use CompilationPipeline to compile
    Logger::setLevel(config.verboseLevel);
    CompilationPipeline pipeline(config);
    CompilationResult result = pipeline.compile();

    if (!result.success) {
        if (!result.errorPrinted) std::cerr << "Compilation error: " << result.error << std::endl;
        return result.exitCode;
    }
    if (lintMode) {
        lintEngine.write(std::cout, lintFormat, "cl45");
        return lintEngine.anyError() ? 1 : 0;
    }
    if (depFile) {
        // the target: the output (cp45 to standard output: the source's name with .i)
        std::string target = result.outputFile.empty() ? config.outputFile : result.outputFile;
        if (target.empty() || target == "-") {
            target = config.inputFile;
            size_t dot = target.rfind('.'), sl = target.find_last_of('/');
            if (dot != std::string::npos && (sl == std::string::npos || dot > sl)) target = target.substr(0, dot);
            target += ".i";
        }
        std::vector<std::string> deps{config.inputFile};
        deps.insert(deps.end(), result.dependencies.begin(), result.dependencies.end());
        std::string err;
        if (!depfile::write(depFilePath.empty() ? depfile::defaultPath(target) : depFilePath, target, deps, err)) {
            std::cerr << Logger::tool() << ": error: " << err << std::endl;
            return 1;
        }
    }

    LOG_INFO(Logger::tool(), "Compilation successful: " << result.outputFile);

    return 0;
}
