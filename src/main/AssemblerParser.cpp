#include "AssemblerLexer.hpp"
#include "AssemblerParser.hpp"
#include "AssemblerExpression.hpp"
#include "AssemblerOptimizer.hpp"
#include "AssemblerSimulatedOps.hpp"
#include "AssemblerGenerator.hpp"
#include "AssemblerOpcodeDatabase.hpp"
#include "M65Emitter.hpp"
#include "O45Types.hpp"
#include "StringUtil.hpp"
#include "Diagnostic.hpp"
#include <stdexcept>
#include <functional>
#include <iostream>
#include <iomanip>
#include <fstream>
#include <cstdio>
#include <algorithm>
#include <set>
#include <memory>
#include <cmath>

// --- AssemblerParser Implementation ---

AssemblerParser::AssemblerParser(const std::vector<AssemblerToken>& tokens) : tokens(tokens), pos(0), pc(0) {
    switchSegment("default");
}

AssemblerParser::AssemblerParser(const std::vector<AssemblerToken>& tokens, const std::map<std::string, uint32_t>& predefinedSymbols) : tokens(tokens), pos(0), pc(0), nextScopeId(0) {
    for (const auto& [name, val] : predefinedSymbols) symbolTable[name] = {val, false, 2, false, false, val, false, 0, false, 0, ""};
    switchSegment("default");
}

// the file a message about a statement names: its #include's, else its source's
static const std::string& stmtFile(const AssemblerParser::Statement& s) {
    return !s.asmFile.empty() ? s.asmFile : s.sourceFile;
}

std::string AssemblerParser::fileForLine(int line) const {
    if (!tokens.empty()) {
        size_t at = std::min(pos, tokens.size() - 1);
        for (size_t k = at + 1; k-- > 0 && at - k < 64;)
            if (tokens[k].line == line) {
                std::string f = includeFileOf(tokens[k]);
                return f.empty() ? currentSourceFile_ : f;
            }
        std::string f = includeFileOf(tokens[at]);
        if (!f.empty()) return f;
    }
    return currentSourceFile_;
}

// Error reporting helpers — ensure all errors have file:line:col format
void AssemblerParser::errorAt(int line, int col, const std::string& msg) {
    addError(formatDiagnostic(fileForLine(line), line, col, Severity::Error, msg));
}

[[noreturn]] void AssemblerParser::throwAt(int line, int col, const std::string& msg) {
    throw std::runtime_error(formatDiagnostic(fileForLine(line), line, col, Severity::Error, msg));
}

void AssemblerParser::errorAtStmt(const Statement* stmt, const std::string& msg) {
    if (stmt) {
        addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error, msg));
    } else {
        addError(formatDiagnostic(currentSourceFile_, 0, 1, Severity::Error, msg));
    }
}

void AssemblerParser::updateSymbolSuggestions() {
    // Populate suggester with all known symbols from the symbol table
    symbolSuggester_.clear();
    std::vector<std::string> knownSymbols;
    for (const auto& [name, symbol] : symbolTable) {
        // Add the fully scoped name
        knownSymbols.push_back(name);

        // Extract and add the unscoped part (last component after ':')
        // This helps with suggestions like '@_p_myvar' even when stored as '_myproc:@_p_myvar'
        size_t colonPos = name.find_last_of(':');
        if (colonPos != std::string::npos && colonPos + 1 < name.length()) {
            std::string unscoped = name.substr(colonPos + 1);
            // Only add if not already present
            if (std::find(knownSymbols.begin(), knownSymbols.end(), unscoped) == knownSymbols.end()) {
                knownSymbols.push_back(unscoped);
            }
        }
    }
    symbolSuggester_.addSymbols(knownSymbols);
}

std::string AssemblerParser::getSuggestionForSymbol(const std::string& undefined) const {
    // Build suggestions on-demand from current symbol table
    const_cast<AssemblerParser*>(this)->updateSymbolSuggestions();
    // Get a suggestion (fuzzy match) for undefined symbol, or empty string if none found
    // Require at least 50% similarity (lowered to catch more typos)
    return symbolSuggester_.suggestBest(undefined, 50);
}

// Overflow checking helpers (Phase 1.3)
void AssemblerParser::checkImmediateOverflow(uint32_t value, int line, int col) {
    if (!warnOverflow) return;  // Only warn if enabled

    // Check if value exceeds 8-bit unsigned (for immediate mode)
    if (value > 0xFF) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "Immediate value $%X exceeds 8-bit limit (truncated to $%X)",
                     value, value & 0xFF);
        addWarning(formatDiagnostic(fileForLine(line), line, col, Severity::Warning, buf));
    }
}

void AssemblerParser::checkAddressOverflow(uint32_t address, AddressingMode mode, int line, int col) {
    if (!warnOverflow) return;  // Only warn if enabled

    std::string msg;
    bool isOverflow = false;

    switch (mode) {
        case AddressingMode::BASE_PAGE:
        case AddressingMode::BASE_PAGE_X:
        case AddressingMode::BASE_PAGE_Y:
        case AddressingMode::INDIRECT:
        case AddressingMode::BASE_PAGE_X_INDIRECT:
        case AddressingMode::BASE_PAGE_INDIRECT_Y:
        case AddressingMode::BASE_PAGE_INDIRECT_Z:
        case AddressingMode::BASE_PAGE_INDIRECT_SP_Y:
        case AddressingMode::STACK_RELATIVE:
            if (address > 0xFF) {
                char buf[128];
                std::snprintf(buf, sizeof(buf), "Zero page address $%X exceeds 8-bit limit (truncated to $%X)",
                             address, address & 0xFF);
                msg = buf;
                isOverflow = true;
            }
            break;

        case AddressingMode::ABSOLUTE:
        case AddressingMode::ABSOLUTE_X:
        case AddressingMode::ABSOLUTE_Y:
        case AddressingMode::ABSOLUTE_INDIRECT:
        case AddressingMode::ABSOLUTE_X_INDIRECT:
        case AddressingMode::IMMEDIATE16:
            if (address > 0xFFFF) {
                char buf[128];
                std::snprintf(buf, sizeof(buf), "%s $%X exceeds 16-bit limit (truncated to $%X)",
                             mode == AddressingMode::IMMEDIATE16 ? "Immediate value" : "Absolute address",
                             address, address & 0xFFFF);
                msg = buf;
                isOverflow = true;
            }
            break;

        default:
            // Other modes (implied, accumulator, etc.) don't have address operands
            break;
    }

    if (isOverflow) {
        addWarning(formatDiagnostic(fileForLine(line), line, col, Severity::Warning, msg));
    }
}

void AssemblerParser::checkImmediateUnderflow(int32_t value, int line, int col) {
    if (!warnUnderflow) return;  // Only warn if enabled

    // Check if value is negative (underflow for unsigned immediate mode)
    if (value < 0) {
        char buf[128];
        uint8_t truncated = static_cast<uint8_t>(value);
        std::snprintf(buf, sizeof(buf), "Immediate value %d is negative (interpreted as $%02X when used as unsigned)",
                     value, truncated);
        addWarning(formatDiagnostic(fileForLine(line), line, col, Severity::Warning, buf));
    }
}

void AssemblerParser::checkAddressUnderflow(int32_t address, int line, int col) {
    if (!warnUnderflow) return;  // Only warn if enabled

    // Check if address is negative (underflow for unsigned address)
    if (address < 0) {
        char buf[128];
        uint16_t truncated16 = static_cast<uint16_t>(address);
        uint32_t truncated32 = static_cast<uint32_t>(address);
        std::snprintf(buf, sizeof(buf), "Address %d is negative (interpreted as $%04X or $%08X when used as unsigned)",
                     address, truncated16, truncated32);
        addWarning(formatDiagnostic(fileForLine(line), line, col, Severity::Warning, buf));
    }
}

void AssemblerParser::switchSegment(const std::string& name) {
    if (currentSegment) {
        currentSegment->pc = pc;
    }
    if (segments.find(name) == segments.end()) {
        auto seg = std::make_shared<Segment>();
        seg->name = name;
        seg->pc = 0;
        seg->hasOrg = false;
        segments[name] = seg;
        segmentOrder.push_back(seg);
    }
    currentSegment = segments[name];
    pc = currentSegment->pc;
}

const AssemblerToken& AssemblerParser::peek() const {
    if (pos >= tokens.size()) return tokens.back();
    return tokens[pos];
}

const AssemblerToken& AssemblerParser::advance() {
    if (pos < tokens.size()) pos++;
    return tokens[pos - 1];
}

bool AssemblerParser::match(AssemblerTokenType type) {
    if (peek().type == type) {
        advance();
        return true;
    }
    return false;
}


// True when every identifier in the expression at `index` (to the end of the
// line or a comma) is already defined
bool AssemblerParser::exprSymbolsDefined(int index, const std::string& scopePrefix) const {
    for (size_t k = (size_t)index; k < tokens.size() && tokens[k].type != AssemblerTokenType::NEWLINE &&
                                   tokens[k].type != AssemblerTokenType::END_OF_FILE &&
                                   tokens[k].type != AssemblerTokenType::COMMA; k++) {
        if (tokens[k].type == AssemblerTokenType::IDENTIFIER &&
            !symbolTable.count(scopePrefix + tokens[k].value) && !symbolTable.count(tokens[k].value))
            return false;
    }
    return true;
}

// A simulated op's memory operand given as an expression ($3000, base+2):
// its current value, as a literal the emitters resolve
void AssemblerParser::resolveExprOperand(Statement* s) {
    if (!s->operandIsExpr || s->instr.operandTokenIndex < 0) return;
    uint32_t v = 0;
    try { v = evaluateExpressionAt(s->instr.operandTokenIndex, s->scopePrefix); } catch (...) {}
    char b[16]; snprintf(b, sizeof b, "$%04X", (unsigned)(v & 0xFFFF));
    s->instr.operand = b;
}

// The address of `* = expr` / `.org expr`: any constant expression of symbols
// defined before it
uint32_t AssemblerParser::orgAddress(Statement* s) {
    if (s->dir.arguments.size() == 1) {
        try { return parseNumericLiteral(s->dir.arguments[0]); } catch (...) {}
    }
    if (!exprSymbolsDefined(s->dir.tokenIndex, s->scopePrefix))
        throw std::runtime_error("origin address uses a symbol that is not defined yet");
    return evaluateExpressionAt(s->dir.tokenIndex, s->scopePrefix);
}

uint32_t AssemblerParser::evaluateExpressionAt(int index, const std::string& scopePrefix) {
    if (index < 0) {
        throwAt(0, 1, "evaluateExpressionAt: invalid token index " + std::to_string(index) +
            " (negative index)");
    }
    if (index >= (int)tokens.size()) {
        throwAt(0, 1, "evaluateExpressionAt: token index " + std::to_string(index) +
            " out of bounds (only " + std::to_string(tokens.size()) + " tokens available)");
    }
    int idx = index;
    auto ast = parseExprAST(tokens, idx, symbolTable, scopePrefix);
    if (!ast) throwAt(tokens[index].line, tokens[index].column, "Expected expression");
    return ast->getValue(this);
}

int AssemblerParser::linkTimeUse(int tokenIndex, const std::string& scopePrefix, std::string& name,
                                 std::set<std::string>* weakUsed) {
    if (tokenIndex < 0 || tokenIndex >= (int)tokens.size()) return 0;
    std::unique_ptr<ExprAST> ast;
    try {
        int idx = tokenIndex;
        ast = parseExprAST(tokens, idx, symbolTable, scopePrefix);
    } catch (...) { return 0; }
    if (!ast) return 0;
    std::function<int(const ExprAST*)> walk = [&](const ExprAST* e) -> int {
        if (auto v = dynamic_cast<const VariableNode*>(e)) {
            Symbol* s = resolveSymbol(v->name, v->scopePrefix);
            if (externIndex.count(v->name) || (s && s->segment == "__extern__")) {
                if (name.empty()) name = v->name;
                return 1;
            }
            if (weakUsed && s && s->segment.empty() && weakSymbols.count(v->name)) weakUsed->insert(v->name);
            return 0;
        }
        if (auto u = dynamic_cast<const UnaryExpr*>(e)) {
            int k = walk(u->operand.get());
            if (!k) return 0;
            bool loHi = u->op == "<" || u->op == ">" || u->op == "lo" || u->op == "hi";
            return loHi && k == 1 ? 1 : 2;
        }
        if (auto b = dynamic_cast<const BinaryExpr*>(e)) {
            int l = walk(b->left.get()), r = walk(b->right.get());
            if (!l && !r) return 0;
            if (b->op == "+" && ((l == 1 && !r) || (!l && r == 1))) return 1;
            if (b->op == "-" && l == 1 && !r) return 1;
            return 2;
        }
        if (auto d = dynamic_cast<const DereferenceNode*>(e)) return walk(d->address.get()) ? 2 : 0;
        if (auto a = dynamic_cast<const ArrayIndexNode*>(e)) {
            int k = 0;
            for (const auto& i : a->indices) k |= walk(i.get());
            return k ? 2 : 0;
        }
        return 0;
    };
    return walk(ast.get());
}

Symbol* AssemblerParser::resolveFrameVar(const std::string& scopePrefix) {
    if (Symbol* s = resolveSymbol("cc45.fp", scopePrefix)) return s;
    return resolveSymbol("_fp", scopePrefix);
}

bool AssemblerParser::bitBranchTargetValue(const std::string& target, const std::string& scopePrefix, uint32_t& value, int tokenIndex) {
    if (Symbol* sym = resolveSymbol(target, scopePrefix)) { value = sym->value; return true; }
    // an expression (label+3, *+5): its symbols defined
    if (tokenIndex >= 0 && tokenIndex < (int)tokens.size() && target.find_first_of("+-*/<>()&|^~") != std::string::npos) {
        try {
            if (!exprSymbolsDefined(tokenIndex, scopePrefix)) return false;
            value = evaluateExpressionAt(tokenIndex, scopePrefix);
            return true;
        } catch (...) { return false; }
    }
    // a number: it was taken for an undefined symbol, so the branch went to $0000
    try {
        size_t used = 0;
        if (target.size() > 1 && target[0] == '$') value = std::stoul(target.substr(1), &used, 16), used++;
        else if (target.size() > 1 && target[0] == '%') value = std::stoul(target.substr(1), &used, 2), used++;
        else if (!target.empty() && std::isdigit((unsigned char)target[0])) value = std::stoul(target, &used, 10);
        return used != 0 && used == target.size();
    } catch (...) {
        return false;
    }
}

Symbol* AssemblerParser::resolveSymbol(const std::string& name, const std::string& scopePrefix) {
    // For @ local labels outside proc scope, try auto-scope under last global label
    if (!name.empty() && name[0] == '@' && !currentLocalScope_.empty() && scopePrefix.empty()) {
        std::string scopedName = currentLocalScope_ + ":" + name;
        if (symbolTable.count(scopedName)) return &symbolTable.at(scopedName);
    }
    std::string current = scopePrefix;
    while (true) {
        std::string fullName = current + name;
        if (symbolTable.count(fullName)) return &symbolTable.at(fullName);
        if (current.empty()) break;
        if (current.size() < 2) { current = ""; continue; }
        size_t p = current.find_last_of(':', current.size() - 2);
        if (p == std::string::npos) current = "";
        else current = current.substr(0, p + 1);
    }

    // For global symbols not found with the given scope prefix, search all scopes
    // This handles the case where .global is declared at top level but the label
    // is defined inside a procedure (e.g., .global _foo__ar followed by proc _foo ... _foo__ar: ...)
    if (globalSymbols.count(name)) {
        // Try to find the symbol in any scope by searching the symbol table
        for (const auto& [symName, sym] : symbolTable) {
            // Check if the symbol name ends with our target name (after the scope prefix)
            if (symName.length() > name.length()) {
                size_t namePos = symName.length() - name.length();
                if (symName.substr(namePos) == name &&
                    (namePos == 0 || symName[namePos - 1] == ':')) {
                    // Found a scoped version of this global symbol
                    return &symbolTable.at(symName);
                }
            }
        }
    }

    return nullptr;
}

// isRelocatableSymbol for a name as written in a scope (e.g. an @local label
// inside a proc), resolved the way an operand is
bool AssemblerParser::isRelocatableSymbolIn(const std::string& name, const std::string& scopePrefix) {
    if (externIndex.count(name)) return true;
    Symbol* sym = resolveSymbol(name, scopePrefix);
    if (!sym) return false;
    const auto& seg = sym->segment;
    if (seg.empty() || seg == "__extern__") return seg == "__extern__";
    auto sit = segments.find(seg);
    return sit != segments.end() && !sit->second->hasOrg;
}

// An operand that names a label of a relocatable segment (not a "zp" one)
// or an import anywhere in it (3+lbl: its first token a number, #635)
bool AssemblerParser::operandNamesRelocatable(int index, const std::string& scopePrefix) {
    int depth = 0;
    for (int t = index; t >= 0 && t < (int)tokens.size(); ++t) {
        const auto& tok = tokens[t];
        if (tok.type == AssemblerTokenType::NEWLINE || tok.type == AssemblerTokenType::END_OF_FILE) break;
        if (tok.type == AssemblerTokenType::OPEN_PAREN || tok.type == AssemblerTokenType::OPEN_BRACKET) depth++;
        else if (tok.type == AssemblerTokenType::CLOSE_PAREN || tok.type == AssemblerTokenType::CLOSE_BRACKET) {
            if (depth == 0) break;
            depth--;
        } else if (tok.type == AssemblerTokenType::COMMA && depth == 0) break;
        else if (tok.type == AssemblerTokenType::IDENTIFIER && isRelocatableSymbolIn(tok.value, scopePrefix) &&
                 !isZpSegmentSymbolIn(tok.value, scopePrefix))
            return true;
    }
    return false;
}

bool AssemblerParser::isZpSegmentSymbolIn(const std::string& name, const std::string& scopePrefix) {
    if (externIndex.count(name)) return false;
    Symbol* sym = resolveSymbol(name, scopePrefix);
    if (!sym || sym->segment != "zp") return false;
    auto sit = segments.find(sym->segment);
    return sit != segments.end() && !sit->second->hasOrg;
}

// Each segment's labels are moved by a step and the expression evaluated
// again: the change, in steps, is how many times the value holds the
// segment's base (blk_end-blk: 0, buf+2: 1, 2*buf: 2)
std::map<std::string, int> AssemblerParser::segmentMultiples(int index, const std::string& scopePrefix) {
    std::map<std::string, int> out;
    if (index < 0) return out;
    std::map<std::string, std::vector<Symbol*>> bySeg;
    int names = 0, depth = 0;
    bool arith = false;   // an operator besides + and - (2*buf, buf>>1)
    for (int t = index; t < (int)tokens.size(); ++t) {
        const auto& tok = tokens[t];
        if (tok.type == AssemblerTokenType::NEWLINE || tok.type == AssemblerTokenType::END_OF_FILE) break;
        if (tok.type == AssemblerTokenType::OPEN_PAREN || tok.type == AssemblerTokenType::OPEN_BRACKET) depth++;
        else if (tok.type == AssemblerTokenType::CLOSE_PAREN || tok.type == AssemblerTokenType::CLOSE_BRACKET) {
            if (depth == 0) break;   // (the operand's own bracket: (ptr),y)
            depth--;
        } else if (tok.type == AssemblerTokenType::COMMA && depth == 0) break;
        else if (tok.type == AssemblerTokenType::STAR || tok.type == AssemblerTokenType::SLASH ||
                 tok.type == AssemblerTokenType::LSHIFT || tok.type == AssemblerTokenType::RSHIFT ||
                 tok.type == AssemblerTokenType::AMPERSAND || tok.type == AssemblerTokenType::PIPE ||
                 tok.type == AssemblerTokenType::CARET || tok.type == AssemblerTokenType::TILDE ||
                 tok.type == AssemblerTokenType::BANG) arith = true;
        // (a unary minus: -lbl holds the label -1 times, #635)
        else if (tok.type == AssemblerTokenType::MINUS &&
                 (t == index || !(tokens[t - 1].type == AssemblerTokenType::IDENTIFIER ||
                                  tokens[t - 1].type == AssemblerTokenType::DECIMAL_LITERAL ||
                                  tokens[t - 1].type == AssemblerTokenType::HEX_LITERAL ||
                                  tokens[t - 1].type == AssemblerTokenType::BINARY_LITERAL ||
                                  tokens[t - 1].type == AssemblerTokenType::CHAR_LITERAL ||
                                  tokens[t - 1].type == AssemblerTokenType::CLOSE_PAREN ||
                                  tokens[t - 1].type == AssemblerTokenType::CLOSE_BRACKET))) arith = true;
        else if (tok.type == AssemblerTokenType::IDENTIFIER) {
            names++;
            if (externIndex.count(tok.value)) continue;
            Symbol* sym = resolveSymbol(tok.value, scopePrefix);
            if (!sym || !sym->isAddress || !isRelocatableSymbolIn(tok.value, scopePrefix)) continue;
            auto& v = bySeg[sym->segment];
            if (std::find(v.begin(), v.end(), sym) == v.end()) v.push_back(sym);
        }
    }
    if (names == 0 || (names == 1 && !arith)) return out;
    const uint32_t step = 0x1000;
    uint32_t base = evaluateExpressionAt(index, scopePrefix);
    for (auto& [seg, syms] : bySeg) {
        for (Symbol* s : syms) s->value += step;
        uint32_t moved = 0;
        try { moved = evaluateExpressionAt(index, scopePrefix); }
        catch (...) { for (Symbol* s : syms) s->value -= step; throw; }
        for (Symbol* s : syms) s->value -= step;
        int32_t d = (int32_t)(moved - base);
        // (not a whole number of steps, buf>>1: no relocation can hold it)
        int k = d % (int32_t)step == 0 ? d / (int32_t)step : 0x7FFF;
        // an operator besides + and -: moved by one byte too, the value must
        // move k bytes (<(2*buf) keeps its low byte over a step of $1000 but
        // not over 1; buf & $FF00 the other way round, #635)
        if (arith && k != 0x7FFF) {
            for (Symbol* s : syms) s->value += 1;
            uint32_t moved1 = 0;
            try { moved1 = evaluateExpressionAt(index, scopePrefix); }
            catch (...) { for (Symbol* s : syms) s->value -= 1; throw; }
            for (Symbol* s : syms) s->value -= 1;
            if ((int32_t)(moved1 - base) != k) k = 0x7FFF;
        }
        out[seg] = k;
    }
    return out;
}

bool AssemblerParser::setEquateSegment(const std::string& name, int index, const std::string& scopePrefix, bool report) {
    std::string seg, first;
    int depth = 0;
    for (int t = index; t >= 0 && t < (int)tokens.size(); ++t) {
        const auto& tok = tokens[t];
        if (tok.type == AssemblerTokenType::NEWLINE || tok.type == AssemblerTokenType::END_OF_FILE) break;
        if (tok.type == AssemblerTokenType::OPEN_PAREN || tok.type == AssemblerTokenType::OPEN_BRACKET) depth++;
        else if (tok.type == AssemblerTokenType::CLOSE_PAREN || tok.type == AssemblerTokenType::CLOSE_BRACKET) {
            if (depth == 0) break;
            depth--;
        } else if (tok.type == AssemblerTokenType::IDENTIFIER && first.empty() && !externIndex.count(tok.value) &&
                   isRelocatableSymbolIn(tok.value, scopePrefix)) {
            Symbol* sym = resolveSymbol(tok.value, scopePrefix);
            if (sym && sym->isAddress) { first = tok.value; seg = sym->segment; }
        }
    }
    if (!first.empty()) {
        auto m = segmentMultiples(index, scopePrefix);
        if (!m.empty()) {   // (empty: the label alone)
            seg.clear();
            for (const auto& [sg, k] : m) {
                if (k == 0) continue;   // (end - buf: a constant)
                if (k == 1 && seg.empty()) { seg = sg; continue; }
                if (!report) return false;
                throw std::runtime_error("'" + name + " = ...' can't be relocated: it holds the address of a label of "
                    "segment '" + sg + "' " + (k == 0x7FFF ? std::string("in part") : std::to_string(k) + " times") +
                    "; an equate of a relocatable label is the label plus or minus constants");
            }
        }
    }
    auto& sym = symbolTable[name];
    bool addr = !seg.empty();
    if (sym.segment == seg && sym.isAddress == addr) return false;
    sym.segment = seg;
    sym.isAddress = addr;
    return true;
}

// The "zp" segment label a base-page operand names (its byte is relocated in
// the program's base page), or "": the first such label from index to the
// operand's end. One that the value does not hold once (zp_end-ptr: a
// constant) is "", one it holds more often an error.
std::string AssemblerParser::zpSegmentOperand(int index, const std::string& scope) {
    if (index < 0) return "";
    std::string found;
    int depth = 0;
    for (int t = index; t < (int)tokens.size() && found.empty(); ++t) {
        const auto& tok = tokens[t];
        if (tok.type == AssemblerTokenType::NEWLINE || tok.type == AssemblerTokenType::END_OF_FILE) break;
        if (tok.type == AssemblerTokenType::OPEN_PAREN || tok.type == AssemblerTokenType::OPEN_BRACKET) depth++;
        else if (tok.type == AssemblerTokenType::CLOSE_PAREN || tok.type == AssemblerTokenType::CLOSE_BRACKET) {
            if (depth == 0) break;
            depth--;
        } else if (tok.type == AssemblerTokenType::COMMA && depth == 0) break;
        else if (tok.type == AssemblerTokenType::IDENTIFIER && isZpSegmentSymbolIn(tok.value, scope))
            found = tok.value;
    }
    if (found.empty()) return "";
    auto m = segmentMultiples(index, scope);
    if (m.empty()) return found;
    for (const auto& [seg, k] : m)
        if (k != 0 && !(seg == "zp" && k == 1))
            throw std::runtime_error("the operand's value can't be relocated: it holds the address of a label "
                                     "of segment '" + seg + "' " + (k == 0x7FFF ? std::string("in part") : std::to_string(k) + " times") + "");
    return m.count("zp") && m["zp"] == 1 ? found : "";
}

bool AssemblerParser::isRelocatableSymbol(const std::string& name) const {
    if (externIndex.count(name)) return true;
    auto it = symbolTable.find(name);
    if (it == symbolTable.end()) return false;
    const auto& seg = it->second.segment;
    if (seg.empty() || seg == "__extern__") return seg == "__extern__";
    auto sit = segments.find(seg);
    return sit != segments.end() && !sit->second->hasOrg;
}

uint32_t AssemblerParser::getZPStart() const {
    if (symbolTable.count("cc45.zeroPageStart")) {
        return symbolTable.at("cc45.zeroPageStart").value;
    }
    return 0x02;
}

uint16_t AssemblerParser::getSpBase() const {
    if (symbolTable.count("__sp_base")) {
        return (uint16_t)symbolTable.at("__sp_base").value;
    }
    return 0x0101;
}

uint8_t AssemblerParser::getScratchZP() const {
    if (symbolTable.count("__zp_scratch")) {
        return (uint8_t)symbolTable.at("__zp_scratch").value;
    }
    return 0x02;
}

const AssemblerToken& AssemblerParser::expect(AssemblerTokenType type, const std::string& message) {
    if (peek().type == type) return advance();
    throwAt(peek().line, peek().column, message);
}

bool AssemblerParser::isStackRelativeOperand(int tokenIndex, uint32_t& offset, const std::string& scopePrefix, const Statement* stmt) {
    if (tokenIndex < 0 || tokenIndex >= (int)tokens.size()) return false;
    int idx = tokenIndex;
    try {
        auto ast = parseExprAST(tokens, idx, symbolTable, scopePrefix);
        // a literal "n,sp" is parsed into a stack-relative __stack_n symbol
        if (auto* v = dynamic_cast<VariableNode*>(ast.get())) {
            auto it = symbolTable.find(v->name);
            if (v->name.rfind("__stack_", 0) == 0 && it != symbolTable.end() && it->second.isStackRelative) {
                offset = (uint32_t)it->second.stackOffset;
                return true;
            }
        }
        if (ast && idx + 1 < (int)tokens.size() &&
            tokens[idx].type == AssemblerTokenType::COMMA &&
            (tokens[idx+1].value == "sp" || tokens[idx+1].value == "SP")) {
            try {
                offset = ast->getValue(this);
            } catch (const std::exception& e) {
                errorAtStmt(stmt, "failed to evaluate offset expression: " + std::string(e.what()));
                offset = 0;
            }
            return true;
        }
    } catch (const std::exception& e) {
        errorAtStmt(stmt, "expression parsing failed: " + std::string(e.what()));
    }
    return false;
}

AssemblerParser::FrameAccessInfo AssemblerParser::resolveFrameAccess(int tokenIndex, const std::string& scopePrefix) {
    FrameAccessInfo info;
    if (tokenIndex < 0 || tokenIndex >= (int)tokens.size()) return info;
    std::string baseName = tokens[tokenIndex].value;
    Symbol* sym = resolveSymbol(baseName, scopePrefix);
    if (sym && sym->isFrameRelative) {
        info.isFrame = true;
        uint32_t exprVal = evaluateExpressionAt(tokenIndex, scopePrefix);
        info.yOff = (uint16_t)exprVal;
        Symbol* fpSym = resolveFrameVar(scopePrefix);
        info.fpOff = fpSym ? (uint16_t)fpSym->value : 1;
    }
    return info;
}

int AssemblerParser::addNameToken(const std::string& name) {
    AssemblerToken tk;
    tk.type = AssemblerTokenType::IDENTIFIER;
    tk.value = name;
    tk.line = 0;
    AssemblerToken nl;
    nl.type = AssemblerTokenType::NEWLINE;
    nl.value = "\n";
    nl.line = 0;
    int at = (int)tokens.size();
    tokens.push_back(tk);
    tokens.push_back(nl);
    return at;
}

bool AssemblerParser::optimize() {
    // (a file with undocumented instructions, #1241: its rewrites are not
    // checked against what those read and write; left as written)
    if (AssemblerOpcodeDatabase::undocumented()) {
        for (const auto& s : statements)
            if (!s->deleted && s->type == Statement::INSTRUCTION &&
                (AssemblerOpcodeDatabase::isUndocumentedMnemonic(s->instr.mnemonic) ||
                 (s->instr.mnemonic == "nop" && s->instr.mode != AddressingMode::IMPLIED))) {
                if (!undocNoted_ && verboseOptimizer) std::cerr << currentSourceFile_ << ": undocumented instructions: the optimizer leaves the file as written" << std::endl;
                undocNoted_ = true;
                return false;
            }
    }
    return AssemblerOptimizer::optimize(this, verboseOptimizer, traceMachState);
}

void AssemblerParser::emitExpressionCode(std::vector<uint8_t>& binary, const std::string& target, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitExpressionCode(this, e, target, tokenIndex, scopePrefix);
}

void AssemblerParser::emitMulCode(std::vector<uint8_t>& binary, int width, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitMulCode(this, e, width, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitDivCode(std::vector<uint8_t>& binary, int width, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitDivCode(this, e, width, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitStackIncDecCode(std::vector<uint8_t>& binary, bool isInc, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitStackIncDecCode(this, e, isInc, tokenIndex, scopePrefix);
}

void AssemblerParser::emitStackIncDec8Code(std::vector<uint8_t>& binary, bool isInc, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitStackIncDec8Code(this, e, isInc, tokenIndex, scopePrefix);
}

void AssemblerParser::emitAddSub16Code(std::vector<uint8_t>& binary, bool isAdd, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitAddSub16Code(this, e, isAdd, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitBitwise16Code(std::vector<uint8_t>& binary, const std::string& mnemonic, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitBitwise16Code(this, e, mnemonic, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitCMP16Code(std::vector<uint8_t>& binary, const std::string& src1, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitCMP16Code(this, e, src1, tokenIndex, scopePrefix);
}

void AssemblerParser::emitCMP_S16Code(std::vector<uint8_t>& binary, const std::string& src1, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitCMP_S16Code(this, e, src1, tokenIndex, scopePrefix);
}

void AssemblerParser::emitLDWCode(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix, bool forceStack) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitLDWCode(this, e, dest, tokenIndex, scopePrefix, forceStack);
}

void AssemblerParser::emitSTWCode(std::vector<uint8_t>& binary, const std::string& src, int tokenIndex, const std::string& scopePrefix, bool forceStack) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitSTWCode(this, e, src, tokenIndex, scopePrefix, forceStack);
}

void AssemblerParser::emitLDA_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitLDA_StackCode(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitSTA_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitSTA_StackCode(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitLDX_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitLDX_StackCode(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitLDY_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitLDY_StackCode(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitLDZ_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitLDZ_StackCode(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitSTX_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitSTX_StackCode(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitSTY_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitSTY_StackCode(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitSTZ_StackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitSTZ_StackCode(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitSwapCode(std::vector<uint8_t>& binary, const std::string& r1, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitSwapCode(this, e, r1, tokenIndex, scopePrefix);
}

void AssemblerParser::emitZeroCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitZeroCode(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitNegNot16Code(std::vector<uint8_t>& binary, bool isNeg, const std::string& operand, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitNegNot16Code(this, e, isNeg, operand, tokenIndex, scopePrefix);
}

void AssemblerParser::emitABS16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitABS16Code(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitChkZeroCode(std::vector<uint8_t>& binary, bool is16, bool isInverse, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitChkZeroCode(this, e, is16, isInverse, tokenIndex, scopePrefix);
}

void AssemblerParser::emitBranch16Code(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitBranch16Code(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitSelectCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitSelectCode(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitPtrStackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitPtrStackCode(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitPtrDerefCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitPtrDerefCode(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitFillCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix, bool forceStack) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitFillCode(this, e, tokenIndex, scopePrefix, forceStack);
}

void AssemblerParser::emitMoveCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix, bool forceStack) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitMoveCode(this, e, tokenIndex, scopePrefix, forceStack);
}

void AssemblerParser::emitFlatMemoryCode(std::vector<uint8_t>& binary, const std::string& mnemonic, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitFlatMemoryCode(this, e, mnemonic, tokenIndex, scopePrefix);
}

void AssemblerParser::emitPHWStackCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitPHWStackCode(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::pass1() {
    for (const auto& [t, rest] : badNumbers_) {
        std::string f = includeFileOf(t);
        addError(formatDiagnostic(f.empty() ? currentSourceFile_ : f, t.line, t.column, Severity::Error,
                                  "unexpected '" + rest + "' after the number '" + t.value.substr(0, t.value.size() - rest.size()) + "'"));
    }
    badNumbers_.clear();
    // Operators ca45 does not have: %, ** and ?: were read as something else
    // or cut the expression short, so 5 % 3 was 5 and 2 ** 3 was 0 (#635)
    {
        auto valueEnd = [](AssemblerTokenType ty) {
            return ty == AssemblerTokenType::DECIMAL_LITERAL || ty == AssemblerTokenType::HEX_LITERAL ||
                   ty == AssemblerTokenType::BINARY_LITERAL || ty == AssemblerTokenType::CHAR_LITERAL ||
                   ty == AssemblerTokenType::IDENTIFIER || ty == AssemblerTokenType::CLOSE_PAREN ||
                   ty == AssemblerTokenType::CLOSE_BRACKET;
        };
        auto report = [&](const AssemblerToken& t, const std::string& msg) {
            std::string f = includeFileOf(t);
            addError(formatDiagnostic(f.empty() ? currentSourceFile_ : f, t.line, t.column, Severity::Error, msg));
        };
        for (size_t k = 0; k < tokens.size(); ++k) {
            const auto& t = tokens[k];
            bool afterValue = k > 0 && tokens[k - 1].line == t.line && valueEnd(tokens[k - 1].type) &&
                              // (a macro's name and its first argument: store %0101, $d020)
                              !(tokens[k - 1].type == AssemblerTokenType::IDENTIFIER &&
                                (k < 2 || tokens[k - 2].line != t.line || tokens[k - 2].type == AssemblerTokenType::COLON));
            if (t.type == AssemblerTokenType::UNKNOWN && t.value == "%")
                report(t, "ca45 has no '%' operator (modulo); a binary literal is %0101");
            else if (t.type == AssemblerTokenType::UNKNOWN && t.value == "?")
                report(t, "ca45 has no '?:' operator");
            else if (t.type == AssemblerTokenType::UNKNOWN && t.value == "$")
                report(t, "hex digits expected after '$' ('$' is not the program counter: that is '*')");
            else if (t.type == AssemblerTokenType::BINARY_LITERAL && afterValue && !t.value.empty() && t.value[0] == '%')
                report(t, "ca45 has no '%' operator (modulo): '" + t.value + "' after a value is a binary literal");
            else if (t.type == AssemblerTokenType::STAR && afterValue && k + 1 < tokens.size() &&
                     tokens[k + 1].type == AssemblerTokenType::STAR && tokens[k + 1].line == t.line &&
                     tokens[k + 1].column == t.column + 1)
                report(t, "ca45 has no '**' operator");
        }
    }
    segments.clear();
    segmentOrder.clear();
    segmentStack.clear();
    switchSegment("default");
    pos = 0;
    statements.clear();
    scopeStack.clear();
    nextScopeId = 0;
    procedures.clear();
    currentProc = nullptr;
    firstOrgAddress = 0xFFFFFFFF;
    std::vector<std::shared_ptr<ProcContext>> pass1ProcStack;
    std::string autoLabelScope; // auto-scope for @ local labels outside proc
    currentLocalScope_ = ""; // reset for this pass

    auto currentScopePrefix = [&]() {
        std::string p = "";
        for (const auto& s : scopeStack) p += s + ":";
        return p;
    };

    while (pos < tokens.size()) {
        while (match(AssemblerTokenType::NEWLINE));
        if (peek().type == AssemblerTokenType::END_OF_FILE) break;

        auto stmt = std::make_unique<Statement>();
        stmt->address = pc;
        stmt->line = peek().line;
        stmt->asmFile = includeFileOf(peek());
        stmt->scopePrefix = currentScopePrefix();
        stmt->segmentName = currentSegment->name;
        stmt->sourceFile = currentSourceFile_;
        stmt->sourceLine = currentSourceLine_;

        if ((peek().type == AssemblerTokenType::IDENTIFIER || peek().type == AssemblerTokenType::INSTRUCTION) && pos + 1 < tokens.size() && tokens[pos+1].type == AssemblerTokenType::COLON) {
            std::string labelName = advance().value;
            if (!labelName.empty() && labelName[0] != '@' && scopeStack.empty()) {
                // Non-@ labels outside proc become scope anchors for @ local labels
                autoLabelScope = labelName;
                currentLocalScope_ = labelName;
            }
            // @ labels get prefixed with the auto-scope; non-@ labels use normal scope
            if (!labelName.empty() && labelName[0] == '@' && scopeStack.empty() && !autoLabelScope.empty()) {
                stmt->label = autoLabelScope + ":" + labelName;
            } else {
                stmt->label = stmt->scopePrefix + labelName;
            }
            advance();
            if (symbolTable.count(stmt->label) && symbolTable[stmt->label].isAddress) {
                // Allow label to resolve an earlier .extern declaration
                if (symbolTable[stmt->label].segment != "__extern__") {
                    errors.push_back("Error: Duplicate label '" + stmt->label + "' at line " + std::to_string(stmt->line));
                }
            }
            symbolTable[stmt->label] = {pc, true, 2, false, false, pc, false, 0, false, 0, currentSegment->name};
            if (!nameDefs_.count(stmt->label)) nameDefs_[stmt->label] = {"a label", stmt->line};
        }
        stmt->localLabelScope = autoLabelScope;

        if (peek().type == AssemblerTokenType::IDENTIFIER && pos + 1 < tokens.size() && tokens[pos+1].type == AssemblerTokenType::EQUALS) {
            std::string name = advance().value;
            advance(); // =
            {
                std::string ext;
                if (linkTimeUse((int)pos, stmt->scopePrefix, ext))
                    errors.push_back(formatDiagnostic(tokenFile(tokens[pos]), tokens[pos].line, tokens[pos].column,
                        Severity::Error, "'" + name + " = ...' uses '" + ext +
                        "', which is resolved at link time: its value is not known here"));
            }
            uint32_t val = evaluateExpressionAt((int)pos, stmt->scopePrefix);
            std::string fullSymName = stmt->scopePrefix + name;
            if (auto d = nameDefs_.find(fullSymName); d != nameDefs_.end() && d->second.kind == "a proc")
                addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                    "duplicate symbol '" + fullSymName + "': an equate of the name of a proc (line " +
                    std::to_string(d->second.line) + ")"));
            else if (!nameDefs_.count(fullSymName)) nameDefs_[fullSymName] = {"an equate", stmt->line};
            if (symbolTable.count(fullSymName) && symbolTable[fullSymName].isConstant) {
                // ('K = ...' after '.const K': the constant is assigned, #635)
                errors.push_back("Error: Cannot redefine constant '" + fullSymName + "' with '=' (it is a .const)");
            }
            symbolTable[fullSymName] = {val, false, 2, false, false, val, false, 0, false, 0, ""};
            try { setEquateSegment(fullSymName, (int)pos, stmt->scopePrefix, false); } catch (...) {}
            // kept as a statement (an internal .equ): pass 2 and the generator
            // evaluate it again where it stands, so it follows the labels it
            // names as their addresses settle (lbl - 1 kept lbl's first-pass
            // address) and a redefinition holds from its place on
            stmt->type = Statement::DIRECTIVE;
            stmt->dir.name = "equ";
            stmt->dir.varName = fullSymName;
            stmt->dir.varType = Directive::ASSIGN;
            stmt->dir.tokenIndex = (int)pos;
            stmt->size = 0;
            statements.push_back(std::move(stmt));
            while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
            continue;
        }

        if (match(AssemblerTokenType::OPEN_CURLY)) {
            scopeStack.push_back("_S" + std::to_string(nextScopeId++));
            segmentStack.push_back("");
            stmt->size = 0;
            statements.push_back(std::move(stmt));
            continue;
        }
        else if (match(AssemblerTokenType::CLOSE_CURLY)) {
            if (!scopeStack.empty()) scopeStack.pop_back();
            if (!segmentStack.empty()) {
                std::string prevSeg = segmentStack.back();
                segmentStack.pop_back();
                if (!prevSeg.empty()) switchSegment(prevSeg);
            }
            stmt->size = 0;
            statements.push_back(std::move(stmt));
            continue;
        }
        else if (match(AssemblerTokenType::DIRECTIVE)) {
            stmt->type = Statement::DIRECTIVE;
            stmt->dir.name = tokens[pos-1].value;
            warnUnknownDirective(tokens[pos-1]);

            // .repeat N / .endrepeat — compile-time loop unrolling
            if (stmt->dir.name == "repeat") {
                int repeatCount = (int)evaluateExpressionAt((int)pos, currentScopePrefix());
                while (pos < tokens.size() && tokens[pos].type != AssemblerTokenType::NEWLINE &&
                       tokens[pos].type != AssemblerTokenType::END_OF_FILE) pos++;
                if (pos < tokens.size() && tokens[pos].type == AssemblerTokenType::NEWLINE) pos++;

                // Collect tokens until .endrepeat
                size_t bodyStart = pos;
                int depth = 1;
                while (pos < tokens.size() && depth > 0) {
                    if (tokens[pos].type == AssemblerTokenType::DIRECTIVE) {
                        if (tokens[pos].value == "repeat") depth++;
                        else if (tokens[pos].value == "endrepeat") {
                            depth--;
                            if (depth == 0) break;
                        }
                    }
                    pos++;
                }
                size_t bodyEnd = pos;
                if (pos < tokens.size()) pos++; // skip .endrepeat
                // Skip trailing newline
                if (pos < tokens.size() && tokens[pos].type == AssemblerTokenType::NEWLINE) pos++;

                // Splice N copies of the body tokens into the token stream
                if (repeatCount > 0 && bodyEnd > bodyStart) {
                    std::vector<AssemblerToken> bodyTokens(tokens.begin() + bodyStart, tokens.begin() + bodyEnd);
                    std::vector<AssemblerToken> expanded;
                    for (int r = 0; r < repeatCount; r++) {
                        for (auto& t : bodyTokens) expanded.push_back(t);
                    }
                    tokens.insert(tokens.begin() + pos, expanded.begin(), expanded.end());
                }
                continue;
            }

            if (stmt->dir.name == "endrepeat") {
                // Stray .endrepeat without matching .repeat — skip
                while (pos < tokens.size() && tokens[pos].type != AssemblerTokenType::NEWLINE) pos++;
                continue;
            }

            if (stmt->dir.name == "segment" || stmt->dir.name == "code" || stmt->dir.name == "data" || stmt->dir.name == "bss") {
                    std::string newSeg;
                    if (stmt->dir.name == "segment") {
                        if (peek().type == AssemblerTokenType::STRING_LITERAL) newSeg = advance().value;
                        else newSeg = expect(AssemblerTokenType::IDENTIFIER, "Expected segment name").value;
                    } else newSeg = stmt->dir.name;
                    std::string oldSeg = currentSegment->name;
                    switchSegment(newSeg);
                    if (match(AssemblerTokenType::OPEN_CURLY)) {
                        scopeStack.push_back("_S" + std::to_string(nextScopeId++));
                        segmentStack.push_back(oldSeg);
                    }
                    stmt->size = 0;
                    stmt->address = pc;
                    stmt->segmentName = currentSegment->name;
                    statements.push_back(std::move(stmt));
                    continue;
            }

            if (stmt->dir.name == "segmentOrder") {
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                    if (peek().type == AssemblerTokenType::COMMA) { advance(); continue; }
                    requestedSegmentOrder.push_back(advance().value);
                }
                stmt->size = 0;
                statements.push_back(std::move(stmt));
                continue;
            }

            if (stmt->dir.name == "var") {
                std::string vN = expect(AssemblerTokenType::IDENTIFIER, "Expected var name").value;
                std::string scVN = stmt->scopePrefix + vN;
                stmt->dir.varName = scVN;
                if (symbolTable.count(scVN) && symbolTable[scVN].isConstant) {
                    errors.push_back("Error: Cannot redefine constant '" + scVN + "' as variable");
                }
                if (auto d = nameDefs_.find(scVN); d != nameDefs_.end() && d->second.kind == "a proc")
                    addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                        "duplicate symbol '" + scVN + "': a .var of the name of a proc (line " +
                        std::to_string(d->second.line) + ")"));
                else if (!nameDefs_.count(scVN)) nameDefs_[scVN] = {"a .var", stmt->line};
                if (match(AssemblerTokenType::EQUALS)) {
                    stmt->dir.varType = Directive::ASSIGN;
                    stmt->dir.tokenIndex = (int)pos;
                    uint32_t val = evaluateExpressionAt((int)pos, stmt->scopePrefix);
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                    symbolTable[scVN] = {val, false, 2, true, false, val, false, 0, false, 0, ""};
                }
                else if (match(AssemblerTokenType::INCREMENT)) {
                    stmt->dir.varType = Directive::INC;
                    if (symbolTable.count(scVN)) symbolTable[scVN].value++;
                }
                else if (match(AssemblerTokenType::DECREMENT)) {
                    stmt->dir.varType = Directive::DEC;
                    if (symbolTable.count(scVN)) symbolTable[scVN].value--;
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "local") {
                std::string vN = expect(AssemblerTokenType::IDENTIFIER, "Expected local name").value;
                std::string scVN = stmt->scopePrefix + vN;
                stmt->dir.varName = scVN;
                if (match(AssemblerTokenType::EQUALS)) {
                    stmt->dir.varType = Directive::ASSIGN;
                    stmt->dir.tokenIndex = (int)pos;
                    uint32_t val = evaluateExpressionAt((int)pos, stmt->scopePrefix);
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                    Symbol sym = {val, false, 2, true, false, val, false, 0, true, (int)val, ""};
                    symbolTable[scVN] = sym;
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "const") {
                std::string cN = expect(AssemblerTokenType::IDENTIFIER, "Expected constant name").value;
                std::string scCN = stmt->scopePrefix + cN;
                stmt->dir.varName = scCN;
                // (.const of a name defined before: a .const again, or a
                // label / equate; the two messages were the other way round, #635)
                if (symbolTable.count(scCN)) {
                    if (symbolTable[scCN].isConstant)
                        errors.push_back("Error: Redefinition of constant symbol '" + scCN + "' (.const defined twice)");
                    else
                        errors.push_back("Error: Redefinition of symbol '" + scCN + "' (.const of a name already defined)");
                }
                expect(AssemblerTokenType::EQUALS, "Expected '=' after constant name");
                uint32_t val = evaluateExpressionAt((int)pos, stmt->scopePrefix);
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                symbolTable[scCN] = {val, false, 2, false, true, val, false, 0, false, 0, ""};
                if (!nameDefs_.count(scCN)) nameDefs_[scCN] = {"a .const", stmt->line};
                stmt->size = 0;
            }
            else if (stmt->dir.name == "global") {
                // .global sym1, sym2, ... — mark symbols for export
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                    if (peek().type == AssemblerTokenType::COMMA) { advance(); continue; }
                    std::string sym = expect(AssemblerTokenType::IDENTIFIER, "Expected symbol name after .global").value;
                    globalSymbols.insert(sym);
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "overlay") {
                // .overlay name — the object's code is in the code overlay
                // name (ln45 loads it on demand): exports cc45.overlay.<name>
                std::string name;
                if (peek().type == AssemblerTokenType::STRING_LITERAL || peek().type == AssemblerTokenType::IDENTIFIER)
                    name = advance().value;
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                if (name.empty()) {
                    errors.push_back("Error: .overlay needs a name");
                } else {
                    std::string sym = "cc45.overlay." + name;
                    symbolTable[sym] = {1, false, 2, false, true, 1, false, 0, false, 0, ""};
                    globalSymbols.insert(sym);
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "weak") {
                // .weak sym1, sym2, ... — mark symbols as weak exports
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                    if (peek().type == AssemblerTokenType::COMMA) { advance(); continue; }
                    std::string sym = expect(AssemblerTokenType::IDENTIFIER, "Expected symbol name after .weak").value;
                    globalSymbols.insert(sym); // weak symbols are also global (exported)
                    weakSymbols.insert(sym);
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "extern") {
                // .extern sym1, sym2, ... — declare external (imported) symbols
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                    if (peek().type == AssemblerTokenType::COMMA) { advance(); continue; }
                    std::string sym = expect(AssemblerTokenType::IDENTIFIER, "Expected symbol name after .extern").value;
                    // already defined above (a label, a constant): that is the
                    // definition, as with .extern first; its entry (and its
                    // segment) is kept (#372)
                    if (symbolTable.count(sym) && symbolTable[sym].segment != "__extern__") continue;
                    if (!externIndex.count(sym)) {
                        uint32_t idx = (uint32_t)externSymbols.size();
                        externSymbols.push_back(sym);
                        externIndex[sym] = idx;
                        // Add extern as a placeholder symbol (value 0, will be resolved by linker)
                        symbolTable[sym] = {0, true, 2, false, false, 0, false, 0, false, 0, "__extern__"};
                    }
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "frameptr_zp") {
                // .frameptr_zp $FD — Set ZP location for frame pointer (for frame-relative addressing)
                AssemblerToken tok = advance(); // consume the next token
                uint8_t fp = (uint8_t)parseNumericLiteral(tok.value);
                framePointerZP = fp;
                stmt->dir.arguments.push_back(tok.value);  // Store for use in generator
                stmt->size = 0;
            }
            else if (stmt->dir.name == "sac") {
                // .sac — Enable Static Allocation Convention mode (direct AR addressing instead of indirect FP)
                sacMode = true;
                stmt->size = 0;
            }
            else if (stmt->dir.name == "div1_fix") {
                // .div1_fix — the file's 32-bit div / mod with a divisor known only at run time
                // check for 1 (the MEGA65's divider is one low then for a dividend over
                // $88000000, mega65-core #987); off by default (cc45 -fdiv1-fix)
                div1Fix = true;
                stmt->size = 0;
            }
            else if (stmt->dir.name == "function_sections") {
                // .function_sections — the object gets a section table (per-function linking)
                functionSections = true;
                stmt->size = 0;
            }
            else if (stmt->dir.name == "linkif") {
                // .linkif name — a section ln45 keeps only when another object
                // defines name (not this file's weak default); dropped, the
                // code after it moves up (#1264: crt0's calls of hooks a
                // program does not have). Ended by .endlinkif
                functionSections = true;
                if (peek().type == AssemblerTokenType::IDENTIFIER)
                    stmt->dir.arguments.push_back(advance().value);
                else
                    errors.push_back(formatDiagnostic(tokenFile(peek()), peek().line, peek().column, Severity::Error,
                                                      "Expected symbol name after .linkif"));
                stmt->size = 0;
            }
            else if (stmt->dir.name == "endlinkif") {
                functionSections = true;   // (the section table checks it ends a .linkif)
                stmt->size = 0;
            }
            else if (stmt->dir.name == "split") {
                // .split ["name"] — start a section in the current segment
                if (peek().type == AssemblerTokenType::STRING_LITERAL || peek().type == AssemblerTokenType::IDENTIFIER)
                    stmt->dir.arguments.push_back(advance().value);
                stmt->size = 0;
            }
            else if (stmt->dir.name == "ref") {
                // .ref name — this section needs name (an import, no bytes): ln45
                // links its definition when the section is kept
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                    if (peek().type == AssemblerTokenType::COMMA) { advance(); continue; }
                    std::string sym = expect(AssemblerTokenType::IDENTIFIER, "Expected symbol name after .ref").value;
                    stmt->dir.arguments.push_back(sym);
                    if (!symbolTable.count(sym) && !externIndex.count(sym)) {
                        uint32_t idx = (uint32_t)externSymbols.size();
                        externSymbols.push_back(sym);
                        externIndex[sym] = idx;
                        symbolTable[sym] = {0, true, 2, false, false, 0, false, 0, false, 0, "__extern__"};
                    }
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "nosplit" || stmt->dir.name == "keep") {
                // .nosplit — end the open section; .keep — always keep the current section
                stmt->size = 0;
            }
            else if (stmt->dir.name == "zp_uses" || stmt->dir.name == "zp_clobbers" || stmt->dir.name == "zp_release") {
                // .zp_uses $03, $04, $05   — ZP slots read as parameters
                // .zp_clobbers $03, $04    — ZP slots written by this function
                // .zp_release $07, $08     — ZP slots consumed (caller need not restore)
                if (!currentProc) {
                    errors.push_back("Error: ." + stmt->dir.name + " outside proc/endproc block");
                    // (the rest of the line skipped: its arguments became "Unknown instruction" errors, #730)
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                } else {
                    // (#360: the addresses themselves, $00-$FF: no base, the
                    // whole base page)
                    ZpMask mask;
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                        if (peek().type == AssemblerTokenType::COMMA) { advance(); continue; }
                        uint32_t addr = evaluateExpressionAt((int)pos, stmt->scopePrefix);
                        while (peek().type != AssemblerTokenType::COMMA && peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                        if (addr > 0xFF) {
                            char b[16];
                            snprintf(b, sizeof b, "$%X", (unsigned)addr);
                            errors.push_back(std::string("Error: .") + stmt->dir.name + " " + b + " is not a base-page address ($00-$FF)");
                        } else {
                            mask.set(addr);
                        }
                    }
                    if (stmt->dir.name == "zp_uses") currentProc->zpUsesMask |= mask;
                    else if (stmt->dir.name == "zp_clobbers") currentProc->zpClobbersMask |= mask;
                    else currentProc->zpReleaseMask |= mask;
                    currentProc->hasFuncAttrs = true;
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "reg_clobbers") {
                // .reg_clobbers A, X, Y, Z
                if (!currentProc) {
                    errors.push_back("Error: .reg_clobbers outside proc/endproc block");
                    // (the rest of the line skipped: its arguments became "Unknown instruction" errors, #730)
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                } else {
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                        if (peek().type == AssemblerTokenType::COMMA) { advance(); continue; }
                        std::string reg = advance().value;
                        if (reg == "A" || reg == "a") currentProc->regClobbersMask |= 0x01;
                        else if (reg == "X" || reg == "x") currentProc->regClobbersMask |= 0x02;
                        else if (reg == "Y" || reg == "y") currentProc->regClobbersMask |= 0x04;
                        else if (reg == "Z" || reg == "z") currentProc->regClobbersMask |= 0x08;
                        else errors.push_back("Error: unknown register '" + reg + "' in .reg_clobbers");
                    }
                    currentProc->hasFuncAttrs = true;
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "flag_clobbers") {
                // .flag_clobbers C, N, Z, V
                if (!currentProc) {
                    errors.push_back("Error: .flag_clobbers outside proc/endproc block");
                    // (the rest of the line skipped: its arguments became "Unknown instruction" errors, #730)
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                } else {
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                        if (peek().type == AssemblerTokenType::COMMA) { advance(); continue; }
                        std::string flag = advance().value;
                        if (flag == "C" || flag == "c") currentProc->flagClobbersMask |= 0x01;
                        else if (flag == "N" || flag == "n") currentProc->flagClobbersMask |= 0x02;
                        else if (flag == "Z" || flag == "z") currentProc->flagClobbersMask |= 0x04;
                        else if (flag == "V" || flag == "v") currentProc->flagClobbersMask |= 0x08;
                        else errors.push_back("Error: unknown flag '" + flag + "' in .flag_clobbers");
                    }
                    currentProc->hasFuncAttrs = true;
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "func_flags") {
                // .func_flags zp_call, leaf, reentrant, int_safe, stack_call, static_alloc, isr
                if (!currentProc) {
                    errors.push_back("Error: .func_flags outside proc/endproc block");
                    // (the rest of the line skipped: its arguments became "Unknown instruction" errors, #730)
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                } else {
                    // The record attaches to the global symbol `proc name` names: a
                    // bare `proc` (after a `name:` label) would drop it silently
                    if (currentProc->unnamed && !currentProc->warnedUnnamed) {
                        currentProc->warnedUnnamed = true;
                        const char* m = ".func_flags in an unnamed 'proc' is ignored: name the function with 'proc <name>' (and .global <name>)";
                        if (lintMode) lintNotes.push_back({"mega65-unnamed-proc-attrs", stmtFile(*stmt), stmt->line, 1, m});
                        else addWarning(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Warning, m));
                    }
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                        if (peek().type == AssemblerTokenType::COMMA) { advance(); continue; }
                        std::string flag = advance().value;
                        if (flag == "zp_call")        currentProc->funcFlags |= FUNC_FLAG_ZP_CONV;
                        else if (flag == "stack_call") { /* ZP_CONV bit clear; hasFuncAttrs signals known */ }
                        else if (flag == "leaf")       currentProc->funcFlags |= FUNC_FLAG_LEAF;
                        else if (flag == "reentrant")  currentProc->funcFlags |= FUNC_FLAG_REENTRANT;
                        else if (flag == "static_alloc") currentProc->funcFlags |= FUNC_FLAG_STATIC_ALLOC;
                        else if (flag == "zeroalloc")   currentProc->funcFlags |= FUNC_FLAG_ZERO_ALLOC;
                        else if (flag == "isr")        currentProc->funcFlags |= FUNC_FLAG_ISR;
                        else if (flag == "ret_carry")  currentProc->funcFlags |= FUNC_FLAG_RET_CARRY;   // (__carry, #770)
                        else if (flag == "ret_regs")   currentProc->funcFlags |= FUNC_FLAG_RET_REGS;    // (__regs, #770)
                        else errors.push_back("Error: unknown flag '" + flag + "' in .func_flags");
                    }
                    currentProc->hasFuncAttrs = true;
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "param_const") {
                // .param_const function_name param_index value
                // Cross-file constant parameter optimization metadata
                if (!currentProc) {
                    errors.push_back("Error: .param_const outside proc/endproc block");
                    // (the rest of the line skipped: its arguments became "Unknown instruction" errors, #730)
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                } else {
                    // Parse: function_name param_index value
                    if (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                        std::string funcName = advance().value;
                        if (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                            std::string paramIdxStr = advance().value;
                            if (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                                // ('-' is its own token: "-1" is MINUS, 1)
                                std::string valueStr;
                                if (peek().type == AssemblerTokenType::MINUS) { advance(); valueStr = "-"; }
                                valueStr += advance().value;
                                try {
                                    int paramIdx = std::stoi(paramIdxStr);
                                    int64_t value = std::stoll(valueStr);
                                    // Store in current procedure's SAC metadata
                                    // This will be emitted by O45Emitter
                                    currentProc->paramConstants[paramIdx] = value;
                                } catch (...) {
                                    errors.push_back("Error: invalid param_const format");
                                }
                            }
                        }
                    }
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "param_sizes") {
                // .param_sizes size1, size2, size3, ...
                // Comma-separated list of parameter sizes in bytes
                if (!currentProc) {
                    errors.push_back("Error: .param_sizes outside proc/endproc block");
                    // (the rest of the line skipped: its arguments became "Unknown instruction" errors, #730)
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                } else {
                    currentProc->paramSizes.clear();
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                        std::string sizeStr = advance().value;
                        try {
                            int size = std::stoi(sizeStr);
                            if (size < 1 || size > 255) {
                                errors.push_back("Error: parameter size must be between 1 and 255");
                            } else {
                                currentProc->paramSizes.push_back(size);
                            }
                        } catch (...) {
                            errors.push_back("Error: invalid parameter size value");
                            break;
                        }
                        // Skip comma if present
                        if (peek().value == ",") advance();
                    }
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "zpsym") {
                // .zpsym name, start, len — a linker-placed base-page variable
                try {
                    ZpSym z;
                    z.name = advance().value;
                    if (peek().type == AssemblerTokenType::COMMA) advance();
                    z.start = (int)parseNumericLiteral(advance().value);
                    if (peek().type == AssemblerTokenType::COMMA) advance();
                    z.len = (int)parseNumericLiteral(advance().value);
                    if (z.name.empty() || z.start < 0 || z.len <= 0 || z.start + z.len > 0x100)
                        errors.push_back("Error: .zpsym range must lie in the base page");
                    else if (!zpSymAt((uint32_t)z.start) && !zpSymAt((uint32_t)(z.start + z.len - 1)))
                        zpSyms.push_back(z);
                } catch (...) {
                    errors.push_back("Error: .zpsym needs a symbol, a start address and a length");
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "bptop") {
                // .bptop N — the end of the register pool ($30-$7F) this
                // object uses, instead of the one ca45 finds from its
                // operands (cc45.bptop): asm naming the ROM's page 0 while
                // the base page is switched to it
                try {
                    int top = (int)parseNumericLiteral(advance().value);
                    if (top < 0x30 || top > 0x80) errors.push_back("Error: .bptop must lie in $30-$80");
                    else bpTop = top;
                } catch (...) {
                    errors.push_back("Error: .bptop needs an address");
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "bpreserve") {
                // .bpreserve lo, hi — base-page bytes this object uses at
                // fixed addresses (equates): ln45 keeps the functions'
                // blocks, __zp variables and zp segments below them (#1075)
                try {
                    int lo = (int)parseNumericLiteral(advance().value), hi = lo;   // (one address: one byte)
                    if (peek().type == AssemblerTokenType::COMMA) {
                        advance();
                        hi = (int)parseNumericLiteral(advance().value);
                    }
                    if (lo < 0 || hi > 0xFF || lo > hi) errors.push_back("Error: .bpreserve needs lo <= hi in $00-$FF");
                    else bpReserve.push_back({lo, hi});
                } catch (...) {
                    errors.push_back("Error: .bpreserve needs a base-page address, or a first and a last");
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "bpindex") {
                // .bpindex N — the indexed base-page operands that follow
                // reach at most N bytes from theirs (0: any byte above it,
                // the default); cc45 says 5 around its float copies
                try {
                    int n = (int)parseNumericLiteral(advance().value);
                    if (n < 0 || n > 0x100) errors.push_back("Error: .bpindex must be 0-256");
                    else bpIndex = n;
                } catch (...) {
                    errors.push_back("Error: .bpindex needs a byte count");
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "zar") {
                // .zar start, len — the function's private base-page bytes
                if (!currentProc) {
                    errors.push_back("Error: .zar outside proc/endproc block");
                    // (the rest of the line skipped: its arguments became "Unknown instruction" errors, #730)
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                } else {
                    try {
                        int start = (int)parseNumericLiteral(advance().value);
                        if (peek().type == AssemblerTokenType::COMMA) advance();
                        int len = (int)parseNumericLiteral(advance().value);
                        if (start < 0 || len <= 0 || start + len > 0x100)
                            errors.push_back("Error: .zar range must lie in the base page");
                        else {
                            currentProc->zarStart = start; currentProc->zarLen = len;
                            // the block's address is the import <proc>__zar, which ln45
                            // defines: declared here, as .extern would (#716: without
                            // it the operands were left unrelocated, silently)
                            std::string zs = currentProc->name + "__zar";
                            if (!externIndex.count(zs) && !symbolTable.count(zs)) {
                                externIndex[zs] = (uint32_t)externSymbols.size();
                                externSymbols.push_back(zs);
                                symbolTable[zs] = {0, true, 2, false, false, 0, false, 0, false, 0, "__extern__"};
                            }
                            zarBlocks.push_back({currentProc->name, stmtFile(*stmt), stmt->line});
                        }
                    } catch (...) {
                        errors.push_back("Error: .zar needs a start address and a length");
                    }
                }
            }
            else if (stmt->dir.name == "frame_size") {
                // .frame_size N  (Phase 2: frame/activation record size in bytes)
                if (!currentProc) {
                    errors.push_back("Error: .frame_size outside proc/endproc block");
                    // (the rest of the line skipped: its arguments became "Unknown instruction" errors, #730)
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                } else {
                    if (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                        std::string sizeStr = advance().value;
                        try {
                            int size = std::stoi(sizeStr);
                            if (size < 0 || size > 65535) {
                                errors.push_back("Error: .frame_size must be between 0 and 65535");
                            } else {
                                currentProc->frameSize = (uint16_t)size;
                                currentProc->hasFuncAttrs = true;
                            }
                        } catch (...) {
                            errors.push_back("Error: .frame_size requires numeric argument");
                        }
                    } else {
                        errors.push_back("Error: .frame_size requires numeric argument");
                    }
                }
                stmt->size = 0;
            }
            else if (stmt->dir.name == "vtable_entry") {
                // .vtable_entry vtable_name, slot, function_name
                // Phase 4: metadata for linker devirtualization (no bytes emitted)
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                stmt->size = 0;
            }
            else if (stmt->dir.name == "dbg_var" || stmt->dir.name == "dbg_type") {
                // .dbg_var "kind scope name type location" / .dbg_type "struct
                // name size members...": cc45's debug information (#202), no
                // bytes; the object writer turns them into records
                if (peek().type == AssemblerTokenType::STRING_LITERAL) stmt->dir.arguments = {advance().value};
                else errors.push_back("Error: ." + stmt->dir.name + " needs a string");
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                stmt->size = 0;
            }
            else if (stmt->dir.name == "loc") {
                // .loc "filename", line — source-level debug info marker
                currentSourceFile_ = advance().value;
                if (match(AssemblerTokenType::COMMA)) {
                    currentSourceLine_ = (int)evaluateExpressionAt((int)pos, stmt->scopePrefix);
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                }
                // (the line it sets: the line map gives it the next instruction's address)
                stmt->sourceFile = currentSourceFile_;
                stmt->sourceLine = currentSourceLine_;
                stmt->size = 0;
            }
            else if (stmt->dir.name == "array") {
                // .array name, element_size, dim0 [, dim1 [, dim2 ...]]
                std::string arrName = expect(AssemblerTokenType::IDENTIFIER, "Expected array name").value;
                std::string scName = stmt->scopePrefix + arrName;
                if (peek().type == AssemblerTokenType::COMMA) advance();
                uint32_t elemSize = evaluateExpressionAt((int)pos, stmt->scopePrefix);
                while (peek().type != AssemblerTokenType::COMMA && peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();

                ArrayInfo info;
                info.elementSize = elemSize;
                while (peek().type == AssemblerTokenType::COMMA) {
                    advance(); // consume comma
                    int dimPos = (int)pos;
                    uint32_t dim = evaluateExpressionAt(dimPos, stmt->scopePrefix);
                    while (pos < (size_t)dimPos || (peek().type != AssemblerTokenType::COMMA && peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE)) {
                        if (pos >= tokens.size()) break;
                        advance();
                    }
                    info.dimensions.push_back(dim);
                }
                if (info.dimensions.empty()) {
                    errors.push_back("Error: .array requires at least one dimension");
                    stmt->size = 0;
                } else {
                    // Compute strides: stride[i] = product(dims[i+1..]) * elementSize
                    info.strides.resize(info.dimensions.size());
                    uint32_t stride = elemSize;
                    for (int i = (int)info.dimensions.size() - 1; i >= 0; --i) {
                        info.strides[i] = stride;
                        stride *= info.dimensions[i];
                    }
                    uint32_t totalSize = stride; // product of all dims * elemSize

                    // Define label at current address
                    stmt->label = scName;
                    symbolTable[scName] = {pc, true, 2, false, false, pc, false, 0, false, 0, currentSegment->name};

                    // Define metadata constants in symbol table
                    symbolTable[scName + ".__elsize"] = {elemSize, false, 2, false, true, elemSize, false, 0, false, 0, ""};
                    symbolTable[scName + ".__dims"] = {(uint32_t)info.dimensions.size(), false, 2, false, true, (uint32_t)info.dimensions.size(), false, 0, false, 0, ""};
                    for (size_t i = 0; i < info.dimensions.size(); ++i) {
                        symbolTable[scName + ".__dim" + std::to_string(i)] = {info.dimensions[i], false, 2, false, true, info.dimensions[i], false, 0, false, 0, ""};
                        symbolTable[scName + ".__stride" + std::to_string(i)] = {info.strides[i], false, 2, false, true, info.strides[i], false, 0, false, 0, ""};
                    }

                    arrayInfos[scName] = info;
                    // Reserve storage — keep directive name as "array"
                    // Generator will emit totalSize zero bytes
                    stmt->size = (int)totalSize;
                    stmt->dir.arguments.clear();
                    stmt->dir.arguments.push_back(std::to_string(totalSize));
                }
            }
            else if (stmt->dir.name == "cleanup") {
                stmt->dir.tokenIndex = (int)pos;
                uint32_t val = evaluateExpressionAt((int)pos, stmt->scopePrefix);
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                if (currentProc) currentProc->totalParamSize += val;
                stmt->size = 0;
            }
            else if (stmt->dir.name == "assert") {
                // .assert expr[, "message"] (#204): checked by the generator,
                // when every symbol has its value; arguments[0] is the message
                // (or the expression as written)
                stmt->dir.tokenIndex = (int)pos;
                std::string text, msg;
                int depth = 0;
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                    auto ty = peek().type;
                    if (ty == AssemblerTokenType::OPEN_PAREN || ty == AssemblerTokenType::OPEN_BRACKET) depth++;
                    else if ((ty == AssemblerTokenType::CLOSE_PAREN || ty == AssemblerTokenType::CLOSE_BRACKET) && depth > 0) depth--;
                    else if (ty == AssemblerTokenType::COMMA && depth == 0) {
                        advance();
                        if (peek().type != AssemblerTokenType::STRING_LITERAL)
                            throwAt(peek().line, peek().column, ".assert: expected a \"message\" after ','");
                        msg = advance().value;
                        break;
                    }
                    AssemblerToken t = advance();
                    if (!text.empty() && t.type != AssemblerTokenType::CLOSE_PAREN && text.back() != '(') text += ' ';
                    text += t.type == AssemblerTokenType::HEX_LITERAL || t.type == AssemblerTokenType::BINARY_LITERAL ||
                            t.type == AssemblerTokenType::DIRECTIVE ? (t.type == AssemblerTokenType::DIRECTIVE ? "." : "") + t.value : t.value;
                }
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                if (text.empty()) throwAt(tokens[pos - 1].line, tokens[pos - 1].column, ".assert needs an expression");
                stmt->dir.arguments.push_back(msg.empty() ? "assertion failed: " + text : msg);
                stmt->size = 0;
            }
            else if (stmt->dir.name == "basicUpstart") {
                if (firstOrgAddress == 0xFFFFFFFF) {
                    firstOrgAddress = 0x2001;
                    pc = 0x2001;
                    currentSegment->pc = pc;
                    
                    // Synthesize an org statement so pass2 knows the start address
                    auto orgStmt = std::make_unique<Statement>();
                    orgStmt->type = Statement::DIRECTIVE;
                    orgStmt->dir.name = "org";
                    orgStmt->dir.arguments.push_back("$2001");
                    orgStmt->address = pc;
                    orgStmt->segmentName = currentSegment->name;
                    orgStmt->scopePrefix = stmt->scopePrefix;
                    statements.push_back(std::move(orgStmt));
                    
                    stmt->address = pc;
                }
                stmt->type = Statement::BASIC_UPSTART;
                stmt->basicUpstartTokenIndex = (int)pos;
                // SYS <address>: as many digits as the address has when it is
                // known now; a label defined later is assumed below 10000 (the
                // generator checks)
                stmt->basicUpstartDigits = 4;
                if (exprSymbolsDefined((int)pos, stmt->scopePrefix)) {
                    try {
                        uint32_t a = evaluateExpressionAt((int)pos, stmt->scopePrefix);
                        stmt->basicUpstartDigits = (int)std::to_string(a & 0xFFFF).size();
                    } catch (...) {}
                }
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                stmt->size = 8 + stmt->basicUpstartDigits;
            }
            else {
                stmt->dir.tokenIndex = (int)pos;
                if (stmt->dir.name == "word" || stmt->dir.name == "byte" || stmt->dir.name == "bpbyte" ||
                    stmt->dir.name == "dword" || stmt->dir.name == "long" || stmt->dir.name == "float") {
                    // Each comma-separated argument is one expression (lbl+1, 5-1, -1;
                    // for .float the text of -1.5 or 1.0e20)
                    std::string cur;
                    int first = -1, depth = 0;
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                        if (peek().type == AssemblerTokenType::OPEN_PAREN) depth++;
                        if (peek().type == AssemblerTokenType::CLOSE_PAREN && depth > 0) depth--;
                        if (peek().type == AssemblerTokenType::COMMA && depth == 0) {
                            if (first >= 0) { stmt->dir.argTokenIndices.push_back(first); stmt->dir.arguments.push_back(cur); }
                            cur.clear(); first = -1;
                            advance();
                            continue;
                        }
                        if (first < 0) first = (int)pos;
                        cur += advance().value;
                    }
                    if (first >= 0) { stmt->dir.argTokenIndices.push_back(first); stmt->dir.arguments.push_back(cur); }
                }
                int depth = 0;
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                    if (peek().type == AssemblerTokenType::OPEN_PAREN) depth++;
                    else if (peek().type == AssemblerTokenType::CLOSE_PAREN) depth--;
                    if (peek().type == AssemblerTokenType::COMMA) {
                        advance();
                        if (depth == 0 && stmt->dir.valueTokenIndex < 0) stmt->dir.valueTokenIndex = (int)pos;
                        continue;
                    }
                    stmt->dir.argTokenIndices.push_back((int)pos);
                    stmt->dir.arguments.push_back(advance().value);
                }
                if (stmt->dir.name == "org") {
                    if (!stmt->dir.arguments.empty()) pc = orgAddress(stmt.get());
                    if (firstOrgAddress == 0xFFFFFFFF) firstOrgAddress = pc;
                    currentSegment->hasOrg = true;
                    stmt->address = pc;
                    stmt->size = 0;
                }
                else if (stmt->dir.name == "cpu") {
                    // .cpu 6502: the 6502's instructions from here (#384); a
                    // name ca45 doesn't know (65c02, 65816) is accepted, unchecked
                    stmt->size = 0;
                    bool is6502;
                    // (--target=c64: a source's .cpu 45gs02 stays the 6502,
                    // its 45GS02 instructions lowered)
                    if (!stmt->dir.arguments.empty() && cpuByName(stmt->dir.arguments[0], is6502))
                        cpu6502 = is6502 || lower6502_;
                }
                else if (stmt->dir.name == "opt") {
                    // .opt NoSeqExtract / .opt SeqExtract: the region between
                    // keeps its repeated runs inline (#394)
                    stmt->size = 0;
                    std::string a = stmt->dir.arguments.empty() ? std::string() : stmt->dir.arguments[0];
                    std::transform(a.begin(), a.end(), a.begin(), ::tolower);
                    if (stmt->dir.arguments.size() != 1 || (a != "seqextract" && a != "noseqextract"))
                        addWarning(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Warning,
                            ".opt takes SeqExtract or NoSeqExtract (the only pass switched per region; "
                            "-P<Name> / -PNo<Name> for the whole file, .noopt_start / .noopt_end for every pass)"));
                }
                else stmt->size = calculateDirectiveSize(stmt->dir, pc, stmt.get());
            }
        }
        else if (peek().type == AssemblerTokenType::STAR && pos + 1 < tokens.size() && tokens[pos+1].type == AssemblerTokenType::EQUALS) {
            advance(); advance();
            stmt->type = Statement::DIRECTIVE;
            stmt->dir.name = "org";
            stmt->dir.tokenIndex = (int)pos;
            while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE)
                stmt->dir.arguments.push_back(advance().value);
            if (stmt->dir.arguments.empty()) throw std::runtime_error("'* =' needs an address");
            pc = orgAddress(stmt.get());
            if (firstOrgAddress == 0xFFFFFFFF) firstOrgAddress = pc;
            currentSegment->hasOrg = true;
            stmt->address = pc;
            stmt->size = 0;
        }
        else if (match(AssemblerTokenType::INSTRUCTION)) {
          try {
            stmt->type = Statement::INSTRUCTION;
            stmt->bpIndex = bpIndex;
            std::string fullMnemonic = tokens[pos-1].value;
            std::transform(fullMnemonic.begin(), fullMnemonic.end(), fullMnemonic.begin(), ::tolower);
            stmt->instr.mnemonic = fullMnemonic;

            // Mnemonic → type + dispatch function assignment
            // Shorthand: S = AssemblerSimulatedOps
            using S = AssemblerSimulatedOps;
            #define SIMOP(T, F) stmt->type = Statement::T; stmt->emitFn = S::F

            if (fullMnemonic == "add.16") {
                SIMOP(ADD16, dispatch_AddSub16);
            }
            else if (fullMnemonic == "sub.16") { SIMOP(SUB16, dispatch_AddSub16); }
            else if (fullMnemonic == "add.s16") { SIMOP(ADDS16, dispatch_AddSub16); }
            else if (fullMnemonic == "sub.s16") { SIMOP(SUBS16, dispatch_AddSub16); }
            else if (fullMnemonic == "and.16") { SIMOP(AND16, dispatch_Bitwise16); }
            else if (fullMnemonic == "ora.16") { SIMOP(ORA16, dispatch_Bitwise16); }
            else if (fullMnemonic == "eor.16") { SIMOP(EOR16, dispatch_Bitwise16); }
            else if (fullMnemonic == "cmp.16" || fullMnemonic == "cpw") { SIMOP(CMP16, dispatch_CMP16); }
            else if (fullMnemonic == "cmp.s16") { SIMOP(CMP_S16, dispatch_CMP_S16); }
            else if (fullMnemonic == "ldw" || fullMnemonic == "ldw.sp") { SIMOP(LDW, dispatch_LDW); }
            else if (fullMnemonic == "stw" || fullMnemonic == "stw.sp") { SIMOP(STW, dispatch_STW); }
            else if (fullMnemonic == "fill" || fullMnemonic == "fill.sp") { SIMOP(FILL, dispatch_Fill); }
            else if ((fullMnemonic == "move" || fullMnemonic == "move.sp") && fullMnemonic != "move.fp") { SIMOP(COPY, dispatch_Copy); }
            else if (fullMnemonic == "swap") { SIMOP(SWAP, dispatch_Swap); }
            else if (fullMnemonic == "neg.16") { SIMOP(NEG16, dispatch_NegNot16); }
            else if (fullMnemonic == "not.16") { SIMOP(NOT16, dispatch_NegNot16); }
            else if (fullMnemonic == "neg.s16") { SIMOP(NEG_S16, dispatch_NegNot16); }
            else if (fullMnemonic == "abs.16") { SIMOP(ABS16, dispatch_ABS16); }
            else if (fullMnemonic == "abs.s16") { SIMOP(ABS_S16, dispatch_ABS16); }
            else if (fullMnemonic == "chkzero.8") { SIMOP(CHKZERO8, dispatch_ChkZero); }
            else if (fullMnemonic == "chkzero.16") { SIMOP(CHKZERO16, dispatch_ChkZero); }
            else if (fullMnemonic == "chknonzero.8") { SIMOP(CHKNONZERO8, dispatch_ChkZero); }
            else if (fullMnemonic == "chknonzero.16") { SIMOP(CHKNONZERO16, dispatch_ChkZero); }
            else if (fullMnemonic == "branch.16") { SIMOP(BRANCH16, dispatch_Branch16); }
            else if (fullMnemonic == "select") { SIMOP(SELECT, dispatch_Select); }
            else if (fullMnemonic == "ptrstack") { SIMOP(PTRSTACK, dispatch_PtrStack); }
            else if (fullMnemonic == "ptrderef") { SIMOP(PTRDEREF, dispatch_PtrDeref); }
            else if (fullMnemonic == "phw.sp") { SIMOP(PHW_STACK, dispatch_PHWStack); }
            else if (fullMnemonic == "lda.sp") { SIMOP(LDA_STACK, dispatch_LDA_Stack); }
            else if (fullMnemonic == "sta.sp") { SIMOP(STA_STACK, dispatch_STA_Stack); }
            else if (fullMnemonic == "ldw.f") { SIMOP(LDWF, dispatch_FlatMemory); }
            else if (fullMnemonic == "stw.f") { SIMOP(STWF, dispatch_FlatMemory); }
            else if (fullMnemonic == "inc.f") { SIMOP(INCF, dispatch_FlatMemory); }
            else if (fullMnemonic == "dec.f") { SIMOP(DECF, dispatch_FlatMemory); }
            else if (fullMnemonic == "asw") { SIMOP(ASW, dispatch_ASW); }
            else if (fullMnemonic == "row") { SIMOP(ROW, dispatch_ROW); }
            else if (fullMnemonic == "lsl.16") { SIMOP(LSL16, dispatch_Shift16); }
            else if (fullMnemonic == "lsr.16") { SIMOP(LSR16, dispatch_Shift16); }
            else if (fullMnemonic == "rol.16") { SIMOP(ROL16, dispatch_Shift16); }
            else if (fullMnemonic == "ror.16") { SIMOP(ROR16, dispatch_Shift16); }
            else if (fullMnemonic == "asr.16") { SIMOP(ASR16, dispatch_Shift16); }
            else if (fullMnemonic == "lsl.s16") { SIMOP(LSL_S16, dispatch_Shift16); }
            else if (fullMnemonic == "lsr.s16") { SIMOP(LSR_S16, dispatch_Shift16); }
            else if (fullMnemonic == "rol.s16") { SIMOP(ROL_S16, dispatch_Shift16); }
            else if (fullMnemonic == "ror.s16") { SIMOP(ROR_S16, dispatch_Shift16); }
            else if (fullMnemonic == "asr.s16") { SIMOP(ASR_S16, dispatch_Shift16); }
            else if (fullMnemonic == "sxt.8") {
                SIMOP(SXT8, dispatch_SXT8);
                if (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                }
            }
            else if (fullMnemonic == "sxt.16") { SIMOP(SXT16, dispatch_SXT16); }
            else if (fullMnemonic == "add.32") { SIMOP(ADD32, dispatch_AddSub32); }
            else if (fullMnemonic == "sub.32") { SIMOP(SUB32, dispatch_AddSub32); }
            else if (fullMnemonic == "add.s32") { SIMOP(ADDS32, dispatch_AddSub32); }
            else if (fullMnemonic == "sub.s32") { SIMOP(SUBS32, dispatch_AddSub32); }
            else if (fullMnemonic == "and.32") { SIMOP(AND32, dispatch_Bitwise32); }
            else if (fullMnemonic == "ora.32") { SIMOP(ORA32, dispatch_Bitwise32); }
            else if (fullMnemonic == "eor.32") { SIMOP(EOR32, dispatch_Bitwise32); }
            else if (fullMnemonic == "cmp.32") { SIMOP(CMP32, dispatch_CMP32); }
            else if (fullMnemonic == "cmp.s32") { SIMOP(CMP_S32, dispatch_CMP_S32); }
            else if (fullMnemonic == "neg.32") { SIMOP(NEG32, dispatch_NegNot32); }
            else if (fullMnemonic == "neg.s32") { SIMOP(NEG_S32, dispatch_NegNot32); }
            else if (fullMnemonic == "not.32") { SIMOP(NOT32, dispatch_NegNot32); }
            else if (fullMnemonic == "abs.32") { SIMOP(ABS32, dispatch_ABS32); }
            else if (fullMnemonic == "abs.s32") { SIMOP(ABS_S32, dispatch_ABS32); }
            else if (fullMnemonic == "lsl.32") { SIMOP(LSL32, dispatch_Shift32); }
            else if (fullMnemonic == "lsr.32") { SIMOP(LSR32, dispatch_Shift32); }
            else if (fullMnemonic == "rol.32") { SIMOP(ROL32, dispatch_Shift32); }
            else if (fullMnemonic == "ror.32") { SIMOP(ROR32, dispatch_Shift32); }
            else if (fullMnemonic == "asr.32") { SIMOP(ASR32, dispatch_Shift32); }
            else if (fullMnemonic == "lsl.s32") { SIMOP(LSL_S32, dispatch_Shift32); }
            else if (fullMnemonic == "lsr.s32") { SIMOP(LSR_S32, dispatch_Shift32); }
            else if (fullMnemonic == "rol.s32") { SIMOP(ROL_S32, dispatch_Shift32); }
            else if (fullMnemonic == "ror.s32") { SIMOP(ROR_S32, dispatch_Shift32); }
            else if (fullMnemonic == "asr.s32") { SIMOP(ASR_S32, dispatch_Shift32); }
            else if (fullMnemonic == "push") { SIMOP(PUSH, dispatch_PushPop); }
            else if (fullMnemonic == "pop") { SIMOP(POP, dispatch_PushPop); }
            else if (fullMnemonic == "inc.16f") { SIMOP(INC16_FP, dispatch_INC16_FP); }
            else if (fullMnemonic == "dec.16f") { SIMOP(DEC16_FP, dispatch_DEC16_FP); }
            else if (fullMnemonic == "bfext") { SIMOP(BFEXT, dispatch_BFExt); }
            else if (fullMnemonic == "bfext16") { SIMOP(BFEXT16, dispatch_BFExt); }
            else if (fullMnemonic == "bfext32") { SIMOP(BFEXT32, dispatch_BFExt); }
            else if (fullMnemonic == "bfins") { SIMOP(BFINS, dispatch_BFIns); }
            else if (fullMnemonic == "bfins.sp") { SIMOP(BFINS_SP, dispatch_BFIns); }
            else if (fullMnemonic == "bfins.ind") { SIMOP(BFINS_IND, dispatch_BFIns); }
            else if (fullMnemonic == "bfins16") { SIMOP(BFINS16, dispatch_BFIns); }
            else if (fullMnemonic == "bfins16.sp") { SIMOP(BFINS16_SP, dispatch_BFIns); }
            else if (fullMnemonic == "bfins16.ind") { SIMOP(BFINS16_IND, dispatch_BFIns); }
            else if (fullMnemonic == "bfins32") { SIMOP(BFINS32, dispatch_BFIns); }
            else if (fullMnemonic == "bfins32.sp") { SIMOP(BFINS32_SP, dispatch_BFIns); }
            else if (fullMnemonic == "bfins32.ind") { SIMOP(BFINS32_IND, dispatch_BFIns); }
            else if (fullMnemonic == "struct_elem.16" || fullMnemonic == "struct_elem") { SIMOP(STRUCT_ELEM, dispatch_StructElem); }
            // Parameter and local variable access (method-agnostic, interpreted based on function flags)
            else if (fullMnemonic == "lda.param") { SIMOP(LDA_PARAM, dispatch_LDA_Param); }
            else if (fullMnemonic == "sta.param") { SIMOP(STA_PARAM, dispatch_STA_Param); }
            else if (fullMnemonic == "ldx.param") { SIMOP(LDX_PARAM, dispatch_LDX_Param); }
            else if (fullMnemonic == "stx.param") { SIMOP(STX_PARAM, dispatch_STX_Param); }
            else if (fullMnemonic == "ldy.param") { SIMOP(LDY_PARAM, dispatch_LDY_Param); }
            else if (fullMnemonic == "sty.param") { SIMOP(STY_PARAM, dispatch_STY_Param); }
            else if (fullMnemonic == "ldz.param") { SIMOP(LDZ_PARAM, dispatch_LDZ_Param); }
            else if (fullMnemonic == "stz.param") { SIMOP(STZ_PARAM, dispatch_STZ_Param); }
            else if (fullMnemonic == "ldax.param") { SIMOP(LDAX_PARAM, dispatch_LDAX_Param); }
            else if (fullMnemonic == "stax.param") { SIMOP(STAX_PARAM, dispatch_STAX_Param); }
            else if (fullMnemonic == "lday.param") { SIMOP(LDAY_PARAM, dispatch_LDAY_Param); }
            else if (fullMnemonic == "stay.param") { SIMOP(STAY_PARAM, dispatch_STAY_Param); }
            else if (fullMnemonic == "ldaz.param") { SIMOP(LDAZ_PARAM, dispatch_LDAZ_Param); }
            else if (fullMnemonic == "staz.param") { SIMOP(STAZ_PARAM, dispatch_STAZ_Param); }
            else if (fullMnemonic == "ldaxyz.param") { SIMOP(LDAXYZ_PARAM, dispatch_LDAXYZ_Param); }
            else if (fullMnemonic == "staxyz.param") { SIMOP(STAXYZ_PARAM, dispatch_STAXYZ_Param); }
            else if (fullMnemonic == "leax.param") { SIMOP(LEAX_PARAM, dispatch_LEAX_Param); }
            // Local variable access
            else if (fullMnemonic == "lda.local") { SIMOP(LDA_LOCAL, dispatch_LDA_Local); }
            else if (fullMnemonic == "sta.local") { SIMOP(STA_LOCAL, dispatch_STA_Local); }
            else if (fullMnemonic == "ldx.local") { SIMOP(LDX_LOCAL, dispatch_LDX_Local); }
            else if (fullMnemonic == "stx.local") { SIMOP(STX_LOCAL, dispatch_STX_Local); }
            else if (fullMnemonic == "ldy.local") { SIMOP(LDY_LOCAL, dispatch_LDY_Local); }
            else if (fullMnemonic == "sty.local") { SIMOP(STY_LOCAL, dispatch_STY_Local); }
            else if (fullMnemonic == "ldz.local") { SIMOP(LDZ_LOCAL, dispatch_LDZ_Local); }
            else if (fullMnemonic == "stz.local") { SIMOP(STZ_LOCAL, dispatch_STZ_Local); }
            else if (fullMnemonic == "ldax.local") { SIMOP(LDAX_LOCAL, dispatch_LDAX_Local); }
            else if (fullMnemonic == "stax.local") { SIMOP(STAX_LOCAL, dispatch_STAX_Local); }
            else if (fullMnemonic == "lday.local") { SIMOP(LDAY_LOCAL, dispatch_LDAY_Local); }
            else if (fullMnemonic == "stay.local") { SIMOP(STAY_LOCAL, dispatch_STAY_Local); }
            else if (fullMnemonic == "ldaz.local") { SIMOP(LDAZ_LOCAL, dispatch_LDAZ_Local); }
            else if (fullMnemonic == "staz.local") { SIMOP(STAZ_LOCAL, dispatch_STAZ_Local); }
            else if (fullMnemonic == "ldaxyz.local") { SIMOP(LDAXYZ_LOCAL, dispatch_LDAXYZ_Local); }
            else if (fullMnemonic == "staxyz.local") { SIMOP(STAXYZ_LOCAL, dispatch_STAXYZ_Local); }
            else if (fullMnemonic == "leax.local") { SIMOP(LEAX_LOCAL, dispatch_LEAX_Local); }
            // Frame-pointer relative access
            else if (fullMnemonic == "lda.fp") { SIMOP(LDA_FP, dispatch_LDA_FP); }
            else if (fullMnemonic == "sta.fp") { SIMOP(STA_FP, dispatch_STA_FP); }
            else if (fullMnemonic == "ldax.fp") { SIMOP(LDAX_FP, dispatch_LDAX_FP); }
            else if (fullMnemonic == "stax.fp") { SIMOP(STAX_FP, dispatch_STAX_FP); }
            else if (fullMnemonic == "lday.fp") { SIMOP(LDAY_FP, dispatch_LDAY_FP); }
            else if (fullMnemonic == "stay.fp") { SIMOP(STAY_FP, dispatch_STAY_FP); }
            else if (fullMnemonic == "ldaz.fp") { SIMOP(LDAZ_FP, dispatch_LDAZ_FP); }
            else if (fullMnemonic == "staz.fp") { SIMOP(STAZ_FP, dispatch_STAZ_FP); }
            else if (fullMnemonic == "ldaxyz.fp") { SIMOP(LDAXYZ_FP, dispatch_LDAXYZ_FP); }
            else if (fullMnemonic == "staxyz.fp") { SIMOP(STAXYZ_FP, dispatch_STAXYZ_FP); }
            #undef SIMOP

            // push / pop take one register set: what followed a comma was
            // left out without a word (push .a, .x pushed only A, #635)
            if (stmt->type == Statement::PUSH || stmt->type == Statement::POP) {
                for (size_t k = pos; k < tokens.size() && tokens[k].type != AssemblerTokenType::NEWLINE &&
                                     tokens[k].type != AssemblerTokenType::END_OF_FILE; ++k)
                    if (tokens[k].type == AssemblerTokenType::COMMA) {
                        addError(formatDiagnostic(tokenFile(tokens[k]), tokens[k].line, tokens[k].column, Severity::Error,
                            "'" + fullMnemonic + "' takes one register set (" + fullMnemonic + " .ax, " + fullMnemonic +
                            " .axyz), not a list"));
                        break;
                    }
            }

            // Calculate sizes for SIMOP statements that need pre-emission size calculation
            if (stmt->instr.mnemonic == "fill" || stmt->instr.mnemonic == "fill.sp") {
                stmt->instr.operandTokenIndex = (int)pos;
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                std::vector<uint8_t> d; emitFillCode(d, stmt->instr.operandTokenIndex, stmt->scopePrefix, stmt->instr.mnemonic == "fill.sp");
                stmt->size = d.size();
            }
            else if (stmt->instr.mnemonic == "move" || stmt->instr.mnemonic == "move.sp") {
                stmt->instr.operandTokenIndex = (int)pos;
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                std::vector<uint8_t> d; emitMoveCode(d, stmt->instr.operandTokenIndex, stmt->scopePrefix, stmt->instr.mnemonic == "move.sp");
                stmt->size = d.size();
            }
            else if (stmt->instr.mnemonic == "move.fp") {
                // a simulated op like the others (it had no emitFn: its size
                // was reserved and written as zeros, the listing showed no
                // bytes and a file of it alone wrote nothing, #635)
                stmt->type = Statement::MOVE_FP; stmt->emitFn = AssemblerSimulatedOps::dispatch_MOVE_FP;
                stmt->instr.operandTokenIndex = (int)pos;
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                std::vector<uint8_t> d; emitMOVE_FPCode(d, stmt->instr.operandTokenIndex, stmt->scopePrefix);
                stmt->size = d.size();
            }
            else if (stmt->instr.mnemonic == "expr") {
                stmt->type = Statement::EXPR; stmt->emitFn = AssemblerSimulatedOps::dispatch_Expr;
                const auto& trg = advance();
                stmt->exprTarget = (trg.type == AssemblerTokenType::REGISTER ? "." : "") + trg.value;
                expect(AssemblerTokenType::COMMA, "Expected ,");
                stmt->exprTokenIndex = (int)pos;
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                std::vector<uint8_t> d;
                emitExpressionCode(d, stmt->exprTarget, stmt->exprTokenIndex, stmt->scopePrefix);
                stmt->size = d.size();
            }
            else if (stmt->instr.mnemonic == "mul.s16" || stmt->instr.mnemonic == "div.s16" ||
                     stmt->instr.mnemonic == "mod.16" || stmt->instr.mnemonic == "mod.s16" ||
                     stmt->instr.mnemonic == "mul.s32" || stmt->instr.mnemonic == "div.s32" ||
                     stmt->instr.mnemonic == "mod.32" || stmt->instr.mnemonic == "mod.s32") {
                std::string m = stmt->instr.mnemonic;
                if (m == "mul.s16") { stmt->type = Statement::MUL_S16; stmt->emitFn = AssemblerSimulatedOps::dispatch_MulS16; }
                else if (m == "mul.s32") { stmt->type = Statement::MUL_S32; stmt->emitFn = AssemblerSimulatedOps::dispatch_MulS32; }
                else if (m == "div.s16") { stmt->type = Statement::DIV_S16; stmt->emitFn = AssemblerSimulatedOps::dispatch_DivS16; }
                else if (m == "div.s32") { stmt->type = Statement::DIV_S32; stmt->emitFn = AssemblerSimulatedOps::dispatch_DivS32; }
                else if (m == "mod.16") { stmt->type = Statement::MOD16; stmt->emitFn = AssemblerSimulatedOps::dispatch_Mod16; }
                else if (m == "mod.s16") { stmt->type = Statement::MOD_S16; stmt->emitFn = AssemblerSimulatedOps::dispatch_Mod16; }
                else if (m == "mod.32") { stmt->type = Statement::MOD32; stmt->emitFn = AssemblerSimulatedOps::dispatch_Mod32; }
                else { stmt->type = Statement::MOD_S32; stmt->emitFn = AssemblerSimulatedOps::dispatch_Mod32; }
                const auto& dst = advance();
                stmt->instr.operand = (dst.type == AssemblerTokenType::REGISTER ? "." : "") + dst.value;
                expect(AssemblerTokenType::COMMA, "Expected , after destination");
                stmt->exprTokenIndex = (int)pos;
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                std::vector<uint8_t> d;
                if (stmt->type == Statement::MUL_S16) emitMulS16Code(d, stmt->instr.operand, stmt->exprTokenIndex, stmt->scopePrefix);
                else if (stmt->type == Statement::MUL_S32) emitMulS32Code(d, stmt->instr.operand, stmt->exprTokenIndex, stmt->scopePrefix);
                else if (stmt->type == Statement::DIV_S16) emitDivS16Code(d, stmt->instr.operand, stmt->exprTokenIndex, stmt->scopePrefix);
                else if (stmt->type == Statement::DIV_S32) emitDivS32Code(d, stmt->instr.operand, stmt->exprTokenIndex, stmt->scopePrefix);
                else if (stmt->type == Statement::MOD16 || stmt->type == Statement::MOD_S16) emitMod16Code(d, stmt->type == Statement::MOD_S16, stmt->instr.operand, stmt->exprTokenIndex, stmt->scopePrefix);
                else emitMod32Code(d, stmt->type == Statement::MOD_S32, stmt->instr.operand, stmt->exprTokenIndex, stmt->scopePrefix);
                stmt->size = d.size();
            }
            else if (stmt->instr.mnemonic.substr(0, 3) == "mul" || stmt->instr.mnemonic.substr(0, 3) == "div") {
                stmt->type = (stmt->instr.mnemonic.substr(0, 3) == "mul") ? Statement::MUL : Statement::DIV;
                stmt->emitFn = (stmt->type == Statement::MUL) ? AssemblerSimulatedOps::dispatch_Mul : AssemblerSimulatedOps::dispatch_Div;
                std::string m = stmt->instr.mnemonic;
                if (m.size() > 4 && m[3] == '.') stmt->mulWidth = std::stoi(m.substr(4));
                else stmt->mulWidth = 8;
                const auto& dst = advance();
                stmt->instr.operand = (dst.type == AssemblerTokenType::REGISTER ? "." : "") + dst.value;
                expect(AssemblerTokenType::COMMA, "Expected , after destination");
                stmt->exprTokenIndex = (int)pos;
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                std::vector<uint8_t> d;
                if (stmt->type == Statement::MUL) emitMulCode(d, stmt->mulWidth, stmt->instr.operand, stmt->exprTokenIndex, stmt->scopePrefix);
                else emitDivCode(d, stmt->mulWidth, stmt->instr.operand, stmt->exprTokenIndex, stmt->scopePrefix);
                stmt->size = d.size();
            }
            else if (stmt->instr.mnemonic == "ldax" || stmt->instr.mnemonic == "lday" || stmt->instr.mnemonic == "ldaz" || stmt->instr.mnemonic == "ldxy" ||
                     stmt->instr.mnemonic == "stax" || stmt->instr.mnemonic == "stay" || stmt->instr.mnemonic == "staz" || stmt->instr.mnemonic == "stxy") {
                std::string m = stmt->instr.mnemonic;
                std::string reg = "." + m.substr(2);
                bool isLoad = (m.substr(0, 2) == "ld");
                stmt->type = isLoad ? Statement::LDW : Statement::STW;
                stmt->emitFn = isLoad ? AssemblerSimulatedOps::dispatch_LDW : AssemblerSimulatedOps::dispatch_STW;
                stmt->instr.operand = reg;
                stmt->exprTokenIndex = (int)pos;
                while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                std::vector<uint8_t> d;
                if (isLoad) emitLDWCode(d, reg, stmt->exprTokenIndex, stmt->scopePrefix);
                else emitSTWCode(d, reg, stmt->exprTokenIndex, stmt->scopePrefix);
                stmt->size = d.size();
            }
            else if (stmt->isSimulatedOp()) {
                if (stmt->type == Statement::SXT8) {
                    // No operand
                } else {
                    stmt->instr.operandTokenIndex = (int)pos;
                    stmt->exprTokenIndex = (int)pos; // Initialize exprTokenIndex too
                    if (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) {
                        if (peek().type == AssemblerTokenType::REGISTER) {
                            stmt->instr.operand = "." + advance().value;
                        } else {
                            if (peek().type == AssemblerTokenType::HASH) {
                                std::string immStr = advance().value;
                                stmt->instr.operandTokenIndex = (int)pos - 1; // HASH
                                stmt->exprTokenIndex = (int)pos;
                                std::string valPart;
                                int tempPos = (int)pos;
                                while(tempPos < (int)tokens.size() && tokens[tempPos].type != AssemblerTokenType::NEWLINE && tokens[tempPos].type != AssemblerTokenType::END_OF_FILE && tokens[tempPos].type != AssemblerTokenType::COMMA) {
                                    valPart += tokens[tempPos].value;
                                    tempPos++;
                                }
                                stmt->instr.operand = immStr + valPart;
                                while(peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE && peek().type != AssemblerTokenType::COMMA) advance();
                            } else {
                                int idx = (int)pos;
                                auto ast = parseExprAST(tokens, idx, symbolTable, stmt->scopePrefix);
                                if (ast) {
                                    if (auto* v = dynamic_cast<VariableNode*>(ast.get())) stmt->instr.operand = v->name;
                                    else { stmt->instr.operand = "EXPR"; stmt->operandIsExpr = true; }
                                }
                                pos = idx;
                            }
                        }
                        if (match(AssemblerTokenType::COMMA)) {
                            stmt->exprTokenIndex = (int)pos;
                            // Parse and consume the second operand
                            if (peek().type == AssemblerTokenType::REGISTER) {
                                advance();
                            } else {
                                // Parse symbol/expression without advancing pos yet
                                int idx = (int)pos;
                                auto ast = parseExprAST(tokens, idx, symbolTable, stmt->scopePrefix);
                                pos = idx;  // Now consume the tokens that were parsed
                            }
                            // Skip to end of line
                            while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                        }
                    }
                }
                // Unified sizing via emitFn dispatch
                if (stmt->emitFn) {
                    std::vector<uint8_t> d;
                    M65Emitter sizer(d, getZPStart()); sizer.setSpBase(getSpBase()); sizer.setScratchZP(getScratchZP());
                    resolveExprOperand(stmt.get());
                    stmt->emitFn(this, sizer, stmt.get());
                    stmt->size = d.size();
                }
            }
            else {
                size_t dotPos = fullMnemonic.find('.');
                if (dotPos != std::string::npos) {
                    stmt->instr.mnemonic = fullMnemonic.substr(0, dotPos);
                    std::string suffix = fullMnemonic.substr(dotPos + 1);
                    stmt->instr.forceMode = true;
                    if (suffix == "imm") {
                        if (stmt->instr.mnemonic == "phw") stmt->instr.mode = AddressingMode::IMMEDIATE16;
                        else stmt->instr.mode = AddressingMode::IMMEDIATE;
                    }
                    else if (suffix == "zp") stmt->instr.mode = AddressingMode::BASE_PAGE;
                    else if (suffix == "abs") stmt->instr.mode = AddressingMode::ABSOLUTE;
                    else if (suffix == "ind") stmt->instr.mode = AddressingMode::INDIRECT;
                    else if (suffix == "xind") stmt->instr.mode = AddressingMode::BASE_PAGE_X_INDIRECT;
                    else if (suffix == "indy") stmt->instr.mode = AddressingMode::BASE_PAGE_INDIRECT_Y;
                    else if (suffix == "indz") stmt->instr.mode = AddressingMode::BASE_PAGE_INDIRECT_Z;
                    else if (suffix == "accum" || suffix == "a") stmt->instr.mode = AddressingMode::ACCUMULATOR;
                    else if (suffix == "sp") stmt->instr.mode = AddressingMode::STACK_RELATIVE;
                    else { stmt->instr.mnemonic = fullMnemonic; stmt->instr.forceMode = false; }
                }
                // ($EA is the 6502's NOP, the 45GS02's EOM: nop only on the 6502, #384)
                if (stmt->instr.mnemonic == "nop") {
                    if (!cpu6502) throwAt(stmt->line, 1, "nop disallowed (it is eom on the 45GS02; .cpu 6502 allows it)");
                    // (6502x / 6510x: kept, for the NOPs with an operand, #1241)
                    if (!AssemblerOpcodeDatabase::undocumented()) stmt->instr.mnemonic = "eom";
                }
                // ($42 $42 $42: a 32-bit negate only on newer cores (mega65-core #645,
                // as xemu emulates it); older ones run it as three NEGs, A alone
                // negated, #863. Assembled, with a warning.)
                if (stmt->instr.mnemonic == "negq")
                    addWarning(formatDiagnostic(fileForLine(stmt->line), stmt->line, 1, Severity::Warning,
                        "negq ($42 $42 $42) negates Q only on newer MEGA65 cores; on older ones it runs as three "
                        "NEGs, which negate A alone (neg.32, or complement and add 1, works on every core)"));
                if (stmt->instr.mnemonic == "proc") {
                    if (currentProc != nullptr) {
                        addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                            "nested 'proc' not allowed (inside '" + currentProc->name + "')"));
                    }
                    bool unnamedProc = peek().type == AssemblerTokenType::NEWLINE || peek().type == AssemblerTokenType::END_OF_FILE;
                    std::string pN = advance().value;
                    stmt->label = pN;
                    // (#864: every use of the name took the proc's address, a
                    // load of the label's variable read the proc's code)
                    if (!unnamedProc) {
                        if (auto d = nameDefs_.find(pN); d != nameDefs_.end())
                            addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                                "duplicate symbol '" + pN + "': proc '" + pN + "' and " + d->second.kind +
                                " of that name (line " + std::to_string(d->second.line) + ")"));
                        else nameDefs_[pN] = {"a proc", stmt->line};
                    }
                    symbolTable[pN] = {pc, true, 2, false, false, pc, false, 0, false, 0, currentSegment->name};
                    auto ctx = std::make_shared<ProcContext>();
                    ctx->name = pN; ctx->totalParamSize = 0;
                    ctx->unnamed = unnamedProc;
                    // args: {name, accessSize, stackSize}
                    struct ProcArg { std::string name; int accessSize; int stackSize; };
                    std::vector<ProcArg> args;
                    while (match(AssemblerTokenType::COMMA)) {
                        int pSize = 2; // default: word
                        if (peek().type == AssemblerTokenType::IDENTIFIER && (peek().value == "B" || peek().value == "W" || peek().value == "D" || peek().value == "F")) {
                            std::string sizeSpec = advance().value;
                            if (sizeSpec == "B") pSize = 1;
                            else if (sizeSpec == "D") pSize = 4;
                            else if (sizeSpec == "F") pSize = 5;  // CBM 40-bit float
                            match(AssemblerTokenType::HASH);
                        }
                        // C calling convention promotes char (B#) to 16-bit on the stack.
                        // Stack size is always at least 2 bytes; access size stays 1 for B#.
                        int stackSize = (pSize < 2) ? 2 : pSize;
                        args.push_back({advance().value, pSize, stackSize});
                        ctx->totalParamSize += args.back().stackSize;
                    }
                    scopeStack.push_back(pN); stmt->scopePrefix = currentScopePrefix();
                    // Stack-relative offsets: past 2-byte return addr
                    // Iterate forward — first declared param (leftmost in C) is pushed last
                    // by the compiler (right-to-left push), so it's closest to SP (lowest offset).
                    int sOff = 2;
                    for (int i = 0; i < (int)args.size(); ++i) {
                        std::string scA = stmt->scopePrefix + args[i].name;
                        std::string scAN = stmt->scopePrefix + "ARG" + std::to_string(i + 1);
                        ctx->localArgs[args[i].name] = sOff; ctx->localArgs["ARG" + std::to_string(i + 1)] = sOff;
                        Symbol pSym = {(uint32_t)sOff, false, args[i].accessSize, true, false, (uint32_t)sOff, true, sOff, false, 0, ""};
                        symbolTable[scA] = pSym;
                        symbolTable[scAN] = pSym;
                        sOff += args[i].stackSize;
                    }
                    procedures.emplace(pc, ctx); pass1ProcStack.push_back(currentProc);
                    currentProc = ctx; stmt->procCtx = ctx; stmt->size = 0;
                    sacMode = false;  // Reset SAC mode for new proc (will be set by .sac directive if needed)
                }
                else if (stmt->instr.mnemonic == "endproc") {
                    if (currentProc) {
                        stmt->instr.procParamSize = currentProc->totalParamSize;
                        currentProc = pass1ProcStack.empty() ? nullptr : pass1ProcStack.back();
                        if (!pass1ProcStack.empty()) pass1ProcStack.pop_back();
                    } else {
                        addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                            "'endproc' outside of procedure scope"));
                    }
                    sacMode = false;  // Reset SAC mode when exiting proc
                    if (!scopeStack.empty()) scopeStack.pop_back();
                    // Always plain RTS (1 byte) — caller handles stack cleanup
                    stmt->size = 1;
                }
                else if (stmt->instr.mnemonic == "call") {
                    // call name[, arg, ...]: each arg is #expr / W#expr (a word),
                    // B#expr (a byte, in a word slot) or an address (the word there)
                    stmt->type = Statement::CALL; stmt->emitFn = AssemblerSimulatedOps::dispatch_Call;
                    stmt->instr.operandTokenIndex = (int)pos;
                    stmt->instr.operand = advance().value;
                    while (match(AssemblerTokenType::COMMA)) {
                        std::string kind;
                        if (match(AssemblerTokenType::HASH)) kind = "#";
                        else if (peek().type == AssemblerTokenType::IDENTIFIER && (peek().value == "B" || peek().value == "W") &&
                                 pos + 1 < tokens.size() && tokens[pos + 1].type == AssemblerTokenType::HASH) {
                            kind = advance().value + "#"; advance();
                        }
                        // a plain address that fits in a byte is a base-page
                        // address, as for plain instructions (lda $20): its
                        // word is read in base-page form ("bp"); one written
                        // with leading zeros ($0020), a label or a value not
                        // known yet stays absolute (#635)
                        if (kind.empty()) {
                            bool constant = exprSymbolsDefined((int)pos, stmt->scopePrefix);
                            int depth0 = 0;
                            for (size_t k = pos; constant && k < tokens.size(); ++k) {
                                const auto& tk = tokens[k];
                                if (tk.type == AssemblerTokenType::NEWLINE || tk.type == AssemblerTokenType::END_OF_FILE) break;
                                if (tk.type == AssemblerTokenType::OPEN_PAREN) depth0++;
                                else if (tk.type == AssemblerTokenType::CLOSE_PAREN) depth0--;
                                else if (tk.type == AssemblerTokenType::COMMA && depth0 == 0) break;
                                else if (tk.type == AssemblerTokenType::STAR) constant = false;
                                else if (tk.type == AssemblerTokenType::HEX_LITERAL && tk.value.size() >= 4 &&
                                         k == pos) constant = false;
                                else if (tk.type == AssemblerTokenType::IDENTIFIER) {
                                    Symbol* sy = resolveSymbol(tk.value, stmt->scopePrefix);
                                    if (!sy || sy->isAddress || isRelocatableSymbolIn(tk.value, stmt->scopePrefix)) constant = false;
                                }
                            }
                            if (constant) {
                                try { if (evaluateExpressionAt((int)pos, stmt->scopePrefix) < 0xFF) kind = "bp"; }
                                catch (...) {}
                            }
                        }
                        stmt->instr.callArgs.push_back(kind);
                        stmt->instr.callArgTokens.push_back((int)pos);
                        int depth = 0;
                        while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE &&
                               !(depth == 0 && peek().type == AssemblerTokenType::COMMA)) {
                            if (peek().type == AssemblerTokenType::OPEN_PAREN) depth++;
                            else if (peek().type == AssemblerTokenType::CLOSE_PAREN) depth--;
                            advance();
                        }
                    }
                    {
                        std::vector<uint8_t> d;
                        M65Emitter sizer(d, getZPStart()); sizer.setSpBase(getSpBase()); sizer.setScratchZP(getScratchZP());
                        stmt->emitFn(this, sizer, stmt.get());
                        stmt->size = (int)d.size();
                    }
                }
                else if (stmt->instr.mnemonic == "zero") {
                    stmt->type = Statement::ZERO; stmt->emitFn = AssemblerSimulatedOps::dispatch_Zero; stmt->instr.operandTokenIndex = (int)pos;
                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
                    std::vector<uint8_t> d; emitZeroCode(d, stmt->instr.operandTokenIndex, stmt->scopePrefix);
                    stmt->size = d.size();
                }
                else {
                    // the operand's text up to a ',' outside ( ) (bits(v, 4, 7), x)
                    auto operandToComma = [&]() {
                        std::string o;
                        int depth = 0;
                        while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE &&
                               !(depth == 0 && peek().type == AssemblerTokenType::COMMA)) {
                            if (peek().type == AssemblerTokenType::OPEN_PAREN) depth++;
                            else if (peek().type == AssemblerTokenType::CLOSE_PAREN && depth > 0) depth--;
                            o += advance().value;
                        }
                        return o;
                    };
                    // a quad instruction (ldq, adcq, aslq...): the book writes (zp) and [zp]
                    // for its (zp),z and [zp],z (its Q for the register is not taken:
                    // q is a label's name in programs; A or nothing)
                    const std::string& qm = stmt->instr.mnemonic;
                    bool quadInstr = qm.size() >= 3 && qm.back() == 'q' && qm != "beq" && qm != "lbeq";
                    if (match(AssemblerTokenType::HASH)) {
                        stmt->instr.operandTokenIndex = (int)pos;
                        std::string o = operandToComma();
                        stmt->instr.operand = o;
                        if (!stmt->instr.forceMode) {
                            if (stmt->instr.mnemonic == "phw") stmt->instr.mode = AddressingMode::IMMEDIATE16;
                            else stmt->instr.mode = AddressingMode::IMMEDIATE;
                        }
                    }
                    else if (match(AssemblerTokenType::OPEN_PAREN)) {
                        if (stmt->instr.forceMode && (stmt->instr.mode == AddressingMode::BASE_PAGE || stmt->instr.mode == AddressingMode::ABSOLUTE ||
                                                      stmt->instr.mode == AddressingMode::IMMEDIATE || stmt->instr.mode == AddressingMode::ACCUMULATOR ||
                                                      stmt->instr.mode == AddressingMode::STACK_RELATIVE))
                            throwAt(stmt->line, 1, "'" + stmt->instr.mnemonic + "' with a forced direct mode can't take an indirect operand; write it without the suffix ("
                                    + stmt->instr.mnemonic + " (zp),y) or use the indirect suffixes (.indy, .indz, .xind, .ind)");
                        stmt->instr.operandTokenIndex = (int)pos;
                        std::string o; while (peek().type != AssemblerTokenType::CLOSE_PAREN && peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE && peek().type != AssemblerTokenType::COMMA) o += advance().value;
                        stmt->instr.operand = o;
                        if (match(AssemblerTokenType::COMMA)) {
                            std::string r = advance().value;
                            if (r == "X" || r == "x") {
                                expect(AssemblerTokenType::CLOSE_PAREN, "Expected )");
                                if (!stmt->instr.forceMode) {
                                    try {
                                        uint32_t val = parseNumericLiteral(stmt->instr.operand);
                                        if (val > 0xFF || stmt->instr.mnemonic == "jsr" || stmt->instr.mnemonic == "jmp" || stmt->instr.mnemonic == "phw") stmt->instr.mode = AddressingMode::ABSOLUTE_X_INDIRECT;
                                        else stmt->instr.mode = AddressingMode::BASE_PAGE_X_INDIRECT;
                                    } catch(...) {
                                        // a symbol: (abs,x) only where the instruction has it (jmp, jsr)
                                        stmt->instr.mode = AssemblerOpcodeDatabase::isValidMode(stmt->instr.mnemonic, AddressingMode::ABSOLUTE_X_INDIRECT)
                                            ? AddressingMode::ABSOLUTE_X_INDIRECT : AddressingMode::BASE_PAGE_X_INDIRECT;
                                    }
                                }
                            } else if (r == "SP" || r == "sp") {
                                expect(AssemblerTokenType::CLOSE_PAREN, "Expected )"); expect(AssemblerTokenType::COMMA, "Expected ,"); advance();
                                if (!stmt->instr.forceMode) stmt->instr.mode = AddressingMode::BASE_PAGE_INDIRECT_SP_Y;
                            }
                        } else {
                            expect(AssemblerTokenType::CLOSE_PAREN, "Expected )");
                            if (match(AssemblerTokenType::COMMA)) {
                                std::string r = advance().value;
                                if (!stmt->instr.forceMode) {
                                    if (r == "Y" || r == "y") stmt->instr.mode = AddressingMode::BASE_PAGE_INDIRECT_Y;
                                    else if (r == "Z" || r == "z") stmt->instr.mode = AddressingMode::BASE_PAGE_INDIRECT_Z;
                                }
                            } else if (quadInstr) {
                                if (!stmt->instr.forceMode) stmt->instr.mode = AddressingMode::BASE_PAGE_INDIRECT_Z;
                            } else {
                                if (!stmt->instr.forceMode) {
                                    try {
                                        uint32_t val = parseNumericLiteral(stmt->instr.operand);
                                        if (val > 0xFF || stmt->instr.mnemonic == "jsr" || stmt->instr.mnemonic == "jmp" || stmt->instr.mnemonic == "phw") stmt->instr.mode = AddressingMode::ABSOLUTE_INDIRECT;
                                        else stmt->instr.mode = AddressingMode::INDIRECT;
                                    } catch(...) {
                                        // a symbol: (abs) only where the instruction has it (jmp, jsr)
                                        stmt->instr.mode = AssemblerOpcodeDatabase::isValidMode(stmt->instr.mnemonic, AddressingMode::ABSOLUTE_INDIRECT)
                                            ? AddressingMode::ABSOLUTE_INDIRECT : AddressingMode::INDIRECT;
                                    }
                                }
                            }
                        }
                    }
                    else if (match(AssemblerTokenType::OPEN_BRACKET)) {
                        if (stmt->instr.forceMode && (stmt->instr.mode == AddressingMode::BASE_PAGE || stmt->instr.mode == AddressingMode::ABSOLUTE ||
                                                      stmt->instr.mode == AddressingMode::IMMEDIATE || stmt->instr.mode == AddressingMode::ACCUMULATOR ||
                                                      stmt->instr.mode == AddressingMode::STACK_RELATIVE))
                            throwAt(stmt->line, 1, "'" + stmt->instr.mnemonic + "' with a forced direct mode can't take an indirect operand; write it without the suffix ("
                                    + stmt->instr.mnemonic + " (zp),y) or use the indirect suffixes (.indy, .indz, .xind, .ind)");
                        stmt->instr.operandTokenIndex = (int)pos;
                        std::string o; while (peek().type != AssemblerTokenType::CLOSE_BRACKET && peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE && peek().type != AssemblerTokenType::COMMA) o += advance().value;
                        stmt->instr.operand = o; expect(AssemblerTokenType::CLOSE_BRACKET, "Expected ]");
                        if (match(AssemblerTokenType::COMMA)) {
                            std::string r = advance().value;
                            if (r != "z" && r != "Z") throwAt(stmt->line, 1, "'[" + o + "]," + r + "': the flat indirect mode is [zp],z");
                        } else if (!quadInstr) {
                            throwAt(stmt->line, 1, "'[" + o + "]' needs ',z' ([zp],z)");
                        }
                        if (!stmt->instr.forceMode) stmt->instr.mode = AddressingMode::FLAT_INDIRECT_Z;
                    }
                    else if ((peek().type == AssemblerTokenType::REGISTER || peek().type == AssemblerTokenType::IDENTIFIER) &&
                             (peek().value == "A" || peek().value == "a") &&
                             (pos + 1 >= tokens.size() || tokens[pos+1].type == AssemblerTokenType::NEWLINE || tokens[pos+1].type == AssemblerTokenType::END_OF_FILE)) {
                        advance(); if (!stmt->instr.forceMode) stmt->instr.mode = AddressingMode::ACCUMULATOR;
                    }
                    else {
                        stmt->instr.operandTokenIndex = (int)pos;
                        std::string o = operandToComma();
                        stmt->instr.operand = o;
                        if (peek().type == AssemblerTokenType::COMMA) {
                            advance(); std::string r = advance().value;
                            if (stmt->instr.forceMode) {
                                // lda.abs $12,x / lda.zp $12,y: the forced size, indexed
                                bool isX = (r == "X" || r == "x"), isY = (r == "Y" || r == "y");
                                AddressingMode fm = stmt->instr.mode;
                                if (fm == AddressingMode::ABSOLUTE && (isX || isY)) stmt->instr.mode = isX ? AddressingMode::ABSOLUTE_X : AddressingMode::ABSOLUTE_Y;
                                else if (fm == AddressingMode::BASE_PAGE && (isX || isY)) stmt->instr.mode = isX ? AddressingMode::BASE_PAGE_X : AddressingMode::BASE_PAGE_Y;
                                else throwAt(stmt->line, 1, "'" + stmt->instr.mnemonic + "' with a forced addressing mode can't take ', " + r + "'");
                            } else {
                                if (r == "X" || r == "x") stmt->instr.mode = AddressingMode::ABSOLUTE_X;
                                else if (r == "Y" || r == "y") stmt->instr.mode = AddressingMode::ABSOLUTE_Y;
                                else if (r == "SP" || r == "sp") stmt->instr.mode = AddressingMode::STACK_RELATIVE;
                                else {
                                    // (only bbr/bbs take "zp, target": another instruction with
                                    // ", z" has no such mode — abs,z does not exist — and would be
                                    // assembled into the wrong bytes; ", s" is stack relative, below)
                                    if ((r == "z" || r == "Z") &&
                                        !AssemblerOpcodeDatabase::isValidMode(stmt->instr.mnemonic, AddressingMode::BASE_PAGE_RELATIVE))
                                        throwAt(stmt->line, 1, "'" + stmt->instr.mnemonic + " " + o + "," + r +
                                                "': no such addressing mode (indexed by X or Y; Z only as (zp),z or [zp],z)");
                                    // bbr/bbs zp, target: the target an expression (label+3, *+5)
                                    stmt->instr.bitBranchTokenIndex = (int)pos - 1;
                                    while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE)
                                        r += advance().value;
                                    stmt->instr.bitBranchTarget = r; stmt->instr.mode = AddressingMode::BASE_PAGE_RELATIVE;
                                }
                            }
                        } else if (!stmt->instr.forceMode && !o.empty()) {
                            try {
                                uint32_t val = parseNumericLiteral(o);
                                if (val > 0xFF || stmt->instr.mnemonic == "jsr" || stmt->instr.mnemonic == "jmp" || stmt->instr.mnemonic == "phw") stmt->instr.mode = AddressingMode::ABSOLUTE;
                                else stmt->instr.mode = AddressingMode::BASE_PAGE;
                            } catch(...) { stmt->instr.mode = AddressingMode::ABSOLUTE; }
                        }
                    }
                    // $00D0: an address written with its leading zeros (3 or more
                    // hex digits) is absolute, as in ACME; by value alone $D0 is a
                    // base-page address, which the relocated base page moves
                    if (!stmt->instr.forceMode && stmt->instr.operandTokenIndex >= 0 &&
                        stmt->instr.operandTokenIndex + 1 < (int)tokens.size() &&
                        (stmt->instr.mode == AddressingMode::BASE_PAGE || stmt->instr.mode == AddressingMode::ABSOLUTE ||
                         stmt->instr.mode == AddressingMode::BASE_PAGE_X || stmt->instr.mode == AddressingMode::ABSOLUTE_X ||
                         stmt->instr.mode == AddressingMode::BASE_PAGE_Y || stmt->instr.mode == AddressingMode::ABSOLUTE_Y)) {
                        const auto& t = tokens[stmt->instr.operandTokenIndex];
                        auto nt = tokens[stmt->instr.operandTokenIndex + 1].type;
                        bool alone = nt == AssemblerTokenType::NEWLINE || nt == AssemblerTokenType::END_OF_FILE ||
                                     nt == AssemblerTokenType::COMMA;
                        if (alone && t.type == AssemblerTokenType::HEX_LITERAL && t.value.size() >= 4 &&
                            std::stoul(t.value.substr(1), nullptr, 16) <= 0xFF &&
                            AssemblerOpcodeDatabase::isValidMode(stmt->instr.mnemonic, AddressingMode::ABSOLUTE)) {
                            AddressingMode m = stmt->instr.mode;
                            stmt->instr.mode = (m == AddressingMode::BASE_PAGE_X || m == AddressingMode::ABSOLUTE_X) ? AddressingMode::ABSOLUTE_X
                                             : (m == AddressingMode::BASE_PAGE_Y || m == AddressingMode::ABSOLUTE_Y) ? AddressingMode::ABSOLUTE_Y
                                             : AddressingMode::ABSOLUTE;
                            stmt->instr.forceMode = true;
                        }
                    }
                    if ((stmt->instr.mnemonic == "inw" || stmt->instr.mnemonic == "dew") && stmt->instr.mode == AddressingMode::STACK_RELATIVE) {
                        stmt->type = (stmt->instr.mnemonic == "inw") ? Statement::STACK_INC : Statement::STACK_DEC;
                        stmt->emitFn = AssemblerSimulatedOps::dispatch_StackIncDec;
                        stmt->size = (stmt->type == Statement::STACK_INC) ? 9 : 12;
                    } else if ((stmt->instr.mnemonic == "inc" || stmt->instr.mnemonic == "dec") && stmt->instr.mode == AddressingMode::STACK_RELATIVE) {
                        stmt->type = (stmt->instr.mnemonic == "inc") ? Statement::STACK_INC8 : Statement::STACK_DEC8;
                        stmt->emitFn = AssemblerSimulatedOps::dispatch_StackIncDec8;
                        stmt->size = 5;
                    } else if (stmt->instr.mode == AddressingMode::STACK_RELATIVE) {
                        if (stmt->instr.mnemonic == "lda") { stmt->type = Statement::LDA_STACK; stmt->emitFn = AssemblerSimulatedOps::dispatch_LDA_Stack; }
                        else if (stmt->instr.mnemonic == "sta") { stmt->type = Statement::STA_STACK; stmt->emitFn = AssemblerSimulatedOps::dispatch_STA_Stack; }
                        else if (stmt->instr.mnemonic == "ldx") { stmt->type = Statement::LDX_STACK; stmt->emitFn = AssemblerSimulatedOps::dispatch_LDX_Stack; }
                        else if (stmt->instr.mnemonic == "ldy") { stmt->type = Statement::LDY_STACK; stmt->emitFn = AssemblerSimulatedOps::dispatch_LDY_Stack; }
                        else if (stmt->instr.mnemonic == "ldz") { stmt->type = Statement::LDZ_STACK; stmt->emitFn = AssemblerSimulatedOps::dispatch_LDZ_Stack; }
                        else if (stmt->instr.mnemonic == "stx") { stmt->type = Statement::STX_STACK; stmt->emitFn = AssemblerSimulatedOps::dispatch_STX_Stack; }
                        else if (stmt->instr.mnemonic == "sty") { stmt->type = Statement::STY_STACK; stmt->emitFn = AssemblerSimulatedOps::dispatch_STY_Stack; }
                        else if (stmt->instr.mnemonic == "stz") { stmt->type = Statement::STZ_STACK; stmt->emitFn = AssemblerSimulatedOps::dispatch_STZ_Stack; }
                    }

                    if (stmt->type != Statement::INSTRUCTION) {
                        // Already handled
                    } else if (stmt->instr.mnemonic == "phw" && stmt->instr.mode == AddressingMode::STACK_RELATIVE) {
                        stmt->type = Statement::PHW_STACK; stmt->emitFn = AssemblerSimulatedOps::dispatch_PHWStack;
                        std::vector<uint8_t> d; emitPHWStackCode(d, stmt->instr.operandTokenIndex, stmt->scopePrefix);
                        stmt->size = d.size();
                    } else {
                        stmt->size = calculateInstructionSize(stmt->instr, pc, stmt->scopePrefix, stmt.get());
                    }
                }
            }
          } catch (const std::exception& ex) {
            int errLine = stmt->line;
            // (a message already located, a diagnostic with its source line,
            // is kept as it is: it was wrapped in a second one, #730)
            std::string what = ex.what();
            std::string firstLine = what.substr(0, what.find('\n'));
            if (firstLine.find(": error: ") != std::string::npos || firstLine.find(": warning: ") != std::string::npos)
                errors.push_back(what);
            else
                errors.push_back(formatDiagnostic(stmtFile(*stmt), errLine, 1, Severity::Error,
                    "Error parsing instruction '" + stmt->instr.mnemonic + "': " + what));
            while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
            continue;
          }
        }
        else if (stmt->label.empty()) {
            std::string badToken = peek().value;
            int badLine = peek().line;
            errors.push_back(formatDiagnostic(stmtFile(*stmt), badLine, 1, Severity::Error,
                "Unknown instruction '" + badToken + "'"));
            while (peek().type != AssemblerTokenType::NEWLINE && peek().type != AssemblerTokenType::END_OF_FILE) advance();
            continue;
        }
        pc += stmt->size;
        statements.push_back(std::move(stmt));
    }

    if (currentProc) {
        addError(formatDiagnostic("(assembler)", 0, 1, Severity::Error,
            "unclosed 'proc " + currentProc->name + "' at end of file"));
    }
    // A symbol both .extern and defined here (a label) is the definition, as
    // in C (extern int x; int x;): not an import (cc45's __jsr declares its
    // target extern; the routine may be in the same file's asm)
    if (!externSymbols.empty()) {
        std::set<std::string> labels;
        for (const auto& s : statements)
            if (!s->label.empty()) labels.insert(s->label);
        std::vector<std::string> kept;
        for (const auto& e : externSymbols)
            if (!labels.count(e)) kept.push_back(e);
        if (kept.size() != externSymbols.size()) {
            externSymbols = kept;
            externIndex.clear();
            for (uint32_t i = 0; i < externSymbols.size(); i++) externIndex[externSymbols[i]] = i;
        }
    }
    // .align in an object's text, data or bss: ln45 places an object's part
    // of a segment on a boundary only for the weak absolute
    // cc45.align.<segment> (lib45.md), which cc45 exports for _Alignas;
    // exported here for .align too, the largest per segment (#373)
    std::map<std::string, uint32_t> aligns;
    for (const auto& s : statements) {
        if (s->type != Statement::DIRECTIVE || (s->dir.name != "align" && s->dir.name != "balign") ||
            s->dir.arguments.empty())
            continue;
        const std::string& seg = s->segmentName;
        std::string key = seg == "data" ? "data" : seg == "bss" ? "bss"
                        : (seg == "code" || seg == "text" || seg == "init" || seg == "default") ? "text" : "";
        if (key.empty()) continue;   // zp, and the far / bank sub-segments (placed on their own)
        uint32_t a = 0;
        try { a = parseNumericLiteral(s->dir.arguments[0]); } catch (...) { continue; }
        if (a > aligns[key]) aligns[key] = a;
    }
    for (const auto& [key, a] : aligns) {
        if (a < 2) continue;
        std::string name = "cc45.align." + key;
        auto it = symbolTable.find(name);
        if (it != symbolTable.end()) {
            if (it->second.value < a) it->second.value = it->second.initialValue = a;
            continue;
        }
        symbolTable[name] = {a, false, 2, false, false, a, false, 0, false, 0, ""};
        globalSymbols.insert(name);
        weakSymbols.insert(name);
    }
}


void AssemblerParser::emitASWCode(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitASWCode(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitROWCode(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitROWCode(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitLSL16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitLSL16Code(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitLSR16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitLSR16Code(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitROL16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitROL16Code(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitROR16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitROR16Code(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitASR16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitASR16Code(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitSXT8Code(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitSXT8Code(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitSXT16Code(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitSXT16Code(this, e, tokenIndex, scopePrefix);
}

void AssemblerParser::emitAddSub32Code(std::vector<uint8_t>& binary, bool isAdd, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitAddSub32Code(this, e, isAdd, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitBitwise32Code(std::vector<uint8_t>& binary, const std::string& mnemonic, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitBitwise32Code(this, e, mnemonic, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitCMP32Code(std::vector<uint8_t>& binary, const std::string& src1, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitCMP32Code(this, e, src1, tokenIndex, scopePrefix);
}

void AssemblerParser::emitCMP_S32Code(std::vector<uint8_t>& binary, const std::string& src1, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitCMP_S32Code(this, e, src1, tokenIndex, scopePrefix);
}

void AssemblerParser::emitNegNot32Code(std::vector<uint8_t>& binary, bool isNeg, const std::string& operand, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitNegNot32Code(this, e, isNeg, operand, tokenIndex, scopePrefix);
}

void AssemblerParser::emitABS32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitABS32Code(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitLSL32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitLSL32Code(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitLSR32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitLSR32Code(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitROL32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitROL32Code(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitROR32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitROR32Code(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitASR32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitASR32Code(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitPushPopCode(std::vector<uint8_t>& binary, bool isPush, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary); e.setSpBase(getSpBase());
    std::string reg = tokens[tokenIndex].value;
    if (tokens[tokenIndex].type == AssemblerTokenType::REGISTER) reg = "." + reg;
    AssemblerSimulatedOps::emitPushPopCode(this, e, isPush, reg, tokenIndex, scopePrefix);
}

void AssemblerParser::emitMulS16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitMulS16Code(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitMulS32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitSignedMathOp32(this, e, 0, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitDivS16Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitDivS16Code(this, e, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitDivS32Code(std::vector<uint8_t>& binary, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitSignedMathOp32(this, e, 1, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitMod16Code(std::vector<uint8_t>& binary, bool isSigned, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitMod16Code(this, e, isSigned, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitMod32Code(std::vector<uint8_t>& binary, bool isSigned, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase());
    AssemblerSimulatedOps::emitMod32Code(this, e, isSigned, dest, tokenIndex, scopePrefix);
}

void AssemblerParser::emitLDA_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase()); e.setFramePointerZP(framePointerZP); e.setSACMode(sacMode);
    AssemblerSimulatedOps::emitLDA_FPCode(this, e, tokenIndex, scopePrefix);
}
void AssemblerParser::emitSTA_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase()); e.setFramePointerZP(framePointerZP); e.setSACMode(sacMode);
    AssemblerSimulatedOps::emitSTA_FPCode(this, e, tokenIndex, scopePrefix);
}
void AssemblerParser::emitLDAX_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase()); e.setFramePointerZP(framePointerZP); e.setSACMode(sacMode);
    AssemblerSimulatedOps::emitLDAX_FPCode(this, e, tokenIndex, scopePrefix);
}
void AssemblerParser::emitSTAX_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase()); e.setFramePointerZP(framePointerZP); e.setSACMode(sacMode);
    AssemblerSimulatedOps::emitSTAX_FPCode(this, e, tokenIndex, scopePrefix);
}
void AssemblerParser::emitLDAY_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase()); e.setFramePointerZP(framePointerZP); e.setSACMode(sacMode);
    AssemblerSimulatedOps::emitLDAY_FPCode(this, e, tokenIndex, scopePrefix);
}
void AssemblerParser::emitSTAY_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase()); e.setFramePointerZP(framePointerZP); e.setSACMode(sacMode);
    AssemblerSimulatedOps::emitSTAY_FPCode(this, e, tokenIndex, scopePrefix);
}
void AssemblerParser::emitLDAZ_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase()); e.setFramePointerZP(framePointerZP); e.setSACMode(sacMode);
    AssemblerSimulatedOps::emitLDAZ_FPCode(this, e, tokenIndex, scopePrefix);
}
void AssemblerParser::emitSTAZ_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase()); e.setFramePointerZP(framePointerZP); e.setSACMode(sacMode);
    AssemblerSimulatedOps::emitSTAZ_FPCode(this, e, tokenIndex, scopePrefix);
}
void AssemblerParser::emitLDAXYZ_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase()); e.setFramePointerZP(framePointerZP); e.setSACMode(sacMode);
    AssemblerSimulatedOps::emitLDAXYZ_FPCode(this, e, tokenIndex, scopePrefix);
}
void AssemblerParser::emitSTAXYZ_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase()); e.setFramePointerZP(framePointerZP); e.setSACMode(sacMode);
    AssemblerSimulatedOps::emitSTAXYZ_FPCode(this, e, tokenIndex, scopePrefix);
}
void AssemblerParser::emitLEAX_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase()); e.setFramePointerZP(framePointerZP); e.setSACMode(sacMode);
    AssemblerSimulatedOps::emitLEAX_FPCode(this, e, tokenIndex, scopePrefix);
}
void AssemblerParser::emitMOVE_FPCode(std::vector<uint8_t>& binary, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase()); e.setFramePointerZP(framePointerZP); e.setSACMode(sacMode);
    AssemblerSimulatedOps::emitMOVE_FPCode(this, e, tokenIndex, scopePrefix);
}
void AssemblerParser::emitBFExtCode(std::vector<uint8_t>& binary, bool is16, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase()); e.setScratchZP(getScratchZP());
    AssemblerSimulatedOps::emitBFExtCode(this, e, is16, tokenIndex, scopePrefix);
}
void AssemblerParser::emitBFInsCode(std::vector<uint8_t>& binary, bool is16, int mode, int tokenIndex, const std::string& scopePrefix) {
    M65Emitter e(binary, getZPStart()); e.setSpBase(getSpBase()); e.setScratchZP(getScratchZP());
    AssemblerSimulatedOps::emitBFInsCode(this, e, is16, mode, tokenIndex, scopePrefix);
}

int AssemblerParser::calculateInstructionSize(const Instruction& instr, uint32_t currentAddr, const std::string& scopePrefix, const Statement* stmt) {
    if (instr.mnemonic == "proc") return 0;
    if (instr.mnemonic == "endproc") return 1; // always plain RTS
    if (instr.mnemonic == "push" || instr.mnemonic == "pop") {
        return AssemblerSimulatedOps::getPushPopSize(this, instr.mnemonic == "push", instr.operand, instr.operandTokenIndex, scopePrefix);
    }

    // Calculate size for simulated ops (ldax.fp, stax.fp, leax.fp, move.fp, etc.)
    // Use the same emitFn dispatch as pass1 to get accurate sizes
    if (stmt && stmt->emitFn) {
        std::vector<uint8_t> d;
        M65Emitter sizer(d, getZPStart()); sizer.setSpBase(getSpBase()); sizer.setScratchZP(getScratchZP());
        sizer.setFramePointerZP(framePointerZP);  // Important: use current frame pointer state!
        resolveExprOperand(const_cast<Statement*>(stmt));
        stmt->emitFn(this, sizer, const_cast<Statement*>(stmt));
        return (int)d.size();
    }

    AddressingMode resolvedMode = instr.mode;
    
    // Auto-promote BASE_PAGE to ABSOLUTE if it doesn't fit in 8 bits.
    // Or promote identifiers if they don't have a fixed mode.
    if (!instr.forceMode && instr.operandTokenIndex != -1 && (instr.mode == AddressingMode::BASE_PAGE || instr.mode == AddressingMode::ABSOLUTE || 
        instr.mode == AddressingMode::BASE_PAGE_X || instr.mode == AddressingMode::ABSOLUTE_X ||
        instr.mode == AddressingMode::BASE_PAGE_Y || instr.mode == AddressingMode::ABSOLUTE_Y)) {
        
        try {
            uint32_t val = evaluateExpressionAt(instr.operandTokenIndex, scopePrefix);
            bool fitsIn8 = (val <= 0xFF);
            bool forceAbs = (instr.mnemonic == "jsr" || instr.mnemonic == "jmp");

            // If the operand's primary symbol is in a relocatable segment (BSS, extern),
            // its address is not yet known — force absolute addressing to be safe.
            if (fitsIn8 && !forceAbs && instr.operandTokenIndex < (int)tokens.size() &&
                tokens[instr.operandTokenIndex].type == AssemblerTokenType::IDENTIFIER) {
                std::string symName = scopePrefix + tokens[instr.operandTokenIndex].value;
                // Try scoped name first, then bare name
                if (!symbolTable.count(symName)) symName = tokens[instr.operandTokenIndex].value;
                // (a "zp" segment label is a base-page address, relocated in the base page)
                // (an @label after a plain label outside a proc is "label:@name":
                // resolved as the operand is, #369)
                if ((isRelocatableSymbol(symName) ||
                     isRelocatableSymbolIn(tokens[instr.operandTokenIndex].value, scopePrefix)) &&
                    !isZpSegmentSymbolIn(tokens[instr.operandTokenIndex].value, scopePrefix)) forceAbs = true;
            } else if (fitsIn8 && !forceAbs && operandNamesRelocatable(instr.operandTokenIndex, scopePrefix))
                forceAbs = true;   // (3+lbl: absolute too, with its relocation, #635)

            // A zero-page operand on an instruction without the matching
            // base-page mode (LDZ, LDA zp,Y, ...) is assembled as absolute
            // $00xx, which ignores the base page register (B).
            auto warnNoBP = [&](const char* idx) {
                // (a forward reference evaluates to 0 until it is defined)
                // (a .zpsym variable's operand is relocated to its full address)
                // (the 6502 has no base page register)
                if (cpu6502 || !fitsIn8 || forceAbs || zpSymAt(val) ||
                    !exprSymbolsDefined(instr.operandTokenIndex, scopePrefix) ||
                    !zpYWarned_.insert(instr.operandTokenIndex).second) return;
                const auto& tok = tokens[instr.operandTokenIndex];
                char buf[192];
                std::snprintf(buf, sizeof(buf),
                    "'%s $%02X%s' has no base-page mode: assembled as absolute $00%02X%s, "
                    "which ignores the base page register",
                    instr.mnemonic.c_str(), val, idx, val, idx);
                if (lintMode) lintNotes.push_back({"mega65-no-bp-mode", tokenFile(tok), tok.line, tok.column, buf});
                else addWarning(formatDiagnostic(tokenFile(tok), tok.line, tok.column, Severity::Warning, buf));
            };
            if (instr.mode == AddressingMode::BASE_PAGE || instr.mode == AddressingMode::ABSOLUTE) {
                bool supportsBP = AssemblerOpcodeDatabase::isValidMode(instr.mnemonic, AddressingMode::BASE_PAGE);
                resolvedMode = (fitsIn8 && !forceAbs && supportsBP) ? AddressingMode::BASE_PAGE : AddressingMode::ABSOLUTE;
                if (!supportsBP && AssemblerOpcodeDatabase::isValidMode(instr.mnemonic, AddressingMode::ABSOLUTE)) warnNoBP("");
            } else if (instr.mode == AddressingMode::BASE_PAGE_X || instr.mode == AddressingMode::ABSOLUTE_X) {
                bool supportsBPX = AssemblerOpcodeDatabase::isValidMode(instr.mnemonic, AddressingMode::BASE_PAGE_X);
                resolvedMode = (fitsIn8 && !forceAbs && supportsBPX) ? AddressingMode::BASE_PAGE_X : AddressingMode::ABSOLUTE_X;
                if (!supportsBPX) warnNoBP(",x");
            } else if (instr.mode == AddressingMode::BASE_PAGE_Y || instr.mode == AddressingMode::ABSOLUTE_Y) {
                bool supportsBPY = AssemblerOpcodeDatabase::isValidMode(instr.mnemonic, AddressingMode::BASE_PAGE_Y);
                resolvedMode = (fitsIn8 && !forceAbs && supportsBPY) ? AddressingMode::BASE_PAGE_Y : AddressingMode::ABSOLUTE_Y;
                if (!supportsBPY) warnNoBP(",y");
            }
        } catch(...) {
            // If we can't evaluate yet, assume ABSOLUTE to be safe
            if (instr.mode == AddressingMode::BASE_PAGE) resolvedMode = AddressingMode::ABSOLUTE;
            else if (instr.mode == AddressingMode::BASE_PAGE_X) resolvedMode = AddressingMode::ABSOLUTE_X;
            else if (instr.mode == AddressingMode::BASE_PAGE_Y) resolvedMode = AddressingMode::ABSOLUTE_Y;
        }
    }

    // JMP / JSR through a pointer, (a) and (a,x): the pointer is read at an
    // absolute address, so one in page 0 written $xx ignores the base page
    // register as LDZ $xx does (#714; $00xx, four digits, is absolute on purpose)
    if ((instr.mnemonic == "jmp" || instr.mnemonic == "jsr") && instr.operandTokenIndex >= 0 &&
        (instr.mode == AddressingMode::INDIRECT || instr.mode == AddressingMode::ABSOLUTE_INDIRECT ||
         instr.mode == AddressingMode::BASE_PAGE_X_INDIRECT || instr.mode == AddressingMode::ABSOLUTE_X_INDIRECT)) {
        int ti = instr.operandTokenIndex;
        while (ti < (int)tokens.size() && tokens[ti].type == AssemblerTokenType::OPEN_PAREN) ti++;
        bool xIdx = instr.mode == AddressingMode::BASE_PAGE_X_INDIRECT || instr.mode == AddressingMode::ABSOLUTE_X_INDIRECT;
        bool explicitAbs = ti < (int)tokens.size() && tokens[ti].type == AssemblerTokenType::HEX_LITERAL &&
                           tokens[ti].value.size() >= 4;
        if (ti < (int)tokens.size() && !explicitAbs && !zpYWarned_.count(ti)) {
            try {
                uint32_t val = evaluateExpressionAt(ti, scopePrefix);
                bool reloc = operandNamesRelocatable(ti, scopePrefix);
                if (!reloc && tokens[ti].type == AssemblerTokenType::IDENTIFIER) {
                    std::string symName = scopePrefix + tokens[ti].value;
                    if (!symbolTable.count(symName)) symName = tokens[ti].value;
                    reloc = isRelocatableSymbol(symName) || isRelocatableSymbolIn(tokens[ti].value, scopePrefix);
                }
                if (!cpu6502 && val <= 0xFF && !reloc && !zpSymAt(val) && exprSymbolsDefined(ti, scopePrefix)) {
                    zpYWarned_.insert(ti);
                    const auto& tok = tokens[ti];
                    char buf[192];
                    std::snprintf(buf, sizeof(buf),
                        "'%s ($%02X%s)' has no base-page mode: its pointer is read at absolute $00%02X, "
                        "which ignores the base page register",
                        instr.mnemonic.c_str(), val, xIdx ? ",x" : "", val);
                    if (lintMode) lintNotes.push_back({"mega65-no-bp-mode", tokenFile(tok), tok.line, tok.column, buf});
                    else addWarning(formatDiagnostic(tokenFile(tok), tok.line, tok.column, Severity::Warning, buf));
                }
            } catch (...) {}
        }
    }

    int size = 1;
    bool isQuad = (instr.mnemonic.size() > 1 && instr.mnemonic.back() == 'q' && instr.mnemonic != "beq" && instr.mnemonic != "bne" && instr.mnemonic != "bra" && instr.mnemonic != "bsr");

    if (isQuad) size += 2;
    if (resolvedMode == AddressingMode::FLAT_INDIRECT_Z) size += 1;

    if (instr.mnemonic == "beq" || instr.mnemonic == "bne" || instr.mnemonic == "bra" || instr.mnemonic == "bcc" || instr.mnemonic == "bcs" || instr.mnemonic == "bpl" || instr.mnemonic == "bmi" || instr.mnemonic == "bvc" || instr.mnemonic == "bvs") {
        try {
            uint32_t target;
            if (instr.operandTokenIndex >= 0) {
                target = evaluateExpressionAt(instr.operandTokenIndex, scopePrefix);
            } else if (!instr.operand.empty() && symbolTable.count(instr.operand)) {
                target = symbolTable.at(instr.operand).value;
            } else {
                return 3; // Can't resolve yet — assume worst case (16-bit relative)
            }
            int32_t diff = (int32_t)target - (int32_t)(currentAddr + 2);
            if (diff >= -128 && diff <= 127) return 2;
            // a forward target measured while this branch is 16-bit is a byte
            // nearer once it is not: an offset of 127 fits (both sizes hold
            // then, and the long one was kept: bra/bvs +127 grew to 16 bits,
            // an error with --cpu 6502)
            if (stmt && stmt->size == 3 && diff == 128) return 2;
        } catch (...) {}
        return 3;
    }

    // bbs / bbr: an 8-bit offset only (no 16-bit form): out of range, the
    // opposite test over a 16-bit bra (6 bytes, #948)
    if (resolvedMode == AddressingMode::BASE_PAGE_RELATIVE && !instr.bitBranchTarget.empty()) {
        uint32_t t = 0;
        try {
            if (!bitBranchTargetValue(instr.bitBranchTarget, scopePrefix, t, instr.bitBranchTokenIndex)) return 6;
        } catch (...) { return 6; }
        int32_t diff = (int32_t)t - (int32_t)(currentAddr + 3);
        if (diff >= -128 && diff <= 127) return 3;
        // (a forward target measured while this one is 6 bytes is 3 nearer
        // once it is not)
        if (stmt && stmt->size == 6 && diff >= 128 && diff <= 130) return 3;
        return 6;
    }

    if (instr.mnemonic == "bsr") return 3;

    if (instr.mnemonic == "rtn") {
        // rtn #0 optimizes to just RTS (1 byte); rtn #N is RTS + immediate (2 bytes);
        // a bare rtn is rtn #0 (the generator writes RTS: sized 2, it left a
        // stray $00 before whatever followed)
        if (instr.operand.empty()) return 1;
        {
            Symbol* sym = resolveSymbol(instr.operand, scopePrefix);
            uint32_t v = 0;
            if (sym) {
                v = sym->value;
            } else {
                // A number or expression ($12, %10, 2*4): as the generator
                // evaluates it (std::stoul took only decimal: rtn #$12 failed)
                try {
                    v = instr.operandTokenIndex != -1
                        ? evaluateExpressionAt(instr.operandTokenIndex, scopePrefix)
                        : (uint32_t)std::stoul(instr.operand);
                } catch (...) {
                    errorAtStmt(stmt, "RTN instruction: undefined operand '" + instr.operand +
                        "' (not a symbol or numeric literal)");
                    return 2; // Conservative: assume non-zero operand
                }
            }
            if (v == 0) return 1;
        }
        return 2;
    }

    switch (resolvedMode) {
        case AddressingMode::IMPLIED: case AddressingMode::ACCUMULATOR: return size;
        case AddressingMode::IMMEDIATE: case AddressingMode::BASE_PAGE: case AddressingMode::BASE_PAGE_X: case AddressingMode::BASE_PAGE_Y: case AddressingMode::INDIRECT: case AddressingMode::BASE_PAGE_X_INDIRECT: case AddressingMode::BASE_PAGE_INDIRECT_Y: case AddressingMode::BASE_PAGE_INDIRECT_Z: case AddressingMode::BASE_PAGE_INDIRECT_SP_Y: case AddressingMode::STACK_RELATIVE: return size + 1;
        case AddressingMode::ABSOLUTE: case AddressingMode::ABSOLUTE_X: case AddressingMode::ABSOLUTE_Y: case AddressingMode::ABSOLUTE_INDIRECT: case AddressingMode::ABSOLUTE_X_INDIRECT: case AddressingMode::IMMEDIATE16: return size + 2;
        case AddressingMode::BASE_PAGE_RELATIVE: return size + 2;
        case AddressingMode::FLAT_INDIRECT_Z: return size + 1;
        default: return size + 2;
    }
}

// The directives ca45 knows (doc/bin/ca45.md); any other ".name" is ignored
// with a warning, once per name and line
void AssemblerParser::warnUnknownDirective(const AssemblerToken& tok) {
    static const std::set<std::string> known = {
        "align", "array", "array_dims", "ascii", "assert", "balign", "basicUpstart", "bpbyte", "bpindex", "bpreserve", "bptop", "bss", "byte", "cleanup", "code", "const",
        "cpu", "data", "div1_fix", "dword", "endrepeat", "extern", "field_class", "field_count", "fill", "fillto",
        "fixed_prefix_size", "flag_clobbers", "float", "frame_size", "zar", "frameptr_zp", "func_flags", "function_sections",
        "keep", "linkif", "endlinkif", "loop", "loop_vars", "nosplit", "opt", "overlay", "ref", "split", "budget", "endbudget", "loopbound",
        "dbg_type", "dbg_var", "global", "import", "incbin", "init", "loc", "local", "long", "noopt_start", "noopt_end", "org",
        "param_const", "param_sizes", "reg_clobbers", "repeat", "res", "sac", "screencode", "segment",
        "segmentOrder", "space", "text", "var", "var_field_array", "vtable_entry", "weak", "word", "zp", "zp_clobbers", "zpsym",
        "zp_release", "zp_uses"};
    // Known, but with no effect (#635): .init and .zp do not switch segment;
    // the striped-array metadata of an unfinished optimiser pass is emitted
    // by nothing and changes nothing
    static const std::set<std::string> ignored = {"init", "zp", "array_dims", "field_class", "field_count",
                                                  "fixed_prefix_size", "var_field_array"};
    if (ignored.count(tok.value)) {
        if (!warnedDirectives_.insert(tok.value + ":" + std::to_string(tok.line)).second) return;
        std::string msg = "'." + tok.value + "' is accepted and ignored";
        if (tok.value == "init" || tok.value == "zp") msg += " (it does not switch segment: use .segment \"" + tok.value + "\")";
        else msg += " (metadata no pass uses)";
        addWarning(formatDiagnostic(tokenFile(tok), tok.line, tok.column, Severity::Warning, msg));
        return;
    }
    if (known.count(tok.value)) return;
    if (!warnedDirectives_.insert(tok.value + ":" + std::to_string(tok.line)).second) return;
    std::string lower = tok.value;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    // an .include the preprocessor did not take (after a label, not lower
    // case): an error, as leaving the file's code out would be (#382)
    if (lower == "include") {
        addError(formatDiagnostic(tokenFile(tok), tok.line, tok.column, Severity::Error,
            tok.value == "include" ? "'.include \"file\"' must start its line (a label goes on a line of its own)"
                                   : "directives are lower case: '.include'"));
        return;
    }
    std::string msg = "unknown directive '." + tok.value + "' is ignored";
    if (lower != tok.value && known.count(lower)) msg += " (directives are lower case: '." + lower + "')";
    else if (tok.value == "if" || tok.value == "ifdef" || tok.value == "ifndef" || tok.value == "else" ||
             tok.value == "endif")
        msg += " (ca45 has no conditional assembly)";
    else if (tok.value == "asciiz") msg += " (use .ascii \"...\" and .byte $00)";
    addWarning(formatDiagnostic(tokenFile(tok), tok.line, tok.column, Severity::Warning, msg));
}

int AssemblerParser::calculateDirectiveSize(const Directive& dir, uint32_t currentAddr, const Statement* stmt) {
    if (dir.name == "byte") return (int)dir.arguments.size();
    if (dir.name == "pad") return (int)dir.arguments.size();   // (__budget exact's, #773)
    if (dir.name == "bpbyte") return 1;
    if (dir.name == "word") return (int)dir.arguments.size() * 2;
    if (dir.name == "dword" || dir.name == "long") return (int)dir.arguments.size() * 4;
    if (dir.name == "float") return (int)dir.arguments.size() * 5;
    if (dir.name == "text" || dir.name == "ascii" || dir.name == "screencode") {
        if (dir.arguments.empty()) {
            if (stmt) {
                addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                    "Directive ." + dir.name + " requires string argument"));
            } else {
                addError("Directive ." + dir.name + " requires string argument");
            }
            return 0;
        }
        bool isString = dir.tokenIndex < 0 || dir.tokenIndex >= (int)tokens.size() ||
                        tokens[dir.tokenIndex].type == AssemblerTokenType::STRING_LITERAL;
        if (!isString || dir.arguments.size() != 1) {
            std::string msg = "Directive ." + dir.name + " takes a single string argument"
                              " (escape quotes inside it as \\\")";
            if (stmt) addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error, msg));
            else addError(msg);
            return 0;
        }
        return asmstr::byteLength(dir.arguments[0]);
    }
    if (dir.name == "res" || dir.name == "fill" || dir.name == "space") {
        if (dir.arguments.empty()) {
            if (stmt) {
                addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                    "Directive ." + dir.name + " requires size argument"));
            } else {
                addError("Directive ." + dir.name + " requires size argument");
            }
            return 0;
        }
        try {
            return (int)evaluateExpressionAt(dir.tokenIndex, "");
        } catch (const std::exception& e) {
            if (stmt) {
                addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                    "Directive ." + dir.name + ": failed to evaluate size: " + std::string(e.what())));
            } else {
                addError("Directive ." + dir.name + ": failed to evaluate size: " + std::string(e.what()));
            }
            return 0;
        }
    }
    if (dir.name == "array") {
        if (dir.arguments.empty()) {
            if (stmt) {
                addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                    "Directive .array requires size argument"));
            } else {
                addError("Directive .array requires size argument");
            }
            return 0;
        }
        try {
            return (int)parseNumericLiteral(dir.arguments[0]);
        } catch (const std::exception& e) {
            if (stmt) {
                addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                    "Directive .array: failed to parse size: " + std::string(e.what())));
            } else {
                addError("Directive .array: failed to parse size: " + std::string(e.what()));
            }
            return 0;
        }
    }
    if (dir.name == "align" || dir.name == "balign") {
        if (dir.arguments.empty()) {
            if (stmt) {
                addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                    "Directive ." + dir.name + " requires alignment argument"));
            } else {
                addError("Directive ." + dir.name + " requires alignment argument");
            }
            return 0;
        }
        try {
            uint32_t align = parseNumericLiteral(dir.arguments[0]);
            if (align == 0) {
                if (stmt) {
                    addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                        "Directive ." + dir.name + ": alignment must be non-zero"));
                } else {
                    addError("Directive ." + dir.name + ": alignment must be non-zero");
                }
                return 0;
            }
            return (align - (currentAddr % align)) % align;
        } catch (const std::exception& e) {
            if (stmt) {
                addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                    "Directive ." + dir.name + ": failed to parse alignment: " + std::string(e.what())));
            } else {
                addError("Directive ." + dir.name + ": failed to parse alignment: " + std::string(e.what()));
            }
            return 0;
        }
    }
    if (dir.name == "fillto") {
        auto hex4 = [](uint32_t v) { char b[16]; snprintf(b, sizeof b, "%04X", (unsigned)v); return std::string(b); };
        if (dir.arguments.empty()) {
            if (stmt) {
                addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                    "Directive .fillto requires target address argument"));
            } else {
                addError("Directive .fillto requires target address argument");
            }
            return 0;
        }
        try {
            uint32_t target = evaluateExpressionAt(dir.tokenIndex, "");
            if (target < currentAddr) {
                if (stmt) {
                    addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                        "Directive .fillto: target address $" + hex4(target) +
                        " is before current PC $" + hex4(currentAddr)));
                } else {
                    addError("Directive .fillto: target address $" + hex4(target) +
                        " is before current PC $" + hex4(currentAddr));
                }
                return 0;
            }
            return (int)(target - currentAddr);
        } catch (const std::exception& e) {
            if (stmt) {
                addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                    "Directive .fillto: failed to evaluate target address: " + std::string(e.what())));
            } else {
                addError("Directive .fillto: failed to evaluate target address: " + std::string(e.what()));
            }
            return 0;
        }
    }
    if (dir.name == "import" || dir.name == "incbin") {
        if (dir.arguments.empty()) {
            if (stmt) {
                addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                    "Directive ." + dir.name + " requires filename argument"));
            } else {
                addError("Directive ." + dir.name + " requires filename argument");
            }
            return 0;
        }
        std::string filename;
        if (dir.name == "import") {
            if (dir.arguments.size() < 2 || dir.arguments[0] != "binary") {
                if (stmt) {
                    addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                        "Directive .import requires 'binary' keyword: .import binary \"filename\""));
                } else {
                    addError("Directive .import requires 'binary' keyword: .import binary \"filename\"");
                }
                return 0;
            }
            filename = dir.arguments[1];
        } else {
            filename = dir.arguments[0];
        }
        // Remove quotes if present
        if (filename.size() >= 2 && filename.front() == '"' && filename.back() == '"') {
            filename = filename.substr(1, filename.size() - 2);
        }
        std::ifstream file(filename, std::ios::binary | std::ios::ate);
        if (!file) {
            if (stmt) {
                addError(formatDiagnostic(stmtFile(*stmt), stmt->line, 1, Severity::Error,
                    "Directive ." + dir.name + ": cannot open binary file '" + filename + "'"));
            } else {
                addError("Directive ." + dir.name + ": cannot open binary file '" + filename + "'");
            }
            return 0;
        }
        binaryFiles.push_back(filename);   // (-MD)
        return (int)file.tellg();
    }
    return 0;
}

std::vector<uint8_t> AssemblerParser::pass2(bool isPrg) {
    isPass1_ = false;
    // --target=c64: the simulated instructions' expansions in the 6502's
    // instructions (M65Emitter), for this pass and the output
    struct Lower6502Scope {
        bool saved;
        explicit Lower6502Scope(bool on) : saved(M65Emitter::lower6502) { M65Emitter::lower6502 = on; }
        ~Lower6502Scope() { M65Emitter::lower6502 = saved; }
    } lowerScope(cpu6502 && lower6502_);
    // .cpu 6502: none of the optimizer's rewrites to 45GS02 instructions (#384):
    // JSR -> BSR, JMP -> BRA, SeqExtract's BSR routines, quad moves
    if (cpu6502) {
        optFlags.jsrRelocate = false;
        optFlags.jmpBra = false;
        optFlags.seqExtract = false;
        optFlags.quadMove = false;
    }
    bool overallChanged;
    int pass2Iterations = 0;
    const int maxPass2Iterations = 100;
    do {
        if (++pass2Iterations > maxPass2Iterations) {
            errors.push_back("Error: pass2 failed to converge after " + std::to_string(maxPass2Iterations) + " iterations (possible duplicate labels or size oscillation)");
            // (ca45's command line never printed the error: the output is the
            // last iteration's. A warning, so a file that does not settle is
            // seen, not only slow, #946)
            addWarning(currentSourceFile_ + ": warning: pass 2 did not settle in " + std::to_string(maxPass2Iterations) +
                       " iterations (an address, a size or the optimizer's work still changing); the output is the last one's");
            break;
        }
        overallChanged = false;
        lineMap_.clear();  // rebuild each iteration; final iteration's map is kept
        std::vector<std::pair<std::string, int>> pendingLocs;   // .loc lines not yet at an instruction
        bool optimizerMadeChanges = skipOptimize ? false : optimize();
        if (optimizerMadeChanges) overallChanged = true;
        // --target=c64: what is 45GS02 code lowered (also what the optimizer made)
        if (lower6502()) overallChanged = true;
        std::deque<std::unique_ptr<Statement>> newStatements;
        for (auto& s : statements) {
            if (!s->deleted) newStatements.push_back(std::move(s));
            else overallChanged = true;
        }
        statements = std::move(newStatements);
        std::map<std::string, uint32_t> savedVariableValues;
        for (const auto& [name, symbol] : symbolTable) {
            if (symbol.isVariable) savedVariableValues[name] = symbol.value;
        }
        // Reset variables to initial values before each pass2 iteration
        for (auto& [name, symbol] : symbolTable) if (symbol.isVariable) symbol.value = symbol.initialValue;
        moveDmaFirstCopyAddr_ = 0xFFFFFFFF;
        moveDmaListAddr_      = 0xFFFFFFFF;
        fillDmaFirstFillAddr_ = 0xFFFFFFFF;
        fillDmaListAddr_      = 0xFFFFFFFF;

        bool addressRecalculationMadeChanges = false;
        std::map<std::string, uint32_t> pass2PCs;
        for (auto const& [name, seg] : segments) {
            pass2PCs[name] = 0xFFFFFFFF; // sentinel = never visited
            seg->startAddress = 0xFFFFFFFF; // reset for recalculation
        }
        // isDeadCode: after an RTS/RTI with no label since, code is left out
        // (an optimization: not at -O0 or in .noopt, and -Roptimizer reports it,
        // #365); afterReturn: the same position for endproc, whose RTS is never needed then
        std::string activeSegment = "default"; uint32_t cP = 0; bool isDeadCode = false, afterReturn = false;
        // the code so far ends in a JMP/BRA (no label after it): endproc adds
        // no RTS then, unless the proc branches by *+n (to after the jump, #340)
        bool endsInJump = false, procStar = false;
        currentLocalScope_ = "";
        pass2PCs["default"] = 0; // default segment starts at 0
        for (auto& s : statements) {
            // ... (rest of loop)
            if (s->type == Statement::DIRECTIVE) {
                if (s->dir.name == "var" || s->dir.name == "local") {
                    if (s->dir.varType == Directive::ASSIGN) {
                        uint32_t oldVal = symbolTable[s->dir.varName].value;
                        uint32_t newVal = evaluateExpressionAt(s->dir.tokenIndex, s->scopePrefix);
                        if (oldVal != newVal) {
                            symbolTable[s->dir.varName].value = newVal;
                            addressRecalculationMadeChanges = true;
                        }
                    }
                    else if (s->dir.varType == Directive::INC) { symbolTable[s->dir.varName].value++; addressRecalculationMadeChanges = true; }
                    else if (s->dir.varType == Directive::DEC) { symbolTable[s->dir.varName].value--; addressRecalculationMadeChanges = true; }
                }
            }
            if (s->type == Statement::DIRECTIVE && (s->dir.name == "segment" || s->dir.name == "code" || s->dir.name == "data" || s->dir.name == "bss")) {
                pass2PCs[activeSegment] = cP; activeSegment = s->segmentName;
                uint32_t savedPC = pass2PCs[activeSegment];
                if (savedPC != 0xFFFFFFFF) {
                    cP = savedPC; // restore saved PC for revisited segments
                } else {
                    // First visit to this segment
                    // For relocatable segments (no .org), each starts at 0
                    // For non-relocatable segments, carry cP forward
                    auto segIt = segments.find(activeSegment);
                    if (segIt != segments.end() && !segIt->second->hasOrg) {
                        cP = 0; // relocatable segment — independent address space
                    }
                    // else: non-relocatable segment — carry cP forward
                }
            }
            if (s->type == Statement::DIRECTIVE && s->dir.name == "org") {
                if (!s->dir.arguments.empty()) {
                    cP = orgAddress(s.get());
                    if (segments[activeSegment]->startAddress == 0xFFFFFFFF) segments[activeSegment]->startAddress = cP;
                }
            }
            if (segments[activeSegment]->startAddress == 0xFFFFFFFF && (s->size > 0 || s->type == Statement::INSTRUCTION)) segments[activeSegment]->startAddress = cP;
            pc = cP; s->address = cP;
            // Restore auto-scope for @ label resolution from per-statement data
            currentLocalScope_ = s->localLabelScope;
            // NAME = expr: evaluated again here (* its address), so it follows
            // the labels it names as they settle
            if (s->type == Statement::DIRECTIVE && s->dir.name == "equ") {
                try {
                    uint32_t newVal = evaluateExpressionAt(s->dir.tokenIndex, s->scopePrefix);
                    // (settled when this definition gives what it gave last
                    // time: a name defined twice, E_DX = 8 ... E_DX = 4, has
                    // the other's value in the table here each time, #946)
                    bool moved = s->dir.equSeen ? s->dir.equLast != newVal
                                                : symbolTable[s->dir.varName].value != newVal;
                    s->dir.equSeen = true;
                    s->dir.equLast = newVal;
                    if (symbolTable[s->dir.varName].value != newVal) {
                        symbolTable[s->dir.varName].value = newVal;
                        symbolTable[s->dir.varName].initialValue = newVal;
                    }
                    if (moved) addressRecalculationMadeChanges = true;
                    if (setEquateSegment(s->dir.varName, s->dir.tokenIndex, s->scopePrefix, false))
                        addressRecalculationMadeChanges = true;
                } catch (...) {}
            }
            if (!s->label.empty()) {
                isDeadCode = false;
                afterReturn = false;
                endsInJump = false;
                // a label the optimizer inserted (tail-dedup's shared tails): an
                // address in this segment, so a JMP to it is relocated
                {
                    auto& ls = symbolTable[s->label];
                    if (!ls.isAddress && ls.segment.empty() && !ls.isVariable && !ls.isConstant) {
                        ls.isAddress = true;
                        ls.size = 2;
                        ls.segment = activeSegment;
                    }
                }
                if (symbolTable[s->label].value != cP) {
                    symbolTable[s->label].value = cP;
                    addressRecalculationMadeChanges = true;
                }
            }
            if (s->type == Statement::DIRECTIVE && s->dir.name == "org") {
                if (!s->dir.arguments.empty()) cP = orgAddress(s.get());
                s->address = cP;
            }
            int oS = s->size;
            if (s->type == Statement::INSTRUCTION && s->instr.mnemonic == "proc") { s->size = 0; procStar = false; }
            else if (s->type == Statement::INSTRUCTION && s->instr.mnemonic == "endproc") {
                if (isDeadCode || afterReturn || (endsInJump && !procStar)) s->size = 0; else s->size = 1; // always plain RTS
                isDeadCode = false;
                afterReturn = false;
                endsInJump = false;
            } else if (isDeadCode && s->type != Statement::DIRECTIVE && s->type != Statement::BASIC_UPSTART) {
                s->size = 0;
                if (verboseOptimizer && !s->reportedDead) {
                    s->reportedDead = true;
                    std::cerr << "opt: unreachable after a return, left out: line " << s->line << ": "
                              << (s->type == Statement::INSTRUCTION ? s->instr.mnemonic : std::string("(statement)")) << std::endl;
                }
            }
            else {
                if (s->type != Statement::DIRECTIVE) afterReturn = false; // code kept after the return
                if (s->type == Statement::INSTRUCTION) s->size = calculateInstructionSize(s->instr, cP, s->scopePrefix, s.get());
                else if (s->isSimulatedOp()) {
                    // Unified sizing via emitFn dispatch
                    std::vector<uint8_t> d;
                    M65Emitter sizer(d, getZPStart()); sizer.setSpBase(getSpBase()); sizer.setScratchZP(getScratchZP());
                    resolveExprOperand(s.get());
                    s->emitFn(this, sizer, s.get());
                    s->size = (int)d.size();
                }
                else if (s->type == Statement::DIRECTIVE) {
                    // (.var/.local were applied at the top of this loop)
                    s->size = calculateDirectiveSize(s->dir, cP, s.get());
                }
                else if (s->type == Statement::BASIC_UPSTART) s->size = 8 + s->basicUpstartDigits;
            }
            if (s->size != oS) {
                addressRecalculationMadeChanges = true;
            }
            // data after a return (a table) and .noopt_start end the code left
            // out, as the generator emits them (AssemblerGenerator)
            // (and __budget's block, #773: its code is emitted where cc45 put it)
            if (s->type == Statement::DIRECTIVE && (s->size > 0 || s->dir.name == "noopt_start" || s->dir.name == "budget"))
                isDeadCode = false;
            if (s->size > 0 && !(s->type == Statement::INSTRUCTION && s->instr.mnemonic == "endproc")) {
                std::string mnl = s->type == Statement::INSTRUCTION ? s->instr.mnemonic : "";
                std::transform(mnl.begin(), mnl.end(), mnl.begin(), ::tolower);
                endsInJump = !s->isSimulatedOp() && (mnl == "jmp" || mnl == "bra");
                if (s->type == Statement::INSTRUCTION && s->instr.operand.find('*') != std::string::npos) procStar = true;
            }
            // Build source-level line map (only on last iteration). The lines
            // of .loc directives with no code of their own before an
            // instruction (a function's opening line, a statement whose code
            // is an inlined call's) start at its address too, in order
            if (s->type == Statement::DIRECTIVE && s->dir.name == "loc" && s->sourceLine > 0)
                pendingLocs.push_back({s->sourceFile, s->sourceLine});
            if (!s->sourceFile.empty() && s->sourceLine > 0 && s->size > 0 && !s->deleted) {
                for (const auto& [file, line] : pendingLocs) {
                    if (file == s->sourceFile && line == s->sourceLine) continue;
                    if (!lineMap_.empty() && lineMap_.back().address == s->address && lineMap_.back().line == line &&
                        lineMap_.back().file == file) continue;
                    lineMap_.push_back({s->address, file, line, s->segmentName});
                }
                pendingLocs.clear();
                if (lineMap_.empty() || lineMap_.back().address != s->address
                    || lineMap_.back().line != s->sourceLine
                    || lineMap_.back().file != s->sourceFile) {
                    lineMap_.push_back({s->address, s->sourceFile, s->sourceLine, s->segmentName});
                }
            }
            cP += s->size;
            // Cache branch offsets so generator doesn't need to recompute them
            if (s->type == Statement::INSTRUCTION && !s->deleted) {
                const std::string& mn = s->instr.mnemonic;
                if (mn == "beq" || mn == "bne" || mn == "bra" || mn == "bcc" ||
                    mn == "bcs" || mn == "bpl" || mn == "bmi" || mn == "bvc" ||
                    mn == "bvs" || mn == "bsr") {
                    try {
                        uint32_t target = 0;
                        bool resolved = false;
                        if (s->instr.operandTokenIndex >= 0) {
                            target = evaluateExpressionAt(s->instr.operandTokenIndex, s->scopePrefix);
                            resolved = true;
                        } else if (!s->instr.operand.empty() && symbolTable.count(s->instr.operand)) {
                            target = symbolTable.at(s->instr.operand).value;
                            resolved = true;
                        }
                        if (resolved) {
                            s->resolvedBranchOffset = (int32_t)target - (int32_t)(s->address + 2);
                            s->hasBranchOffset = true;
                        }
                    } catch (...) {}
                } else if (s->instr.mode == AddressingMode::BASE_PAGE_RELATIVE &&
                           !s->instr.bitBranchTarget.empty()) {
                    uint32_t t;
                    if (bitBranchTargetValue(s->instr.bitBranchTarget, s->scopePrefix, t, s->instr.bitBranchTokenIndex)) {
                        s->resolvedBranchOffset = (int32_t)t - (int32_t)(s->address + 3);
                        s->hasBranchOffset = true;
                    }
                }
                if (mn == "rts" || mn == "rtn" || mn == "rti") { afterReturn = true; isDeadCode = optimizationLevel > 0 && !s->noOpt; }
            }
        }
        // Update segment end addresses from this pass
        pass2PCs[activeSegment] = cP;
        for (auto& [name, seg] : segments) {
            if (pass2PCs.count(name) && pass2PCs[name] != 0xFFFFFFFF) {
                seg->pc = pass2PCs[name];
            }
        }

        bool variablesChanged = false;
        for (const auto& [name, symbol] : symbolTable) {
            if (symbol.isVariable) {
                if (!savedVariableValues.count(name) || savedVariableValues[name] != symbol.value) {
                    variablesChanged = true;
                }
            }
        }
        if (variablesChanged) overallChanged = true;

        if (addressRecalculationMadeChanges) overallChanged = true;
        // (a branch still 16-bit when all else has settled is out of range:
        // the 6502's form, once the layout is final)
        if (!overallChanged && relaxBranches6502()) overallChanged = true;
        if (!overallChanged && peepUndoc6502()) overallChanged = true;
    } while (overallChanged);
    finalizeAddresses();
    if (cpu6502) {
        std::vector<std::string> cpuErrors = check6502();
        if (!cpuErrors.empty()) {
            for (const auto& e : cpuErrors) errors.push_back(e);
            throw AsmDiagnostics(cpuErrors);
        }
    }
    std::vector<uint8_t> out = AssemblerGenerator::generate(this, isPrg);
    if (cpu6502 && lower6502_) {
        std::vector<std::string> cpuErrors = check6502Expansions();
        if (!cpuErrors.empty()) {
            for (const auto& e : cpuErrors) errors.push_back(e);
            throw AsmDiagnostics(cpuErrors);
        }
    }
    return out;
}

bool AssemblerParser::cpuByName(const std::string& name, bool& is6502) {
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), ::tolower);
    if (!n.empty() && n[0] == '_') n.erase(0, 1);   // (KickAssembler's _6502, _45gs02)
    if (n == "6502" || n == "6510") { is6502 = true; return true; }
    // the undocumented instructions too (#1241: AssemblerOpcodeDatabase::setUndocumented)
    if (n == "6502x" || n == "6510x") { is6502 = true; AssemblerOpcodeDatabase::setUndocumented(true); return true; }
    if (n == "45gs02" || n == "4510" || n == "m65") { is6502 = false; return true; }
    return false;
}

// .cpu 6502: every instruction left is the 6502's, its branches 8-bit
std::vector<std::string> AssemblerParser::check6502() {
    std::vector<std::string> out;
    auto err = [&](const Statement& st, const std::string& m) {
        out.push_back(formatDiagnostic(stmtFile(st), st.line, 1, Severity::Error, m));
    };
    for (const auto& sp : statements) {
        const Statement& st = *sp;
        if (st.deleted) continue;
        if (st.type == Statement::NONE || st.type == Statement::DIRECTIVE || st.type == Statement::BASIC_UPSTART)
            continue;
        if (st.type != Statement::INSTRUCTION) {
            // (--target=c64: its expansion is checked after the output, check6502Expansions)
            if (!lower6502_) err(st, "a simulated instruction is 45GS02 code, not the 6502's (.cpu 6502)");
            continue;
        }
        std::string mn = st.instr.mnemonic;
        std::transform(mn.begin(), mn.end(), mn.begin(), ::tolower);
        if (mn == "proc" || mn == "endproc") continue;
        AddressingMode m = st.instr.mode;
        static const std::set<std::string> branches = {"bcc", "bcs", "beq", "bmi", "bne", "bpl", "bvc", "bvs"};
        if (branches.count(mn)) {
            if (st.size > 2) err(st, "'" + mn + "' is out of range: the 6502 has no 16-bit branch (.cpu 6502)");
            continue;
        }
        // (base page or absolute: as the generator picks, the absolute form
        // when there is no base-page one)
        auto absOf = [](AddressingMode a) {
            if (a == AddressingMode::BASE_PAGE) return AddressingMode::ABSOLUTE;
            if (a == AddressingMode::BASE_PAGE_X) return AddressingMode::ABSOLUTE_X;
            if (a == AddressingMode::BASE_PAGE_Y) return AddressingMode::ABSOLUTE_Y;
            return a;
        };
        // (an absolute operand assembled in 2 bytes is the base-page form:
        // sty $d9,x / stx $d9,y, whose absolute forms the 6502 has not)
        auto bpOf = [](AddressingMode a) {
            if (a == AddressingMode::ABSOLUTE) return AddressingMode::BASE_PAGE;
            if (a == AddressingMode::ABSOLUTE_X) return AddressingMode::BASE_PAGE_X;
            if (a == AddressingMode::ABSOLUTE_Y) return AddressingMode::BASE_PAGE_Y;
            return a;
        };
        if (AssemblerOpcodeDatabase::isOn6502(mn, m) || AssemblerOpcodeDatabase::isOn6502(mn, absOf(m)) ||
            (st.size == 2 && AssemblerOpcodeDatabase::isOn6502(mn, bpOf(m))))
            continue;
        if (lower6502_ && m == AddressingMode::FLAT_INDIRECT_Z) {
            err(st, "'" + mn + " [zp],z' is far memory (a 32-bit address), the MEGA65's: the C64 (--target=c64) "
                    "has 64 KB (__far pointers, far/attic/DMA functions are not available)");
            continue;
        }
        bool known = false;
        for (AddressingMode a : {AddressingMode::IMPLIED, AddressingMode::IMMEDIATE, AddressingMode::ABSOLUTE,
                                 AddressingMode::RELATIVE, AddressingMode::BASE_PAGE})
            if (AssemblerOpcodeDatabase::isOn6502(mn, a)) known = true;
        err(st, known ? "the 6502 has no '" + mn + "' with this addressing mode (" +
                            AssemblerOpcodeDatabase::AddressingModeToString(m) + ") (.cpu 6502)"
                      : "'" + mn + "' is not a 6502 instruction (.cpu 6502)");
    }
    return out;
}

// --target=c64: each simulated instruction's bytes are the 6502's
// instructions (decoded: an opcode the 6502 does not have, or one in a mode
// it has not, is an error naming the line)
std::vector<std::string> AssemblerParser::check6502Expansions() {
    std::vector<std::string> out;
    static std::map<uint8_t, std::vector<std::pair<std::string, AddressingMode>>> byOpcode;
    if (byOpcode.empty())
        for (const auto& [k, op] : AssemblerOpcodeDatabase::getOpcodeMap()) byOpcode[op].push_back(k);
    auto length = [](AddressingMode m) {
        switch (m) {
            case AddressingMode::IMPLIED: case AddressingMode::ACCUMULATOR: return 1;
            case AddressingMode::ABSOLUTE: case AddressingMode::ABSOLUTE_X: case AddressingMode::ABSOLUTE_Y:
            case AddressingMode::INDIRECT: case AddressingMode::ABSOLUTE_INDIRECT:
                return 3;
            default: return 2;
        }
    };
    for (const auto& sp : statements) {
        const Statement& st = *sp;
        if (st.deleted || !st.isSimulatedOp() || st.bytes.empty()) continue;
        for (size_t i = 0; i < st.bytes.size();) {
            uint8_t op = st.bytes[i];
            int len = 0;
            std::string what;
            auto it = byOpcode.find(op);
            if (it != byOpcode.end())
                for (const auto& [mn, m] : it->second) {
                    if (AssemblerOpcodeDatabase::isOn6502(mn, m)) { len = length(m); break; }
                    what = mn;
                }
            if (!len) {
                char buf[160];
                snprintf(buf, sizeof buf, "the expansion of '%s' has the 45GS02's '%s' (opcode $%02X), not the 6502's "
                         "(--target=c64: not lowered yet)", st.instr.mnemonic.c_str(), what.empty() ? "?" : what.c_str(), op);
                out.push_back(formatDiagnostic(stmtFile(st), st.line, 1, Severity::Error, buf));
                break;
            }
            i += len;
        }
    }
    return out;
}

uint32_t AssemblerParser::getExternIndex(const std::string& name) const {
    auto it = externIndex.find(name);
    if (it != externIndex.end()) return it->second;
    return (uint32_t)-1;
}

std::vector<AssemblerParser::SegmentView> AssemblerParser::getSegmentViews() const {
    std::vector<SegmentView> views;
    for (const auto& seg : segmentOrder) {
        SegmentView sv;
        sv.name = seg->name;
        sv.startAddress = seg->startAddress;
        sv.endAddress = seg->pc;
        sv.size = (seg->startAddress != 0xFFFFFFFF) ? (seg->pc - seg->startAddress) : 0;
        views.push_back(sv);
    }
    return views;
}

AssemblerParser::ArRelocation AssemblerParser::tryParseArRelocation(const std::string& operand) const {
    ArRelocation result;

    // Check for pattern: functionname:__ar+offset or functionname:__ar-offset
    size_t arPos = operand.find(":__ar");
    if (arPos == std::string::npos) {
        return result; // Not an AR relocation
    }

    // Extract function name (everything before :__ar)
    std::string funcName = operand.substr(0, arPos);
    std::string restOfOperand = operand.substr(arPos + 5);  // Skip ":__ar" (5 characters)

    // Build the AR symbol name (functionname__ar)
    result.arSymbol = funcName + "__ar";

    // Parse the offset (e.g., "+2", "-4", or empty for "+0")
    result.addend = 0;
    if (!restOfOperand.empty()) {
        try {
            // restOfOperand starts with + or -, followed by digits
            result.addend = std::stoi(restOfOperand);
        } catch (...) {
            // Failed to parse offset, treat as 0
            result.addend = 0;
        }
    }

    result.isArReloc = true;
    return result;
}
