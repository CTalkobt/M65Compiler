#pragma once
// ca45's messages on the assembly cc45 generated (#1067): "line N: warning: ..."
// names a line of cc45's temporary file, which the user never sees. This puts
// the C source position first (the last `.loc "file", line` at or before line
// N) and names the function (the last `proc NAME`) and the assembly line:
//   f.c:12: warning: 8-bit operand overflow (...) [cc45's assembly line 62, in _f]
// A message without "line N: " (a summary) is kept as it is.
#include <sstream>
#include <string>
#include <vector>

namespace asmdiag {

inline std::string annotate(const std::string& asmText, const std::string& messages) {
    std::vector<std::string> lines;
    {
        std::istringstream in(asmText);
        for (std::string l; std::getline(in, l);) lines.push_back(l);
    }
    std::ostringstream out;
    std::istringstream msgs(messages);
    for (std::string m; std::getline(msgs, m);) {
        size_t colon = m.find(": ");
        int n = 0;
        bool numbered = m.rfind("line ", 0) == 0 && colon != std::string::npos && colon > 5;
        if (numbered)
            for (size_t k = 5; k < colon; k++) {
                if (m[k] < '0' || m[k] > '9') { numbered = false; break; }
                n = n * 10 + (m[k] - '0');
            }
        if (!numbered || n < 1 || n > (int)lines.size()) { out << m << '\n'; continue; }
        std::string where, func;
        bool outside = false;   // (an endproc first: module-level assembly, no function)
        for (int k = n - 1; k >= 0 && (where.empty() || (func.empty() && !outside)); k--) {
            const std::string& l = lines[k];
            size_t p = l.find_first_not_of(" \t");
            if (p == std::string::npos) continue;
            if (where.empty() && l.compare(p, 5, ".loc ") == 0) {
                // .loc "file", line[, ...]
                size_t q1 = l.find('"', p), q2 = q1 == std::string::npos ? q1 : l.find('"', q1 + 1);
                if (q2 != std::string::npos) {
                    size_t c = l.find(',', q2);
                    if (c != std::string::npos) {
                        size_t d = l.find_first_of("0123456789", c);
                        size_t e = d == std::string::npos ? d : l.find_first_not_of("0123456789", d);
                        if (d != std::string::npos)
                            where = l.substr(q1 + 1, q2 - q1 - 1) + ":" + l.substr(d, e == std::string::npos ? e : e - d);
                    }
                }
            }
            if (func.empty() && l.compare(p, 7, "endproc") == 0) outside = true;
            if (func.empty() && !outside && l.compare(p, 5, "proc ") == 0) {
                size_t s = l.find_first_not_of(" \t", p + 5);
                size_t e = s == std::string::npos ? s : l.find_first_of(" \t,", s);
                if (s != std::string::npos) func = l.substr(s, e == std::string::npos ? e : e - s);
            }
        }
        std::string rest = m.substr(colon + 2);
        std::string note = "[cc45's assembly line " + std::to_string(n) + (func.empty() ? "" : ", in " + func) + "]";
        out << (where.empty() ? "cc45" : where) << ": " << rest << " " << note << '\n';
    }
    return out.str();
}

}  // namespace asmdiag
