#include "BasicTokenizer.hpp"
#include <cctype>
#include <algorithm>
#include <stdexcept>

namespace { bool g_basicV2 = false; }
void BasicTokenizer::setBasicV2(bool on) { g_basicV2 = on; }
bool BasicTokenizer::basicV2() { return g_basicV2; }

BasicTokenizer::BasicTokenizer() {
    initializeKeywords();
    if (g_basicV2) {
        // (the V2 table: $80-$CB; the rest kept to name in an error)
        for (auto it = keywords.begin(); it != keywords.end();) {
            if (it->second > 0xCB) { b65Only.insert(*it); it = keywords.erase(it); }
            else ++it;
        }
        for (const auto& k : escapeKeywords) b65Only.insert(k);
        for (const auto& k : ceKeywords) b65Only.insert(k);
        escapeKeywords.clear();
        ceKeywords.clear();
    }
}

void BasicTokenizer::initializeKeywords() {
    // MEGA65 BASIC 65 single-byte tokens (0x80-0xFD)
    keywords = {
        {"END", 0x80},
        {"FOR", 0x81},
        {"NEXT", 0x82},
        {"DATA", 0x83},
        {"INPUT#", 0x84},
        {"INPUT", 0x85},
        {"DIM", 0x86},
        {"READ", 0x87},
        {"LET", 0x88},
        {"GOTO", 0x89},
        {"RUN", 0x8A},
        {"IF", 0x8B},
        {"RESTORE", 0x8C},
        {"GOSUB", 0x8D},
        {"RETURN", 0x8E},
        {"REM", 0x8F},
        {"STOP", 0x90},
        {"ON", 0x91},
        {"WAIT", 0x92},
        {"LOAD", 0x93},
        {"SAVE", 0x94},
        {"VERIFY", 0x95},
        {"DEF", 0x96},
        {"POKE", 0x97},
        {"PRINT#", 0x98},
        {"PRINT", 0x99},
        {"CONT", 0x9A},
        {"LIST", 0x9B},
        {"CLR", 0x9C},
        {"CMD", 0x9D},
        {"SYS", 0x9E},
        {"OPEN", 0x9F},
        {"CLOSE", 0xA0},
        {"GET", 0xA1},
        {"NEW", 0xA2},
        {"TAB(", 0xA3},
        {"TO", 0xA4},
        {"FN", 0xA5},
        {"SPC(", 0xA6},
        {"THEN", 0xA7},
        {"NOT", 0xA8},
        {"STEP", 0xA9},
        {"AND", 0xAF},
        {"OR", 0xB0},
        {"SGN", 0xB4},
        {"INT", 0xB5},
        {"ABS", 0xB6},
        {"USR", 0xB7},
        {"FRE", 0xB8},
        {"POS", 0xB9},
        {"SQR", 0xBA},
        {"RND", 0xBB},
        {"LOG", 0xBC},
        {"EXP", 0xBD},
        {"COS", 0xBE},
        {"SIN", 0xBF},
        {"TAN", 0xC0},
        {"ATN", 0xC1},
        {"PEEK", 0xC2},
        {"LEN", 0xC3},
        {"STR$", 0xC4},
        {"VAL", 0xC5},
        {"ASC", 0xC6},
        {"CHR$", 0xC7},
        {"LEFT$", 0xC8},
        {"RIGHT$", 0xC9},
        {"MID$", 0xCA},
        {"GO", 0xCB},
        {"RGRAPHIC", 0xCC},
        {"RCOLOR", 0xCD},
        {"JOY", 0xCF},
        {"RPEN", 0xD0},
        {"DEC", 0xD1},
        {"HEX$", 0xD2},
        {"ERR$", 0xD3},
        {"INSTR", 0xD4},
        {"ELSE", 0xD5},
        {"RESUME", 0xD6},
        {"TRAP", 0xD7},
        {"TRON", 0xD8},
        {"TROFF", 0xD9},
        {"SOUND", 0xDA},
        {"VOL", 0xDB},
        {"AUTO", 0xDC},
        {"IMPORT", 0xDD},
        {"GRAPHIC", 0xDE},
        {"PAINT", 0xDF},
        {"CHAR", 0xE0},
        {"BOX", 0xE1},
        {"CIRCLE", 0xE2},
        {"PASTE", 0xE3},
        {"CUT", 0xE4},
        {"LINE", 0xE5},
        {"MERGE", 0xE6},
        {"COLOR", 0xE7},
        {"SCNCLR", 0xE8},
        {"XOR", 0xE9},
        {"HELP", 0xEA},
        {"DO", 0xEB},
        {"LOOP", 0xEC},
        {"EXIT", 0xED},
        {"DIR", 0xEE},
        {"DSAVE", 0xEF},
        {"DLOAD", 0xF0},
        {"HEADER", 0xF1},
        {"SCRATCH", 0xF2},
        {"COLLECT", 0xF3},
        {"COPY", 0xF4},
        {"RENAME", 0xF5},
        {"BACKUP", 0xF6},
        {"DELETE", 0xF7},
        {"RENUMBER", 0xF8},
        {"KEY", 0xF9},
        {"MONITOR", 0xFA},
        {"USING", 0xFB},
        {"UNTIL", 0xFC},
        {"WHILE", 0xFD},
    };

    // MEGA65 BASIC 65 two-byte tokens (0xFE + escape byte)
    escapeKeywords = {
        {"BANK", 0x02},
        {"FILTER", 0x03},
        {"PLAY", 0x04},
        {"TEMPO", 0x05},
        {"MOVSPR", 0x06},
        {"SPRITE", 0x07},
        {"SPRCOLOR", 0x08},
        {"RREG", 0x09},
        {"ENVELOPE", 0x0A},
        {"SLEEP", 0x0B},
        {"CATALOG", 0x0C},
        {"DOPEN", 0x0D},
        {"APPEND", 0x0E},
        {"DCLOSE", 0x0F},
        {"BSAVE", 0x10},
        {"BLOAD", 0x11},
        {"RECORD", 0x12},
        {"CONCAT", 0x13},
        {"DVERIFY", 0x14},
        {"DCLEAR", 0x15},
        {"SPRSAV", 0x16},
        {"COLLISION", 0x17},
        {"BEGIN", 0x18},
        {"BEND", 0x19},
        {"WINDOW", 0x1A},
        {"BOOT", 0x1B},
        {"FREAD#", 0x1C},
        {"WPOKE", 0x1D},
        {"FWRITE#", 0x1E},
        {"DMA", 0x1F},
        {"EDMA", 0x21},
        {"MEM", 0x23},
        {"OFF", 0x24},
        {"FAST", 0x25},
        {"SPEED", 0x26},
        {"TYPE", 0x27},
        {"BVERIFY", 0x28},
        {"ECTORY", 0x29},
        {"ERASE", 0x2A},
        {"FIND", 0x2B},
        {"CHANGE", 0x2C},
        {"SET", 0x2D},
        {"SCREEN", 0x2E},
        {"POLYGON", 0x2F},
        {"ELLIPSE", 0x30},
        {"VIEWPORT", 0x31},
        {"GCOPY", 0x32},
        {"PEN", 0x33},
        {"PALETTE", 0x34},
        {"DMODE", 0x35},
        {"DPAT", 0x36},
        {"FORMAT", 0x37},
        {"TURBO", 0x38},
        {"FOREGROUND", 0x39},
        {"BACKGROUND", 0x3B},
        {"BORDER", 0x3C},
        {"HIGHLIGHT", 0x3D},
        {"MOUSE", 0x3E},
        {"RMOUSE", 0x3F},
        {"DISK", 0x40},
        {"CURSOR", 0x41},
        {"RCURSOR", 0x42},
        {"LOADIFF", 0x43},
        {"SAVEIFF", 0x44},
        {"EDIT", 0x45},
        {"FONT", 0x46},
        {"FGOTO", 0x47},
        {"FGOSUB", 0x48},
        {"MOUNT", 0x49},
        {"FREEZER", 0x4A},
        {"CHDIR", 0x4B},
        {"DOT", 0x4C},
        {"INFO", 0x4D},
        {"BIT", 0x4E},
        {"UNLOCK", 0x4F},
        {"LOCK", 0x50},
        {"MKDIR", 0x51},
        // $52 << and $53 >> are operators (tokenize)
        {"VSYNC", 0x54},
    };

    // BASIC 65's two-byte functions (0xCE + byte), as the ROM's table has
    // them (BASIC 65 V920422; HASBIT to RSPRSYS are not in V920413)
    ceKeywords = {
        {"POT", 0x02},
        {"BUMP", 0x03},
        {"LPEN", 0x04},
        {"RSPPOS", 0x05},
        {"RSPRITE", 0x06},
        {"RSPCOLOR", 0x07},
        {"LOG10", 0x08},
        {"RWINDOW", 0x09},
        {"POINTER", 0x0A},
        {"MOD", 0x0B},
        {"PIXEL", 0x0C},
        {"RPALETTE", 0x0D},
        {"RSPEED", 0x0E},
        {"RPLAY", 0x0F},
        {"WPEEK", 0x10},
        {"DECBIN", 0x11},
        {"STRBIN$", 0x12},
        {"HASBIT", 0x13},
        {"RPT$", 0x14},
        {"RDISK", 0x15},
        {"LOG2", 0x16},
        {"RSPRSYS", 0x17},
    };
}

std::vector<BasicToken> BasicTokenizer::tokenize(const std::string& source) {
    std::vector<BasicToken> tokens;
    size_t pos = 0;
    bool lineStart = true;
    bool hasNonWhitespace = false;

    size_t blanks = 0;              // blanks since the last token (spaceBefore)
    while (pos < source.length()) {
        char c = source[pos];
        size_t before = tokens.size();

        // Skip # comments (entire line)
        if (lineStart && c == '#') {
            while (pos < source.length() && source[pos] != '\n') {
                pos++;
            }
            if (pos < source.length() && source[pos] == '\n') {
                pos++;
            }
            lineStart = true;
            hasNonWhitespace = false;
            continue;
        }

        if (std::isspace(c)) {
            if (c == '\n') {
                // Only emit EOL if line had non-whitespace content
                if (hasNonWhitespace) {
                    BasicToken eol;
                    eol.type = BasicToken::EOL;
                    tokens.push_back(eol);
                }
                lineStart = true;
                hasNonWhitespace = false;
                blanks = 0;
            } else {
                blanks++;
            }
            pos++;
            continue;
        } else if (c == '"' ||
                   ((c == 'p' || c == 'P' || c == 's' || c == 'S' || c == 'a' || c == 'A' || c == '@') &&
                    pos + 1 < source.length() && source[pos + 1] == '"' &&
                    (pos == 0 || !(std::isalnum((unsigned char)source[pos - 1]) || source[pos - 1] == '_' ||
                                   source[pos - 1] == '$')))) {
            // a string; p"..", s"..", a".." and @".." choose its encoding (the
            // letter touching the quote: print a "x" is still the variable A)
            hasNonWhitespace = true;
            lineStart = false;
            char prefix = 0;
            if (c != '"') {
                prefix = c == '@' ? 'a' : (char)std::tolower((unsigned char)c);
                pos++;
            }
            BasicToken str = parseString(source, pos);
            str.prefix = prefix;
            tokens.push_back(str);
        } else if (std::isdigit(c)) {
            hasNonWhitespace = true;
            lineStart = false;
            tokens.push_back(parseNumber(source, pos));
        } else if (std::isalpha(c) || c == '_') {
            hasNonWhitespace = true;
            lineStart = false;
            BasicToken token = parseIdentifier(source, pos);

            // Check for label: only treat identifier: as a label if it's a valid label position
            // Valid positions: after line number at start of line, or after a statement separator (:)
            // NOT valid: in the middle of a statement like GET A$: or IF X:
            bool isLabel = false;
            if (pos < source.length() && source[pos] == ':' && token.type == BasicToken::IDENTIFIER) {
                // Only treat as label if previous token is a line number or statement separator
                if (!tokens.empty()) {
                    BasicToken& lastToken = tokens.back();
                    // After line number: tokens[0] is line number, tokens[1] might be label
                    // After colon: previous token is a colon operator
                    isLabel = (lastToken.type == BasicToken::OPERATOR && lastToken.value == ":") ||
                              (tokens.size() == 1 && lastToken.type == BasicToken::NUMBER);
                }
            }

            if (isLabel) {
                token.type = BasicToken::LABEL;
                pos++;  // skip the :
            }

            tokens.push_back(token);
        } else if (c == ':') {
            hasNonWhitespace = true;
            lineStart = false;
            BasicToken sep;
            sep.type = BasicToken::OPERATOR;
            sep.value = ":";
            tokens.push_back(sep);
            pos++;
        } else if (c == '?') {
            // ? is PRINT
            hasNonWhitespace = true;
            lineStart = false;
            BasicToken kw;
            kw.type = BasicToken::KEYWORD;
            kw.value = "PRINT";
            kw.tokenByte = getKeywordToken("PRINT");
            tokens.push_back(kw);
            pos++;
        } else {
            hasNonWhitespace = true;
            lineStart = false;
            BasicToken op;
            op.type = BasicToken::OPERATOR;
            op.value = c;
            // the arithmetic and comparison operators are tokens in BASIC
            // << and >> (shifts) are BASIC 65 tokens of their own: $FE $52 / $FE $53
            if ((c == '<' || c == '>') && pos + 1 < source.length() && source[pos + 1] == c) {
                op.value = std::string(2, c);
                op.tokenByte = 0xFE;
                op.escapeByte = c == '<' ? 0x52 : 0x53;
                pos++;
            }
            else switch (c) {
                case '+': op.tokenByte = 0xAA; break;
                case '-': op.tokenByte = 0xAB; break;
                case '*': op.tokenByte = 0xAC; break;
                case '/': op.tokenByte = 0xAD; break;
                case '^': op.tokenByte = 0xAE; break;
                case '>': op.tokenByte = 0xB1; break;
                case '=': op.tokenByte = 0xB2; break;
                case '<': op.tokenByte = 0xB3; break;
                default: break;
            }
            tokens.push_back(op);
            pos++;
        }

        // REM: the rest of the line is text. DATA: the items up to the next
        // ':' outside quotes are text (BASIC does not crunch them)
        if (!tokens.empty() && tokens.back().type == BasicToken::KEYWORD &&
            (tokens.back().value == "REM" || tokens.back().value == "DATA")) {
            bool isRem = tokens.back().value == "REM";
            BasicToken raw;
            raw.type = BasicToken::RAW;
            size_t rawStart = pos;
            bool inQuote = false;
            while (pos < source.length() && source[pos] != '\n') {
                char d = source[pos];
                if (d == '"') inQuote = !inQuote;
                if (!isRem && !inQuote && d == ':') break;
                raw.value += d;
                pos++;
            }
            // REM keeps its text as typed; DATA drops the blanks around it
            if (!isRem) {
                size_t b = raw.value.find_first_not_of(' ');
                size_t e = raw.value.find_last_not_of(" \t\r");
                raw.value = b == std::string::npos ? "" : raw.value.substr(b, e - b + 1);
            } else {
                size_t e = raw.value.find_last_not_of(" \t\r");
                raw.value = e == std::string::npos ? "" : raw.value.substr(0, e + 1);
            }
            if (!raw.value.empty()) {
                // REM keeps its text as typed (its blanks included); DATA's
                // leading blanks go to spaceBefore
                if (!isRem) {
                    size_t lead = 0;
                    std::string typed;
                    for (size_t k = rawStart; k < pos && (source[k] == ' ' || source[k] == '\t'); k++) lead++;
                    raw.spaceBefore = (uint8_t)std::min<size_t>(lead, 255);
                }
                tokens.push_back(raw);
            }
        }
        if (tokens.size() > before) {
            tokens[before].spaceBefore = std::max<uint8_t>(tokens[before].spaceBefore, (uint8_t)std::min<size_t>(blanks, 255));
            blanks = 0;
        }
    }

    // Emit final EOL if needed
    if (hasNonWhitespace) {
        BasicToken eol;
        eol.type = BasicToken::EOL;
        tokens.push_back(eol);
    }

    BasicToken eof;
    eof.type = BasicToken::END_OF_FILE;
    tokens.push_back(eof);

    return tokens;
}

BasicToken BasicTokenizer::parseString(const std::string& source, size_t& pos) {
    BasicToken token;
    token.type = BasicToken::STRING;

    pos++;
    while (pos < source.length() && source[pos] != '"') {
        token.value += source[pos];
        pos++;
    }

    if (pos < source.length() && source[pos] == '"') {
        pos++;
    }

    return token;
}

BasicToken BasicTokenizer::parseNumber(const std::string& source, size_t& pos) {
    BasicToken token;
    token.type = BasicToken::NUMBER;

    while (pos < source.length() && (std::isdigit(source[pos]) || source[pos] == '.')) {
        token.value += source[pos];
        pos++;
    }
    // an exponent: 1E5, 2.5E-3
    if (pos + 1 < source.length() && (source[pos] == 'E' || source[pos] == 'e')) {
        size_t p = pos + 1;
        if (p < source.length() && (source[p] == '+' || source[p] == '-')) p++;
        if (p < source.length() && std::isdigit((unsigned char)source[p])) {
            token.value += 'E';
            token.value.append(source, pos + 1, p - pos - 1);
            pos = p;
            while (pos < source.length() && std::isdigit((unsigned char)source[pos])) token.value += source[pos++];
        }
    }

    return token;
}

BasicToken BasicTokenizer::parseIdentifier(const std::string& source, size_t& pos) {
    std::string word;

    // A word: letters, digits, _, a $ type suffix. '#' belongs only to
    // PRINT#, INPUT#, FREAD# and FWRITE#, whose keywords hold it (PRINT#1 is
    // PRINT# 1; GET#1 is GET #1)
    while (pos < source.length() && (std::isalnum(source[pos]) || source[pos] == '_' || source[pos] == '$')) {
        word += source[pos];
        pos++;
        if (word.back() == '$') break;   // the suffix ends the name (A$B is A$ B)
    }
    if (pos < source.length() && source[pos] == '#') {
        std::string u = word;
        std::transform(u.begin(), u.end(), u.begin(), ::toupper);
        if (u == "PRINT" || u == "INPUT" || u == "FREAD" || u == "FWRITE") { word += '#'; pos++; }
    }

    std::string upper = word;
    std::transform(upper.begin(), upper.end(), upper.begin(), ::toupper);
    // GETKEY is two tokens, GET KEY (as BASIC's own cruncher stores it)
    if (upper == "GETKEY") {
        pos -= 3;
        upper = "GET";
    }
    // GO64 is GO and 64 (the C64 mode switch; BASIC crunches GO, then 64)
    if (upper == "GO64") {
        pos -= 2;
        upper = "GO";
    }
    // DIRECTORY is DIR and ECTORY ($FE $29), which the ROM's DIR skips
    if (upper == "DIRECTORY") {
        pos -= 6;
        upper = "DIR";
    }
    // TAB( and SPC( are tokens that include the parenthesis
    if ((upper == "TAB" || upper == "SPC") && pos < source.length() && source[pos] == '(') {
        upper += '(';
        pos++;
    }

    BasicToken token;
    if (isKeyword(upper)) {
        token.type = BasicToken::KEYWORD;
        token.value = upper;
        token.tokenByte = getKeywordToken(upper);
    } else if (isEscapeKeyword(upper)) {
        token.type = BasicToken::KEYWORD;
        token.value = upper;
        token.tokenByte = 0xFE;
        token.escapeByte = getEscapeKeywordByte(upper);
    } else if (ceKeywords.count(upper)) {
        token.type = BasicToken::KEYWORD;
        token.value = upper;
        token.tokenByte = 0xCE;
        token.escapeByte = ceKeywords.at(upper);
    } else if (b65Only.count(upper)) {
        throw std::runtime_error("'" + upper + "' is BASIC 65's, not the C64's BASIC V2 (--c64)");
    } else {
        token.type = BasicToken::IDENTIFIER;
        token.value = word;
    }

    return token;
}

uint8_t BasicTokenizer::getKeywordToken(const std::string& keyword) const {
    auto it = keywords.find(keyword);
    if (it != keywords.end()) {
        return it->second;
    }
    return 0;
}

bool BasicTokenizer::isKeyword(const std::string& word) const {
    return keywords.find(word) != keywords.end();
}

bool BasicTokenizer::isEscapeKeyword(const std::string& word) const {
    return escapeKeywords.find(word) != escapeKeywords.end();
}

uint8_t BasicTokenizer::getEscapeKeywordByte(const std::string& keyword) const {
    auto it = escapeKeywords.find(keyword);
    if (it != escapeKeywords.end()) {
        return it->second;
    }
    return 0;
}

const std::unordered_map<std::string, uint8_t>& BasicTokenizer::getKeywords() const {
    return keywords;
}

const std::unordered_map<std::string, uint8_t>& BasicTokenizer::getEscapeKeywords() const {
    return escapeKeywords;
}

bool isDiskParameter(const std::vector<BasicToken>& t, size_t s, size_t i) {
    static const char* commands[] = {
        "DOPEN", "DCLOSE", "APPEND", "DLOAD", "DSAVE", "DVERIFY", "BLOAD", "BSAVE", "BVERIFY", "BOOT",
        "DIRECTORY", "DIR", "CATALOG", "HEADER", "SCRATCH", "DELETE", "COLLECT", "COPY", "CONCAT",
        "RENAME", "BACKUP", "RECORD", "DCLEAR", "DISK", "MKDIR", "CHDIR", "DMODE", "IMPORT", "MERGE",
    };
    if (s >= t.size() || t[s].type != BasicToken::KEYWORD) return false;
    bool isCommand = false;
    for (const char* c : commands) if (t[s].value == c) { isCommand = true; break; }
    if (!isCommand || i >= t.size() || t[i].type != BasicToken::IDENTIFIER) return false;
    // (IMPORT without a file name: basic45's compiled proc, its parameters'
    // names, #577)
    if (t[s].value == "IMPORT" && !(s + 1 < t.size() && t[s + 1].type == BasicToken::STRING)) return false;
    const std::string& v = t[i].value;
    char c = (char)std::toupper((unsigned char)v[0]);
    if (std::string("DUBPLWIR").find(c) == std::string::npos) return false;
    // I and a disk's two-character ID, letters too (HEADER "N", IAB): the ROM
    // takes the two characters after the I as they are, so at a parameter's
    // place (after a comma) the name is no variable. Not RECORD's and
    // DMODE's, whose commas are followed by expressions
    if (c == 'I' && v.size() == 3 && i > s && t[i - 1].type == BasicToken::OPERATOR && t[i - 1].value == "," &&
        t[s].value != "RECORD" && t[s].value != "DMODE" &&
        std::isalnum((unsigned char)v[1]) && std::isalnum((unsigned char)v[2]) &&
        !(i + 1 < t.size() && t[i + 1].type == BasicToken::OPERATOR &&
          (t[i + 1].value == "(" || t[i + 1].value == "$" || t[i + 1].value == "%")))
        return true;
    for (size_t k = 1; k < v.size(); k++) if (!std::isdigit((unsigned char)v[k])) return false;
    return true;
}
