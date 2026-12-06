#include <algorithm>
#include <cstdio>
#include "Lexer.hpp"
#include "DigitSeparator.hpp"
#include <cctype>
#include <map>
#include <cstdint>
#include <iostream>
#include <stdexcept>

Lexer::Lexer(const std::string& source) : source(source), pos(0), line(1), column(1), absLine(1), sourceFile("") {
    // Initialize with the main file context
    FileContext mainContext;
    mainContext.filename = "";  // (set by the caller)
    mainContext.lineOffset = 1;
    mainContext.startAbsLine = 1;
    fileContextStack.push(mainContext);
}

std::vector<Token> Lexer::tokenize() {
    std::vector<Token> tokens;
    while (true) {
        skipWhitespace();
        Token token = nextToken();
        // asm(".encoding X") (#pragma encoding X) also sets the encoding of
        // the character constants that follow
        if (token.type == TokenType::STRING_LITERAL && token.value.rfind(".encoding ", 0) == 0 &&
            tokens.size() >= 2 && tokens.back().type == TokenType::OPEN_PAREN &&
            tokens[tokens.size() - 2].type == TokenType::ASM) {
            std::string enc = token.value.substr(10);
            if (enc == "petscii") charEncoding_ = 0;
            else if (enc == "ascii") charEncoding_ = 1;
            else if (enc == "screencode") charEncoding_ = 2;
        }
        tokens.push_back(token);
        if (token.type == TokenType::END_OF_FILE) {
            break;
        }
    }
    return tokens;
}

char Lexer::peek() const {
    if (pos >= source.length()) return '\0';
    return source[pos];
}

char Lexer::peekNext() const {
    if (pos + 1 >= source.length()) return '\0';
    return source[pos + 1];
}

char Lexer::get() {
    if (pos >= source.length()) return '\0';
    char c = source[pos++];
    if (c == '\n') {
        line++;
        column = 1;
    } else {
        column++;
    }
    return c;
}

void Lexer::skipWhitespace() {
    while (true) {
        if (std::isspace(peek())) {
            char c = get();
            if (c == '\n') absLine++;
        } else if (peek() == '/' && pos + 1 < source.length() && source[pos + 1] == '/') {
            // Single-line comment
            while (peek() != '\n' && peek() != '\0') {
                get();
            }
        } else if (peek() == '/' && pos + 1 < source.length() && source[pos + 1] == '*') {
            // Multi-line comment
            get(); // skip /
            get(); // skip *
            while (peek() != '\0' && !(peek() == '*' && pos + 1 < source.length() && source[pos + 1] == '/')) {
                char c = get();
                if (c == '\n') absLine++;
            }
            if (peek() == '*') {
                get(); // skip *
                get(); // skip /
            }
        } else if (peek() == '#' && pos + 5 < source.length() && source.substr(pos, 5) == "#line") {
            // #line N "file" — preprocessor line directive
            pos += 5; column += 5; // skip "#line"
            while (pos < source.length() && source[pos] == ' ') { pos++; column++; }
            // Parse line number
            int newLine = 0;
            while (pos < source.length() && std::isdigit(source[pos])) {
                newLine = newLine * 10 + (source[pos] - '0');
                pos++; column++;
            }
            // Parse filename (optional)
            std::string newFile = sourceFile;
            while (pos < source.length() && source[pos] == ' ') { pos++; column++; }
            if (pos < source.length() && source[pos] == '"') {
                pos++; column++; // skip opening quote
                newFile.clear();
                while (pos < source.length() && source[pos] != '"') {
                    newFile += source[pos++];
                    column++;
                }
                if (pos < source.length()) { pos++; column++; } // skip closing quote
            }
            // Skip rest of directive
            while (pos < source.length() && source[pos] != '\n') { pos++; column++; }

            // Record this file context mapping
            if (newLine > 0) {
                FileContext ctx;
                ctx.filename = newFile;
                ctx.lineOffset = newLine;
                ctx.startAbsLine = absLine;
                lineToFileMap[absLine] = ctx;

                handleLineDirective(newLine, newFile);
            }
        } else {
            break;
        }
    }
}

Token Lexer::nextToken() {
    char c = peek();
    if (c == '\0') {
        return {TokenType::END_OF_FILE, "", line, column, sourceFile};
    }

    if (std::isalpha(c) || c == '_') {
        return lexIdentifierOrKeyword();
    }

    // a number, or a floating constant without digits before its point (.5, .5e3)
    if (std::isdigit(c) || (c == '.' && std::isdigit((unsigned char)peekNext()))) {
        return lexNumber();
    }

    if (c == '@' && (peekNext() == '"' || peekNext() == '\'')) {
        get(); // consume '@'
        if (peek() == '"') return lexString(true);
        Token t = lexChar(true);
        if (t.charConst) t.strEncoding = 1;
        return t;
    }

    if (c == '"') {
        return lexString(false);
    }

    if (c == '\'') {
        return lexChar(charEncoding_ == 1, charEncoding_ == 2);
    }

    int startLine = line;
    int startCol = column;
    get();

    switch (c) {
        case '(': return {TokenType::OPEN_PAREN, "(", startLine, startCol, sourceFile};
        case ')': return {TokenType::CLOSE_PAREN, ")", startLine, startCol, sourceFile};
        case '{': return {TokenType::OPEN_BRACE, "{", startLine, startCol, sourceFile};
        case '}': return {TokenType::CLOSE_BRACE, "}", startLine, startCol, sourceFile};
        case '[': return {TokenType::OPEN_SQUARE, "[", startLine, startCol, sourceFile};
        case ']': return {TokenType::CLOSE_SQUARE, "]", startLine, startCol, sourceFile};
        case ';': return {TokenType::SEMICOLON, ";", startLine, startCol, sourceFile};
        case ':':
            if (peek() == ':') { get(); return {TokenType::SCOPE_RESOLUTION, "::", startLine, startCol, sourceFile}; }
            return {TokenType::COLON, ":", startLine, startCol, sourceFile};
        case '?': return {TokenType::QUESTION_MARK, "?", startLine, startCol, sourceFile};
        case ',': return {TokenType::COMMA, ",", startLine, startCol, sourceFile};
        case '.':
            if (peek() == '.' && pos + 1 < source.length() && source[pos + 1] == '.') {
                get(); get(); return {TokenType::ELLIPSIS, "...", startLine, startCol, sourceFile};
            }
            return {TokenType::DOT, ".", startLine, startCol, sourceFile};
        case '=': 
            if (peek() == '=') { get(); return {TokenType::EQUALS_EQUALS, "==", startLine, startCol, sourceFile}; }
            return {TokenType::EQUALS, "=", startLine, startCol, sourceFile};
        case '+': 
            if (peek() == '+') { get(); return {TokenType::PLUS_PLUS, "++", startLine, startCol, sourceFile}; }
            if (peek() == '=') { get(); return {TokenType::PLUS_EQUALS, "+=", startLine, startCol, sourceFile}; }
            return {TokenType::PLUS, "+", startLine, startCol, sourceFile};
        case '-': 
            if (peek() == '>') { get(); return {TokenType::ARROW, "->", startLine, startCol, sourceFile}; }
            if (peek() == '-') { get(); return {TokenType::MINUS_MINUS, "--", startLine, startCol, sourceFile}; }
            if (peek() == '=') { get(); return {TokenType::MINUS_EQUALS, "-=", startLine, startCol, sourceFile}; }
            return {TokenType::MINUS, "-", startLine, startCol, sourceFile};
        case '*':
            if (peek() == '=') { get(); return {TokenType::STAR_EQUALS, "*=", startLine, startCol, sourceFile}; }
            return {TokenType::STAR, "*", startLine, startCol, sourceFile};
        case '/':
            if (peek() == '=') { get(); return {TokenType::SLASH_EQUALS, "/=", startLine, startCol, sourceFile}; }
            return {TokenType::SLASH, "/", startLine, startCol, sourceFile};
        case '%':
            if (peek() == '=') { get(); return {TokenType::PERCENT_EQUALS, "%=", startLine, startCol, sourceFile}; }
            return {TokenType::PERCENT, "%", startLine, startCol, sourceFile};
        case '<':
            if (peek() == '=') { get(); return {TokenType::LESS_EQUAL, "<=", startLine, startCol, sourceFile}; }
            if (peek() == '<') {
                get();
                if (peek() == '=') { get(); return {TokenType::LSHIFT_EQUALS, "<<=", startLine, startCol, sourceFile}; }
                return {TokenType::LSHIFT, "<<", startLine, startCol, sourceFile};
            }
            return {TokenType::LESS_THAN, "<", startLine, startCol, sourceFile};
        case '>':
            if (peek() == '=') { get(); return {TokenType::GREATER_EQUAL, ">=", startLine, startCol, sourceFile}; }
            if (peek() == '>') {
                get();
                if (peek() == '=') { get(); return {TokenType::RSHIFT_EQUALS, ">>=", startLine, startCol, sourceFile}; }
                return {TokenType::RSHIFT, ">>", startLine, startCol, sourceFile};
            }
            return {TokenType::GREATER_THAN, ">", startLine, startCol, sourceFile};
        case '!':
            if (peek() == '=') { get(); return {TokenType::NOT_EQUALS, "!=", startLine, startCol, sourceFile}; }
            return {TokenType::BANG, "!", startLine, startCol, sourceFile};
        case '&':
            if (peek() == '&') { get(); return {TokenType::AND, "&&", startLine, startCol, sourceFile}; }
            if (peek() == '=') { get(); return {TokenType::AMPERSAND_EQUALS, "&=", startLine, startCol, sourceFile}; }
            return {TokenType::AMPERSAND, "&", startLine, startCol, sourceFile};
        case '|':
            if (peek() == '|') { get(); return {TokenType::OR, "||", startLine, startCol, sourceFile}; }
            if (peek() == '=') { get(); return {TokenType::PIPE_EQUALS, "|=", startLine, startCol, sourceFile}; }
            return {TokenType::PIPE, "|", startLine, startCol, sourceFile};
        case '^':
            if (peek() == '=') { get(); return {TokenType::CARET_EQUALS, "^=", startLine, startCol, sourceFile}; }
            return {TokenType::CARET, "^", startLine, startCol, sourceFile};
        case '~': return {TokenType::TILDE, "~", startLine, startCol, sourceFile};
        default: return {TokenType::UNKNOWN, std::string(1, c), startLine, startCol, sourceFile};
    }
}

Token Lexer::lexIdentifierOrKeyword() {
    int startLine = line;
    int startCol = column;
    std::string value;
    while (std::isalnum(peek()) || peek() == '_') {
        value += get();
    }

    static const std::map<std::string, TokenType> keywords = {
        {"int", TokenType::INT},
        {"char", TokenType::CHAR},
        {"auto", TokenType::AUTO},
        {"unsigned", TokenType::UNSIGNED},
        {"signed", TokenType::SIGNED},
        {"return", TokenType::RETURN},
        {"void", TokenType::VOID},
        {"const", TokenType::CONST},
        {"if", TokenType::IF},
        {"else", TokenType::ELSE},
        {"while", TokenType::WHILE},
        {"for", TokenType::FOR},
        {"do", TokenType::DO},
        {"asm", TokenType::ASM},
        {"__asm__", TokenType::ASM},
        {"struct", TokenType::STRUCT},
        {"union", TokenType::UNION},
        {"volatile", TokenType::VOLATILE},
        {"_Static_assert", TokenType::STATIC_ASSERT},
        {"static_assert", TokenType::STATIC_ASSERT},     // (C23)
        {"true", TokenType::TRUE_KW},                    // (C23)
        {"false", TokenType::FALSE_KW},
        {"nullptr", TokenType::NULLPTR},
        {"_Alignas", TokenType::ALIGNAS},
        {"_Alignof", TokenType::ALIGNOF},
        {"__alignof__", TokenType::ALIGNOF},
        {"__alignof", TokenType::ALIGNOF},
        {"_Noreturn", TokenType::NORETURN},
        {"__attribute__", TokenType::ATTRIBUTE},
        {"__attribute", TokenType::ATTRIBUTE},
        // character encodings (#778): qualifiers, taken where attributes are
        {"__petscii", TokenType::ATTRIBUTE},
        {"__ascii", TokenType::ATTRIBUTE},
        {"__screen", TokenType::ATTRIBUTE},
        {"__extension__", TokenType::EXTENSION},
        {"typeof", TokenType::TYPEOF},
        {"__typeof__", TokenType::TYPEOF},
        {"__typeof", TokenType::TYPEOF},
        {"break", TokenType::BREAK},
        {"continue", TokenType::CONTINUE},
        {"switch", TokenType::SWITCH},
        {"case", TokenType::CASE},
        {"default", TokenType::DEFAULT},
        {"goto", TokenType::GOTO},
        {"sizeof", TokenType::SIZEOF},
        {"_Generic", TokenType::GENERIC},
        {"typedef", TokenType::TYPEDEF},
        {"enum", TokenType::ENUM},
        {"extern", TokenType::EXTERN},
        {"static", TokenType::STATIC},
        {"_Bool", TokenType::BOOL},
        {"bool", TokenType::BOOL},                       // (C23)
        {"restrict", TokenType::RESTRICT},
        {"__restrict", TokenType::RESTRICT},
        {"__restrict__", TokenType::RESTRICT},
        {"short", TokenType::SHORT},
        {"long", TokenType::LONG},
        {"register", TokenType::REGISTER},
        {"inline", TokenType::INLINE},
        {"__inline", TokenType::INLINE},
        {"__inline__", TokenType::INLINE},
        {"__fastcall__", TokenType::FASTCALL},
        {"__interrupt", TokenType::INTERRUPT},
        {"__interrupt__", TokenType::INTERRUPT},
        {"__naked", TokenType::NAKED},
        {"__naked__", TokenType::NAKED},
        {"__unpacked", TokenType::UNPACKED},
        {"__unpacked__", TokenType::UNPACKED},
        {"__striped", TokenType::STRIPED},
        {"__striped__", TokenType::STRIPED},
        {"__zp", TokenType::ZP},
        {"__abs", TokenType::ABS},
        {"__far", TokenType::FAR},
        {"__near", TokenType::NEAR},
        {"repeat", TokenType::REPEAT},
        {"float", TokenType::FLOAT},
        {"double", TokenType::DOUBLE},
        {"__regparm", TokenType::REGPARM},
        {"__regparm__", TokenType::REGPARM},
        {"_Complex", TokenType::COMPLEX},
        {"__complex__", TokenType::COMPLEX},
        {"__real__", TokenType::REAL_PART},
        {"__imag__", TokenType::IMAG_PART},
        };

    auto it = keywords.find(value);
    if (it != keywords.end()) {
        return {it->second, value, startLine, startCol, sourceFile};
    }

    // __escape "...": the string literal that follows stays resident under
    // #pragma cc45 noescape_strings (its address leaves the overlay)
    if (value == "__escape") {
        skipWhitespace();
        Token t = nextToken();
        if (t.type != TokenType::STRING_LITERAL && t.type != TokenType::ASCII_STRING_LITERAL)
            throw std::runtime_error(sourceFile + ":" + std::to_string(startLine) + ": __escape must be followed by a string literal");
        t.escaped = true;
        t.line = startLine;
        t.column = startCol;
        return t;
    }

    // Encoding prefix touching the quote (as in ca45 and basic45): p"..." /
    // p'x' PETSCII, s"..." / s'x' screen codes, a"..." / a'x' ASCII (as @).
    // It overrides #pragma encoding for that literal. With a space between
    // (p "x") p is an identifier.
    if ((value == "p" || value == "s" || value == "a") && (peek() == '\'' || peek() == '"')) {
        bool ascii = value == "a", screen = value == "s";
        Token t = peek() == '"' ? lexString(ascii) : lexChar(ascii, screen);
        if (t.type == TokenType::STRING_LITERAL) t.strEncoding = screen ? 2 : 0;
        else if (t.charConst) t.strEncoding = ascii ? 1 : screen ? 2 : 0;   // (its type's encoding, #778)
        t.line = startLine;
        t.column = startCol;
        return t;
    }

    // Wide char/string prefix: L'x' or L"str" → downgrade to regular char/string
    if (value == "L" && (peek() == '\'' || peek() == '"')) {
        if (peek() == '"') { Token t = lexString(false); t.wide = true; return t; }
        else return lexCharValue(charEncoding_ == 1, charEncoding_ == 2);   // (a wchar_t: not signed as a char)
    }

    return {TokenType::IDENTIFIER, value, startLine, startCol, sourceFile};
}

Token Lexer::lexNumber() {
    int startLine = line;
    int startCol = column;
    auto fail = [&](const std::string& why) {
        throw std::runtime_error(sourceFile + ":" + std::to_string(startLine) + ":" + std::to_string(startCol) + ": error: " + why);
    };
    // Digit separators (1'000, 0xD0'20; #802): the literal as written is
    // checked first, then a ' between two digits is skipped as it is read
    {
        size_t e = pos;
        auto inNum = [&](size_t k) {
            char c = source[k];
            if (std::isalnum((unsigned char)c) || c == '_' || c == '\'') return true;
            if (c == '.') return !(k + 1 < source.size() && source[k + 1] == '.');   // (not a case range's ...)
            return (c == '+' || c == '-') && k > pos && std::strchr("eEpP", source[k - 1]) &&
                   !(source[pos] == '0' && pos + 1 < source.size() && (source[pos + 1] == 'x' || source[pos + 1] == 'X') &&
                     (source[k - 1] == 'e' || source[k - 1] == 'E'));
        };
        while (e < source.size() && inNum(e)) e++;
        std::string lit = source.substr(pos, e - pos);
        if (lit.find('\'') != std::string::npos) {
            std::string err = digitsep::error(lit);
            if (!err.empty()) fail(err + " in '" + lit + "'");
        }
    }
    // digits accepted by isd (a ' between two of them skipped) onto out
    auto digits = [&](std::string& out, int (*isd)(int)) {
        for (;;) {
            if (isd((unsigned char)peek())) out += get();
            else if (peek() == '\'' && !out.empty() && isd((unsigned char)out.back()) &&
                     pos + 1 < source.size() && isd((unsigned char)source[pos + 1])) get();
            else break;
        }
    };
    std::string value;
    if (peek() == '0') {
        value += get();
        if (peek() == 'b' || peek() == 'B') {
            // Binary constant (#801): 0b101, 0B1010'0101u; its type as a hex one's
            value += get();
            std::string bits;
            digits(bits, [](int c) { return (c == '0' || c == '1') ? 1 : 0; });
            if (std::isdigit((unsigned char)peek())) fail(std::string("invalid digit '") + peek() + "' in binary constant");
            if (bits.empty()) fail("binary constant '" + value + "' has no digits");
            std::string suffix;
            while (peek() == 'L' || peek() == 'l' || peek() == 'U' || peek() == 'u') suffix += get();
            bool ll = std::count_if(suffix.begin(), suffix.end(), [](char c) { return c == 'l' || c == 'L'; }) >= 2;
            unsigned long long val = 0;
            if (bits.size() > 64) {
                std::cerr << startLine << ":" << startCol << ": warning: binary literal " << value << bits << " overflows integer" << std::endl;
            } else {
                unsigned long long ull = std::stoull(bits, nullptr, 2);
                if (ull > 0xFFFFFFFF && !ll)
                    std::cerr << startLine << ":" << startCol << ": warning: binary literal " << value << bits << " overflows 32-bit integer" << std::endl;
                val = ll ? ull : static_cast<uint32_t>(ull);
            }
            return {TokenType::INTEGER_LITERAL, std::to_string(val) + suffix, startLine, startCol, sourceFile};
        }
        if (peek() == 'x' || peek() == 'X') {
            value += get();
            digits(value, std::isxdigit);
            // Hex float: 0x1.8p3, 0x.8p1, 0x1p-2 (binary exponent required)
            if (peek() == '.' || peek() == 'p' || peek() == 'P') {
                std::string text = value;
                if (peek() == '.') { text += get(); digits(text, std::isxdigit); }
                if (peek() == 'p' || peek() == 'P') {
                    text += get();
                    if (peek() == '+' || peek() == '-') text += get();
                    digits(text, std::isdigit);
                }
                while (peek() == 'f' || peek() == 'F' || peek() == 'l' || peek() == 'L') get();
                char buf[40];
                std::snprintf(buf, sizeof buf, "%.17g", std::strtod(text.c_str(), nullptr));
                return {TokenType::FLOAT_LITERAL, buf, startLine, startCol, sourceFile};
            }
            // Optional L/l/U/u suffixes, kept in the token for the parser
            std::string suffix;
            while (peek() == 'L' || peek() == 'l' || peek() == 'U' || peek() == 'u') suffix += get();
            // an LL literal keeps 64 bits (for int64_t, struct __int64)
            bool ll = std::count_if(suffix.begin(), suffix.end(), [](char c) { return c == 'l' || c == 'L'; }) >= 2;
            unsigned long long val = 0;
            try {
                unsigned long long ull = std::stoull(value.substr(2), nullptr, 16);
                if (ull > 0xFFFFFFFF && !ll) {
                    std::cerr << startLine << ":" << startCol << ": warning: hex literal " << value << " overflows 32-bit integer" << std::endl;
                }
                val = ll ? ull : static_cast<uint32_t>(ull);
            } catch (...) {
                std::cerr << startLine << ":" << startCol << ": warning: hex literal " << value << " overflows integer" << std::endl;
            }
            return {TokenType::INTEGER_LITERAL, std::to_string(val) + suffix, startLine, startCol, sourceFile};
        }
    }
    digits(value, std::isdigit);
    // Decimal float suffix: 0.DD, 1.DF, 2.DL — consume dot + suffix, treat as float
    if (peek() == '.' && pos + 1 < source.length() && (source[pos + 1] == 'D' || source[pos + 1] == 'd')) {
        get(); // consume '.'
        while (std::isalpha(peek())) get(); // consume DD/DF/DL suffix
        return {TokenType::FLOAT_LITERAL, value, startLine, startCol, sourceFile};
    }
    // Float literal: 0.0, 1.5f, 1.5e10, 1.5e-3, 2e5, .5 (no digits before the
    // point), 1. / 1.f / 1.e5 (none after it; not the ... of a case range)
    if (peek() == '.' && !(pos + 1 < source.length() && source[pos + 1] == '.')) {
        value += get(); // consume '.'
        digits(value, std::isdigit);
        // Optional exponent: e/E followed by optional sign and digits
        if (peek() == 'e' || peek() == 'E') {
            value += get();
            if (peek() == '+' || peek() == '-') value += get();
            digits(value, std::isdigit);
        }
        // Handle suffix combinations: f, fi, if, i, l, li
        if (peek() == 'i' || peek() == 'I') {
            get(); // consume 'i'
            if (peek() == 'f' || peek() == 'F' || peek() == 'l' || peek() == 'L') get();
            return {TokenType::IMAGINARY_LITERAL, value, startLine, startCol, sourceFile};
        }
        if (peek() == 'f' || peek() == 'F' || peek() == 'l' || peek() == 'L') {
            get();
            if (peek() == 'i' || peek() == 'I') { get(); return {TokenType::IMAGINARY_LITERAL, value, startLine, startCol, sourceFile}; }
        }
        return {TokenType::FLOAT_LITERAL, value, startLine, startCol, sourceFile};
    }
    // Exponent without a '.': still a floating constant (1e2, 1e-3, 2E5f)
    if ((peek() == 'e' || peek() == 'E') && !value.empty() && std::isdigit(value[0])) {
        size_t savedPos2 = pos;
        std::string expPart;
        expPart += get(); // consume e/E
        if (peek() == '+' || peek() == '-') expPart += get();
        if (std::isdigit(peek())) {
            digits(expPart, std::isdigit);
            value += expPart;
            if (peek() == 'i' || peek() == 'I') {
                get();
                if (peek() == 'f' || peek() == 'F' || peek() == 'l' || peek() == 'L') get();
                return {TokenType::IMAGINARY_LITERAL, value, startLine, startCol, sourceFile};
            }
            if (peek() == 'f' || peek() == 'F' || peek() == 'l' || peek() == 'L') {
                get();
                if (peek() == 'i' || peek() == 'I') { get(); return {TokenType::IMAGINARY_LITERAL, value, startLine, startCol, sourceFile}; }
            }
            return {TokenType::FLOAT_LITERAL, value, startLine, startCol, sourceFile};
        }
        // No digits after e — backtrack
        pos = savedPos2;
    }
    // Optional L/l/U/u suffixes, kept in the token for the parser
    std::string suffix;
    while (peek() == 'L' || peek() == 'l' || peek() == 'U' || peek() == 'u') suffix += get();
    // Check decimal literal overflow (an LL literal keeps 64 bits, as a hex one)
    bool ll = std::count_if(suffix.begin(), suffix.end(), [](char c) { return c == 'l' || c == 'L'; }) >= 2;
    try {
        unsigned long long ull = std::stoull(value);
        if (ull > 0xFFFFFFFF && !ll) {
            std::cerr << startLine << ":" << startCol << ": warning: decimal literal " << value << " overflows 32-bit integer" << std::endl;
        }
    } catch (...) {
        std::cerr << startLine << ":" << startCol << ": warning: decimal literal " << value << " overflows integer" << std::endl;
    }
    // Integer imaginary literal: 200i, 1i
    if (peek() == 'i' || peek() == 'I') {
        get();
        if (peek() == 'f' || peek() == 'F') get(); // consume trailing f
        return {TokenType::IMAGINARY_LITERAL, value, startLine, startCol, sourceFile};
    }
    return {TokenType::INTEGER_LITERAL, value + suffix, startLine, startCol, sourceFile};
}

Token Lexer::lexString(bool ascii) {
    int startLine = line;
    int startCol = column;
    get(); // skip opening quote
    std::string value, mask;
    while (peek() != '"' && peek() != '\0') {
        if (peek() == '\\') {
            get();
            char kind;
            value += (char)lexEscape(&kind);
            mask += kind;
        } else {
            value += get();
            mask += '.';
        }
    }
    if (peek() == '"') get(); // skip closing quote
    Token tok{ascii ? TokenType::ASCII_STRING_LITERAL : TokenType::STRING_LITERAL, value, startLine, startCol, sourceFile};
    tok.escMask = mask;
    return tok;
}

// Escape sequence after the backslash, returning C's value (\n = $0A).
// \x and octal escapes give the exact byte. *kind is set to 'n', 'r' or 'x'.
unsigned char Lexer::lexEscape(char* kind) {
    char next = get();
    *kind = 'x';
    switch (next) {
        case 'n': *kind = 'n'; return 0x0A;
        case 'r': *kind = 'r'; return 0x0D;
        case 't': return 0x09;
        case 'a': return 0x07;
        case 'b': return 0x08;
        case 'f': return 0x0C;
        case 'v': return 0x0B;
        case 'x': {
            int v = 0, digits = 0;
            while (std::isxdigit((unsigned char)peek())) {
                char h = get();
                v = v * 16 + (std::isdigit((unsigned char)h) ? h - '0' : (std::tolower(h) - 'a' + 10));
                digits++;
            }
            return digits ? (uint8_t)v : (uint8_t)'x';
        }
        default:
            if (next >= '0' && next <= '7') {
                int v = next - '0';
                for (int i = 0; i < 2 && peek() >= '0' && peek() <= '7'; i++) v = v * 8 + (get() - '0');
                return (uint8_t)v;
            }
            return (uint8_t)next;
    }
}

// Screen code of an ASCII character, as ca45's .screencode / s'x': @ 0,
// A-Z and a-z 1-26, [\]^_ 27-31, every other byte unchanged.
static uint8_t toScreencode(uint8_t u) {
    if (u == 0x40) return 0x00;
    if (u >= 0x41 && u <= 0x5F) return u - 0x40;
    if (u >= 0x61 && u <= 0x7A) return u - 0x60;
    return u;
}

Token Lexer::lexChar(bool ascii, bool screen) {
    Token t = lexCharValue(ascii, screen);
    if (t.type == TokenType::INTEGER_LITERAL && !t.wide) t.charConst = true;
    return t;
}

Token Lexer::lexCharValue(bool ascii, bool screen) {
    int startLine = line;
    int startCol = column;
    get(); // skip opening '
    char c = 0;
    bool escaped = false;
    if (peek() == '\\') {
        get();
        char kind;
        c = (char)lexEscape(&kind);
        // Character literals are data: \n is the PETSCII newline ($0D) unless ascii
        if (!ascii && kind == 'n') c = 0x0D;
        else if (!ascii && kind == 'r') c = 0x0A;
        escaped = true;
    } else {
        c = get();
    }
    if (peek() == '\'') get(); // skip closing '
    if (screen && !escaped) {
        return {TokenType::INTEGER_LITERAL, std::to_string((int)toScreencode((uint8_t)c)), startLine, startCol, sourceFile};
    }
    if (!ascii && !escaped) {
        // Convert to PETSCII to match .text string encoding
        uint8_t petscii = (uint8_t)c;
        if (c >= 'a' && c <= 'z') petscii = c - 32;
        else if (c >= 'A' && c <= 'Z') petscii = c + 128;   // $C1-$DA, as BASIC's ASC("A")
        return {TokenType::INTEGER_LITERAL, std::to_string((int)petscii), startLine, startCol, sourceFile};
    }
    // ASCII mode: preserve raw byte value
    return {TokenType::INTEGER_LITERAL, std::to_string((int)(uint8_t)c), startLine, startCol, sourceFile};
}

void Lexer::handleLineDirective(int newLine, const std::string& newFile) {
    // When we encounter a #line directive, we need to:
    // 1. Record the current context (for returning from includes)
    // 2. Update to the new file/line context

    // Check if we're returning to a previous file (newLine == 2 or similar after include)
    // or starting a new include (newLine == 1 with a different file)

    FileContext currentContext;
    currentContext.filename = newFile;
    currentContext.lineOffset = newLine;
    currentContext.startAbsLine = absLine;

    // Record this mapping for all lines in this context
    // When we encounter the next #line directive, we'll know this context is done

    sourceFile = newFile;
    line = newLine - 1;  // -1 because the next newline will increment it
}
