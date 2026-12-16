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

// A problem on a path: its message, at an instruction (external: a call or
// jump into another object, which ln45 can follow)
struct PathError {
    std::string msg;
    uint64_t where;
    bool external = false;
    int callLine = -1;        // (in code with no line of the budget's) the line of the call that got there
};

uint64_t key(int seg, uint32_t off) { return ((uint64_t)seg << 32) | off; }
int segOf(uint64_t k) { return (int)(k >> 32); }
uint32_t offOf(uint64_t k) { return (uint32_t)k; }

class Checker {
public:
    Checker(const Input& in, bool notes) : in_(in), segs_(in.segments), notes_(notes) {
        for (size_t i = 0; i < segs_.size(); i++)
            if (segs_[i].relocs)
                for (const auto& r : *segs_[i].relocs) relocAt_[key((int)i, r.offset)] = &r;
    }

    Result run() {
        for (size_t mi = 0; mi < in_.markers.size(); mi++) {
            const Marker& m = in_.markers[mi];
            const std::string& file = m.file;
            std::string spec;
            if (m.cycles > 0) spec += "cycles = " + std::to_string(m.cycles);
            if (m.bytes > 0) spec += std::string(spec.empty() ? "" : ", ") + "bytes = " + std::to_string(m.bytes);
            if (m.exact) spec += ", exact";
            std::string head = "__budget(" + spec + ")";
            auto report = [&](Severity sev, const std::string& msg) {
                std::string text = file.empty() ? "cc45: " + std::string(sev == Severity::Error ? "error: " : "note: ") + msg
                                                : formatDiagnostic(file, (int)m.line, (int)std::max(1L, m.column), sev, msg);
                (sev == Severity::Error ? out_.errors : out_.notes).push_back(text);
            };
            if (m.exact) {
                report(Severity::Error, head + ": 'exact' is not supported yet (#773)");
                continue;
            }
            Region r;
            for (uint32_t e : m.ends) r.stop.insert(key(m.seg, e));
            uint64_t start = key(m.seg, m.off);
            long cycles = 0;
            try {
                cycles = walk(r, start);
            } catch (const PathError& pe) {
                calleeOnPath_.clear();
                if (pe.external && !in_.linked) {   // (ln45 follows it)
                    out_.deferred.push_back(mi);
                    continue;
                }
                report(Severity::Error, head + ": " + pe.msg + lineSuffix(pe));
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
            if (!bad && notes_)
                report(Severity::Note, head + ": the longest path takes " + std::to_string(cycles) + " cycles; its code is " +
                                           std::to_string(bytes) + " bytes" + breakdown(r, start));
        }
        return out_;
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

    const Input& in_;
    const std::vector<Segment>& segs_;
    bool notes_;
    Result out_;
    std::map<uint64_t, const O45Reloc*> relocAt_;
    std::map<uint64_t, long> calleeCycles_;
    std::set<uint64_t> calleeOnPath_;

    int lineAt(uint64_t k) {
        if ((size_t)segOf(k) >= in_.lines.size()) return -1;
        const auto& m = in_.lines[segOf(k)];
        auto it = m.upper_bound(offOf(k));
        if (it == m.begin()) return -1;
        return std::prev(it)->second;
    }

    static std::string lineName(int l) {
        return l > 0 ? "line " + std::to_string(l) : l == 0 ? std::string("entry") : std::string("other code");
    }

    std::string lineSuffix(const PathError& pe) {
        int l = lineAt(pe.where);
        if (l > 0) return " (line " + std::to_string(l) + ")";
        if (l == 0) return " (the function's entry)";
        // (code of another object: the routine, and the call that got there)
        std::string s = " (in ";
        const std::string* name = nullptr;
        for (const auto& [at, n] : in_.names)
            if (at.first == segOf(pe.where) && at.second <= offOf(pe.where)) name = &n;
        s += name ? "'" + *name + "'" : std::string("code linked from elsewhere");
        if (pe.callLine > 0) s += ", called on line " + std::to_string(pe.callLine);
        else if (pe.callLine == 0) s += ", called in the function's entry";
        return s + ")";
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
        if (byLine.empty() || byLine.rbegin()->first <= 0) return "";   // (no C line in it: code written by hand)
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) {
            if (a.first != b.first) return a.first > b.first;
            if ((a.second > 0) != (b.second > 0)) return a.second > 0;   // (lines before entry / other code)
            return a.second > 0 ? a.second < b.second : a.second > b.second;
        });
        std::string s = " (";
        for (size_t i = 0; i < v.size() && i < 4; i++)
            s += (i ? ", " : "") + lineName(v[i].second) + ": " + std::to_string(v[i].first);
        if (v.size() > 4) s += ", ...";
        return s + ")";
    }

    uint16_t word(const Segment& g, uint32_t off) {
        return (uint16_t)((*g.body)[off] | ((*g.body)[off + 1] << 8));
    }

    static std::string hex4(uint16_t a) {
        char hex[8];
        snprintf(hex, sizeof hex, "$%04X", a);
        return hex;
    }

    // where a jmp / jsr at k (its operand at k + at + 1) goes: into code
    // given (into to), else a PathError naming the place
    void target(uint64_t k, const Ins& in, uint64_t& to, const char* what) {
        int si = segOf(k);
        const Segment& g = segs_[si];
        uint32_t opOff = offOf(k) + in.at + 1;
        uint16_t addr = word(g, opOff);
        if (in_.selfModified.count({si, offOf(k)}))   // (a call through a pointer: its address stored into the jmp)
            throw PathError{"a jump or call through a pointer: its time is not known", k};
        auto inSeg = [&](int s) {
            const Segment& t = segs_[s];
            return addr >= t.base && addr - t.base < t.body->size();
        };
        if (in_.linked) {
            // (the program linked: the operand is where it goes, also from the
            // code ln45 makes, a thunk's; the place running it preferred)
            int ts = inSeg(si) ? si : -1;
            for (size_t s = 0; ts < 0 && s < segs_.size(); s++) if (inSeg((int)s)) ts = (int)s;
            if (ts < 0)
                throw PathError{std::string(what) + " " + hex4(addr) + ", outside the program: its time is not known", k};
            to = key(ts, addr - segs_[ts].base);
            return;
        }
        auto r = relocAt_.find(key(si, opOff));
        if (r == relocAt_.end())
            throw PathError{std::string(what) + " " + hex4(addr) + ", outside the program: its time is not known", k};
        const O45Reloc& rel = *r->second;
        if (rel.segment == SEG_EXTERNAL) {
            std::string name = rel.symbolIndex < in_.imports.size() ? in_.imports[rel.symbolIndex] : "?";
            throw PathError{std::string(what) + " '" + name + "', which is in another file or the library", k, true};
        }
        int ts = -1;
        if (!rel.baseSeg.empty())
            for (size_t s = 0; s < segs_.size() && ts < 0; s++)
                if (segs_[s].name == rel.baseSeg && inSeg((int)s)) ts = (int)s;
        if (ts < 0 && inSeg(si)) ts = si;
        for (size_t s = 0; ts < 0 && s < segs_.size(); s++) if (inSeg((int)s)) ts = (int)s;
        if (ts < 0)
            throw PathError{std::string(what) + " " + hex4(addr) + ", outside the program's code: its time is not known", k};
        to = key(ts, addr - segs_[ts].base);
    }

    // a called routine's longest path, to its return
    long callee(uint64_t k, uint64_t from) {
        auto c = calleeCycles_.find(k);
        if (c != calleeCycles_.end()) return c->second;
        if (calleeOnPath_.count(k)) throw PathError{"a recursive call: its time is not known", from};
        calleeOnPath_.insert(k);
        Region r;
        long v;
        try {
            v = walk(r, k);
        } catch (PathError& pe) {
            // (a problem in code of another object: the call into it, from the budget's)
            if (lineAt(pe.where) < 0 && pe.callLine < 0) pe.callLine = lineAt(from);
            throw;
        }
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
            try {
                best = own + walk(r, to);
            } catch (PathError& pe) {
                // (a tail call into code of another object: the line of the jump)
                if (lineAt(pe.where) < 0 && pe.callLine < 0 && lineAt(k) >= 0) pe.callLine = lineAt(k);
                throw;
            }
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

void put32(std::vector<uint8_t>& p, uint32_t v) { for (int i = 0; i < 4; i++) p.push_back((uint8_t)(v >> (8 * i))); }
uint32_t get32(const std::vector<uint8_t>& p, size_t& i) {
    uint32_t v = p[i] | (p[i + 1] << 8) | (p[i + 2] << 16) | ((uint32_t)p[i + 3] << 24);
    i += 4;
    return v;
}

}  // namespace

Result run(const Input& in, bool notes) { return Checker(in, notes).run(); }

// OPT_BUDGET records (O45Types.hpp): a kind byte, then
//   'F' the file of the budgets after it (NUL-terminated)
//   'B' a budget: offset(4) cycles(4) bytes(4) flags(1: bit 0 exact) line(4)
//       column(2) count(1), then count offsets(4) of its ends
//   'E' more ends of the last budget: offsets(4)
//   'L' the line map: offset(4) line(4, signed) pairs, where the line changes
//   'S' the instructions a store writes into: offsets(4)
std::vector<std::vector<uint8_t>> encode(const std::vector<Marker>& markers, const std::map<uint32_t, int>& lines,
                                         const std::set<uint32_t>& selfModified) {
    std::vector<std::vector<uint8_t>> recs;
    const size_t max = O45_OPT_PAYLOAD_MAX;
    std::string file;
    bool first = true;
    for (const auto& m : markers) {
        if (first || m.file != file) {
            file = m.file;
            first = false;
            std::vector<uint8_t> f{'F'};
            std::string name = file.size() > max - 2 ? file.substr(file.size() - (max - 2)) : file;
            f.insert(f.end(), name.begin(), name.end());
            f.push_back(0);
            recs.push_back(f);
        }
        std::vector<uint8_t> b{'B'};
        put32(b, m.off);
        put32(b, (uint32_t)m.cycles);
        put32(b, (uint32_t)m.bytes);
        b.push_back(m.exact ? 1 : 0);
        put32(b, (uint32_t)m.line);
        b.push_back((uint8_t)m.column);
        b.push_back((uint8_t)(m.column >> 8));
        size_t n = std::min(m.ends.size(), (max - b.size() - 1) / 4);
        b.push_back((uint8_t)n);
        for (size_t i = 0; i < n; i++) put32(b, m.ends[i]);
        recs.push_back(b);
        for (size_t i = n; i < m.ends.size();) {
            std::vector<uint8_t> e{'E'};
            for (; i < m.ends.size() && e.size() + 4 <= max; i++) put32(e, m.ends[i]);
            recs.push_back(e);
        }
    }
    std::vector<uint8_t> l{'L'};
    int last = -2;
    for (const auto& [off, line] : lines) {
        if (line == last) continue;
        last = line;
        if (l.size() + 8 > max) { recs.push_back(l); l = {'L'}; }
        put32(l, off);
        put32(l, (uint32_t)line);
    }
    if (l.size() > 1) recs.push_back(l);
    std::vector<uint8_t> sm{'S'};
    for (uint32_t off : selfModified) {
        if (sm.size() + 4 > max) { recs.push_back(sm); sm = {'S'}; }
        put32(sm, off);
    }
    if (sm.size() > 1) recs.push_back(sm);
    return recs;
}

bool decode(const std::vector<std::vector<uint8_t>>& records, ObjectBudgets& out) {
    std::string file;
    for (const auto& p : records) {
        if (p.empty()) return false;
        size_t i = 1;
        switch (p[0]) {
            case 'F':
                file.clear();
                while (i < p.size() && p[i]) file += (char)p[i++];
                break;
            case 'B': {
                if (p.size() < 21) return false;
                Marker m;
                m.off = get32(p, i);
                m.cycles = (long)get32(p, i);
                m.bytes = (long)get32(p, i);
                m.exact = p[i++] & 1;
                m.line = (long)get32(p, i);
                m.column = p[i] | (p[i + 1] << 8);
                i += 2;
                size_t n = p[i++];
                if (i + 4 * n > p.size()) return false;
                for (size_t k = 0; k < n; k++) m.ends.push_back(get32(p, i));
                m.file = file;
                out.markers.push_back(m);
                break;
            }
            case 'E':
                if (out.markers.empty()) return false;
                while (i + 4 <= p.size()) out.markers.back().ends.push_back(get32(p, i));
                break;
            case 'L':
                while (i + 8 <= p.size()) {
                    uint32_t off = get32(p, i);
                    out.lines[off] = (int)get32(p, i);
                }
                break;
            case 'S':
                while (i + 4 <= p.size()) out.selfModified.insert(get32(p, i));
                break;
            default:
                return false;
        }
    }
    return true;
}
}  // namespace budget
