#include "TypeSystem.hpp"
#include "FarPointer.hpp"
#include "FixedType.hpp"
#include "StructLayout.hpp"
#include <cstring>
#include <algorithm>
#include <map>
#include <functional>
#include "Parser.hpp"
#include "Diagnostic.hpp"
#include <stdexcept>
#include <iostream>
#include <cctype>

static bool returnsFuncPtrDeclarator(const std::vector<Token>& tokens, size_t look);

// C11 lets an alignment specifier appear anywhere among the declaration
// specifiers (_Alignas(8) static int x; static int _Alignas(8) x;). The
// declaration parsers accept it right after the storage class: move each
// _Alignas(...) group there, within its run of specifier tokens.
static void normalizeAlignas(std::vector<Token>& toks) {
    auto isSpec = [](TokenType t) {
        switch (t) {
            case TokenType::STATIC: case TokenType::EXTERN: case TokenType::REGISTER: case TokenType::AUTO:
            case TokenType::CONST: case TokenType::VOLATILE: case TokenType::RESTRICT:
            case TokenType::SIGNED: case TokenType::UNSIGNED: case TokenType::INT: case TokenType::CHAR:
            case TokenType::SHORT: case TokenType::LONG: case TokenType::FLOAT: case TokenType::DOUBLE:
            case TokenType::BOOL: case TokenType::VOID: case TokenType::INLINE: case TokenType::NORETURN:
                return true;
            default: return false;
        }
    };
    auto isStorage = [](TokenType t) {
        return t == TokenType::STATIC || t == TokenType::EXTERN || t == TokenType::REGISTER || t == TokenType::AUTO;
    };
    for (size_t i = 0; i < toks.size(); i++) {
        if (toks[i].type != TokenType::ALIGNAS) continue;
        // the group: _Alignas ( ... )
        size_t end = i + 1;
        if (end >= toks.size() || toks[end].type != TokenType::OPEN_PAREN) continue;
        int depth = 0;
        for (; end < toks.size(); end++) {
            if (toks[end].type == TokenType::OPEN_PAREN) depth++;
            else if (toks[end].type == TokenType::CLOSE_PAREN && --depth == 0) break;
        }
        if (end >= toks.size()) break;
        end++;   // one past ')'
        // the specifiers before it (struct/union/enum NAME counts as one)
        size_t start = i;
        while (start > 0) {
            TokenType t = toks[start - 1].type;
            if (isSpec(t)) { start--; continue; }
            if (t == TokenType::IDENTIFIER && start >= 2 &&
                (toks[start - 2].type == TokenType::STRUCT || toks[start - 2].type == TokenType::UNION ||
                 toks[start - 2].type == TokenType::ENUM)) { start -= 2; continue; }
            break;
        }
        size_t target = start;
        while (target < i && isStorage(toks[target].type)) target++;
        if (target == i) {
            // storage classes after it (_Alignas(8) static int): it goes after them
            size_t after = end;
            while (after < toks.size() && isStorage(toks[after].type)) after++;
            if (after > end) std::rotate(toks.begin() + i, toks.begin() + end, toks.begin() + after);
            i = after - 1;
            continue;
        }
        std::rotate(toks.begin() + target, toks.begin() + i, toks.begin() + end);
        i = end - 1;
    }
}

Parser::Parser(const std::vector<Token>& tokens) : tokens(tokens), pos(0) {
    normalizeAlignas(this->tokens);
    // __bit is a type (#73: a _Bool; one at file scope is packed in a byte
    // with others by IRBuilder) and, followed by '(', the builtin __bit(v, n)
    // (#204): that one is renamed so it is not taken for the type
    typedefs["__bit"] = TypeAlias{"__bit", 0, false};
    // GCC's __auto_type, and C23's auto x = e rewritten to it (#811): the
    // declaration takes its initializer's type (parseVariableDeclaration)
    typedefs["__auto_type"] = TypeAlias{"int", 0, false};
    // fixed point (#72): __fixed(I, F) is the type __fixedI_F (I + F bits,
    // 16 or 32, signed; IRBuilder scales constants and products);
    // __fixed8_8 and __fixed16_16 are two of them
    typedefs["__fixed8_8"] = TypeAlias{"__fixed8_8", 0, true};
    typedefs["__fixed16_16"] = TypeAlias{"__fixed16_16", 0, true};
    for (size_t i = 0; i + 5 < this->tokens.size(); i++) {
        auto& t = this->tokens;
        if (t[i].type != TokenType::IDENTIFIER || t[i].value != "__fixed" || t[i + 1].type != TokenType::OPEN_PAREN)
            continue;
        long ib = -1, fb = -1;
        if (t[i + 2].type == TokenType::INTEGER_LITERAL && t[i + 3].type == TokenType::COMMA &&
            t[i + 4].type == TokenType::INTEGER_LITERAL && t[i + 5].type == TokenType::CLOSE_PAREN) {
            try { ib = std::stol(t[i + 2].value, nullptr, 0); fb = std::stol(t[i + 4].value, nullptr, 0); } catch (...) {}
        }
        if (ib < 1 || fb < 1 || (ib + fb != 16 && ib + fb != 32))
            throw std::runtime_error(formatDiagnostic(t[i].sourceFile, t[i].line, t[i].column, Severity::Error,
                "__fixed(I, F): I integer and F fraction bits, both at least 1, I + F 16 or 32 (__fixed(8, 8), "
                "__fixed(4, 28))"));
        std::string name = "__fixed" + std::to_string(ib) + "_" + std::to_string(fb);
        typedefs[name] = TypeAlias{name, 0, true};
        t[i].value = name;
        t.erase(t.begin() + (long)i + 1, t.begin() + (long)i + 6);
    }
    // BCD (#771): __bcd(D) is the type __bcdD, D packed decimal digits (2, 4
    // or 8), unsigned; IRBuilder encodes constants and adds in decimal mode
    for (size_t i = 0; i + 3 < this->tokens.size(); i++) {
        auto& t = this->tokens;
        if (t[i].type != TokenType::IDENTIFIER || t[i].value != "__bcd" || t[i + 1].type != TokenType::OPEN_PAREN)
            continue;
        long d = -1;
        if (t[i + 2].type == TokenType::INTEGER_LITERAL && t[i + 3].type == TokenType::CLOSE_PAREN) {
            try { d = std::stol(t[i + 2].value, nullptr, 0); } catch (...) {}
        }
        if (d != 2 && d != 4 && d != 8)
            throw std::runtime_error(formatDiagnostic(t[i].sourceFile, t[i].line, t[i].column, Severity::Error,
                "__bcd(D): D decimal digits, 2, 4 or 8 (1, 2 or 4 bytes)"));
        std::string name = "__bcd" + std::to_string(d);
        typedefs[name] = TypeAlias{name, 0, false};
        t[i].value = name;
        t.erase(t.begin() + (long)i + 1, t.begin() + (long)i + 4);
    }
    for (size_t i = 0; i + 1 < this->tokens.size(); i++)
        if (this->tokens[i].type == TokenType::IDENTIFIER && this->tokens[i].value == "__bit" &&
            this->tokens[i + 1].type == TokenType::OPEN_PAREN)
            this->tokens[i].value = BIT_BUILTIN;
    // struct __unpacked Name outside a definition names the struct: drop the
    // keyword (the struct's layout comes from its definition)
    for (size_t i = 1; i + 2 < this->tokens.size(); ) {
        auto& t = this->tokens;
        if (t[i].type == TokenType::UNPACKED &&
            (t[i-1].type == TokenType::STRUCT || t[i-1].type == TokenType::UNION) &&
            t[i+1].type == TokenType::IDENTIFIER && t[i+2].type != TokenType::OPEN_BRACE &&
            t[i+2].type != TokenType::COLON && !(t[i+2].type == TokenType::IDENTIFIER && t[i+2].value == "final"))
            t.erase(t.begin() + i);
        else
            i++;
    }
    rewriteStdAttributes();   // [[...]] (#803)
    rewriteBudget();          // __budget(...) (#773)
    // constexpr (C23, #804) is a const the parser checks: a CONST token that
    // keeps its text (declIsConstexpr). Only where a declaration's specifier
    // can be: an identifier named constexpr (int constexpr = 1;) stays one
    for (size_t i = 0; i + 1 < this->tokens.size(); i++) {
        auto& t = this->tokens;
        if (t[i].type != TokenType::IDENTIFIER || t[i].value != "constexpr") continue;
        TokenType n = t[i + 1].type;
        bool spec = n == TokenType::INT || n == TokenType::CHAR || n == TokenType::SHORT || n == TokenType::LONG ||
                    n == TokenType::SIGNED || n == TokenType::UNSIGNED || n == TokenType::BOOL || n == TokenType::FLOAT ||
                    n == TokenType::DOUBLE || n == TokenType::VOID || n == TokenType::COMPLEX || n == TokenType::STRUCT ||
                    n == TokenType::UNION || n == TokenType::ENUM || n == TokenType::TYPEOF || n == TokenType::CONST ||
                    n == TokenType::VOLATILE || n == TokenType::STATIC || n == TokenType::EXTERN || n == TokenType::AUTO ||
                    n == TokenType::REGISTER || n == TokenType::ZP || n == TokenType::FAR || n == TokenType::NEAR ||
                    n == TokenType::ATTRIBUTE || n == TokenType::ALIGNAS || n == TokenType::INT_N || n == TokenType::UINT_N;
        // constexpr T x, T a typedef name: an identifier then an identifier or *
        if (n == TokenType::IDENTIFIER && i + 2 < t.size() &&
            (t[i + 2].type == TokenType::IDENTIFIER || t[i + 2].type == TokenType::STAR))
            spec = true;
        if (spec) t[i].type = TokenType::CONST;
    }
    this->tokens.reserve(tokens.size() * 2 + 1024);  // room for insertTokens
    // Built-in type aliases for wide integers
    typedefs["__int128"] = {"struct __int128", 0, false, false, {}, {}};
    typedefs["__int128_t"] = {"struct __int128", 0, false, false, {}, {}};
    typedefs["__uint128_t"] = {"struct __int128", 0, false, false, {}, {}};
    typedefs["__int64_t"] = {"struct __int64", 0, false, false, {}, {}};
    typedefs["__uint64_t"] = {"struct __int64", 0, false, false, {}, {}};
}

const Token& Parser::peek() const {
    if (pos >= tokens.size()) return tokens.back();
    return tokens[pos];
}

const Token& Parser::advance() {
    if (pos < tokens.size()) pos++;
    return tokens[pos - 1];
}

bool Parser::match(TokenType type) {
    if (peek().type == type) {
        advance();
        return true;
    }
    return false;
}

const Token& Parser::expect(TokenType type, const std::string& message) {
    if (peek().type == type) {
        return advance();
    }
    std::string foundStr = peek().value.empty() ? peek().typeToString() : peek().value;
    std::string msg = message + ". Found '" + foundStr + "' (" + peek().typeToString() + ") instead.";
    throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, msg));
}

// Namespaces (#813). The functions and variables declared in
// 'namespace a { namespace b { ... } }' (or 'namespace a::b') are a__b__name:
// a declaration's names are renamed in its tokens before it is parsed, and
// a name in an expression (parsePrimary) is looked up in the namespace it is
// in, then the enclosing ones, then the file's; 'a::b::x' from there too,
// '::x' the file's. Types and enum constants declared in one stay the file's.
std::string Parser::nsJoin(size_t n, const std::string& sep) const {
    std::string r;
    for (size_t i = 0; i < n && i < nsPath_.size(); i++) r += (i ? sep : "") + nsPath_[i];
    return r;
}

bool Parser::isLocalName(const std::string& name) const {
    for (const auto& sc : localScopes_)
        if (sc.names.count(name)) return true;
    return false;
}

// a__b__x for the member x of a::b ("a::b::x"), "" when there is none,
// looked up from the namespace the parser is in outwards
std::string Parser::nsLookup(const std::string& qual) const {
    for (size_t k = nsPath_.size() + 1; k-- > 0;) {
        std::string base = nsJoin(k, "::");
        auto it = nsMembers_.find(base.empty() ? qual : base + "::" + qual);
        if (it != nsMembers_.end()) return it->second;
    }
    return "";
}

bool Parser::isNamespace(const std::string& qual) const {
    for (size_t k = nsPath_.size() + 1; k-- > 0;) {
        std::string base = nsJoin(k, "::");
        if (nsKnown_.count(base.empty() ? qual : base + "::" + qual)) return true;
    }
    return false;
}

// A file-scope declaration from pos (to its ';' or a function's body):
// a::b::f written out of its namespace becomes the one token a__b__f; in a
// namespace, its declarators' names are renamed and become members
void Parser::nsDeclaration() {
    if (nsKnown_.empty()) return;
    auto close = [&](size_t i) {   // the index after the group opened at i
        int d = 0;
        for (size_t k = i; k < tokens.size(); k++) {
            TokenType t = tokens[k].type;
            if (t == TokenType::END_OF_FILE) return k;
            if (t == TokenType::OPEN_PAREN || t == TokenType::OPEN_SQUARE || t == TokenType::OPEN_BRACE) d++;
            else if ((t == TokenType::CLOSE_PAREN || t == TokenType::CLOSE_SQUARE || t == TokenType::CLOSE_BRACE) && --d == 0)
                return k + 1;
        }
        return tokens.size();
    };
    // a::b::f (a definition of a member out of its namespace): one token
    for (size_t i = pos; i + 2 < tokens.size(); i++) {
        TokenType t = tokens[i].type;
        if (t == TokenType::SEMICOLON || t == TokenType::OPEN_BRACE || t == TokenType::EQUALS || t == TokenType::END_OF_FILE) break;
        if (t != TokenType::IDENTIFIER || tokens[i + 1].type != TokenType::SCOPE_RESOLUTION || !isNamespace(tokens[i].value))
            continue;
        std::string qual = tokens[i].value;
        size_t j = i + 1;
        while (j + 1 < tokens.size() && tokens[j].type == TokenType::SCOPE_RESOLUTION && tokens[j + 1].type == TokenType::IDENTIFIER) {
            qual += "::" + tokens[j + 1].value;
            j += 2;
        }
        std::string m = nsLookup(qual);
        if (m.empty())
            throw std::runtime_error(formatDiagnostic(tokens[i].sourceFile, tokens[i].line, tokens[i].column, Severity::Error,
                "'" + qual + "' is not declared in its namespace (declare it there first)"));
        tokens[i].value = m;
        tokens.erase(tokens.begin() + i + 1, tokens.begin() + j);
    }
    if (nsPath_.empty()) return;
    if (tokens[pos].type == TokenType::TYPEDEF ||                                   // (types stay the file's)
        (tokens[pos].type == TokenType::IDENTIFIER && tokens[pos].value == "using")) return;
    static const std::set<std::string> notNames = {"__attribute__", "__attribute", "__declspec", "asm", "__asm__", "__asm"};
    std::string prefix = nsJoin(nsPath_.size(), "__") + "__";
    std::string key = nsJoin(nsPath_.size(), "::") + "::";
    auto declare = [&](Token& t) {
        if (t.value.rfind(prefix, 0) == 0 && nsMembers_.count(key + t.value.substr(prefix.size()))) return;   // (renamed)
        nsMembers_[key + t.value] = prefix + t.value;
        t.value = prefix + t.value;
    };
    for (size_t i = pos; i < tokens.size();) {
        TokenType t = tokens[i].type;
        if (t == TokenType::END_OF_FILE || t == TokenType::SEMICOLON) break;
        if (t == TokenType::OPEN_BRACE) {
            if (i > pos && tokens[i - 1].type == TokenType::CLOSE_PAREN) break;   // a function's body
            i = close(i);                                                      // a struct's members
            continue;
        }
        if (t == TokenType::EQUALS) {   // an initializer: to the next declarator
            size_t k = i + 1;
            while (k < tokens.size() && tokens[k].type != TokenType::COMMA && tokens[k].type != TokenType::SEMICOLON &&
                   tokens[k].type != TokenType::END_OF_FILE) {
                TokenType u = tokens[k].type;
                k = (u == TokenType::OPEN_PAREN || u == TokenType::OPEN_SQUARE || u == TokenType::OPEN_BRACE) ? close(k) : k + 1;
            }
            i = k;
            continue;
        }
        if (t == TokenType::OPEN_PAREN) {
            // (*name)(...): a function pointer's declarator
            size_t k = i + 1;
            if (k < tokens.size() && tokens[k].type == TokenType::STAR) {
                while (k < tokens.size() && (tokens[k].type == TokenType::STAR || tokens[k].type == TokenType::CONST ||
                                             tokens[k].type == TokenType::VOLATILE)) k++;
                if (k < tokens.size() && tokens[k].type == TokenType::IDENTIFIER) declare(tokens[k]);
            }
            i = close(i);
            continue;
        }
        if (t == TokenType::OPEN_SQUARE) { i = close(i); continue; }
        if (t == TokenType::IDENTIFIER && i + 1 < tokens.size() && !notNames.count(tokens[i].value) &&
            !(typedefs.count(tokens[i].value) && tokens[i + 1].type == TokenType::OPEN_PAREN)) {   // (u8 (*f)(void))
            TokenType prev = i > pos ? tokens[i - 1].type : TokenType::SEMICOLON;
            TokenType next = tokens[i + 1].type;
            bool tag = prev == TokenType::STRUCT || prev == TokenType::UNION || prev == TokenType::ENUM;
            if (!tag && (next == TokenType::OPEN_PAREN || next == TokenType::OPEN_SQUARE || next == TokenType::EQUALS ||
                         next == TokenType::COMMA || next == TokenType::SEMICOLON))
                declare(tokens[i]);
        }
        i++;
    }
}

// __carry (#770): the function's bool result is the carry flag. Only a
// function returning bool (a value, not a pointer to one); not an interrupt
// handler (its rti restores the flags) nor main (crt0 reads A:X)
void Parser::unusedCarry() {
    if (pendingRegs_) {   // (#770: __regs, likewise a function's)
        pendingRegs_ = pendingCarry_ = false;
        throw std::runtime_error(formatDiagnostic(pendingRegsAt_.sourceFile, pendingRegsAt_.line, pendingRegsAt_.column,
            Severity::Error, "__regs applies to a function returning a struct or union (not to a pointer to one, nor a variable)"));
    }
    if (!pendingCarry_) return;
    pendingCarry_ = false;
    throw std::runtime_error(formatDiagnostic(pendingCarryAt_.sourceFile, pendingCarryAt_.line, pendingCarryAt_.column,
        Severity::Error, "__carry applies to a function returning bool (not to a pointer to one, nor a variable)"));
}

void Parser::applyCarry(FunctionDeclaration& f) {
    auto err = [&](const std::string& m) {
        throw std::runtime_error(formatDiagnostic(f.sourceFile, f.line, f.column, Severity::Error, m));
    };
    // __regs (#770): its struct type's size is checked by IRBuilder
    if (pendingRegs_) {
        pendingRegs_ = false;
        if (pendingCarry_) { pendingCarry_ = false; err("a function cannot be both __carry and __regs"); }
        if (f.returnPointerLevel != 0)
            err("__regs needs a function returning a struct or union: '" + f.name + "' returns a pointer");
        if (f.name == "main") err("main cannot be __regs (crt0 reads its result from A and X)");
        f.returnsRegs = true;
    }
    if (!pendingCarry_) return;
    pendingCarry_ = false;
    if (f.returnPointerLevel != 0 || (f.returnType != "_Bool" && f.returnType != "bool"))
        err("__carry needs a function returning bool: '" + f.name + "' returns " +
            (f.returnType.empty() ? std::string("int") : f.returnType) + std::string(f.returnPointerLevel, '*'));
    if (f.name == "main") err("main cannot be __carry (crt0 reads its result from A and X)");
    f.returnsCarry = true;
}

std::unique_ptr<TranslationUnit> Parser::parse() {
    auto unit = setPos(std::make_unique<TranslationUnit>(), tokens[0]);
    while (peek().type != TokenType::END_OF_FILE) {
        pendingAlwaysInline_ = pendingNoInline_ = false;
        unusedCarry();
        if (pendingBudget_.set())   // (#773: not taken by a function)
            throw std::runtime_error(formatDiagnostic(pendingBudget_.file, pendingBudget_.line, pendingBudget_.column,
                Severity::Error, "__budget(...) applies to a function or to a block in one"));
        // the variables and functions declared so far hide tags of their names
        for (; ordinarySeen_ < unit->topLevelDecls.size(); ordinarySeen_++)
            noteFileOrdinary(unit->topLevelDecls[ordinarySeen_].get());
        // Skip __extension__ and __attribute__ at top level (GCC compatibility)
        while (match(TokenType::EXTENSION) || tryParseAttribute()) {}
        // Skip stray semicolons at top level (e.g., }; after function)
        if (match(TokenType::SEMICOLON)) continue;
        // namespace a { / namespace a::b { ... } (#813)
        if (peek().type == TokenType::IDENTIFIER && peek().value == "namespace" && pos + 1 < tokens.size() &&
            (tokens[pos + 1].type == TokenType::IDENTIFIER || tokens[pos + 1].type == TokenType::OPEN_BRACE)) {
            const Token& kw = advance();
            if (peek().type == TokenType::OPEN_BRACE)
                throw std::runtime_error(formatDiagnostic(kw.sourceFile, kw.line, kw.column, Severity::Error,
                    "a namespace without a name is not supported (use static)"));
            int n = 0;
            do {
                nsPath_.push_back(expect(TokenType::IDENTIFIER, "Expected a namespace name").value);
                nsKnown_.insert(nsJoin(nsPath_.size(), "::"));
                n++;
            } while (match(TokenType::SCOPE_RESOLUTION));
            if (peek().type == TokenType::EQUALS)
                throw std::runtime_error(formatDiagnostic(kw.sourceFile, kw.line, kw.column, Severity::Error,
                    "a namespace alias is not supported"));
            expect(TokenType::OPEN_BRACE, "Expected '{' after the namespace's name");
            nsOpen_.push_back(n);
            continue;
        }
        if (!nsOpen_.empty() && match(TokenType::CLOSE_BRACE)) {
            for (int k = 0; k < nsOpen_.back(); k++) nsPath_.pop_back();
            nsOpen_.pop_back();
            continue;
        }
        if (peek().type == TokenType::IDENTIFIER && peek().value == "using" && pos + 1 < tokens.size() &&
            tokens[pos + 1].type == TokenType::IDENTIFIER && tokens[pos + 1].value == "namespace")
            throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error,
                "'using namespace' is not supported: name the members as ns::name"));
        if (!ctorParams_.empty()) tryCtorDeclaration(true);   // (an error: #814)
        nsDeclaration();
        rewriteUsingAlias();
        rewriteAuto();
        if (match(TokenType::TYPEDEF)) {
            parseTypedef(); pendingAlign_ = 0; takePendingSection(false);  // aligned on a typedef is not supported
            continue;
        }
        if (peek().type == TokenType::ASM) {
            size_t asmTok = pos;
            advance();
            match(TokenType::VOLATILE); // optional volatile
            if (peek().type == TokenType::IDENTIFIER && peek().value == "goto") advance();
            expect(TokenType::OPEN_PAREN, "Expected '(' after asm");
            std::string code = expect(TokenType::STRING_LITERAL, "Expected string literal for asm code").value;
            while (peek().type == TokenType::STRING_LITERAL) code += advance().value;  // "a" "b"
            // Skip extended asm constraint sections
            for (int section = 0; section < 3 && match(TokenType::COLON); section++) {
                if (peek().type == TokenType::CLOSE_PAREN || peek().type == TokenType::COLON) continue;
                do {
                    if (peek().type == TokenType::OPEN_SQUARE) { advance(); while (peek().type != TokenType::CLOSE_SQUARE && peek().type != TokenType::END_OF_FILE) advance(); match(TokenType::CLOSE_SQUARE); }
                    if (peek().type == TokenType::STRING_LITERAL) {
                        advance();
                        if (match(TokenType::OPEN_PAREN)) { int d=1; while (d>0 && peek().type!=TokenType::END_OF_FILE) { if (match(TokenType::OPEN_PAREN)) d++; else if (peek().type==TokenType::CLOSE_PAREN) { d--; if(d>0) advance(); } else advance(); } match(TokenType::CLOSE_PAREN); }
                    } else break;
                } while (match(TokenType::COMMA));
            }
            expect(TokenType::CLOSE_PAREN, "Expected ')' after asm code");
            expect(TokenType::SEMICOLON, "Expected ';'");
            if (code == ".signed_default" || code == ".unsigned_default") {
                signedDefault = (code == ".signed_default");  // #pragma cc45 signed_default / unsigned_default
                continue;
            }
            if (code == ".noescape_strings" || code == ".escape_strings") {
                noescapeStrings_ = code == ".noescape_strings";   // #pragma cc45 noescape_strings / escape_strings
                continue;
            }
            if (code.rfind(".cc45_section ", 0) == 0) {
                // #pragma section("NAME"[, address]): IRBuilder records the address
                std::istringstream sec(code.substr(14));
                std::string n;
                sec >> n;
                sections_.insert(n);
            }
            flushPending(*unit);
            unit->topLevelDecls.push_back(setPos(std::make_unique<AsmStatement>(code), tokens[asmTok]));
            continue;
        }
        if (peek().type == TokenType::STATIC_ASSERT) {
            auto decl = parseStaticAssert();
            flushPending(*unit);
            unit->topLevelDecls.push_back(std::unique_ptr<Statement>(std::move(decl)));
            continue;
        }

        // static / extern / const / volatile before a tagged definition
        // (static struct S { ... } x;): taken here, they apply to the
        // variables declared with it
        bool defStatic = false, defExtern = false, defConst = false, defVolatile = false;
        {
            size_t q = pos;
            bool st = false, ex = false, co = false, vo = false;
            for (; q < tokens.size(); q++) {
                TokenType t = tokens[q].type;
                if (t == TokenType::STATIC) st = true;
                else if (t == TokenType::EXTERN) ex = true;
                else if (t == TokenType::CONST) co = true;
                else if (t == TokenType::VOLATILE) vo = true;
                else break;
            }
            // (attributes between the keyword and the name: extern struct
            // __attribute__((packed)) S { ... } s; #1095)
            size_t r = q + 1;
            while (r < tokens.size() && (tokens[r].type == TokenType::ATTRIBUTE || tokens[r].type == TokenType::UNPACKED)) {
                bool attr = tokens[r].type == TokenType::ATTRIBUTE;
                r++;
                if (attr && r < tokens.size() && tokens[r].type == TokenType::OPEN_PAREN) {
                    r++; int p = 1;
                    while (r < tokens.size() && p > 0) {
                        if (tokens[r].type == TokenType::OPEN_PAREN) p++;
                        else if (tokens[r].type == TokenType::CLOSE_PAREN) p--;
                        r++;
                    }
                }
            }
            if (q > pos && r + 1 < tokens.size() &&
                (tokens[q].type == TokenType::STRUCT || tokens[q].type == TokenType::UNION ||
                 tokens[q].type == TokenType::ENUM) &&
                tokens[r].type == TokenType::IDENTIFIER && tokens[r + 1].type == TokenType::OPEN_BRACE) {
                pos = q;
                defStatic = st; defExtern = ex; defConst = co; defVolatile = vo;
            }
        }
        auto defQuals = [&](VariableDeclaration& vd) {
            if (defStatic) vd.isStatic = true;
            if (defExtern) vd.isExtern = true;
            if (defConst) vd.isConst = true;
            if (defVolatile) vd.isVolatile = true;
        };
        if (peek().type == TokenType::STRUCT || peek().type == TokenType::UNION || peek().type == TokenType::ENUM) {
            bool isUnion = peek().type == TokenType::UNION;
            bool isEnum = peek().type == TokenType::ENUM;
            // Check if it's a definition: struct/union/enum name { ... };
            // an enum's definition (enum [E] { ... } [var];) or declaration
            // (enum E;); anything else is a declaration of that type, a
            // variable or a function (enum E shade; enum E *p; enum E f(void);),
            // which the general path below parses (#337)
            bool enumDef = false;
            if (isEnum) enumDef = enumHeadEnd(pos + 1) != 0;
            if (enumDef) {
                advance(); // enum
                auto def = parseEnumDefinition();
                while (tryParseAttribute()) {}
                // enum E; or enum E { ... };
                // Could also be enum E var; — check for identifier before ;
                if (peek().type == TokenType::IDENTIFIER) {
                    // enum E var; — variable with enum type
                    std::string eType = "enum " + def->name;
                    std::string eName = advance().value;
                    auto vDecl = std::make_unique<VariableDeclaration>(eType, eName, 0);
                    vDecl->isGlobal = true;
                    defQuals(*vDecl);
                    if (match(TokenType::EQUALS)) vDecl->initializer = parseExpression();
                    expect(TokenType::SEMICOLON, "Expected ';'");
                    unit->topLevelDecls.push_back(std::move(def));
                    unit->topLevelDecls.push_back(std::move(vDecl));
                    continue;
                }
                expect(TokenType::SEMICOLON, "Expected ';' after enum definition");
                unit->topLevelDecls.push_back(std::move(def));
                continue;
            }
            if (!isEnum) {
                // Check for struct/union forward declaration: struct Name;
                size_t sLook = pos + 1;
                while (sLook < tokens.size()) {
                    if (tokens[sLook].type == TokenType::UNPACKED) {
                        sLook++;
                    } else if (tokens[sLook].type == TokenType::ATTRIBUTE) {
                        sLook++;
                        if (sLook < tokens.size() && tokens[sLook].type == TokenType::OPEN_PAREN) {
                            sLook++;
                            int parens = 1;
                            while (sLook < tokens.size() && parens > 0) {
                                if (tokens[sLook].type == TokenType::OPEN_PAREN) parens++;
                                else if (tokens[sLook].type == TokenType::CLOSE_PAREN) parens--;
                                sLook++;
                            }
                        }
                    } else {
                        break;
                    }
                }
                if (sLook < tokens.size() && tokens[sLook].type == TokenType::IDENTIFIER &&
                    sLook + 1 < tokens.size() && tokens[sLook+1].type == TokenType::SEMICOLON) {
                    advance(); // struct/union
                    std::string fwdName = advance().value; // name
                    advance(); // semicolon
                    // Forward declaration — just register the name, no definition needed
                    continue;
                }
                // Check for struct/union definition: struct [__unpacked] name { ... };
                if (sLook < tokens.size() && tokens[sLook].type == TokenType::IDENTIFIER &&
                    sLook + 1 < tokens.size() && (tokens[sLook+1].type == TokenType::OPEN_BRACE ||
                    tokens[sLook+1].type == TokenType::COLON ||
                    (tokens[sLook+1].type == TokenType::IDENTIFIER && tokens[sLook+1].value == "final"))) {
                    advance(); // struct/union
                    auto def = parseStructDefinition(isUnion);
                    // Skip __attribute__ after struct/union definition
                    while (tryParseAttribute()) {}
                    if (peek().type == TokenType::SEMICOLON) {
                        advance(); // consume ';'
                        flushPending(*unit);
                        // Methods stay in def->methods — IRBuilder::visit(StructDefinition&)
                        // will emit them as top-level functions and generate vtable data.
                        unit->topLevelDecls.push_back(std::move(def));
                    } else {
                        // struct Name { ... } var; — inline definition + variable
                        std::string sType = (isUnion ? "union " : "struct ") + def->name;
                        flushPending(*unit);  // nested definitions come first
                        unit->topLevelDecls.push_back(std::move(def));
                        // Parse the variable declaration using the struct type
                        int ptrLevel = 0;
                        while (tryParseAttribute()) {} // skip attributes before pointer/name
                        while (match(TokenType::STAR)) ptrLevel++;
                        std::string vName = expect(TokenType::IDENTIFIER, "Expected variable name after struct definition").value;
                        auto vDecl = std::make_unique<VariableDeclaration>(sType, vName, ptrLevel);
                        declTypes_[vName] = {sType, ptrLevel, false};
                        vDecl->isGlobal = true;
                        defQuals(*vDecl);
                        // Array dimensions: struct S { } arr[2];
                        while (match(TokenType::OPEN_SQUARE)) {
                            if (match(TokenType::CLOSE_SQUARE)) {
                                vDecl->arrayDims.push_back(0);
                            } else {
                                auto szExpr = parseExpression();
                                int sz = 1;
                                { long cv; if (evalArrayDim(szExpr.get(), cv)) sz = (int)cv; }
                                vDecl->arrayDims.push_back(sz);
                                expect(TokenType::CLOSE_SQUARE, "Expected ']'");
                            }
                        }
                        while (tryParseAttribute()) {} // skip __attribute__ after var name
                        if (match(TokenType::EQUALS)) {
                            if (peek().type == TokenType::OPEN_BRACE)
                                vDecl->initializer = parseInitializerList();
                            else
                                vDecl->initializer = parseExpression();
                        }
                        flushPending(*unit);
                        unit->topLevelDecls.push_back(std::move(vDecl));
                        // Multi-variable: struct S { } a, b;
                        while (match(TokenType::COMMA)) {
                            while (tryParseAttribute()) {}
                            int ep = 0;
                            while (match(TokenType::STAR)) ep++;
                            std::string en = expect(TokenType::IDENTIFIER, "Expected variable name").value;
                            auto ev = std::make_unique<VariableDeclaration>(sType, en, ep);
                declTypes_[en] = {sType, ep, false};
                            declTypes_[en] = {sType, ep, false};
                            ev->isGlobal = true;
                            defQuals(*ev);
                            while (match(TokenType::OPEN_SQUARE)) {
                                if (match(TokenType::CLOSE_SQUARE)) ev->arrayDims.push_back(0);
                                else {
                                    auto se = parseExpression();
                                    int ss = 1;
                                    { long cv; if (evalArrayDim(se.get(), cv)) ss = (int)cv; }
                                    ev->arrayDims.push_back(ss);
                                    expect(TokenType::CLOSE_SQUARE, "Expected ']'");
                                }
                            }
                            if (match(TokenType::EQUALS)) {
                                if (peek().type == TokenType::OPEN_BRACE) ev->initializer = parseInitializerList();
                                else ev->initializer = parseExpression();
                            }
                            unit->topLevelDecls.push_back(std::move(ev));
                        }
                        expect(TokenType::SEMICOLON, "Expected ';'");
                    }
                    continue;
                }
            }
        }

        // Look ahead to distinguish function from global variable
        size_t look = pos;
        bool isVol = false;
        bool isConst = false;
        bool isNR = false;
        bool isExtern = false;
        bool isStatic = false;
        bool isFC = false;
        bool isInterrupt = false;
        bool isNaked = false;
        bool isRegparm = false;
        bool isInlineFunc = false;
        bool isFarSpec = false;     // __far (a function: kept in far memory)

        // the storage class and function specifiers, in any order
        // (__naked static, static __naked)
        for (bool more = true; more && look < tokens.size(); ) {
            switch (tokens[look].type) {
            case TokenType::EXTERN:    isExtern = true; break;
            case TokenType::STATIC:    isStatic = true; break;
            case TokenType::NORETURN:  isNR = true; break;
            case TokenType::FASTCALL:  isFC = true; break;
            case TokenType::INTERRUPT: isInterrupt = true; break;
            case TokenType::NAKED:     isNaked = true; break;
            case TokenType::REGPARM:   isRegparm = true; break;
            case TokenType::INLINE:    isInlineFunc = true; break;
            case TokenType::FAR:       isFarSpec = true; break;
            default: more = false; continue;
            }
            look++;
        }

        if (tokens[look].type == TokenType::ALIGNAS) {
            look++;
            if (look < tokens.size() && tokens[look].type == TokenType::OPEN_PAREN) {
                look++;
                int parens = 1;
                while (look < tokens.size() && parens > 0) {
                    if (tokens[look].type == TokenType::OPEN_PAREN) parens++;
                    else if (tokens[look].type == TokenType::CLOSE_PAREN) parens--;
                    look++;
                }
            }
        }

        // Skip __attribute__((...)) in lookahead
        while (look < tokens.size() && (tokens[look].type == TokenType::ATTRIBUTE || tokens[look].type == TokenType::EXTENSION)) {
            look++;
            if (look < tokens.size() && tokens[look].type == TokenType::OPEN_PAREN) {
                look++;
                int parens = 1;
                while (look < tokens.size() && parens > 0) {
                    if (tokens[look].type == TokenType::OPEN_PAREN) parens++;
                    else if (tokens[look].type == TokenType::CLOSE_PAREN) parens--;
                    look++;
                }
            }
        }

        bool isSig = false;
        bool isUnsig = false;
        bool isStriped = false;  // Phase 92: Track __striped keyword

        while (look < tokens.size() && (tokens[look].type == TokenType::VOLATILE || tokens[look].type == TokenType::CONST || tokens[look].type == TokenType::RESTRICT || tokens[look].type == TokenType::AUTO || tokens[look].type == TokenType::REGISTER || tokens[look].type == TokenType::INLINE || tokens[look].type == TokenType::FASTCALL ||
               tokens[look].type == TokenType::SIGNED || tokens[look].type == TokenType::UNSIGNED || tokens[look].type == TokenType::ATTRIBUTE || tokens[look].type == TokenType::EXTENSION || tokens[look].type == TokenType::STRIPED || tokens[look].type == TokenType::ZP || tokens[look].type == TokenType::ABS || tokens[look].type == TokenType::FAR || tokens[look].type == TokenType::NEAR)) {
            if (tokens[look].type == TokenType::ATTRIBUTE) {
                look++; // skip __attribute__
                if (look < tokens.size() && tokens[look].type == TokenType::OPEN_PAREN) {
                    look++; int p = 1;
                    while (look < tokens.size() && p > 0) {
                        if (tokens[look].type == TokenType::OPEN_PAREN) p++;
                        else if (tokens[look].type == TokenType::CLOSE_PAREN) p--;
                        look++;
                    }
                }
                continue;
            }
            if (tokens[look].type == TokenType::EXTENSION) {
                look++;
                continue;
            }
            if (tokens[look].type == TokenType::VOLATILE) isVol = true;
            else if (tokens[look].type == TokenType::CONST) isConst = true;
            else if (tokens[look].type == TokenType::STRIPED) isStriped = true;  // Phase 92
            else if (tokens[look].type == TokenType::SIGNED) {
                if (isUnsig) throw std::runtime_error(formatDiagnostic(tokens[look].sourceFile, tokens[look].line, tokens[look].column, Severity::Error, "both 'signed' and 'unsigned' in declaration"));
                isSig = true;
            }
            else if (tokens[look].type == TokenType::UNSIGNED) {
                if (isSig) throw std::runtime_error(formatDiagnostic(tokens[look].sourceFile, tokens[look].line, tokens[look].column, Severity::Error, "both 'signed' and 'unsigned' in declaration"));
                isUnsig = true;
            }
            look++;
        }

        if (look < tokens.size() && (tokens[look].type == TokenType::INT ||
                                     tokens[look].type == TokenType::SHORT ||
                                     tokens[look].type == TokenType::LONG ||
                                     tokens[look].type == TokenType::CHAR ||
                                     tokens[look].type == TokenType::BOOL ||
                                     tokens[look].type == TokenType::UNSIGNED ||
                                     tokens[look].type == TokenType::SIGNED ||
                                     tokens[look].type == TokenType::VOID ||
                                     tokens[look].type == TokenType::FLOAT ||
                                     tokens[look].type == TokenType::DOUBLE ||
                                     tokens[look].type == TokenType::COMPLEX ||
                                     tokens[look].type == TokenType::INT_N ||
                                     tokens[look].type == TokenType::UINT_N ||
                                     tokens[look].type == TokenType::STRUCT ||
                                     tokens[look].type == TokenType::UNION ||
                                     tokens[look].type == TokenType::ENUM ||
                                     tokens[look].type == TokenType::TYPEOF ||
                                     (tokens[look].type == TokenType::IDENTIFIER && isTypedef(tokens[look].value)))) {
            if (tokens[look].type == TokenType::TYPEOF) {
                look++; // typeof ( ... ) at file scope (#707)
                if (look < tokens.size() && tokens[look].type == TokenType::OPEN_PAREN) {
                    look++; int p = 1;
                    while (look < tokens.size() && p > 0) {
                        if (tokens[look].type == TokenType::OPEN_PAREN) p++;
                        else if (tokens[look].type == TokenType::CLOSE_PAREN) p--;
                        look++;
                    }
                }
            } else if (tokens[look].type == TokenType::COMPLEX) {
                look++; // skip _Complex
                // Skip base type: float, double, int, long double, etc.
                if (look < tokens.size() && (tokens[look].type == TokenType::FLOAT || tokens[look].type == TokenType::DOUBLE ||
                    tokens[look].type == TokenType::INT || tokens[look].type == TokenType::LONG ||
                    tokens[look].type == TokenType::SHORT || tokens[look].type == TokenType::UNSIGNED ||
                    tokens[look].type == TokenType::SIGNED)) {
                    look++;
                    if (look < tokens.size() && tokens[look].type == TokenType::DOUBLE) look++;
                }
            } else if (tokens[look].type == TokenType::INT_N || tokens[look].type == TokenType::UINT_N) {
                look++; // skip __int/__uint
                // Skip (N) if present
                if (look < tokens.size() && tokens[look].type == TokenType::OPEN_PAREN) {
                    look++; // (
                    if (look < tokens.size()) look++; // N
                    if (look < tokens.size() && tokens[look].type == TokenType::CLOSE_PAREN) look++; // )
                }
            } else if (tokens[look].type == TokenType::UNSIGNED || tokens[look].type == TokenType::SIGNED) {
                look++;
                if (look < tokens.size() && (tokens[look].type == TokenType::INT || tokens[look].type == TokenType::SHORT || tokens[look].type == TokenType::LONG || tokens[look].type == TokenType::CHAR)) {
                    look++;
                }
            } else if (tokens[look].type == TokenType::STRUCT || tokens[look].type == TokenType::UNION || tokens[look].type == TokenType::ENUM) {
                look++; // skip struct/union/enum
                // extern struct __attribute__((packed)) S { ... } s; (#1095)
                while (look < tokens.size() && tokens[look].type == TokenType::ATTRIBUTE) {
                    look++;
                    if (look < tokens.size() && tokens[look].type == TokenType::OPEN_PAREN) {
                        look++; int p = 1;
                        while (look < tokens.size() && p > 0) {
                            if (tokens[look].type == TokenType::OPEN_PAREN) p++;
                            else if (tokens[look].type == TokenType::CLOSE_PAREN) p--;
                            look++;
                        }
                    }
                }
                if (look < tokens.size() && tokens[look].type == TokenType::IDENTIFIER) {
                    look++; // skip struct/union name
                } else if (look < tokens.size() && tokens[look].type == TokenType::OPEN_BRACE) {
                    int braceLevel = 1;
                    look++;
                    while (look < tokens.size() && braceLevel > 0) {
                        if (tokens[look].type == TokenType::OPEN_BRACE) braceLevel++;
                        else if (tokens[look].type == TokenType::CLOSE_BRACE) braceLevel--;
                        look++;
                    }
                } else {
                    auto decl = parseFunctionDeclaration();
                    flushPending(*unit);
                    unit->topLevelDecls.push_back(std::move(decl));
                    continue;
                }
            } else {
                look++; // skip int/char/void/float/double
                // Handle long long, long int, etc.
                if (look < tokens.size() && tokens[look].type == TokenType::LONG) look++;
                if (look < tokens.size() && tokens[look].type == TokenType::INT) look++;
                // Handle type followed by __complex__ (reverse order: float __complex__)
                if (look < tokens.size() && tokens[look].type == TokenType::COMPLEX) look++;
            }

            // Skip qualifiers that may appear after the type keyword (e.g., int volatile x)
            while (look < tokens.size() && (tokens[look].type == TokenType::VOLATILE || tokens[look].type == TokenType::CONST ||
                   tokens[look].type == TokenType::RESTRICT || tokens[look].type == TokenType::SIGNED || tokens[look].type == TokenType::UNSIGNED ||
                   tokens[look].type == TokenType::ZP || tokens[look].type == TokenType::ABS || tokens[look].type == TokenType::FAR || tokens[look].type == TokenType::NEAR ||
                   tokens[look].type == TokenType::ATTRIBUTE || tokens[look].type == TokenType::EXTENSION)) {
                if (tokens[look].type == TokenType::ATTRIBUTE) {
                    look++;
                    if (look < tokens.size() && tokens[look].type == TokenType::OPEN_PAREN) {
                        look++; int p = 1;
                        while (look < tokens.size() && p > 0) {
                            if (tokens[look].type == TokenType::OPEN_PAREN) p++;
                            else if (tokens[look].type == TokenType::CLOSE_PAREN) p--;
                            look++;
                        }
                    }
                    continue;
                }
                if (tokens[look].type == TokenType::EXTENSION) {
                    look++;
                    continue;
                }
                if (tokens[look].type == TokenType::VOLATILE) isVol = true;
                else if (tokens[look].type == TokenType::CONST) isConst = true;
                else if (tokens[look].type == TokenType::SIGNED) isSig = true;
                look++;
            }

            // Skip pointers, qualifiers, and attributes interleaved
            while (look < tokens.size()) {
                if (tokens[look].type == TokenType::STAR) {
                    look++;
                } else if ((tokens[look].type == TokenType::FAR || tokens[look].type == TokenType::NEAR) &&
                           tokens[look - 1].type == TokenType::STAR) {   // T * __far *p (#990)
                    look++;
                } else if (tokens[look].type == TokenType::FASTCALL) {   // void __fastcall__ f(...)
                    isFC = true;
                    look++;
                } else if (tokens[look].type == TokenType::CONST || tokens[look].type == TokenType::VOLATILE ||
                           tokens[look].type == TokenType::RESTRICT || tokens[look].type == TokenType::EXTENSION) {
                    look++;
                } else if (tokens[look].type == TokenType::ATTRIBUTE) {
                    look++;
                    if (look < tokens.size() && tokens[look].type == TokenType::OPEN_PAREN) {
                        look++; int p = 1;
                        while (look < tokens.size() && p > 0) {
                            if (tokens[look].type == TokenType::OPEN_PAREN) p++;
                            else if (tokens[look].type == TokenType::CLOSE_PAREN) p--;
                            look++;
                        }
                    }
                } else break;
            }

            unparenName(look);   // void (f)(int), int (x)

            // Check for parenthesized declarator (e.g., function pointer: type (*name)(params)) — treat as variable
            // (not T (*f(params))(sig): a function, below, #752)
            if (look < tokens.size() && tokens[look].type == TokenType::OPEN_PAREN &&
                !returnsFuncPtrDeclarator(tokens, look)) {
                while (match(TokenType::EXTERN) || match(TokenType::STATIC) || match(TokenType::NORETURN) ||
                       match(TokenType::FASTCALL) || match(TokenType::INTERRUPT) || match(TokenType::NAKED) ||
                       match(TokenType::REGPARM) || match(TokenType::INLINE) || match(TokenType::FAR) || match(TokenType::NEAR));
                while (match(TokenType::VOLATILE) || match(TokenType::CONST) || match(TokenType::RESTRICT) || match(TokenType::AUTO) || match(TokenType::REGISTER) || match(TokenType::INLINE) || match(TokenType::FASTCALL) || match(TokenType::SIGNED) || match(TokenType::UNSIGNED) || match(TokenType::ZP) || match(TokenType::ABS) || match(TokenType::FAR) || match(TokenType::NEAR) || tryParseAttribute() || match(TokenType::EXTENSION));
                auto decl = parseVariableDeclaration(isVol, isConst, isStatic);
                if (auto* vd = dynamic_cast<VariableDeclaration*>(decl.get())) {
                    vd->isGlobal = true;
                    vd->isExtern = isExtern;
                    vd->isSigned = isUnsig ? false : (vd->isSigned || isSig);  // cc45: unsigned unless declared signed
                    vd->isPlainUnsigned = vd->isPlainUnsigned && !isSig && !isUnsig && !vd->isSigned;
                    noteDeclType(*vd);   // typeof sees the signedness given here (#707)
                    // (signed/unsigned were consumed above: a function pointer's result is what they say)
                    if (vd->funcPtrSig) vd->funcPtrSig->returnIsSigned = isUnsig ? false : (vd->funcPtrSig->returnIsSigned || isSig);
                } else if (auto* cs = dynamic_cast<CompoundStatement*>(decl.get())) {
                    for (auto& s : cs->statements) {
                        if (auto* vd2 = dynamic_cast<VariableDeclaration*>(s.get())) {
                            vd2->isGlobal = true;
                            vd2->isExtern = isExtern;
                            vd2->isStatic = isStatic;
                            vd2->isSigned = isUnsig ? false : (vd2->isSigned || isSig);
                            vd2->isPlainUnsigned = vd2->isPlainUnsigned && !isSig && !isUnsig && !vd2->isSigned;
                            noteDeclType(*vd2);   // typeof sees the signedness given here (#707)
                            if (vd2->funcPtrSig)
                                vd2->funcPtrSig->returnIsSigned = isUnsig ? false : (vd2->funcPtrSig->returnIsSigned || isSig);
                        }
                    }
                }
                flushPending(*unit);
                unit->topLevelDecls.push_back(std::move(decl));
                continue;
            }

            // T (*name(params))(sig): a function returning a function pointer (#752)
            if (returnsFuncPtrDeclarator(tokens, look)) {
                while (match(TokenType::EXTERN) || match(TokenType::STATIC) || match(TokenType::NORETURN) ||
                       match(TokenType::FASTCALL) || match(TokenType::INTERRUPT) || match(TokenType::NAKED) ||
                       match(TokenType::REGPARM) || match(TokenType::INLINE) || match(TokenType::FAR) || match(TokenType::NEAR));
                while (match(TokenType::VOLATILE) || match(TokenType::CONST) || match(TokenType::RESTRICT) || match(TokenType::AUTO) || match(TokenType::REGISTER) || match(TokenType::INLINE) || match(TokenType::FASTCALL) || match(TokenType::INTERRUPT) || match(TokenType::NAKED) || match(TokenType::REGPARM) || match(TokenType::SIGNED) || match(TokenType::UNSIGNED) || tryParseAttribute() || match(TokenType::EXTENSION));
                auto decl = parseFunctionDeclaration();
                // ('signed'/'unsigned' were the returned function's: this one returns a pointer)
                decl->isNoreturn = isNR;
                decl->isFastcall = isFC;
                decl->isInterrupt = isInterrupt;
                decl->isNaked = isNaked;
                decl->isFar = decl->isFar || isFarSpec;
                decl->isRegparm = isRegparm;
                decl->isInline = isInlineFunc;
                // extern without a body, or gnu89's extern inline (its body only for
                // inlining; the plain definition is the function), is no definition;
                // extern with a body is an ordinary one (C11 6.9.1)
                if (isExtern && (!decl->body || isInlineFunc)) decl->isPrototype = true;  // (#832)
                decl->isStatic = isStatic;
                flushPending(*unit);
                unit->topLevelDecls.push_back(std::move(decl));
            }
            else if (look < tokens.size() && tokens[look].type == TokenType::IDENTIFIER) {
                look++;
                if (look < tokens.size() && tokens[look].type == TokenType::OPEN_PAREN) {
                    while (match(TokenType::EXTERN) || match(TokenType::STATIC) || match(TokenType::NORETURN) ||
                           match(TokenType::FASTCALL) || match(TokenType::INTERRUPT) || match(TokenType::NAKED) ||
                           match(TokenType::REGPARM) || match(TokenType::INLINE) || match(TokenType::FAR) || match(TokenType::NEAR));
                    while (match(TokenType::VOLATILE) || match(TokenType::CONST) || match(TokenType::RESTRICT) || match(TokenType::AUTO) || match(TokenType::REGISTER) || match(TokenType::INLINE) || match(TokenType::FASTCALL) || match(TokenType::INTERRUPT) || match(TokenType::NAKED) || match(TokenType::REGPARM) || match(TokenType::SIGNED) || match(TokenType::UNSIGNED) || match(TokenType::ZP) || match(TokenType::ABS) || match(TokenType::FAR) || match(TokenType::NEAR) || tryParseAttribute() || match(TokenType::EXTENSION));
                    auto decl = parseFunctionDeclaration();
                    if (isSig) decl->isSigned = true;  // 'signed'/'unsigned' were consumed with the qualifiers above
                    if (isUnsig) decl->isSigned = false;
                    decl->isNoreturn = isNR;
                    decl->isFastcall = isFC;
                    decl->isInterrupt = isInterrupt;
                    decl->isNaked = isNaked;
                    decl->isFar = decl->isFar || isFarSpec;
                    decl->isRegparm = isRegparm;
                    decl->isInline = isInlineFunc;
                    if (isExtern && (!decl->body || isInlineFunc)) decl->isPrototype = true;  // (#832)
                    decl->isStatic = isStatic;
                    flushPending(*unit);
                    unit->topLevelDecls.push_back(std::move(decl));
                } else {
                    while (match(TokenType::EXTERN) || match(TokenType::STATIC) || match(TokenType::NORETURN) ||
                           match(TokenType::FASTCALL) || match(TokenType::INTERRUPT) || match(TokenType::NAKED) ||
                           match(TokenType::REGPARM) || match(TokenType::INLINE) || match(TokenType::FAR) || match(TokenType::NEAR));
                    // NOTE: ZP/ABS/FAR are handled in parseTypeSpecifier, not here
                    while (match(TokenType::VOLATILE) || match(TokenType::CONST) || match(TokenType::RESTRICT) || match(TokenType::AUTO) || match(TokenType::REGISTER) || match(TokenType::INLINE) || match(TokenType::FASTCALL) || match(TokenType::INTERRUPT) || match(TokenType::NAKED) || match(TokenType::REGPARM) || match(TokenType::SIGNED) || match(TokenType::UNSIGNED) || match(TokenType::STRIPED) || tryParseAttribute() || match(TokenType::EXTENSION));
                    auto decl = parseVariableDeclaration(isVol, isConst, isStatic, false, isStriped);
                    if (auto* vd = dynamic_cast<VariableDeclaration*>(decl.get())) {
                        vd->isGlobal = true;
                        vd->isSigned = isUnsig ? false : (vd->isSigned || isSig);
                        vd->isPlainUnsigned = vd->isPlainUnsigned && !isSig && !isUnsig && !vd->isSigned;
                        noteDeclType(*vd);   // typeof sees the signedness given here (#707)
                        vd->isExtern = isExtern;
                        vd->isStatic = isStatic;
                    } else if (auto* cs = dynamic_cast<CompoundStatement*>(decl.get())) {
                        for (auto& s : cs->statements) {
                            if (auto* vd2 = dynamic_cast<VariableDeclaration*>(s.get())) {
                                vd2->isGlobal = true;
                                vd2->isSigned = isUnsig ? false : (vd2->isSigned || isSig);
                                vd2->isPlainUnsigned = vd2->isPlainUnsigned && !isSig && !isUnsig && !vd2->isSigned;
                                noteDeclType(*vd2);   // typeof sees the signedness given here (#707)
                                vd2->isExtern = isExtern;
                                vd2->isStatic = isStatic;
                            }
                        }
                    }
                    flushPending(*unit);
                    unit->topLevelDecls.push_back(std::move(decl));
                }
            } else {
                while (match(TokenType::EXTERN) || match(TokenType::STATIC) || match(TokenType::NORETURN) ||
                       match(TokenType::FASTCALL) || match(TokenType::INTERRUPT) || match(TokenType::NAKED) ||
                       match(TokenType::REGPARM) || match(TokenType::INLINE) || match(TokenType::FAR) || match(TokenType::NEAR));
                while (match(TokenType::VOLATILE) || match(TokenType::CONST) || match(TokenType::RESTRICT) || match(TokenType::AUTO) || match(TokenType::SIGNED) || match(TokenType::UNSIGNED) || tryParseAttribute() || match(TokenType::EXTENSION));
                auto decl = parseFunctionDeclaration();
                if (isSig) decl->isSigned = true;  // 'signed'/'unsigned' were consumed with the qualifiers above
                    if (isUnsig) decl->isSigned = false;
                decl->isNoreturn = isNR;
                decl->isFastcall = isFC;
                decl->isInterrupt = isInterrupt;
                decl->isNaked = isNaked;
                decl->isFar = decl->isFar || isFarSpec;
                    decl->isRegparm = isRegparm;
                    decl->isInline = isInlineFunc;
                    if (isExtern && (!decl->body || isInlineFunc)) decl->isPrototype = true;  // (#832)
                flushPending(*unit);
                unit->topLevelDecls.push_back(std::move(decl));
            }
        } else {
            // 'signed' / 'unsigned' alone before a parenthesized declarator
            // (unsigned (*fp)(long), unsigned (*t[2])(int)): 'int' is meant
            // (C17 6.7.2p2); parse it again with the keyword in place
            if ((isSig || isUnsig) && look < tokens.size() && tokens[look].type == TokenType::OPEN_PAREN) {
                Token intTok = tokens[look];
                intTok.type = TokenType::INT;
                intTok.value = "int";
                insertTokens(look, {intTok});
                continue;
            }
            // Implicit int: if we have qualifiers but no type keyword, and next
            // is IDENTIFIER followed by ; or = or , or [ → treat as "int" declaration
            if (look < tokens.size() && tokens[look].type == TokenType::IDENTIFIER &&
                !isTypedef(tokens[look].value) &&
                look + 1 < tokens.size() &&
                (tokens[look+1].type == TokenType::SEMICOLON ||
                 tokens[look+1].type == TokenType::EQUALS ||
                 tokens[look+1].type == TokenType::COMMA ||
                 tokens[look+1].type == TokenType::OPEN_SQUARE ||
                 tokens[look+1].type == TokenType::OPEN_PAREN)) { // implicit int function
                // Check if it's a function (IDENTIFIER followed by '(') or variable
                if (tokens[look+1].type == TokenType::OPEN_PAREN) {
                    // Implicit int function: static inline f(...) → static inline int f(...)
                    while (match(TokenType::EXTERN) || match(TokenType::STATIC) || match(TokenType::NORETURN) ||
                           match(TokenType::FASTCALL) || match(TokenType::INTERRUPT) || match(TokenType::NAKED) ||
                           match(TokenType::REGPARM) || match(TokenType::INLINE) || match(TokenType::FAR) || match(TokenType::NEAR));
                    while (match(TokenType::VOLATILE) || match(TokenType::CONST) || match(TokenType::RESTRICT) || match(TokenType::AUTO) || match(TokenType::REGISTER) || match(TokenType::INLINE) || match(TokenType::SIGNED) || match(TokenType::UNSIGNED) || tryParseAttribute() || match(TokenType::EXTENSION));
                    auto decl = parseFunctionDeclaration();
                    if (isSig) decl->isSigned = true;  // 'signed'/'unsigned' were consumed with the qualifiers above
                    if (isUnsig) decl->isSigned = false;
                    decl->isStatic = isStatic;
                    decl->isInline = isInlineFunc;
                    if (isExtern && (!decl->body || isInlineFunc)) decl->isPrototype = true;  // (#832)
                    flushPending(*unit);
                    unit->topLevelDecls.push_back(std::move(decl));
                    continue;
                }
                while (match(TokenType::EXTERN) || match(TokenType::STATIC) || match(TokenType::NORETURN) ||
                       match(TokenType::FASTCALL) || match(TokenType::INTERRUPT) || match(TokenType::NAKED) ||
                       match(TokenType::REGPARM) || match(TokenType::INLINE) || match(TokenType::FAR) || match(TokenType::NEAR));
                while (match(TokenType::VOLATILE) || match(TokenType::CONST) || match(TokenType::RESTRICT) || match(TokenType::AUTO) || match(TokenType::REGISTER) || match(TokenType::SIGNED) || match(TokenType::UNSIGNED) || match(TokenType::STRIPED) || tryParseAttribute() || match(TokenType::EXTENSION));
                auto decl = parseVariableDeclaration(isVol, isConst, isStatic, false, isStriped);
                if (auto* vd = dynamic_cast<VariableDeclaration*>(decl.get())) {
                    vd->isGlobal = true;
                    vd->isExtern = isExtern;
                    vd->isSigned = isUnsig ? false : (vd->isSigned || isSig || signedDefault); // implicit int follows the active default
                    vd->isPlainUnsigned = vd->isPlainUnsigned && !isSig && !isUnsig && !vd->isSigned;
                    noteDeclType(*vd);   // typeof sees the signedness given here (#707)
                }
                flushPending(*unit);
                unit->topLevelDecls.push_back(std::move(decl));
                continue;
            }
            while (match(TokenType::EXTERN) || match(TokenType::STATIC) || match(TokenType::NORETURN) ||
                   match(TokenType::FASTCALL) || match(TokenType::INTERRUPT) || match(TokenType::NAKED) ||
                   match(TokenType::REGPARM) || match(TokenType::INLINE) || match(TokenType::FAR) || match(TokenType::NEAR));
            while (match(TokenType::VOLATILE) || match(TokenType::CONST) || match(TokenType::RESTRICT) || match(TokenType::AUTO) || match(TokenType::SIGNED) || match(TokenType::UNSIGNED) || tryParseAttribute() || match(TokenType::EXTENSION));
            auto decl = parseFunctionDeclaration();
            if (isSig) decl->isSigned = true;  // 'signed'/'unsigned' were consumed with the qualifiers above
                    if (isUnsig) decl->isSigned = false;
            decl->isNoreturn = isNR;
            decl->isFastcall = isFC;
            decl->isInterrupt = isInterrupt;
            decl->isNaked = isNaked;
            decl->isFar = decl->isFar || isFarSpec;
            decl->isRegparm = isRegparm;
            decl->isInline = isInlineFunc;
            if (isExtern && (!decl->body || isInlineFunc)) decl->isPrototype = true;  // (#832)
            decl->isStatic = isStatic;
            flushPending(*unit);
            unit->topLevelDecls.push_back(std::unique_ptr<Statement>(std::move(decl)));
        }
    }
    if (usesJsr_) {
        // __jsr's target functions: declared, and not defined in this unit
        // (cc45's own call graph does not see a jsr in assembly; ln45 sees
        // one into another object)
        for (const auto& [name, tok] : jsrTargets_) {
            bool declared = false, defined = false;
            for (const auto& d : unit->topLevelDecls)
                if (auto* f = dynamic_cast<FunctionDeclaration*>(d.get()); f && f->name == name) {
                    declared = true;
                    if (f->body) defined = true;
                }
            if (!declared || defined)
                throw std::runtime_error(formatDiagnostic(tok.sourceFile, tok.line, tok.column, Severity::Error,
                    defined ? "'" + name + "' is a C function of this file: call it (" + name + "()), not __jsr"
                            : "the target of " + tok.value + " is an address or a function declared extern ('" + name + "' is neither)"));
        }
        // the register bytes: extern volatile, at the unit's start
        static const std::pair<const char*, const char*> regs[] = {
            {"__jsr_a", "char"}, {"__jsr_x", "char"}, {"__jsr_y", "char"}, {"__jsr_z", "char"},
            {"__jsr_c", "char"}, {"__jsr_p", "char"}, {"__jsr_ax", "int"}, {"__jsr_ay", "int"},
            {"__jsr_az", "int"}, {"__jsr_xy", "int"}, {"__jsr_q", "long"}};
        std::vector<std::unique_ptr<Statement>> decls;
        for (const auto& [n, t] : regs) {
            auto d = setPos(std::make_unique<VariableDeclaration>(t, n), tokens[0]);
            d->isGlobal = true;
            d->isExtern = true;
            d->isVolatile = true;
            decls.push_back(std::move(d));
        }
        unit->topLevelDecls.insert(unit->topLevelDecls.begin(), std::make_move_iterator(decls.begin()),
                                   std::make_move_iterator(decls.end()));
    }
    if (!nsOpen_.empty())
        throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error,
            "expected '}' at the end of namespace '" + nsJoin(nsPath_.size(), "::") + "'"));
    if (pendingBudget_.set())   // (#773: on the file's last declaration, not a function)
        throw std::runtime_error(formatDiagnostic(pendingBudget_.file, pendingBudget_.line, pendingBudget_.column,
            Severity::Error, "__budget(...) applies to a function or to a block in one"));
    unusedCarry();
    return unit;
}

// __jsr(target[, .R = value]...[, .R -> lvalue]...)[.R], __jsr_raw(...),
// __jmp(target[, .R = value]...): a call of an address with the CPU's
// registers. The values go to the register bytes (or straight into the
// assembly when constant), one inline assembly block loads the registers,
// calls (an address in the ROM, $C000 and up, through __rom_calli: the ROM's
// base page and stack) and saves the registers, and the results are read
// from the bytes:
//   ({ __jsr_a = v; asm("lda ___jsr_a\n jsr $FFD2\n sta ___jsr_a"); __jsr_a; })
std::unique_ptr<Expression> Parser::parseJsr() {
    const Token& kw = advance();
    std::string what = kw.value;
    bool isJmp = what == "__jmp", raw = what == "__jsr_raw";
    expect(TokenType::OPEN_PAREN, "Expected '(' after " + what);
    usesJsr_ = true;
    auto err = [&](const Token& t, const std::string& m) {
        return std::runtime_error(formatDiagnostic(t.sourceFile, t.line, t.column, Severity::Error, what + ": " + m));
    };
    // the target: a constant address or a function declared extern
    std::string target;
    bool rom = false;
    const Token& targetTok = peek();
    {
        auto t = parseConditional();
        long a;
        if (evalConstInt(t.get(), a)) {
            if (a < 0 || a > 0xFFFF) throw err(targetTok, "the address is not 16 bits");
            char b[8];
            snprintf(b, sizeof b, "$%04lX", a);
            target = b;
            rom = !raw && a >= 0xC000;
        } else if (auto* v = dynamic_cast<VariableReference*>(t.get())) {
            target = "_" + v->name;
            jsrTargets_.push_back({v->name, kw});
        } else {
            throw err(targetTok, "the target is not a constant address or a function name");
        }
    }
    // the registers: storage, its registers byte by byte
    struct Reg { const char* store; const char* regs; };
    static const std::map<std::string, Reg> regTable = {
        {"A", {"__jsr_a", "a"}}, {"X", {"__jsr_x", "x"}}, {"Y", {"__jsr_y", "y"}}, {"Z", {"__jsr_z", "z"}},
        {"AX", {"__jsr_ax", "ax"}}, {"AY", {"__jsr_ay", "ay"}}, {"AZ", {"__jsr_az", "az"}}, {"XY", {"__jsr_xy", "xy"}},
        {"Q", {"__jsr_q", "axyz"}}, {"AXYZ", {"__jsr_q", "axyz"}}};
    static const std::map<std::string, int> flagBits = {{"Carry", 0}, {"Zero", 1}, {"Overflow", 6}, {"Negative", 7}};
    auto body = setPos(std::make_unique<CompoundStatement>(), kw);
    std::string loads, carryIn;
    std::set<char> loaded;
    struct Out { std::string reg; std::unique_ptr<Expression> lvalue; };
    std::vector<Out> outs;
    auto readReg = [&](const std::string& r, const Token& at) -> std::unique_ptr<Expression> {
        if (auto it = regTable.find(r); it != regTable.end())
            return setPos(std::make_unique<VariableReference>(it->second.store), at);
        auto fb = flagBits.find(r);
        auto p = setPos(std::make_unique<VariableReference>("__jsr_p"), at);
        std::unique_ptr<Expression> e = std::move(p);
        if (fb->second) e = setPos(std::make_unique<BinaryOperation>(">>", std::move(e), setPos(std::make_unique<IntegerLiteral>(fb->second), at)), at);
        return setPos(std::make_unique<BinaryOperation>("&", std::move(e), setPos(std::make_unique<IntegerLiteral>(1), at)), at);
    };
    std::set<std::string> outRegs;
    // the values set before the block, by register (a lone 8-bit one may be
    // given straight to its register: __cpu.R = v, #344)
    std::vector<std::pair<std::string, std::unique_ptr<Expression>>> regValues;
    bool carryUsesA = false;
    while (match(TokenType::COMMA)) {
        expect(TokenType::DOT, "Expected '.' and a register (.A = value, .X -> variable)");
        const Token& rt = expect(TokenType::IDENTIFIER, "Expected a register after '.'");
        std::string r = rt.value;
        bool isReg = regTable.count(r), isFlag = flagBits.count(r);
        if (!isReg && !isFlag) throw err(rt, "'" + r + "' is not a register (A X Y Z AX AY AZ XY Q) or flag (Carry Zero Overflow Negative)");
        if (match(TokenType::ARROW)) {
            if (isJmp) throw err(rt, "__jmp does not return: no results");
            outs.push_back({r, parseConditional()});
            outRegs.insert(r);
            continue;
        }
        expect(TokenType::EQUALS, "Expected '=' (a value) or '->' (a result) after ." + r);
        auto v = parseConditional();
        long c;
        bool isConst = evalConstInt(v.get(), c);
        if (isFlag) {
            if (r != "Carry") throw err(rt, "only the Carry flag can be given a value");
            if (!carryIn.empty()) throw err(rt, ".Carry given twice");
            if (isConst) carryIn = c ? " sec\n" : " clc\n";
            else {
                body->statements.push_back(setPos(std::make_unique<ExpressionStatement>(setPos(std::make_unique<Assignment>(
                    setPos(std::make_unique<VariableReference>("__jsr_c"), rt), std::move(v)), rt)), rt));
                carryIn = " lda ___jsr_c\n cmp #1\n";   // (C = the value is not 0)
                carryUsesA = true;
            }
            continue;
        }
        const Reg& g = regTable.at(r);
        std::string regs = g.regs;
        for (char ch : regs)
            if (!loaded.insert(ch).second) throw err(rt, std::string("register ") + (char)toupper(ch) + " is given twice");
        if (!isConst) {
            regValues.push_back({r, std::move(v)});
            continue;
        }
        for (size_t i = 0; i < regs.size(); i++) {
            std::string ld = std::string(" ld") + regs[i];
            if (isConst) {
                char b[16];
                snprintf(b, sizeof b, " #$%02lX", (c >> (8 * i)) & 0xFF);
                loads += ld + b + "\n";
            } else {
                loads += ld + " ___" + std::string(g.store).substr(2) + (i ? "+" + std::to_string(i) : "") + "\n";
            }
        }
    }
    expect(TokenType::CLOSE_PAREN, "Expected ')' after " + what);
    // the values computed before the block: through the register bytes, or
    // one 8-bit register (nothing else loaded through A) directly
    bool direct = regValues.size() == 1 && regValues[0].first.size() == 1 && !carryUsesA;
    for (auto& [r, v] : regValues) {
        const Reg& g = regTable.at(r);
        if (direct) {
            body->statements.push_back(setPos(std::make_unique<ExpressionStatement>(setPos(std::make_unique<Assignment>(
                setPos(std::make_unique<CpuRegisterAccess>(r), kw), std::move(v)), kw)), kw));
            continue;
        }
        body->statements.push_back(setPos(std::make_unique<ExpressionStatement>(setPos(std::make_unique<Assignment>(
            setPos(std::make_unique<VariableReference>(g.store), kw), std::move(v)), kw)), kw));
        std::string regs = g.regs;
        for (size_t i = 0; i < regs.size(); i++)
            loads += std::string(" ld") + regs[i] + " ___" + std::string(g.store).substr(2) + (i ? "+" + std::to_string(i) : "") + "\n";
    }
    // .R after the call: its value
    std::string resultReg;
    Token resultTok = kw;
    if (!isJmp && peek().type == TokenType::DOT && pos + 1 < tokens.size() && tokens[pos + 1].type == TokenType::IDENTIFIER &&
        (regTable.count(tokens[pos + 1].value) || flagBits.count(tokens[pos + 1].value))) {
        advance();
        resultTok = advance();
        resultReg = resultTok.value;
    }
    // the registers saved after the call: those asked for
    std::set<std::string> saves = outRegs;
    if (!resultReg.empty()) saves.insert(resultReg);
    std::string stores;
    bool flags = false;
    std::set<std::string> stored;
    for (const auto& r : saves) {
        if (flagBits.count(r)) { flags = true; continue; }
        const Reg& g = regTable.at(r);
        if (!stored.insert(g.store).second) continue;
        std::string regs = g.regs;
        for (size_t i = 0; i < regs.size(); i++)
            stores += std::string(" st") + regs[i] + " ___" + std::string(g.store).substr(2) + (i ? "+" + std::to_string(i) : "") + "\n";
    }
    if (flags) stores = " php\n" + stores + " pla\n sta ___jsr_p\n";
    // the call
    std::string code;
    if (rom && !isJmp) {
        // (the routine's address in the word after the JSR)
        code = carryIn + loads + " jsr __rom_calli\n .word " + target + "\n" + stores;
    } else {
        std::string ext = target[0] == '_' ? " .extern " + target + "\n" : "";
        code = ext + carryIn + loads + (isJmp && rom ? " jsr __bp_rom\n" : "") + (isJmp ? " jmp " : " jsr ") + target + "\n" + stores;
    }
    std::string text = code;
    while (!text.empty() && text.back() == '\n') text.pop_back();
    body->statements.push_back(setPos(std::make_unique<AsmStatement>(text), kw));
    for (auto& o : outs)
        body->statements.push_back(setPos(std::make_unique<ExpressionStatement>(setPos(std::make_unique<Assignment>(
            std::move(o.lvalue), readReg(o.reg, kw)), kw)), kw));
    auto se = setPos(std::make_unique<StatementExpression>(), kw);
    se->body = std::move(body);
    if (!resultReg.empty()) se->result = readReg(resultReg, resultTok);
    return se;
}

void Parser::insertTokens(size_t at, const std::vector<Token>& v) {
    if (tokens.size() + v.size() > tokens.capacity())
        throw std::runtime_error(formatDiagnostic(tokens[at].sourceFile, tokens[at].line, tokens[at].column, Severity::Error,
            "too many declarations with several declarators in this file; declare these functions separately"));
    tokens.insert(tokens.begin() + at, v.begin(), v.end());
}

// using Name = type-name; (#798) is the typedef it is the same as: the tokens
// rewritten in place to typedef <type-name with Name where an abstract
// declarator's name goes> ;, one token shorter (using and = dropped, typedef
// added), so pos moves one on. A name goes after the specifiers and inside
// any grouping parentheses, after the stars and qualifiers: int (*)(int) is
// int (*Name)(int), unsigned int[2] unsigned int Name[2], char __far * char
// __far *Name, void(int) void Name(int). using is not a keyword: only
// using <identifier> = is taken.
// default arguments (#808): a declaration's defaults merged with the earlier
// ones of the function (one may add defaults, not give one again)
void Parser::registerDefaults(const std::string& fname, const Token& at) {
    std::vector<std::vector<Token>> mine = lastParamDefaults_;
    lastParamDefaults_.clear();
    auto it = funcDefaults_.find(fname);
    if (mine.empty() && it == funcDefaults_.end()) return;
    std::vector<std::vector<Token>>& have = funcDefaults_[fname];
    if (have.size() < mine.size()) have.resize(mine.size());
    for (size_t i = 0; i < mine.size(); i++) {
        if (mine[i].empty()) continue;
        if (!have[i].empty())
            throw std::runtime_error(formatDiagnostic(mine[i][0].sourceFile, mine[i][0].line, mine[i][0].column,
                Severity::Error, "a default value for parameter " + std::to_string(i + 1) + " of '" + fname +
                "' is given again (only one declaration may give it)"));
        have[i] = mine[i];
    }
    for (size_t i = 1; i < have.size(); i++)
        if (!have[i - 1].empty() && have[i].empty())
            throw std::runtime_error(formatDiagnostic(at.sourceFile, at.line, at.column, Severity::Error,
                "parameter " + std::to_string(i + 1) + " of '" + fname +
                "' needs a default value: the one before it has one"));
}

// a call with fewer arguments than the parameters: the defaults of the rest
// are put in as written, each in parentheses, before the ')' (pos at it)
void Parser::fillDefaultArgs(const std::string& fname, FunctionCall& call) {
    auto it = funcDefaults_.find(fname);
    if (it == funcDefaults_.end() || peek().type != TokenType::CLOSE_PAREN) return;
    const auto& defs = it->second;
    size_t got = call.arguments.size();
    if (got >= defs.size() || defs[got].empty()) return;   // (too few: the call's error)
    Token close = peek();
    std::vector<Token> ins;
    auto punct = [&](TokenType t, const char* v) { Token k = close; k.type = t; k.value = v; ins.push_back(k); };
    for (size_t i = got; i < defs.size(); i++) {
        if (i > 0) punct(TokenType::COMMA, ",");
        punct(TokenType::OPEN_PAREN, "(");
        ins.insert(ins.end(), defs[i].begin(), defs[i].end());
        punct(TokenType::CLOSE_PAREN, ")");
    }
    insertTokens(pos, ins);
    if (got > 0) expect(TokenType::COMMA, "Expected ','");
    do {
        call.arguments.push_back(parseExpression());
    } while (match(TokenType::COMMA));
}

// auto x = e (#811): x takes e's type after lvalue conversion (an array or a
// string a pointer to its element); the specifiers' const is the variable's
void Parser::deduceAutoType(VariableDeclaration& decl, const Token& at, std::string& type, bool& isSigned,
                            int& basePtrLevel, int& ptrLevel) {
    auto fail = [&](const std::string& why) {
        throw std::runtime_error(formatDiagnostic(at.sourceFile, at.line, at.column, Severity::Error, why));
    };
    if (decl.pointerLevel != 0 || !decl.arrayDims.empty())
        fail("'auto' declares '" + decl.name + "' with the initializer's type: no '*' or '[]' with it");
    if (!decl.initializer)
        fail("'auto' needs an initializer to take the type of '" + decl.name + "' from");
    if (dynamic_cast<InitializerList*>(decl.initializer.get()))
        fail("'auto' takes the type of '" + decl.name + "' from an expression, not a braced list");
    DeclType dt = decayType(typeofExpr(decl.initializer.get()));
    if (!dt.known)
        fail("the type of '" + decl.name + "' cannot be worked out from its initializer: give the type");
    if (dt.type == "void" && dt.ptrLevel == 0)
        fail("'" + decl.name + "' cannot take the type 'void' of its initializer");
    decl.type = type = dt.type;
    decl.pointerLevel = ptrLevel = basePtrLevel = dt.ptrLevel;
    decl.isSigned = isSigned = dt.isSigned;
    decl.isPlainUnsigned = false;
    // const auto p = &x: the pointer is const, not what it points to
    if (dt.ptrLevel > 0 && decl.isConst) { decl.isConst = false; decl.isPointerConst = true; }
    if (dt.ptrLevel > 0 && decl.isVolatile) decl.pointeeVolatile = false;
}

// C23 auto x = e (#811): auto among a declaration's specifiers with no type
// specifier, before a name and '=', is the type of the initializer; the
// auto token becomes __auto_type (GCC's). auto int x keeps its C meaning.
bool Parser::rewriteAuto() {
    size_t j = pos, autoAt = 0;
    bool seen = false;
    for (; j < tokens.size(); j++) {
        TokenType t = tokens[j].type;
        if (t == TokenType::AUTO) { autoAt = j; seen = true; continue; }
        if (t == TokenType::STATIC || t == TokenType::CONST || t == TokenType::VOLATILE ||
            t == TokenType::REGISTER || t == TokenType::EXTERN || t == TokenType::RESTRICT) continue;
        break;
    }
    while (seen && j < tokens.size() && tokens[j].type == TokenType::STAR) j++;   // (auto *p: an error there)
    if (!seen || j + 1 >= tokens.size() || tokens[j].type != TokenType::IDENTIFIER || isTypedef(tokens[j].value))
        return false;
    TokenType n = tokens[j + 1].type;
    if (n != TokenType::EQUALS && n != TokenType::SEMICOLON && n != TokenType::COMMA && n != TokenType::OPEN_SQUARE)
        return false;
    // (auto x; / auto x[2]: no initializer to take the type from: the error
    // comes from the declaration)
    tokens[autoAt].type = TokenType::IDENTIFIER;
    tokens[autoAt].value = "__auto_type";
    return true;
}

bool Parser::rewriteUsingAlias() {
    if (pos + 3 >= tokens.size() || tokens[pos].type != TokenType::IDENTIFIER || tokens[pos].value != "using" ||
        tokens[pos + 1].type != TokenType::IDENTIFIER || tokens[pos + 2].type != TokenType::EQUALS)
        return false;
    size_t a = pos + 3;   // the type-name
    size_t semi = a;
    int depth = 0;
    for (; semi < tokens.size(); ++semi) {
        TokenType t = tokens[semi].type;
        if (t == TokenType::END_OF_FILE) break;
        if (t == TokenType::OPEN_PAREN || t == TokenType::OPEN_SQUARE || t == TokenType::OPEN_BRACE) depth++;
        else if (t == TokenType::CLOSE_PAREN || t == TokenType::CLOSE_SQUARE || t == TokenType::CLOSE_BRACE) depth--;
        else if (t == TokenType::SEMICOLON && depth == 0) break;
    }
    if (semi >= tokens.size() || tokens[semi].type != TokenType::SEMICOLON)
        throw std::runtime_error(formatDiagnostic(tokens[pos].sourceFile, tokens[pos].line, tokens[pos].column, Severity::Error,
            "Expected ';' after 'using " + tokens[pos + 1].value + " = type'"));
    if (semi == a)
        throw std::runtime_error(formatDiagnostic(tokens[a].sourceFile, tokens[a].line, tokens[a].column, Severity::Error,
            "Expected a type after 'using " + tokens[pos + 1].value + " ='"));
    auto skipGroup = [&](size_t i) {   // i at an opening bracket: past its match
        int d = 0;
        for (; i < semi; ++i) {
            TokenType t = tokens[i].type;
            if (t == TokenType::OPEN_PAREN || t == TokenType::OPEN_SQUARE || t == TokenType::OPEN_BRACE) d++;
            else if (t == TokenType::CLOSE_PAREN || t == TokenType::CLOSE_SQUARE || t == TokenType::CLOSE_BRACE) {
                if (--d == 0) return i + 1;
            }
        }
        return i;
    };
    // the specifiers: up to the first * ( [ that is not a keyword's own argument
    size_t i = a;
    while (i < semi) {
        TokenType t = tokens[i].type;
        if (t == TokenType::OPEN_BRACE) { i = skipGroup(i); continue; }
        if (t == TokenType::STAR || t == TokenType::OPEN_PAREN || t == TokenType::OPEN_SQUARE) break;
        bool takesArg = t == TokenType::TYPEOF || t == TokenType::ATTRIBUTE || t == TokenType::ALIGNAS ||
                        t == TokenType::INT_N || t == TokenType::UINT_N;
        i++;
        if (takesArg && i < semi && tokens[i].type == TokenType::OPEN_PAREN) i = skipGroup(i);
    }
    // the abstract declarator: into grouping parentheses, past stars and qualifiers
    while (i < semi) {
        TokenType t = tokens[i].type;
        if (t == TokenType::STAR || t == TokenType::CONST || t == TokenType::VOLATILE || t == TokenType::RESTRICT ||
            t == TokenType::FAR || t == TokenType::NEAR) { i++; continue; }
        if (t == TokenType::ATTRIBUTE) {
            i++;
            if (i < semi && tokens[i].type == TokenType::OPEN_PAREN) i = skipGroup(i);
            continue;
        }
        if (t == TokenType::OPEN_PAREN && i + 1 < semi &&
            (tokens[i + 1].type == TokenType::STAR || tokens[i + 1].type == TokenType::OPEN_PAREN)) { i++; continue; }
        break;
    }
    Token kw = tokens[pos];
    kw.type = TokenType::TYPEDEF;
    kw.value = "typedef";
    Token name = tokens[pos + 1];
    // typedef, the type's tokens up to i, the name, the rest: into [pos+1, semi)
    std::vector<Token> out;
    out.reserve(semi - pos);
    out.push_back(kw);
    for (size_t k = a; k < i; ++k) out.push_back(tokens[k]);
    out.push_back(name);
    for (size_t k = i; k < semi; ++k) out.push_back(tokens[k]);
    std::copy(out.begin(), out.end(), tokens.begin() + pos + 1);
    pos++;
    return true;
}

// if / switch with an initializer (#805): (init; cond), init a declaration or
// an expression statement, or (T x = e), the declaration as the condition
// (C++), whose condition is then x. After the '('; the initializer parsed
// (it ends with its ';'), pos at the condition; nullptr without one.
std::unique_ptr<Statement> Parser::parseConditionInit() {
    size_t close = pos, semi = 0, eq = 0;
    int depth = 0;
    for (; close < tokens.size(); ++close) {
        TokenType t = tokens[close].type;
        if (t == TokenType::END_OF_FILE) return nullptr;
        if (t == TokenType::OPEN_PAREN || t == TokenType::OPEN_SQUARE || t == TokenType::OPEN_BRACE) depth++;
        else if (t == TokenType::CLOSE_PAREN || t == TokenType::CLOSE_SQUARE || t == TokenType::CLOSE_BRACE) {
            if (depth == 0) break;
            depth--;
        } else if (depth == 0 && t == TokenType::SEMICOLON && !semi) semi = close;
        else if (depth == 0 && t == TokenType::EQUALS && !eq) eq = close;
    }
    if (close >= tokens.size()) return nullptr;
    if (!semi) {
        // (T x = e): a declaration where the condition is
        TokenType t = peek().type;
        bool declStart = t == TokenType::INT || t == TokenType::SHORT || t == TokenType::LONG || t == TokenType::CHAR ||
            t == TokenType::BOOL || t == TokenType::VOID || t == TokenType::TYPEOF || t == TokenType::FLOAT ||
            t == TokenType::DOUBLE || t == TokenType::COMPLEX || t == TokenType::INT_N || t == TokenType::UINT_N ||
            t == TokenType::UNSIGNED || t == TokenType::SIGNED || t == TokenType::STRUCT || t == TokenType::UNION ||
            t == TokenType::ENUM || t == TokenType::CONST || t == TokenType::VOLATILE || t == TokenType::REGISTER ||
            t == TokenType::STATIC || t == TokenType::AUTO || t == TokenType::FAR || t == TokenType::NEAR ||
            (t == TokenType::IDENTIFIER && isTypedef(peek().value) &&
             pos + 1 < close && tokens[pos + 1].type != TokenType::OPEN_PAREN);
        if (!declStart) return nullptr;
        if (!eq || tokens[eq - 1].type != TokenType::IDENTIFIER)
            throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error,
                "a declaration as a condition needs an initializer: (type name = value)"));
        Token sc = tokens[close];
        sc.type = TokenType::SEMICOLON;
        sc.value = ";";
        insertTokens(close, {sc, tokens[eq - 1]});   // (T x = e; x)
    }
    return parseStatement();
}

// { init; st }: the initializer's names in scope in the statement only
std::unique_ptr<Statement> Parser::wrapConditionInit(std::unique_ptr<Statement> init, std::unique_ptr<Statement> st,
                                                     const Token& at) {
    if (!init) return st;
    auto block = setPos(std::make_unique<CompoundStatement>(), at);
    block->statements.push_back(std::move(init));
    block->statements.push_back(std::move(st));
    return block;
}

// A declarator's name in parentheses, (f) or ((f)): they only group (C17
// 6.7.6), and are dropped. void (f)(int) declares f as void f(int) does; the
// parentheses keep a function-like macro f from expanding there (#376). A
// typedef name in them is a parameter list, int (T), and stays.
void Parser::unparenName(size_t at) {
    size_t k = 0;
    while (at + k < tokens.size() && tokens[at + k].type == TokenType::OPEN_PAREN) k++;
    if (k == 0 || at + 2 * k >= tokens.size()) return;
    const Token& id = tokens[at + k];
    if (id.type != TokenType::IDENTIFIER || isTypedef(id.value)) return;
    for (size_t j = 1; j <= k; j++)
        if (tokens[at + k + j].type != TokenType::CLOSE_PAREN) return;
    tokens.erase(tokens.begin() + at + k + 1, tokens.begin() + at + 2 * k + 1);
    tokens.erase(tokens.begin() + at, tokens.begin() + at + k);
}

std::unique_ptr<FunctionDeclaration> Parser::parseFunctionDeclaration() {
    const Token& startToken = peek();
    // Start of the declaration's specifiers: the caller has consumed the
    // storage class and qualifiers already (static, extern, signed, ...)
    size_t declStart = pos;
    while (declStart > 0) {
        TokenType t = tokens[declStart - 1].type;
        if (t != TokenType::STATIC && t != TokenType::EXTERN && t != TokenType::INLINE &&
            t != TokenType::SIGNED && t != TokenType::UNSIGNED && t != TokenType::CONST &&
            t != TokenType::VOLATILE && t != TokenType::RESTRICT && t != TokenType::NORETURN &&
            t != TokenType::FASTCALL && t != TokenType::INTERRUPT && t != TokenType::NAKED &&
            t != TokenType::REGPARM && t != TokenType::EXTENSION && t != TokenType::REGISTER &&
            t != TokenType::AUTO && t != TokenType::ZP && t != TokenType::ABS && t != TokenType::FAR && t != TokenType::NEAR) break;
        declStart--;
    }
    bool isNR = match(TokenType::NORETURN);
    bool isFC = match(TokenType::FASTCALL);
    bool isInterrupt = match(TokenType::INTERRUPT);
    bool isNaked = match(TokenType::NAKED);
    bool isRegparm = match(TokenType::REGPARM);
    bool isInlineFunc = match(TokenType::INLINE);
    bool isStatic = match(TokenType::STATIC);
    bool isFar = false;
    bool farReturn = false;   // T __far *f(): returns a far pointer (#68)
    bool nearReturn = false;  // T __near *f(): returns a near pointer
    int retEncoding = -1;
    std::string returnType;
    bool isSigned = false;
    int basePtrLevel = 0;

    // Skip any extra qualifiers that might precede the return type (e.g., inline static before type)
    while (match(TokenType::INLINE) || match(TokenType::STATIC) || match(TokenType::FAR)) {
        if (tokens[pos-1].type == TokenType::INLINE) isInlineFunc = true;
        if (tokens[pos-1].type == TokenType::STATIC) isStatic = true;
        if (tokens[pos-1].type == TokenType::FAR) isFar = true;
    }
    if (!ctorParse_.empty()) {
        returnType = "void";   // a constructor (#814): its name next
    } else {
        auto ts = parseTypeSpecifier();
        retEncoding = ts.encoding;   // (#778)
        // (__far among the type's qualifiers: of the function; after the
        // type of a pointer it returns, T __far *f(): a far pointer)
        if (ts.valid && ts.addressSpace == 3 && !ts.farAfterType) isFar = true;
        if (ts.valid && ts.farAfterType) farReturn = true;   // (int __far f(): a far function)
        if (ts.valid && ts.addressSpace == 4) nearReturn = true;
        if (ts.valid) {
            returnType = ts.name;
            isSigned = ts.isSigned;
            basePtrLevel = ts.pointerLevel;
        } else if (peek().type == TokenType::IDENTIFIER) {
            // C89 implicit int: function declared without return type defaults to int
            returnType = "int";
        } else {
            std::string foundStr = peek().value.empty() ? peek().typeToString() : peek().value;
            throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Expected return type (int, char, void, struct, union) for function declaration. Found '" + foundStr + "' instead."));
        }
    }
    // Skip qualifiers after the type keyword (e.g., int volatile func())
    while (match(TokenType::INLINE) || match(TokenType::STATIC)) {}
    // The specifiers shared by every declarator of the declaration
    size_t specEnd = pos;
    while (specEnd > declStart && tokens[specEnd - 1].type == TokenType::STAR) specEnd--;

    int returnPtrLevel = basePtrLevel;
    while (true) {
        if (tryParseAttribute() || match(TokenType::EXTENSION)) {
            continue;
        }
        if (match(TokenType::FASTCALL)) {    // void __fastcall__ f(...)
            isFC = true;
            continue;
        }
        if (match(TokenType::STAR)) {
            returnPtrLevel++;
            while (peek().type == TokenType::CONST || peek().type == TokenType::VOLATILE || peek().type == TokenType::RESTRICT) {
                match(TokenType::CONST) || match(TokenType::VOLATILE) || match(TokenType::RESTRICT);
            }
            continue;
        }
        break;
    }

    std::string name;
    bool isComplexDeclarator = false;

    // A function returning a function pointer (#752): T (*name(params))(sig).
    // The function's own parameters are parsed below as any function's; after
    // their ')' come the declarator's ')' and the returned pointer's (sig).
    // The result is a function pointer (void *, as a typedef'd one is)
    if (peek().type == TokenType::OPEN_PAREN && pos + 1 < tokens.size() && tokens[pos + 1].type == TokenType::STAR) {
        isComplexDeclarator = true;
        advance(); // consume '('
        advance(); // consume '*'
        while (match(TokenType::VOLATILE) || match(TokenType::CONST) || match(TokenType::RESTRICT)) {}
        name = expect(TokenType::IDENTIFIER, "Expected function name").value;
    }
    else if (peek().type == TokenType::IDENTIFIER && peek().value == "operator") {
        advance(); // consume 'operator'
        // Consume operator symbol(s) to form the mangled name
        const Token& opTok = advance();
        std::string opName = opTok.value;
        // Handle two-character operators: ++, --, +=, ==, !=, <=, >=, <<=, >>=, etc.
        if (peek().type != TokenType::OPEN_PAREN) {
            opName += advance().value;
        }
        // Map operator symbol to safe identifier suffix
        static const std::map<std::string, std::string> opMap = {
            {"+", "add"}, {"-", "sub"}, {"*", "mul"}, {"/", "div"}, {"%", "mod"},
            {"==", "eq"}, {"!=", "ne"}, {"<", "lt"}, {">", "gt"}, {"<=", "le"}, {">=", "ge"},
            {"<<", "shl"}, {">>", "shr"}, {"&", "band"}, {"|", "bor"}, {"^", "bxor"},
            {"~", "bnot"}, {"!", "lnot"}, {"++", "inc"}, {"--", "dec"},
            {"+=", "add_assign"}, {"-=", "sub_assign"}, {"*=", "mul_assign"},
            {"/=", "div_assign"}, {"%=", "mod_assign"}, {"&=", "band_assign"},
            {"|=", "bor_assign"}, {"^=", "bxor_assign"}, {"<<=", "shl_assign"}, {">>=", "shr_assign"},
        };
        // Defer final name until we know param count (unary vs binary)
        auto it = opMap.find(opName);
        std::string opSuffix = it != opMap.end() ? it->second : opName;
        // Check if it's a unary operator (no params before ')')
        if (opName == "-" || opName == "+" || opName == "*" || opName == "&") {
            // These can be both unary and binary — peek at params
            // If next tokens are '(' ')' or '(' 'void' ')', it's unary
            size_t peekPos = pos; // pos is at '('
            if (peekPos + 1 < tokens.size() && tokens[peekPos].type == TokenType::OPEN_PAREN &&
                tokens[peekPos + 1].type == TokenType::CLOSE_PAREN) {
                // No params → unary
                static const std::map<std::string, std::string> unaryMap = {
                    {"-", "neg"}, {"+", "pos"}, {"*", "deref"}, {"&", "addr"},
                };
                auto uit = unaryMap.find(opName);
                if (uit != unaryMap.end()) opSuffix = uit->second;
            }
        }
        name = "operator_" + opSuffix;
    } else {
        name = expect(TokenType::IDENTIFIER, "Expected function name").value;
    }

    std::vector<Parameter> params;
    std::vector<std::vector<Token>> paramDefaults;   // (#808)
    bool paramTypes = false;   // a parameter type list, not () or K&R names (#721)

    {
        expect(TokenType::OPEN_PAREN, "Expected '('");
        // Handle (void) as empty parameter list
        if (peek().type == TokenType::VOID && pos + 1 < tokens.size() && tokens[pos + 1].type == TokenType::CLOSE_PAREN) {
            advance(); // consume 'void'
            paramTypes = true;
        }
        else if (peek().type != TokenType::CLOSE_PAREN) {
        auto markParamPos = [](Parameter& p, const Token& t) {
            p.sourceFile = t.sourceFile; p.line = t.line; p.column = t.column;
        };
        // (__inline_var in front of the function is the function's, a
        // parameter's its own, #776)
        struct KeepInlineVar { bool& f; bool v; ~KeepInlineVar() { f = v; } } keepInlineVar{pendingInlineVar_, pendingInlineVar_};
        do {
            pendingInlineVar_ = false;
            bool pIsVolatile = false;
            bool pPlain = false;      // no signed/unsigned written, not a typedef
            bool pIsConst = false;
            std::string pType;
            bool pIsSigned = false;
            int pBasePtrLevel = 0;
            bool pBaseRestrict = false;   // T *restrict (the type's last star)
            int pSpace = 0;
            std::vector<int> pTypedefDims;   // a typedef'd array type (typedef T pair[2])
            int pTypeStars = 0;              // the '*'s parseTypeSpecifier took
            int pTsInner = 0;                // the far pointer's pointee's own levels (#990)
            int pEncoding = -1;              // (#778)
            bool pShort = false;             // (#1351)
            bool pTsPtrConst = false;        // T *const read with the type (see below)
            // __fastcall__ void (*put)(int): parseFuncPtrParams reads it (#1335)
            while (match(TokenType::FASTCALL)) {}
            std::shared_ptr<FuncPtrSignature> pAliasSig;   // fp *pp: fp's signature (#1341)

            {
                auto ts = parseTypeSpecifier();
                pEncoding = ts.encoding;
                pShort = ts.isShort;
                if (ts.valid) {
                    paramTypes = true;
                    pSpace = ts.addressSpace;
                    pType = ts.name;
                    pIsSigned = ts.isSigned;
                    pBasePtrLevel = ts.pointerLevel;
                    pTsInner = farInnerOf(ts);
                    pPlain = !ts.fromTypedef && !ts.isUnsigned && !ts.isSigned &&
                             (ts.name == "char" || ts.name == "short" || ts.name == "int" || ts.name == "long");
                    pBaseRestrict = ts.lastStarRestrict && ts.starsParsed > 0;
                    if (ts.isVolatile) pIsVolatile = true;
                    // (T *const p: the const after the last '*' is p's own, not
                    // what it points to: *p = v is fine; #1097, Csmith's
                    // int32_t * const p_43 parameters. One after an inner '*'
                    // still counts as the pointee's, as before)
                    bool lastConst = ts.starsParsed && ts.lastStarConst;
                    if (lastConst) pTsPtrConst = true;
                    if (ts.baseConst || (ts.isConst && !lastConst)) pIsConst = true;
                    if (!ts.arrayDims.empty()) {
                        pBasePtrLevel++; // array dims decay to pointer
                        pTypedefDims = ts.arrayDims;
                        pTypeStars = ts.starsParsed;
                    }
                    if (ts.fnPtrAlias) pAliasSig = ts.funcPtrSig;
                    if (ts.isFunctionPointer) {
                        // Typedef'd function pointer parameter (the name optional in a
                        // prototype: void g(fp);, #402)
                        std::string pName = peek().type == TokenType::IDENTIFIER ? advance().value
                                                                                  : "__unnamed_fp_" + std::to_string(pos);
                        Parameter p;
                        p.type = "void";
                        p.pointerLevel = 1;
                        p.isSigned = false;
                        p.name = pName;
                        p.isVolatile = pIsVolatile;
                        p.isConst = pIsConst;
                        p.isFunctionPointer = true;
                        p.funcPtrSig = ts.funcPtrSig;
                        markParamPos(p, tokens[pos - 1]);
                        params.push_back(p);
                        continue;
                    }
                }
                else if (peek().type == TokenType::IDENTIFIER) {
                    // K&R style: parameter is just a name, type declared after ')'
                    std::string pName = advance().value;
                    params.push_back({"int", 0, false, pName, pIsVolatile, pIsConst, false, false, nullptr});
                    markParamPos(params.back(), tokens[pos - 1]);
                    continue; // skip the pointer/name parsing below
                }
                else {
                    std::string foundStr = peek().value.empty() ? peek().typeToString() : peek().value;
                    throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Expected parameter type (int, char, struct, union). Found '" + foundStr + "' instead."));
                }
            }

            int pPtrLevel = pBasePtrLevel;

            // A pointer to an array: T (*p)[N]..., T (__far *p)[N] (#347): p[i]
            // is a row of N
            if (peek().type == TokenType::OPEN_PAREN && pos + 2 < tokens.size() &&
                (tokens[pos + 1].type == TokenType::STAR ||
                 ((tokens[pos + 1].type == TokenType::FAR || tokens[pos + 1].type == TokenType::NEAR) &&
                  tokens[pos + 2].type == TokenType::STAR))) {
                size_t save = pos;
                advance();   // '('
                int space = pSpace;
                if (match(TokenType::FAR)) space = 3;
                else if (match(TokenType::NEAR)) space = 4;
                advance();   // '*'
                bool ptrConst = false;
                while (peek().type == TokenType::CONST || peek().type == TokenType::VOLATILE || peek().type == TokenType::RESTRICT)
                    if (advance().type == TokenType::CONST) ptrConst = true;
                const Token& nameTok = peek();
                std::string pName = peek().type == TokenType::IDENTIFIER ? advance().value : "__unnamed_" + std::to_string(pos);
                if (match(TokenType::CLOSE_PAREN) && peek().type == TokenType::OPEN_SQUARE) {
                    std::vector<int> dims;
                    while (match(TokenType::OPEN_SQUARE)) {
                        auto szExpr = parseExpression();
                        long cv = 1;
                        if (!evalArrayDim(szExpr.get(), cv) || cv <= 0)
                            throw std::runtime_error(formatDiagnostic(nameTok.sourceFile, nameTok.line, nameTok.column,
                                Severity::Error, "a pointer to an array needs constant dimensions"));
                        dims.push_back((int)cv);
                        expect(TokenType::CLOSE_SQUARE, "Expected ']'");
                    }
                    std::string t = pType;
                    int lvl = pPtrLevel - (pTypedefDims.empty() ? 0 : 1) + 1;
                    dims.insert(dims.end(), pTypedefDims.begin(), pTypedefDims.end());
                    Parameter p;
                    bool far = (space == 3 || space == 4) && lvl == 1;
                    if (far) { t = farArrayType(t, dims); farPointer(t, lvl, space, pIsSigned); }
                    p.type = t;
                    p.pointerLevel = lvl;
                    p.isSigned = pIsSigned;
                    p.name = pName;
                    p.isVolatile = pIsVolatile;
                    p.isConst = far ? ptrConst : pIsConst;
                    p.isPointerConst = far ? false : ptrConst;
                    if (!far) p.innerArrayDims = dims;
                    markParamPos(p, nameTok);
                    params.push_back(p);
                    continue;
                }
                pos = save;   // (a function pointer)
            }

            unparenName(pos);   // int (x)
            // Check for function pointer parameter: type (*name)(params), also
            // with the declarator in extra parentheses: type ((*name)(params))
            size_t fpParens = 0;
            while (pos + fpParens < tokens.size() && tokens[pos + fpParens].type == TokenType::OPEN_PAREN) fpParens++;
            if (fpParens > 0 && pos + fpParens < tokens.size() && tokens[pos + fpParens].type == TokenType::STAR) {
                for (size_t k = 0; k < fpParens; k++) advance(); // the '('s
                advance(); // consume '*'
                std::string pName;
                const Token& fpNameTok = peek();
                if (peek().type == TokenType::IDENTIFIER) {
                    pName = advance().value;
                } else {
                    pName = "__unnamed_fp_" + std::to_string(pos);
                }
                expect(TokenType::CLOSE_PAREN, "Expected ')' after function pointer name");
                auto sig = parseFuncPtrParams(pType, pPtrLevel, pIsSigned);
                for (size_t k = 1; k < fpParens; k++)
                    expect(TokenType::CLOSE_PAREN, "Expected ')' after function pointer declarator");
                Parameter p;
                p.type = "void";
                p.pointerLevel = 1;
                p.isSigned = false;
                p.name = pName;
                p.isVolatile = pIsVolatile;
                p.isConst = pIsConst;
                p.isFunctionPointer = true;
                p.funcPtrSig = sig;
                markParamPos(p, fpNameTok);
                params.push_back(p);
                continue;
            }

            int pInner = pTsInner;   // the far pointer's pointee's own levels (#990)
            while (match(TokenType::STAR)) {
                pPtrLevel++;
                // T * __far *p: the next '*' is the far one
                if (peek().type == TokenType::FAR || peek().type == TokenType::NEAR) {
                    pSpace = advance().type == TokenType::FAR ? 3 : 4;
                    pInner = pPtrLevel;
                }
            }
            // pair *p (typedef T pair[N]): a pointer to the array, not the
            // decayed T ** (#347); without '*' the array parameter decays to a
            // pointer to its rows
            std::vector<int> pRowDims;
            if (!pTypedefDims.empty()) {
                if (pPtrLevel - pBasePtrLevel + pTypeStars > 0) {
                    pPtrLevel--;
                    if ((pSpace == 3 || pSpace == 4) && pPtrLevel == 1) pType = farArrayType(pType, pTypedefDims);
                    else if (pPtrLevel == 1) pRowDims = pTypedefDims;
                } else {
                    pRowDims.assign(pTypedefDims.begin() + 1, pTypedefDims.end());
                }
            }

            // Handle const/volatile after * (qualifies the pointer itself)
            bool pIsPointerConst = false, pPtrVolatile = false, pRestrict = false;
            // (a const after the type's own last '*': p's, unless more '*'s follow,
            // then the pointee's as before)
            if (pTsPtrConst) { if (pPtrLevel == pBasePtrLevel) pIsPointerConst = true; else pIsConst = true; }
            while (peek().type == TokenType::CONST || peek().type == TokenType::VOLATILE || peek().type == TokenType::RESTRICT ||
                   peek().type == TokenType::ATTRIBUTE) {
                if (match(TokenType::CONST)) pIsPointerConst = true;
                else if (match(TokenType::VOLATILE)) pPtrVolatile = true;
                else if (match(TokenType::RESTRICT)) pRestrict = true;
                else if (!tryParseAttribute()) break;   // (T *__inline_var p, #776)
            }
            // volatile T *p: what p points to is volatile, not p
            if (pPtrLevel > pBasePtrLevel) pIsVolatile = pPtrVolatile;

            std::string pName;
            std::shared_ptr<Expression> pVlaSize;  // int a[n++]
            std::vector<int> pInnerDims;           // int a[][M]
            std::vector<std::shared_ptr<Expression>> pInnerDimExprs;
            const Token& pNameTok = peek();
            if (peek().type == TokenType::IDENTIFIER) {
                pName = advance().value;
            } else {
                // Unnamed parameter (valid in prototypes): void foo(int, char *)
                pName = "__unnamed_" + std::to_string(pos);
            }

            // Skip __attribute__ after parameter name
            while (tryParseAttribute()) {}

            // Array parameters: int a[], int a[N], int a[][M], int a[expr]
            // These decay to pointers per C semantics
            if (peek().type == TokenType::OPEN_SQUARE) {
                pPtrLevel++; // first [] decays to pointer
                advance(); // consume '['
                // The dimension (may be empty for []): only a non-constant one
                // matters, for its side effects (int a[n++])
                // int a[static 10], int a[restrict], int a[const restrict 4]
                while (match(TokenType::STATIC) || match(TokenType::CONST) || match(TokenType::VOLATILE) ||
                       match(TokenType::RESTRICT))
                    if (tokens[pos - 1].type == TokenType::RESTRICT) pRestrict = true;
                if (peek().type != TokenType::CLOSE_SQUARE) {
                    auto dimExpr = parseExpression();
                    long cv;
                    if (dimExpr && !evalArrayDim(dimExpr.get(), cv)) pVlaSize = std::move(dimExpr);
                }
                expect(TokenType::CLOSE_SQUARE, "Expected ']' in array parameter");
                // Additional dimensions: int a[][M], int a[2][3] — kept when
                // constant (the parameter points to an array of them)
                bool knownDims = true;
                while (peek().type == TokenType::OPEN_SQUARE) {
                    advance(); // consume '['
                    if (peek().type != TokenType::CLOSE_SQUARE) {
                        auto dimExpr = parseExpression();
                        long cv;
                        if (dimExpr && evalArrayDim(dimExpr.get(), cv) && cv > 0) {
                            pInnerDims.push_back((int)cv);
                            pInnerDimExprs.push_back(nullptr);
                        } else if (dimExpr) {
                            pInnerDims.push_back(0);  // run-time dimension
                            pInnerDimExprs.push_back(std::shared_ptr<Expression>(std::move(dimExpr)));
                        } else {
                            knownDims = false;
                        }
                    } else {
                        knownDims = false;
                    }
                    expect(TokenType::CLOSE_SQUARE, "Expected ']' in array parameter");
                }
                if (!knownDims) { pInnerDims.clear(); pInnerDimExprs.clear(); }
            }

            // Skip __attribute__ after array params
            while (tryParseAttribute()) {}

            if (farPointer(pType, pPtrLevel, pSpace, pIsSigned, pInner) && pPtrLevel == 0) {
                pIsConst = pIsPointerConst;   // (T __far *const p)
                pIsVolatile = pIsPointerConst = false;
            }
            params.push_back({pType, pPtrLevel, pIsSigned, pName, pIsVolatile, pIsConst, pIsPointerConst, false, nullptr});
            if (pAliasSig && pPtrLevel == 2) params.back().pointeeFpSig = pAliasSig;   // fp *pp (#1341)
            params.back().isPlainUnsigned = pPlain && pPtrLevel == 0;
            params.back().encoding = pEncoding;
            params.back().isShort = pShort ? 1 : 0;
            params.back().isMaybeUnused = pendingUnused_;   // (#803)
            pendingUnused_ = false;
            params.back().isInlineVar = takePendingInlineVar();   // (#776)
            params.back().isRestrict = (pRestrict || (pBaseRestrict && pPtrLevel == pBasePtrLevel)) && pPtrLevel > 0;
            params.back().vlaSizeExpr = std::move(pVlaSize);
            params.back().innerArrayDims = pInnerDims;
            params.back().innerDimExprs = pInnerDimExprs;
            if (pInnerDims.empty() && !pRowDims.empty() && params.back().pointerLevel == 1)
                params.back().innerArrayDims = pRowDims;
            markParamPos(params.back(), pNameTok);
            // int b = 2: a default argument (#808), kept as its tokens
            if (peek().type == TokenType::EQUALS) {
                const Token& eq = advance();
                size_t from = pos;
                if (peek().type == TokenType::COMMA || peek().type == TokenType::CLOSE_PAREN)
                    throw std::runtime_error(formatDiagnostic(eq.sourceFile, eq.line, eq.column, Severity::Error,
                        "Expected a default value after '=' for parameter '" + pName + "'"));
                parseExpression();   // (its extent, and its syntax checked here)
                paramDefaults.resize(params.size());
                paramDefaults.back().assign(tokens.begin() + from, tokens.begin() + pos);
            }
        } while (match(TokenType::COMMA) && peek().type != TokenType::ELLIPSIS);
        }
    }
    bool isVariadic = match(TokenType::ELLIPSIS);
    expect(TokenType::CLOSE_PAREN, "Expected ')'");
    paramDefaults.resize(paramDefaults.empty() ? 0 : params.size());
    for (size_t i = 1; i < paramDefaults.size(); i++)
        if (!paramDefaults[i - 1].empty() && paramDefaults[i].empty())
            throw std::runtime_error(formatDiagnostic(params[i].sourceFile, params[i].line, params[i].column, Severity::Error,
                "parameter '" + params[i].name + "' needs a default value: the one before it has one"));
    if (!paramDefaults.empty() && isVariadic)
        throw std::runtime_error(formatDiagnostic(params.back().sourceFile, params.back().line, params.back().column,
            Severity::Error, "a function with '...' cannot have default arguments"));
    lastParamDefaults_ = paramDefaults;
    if (isComplexDeclarator) {
        // ) (sig): the function pointer it returns (#752)
        expect(TokenType::CLOSE_PAREN, "Expected ')' after the function's parameters");
        parseFuncPtrParams(returnType, returnPtrLevel, isSigned);
        returnType = "void";
        returnPtrLevel = 1;
        isSigned = false;
    }

    // --- K&R parameter type declarations after ')' ---
    // Pattern: int foo(a, b) int a; char *b; { ... }
    // If next token is a type keyword (not '{' or ';'), parse K&R declarations
    while (isTypeStartToken() || peek().type == TokenType::REGISTER || peek().type == TokenType::AUTO) {
        // Parse type specifier
        std::string krType;
        bool krSigned = false;
        bool krIsConst = false, krIsVol = false;
        // Consume storage class specifiers that parseTypeSpecifier doesn't handle
        while (match(TokenType::REGISTER) || match(TokenType::AUTO)) {}
        {
            // Save pos before parseTypeSpecifier so we can rewind past any consumed stars
            // (K&R declarations have per-declarator pointer levels: int *a, *b;)
            size_t preStarPos = pos;
            auto ts = parseTypeSpecifier();
            if (!ts.valid) break;
            krType = ts.name;
            krSigned = ts.isSigned;
            krIsConst = ts.isConst;
            krIsVol = ts.isVolatile;
            // Rewind past stars that parseTypeSpecifier consumed — stars belong to declarators in K&R
            if (ts.pointerLevel > 0) {
                // Walk backwards from current pos to find where stars began
                size_t p = pos;
                int starsToRewind = ts.pointerLevel;
                while (starsToRewind > 0 && p > preStarPos) {
                    p--;
                    if (tokens[p].type == TokenType::STAR) starsToRewind--;
                    else if (tokens[p].type == TokenType::CONST || tokens[p].type == TokenType::VOLATILE || tokens[p].type == TokenType::RESTRICT) continue;
                    else { p++; break; }
                }
                pos = p;
            }
        }

        // Parse declarator(s) for this type: int a; or int a, b;
        do {
            int krPtr = 0;
            while (match(TokenType::STAR)) krPtr++;
            std::string krName = expect(TokenType::IDENTIFIER, "Expected parameter name in K&R declaration").value;
            // Update matching parameter
            for (auto& p : params) {
                if (p.name == krName) {
                    p.type = krType;
                    p.pointerLevel = krPtr;
                    p.isSigned = krSigned;
                    p.isConst = krIsConst;
                    p.isVolatile = krIsVol;
                    break;
                }
            }
        } while (match(TokenType::COMMA));
        expect(TokenType::SEMICOLON, "Expected ';' after K&R parameter declaration");
    }

    // Skip any __attribute__((...)) after parameter list / K&R declarations
    while (tryParseAttribute()) {}

    // Check for prototype
    bool isInline = isInlineFunc;
    // int f(void), g(void); — a prototype followed by more declarators
    bool moreDeclarators = peek().type == TokenType::COMMA;
    if (moreDeclarators || match(TokenType::SEMICOLON)) {
        if (moreDeclarators) advance();
        // In a function: the forward declaration of a nested function that
        // the same function defines further on (GCC writes auto int h(int);)
        std::string protoName = name;
        if (currentFunction) {
            int depth = 0;
            for (size_t i = pos; i + 1 < tokens.size(); i++) {
                TokenType tt = tokens[i].type;
                if (tt == TokenType::OPEN_BRACE) depth++;
                else if (tt == TokenType::CLOSE_BRACE) { if (--depth < 0) break; }
                else if (depth == 0 && tt == TokenType::IDENTIFIER && tokens[i].value == name &&
                         tokens[i + 1].type == TokenType::OPEN_PAREN) {
                    // name ( ... ) { : its definition
                    size_t j = i + 2;
                    int paren = 1;
                    while (j < tokens.size() && paren > 0) {
                        if (tokens[j].type == TokenType::OPEN_PAREN) paren++;
                        else if (tokens[j].type == TokenType::CLOSE_PAREN) paren--;
                        j++;
                    }
                    if (j < tokens.size() && tokens[j].type == TokenType::OPEN_BRACE) {
                        protoName = currentFunctionName + "_" + name;
                        nestedFunctionMap[name] = protoName;
                        break;
                    }
                }
            }
        }
        if (farReturn && returnPtrLevel == 0) isFar = true;
        else if (farReturn) { int sp = 3; farPointer(returnType, returnPtrLevel, sp, isSigned); }
        if (nearReturn) { int sp = 4; farPointer(returnType, returnPtrLevel, sp, isSigned); }
        auto func = setPos(std::make_unique<FunctionDeclaration>(protoName, returnType), startToken);
        func->returnPointerLevel = returnPtrLevel;
        func->returnEncoding = retEncoding;
        func->isSigned = isSigned;
        funcReturns_[protoName] = funcReturns_[name] = {returnType, returnPtrLevel, isSigned};
        func->parameters = std::move(params);
        if (!methodDecl_) registerDefaults(protoName, startToken);
        takeDeclAttrs(name, true);   // (#803)
        func->isNoreturn = isNR;
        func->isFastcall = isFC;
        func->isInterrupt = isInterrupt;
        func->isNaked = isNaked;
        func->isRegparm = isRegparm;
        func->isPrototype = true;
        func->isVariadic = isVariadic;
        func->hasParamTypes = paramTypes || isVariadic;
        func->isAlwaysInline = pendingAlwaysInline_;
        func->alignment = takePendingAlign();
        func->purity = pendingPurity_; pendingPurity_ = 0;
        pendingNoescape_ = false;   // (on a function: no effect)
        dropInlineVarOnFunction(func->sourceFile, func->line, func->column, func->name);
        applyFunctionSection(*func);
        applyAlias(func->name);
        func->isNoInline = pendingNoInline_ || !func->section.empty();
        pendingAlwaysInline_ = pendingNoInline_ = false;
        applyCarry(*func);
        if (pendingBudget_.set()) {   // (#773: the definition's, if it has none of its own)
            protoBudgets_[protoName] = pendingBudget_;
            pendingBudget_ = BudgetSpec();
        }
        // The next declarator is parsed as a declaration of its own: repeat
        // the specifiers in front of it (startToken is not used after this)
        if (moreDeclarators) {
            std::vector<Token> spec(tokens.begin() + declStart, tokens.begin() + specEnd);
            insertTokens(pos, spec);
        }
        return func;
    }

    std::string fullName = name;
    if (currentFunction) {
        fullName = currentFunctionName + "_" + name;
        nestedFunctionMap[name] = fullName;
    }

    if (farReturn && returnPtrLevel == 0) isFar = true;
    else if (farReturn) { int sp = 3; farPointer(returnType, returnPtrLevel, sp, isSigned); }
    if (nearReturn) { int sp = 4; farPointer(returnType, returnPtrLevel, sp, isSigned); }
    auto func = setPos(std::make_unique<FunctionDeclaration>(fullName, returnType), startToken);
    func->returnPointerLevel = returnPtrLevel;
    func->returnEncoding = retEncoding;
    func->isSigned = isSigned;
    funcReturns_[fullName] = funcReturns_[name] = {returnType, returnPtrLevel, isSigned};
    func->parameters = std::move(params);
    if (!methodDecl_) registerDefaults(fullName, startToken);
    takeDeclAttrs(name, true);   // (#803)
    func->isNoreturn = isNR;
    func->isFastcall = isFC;
    func->isInterrupt = isInterrupt;
    func->isNaked = isNaked;
    func->isRegparm = isRegparm;
    func->isVariadic = isVariadic;
    func->hasParamTypes = paramTypes || isVariadic;
    func->isInline = isInline;
    func->isAlwaysInline = pendingAlwaysInline_;
    func->alignment = takePendingAlign();
    func->purity = pendingPurity_; pendingPurity_ = 0;
    pendingNoescape_ = false;   // (on a function: no effect)
    dropInlineVarOnFunction(func->sourceFile, func->line, func->column, func->name);
    applyFunctionSection(*func);
    applyAlias(func->name);
    func->isNoInline = pendingNoInline_ || !func->section.empty();
    pendingAlwaysInline_ = pendingNoInline_ = false;
    applyCarry(*func);
    // __budget(...) (#773): its own, else its prototype's
    if (pendingBudget_.set()) func->budget = pendingBudget_;
    else if (auto pb = protoBudgets_.find(fullName); pb != protoBudgets_.end()) func->budget = pb->second;
    pendingBudget_ = BudgetSpec();
    func->isStatic = isStatic;
    func->isFar = isFar || func->bank >= 0;

    if (currentFunction) {
        func->isNested = true;
        func->parentFunc = currentFunction;
    }

    std::string savedFunctionName = currentFunctionName;
    FunctionDeclaration* savedFunction = currentFunction;
    auto savedNestedMap = nestedFunctionMap;
    
    // 'final' keyword on methods: int speak() final { ... }
    if (peek().type == TokenType::IDENTIFIER && peek().value == "final") {
        advance();
        func->isFinal = true;
    }

    // A constructor's initializer list (#814): ': Base(args), member(value)'
    // (the base struct's constructor called on this, a member assigned),
    // before the body's statements, in the order written
    std::vector<std::pair<std::vector<Token>, Token>> ctorInits;
    if (!ctorParse_.empty() && match(TokenType::COLON)) {
        do {
            const Token& nm = expect(TokenType::IDENTIFIER, "Expected a base struct or a member in a constructor's initializer list");
            if (peek().type != TokenType::OPEN_PAREN)
                expect(TokenType::OPEN_PAREN, "Expected '(' after '" + nm.value + "' in a constructor's initializer list");
            std::vector<Token> args;
            size_t after = 0;
            if (!argTokens(pos, args, after)) expect(TokenType::CLOSE_PAREN, "Expected ')'");
            pos = after;
            std::vector<Token> st;
            if (!ctorBase_.empty() && nm.value == ctorBase_) {
                if (!ctorParams_.count(ctorBase_))
                    throw std::runtime_error(formatDiagnostic(nm.sourceFile, nm.line, nm.column, Severity::Error,
                        "struct '" + ctorBase_ + "' has no constructor"));
                // Base__ctor((struct Base *)this, args);
                std::vector<Token> obj{synthToken(nm, TokenType::OPEN_PAREN, "("), synthToken(nm, TokenType::OPEN_PAREN, "("),
                                       synthToken(nm, TokenType::STRUCT, "struct"), synthToken(nm, TokenType::IDENTIFIER, ctorBase_),
                                       synthToken(nm, TokenType::STAR, "*"), synthToken(nm, TokenType::CLOSE_PAREN, ")"),
                                       synthToken(nm, TokenType::IDENTIFIER, "this"), synthToken(nm, TokenType::CLOSE_PAREN, ")")};
                st = ctorCallTokens(ctorBase_, {}, args, nm);
                st.erase(st.begin() + 2);   // (no '&': this is the address)
                st.insert(st.begin() + 2, obj.begin(), obj.end());
            } else {
                if (args.empty())
                    throw std::runtime_error(formatDiagnostic(nm.sourceFile, nm.line, nm.column, Severity::Error,
                        "a member in a constructor's initializer list needs a value: " + nm.value + "(value)"));
                // this->member = (value);
                st = {synthToken(nm, TokenType::IDENTIFIER, "this"), synthToken(nm, TokenType::ARROW, "->"), nm,
                      synthToken(nm, TokenType::EQUALS, "="), synthToken(nm, TokenType::OPEN_PAREN, "(")};
                st.insert(st.end(), args.begin(), args.end());
                st.push_back(synthToken(nm, TokenType::CLOSE_PAREN, ")"));
                st.push_back(synthToken(nm, TokenType::SEMICOLON, ";"));
            }
            ctorInits.push_back({st, nm});
        } while (match(TokenType::COMMA));
    }

    currentFunctionName = fullName;
    currentFunction = func.get();

    {
        EnumScope paramScope(*this);   // the parameters hide enum constants
        for (const auto& prm : func->parameters) {
            hideEnumConstant(prm.name);
            if (prm.isFunctionPointer) declTypes_.erase(prm.name);   // (no DeclType for one)
            else if (!prm.name.empty()) declTypes_[prm.name] = {prm.type, prm.pointerLevel, prm.isSigned};
            if (!prm.name.empty()) declareLocal(prm.name, {prm.sourceFile, prm.line, prm.column, false});
        }
        func->signedDefault = signedDefault;
        nextBlockIsFunctionBody_ = true;
        func->body = parseCompoundStatement();
        if (!ctorInits.empty() && func->body) {
            std::vector<std::unique_ptr<Statement>> inits;
            for (auto& [toks, at] : ctorInits)
                parseFrom(toks, at, [&]() { inits.push_back(parseStatement()); });
            for (size_t k = 0; k < inits.size(); k++)
                func->body->statements.insert(func->body->statements.begin() + k, std::move(inits[k]));
        }
    }

    currentFunctionName = savedFunctionName;
    currentFunction = savedFunction;
    nestedFunctionMap = savedNestedMap;
    return func;
}

std::unique_ptr<CompoundStatement> Parser::parseCompoundStatement() {
    const Token& startToken = expect(TokenType::OPEN_BRACE, "Expected '{'");
    auto compound = setPos(std::make_unique<CompoundStatement>(), startToken);
    EnumScope enumScope(*this);
    localScopes_.back().sharesParent = nextBlockIsFunctionBody_;
    nextBlockIsFunctionBody_ = false;
    while (peek().type != TokenType::CLOSE_BRACE && peek().type != TokenType::END_OF_FILE) {
        size_t pendingBefore = pendingDefinitions.size();
        auto stmt = parseStatement();
        // A struct with run-time member sizes (char x[n]) defined by this
        // statement stays here, before it: its sizes are evaluated where it is
        for (size_t i = pendingBefore; i < pendingDefinitions.size();) {
            auto* sd = dynamic_cast<StructDefinition*>(pendingDefinitions[i].get());
            bool vm = false;
            if (sd) for (const auto& m : sd->members) for (const auto& d : m.vlaDimExprs) if (d) vm = true;
            if (vm) {
                compound->statements.push_back(std::unique_ptr<Statement>(static_cast<Statement*>(pendingDefinitions[i].release())));
                pendingDefinitions.erase(pendingDefinitions.begin() + i);
            } else {
                i++;
            }
        }
        declareLocals(stmt.get());
        compound->statements.push_back(std::move(stmt));
    }
    unusedCarry();   // (#770: a local declaration's)
    expect(TokenType::CLOSE_BRACE, "Expected '}'");
    return compound;
}

// #859: C11 6.7p3, an identifier with no linkage is declared once in a scope
void Parser::declareLocal(const std::string& name, const LocalDecl& d) {
    if (localScopes_.empty()) return;
    size_t n = localScopes_.size();
    for (size_t i = n; i-- > 0;) {
        auto it = localScopes_[i].names.find(name);
        if (it != localScopes_[i].names.end()) {
            if (it->second.isExtern && d.isExtern) return;   // extern int x; extern int x;
            const LocalDecl& p = it->second;
            std::string where = p.line ? " (previous declaration at " +
                (p.file.empty() || p.file == d.file ? "line " : p.file + ":") + std::to_string(p.line) + ")" : "";
            throw std::runtime_error(formatDiagnostic(d.file, d.line, d.column, Severity::Error,
                "redeclaration of '" + name + "'" + where));
        }
        if (!localScopes_[i].sharesParent) break;
    }
    localScopes_.back().names[name] = d;
}

void Parser::declareLocals(Statement* st) {
    if (auto* vd = dynamic_cast<VariableDeclaration*>(st))
        declareLocal(vd->name, {vd->sourceFile, vd->line, vd->column, vd->isExtern});
    else if (auto* cs = dynamic_cast<CompoundStatement*>(st); cs && cs->isDeclGroup)
        for (auto& x : cs->statements) declareLocals(x.get());
}

// for (decl : a) body, a range-based for over an array (#809), after the
// '(': none (nothing consumed) when the header is a plain for's. Lowered as
//   for (unsigned int __rfN_i = 0;   (unsigned char up to 255 elements: IRBuilder) __rfN_i < sizeof (a) / sizeof (a)[0]; __rfN_i++) {
//       decl = (a)[__rfN_i];   (marked: the IRBuilder makes it &(a)[__rfN_i]
//       body                    for a pointer to the element; a must be an array)
//   }
// a's tokens parsed once for each use (it is evaluated for each element)
std::unique_ptr<Statement> Parser::parseRangeFor(const Token& startToken) {
    size_t colon = 0, close = 0;
    int depth = 0, questions = 0;
    for (size_t i = pos; i < tokens.size(); i++) {
        TokenType t = tokens[i].type;
        if (t == TokenType::END_OF_FILE) return nullptr;
        if (t == TokenType::OPEN_PAREN || t == TokenType::OPEN_SQUARE || t == TokenType::OPEN_BRACE) depth++;
        else if (t == TokenType::CLOSE_PAREN || t == TokenType::CLOSE_SQUARE || t == TokenType::CLOSE_BRACE) {
            if (depth == 0) { close = i; break; }
            depth--;
        } else if (depth == 0 && t == TokenType::SEMICOLON) return nullptr;
        else if (depth == 0 && t == TokenType::QUESTION_MARK) questions++;
        else if (depth == 0 && t == TokenType::COLON) {
            if (questions > 0) questions--;
            else if (!colon) colon = i;
        }
    }
    if (!colon || !close || tokens[close].type != TokenType::CLOSE_PAREN) return nullptr;
    auto fail = [](const Token& k, const std::string& msg) {
        throw std::runtime_error(formatDiagnostic(k.sourceFile, k.line, k.column, Severity::Error, msg));
    };
    if (colon == pos) fail(tokens[colon], "expected a declaration before ':' in a range-based for");
    if (colon + 1 == close) fail(tokens[close], "expected an array after ':' in a range-based for");

    std::vector<Token> declToks(tokens.begin() + pos, tokens.begin() + colon);
    std::vector<Token> rangeToks(tokens.begin() + colon + 1, tokens.begin() + close);
    pos = close + 1;
    const Token& at = tokens[colon];
    auto tok = [&](TokenType t, const std::string& v) { Token k = at; k.type = t; k.value = v; k.escMask.clear(); return k; };
    std::string idx = "__rf" + std::to_string(rangeForCount_++) + "_i";
    auto range = [&]() {   // ( a )
        std::vector<Token> r{tok(TokenType::OPEN_PAREN, "(")};
        r.insert(r.end(), rangeToks.begin(), rangeToks.end());
        r.push_back(tok(TokenType::CLOSE_PAREN, ")"));
        return r;
    };
    // the tokens parsed as though they stood here
    auto sub = [&](std::vector<Token> toks, auto fn) {
        toks.push_back(tok(TokenType::END_OF_FILE, ""));
        std::swap(tokens, toks);   // (the elements stay where they are: startToken still valid)
        size_t saved = pos;
        pos = 0;
        auto r = fn();
        bool all = peek().type == TokenType::END_OF_FILE;
        std::swap(tokens, toks);
        pos = saved;
        if (!all) fail(at, "unexpected tokens in a range-based for's header");
        return r;
    };
    std::vector<Token> t;
    // unsigned int __rfN_i = 0;
    t = {tok(TokenType::UNSIGNED, "unsigned"), tok(TokenType::INT, "int"), tok(TokenType::IDENTIFIER, idx),
         tok(TokenType::EQUALS, "="), tok(TokenType::INTEGER_LITERAL, "0"), tok(TokenType::SEMICOLON, ";")};
    auto init = sub(t, [&]() { return parseStatement(); });
    if (auto* iv = dynamic_cast<VariableDeclaration*>(init.get()))
        iv->rangeForArray = std::shared_ptr<Expression>(sub(range(), [&]() { return parseCommaExpression(); }).release());
    // __rfN_i < sizeof (a) / sizeof (a)[0]
    t = {tok(TokenType::IDENTIFIER, idx), tok(TokenType::LESS_THAN, "<"), tok(TokenType::SIZEOF, "sizeof")};
    for (auto& k : range()) t.push_back(k);
    t.push_back(tok(TokenType::SLASH, "/"));
    t.push_back(tok(TokenType::SIZEOF, "sizeof"));
    for (auto& k : range()) t.push_back(k);
    t.push_back(tok(TokenType::OPEN_SQUARE, "["));
    t.push_back(tok(TokenType::INTEGER_LITERAL, "0"));
    t.push_back(tok(TokenType::CLOSE_SQUARE, "]"));
    auto cond = sub(t, [&]() { return parseCommaExpression(); });
    // __rfN_i++
    t = {tok(TokenType::IDENTIFIER, idx), tok(TokenType::PLUS_PLUS, "++")};
    auto inc = sub(t, [&]() { return parseCommaExpression(); });

    auto bodyBlock = std::make_unique<CompoundStatement>();
    {
        EnumScope bodyScope(*this);
        // decl = (a)[__rfN_i];
        t = declToks;
        t.push_back(tok(TokenType::EQUALS, "="));
        for (auto& k : range()) t.push_back(k);
        t.push_back(tok(TokenType::OPEN_SQUARE, "["));
        t.push_back(tok(TokenType::IDENTIFIER, idx));
        t.push_back(tok(TokenType::CLOSE_SQUARE, "]"));
        t.push_back(tok(TokenType::SEMICOLON, ";"));
        auto elem = sub(t, [&]() { return parseStatement(); });
        auto* vd = dynamic_cast<VariableDeclaration*>(elem.get());
        if (!vd || !vd->initializer)
            fail(at, "a range-based for takes one variable declaration before ':'");
        vd->rangeForElem = true;
        bodyBlock->statements.push_back(std::move(elem));
        bodyBlock->statements.push_back(parseStatement());
    }
    bodyBlock = setPos(std::move(bodyBlock), startToken);
    return setPos(std::make_unique<ForStatement>(std::move(init), std::move(cond), std::move(inc), std::move(bodyBlock)), startToken);
}

// Tokens parsed as though they stood at the current position (the
// lowerings of #814): a statement or an expression; the tokens must be used
// up. at: where a token added carries its position from
void Parser::parseFrom(std::vector<Token> toks, const Token& at, const std::function<void()>& fn) {
    Token end = at;
    end.type = TokenType::END_OF_FILE;
    end.value.clear();
    toks.push_back(end);
    std::swap(tokens, toks);   // (the elements stay where they are: Token& held elsewhere still valid)
    size_t saved = pos;
    pos = 0;
    try {
        fn();
    } catch (...) {
        std::swap(tokens, toks);
        pos = saved;
        throw;
    }
    bool all = peek().type == TokenType::END_OF_FILE;
    std::swap(tokens, toks);
    pos = saved;
    if (!all) throw std::runtime_error(formatDiagnostic(at.sourceFile, at.line, at.column, Severity::Error,
        "unexpected tokens in a constructor's arguments"));
}

Token Parser::synthToken(const Token& at, TokenType type, const std::string& value) {
    Token k = at;
    k.type = type;
    k.value = value;
    k.escMask.clear();
    return k;
}

// The struct tag a type name names when that struct has a constructor
// (#814): a typedef of it, or the tag used as a type name; "" otherwise
std::string Parser::ctorTagOf(const std::string& typeName) {
    if (typeName.empty()) return "";
    std::string tag;
    if (StructDefinition* d = aggregateOf(typeName)) tag = d->name;
    else if (structs.count(typeName)) tag = typeName;
    return ctorParams_.count(tag) ? tag : "";
}

// The tokens of a parenthesized argument list from the '(' at i: those
// between it and its ')', and the index after the ')'; false when it is not
// closed
bool Parser::argTokens(size_t i, std::vector<Token>& args, size_t& after) {
    int depth = 0;
    for (size_t k = i; k < tokens.size(); k++) {
        TokenType t = tokens[k].type;
        if (t == TokenType::END_OF_FILE) return false;
        if (t == TokenType::OPEN_PAREN || t == TokenType::OPEN_SQUARE || t == TokenType::OPEN_BRACE) depth++;
        else if (t == TokenType::CLOSE_PAREN || t == TokenType::CLOSE_SQUARE || t == TokenType::CLOSE_BRACE) {
            if (--depth == 0) {
                args.assign(tokens.begin() + i + 1, tokens.begin() + k);
                after = k + 1;
                return true;
            }
        }
    }
    return false;
}

// TAG__ctor(&obj, args...);
std::vector<Token> Parser::ctorCallTokens(const std::string& tag, const std::vector<Token>& obj,
                                          const std::vector<Token>& args, const Token& at) {
    std::vector<Token> t{synthToken(at, TokenType::IDENTIFIER, tag + "__ctor"), synthToken(at, TokenType::OPEN_PAREN, "("),
                         synthToken(at, TokenType::AMPERSAND, "&")};
    t.insert(t.end(), obj.begin(), obj.end());
    if (!args.empty()) {
        t.push_back(synthToken(at, TokenType::COMMA, ","));
        t.insert(t.end(), args.begin(), args.end());
    }
    t.push_back(synthToken(at, TokenType::CLOSE_PAREN, ")"));
    t.push_back(synthToken(at, TokenType::SEMICOLON, ";"));
    return t;
}

// A declaration of an object constructed with arguments (#814):
//   [static] struct T x(args);   T x(args);   struct T x = T(args);
// is the declaration and the constructor's call, TAG__ctor(&x, args), in the
// enclosing scope; null when the tokens are not one (nothing consumed).
// fileScope: an error there (not run at start-up)
std::unique_ptr<Statement> Parser::tryCtorDeclaration(bool fileScope) {
    size_t i = pos;
    bool isStatic = false;
    if (tokens[i].type == TokenType::STATIC) { isStatic = true; i++; }
    size_t typeStart = i;
    std::string tag;
    if (tokens[i].type == TokenType::STRUCT && i + 1 < tokens.size() && tokens[i + 1].type == TokenType::IDENTIFIER) {
        tag = ctorTagOf("struct " + tokens[i + 1].value);
        i += 2;
    } else if (tokens[i].type == TokenType::IDENTIFIER) {
        tag = ctorTagOf(tokens[i].value);
        i += 1;
    }
    if (tag.empty() || i + 1 >= tokens.size() || tokens[i].type != TokenType::IDENTIFIER) return nullptr;
    size_t typeEnd = i;
    const Token& nameTok = tokens[i++];
    std::vector<Token> args;
    size_t after = 0;
    if (tokens[i].type == TokenType::OPEN_PAREN) {
        if (tokens[i + 1].type == TokenType::CLOSE_PAREN) return nullptr;   // T x(); declares a function
        size_t save = pos;
        pos = i + 1;
        bool typeNext = isTypeStartToken();
        pos = save;
        if (typeNext) return nullptr;                                         // a prototype
        if (!argTokens(i, args, after)) return nullptr;
    } else if (tokens[i].type == TokenType::EQUALS && i + 2 < tokens.size() &&
               tokens[i + 1].type == TokenType::IDENTIFIER && tokens[i + 2].type == TokenType::OPEN_PAREN &&
               ctorTagOf(tokens[i + 1].value) == tag) {
        if (!argTokens(i + 2, args, after)) return nullptr;
    } else {
        return nullptr;
    }
    if (after >= tokens.size() || tokens[after].type != TokenType::SEMICOLON) {
        if (after < tokens.size() && tokens[after].type == TokenType::COMMA)
            throw std::runtime_error(formatDiagnostic(tokens[after].sourceFile, tokens[after].line, tokens[after].column,
                Severity::Error, "a declaration that constructs an object with arguments declares only that object"));
        return nullptr;
    }
    if (fileScope || isStatic)
        throw std::runtime_error(formatDiagnostic(nameTok.sourceFile, nameTok.line, nameTok.column, Severity::Error,
            std::string(fileScope ? "a global" : "a static") + " object constructed with arguments ('" + nameTok.value +
            "') is not supported: constructors run where a local is declared"));
    const Token& at = nameTok;
    std::vector<Token> decl(tokens.begin() + typeStart, tokens.begin() + typeEnd);
    decl.push_back(nameTok);
    decl.push_back(synthToken(at, TokenType::SEMICOLON, ";"));
    std::vector<Token> obj{nameTok};
    std::vector<Token> call = ctorCallTokens(tag, obj, args, at);
    pos = after + 1;
    auto group = setPos(std::make_unique<CompoundStatement>(), at);
    group->isDeclGroup = true;
    parseFrom(decl, at, [&]() { group->statements.push_back(parseStatement()); });
    parseFrom(call, at, [&]() { group->statements.push_back(parseStatement()); });
    return group;
}

std::unique_ptr<Statement> Parser::parseStatement() {
    unusedCarry();
    // Skip __attribute__ at statement level (e.g., before nested functions)
    while (tryParseAttribute()) {}

    // __budget(...) { ... } (#773): the block's limits
    if (pendingBudget_.set() && peek().type != TokenType::OPEN_BRACE)
        throw std::runtime_error(formatDiagnostic(pendingBudget_.file, pendingBudget_.line, pendingBudget_.column,
                                                  Severity::Error, "__budget(...) in a function applies to a block: { ... }"));
    if (pendingBudget_.set() && peek().type == TokenType::OPEN_BRACE) {
        auto spec = std::make_shared<BudgetSpec>(pendingBudget_);
        pendingBudget_ = BudgetSpec();
        auto body = parseStatement();
        auto* cs = dynamic_cast<CompoundStatement*>(body.get());
        if (!cs) throw std::runtime_error(formatDiagnostic(spec->file, spec->line, spec->column, Severity::Error,
                                                           "__budget(...) in a function applies to a block: { ... }"));
        if (cs->budget) {   // (a block in a block: __budget(...) { __budget(...) { } } is two)
            auto outer = setPos(std::make_unique<CompoundStatement>(), tokens[pos - 1]);
            outer->statements.push_back(std::move(body));
            outer->budget = spec;
            return outer;
        }
        cs->budget = spec;
        return body;
    }

    if (match(TokenType::SEMICOLON)) {
        return setPos(std::make_unique<CompoundStatement>(), tokens[pos-1]); // Null statement
    }

    // extern in a block: the declaration, of a file-scope name (a function's
    // is a prototype as without it)
    if (match(TokenType::EXTERN)) {
        auto st = parseStatement();
        std::function<void(Statement*)> mark = [&](Statement* s) {
            if (auto* vd = dynamic_cast<VariableDeclaration*>(s)) vd->isExtern = true;
            else if (auto* cs = dynamic_cast<CompoundStatement*>(s); cs && cs->isDeclGroup)
                for (auto& x : cs->statements) mark(x.get());
        };
        mark(st.get());
        return st;
    }

    if (peek().type == TokenType::IDENTIFIER && pos + 1 < tokens.size() && tokens[pos+1].type == TokenType::COLON) {
        std::string label = advance().value;
        advance(); // :
        return setPos(std::make_unique<LabelledStatement>(label, parseStatement()), tokens[pos-2]);
    }

    if (!ctorParams_.empty())
        if (auto cd = tryCtorDeclaration(false)) return cd;   // struct T x(args); (#814)

    rewriteUsingAlias();
    rewriteAuto();
    if (match(TokenType::TYPEDEF)) {
        parseTypedef(); pendingAlign_ = 0; takePendingSection(false);  // aligned on a typedef is not supported
        auto group = setPos(std::make_unique<CompoundStatement>(), tokens[pos-1]);
        group->isDeclGroup = true;
        // typedef int T[n]: n evaluated here
        for (auto& d : typedefVlaDecls_) group->statements.push_back(std::move(d));
        typedefVlaDecls_.clear();
        return group;
    }

    // GCC __label__ local label declaration: __label__ lbl1, lbl2, ...;
    if (peek().type == TokenType::IDENTIFIER && peek().value == "__label__") {
        const Token& startToken = advance();
        do {
            expect(TokenType::IDENTIFIER, "Expected label name after __label__");
        } while (match(TokenType::COMMA));
        expect(TokenType::SEMICOLON, "Expected ';' after __label__ declaration");
        return setPos(std::make_unique<CompoundStatement>(), startToken); // no-op
    }

    if (match(TokenType::GOTO)) {
        const Token& startToken = tokens[pos-1];
        if (match(TokenType::STAR)) {
            auto target = parseExpression();
            expect(TokenType::SEMICOLON, "Expected ';' after computed goto");
            return setPos(std::make_unique<GotoStatement>("", std::move(target)), startToken);
        }
        std::string label = expect(TokenType::IDENTIFIER, "Expected label name after goto").value;
        expect(TokenType::SEMICOLON, "Expected ';' after goto");
        return setPos(std::make_unique<GotoStatement>(label), startToken);
    }

    bool isVolatile = false;
    bool isConst = false;
    bool isAuto = false;
    bool isStatic = false;
    bool isRegister = false;
    bool isInline = false;
    bool isStriped = false;         // Phase 92: Striped array support
    while (true) {
        if (match(TokenType::VOLATILE)) {
            isVolatile = true;
        } else if (match(TokenType::CONST)) {
            isConst = true;
        } else if (match(TokenType::AUTO)) {
            isAuto = true;
        } else if (match(TokenType::STATIC)) {
            isStatic = true;
        } else if (match(TokenType::REGISTER)) {
            isRegister = true;
        } else if (match(TokenType::RESTRICT)) {
            // consumed; restrict is a hint only
        } else if (match(TokenType::INLINE)) {
            isInline = true;
        } else if (match(TokenType::STRIPED)) {
            isStriped = true;
        } else if (match(TokenType::FASTCALL)) {
            // consumed; handled at function declaration level
        } else if ((isStatic || isConst || isVolatile) && tryParseAttribute()) {
            // static __attribute__((...)) / __section("X") char x; (the
            // declaration takes it)
        } else {
            break;
        }
    }

    if (peek().type == TokenType::STRUCT || peek().type == TokenType::UNION || peek().type == TokenType::ENUM) {
        // Check for nested function with struct/enum return type: struct A foo() { ... }
        if (isFunctionDeclaration()) {
            return parseFunctionDeclaration();
        }
        bool isUnion = peek().type == TokenType::UNION;
        bool isEnum = peek().type == TokenType::ENUM;
        
        if (isEnum) {
            // Check if it's a bare definition: enum [name] { ... };
            // vs a variable declaration: enum [name] [{...}] var;
            bool isDef = false;
            int look = pos + 1;
            if (look < tokens.size() && tokens[look].type == TokenType::OPEN_BRACE) isDef = true;
            else if (look < tokens.size() && tokens[look].type == TokenType::IDENTIFIER) {
                look++;
                if (look < tokens.size() && tokens[look].type == TokenType::OPEN_BRACE) isDef = true;
            }
            
            if (isDef) {
                // Peek ahead for a semicolon after the closing brace
                int braceLevel = 0;
                bool foundBrace = false;
                for (size_t i = pos; i < tokens.size(); ++i) {
                    if (tokens[i].type == TokenType::OPEN_BRACE) { braceLevel++; foundBrace = true; }
                    else if (tokens[i].type == TokenType::CLOSE_BRACE) {
                        braceLevel--;
                        if (foundBrace && braceLevel == 0) {
                            if (i + 1 < tokens.size() && tokens[i+1].type == TokenType::SEMICOLON) {
                                advance(); // enum
                                auto def = parseEnumDefinition();
                                expect(TokenType::SEMICOLON, "Expected ';' after enum definition");
                                return def;
                            }
                            break;
                        }
                    }
                }
            }
        } else if (pos + 1 < tokens.size() && tokens[pos+1].type == TokenType::IDENTIFIER && pos + 2 < tokens.size() && tokens[pos+2].type == TokenType::OPEN_BRACE) {
            advance(); // struct/union
            auto def = parseStructDefinition(isUnion);
            while (tryParseAttribute()) {} // skip __attribute__ after struct def
            if (peek().type == TokenType::SEMICOLON) {
                advance();
                return def;
            }
            // struct Name { ... } var[N] = {...}; — inline definition + variable in local scope
            std::string sType = (isUnion ? "union " : "struct ") + def->name;
            pendingDefinitions.push_back(std::move(def));
            while (tryParseAttribute()) {}
            int ptrLevel = 0;
            while (match(TokenType::STAR)) ptrLevel++;
            std::string varName = expect(TokenType::IDENTIFIER, "Expected variable name after struct definition").value;
            auto vDecl = std::make_unique<VariableDeclaration>(sType, varName, ptrLevel);
            declTypes_[varName] = {sType, ptrLevel, false};
            hideEnumConstant(varName);
            vDecl->isVolatile = isVolatile;
            vDecl->isConst = isConst;
            vDecl->isStatic = isStatic;
            vDecl->isStriped = isStriped;
            // Array dimensions
            while (match(TokenType::OPEN_SQUARE)) {
                if (match(TokenType::CLOSE_SQUARE)) {
                    vDecl->arrayDims.push_back(0);
                } else {
                    auto szExpr = parseExpression();
                    int sz = 1;
                    { long cv; if (evalArrayDim(szExpr.get(), cv)) sz = (int)cv; }
                    vDecl->arrayDims.push_back(sz);
                    expect(TokenType::CLOSE_SQUARE, "Expected ']'");
                }
            }
            // Skip __attribute__ after variable name
            while (tryParseAttribute()) {}
            // Initializer for first variable
            if (match(TokenType::EQUALS)) {
                if (peek().type == TokenType::OPEN_BRACE) vDecl->initializer = parseInitializerList();
                else vDecl->initializer = parseExpression();
            }
            // Multi-variable: struct S { } a, b;
            std::vector<std::unique_ptr<Statement>> extraVars;
            while (match(TokenType::COMMA)) {
                while (tryParseAttribute()) {}
                int ep = 0;
                while (match(TokenType::STAR)) ep++;
                std::string en = expect(TokenType::IDENTIFIER, "Expected variable name").value;
                auto ev = std::make_unique<VariableDeclaration>(sType, en, ep);
                hideEnumConstant(en);
                ev->isVolatile = isVolatile;
                ev->isConst = isConst;
                ev->isStatic = isStatic;
                while (match(TokenType::OPEN_SQUARE)) {
                    if (match(TokenType::CLOSE_SQUARE)) ev->arrayDims.push_back(0);
                    else {
                        auto se = parseExpression();
                        int ss = 1;
                        { long cv; if (evalArrayDim(se.get(), cv)) ss = (int)cv; }
                        ev->arrayDims.push_back(ss);
                        expect(TokenType::CLOSE_SQUARE, "Expected ']'");
                    }
                }
                if (match(TokenType::EQUALS)) {
                    if (peek().type == TokenType::OPEN_BRACE) ev->initializer = parseInitializerList();
                    else ev->initializer = parseExpression();
                }
                extraVars.push_back(std::move(ev));
            }
            expect(TokenType::SEMICOLON, "Expected ';'");
            if (extraVars.empty()) {
                return vDecl;
            }
            auto compound = std::make_unique<CompoundStatement>();
            compound->isDeclGroup = true;
            compound->statements.push_back(std::move(vDecl));
            for (auto& ev : extraVars) compound->statements.push_back(std::move(ev));
            return compound;
        }
        return parseVariableDeclaration(isVolatile, isConst, isStatic, isRegister, isStriped);
    }

    if (peek().type == TokenType::ALIGNAS || peek().type == TokenType::INT || peek().type == TokenType::SHORT || peek().type == TokenType::LONG || peek().type == TokenType::CHAR || peek().type == TokenType::BOOL ||
        peek().type == TokenType::VOID || peek().type == TokenType::TYPEOF ||
        peek().type == TokenType::FLOAT || peek().type == TokenType::DOUBLE || peek().type == TokenType::COMPLEX ||
        peek().type == TokenType::INT_N || peek().type == TokenType::UINT_N ||
        peek().type == TokenType::UNSIGNED || peek().type == TokenType::SIGNED || peek().type == TokenType::ZP ||
        peek().type == TokenType::FAR || peek().type == TokenType::NEAR ||
        (peek().type == TokenType::IDENTIFIER && isTypedef(peek().value))) {
        if (isFunctionDeclaration()) {
            return parseFunctionDeclaration();
        }
        return parseVariableDeclaration(isVolatile, isConst, isStatic, isRegister, isStriped);
    }

    if (match(TokenType::RETURN)) {
        const Token& startToken = tokens[pos-1];
        std::unique_ptr<Expression> expr = nullptr;
        if (!match(TokenType::SEMICOLON)) {
            expr = parseCommaExpression();
            expect(TokenType::SEMICOLON, "Expected ';' after return expression");
        }
        return setPos(std::make_unique<ReturnStatement>(std::move(expr)), startToken);
    }

    if (match(TokenType::BREAK)) {
        const Token& startToken = tokens[pos-1];
        // break N: leave N enclosing loops/switches (break 1 is break)
        int levels = 1;
        if (peek().type == TokenType::INTEGER_LITERAL) {
            const Token& n = advance();
            unsigned long long v = 0;
            try { v = std::stoull(n.value, nullptr, 0); } catch (...) { v = 0; }
            if (v < 1 || v > 255)
                throw std::runtime_error(formatDiagnostic(n.sourceFile, n.line, n.column, Severity::Error,
                    "the level of 'break " + n.value + "' must be from 1 to 255"));
            levels = (int)v;
        }
        expect(TokenType::SEMICOLON, "Expected ';' after break");
        return setPos(std::make_unique<BreakStatement>(levels), startToken);
    }

    if (match(TokenType::CONTINUE)) {
        const Token& startToken = tokens[pos-1];
        if (peek().type == TokenType::SEMICOLON) {
            advance();
            return setPos(std::make_unique<ContinueStatement>(), startToken);
        }
        // Handle continue <value> or continue default
        if (match(TokenType::DEFAULT)) {
            expect(TokenType::SEMICOLON, "Expected ';' after continue default");
            return setPos(std::make_unique<SwitchContinueStatement>(nullptr), startToken);
        }
        auto target = parseExpression();
        expect(TokenType::SEMICOLON, "Expected ';' after continue expression");
        return setPos(std::make_unique<SwitchContinueStatement>(std::move(target)), startToken);
    }

    if (match(TokenType::IF)) {

        const Token& startToken = tokens[pos-1];
        EnumScope initScope(*this);   // a declaration in the initializer ends with the statement
        expect(TokenType::OPEN_PAREN, "Expected '(' after 'if'");
        auto init = parseConditionInit();   // if (init; cond) (#805)
        auto condition = parseCommaExpression();
        expect(TokenType::CLOSE_PAREN, "Expected ')' after if condition");
        // the condition's hint (!__likely(x): expected false)
        Expression* hinted = condition.get();
        int nots = 0;
        while (!hinted->branchHint) {
            auto* u = dynamic_cast<UnaryOperation*>(hinted);
            if (!u || u->op != "!" || !u->operand) break;
            hinted = u->operand.get();
            nots++;
        }
        int hint = (nots & 1) ? -hinted->branchHint : hinted->branchHint;
        auto thenBranch = parseStatement();
        std::unique_ptr<Statement> elseBranch = nullptr;
        if (match(TokenType::ELSE)) {
            elseBranch = parseStatement();
        }
        auto ifs = std::make_unique<IfStatement>(std::move(condition), std::move(thenBranch), std::move(elseBranch));
        ifs->hint = hint;
        std::unique_ptr<Statement> st = setPos(std::move(ifs), startToken);
        return wrapConditionInit(std::move(init), std::move(st), startToken);
    }

    if (match(TokenType::WHILE)) {
        const Token& startToken = tokens[pos-1];
        expect(TokenType::OPEN_PAREN, "Expected '(' after 'while'");
        auto condition = parseCommaExpression();
        expect(TokenType::CLOSE_PAREN, "Expected ')' after while condition");
        auto body = parseStatement();
        return setPos(std::make_unique<WhileStatement>(std::move(condition), std::move(body)), startToken);
    }

    if (match(TokenType::DO)) {
        const Token& startToken = tokens[pos-1];
        auto body = parseStatement();
        expect(TokenType::WHILE, "Expected 'while' after 'do' body");
        expect(TokenType::OPEN_PAREN, "Expected '(' after 'while'");
        auto condition = parseCommaExpression();
        expect(TokenType::CLOSE_PAREN, "Expected ')' after while condition");
        expect(TokenType::SEMICOLON, "Expected ';' after do-while");
        return setPos(std::make_unique<DoWhileStatement>(std::move(body), std::move(condition)), startToken);
    }

    if (match(TokenType::FOR)) {
        const Token& startToken = tokens[pos-1];
        EnumScope forScope(*this);   // a declaration in the initializer ends with the loop
        expect(TokenType::OPEN_PAREN, "Expected '(' after 'for'");
        if (auto rf = parseRangeFor(startToken)) return rf;
        std::unique_ptr<Statement> initializer = nullptr;
        if (!match(TokenType::SEMICOLON)) {
            // Check if it's a declaration
            bool isDecl = false;
            rewriteAuto();
            if ((peek().type == TokenType::IDENTIFIER && peek().value == "__auto_type") ||
                (pos + 1 < tokens.size() && tokens[pos + 1].type == TokenType::IDENTIFIER &&
                 tokens[pos + 1].value == "__auto_type") ||
                peek().type == TokenType::INT || peek().type == TokenType::SHORT || peek().type == TokenType::LONG || peek().type == TokenType::CHAR ||
                peek().type == TokenType::BOOL || peek().type == TokenType::TYPEOF ||
                peek().type == TokenType::UNSIGNED || peek().type == TokenType::SIGNED ||
                peek().type == TokenType::STRUCT || peek().type == TokenType::UNION ||
                peek().type == TokenType::VOLATILE || peek().type == TokenType::CONST || peek().type == TokenType::RESTRICT || peek().type == TokenType::AUTO || peek().type == TokenType::REGISTER || peek().type == TokenType::INLINE) {
                isDecl = true;
            }

            if (isDecl) {
                bool isVolatile = false;
                bool isConst = false;
                bool isRegister = false;
                while (match(TokenType::VOLATILE) || match(TokenType::CONST) || match(TokenType::RESTRICT) || match(TokenType::REGISTER) || match(TokenType::INLINE) || match(TokenType::FASTCALL)) {
                    if (tokens[pos-1].type == TokenType::VOLATILE) isVolatile = true;
                    else if (tokens[pos-1].type == TokenType::CONST) isConst = true;
                    else if (tokens[pos-1].type == TokenType::REGISTER) isRegister = true;
                }
                match(TokenType::AUTO); // consume auto if present
                initializer = parseVariableDeclaration(isVolatile, isConst, false, isRegister);
                declareLocals(initializer.get());
                // parseVariableDeclaration expects and consumes a semicolon
            } else {
                auto expr = parseCommaExpression();
                expect(TokenType::SEMICOLON, "Expected ';' after for initializer expression");
                initializer = setPos(std::make_unique<ExpressionStatement>(std::move(expr)), startToken);
            }
        }
        std::unique_ptr<Expression> condition = nullptr;
        if (!match(TokenType::SEMICOLON)) {
            condition = parseCommaExpression();
            expect(TokenType::SEMICOLON, "Expected ';' after for condition");
        }
        std::unique_ptr<Expression> increment = nullptr;
        if (!match(TokenType::CLOSE_PAREN)) {
            increment = parseCommaExpression();   // for (...; ...; i++, j++)
            expect(TokenType::CLOSE_PAREN, "Expected ')' after for increment");
        }
        auto body = parseStatement();
        return setPos(std::make_unique<ForStatement>(std::move(initializer), std::move(condition), std::move(increment), std::move(body)), startToken);
    }

    if (match(TokenType::REPEAT)) {
        const Token& startToken = tokens[pos-1];
        expect(TokenType::OPEN_PAREN, "Expected '(' after 'repeat'");
        // Check for optional variable declaration: repeat(type var, count)
        // vs simple: repeat(count)
        std::string varType, varName;
        bool varSigned = false;
        int count = 0;
        // Lookahead: if next tokens are type + identifier + comma, it's the var form
        bool hasVar = false;
        {
            size_t saved = pos;
            if (peek().type == TokenType::UNSIGNED || peek().type == TokenType::SIGNED ||
                peek().type == TokenType::CHAR || peek().type == TokenType::INT ||
                peek().type == TokenType::SHORT || peek().type == TokenType::LONG) {
                // Could be a type — check if followed by identifier then comma
                size_t look = pos;
                if (tokens[look].type == TokenType::UNSIGNED || tokens[look].type == TokenType::SIGNED) look++;
                if (tokens[look].type == TokenType::CHAR || tokens[look].type == TokenType::INT ||
                    tokens[look].type == TokenType::SHORT || tokens[look].type == TokenType::LONG) look++;
                if (look < tokens.size() && tokens[look].type == TokenType::IDENTIFIER &&
                    look + 1 < tokens.size() && tokens[look + 1].type == TokenType::COMMA) {
                    hasVar = true;
                }
            }
            pos = saved;
        }
        if (hasVar) {
            auto ts = parseTypeSpecifier();
            if (ts.valid) {
                varType = ts.name;
                varSigned = ts.isSigned;
            } else {
                varType = "int";
            }
            varName = expect(TokenType::IDENTIFIER, "Expected variable name in repeat").value;
            expect(TokenType::COMMA, "Expected ',' after repeat variable");
        }
        auto countExpr = parseExpression();
        expect(TokenType::CLOSE_PAREN, "Expected ')' after repeat count");
        // Count must be a constant integer literal
        if (auto* lit = dynamic_cast<IntegerLiteral*>(countExpr.get())) {
            count = (int)lit->value;
        } else {
            throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "repeat count must be a compile-time constant"));
        }
        if (count < 0 || count > 1024) {
            throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "repeat count must be between 0 and 1024"));
        }
        auto body = parseStatement();
        auto rep = setPos(std::make_unique<RepeatStatement>(count, std::move(body)), startToken);
        rep->varName = varName;
        rep->varType = varType;
        rep->varSigned = varSigned;
        return rep;
    }

    if (match(TokenType::SWITCH)) {
        const Token& startToken = tokens[pos-1];
        EnumScope initScope(*this);   // a declaration in the initializer ends with the statement
        expect(TokenType::OPEN_PAREN, "Expected '(' after 'switch'");
        auto init = parseConditionInit();   // switch (init; value) (#805)
        auto expression = parseCommaExpression();
        expect(TokenType::CLOSE_PAREN, "Expected ')' after switch expression");
        auto body = parseStatement();
        std::unique_ptr<Statement> st = setPos(std::make_unique<SwitchStatement>(std::move(expression), std::move(body)), startToken);
        return wrapConditionInit(std::move(init), std::move(st), startToken);
    }

    if (match(TokenType::CASE)) {
        const Token& startToken = tokens[pos-1];
        auto value = parseExpression();
        std::unique_ptr<Expression> rangeEnd;
        if (match(TokenType::ELLIPSIS)) {
            rangeEnd = parseExpression();
        }
        expect(TokenType::COLON, "Expected ':' after case value");
        return setPos(std::make_unique<CaseStatement>(std::move(value), std::move(rangeEnd)), startToken);
    }

    if (match(TokenType::DEFAULT)) {
        const Token& startToken = tokens[pos-1];
        expect(TokenType::COLON, "Expected ':' after default");
        return setPos(std::make_unique<DefaultStatement>(), startToken);
    }

    if (match(TokenType::ASM)) {
        const Token& startToken = tokens[pos-1];
        // Skip optional volatile/goto qualifiers
        match(TokenType::VOLATILE);
        if (peek().type == TokenType::IDENTIFIER && peek().value == "goto") advance();
        expect(TokenType::OPEN_PAREN, "Expected '(' after asm");
        std::string code = expect(TokenType::STRING_LITERAL, "Expected string literal for asm code").value;
        while (peek().type == TokenType::STRING_LITERAL) code += advance().value;  // "a" "b"
        // Extended asm: "template" : outputs : inputs : clobbers [: labels]
        // The template is emitted as is (no %N substitution). The operands
        // keep their meaning around it: inputs are evaluated, an output tied
        // to an input ("0") receives the input's value, and a "+" output's
        // lvalue is evaluated once
        struct AsmOperand { std::string constraint; std::unique_ptr<Expression> expr; };
        std::vector<AsmOperand> asmOps[2];   // outputs, inputs
        bool pendingColon = false;           // the second half of a '::' token
        auto takeColon = [&]() {
            if (pendingColon) { pendingColon = false; return true; }
            if (match(TokenType::COLON)) return true;
            if (match(TokenType::SCOPE_RESOLUTION)) { pendingColon = true; return true; }
            return false;
        };
        for (int section = 0; section < 4 && takeColon(); section++) {
            if (pendingColon || peek().type == TokenType::CLOSE_PAREN || peek().type == TokenType::COLON ||
                peek().type == TokenType::SCOPE_RESOLUTION)
                continue; // empty section
            do {
                // Optional symbolic name [name]
                if (match(TokenType::OPEN_SQUARE)) {
                    while (peek().type != TokenType::CLOSE_SQUARE && peek().type != TokenType::END_OF_FILE)
                        advance();
                    match(TokenType::CLOSE_SQUARE);
                }
                if (section == 3) {
                    // asm goto labels
                    expect(TokenType::IDENTIFIER, "Expected label in asm goto");
                } else if (peek().type == TokenType::STRING_LITERAL) {
                    std::string constraint = advance().value;
                    while (peek().type == TokenType::STRING_LITERAL) constraint += advance().value;
                    if (section < 2) {
                        expect(TokenType::OPEN_PAREN, "Expected '(' before asm operand");
                        auto e = parseExpression();
                        expect(TokenType::CLOSE_PAREN, "Expected ')' after asm operand");
                        asmOps[section].push_back({constraint, std::move(e)});
                    }
                } else {
                    break;
                }
            } while (match(TokenType::COMMA));
        }
        expect(TokenType::CLOSE_PAREN, "Expected ')' after asm");
        expect(TokenType::SEMICOLON, "Expected ';'");
        if (asmOps[0].empty() && asmOps[1].empty() && (code == ".noescape_strings" || code == ".escape_strings")) {
            noescapeStrings_ = code == ".noescape_strings";   // (the pragma inside a function)
            auto none = setPos(std::make_unique<CompoundStatement>(), startToken);
            none->isDeclGroup = true;
            return none;
        }
        if (asmOps[0].empty() && asmOps[1].empty())
            return setPos(std::make_unique<AsmStatement>(code), startToken);

        auto group = setPos(std::make_unique<CompoundStatement>(), startToken);
        group->isDeclGroup = true;  // not a scope
        auto isPlain = [](Expression* e) {
            return dynamic_cast<VariableReference*>(e) || dynamic_cast<IntegerLiteral*>(e) ||
                   dynamic_cast<StringLiteral*>(e);
        };
        // Inputs tied to an output: output index -> input
        std::map<size_t, std::unique_ptr<Expression>> tied;
        for (auto& in : asmOps[1]) {
            const std::string& c = in.constraint;
            if (!c.empty() && std::all_of(c.begin(), c.end(), ::isdigit)) {
                size_t n = (size_t)std::stoul(c);
                if (n < asmOps[0].size()) { tied[n] = std::move(in.expr); continue; }
            }
            if (!isPlain(in.expr.get()))
                group->statements.push_back(setPos(std::make_unique<ExpressionStatement>(std::move(in.expr)), startToken));
        }
        group->statements.push_back(setPos(std::make_unique<AsmStatement>(code), startToken));
        for (size_t i = 0; i < asmOps[0].size(); i++) {
            auto& out = asmOps[0][i];
            if (tied.count(i)) {
                // The output register held the input's value
                group->statements.push_back(setPos(std::make_unique<ExpressionStatement>(
                    setPos(std::make_unique<Assignment>(std::move(out.expr), std::move(tied[i])), startToken)), startToken));
            } else if (!isPlain(out.expr.get())) {
                // Evaluate the lvalue for its side effects (the value is unchanged)
                group->statements.push_back(setPos(std::make_unique<ExpressionStatement>(
                    setPos(std::make_unique<UnaryOperation>("&", std::move(out.expr)), startToken)), startToken));
            }
        }
        return group;
    }

    if (peek().type == TokenType::STATIC_ASSERT) {
        return parseStaticAssert();
    }

    if (peek().type == TokenType::OPEN_BRACE) {
        return parseCompoundStatement();
    }
    
    const Token& startToken = peek();
    auto expr = parseExpression();
    // Handle comma operator in expression statements: i++, x--;
    while (match(TokenType::COMMA)) {
        const Token& commaToken = tokens[pos-1];
        auto right = parseExpression();
        expr = setPos(std::make_unique<BinaryOperation>(",", std::move(expr), std::move(right)), commaToken);
    }
    expect(TokenType::SEMICOLON, "Expected ';'");
    // a nodiscard function's result dropped (#803); (void)f() does not warn
    if (auto* call = dynamic_cast<FunctionCall*>(expr.get()); call && !call->callExpr) {
        if (auto nd = nodiscardFns_.find(call->name); nd != nodiscardFns_.end())
            std::cerr << formatDiagnostic(call->sourceFile.empty() ? startToken.sourceFile : call->sourceFile,
                call->line ? call->line : startToken.line, call->line ? call->column : startToken.column, Severity::Warning,
                "ignoring the result of '" + call->name + "', declared nodiscard" +
                (nd->second.empty() ? "" : ": " + nd->second)) << "\n";
    }
    return setPos(std::make_unique<ExpressionStatement>(std::move(expr)), startToken);
}

// An expression with the comma operator (a, b: both evaluated, the value b's)
std::unique_ptr<Expression> Parser::parseCommaExpression() {
    auto expr = parseExpression();
    while (match(TokenType::COMMA)) {
        const Token& commaToken = tokens[pos - 1];
        auto right = parseExpression();
        expr = setPos(std::make_unique<BinaryOperation>(",", std::move(expr), std::move(right)), commaToken);
    }
    return expr;
}

// The declarations' character encoding (#778): the type's, read in
// parseVariableDeclarationImpl, set on each declarator
std::unique_ptr<Statement> Parser::parseVariableDeclaration(bool isVolatile, bool isConst, bool isStatic, bool isRegister, bool isStriped) {
    int saved = varDeclEncoding_;
    bool savedShort = varDeclShort_, savedTyped = varDeclTyped_;
    varDeclEncoding_ = -1;
    varDeclShort_ = varDeclTyped_ = false;
    auto st = parseVariableDeclarationImpl(isVolatile, isConst, isStatic, isRegister, isStriped);
    if (varDeclEncoding_ >= 0) {
        std::function<void(Statement*)> set = [&](Statement* s) {
            if (auto* vd = dynamic_cast<VariableDeclaration*>(s)) vd->encoding = varDeclEncoding_;
            else if (auto* cs = dynamic_cast<CompoundStatement*>(s); cs && cs->isDeclGroup)
                for (auto& x : cs->statements) set(x.get());
        };
        set(st.get());
    }
    if (varDeclTyped_) {
        std::function<void(Statement*)> setShort = [&](Statement* s) {
            if (auto* vd = dynamic_cast<VariableDeclaration*>(s)) vd->isShort = varDeclShort_ ? 1 : 0;
            else if (auto* cs = dynamic_cast<CompoundStatement*>(s); cs && cs->isDeclGroup)
                for (auto& x : cs->statements) setShort(x.get());
        };
        setShort(st.get());
    }
    varDeclEncoding_ = saved;
    varDeclShort_ = savedShort;
    varDeclTyped_ = savedTyped;
    return st;
}

std::unique_ptr<Statement> Parser::parseVariableDeclarationImpl(bool isVolatile, bool isConst, bool isStatic, bool isRegister, bool isStriped) {
    std::shared_ptr<FuncPtrSignature> fpPointeeSig;   // fp *p: fp's signature (#1341)
    int constexprSign = -1;
    const bool isConstexpr = declIsConstexpr(pos, constexprSign);   // (#804)
    std::unique_ptr<Expression> alignmentExpr = nullptr;
    if (match(TokenType::ALIGNAS)) {
        expect(TokenType::OPEN_PAREN, "Expected '(' after '_Alignas'");
        if (isTypeStartToken()) {
            auto ts = parseTypeSpecifier();
            alignmentExpr = std::make_unique<AlignofExpression>(ts.name, ts.pointerLevel);
        } else {
            alignmentExpr = parseExpression();
        }
        expect(TokenType::CLOSE_PAREN, "Expected ')' after alignment expression");
    }

    const Token& typeToken = peek();
    size_t specStart = pos;
    // __auto_type (auto, #811): the type is the initializer's
    bool autoType = false;
    for (size_t k = pos; k < tokens.size(); k++) {
        TokenType t = tokens[k].type;
        if (t == TokenType::CONST || t == TokenType::VOLATILE || t == TokenType::STATIC || t == TokenType::REGISTER) continue;
        autoType = t == TokenType::IDENTIFIER && tokens[k].value == "__auto_type";
        break;
    }
    std::string type;
    bool isSigned = false;
    bool plainInt = false;   // no signed/unsigned written, not a typedef
    int basePtrLevel = 0;
    int addressSpace = 0;  // Phase 97: Track address space qualifier
    std::vector<int> typedefArrayDims;
    int tsFarInner = -1;   // the type's own pointer levels (#990)
    if (match(TokenType::TYPEOF)) {
        // typeof(expr) or typeof(type) — resolve to type name
        expect(TokenType::OPEN_PAREN, "Expected '(' after typeof");
        if (isTypeStartToken()) {
            auto ts = parseTypeSpecifier();
            type = ts.name;
            isSigned = ts.isSigned;
            addressSpace = ts.addressSpace;  // Phase 97: Extract address space
            basePtrLevel = ts.pointerLevel;  // typeof(char *): a pointer
        } else {
            // typeof(expression): a variable's declared type, else int
            auto expr = parseExpression();
            DeclType dt = typeofExpr(expr.get());
            type = dt.type;
            isSigned = dt.isSigned;
            basePtrLevel = dt.ptrLevel;
            // typeof(a) of an array: the array type (a run-time size is not kept)
            if (std::find(dt.arrayDims.begin(), dt.arrayDims.end(), 0) == dt.arrayDims.end())
                typedefArrayDims = dt.arrayDims;
        }
        expect(TokenType::CLOSE_PAREN, "Expected ')' after typeof");
    } else {
        // Save pos so we can rewind past any stars that parseTypeSpecifier consumes
        // (stars and pointer-const are handled separately below for variable declarations)
        size_t preTypePos = pos;
        auto ts = parseTypeSpecifier();
        varDeclEncoding_ = ts.encoding;
        varDeclShort_ = ts.isShort;
        varDeclTyped_ = true;
        if (ts.valid) {
            type = ts.name;
            isSigned = ts.isSigned;
            plainInt = !ts.fromTypedef && !ts.isUnsigned && !ts.isSigned &&
                       (ts.name == "char" || ts.name == "short" || ts.name == "int" || ts.name == "long");
            addressSpace = ts.addressSpace;  // Phase 97: Extract address space
            tsFarInner = ts.pointerLevel - ts.starsParsed;   // (the typedef's levels; stars are re-read below)
            typedefArrayDims = ts.arrayDims;
            // Rewind past any stars (and their trailing qualifiers) consumed by
            // parseTypeSpecifier, so the existing star/pointer-const handling code
            // below can re-process them correctly. This is needed because
            // parseTypeSpecifier lumps post-star const into ts.isConst, but
            // parseVariableDeclaration needs to distinguish isConst (type qualifier)
            // from isPointerConst (pointer qualifier).
            {
                size_t p = pos;
                bool foundStar = false;
                while (p > preTypePos) {
                    TokenType tt = tokens[p - 1].type;
                    if (tt == TokenType::STAR || tt == TokenType::CONST ||
                        tt == TokenType::VOLATILE || tt == TokenType::RESTRICT ||
                        ((tt == TokenType::FAR || tt == TokenType::NEAR) && p - 1 > preTypePos &&
                         tokens[p - 2].type == TokenType::STAR)) {   // (T * __far *p, #990)
                        if (tt == TokenType::STAR) foundStar = true;
                        p--;
                    } else {
                        break;
                    }
                }
                if (foundStar) {
                    pos = p;
                    // ts.isConst/isVolatile may include post-star qualifiers that
                    // we rewound. Only apply leading/trailing qualifiers that were
                    // consumed BEFORE the stars (those are in the token range
                    // preTypePos..p and already consumed; we re-scan to check).
                    // For simplicity: set isConst/isVolatile only if they were
                    // explicitly set on the type itself (not from stars).
                    // Re-check: was const/volatile present before the star region?
                    for (size_t i = preTypePos; i < p; i++) {
                        if (tokens[i].type == TokenType::CONST) isConst = true;
                        if (tokens[i].type == TokenType::VOLATILE) isVolatile = true;
                    }
                    // stars will be re-counted below; a typedef's own levels
                    // stay (cp *x with typedef char *cp: a char **, #990)
                    basePtrLevel = ts.pointerLevel - ts.starsParsed;
                    // a function pointer's typedef before them (fp *p): a pointer to the
                    // 2-byte function pointer; a function type's (fn *p) takes its first
                    // star as the function pointer itself (#402)
                    if (ts.fnPtrAlias || ts.fnTypeAlias) {
                        if (ts.fnTypeAlias && peek().type == TokenType::STAR) advance();
                        if (peek().type == TokenType::STAR) {
                            ts.isFunctionPointer = false;
                            type = "void";
                            basePtrLevel = 1;
                            fpPointeeSig = ts.funcPtrSig;   // (what *p is, #1341)
                        } else {
                            ts.isFunctionPointer = true;
                            type = "void";
                        }
                    }
                } else {
                    // No stars consumed; safe to apply qualifiers directly
                    if (ts.isConst) isConst = true;
                    if (ts.isVolatile) isVolatile = true;
                    basePtrLevel = ts.pointerLevel; // from typedef only
                }
            }
            if (ts.isFunctionPointer) {
                // Typedef is a function pointer type — create decl directly
                std::string fpName = expect(TokenType::IDENTIFIER, "Expected variable name").value;
                auto decl = setPos(std::make_unique<VariableDeclaration>("void", fpName, 1), typeToken);
                hideEnumConstant(fpName);
                decl->isSigned = false;
                decl->isVolatile = isVolatile;
                decl->isConst = isConst;
                decl->isStatic = isStatic;
                decl->isRegister = isRegister;
                decl->isFunctionPointer = true;
                decl->funcPtrSig = ts.funcPtrSig;
                decl->alignmentExpr = std::move(alignmentExpr);
                // Handle array of function pointers: frob f[] = {abort};
                while (match(TokenType::OPEN_SQUARE)) {
                    if (match(TokenType::CLOSE_SQUARE)) {
                        decl->arrayDims.push_back(0);
                    } else {
                        auto szExpr = parseExpression();
                        int sz = 1;
                        { long cv; if (evalArrayDim(szExpr.get(), cv)) sz = (int)cv; }
                        decl->arrayDims.push_back(sz);
                        expect(TokenType::CLOSE_SQUARE, "Expected ']'");
                    }
                }
                if (match(TokenType::EQUALS)) {
                    if (peek().type == TokenType::OPEN_BRACE)
                        decl->initializer = parseInitializerList();
                    else
                        decl->initializer = parseExpression();
                }
                expect(TokenType::SEMICOLON, "Expected ';'");
                return decl;
            }
        } else if (peek().type == TokenType::IDENTIFIER && !isTypedef(peek().value)) {
            // Implicit int: "static max;", "unsigned d;" (where unsigned was consumed as qualifier)
            type = "int";
        } else {
            throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Expected type for variable declaration. Found '" + peek().typeToString() + "' instead."));
        }
    }

    int ptrLevel = basePtrLevel;

    // Consume any qualifiers that appear after the type keyword (e.g., int volatile x)
    while (peek().type == TokenType::VOLATILE || peek().type == TokenType::CONST ||
           peek().type == TokenType::RESTRICT || peek().type == TokenType::SIGNED ||
           peek().type == TokenType::UNSIGNED || peek().type == TokenType::ATTRIBUTE ||
           peek().type == TokenType::EXTENSION) {
        if (tryParseAttribute() || match(TokenType::EXTENSION)) continue;
        if (match(TokenType::VOLATILE)) isVolatile = true;
        else if (match(TokenType::CONST)) isConst = true;
        else if (match(TokenType::SIGNED)) isSigned = true;
        else if (match(TokenType::UNSIGNED)) { /* already unsigned by type match */ }
        else match(TokenType::RESTRICT);
    }

    bool isPointerConst = false;
    // volatile T *p: what p points to is volatile, not p (char * volatile p)
    bool ptrVolatile = false;
    unsigned constStars = 0;    // bit j: const after the j-th '*' (from 1)
    int stars = 0;
    int farInner = tsFarInner >= 0 ? tsFarInner : basePtrLevel;   // the far pointer's pointee's own levels (a typedef's, #990)
    while (true) {
        if (tryParseAttribute() || match(TokenType::EXTENSION)) {
            continue;
        }
        if (match(TokenType::STAR)) {
            ptrLevel++;
            stars++;
            // (only the last '*''s qualifiers are the variable's: in T *const *p
            // the pointers p points to are const, not p, #334)
            isPointerConst = false;
            ptrVolatile = false;
            while (peek().type == TokenType::CONST || peek().type == TokenType::VOLATILE || peek().type == TokenType::RESTRICT ||
                   peek().type == TokenType::FAR || peek().type == TokenType::NEAR || peek().type == TokenType::ATTRIBUTE) {
                if (peek().type == TokenType::ATTRIBUTE) { if (!tryParseAttribute()) break; continue; }   // (T *__inline_var p, #776)
                if (match(TokenType::CONST)) { isPointerConst = true; constStars |= 1u << stars; }
                else if (match(TokenType::VOLATILE)) ptrVolatile = true;
                // T * __far *p: the next '*' is the far one, the levels
                // so far its pointee's (#990)
                else if (match(TokenType::FAR)) { addressSpace = 3; farInner = ptrLevel; }
                else if (match(TokenType::NEAR)) { addressSpace = 4; farInner = ptrLevel; }
                else match(TokenType::RESTRICT);
            }
            continue;
        }
        break;
    }

    bool declVolatile = ptrLevel > basePtrLevel ? ptrVolatile : isVolatile;

    // Check for function pointer declaration: type (*name)(params) or type (*name[size])(params)
    // Also handles: type (*name(params))(result) — function returning function pointer
    // (T (__far *p)[N]: a far pointer to an array, #347)
    int declSpace = addressSpace;
    if (peek().type == TokenType::OPEN_PAREN && pos + 2 < tokens.size() &&
        (tokens[pos + 1].type == TokenType::FAR || tokens[pos + 1].type == TokenType::NEAR) &&
        tokens[pos + 2].type == TokenType::STAR) {
        size_t p = pos + 3;
        while (p < tokens.size() && (tokens[p].type == TokenType::VOLATILE || tokens[p].type == TokenType::CONST ||
                                     tokens[p].type == TokenType::RESTRICT)) p++;
        if (p + 2 < tokens.size() && tokens[p].type == TokenType::IDENTIFIER &&
            tokens[p + 1].type == TokenType::CLOSE_PAREN && tokens[p + 2].type == TokenType::OPEN_SQUARE) {
            declSpace = tokens[pos + 1].type == TokenType::FAR ? 3 : 4;
            tokens.erase(tokens.begin() + pos + 1);   // (then as T (*p)[N])
        }
    }
    if (peek().type == TokenType::OPEN_PAREN && pos + 1 < tokens.size() && tokens[pos + 1].type == TokenType::STAR) {
        advance(); // consume '('
        advance(); // consume '*'
        bool fpPtrConst = false;
        while (match(TokenType::VOLATILE) || match(TokenType::CONST) || match(TokenType::RESTRICT))
            if (tokens[pos - 1].type == TokenType::CONST) fpPtrConst = true;
        std::string fpName = expect(TokenType::IDENTIFIER, "Expected function pointer name").value;

        // Handle complex declarators: if next is '(' it's a function declarator like (*name(void))
        // Parse array dimensions and function parameters
        std::vector<int> fpArrayDims;
        while (match(TokenType::OPEN_SQUARE)) {
            if (peek().type == TokenType::CLOSE_SQUARE) {
                fpArrayDims.push_back(0);
                advance(); // consume ']'
            } else {
                auto szExpr = parseExpression();
                int arrSize = 1;
                { long cv; if (evalArrayDim(szExpr.get(), cv)) arrSize = (int)cv; }
                fpArrayDims.push_back(arrSize);
                expect(TokenType::CLOSE_SQUARE, "Expected ']'");
            }
        }

        // If we see '(' here, it's a function declarator: (*name(params))(return_type)
        // Skip the function parameters for now; they'll be parsed as the final return type
        if (peek().type == TokenType::OPEN_PAREN) {
            advance(); // consume '('
            // Skip parameters until matching ')'
            int parenDepth = 1;
            while (parenDepth > 0 && peek().type != TokenType::END_OF_FILE) {
                if (match(TokenType::OPEN_PAREN)) parenDepth++;
                else if (match(TokenType::CLOSE_PAREN)) parenDepth--;
                else advance();
            }
        }

        expect(TokenType::CLOSE_PAREN, "Expected ')' after function pointer name");
        // A pointer to an array: T (*name)[N]...
        if (peek().type == TokenType::OPEN_SQUARE && fpArrayDims.empty()) {
            auto decl = setPos(std::make_unique<VariableDeclaration>(type, fpName, ptrLevel + 1), typeToken);
            hideEnumConstant(fpName);
            decl->isSigned = isSigned;
            decl->isVolatile = isVolatile;
            decl->isConst = isConst;
            decl->isStatic = isStatic;
            decl->isRegister = isRegister;
            decl->alignmentExpr = std::move(alignmentExpr);
            while (match(TokenType::OPEN_SQUARE)) {
                auto szExpr = parseExpression();
                int arrSize = 1;
                { long cv; if (evalArrayDim(szExpr.get(), cv)) arrSize = (int)cv; }
                decl->ptrArrayDims.push_back(arrSize);
                expect(TokenType::CLOSE_SQUARE, "Expected ']'");
            }
            // (pair (*p)[3]: rows of the typedef's arrays)
            decl->ptrArrayDims.insert(decl->ptrArrayDims.end(), typedefArrayDims.begin(), typedefArrayDims.end());
            // T (__far *p)[N]: the far pointer's pointee is the row
            // ("__farp T[N]", #347)
            if ((declSpace == 3 || declSpace == 4) && decl->pointerLevel == 1) {
                std::string ft = farArrayType(type, decl->ptrArrayDims);
                int lvl = 1, sp = declSpace;
                bool sg = isSigned;
                farPointer(ft, lvl, sp, sg);
                decl->type = ft;
                decl->pointerLevel = 0;
                decl->isSigned = false;
                decl->ptrArrayDims.clear();
                decl->isConst = fpPtrConst;
            }
            while (tryParseAttribute()) {}
            if (match(TokenType::EQUALS)) {
                if (peek().type == TokenType::OPEN_BRACE) decl->initializer = parseInitializerList();
                else decl->initializer = parseExpression();
            }
            expect(TokenType::SEMICOLON, "Expected ';'");
            return decl;
        }
        auto fpSig = parseFuncPtrParams(type, ptrLevel, isSigned);
        auto decl = setPos(std::make_unique<VariableDeclaration>("void", fpName, 1), typeToken);
        hideEnumConstant(fpName);
        decl->isSigned = false;
        decl->isVolatile = isVolatile;
        decl->isConst = isConst;
        decl->isStatic = isStatic;
        decl->isRegister = isRegister;
        decl->isStriped = isStriped;
        decl->isFunctionPointer = true;
        decl->funcPtrSig = fpSig;
        decl->alignmentExpr = std::move(alignmentExpr);
        decl->arrayDims = fpArrayDims;
        if (match(TokenType::EQUALS)) {
            if (peek().type == TokenType::OPEN_BRACE) {
                decl->initializer = parseInitializerList();
            } else {
                decl->initializer = parseExpression();
            }
        }
        expect(TokenType::SEMICOLON, "Expected ';'");
        return decl;
    }

    unparenName(pos);   // int (x)
    std::string name = expect(TokenType::IDENTIFIER, "Expected variable name").value;
    std::vector<int> arrayDims;
    std::vector<std::shared_ptr<Expression>> vlaDimExprs;
    bool isVla = false;
    bool unsizedArray = false;
    while (match(TokenType::OPEN_SQUARE)) {
        if (peek().type == TokenType::CLOSE_SQUARE) {
            // Empty brackets: size inferred from initializer
            arrayDims.push_back(0);
            unsizedArray = true;
        } else {
            auto sizeExpr = parseExpression();
            // Evaluate constant array size: integer literals, sizeof, constant expressions
            int arrSize = 0;
            long cv;
            bool constSize = evalArrayDim(sizeExpr.get(), cv);
            if (constSize) arrSize = (int)cv;
            else if (auto* szExpr = dynamic_cast<SizeofExpression*>(sizeExpr.get())) {
                if (szExpr->typeName == "int" || szExpr->typeName == "short") arrSize = 2;
                else if (szExpr->typeName == "long") arrSize = 4;
                else if (szExpr->typeName == "char") arrSize = 1;
                else arrSize = 2; // default
                for (int _p = 0; _p < szExpr->pointerLevel; _p++) arrSize = 2;
            }
            else arrSize = 0; // a run-time size: a variable-length array
            if (!constSize && arrSize == 0 && !dynamic_cast<SizeofExpression*>(sizeExpr.get())) {
                isVla = true;
                vlaDimExprs.push_back(std::shared_ptr<Expression>(std::move(sizeExpr)));
            } else {
                vlaDimExprs.push_back(nullptr);
            }
            arrayDims.push_back(arrSize);
        }
        if (vlaDimExprs.size() < arrayDims.size()) vlaDimExprs.push_back(nullptr);
        expect(TokenType::CLOSE_SQUARE, "Expected ']' after array size");
    }
    // pair *p (typedef T pair[N]): a pointer to the array (#347), else the
    // typedef's dimensions follow the declarator's
    std::vector<int> rowDims;
    std::string declType = type;
    if (!typedefArrayDims.empty() && ptrLevel == basePtrLevel + 1 && arrayDims.empty()) {
        if ((addressSpace == 3 || addressSpace == 4) && ptrLevel == 1) declType = farArrayType(type, typedefArrayDims);
        else rowDims = typedefArrayDims;
    } else {
        arrayDims.insert(arrayDims.end(), typedefArrayDims.begin(), typedefArrayDims.end());
    }
    // T __far *p: a far pointer (#68)
    bool declSigned = isSigned;
    bool farPtr = farPointer(declType, ptrLevel, addressSpace, declSigned, farInner);
    auto decl = setPos(std::make_unique<VariableDeclaration>(declType, name, ptrLevel), typeToken);
    if (ptrLevel == 2) decl->pointeeFpSig = fpPointeeSig;   // fp *p: void ** (#1341)
    hideEnumConstant(name);
    if (!rowDims.empty()) decl->ptrArrayDims = rowDims;
    if (isVla) {
        vlaDimExprs.resize(arrayDims.size());  // typedef dimensions are constant
        decl->vlaDimExprs = std::move(vlaDimExprs);
    }
    decl->isSigned = declSigned;
    decl->isPlainUnsigned = plainInt && !isSigned && ptrLevel == 0 && !farPtr;
    decl->isVolatile = declVolatile;
    decl->pointeeVolatile = ptrLevel > 0 && isVolatile;
    decl->isConst = isConst;
    decl->isStatic = isStatic;
    decl->isRegister = isRegister;
    decl->isStriped = isStriped;
    decl->isPointerConst = isPointerConst;
    for (int j = 1; j < stars && j < 16; j++)
        if (constStars & (1u << j)) decl->innerConstMask |= 1u << (stars - j);
    if (farPtr && ptrLevel == 0) {
        // (the qualifiers of what it points to are not kept; T __far *const p is const)
        decl->isConst = isPointerConst;
        decl->isVolatile = false;
        decl->isPointerConst = false;
    }
    decl->addressSpace = addressSpace;  // Phase 97: Set address space qualifier
    decl->alignmentExpr = std::move(alignmentExpr);
    decl->arrayDims = arrayDims;
    // int x __attribute__((aligned(8))) = 5;
    while (tryParseAttribute()) {}

    if (match(TokenType::EQUALS)) {
        if (peek().type == TokenType::OPEN_BRACE) {
            decl->initializer = parseInitializerList();
        } else {
            decl->initializer = parseExpression();
        }
    }
    if (autoType) deduceAutoType(*decl, typeToken, type, isSigned, basePtrLevel, ptrLevel);

    // Infer array size from initializer for unsized arrays (e.g., char x[] = "str")
    if (unsizedArray && decl->initializer && !decl->arrayDims.empty() && decl->arrayDims[0] == 0) {
        if (auto* strLit = dynamic_cast<StringLiteral*>(decl->initializer.get())) {
            decl->arrayDims[0] = (int)strLit->value.length() + 1; // +1 for NUL
        } else if (auto* initList = dynamic_cast<InitializerList*>(decl->initializer.get())) {
            decl->arrayDims[0] = initListLength(*initList);
        }
    }

    recordVarSize(name, decl->type, ptrLevel, decl->arrayDims);

    // Skip __attribute__ after variable declaration: int x __attribute__((unused));
    while (tryParseAttribute()) {}
    decl->alignment = std::max(decl->alignment, takePendingAlign());
    decl->isNoescape = takePendingNoescape();
    decl->isInlineVar = takePendingInlineVar();   // (#776)
    decl->section = takePendingSection(true);
    decl->bank = takePendingBank();
    pendingPurity_ = 0;   // (on a variable: no effect)
    if (pendingRegs_) {   // (#770: likewise)
        pendingRegs_ = pendingCarry_ = false;
        throw std::runtime_error(formatDiagnostic(decl->sourceFile, decl->line, decl->column, Severity::Error,
            "__regs applies to a function returning a struct or union, not to '" + decl->name + "'"));
    }
    if (pendingCarry_) {   // (#770: a function's; not a pointer's, whose calls could not know it)
        pendingCarry_ = false;
        throw std::runtime_error(formatDiagnostic(decl->sourceFile, decl->line, decl->column, Severity::Error,
            "__carry applies to a function returning bool, not to '" + decl->name + "'"));
    }
    if (takeDeclAttrs(decl->name, false)) decl->isMaybeUnused = true;   // (#803)
    applyAlias(decl->name);
    applyVectorMode(decl->type, decl->pointerLevel, decl->isSigned);
    declTypes_[decl->name] = {decl->type, decl->pointerLevel, decl->isSigned, decl->arrayDims};
    if (isConstexpr) registerConstexpr(*decl, constexprSign);

    // --- Multi-variable declarations: int a, b = 3, *c, d[4]; ---
    if (peek().type == TokenType::COMMA) {
        const bool declNoescape = decl->isNoescape;   // (decl moves into the group)
        const bool declInlineVar = decl->isInlineVar;
        const int declBank = decl->bank;
        const std::string declSection = decl->section;
        auto compound = setPos(std::make_unique<CompoundStatement>(), typeToken);
        compound->isDeclGroup = true;
        compound->statements.push_back(std::move(decl));

        while (peek().type == TokenType::COMMA) {
            // int x, f(void); — a function declarator ends this declaration:
            // the rest becomes a declaration of its own with the same specifiers
            {
                size_t j = pos + 1;
                while (j < tokens.size() && (tokens[j].type == TokenType::STAR || tokens[j].type == TokenType::CONST ||
                       tokens[j].type == TokenType::VOLATILE || tokens[j].type == TokenType::RESTRICT)) j++;
                if (j + 1 < tokens.size() && tokens[j].type == TokenType::IDENTIFIER &&
                    tokens[j + 1].type == TokenType::OPEN_PAREN) {
                    std::vector<Token> spec;
                    auto kw = [&](TokenType t, const char* v) { Token k = tokens[pos]; k.type = t; k.value = v; spec.push_back(k); };
                    if (isStatic) kw(TokenType::STATIC, "static");
                    if (isConst) kw(TokenType::CONST, "const");
                    if (isVolatile) kw(TokenType::VOLATILE, "volatile");
                    for (size_t k = specStart; k < tokens.size() && k < pos; k++) {
                        if (tokens[k].type == TokenType::STAR ||
                            (tokens[k].type == TokenType::IDENTIFIER && tokens[k].value == name)) break;
                        spec.push_back(tokens[k]);
                    }
                    tokens[pos].type = TokenType::SEMICOLON;
                    tokens[pos].value = ";";
                    insertTokens(pos + 1, spec);
                    break;
                }
            }
            advance();
            // Parse additional declarators reusing the same base type
            int extraPtr = basePtrLevel;
            // const/volatile after each '*': the last one's are the variable's
            bool extraPtrConst = false, extraPtrVolatile = false;
            unsigned extraConstStars = 0;
            int extraStars = 0;
            int extraInner = basePtrLevel, extraStarSpace = 0;   // (T * __far *b, #990)
            while (match(TokenType::STAR)) {
                extraPtr++;
                extraStars++;
                extraPtrConst = extraPtrVolatile = false;
                while (peek().type == TokenType::CONST || peek().type == TokenType::VOLATILE || peek().type == TokenType::RESTRICT ||
                       peek().type == TokenType::FAR || peek().type == TokenType::NEAR || peek().type == TokenType::ATTRIBUTE) {
                    if (peek().type == TokenType::ATTRIBUTE) { if (!tryParseAttribute()) break; continue; }   // (T *a, *__inline_var b, #776)
                    if (match(TokenType::CONST)) { extraPtrConst = true; extraConstStars |= 1u << extraStars; }
                    else if (match(TokenType::VOLATILE)) extraPtrVolatile = true;
                    else if (match(TokenType::FAR)) { extraStarSpace = 3; extraInner = extraPtr; }
                    else if (match(TokenType::NEAR)) { extraStarSpace = 4; extraInner = extraPtr; }
                    else match(TokenType::RESTRICT);
                }
            }
            unparenName(pos);   // int a, (b)
            std::string extraName = expect(TokenType::IDENTIFIER, "Expected variable name").value;
            declTypes_[extraName] = {type, extraPtr, isSigned};
            std::vector<int> extraDims;
            bool extraUnsized = false;
            while (match(TokenType::OPEN_SQUARE)) {
                if (peek().type == TokenType::CLOSE_SQUARE) {
                    extraDims.push_back(0);
                    extraUnsized = true;
                } else {
                    const Token& dimTok = peek();
                    auto stExpr = parseExpression();
                    long cv;
                    if (!evalArrayDim(stExpr.get(), cv))
                        throw std::runtime_error(formatDiagnostic(dimTok.sourceFile, dimTok.line, dimTok.column, Severity::Error,
                            "array size of '" + extraName + "' is not a constant expression"));
                    extraDims.push_back((int)cv);
                }
                expect(TokenType::CLOSE_SQUARE, "Expected ']' after array size");
            }
            // Append typedef array dimensions
            extraDims.insert(extraDims.end(), typedefArrayDims.begin(), typedefArrayDims.end());
            int extraSpace = extraStarSpace ? extraStarSpace : addressSpace;
            std::string extraType = type;
            bool extraSigned = isSigned;
            bool extraFar = farPointer(extraType, extraPtr, extraSpace, extraSigned, extraInner);
            declTypes_[extraName] = {extraType, extraPtr, extraSigned, extraDims};
            auto extraDecl = setPos(std::make_unique<VariableDeclaration>(extraType, extraName, extraPtr), typeToken);
            hideEnumConstant(extraName);
            extraDecl->isSigned = extraSigned;
            extraDecl->isPlainUnsigned = plainInt && !isSigned && extraPtr == 0 && !extraFar;
            extraDecl->isVolatile = extraPtr > basePtrLevel ? extraPtrVolatile : isVolatile;
            extraDecl->pointeeVolatile = extraPtr > 0 && isVolatile;
            extraDecl->isConst = isConst;
            extraDecl->isStatic = isStatic;
            extraDecl->isRegister = isRegister;
            extraDecl->isStriped = isStriped;
            extraDecl->isPointerConst = extraPtrConst;
            for (int j = 1; j < extraStars && j < 16; j++)
                if (extraConstStars & (1u << j)) extraDecl->innerConstMask |= 1u << (extraStars - j);
            if (extraFar && extraPtr == 0) {
                extraDecl->isConst = extraPtrConst;
                extraDecl->isVolatile = false;
                extraDecl->isPointerConst = false;
            }
            extraDecl->addressSpace = extraSpace;  // Phase 97: Set address space qualifier
            extraDecl->isNoescape = declNoescape || takePendingNoescape();
            extraDecl->isInlineVar = declInlineVar || takePendingInlineVar();
            extraDecl->section = takePendingSection(true);
            extraDecl->bank = takePendingBank();
            if (extraDecl->bank < 0) extraDecl->bank = declBank;
            if (extraDecl->section.empty()) extraDecl->section = declSection;
            extraDecl->arrayDims = extraDims;
            recordVarSize(extraName, extraType, extraPtr, extraDims);
            if (match(TokenType::EQUALS)) {
                if (peek().type == TokenType::OPEN_BRACE) {
                    extraDecl->initializer = parseInitializerList();
                } else {
                    extraDecl->initializer = parseExpression();
                }
            }
            if (extraUnsized && extraDecl->initializer && !extraDecl->arrayDims.empty() && extraDecl->arrayDims[0] == 0) {
                if (auto* sl = dynamic_cast<StringLiteral*>(extraDecl->initializer.get()))
                    extraDecl->arrayDims[0] = (int)sl->value.length() + 1;
                else if (auto* il = dynamic_cast<InitializerList*>(extraDecl->initializer.get()))
                    extraDecl->arrayDims[0] = initListLength(*il);
            }
            if (isConstexpr) registerConstexpr(*extraDecl, constexprSign);
            compound->statements.push_back(std::move(extraDecl));
        }

        expect(TokenType::SEMICOLON, "Expected ';'");
        return compound;
    }

    expect(TokenType::SEMICOLON, "Expected ';'");
    return decl;
}

// The tokens [b, e) as source text (sizeof(int) == 2): a static_assert's
// condition in its error
static std::string tokensText(const std::vector<Token>& t, size_t b, size_t e) {
    std::string r;
    for (size_t i = b; i < e && i < t.size(); i++) {
        TokenType c = t[i].type;
        if (i > b) {
            TokenType p = t[i - 1].type;
            bool tight = p == TokenType::OPEN_PAREN || p == TokenType::OPEN_SQUARE || p == TokenType::DOT ||
                         p == TokenType::ARROW || p == TokenType::BANG || p == TokenType::TILDE ||
                         c == TokenType::CLOSE_PAREN || c == TokenType::CLOSE_SQUARE || c == TokenType::COMMA ||
                         c == TokenType::DOT || c == TokenType::ARROW || c == TokenType::OPEN_SQUARE ||
                         (c == TokenType::OPEN_PAREN && (p == TokenType::IDENTIFIER || p == TokenType::SIZEOF ||
                                                         p == TokenType::ALIGNOF || p == TokenType::GENERIC));
            if (!tight) r += ' ';
        }
        if (c == TokenType::STRING_LITERAL || c == TokenType::ASCII_STRING_LITERAL) r += "\"" + t[i].value + "\"";
        else r += t[i].value;
    }
    return r;
}

// _Static_assert / static_assert (C23, #800): (expr) or (expr, "message")
std::unique_ptr<StaticAssert> Parser::parseStaticAssert() {
    const Token& startToken = expect(TokenType::STATIC_ASSERT, "Expected '_Static_assert'");
    std::string kw = startToken.value;
    expect(TokenType::OPEN_PAREN, "Expected '(' after '" + kw + "'");
    size_t condStart = pos;
    auto condition = parseExpression();
    std::string text = tokensText(tokens, condStart, pos);
    std::string message;
    if (match(TokenType::COMMA)) {
        message = expect(TokenType::STRING_LITERAL, "Expected string literal for '" + kw + "' message").value;
        // "a" "b": one message
        while (peek().type == TokenType::STRING_LITERAL) message += advance().value;
    }
    expect(TokenType::CLOSE_PAREN, "Expected ')' after '" + kw + "'");
    expect(TokenType::SEMICOLON, "Expected ';'");
    // Evaluated here, where the declarations so far give sizeof x (the
    // folder, which checks it, knows no variable's size): its value as a
    // literal. One the parser cannot evaluate is left to the folder
    if (long cv; evalConstInt(condition.get(), cv)) condition = setPos(std::make_unique<IntegerLiteral>(cv != 0), startToken);
    auto sa = setPos(std::make_unique<StaticAssert>(std::move(condition), message), startToken);
    sa->exprText = text;
    return sa;
}

std::unique_ptr<StructDefinition> Parser::parseStructDefinition(bool isUnion) {
    const Token& startToken = tokens[pos-1]; // 'struct' or 'union'
    bool isUnpacked = match(TokenType::UNPACKED);
    // Skip __attribute__ after struct/union keyword: struct __attribute__((packed)) S { }
    while (tryParseAttribute()) {}
    int structAlign = takePendingAlign();
    std::string name;
    if (peek().type == TokenType::IDENTIFIER) {
        name = advance().value;
        declareTag(name, (isUnion ? "union " : "struct ") + name);   // (its own members may name it)
    } else {
        name = (isUnion ? "<anon_union_" : "<anon_struct_") + std::to_string(anonymousAggregateCount++) + ">";
    }

    // 'final' keyword: struct Leaf final : Component { } or struct Leaf final { }
    bool structIsFinal = false;
    if (peek().type == TokenType::IDENTIFIER && peek().value == "final") {
        advance();
        structIsFinal = true;
    }

    // Phase 3: Single inheritance — struct Dog : Animal { ... }
    std::string parentStruct;
    if (match(TokenType::COLON)) {
        // Expect parent struct name
        if (match(TokenType::STRUCT) || match(TokenType::IDENTIFIER)) {
            // Could be "struct Name" or just "Name"
            if (tokens[pos-1].type == TokenType::STRUCT) {
                parentStruct = expect(TokenType::IDENTIFIER, "Expected parent struct name").value;
            } else {
                parentStruct = tokens[pos-1].value;
            }
        }
    }

    expect(TokenType::OPEN_BRACE, "Expected '{'");
    auto def = setPos(std::make_unique<StructDefinition>(name, isUnion), startToken);
    def->isUnpacked = isUnpacked;
    def->isFinal = structIsFinal;
    def->parentStruct = parentStruct;
    def->alignment = structAlign;

    // Validate: cannot inherit from a final struct
    if (!parentStruct.empty() && structs.count(parentStruct) && structs[parentStruct]->isFinal) {
        throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "cannot inherit from final struct '" + parentStruct + "'"));
    }

    while (peek().type != TokenType::CLOSE_BRACE && peek().type != TokenType::END_OF_FILE) {
        // _Static_assert / static_assert among the members: checked here
        // (the members so far are not variables the folder could size)
        if (peek().type == TokenType::STATIC_ASSERT) {
            auto sa = parseStaticAssert();
            auto* lit = dynamic_cast<IntegerLiteral*>(sa->condition.get());
            if (!lit)
                throw std::runtime_error("Static assertion condition is not a constant expression at " +
                                         std::to_string(sa->line) + ":" + std::to_string(sa->column));
            if (lit->value == 0) throw std::runtime_error(sa->failure());
            continue;
        }
        // Check for struct method: type name(params) { body }
        // Handle 'static', 'virtual' keywords
        bool methodIsVirtual = false;
        bool methodIsStatic = false;
        if (peek().type == TokenType::STATIC) {
            advance(); // consume 'static'
            methodIsStatic = true;
        }
        if (peek().type == TokenType::IDENTIFIER && peek().value == "virtual") {
            if (methodIsStatic) {
                throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "a method cannot be both 'static' and 'virtual'"));
            }
            advance(); // consume 'virtual'
            methodIsVirtual = true;
            def->hasVirtual = true;
        }

        // A constructor (#814): a method named after the struct, no result
        // type: name__ctor(this, ...)
        if (!isUnion && peek().type == TokenType::IDENTIFIER && peek().value == name && pos + 1 < tokens.size() &&
            tokens[pos + 1].type == TokenType::OPEN_PAREN) {
            const Token& at = peek();
            if (methodIsVirtual || methodIsStatic)
                throw std::runtime_error(formatDiagnostic(at.sourceFile, at.line, at.column, Severity::Error,
                    "a constructor cannot be 'static' or 'virtual'"));
            if (ctorParams_.count(name))
                throw std::runtime_error(formatDiagnostic(at.sourceFile, at.line, at.column, Severity::Error,
                    "struct '" + name + "' has a constructor already (a struct has one)"));
            inStructMethod_++;
            methodDecl_++;
            std::string savedCtor = ctorParse_, savedBase = ctorBase_;
            ctorParse_ = name;
            ctorBase_ = def->parentStruct;
            auto method = parseFunctionDeclaration();
            ctorParse_ = savedCtor;
            ctorBase_ = savedBase;
            methodDecl_--;
            inStructMethod_--;
            method->name = name + "__ctor";
            // (#808: its calls pass 'this' first, name__ctor(&x, args): its default
            // values a parameter on)
            if (!lastParamDefaults_.empty()) lastParamDefaults_.insert(lastParamDefaults_.begin(), std::vector<Token>{});
            registerDefaults(method->name, tokens[pos > 0 ? pos - 1 : 0]);
            ctorParams_[name] = (int)method->parameters.size();
            method->isMethod = true;
            method->isConstructor = true;
            method->methodStructName = name;
            Parameter thisParam;
            thisParam.type = "struct " + name;
            thisParam.pointerLevel = 1;
            thisParam.isSigned = false;
            thisParam.name = "__this";
            method->parameters.insert(method->parameters.begin(), thisParam);
            def->methods.push_back(std::move(method));
            continue;
        }

        if (!isUnion && (methodIsVirtual || methodIsStatic || isFunctionDeclaration())) {
            // 'this' in a non-static method body names the hidden __this parameter
            if (!methodIsStatic) inStructMethod_++;
            methodDecl_++;
            auto method = parseFunctionDeclaration();
            methodDecl_--;
            if (!methodIsStatic) inStructMethod_--;
            method->isVirtual = methodIsVirtual;
            method->isStatic = methodIsStatic;
            // Mangle name: StructName__methodName
            std::string origName = method->name;
            method->name = name + "__" + origName;
            registerDefaults(method->name, tokens[pos > 0 ? pos - 1 : 0]);   // (#808: before 'this' is added)
            method->isMethod = true;
            method->methodStructName = name;
            // Add hidden 'this' parameter for non-static methods
            if (!methodIsStatic) {
                Parameter thisParam;
                thisParam.type = "struct " + name;
                thisParam.pointerLevel = 1;
                thisParam.isSigned = false;
                thisParam.name = "__this";
                method->parameters.insert(method->parameters.begin(), thisParam);
            }
            def->methods.push_back(std::move(method));
            continue;
        }

        std::unique_ptr<Expression> mAlignmentExpr = nullptr;
        if (match(TokenType::ALIGNAS)) {
            expect(TokenType::OPEN_PAREN, "Expected '(' after '_Alignas'");
            if (isTypeStartToken()) {
                auto ts = parseTypeSpecifier();
                mAlignmentExpr = std::make_unique<AlignofExpression>(ts.name, ts.pointerLevel);
            } else {
                mAlignmentExpr = parseExpression();
            }
            expect(TokenType::CLOSE_PAREN, "Expected ')' after alignment expression");
        }

        if (peek().type == TokenType::STRUCT || peek().type == TokenType::UNION) {
            bool isNestedUnion = peek().type == TokenType::UNION;
            if (pos + 1 < tokens.size() && tokens[pos+1].type == TokenType::OPEN_BRACE) {
                // Determine if this is an anonymous nested struct (no member name)
                size_t scan = pos + 2;
                int braceCount = 1;
                while (scan < tokens.size() && braceCount > 0) {
                    if (tokens[scan].type == TokenType::OPEN_BRACE) braceCount++;
                    else if (tokens[scan].type == TokenType::CLOSE_BRACE) braceCount--;
                    scan++;
                }
                while (scan < tokens.size()) {
                    if (tokens[scan].type == TokenType::ATTRIBUTE) {
                        scan++;
                        if (scan < tokens.size() && tokens[scan].type == TokenType::OPEN_PAREN) {
                            scan++;
                            int parens = 1;
                            while (scan < tokens.size() && parens > 0) {
                                if (tokens[scan].type == TokenType::OPEN_PAREN) parens++;
                                else if (tokens[scan].type == TokenType::CLOSE_PAREN) parens--;
                                scan++;
                            }
                        }
                    } else {
                        break;
                    }
                }
                if (scan < tokens.size() && tokens[scan].type == TokenType::SEMICOLON) {
                    advance(); // struct/union
                    auto nestedDef = parseStructDefinition(isNestedUnion);
                    std::string nestedTypeName = (isNestedUnion ? "union " : "struct ") + nestedDef->name;
                    { StructMember sm; sm.type = nestedTypeName; sm.pointerLevel = 0; sm.isAnonymous = true; sm.name = "__anon_member_" + std::to_string(anonymousAggregateCount++); def->members.push_back(std::move(sm)); }
                    pendingDefinitions.push_back(std::move(nestedDef));
                    while (tryParseAttribute()) {}
                    match(TokenType::SEMICOLON); // consume optional semicolon
                    continue; 
                }
            }
        }

        bool mIsConst = false;
        // the member itself volatile (#825): a volatile before the type
        // qualifies the base type, so a pointer member is volatile only
        // with a volatile after its last '*' (volatile char *p is a plain
        // pointer to volatile chars, char *volatile p a volatile pointer;
        // #840). A pointer a typedef made: volatile when the typedef was
        // (whichever level it qualified)
        bool mIsVolatile = false;
        int mEncoding = -1;   // (#778)
        bool mShort = false;   // (#1351)
        bool baseVolatileOf = false;   // (the base type's: before the type, or the typedef's)
        // (__fastcall__ void (*put)(int): parseFuncPtrParams reads it, #1341)
        while (match(TokenType::VOLATILE) || match(TokenType::CONST) || match(TokenType::RESTRICT) ||
               match(TokenType::FASTCALL)) {
            if (tokens[pos-1].type == TokenType::CONST) mIsConst = true;
            if (tokens[pos-1].type == TokenType::VOLATILE) mIsVolatile = true;
        }

        std::string type;
        bool mIsSigned = false;
        int basePtrLevel = 0;
        int declStars = 0;   // the first declarator's '*'s, if the type specifier took them
        std::vector<int> typedefArrayDims;
        std::vector<std::string> memberTypedefVla;
        std::shared_ptr<FuncPtrSignature> memberFpSig;   // a typedef'd function pointer type
        int mSpace = 0;   // (3: __far, T __far *m a far pointer)
        // a member's type: T __far * a far pointer (#68)
        int mInner = 0;   // the far pointer's pointee's own levels (#990)
        auto memberType = [&](StructMember& m, int level) {
            std::string t = type; int sp = mSpace; bool sg = mIsSigned;
            farPointer(t, level, sp, sg, mInner);
            m.type = t; m.pointerLevel = level; m.isSigned = sg;
        };
        if (peek().type == TokenType::ATTRIBUTE) {
            // __attribute__ as member type prefix — skip and retry
            while (tryParseAttribute()) {}
            continue; // re-enter the member parsing loop
        }
        {
            auto ts = parseTypeSpecifier();
            if (!ts.valid) {
                throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Expected member type"));
            }
            type = ts.name;
            mIsSigned = ts.isSigned;
            mSpace = ts.addressSpace;
            basePtrLevel = ts.pointerLevel;
            mInner = farInnerOf(ts);
            typedefArrayDims = ts.arrayDims;
            memberTypedefVla = ts.vlaDimVars;
            memberFpSig = ts.funcPtrSig;
            if (ts.isConst) mIsConst = true;
            if (ts.isVolatile) mIsVolatile = true;
            mEncoding = ts.encoding;
            mShort = ts.isShort;
            baseVolatileOf = mIsVolatile;
            // with '*'s in the declarator, only a const after the last one
            // makes the member itself const (and volatile, #840)
            if (ts.starsParsed) { mIsConst = ts.lastStarConst; mIsVolatile = ts.lastStarVolatile; }
            declStars = ts.starsParsed;
        }
        // Skip __attribute__ after type, before pointer/name
        while (tryParseAttribute()) {}
        int ptrLevel = basePtrLevel;
        // const before the type qualifies what a declarator's '*' points to:
        // the member itself is const only with a const after its last '*'
        // (const char *p can be changed, char *const p cannot)
        const bool baseConst = mIsConst;
        const bool baseVolatile = baseVolatileOf;
        auto parsePtrQuals = [&](int& level, bool& isConst, bool& isVolatile) {
            while (match(TokenType::STAR)) {
                level++;
                isConst = false;
                isVolatile = false;
                for (;;) {
                    if (match(TokenType::CONST)) { isConst = true; continue; }
                    if (match(TokenType::VOLATILE)) { isVolatile = true; continue; }
                    // T * __far *m (#990)
                    if (match(TokenType::FAR)) { mSpace = 3; mInner = level; continue; }
                    if (match(TokenType::NEAR)) { mSpace = 4; mInner = level; continue; }
                    if (match(TokenType::RESTRICT) || tryParseAttribute() ||
                        match(TokenType::EXTENSION)) continue;
                    break;
                }
            }
        };
        parsePtrQuals(ptrLevel, mIsConst, mIsVolatile);
        // Unnamed bitfield: int : 6;  (no member name, colon follows type)
        if (peek().type == TokenType::COLON) {
            advance(); // consume ':'
            int bw = parseBitfieldWidth(type, "", true);
            StructMember sm;
            sm.type = type; sm.pointerLevel = ptrLevel; sm.isSigned = mIsSigned; sm.isVolatile = mIsVolatile;
            sm.encoding = mEncoding;
            sm.isShort = mShort ? 1 : 0;
            sm.name = "__unnamed_bf_" + std::to_string(def->members.size());
            sm.bitWidth = bw;
            while (tryParseAttribute()) {}
            def->members.push_back(std::move(sm));
            expect(TokenType::SEMICOLON, "Expected ';'");
            continue;
        }

        // Function pointer member: type (*name)(params);
        if (peek().type == TokenType::OPEN_PAREN && pos + 1 < tokens.size() && tokens[pos+1].type == TokenType::STAR) {
            advance(); // (
            advance(); // *
            std::string fpName = expect(TokenType::IDENTIFIER, "Expected function pointer member name").value;
            // Skip array dims on fp name: void (*p[N])()
            while (match(TokenType::OPEN_SQUARE)) {
                int depth = 1;
                while (depth > 0 && peek().type != TokenType::END_OF_FILE) {
                    if (match(TokenType::OPEN_SQUARE)) depth++;
                    else if (peek().type == TokenType::CLOSE_SQUARE) { depth--; if (depth > 0) advance(); }
                    else advance();
                }
                expect(TokenType::CLOSE_SQUARE, "Expected ']'");
            }
            expect(TokenType::CLOSE_PAREN, "Expected ')' after function pointer name");
            // the parameter list: the signature calls through the member use
            std::shared_ptr<FuncPtrSignature> fpSig;
            if (peek().type == TokenType::OPEN_PAREN) fpSig = parseFuncPtrParams(type, ptrLevel, mIsSigned);
            while (tryParseAttribute()) {}
            StructMember sm;
            sm.type = "void"; sm.pointerLevel = 1; sm.isSigned = false;
            sm.name = fpName;
            sm.funcPtrSig = fpSig;
            def->members.push_back(std::move(sm));
            expect(TokenType::SEMICOLON, "Expected ';'");
            continue;
        }

        // A default value: int x = 4; (#810; the IRBuilder checks it is a constant)
        auto parseMemberDefault = [&](StructMember& m) {
            if (peek().type != TokenType::EQUALS) return;
            Token eq = peek();
            advance();
            auto fail = [&](const std::string& msg) {
                throw std::runtime_error(formatDiagnostic(eq.sourceFile, eq.line, eq.column, Severity::Error, msg));
            };
            if (isUnion) fail("a union member cannot have a default value ('" + m.name + "')");
            if (m.isFlexible) fail("a flexible array member cannot have a default value ('" + m.name + "')");
            if (peek().type == TokenType::SEMICOLON || peek().type == TokenType::COMMA)
                fail("Expected a default value after '=' for member '" + m.name + "'");
            m.defaultValue = std::shared_ptr<Expression>(parseExpression());
        };
        std::string memberName = expect(TokenType::IDENTIFIER, "Expected member name").value;
        std::vector<int> memberArrayDims;
        std::vector<std::unique_ptr<Expression>> memberVlaDims;
        bool memberIsVla = false;
        bool isFlexArray = false;
        while (match(TokenType::OPEN_SQUARE)) {
            if (match(TokenType::CLOSE_SQUARE)) {
                // Flexible array member: type name[];
                isFlexArray = true;
                memberArrayDims.push_back(0);
                memberVlaDims.push_back(nullptr);
            } else {
                auto mSizeExpr = parseExpression();
                int mArrSize = 0;
                long cv;
                if (evalArrayDim(mSizeExpr.get(), cv, true)) {
                    mArrSize = (int)cv;
                    memberVlaDims.push_back(nullptr);
                } else {
                    // A run-time size (a struct defined in a function)
                    mArrSize = 1;
                    memberVlaDims.push_back(std::move(mSizeExpr));
                    memberIsVla = true;
                }
                memberArrayDims.push_back(mArrSize);
                expect(TokenType::CLOSE_SQUARE, "Expected ']' after array size");
            }
        }
        // Append typedef array dimensions (run-time ones read their hidden variable)
        memberVlaDims.resize(memberArrayDims.size());
        for (size_t td = 0; td < typedefArrayDims.size(); td++) {
            memberArrayDims.push_back(typedefArrayDims[td]);
            if (td < memberTypedefVla.size() && !memberTypedefVla[td].empty()) {
                memberVlaDims.push_back(std::make_unique<VariableReference>(memberTypedefVla[td]));
                memberIsVla = true;
            } else {
                memberVlaDims.push_back(nullptr);
            }
        }
        if (isFlexArray && memberArrayDims.size() > 1)
            throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Flexible array member '" + memberName + "' cannot be multi-dimensional"));
        int memberBitWidth = 0;
        if (match(TokenType::COLON)) {
            if (!memberArrayDims.empty())
                throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Bitfield member '" + memberName + "' cannot be an array"));
            if (ptrLevel > 0)
                throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Bitfield member '" + memberName + "' cannot be a pointer"));
            memberBitWidth = parseBitfieldWidth(type, memberName, false);
        }
        while (tryParseAttribute()) {}
        StructMember sm;
        memberType(sm, ptrLevel);
        sm.name = memberName; sm.isConst = mIsConst; sm.isVolatile = mIsVolatile; sm.alignment = takePendingAlign();
        sm.encoding = mEncoding;
        sm.isShort = mShort ? 1 : 0;
        takePendingSection(false);
        sm.alignmentExpr = std::move(mAlignmentExpr); sm.isAnonymous = false;
        sm.arrayDims = memberArrayDims; sm.bitWidth = memberBitWidth;
        // a __bit member: a 1-bit field (#73; consecutive ones share a byte)
        if (type == "__bit" && ptrLevel == 0 && memberArrayDims.empty() && sm.bitWidth == 0) sm.bitWidth = 1;
        sm.isFlexible = isFlexArray;
        if (ptrLevel == basePtrLevel && memberArrayDims.empty()) sm.funcPtrSig = memberFpSig;
        if (memberIsVla) {
            memberVlaDims.resize(memberArrayDims.size());
            sm.vlaDimExprs = std::move(memberVlaDims);
        }
        parseMemberDefault(sm);
        def->members.push_back(std::move(sm));

        // Multi-member declarations: long p_x, p_y;
        while (match(TokenType::COMMA)) {
            // (the type's own pointer level: not the first declarator's '*'s,
            // which the type specifier may have taken -- const char *a, *b
            // made b a char **, #333)
            int extraPtr = basePtrLevel - declStars;
            bool extraConst = baseConst;
            bool extraVolatile = baseVolatile;
            parsePtrQuals(extraPtr, extraConst, extraVolatile);
            std::string extraName = expect(TokenType::IDENTIFIER, "Expected member name").value;
            std::vector<int> extraDims;
            bool extraFlex = false;
            while (match(TokenType::OPEN_SQUARE)) {
                if (match(TokenType::CLOSE_SQUARE)) { extraDims.push_back(0); extraFlex = true; }
                else {
                    // a constant expression, as the first declarator's (#563)
                    const Token& sizeTok = peek();
                    auto sizeExpr = parseExpression();
                    long cv;
                    if (!evalArrayDim(sizeExpr.get(), cv, true))
                        throw std::runtime_error(formatDiagnostic(sizeTok.sourceFile, sizeTok.line, sizeTok.column, Severity::Error,
                            "The array size of member '" + extraName + "' is not a constant"));
                    extraDims.push_back((int)cv);
                    expect(TokenType::CLOSE_SQUARE, "Expected ']' after array size");
                }
            }
            // Append typedef array dimensions
            extraDims.insert(extraDims.end(), typedefArrayDims.begin(), typedefArrayDims.end());
            int extraBitWidth = 0;
            if (match(TokenType::COLON)) {
                if (!extraDims.empty())
                    throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Bitfield member '" + extraName + "' cannot be an array"));
                if (extraPtr > 0)
                    throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Bitfield member '" + extraName + "' cannot be a pointer"));
                extraBitWidth = parseBitfieldWidth(type, extraName, false);
            }
            while (tryParseAttribute()) {}
            StructMember esm;
            memberType(esm, extraPtr);
            esm.name = extraName; esm.isConst = extraConst; esm.isVolatile = extraVolatile;
            esm.encoding = mEncoding;
            esm.isShort = mShort ? 1 : 0;
            esm.arrayDims = extraDims; esm.bitWidth = extraBitWidth;
            if (type == "__bit" && extraPtr == 0 && extraDims.empty() && esm.bitWidth == 0) esm.bitWidth = 1;
            esm.isFlexible = extraFlex;
            esm.alignment = takePendingAlign();
            takePendingSection(false);
            parseMemberDefault(esm);
            def->members.push_back(std::move(esm));
        }
        while (tryParseAttribute()) {}
        expect(TokenType::SEMICOLON, "Expected ';'");
    }
    expect(TokenType::CLOSE_BRACE, "Expected '}'");
    // struct S { ... } __attribute__((aligned(N)))
    while (tryParseAttribute()) {}
    def->alignment = std::max(def->alignment, takePendingAlign());
    takePendingSection(false);

    // Phase 3: If this struct has virtual methods, insert __vt pointer as first member
    if (def->hasVirtual || (!def->parentStruct.empty() && structs.count(def->parentStruct) && structs[def->parentStruct]->hasVirtual)) {
        // Check if __vt already exists: a parent with virtual methods has it
        // at offset 0 (the parent's members are laid out first)
        bool hasVt = !def->parentStruct.empty() && structs.count(def->parentStruct) &&
                     structs[def->parentStruct]->hasVirtual;
        for (const auto& m : def->members) { if (m.name == "__vt") { hasVt = true; break; } }
        if (!hasVt) {
            StructMember vtMember;
            vtMember.type = "int"; // pointer to vtable (2 bytes)
            vtMember.pointerLevel = 1;
            vtMember.name = "__vt";
            def->members.insert(def->members.begin(), std::move(vtMember));
        }
        def->hasVirtual = true;
    }

    // Assign vtable slots to virtual methods
    if (def->hasVirtual) {
        int slot = 0;
        // Inherit parent's vtable slot assignments
        if (!def->parentStruct.empty() && structs.count(def->parentStruct)) {
            auto* parent = structs[def->parentStruct];
            for (auto& pm : parent->methods) {
                if (pm->isVirtual) slot = std::max(slot, pm->vtableSlot + 1);
            }
        }
        for (auto& method : def->methods) {
            if (method->isVirtual) {
                // Check if this overrides a parent method (same name)
                bool isOverride = false;
                if (!def->parentStruct.empty() && structs.count(def->parentStruct)) {
                    for (auto& pm : structs[def->parentStruct]->methods) {
                        if (pm->isVirtual && pm->name.substr(pm->name.rfind("__") + 2) == method->name.substr(method->name.rfind("__") + 2)) {
                            // Validate: cannot override a final method
                            if (pm->isFinal) {
                                throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "cannot override final method '" + pm->name.substr(pm->name.rfind("__") + 2) + "' in struct '" + name + "'"));
                            }
                            method->vtableSlot = pm->vtableSlot;
                            isOverride = true;
                            break;
                        }
                    }
                }
                if (!isOverride) {
                    method->vtableSlot = slot++;
                }
            }
        }
    }

    // Validate flexible array members (C99)
    for (size_t i = 0; i < def->members.size(); i++) {
        auto& m = def->members[i];
        // name[0] (GNU zero-length array) may be anywhere, also alone or in a union
        bool isFAM = m.isFlexible && m.arrayDims.size() == 1;
        if (isFAM) {
            if (def->isUnion) {
                throw std::runtime_error(formatDiagnostic(startToken.sourceFile, startToken.line, startToken.column, Severity::Error, "Flexible array member '" + m.name + "' not allowed in union"));
            }
            if (i != def->members.size() - 1) {
                throw std::runtime_error(formatDiagnostic(startToken.sourceFile, startToken.line, startToken.column, Severity::Error, "Flexible array member '" + m.name + "' must be the last member of struct '" + def->name + "'"));
            }
            if (def->members.size() < 2) {
                throw std::runtime_error(formatDiagnostic(startToken.sourceFile, startToken.line, startToken.column, Severity::Error, "struct '" + def->name + "' with flexible array member must have at least one other member"));
            }
        }
    }

    // Validate member types (e.g. unknown nested structs/unions)
    for (auto& m : def->members) {
        if (m.pointerLevel == 0 && m.type.rfind("struct ", 0) == 0) {
            std::string sName = m.type.substr(7);
            if (!structs.count(sName)) {
                throw std::runtime_error(formatDiagnostic(startToken.sourceFile, startToken.line, startToken.column, Severity::Error, "Unknown struct/union type '" + sName + "'"));
            }
        } else if (m.pointerLevel == 0 && m.type.rfind("union ", 0) == 0) {
            std::string uName = m.type.substr(6);
            if (!structs.count(uName)) {
                throw std::runtime_error(formatDiagnostic(startToken.sourceFile, startToken.line, startToken.column, Severity::Error, "Unknown struct/union type '" + uName + "'"));
            }
        }
    }

    // Register for inheritance lookup
    structs[name] = def.get();

    return def;
}

std::unique_ptr<Expression> Parser::parseExpression() {
    auto expr = parseConditional();
    if (match(TokenType::EQUALS) || match(TokenType::PLUS_EQUALS) || match(TokenType::MINUS_EQUALS) ||
        match(TokenType::STAR_EQUALS) || match(TokenType::SLASH_EQUALS) || match(TokenType::PERCENT_EQUALS) ||
        match(TokenType::AMPERSAND_EQUALS) || match(TokenType::PIPE_EQUALS) || match(TokenType::CARET_EQUALS) ||
        match(TokenType::LSHIFT_EQUALS) || match(TokenType::RSHIFT_EQUALS)) {
        const Token& opToken = tokens[pos-1];
        std::string op = opToken.value;
        return setPos(std::make_unique<Assignment>(std::move(expr), parseExpression(), op), opToken);
    }
    return expr;
}

std::unique_ptr<Expression> Parser::parseConditional() {
    auto expr = parseLogicalOr();
    if (match(TokenType::QUESTION_MARK)) {
        const Token& opToken = tokens[pos-1];
        std::unique_ptr<Expression> thenExpr;
        if (peek().type == TokenType::COLON) {
            // GCC Elvis operator: expr ?: default — thenExpr is null (use condition value)
            thenExpr = nullptr;
        } else {
            thenExpr = parseCommaExpression();   // a ? b, c : d
        }
        expect(TokenType::COLON, "Expected ':' in conditional expression");
        auto elseExpr = parseConditional();
        return setPos(std::make_unique<ConditionalExpression>(std::move(expr), std::move(thenExpr), std::move(elseExpr)), opToken);
    }
    return expr;
}

std::unique_ptr<Expression> Parser::parseLogicalOr() {
    auto left = parseLogicalAnd();
    while (match(TokenType::OR)) {
        const Token& opToken = tokens[pos-1];
        std::string op = opToken.value;
        auto right = parseLogicalAnd();
        left = setPos(std::make_unique<BinaryOperation>(op, std::move(left), std::move(right)), opToken);
    }
    return left;
}

std::unique_ptr<Expression> Parser::parseLogicalAnd() {
    auto left = parseBitwiseOr();
    while (match(TokenType::AND)) {
        const Token& opToken = tokens[pos-1];
        std::string op = opToken.value;
        auto right = parseBitwiseOr();
        left = setPos(std::make_unique<BinaryOperation>(op, std::move(left), std::move(right)), opToken);
    }
    return left;
}

std::unique_ptr<Expression> Parser::parseBitwiseOr() {
    auto left = parseBitwiseXor();
    while (match(TokenType::PIPE)) {
        const Token& opToken = tokens[pos-1];
        std::string op = opToken.value;
        auto right = parseBitwiseXor();
        left = setPos(std::make_unique<BinaryOperation>(op, std::move(left), std::move(right)), opToken);
    }
    return left;
}

std::unique_ptr<Expression> Parser::parseBitwiseXor() {
    auto left = parseBitwiseAnd();
    while (match(TokenType::CARET)) {
        const Token& opToken = tokens[pos-1];
        std::string op = opToken.value;
        auto right = parseBitwiseAnd();
        left = setPos(std::make_unique<BinaryOperation>(op, std::move(left), std::move(right)), opToken);
    }
    return left;
}

std::unique_ptr<Expression> Parser::parseBitwiseAnd() {
    auto left = parseEquality();
    while (match(TokenType::AMPERSAND)) {
        const Token& opToken = tokens[pos-1];
        std::string op = opToken.value;
        auto right = parseEquality();
        left = setPos(std::make_unique<BinaryOperation>(op, std::move(left), std::move(right)), opToken);
    }
    return left;
}

std::unique_ptr<Expression> Parser::parseEquality() {
    auto left = parseRelational();
    while (match(TokenType::EQUALS_EQUALS) || match(TokenType::NOT_EQUALS)) {
        const Token& opToken = tokens[pos-1];
        std::string op = opToken.value;
        auto right = parseRelational();
        left = setPos(std::make_unique<BinaryOperation>(op, std::move(left), std::move(right)), opToken);
    }
    return left;
}

std::unique_ptr<Expression> Parser::parseRelational() {
    auto left = parseShift();
    while (match(TokenType::LESS_THAN) || match(TokenType::GREATER_THAN) ||
           match(TokenType::LESS_EQUAL) || match(TokenType::GREATER_EQUAL)) {
        const Token& opToken = tokens[pos-1];
        std::string op = opToken.value;
        auto right = parseShift();
        left = setPos(std::make_unique<BinaryOperation>(op, std::move(left), std::move(right)), opToken);
    }
    return left;
}

std::unique_ptr<Expression> Parser::parseShift() {
    auto left = parseAdditive();
    while (match(TokenType::LSHIFT) || match(TokenType::RSHIFT)) {
        const Token& opToken = tokens[pos-1];
        std::string op = opToken.value;
        auto right = parseAdditive();
        left = setPos(std::make_unique<BinaryOperation>(op, std::move(left), std::move(right)), opToken);
    }
    return left;
}

std::unique_ptr<Expression> Parser::parseAdditive() {
    auto left = parseMultiplicative();
    while (match(TokenType::PLUS) || match(TokenType::MINUS)) {
        const Token& opToken = tokens[pos-1];
        std::string op = opToken.value;
        auto right = parseMultiplicative();
        left = setPos(std::make_unique<BinaryOperation>(op, std::move(left), std::move(right)), opToken);
    }
    return left;
}

std::unique_ptr<Expression> Parser::parseMultiplicative() {
    auto left = parseUnary();
    while (match(TokenType::STAR) || match(TokenType::SLASH) || match(TokenType::PERCENT)) {
        const Token& opToken = tokens[pos-1];
        std::string op = opToken.value;
        auto right = parseUnary();
        left = setPos(std::make_unique<BinaryOperation>(op, std::move(left), std::move(right)), opToken);
    }
    return left;
}

std::unique_ptr<Expression> Parser::parseUnary() {
    // __real__ / __imag__: unary operators that access .real / .imag
    // Support both __real__ x (no parens) and __real__(x) (with parens)
    if (match(TokenType::REAL_PART) || match(TokenType::IMAG_PART)) {
        const Token& opToken = tokens[pos-1];
        std::string memberName = (opToken.type == TokenType::REAL_PART) ? "real" : "imag";
        std::unique_ptr<Expression> operand;
        if (match(TokenType::OPEN_PAREN)) {
            operand = parseExpression();
            expect(TokenType::CLOSE_PAREN, "Expected ')' after __real__/__imag__");
        } else {
            operand = parseUnary();
        }
        auto ma = std::make_unique<MemberAccess>(std::move(operand), memberName, false);
        return setPos(std::move(ma), opToken);
    }
    if (match(TokenType::SIZEOF)) {
        const Token& startToken = tokens[pos-1];
        if (match(TokenType::OPEN_PAREN)) {
            // sizeof(typeof(x)) is sizeof x; sizeof(typeof(T)) sizeof(T);
            // with stars after it, a pointer's (#639)
            if (peek().type == TokenType::TYPEOF && pos + 1 < tokens.size() &&
                tokens[pos + 1].type == TokenType::OPEN_PAREN) {
                advance();
                advance();
                std::unique_ptr<Expression> ofExpr;
                TypeSpec ts;
                if (isTypeStartToken()) {
                    ts = parseTypeSpecifier();
                    while (match(TokenType::STAR)) ts.pointerLevel++;
                } else {
                    ofExpr = parseCommaExpression();
                }
                expect(TokenType::CLOSE_PAREN, "Expected ')' after typeof");
                int stars = 0;
                while (match(TokenType::STAR)) stars++;
                expect(TokenType::CLOSE_PAREN, "Expected ')' after type in sizeof");
                DeclType odt;
                if (ofExpr) odt = typeofExpr(ofExpr.get());
                // (a type not worked out, or a run-time array: sizeof of the expression)
                if (ofExpr && !stars && (!odt.known || std::find(odt.arrayDims.begin(), odt.arrayDims.end(), 0) != odt.arrayDims.end()))
                    return setPos(std::make_unique<SizeofExpression>(std::move(ofExpr)), startToken);
                std::unique_ptr<SizeofExpression> node;
                if (ofExpr) {
                    node = std::make_unique<SizeofExpression>(odt.type, odt.ptrLevel + stars);
                    if (!stars) node->arrayDims = odt.arrayDims;
                } else {
                    ts.pointerLevel += stars;
                    { int sp = ts.addressSpace; farPointer(ts.name, ts.pointerLevel, sp, ts.isSigned, farInnerOf(ts)); }
                    node = std::make_unique<SizeofExpression>(ts.name, ts.pointerLevel);
                    if (!stars) node->arrayDims = ts.arrayDims;
                }
                return setPos(std::move(node), startToken);
            }
            // Check if it's a type or an expression
            if (isTypeStartToken()) {
                auto ts = parseTypeSpecifier();
                // abstract declarators: (*)[N] is a pointer (to an array),
                // [N]... an array of the type (int[4], char *[4], T[2][3])
                std::vector<int> declDims;
                if (peek().type == TokenType::OPEN_PAREN && pos + 1 < tokens.size() &&
                    tokens[pos + 1].type == TokenType::STAR) {
                    advance();
                    while (match(TokenType::STAR)) ts.pointerLevel++;
                    expect(TokenType::CLOSE_PAREN, "Expected ')' in sizeof type");
                    ts.arrayDims.clear();
                    while (match(TokenType::OPEN_SQUARE)) {   // (the pointee's dimensions)
                        while (peek().type != TokenType::CLOSE_SQUARE && peek().type != TokenType::END_OF_FILE) advance();
                        expect(TokenType::CLOSE_SQUARE, "Expected ']'");
                    }
                    // (*)(params): a pointer to a function, the same size
                    if (peek().type == TokenType::OPEN_PAREN) {
                        int depth = 0;
                        do {
                            if (peek().type == TokenType::OPEN_PAREN) depth++;
                            else if (peek().type == TokenType::CLOSE_PAREN) depth--;
                            advance();
                        } while (depth > 0 && peek().type != TokenType::END_OF_FILE);
                    }
                }
                while (match(TokenType::OPEN_SQUARE)) {
                    auto szExpr = parseExpression();
                    long cv = 0;
                    if (!evalArrayDim(szExpr.get(), cv)) cv = 1;
                    declDims.push_back((int)cv);
                    expect(TokenType::CLOSE_SQUARE, "Expected ']'");
                }
                expect(TokenType::CLOSE_PAREN, "Expected ')' after type in sizeof");
                { int sp = ts.addressSpace; farPointer(ts.name, ts.pointerLevel, sp, ts.isSigned, farInnerOf(ts)); }
                auto node = std::make_unique<SizeofExpression>(ts.name, ts.pointerLevel);
                node->arrayDims = ts.arrayDims;
                node->declDims = declDims;
                return setPos(std::move(node), startToken);
            } else {
                // sizeof (x)[0], sizeof (p)->m: the parenthesized expression
                // is a primary the postfix operators after it apply to
                // (sizeof ((x)[0])), parsed again from its '('
                pos--;
                return setPos(std::make_unique<SizeofExpression>(parseUnary()), startToken);
            }
        } else {
            return setPos(std::make_unique<SizeofExpression>(parseUnary()), startToken);
        }
    }

    // Statement expression: ({ stmt; stmt; expr; })
    if (peek().type == TokenType::OPEN_PAREN && pos + 1 < tokens.size() && tokens[pos + 1].type == TokenType::OPEN_BRACE) {
        const Token& startToken = tokens[pos];
        advance(); // consume '('
        advance(); // consume '{'
        // Parse statements until '}'; a final expression statement is the value
        auto stmtExpr = std::make_unique<StatementExpression>();
        stmtExpr->body = std::make_unique<CompoundStatement>();
        while (peek().type != TokenType::CLOSE_BRACE && peek().type != TokenType::END_OF_FILE)
            stmtExpr->body->statements.push_back(parseStatement());
        expect(TokenType::CLOSE_BRACE, "Expected '}' in statement expression");
        expect(TokenType::CLOSE_PAREN, "Expected ')' after statement expression");
        auto& stmts = stmtExpr->body->statements;
        if (!stmts.empty()) {
            if (auto* exprStmt = dynamic_cast<ExpressionStatement*>(stmts.back().get())) {
                stmtExpr->result = std::move(exprStmt->expression);
                stmts.pop_back();
            }
        }
        std::unique_ptr<Expression> result = setPos(std::move(stmtExpr), startToken);
        // Allow postfix operators: ({...}).member, ({...})[i]
        while (peek().type == TokenType::DOT || peek().type == TokenType::ARROW ||
               peek().type == TokenType::OPEN_SQUARE) {
            if (match(TokenType::DOT)) {
                std::string member = expect(TokenType::IDENTIFIER, "Expected member name").value;
                result = setPos(std::make_unique<MemberAccess>(std::move(result), member, false), startToken);
            } else if (match(TokenType::ARROW)) {
                std::string member = expect(TokenType::IDENTIFIER, "Expected member name").value;
                result = setPos(std::make_unique<MemberAccess>(std::move(result), member, true), startToken);
            } else if (match(TokenType::OPEN_SQUARE)) {
                auto index = parseCommaExpression();
                expect(TokenType::CLOSE_SQUARE, "Expected ']'");
                result = setPos(std::make_unique<ArrayAccess>(std::move(result), std::move(index)), startToken);
            }
        }
        return result;
    }

    // Explicit cast: (type)expr
    if (peek().type == TokenType::OPEN_PAREN) {
        size_t savedPos = pos;
        const Token& startToken = tokens[pos];
        advance(); // consume '('
        // (__fastcall__ void (*)(int)): a __fastcall__ function pointer (#1341)
        bool castFastcall = false;
        if (peek().type == TokenType::FASTCALL) {
            size_t q = pos;
            while (q < tokens.size() && tokens[q].type == TokenType::FASTCALL) q++;
            pos = q;
            if (isTypeStartToken()) castFastcall = true;
            else pos = savedPos + 1;
        }
        bool isCast = false;
        std::string castType;
        bool castSigned = false;
        int castPtrLevel = 0;
        std::vector<int> castArrayDims;
        bool castVolatile = false, castConst = false;
        int castEncoding = -1;   // (#778)
        bool castShort = false;   // (#1351)

        if (isTypeStartToken()) {
            auto ts = parseTypeSpecifier();
            castType = ts.name;
            castSigned = ts.isSigned;
            castPtrLevel = ts.pointerLevel;
            // (a typedef's qualifiers are not kept: cl45 takes its pointee as volatile)
            castVolatile = ts.isVolatile || ts.fromTypedef;
            castConst = ts.isConst;
            castEncoding = ts.encoding;
            castShort = ts.isShort;
            // (pair __far *) with typedef T pair[N]: a far pointer to the
            // array (#347); (pair *): a pointer to it, cast as void * (a
            // cast keeps no row: assign it to a pair *p to index it)
            bool rowCast = false;
            if (!ts.arrayDims.empty() && ts.starsParsed == 1 && castPtrLevel == 1) {
                rowCast = true;
                if (ts.addressSpace == 3 || ts.addressSpace == 4) castType = farArrayType(castType, ts.arrayDims);
                else { castType = "void"; castSigned = false; }
            }
            { int sp = ts.addressSpace; farPointer(castType, castPtrLevel, sp, castSigned, rowCast ? 0 : farInnerOf(ts)); }
            // (T (*)[N]), (T (__far *)[N]): a pointer to an array, likewise
            if (!rowCast && peek().type == TokenType::OPEN_PAREN && pos + 3 < tokens.size()) {
                size_t q = pos + 1;
                int sp = 0;
                if (tokens[q].type == TokenType::FAR) { sp = 3; q++; }
                else if (tokens[q].type == TokenType::NEAR) { sp = 4; q++; }
                if (q + 2 < tokens.size() && tokens[q].type == TokenType::STAR &&
                    tokens[q + 1].type == TokenType::CLOSE_PAREN && tokens[q + 2].type == TokenType::OPEN_SQUARE) {
                    pos = q + 2;
                    std::vector<int> dims;
                    while (match(TokenType::OPEN_SQUARE)) {
                        auto szExpr = parseExpression();
                        long cv = 1;
                        if (!evalArrayDim(szExpr.get(), cv) || cv <= 0)
                            throw std::runtime_error(formatDiagnostic(startToken.sourceFile, startToken.line, startToken.column,
                                Severity::Error, "a pointer to an array needs constant dimensions"));
                        dims.push_back((int)cv);
                        expect(TokenType::CLOSE_SQUARE, "Expected ']'");
                    }
                    dims.insert(dims.end(), ts.arrayDims.begin(), ts.arrayDims.end());
                    if ((sp == 3 || sp == 4) && castPtrLevel == 0) {
                        castType = farArrayType(castType, dims);
                        castPtrLevel = 1;
                        farPointer(castType, castPtrLevel, sp, castSigned);
                    } else {
                        castType = "void";
                        castSigned = false;
                        castPtrLevel = 1;
                    }
                }
            }

            // Array type: (int []) or (int [N]) — an array compound literal;
            // a 0 dimension is taken from the initializer
            while (peek().type == TokenType::OPEN_SQUARE) {
                advance(); // [
                int dim = 0;
                if (peek().type == TokenType::INTEGER_LITERAL && pos + 1 < tokens.size() &&
                    tokens[pos + 1].type == TokenType::CLOSE_SQUARE) {
                    std::string v = advance().value;
                    while (!v.empty() && std::strchr("uUlL", v.back())) v.pop_back();
                    dim = (int)std::stoll(v, nullptr, 0);
                } else {
                    // Skip a size expression (taken from the initializer)
                    while (peek().type != TokenType::CLOSE_SQUARE && peek().type != TokenType::END_OF_FILE) advance();
                }
                expect(TokenType::CLOSE_SQUARE, "Expected ']' in array cast");
                castArrayDims.push_back(dim);
            }

            // Function pointer cast: (return_type (*)(params))
            if (peek().type == TokenType::OPEN_PAREN && pos + 1 < tokens.size() && tokens[pos+1].type == TokenType::STAR) {
                // Skip (*) and parameter list
                advance(); // (
                advance(); // *
                expect(TokenType::CLOSE_PAREN, "Expected ')' in function pointer cast");
                // Skip parameter list: (type, type, ...)
                if (match(TokenType::OPEN_PAREN)) {
                    int depth = 1;
                    while (depth > 0 && peek().type != TokenType::END_OF_FILE) {
                        if (match(TokenType::OPEN_PAREN)) depth++;
                        else if (peek().type == TokenType::CLOSE_PAREN) { depth--; if (depth > 0) advance(); }
                        else advance();
                    }
                    expect(TokenType::CLOSE_PAREN, "Expected ')' after function pointer cast params");
                }
                castPtrLevel = 1; // function pointer is a pointer
            }

            if (peek().type == TokenType::CLOSE_PAREN) {
                advance(); // consume ')'
                isCast = true;
            }
        } else if (castVolatile || castConst) {
            // Had qualifiers but no type — backtrack
            pos = savedPos;
        }

        if (isCast) {
            // Compound literal: (type){...}
            if (peek().type == TokenType::OPEN_BRACE) {
                auto initList = parseInitializerList();
                std::unique_ptr<InitializerList> initListPtr(static_cast<InitializerList*>(initList.release()));
                auto cl = std::make_unique<CompoundLiteral>(castType, castPtrLevel, castSigned, std::move(initListPtr));
                // (T[]){...} / (T[N]){...}: an array (a 0 size comes from the initializer)
                cl->arrayDims = castArrayDims;
                std::unique_ptr<Expression> result = setPos(std::move(cl), startToken);
                // Allow postfix operators on compound literals: (int[]){1,2}[0]
                while (peek().type == TokenType::OPEN_SQUARE || peek().type == TokenType::DOT ||
                       peek().type == TokenType::ARROW) {
                    if (match(TokenType::OPEN_SQUARE)) {
                        auto index = parseCommaExpression();
                        expect(TokenType::CLOSE_SQUARE, "Expected ']'");
                        result = setPos(std::make_unique<ArrayAccess>(std::move(result), std::move(index)), startToken);
                    } else if (match(TokenType::DOT)) {
                        std::string member = expect(TokenType::IDENTIFIER, "Expected member name").value;
                        result = setPos(std::make_unique<MemberAccess>(std::move(result), member, false), startToken);
                    } else if (match(TokenType::ARROW)) {
                        std::string member = expect(TokenType::IDENTIFIER, "Expected member name").value;
                        result = setPos(std::make_unique<MemberAccess>(std::move(result), member, true), startToken);
                    }
                }
                return result;
            }
            auto operand = parseUnary();
            castPtrLevel += (int)castArrayDims.size();  // a cast to an array type decays
            auto castNode = std::make_unique<CastExpression>(castType, castPtrLevel, castSigned, std::move(operand));
            castNode->isVolatile = castVolatile;
            castNode->encoding = castEncoding;
            castNode->isShort = castShort ? 1 : 0;
            castNode->fastcallPtr = castFastcall;
            return setPos(std::move(castNode), startToken);
        } else {
            pos = savedPos; // backtrack, let parsePrimary handle it as parenthesized expr
        }
    }

    if (match(TokenType::AND)) {
        // GCC Extension: &&label (address of label)
        std::string label = expect(TokenType::IDENTIFIER, "Expected label name after &&").value;
        return setPos(std::make_unique<LabelAddressExpression>(label), tokens[pos-2]);
    }
    if (match(TokenType::AMPERSAND)) {
        const Token& opToken = tokens[pos-1];
        std::string op = opToken.value;
        auto operand = parseUnary();
        if (dynamic_cast<CpuRegisterAccess*>(operand.get())) {
            throw std::runtime_error(formatDiagnostic(opToken.sourceFile, opToken.line, opToken.column, Severity::Error, "Cannot take address of CPU register"));
        }
        if (dynamic_cast<CpuFlagAccess*>(operand.get())) {
            throw std::runtime_error(formatDiagnostic(opToken.sourceFile, opToken.line, opToken.column, Severity::Error, "Cannot take address of CPU flag"));
        }
        if (dynamic_cast<BitSelect*>(operand.get())) {
            throw std::runtime_error(formatDiagnostic(opToken.sourceFile, opToken.line, opToken.column, Severity::Error, "Cannot take address of __bit/__bits"));
        }
        // C11 6.5.3.2p1: an lvalue, a function designator, or the result of
        // [] or unary *. A value (a call's result, arithmetic, an assignment,
        // ++ / --, a cast, ?:) has no address (#986: it compiled to a wrong
        // pointer). A compound literal is an lvalue: &(T){ v }.
        {
            Expression* o = operand.get();
            auto* u = dynamic_cast<UnaryOperation*>(o);
            if (dynamic_cast<FunctionCall*>(o) || dynamic_cast<BinaryOperation*>(o) || dynamic_cast<Assignment*>(o) ||
                dynamic_cast<ConditionalExpression*>(o) || dynamic_cast<CastExpression*>(o) ||
                dynamic_cast<IntegerLiteral*>(o) || dynamic_cast<FloatLiteral*>(o) || (u && u->op != "*"))
                throw std::runtime_error(formatDiagnostic(opToken.sourceFile, opToken.line, opToken.column, Severity::Error,
                                                          "lvalue required as unary '&' operand"));
        }
        return setPos(std::make_unique<UnaryOperation>(op, std::move(operand)), opToken);
    }

    if (match(TokenType::BANG) || match(TokenType::TILDE) || match(TokenType::MINUS) || match(TokenType::STAR) ||
        match(TokenType::PLUS) || match(TokenType::PLUS_PLUS) || match(TokenType::MINUS_MINUS)) {
        const Token& opToken = tokens[pos-1];
        std::string op = opToken.value;
        auto operand = parseUnary();
        return setPos(std::make_unique<UnaryOperation>(op, std::move(operand)), opToken);
    }
    return parsePrimary();
}

std::unique_ptr<Expression> Parser::parsePrimary() {
    // __extension__ is a GCC marker with no semantic effect — skip it
    while (match(TokenType::EXTENSION)) {}

    std::unique_ptr<Expression> expr;
    if (match(TokenType::GENERIC)) {
        return parseGenericSelection();
    }
    if (match(TokenType::ALIGNOF)) {
        bool gnuSpelling = tokens[pos-1].value != "_Alignof";  // __alignof__ also takes an expression
        expect(TokenType::OPEN_PAREN, "Expected '(' after '_Alignof'");
        if (isTypeStartToken()) {
            auto ts = parseTypeSpecifier();
            expect(TokenType::CLOSE_PAREN, "Expected ')' after _Alignof type");
            return setPos(std::make_unique<AlignofExpression>(ts.name, ts.pointerLevel), tokens[pos-1]);
        } else if (!gnuSpelling) {
            throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Expected type name in _Alignof"));
        } else {
            // GCC __alignof__(expression): the alignment of its type, or of
            // the object or function it names
            const Token& at = peek();
            auto e = parseExpression();
            expect(TokenType::CLOSE_PAREN, "Expected ')' after _Alignof expression");
            auto ae = setPos(std::make_unique<AlignofExpression>("", 0), at);
            ae->expression = std::move(e);
            return ae;
        }
    }

    if (peek().type == TokenType::IDENTIFIER && (peek().value == "__func__" || peek().value == "__FUNCTION__")) {
        const Token& funcToken = advance();
        if (currentFunctionName.empty()) {
            throw std::runtime_error(formatDiagnostic(funcToken.sourceFile, funcToken.line, funcToken.column, Severity::Error, "__func__ used outside of a function"));
        }
        expr = setPos(std::make_unique<StringLiteral>(currentFunctionName), funcToken);
    } else if (peek().type == TokenType::IDENTIFIER && (peek().value == "__cpu" || peek().value == "__flags")) {
        const Token& baseToken = advance();
        std::string base = baseToken.value;
        if (!match(TokenType::DOT)) {
            throw std::runtime_error(formatDiagnostic(baseToken.sourceFile, baseToken.line, baseToken.column, Severity::Error, "'" + base + "' must be followed by '.' and a member name"));
        }
        const Token& memberToken = expect(TokenType::IDENTIFIER, "Expected member name after " + base + ".");
        std::string member = memberToken.value;
        if (base == "__cpu") {
            expr = setPos(std::make_unique<CpuRegisterAccess>(member), baseToken);
        } else {
            expr = setPos(std::make_unique<CpuFlagAccess>(member), baseToken);
        }
    } else if (peek().type == TokenType::IDENTIFIER &&
               (peek().value == "__jsr" || peek().value == "__jsr_raw" || peek().value == "__jmp") &&
               pos + 1 < tokens.size() && tokens[pos + 1].type == TokenType::OPEN_PAREN) {
        expr = parseJsr();
    } else if (peek().type == TokenType::IDENTIFIER && (peek().value == BIT_BUILTIN || peek().value == "__bits") &&
               pos + 1 < tokens.size() && tokens[pos + 1].type == TokenType::OPEN_PAREN) {
        // __bit(v, n) / __bits(v, lo, hi) (#204): bits of the integer lvalue v,
        // the positions constant (the operand's width is checked by IRBuilder)
        const Token& bToken = advance();
        std::string name = bToken.value == BIT_BUILTIN ? "__bit" : bToken.value;
        advance();   // (
        auto v = parseConditional();
        auto position = [&](const char* what) {
            expect(TokenType::COMMA, "Expected ',' in " + name);
            auto e = parseConditional();
            long c;
            if (!evalConstInt(e.get(), c))
                throw std::runtime_error(formatDiagnostic(e->sourceFile, e->line, e->column, Severity::Error,
                    std::string("the ") + what + " of " + name + " is not a constant"));
            return c;
        };
        long lo = position(name == "__bit" ? "bit number" : "low bit");
        long hi = name == "__bit" ? lo : position("high bit");
        expect(TokenType::CLOSE_PAREN, "Expected ')' after " + name);
        if (lo < 0 || hi > 31 || lo > hi)
            throw std::runtime_error(formatDiagnostic(bToken.sourceFile, bToken.line, bToken.column, Severity::Error,
                name + ": " + (lo > hi && lo >= 0 && hi <= 31 ? "the low bit " + std::to_string(lo) + " is above the high bit " + std::to_string(hi)
                                                               : "bit " + std::to_string(lo < 0 ? lo : hi) + " is out of range (0 to 31)")));
        expr = setPos(std::make_unique<BitSelect>(std::move(v), (int)lo, (int)hi), bToken);
    } else if (peek().type == TokenType::IDENTIFIER && peek().value == "__builtin_constant_p") {
        // __builtin_constant_p(x) → 1 if x is a compile-time constant, 0 otherwise
        const Token& bToken = advance();
        expect(TokenType::OPEN_PAREN, "Expected '(' after __builtin_constant_p");
        auto arg = parseExpression();
        expect(TokenType::CLOSE_PAREN, "Expected ')'");
        // Check if the argument is a compile-time constant
        bool isConst = false;
        long cv0;
        if (evalConstInt(arg.get(), cv0)) isConst = true;
        else if (dynamic_cast<IntegerLiteral*>(arg.get())) isConst = true;
        else if (dynamic_cast<StringLiteral*>(arg.get())) isConst = true;
        else if (auto* unary = dynamic_cast<UnaryOperation*>(arg.get())) {
            if (dynamic_cast<IntegerLiteral*>(unary->operand.get())) isConst = true;
        } else if (auto* binop = dynamic_cast<BinaryOperation*>(arg.get())) {
            if (dynamic_cast<IntegerLiteral*>(binop->left.get()) &&
                dynamic_cast<IntegerLiteral*>(binop->right.get())) isConst = true;
        }
        expr = setPos(std::make_unique<IntegerLiteral>(isConst ? 1 : 0), bToken);
    } else if (peek().type == TokenType::IDENTIFIER && peek().value == "__builtin_choose_expr") {
        // __builtin_choose_expr(c, a, b) → a if the constant c is nonzero, else b
        // (the other operand is not evaluated)
        const Token& bToken = advance();
        expect(TokenType::OPEN_PAREN, "Expected '(' after __builtin_choose_expr");
        auto cond = parseConditional();
        expect(TokenType::COMMA, "Expected ',' in __builtin_choose_expr");
        auto a = parseConditional();
        expect(TokenType::COMMA, "Expected ',' in __builtin_choose_expr");
        auto b = parseConditional();
        expect(TokenType::CLOSE_PAREN, "Expected ')'");
        long cv;
        if (!evalConstInt(cond.get(), cv))
            throw std::runtime_error(formatDiagnostic(bToken.sourceFile, bToken.line, bToken.column, Severity::Error,
                "first argument to __builtin_choose_expr is not a constant"));
        expr = cv ? std::move(a) : std::move(b);
    } else if (peek().type == TokenType::IDENTIFIER && peek().value == "__builtin_offsetof") {
        // __builtin_offsetof(type, member) → compile-time offset
        const Token& bToken = advance();
        expect(TokenType::OPEN_PAREN, "Expected '(' after __builtin_offsetof");
        // Parse type (struct/union name)
        std::string ofType;
        if (match(TokenType::STRUCT) || match(TokenType::UNION)) {
            bool isU = tokens[pos-1].type == TokenType::UNION;
            ofType = (isU ? "union " : "struct ") + expect(TokenType::IDENTIFIER, "Expected struct name").value;
        } else if (peek().type == TokenType::IDENTIFIER && isTypedef(peek().value)) {
            ofType = typedefOf(advance().value).baseType;
        } else {
            ofType = expect(TokenType::IDENTIFIER, "Expected type name").value;
        }
        expect(TokenType::COMMA, "Expected ',' in __builtin_offsetof");
        // offsetof(T, m[i].n) is (unsigned)&((T *)0)->m[i].n
        std::unique_ptr<Expression> cur = setPos(std::make_unique<CastExpression>(ofType, 1, false,
            setPos(std::make_unique<IntegerLiteral>(0), bToken)), bToken);
        std::string memberName = expect(TokenType::IDENTIFIER, "Expected member name").value;
        cur = setPos(std::make_unique<MemberAccess>(std::move(cur), memberName, true), bToken);
        while (true) {
            if (match(TokenType::OPEN_SQUARE)) {
                auto idx = parseExpression();
                expect(TokenType::CLOSE_SQUARE, "Expected ']'");
                cur = setPos(std::make_unique<ArrayAccess>(std::move(cur), std::move(idx)), bToken);
            } else if (match(TokenType::DOT)) {
                std::string sub = expect(TokenType::IDENTIFIER, "Expected member name").value;
                cur = setPos(std::make_unique<MemberAccess>(std::move(cur), sub, false), bToken);
            } else {
                break;
            }
        }
        expect(TokenType::CLOSE_PAREN, "Expected ')' after __builtin_offsetof");
        expr = setPos(std::make_unique<CastExpression>("int", 0, false,
            setPos(std::make_unique<UnaryOperation>("&", std::move(cur)), bToken)), bToken);
    } else if (peek().type == TokenType::IDENTIFIER && (peek().value == "__assume" || peek().value == "__builtin_assume") &&
               pos + 1 < tokens.size() && tokens[pos + 1].type == TokenType::OPEN_PAREN) {
        // __assume(e) / __builtin_assume(e) (#768): a fact for the optimizer,
        // not evaluated (-fassume-check: tested, a trap when false); void
        const Token& bToken = advance();
        expect(TokenType::OPEN_PAREN, "Expected '('");
        auto fact = parseExpression();
        expect(TokenType::CLOSE_PAREN, "Expected ')'");
        auto call = std::make_unique<FunctionCall>("__assume");
        call->arguments.push_back(std::move(fact));
        expr = setPos(std::move(call), bToken);
    } else if (peek().type == TokenType::IDENTIFIER && peek().value == "__builtin_expect") {
        // __builtin_expect(x, v) → evaluates to x (branch prediction hint, no-op)
        const Token& bToken = advance();
        expect(TokenType::OPEN_PAREN, "Expected '(' after __builtin_expect");
        auto val = parseExpression();
        expect(TokenType::COMMA, "Expected ',' in __builtin_expect");
        auto hint = parseExpression();  // evaluated too (it may have side effects)
        expect(TokenType::CLOSE_PAREN, "Expected ')'");
        if (auto* lit = dynamic_cast<IntegerLiteral*>(hint.get())) {
            // a constant: val is expected to be it (0: false, else true)
            val->branchHint = lit->value ? 1 : -1;
            expr = std::move(val);
        } else {
            // (hint, val): the value of val, both evaluated
            expr = setPos(std::make_unique<BinaryOperation>(",", std::move(hint), std::move(val)), bToken);
        }
    } else if (peek().type == TokenType::IDENTIFIER && (peek().value == "__likely" || peek().value == "__unlikely")) {
        // __likely(x) / __unlikely(x): x, expected true / false (the branch of
        // an if that is not expected is placed at the function's end)
        bool likely = advance().value == "__likely";
        expect(TokenType::OPEN_PAREN, likely ? "Expected '(' after __likely" : "Expected '(' after __unlikely");
        expr = parseExpression();
        expect(TokenType::CLOSE_PAREN, "Expected ')'");
        expr->branchHint = likely ? 1 : -1;
    } else if (peek().type == TokenType::IDENTIFIER && peek().value == "__builtin_trap") {
        // __builtin_trap(): a call to the library's ___builtin_trap, which ends
        // the program as abort() does (exit status $FFFE) without running
        // atexit handlers or a user's abort() (#761)
        const Token& bToken = advance();
        expect(TokenType::OPEN_PAREN, "Expected '(' after __builtin_trap");
        expect(TokenType::CLOSE_PAREN, "Expected ')'");
        expr = setPos(std::make_unique<FunctionCall>("__builtin_trap"), bToken);
    } else if (peek().type == TokenType::IDENTIFIER && peek().value == "__builtin_unreachable") {
        // __builtin_unreachable() → no-op (undefined behavior if reached)
        const Token& bToken = advance();
        expect(TokenType::OPEN_PAREN, "Expected '('");
        expect(TokenType::CLOSE_PAREN, "Expected ')'");
        expr = setPos(std::make_unique<IntegerLiteral>(0), bToken);
    } else if (peek().type == TokenType::IDENTIFIER && peek().value == "__builtin_va_start") {
        const Token& bToken = advance();
        expect(TokenType::OPEN_PAREN, "Expected '(' after __builtin_va_start");
        auto apExpr = parseExpression();
        expect(TokenType::COMMA, "Expected ',' in __builtin_va_start");
        std::string lastParam = expect(TokenType::IDENTIFIER, "Expected last named parameter").value;
        expect(TokenType::CLOSE_PAREN, "Expected ')'");
        expr = setPos(std::make_unique<BuiltinVaStart>(std::move(apExpr), lastParam), bToken);
    } else if (peek().type == TokenType::IDENTIFIER && peek().value == "__builtin_va_arg") {
        const Token& bToken = advance();
        expect(TokenType::OPEN_PAREN, "Expected '(' after __builtin_va_arg");
        auto apExpr = parseExpression();
        expect(TokenType::COMMA, "Expected ',' in __builtin_va_arg");
        // Parse type specifier
        std::string vaType;
        bool vaSigned = false;
        int vaPtrLevel = 0;
        if (match(TokenType::TYPEOF)) {
            expect(TokenType::OPEN_PAREN, "Expected '(' after typeof");
            if (isTypeStartToken()) {
                auto ts = parseTypeSpecifier();
                vaType = ts.name;
                vaSigned = ts.isSigned;
                vaPtrLevel = ts.pointerLevel;
            } else {
                auto te = parseExpression();
                DeclType dt = typeofExpr(te.get());
                vaType = dt.type;
                vaSigned = dt.isSigned;
                vaPtrLevel = dt.ptrLevel;
            }
            expect(TokenType::CLOSE_PAREN, "Expected ')' after typeof");
        } else {
            auto ts = parseTypeSpecifier();
            if (!ts.valid) {
                throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Expected type in __builtin_va_arg"));
            }
            vaType = ts.name;
            vaSigned = ts.isSigned;
            vaPtrLevel = ts.pointerLevel;
        }
        expect(TokenType::CLOSE_PAREN, "Expected ')'");
        expr = setPos(std::make_unique<BuiltinVaArg>(std::move(apExpr), vaType, vaPtrLevel, vaSigned), bToken);
    } else if (peek().type == TokenType::IDENTIFIER && peek().value == "__builtin_va_end") {
        const Token& bToken = advance();
        expect(TokenType::OPEN_PAREN, "Expected '(' after __builtin_va_end");
        auto apExpr = parseExpression(); // consume but ignore
        expect(TokenType::CLOSE_PAREN, "Expected ')'");
        // va_end is a no-op; emit 0
        expr = setPos(std::make_unique<IntegerLiteral>(0), bToken);
    } else if (peek().type == TokenType::IDENTIFIER && pos + 1 < tokens.size() &&
               tokens[pos + 1].type == TokenType::OPEN_PAREN && !ctorParams_.empty() &&
               !ctorTagOf(peek().value).empty() && !declTypes_.count(peek().value)) {
        // T(args): a temporary constructed (#814),
        // ({ struct T __ctorN; T__ctor(&__ctorN, args); __ctorN; })
        const Token& at = advance();
        std::string tag = ctorTagOf(at.value);
        std::vector<Token> args;
        size_t after = 0;
        if (!argTokens(pos, args, after))
            throw std::runtime_error(formatDiagnostic(at.sourceFile, at.line, at.column, Severity::Error, "Expected ')'"));
        pos = after;
        std::string tmp = "__ctor" + std::to_string(ctorTemp_++);
        std::vector<Token> t{synthToken(at, TokenType::OPEN_PAREN, "("), synthToken(at, TokenType::OPEN_BRACE, "{"),
                             synthToken(at, TokenType::STRUCT, "struct"), synthToken(at, TokenType::IDENTIFIER, tag),
                             synthToken(at, TokenType::IDENTIFIER, tmp), synthToken(at, TokenType::SEMICOLON, ";")};
        std::vector<Token> call = ctorCallTokens(tag, {synthToken(at, TokenType::IDENTIFIER, tmp)}, args, at);
        t.insert(t.end(), call.begin(), call.end());
        t.push_back(synthToken(at, TokenType::IDENTIFIER, tmp));
        t.push_back(synthToken(at, TokenType::SEMICOLON, ";"));
        t.push_back(synthToken(at, TokenType::CLOSE_BRACE, "}"));
        t.push_back(synthToken(at, TokenType::CLOSE_PAREN, ")"));
        parseFrom(t, at, [&]() { expr = parseUnary(); });
    } else if (peek().type == TokenType::IDENTIFIER ||
               (peek().type == TokenType::SCOPE_RESOLUTION && pos + 1 < tokens.size() &&
                tokens[pos + 1].type == TokenType::IDENTIFIER)) {
        // ::x: the file's x, not a namespace's (#813)
        bool fileScopeName = match(TokenType::SCOPE_RESOLUTION);
        const Token& nameToken = advance();
        std::string name = nameToken.value;
        if (fileScopeName && isLocalName(name))   // (the IRBuilder looks names up locals first)
            throw std::runtime_error(formatDiagnostic(nameToken.sourceFile, nameToken.line, nameToken.column, Severity::Error,
                "'::" + name + "' cannot name the file's '" + name + "' where a local '" + name + "' hides it (rename the local)"));
        // a namespace's member (#813): a::b::x, or x in a namespace
        if (!nsKnown_.empty() && !fileScopeName) {
            if (peek().type == TokenType::SCOPE_RESOLUTION && isNamespace(name)) {
                std::string qual = name;
                while (peek().type == TokenType::SCOPE_RESOLUTION && pos + 1 < tokens.size() &&
                       tokens[pos + 1].type == TokenType::IDENTIFIER && isNamespace(qual)) {
                    advance();
                    qual += "::" + advance().value;
                }
                std::string m = nsLookup(qual);
                if (m.empty())
                    throw std::runtime_error(formatDiagnostic(nameToken.sourceFile, nameToken.line, nameToken.column,
                        Severity::Error, "'" + qual + "' is not declared"));
                name = m;
            } else if (!nsPath_.empty() && !isLocalName(name)) {
                std::string m = nsLookup(name);
                if (!m.empty()) name = m;
            }
        }

        // Resolve nested function name
        std::string actualName = name;
        if (nestedFunctionMap.count(name)) {
            actualName = nestedFunctionMap.at(name);
        }

        // 'this' in a struct method → the hidden '__this' parameter.
        // Elsewhere 'this' is an ordinary identifier (C allows it as a name).
        if (inStructMethod_ > 0 && actualName == "this") {
            actualName = "__this";
        }

        // Map __builtin_X → X for known stdlib-equivalent builtins
        if (actualName.rfind("__builtin_", 0) == 0) {
            static const std::map<std::string, std::string> builtinAliases = {
                {"__builtin_abort", "abort"},
                {"__builtin_printf", "printf"},
                {"__builtin_sprintf", "sprintf"},
                {"__builtin_puts", "puts"},
                {"__builtin_putstr", "putstr"},
                {"__builtin_putchar", "putchar"},
                {"__builtin_malloc", "malloc"},
                {"__builtin_free", "free"},
                {"__builtin_calloc", "calloc"},
                {"__builtin_realloc", "realloc"},
                {"__builtin_strlen", "strlen"},
                {"__builtin_strcmp", "strcmp"},
                {"__builtin_strcpy", "strcpy"},
                {"__builtin_strncpy", "strncpy"},
                {"__builtin_strcat", "strcat"},
                {"__builtin_strchr", "strchr"},
                {"__builtin_strstr", "strstr"},
                {"__builtin_memcpy", "memcpy"},
                {"__builtin_memset", "memset"},
                {"__builtin_memmove", "memmove"},
                {"__builtin_memcmp", "memcmp"},
                // (__builtin_abs / __builtin_labs: computed inline by IRBuilder,
                // whether <stdlib.h> makes abs / labs macros or not; #639)
                {"__builtin_exit", "exit"},
                {"__builtin_alloca", "alloca"},
                {"__builtin_fabs", "fabs"}, {"__builtin_fabsf", "fabsf"},
                {"__builtin_floor", "floor"}, {"__builtin_floorf", "floorf"},
                {"__builtin_ceil", "ceil"}, {"__builtin_ceilf", "ceilf"},
                {"__builtin_sqrt", "sqrt"}, {"__builtin_sqrtf", "sqrtf"},
                {"__builtin_trunc", "trunc"}, {"__builtin_truncf", "truncf"},
                {"__builtin_round", "round"}, {"__builtin_roundf", "roundf"},
                {"__builtin_fmod", "fmod"}, {"__builtin_fmodf", "fmodf"},
                {"__builtin_pow", "pow"}, {"__builtin_powf", "powf"},
                {"__builtin_sin", "sin"}, {"__builtin_sinf", "sinf"},
                {"__builtin_cos", "cos"}, {"__builtin_cosf", "cosf"},
                {"__builtin_tan", "tan"}, {"__builtin_tanf", "tanf"},
                {"__builtin_atan", "atan"}, {"__builtin_atanf", "atanf"},
                {"__builtin_atan2", "atan2"}, {"__builtin_atan2f", "atan2f"},
                {"__builtin_log", "log"}, {"__builtin_logf", "logf"},
                {"__builtin_log10", "log10"}, {"__builtin_log10f", "log10f"},
                {"__builtin_log2", "log2"}, {"__builtin_log2f", "log2f"},
                {"__builtin_exp", "exp"}, {"__builtin_expf", "expf"},
                {"__builtin_ldexp", "ldexp"}, {"__builtin_ldexpf", "ldexpf"},
                {"__builtin_frexp", "frexp"}, {"__builtin_frexpf", "frexpf"},
                {"__builtin_modf", "modf"}, {"__builtin_modff", "modff"},
                {"__builtin_copysign", "copysign"}, {"__builtin_copysignf", "copysignf"},
                {"__builtin_fmax", "fmax"}, {"__builtin_fmaxf", "fmaxf"},
                {"__builtin_fmin", "fmin"}, {"__builtin_fminf", "fminf"},
                {"__builtin_fdim", "fdim"}, {"__builtin_fdimf", "fdimf"},
                {"__builtin_signbit", "signbit"}, {"__builtin_signbitf", "signbitf"},
                {"__builtin_setjmp", "setjmp"},
                {"__builtin_longjmp", "longjmp"},
                {"__builtin_vprintf", "vprintf"},
            };
            auto it = builtinAliases.find(actualName);
            if (it != builtinAliases.end()) {
                actualName = it->second;
            }
        }
        if (auto al = aliasNames_.find(actualName); al != aliasNames_.end()) actualName = al->second;

        if (auto dep = deprecated_.find(name); dep != deprecated_.end())   // (#803)
            std::cerr << formatDiagnostic(nameToken.sourceFile, nameToken.line, nameToken.column, Severity::Warning,
                "'" + name + "' is deprecated" + (dep->second.empty() ? "" : ": " + dep->second)) << "\n";
        // E::A (#812): an enumerator by its enum's name; an enum class's has
        // the enum's type (it converts to an integer only by a cast)
        if (peek().type == TokenType::SCOPE_RESOLUTION && pos + 1 < tokens.size() &&
            tokens[pos + 1].type == TokenType::IDENTIFIER) {
            auto sc = scopedEnumConstants_.find(name + "::" + tokens[pos + 1].value);
            if (sc != scopedEnumConstants_.end()) {
                advance(); advance();
                auto lit = setPos(std::make_unique<IntegerLiteral>(sc->second), nameToken);
                if (TypeSystem::enums().count(name)) {   // (an enum class, or one with an underlying type)
                    lit->castType = "enum " + name;
                    lit->castIsSigned = TypeSystem::enumInfo(lit->castType).isSigned;
                }
                return lit;
            }
            if (TypeSystem::isEnumClass("enum " + name))
                throw std::runtime_error(formatDiagnostic(tokens[pos + 1].sourceFile, tokens[pos + 1].line,
                    tokens[pos + 1].column, Severity::Error,
                    "'" + tokens[pos + 1].value + "' is not an enumerator of enum class '" + name + "'"));
        }
        auto enumIt = enumConstants.find(name);
        if (enumIt != enumConstants.end()) {
            auto lit = setPos(std::make_unique<IntegerLiteral>(enumIt->second), nameToken);
            if (auto ct = enumConstTypes_.find(name); ct != enumConstTypes_.end() && ct->second.first != "enum ") {
                lit->castType = ct->second.first;
                lit->castIsSigned = ct->second.second;
            }
            return lit;
        }

        // Static struct method call: StructName::method(args)
        if (match(TokenType::SCOPE_RESOLUTION)) {
            std::string methodName = expect(TokenType::IDENTIFIER, "Expected method name after '::'").value;
            std::string mangledName = actualName + "__" + methodName;
            expect(TokenType::OPEN_PAREN, "Expected '(' after '" + actualName + "::" + methodName + "'");
            auto call = setPos(std::make_unique<FunctionCall>(mangledName), nameToken);
            if (peek().type != TokenType::CLOSE_PAREN) {
                do {
                    call->arguments.push_back(parseExpression());
                } while (match(TokenType::COMMA));
            }
            fillDefaultArgs(mangledName, *call);
            expect(TokenType::CLOSE_PAREN, "Expected ')'");
            expr = std::move(call);
        } else if (match(TokenType::OPEN_PAREN)) {
            auto call = setPos(std::make_unique<FunctionCall>(actualName), nameToken);
            if (actualName != name && name.rfind("__builtin_", 0) == 0) call->builtinName = name;
            if (peek().type != TokenType::CLOSE_PAREN) {
                do {
                    call->arguments.push_back(parseExpression());
                } while (match(TokenType::COMMA));
            }
            // (a local variable of the name, a function pointer, uses no defaults)
            if (!declTypes_.count(name) || funcDefaults_.count(actualName)) fillDefaultArgs(actualName, *call);
            expect(TokenType::CLOSE_PAREN, "Expected ')'");
            expr = std::move(call);
        } else {
            expr = setPos(std::make_unique<VariableReference>(actualName), nameToken);
            if (auto c = constexprVals_.find(name); c != constexprVals_.end())
                static_cast<VariableReference*>(expr.get())->constexprValue = c->second;   // (#804)
        }
    } else if (peek().type == TokenType::INTEGER_LITERAL) {
        const Token& litToken = advance();
        std::string valStr = litToken.value;
        bool isLong = false;
        bool isUnsigned = false;
        int longs = 0;
        // Suffixes in any order: L, LL, U, UL, LU, ULL, LLU (long long is long
        // here, but for a value a 32-bit long cannot hold: see wideKindOf)
        while (!valStr.empty() && std::strchr("LlUu", valStr.back())) {
            if (valStr.back() == 'U' || valStr.back() == 'u') isUnsigned = true;
            else { isLong = true; longs++; }
            valStr.pop_back();
        }
        int64_t val = (int64_t)std::stoull(valStr, nullptr, 0);
        // a character constant is the value of its byte as a char: negative
        // from $80 up when plain char is signed ('S' is $D3: -45)
        if (litToken.charConst && val >= 0x80 && val <= 0xFF && signedDefault && !unsignedChar) val -= 0x100;
        auto lit = std::make_unique<IntegerLiteral>(val);
        if (litToken.charConst) lit->encoding = litToken.strEncoding;   // p'x' s'x' a'x' (#778)
        lit->isLongLong = longs >= 2;
        if (isUnsigned && !isLong && (uint64_t)val > 0xFFFF) isLong = true; // 0x80000001U
        if (isLong) {
            lit->castType = "long";
            lit->castIsSigned = !isUnsigned;
        } else if (isUnsigned) {
            lit->castType = "unsigned int";
            lit->castIsSigned = false;
        }
        expr = setPos(std::move(lit), litToken);
    } else if (peek().type == TokenType::TRUE_KW || peek().type == TokenType::FALSE_KW) {
        // true / false (C23, #799): (_Bool)1 / (_Bool)0
        const Token& t = advance();
        auto lit = std::make_unique<IntegerLiteral>(t.type == TokenType::TRUE_KW ? 1 : 0);
        lit->castType = "_Bool";
        expr = setPos(std::move(lit), t);
    } else if (peek().type == TokenType::NULLPTR) {
        // nullptr (C23, #799): (void *)0, to no integer without a cast
        const Token& t = advance();
        auto lit = std::make_unique<IntegerLiteral>(0);
        lit->castType = "void";
        lit->castPointerLevel = 1;
        lit->isNullptr = true;
        expr = setPos(std::move(lit), t);
    } else if (peek().type == TokenType::FLOAT_LITERAL) {
        const Token& litToken = advance();
        double val = std::stod(litToken.value);
        expr = setPos(std::make_unique<FloatLiteral>(val), litToken);
    } else if (peek().type == TokenType::IMAGINARY_LITERAL) {
        // 1.0fi / 1.0i → (struct _Complex_float){0.0, VALUE}
        const Token& litToken = advance();
        double val = std::stod(litToken.value);
        auto initList = std::make_unique<InitializerList>();
        initList->elements.push_back(std::make_unique<FloatLiteral>(0.0));
        initList->elements.push_back(std::make_unique<FloatLiteral>(val));
        auto cl = std::make_unique<CompoundLiteral>("struct _Complex_float", 0, false, std::move(initList));
        expr = setPos(std::move(cl), litToken);
    } else if (peek().type == TokenType::STRING_LITERAL || peek().type == TokenType::ASCII_STRING_LITERAL) {
        bool isAscii = (peek().type == TokenType::ASCII_STRING_LITERAL);
        const Token& litToken = advance();
        std::string concatStr = litToken.value;
        std::string concatMask = litToken.escMask;
        bool wide = litToken.wide;
        int prefixEncoding = litToken.strEncoding;  // the first literal's encoding wins
        bool escaped = litToken.escaped;
        // C string literal concatenation: "hello" " world" → "hello world"
        while (peek().type == TokenType::STRING_LITERAL || peek().type == TokenType::ASCII_STRING_LITERAL) {
            const Token& next = advance();
            concatStr += next.value;
            concatMask += next.escMask;
            wide = wide || next.wide;
            escaped = escaped || next.escaped;
        }
        auto strLit = std::make_unique<StringLiteral>(concatStr, isAscii);
        strLit->escMask = concatMask;
        strLit->isWide = wide;
        strLit->prefixEncoding = isAscii ? -1 : prefixEncoding;
        strLit->noescape = noescapeStrings_ && !escaped;
        expr = setPos(std::move(strLit), litToken);
    } else if (match(TokenType::OPEN_PAREN)) {
        const Token& parenToken = tokens[pos-1];
        expr = parseExpression();
        // Handle comma operator inside parenthesized expressions: (expr, expr, ...)
        while (match(TokenType::COMMA)) {
            const Token& commaToken = tokens[pos-1];
            auto right = parseExpression();
            expr = setPos(std::make_unique<BinaryOperation>(",", std::move(expr), std::move(right)), commaToken);
        }
        expect(TokenType::CLOSE_PAREN, "Expected ')'");
    } else {
        std::string foundStr = peek().value.empty() ? peek().typeToString() : peek().value;
        throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Expected expression. Found '" + foundStr + "' (" + peek().typeToString() + ") instead."));
    }

    while (match(TokenType::DOT) || match(TokenType::ARROW) || match(TokenType::PLUS_PLUS) || match(TokenType::MINUS_MINUS) || match(TokenType::OPEN_SQUARE) || match(TokenType::OPEN_PAREN)) {
        const Token& opToken = tokens[pos-1];
        if (opToken.type == TokenType::PLUS_PLUS || opToken.type == TokenType::MINUS_MINUS) {
            expr = setPos(std::make_unique<UnaryOperation>(opToken.value + "_POST", std::move(expr)), opToken);
        } else if (opToken.type == TokenType::OPEN_SQUARE) {
            auto indexExpr = parseCommaExpression();
            expect(TokenType::CLOSE_SQUARE, "Expected ']' after array index");
            expr = setPos(std::make_unique<ArrayAccess>(std::move(expr), std::move(indexExpr)), opToken);
        } else if (opToken.type == TokenType::OPEN_PAREN) {
            // Indirect function call: expr(args) — e.g. (*fp)(args), fp_array[i](args)
            auto call = setPos(std::make_unique<FunctionCall>(""), opToken);
            call->callExpr = std::move(expr);
            if (peek().type != TokenType::CLOSE_PAREN) {
                do {
                    call->arguments.push_back(parseExpression());
                } while (match(TokenType::COMMA));
            }
            // obj.method() / p->method(): the method's defaults (#808); a call
            // through a function pointer uses none
            if (auto* ma = dynamic_cast<MemberAccess*>(call->callExpr.get())) {
                DeclType bt = typeofExpr(ma->structExpr.get());
                std::string sn = bt.type;
                for (const char* pre : {"struct ", "union "})
                    if (sn.rfind(pre, 0) == 0) sn = sn.substr(strlen(pre));
                if (bt.ptrLevel == (ma->isArrow ? 1 : 0)) {
                    for (int guard = 0; guard < 32 && !sn.empty(); guard++) {
                        std::string mn = sn + "__" + ma->memberName;
                        if (funcDefaults_.count(mn)) { fillDefaultArgs(mn, *call); break; }
                        auto it = structs.find(sn);
                        if (it == structs.end()) break;
                        // (a member of the name, not a method: no defaults)
                        bool isField = false;
                        for (const auto& m : it->second->members) if (m.name == ma->memberName) isField = true;
                        if (isField) break;
                        sn = it->second->parentStruct;
                    }
                }
            }
            expect(TokenType::CLOSE_PAREN, "Expected ')'");
            expr = std::move(call);
        } else {
            bool isArrow = (opToken.type == TokenType::ARROW);
            std::string memberName = expect(TokenType::IDENTIFIER, "Expected member name").value;
            expr = setPos(std::make_unique<MemberAccess>(std::move(expr), memberName, isArrow), opToken);
        }
    }
    return expr;
}

void Parser::flushPending(TranslationUnit& unit) {
    for (auto& def : pendingDefinitions) {
        if (def) unit.topLevelDecls.push_back(std::move(def));
    }
    pendingDefinitions.clear();
}

std::unique_ptr<Expression> Parser::parseGenericSelection() {
    const Token& startToken = tokens[pos-1];
    expect(TokenType::OPEN_PAREN, "Expected '(' after '_Generic'");
    auto control = parseExpression();
    expect(TokenType::COMMA, "Expected ',' after controlling expression in _Generic");

    auto node = setPos(std::make_unique<GenericSelection>(std::move(control)), startToken);

    do {
        GenericAssociation assoc;
        if (match(TokenType::DEFAULT)) {
            assoc.isDefault = true;
        } else {
            if (match(TokenType::LONG)) { assoc.typeName = "long"; match(TokenType::INT); } else if (match(TokenType::SHORT)) { assoc.typeName = "int"; match(TokenType::INT); } else if (match(TokenType::INT)) assoc.typeName = "int";
            else if (match(TokenType::CHAR)) assoc.typeName = "char";
            else if (match(TokenType::VOID)) assoc.typeName = "void";
            else if (match(TokenType::STRUCT) || match(TokenType::UNION)) {
                assoc.typeName = (tokens[pos-1].type == TokenType::STRUCT ? "struct " : "union ") + expect(TokenType::IDENTIFIER, "Expected aggregate name").value;
            } else {
                throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Expected type name in _Generic association"));
            }
            while (match(TokenType::STAR)) assoc.pointerLevel++;
        }

        expect(TokenType::COLON, "Expected ':' in _Generic association");
        assoc.result = parseExpression();
        node->associations.push_back(std::move(assoc));

    } while (match(TokenType::COMMA));

    expect(TokenType::CLOSE_PAREN, "Expected ')' at end of _Generic");
    return node;
}

// The length of an unsized array from its initializer: the highest element
// it sets + 1 ({ [2] = 5, [0] = 1 } has 3 elements)
int Parser::initListLength(const InitializerList& il) {
    int n = 0, at = 0;
    for (size_t i = 0; i < il.elements.size(); i++) {
        auto d = il.getDesignator(i);
        if (d.arrayIndex >= 0) at = d.arrayIndex;
        n = std::max(n, ++at);
    }
    return n;
}

std::unique_ptr<Expression> Parser::parseInitializerList() {
    const Token& startToken = expect(TokenType::OPEN_BRACE, "Expected '{'");
    auto initList = setPos(std::make_unique<InitializerList>(), startToken);
    bool hasDesignators = false;
    if (peek().type != TokenType::CLOSE_BRACE) {
        do {
            // Designator chain: .member, [index], or several (.a.x, [1].y, [2][0]);
            // .a.x = v is taken as .a = { .x = v }
            std::vector<InitializerList::Designator> parts;
            size_t save = pos;
            while (true) {
                if (peek().type == TokenType::DOT && pos + 1 < tokens.size() &&
                    tokens[pos + 1].type == TokenType::IDENTIFIER) {
                    advance();
                    InitializerList::Designator d;
                    d.memberName = advance().value;
                    parts.push_back(d);
                } else if (peek().type == TokenType::OPEN_SQUARE && pos + 2 < tokens.size() &&
                           tokens[pos + 1].type == TokenType::INTEGER_LITERAL &&
                           tokens[pos + 2].type == TokenType::CLOSE_SQUARE) {
                    advance();
                    InitializerList::Designator d;
                    std::string v = advance().value;
                    while (!v.empty() && std::strchr("uUlL", v.back())) v.pop_back();
                    d.arrayIndex = (int)std::stoll(v, nullptr, 0);
                    advance();
                    parts.push_back(d);
                } else if (peek().type == TokenType::OPEN_SQUARE) {
                    // [constant expression]: an enum constant, (2), 1 + 1
                    size_t at = pos;
                    advance();
                    long idx = 0;
                    bool ok = false;
                    try {
                        auto e = parseConditional();
                        ok = e && evalConstInt(e.get(), idx) && idx >= 0 && peek().type == TokenType::CLOSE_SQUARE;
                    } catch (const std::exception&) { ok = false; }
                    if (!ok) { pos = at; break; }
                    advance();   // ]
                    InitializerList::Designator d;
                    d.arrayIndex = (int)idx;
                    parts.push_back(d);
                } else {
                    break;
                }
            }
            if (!parts.empty() && !match(TokenType::EQUALS)) {
                // .member without '=' (GNU old style) is accepted; [n] needs '='
                if (parts[0].arrayIndex >= 0) { pos = save; parts.clear(); }
            }
            InitializerList::Designator desig;
            if (!parts.empty()) { desig = parts[0]; hasDesignators = true; }
            initList->designators.push_back(desig);
            std::unique_ptr<Expression> elem;
            if (peek().type == TokenType::OPEN_BRACE) elem = parseInitializerList();
            else elem = parseConditional();
            for (size_t k = parts.size(); k-- > 1;) {
                auto inner = setPos(std::make_unique<InitializerList>(), startToken);
                inner->designators.push_back(parts[k]);
                inner->elements.push_back(std::move(elem));
                elem = std::move(inner);
            }
            initList->elements.push_back(std::move(elem));
        } while (match(TokenType::COMMA) && peek().type != TokenType::CLOSE_BRACE);
    }
    // Strip empty designators if none were used
    if (!hasDesignators) initList->designators.clear();
    expect(TokenType::CLOSE_BRACE, "Expected '}'");
    return initList;
}

// Parse __attribute__((...)) — returns true if an attribute was consumed.
// ===========================================================================
// Unified type specifier parsing
// ===========================================================================

bool Parser::isTypeStartToken() const {
    return isTypeStartAt(pos);
}

bool Parser::isTypeStartAt(size_t look) const {
    if (look >= tokens.size()) return false;
    TokenType t = tokens[look].type;
    return isEncodingAt(look) ||
           t == TokenType::INT || t == TokenType::CHAR || t == TokenType::LONG ||
           t == TokenType::SHORT || t == TokenType::VOID || t == TokenType::BOOL ||
           t == TokenType::FLOAT || t == TokenType::DOUBLE || t == TokenType::COMPLEX ||
           t == TokenType::SIGNED || t == TokenType::UNSIGNED ||
           t == TokenType::STRUCT || t == TokenType::UNION || t == TokenType::ENUM ||
           t == TokenType::CONST || t == TokenType::VOLATILE || t == TokenType::RESTRICT ||
           t == TokenType::INT_N || t == TokenType::UINT_N || t == TokenType::ZP ||
           t == TokenType::FAR || t == TokenType::NEAR || t == TokenType::TYPEOF ||
           (t == TokenType::IDENTIFIER && isTypedef(tokens[look].value) &&
            !(look + 1 < tokens.size() && tokens[look + 1].type == TokenType::SCOPE_RESOLUTION));
}

Parser::TypeSpec Parser::parseTypeSpecifier() {
    TypeSpec ts = parseTypeSpecifierRaw();
    // its encoding (#778): written before or after the type, or the typedef's
    const Token& at = tokens[pos > 0 ? pos - 1 : 0];
    while (isEncodingAt(pos)) tryParseAttribute();
    if (pendingEncoding_ >= 0) {
        if (ts.encoding >= 0 && ts.encoding != pendingEncoding_)
            throw std::runtime_error(formatDiagnostic(at.sourceFile, at.line, at.column, Severity::Error,
                "a character type has one encoding (the typedef's is another)"));
        ts.encoding = pendingEncoding_;
        pendingEncoding_ = -1;
    }
    if (ts.valid && ts.encoding >= 0 && ts.name != "char")
        throw std::runtime_error(formatDiagnostic(at.sourceFile, at.line, at.column, Severity::Error,
            "'__petscii', '__ascii' and '__screen' qualify a character type, not '" + ts.name + "'"));
    // Plain integer types follow the active default (cc45: unsigned)
    if (ts.valid && !ts.fromTypedef && !ts.isSigned && !ts.isUnsigned &&
        (ts.name == "char" || ts.name == "int" || ts.name == "long"))
        ts.isSigned = signedDefault && !(unsignedChar && ts.name == "char");
    return ts;
}

// __far on a pointer type (T __far *p, __far T *p): the pointer the first
// '*' makes is a far pointer (#68), a 4-byte scalar cc45 names "__farp T";
// the other levels are plain pointers (T __far **pp: a pointer to one). A
// signed T is "__farp signed T"; the far pointer itself is unsigned.
// __near (addressSpace 4) likewise: "__nearp T", a base-page offset.
// A pointee that is itself a pointer (inner levels: a typedef's, or the
// '*'s before __far in T * __far *p) is named with them: "__farp T *"
// (#990).
bool Parser::farPointer(std::string& type, int& ptrLevel, int& addressSpace, bool& isSigned, int inner) {
    if ((addressSpace != 3 && addressSpace != 4) || ptrLevel < 1 || isFarPointerType(type) || isNearPointerType(type))
        return false;
    if (inner < 0 || inner >= ptrLevel) inner = 0;
    type = std::string(addressSpace == 4 ? "__nearp " : "__farp ") + (isSigned ? "signed " : "") + type +
           (inner ? " " + std::string(inner, '*') : "");
    isSigned = false;
    ptrLevel -= inner + 1;
    addressSpace = 0;
    return true;
}

Parser::TypeSpec Parser::parseTypeSpecifierRaw() {
    TypeSpec ts;
    bool fnTypeAlias = false;   // the type is a function type's typedef (typedef void fn(int))

    // Consume leading qualifiers (Phase 97: include address space qualifiers)
    while (match(TokenType::CONST) || match(TokenType::VOLATILE) || match(TokenType::RESTRICT) ||
           match(TokenType::ZP) || match(TokenType::ABS) || match(TokenType::FAR) || match(TokenType::NEAR) ||
           tryParseAttribute() || match(TokenType::EXTENSION)) {
        if (tokens[pos-1].type == TokenType::CONST) ts.isConst = true;
        if (tokens[pos-1].type == TokenType::VOLATILE) ts.isVolatile = true;
        // Phase 97: Address space qualifiers
        if (tokens[pos-1].type == TokenType::ZP) ts.addressSpace = 1;    // ZP
        if (tokens[pos-1].type == TokenType::ABS) ts.addressSpace = 2;   // ABS
        if (tokens[pos-1].type == TokenType::FAR) ts.addressSpace = 3;   // FAR
        if (tokens[pos-1].type == TokenType::NEAR) ts.addressSpace = 4;  // NEAR (a base-page pointer)
    }

    // Parse base type
    if (match(TokenType::SIGNED)) {
        ts.isSigned = true;
        // Skip qualifiers between signed and type
        while (match(TokenType::CONST) || match(TokenType::VOLATILE) || match(TokenType::RESTRICT)) {
            if (tokens[pos-1].type == TokenType::CONST) ts.isConst = true;
            if (tokens[pos-1].type == TokenType::VOLATILE) ts.isVolatile = true;
        }
        if (match(TokenType::LONG)) {
            if (match(TokenType::LONG)) ts.name = "struct __int64";
            else if (match(TokenType::DOUBLE)) { ts.name = match(TokenType::COMPLEX) ? "struct _Complex_float" : "float"; }
            else { ts.name = "long"; match(TokenType::INT); }
        } else if (match(TokenType::SHORT)) { ts.name = "int"; ts.isShort = true; match(TokenType::INT); }
        else if (match(TokenType::INT)) ts.name = "int";
        else if (match(TokenType::CHAR)) ts.name = "char";
        else ts.name = "int"; // bare 'signed'
    }
    else if (match(TokenType::UNSIGNED)) {
        ts.isUnsigned = true;
        while (match(TokenType::CONST) || match(TokenType::VOLATILE) || match(TokenType::RESTRICT)) {
            if (tokens[pos-1].type == TokenType::CONST) ts.isConst = true;
            if (tokens[pos-1].type == TokenType::VOLATILE) ts.isVolatile = true;
        }
        if (match(TokenType::LONG)) {
            if (match(TokenType::LONG)) ts.name = "struct __int64";
            else if (match(TokenType::DOUBLE)) { ts.name = match(TokenType::COMPLEX) ? "struct _Complex_float" : "float"; }
            else { ts.name = "long"; match(TokenType::INT); }
        } else if (match(TokenType::SHORT)) { ts.name = "int"; ts.isShort = true; match(TokenType::INT); }
        else if (match(TokenType::INT)) ts.name = "int";
        else if (match(TokenType::CHAR)) ts.name = "char";
        else if (peek().type == TokenType::IDENTIFIER && isTypedef(peek().value)) {
            TypeAlias ta = typedefOf(advance().value);
            ts.name = ta.baseType;
            ts.encoding = ta.encoding;   // (#778)
            ts.isShort = ta.isShort;
            ts.fromTypedef = true;
        }
        else ts.name = "int"; // bare 'unsigned'
    }
    else if (match(TokenType::LONG)) {
        if (match(TokenType::DOUBLE)) { ts.name = match(TokenType::COMPLEX) ? "struct _Complex_float" : "float"; }
        else {
            if (match(TokenType::LONG)) ts.name = "struct __int64";
            else ts.name = "long";
            if (match(TokenType::UNSIGNED)) { ts.isUnsigned = true; }
            else if (match(TokenType::SIGNED)) { ts.isSigned = true; }
            match(TokenType::INT);
        }
    }
    else if (match(TokenType::SHORT)) {
        ts.name = "int";
        ts.isShort = true;
        if (match(TokenType::UNSIGNED)) { ts.isUnsigned = true; }
        else if (match(TokenType::SIGNED)) { ts.isSigned = true; }
        match(TokenType::INT);
    }
    else if (match(TokenType::INT)) ts.name = "int";
    else if (match(TokenType::CHAR)) ts.name = "char";
    else if (match(TokenType::BOOL)) ts.name = "_Bool";
    else if (match(TokenType::VOID)) ts.name = "void";
    else if (match(TokenType::FLOAT)) { ts.name = match(TokenType::COMPLEX) ? "struct _Complex_float" : "float"; }
    else if (match(TokenType::DOUBLE)) { ts.name = match(TokenType::COMPLEX) ? "struct _Complex_float" : "float"; }
    else if (match(TokenType::COMPLEX)) ts.name = resolveComplexType();
    else if (match(TokenType::INT_N)) { ts.name = resolveIntNType(true); }
    else if (match(TokenType::UINT_N)) { ts.name = resolveIntNType(false); }
    else if (match(TokenType::STRUCT) || match(TokenType::UNION)) {
        bool isU = tokens[pos-1].type == TokenType::UNION;
        if (peek().type == TokenType::OPEN_BRACE) {
            auto def = parseStructDefinition(isU);
            ts.name = (isU ? "union " : "struct ") + def->name;
            pendingDefinitions.push_back(std::move(def));
        } else if (peek().type == TokenType::IDENTIFIER && (pos+1>=tokens.size() || tokens[pos+1].type != TokenType::OPEN_BRACE)) {
            ts.name = (isU ? "union " : "struct ") + advance().value;
            declareTag(tokens[pos-1].value, ts.name);
        } else {
            auto def = parseStructDefinition(isU);
            ts.name = (isU ? "union " : "struct ") + def->name;
            pendingDefinitions.push_back(std::move(def));
        }
    }
    else if (match(TokenType::ENUM)) {
        if (!enumHeadEnd(pos) && peek().type == TokenType::IDENTIFIER) {
            ts.name = "enum " + advance().value;
            declareTag(tokens[pos-1].value, ts.name);
        } else {
            auto def = parseEnumDefinition();
            ts.name = "enum " + def->name;
        }
        ts.isSigned = TypeSystem::enumInfo(ts.name).isSigned;
    }
    else if (match(TokenType::TYPEOF)) {
        // typeof(type) / typeof(expr) where a type is expected (a cast, a
        // for declaration, file scope, a function's result): the type it
        // names, its signedness as given (#707)
        expect(TokenType::OPEN_PAREN, "Expected '(' after typeof");
        if (isTypeStartToken()) {
            TypeSpec inner = parseTypeSpecifier();
            ts.name = inner.name;
            ts.isSigned = inner.isSigned;
            ts.pointerLevel = inner.pointerLevel;
            ts.arrayDims = inner.arrayDims;
            ts.isFunctionPointer = inner.isFunctionPointer;
            ts.funcPtrSig = inner.funcPtrSig;
            if (inner.addressSpace) ts.addressSpace = inner.addressSpace;
        } else {
            auto expr = parseExpression();
            DeclType dt = typeofExpr(expr.get());
            ts.name = dt.type;
            ts.isSigned = dt.isSigned;
            ts.pointerLevel = dt.ptrLevel;
            if (std::find(dt.arrayDims.begin(), dt.arrayDims.end(), 0) == dt.arrayDims.end())
                ts.arrayDims = dt.arrayDims;
        }
        expect(TokenType::CLOSE_PAREN, "Expected ')' after typeof");
        ts.isUnsigned = !ts.isSigned;   // (not a plain type: no default applied)
    }
    else if (peek().type == TokenType::IDENTIFIER && isTypedef(peek().value)) {
        std::string alias = advance().value;
        TypeAlias ta = typedefOf(alias);
        ts.name = ta.baseType;
        ts.isSigned = ta.isSigned;
        ts.fromTypedef = true;
        if (ta.isVolatile) ts.isVolatile = true;   // (typedef volatile T V; #825)
        ts.encoding = ta.encoding;                 // (#778)
        ts.isShort = ta.isShort;
        ts.pointerLevel = ta.pointerLevel;
        ts.arrayDims = ta.arrayDims;
        ts.vlaDimVars = ta.vlaDimVars;
        ts.isFunctionPointer = ta.isFunctionPointer;
        ts.funcPtrSig = ta.funcPtrSig;
        fnTypeAlias = ta.isFunctionType;
        ts.fnPtrAlias = ta.isFunctionPointer && !ta.isFunctionType;
        ts.fnTypeAlias = ta.isFunctionType;
    }
    else {
        // No type found
        return ts; // ts.valid = false, ts.name = ""
    }

    ts.valid = true;

    // Consume trailing qualifiers (Phase 97: include address space qualifiers)
    while (match(TokenType::CONST) || match(TokenType::VOLATILE) || match(TokenType::RESTRICT) ||
           match(TokenType::ZP) || match(TokenType::ABS) || match(TokenType::FAR) || match(TokenType::NEAR) ||
           tryParseAttribute() || match(TokenType::EXTENSION)) {
        if (tokens[pos-1].type == TokenType::CONST) ts.isConst = true;
        if (tokens[pos-1].type == TokenType::VOLATILE) ts.isVolatile = true;
        // Phase 97: Address space qualifiers
        if (tokens[pos-1].type == TokenType::ZP) ts.addressSpace = 1;    // ZP
        if (tokens[pos-1].type == TokenType::ABS) ts.addressSpace = 2;   // ABS
        if (tokens[pos-1].type == TokenType::FAR) { ts.addressSpace = 3; ts.farAfterType = true; }
        if (tokens[pos-1].type == TokenType::NEAR) ts.addressSpace = 4;
    }

    // If type is followed by __complex__ (reverse order: float __complex__)
    if (match(TokenType::COMPLEX)) {
        if (ts.name == "float" || ts.name == "double") ts.name = "struct _Complex_float";
        else ts.name = "struct _Complex_int";
    }

    // Consume pointer stars (the first after a function type, typedef void fn(int):
    // fn * is the function pointer it already is)
    ts.baseConst = ts.isConst;
    while (match(TokenType::STAR)) {
        if (fnTypeAlias) { fnTypeAlias = false; continue; }
        ts.pointerLevel++;
        ts.starsParsed++;
        ts.lastStarConst = false;
        ts.lastStarRestrict = false;
        ts.lastStarVolatile = false;
        while (match(TokenType::CONST) || match(TokenType::VOLATILE) || match(TokenType::RESTRICT) ||
               match(TokenType::FAR) || match(TokenType::NEAR)) {
            if (tokens[pos-1].type == TokenType::CONST) { ts.isConst = true; ts.lastStarConst = true; }
            if (tokens[pos-1].type == TokenType::RESTRICT) ts.lastStarRestrict = true;
            if (tokens[pos-1].type == TokenType::VOLATILE) ts.lastStarVolatile = true;
            // T * __far *: the next '*' is the far one, the levels so far
            // its pointee's (#990)
            if (tokens[pos-1].type == TokenType::FAR || tokens[pos-1].type == TokenType::NEAR) {
                ts.addressSpace = tokens[pos-1].type == TokenType::FAR ? 3 : 4;
                ts.farAfterType = true;   // (a far pointer, not a __far function)
                ts.farInner = ts.pointerLevel;
            }
        }
    }
    // A pointer to a typedef'd function pointer (fp *p, #402): a pointer to a
    // 2-byte object, as void ** (calling through *p is a call through a pointer)
    if (ts.isFunctionPointer && ts.starsParsed > 0) {
        ts.isFunctionPointer = false;
        ts.name = "void";
    }

    return ts;
}

// ===========================================================================
// Existing helper functions
// ===========================================================================

// Recognized attributes: noinline, noclone, packed (silently accepted).
// Unrecognized attributes: warned and skipped.
std::string Parser::resolveComplexType() {
    // Called after matching COMPLEX token. Consume the following base type
    // and return the appropriate struct name.
    if (match(TokenType::FLOAT)) return "struct _Complex_float";
    if (match(TokenType::DOUBLE)) return "struct _Complex_float";
    if (match(TokenType::LONG)) {
        if (match(TokenType::DOUBLE)) return "struct _Complex_float";  // _Complex long double
        match(TokenType::INT);  // _Complex long int → integer complex
        return "struct _Complex_int";
    }
    if (match(TokenType::INT)) return "struct _Complex_int";
    if (match(TokenType::SHORT)) { match(TokenType::INT); return "struct _Complex_int"; }
    if (match(TokenType::UNSIGNED)) { match(TokenType::LONG) || match(TokenType::SHORT) || match(TokenType::INT) || match(TokenType::CHAR); match(TokenType::INT); return "struct _Complex_int"; }
    if (match(TokenType::SIGNED)) { match(TokenType::LONG) || match(TokenType::SHORT) || match(TokenType::INT) || match(TokenType::CHAR); match(TokenType::INT); return "struct _Complex_int"; }
    if (match(TokenType::CHAR)) return "struct _Complex_int";
    // Bare _Complex with no type → default to double → float
    return "struct _Complex_float";
}

std::string Parser::resolveIntNType(bool isSigned) {
    // Called after matching INT_N or UINT_N token.
    // If the token value already encodes the width (e.g. "__int128"), extract it.
    // Otherwise consume (N) to get the width.
    const std::string& tokVal = tokens[pos-1].value;
    int bits = 0;
    if (tokVal == "__int128" || tokVal == "__int128_t") {
        bits = 128;
    } else if (tokVal == "__uint128_t") {
        bits = 128;
    } else if (match(TokenType::OPEN_PAREN)) {
        if (peek().type == TokenType::INTEGER_LITERAL) {
            bits = std::stoi(advance().value);
        }
        expect(TokenType::CLOSE_PAREN, "Expected ')' after __int/__uint width");
    }
    // Map to nearest supported type
    if (bits <= 0) bits = 32; // default
    std::string prefix = isSigned ? "__int" : "__uint";
    if (bits <= 8) return isSigned ? "char" : "unsigned char";
    if (bits <= 16) return isSigned ? "int" : "unsigned int";
    if (bits <= 32) return isSigned ? "long" : "unsigned long";
    // >32 bits: return canonical name for future I64 support
    return prefix + std::to_string(bits);
}

// (as written in messages: $800 for attic RAM's)
static std::string bankShown(int b) {
    char t[16];
    snprintf(t, sizeof t, b > 255 ? "$%X" : "%d", b);
    return t;
}

void Parser::applyFunctionSection(FunctionDeclaration& f) {
    std::string n = takePendingSection(true);
    if (n.empty()) {
        auto it = functionSections_.find(f.name);
        if (it != functionSections_.end()) n = it->second;
    } else {
        auto it = functionSections_.find(f.name);
        if (it != functionSections_.end() && it->second != n) {
            const Token& t = tokens[pendingSectionTok_ < tokens.size() ? pendingSectionTok_ : 0];
            throw std::runtime_error(formatDiagnostic(t.sourceFile, t.line, t.column, Severity::Error,
                "'" + f.name + "' is declared in section '" + it->second + "' and in section '" + n + "'"));
        }
        functionSections_[f.name] = n;
    }
    f.section = n;
    if (!n.empty()) f.isNoInline = true;   // (its code runs in the section)
    // __bank(n): a __far function kept in bank n (a prototype's bank too)
    int b = takePendingBank();
    if (b < 0) {
        auto it = functionBanks_.find(f.name);
        if (it != functionBanks_.end()) b = it->second;
    } else {
        if (b > 5) {
            const Token& t = tokens[pendingBankTok_ < tokens.size() ? pendingBankTok_ : 0];
            throw std::runtime_error(formatDiagnostic(t.sourceFile, t.line, t.column, Severity::Error,
                "__bank(" + bankShown(b) + ") on a function: code runs in chip RAM, banks 4 and 5 (attic RAM holds data)"));
        }
        functionBanks_[f.name] = b;
    }
    if (b >= 0) { f.bank = b; f.isFar = true; }
}

// The bank of the declaration __bank(n) is on: chip RAM banks 4 and 5, or
// attic RAM ($800-$87F, 64 KB banks of $8000000-$87FFFFF)
int Parser::takePendingBank() {
    int b = pendingBank_;
    pendingBank_ = -1;
    if (b < 0) return -1;
    if (b != 4 && b != 5 && !(b >= 0x800 && b <= 0x87F)) {
        const Token& t = tokens[pendingBankTok_ < tokens.size() ? pendingBankTok_ : 0];
        throw std::runtime_error(formatDiagnostic(t.sourceFile, t.line, t.column, Severity::Error,
            "__bank(" + bankShown(b) + "): the banks are 4 and 5 (chip RAM) and $800-$87F (attic RAM)"));
    }
    return b;
}

std::string Parser::takePendingSection(bool variable) {
    if (!variable && pendingBank_ >= 0) {
        const Token& t = tokens[pendingBankTok_ < tokens.size() ? pendingBankTok_ : 0];
        pendingBank_ = -1;
        throw std::runtime_error(formatDiagnostic(t.sourceFile, t.line, t.column, Severity::Error,
            "__bank(n) places variables and functions, not members or types"));
    }
    std::string n = pendingSection_;
    bool strict = pendingSectionStrict_;
    pendingSection_.clear();
    pendingSectionStrict_ = false;
    if (n.empty()) return n;
    const Token& t = tokens[pendingSectionTok_ < tokens.size() ? pendingSectionTok_ : 0];
    auto fail = [&](const std::string& msg) {
        throw std::runtime_error(formatDiagnostic(t.sourceFile, t.line, t.column, Severity::Error, msg));
    };
    if (!variable) {
        if (strict) fail("__section(\"" + n + "\") places variables and functions, not members or types");
        return "";
    }
    if (!sections_.count(n)) {
        if (strict) fail("section '" + n + "' is not declared: #pragma section(\"" + n + "\", address) before its variables");
        return "";   // (GCC's section("x"): ignored, as before)
    }
    return n;
}

int Parser::encodingOf(const std::string& w) {
    return w == "__petscii" ? 0 : w == "__ascii" ? 1 : w == "__screen" ? 2 : -1;
}

bool Parser::tryParseAttribute() {
    // __petscii / __ascii / __screen (#778): the character type's encoding
    if (isEncodingAt(pos)) {
        const Token& t = advance();
        int e = encodingOf(t.value);
        if (pendingEncoding_ >= 0 && pendingEncoding_ != e)
            throw std::runtime_error(formatDiagnostic(t.sourceFile, t.line, t.column, Severity::Error,
                "a character type has one encoding ('" + t.value + "' after another)"));
        pendingEncoding_ = e;
        return true;
    }
    if (!match(TokenType::ATTRIBUTE)) return false;

    // Expect (( ... ))
    if (!match(TokenType::OPEN_PAREN)) return true;
    if (!match(TokenType::OPEN_PAREN)) return true;

    // Parse comma-separated attribute list until ))
    while (peek().type != TokenType::CLOSE_PAREN && peek().type != TokenType::END_OF_FILE) {
        // const (__const__) is a keyword: the function attribute (Issue #76)
        if (peek().type == TokenType::CONST) {
            advance();
            pendingPurity_ = 2;
            continue;
        }
        if (peek().type == TokenType::IDENTIFIER) {
            std::string attr = advance().value;
            // Strip leading/trailing underscores for canonical form
            std::string canonical = attr;
            if (canonical.size() > 4 && canonical.substr(0, 2) == "__" &&
                canonical.substr(canonical.size() - 2) == "__")
                canonical = canonical.substr(2, canonical.size() - 4);

            // __budget(...) (#773), rewritten to budget(...) by rewriteBudget
            if (attr == "budget") {
                parseBudgetArgs();
                match(TokenType::COMMA);
                continue;
            }
            // nodiscard / deprecated / unused (#803): their effects; "why" kept
            if (canonical == "warn_unused_result" || canonical == "nodiscard" || canonical == "deprecated") {
                std::string msg;
                if (match(TokenType::OPEN_PAREN)) {
                    while (peek().type == TokenType::STRING_LITERAL) msg += advance().value;
                    expect(TokenType::CLOSE_PAREN, "Expected ')' after the attribute's message");
                }
                if (canonical == "deprecated") pendingDeprecated_ = msg;
                else pendingNodiscard_ = msg;
                match(TokenType::COMMA);
                continue;
            }
            if (canonical == "unused" || canonical == "maybe_unused") {
                pendingUnused_ = true;
                match(TokenType::COMMA);
                continue;
            }
            if (canonical == "always_inline") pendingAlwaysInline_ = true;
            if (canonical == "noinline") pendingNoInline_ = true;
            if (canonical == "carry") { pendingCarry_ = true; pendingCarryAt_ = tokens[pos - 1]; }   // (#770)
            if (canonical == "regs") { pendingRegs_ = true; pendingRegsAt_ = tokens[pos - 1]; }      // (#770)
            // noescape on an object: keep it with its code (Issue #301); on
            // a parameter (Clang's meaning) it has no effect
            if (canonical == "noescape") pendingNoescape_ = true;
            // __inline_var (#776): a local or parameter kept in instruction operands
            if (canonical == "inline_var") pendingInlineVar_ = true;
            // pure / const on a function (Issue #76): no side effects / the
            // result depends only on the arguments
            if (canonical == "pure") pendingPurity_ = std::max(pendingPurity_, 1);
            if (canonical == "const") pendingPurity_ = 2;

            // vector_size(N): a GCC vector of N bytes; mode(QI/HI/SI/...): an
            // integer of that width. Both apply to the declaration's type
            if (canonical == "vector_size") {
                expect(TokenType::OPEN_PAREN, "Expected '(' after vector_size");
                auto e = parseConditional();
                long v;
                if (evalConstInt(e.get(), v) && v > 0) pendingVectorSize_ = (int)v;
                expect(TokenType::CLOSE_PAREN, "Expected ')' after vector_size");
                match(TokenType::COMMA);
                continue;
            }
            if (canonical == "mode") {
                expect(TokenType::OPEN_PAREN, "Expected '(' after mode");
                std::string m = expect(TokenType::IDENTIFIER, "Expected machine mode").value;
                if (m.size() > 4 && m.compare(0, 2, "__") == 0) m = m.substr(2, m.size() - 4);
                pendingMode_ = m;
                expect(TokenType::CLOSE_PAREN, "Expected ')' after mode");
                match(TokenType::COMMA);
                continue;
            }

            // cc45_section("NAME") (__section) / section("NAME") (GCC): the
            // variable goes in the section NAME (Issue #70)
            // cc45_bank(n) (__bank): kept in bank n (#69)
            if (canonical == "cc45_bank") {
                expect(TokenType::OPEN_PAREN, "Expected '(' after __bank");
                pendingBankTok_ = pos;
                auto e = parseConditional();
                long v;
                if (!evalConstInt(e.get(), v))
                    throw std::runtime_error(formatDiagnostic(tokens[pendingBankTok_].sourceFile, tokens[pendingBankTok_].line,
                        tokens[pendingBankTok_].column, Severity::Error, "__bank(n): n must be a constant"));
                pendingBank_ = (int)v;
                expect(TokenType::CLOSE_PAREN, "Expected ')' after the bank");
                match(TokenType::COMMA);
                continue;
            }
            if (canonical == "cc45_section" || canonical == "section") {
                expect(TokenType::OPEN_PAREN, "Expected '(' after section");
                pendingSectionTok_ = pos;
                pendingSection_ = expect(TokenType::STRING_LITERAL, "Expected a section name (a string)").value;
                pendingSectionStrict_ = canonical == "cc45_section";
                expect(TokenType::CLOSE_PAREN, "Expected ')' after the section name");
                match(TokenType::COMMA);
                continue;
            }

            if (canonical == "alias") {
                expect(TokenType::OPEN_PAREN, "Expected '(' after alias");
                pendingAlias_ = expect(TokenType::STRING_LITERAL, "Expected alias target name").value;
                expect(TokenType::CLOSE_PAREN, "Expected ')' after alias target");
                match(TokenType::COMMA);
                continue;
            }

            if (canonical == "aligned") {
                // aligned(N), or plain aligned: the widest natural alignment (2)
                int a = 2;
                if (match(TokenType::OPEN_PAREN)) {
                    auto e = parseConditional();
                    long v;
                    if (evalConstInt(e.get(), v) && v > 0) a = (int)v;
                    else std::cerr << tokens[pos-1].line << ": warning: __attribute__((aligned)) needs a constant; using 2\n";
                    expect(TokenType::CLOSE_PAREN, "Expected ')' after aligned argument");
                }
                if (a & (a - 1))
                    std::cerr << tokens[pos-1].line << ": warning: alignment " << a << " is not a power of two\n";
                pendingAlign_ = std::max(pendingAlign_, a);
                match(TokenType::COMMA);
                continue;
            }

            // Recognized — silently accept
            if (canonical == "noinline" || canonical == "noclone" || canonical == "packed" || canonical == "noescape" ||
                canonical == "inline_var" ||
                canonical == "always_inline" || canonical == "gnu_inline" || canonical == "carry" || canonical == "regs" ||
                canonical == "unused" || canonical == "used" || canonical == "weak" ||
                canonical == "const" || canonical == "pure" || canonical == "flatten" ||
                canonical == "cold" || canonical == "hot" || canonical == "nothrow" ||
                canonical == "returns_twice" || canonical == "warn_unused_result" ||
                canonical == "deprecated" || canonical == "visibility" ||
                canonical == "nonnull" || canonical == "sentinel" ||
                canonical == "format" || canonical == "format_arg" || canonical == "malloc" ||
                canonical == "alloc_size" || canonical == "constructor" || canonical == "destructor") {
                // Skip optional parenthesized argument
                if (peek().type == TokenType::OPEN_PAREN) {
                    int depth = 1; advance();
                    while (depth > 0 && peek().type != TokenType::END_OF_FILE) {
                        if (match(TokenType::OPEN_PAREN)) depth++;
                        else if (match(TokenType::CLOSE_PAREN)) depth--;
                        else advance();
                    }
                }
            }
            // Warn-and-skip (#110-#114)
            else if (canonical == "noipa" ||
                     
                     canonical == "may_alias") {
                std::cerr << tokens[pos-1].line << ": warning: __attribute__(("
                          << attr << ")) ignored\n";
                // Skip parenthesized argument if present
                if (peek().type == TokenType::OPEN_PAREN) {
                    int depth = 1; advance();
                    while (depth > 0 && peek().type != TokenType::END_OF_FILE) {
                        if (match(TokenType::OPEN_PAREN)) depth++;
                        else if (match(TokenType::CLOSE_PAREN)) depth--;
                        else advance();
                    }
                }
            }
            // Unknown — warn and skip
            else {
                std::cerr << tokens[pos-1].line << ": warning: unknown __attribute__(("
                          << attr << ")) ignored\n";
                if (peek().type == TokenType::OPEN_PAREN) {
                    int depth = 1; advance();
                    while (depth > 0 && peek().type != TokenType::END_OF_FILE) {
                        if (match(TokenType::OPEN_PAREN)) depth++;
                        else if (match(TokenType::CLOSE_PAREN)) depth--;
                        else advance();
                    }
                }
            }
        } else {
            advance(); // skip unexpected token
        }
        match(TokenType::COMMA); // optional comma between attributes
    }

    match(TokenType::CLOSE_PAREN); // inner )
    match(TokenType::CLOSE_PAREN); // outer )
    return true;
}

void Parser::parseTypedef() {
    bool tdVolatile = false;
    int tdEncoding = -1;   // (#778)
    bool tdShort = false;   // (#1351)
    int tdSpace = 0;   // (3: __far)
    int tdInner = 0;   // the far pointer's pointee's own levels (#990)
    std::string baseType;
    bool isSigned = false;
    int basePtrLevel = 0;
    std::vector<int> typedefArrayDims;
    // typedef __fastcall__ void (*fn)(int): parseFuncPtrParams reads it (#1335)
    while (match(TokenType::FASTCALL)) {}

    {
        auto ts = parseTypeSpecifier();
        if (!ts.valid) {
            throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Expected type in typedef"));
        }
        baseType = ts.name;
        isSigned = ts.isSigned;
        basePtrLevel = ts.pointerLevel;
        tdInner = farInnerOf(ts);
        typedefArrayDims = ts.arrayDims;
        tdSpace = ts.addressSpace;
        tdVolatile = ts.isVolatile;
        tdEncoding = ts.encoding;
        tdShort = ts.isShort;
    }
    // Skip __attribute__ after type: typedef short __attribute__((...)) T;
    while (tryParseAttribute()) {}

    // each declarator: typedef struct {...} R, *RP; typedef int I, (*F)(int);
    for (;;) {
    std::string declBase = baseType;
    bool declSigned = isSigned;
    int ptrLevel = basePtrLevel;

    // Check for function pointer typedef: typedef int (*name)(int, char);
    if (peek().type == TokenType::OPEN_PAREN && pos + 1 < tokens.size() && tokens[pos + 1].type == TokenType::STAR) {
        advance(); // consume '('
        advance(); // consume '*'
        std::string newName = expect(TokenType::IDENTIFIER, "Expected alias name in function pointer typedef").value;
        expect(TokenType::CLOSE_PAREN, "Expected ')' after function pointer name");
        auto sig = parseFuncPtrParams(declBase, ptrLevel, declSigned);
        TypeAlias alias;
        alias.baseType = "void"; // function pointers are pointer-sized
        alias.pointerLevel = 1;
        alias.isSigned = false;
        alias.isFunctionPointer = true;
        alias.funcPtrSig = sig;
        typedefs[newName] = alias;
        if (match(TokenType::COMMA)) continue;
        expect(TokenType::SEMICOLON, "Expected ';' after typedef");
        return;
    }

    while (match(TokenType::STAR)) ptrLevel++;

    // Skip __attribute__ before alias name: typedef int __attribute__((aligned)) T;
    while (tryParseAttribute()) {}

    std::string newName = expect(TokenType::IDENTIFIER, "Expected alias name in typedef").value;
    // a function type: typedef int fn(int, char); (a parameter of it, and fn *, are
    // pointers to such a function, #402)
    if (peek().type == TokenType::OPEN_PAREN) {
        auto sig = parseFuncPtrParams(declBase, ptrLevel, declSigned);
        TypeAlias alias;
        alias.baseType = "void";
        alias.pointerLevel = 1;
        alias.isSigned = false;
        alias.isFunctionPointer = true;
        alias.isFunctionType = true;
        alias.funcPtrSig = sig;
        typedefs[newName] = alias;
        while (tryParseAttribute()) {}
        if (match(TokenType::COMMA)) continue;
        expect(TokenType::SEMICOLON, "Expected ';' after typedef");
        return;
    }
    std::vector<int> arrayDims = typedefArrayDims;
    std::vector<std::string> vlaDimVars;
    while (match(TokenType::OPEN_SQUARE)) {
        if (match(TokenType::CLOSE_SQUARE)) {
            arrayDims.push_back(0);
            vlaDimVars.push_back("");
        } else {
            auto szExpr = parseExpression();
            int arrSize = 1;
            long cv;
            if (evalArrayDim(szExpr.get(), cv)) {
                arrSize = (int)cv;
                vlaDimVars.push_back("");
            } else if (!currentFunctionName.empty()) {
                // A run-time dimension: evaluated here, into a hidden variable
                std::string vn = "__tdv" + std::to_string(typedefVlaCounter_++) + "_" + newName;
                auto d = std::make_unique<VariableDeclaration>("int", vn, 0);
                d->initializer = std::move(szExpr);
                typedefVlaDecls_.push_back(std::move(d));
                vlaDimVars.push_back(vn);
            } else {
                vlaDimVars.push_back("");
            }
            arrayDims.push_back(arrSize);
            expect(TokenType::CLOSE_SQUARE, "Expected ']'");
        }
    }
    // Skip __attribute__ after alias: typedef int T __attribute__((unused));
    while (tryParseAttribute()) {}

    farPointer(declBase, ptrLevel, tdSpace, declSigned, tdInner);   // typedef T __far *name
    applyVectorMode(declBase, ptrLevel, declSigned);
    TypeAlias ta{declBase, ptrLevel, declSigned, false, nullptr, arrayDims};
    ta.isVolatile = tdVolatile;
    ta.encoding = tdEncoding;
    ta.isShort = tdShort;
    bool anyVla = false;
    for (const auto& v : vlaDimVars) if (!v.empty()) anyVla = true;
    if (anyVla) {
        // the typedef's own dimensions come after any it was built from
        ta.vlaDimVars.assign(typedefArrayDims.size(), "");
        ta.vlaDimVars.insert(ta.vlaDimVars.end(), vlaDimVars.begin(), vlaDimVars.end());
    }
    typedefs[newName] = ta;
    if (match(TokenType::COMMA)) continue;
    expect(TokenType::SEMICOLON, "Expected ';' after typedef");
    return;
    }
}

// mode(QI/HI/SI/word) picks the integer of that width; vector_size(N) makes
// the type a GCC vector: struct __vec_<elem>_<n> { T e[n]; } (one definition
// per element type and count, so equal vector types are the same struct)
void Parser::applyVectorMode(std::string& type, int ptrLevel, bool& isSigned) {
    if (!pendingMode_.empty()) {
        const std::string& m = pendingMode_;
        if (m == "QI") type = "char";
        else if (m == "HI" || m == "word" || m == "pointer") type = "int";
        else if (m == "SI") type = "long";
        pendingMode_.clear();
    }
    if (pendingVectorSize_ > 0 && ptrLevel == 0) {
        int total = pendingVectorSize_;
        pendingVectorSize_ = 0;
        int es = scalarTypeSize(type, 0);
        if (es <= 0) return;
        int n = total / es;
        if (n < 1) n = 1;
        std::string tag;
        for (char c : type) tag += std::isalnum((unsigned char)c) ? c : '_';
        std::string name = "__vec_" + tag + (isSigned ? "_s_" : "_u_") + std::to_string(n);
        if (!vectorTypes_.count(name)) {
            vectorTypes_.insert(name);
            auto def = std::make_unique<StructDefinition>(name, false);
            StructMember sm;
            sm.type = type;
            sm.pointerLevel = 0;
            sm.isSigned = isSigned;
            sm.name = "e";
            sm.arrayDims = {n};
            def->members.push_back(std::move(sm));
            structs[name] = def.get();
            pendingDefinitions.push_back(std::move(def));
        }
        type = "struct " + name;
        isSigned = false;
    }
    pendingVectorSize_ = 0;
}

// the integer promotions: char, _Bool, a one-byte enum to int (its
// signedness kept: cc45's int is unsigned unless signed)
Parser::DeclType Parser::promoteType(DeclType t) const {
    if (t.ptrLevel || !t.arrayDims.empty() || !t.known) return t;
    const std::string& n = t.type;
    if (n == "char" || n == "short" || n == "_Bool" || n == "bool" || n == "__bit" ||
        (n.rfind("enum ", 0) == 0 && TypeSystem::enumInfo(n).size <= 2))
        return {"int", 0, t.isSigned};
    if (n.rfind("enum ", 0) == 0) return {"long", 0, t.isSigned};
    return t;
}

// the usual arithmetic conversions
Parser::DeclType Parser::arithType(DeclType l, DeclType r) const {
    if (!l.known || !r.known) return {"int", 0, true, {}, false};
    l = promoteType(l); r = promoteType(r);
    // (cc45: an unsuffixed constant is unsigned only by default; s8 * 2 is signed)
    if (l.literal && !r.literal) l.isSigned = r.isSigned;
    if (r.literal && !l.literal) r.isSigned = l.isSigned;
    auto isFloat = [](const std::string& n) { return n == "float" || n == "double" || n == "long double"; };
    if (isFloat(l.type) || isFloat(r.type)) {
        if (l.type == "long double" || r.type == "long double") return {"long double", 0, true};
        if (l.type == "double" || r.type == "double") return {"double", 0, true};
        return {"float", 0, true};
    }
    bool lInt = l.type == "int" || l.type == "long", rInt = r.type == "int" || r.type == "long";
    if (!lInt || !rInt) {
        // a wide integer, a complex number, a fixed-point value: its type
        if (l.type == r.type) return l;
        if (!lInt && rInt) return l;
        if (lInt && !rInt) return r;
        return {"int", 0, true, {}, false};
    }
    if (l.type == r.type) return {l.type, 0, l.isSigned && r.isSigned};
    return l.type == "long" ? l : r;   // (a long holds every int)
}

Parser::DeclType Parser::typeofExpr(Expression* e) {
    const DeclType unknown{"int", 0, true, {}, false};
    const DeclType plainInt{"int", 0, signedDefault};
    if (!e) return unknown;
    if (auto* vr = dynamic_cast<VariableReference*>(e)) {
        auto it = declTypes_.find(vr->name);
        if (it != declTypes_.end()) return it->second;
        auto ec = enumConstTypes_.find(vr->name);
        if (ec != enumConstTypes_.end()) return {ec->second.first, 0, ec->second.second};
        auto en = enumConstants.find(vr->name);
        if (en != enumConstants.end()) return {"int", 0, en->second < 0 || signedDefault};
    } else if (auto* lit = dynamic_cast<IntegerLiteral*>(e)) {
        if (lit->isNullptr) return {"void", 1, false};
        if (!lit->castType.empty()) return {lit->castType, lit->castPointerLevel, lit->castIsSigned};
        if (lit->value > 0xFFFFFFFFLL || lit->value < -0x80000000LL) return unknown;
        bool sg = lit->value < 0 || signedDefault;
        DeclType lt{(lit->value > 65535 || lit->value < -32768) ? "long" : "int", 0, sg};
        lt.literal = lit->value >= 0;
        return lt;
    } else if (dynamic_cast<FloatLiteral*>(e)) {
        return {"double", 0, true};
    } else if (auto* sl = dynamic_cast<StringLiteral*>(e)) {
        if (sl->isWide) return {"int", 0, false, {(int)sl->value.size() + 1}};
        return {"char", 0, signedDefault && !unsignedChar, {(int)sl->value.size() + 1}};
    } else if (auto* c = dynamic_cast<CastExpression*>(e)) {
        return {c->targetType, c->pointerLevel, c->isSigned};
    } else if (auto* cl = dynamic_cast<CompoundLiteral*>(e)) {
        return {cl->targetType, cl->pointerLevel, cl->isSigned, cl->arrayDims};
    } else if (dynamic_cast<SizeofExpression*>(e) || dynamic_cast<AlignofExpression*>(e)) {
        return {"int", 0, false};   // size_t
    } else if (auto* u = dynamic_cast<UnaryOperation*>(e)) {
        const std::string& op = u->op;
        if (op == "&") {
            DeclType dt = typeofExpr(u->operand.get());
            if (!dt.known) return unknown;
            dt.arrayDims.clear();   // (&a of an array: its address, as the element's)
            dt.ptrLevel++;
            return dt;
        }
        if (op == "*") {
            DeclType dt = typeofExpr(u->operand.get());
            if (!dt.arrayDims.empty()) { dt.arrayDims.erase(dt.arrayDims.begin()); return dt; }
            if (dt.known && dt.ptrLevel > 0) { dt.ptrLevel--; return dt; }
            return unknown;
        }
        if (op == "!") return plainInt;
        if (op == "-" || op == "+" || op == "~") return promoteType(typeofExpr(u->operand.get()));
        if (op.rfind("++", 0) == 0 || op.rfind("--", 0) == 0) return decayType(typeofExpr(u->operand.get()));
        return unknown;
    } else if (auto* a = dynamic_cast<ArrayAccess*>(e)) {
        // p[i] (or i[p]): what p points to
        for (Expression* base : {a->arrayExpr.get(), a->indexExpr.get()}) {
            DeclType dt = typeofExpr(base);
            if (!dt.arrayDims.empty()) { dt.arrayDims.erase(dt.arrayDims.begin()); return dt; }
            if (dt.known && dt.ptrLevel > 0) { dt.ptrLevel--; return dt; }
        }
        return unknown;
    } else if (auto* b = dynamic_cast<BinaryOperation*>(e)) {
        const std::string& op = b->op;
        if (op == ",") return decayType(typeofExpr(b->right.get()));
        if (op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=" || op == "&&" || op == "||")
            return plainInt;
        DeclType l = decayType(typeofExpr(b->left.get()));
        DeclType r = decayType(typeofExpr(b->right.get()));
        if (op == "<<" || op == ">>") return l.known ? promoteType(l) : unknown;
        if (op == "+" || op == "-") {
            if (l.known && r.known && l.ptrLevel && r.ptrLevel) return op == "-" ? DeclType{"int", 0, true} : unknown;
            if (l.known && l.ptrLevel) return l;
            if (r.known && r.ptrLevel && op == "+") return r;
        }
        if (l.ptrLevel || r.ptrLevel) return unknown;
        return arithType(l, r);
    } else if (auto* as = dynamic_cast<Assignment*>(e)) {
        return decayType(typeofExpr(as->target.get()));
    } else if (auto* ce = dynamic_cast<ConditionalExpression*>(e)) {
        DeclType t = decayType(typeofExpr(ce->thenExpr ? ce->thenExpr.get() : ce->condition.get()));
        DeclType f = decayType(typeofExpr(ce->elseExpr.get()));
        if (!t.known || !f.known) return unknown;
        if (t.ptrLevel) return t;
        if (f.ptrLevel) return f;
        return arithType(t, f);
    } else if (auto* fc = dynamic_cast<FunctionCall*>(e)) {
        if (!fc->callExpr) {
            auto it = funcReturns_.find(fc->name);
            if (it != funcReturns_.end()) return it->second;
        }
    } else if (auto* ma = dynamic_cast<MemberAccess*>(e)) {
        DeclType base = typeofExpr(ma->structExpr.get());
        if (ma->isArrow) {
            if (!base.arrayDims.empty()) base = decayType(base);
            if (!base.known || base.ptrLevel != 1) return unknown;
        } else if (!base.known || base.ptrLevel || !base.arrayDims.empty()) {
            return unknown;
        }
        std::string sn = base.type;
        for (const char* pre : {"struct ", "union "})
            if (sn.rfind(pre, 0) == 0) sn = sn.substr(strlen(pre));
        for (int guard = 0; guard < 32; guard++) {
            auto it = structs.find(sn);
            if (it == structs.end()) break;
            for (const auto& m : it->second->members)
                if (m.name == ma->memberName) return {m.type, m.pointerLevel, m.isSigned, m.arrayDims};
            sn = it->second->parentStruct;
            if (sn.empty()) break;
        }
    } else if (auto* se = dynamic_cast<StatementExpression*>(e)) {
        if (se->result) return decayType(typeofExpr(se->result.get()));
        return {"void", 0, false};
    } else if (auto* gs = dynamic_cast<GenericSelection*>(e)) {
        DeclType c = decayType(typeofExpr(gs->control.get()));
        Expression* chosen = nullptr;
        for (const auto& as2 : gs->associations)
            if (!as2.isDefault && c.known && as2.typeName == c.type && as2.pointerLevel == c.ptrLevel) chosen = as2.result.get();
        if (!chosen)
            for (const auto& as2 : gs->associations)
                if (as2.isDefault) chosen = as2.result.get();
        if (chosen) return typeofExpr(chosen);
    }
    return unknown;
}

bool Parser::isTypedef(const std::string& name) const {
    return typedefs.find(name) != typedefs.end() || tagTypes_.count(name);
}

// #807: a struct, union or enum tag is a type name too (P p;), unless an
// ordinary identifier of the name is visible (C's struct stat stat;)
void Parser::declareTag(const std::string& name, const std::string& type) {
    if (name.empty() || name[0] == '<' || fileOrdinary_.count(name)) return;
    for (const auto& sc : localScopes_)
        if (sc.names.count(name)) return;
    if (enumConstants.count(name)) return;
    // hidden in an enclosing block: the tag comes back with the block's end
    for (auto& sc : tagScopes_)
        for (auto& h : sc)
            if (h.first == name) { h.second = type; return; }
    tagTypes_[name] = type;
}

void Parser::hideTag(const std::string& name, bool fileScope, const ASTNode* at) {
    auto it = tagTypes_.find(name);
    if (fileScope) fileOrdinary_.insert(name);
    if (it == tagTypes_.end()) return;
    if (tagUsedAsType_.count(name)) {
        const Token& t = tokens[pos > 0 ? pos - 1 : 0];
        std::cerr << formatDiagnostic(at ? at->sourceFile : t.sourceFile, at ? at->line : t.line,
                                      at ? at->column : t.column, Severity::Warning,
            "declaration of '" + name + "' hides the type name '" + name + "' ('" + it->second +
            "'); write '" + it->second + "' where it is meant") << std::endl;
    }
    if (!fileScope && !tagScopes_.empty()) tagScopes_.back().push_back({name, it->second});
    tagTypes_.erase(it);
}

void Parser::noteFileOrdinary(Statement* st) {
    if (auto* vd = dynamic_cast<VariableDeclaration*>(st)) hideTag(vd->name, true, vd);
    else if (auto* fd = dynamic_cast<FunctionDeclaration*>(st)) {
        hideTag(fd->name, true, fd);
        // (the result's signed / unsigned, taken before the declaration, is set by now)
        funcReturns_[fd->name] = {fd->returnType, fd->returnPointerLevel, fd->isSigned};
    }
    else if (auto* cs = dynamic_cast<CompoundStatement*>(st); cs && cs->isDeclGroup)
        for (auto& x : cs->statements) noteFileOrdinary(x.get());
}

Parser::TypeAlias Parser::typedefOf(const std::string& name) {
    auto td = typedefs.find(name);
    if (td != typedefs.end()) return td->second;
    tagUsedAsType_.insert(name);
    const std::string& t = tagTypes_.at(name);
    return TypeAlias{t, 0, TypeSystem::enumInfo(t).isSigned};
}

std::shared_ptr<FuncPtrSignature> Parser::parseFuncPtrParams(const std::string& returnType, int returnPtrLevel, bool returnIsSigned) {
    auto sig = std::make_shared<FuncPtrSignature>();
    sig->returnType = returnType;
    sig->returnPointerLevel = returnPtrLevel;
    sig->returnIsSigned = returnIsSigned;
    // __fastcall__ in the declaration this list ends (#1335): back over the
    // declarator, (*name), its brackets, and the type before it, to the start
    // of the declaration or parameter (; { } , or an unmatched '(')
    {
        int depth = 0;
        for (size_t k = pos; k-- > 0;) {
            TokenType t = tokens[k].type;
            if (t == TokenType::CLOSE_PAREN || t == TokenType::CLOSE_SQUARE) depth++;
            else if (t == TokenType::OPEN_PAREN || t == TokenType::OPEN_SQUARE) {
                if (depth == 0) break;
                depth--;
            } else if (depth == 0 && (t == TokenType::SEMICOLON || t == TokenType::OPEN_BRACE ||
                                      t == TokenType::CLOSE_BRACE || t == TokenType::COMMA)) break;
            else if (t == TokenType::FASTCALL) { sig->isFastcall = true; break; }
        }
    }
    // Current token should be '(' — the opening paren of the parameter list
    expect(TokenType::OPEN_PAREN, "Expected '(' for function pointer parameter list");
    // (noescape on a parameter, as in Clang, is not the declaration's)
    struct KeepNoescape { bool& f; bool v; ~KeepNoescape() { f = v; } } keepNoescape{pendingNoescape_, pendingNoescape_};
    if (peek().type == TokenType::VOID && pos + 1 < tokens.size() && tokens[pos + 1].type == TokenType::CLOSE_PAREN) {
        advance(); // consume 'void'
    } else if (peek().type == TokenType::CLOSE_PAREN) {
        sig->prototyped = false;
    } else {
        do {
            // ... ends a variadic parameter list
            if (match(TokenType::ELLIPSIS)) { sig->isVariadic = true; break; }
            FuncPtrSignature::Param fp;
            {
                auto ts = parseTypeSpecifier();
                if (!ts.valid) {
                    throw std::runtime_error(formatDiagnostic(peek().sourceFile, peek().line, peek().column, Severity::Error, "Expected type in function pointer parameter list"));
                }
                fp.type = ts.name;
                fp.isSigned = ts.isSigned;
                fp.pointerLevel = ts.pointerLevel;
            }
            // A function or function pointer parameter (void (), int (*)(int),
            // int (*name)(int)): a pointer; the declarator is skipped
            if (peek().type == TokenType::OPEN_PAREN) {
                while (peek().type == TokenType::OPEN_PAREN) {
                    int depth = 0;
                    do {
                        if (peek().type == TokenType::OPEN_PAREN) depth++;
                        else if (peek().type == TokenType::CLOSE_PAREN) depth--;
                        advance();
                    } while (depth > 0 && peek().type != TokenType::END_OF_FILE);
                }
                fp.type = "void";
                fp.pointerLevel = 1;
                fp.isSigned = false;
            }
            // Skip optional parameter name, then its attributes (int *p
            // __attribute__((noescape))) and an array suffix (int a[], a
            // pointer)
            if (peek().type == TokenType::IDENTIFIER && !isTypedef(peek().value)) advance();
            while (tryParseAttribute()) {}
            while (peek().type == TokenType::OPEN_SQUARE) {
                while (peek().type != TokenType::CLOSE_SQUARE && peek().type != TokenType::END_OF_FILE) advance();
                match(TokenType::CLOSE_SQUARE);
                fp.pointerLevel++;
            }
            while (tryParseAttribute()) {}
            sig->params.push_back(fp);
        } while (match(TokenType::COMMA));
    }
    expect(TokenType::CLOSE_PAREN, "Expected ')' after function pointer parameter list");
    return sig;
}

int Parser::scalarTypeSize(const std::string& type, int ptrLevel) {
    if (ptrLevel > 0) return 2;
    std::string t = type;
    for (const char* q : {"unsigned ", "signed ", "const ", "volatile "})
        for (size_t at; (at = t.find(q)) != std::string::npos; ) t.erase(at, std::strlen(q));
    if (t == "char" || t == "_Bool" || t == "bool" || t == "__bit") return 1;
    if (t == "short" || t == "int" || t == "unsigned" || t == "signed" || t == "short int") return 2;
    if (int fb = fixedTypeBits(t)) return fb / 8;
    if (int bd = bcdTypeDigits(t)) return bd / 2;
    if (isFarPointerType(t)) return 4;
    if (isNearPointerType(t)) return 1;
    if (t == "long" || t == "long int") return 4;
    if (t == "long long" || t == "long long int") return 8;
    if (t == "float" || t == "double" || t == "long double") return 5;
    return -1;
}

// Max bitfield width: char 8, int 16, long 32 (a wider field: long, or
// __int(N)). A wider one would silently lose its top bits.
int Parser::parseBitfieldWidth(const std::string& type, const std::string& name, bool unnamed) {
    // (an integer constant expression: int b : 2 + 1, int c : sizeof(int) * 4)
    const Token& bwTok = peek();
    auto widthExpr = parseConditional();
    long cv;
    if (!evalConstInt(widthExpr.get(), cv))
        throw std::runtime_error(formatDiagnostic(bwTok.sourceFile, bwTok.line, bwTok.column, Severity::Error,
            "Expected an integer constant expression for the bitfield width" + (name.empty() ? std::string() : " of '" + name + "'")));
    int bw = (int)cv;
    if (type.rfind("struct ", 0) == 0 || type.rfind("union ", 0) == 0)   // long long: struct __int64
        throw std::runtime_error(formatDiagnostic(bwTok.sourceFile, bwTok.line, bwTok.column, Severity::Error,
            "Bitfield of type '" + type + "' not supported" + (name.empty() ? "" : " (member '" + name + "')") +
            "; use long (at most 32 bits)"));
    int maxBits = (type == "long") ? 32 : (type == "char") ? 8 : 16;
    if (bw < (unnamed ? 0 : 1) || bw > maxBits)
        throw std::runtime_error(formatDiagnostic(bwTok.sourceFile, bwTok.line, bwTok.column, Severity::Error,
            "Bitfield width " + std::to_string(bw) + " out of range for type '" + type + "'" +
            (name.empty() ? "" : " (member '" + name + "')") +
            (bw > maxBits ? " (at most " + std::to_string(maxBits) + " bits)" : "")));
    return bw;
}

int Parser::typeByteSize(const std::string& type, int ptrLevel, int* natAlign, int* declAlign, int depth) {
    int na = 1, da = 1, size = -1;
    if (depth > 32) return -1;
    std::string t = type;
    for (const char* q : {"const ", "volatile "})
        for (size_t at; (at = t.find(q)) != std::string::npos; ) t.erase(at, std::strlen(q));
    auto td = typedefs.find(t);
    if (ptrLevel > 0) {
        size = 2; na = 2;
    } else if (td != typedefs.end() && !td->second.isFunctionPointer) {
        const TypeAlias& a = td->second;
        for (const auto& v : a.vlaDimVars) if (!v.empty()) return -1;
        size = typeByteSize(a.baseType, a.pointerLevel, &na, &da, depth + 1);
        if (size < 0) return -1;
        for (int d : a.arrayDims) size *= d;
    } else if (td != typedefs.end()) {
        size = 2; na = 2;
    } else if (t.rfind("enum ", 0) == 0) {
        size = na = TypeSystem::enumInfo(t).size;
    } else if (t.rfind("struct ", 0) == 0 || t.rfind("union ", 0) == 0) {
        auto it = structs.find(t.substr(t.find(' ') + 1));
        if (it == structs.end() || !it->second) return -1;
        StructLayout::Result r;
        if (!structLayoutOf(it->second, r, depth)) return -1;
        size = r.size; na = r.naturalAlign; da = r.align;
    } else {
        size = scalarTypeSize(t, 0);
        if (size < 0) return -1;
        bool isFloat = t == "float" || t == "double" || t == "long double";
        na = (!isFloat && (size == 2 || size == 4)) ? size : 1;
    }
    if (natAlign) *natAlign = na;
    if (declAlign) *declAlign = da;
    return size;
}

bool Parser::structLayoutOf(StructDefinition* def, StructLayout::Result& r, int depth) {
    if (!def || depth > 32) return false;
    int startOffset = 0, startAlign = 1, startNatural = 1;
    if (!def->parentStruct.empty()) {
        int pna = 1, pda = 1;
        startOffset = typeByteSize("struct " + def->parentStruct, 0, &pna, &pda, depth + 1);
        if (startOffset < 0) return false;
        startAlign = pda; startNatural = pna;
    }
    std::vector<StructLayout::Member> lm;
    for (const auto& m : def->members) {
        for (const auto& d : m.vlaDimExprs) if (d) return false;
        StructLayout::Member l;
        int mna = 1, mda = 1;
        int es = typeByteSize(m.type, m.bitWidth > 0 ? 0 : m.pointerLevel, &mna, &mda, depth + 1);
        if (es < 0) return false;
        if (m.bitWidth > 0) {
            l.unitType = m.type;
            l.size = es;
            l.bitWidth = m.bitWidth;
        } else {
            l.size = es;
            if (m.arraySize() >= 0) l.size *= m.arraySize();
            long ea = std::max(1, m.alignment);
            if (m.alignmentExpr) {
                long cv;
                if (!evalConstInt(m.alignmentExpr.get(), cv)) return false;
                ea = std::max(ea, cv);
            }
            l.explicitAlign = std::max((int)ea, m.pointerLevel > 0 ? 1 : mda);
        }
        l.naturalAlign = mna;
        lm.push_back(l);
    }
    r = StructLayout::layout(lm, def->isUnion, def->isUnpacked, def->alignment,
                             startOffset, startAlign, startNatural);
    return true;
}

StructDefinition* Parser::aggregateOf(const std::string& type) {
    std::string t = type;
    for (int depth = 0; depth < 32; depth++) {
        for (const char* q : {"const ", "volatile "})
            for (size_t at; (at = t.find(q)) != std::string::npos; ) t.erase(at, std::strlen(q));
        if (t.rfind("struct ", 0) == 0 || t.rfind("union ", 0) == 0) {
            auto it = structs.find(t.substr(t.find(' ') + 1));
            return it == structs.end() ? nullptr : it->second;
        }
        auto td = typedefs.find(t);
        if (td == typedefs.end() || td->second.isFunctionPointer || td->second.pointerLevel ||
            !td->second.arrayDims.empty())
            return nullptr;
        t = td->second.baseType;
    }
    return nullptr;
}

const StructMember* Parser::findLayoutMember(StructDefinition* def, const std::string& name, int64_t& off, int depth) {
    StructLayout::Result r;
    if (!def || depth > 32 || !structLayoutOf(def, r)) return nullptr;
    for (size_t i = 0; i < def->members.size(); i++) {
        const StructMember& m = def->members[i];
        if (m.name == name && !m.isAnonymous) { off = r.placed[i].offset; return &m; }
    }
    for (size_t i = 0; i < def->members.size(); i++) {   // a member of an anonymous struct or union
        const StructMember& m = def->members[i];
        if (!m.isAnonymous) continue;
        int64_t sub = 0;
        if (const StructMember* f = findLayoutMember(aggregateOf(m.type), name, sub, depth + 1)) {
            off = r.placed[i].offset + sub;
            return f;
        }
    }
    if (!def->parentStruct.empty()) {   // inherited: at its offset in the parent
        auto it = structs.find(def->parentStruct);
        if (it != structs.end()) return findLayoutMember(it->second, name, off, depth + 1);
    }
    return nullptr;
}

// offsetof(T, m[i].n) in a constant expression (_Static_assert, an array
// size, an enum value, a bit-field width): &((T *)N)->m[i].n is N plus the
// offsets the declarations so far give (#639)
bool Parser::numericAddress(UnaryOperation& addr, int64_t& out) {
    struct Obj { int64_t at = 0; std::string type; int ptr = 0; std::vector<int> dims; };
    // what a pointer made of a number points to
    auto pointee = [&](Expression* e, Obj& o) -> bool {
        auto* c = dynamic_cast<CastExpression*>(e);
        auto* l = dynamic_cast<IntegerLiteral*>(e);
        if (c && c->pointerLevel > 0) {
            ConstValue v;
            if (!ConstEval::eval(c->expression.get(), *this, v) || !v.isInt()) return false;
            o.at = v.intValue(); o.type = c->targetType; o.ptr = c->pointerLevel - 1;
        } else if (l && l->castPointerLevel > 0) {
            o.at = l->value; o.type = l->castType; o.ptr = l->castPointerLevel - 1;
        } else {
            return false;
        }
        o.dims.clear();
        return true;
    };
    // an array typedef's dimensions on the object: typedef int row[4]; row m[2]
    auto flatten = [&](Obj& o) {
        for (int k = 0; k < 32 && o.ptr == 0; k++) {
            auto td = typedefs.find(o.type);
            if (td == typedefs.end() || td->second.isFunctionPointer || td->second.arrayDims.empty()) return;
            o.dims.insert(o.dims.end(), td->second.arrayDims.begin(), td->second.arrayDims.end());
            o.type = td->second.baseType;
            o.ptr = td->second.pointerLevel;
        }
    };
    std::function<bool(Expression*, Obj&, int)> lvalue = [&](Expression* e, Obj& o, int depth) -> bool {
        if (depth > 64) return false;
        if (auto* m = dynamic_cast<MemberAccess*>(e)) {
            if (m->isArrow ? !pointee(m->structExpr.get(), o) : !lvalue(m->structExpr.get(), o, depth + 1))
                return false;
            flatten(o);
            if (o.ptr || !o.dims.empty()) return false;
            int64_t off = 0;
            const StructMember* f = findLayoutMember(aggregateOf(o.type), m->memberName, off);
            if (!f || f->bitWidth > 0) return false;
            o.at += off; o.type = f->type; o.ptr = f->pointerLevel; o.dims = f->arrayDims;
            flatten(o);
            return true;
        }
        if (auto* a = dynamic_cast<ArrayAccess*>(e)) {
            ConstValue k;
            if (!lvalue(a->arrayExpr.get(), o, depth + 1) || o.dims.empty() ||
                !ConstEval::eval(a->indexExpr.get(), *this, k) || !k.isInt())
                return false;
            int64_t stride = typeByteSize(o.type, o.ptr);
            if (stride < 0) return false;
            for (size_t d = 1; d < o.dims.size(); d++) stride *= o.dims[d];
            o.at += k.intValue() * stride;
            o.dims.erase(o.dims.begin());
            return true;
        }
        if (auto* u = dynamic_cast<UnaryOperation*>(e); u && u->op == "*") {
            if (!pointee(u->operand.get(), o)) return false;
            flatten(o);
            return true;
        }
        return false;
    };
    Obj o;
    if (!lvalue(addr.operand.get(), o, 0)) return false;
    out = o.at;
    return true;
}

void Parser::recordVarSize(const std::string& name, const std::string& type, int ptrLevel, const std::vector<int>& dims) {
    varShapes_[name] = {type, ptrLevel, dims};
    int es = typeByteSize(type, ptrLevel);
    if (es > 0) {
        long n = es;
        for (int d : dims) n *= d;
        varByteSizes[name] = n;
    } else {
        varByteSizes.erase(name);
    }
}

void Parser::hideEnumConstant(const std::string& name) {
    hideTag(name, enumScopes_.empty());
    if (enumScopes_.empty()) return;   // file scope: a redeclaration
    if (auto c = constexprVals_.find(name); c != constexprVals_.end()) {
        constexprScopes_.back().push_back({name, c->second});
        constexprVals_.erase(c);
    }
    if (auto d = deprecated_.find(name); d != deprecated_.end()) {
        deprecatedScopes_.back().push_back({name, d->second});
        deprecated_.erase(d);
    }
    auto it = enumConstants.find(name);
    if (it == enumConstants.end()) return;
    enumScopes_.back().push_back({name, it->second});
    enumConstants.erase(it);
}

void Parser::setEnumConstant(const std::string& name, int value) {
    hideTag(name, enumScopes_.empty());
    if (!enumScopes_.empty()) {
        auto it = enumConstants.find(name);
        enumScopes_.back().push_back({name, it == enumConstants.end() ? std::nullopt : std::optional<int>(it->second)});
    }
    enumConstants[name] = value;
}

void Parser::dropInlineVarOnFunction(const std::string& file, int line, int col, const std::string& name) {
    if (!takePendingInlineVar()) return;
    std::cerr << formatDiagnostic(file, line, col, Severity::Warning,
        "__inline_var applies to a local variable or a parameter, not to the function '" + name + "' (ignored)") << std::endl;
}

bool Parser::takeDeclAttrs(const std::string& name, bool isFunction) {
    if (pendingDeprecated_) {
        if (!deprecatedScopes_.empty()) {
            auto it = deprecated_.find(name);
            deprecatedScopes_.back().push_back({name, it == deprecated_.end() ? std::nullopt
                                                                               : std::optional<std::string>(it->second)});
        }
        deprecated_[name] = *pendingDeprecated_;
    }
    if (pendingNodiscard_ && isFunction) nodiscardFns_[name] = *pendingNodiscard_;
    bool unused = pendingUnused_;
    clearDeclAttrs();
    return unused;
}

// [[a, b(x), gnu::c, cc45::d]] (C23 / C++11, #803): the tokens rewritten to
// [_Noreturn] __attribute__((a, b(x), c, d)), the names mapped to those
// cc45 knows (maybe_unused unused, nodiscard warn_unused_result, fallthrough
// dropped, unsequenced const, reproducible pure; gnu:: as GCC's, cc45::section
// and cc45::bank as __section / __bank); an unknown one (or of another vendor)
// warns and is dropped. [[ starts nothing else in C (a[[b]] is not an index).
// __budget(...) (#773): rewritten to __attribute__((budget(...))), so that it
// is taken wherever a function's attributes are; in front of a block, the
// block's (parseStatement)
void Parser::rewriteBudget() {
    auto& t = tokens;
    for (size_t i = 0; i + 1 < t.size(); i++) {
        if (t[i].type != TokenType::IDENTIFIER || t[i].value != "__budget" || t[i + 1].type != TokenType::OPEN_PAREN)
            continue;
        Token base = t[i];
        Token at = base; at.type = TokenType::ATTRIBUTE; at.value = "__attribute__";
        Token op = base; op.type = TokenType::OPEN_PAREN; op.value = "(";
        Token cp = base; cp.type = TokenType::CLOSE_PAREN; cp.value = ")";
        Token nm = base; nm.value = "budget";
        // the ) closing __budget( at depth 0
        size_t e = i + 2;
        int depth = 0;
        for (; e < t.size() && t[e].type != TokenType::END_OF_FILE; e++) {
            if (t[e].type == TokenType::OPEN_PAREN) depth++;
            else if (t[e].type == TokenType::CLOSE_PAREN && depth-- == 0) break;
        }
        if (e >= t.size() || t[e].type != TokenType::CLOSE_PAREN) return;   // (the parser reports the missing ')')
        t.insert(t.begin() + (long)e + 1, {cp, cp});
        t[i] = nm;
        t.insert(t.begin() + (long)i, {at, op, op});
        i += 3;
    }
}

// The limits of __budget(...) (#773), after "budget": (cycles = n, bytes = n,
// stack = n, zp = n, total_bytes = n, exact), each named; into pendingBudget_.
// exact is for cycles and bytes: stack, zp and total_bytes are always the most
void Parser::parseBudgetArgs() {
    const Token& start = tokens[pos - 1];
    auto err = [&](const Token& k, const std::string& m) {
        return std::runtime_error(formatDiagnostic(k.sourceFile, k.line, k.column, Severity::Error, m));
    };
    if (!pendingBudget_.file.empty() || pendingBudget_.set())
        throw err(start, "two __budget(...) on one declaration or block");
    BudgetSpec b;
    b.file = start.sourceFile;
    b.line = start.line;
    b.column = start.column;
    expect(TokenType::OPEN_PAREN, "Expected '(' after __budget");
    bool any = false;
    while (peek().type != TokenType::CLOSE_PAREN && peek().type != TokenType::END_OF_FILE) {
        const Token& k = peek();
        if (k.type != TokenType::IDENTIFIER)
            throw err(k, "__budget's limits are named: cycles = n, bytes = n, stack = n, zp = n, total_bytes = n, and exact");
        std::string name = advance().value;
        if (name == "exact") {
            if (b.exact) throw err(k, "__budget: 'exact' given twice");
            b.exact = true;
        } else if (name == "cycles" || name == "bytes" || name == "stack" || name == "zp" || name == "total_bytes") {
            long& v = name == "cycles" ? b.cycles : name == "bytes" ? b.bytes : name == "stack" ? b.stack
                    : name == "zp" ? b.zp : b.totalBytes;
            // (the base page's 256 bytes; the stack's 64 KB, 16-bit)
            long most = name == "zp" ? 256 : name == "stack" ? 0xFFFF : 0xFFFFFF;
            if (v > 0) throw err(k, "__budget: '" + name + "' given twice");
            expect(TokenType::EQUALS, "Expected '=' after '" + name + "' in __budget");
            const Token& vt = peek();
            auto e = parseConditional();
            long n;
            if (!evalConstInt(e.get(), n)) throw err(vt, "__budget: " + name + " = a constant expression");
            if (n <= 0 || n > most)
                throw err(vt, "__budget: " + name + " = 1 to " + std::to_string(most) + ", not " + std::to_string(n));
            v = n;
        } else {
            throw err(k, "__budget: unknown limit '" + name + "' (cycles = n, bytes = n, stack = n, zp = n, total_bytes = n, exact)");
        }
        any = true;
        if (!match(TokenType::COMMA)) break;
    }
    expect(TokenType::CLOSE_PAREN, "Expected ')' after __budget's limits");
    if (!any || !b.set())
        throw err(start, "__budget needs a limit: cycles = n, bytes = n, stack = n, zp = n or total_bytes = n");
    if (b.exact && b.cycles <= 0 && b.bytes <= 0)
        throw err(start, "__budget: exact pads to cycles = n and bytes = n; stack, zp and total_bytes are always the most");
    pendingBudget_ = b;
}

void Parser::rewriteStdAttributes() {
    auto& t = tokens;
    for (size_t i = 0; i + 1 < t.size(); i++) {
        if (t[i].type != TokenType::OPEN_SQUARE || t[i + 1].type != TokenType::OPEN_SQUARE) continue;
        // the closing ]] at depth 0
        size_t e = i + 2;
        int depth = 0;
        for (; e + 1 < t.size(); e++) {
            TokenType k = t[e].type;
            if (k == TokenType::END_OF_FILE) break;
            if (k == TokenType::OPEN_PAREN || k == TokenType::OPEN_SQUARE) depth++;
            else if (k == TokenType::CLOSE_PAREN) depth--;
            else if (k == TokenType::CLOSE_SQUARE) {
                if (depth == 0 && t[e + 1].type == TokenType::CLOSE_SQUARE) break;
                depth--;
            }
        }
        if (e + 1 >= t.size() || t[e].type != TokenType::CLOSE_SQUARE)
            throw std::runtime_error(formatDiagnostic(t[i].sourceFile, t[i].line, t[i].column, Severity::Error,
                "Expected ']]' to end the attribute list"));
        bool noreturn = false;
        std::vector<Token> attrs;   // the __attribute__ list's tokens
        size_t k = i + 2;
        while (k < e) {
            if (t[k].type == TokenType::COMMA) { k++; continue; }
            const Token& first = t[k];
            std::string vendor, name;
            // an attribute's name may be a keyword (const): its text
            name = t[k].value;
            k++;
            if (k < e && t[k].type == TokenType::SCOPE_RESOLUTION) {
                vendor = name;
                k++;
                name = k < e ? t[k].value : "";
                k++;
            }
            size_t argB = k, argE = k;   // the (...) after it
            if (k < e && t[k].type == TokenType::OPEN_PAREN) {
                int d = 0;
                for (; k < e; k++) {
                    if (t[k].type == TokenType::OPEN_PAREN) d++;
                    else if (t[k].type == TokenType::CLOSE_PAREN && --d == 0) { k++; break; }
                }
                argE = k;
            }
            auto strip = [](std::string s) {
                if (s.size() > 4 && s.compare(0, 2, "__") == 0 && s.compare(s.size() - 2, 2, "__") == 0)
                    s = s.substr(2, s.size() - 4);
                return s;
            };
            std::string v = strip(vendor), n = strip(name), mapped;
            if (v.empty()) {
                if (n == "noreturn" || n == "_Noreturn") { noreturn = true; continue; }
                if (n == "fallthrough") continue;
                if (n == "maybe_unused") mapped = "unused";
                else if (n == "nodiscard") mapped = "warn_unused_result";
                else if (n == "deprecated") mapped = "deprecated";
                else if (n == "unsequenced") mapped = "const";
                else if (n == "reproducible") mapped = "pure";
            } else if (v == "gnu") {
                mapped = n;
            } else if (v == "cc45") {
                mapped = n == "section" ? "cc45_section" : n == "bank" ? "cc45_bank" : n;
            }
            if (mapped.empty()) {
                std::cerr << formatDiagnostic(first.sourceFile, first.line, first.column, Severity::Warning,
                    "unknown attribute '" + (vendor.empty() ? name : vendor + "::" + name) + "' ignored") << "\n";
                continue;
            }
            if (!attrs.empty()) { Token c = first; c.type = TokenType::COMMA; c.value = ","; attrs.push_back(c); }
            Token a = first;
            a.type = mapped == "const" ? TokenType::CONST : TokenType::IDENTIFIER;
            a.value = mapped;
            attrs.push_back(a);
            for (size_t q = argB; q < argE; q++) attrs.push_back(t[q]);
        }
        std::vector<Token> out;
        Token base = t[i];
        if (noreturn) { Token nr = base; nr.type = TokenType::NORETURN; nr.value = "_Noreturn"; out.push_back(nr); }
        if (!attrs.empty()) {
            Token at = base; at.type = TokenType::ATTRIBUTE; at.value = "__attribute__"; out.push_back(at);
            Token op = base; op.type = TokenType::OPEN_PAREN; op.value = "("; out.push_back(op); out.push_back(op);
            out.insert(out.end(), attrs.begin(), attrs.end());
            Token cp = base; cp.type = TokenType::CLOSE_PAREN; cp.value = ")"; out.push_back(cp); out.push_back(cp);
        }
        t.erase(t.begin() + (long)i, t.begin() + (long)e + 2);
        t.insert(t.begin() + (long)i, out.begin(), out.end());
        i += out.size();
        if (i > 0) i--;   // (the loop's i++)
    }
}

void Parser::setConstexpr(const std::string& name, std::shared_ptr<Expression> value) {
    if (!constexprScopes_.empty()) {
        auto it = constexprVals_.find(name);
        constexprScopes_.back().push_back({name, it == constexprVals_.end() ? nullptr : it->second});
    }
    constexprVals_[name] = std::move(value);
}

// constexpr is a CONST token whose text is "constexpr" (the constructor's):
// one among the specifiers taken before the declaration's type
bool Parser::declIsConstexpr(size_t at, int& signSpec) const {
    bool found = false;
    signSpec = -1;
    for (size_t i = at; i-- > 0;) {
        TokenType t = tokens[i].type;
        if (t == TokenType::CONST) { if (tokens[i].value == "constexpr") found = true; continue; }
        if (t == TokenType::SIGNED && signSpec < 0) { signSpec = 1; continue; }
        if (t == TokenType::UNSIGNED && signSpec < 0) { signSpec = 0; continue; }
        if (t == TokenType::VOLATILE || t == TokenType::STATIC || t == TokenType::EXTERN || t == TokenType::REGISTER ||
            t == TokenType::AUTO || t == TokenType::RESTRICT || t == TokenType::INLINE || t == TokenType::ZP ||
            t == TokenType::SIGNED || t == TokenType::UNSIGNED || t == TokenType::INT || t == TokenType::CHAR ||
            t == TokenType::SHORT || t == TokenType::LONG || t == TokenType::STRIPED || t == TokenType::ABS)
            continue;
        break;
    }
    return found;
}

// constexpr T x = e; (#804): a const whose initializer is a constant
// expression; a scalar's value is kept for the constant expressions after it
// (array sizes, case labels, _Static_assert, enum values, initializers)
void Parser::registerConstexpr(VariableDeclaration& d, int signSpec) {
    d.isConst = true;
    const bool isSigned = signSpec == 1 ? true : signSpec == 0 ? false : d.isSigned;
    const bool plainUnsigned = signSpec < 0 && d.isPlainUnsigned;
    auto err = [&](const std::string& m) {
        throw std::runtime_error(formatDiagnostic(d.sourceFile, d.line, d.column, Severity::Error, m));
    };
    if (!d.initializer) err("constexpr variable '" + d.name + "' needs an initializer");
    const bool scalar = d.pointerLevel == 0 && d.arrayDims.empty() && d.type.rfind("struct ", 0) != 0 &&
                        d.type.rfind("union ", 0) != 0 && d.type != "void";
    if (!scalar) return;   // (an array's or struct's elements are not checked)
    ConstValue v;
    if (!ConstEval::eval(d.initializer.get(), *this, v))
        err("constexpr variable '" + d.name + "' initializer is not a constant expression");
    const bool isFloatT = ConstEval::isFloatType(d.type, 0);
    ConstValue cv;
    if (!isFloatT && ConstEval::cast(d.type, 0, isSigned, v, cv) && cv.isInt()) {
        // the value exactly as the type holds it (C23 6.7.2)
        bool exact = v.isFloat() ? (double)cv.intValue() == v.fvalue : cv.intValue() == v.intValue();
        if (!exact) {
            std::string val = v.isFloat() ? std::to_string(v.fvalue) : std::to_string(v.intValue());
            err("constexpr variable '" + d.name + "': " + val + " does not fit in its type '" +
                std::string(isSigned ? "signed " : plainUnsigned ? "" : "unsigned ") + d.type + "'" +
                (plainUnsigned && !v.isFloat() && v.intValue() < 0 ? " (plain integers are unsigned in cc45: declare it signed)" : ""));
        }
        auto lit = cv.toLiteral();
        lit->castType = d.type;
        lit->castIsSigned = isSigned;
        lit->sourceFile = d.sourceFile; lit->line = d.line; lit->column = d.column;
        setConstexpr(d.name, std::shared_ptr<Expression>(std::move(lit)));
    } else if (isFloatT) {
        auto f = std::make_unique<FloatLiteral>(v.asDouble());
        f->sourceFile = d.sourceFile; f->line = d.line; f->column = d.column;
        auto c = std::make_shared<CastExpression>(d.type, 0, isSigned, std::move(f));
        c->sourceFile = d.sourceFile; c->line = d.line; c->column = d.column;
        setConstexpr(d.name, c);
    }
}

Parser::EnumScope::~EnumScope() {
    p.localScopes_.pop_back();
    auto& tsaved = p.tagScopes_.back();
    for (auto it = tsaved.rbegin(); it != tsaved.rend(); ++it) p.tagTypes_[it->first] = it->second;
    p.tagScopes_.pop_back();
    auto& dsaved = p.deprecatedScopes_.back();
    for (auto it = dsaved.rbegin(); it != dsaved.rend(); ++it) {
        if (it->second) p.deprecated_[it->first] = *it->second;
        else p.deprecated_.erase(it->first);
    }
    p.deprecatedScopes_.pop_back();
    auto& csaved = p.constexprScopes_.back();
    for (auto it = csaved.rbegin(); it != csaved.rend(); ++it) {
        if (it->second) p.constexprVals_[it->first] = it->second;
        else p.constexprVals_.erase(it->first);
    }
    p.constexprScopes_.pop_back();
    auto& saved = p.enumScopes_.back();
    for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
        if (it->second) p.enumConstants[it->first] = *it->second;
        else p.enumConstants.erase(it->first);
    }
    p.enumScopes_.pop_back();
}

// An array dimension (#602): a constant below 0 is an error (C11 6.7.6.2: a
// size is greater than zero; "typedef char check[(cond) ? 1 : -1]" is the
// compile-time assert that relies on it), 0 a warning but for a struct's
// member (the old way of writing a flexible array member). Reported at the
// expression's last token.
bool Parser::evalArrayDim(Expression* e, long& out, bool member) {
    if (!evalConstInt(e, out)) return false;
    const Token& at = tokens[pos > 0 ? pos - 1 : 0];
    if (out < 0)
        throw std::runtime_error(formatDiagnostic(at.sourceFile, at.line, at.column, Severity::Error,
            "the size of an array is negative (" + std::to_string(out) + ")"));
    if (out == 0 && !member)
        std::cerr << formatDiagnostic(at.sourceFile, at.line, at.column, Severity::Warning,
            "the size of an array is 0") << "\n";
    return true;
}

bool Parser::evalConstInt(Expression* e, long& out) {
    ConstValue v;
    if (!ConstEval::eval(e, *this, v) || !v.isInt()) return false;
    out = (long)v.intValue();
    return true;
}

bool Parser::identifier(VariableReference& node, ConstValue& out) {
    auto it = enumConstants.find(node.name);
    if (it == enumConstants.end()) return false;
    out = ConstValue::ofInt(it->second);
    return true;
}

bool Parser::sizeOf(SizeofExpression& sz, int64_t& out) {
    if (sz.isType) {
        int s = typeByteSize(sz.typeName, sz.pointerLevel);
        if (s < 0) return false;
        int64_t n = s;
        for (int d : sz.arrayDims) n *= d;
        out = n;
        return true;
    }
    // sizeof "lit": its bytes and the terminator (L"...": 16-bit each), as
    // IRBuilder sizes it -- an integer constant expression anywhere (#749)
    if (auto* str = dynamic_cast<StringLiteral*>(sz.expression.get())) {
        out = (int64_t)(str->value.size() + 1) * (str->isWide ? 2 : 1);
        return true;
    }
    if (auto* v = dynamic_cast<VariableReference*>(sz.expression.get())) {
        auto it = varByteSizes.find(v->name);
        if (it == varByteSizes.end()) return false;
        out = it->second;
        return true;
    }
    // sizeof x[i][j] / sizeof *p: each subscript or * drops an array
    // dimension, then a pointer level
    Expression* x = sz.expression.get();
    int depth = 0;
    for (;;) {
        if (auto* aa = dynamic_cast<ArrayAccess*>(x)) { x = aa->arrayExpr.get(); depth++; continue; }
        if (auto* un = dynamic_cast<UnaryOperation*>(x); un && un->op == "*") { x = un->operand.get(); depth++; continue; }
        break;
    }
    auto* v = dynamic_cast<VariableReference*>(x);
    if (!v || !depth) return false;
    auto it = varShapes_.find(v->name);
    if (it == varShapes_.end()) return false;
    const VarShape& sh = it->second;
    int ptr = sh.ptrLevel;
    size_t dimsLeft = sh.dims.size();
    for (int k = 0; k < depth; k++) {
        if (dimsLeft) dimsLeft--;
        else if (ptr > 0) ptr--;
        else return false;
    }
    int es = typeByteSize(sh.type, ptr);
    if (es < 0) return false;
    int64_t n = es;
    for (size_t k = sh.dims.size() - dimsLeft; k < sh.dims.size(); k++) n *= sh.dims[k];
    out = n;
    return true;
}

// _Alignof(type): 1 (cc45 packs everything) unless the type is declared
// aligned (_Alignas / aligned(N)); an expression's is IRBuilder's to say
bool Parser::alignOf(AlignofExpression& node, int64_t& out) {
    if (node.expression) return false;
    int na = 1, da = 1;
    if (typeByteSize(node.typeName, node.pointerLevel, &na, &da) < 0) return false;
    out = node.pointerLevel ? 1 : std::max(1, da);
    return true;
}

size_t Parser::enumHeadEnd(size_t look) const {
    auto at = [&](size_t k) { return k < tokens.size() ? tokens[k].type : TokenType::END_OF_FILE; };
    if ((at(look) == TokenType::IDENTIFIER && tokens[look].value == "class") || at(look) == TokenType::STRUCT) {
        if (at(look + 1) != TokenType::IDENTIFIER) return 0;
        look++;
    }
    if (at(look) == TokenType::IDENTIFIER) look++;
    if (at(look) == TokenType::COLON) {
        // an underlying type (not a bit-field's width: enum E : 3)
        if (!isTypeStartAt(look + 1)) return 0;
        look++;
        while (at(look) != TokenType::OPEN_BRACE && at(look) != TokenType::SEMICOLON && at(look) != TokenType::END_OF_FILE &&
               (isTypeStartAt(look) || at(look) == TokenType::INT || at(look) == TokenType::CHAR)) look++;
    }
    return at(look) == TokenType::OPEN_BRACE || at(look) == TokenType::SEMICOLON ? look : 0;
}

std::unique_ptr<EnumDefinition> Parser::parseEnumDefinition() {
    const Token& startToken = tokens[pos-1]; // 'enum'
    std::string name;
    // enum class E / enum struct E (#812): its enumerators are E::A only, and
    // it converts to an integer only by a cast
    bool scoped = false;
    if (((peek().type == TokenType::IDENTIFIER && peek().value == "class") || peek().type == TokenType::STRUCT) &&
        pos + 1 < tokens.size() && tokens[pos + 1].type == TokenType::IDENTIFIER) {
        advance();
        scoped = true;
    }
    if (peek().type == TokenType::IDENTIFIER) {
        name = advance().value;
        enumNames.insert(name);
        declareTag(name, "enum " + name);
    }
    // : type, the underlying type (C23; C++ for enum class): the enum's size
    // and signedness (int when not given)
    TypeSystem::EnumInfo info;
    bool hasUnderlying = false;
    if (peek().type == TokenType::COLON && isTypeStartAt(pos + 1)) {
        const Token& ct = advance();
        TypeSpec u = parseTypeSpecifier();
        std::string un = u.name;
        bool integral = u.pointerLevel == 0 && u.arrayDims.empty() &&
                        (un == "char" || un == "int" || un == "long" || un == "_Bool" || un.rfind("enum ", 0) == 0);
        if (!integral)
            throw std::runtime_error(formatDiagnostic(ct.sourceFile, ct.line, ct.column, Severity::Error,
                "an enum's underlying type must be an integer type ('" + un + (u.pointerLevel ? " *" : "") + "' given)"));
        info.size = un == "char" || un == "_Bool" ? 1 : un == "long" ? 4 :
                    un.rfind("enum ", 0) == 0 ? TypeSystem::enumInfo(un).size : 2;
        info.isSigned = u.isSigned;
        hasUnderlying = true;
    }
    if (scoped && name.empty())
        throw std::runtime_error(formatDiagnostic(startToken.sourceFile, startToken.line, startToken.column,
            Severity::Error, "an enum class needs a name"));
    info.scoped = scoped;
    if (!name.empty() && (scoped || hasUnderlying)) {
        auto prev = TypeSystem::enums().find(name);
        if (prev != TypeSystem::enums().end() &&
            (prev->second.scoped != info.scoped || prev->second.size != info.size || prev->second.isSigned != info.isSigned))
            throw std::runtime_error(formatDiagnostic(startToken.sourceFile, startToken.line, startToken.column,
                Severity::Error, "enum '" + name + "' declared again differently (enum class or underlying type)"));
        TypeSystem::enums()[name] = info;
    } else if (!name.empty()) {
        auto prev = TypeSystem::enums().find(name);
        // enum E { ... } after enum class E; / enum E : char; keeps what that said
        if (prev != TypeSystem::enums().end()) { scoped = prev->second.scoped; info = prev->second; }
    }

    if (match(TokenType::OPEN_BRACE)) {
        auto def = setPos(std::make_unique<EnumDefinition>(name), startToken);
        int currentValue = 0;
        // an enum class's enumerators are named unqualified only in its own body
        std::vector<std::pair<std::string, std::optional<int>>> shadowed;
        while (peek().type != TokenType::CLOSE_BRACE && peek().type != TokenType::END_OF_FILE) {
            std::string enumName = expect(TokenType::IDENTIFIER, "Expected enumerator name").value;
            if (match(TokenType::EQUALS)) {
                auto valExpr = parseConditional();
                long cv;
                if (!evalConstInt(valExpr.get(), cv))
                    throw std::runtime_error("Expected an integer constant expression for enum value '" + enumName + "'");
                currentValue = (int)cv;
            }
            if (scoped) {
                auto it = enumConstants.find(enumName);
                shadowed.push_back({enumName, it == enumConstants.end() ? std::nullopt : std::optional<int>(it->second)});
                enumConstants[enumName] = currentValue;
            } else {
                setEnumConstant(enumName, currentValue);
                if (hasUnderlying) enumConstTypes_[enumName] = {"enum " + name, info.isSigned};
                else enumConstTypes_.erase(enumName);
            }
            if (!name.empty()) scopedEnumConstants_[name + "::" + enumName] = currentValue;
            def->enumerators.push_back({enumName, currentValue});
            currentValue++;
            if (!match(TokenType::COMMA)) break;
        }
        expect(TokenType::CLOSE_BRACE, "Expected '}' after enum members");
        for (auto it = shadowed.rbegin(); it != shadowed.rend(); ++it) {
            if (it->second) enumConstants[it->first] = *it->second;
            else enumConstants.erase(it->first);
        }
        return def;
    }
    return setPos(std::make_unique<EnumDefinition>(name), startToken);
}

// At tokens[look]: T (* [qualifiers] name (params)) (sig), the declarator of
// a function returning a function pointer (#752), not T (*name)(sig), a
// function pointer variable
static bool returnsFuncPtrDeclarator(const std::vector<Token>& tokens, size_t look) {
    if (look + 3 >= tokens.size() || tokens[look].type != TokenType::OPEN_PAREN ||
        tokens[look + 1].type != TokenType::STAR) return false;
    size_t q = look + 2;
    while (q < tokens.size() && (tokens[q].type == TokenType::CONST || tokens[q].type == TokenType::VOLATILE ||
                                 tokens[q].type == TokenType::RESTRICT)) q++;
    if (q + 1 >= tokens.size() || tokens[q].type != TokenType::IDENTIFIER ||
        tokens[q + 1].type != TokenType::OPEN_PAREN) return false;
    size_t r = q + 2;
    int depth = 1;
    while (r < tokens.size() && depth > 0) {
        if (tokens[r].type == TokenType::OPEN_PAREN) depth++;
        else if (tokens[r].type == TokenType::CLOSE_PAREN) depth--;
        r++;
    }
    return r + 1 < tokens.size() && tokens[r].type == TokenType::CLOSE_PAREN &&
           tokens[r + 1].type == TokenType::OPEN_PAREN;
}

bool Parser::isFunctionDeclaration() {
    size_t look = pos;
    // Skip common leading keywords/qualifiers
    while (look < tokens.size()) {
        TokenType t = tokens[look].type;
        if (t == TokenType::STATIC || t == TokenType::INLINE || t == TokenType::VOLATILE ||
            t == TokenType::CONST || t == TokenType::EXTERN || t == TokenType::NORETURN ||
            t == TokenType::FASTCALL || t == TokenType::INTERRUPT || t == TokenType::NAKED ||
            t == TokenType::REGPARM || t == TokenType::RESTRICT || t == TokenType::AUTO ||
            t == TokenType::REGISTER || t == TokenType::EXTENSION || t == TokenType::STRIPED) {
            look++;
        } else if (t == TokenType::ATTRIBUTE) {
            look++;
            if (look < tokens.size() && tokens[look].type == TokenType::OPEN_PAREN) {
                look++;
                int parens = 1;
                while (look < tokens.size() && parens > 0) {
                    if (tokens[look].type == TokenType::OPEN_PAREN) parens++;
                    else if (tokens[look].type == TokenType::CLOSE_PAREN) parens--;
                    look++;
                }
            }
        } else break;
    }

    // signed / unsigned before the type (unsigned char f(), or unsigned f()
    // with an implicit int)
    bool sawSign = false;
    while (look < tokens.size() && (tokens[look].type == TokenType::SIGNED || tokens[look].type == TokenType::UNSIGNED)) {
        sawSign = true;
        look++;
    }
    if (look >= tokens.size()) return false;
    TokenType t = tokens[look].type;
    if (sawSign && t == TokenType::IDENTIFIER && !isTypedef(tokens[look].value))
        return look + 1 < tokens.size() && tokens[look + 1].type == TokenType::OPEN_PAREN;
    if (t == TokenType::INT || t == TokenType::CHAR || t == TokenType::LONG ||
        t == TokenType::SHORT || t == TokenType::VOID || t == TokenType::BOOL ||
        t == TokenType::FLOAT || t == TokenType::DOUBLE || t == TokenType::COMPLEX || t == TokenType::INT_N || t == TokenType::UINT_N ||
        t == TokenType::STRUCT || t == TokenType::UNION || t == TokenType::ENUM ||
        (t == TokenType::IDENTIFIER && isTypedef(tokens[look].value))) {

        look++;
        // Skip _Complex base type (float, double, int, long double)
        if (t == TokenType::COMPLEX && look < tokens.size()) {
            TokenType ct = tokens[look].type;
            if (ct == TokenType::FLOAT || ct == TokenType::DOUBLE || ct == TokenType::INT ||
                ct == TokenType::LONG || ct == TokenType::SHORT || ct == TokenType::UNSIGNED ||
                ct == TokenType::SIGNED) {
                look++;
                // long double after _Complex
                if (ct == TokenType::LONG && look < tokens.size() && tokens[look].type == TokenType::DOUBLE) look++;
            }
        }
        // Skip __int(N) / __uint(N) parameter
        if ((t == TokenType::INT_N || t == TokenType::UINT_N) && look < tokens.size()) {
            if (tokens[look].type == TokenType::OPEN_PAREN) {
                look++; // (
                if (look < tokens.size()) look++; // N
                if (look < tokens.size() && tokens[look].type == TokenType::CLOSE_PAREN) look++; // )
            }
        }
        // Skip struct/union/enum name
        if (t == TokenType::STRUCT || t == TokenType::UNION || t == TokenType::ENUM) {
            if (look < tokens.size() && tokens[look].type == TokenType::IDENTIFIER) look++;
        }
        
        // Skip any pointers, qualifiers, and attributes interleaved (and the
        // rest of a multi-word type: unsigned long int, long long, long double)
        while (look < tokens.size()) {
            if (tokens[look].type == TokenType::STAR || tokens[look].type == TokenType::FASTCALL ||
                ((tokens[look].type == TokenType::FAR || tokens[look].type == TokenType::NEAR) &&
                 tokens[look - 1].type == TokenType::STAR)) {   // (T * __far *p, #990)
                look++;
            } else if (t != TokenType::IDENTIFIER && t != TokenType::STRUCT && t != TokenType::UNION &&
                       t != TokenType::ENUM &&
                       (tokens[look].type == TokenType::INT || tokens[look].type == TokenType::LONG ||
                        tokens[look].type == TokenType::SHORT || tokens[look].type == TokenType::CHAR ||
                        tokens[look].type == TokenType::DOUBLE || tokens[look].type == TokenType::SIGNED ||
                        tokens[look].type == TokenType::UNSIGNED)) {
                look++;
            } else if (tokens[look].type == TokenType::CONST || tokens[look].type == TokenType::VOLATILE ||
                       tokens[look].type == TokenType::RESTRICT || tokens[look].type == TokenType::EXTENSION) {
                look++;
            } else if (tokens[look].type == TokenType::ATTRIBUTE) {
                look++;
                if (look < tokens.size() && tokens[look].type == TokenType::OPEN_PAREN) {
                    look++;
                    int parens = 1;
                    while (look < tokens.size() && parens > 0) {
                        if (tokens[look].type == TokenType::OPEN_PAREN) parens++;
                        else if (tokens[look].type == TokenType::CLOSE_PAREN) parens--;
                        look++;
                    }
                }
            } else break;
        }
        
        // T (*f(params))(sig): a function returning a function pointer (#752)
        if (returnsFuncPtrDeclarator(tokens, look)) return true;
        unparenName(look);   // void (f)(int)
        // Check for identifier followed by (
        if (look + 1 < tokens.size() && tokens[look].type == TokenType::IDENTIFIER &&
            tokens[look+1].type == TokenType::OPEN_PAREN) {
            return true;
        }
        // Check for operator overloading: operator+ ( , operator== ( , etc.
        if (look + 2 < tokens.size() && tokens[look].type == TokenType::IDENTIFIER &&
            tokens[look].value == "operator" && tokens[look+2].type == TokenType::OPEN_PAREN) {
            return true;
        }
        // Unary operators: operator++, operator-- (two-char tokens + paren)
        if (look + 2 < tokens.size() && tokens[look].type == TokenType::IDENTIFIER &&
            tokens[look].value == "operator") {
            // Skip the operator symbol(s) and check for (
            size_t opLook = look + 1;
            // Skip one or two operator tokens (++, --, etc.)
            if (opLook < tokens.size() && tokens[opLook].type != TokenType::OPEN_PAREN) opLook++;
            if (opLook < tokens.size() && tokens[opLook].type != TokenType::OPEN_PAREN) opLook++;
            if (opLook < tokens.size() && tokens[opLook].type == TokenType::OPEN_PAREN) return true;
        }
    }
    return false;
}

