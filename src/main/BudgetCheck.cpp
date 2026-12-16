// __budget's check on the code emitted (#773): see BudgetCheck.hpp
#include "BudgetCheck.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

#include "AssemblerOpcodeDatabase.hpp"
#include "AssemblerParser.hpp"
#include "CpuCycles.hpp"
#include "Diagnostic.hpp"
#include "O45Writer.hpp"

namespace budget {
namespace {

struct Op {
    std::string mn;           // lower case
    AddressingMode mode = AddressingMode::NONE;
};

// opcode -> instruction, as objdump45 decodes the 45GS02's: (zp),z rather
// than its flat form (the $EA prefix makes that), lda rather than ldq
const std::map<uint8_t, Op>& opcodes() {
    static const std::map<uint8_t, Op> table = [] {
        std::map<uint8_t, Op> t;
        for (const auto& e : AssemblerOpcodeDatabase::getOpcodeMap()) {
            std::string mn = e.first.first;
            std::transform(mn.begin(), mn.end(), mn.begin(), ::tolower);
            auto it = t.find(e.second);
            if (it != t.end() && (e.first.second == AddressingMode::FLAT_INDIRECT_Z || mn == "ldq" || mn == "stq"))
                continue;
            t[e.second] = {mn, e.first.second};
        }
        return t;
    }();
    return table;
}

int operandSize(AddressingMode mode) {
    switch (mode) {
        case AddressingMode::IMPLIED: case AddressingMode::ACCUMULATOR: return 0;
        case AddressingMode::IMMEDIATE: case AddressingMode::BASE_PAGE: case AddressingMode::BASE_PAGE_X:
        case AddressingMode::BASE_PAGE_Y: case AddressingMode::BASE_PAGE_X_INDIRECT:
        case AddressingMode::BASE_PAGE_INDIRECT_Y: case AddressingMode::BASE_PAGE_INDIRECT_Z:
        case AddressingMode::BASE_PAGE_INDIRECT_SP_Y: case AddressingMode::FLAT_INDIRECT_Z:
        case AddressingMode::RELATIVE: case AddressingMode::STACK_RELATIVE:
            return 1;
        case AddressingMode::IMMEDIATE16: case AddressingMode::ABSOLUTE: case AddressingMode::ABSOLUTE_X:
        case AddressingMode::ABSOLUTE_Y: case AddressingMode::ABSOLUTE_INDIRECT: case AddressingMode::ABSOLUTE_X_INDIRECT:
        case AddressingMode::RELATIVE16: case AddressingMode::STACK_RELATIVE_INDIRECT_Y: case AddressingMode::BASE_PAGE_RELATIVE:
            return 2;
        case AddressingMode::LINEAR_ABSOLUTE: case AddressingMode::LINEAR_ABSOLUTE_X: case AddressingMode::LINEAR_ABSOLUTE_Y:
            return 3;
        default:
            return 0;
    }
}

struct Ins {
    bool ok = false;
    int size = 0;
    int prefix = 0;           // CpuCycles: 1 NOP ([zp],z), 2 NEG NEG (quad), 3 both
    uint8_t opcode = 0;
    Op op;
    int at = 0;               // the opcode's offset in the instruction
};

Ins decode(const std::vector<uint8_t>& b, size_t i) {
    static const std::set<std::string> quad = {"lda", "sta", "cmp", "ora", "inc", "dec", "adc", "sbc", "and",
                                               "eor", "bit", "asl", "lsr", "rol", "ror", "asr"};
    const auto& t = opcodes();
    Ins in;
    size_t j = i;
    if (j + 2 < b.size() && b[j] == 0x42 && b[j + 1] == 0x42) {
        size_t k = j + 2 + (b[j + 2] == 0xEA ? 1 : 0);
        auto q = k < b.size() ? t.find(b[k]) : t.end();
        if (q != t.end() && quad.count(q->second.mn)) {
            in.prefix = b[j + 2] == 0xEA ? 3 : 2;
            j = k;
        }
    }
    if (!in.prefix && j + 1 < b.size() && b[j] == 0xEA) {
        auto f = t.find(b[j + 1]);
        if (f != t.end() && f->second.mode == AddressingMode::BASE_PAGE_INDIRECT_Z) {
            in.prefix = 1;
            j++;
        }
    }
    if (j >= b.size()) return in;
    auto it = t.find(b[j]);
    if (it == t.end()) return in;
    in.at = (int)(j - i);
    in.size = in.at + 1 + operandSize(it->second.mode);
    if (i + in.size > b.size()) return in;
    in.opcode = b[j];
    in.op = it->second;
    in.ok = true;
    return in;
}

// A problem on a path: its message, at an instruction
struct PathError {
    std::string msg;
    uint64_t where;
};

uint64_t key(int seg, uint32_t off) { return ((uint64_t)seg << 32) | off; }
int segOf(uint64_t k) { return (int)(k >> 32); }
uint32_t offOf(uint64_t k) { return (uint32_t)k; }

class Checker {
public:
    Checker(AssemblerParser& p, const std::vector<Segment>& s, const std::vector<std::string>& imports)
        : parser_(p), segs_(s), imports_(imports) {
        for (size_t i = 0; i < segs_.size(); i++) {
            segIndex_[segs_[i].name] = (int)i;
            if (segs_[i].relocs)
                for (const auto& r : *segs_[i].relocs) relocAt_[key((int)i, r.offset)] = &r;
        }
        lines_.resize(segs_.size());
        // (a function's code before its first .loc, its entry: line 0, not
        // the line of the function before it)
        bool entry = false;
        for (const auto& st : parser_.statements) {
            if (st->deleted) continue;
            if (st->type == AssemblerParser::Statement::INSTRUCTION && st->instr.mnemonic == "proc") entry = true;
            if (st->type == AssemblerParser::Statement::DIRECTIVE && st->dir.name == "loc") entry = false;
            if (st->size <= 0 || st->sourceLine <= 0) continue;
            auto si = segIndex_.find(st->segmentName);
            if (si == segIndex_.end()) continue;
            const Segment& g = segs_[si->second];
            if (st->address < g.base || st->address - g.base >= g.body->size()) continue;
            lines_[si->second][st->address - g.base] = entry ? 0 : st->sourceLine;
            if (st->selfModified) selfModified_.insert(key(si->second, st->address - g.base));
        }
    }

    void run() {
        struct Marker { const AssemblerParser::Statement* st; int seg; uint32_t off; long id, cycles, bytes, exact, line, column; std::string file; };
        std::vector<Marker> begins;
        std::map<long, std::set<uint64_t>> ends;
        for (const auto& st : parser_.statements) {
            if (st->deleted || st->type != AssemblerParser::Statement::DIRECTIVE) continue;
            std::string d = st->dir.name;
            std::transform(d.begin(), d.end(), d.begin(), ::tolower);
            if (d != "budget" && d != "endbudget") continue;
            auto si = segIndex_.find(st->segmentName);
            if (si == segIndex_.end()) continue;   // (a segment with no code)
            const Segment& g = segs_[si->second];
            uint32_t off = st->address - g.base;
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
                if (!a.empty()) ends[a[0]].insert(key(si->second, off));
                continue;
            }
            if (a.size() < 5) {
                errors_.push_back(where(st.get(), 0) + "error: .budget takes id, cycles, bytes, exact, line, column, \"file\"");
                continue;
            }
            begins.push_back({st.get(), si->second, off, a[0], a[1], a[2], a[3], a[4], a.size() > 5 ? a[5] : 1,
                              file.empty() ? st->sourceFile : file});
        }
        for (const auto& m : begins) {
            const std::string& file = m.file;
            std::string spec;
            if (m.cycles > 0) spec += "cycles = " + std::to_string(m.cycles);
            if (m.bytes > 0) spec += std::string(spec.empty() ? "" : ", ") + "bytes = " + std::to_string(m.bytes);
            if (m.exact) spec += ", exact";
            std::string head = "__budget(" + spec + ")";
            auto report = [&](Severity sev, const std::string& msg) {
                std::string text = file.empty() ? "cc45: " + std::string(sev == Severity::Error ? "error: " : "note: ") + msg
                                                : formatDiagnostic(file, (int)m.line, (int)std::max(1L, m.column), sev, msg);
                if (sev == Severity::Error) errors_.push_back(text);
                else parser_.addWarning(text);
            };
            if (m.exact) {
                report(Severity::Error, head + ": 'exact' is not supported yet (#773)");
                continue;
            }
            Region r;
            if (m.id != 0) {
                auto e = ends.find(m.id);
                if (e != ends.end()) r.stop = e->second;
            }
            uint64_t start = key(m.seg, m.off);
            long cycles = 0;
            try {
                cycles = walk(r, start);
            } catch (const PathError& pe) {
                calleeOnPath_.clear();
                report(Severity::Error, head + ": " + pe.msg + lineSuffix(pe.where));
                continue;
            }
            long bytes = 0;
            for (const auto& [k, sz] : r.reached) bytes += sz;
            bool bad = false;
            if (m.cycles > 0 && cycles > m.cycles) {
                report(Severity::Error, head + ": the longest path takes " + std::to_string(cycles) + " cycles, " +
                                            std::to_string(cycles - m.cycles) + " over" + breakdown(r, start));
                bad = true;
            }
            if (m.bytes > 0 && bytes > m.bytes) {
                report(Severity::Error, head + ": its code is " + std::to_string(bytes) + " bytes, " +
                                            std::to_string(bytes - m.bytes) + " over");
                bad = true;
            }
            if (!bad && parser_.reportBudget)
                report(Severity::Note, head + ": the longest path takes " + std::to_string(cycles) + " cycles; its code is " +
                                           std::to_string(bytes) + " bytes" + breakdown(r, start));
        }
        if (!errors_.empty()) throw AsmDiagnostics(errors_);
    }

private:
    struct Region {
        std::set<uint64_t> stop;                  // the .endbudget's places
        std::map<uint64_t, long> worst;           // cycles from an instruction to the end
        std::map<uint64_t, uint64_t> next;        // the successor the longest path takes (~0: none)
        std::map<uint64_t, long> own;             // an instruction's cycles on that path (with a call's callee)
        std::map<uint64_t, int> reached;          // the instructions reached: their sizes
        std::set<uint64_t> onPath;
    };

    AssemblerParser& parser_;
    const std::vector<Segment>& segs_;
    const std::vector<std::string>& imports_;
    std::map<std::string, int> segIndex_;
    std::map<uint64_t, const O45Reloc*> relocAt_;
    std::vector<std::map<uint32_t, int>> lines_;   // per segment: an offset -> its C line
    std::set<uint64_t> selfModified_;              // instructions a store writes into (sta lbl+1)
    std::vector<std::string> errors_;
    std::map<uint64_t, long> calleeCycles_;
    std::set<uint64_t> calleeOnPath_;

    std::string where(const AssemblerParser::Statement* st, int) {
        return (st->sourceFile.empty() ? std::string("cc45") : st->sourceFile) + ":" + std::to_string(st->sourceLine) + ": ";
    }

    int lineAt(uint64_t k) {
        const auto& m = lines_[segOf(k)];
        auto it = m.upper_bound(offOf(k));
        if (it == m.begin()) return 0;
        return std::prev(it)->second;
    }

    std::string lineSuffix(uint64_t k) {
        int l = lineAt(k);
        return l > 0 ? " (line " + std::to_string(l) + ")" : " (the function's entry)";
    }

    // the longest path's cycles by C line, the most first (at most four)
    std::string breakdown(const Region& r, uint64_t start) {
        std::map<int, long> byLine;
        std::set<uint64_t> seen;
        for (uint64_t k = start; seen.insert(k).second;) {
            auto o = r.own.find(k);
            if (o == r.own.end()) break;
            byLine[lineAt(k)] += o->second;
            auto n = r.next.find(k);
            if (n == r.next.end() || n->second == ~0ull) break;
            k = n->second;
        }
        std::vector<std::pair<long, int>> v;
        for (const auto& [l, c] : byLine) v.push_back({c, l});
        if (v.empty()) return "";
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
        std::string s = " (";
        for (size_t i = 0; i < v.size() && i < 4; i++)
            s += (i ? ", " : "") + (v[i].second > 0 ? "line " + std::to_string(v[i].second) : std::string("entry")) + ": " +
                 std::to_string(v[i].first);
        if (v.size() > 4) s += ", ...";
        return s + ")";
    }

    uint16_t word(const Segment& g, uint32_t off) {
        return (uint16_t)((*g.body)[off] | ((*g.body)[off + 1] << 8));
    }

    // where a jmp / jsr at k (its operand at k + at + 1) goes: code of this
    // object (true, into to), else a PathError naming the place
    bool target(uint64_t k, const Ins& in, uint64_t& to, const char* what) {
        int si = segOf(k);
        const Segment& g = segs_[si];
        uint32_t opOff = offOf(k) + in.at + 1;
        uint16_t addr = word(g, opOff);
        auto r = relocAt_.find(key(si, opOff));
        if (r == relocAt_.end()) {
            if (selfModified_.count(k))   // (a call through a pointer: its address stored into the jmp)
                throw PathError{"a jump or call through a pointer: its time is not known", k};
            char hex[8];
            snprintf(hex, sizeof hex, "$%04X", addr);
            throw PathError{std::string(what) + " " + hex + ", outside the program: its time is not known", k};
        }
        const O45Reloc& rel = *r->second;
        if (rel.segment == SEG_EXTERNAL) {
            std::string name = rel.symbolIndex < imports_.size() ? imports_[rel.symbolIndex] : "?";
            throw PathError{std::string(what) + " '" + name +
                                "', which is in another file or the library: not supported in a budget yet (#773)", k};
        }
        auto inSeg = [&](int s) {
            const Segment& t = segs_[s];
            return addr >= t.base && addr - t.base < t.body->size();
        };
        int ts = -1;
        if (!rel.baseSeg.empty()) {
            auto it = segIndex_.find(rel.baseSeg);
            if (it != segIndex_.end() && inSeg(it->second)) ts = it->second;
        }
        if (ts < 0 && inSeg(si)) ts = si;
        for (size_t s = 0; ts < 0 && s < segs_.size(); s++) if (inSeg((int)s)) ts = (int)s;
        if (ts < 0) throw PathError{std::string(what) + " an address outside the code", k};
        to = key(ts, addr - segs_[ts].base);
        return true;
    }

    // a called routine's longest path, to its return
    long callee(uint64_t k, uint64_t from) {
        auto c = calleeCycles_.find(k);
        if (c != calleeCycles_.end()) return c->second;
        if (calleeOnPath_.count(k)) throw PathError{"a recursive call: its time is not known", from};
        calleeOnPath_.insert(k);
        Region r;
        long v = walk(r, k);
        calleeOnPath_.erase(k);
        calleeCycles_[k] = v;
        return v;
    }

    long walk(Region& r, uint64_t k) {
        if (r.stop.count(k)) return 0;
        auto w = r.worst.find(k);
        if (w != r.worst.end()) return w->second;
        if (r.onPath.count(k)) throw PathError{"a loop: loops in a budget are not supported yet (#773)", k};
        r.onPath.insert(k);
        const Segment& g = segs_[segOf(k)];
        uint32_t off = offOf(k);
        if (off >= g.body->size()) throw PathError{"a path runs past the end of the code", k};
        Ins in = decode(*g.body, off);
        if (!in.ok) throw PathError{"a path runs into bytes that are not an instruction", k};
        r.reached[k] = in.size;
        cpucycles::Timing t = cpucycles::timing(cpucycles::Clock::Fast, in.opcode, in.op.mn, in.op.mode, in.prefix);
        if (t.cycles == 0) throw PathError{"an instruction whose time is not known (" + in.op.mn + ")", k};
        const std::string& mn = in.op.mn;
        AddressingMode mode = in.op.mode;
        uint64_t fall = key(segOf(k), off + in.size);
        long own = t.cycles, best = 0;
        uint64_t nx = ~0ull;
        auto rel8 = [&](int pos) { return (int8_t)(*g.body)[off + pos]; };
        if (mn == "rts" || mn == "rti" || mn == "rtn" || mn == "brk") {
            best = own;
        } else if (mode == AddressingMode::RELATIVE || mode == AddressingMode::RELATIVE16 ||
                   mode == AddressingMode::BASE_PAGE_RELATIVE) {
            long d = mode == AddressingMode::RELATIVE ? rel8(1)
                   : mode == AddressingMode::RELATIVE16 ? (int16_t)word(g, off + 1) : rel8(2);
            uint64_t to = key(segOf(k), (uint32_t)((long)off + (mode == AddressingMode::BASE_PAGE_RELATIVE ? 3 : 2) + d));
            if (mn == "bsr" || mn == "lbsr") {
                own += callee(to, k);
                best = own + walk(r, fall);
                nx = fall;
            } else if (mn == "bra" || mn == "lbra") {
                best = own + walk(r, to);
                nx = to;
            } else {
                long taken = t.taken + (t.pageCross ? 1 : 0);
                long a = walk(r, fall), b = taken + walk(r, to);
                if (b > a) { best = own + b; nx = to; own += taken; }
                else { best = own + a; nx = fall; }
            }
        } else if (mn == "jmp" && mode == AddressingMode::ABSOLUTE) {
            uint64_t to;
            target(k, in, to, "jumps to");
            best = own + walk(r, to);
            nx = to;
        } else if (mn == "jsr" && mode == AddressingMode::ABSOLUTE) {
            uint64_t to;
            target(k, in, to, "calls");
            own += callee(to, k);
            best = own + walk(r, fall);
            nx = fall;
        } else if (mn == "jmp" || mn == "jsr") {
            throw PathError{"a jump or call through a pointer: its time is not known", k};
        } else {
            best = own + walk(r, fall);
            nx = fall;
        }
        r.onPath.erase(k);
        r.worst[k] = best;
        r.next[k] = nx;
        r.own[k] = own;
        return best;
    }
};

}  // namespace

void check(AssemblerParser& parser, const std::vector<Segment>& segments, const std::vector<std::string>& imports) {
    bool any = false;
    for (const auto& st : parser.statements)
        if (!st->deleted && st->type == AssemblerParser::Statement::DIRECTIVE && st->dir.name == "budget") { any = true; break; }
    if (!any) return;
    Checker(parser, segments, imports).run();
}

}  // namespace budget
