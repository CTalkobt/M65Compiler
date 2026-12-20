// __budget (#773): ca45's side of the check, on the parser's statements (see
// BudgetCheck.hpp); apart from BudgetCheck.cpp, which ln45 links alone
#include "BudgetCheck.hpp"

#include <algorithm>
#include <memory>

#include "AssemblerParser.hpp"
#include "Diagnostic.hpp"
#include "O45Archive.hpp"
#include "O45Reader.hpp"
#include "O45Types.hpp"

#include <fstream>
#include <iterator>

namespace budget {

namespace {

const char* const kPadLabel = "__budget_pad_";   // (exact's labels: a branch turned round goes to one)

// --call-times=FILE (#1185): the routines' times an object or a library (its
// members') records (OPT_CALLTIME), the first file naming a routine first;
// read once per file
void addTimes(const O45File& obj, std::map<std::string, CallTime>& out) {
    for (const auto& o : obj.options) {
        if (o.type != OPT_CALLTIME) continue;
        std::vector<CallTime> ts;
        if (!decodeTimes(o.data, ts)) continue;
        for (auto& t : ts) out.emplace(t.name, std::move(t));
    }
}

const std::map<std::string, CallTime>& timesOf(const std::string& path) {
    static std::map<std::string, std::map<std::string, CallTime>> cache;
    auto c = cache.find(path);
    if (c != cache.end()) return c->second;
    std::map<std::string, CallTime>& out = cache[path];
    std::ifstream f(path, std::ios::binary);
    if (!f) throw AsmDiagnostics({"ca45: error: --call-times=" + path + ": cannot be read"});
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::string err;
    Ar45Archive lib;
    O45File obj;
    if (Ar45Reader::read(data, lib, err)) {
        for (const auto& m : lib.members)
            if (O45Reader::read(m.data, obj = O45File(), err)) addTimes(obj, out);
    } else if (O45Reader::read(data, obj, err)) {
        addTimes(obj, out);
    } else {
        throw AsmDiagnostics({"ca45: error: --call-times=" + path + ": neither an object nor a library"});
    }
    return out;
}

// the parser's budgets, loops' bounds, self-modified instructions and exact's
// padding, as the checker takes them (any: a budget in the file)
Input gather(AssemblerParser& parser, const std::vector<Segment>& segments, const std::vector<std::string>& imports,
             bool& any) {
    std::map<std::string, int> segIndex;
    for (size_t i = 0; i < segments.size(); i++) segIndex[segments[i].name] = (int)i;
    auto placeOf = [&](const AssemblerParser::Statement& st, int& seg, uint32_t& off) {
        auto si = segIndex.find(st.segmentName);
        if (si == segIndex.end()) return false;   // (a segment with no code)
        const Segment& g = segments[si->second];
        if (st.address < g.base || st.address - g.base > g.body->size()) return false;
        seg = si->second;
        off = st.address - g.base;
        return true;
    };

    // the loops' bounds (.loopbound N: the instruction after it runs at most
    // N times each time the loop is entered) and the self-modified
    // instructions, for any budget whose paths come here
    Input in;
    std::vector<std::string> errors;
    any = false;
    for (const auto& st : parser.statements) {
        if (st->deleted) continue;
        if (st->size > 0 && st->padFillFrom >= 0 && st->padFillFrom < st->size) {   // (exact's filler)
            int seg;
            uint32_t off;
            if (placeOf(*st, seg, off)) in.fill[{seg, off + (uint32_t)st->padFillFrom}] = (uint32_t)(st->size - st->padFillFrom);
        }
        if (st->size > 0 && !st->padLoops.empty()) {   // (exact's delay loops: their exact times)
            int seg;
            uint32_t off;
            if (placeOf(*st, seg, off))
                for (const auto& [o, n] : st->padLoops) in.bounds[{seg, off + o}] = n | kExactBound;
        }
        if (!st->label.empty() && st->label.rfind(kPadLabel, 0) == 0) {
            int seg;
            uint32_t off;
            if (placeOf(*st, seg, off)) in.padLabels.insert({seg, off});
        }
        // (the routines' names, where they start: total_bytes' note names them)
        if (st->type == AssemblerParser::Statement::INSTRUCTION && st->instr.mnemonic == "proc" && !st->label.empty()) {
            int seg;
            uint32_t off;
            if (placeOf(*st, seg, off)) in.names.emplace(std::make_pair(seg, off), st->label);
        }
        if (st->type == AssemblerParser::Statement::DIRECTIVE) {
            std::string d = st->dir.name;
            std::transform(d.begin(), d.end(), d.begin(), ::tolower);
            if (d == "budget") any = true;
            if (d != "loopbound") continue;
            // (.loopbound N: the next instruction's; .loopbound N, label: the
            // label's, as cc45 writes it; exact, after N: the loop's first
            // instruction runs exactly N times each time it is entered)
            std::vector<std::string> args = st->dir.arguments;
            bool exactBound = false;
            for (size_t a = 1; a < args.size(); a++) {
                std::string w = args[a];
                std::transform(w.begin(), w.end(), w.begin(), ::tolower);
                if (w == "exact" && !exactBound) {
                    exactBound = true;
                    args.erase(args.begin() + (long)a);
                    break;
                }
            }
            long v = 0;
            size_t used = 0;
            if (args.size() == 1 || args.size() == 2) {
                try { v = std::stol(args[0], &used, 0); } catch (...) { used = 0; }
            }
            std::string where = (st->sourceFile.empty() ? std::string("ca45") : st->sourceFile) + ":" +
                                std::to_string(st->sourceLine) + ": error: ";
            if (!used || used != args[0].size() || v < 1 || v > 0x7FFFFFFFL) {
                errors.push_back(where + ".loopbound takes a number of times, 1 or more (and a label, exact)");
                continue;
            }
            int seg;
            uint32_t off;
            if (args.size() == 1) {
                if (placeOf(*st, seg, off)) in.bounds[{seg, off}] = (uint32_t)v | (exactBound ? kExactBound : 0);
                continue;
            }
            // (the label's name, quoted or not: cc45 quotes it, so that it
            // is no reference to the label for ca45's optimizer)
            std::string name = args[1];
            if (name.size() >= 2 && name.front() == '"' && name.back() == '"') name = name.substr(1, name.size() - 2);
            Symbol* sym = parser.resolveSymbol(name, st->scopePrefix);
            if (!sym || !sym->isAddress) continue;   // (a label the optimizer took away: the loop has no bound)
            auto si = segIndex.find(sym->segment);
            if (si == segIndex.end()) continue;   // (not in code)
            const Segment& g = segments[si->second];
            if (sym->value >= g.base && sym->value - g.base < g.body->size())
                in.bounds[{si->second, sym->value - g.base}] = (uint32_t)v | (exactBound ? kExactBound : 0);
            continue;
        }
        if (st->size > 0 && st->selfModified) {
            int seg;
            uint32_t off;
            if (placeOf(*st, seg, off)) in.selfModified.insert({seg, off});
        }
    }
    if (!errors.empty()) throw AsmDiagnostics(errors);
    in.segments = segments;
    in.imports = imports;
    for (const auto& f : parser.callTimeFiles)
        for (const auto& [n, t] : timesOf(f)) in.callTimes.emplace(n, t);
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
    }

    std::map<long, std::vector<std::pair<int, uint32_t>>> ends;
    std::vector<long> ids;
    // (the end of the function each budget is in: exact pads no code after it)
    std::vector<size_t> open;   // markers in the proc being read
    int depth = 0;
    for (const auto& st : parser.statements) {
        if (st->deleted) continue;
        if (st->type == AssemblerParser::Statement::INSTRUCTION && st->instr.mnemonic == "proc") depth++;
        if (st->type == AssemblerParser::Statement::INSTRUCTION && st->instr.mnemonic == "endproc" && depth > 0) {
            if (--depth == 0) {
                auto si = segIndex.find(st->segmentName);
                for (size_t mi : open)
                    if (si != segIndex.end() && si->second == in.markers[mi].seg)
                        in.markers[mi].ownEnd = st->address + (uint32_t)st->size - segments[si->second].base;
                open.clear();
            }
        }
        if (st->type != AssemblerParser::Statement::DIRECTIVE) continue;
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
                             std::to_string(st->sourceLine) +
                             ": error: .budget takes id, cycles, bytes, exact, line, column, \"file\"[, stack, zp[, total_bytes]]");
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
        m.stack = a.size() > 6 ? a[6] : 0;   // (after the file: stack = n, zp = n)
        m.zp = a.size() > 7 ? a[7] : 0;
        m.total = a.size() > 8 ? a[8] : 0;   // (total_bytes = n)
        m.file = file.empty() ? st->sourceFile : file;
        m.id = a[0];
        if (depth > 0) open.push_back(in.markers.size());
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
    if (!errors.empty()) throw AsmDiagnostics(errors);
    return in;
}

}  // namespace

Deferred check(AssemblerParser& parser, const std::vector<Segment>& segments, const std::vector<std::string>& imports) {
    Deferred out;
    bool any;
    Input in = gather(parser, segments, imports, any);
    out.bounds = in.bounds;
    out.selfModified = in.selfModified;
    out.fill = in.fill;
    if (!any) return out;
    std::vector<std::string> errors;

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
    if (!out.markers.empty()) out.lines = in.lines;
    return out;
}


std::vector<CallTime> routineTimes(AssemblerParser& parser, const std::vector<Segment>& segments,
                                   const std::vector<std::string>& imports, const std::vector<std::string>& exports) {
    if (exports.empty()) return {};
    bool any;
    Input in = gather(parser, segments, imports, any);
    in.markers.clear();
    std::vector<std::pair<std::string, std::pair<int, uint32_t>>> rs;
    for (const auto& name : exports) {
        Symbol* sym = parser.resolveSymbol(name);
        if (!sym || !sym->isAddress) continue;
        for (size_t i = 0; i < segments.size(); i++) {
            const Segment& g = segments[i];
            if (g.name != sym->segment || sym->value < g.base || sym->value - g.base >= g.body->size()) continue;
            rs.push_back({name, {(int)i, sym->value - g.base}});
            break;
        }
    }
    return times(in, rs);
}

bool pad(AssemblerParser& parser, const std::vector<Segment>& segments, const std::vector<std::string>& imports) {
    bool any = false;
    for (const auto& st : parser.statements)
        if (!st->deleted && st->type == AssemblerParser::Statement::DIRECTIVE && st->dir.name == "budget") {
            // (.budget id, cycles, bytes, exact, ...)
            if (st->dir.arguments.size() > 3 && st->dir.arguments[3] != "0") any = true;
        }
    if (!any) return false;
    Input in = gather(parser, segments, imports, any);
    std::vector<std::string> errors;
    std::vector<Pad> pads = plan(in, errors);
    if (!errors.empty()) throw AsmDiagnostics(errors);
    if (pads.empty()) return false;

    using Statement = AssemblerParser::Statement;
    auto& sts = parser.statements;
    auto addrOf = [&](const Pad& p) { return segments[p.seg].base + p.off; };
    auto inSeg = [&](const Statement& st, const Pad& p) { return st.segmentName == segments[p.seg].name; };
    // the first statement with bytes at the pad's place; -1: none (the place
    // is inside a statement's bytes: one of ca45's own operations)
    auto at = [&](const Pad& p) -> long {
        for (size_t i = 0; i < sts.size(); i++)
            if (!sts[i]->deleted && sts[i]->size > 0 && inSeg(*sts[i], p) && sts[i]->address == addrOf(p)) return (long)i;
        return -1;
    };
    // the last statement whose bytes end at the pad's place (before its labels)
    auto endingAt = [&](const Pad& p) -> long {
        long found = -1;
        for (size_t i = 0; i < sts.size(); i++)
            if (!sts[i]->deleted && sts[i]->size > 0 && inSeg(*sts[i], p) && sts[i]->address + sts[i]->size == addrOf(p))
                found = (long)i;
        return found;
    };
    auto like = [](const Statement& ref) {
        auto n = std::make_unique<Statement>();
        n->line = ref.line;
        n->scopePrefix = ref.scopePrefix;
        n->localLabelScope = ref.localLabelScope;
        n->segmentName = ref.segmentName;
        n->procCtx = ref.procCtx;
        n->asmFile = ref.asmFile;
        n->sourceFile = ref.sourceFile;
        n->sourceLine = ref.sourceLine;
        n->address = ref.address;
        return n;
    };
    auto padStatement = [&](const Statement& ref, const std::vector<uint8_t>& bytes, int fillFrom,
                            const std::vector<std::pair<uint32_t, uint32_t>>& loops = {}) {
        auto n = like(ref);
        n->type = Statement::DIRECTIVE;
        n->dir.name = "pad";
        for (uint8_t b : bytes) n->dir.arguments.push_back(std::to_string(b));
        n->size = (int)bytes.size();
        n->padFillFrom = fillFrom;
        n->padLoops = loops;
        n->noOpt = true;
        return n;
    };
    static const std::map<std::string, std::string> inverse = {
        {"beq", "bne"}, {"bne", "beq"}, {"bcc", "bcs"}, {"bcs", "bcc"}, {"bpl", "bmi"}, {"bmi", "bpl"},
        {"bvc", "bvs"}, {"bvs", "bvc"}, {"lbeq", "bne"}, {"lbne", "beq"}, {"lbcc", "bcs"}, {"lbcs", "bcc"},
        {"lbpl", "bmi"}, {"lbmi", "bpl"}, {"lbvc", "bvs"}, {"lbvs", "bvc"}};   // (16 bits where pass 2 needs them)

    // (each pad's place found before any is put in; put in from the last place back)
    struct Put { long index; std::vector<std::unique_ptr<Statement>> sts; };
    std::vector<Put> puts;
    auto fail = [&](const Pad& p, const std::string& what) {
        long i = at(p);
        const Statement* st = i >= 0 ? sts[i].get() : nullptr;
        errors.push_back((st && !st->sourceFile.empty() ? st->sourceFile : std::string("ca45")) + ":" +
                         std::to_string(st ? st->sourceLine : 0) + ": error: __budget exact: " + what);
    };
    static int labels = 0;
    for (const Pad& p : pads) {
        Put put;
        switch (p.kind) {
            case Pad::Before: {
                long i = endingAt(p);
                if (i < 0) { fail(p, "no place for the padding here"); continue; }
                put.index = i + 1;
                put.sts.push_back(padStatement(*sts[i], p.bytes, -1, p.loops));
                break;
            }
            case Pad::Entry: {
                long i = at(p);
                if (i < 0) { fail(p, "the padding would go inside an operation of ca45's"); continue; }
                // (a budget's start padding, a block in it beginning at the
                // same place: before the inner block's .budget, so not in
                // it; the labels before that .budget stay before the
                // padding, on every path to it, as below)
                long own = -1, inner = -1;
                if (p.start)
                    for (long j = i - 1; j >= 0; j--) {
                        const Statement& s = *sts[j];
                        if (s.deleted) continue;
                        if (s.size > 0 || !inSeg(s, p)) break;
                        if (s.type != Statement::DIRECTIVE || s.dir.name != "budget" || s.dir.arguments.empty()) continue;
                        long v = 0;
                        try { v = std::stol(s.dir.arguments[0], nullptr, 0); } catch (...) { continue; }
                        if (v == p.marker) { own = j; break; }
                        inner = j;
                    }
                if (own >= 0 && inner >= 0) {
                    put.index = inner;
                    put.sts.push_back(padStatement(*sts[i], p.bytes, p.fillFrom, p.loops));
                    break;
                }
                // (a budget's start padding, a label there that a jump from
                // later on goes back to, a loop's header: before that label,
                // so the padding is run once on the way in, not each time
                // round; the labels before it, a callee's entry, stay before
                // the padding, #1178)
                if (own >= 0) {
                    auto back = [&](const std::string& l) {
                        if (l.empty()) return false;
                        for (const auto& s : sts) {
                            if (s->deleted || s->type != Statement::INSTRUCTION || !inSeg(*s, p) ||
                                s->address < addrOf(p))
                                continue;
                            const std::string& o = s->instr.operand;
                            if (!o.empty() && (o == l || s->scopePrefix + o == l)) return true;
                        }
                        return false;
                    };
                    long put_at = -1;
                    for (long j = own + 1; j < i && put_at < 0; j++)
                        if (!sts[j]->deleted && sts[j]->size == 0 && back(sts[j]->label)) put_at = j;
                    if (put_at < 0 && back(sts[i]->label)) put_at = i;
                    if (put_at >= 0) {
                        put.index = put_at;
                        put.sts.push_back(padStatement(*sts[i], p.bytes, p.fillFrom, p.loops));
                        break;
                    }
                }
                auto n = padStatement(*sts[i], p.bytes, p.fillFrom, p.loops);
                n->label = sts[i]->label;   // (after the label: on every path to it)
                sts[i]->label.clear();
                put.index = i;
                put.sts.push_back(std::move(n));
                break;
            }
            case Pad::Fill: {
                long i = at(p);
                if (i < 0) { fail(p, "no place for the filler here"); continue; }
                put.index = i + 1;
                put.sts.push_back(padStatement(*sts[i], p.bytes, 0));
                break;
            }
            case Pad::Taken: {
                long i = at(p);
                Statement* b = i >= 0 ? sts[i].get() : nullptr;
                std::string mn = b && b->type == Statement::INSTRUCTION && !b->isSimulatedOp() ? b->instr.mnemonic : "";
                std::transform(mn.begin(), mn.end(), mn.begin(), ::tolower);
                auto inv = inverse.find(mn);
                if (inv == inverse.end() || b->instr.operandTokenIndex < 0 ||
                    b->instr.operand.find('*') != std::string::npos) {
                    fail(p, "a branch whose taken way is the shorter cannot be turned round here");
                    continue;
                }
                // bxx T  ->  b(not xx) L; NOPs; bra T; L:
                std::string name = kPadLabel + std::to_string(++labels);
                auto go = like(*b);
                go->type = Statement::INSTRUCTION;
                go->instr = b->instr;
                go->instr.mnemonic = "bra";
                go->size = 2;
                int ti = parser.addNameToken(name);
                parser.addLabel(name, b->segmentName, b->address + (uint32_t)b->size);
                b->instr.mnemonic = inv->second;
                b->instr.operand = name;
                b->instr.operandTokenIndex = ti;
                b->hasBranchOffset = false;
                put.index = i + 1;
                if (!p.bytes.empty()) put.sts.push_back(padStatement(*b, p.bytes, -1, p.loops));
                put.sts.push_back(std::move(go));
                auto l = like(*b);
                l->type = Statement::NONE;
                l->label = name;
                put.sts.push_back(std::move(l));
                break;
            }
        }
        puts.push_back(std::move(put));
    }
    if (!errors.empty()) throw AsmDiagnostics(errors);
    std::stable_sort(puts.begin(), puts.end(), [](const Put& a, const Put& b) { return a.index > b.index; });
    for (auto& put : puts)
        for (size_t k = put.sts.size(); k-- > 0;) sts.insert(sts.begin() + put.index, std::move(put.sts[k]));
    return true;
}

}  // namespace budget
