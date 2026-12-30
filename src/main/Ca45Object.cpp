// ca45's assembly to an object, as a function (#1051): see Ca45Object.hpp
#include "Ca45Object.hpp"
#include "Target.hpp"
#include "AsmMacro.hpp"
#include "AssemblerLexer.hpp"
#include "AssemblerOpcodeDatabase.hpp"
#include "Diagnostic.hpp"
#include "Logger.hpp"
#include "O45Emitter.hpp"
#include <cctype>

namespace ca45obj {

Option applyOption(const std::string& arg, Settings& s, std::string& error) {
    if (arg.rfind("--target=", 0) == 0) {
        // the machine (Target.hpp): its CPU, the 45GS02 code lowered to the
        // 6502's, its macro (__C64__ = 1; the MEGA65's none, as before)
        const cc45target::Target* t = cc45target::byName(arg.substr(9));
        if (!t) {
            error = "unknown target '" + arg.substr(9) + "' (" + cc45target::names() + ")";
            return Option::BAD;
        }
        s.cpu6502 = t->cpu == cc45target::Cpu::M6502;
        s.lower6502 = s.cpu6502;
        if (t != &cc45target::mega65()) {
            s.initialSymbols[t->predefine] = "1";
            s.predefinedSymbols[t->predefine] = 1;
        }
    } else if (arg == "-ffunction-sections") {
        s.functionSections = true;
    } else if (arg == "-fundocumented") {
        s.undocumented = true;   // (#1241: peepholes with LAX, DCP, ISC, SLO, RLA, SRE, RRA, SBX under --target=c64)
    } else if (arg == "-fno-undocumented") {
        s.undocumented = false;
    } else if (arg == "-Roptimizer") {
        s.verboseOptimizer = true;
    } else if (arg == "-Rbudget") {
        s.reportBudget = true;
    } else if (arg == "--budget-at-link") {
        s.budgetsToLink = true;
    } else if (arg.rfind("--call-times=", 0) == 0) {
        if (arg.size() == 13) {
            error = "--call-times= takes an object or a library";
            return Option::BAD;
        }
        s.callTimeFiles.push_back(arg.substr(13));
    } else if (arg == "-Rmachstate") {
        s.traceMachState = true;
    } else if (arg == "--experimental") {
        s.enableExperimental = true;
    } else if (arg == "-Woverflow" || arg == "--warn-overflow") {
        s.warnOverflow = true;
    } else if (arg == "-Wunderflow" || arg == "--warn-underflow") {
        s.warnUnderflow = true;
    } else if (arg.compare(0, 2, "-O") == 0) {
        std::string levelStr = arg.substr(2);
        if (!levelStr.empty() && levelStr[0] >= '0' && levelStr[0] <= '3') s.optimizationLevel = levelStr[0] - '0';
        else s.optimizationLevel = 2;  // -O defaults to O2
        // -Os: -O2, code size over speed (cc45 -Os passes it, so it is in
        // the IR record's assembler options too: ln45's link-time assembly
        // chooses as ca45 did, #1206)
        s.optSize = levelStr == "s";
        s.optFlags = OptimizationFlags::fromLevel(s.optimizationLevel);
    } else if (arg.compare(0, 2, "-P") == 0) {
        // Named optimization flags: -P<Name> to enable, -PNo<Name> to disable.
        // The whole name first: NoOpBra is a pass of its own (-PNoOpBra
        // enables it, -PNoNoOpBra disables it, #635); then "No" + a name
        OptimizationFlags& f = s.optFlags;
        auto setFlag = [&](const std::string& n, bool enable) -> bool {
            // IR-level optimizations
            if (n == "StrengthReduction") f.strengthReduction = enable;
            else if (n == "AlgebraicSimplify") f.algebraicSimplify = enable;
            else if (n == "TypeNarrowing") f.typeNarrowing = enable;
            else if (n == "BranchFold") f.branchFold = enable;
            else if (n == "CSE") f.cse = enable;
            else if (n == "LICM") f.licm = enable;
            else if (n == "CopyChains") f.copyChains = enable;
            else if (n == "AddrElemFusion") f.addrElemFusion = enable;
            // Assembler-level optimizations
            else if (n == "JSRRelocate") f.jsrRelocate = enable;
            else if (n == "TailCall") f.tailCall = enable;
            else if (n == "BranchInvert") f.branchInvert = enable;
            else if (n == "JmpBra") f.jmpBra = enable;
            else if (n == "NoOpBra") f.noOpBra = enable;
            else if (n == "CmpElimination") f.cmpElimination = enable;
            else if (n == "RedundantLoad") f.redundantLoad = enable;
            else if (n == "DeadStore") f.deadStore = enable;
            else if (n == "TailDedup") f.tailDedup = enable;
            else if (n == "PreserveXSP") f.preserveXSP = enable;
            else if (n == "SeqExtract") f.seqExtract = enable;
            else if (n == "StoreLoadPair") f.storeLoadPair = enable;
            else if (n == "FCmpOpt") f.fcmpOpt = enable;
            else if (n == "TSXRedundant") f.tsxRedundant = enable;
            else if (n == "QuadMove") f.quadMove = enable;
            else if (n == "LoopRegs") f.loopRegs = enable;
            else return false;
            return true;
        };
        std::string flagName = arg.substr(2);
        if (!setFlag(flagName, true) && flagName.substr(0, 2) == "No") setFlag(flagName.substr(2), false);
    } else if (arg.compare(0, 2, "-I") == 0) {
        s.includePaths.push_back(arg.substr(2));
    } else if (arg.compare(0, 2, "-D") == 0) {
        std::string define = arg.substr(2);
        size_t eq = define.find('=');
        if (eq != std::string::npos) {
            std::string name = define.substr(0, eq);
            std::string valStr = define.substr(eq + 1);
            s.initialSymbols[name] = valStr;
            uint32_t val = 0;
            // ($hex, %binary or decimal; a std::stoul exception ended ca45, #728)
            std::string digits = valStr;
            int base = 10;
            if (!digits.empty() && digits[0] == '$') { digits = digits.substr(1); base = 16; }
            else if (!digits.empty() && digits[0] == '%') { digits = digits.substr(1); base = 2; }
            size_t used = 0;
            try { val = (uint32_t)std::stoul(digits, &used, base); } catch (...) { used = 0; }
            if (digits.empty() || used != digits.size()) {
                error = "-D" + name + "=" + valStr + ": the value must be a number ($hex, %binary or decimal)";
                return Option::BAD;
            }
            s.predefinedSymbols[name] = val;
        } else {
            s.initialSymbols[define] = "1";
            s.predefinedSymbols[define] = 1;
        }
    } else {
        return Option::OTHER;
    }
    return Option::APPLIED;
}

void addDefaults(Settings& s) {
    if (s.predefinedSymbols.find("cc45.zeroPageStart") == s.predefinedSymbols.end())
        s.predefinedSymbols["cc45.zeroPageStart"] = 0x02;
    if (s.predefinedSymbols.find("__sp_base") == s.predefinedSymbols.end())
        s.predefinedSymbols["__sp_base"] = 0x0101;
}

bool parse(Unit& unit, const std::string& sourceRaw, const std::string& inputFile, const Settings& s,
           std::ostream& diag) {
    LOG_INFO("ca45", "Preprocessing " << inputFile << "...");
    std::string source;
    try {
        source = unit.preprocessor.process(sourceRaw, s.initialSymbols, s.includePaths, inputFile);
    } catch (const PreprocessError& e) {
        // at its line: a missing #include / .include file at the line naming it
        diag << formatDiagnostic(e.file, e.line, 1, Severity::Error, e.message) << std::endl;
        return false;
    } catch (const std::exception& e) {
        diag << formatDiagnostic(inputFile, 1, 1, Severity::Error, e.what()) << std::endl;
        return false;
    }
    // .macro ... .endmacro
    {
        std::string expanded, merr;
        if (!expandAsmMacros(source, inputFile, expanded, merr)) {
            diag << "ca45: error: " << merr << std::endl;
            return false;
        }
        source = std::move(expanded);
    }

    LOG_INFO("ca45", "Lexing " << inputFile << "...");
    // -fundocumented's peepholes: the undocumented instructions on (as --cpu 6502x and .cpu 6510x turn them on)
    if (s.undocumented && s.cpu6502) AssemblerOpcodeDatabase::setUndocumented(true);
    AssemblerLexer lexer(source);
    std::vector<AssemblerToken> tokens = lexer.tokenize();
    if (Logger::isEnabled(LogLevel::TRACE))
        for (const auto& token : tokens)
            LOG_TRACE("ca45", "Token: " << token.typeToString() << " (" << token.value << ") at " << token.line << ":"
                                        << token.column);

    unit.parser = std::make_unique<AssemblerParser>(tokens, s.predefinedSymbols);
    AssemblerParser& parser = *unit.parser;
    if (s.functionSections) parser.functionSections = true;
    parser.cpu6502 = s.cpu6502;
    parser.lower6502_ = s.lower6502;
    parser.undocPeep6502_ = s.undocumented && s.lower6502;
    parser.setSourceFile(inputFile);
    parser.setTokenFiles(lexer.files());   // (the files of #include'd lines, for messages)
    parser.setBadNumbers(lexer.badNumbers());
    parser.verboseOptimizer = s.verboseOptimizer;
    parser.reportBudget = s.reportBudget;
    parser.optSize = s.optSize;
    parser.budgetsToLink = s.budgetsToLink;
    parser.callTimeFiles = s.callTimeFiles;
    parser.traceMachState = s.traceMachState;
    parser.enableExperimental = s.enableExperimental;
    parser.warnOverflow = s.warnOverflow;
    parser.warnUnderflow = s.warnUnderflow;
    parser.optimizationLevel = s.optimizationLevel;
    parser.optFlags = s.optFlags;
    parser.lintMode = s.lintMode;
    parser.pass1();
    if (parser.hasErrors()) {
        for (const auto& err : parser.getErrors()) diag << err << std::endl;
        return false;
    }
    return true;
}

std::vector<uint8_t> object(AssemblerParser& parser, const std::string& inputFile, std::ostream& diag) {
    parser.pass2(false);
    // A call/jump to a symbol that is neither defined nor .extern would
    // silently assemble to $0000 (and the optimizer may even turn it into
    // a branch): report it
    int undefinedTargets = 0;
    for (const auto& st : parser.statements) {
        if (st->deleted || st->type != AssemblerParser::Statement::INSTRUCTION) continue;
        std::string mn = st->instr.mnemonic;
        for (auto& ch : mn) ch = (char)std::tolower((unsigned char)ch);
        if (mn != "jsr" && mn != "jmp" && mn != "bsr") continue;
        const std::string& op = st->instr.operand;
        if (op.empty() || !(std::isalpha((unsigned char)op[0]) || op[0] == '_')) continue;
        bool plain = true;
        for (char ch : op) if (!(std::isalnum((unsigned char)ch) || ch == '_' || ch == '.')) { plain = false; break; }
        if (!plain) continue;
        if (parser.isExternSymbol(op) || parser.resolveSymbol(op, st->scopePrefix)) continue;
        diag << (st->sourceFile.empty() ? inputFile : st->sourceFile) << ":" << (st->sourceLine ? st->sourceLine : st->line)
             << ": error: undefined symbol '" << op << "' (" << mn
             << "); declare it .extern if another object defines it" << std::endl;
        undefinedTargets++;
    }
    if (undefinedTargets) return {};
    // a .zar block without its size exported: ln45 would reserve no
    // bytes for it, and other blocks could take them (#716)
    for (const auto& z : parser.zarBlocks) {
        std::string sz = "cc45.zarsize." + z.proc;
        const auto& symtab = parser.getSymbolTable();
        auto it = symtab.find(sz);
        bool exported = it != symtab.end() && it->second.segment != "__extern__" && it->second.value > 0 &&
                        (parser.isGlobalSymbol(sz) || parser.isWeakSymbol(sz));
        if (!exported)
            diag << (z.file.empty() ? inputFile : z.file) << ":" << z.line << ": warning: the .zar block of '" << z.proc
                 << "' has no size: export it (.global " << sz << " / " << sz
                 << " = <bytes>), or ln45 reserves no base-page bytes for it" << std::endl;
    }
    return emitO45(parser);
}

void reportException(const std::exception& e, const std::string& inputFile, std::ostream& diag) {
    if (auto* d = dynamic_cast<const AsmDiagnostics*>(&e)) {
        for (const auto& l : d->lines) diag << l << std::endl;   // (each at its line)
    } else if (auto* f = dynamic_cast<const AsmFileError*>(&e)) {
        diag << f->file << ": " << f->what() << std::endl;   // (a line of an #include'd file)
    } else {
        // (a message that already names its file and line is not given the
        // file's name again: "t.s45: t.s45:2:1: error: ...", #730)
        std::string m = e.what();
        std::string firstLine = m.substr(0, m.find('\n'));
        bool located = firstLine.find(": error: ") != std::string::npos || firstLine.find(": warning: ") != std::string::npos;
        diag << (located ? "" : inputFile + ": ") << m << std::endl;
    }
}

bool assemble(const std::string& source, const std::string& inputFile, const Settings& s, std::vector<uint8_t>& o45,
              std::ostream& diag) {
    Unit unit;
    try {
        if (!parse(unit, source, inputFile, s, diag)) return false;
        o45 = object(*unit.parser, inputFile, diag);
        if (o45.empty()) return false;
        for (const auto& w : unit.parser->getWarnings()) diag << w << std::endl;
        return true;
    } catch (const std::exception& e) {
        reportException(e, inputFile, diag);
        return false;
    }
}

}  // namespace ca45obj
