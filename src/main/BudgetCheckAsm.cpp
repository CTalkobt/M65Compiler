// __budget (#773): ca45's side of the check, on the parser's statements (see
// BudgetCheck.hpp); apart from BudgetCheck.cpp, which ln45 links alone
#include "BudgetCheck.hpp"

#include <algorithm>

#include "AssemblerParser.hpp"
#include "Diagnostic.hpp"

namespace budget {

Deferred check(AssemblerParser& parser, const std::vector<Segment>& segments, const std::vector<std::string>& imports) {
    Deferred out;
    bool any = false;
    for (const auto& st : parser.statements)
        if (!st->deleted && st->type == AssemblerParser::Statement::DIRECTIVE && st->dir.name == "budget") { any = true; break; }
    if (!any) return out;

    Input in;
    in.segments = segments;
    in.imports = imports;
    std::map<std::string, int> segIndex;
    for (size_t i = 0; i < segments.size(); i++) segIndex[segments[i].name] = (int)i;
    in.lines.resize(segments.size());
    // (a function's code before its first .loc, its entry: line 0, not
    // the line of the function before it)
    bool entry = false;
    for (const auto& st : parser.statements) {
        if (st->deleted) continue;
        if (st->type == AssemblerParser::Statement::INSTRUCTION && st->instr.mnemonic == "proc") entry = true;
        if (st->type == AssemblerParser::Statement::DIRECTIVE && st->dir.name == "loc") entry = false;
        if (st->size <= 0) continue;
        auto si = segIndex.find(st->segmentName);
        if (si == segIndex.end()) continue;
        const Segment& g = segments[si->second];
        if (st->address < g.base || st->address - g.base >= g.body->size()) continue;
        // (no C line, code written by hand: 0, as an entry)
        in.lines[si->second][st->address - g.base] = entry || st->sourceLine <= 0 ? 0 : st->sourceLine;
        if (st->selfModified) in.selfModified.insert({si->second, st->address - g.base});
    }

    std::vector<std::string> errors;
    std::map<long, std::vector<std::pair<int, uint32_t>>> ends;
    std::vector<long> ids;
    for (const auto& st : parser.statements) {
        if (st->deleted || st->type != AssemblerParser::Statement::DIRECTIVE) continue;
        std::string d = st->dir.name;
        std::transform(d.begin(), d.end(), d.begin(), ::tolower);
        if (d != "budget" && d != "endbudget") continue;
        auto si = segIndex.find(st->segmentName);
        if (si == segIndex.end()) continue;   // (a segment with no code)
        uint32_t off = st->address - segments[si->second].base;
        std::vector<long> a;
        std::string file;
        for (const auto& s : st->dir.arguments) {
            // (numbers, then the file: a string, its quotes kept or not)
            size_t used = 0;
            long v = 0;
            try { v = std::stol(s, &used, 0); } catch (...) { used = 0; }
            if (used && used == s.size()) { a.push_back(v); continue; }
            file = s;
            if (file.size() >= 2 && file.front() == '"' && file.back() == '"') file = file.substr(1, file.size() - 2);
        }
        if (d == "endbudget") {
            if (!a.empty()) ends[a[0]].push_back({si->second, off});
            continue;
        }
        if (a.size() < 5) {
            errors.push_back((st->sourceFile.empty() ? std::string("cc45") : st->sourceFile) + ":" +
                             std::to_string(st->sourceLine) + ": error: .budget takes id, cycles, bytes, exact, line, column, \"file\"");
            continue;
        }
        Marker m;
        m.seg = si->second;
        m.off = off;
        m.cycles = a[1];
        m.bytes = a[2];
        m.exact = a[3] != 0;
        m.line = a[4];
        m.column = a.size() > 5 ? a[5] : 1;
        m.file = file.empty() ? st->sourceFile : file;
        in.markers.push_back(m);
        ids.push_back(a[0]);
    }
    for (size_t i = 0; i < in.markers.size(); i++) {
        if (ids[i] == 0) continue;
        auto e = ends.find(ids[i]);
        if (e == ends.end()) continue;
        for (const auto& [seg, off] : e->second)
            if (seg == in.markers[i].seg) in.markers[i].ends.push_back(off);
    }

    // (ln45's link-time code generation: checked once, on the program linked)
    Result r;
    if (parser.budgetsToLink)
        for (size_t i = 0; i < in.markers.size(); i++) r.deferred.push_back(i);
    else
        r = run(in, parser.reportBudget);
    errors.insert(errors.end(), r.errors.begin(), r.errors.end());
    if (!errors.empty()) throw AsmDiagnostics(errors);
    for (const auto& n : r.notes) parser.addWarning(n);
    for (size_t i : r.deferred) out.markers.push_back(in.markers[i]);
    if (!out.markers.empty()) {
        out.lines = in.lines;
        out.selfModified = in.selfModified;
    }
    return out;
}

}  // namespace budget
