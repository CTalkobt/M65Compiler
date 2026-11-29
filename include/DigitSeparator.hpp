#pragma once
// C23 / C++14 digit separators in numeric literals (1'000, 0xD0'20,
// 0b1010'0101; #802): a ' between two digits is skipped. Shared by the C
// lexer and cp45 (its tokenizer and #if).
#include <cctype>
#include <cstring>
#include <string>

namespace digitsep {

// The ' at s[i] continues a pp-number (C23 6.4.8: pp-number ' digit /
// pp-number ' nondigit) instead of starting a character constant: the run of
// number characters before it starts with a digit (or .digit)
inline bool continuesNumber(const std::string& s, size_t i) {
    if (i == 0 || i + 1 >= s.size() || s[i] != '\'') return false;
    auto inNum = [](char c) { return std::isalnum((unsigned char)c) || c == '_' || c == '.' || c == '\''; };
    if (!std::isalnum((unsigned char)s[i - 1]) && s[i - 1] != '.') return false;
    size_t b = i;
    while (b > 0 && inNum(s[b - 1])) b--;
    // 1e+1'0: the run goes on before an exponent's sign
    while (b >= 2 && (s[b - 1] == '+' || s[b - 1] == '-') && std::strchr("eEpP", s[b - 2]) &&
           b >= 3 && inNum(s[b - 3])) {
        b -= 2;
        while (b > 0 && inNum(s[b - 1])) b--;
    }
    if (b > 0 && s[b - 1] == '\'') return false;
    char c = s[b];
    return std::isdigit((unsigned char)c) || (c == '.' && b + 1 < s.size() && std::isdigit((unsigned char)s[b + 1]));
}

// "" when every separator of the numeric literal `lit` (as written: prefix,
// digits, suffix) is between two digits; else what is wrong with it. A
// separator at the start, at the end, doubled, or next to the prefix, the
// radix point or the exponent is an error. (The caller names the literal.)
inline std::string error(const std::string& lit) {
    bool hex = lit.size() > 1 && lit[0] == '0' && (lit[1] == 'x' || lit[1] == 'X');
    bool bin = lit.size() > 1 && lit[0] == '0' && (lit[1] == 'b' || lit[1] == 'B');
    // (a binary constant's 2 is an invalid digit, reported by its reader)
    auto digit = [&](char c) { return hex ? std::isxdigit((unsigned char)c) != 0 : std::isdigit((unsigned char)c) != 0; };
    auto expo = [&](char c) { return hex ? (c == 'p' || c == 'P') : (c == 'e' || c == 'E'); };
    bool exponent = false;                       // after the exponent's letter (its digits are decimal)
    for (size_t i = 0; i < lit.size(); i++) {
        char c = lit[i];
        if (c != '\'') {
            if (!exponent && expo(c) && i > 0) exponent = true;
            continue;
        }
        char prev = i > 0 ? lit[i - 1] : 0, next = i + 1 < lit.size() ? lit[i + 1] : 0;
        if (i == 0) return "digit separator at the start of a number";
        if (prev == '\'' || next == '\'') return "doubled digit separator";
        if ((hex || bin) && i == 2) return "digit separator after the prefix '" + lit.substr(0, 2) + "'";
        if (prev == '.' || next == '.') return "digit separator next to the radix point";
        if (expo(next) || (exponent && (expo(prev) || prev == '+' || prev == '-')))
            return "digit separator next to the exponent";
        if (next == 0) return "digit separator at the end of a number";
        bool ok = exponent ? std::isdigit((unsigned char)prev) && std::isdigit((unsigned char)next)
                           : digit(prev) && digit(next);
        if (!ok) {
            if (std::isalpha((unsigned char)next)) return "digit separator at the end of the digits (before the suffix)";
            return "digit separator not between two digits";
        }
    }
    return "";
}

// lit without its separators
inline std::string strip(const std::string& lit) {
    std::string r;
    for (char c : lit) if (c != '\'') r += c;
    return r;
}

}  // namespace digitsep
