// __budget's check on the code emitted (#773): see BudgetCheck.hpp
#include "BudgetCheck.hpp"

#include <algorithm>
#include <climits>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <tuple>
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

const long NEG = LONG_MIN / 4;   // no such path (in a loop's way round: one that leaves it)
long plus(long a, long b) { return a <= NEG / 2 || b <= NEG / 2 ? NEG : a + b; }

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
            if (m.stack > 0) spec += std::string(spec.empty() ? "" : ", ") + "stack = " + std::to_string(m.stack);
            if (m.zp > 0) spec += std::string(spec.empty() ? "" : ", ") + "zp = " + std::to_string(m.zp);
            if (m.total > 0) spec += std::string(spec.empty() ? "" : ", ") + "total_bytes = " + std::to_string(m.total);
            if (m.exact) spec += ", exact";
            std::string head = "__budget(" + spec + ")";
            auto report = [&](Severity sev, const std::string& msg) {
                std::string text = file.empty() ? "cc45: " + std::string(sev == Severity::Error ? "error: " : "note: ") + msg
                                                : formatDiagnostic(file, (int)m.line, (int)std::max(1L, m.column), sev, msg);
                (sev == Severity::Error ? out_.errors : out_.notes).push_back(text);
            };
            std::set<uint64_t> stop;
            for (uint32_t e : m.ends) stop.insert(key(m.seg, e));
            uint64_t start = key(m.seg, m.off);
            Region* top = nullptr;
            long cycles = 0, stack = 0, total = 0;
            std::set<int> zp;
            std::string parts;   // (total_bytes: the routines' bytes)
            // (cycles and bytes: their limits; stack and zp: theirs, a budget
            // of only those not timed)
            bool timed = m.cycles > 0 || m.bytes > 0;
            try {
                top = topRegion(start, stop);
                if (timed) cycles = arrive(*top, start);
                if (m.stack > 0) {
                    Depth d = stackArrive(*top, start);
                    stack = none(d) ? 0 : d.peak;
                }
                if (m.zp > 0) {
                    std::set<uint64_t> done;
                    footprint(top->g, zp, done);
                }
                if (m.total > 0) total = totalBytes(top->g, start, parts);
            } catch (const PathError& pe) {
                calleeOnPath_.clear();
                calleeStackOnPath_.clear();
                if (pe.external && !in_.linked) {   // (ln45 follows it)
                    out_.deferred.push_back(mi);
                    continue;
                }
                report(Severity::Error, head + ": " + pe.msg + lineSuffix(pe));
                continue;
            }
            long bytes = codeBytes(*top->g);
            // (stack and zp: always the most, exact or not)
            bool over = false;
            if (m.stack > 0 && stack > m.stack) {
                report(Severity::Error, head + ": its stack use is " + std::to_string(stack) + " bytes, " +
                                            std::to_string(stack - m.stack) + " over");
                over = true;
            }
            if (m.zp > 0 && (long)zp.size() > m.zp) {
                report(Severity::Error, head + ": it uses " + std::to_string(zp.size()) + " base-page bytes (" + zpRanges(zp) +
                                            "), " + std::to_string((long)zp.size() - m.zp) + " over");
                over = true;
            }
            if (m.total > 0 && total > m.total) {
                report(Severity::Error, head + ": its code and the routines it calls are " + std::to_string(total) +
                                            " bytes, " + std::to_string(total - m.total) + " over (" + parts + ")");
                over = true;
            }
            std::string extra;   // (a note's: the stack's, the base page's and the code's in all)
            if (m.stack > 0) extra += "its stack use is " + std::to_string(stack) + " bytes";
            if (m.zp > 0)
                extra += std::string(extra.empty() ? "" : "; ") + "it uses " + std::to_string(zp.size()) + " base-page byte" +
                         (zp.size() == 1 ? "" : "s") + (zp.empty() ? std::string() : " (" + zpRanges(zp) + ")");
            if (m.total > 0)
                extra += std::string(extra.empty() ? "" : "; ") + "its code and the routines it calls are " +
                         std::to_string(total) + " bytes (" + parts + ")";
            if (m.exact) {
                exactCheck(m, top, start, bytes, head, report, over, extra);
                continue;
            }
            if (!timed) {
                if (!over && notes_) report(Severity::Note, head + ": " + extra);
                continue;
            }
            bool bad = over;
            if (m.cycles > 0 && cycles > m.cycles) {
                report(Severity::Error, head + ": the longest path takes " + std::to_string(cycles) + " cycles, " +
                                            std::to_string(cycles - m.cycles) + " over" + breakdown(top, start));
                bad = true;
            }
            if (m.bytes > 0 && bytes > m.bytes) {
                report(Severity::Error, head + ": its code is " + std::to_string(bytes) + " bytes, " +
                                            std::to_string(bytes - m.bytes) + " over");
                bad = true;
            }
            if (!bad && notes_)
                report(Severity::Note, head + ": the longest path takes " + std::to_string(cycles) + " cycles; its code is " +
                                           std::to_string(bytes) + " bytes" + (extra.empty() ? "" : "; " + extra) +
                                           breakdown(top, start));
        }
        return out_;
    }

    // exact (ca45): the padding that brings each exact budget nearer its
    // limits (none: they are met, or an error says why they cannot be)
    std::vector<Pad> plan(std::vector<std::string>& errors) {
        extCalls_ = true;   // (a call into another object whose time is given: that time, #1185)
        std::vector<Pad> pads;
        std::vector<std::pair<size_t, size_t>> mine(in_.markers.size(), {0, 0});   // each marker's pads
        for (size_t mi = 0; mi < in_.markers.size(); mi++) {
            const Marker& m = in_.markers[mi];
            if (!m.exact) continue;
            mine[mi].first = pads.size();
            struct Mark {   // (the pads planned for this marker: to the end of its turn)
                std::vector<std::pair<size_t, size_t>>& v; size_t i; std::vector<Pad>& p;
                ~Mark() { v[i].second = p.size(); }
            } mark{mine, mi, pads};
            std::string spec;
            if (m.cycles > 0) spec += "cycles = " + std::to_string(m.cycles);
            if (m.bytes > 0) spec += std::string(spec.empty() ? "" : ", ") + "bytes = " + std::to_string(m.bytes);
            std::string head = "__budget(" + spec + ", exact)";
            auto report = [&](const std::string& msg) {
                errors.push_back(m.file.empty() ? "cc45: error: " + msg
                                                : formatDiagnostic(m.file, (int)m.line, (int)std::max(1L, m.column),
                                                                   Severity::Error, msg));
            };
            std::set<uint64_t> stop;
            for (uint32_t e : m.ends) stop.insert(key(m.seg, e));
            uint64_t start = key(m.seg, m.off);
            Region* top = nullptr;
            long cycles = -1;
            try {
                top = topRegion(start, stop);
                arrive(*top, start);
                if (m.cycles > 0) {
                    std::vector<Pad> edges;
                    ownSeg_ = m.seg;
                    ownLo_ = m.off;
                    ownHi_ = m.ownEnd;
                    long total = evenAt(*top, start, edges);
                    if (total <= m.cycles && !edges.empty()) {   // (the start's padding once the ways are even)
                        // (a place two regions pad, a loop's ways round and
                        // out: once; the next round evens what is left)
                        std::set<std::tuple<int, int, uint32_t>> seen;
                        for (const Pad& e : edges)
                            if (seen.insert({(int)e.kind, e.seg, e.off}).second) pads.push_back(e);
                        continue;
                    }
                    if (total > m.cycles) {   // (padding only adds: over now, over then)
                        long longest = spanAt(*top, start).hi;
                        report(head + (total == longest ? ": the longest path takes " + std::to_string(total) + " cycles, "
                                                        : ": its paths evened out take " + std::to_string(total) +
                                                              " cycles (the longest " + std::to_string(longest) + "), ") +
                               std::to_string(total - m.cycles) + " over" + breakdown(top, start));
                        continue;
                    }
                    cycles = m.cycles - total;
                }
            } catch (const PathError& pe) {
                calleeOnPath_.clear();
                report(head + ": " + (pe.external ? pe.msg + ", and ca45 is not given its time: exact pads a call into "
                                                             "another object only when it is (ca45 --call-times=FILE)"
                                                  : pe.msg) + lineSuffix(pe));
                continue;
            }
            long bytes = -1;
            if (m.bytes > 0) {
                long b = codeBytes(*top->g);
                if (b > m.bytes) {
                    report(head + ": its code is " + std::to_string(b) + " bytes, " + std::to_string(b - m.bytes) + " over");
                    continue;
                }
                bytes = m.bytes - b;
            }
            if (cycles <= 0 && bytes <= 0) continue;
            // (a routine's code whose last instruction cannot run on: the
            // filler after it; no time)
            uint64_t last = 0;
            bool canFill = false;
            if (m.ends.empty()) {
                for (const auto& [k, sz] : top->g->sizes)
                    if (segOf(k) == m.seg && offOf(k) < m.ownEnd) last = std::max(last, k);
                Ins in = decode(*segs_[segOf(last)].body, offOf(last));
                const std::string& mn = in.op.mn;
                canFill = in.ok && (mn == "rts" || mn == "rti" || mn == "rtn" ||
                                    ((mn == "jmp" || mn == "bra" || mn == "lbra") && !in.prefix));
            }
            Pad p;
            p.kind = Pad::Entry;
            p.seg = m.seg;
            p.off = m.off;
            bool zpz = isZpz(start);
            std::string why;
            if (cycles < 0 || (canFill && bytes >= cycles)) {
                // (bytes only, or room after the code: the cycles at the start, the rest filler)
                // (bytes only: NOPs, as many as the bytes; cycles: a delay)
                long c = cycles < 0 ? (canFill ? 0 : bytes) : cycles;
                bool ok = cycles < 0 ? nopDelay(c, zpz, p.bytes) : delay(c, zpz, p.bytes, p.loops);
                if (!ok) why = "a NOP cannot go before an instruction with a (zp),z operand";
                long f = bytes - (long)p.bytes.size();
                if (why.empty() && f > 0) {
                    Pad fp;
                    fp.kind = Pad::Fill;
                    fp.seg = segOf(last);
                    fp.off = offOf(last);
                    fp.bytes.assign((size_t)f, 0xEA);
                    pads.push_back(fp);
                }
            } else if (bytes < 0) {
                if (!delay(cycles, zpz, p.bytes, p.loops)) why = "a NOP cannot go before an instruction with a (zp),z operand";
            } else if (bytes == cycles) {
                if (!nopDelay(cycles, zpz, p.bytes)) why = "a NOP cannot go before an instruction with a (zp),z operand";
            } else if (bytes > cycles) {
                // NOPs, then a bra over the filler (4 cycles)
                long f = bytes - cycles + 2;
                if (cycles < 4 || f > 127) {
                    why = std::to_string(bytes) + " more bytes in only " + std::to_string(cycles) + " more cycles";
                } else {
                    p.bytes.assign((size_t)(cycles - 4), 0xEA);
                    p.bytes.push_back(0x80);
                    p.bytes.push_back((uint8_t)f);
                    p.fillFrom = (int)p.bytes.size();
                    p.bytes.insert(p.bytes.end(), (size_t)f, 0xEA);
                }
            } else {
                // more cycles than bytes: k delay loops (9 bytes, 19 to 1294
                // cycles each, 4 more than a multiple of 5), then bra *+2 (2
                // bytes, 4 cycles) and php plp (2 bytes, 7 cycles) for the
                // cycles over a NOP's one; the fewest loops
                bool ok = false;
                for (long k = 0; !ok && 9 * k <= bytes; k++) {
                    long b = bytes - 9 * k;
                    for (long e = 0; !ok && 2 * e <= 5 * b; e++) {   // (the mix's cycles over its bytes)
                        long L = cycles - b - e;                    // (the loops')
                        if (k == 0 ? L != 0 : (L < 19 * k || L > 1294 * k || (L - 4 * k) % 5 != 0)) continue;
                        for (long q = e / 5; q >= 0 && !ok; q--) {
                            long rest = e - 5 * q;
                            if (rest % 2) continue;
                            long a = rest / 2, n = b - 2 * a - 2 * q;
                            if (n < 0) break;   // (fewer php plp: more bytes)
                            p.bytes.assign((size_t)n, 0xEA);
                            for (long i = 0; i < a; i++) { p.bytes.push_back(0x80); p.bytes.push_back(0x00); }
                            for (long i = 0; i < q; i++) { p.bytes.push_back(0x08); p.bytes.push_back(0x28); }
                            // (the loops' cycles shared: each 19 + 5j)
                            long extra = (L - 19 * k) / 5;
                            for (long i = 0; i < k; i++) {
                                long j = std::min(255L, extra);
                                extra -= j;
                                delayLoop(19 + 5 * j, p.bytes, p.loops);
                            }
                            ok = true;
                        }
                    }
                }
                if (!ok) why = std::to_string(cycles) + " more cycles in only " + std::to_string(bytes) + " more bytes";
            }
            if (!why.empty()) {
                report(head + ": the code cannot be padded to its limits: " + why);
                continue;
            }
            p.start = true;
            p.marker = m.id;
            if (!p.bytes.empty()) pads.push_back(p);
        }
        // (a budget with an exact block in it that is padded this round:
        // not yet, its time then is not its time now; the next round, #1159)
        auto end = [](const Marker& m) {
            uint32_t e = 0;
            for (uint32_t x : m.ends) e = std::max(e, x);
            return m.ends.empty() ? m.ownEnd : e;
        };
        std::vector<bool> wait(in_.markers.size(), false);
        for (size_t o = 0; o < in_.markers.size(); o++) {
            if (mine[o].first == mine[o].second) continue;
            const Marker& M = in_.markers[o];
            for (size_t n = 0; n < in_.markers.size() && !wait[o]; n++) {
                const Marker& N = in_.markers[n];
                if (n == o || mine[n].first == mine[n].second || N.seg != M.seg || N.ends.empty()) continue;
                bool after = N.off > M.off || (N.off == M.off && n > o);
                if (after && end(N) <= end(M)) wait[o] = true;
            }
        }
        std::vector<Pad> out;
        for (size_t mi = 0; mi < in_.markers.size(); mi++)
            if (!wait[mi])
                for (size_t k = mine[mi].first; k < mine[mi].second; k++) out.push_back(std::move(pads[k]));
        return out;
    }

    // a routine's time from its first instruction to its return (#1185)
    CallTime timeOf(const std::string& name, uint64_t k) {
        CallTime t;
        t.name = name;
        try {
            Span sp = calleeSpan(k, k);
            if (sp.none) throw PathError{"no path returns", k};
            t.known = true;
            t.lo = sp.lo;
            t.hi = sp.hi;
        } catch (const PathError& pe) {
            calleeOnPath_.clear();
            std::string w = pe.msg;
            for (const char* cut : {" (", ": its time is not known"}) {
                size_t at = w.find(cut);
                if (at != std::string::npos) w.erase(at);
            }
            t.why = w.size() > 160 ? w.substr(0, 160) : w;
        }
        return t;
    }

    // (#1235) a routine's stack and base-page use, leniently (Usage). An
    // error leaves the walker's caches unreliable: the caller makes a new
    // Checker after one (failed)
    Usage useOf(const std::string& name, uint64_t k, bool& failed) {
        Usage u;
        u.name = name;
        lenient_ = true;
        failed = false;
        auto why = [](std::string w, const char* tail) {
            size_t at = w.find(tail);
            if (at != std::string::npos) w.erase(at);
            at = w.find(" (");
            if (at != std::string::npos) w.erase(at);
            return w.size() > 160 ? w.substr(0, 160) : w;
        };
        notes_stack_.push_back({});
        try {
            u.stack = calleeStack(k, k);
            u.stackKnown = true;
        } catch (const PathError& pe) {
            u.stackWhy = why(pe.msg, ": its stack use is not known");
            failed = true;
        }
        u.partial = notes_stack_.back();
        notes_stack_.clear();
        try {   // (the base page's walk is its own: also after a stack error)
            std::set<int> bytes;
            std::set<uint64_t> done{k};
            notes_stack_.push_back({});
            footprint(graph(k, {}), bytes, done);
            u.zp = (long)bytes.size();
            u.zpKnown = true;
            u.partial.insert(notes_stack_.back().begin(), notes_stack_.back().end());
        } catch (const PathError& pe) {
            u.zpWhy = why(pe.msg, ": the base-page bytes it uses are not known");
            failed = true;
        }
        notes_stack_.clear();
        return u;
    }

private:
    struct Region;
    // (#1235) the lenient walk's shortcuts: a set per routine being measured
    bool lenient_ = false;
    std::vector<std::set<std::string>> notes_stack_;
    std::map<uint64_t, std::set<std::string>> calleeNotes_;
    void note(const std::string& n) {
        if (!notes_stack_.empty()) notes_stack_.back().insert(n);
    }

    // The instructions a routine's paths (or a budget's, to its .endbudget)
    // reach, and its natural loops: a jump back to an instruction that every
    // path to the jump passes (its dominator), the loop's header
    struct Graph {
        std::set<uint64_t> stop;                          // the .endbudget's places
        std::map<uint64_t, std::vector<uint64_t>> succ;
        std::map<uint64_t, int> sizes;                    // the instructions: their sizes
        std::map<uint64_t, std::set<uint64_t>> loops;     // a header -> its loop's instructions (the header too)
        std::map<uint64_t, Region*> rounds;               // a header -> the region of its way round
    };

    // Where the paths are followed. Top: a routine's (a budget's) paths, to a
    // return or the .endbudget. Round: a loop's, from its header back to it
    // (a path out of the loop: none). Out: a loop's, from its header out of it
    // (then on as the parent region goes; back to the header: none)
    struct Loop { Region* round; Region* out; long n; };
    struct Region {
        enum Mode { Top, Round, Out } mode = Top;
        Graph* g = nullptr;
        uint64_t header = ~0ull;
        const std::set<uint64_t>* body = nullptr;
        Region* parent = nullptr;
        std::map<uint64_t, long> worst;           // cycles from an instruction on
        std::map<uint64_t, uint64_t> next;        // the successor the longest path takes (~0: none)
        std::map<uint64_t, long> own;             // an instruction's cycles on that path (with a call's callee)
        std::set<uint64_t> onPath;
        std::map<uint64_t, Region*> outs;         // a loop's header -> its Out region, in this one
        std::map<uint64_t, Loop> loops;           // a loop's header, reached in this region: how it was counted
        std::map<uint64_t, long> loopCycles;
        // (exact) the shortest and longest paths on, the cycles on once evened out
        std::map<uint64_t, std::pair<long, long>> spans;
        std::set<uint64_t> spanOnPath, evenOnPath;
        std::map<uint64_t, long> even;
        // (stack = n) from an instruction on: the most bytes below the stack
        // pointer it had there, and (a way round) the most pushed once back
        std::map<uint64_t, std::pair<long, long>> stack, loopStack;
        std::set<uint64_t> stackOnPath;
    };

    // the budget's bytes: its instructions', and the filler right after them
    long codeBytes(const Graph& g) {
        long bytes = 0;
        std::set<uint64_t> ends;
        for (const auto& [k, sz] : g.sizes) {
            bytes += sz;
            ends.insert(k + (uint64_t)sz);
        }
        for (const auto& [at, n] : in_.fill) {   // (in order: filler after filler too)
            uint64_t k = key(at.first, at.second);
            if (!ends.count(k)) continue;
            bytes += n;
            ends.insert(k + n);
        }
        return bytes;
    }

    bool isZpz(uint64_t k) {
        const Segment& g = segs_[segOf(k)];
        if (offOf(k) >= g.body->size()) return false;
        Ins in = decode(*g.body, offOf(k));
        return in.ok && in.op.mode == AddressingMode::BASE_PAGE_INDIRECT_Z;
    }

    // a delay loop of c cycles (19 to 1294): php 3, phx 3, ldx #n 2, dex 1
    // and bne 4 (n - 1) times, then dex and bne 2, plx 4, plp 4: 14 + 5n in
    // 9 bytes, the registers and flags as they were (2 bytes below the stack
    // pointer written); the rest (c - 14) % 5 NOPs before it
    static void delayLoop(long c, std::vector<uint8_t>& out, std::vector<std::pair<uint32_t, uint32_t>>& loops) {
        long n = (c - 14) / 5, r = (c - 14) % 5;
        out.insert(out.end(), (size_t)r, 0xEA);
        loops.push_back({(uint32_t)out.size() + 4, (uint32_t)n});
        const uint8_t seq[] = {0x08, 0xDA, 0xA2, (uint8_t)(n & 0xFF), 0xCA, 0xD0, 0xFD, 0xFA, 0x28};
        out.insert(out.end(), seq, seq + sizeof seq);
    }

    // c cycles of code that changes nothing: NOPs, from 19 delay loops (each
    // 1294 at most: as many as that needs, the cycles shared); before a
    // (zp),z instruction (a NOP there would make it [zp],z) the last 4 a bra
    // *+2 (a loop ends in plp)
    static bool delay(long c, bool zpz, std::vector<uint8_t>& out, std::vector<std::pair<uint32_t, uint32_t>>& loops) {
        out.clear();
        loops.clear();
        if (c < 19) return nopDelay(c, zpz, out);
        long k = (c + 1293) / 1294;
        for (long i = 0; i < k; i++) delayLoop(c / k + (i < c % k ? 1 : 0), out, loops);
        return true;
    }

    // c cycles of NOPs (as many bytes; before a (zp),z instruction the last
    // 4 a bra *+2)
    static bool nopDelay(long c, bool zpz, std::vector<uint8_t>& out) {
        out.clear();
        if (c <= 0) return true;
        if (!zpz) {
            out.assign((size_t)c, 0xEA);
            return true;
        }
        if (c < 4) return false;
        out.assign((size_t)(c - 4), 0xEA);
        out.push_back(0x80);
        out.push_back(0x00);
        return true;
    }

    // the shortest and the longest path on from k (exact; none: no path,
    // as from a loop's way round out of it)
    struct Span { long lo = 0, hi = 0; bool none = false; };
    static Span plusSpan(long c, Span s) { return s.none ? s : Span{c + s.lo, c + s.hi}; }
    static Span either(Span a, Span b) {
        if (a.none) return b;
        if (b.none) return a;
        return {std::min(a.lo, b.lo), std::max(a.hi, b.hi)};
    }

    struct Step {
        enum Kind { Ret, Next, Jump, Cond } kind = Next;
        long own = 0, taken = 0;
        Span call;                  // (a call: its callee's; a tail jump into another object: its routine's)
        uint64_t fall = 0, to = 0, callee = ~0ull;
        AddressingMode mode = AddressingMode::NONE;
    };

    Step step(uint64_t k) {
        Step s;
        const Segment& g = segs_[segOf(k)];
        uint32_t off = offOf(k);
        if (off >= g.body->size()) throw PathError{"a path runs past the end of the code", k};
        Ins in = decode(*g.body, off);
        if (!in.ok) throw PathError{"a path runs into bytes that are not an instruction", k};
        cpucycles::Timing t = cpucycles::timing(cpucycles::Clock::Fast, in.opcode, in.op.mn, in.op.mode, in.prefix);
        if (t.cycles == 0) throw PathError{"an instruction whose time is not known (" + in.op.mn + ")", k};
        const std::string& mn = in.op.mn;
        s.own = t.cycles;
        s.mode = in.op.mode;
        s.fall = key(segOf(k), off + in.size);
        if (mn == "rts" || mn == "rti" || mn == "rtn" || mn == "brk") {
            s.kind = Step::Ret;
        } else if (isRelative(in.op.mode)) {
            s.to = key(segOf(k), (uint32_t)relTarget(g, off, in.op.mode));
            if (mn == "bsr" || mn == "lbsr") s.call = calleeSpan(s.to, k);
            else if (mn == "bra" || mn == "lbra") s.kind = Step::Jump;
            else {
                s.kind = Step::Cond;
                s.taken = t.taken + (t.pageCross ? 1 : 0);
            }
        } else if (mn == "jmp" && in.op.mode == AddressingMode::ABSOLUTE) {
            target(k, in, s.to, "jumps to");
            s.kind = Step::Jump;
            if (isExt(s.to)) {   // (a tail call into another object: its time, then its return)
                s.kind = Step::Ret;
                s.call = calleeSpan(s.to, k);
                s.callee = s.to;
            }
        } else if (mn == "jsr" && in.op.mode == AddressingMode::ABSOLUTE) {
            uint64_t to;
            target(k, in, to, "calls");
            s.callee = to;
            if (listHelper(to)) {
                long c = listCycles(to, s.fall, k);
                s.call = {c, c};
            } else s.call = calleeSpan(to, k);
            s.fall += (uint64_t)listAfter(to, s.fall);
        } else if (mn == "jmp" || mn == "jsr") {
            throw PathError{"a jump or call through a pointer: its time is not known", k};
        }
        return s;
    }

    std::map<uint64_t, Span> calleeSpans_;
    Span calleeSpan(uint64_t k, uint64_t from) {
        if (isExt(k)) {
            const CallTime& t = extTime(k);
            return {t.lo, t.hi};
        }
        auto c = calleeSpans_.find(k);
        if (c != calleeSpans_.end()) return c->second;
        if (calleeOnPath_.count(k)) throw PathError{"a recursive call: its time is not known", from};
        calleeOnPath_.insert(k);
        Span v;
        try {
            Region* top = topRegion(k, {});
            v = spanAt(*top, k);
        } catch (PathError& pe) {
            if (lineAt(pe.where) < 0 && pe.callLine < 0) pe.callLine = lineAt(from);
            throw;
        }
        calleeOnPath_.erase(k);
        calleeSpans_[k] = v;
        return v;
    }

    // The paths on from reaching k in r, as arrive() follows them: a loop's
    // as its exact number of times its ways round, then its ways out
    Span spanAt(Region& r, uint64_t k) {
        switch (resolve(r, k)) {
            case Arrival::End: case Arrival::Back: return {};
            case Arrival::None: return {0, 0, true};
            case Arrival::Parent: return spanAt(*r.parent, k);
            case Arrival::Loop: return loopSpan(r, k);
            case Arrival::Node: break;
        }
        return spanNode(r, k);
    }

    Span spanNode(Region& r, uint64_t k) {
        auto it = r.spans.find(k);
        if (it != r.spans.end()) return it->second.first == NEG ? Span{0, 0, true} : Span{it->second.first, it->second.second};
        if (r.spanOnPath.count(k))
            throw PathError{"a loop entered other than at its first instruction: its time is not known", k};
        r.spanOnPath.insert(k);
        Step s = step(k);
        Span v;
        switch (s.kind) {
            case Step::Ret: v = r.mode == Region::Round ? Span{0, 0, true} : Span{s.own + s.call.lo, s.own + s.call.hi}; break;
            case Step::Jump: v = plusSpan(s.own, spanAt(r, s.to)); break;
            case Step::Next: {
                Span f = spanAt(r, s.fall);
                v = f.none ? f : Span{s.own + s.call.lo + f.lo, s.own + s.call.hi + f.hi};
                break;
            }
            case Step::Cond: v = either(plusSpan(s.own, spanAt(r, s.fall)), plusSpan(s.own + s.taken, spanAt(r, s.to))); break;
        }
        r.spanOnPath.erase(k);
        r.spans[k] = v.none ? std::make_pair(NEG, NEG) : std::make_pair(v.lo, v.hi);
        return v;
    }

    // a loop in exact's code: its bound the number of times its header runs
    // (.loopbound N, exact), and its test its only way out
    long exactTimes(const Region& r, uint64_t h) {
        auto b = in_.bounds.find({segOf(h), offOf(h)});
        if (b == in_.bounds.end() || (b->second & ~kExactBound) == 0)
            throw PathError{"a loop whose number of iterations is not known (cc45 knows it for a loop whose variable has a "
                            "constant start, end and step; in assembly: .loopbound N)", h};
        if (!(b->second & kExactBound))
            throw PathError{"a loop that can end early or whose step differs between passes: exact counts a loop whose "
                            "only way out is its test and whose step is the same each time (in assembly: .loopbound N, exact)", h};
        const auto& body = r.g->loops.at(h);
        int outs = 0;
        for (uint64_t k : body) {
            auto sv = r.g->succ.find(k);
            if (sv == r.g->succ.end() || sv->second.empty()) outs += 2;   // (a return, the .endbudget)
            else for (uint64_t x : sv->second) if (!body.count(x)) outs++;
        }
        if (outs != 1)
            throw PathError{"a loop with another way out than its test: exact cannot count it", h};
        return (long)(b->second & ~kExactBound);
    }

    Span loopSpan(Region& r, uint64_t h) {
        long n = exactTimes(r, h);
        Region*& rr = r.g->rounds[h];
        if (!rr) rr = region(Region::Round, r.g, h, nullptr);
        Region*& ro = r.outs[h];
        if (!ro) ro = region(Region::Out, r.g, h, &r);
        Span round = spanNode(*rr, h), out = spanNode(*ro, h);
        if (round.none) round = {};
        if (out.none) {
            if (r.mode == Region::Top) throw PathError{"a loop with no way out: its time is not known", h};
            return out;
        }
        return {round.lo * (n - 1) + out.lo, round.hi * (n - 1) + out.hi};
    }

    // the cycles on from k once each conditional branch's ways are even, and
    // the padding that makes them so (pads)
    int ownSeg_ = 0;
    uint32_t ownLo_ = 0, ownHi_ = 0xFFFFFFFF;   // (plan) the budget's own code: padded; what is jumped to elsewhere, not

    // (NEG: no path on, as from a loop's way round out of it)
    long evenAt(Region& r, uint64_t k, std::vector<Pad>& pads) {
        switch (resolve(r, k)) {
            case Arrival::End: case Arrival::Back: return 0;
            case Arrival::None: return NEG;
            case Arrival::Parent: return evenAt(*r.parent, k, pads);
            case Arrival::Loop: {
                // (its ways round evened, and its ways out: (n - 1) times
                // the one, then the other)
                long n = exactTimes(r, k);
                Region*& rr = r.g->rounds[k];
                if (!rr) rr = region(Region::Round, r.g, k, nullptr);
                Region*& ro = r.outs[k];
                if (!ro) ro = region(Region::Out, r.g, k, &r);
                long round = evenNode(*rr, k, pads), out = evenNode(*ro, k, pads);
                if (round == NEG) round = 0;
                if (out == NEG) {
                    if (r.mode == Region::Top) throw PathError{"a loop with no way out: its time is not known", k};
                    return NEG;
                }
                return round * (n - 1) + out;
            }
            case Arrival::Node: break;
        }
        return evenNode(r, k, pads);
    }

    long evenNode(Region& r, uint64_t k, std::vector<Pad>& pads) {
        auto it = r.even.find(k);
        if (it != r.even.end()) return it->second;
        const Graph& g = *r.g;
        long v = 0;
        if (!g.stop.count(k) && (segOf(k) != ownSeg_ || offOf(k) < ownLo_ || offOf(k) >= ownHi_)) {
            // (code of another routine, jumped to: as a callee, its time fixed)
            Span sp = spanNode(r, k);
            if (sp.none) v = NEG;
            else if (sp.lo != sp.hi)
                throw PathError{"a jump to code outside the function whose paths take " + std::to_string(sp.lo) + " to " +
                                    std::to_string(sp.hi) + " cycles: exact cannot pad it", k};
            else v = sp.hi;
            r.even[k] = v;
            return v;
        }
        if (r.evenOnPath.count(k))
            throw PathError{"a loop entered other than at its first instruction: its time is not known", k};
        r.evenOnPath.insert(k);
        auto add = [](long c, long x) { return x == NEG ? NEG : c + x; };
        Step s = step(k);
        if (s.call.lo != s.call.hi)
            throw PathError{"a call to " + (isExt(s.callee) ? "'" + extName(s.callee) + "', a routine" : std::string("a routine")) +
                                " whose paths take " + std::to_string(s.call.lo) + " to " + std::to_string(s.call.hi) +
                                " cycles: exact cannot pad it", k};
        switch (s.kind) {
            case Step::Ret: v = r.mode == Region::Round ? NEG : s.own + s.call.hi; break;
            case Step::Jump: v = add(s.own, evenAt(r, s.to, pads)); break;
            case Step::Next: v = add(s.own + s.call.hi, evenAt(r, s.fall, pads)); break;
            case Step::Cond: {
                long f = add(s.own, evenAt(r, s.fall, pads)), t = add(s.own + s.taken, evenAt(r, s.to, pads));
                if (f == NEG || t == NEG) {
                    v = f == NEG ? t : f;   // (one way leaves the loop: as its count says)
                } else if (f < t) {
                    edgePad(g, s.fall, Pad::Before, t - f, pads);
                    v = t;
                } else if (t < f) {
                    if (in_.padLabels.count({segOf(s.to), offOf(s.to)})) {
                        edgePad(g, s.to, Pad::Entry, f - t, pads);
                        v = f;
                    } else if (s.mode == AddressingMode::BASE_PAGE_RELATIVE) {
                        throw PathError{"a bbr / bbs whose taken way is the shorter: exact cannot pad it", k};
                    } else {
                        // (turned round: its taken way now the other's, with
                        // the NOPs and a bra (4 cycles) on the not-taken one)
                        Pad p;
                        p.kind = Pad::Taken;
                        p.seg = segOf(k);
                        p.off = offOf(k);
                        p.cycles = std::max(0L, f - t + 2 * s.taken - 4);
                        delay(p.cycles, false, p.bytes, p.loops);   // (before the bra)
                        pads.push_back(p);
                        v = f + s.taken;
                    }
                } else {
                    v = f;
                }
                break;
            }
        }
        r.evenOnPath.erase(k);
        r.even[k] = v;
        return v;
    }

    // c cycles on the way into at (Before: from the instruction before it;
    // Entry: after its label, which only that way reaches); before a (zp),z
    // instruction under 4 cycles: after it, while what follows is reached only
    // from it
    void edgePad(const Graph& g, uint64_t at, Pad::Kind kind, long c, std::vector<Pad>& pads) {
        for (int guard = 0; guard < 64; guard++) {
            if (segOf(at) != ownSeg_ || offOf(at) < ownLo_ || offOf(at) >= ownHi_) break;   // (not its own code)
            Pad p;
            p.kind = kind;
            p.seg = segOf(at);
            p.off = offOf(at);
            p.cycles = c;
            if (delay(c, isZpz(at), p.bytes, p.loops)) {
                pads.push_back(p);
                return;
            }
            Step s = step(at);
            int preds = 0;
            for (const auto& [n, sv] : g.succ)
                for (uint64_t x : sv) if (x == s.fall) preds++;
            if (s.kind != Step::Next || s.call.hi || preds != 1 || g.stop.count(s.fall)) break;
            at = s.fall;
            kind = Pad::Before;
        }
        throw PathError{"a NOP cannot go before an instruction with a (zp),z operand: exact cannot pad this way", at};
    }

    // exact: every path, and the bytes, at the limits
    template <typename Report>
    void exactCheck(const Marker& m, Region* top, uint64_t start, long bytes, const std::string& head, Report report,
                    bool bad = false, const std::string& extra = "") {
        long cycles = 0;
        if (m.cycles > 0) {
            try {
                Span sp = spanAt(*top, start);
                cycles = sp.hi;
                if (sp.lo != sp.hi) {
                    report(Severity::Error, head + ": its paths take " + std::to_string(sp.lo) + " to " +
                                                std::to_string(sp.hi) + " cycles, not all " + std::to_string(m.cycles));
                    bad = true;
                } else if (sp.hi != m.cycles) {
                    report(Severity::Error, head + ": every path takes " + std::to_string(sp.hi) + " cycles, not " +
                                                std::to_string(m.cycles));
                    bad = true;
                }
            } catch (const PathError& pe) {
                calleeOnPath_.clear();
                report(Severity::Error, head + ": " + pe.msg + lineSuffix(pe));
                return;
            }
        }
        if (m.bytes > 0 && bytes != m.bytes) {
            report(Severity::Error, head + ": its code is " + std::to_string(bytes) + " bytes, not " + std::to_string(m.bytes));
            bad = true;
        }
        if (!bad && notes_)
            report(Severity::Note, head + ": " + (m.cycles > 0 ? "every path takes " + std::to_string(cycles) + " cycles; "
                                                               : std::string()) +
                                       "its code is " + std::to_string(bytes) + " bytes" + (extra.empty() ? "" : "; " + extra));
    }

    const Input& in_;
    const std::vector<Segment>& segs_;
    bool notes_;
    // (exact's padding, #1185) a call into another object whose time is
    // given: to a place of its own, kExtSeg's, the import's index its offset
    bool extCalls_ = false;
    static constexpr int kExtSeg = 0x3FFFFFF0;
    static bool isExt(uint64_t k) { return k != ~0ull && segOf(k) == kExtSeg; }
    const std::string& extName(uint64_t k) { return in_.imports[offOf(k)]; }
    const CallTime& extTime(uint64_t k) { return in_.callTimes.at(extName(k)); }
    Result out_;
    std::map<uint64_t, const O45Reloc*> relocAt_;
    std::map<uint64_t, long> calleeCycles_;
    std::set<uint64_t> calleeOnPath_;
    std::deque<Graph> graphs_;
    std::deque<Region> regions_;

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

    // the longest path's cycles by C line (a loop's way round times its
    // count), the most first (at most four)
    void addLines(Region* r, uint64_t k, bool atNode, long mult, std::map<int, long>& byLine, long& steps) {
        while (r && ++steps < 1000000) {
            if (!atNode) {
                switch (resolve(*r, k)) {
                    case Arrival::End: case Arrival::Back: case Arrival::None: return;
                    case Arrival::Parent: r = r->parent; continue;
                    case Arrival::Loop: {
                        auto l = r->loops.find(k);
                        if (l == r->loops.end()) return;
                        addLines(l->second.round, k, true, mult * (l->second.n - 1), byLine, steps);
                        r = l->second.out;
                        atNode = true;
                        continue;
                    }
                    case Arrival::Node: break;
                }
            }
            auto o = r->own.find(k);
            if (o == r->own.end()) return;
            byLine[lineAt(k)] += mult * o->second;
            auto n = r->next.find(k);
            if (n == r->next.end() || n->second == ~0ull) return;
            k = n->second;
            atNode = false;
        }
    }

    std::string breakdown(Region* top, uint64_t start) {
        std::map<int, long> byLine;
        long steps = 0;
        addLines(top, start, false, 1, byLine, steps);
        std::vector<std::pair<long, int>> v;
        for (const auto& [l, c] : byLine) if (c) v.push_back({c, l});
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
            // (exact's padding: a routine of another object whose time is
            // given; not one that returns past a list after the call, whose
            // time is the list's)
            auto t = extCalls_ ? in_.callTimes.find(name) : in_.callTimes.end();
            if (t != in_.callTimes.end() && !listName(name)) {
                if (!t->second.known)
                    throw PathError{std::string(what) + " '" + name + "', whose time is not known (" + t->second.why + ")", k};
                to = key(kExtSeg, rel.symbolIndex);
                return;
            }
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

    long relTarget(const Segment& g, uint32_t off, AddressingMode mode) {
        long d = mode == AddressingMode::RELATIVE ? (int8_t)(*g.body)[off + 1]
               : mode == AddressingMode::RELATIVE16 ? (int16_t)word(g, off + 1) : (int8_t)(*g.body)[off + 2];
        return (long)off + (mode == AddressingMode::BASE_PAGE_RELATIVE ? 3 : 2) + d;
    }

    static bool isRelative(AddressingMode mode) {
        return mode == AddressingMode::RELATIVE || mode == AddressingMode::RELATIVE16 ||
               mode == AddressingMode::BASE_PAGE_RELATIVE;
    }

    // the instructions a path can run next after k (not into a call: it
    // returns); none after a return, at the .endbudget, and where the walk
    // stops with an error (it reports it). size: the instruction's bytes, a
    // call's with the list after it
    std::vector<uint64_t> successors(uint64_t k, const std::set<uint64_t>& stop, int& size) {
        size = 0;
        if (stop.count(k)) return {};
        const Segment& g = segs_[segOf(k)];
        uint32_t off = offOf(k);
        if (off >= g.body->size()) return {};
        Ins in = decode(*g.body, off);
        if (!in.ok) return {};
        size = in.size;
        const std::string& mn = in.op.mn;
        uint64_t fall = key(segOf(k), off + in.size);
        if (mn == "rts" || mn == "rti" || mn == "rtn" || mn == "brk") return {};
        if (isRelative(in.op.mode)) {
            uint64_t to = key(segOf(k), (uint32_t)relTarget(g, off, in.op.mode));
            if (mn == "bsr" || mn == "lbsr") return {fall};
            if (mn == "bra" || mn == "lbra") return {to};
            return {fall, to};
        }
        if (mn == "jmp" && in.op.mode == AddressingMode::ABSOLUTE) {
            uint64_t to;
            try { target(k, in, to, "jumps to"); } catch (const PathError&) { return {}; }
            if (isExt(to)) return {};   // (a tail call into another object: returns from there)
            return {to};
        }
        if (mn == "jmp") return {};
        if (mn == "jsr" && in.op.mode == AddressingMode::ABSOLUTE) {
            uint64_t to;
            try {
                target(k, in, to, "calls");
                long list = listAfter(to, fall);   // (its bytes the call's: in the budget's code)
                fall += (uint64_t)list;
                size += (int)list;
            } catch (const PathError&) {}
        }
        return {fall};
    }

    // A call whose callee returns after a list of bytes that follow the jsr
    // (the library's: __sac_args' and __zp_args' parameters, __f32cpy's and
    // __f32cpz's forms' addresses): the list's size; the base-page bytes it
    // names (__f32cpz's, a float's 5 each) into bp. The callee known by its
    // name: in the program linked (in another object, before: ln45's)
    static bool listName(const std::string& n) {   // (the helpers listAfter knows)
        static const std::set<std::string> names = {"__sac_args", "__zp_args", "__f32cpy", "__f32ldab", "__f32lda",
                                                     "__f32ldb", "__f32sta", "__f32ldaz", "__f32ldbz", "__f32staz",
                                                     "__f32stbz", "__f32cpzz", "__f32cpwz", "__f32cpzw"};
        return names.count(n) > 0;
    }

    long listAfter(uint64_t to, uint64_t fall, std::set<int>* bp = nullptr) {
        auto nm = in_.names.find({segOf(to), offOf(to)});
        if (nm == in_.names.end()) return 0;
        const std::string& n = nm->second;
        const std::vector<uint8_t>& b = *segs_[segOf(fall)].body;
        size_t at = offOf(fall);
        auto byte = [&](size_t i) -> int {
            if (at + i >= b.size()) throw PathError{"a call's list after it runs past the end of the code", fall};
            return b[at + i];
        };
        auto bpb = [&](size_t i) {
            int z = byte(i);
            if (bp) for (int j = 0; j < 5; j++) bp->insert((z + j) & 0xFF);
        };
        if (n == "__sac_args" || n == "__zp_args") {   // (size, word)..., 0; __zp_args' size | $80: no word
            size_t i = 0;
            for (int v; (v = byte(i)) != 0;) i += (n == "__zp_args" && (v & 0x80)) ? 1 : 3;
            return (long)i + 1;
        }
        if (n == "__f32cpy" || n == "__f32ldab") return 4;
        if (n == "__f32lda" || n == "__f32ldb" || n == "__f32sta") return 2;
        if (n == "__f32ldaz" || n == "__f32ldbz" || n == "__f32staz" || n == "__f32stbz") { bpb(0); return 1; }
        if (n == "__f32cpzz") { bpb(0); bpb(1); return 2; }
        if (n == "__f32cpwz") { bpb(2); return 3; }
        if (n == "__f32cpzw") { bpb(0); return 3; }
        return 0;
    }

    // --- a list helper's time (#1181) ------------------------------------
    // __sac_args' and __zp_args' loops run once a list entry and once an
    // argument byte: their number of times the list after the jsr fixes. A
    // call to one is the helper's one path through that list, followed here
    // instruction by instruction: the list's bytes known (at FAKE), a model
    // stack (the return address on it) and base page, every other value not
    // known. A branch on what is not known stops it (the helper's time is
    // then not known, as before); so does a return anywhere but past the
    // list. Exact: the call takes these cycles on every path
    bool listHelper(uint64_t to) {
        auto nm = in_.names.find({segOf(to), offOf(to)});
        return nm != in_.names.end() && (nm->second == "__sac_args" || nm->second == "__zp_args");
    }

    long listCycles(uint64_t to, uint64_t fall, uint64_t from) {
        auto c = listCycles_.find({to, fall});
        if (c != listCycles_.end()) return c->second;
        long v;
        try {
            v = runList(to, fall);
        } catch (PathError& pe) {
            if (lineAt(pe.where) < 0 && pe.callLine < 0) pe.callLine = lineAt(from);
            throw;
        }
        listCycles_[{to, fall}] = v;
        return v;
    }
    std::map<std::pair<uint64_t, uint64_t>, long> listCycles_;

    long runList(uint64_t to, uint64_t fall) {
        struct V { bool k = false; int v = 0; };
        const int FAKE = 0x8000;                 // the list's first byte
        const long len = listAfter(to, fall);
        const std::vector<uint8_t>& lb = *segs_[segOf(fall)].body;
        std::map<int, V> mem;                    // the base page and the stack ($0000-$01FF) written
        V a, x, y, z, fz, fn, fc;
        int sp = 0x01F0;
        auto known = [](int v) { V r; r.k = true; r.v = v & 0xFF; return r; };
        auto rd = [&](int ad) -> V {
            ad &= 0xFFFF;
            if (ad < 0x200) { auto m = mem.find(ad); return m == mem.end() ? V{} : m->second; }
            if (ad >= FAKE && ad < FAKE + 0x100) {
                size_t i = offOf(fall) + (size_t)(ad - FAKE);
                return i < lb.size() ? known(lb[i]) : V{};
            }
            return {};
        };
        uint64_t k = to;
        auto stop = [&](const std::string& why) -> PathError {
            return PathError{"a call's list: " + why + ": its time is not known", k};
        };
        auto wr = [&](bool adk, int ad, V v) {
            if (!adk) throw stop("a store to an address not known");
            ad &= 0xFFFF;
            if (ad < 0x200) mem[ad] = v;
        };
        auto push = [&](V v) { mem[sp] = v; sp = ((sp - 1) & 0xFF) | 0x100; };
        auto pull = [&]() { sp = ((sp + 1) & 0xFF) | 0x100; return rd(sp); };
        auto nz = [&](V v) {
            fz = v.k ? known(v.v == 0) : V{};
            fn = v.k ? known((v.v & 0x80) != 0) : V{};
        };
        push(known((FAKE - 1) >> 8));            // the jsr's return address
        push(known(FAKE - 1));
        long cyc = 0;
        for (long n = 0;; n++) {
            if (n > 100000) throw stop("the helper runs too long");
            const Segment& g = segs_[segOf(k)];
            uint32_t off = offOf(k);
            if (off >= g.body->size()) throw stop("a path runs past the end of the code");
            Ins in = decode(*g.body, off);
            if (!in.ok) throw stop("a path runs into bytes that are not an instruction");
            cpucycles::Timing t = cpucycles::timing(cpucycles::Clock::Fast, in.opcode, in.op.mn, in.op.mode, in.prefix);
            if (t.cycles == 0) throw stop("an instruction whose time is not known (" + in.op.mn + ")");
            cyc += t.cycles;
            const std::string& mn = in.op.mn;
            const AddressingMode md = in.op.mode;
            const uint8_t* ob = g.body->data() + off + in.at + 1;
            uint64_t next = key(segOf(k), off + in.size);
            if (in.prefix) throw stop("an instruction it does not follow (" + mn + ")");
            // the operand's address (adk: known) or value (imm)
            bool adk = true, imm = false;
            int ad = 0;
            switch (md) {
                case AddressingMode::IMPLIED: case AddressingMode::ACCUMULATOR: break;
                case AddressingMode::IMMEDIATE: imm = true; ad = ob[0]; break;
                case AddressingMode::BASE_PAGE: ad = ob[0]; break;
                case AddressingMode::BASE_PAGE_X: adk = x.k; ad = (ob[0] + x.v) & 0xFF; break;
                case AddressingMode::BASE_PAGE_Y: adk = y.k; ad = (ob[0] + y.v) & 0xFF; break;
                case AddressingMode::ABSOLUTE: ad = ob[0] | ob[1] << 8; break;
                case AddressingMode::ABSOLUTE_X: adk = x.k; ad = (ob[0] | ob[1] << 8) + x.v; break;
                case AddressingMode::ABSOLUTE_Y: adk = y.k; ad = (ob[0] | ob[1] << 8) + y.v; break;
                case AddressingMode::BASE_PAGE_INDIRECT_Y: case AddressingMode::BASE_PAGE_INDIRECT_Z: {
                    V lo = rd(ob[0]), hi = rd((ob[0] + 1) & 0xFF);
                    V& i = md == AddressingMode::BASE_PAGE_INDIRECT_Y ? y : z;
                    adk = lo.k && hi.k && i.k;
                    ad = (lo.v | hi.v << 8) + i.v;
                    break;
                }
                case AddressingMode::RELATIVE: case AddressingMode::RELATIVE16: break;
                default: throw stop("an instruction it does not follow (" + mn + ")");
            }
            auto operand = [&]() -> V { return imm ? known(ad) : adk ? rd(ad) : V{}; };
            auto both = [](V p, V q) { return p.k && q.k; };
            if (isRelative(md)) {
                V f;
                if (mn == "bra" || mn == "lbra") f = known(1);
                else if (mn == "beq" || mn == "lbeq") f = fz;
                else if (mn == "bne" || mn == "lbne") { f = fz; f.v = !f.v; }
                else if (mn == "bmi" || mn == "lbmi") f = fn;
                else if (mn == "bpl" || mn == "lbpl") { f = fn; f.v = !f.v; }
                else if (mn == "bcs" || mn == "lbcs") f = fc;
                else if (mn == "bcc" || mn == "lbcc") { f = fc; f.v = !f.v; }
                else throw stop("an instruction it does not follow (" + mn + ")");
                if (!f.k) throw stop("its path depends on a value not known");
                if (f.v) {
                    if (mn != "bra" && mn != "lbra") cyc += t.taken + (t.pageCross ? 1 : 0);
                    next = key(segOf(k), (uint32_t)relTarget(g, off, md));
                }
            } else if (mn == "rts") {
                V lo = pull(), hi = pull();
                if (!both(lo, hi) || ((lo.v | hi.v << 8) + 1) != FAKE + len)
                    throw stop("the helper does not return past it");
                return cyc;
            } else if (mn == "lda" || mn == "ldx" || mn == "ldy" || mn == "ldz") {
                V v = operand();
                (mn == "lda" ? a : mn == "ldx" ? x : mn == "ldy" ? y : z) = v;
                nz(v);
            } else if (mn == "sta" || mn == "stx" || mn == "sty" || mn == "stz") {
                wr(adk, ad, mn == "sta" ? a : mn == "stx" ? x : mn == "sty" ? y : z);
            } else if (mn == "tax" || mn == "tay" || mn == "taz" || mn == "txa" || mn == "tya" || mn == "tza") {
                V& d = mn[2] == 'x' ? x : mn[2] == 'y' ? y : mn[2] == 'z' ? z : a;
                d = mn[1] == 'a' ? a : mn[1] == 'x' ? x : mn[1] == 'y' ? y : z;
                nz(d);
            } else if (mn == "tsx" || mn == "tsy") {
                (mn == "tsx" ? x : y) = known(mn == "tsx" ? sp : sp >> 8);
                nz(mn == "tsx" ? x : y);
            } else if (mn == "inx" || mn == "iny" || mn == "inz" || mn == "dex" || mn == "dey" || mn == "dez" ||
                       ((mn == "inc" || mn == "dec") && md == AddressingMode::ACCUMULATOR)) {
                V& r = mn[2] == 'x' ? x : mn[2] == 'y' ? y : mn[2] == 'z' ? z : a;
                if (r.k) r.v = (r.v + (mn[0] == 'i' ? 1 : -1)) & 0xFF;
                nz(r);
            } else if (mn == "inc" || mn == "dec") {
                V v = operand();
                if (v.k) v.v = (v.v + (mn == "inc" ? 1 : -1)) & 0xFF;
                wr(adk, ad, v);
                nz(v);
            } else if (mn == "inw" || mn == "dew") {
                V lo = rd(ad), hi = rd((ad + 1) & 0xFF);
                V rl, rh;
                if (both(lo, hi)) {
                    int w = ((lo.v | hi.v << 8) + (mn == "inw" ? 1 : -1)) & 0xFFFF;
                    rl = known(w);
                    rh = known(w >> 8);
                    fz = known(w == 0);
                    fn = known((w & 0x8000) != 0);
                } else fz = fn = V{};
                wr(adk, ad, rl);
                wr(adk, (ad + 1) & 0xFF, rh);
            } else if (mn == "pha" || mn == "phx" || mn == "phy" || mn == "phz") {
                push(mn == "pha" ? a : mn == "phx" ? x : mn == "phy" ? y : z);
            } else if (mn == "pla" || mn == "plx" || mn == "ply" || mn == "plz") {
                V& r = mn == "pla" ? a : mn == "plx" ? x : mn == "ply" ? y : z;
                r = pull();
                nz(r);
            } else if (mn == "clc" || mn == "sec") {
                fc = known(mn == "sec");
            } else if (mn == "adc" || mn == "sbc") {
                V v = operand();
                if (both(a, v) && fc.k) {
                    int r = mn == "adc" ? a.v + v.v + fc.v : a.v - v.v - (1 - fc.v);
                    fc = known(mn == "adc" ? r > 0xFF : r >= 0);
                    a = known(r);
                } else a = fc = V{};
                nz(a);
            } else if (mn == "and" || mn == "ora" || mn == "eor") {
                V v = operand();
                a = both(a, v) ? known(mn == "and" ? a.v & v.v : mn == "ora" ? a.v | v.v : a.v ^ v.v) : V{};
                nz(a);
            } else if (mn == "cmp" || mn == "cpx" || mn == "cpy" || mn == "cpz") {
                V r = mn == "cmp" ? a : mn == "cpx" ? x : mn == "cpy" ? y : z;
                V v = operand();
                if (both(r, v)) {
                    fc = known(r.v >= v.v);
                    nz(known(r.v - v.v));
                } else fc = fz = fn = V{};
            } else {
                throw stop("an instruction it does not follow (" + mn + ")");
            }
            k = next;
        }
    }

    Graph* graph(uint64_t root, const std::set<uint64_t>& stop) {
        graphs_.emplace_back();
        Graph& g = graphs_.back();
        g.stop = stop;
        // depth first: the order after (reverse postorder) for the dominators
        std::vector<uint64_t> post;
        std::vector<std::pair<uint64_t, size_t>> st;
        int sz;
        g.succ[root] = successors(root, stop, sz);
        if (sz) g.sizes[root] = sz;
        st.push_back({root, 0});
        while (!st.empty()) {
            uint64_t n = st.back().first;
            const auto& sv = g.succ[n];
            if (st.back().second < sv.size()) {
                uint64_t s = sv[st.back().second++];
                if (!g.succ.count(s)) {
                    g.succ[s] = successors(s, stop, sz);
                    if (sz) g.sizes[s] = sz;
                    st.push_back({s, 0});
                }
            } else {
                post.push_back(n);
                st.pop_back();
            }
        }
        std::vector<uint64_t> order(post.rbegin(), post.rend());
        std::map<uint64_t, int> num;
        for (size_t i = 0; i < order.size(); i++) num[order[i]] = (int)i;
        std::vector<std::vector<int>> preds(order.size());
        for (size_t i = 0; i < order.size(); i++)
            for (uint64_t s : g.succ[order[i]]) preds[num[s]].push_back((int)i);
        // (Cooper, Harvey and Kennedy's iteration)
        std::vector<int> idom(order.size(), -1);
        idom[0] = 0;
        auto meet = [&](int a, int b) {
            while (a != b) {
                while (a > b) a = idom[a];
                while (b > a) b = idom[b];
            }
            return a;
        };
        for (bool changed = true; changed;) {
            changed = false;
            for (size_t b = 1; b < order.size(); b++) {
                int d = -1;
                for (int p : preds[b])
                    if (idom[p] >= 0) d = d < 0 ? p : meet(p, d);
                if (d != idom[b]) { idom[b] = d; changed = true; }
            }
        }
        auto dominates = [&](int h, int t) {
            for (;;) {
                if (t == h) return true;
                if (t == 0 || idom[t] < 0) return false;
                t = idom[t];
            }
        };
        for (size_t t = 0; t < order.size(); t++)
            for (uint64_t hs : g.succ[order[t]]) {
                int h = num[hs];
                if (!dominates(h, (int)t)) continue;
                // the loop: what reaches the jump back without passing the header
                auto& body = g.loops[hs];
                body.insert(hs);
                std::vector<int> work{(int)t};
                while (!work.empty()) {
                    int x = work.back();
                    work.pop_back();
                    if (!body.insert(order[x]).second) continue;
                    for (int p : preds[x]) work.push_back(p);
                }
            }
        return &g;
    }

    Region* region(Region::Mode mode, Graph* g, uint64_t header, Region* parent) {
        regions_.emplace_back();
        Region* r = &regions_.back();
        r->mode = mode;
        r->g = g;
        r->header = header;
        r->parent = parent;
        if (mode != Region::Top) r->body = &g->loops.at(header);
        return r;
    }

    Region* topRegion(uint64_t root, const std::set<uint64_t>& stop) {
        return region(Region::Top, graph(root, stop), ~0ull, nullptr);
    }

    enum class Arrival { End, Back, None, Parent, Loop, Node };

    // what reaching k in r means
    Arrival resolve(const Region& r, uint64_t k) {
        if (r.g->stop.count(k)) return r.mode == Region::Round ? Arrival::None : Arrival::End;
        if (r.mode != Region::Top) {
            if (k == r.header) return r.mode == Region::Round ? Arrival::Back : Arrival::None;
            if (!r.body->count(k)) return r.mode == Region::Round ? Arrival::None : Arrival::Parent;
        }
        if (r.g->loops.count(k)) return Arrival::Loop;
        return Arrival::Node;
    }

    // the longest path on from reaching k in r
    long arrive(Region& r, uint64_t k) {
        switch (resolve(r, k)) {
            case Arrival::End: case Arrival::Back: return 0;
            case Arrival::None: return NEG;
            case Arrival::Parent: return arrive(*r.parent, k);
            case Arrival::Loop: return loop(r, k);
            case Arrival::Node: break;
        }
        return node(r, k);
    }

    // a loop entered at its header h: (n - 1) times its longest way round,
    // plus its longest way out (n: the most times h runs, .loopbound n)
    long loop(Region& r, uint64_t h) {
        auto c = r.loopCycles.find(h);
        if (c != r.loopCycles.end()) return c->second;
        auto b = in_.bounds.find({segOf(h), offOf(h)});
        if (b == in_.bounds.end() || (b->second & ~kExactBound) == 0)
            throw PathError{"a loop whose number of iterations is not known (cc45 knows it for a loop whose variable has a "
                            "constant start, end and step; in assembly: .loopbound N)", h};
        Graph* g = r.g;
        Region*& rr = g->rounds[h];
        if (!rr) rr = region(Region::Round, g, h, nullptr);
        Region*& ro = r.outs[h];
        if (!ro) ro = region(Region::Out, g, h, &r);
        long round = node(*rr, h);
        long out = node(*ro, h);
        // (in a loop around it, no way out can mean only that its ways out
        // go back to that loop's header, or out of it: not a path there)
        if (out <= NEG / 2 && r.mode == Region::Top) throw PathError{"a loop with no way out: its time is not known", h};
        long n = (long)(b->second & ~kExactBound);
        if (round <= NEG / 2) round = 0;
        r.loops[h] = {rr, ro, n};
        long v = plus(round * (n - 1), out);
        r.loopCycles[h] = v;
        return v;
    }

    // a called routine's longest path, to its return
    long callee(uint64_t k, uint64_t from) {
        if (isExt(k)) return extTime(k).hi;
        auto c = calleeCycles_.find(k);
        if (c != calleeCycles_.end()) return c->second;
        if (calleeOnPath_.count(k)) throw PathError{"a recursive call: its time is not known", from};
        calleeOnPath_.insert(k);
        long v;
        try {
            Region* top = topRegion(k, {});
            v = arrive(*top, k);
        } catch (PathError& pe) {
            // (a problem in code of another object: the call into it, from the budget's)
            if (lineAt(pe.where) < 0 && pe.callLine < 0) pe.callLine = lineAt(from);
            throw;
        }
        calleeOnPath_.erase(k);
        calleeCycles_[k] = v;
        return v;
    }

    long node(Region& r, uint64_t k) {
        auto w = r.worst.find(k);
        if (w != r.worst.end()) return w->second;
        if (r.onPath.count(k))
            throw PathError{"a loop entered other than at its first instruction: its time is not known", k};
        r.onPath.insert(k);
        const Segment& g = segs_[segOf(k)];
        uint32_t off = offOf(k);
        if (off >= g.body->size()) throw PathError{"a path runs past the end of the code", k};
        Ins in = decode(*g.body, off);
        if (!in.ok) throw PathError{"a path runs into bytes that are not an instruction", k};
        cpucycles::Timing t = cpucycles::timing(cpucycles::Clock::Fast, in.opcode, in.op.mn, in.op.mode, in.prefix);
        if (t.cycles == 0) throw PathError{"an instruction whose time is not known (" + in.op.mn + ")", k};
        const std::string& mn = in.op.mn;
        AddressingMode mode = in.op.mode;
        uint64_t fall = key(segOf(k), off + in.size);
        long own = t.cycles, best = 0;
        uint64_t nx = ~0ull;
        if (mn == "rts" || mn == "rti" || mn == "rtn" || mn == "brk") {
            best = r.mode == Region::Round ? NEG : own;   // (out of a loop)
        } else if (isRelative(mode)) {
            uint64_t to = key(segOf(k), (uint32_t)relTarget(g, off, mode));
            if (mn == "bsr" || mn == "lbsr") {
                own += callee(to, k);
                best = plus(own, arrive(r, fall));
                nx = fall;
            } else if (mn == "bra" || mn == "lbra") {
                best = plus(own, arrive(r, to));
                nx = to;
            } else {
                long taken = t.taken + (t.pageCross ? 1 : 0);
                long a = arrive(r, fall), b = plus(taken, arrive(r, to));
                if (b > a) { best = plus(own, b); nx = to; own += taken; }
                else { best = plus(own, a); nx = fall; }
            }
        } else if (mn == "jmp" && mode == AddressingMode::ABSOLUTE) {
            uint64_t to;
            target(k, in, to, "jumps to");
            if (isExt(to)) {   // (a tail call into another object: its time, then its return)
                own += extTime(to).hi;
                best = r.mode == Region::Round ? NEG : own;
                r.onPath.erase(k);
                r.worst[k] = best;
                r.next[k] = ~0ull;
                r.own[k] = own;
                return best;
            }
            try {
                best = plus(own, arrive(r, to));
            } catch (PathError& pe) {
                // (a tail call into code of another object: the line of the jump)
                if (lineAt(pe.where) < 0 && pe.callLine < 0 && lineAt(k) >= 0) pe.callLine = lineAt(k);
                throw;
            }
            nx = to;
        } else if (mn == "jsr" && mode == AddressingMode::ABSOLUTE) {
            uint64_t to;
            target(k, in, to, "calls");
            own += listHelper(to) ? listCycles(to, fall, k) : callee(to, k);
            fall += (uint64_t)listAfter(to, fall);
            best = plus(own, arrive(r, fall));
            nx = fall;
        } else if (mn == "jmp" || mn == "jsr") {
            throw PathError{"a jump or call through a pointer: its time is not known", k};
        } else {
            best = plus(own, arrive(r, fall));
            nx = fall;
        }
        r.onPath.erase(k);
        r.worst[k] = best;
        r.next[k] = nx;
        r.own[k] = own;
        return best;
    }

    // --- stack = n (#773) ---------------------------------------------------
    // The most bytes a path puts below the stack pointer the budget starts
    // with: its pushes, a call's return address and its callee's most, a
    // frame cc45 makes (tsx txa sec sbc #n ... tax txs). As the cycles are
    // followed: a loop's way round taken as often as its bound when it
    // pushes more than it pulls (no bound needed when it does not)
    struct Depth { long peak = 0, net = 0; };   // (net: a way round's, to its header)
    static Depth noDepth() { return {NEG, NEG}; }
    static bool none(const Depth& d) { return d.peak <= NEG / 2; }

    // a stack error's message, for one the cycles' code made: "its time" is
    // the stack use here
    static PathError forStack(PathError pe) {
        size_t p = pe.msg.find("its time is not known");
        if (p != std::string::npos) pe.msg.replace(p, 21, "its stack use is not known");
        return pe;
    }

    // (#1235, lenient) a jump or call that leaves what can be followed: to an
    // address outside the program (the ROM's), through a pointer
    static bool leaves(const PathError& pe) {
        return pe.msg.find("outside the program") != std::string::npos || pe.msg.find("through a pointer") != std::string::npos;
    }
    static std::string shortcut(const PathError& pe) {
        if (pe.msg.find("through a pointer") != std::string::npos) return "a call or jump through a pointer";
        size_t a = pe.msg.find('$');
        return "a call outside the program" + (a != std::string::npos ? " (" + pe.msg.substr(a, 5) + ")" : std::string());
    }

    // what the instruction at k does to the stack pointer, when it does more
    // than push or pull: the frame's tsx txa sec sbc #n [bcc] tax txs (n
    // more), and the epilogue's tay txs tys back to the frame pointer (no
    // more: the frame's bytes then pulled are not counted again); else not known
    bool spWrite(uint64_t k, const std::string& mn, long& d) {
        const std::vector<uint8_t>& b = *segs_[segOf(k)].body;
        long o = (long)offOf(k);
        auto at = [&](long i, uint8_t v) { return i >= 0 && (size_t)i < b.size() && b[i] == v; };
        d = 0;
        if (mn == "txs") {
            if (at(o - 1, 0xA8) && at(o + 1, 0x2B)) return true;   // (tay txs tys)
            if (!at(o - 1, 0xAA)) return false;                    // (tax)
            long i = o - 1;
            if (at(i - 2, 0x90)) i -= 2;                           // (bcc: the slow way's pushes)
            if (!at(i - 2, 0xE9) || !at(i - 3, 0x38) || !at(i - 4, 0x8A) || !at(i - 5, 0xBA)) return false;
            d = b[i - 1];
            return true;
        }
        if (mn == "tys") return at(o - 1, 0x9A) && at(o - 2, 0xA8);   // (the epilogue's)
        return false;
    }

    Depth stackArrive(Region& r, uint64_t k) {
        switch (resolve(r, k)) {
            case Arrival::End: case Arrival::Back: return {0, 0};
            case Arrival::None: return noDepth();
            case Arrival::Parent: return stackArrive(*r.parent, k);
            case Arrival::Loop: return stackLoop(r, k);
            case Arrival::Node: break;
        }
        return stackNode(r, k);
    }

    Depth stackLoop(Region& r, uint64_t h) {
        auto c = r.loopStack.find(h);
        if (c != r.loopStack.end()) return {c->second.first, c->second.second};
        Graph* g = r.g;
        Region*& rr = g->rounds[h];
        if (!rr) rr = region(Region::Round, g, h, nullptr);
        Region*& ro = r.outs[h];
        if (!ro) ro = region(Region::Out, g, h, &r);
        Depth round = stackNode(*rr, h);
        Depth out = stackNode(*ro, h);
        if (none(out) && r.mode == Region::Top) throw PathError{"a loop with no way out: its stack use is not known", h};
        Depth v = out;
        if (!none(round)) {
            if (round.net <= 0) {
                // (each time round as deep as the first, or less)
                v.peak = std::max(round.peak, out.peak);
            } else {
                auto b = in_.bounds.find({segOf(h), offOf(h)});
                if (b == in_.bounds.end() || (b->second & ~kExactBound) == 0)
                    throw PathError{"a loop that pushes more than it pulls, whose number of iterations is not known "
                                    "(in assembly: .loopbound N): its stack use is not known", h};
                long n = (long)(b->second & ~kExactBound);
                // (after i times round, i * net deeper: the last way round
                // the (n - 1)th, then the way out)
                long last = n >= 2 ? plus((n - 2) * round.net, round.peak) : NEG;
                v.peak = std::max(last, plus((n - 1) * round.net, out.peak));
                v.net = plus((n - 1) * round.net, out.net);
            }
        }
        r.loopStack[h] = {v.peak, v.net};
        return v;
    }

    std::map<uint64_t, long> calleeStack_;
    std::set<uint64_t> calleeStackOnPath_;
    long calleeStack(uint64_t k, uint64_t from) {
        auto c = calleeStack_.find(k);
        if (c != calleeStack_.end()) {
            if (lenient_ && !notes_stack_.empty()) notes_stack_.back().insert(calleeNotes_[k].begin(), calleeNotes_[k].end());
            return c->second;
        }
        if (calleeStackOnPath_.count(k)) {
            if (!lenient_) throw PathError{"a recursive call: its stack use is not known", from};
            note("a recursive call (one level counted)");   // (#1235: its return address only)
            return 0;
        }
        calleeStackOnPath_.insert(k);
        if (lenient_) notes_stack_.push_back({});
        long v;
        try {
            Region* top = topRegion(k, {});
            Depth d = stackArrive(*top, k);
            v = none(d) ? 0 : d.peak;
        } catch (PathError& pe) {
            if (lineAt(pe.where) < 0 && pe.callLine < 0) pe.callLine = lineAt(from);
            throw;
        }
        calleeStackOnPath_.erase(k);
        calleeStack_[k] = v;
        if (lenient_) {
            calleeNotes_[k] = notes_stack_.back();
            notes_stack_.pop_back();
            if (!notes_stack_.empty()) notes_stack_.back().insert(calleeNotes_[k].begin(), calleeNotes_[k].end());
        }
        return v;
    }

    Depth stackNode(Region& r, uint64_t k) {
        auto w = r.stack.find(k);
        if (w != r.stack.end()) return {w->second.first, w->second.second};
        if (r.stackOnPath.count(k)) {
            if (!lenient_) throw PathError{"a loop entered other than at its first instruction: its stack use is not known", k};
            note("a loop entered other than at its first instruction (once round counted)");   // (#1235)
            return {0, 0};
        }
        r.stackOnPath.insert(k);
        const Segment& g = segs_[segOf(k)];
        uint32_t off = offOf(k);
        if (off >= g.body->size()) throw PathError{"a path runs past the end of the code", k};
        Ins in = decode(*g.body, off);
        if (!in.ok) throw PathError{"a path runs into bytes that are not an instruction", k};
        const std::string& mn = in.op.mn;
        AddressingMode mode = in.op.mode;
        uint64_t fall = key(segOf(k), off + in.size);
        long d = 0, call = 0;   // (call: a call's return address and its callee's most, while it runs)
        std::vector<uint64_t> next;
        bool ret = false;
        if (mn == "rts" || mn == "rti" || mn == "rtn" || mn == "brk") {
            ret = true;
        } else if (mn == "pha" || mn == "php" || mn == "phx" || mn == "phy" || mn == "phz") {
            d = 1;
        } else if (mn == "phw") {
            d = 2;
        } else if (mn == "pla" || mn == "plp" || mn == "plx" || mn == "ply" || mn == "plz") {
            d = -1;
        } else if (mn == "txs" || mn == "tys") {
            if (!spWrite(k, mn, d)) {
                if (!lenient_) throw PathError{"the stack pointer set (" + mn + "): its stack use is not known", k};
                note("the stack pointer set (a stack switched: not counted)");   // (#1235)
                d = 0;
            }
        }
        if (ret) {
        } else if (isRelative(mode)) {
            uint64_t to = key(segOf(k), (uint32_t)relTarget(g, off, mode));
            if (mn == "bsr" || mn == "lbsr") { call = 2 + calleeStack(to, k); next = {fall}; }
            else if (mn == "bra" || mn == "lbra") next = {to};
            else next = {fall, to};
        } else if (mn == "jmp" && mode == AddressingMode::ABSOLUTE) {
            uint64_t to;
            bool out = false;
            try {
                target(k, in, to, "jumps to");
            } catch (const PathError& pe) {
                if (!lenient_ || !leaves(pe)) throw forStack(pe);
                note(shortcut(pe));
                out = true;   // (lenient: the path ends there)
            }
            if (out) ret = true;
            else next = {to};
        } else if (mn == "jsr" && mode == AddressingMode::ABSOLUTE) {
            uint64_t to;
            bool out = false;
            try {
                target(k, in, to, "calls");
            } catch (const PathError& pe) {
                if (!lenient_ || !leaves(pe)) throw forStack(pe);
                note(shortcut(pe));
                out = true;   // (lenient: its return address only)
            }
            if (out) {
                call = 2;
                next = {fall};
            } else {
                call = 2 + calleeStack(to, k);
                next = {fall + (uint64_t)listAfter(to, fall)};
            }
        } else if (mn == "jmp" || mn == "jsr") {
            if (!lenient_) throw PathError{"a jump or call through a pointer: its stack use is not known", k};
            note("a call or jump through a pointer");
            if (mn == "jsr") {
                call = 2;
                next = {fall};
            } else {
                ret = true;
            }
        } else {
            next = {fall};
        }
        Depth v;
        if (ret) {
            v = r.mode == Region::Round ? noDepth() : Depth{0, 0};   // (out of a loop)
        } else {
            Depth best = noDepth();
            for (uint64_t n : next) {
                Depth x;
                try {
                    x = stackArrive(r, n);
                } catch (PathError& pe) {
                    if (mn == "jmp" && lineAt(pe.where) < 0 && pe.callLine < 0 && lineAt(k) >= 0) pe.callLine = lineAt(k);
                    throw;
                }
                if (none(x)) continue;
                best.peak = std::max(best.peak, x.peak);
                best.net = std::max(best.net, x.net);
            }
            if (!none(best)) v = {std::max({0L, call, d + best.peak}), d + best.net};
            else v = noDepth();
        }
        r.stackOnPath.erase(k);
        r.stack[k] = {v.peak, v.net};
        return v;
    }

    // --- zp = n (#773) ------------------------------------------------------
    // The base-page bytes the instructions the paths reach read or write,
    // and their callees': the operand's byte, its pointer's 2 ((zp),y), 4
    // ([zp],z, a quad's); of the base page in use (B). Before the link, a
    // base-page operand ln45 places is left to ln45
    void footprint(Graph* g, std::set<int>& out, std::set<uint64_t>& done) {
        for (const auto& [k, sz] : g->sizes) {
            const Segment& sg = segs_[segOf(k)];
            uint32_t off = offOf(k);
            Ins in = decode(*sg.body, off);
            if (!in.ok) continue;
            const std::string& mn = in.op.mn;
            AddressingMode mode = in.op.mode;
            int w = 0;
            switch (mode) {
                case AddressingMode::BASE_PAGE: case AddressingMode::BASE_PAGE_RELATIVE:
                    w = (in.prefix & 2) ? 4 : (mn == "inw" || mn == "dew") ? 2 : 1;
                    break;
                case AddressingMode::BASE_PAGE_INDIRECT_Y: case AddressingMode::BASE_PAGE_INDIRECT_Z:
                    w = (in.prefix & 1) ? 4 : 2;
                    break;
                case AddressingMode::BASE_PAGE_X: case AddressingMode::BASE_PAGE_Y:
                case AddressingMode::BASE_PAGE_X_INDIRECT:
                    if (lenient_) {   // (#1235: its operand's byte, the index not known)
                        note("a base-page access indexed by X or Y");
                        w = mode == AddressingMode::BASE_PAGE_X_INDIRECT ? 2 : 1;
                        break;
                    }
                    throw PathError{"a base-page access indexed by " +
                                    std::string(mode == AddressingMode::BASE_PAGE_Y ? "Y" : "X") +
                                    ": the base-page bytes it uses are not known", k};
                default: break;
            }
            if (w) {
                uint32_t opOff = off + (uint32_t)in.at + 1;
                if (!in_.linked && relocAt_.count(key(segOf(k), opOff)))
                    throw PathError{"a base-page address that ln45 places", k, true};
                uint8_t a = (*sg.body)[opOff];
                for (int i = 0; i < w; i++) out.insert((a + i) & 0xFF);
            }
            // (the callees'; a jump's target is in the graph already, or in
            // another object: ln45's)
            bool call = (mn == "jsr" || mn == "jmp") && mode == AddressingMode::ABSOLUTE;
            if (call || mn == "bsr" || mn == "lbsr") {
                uint64_t to;
                if (call) {
                    try {
                        target(k, in, to, mn == "jsr" ? "calls" : "jumps to");
                    } catch (PathError pe) {
                        if (lenient_ && leaves(pe)) {
                            note(shortcut(pe));
                            continue;
                        }
                        size_t p = pe.msg.find("its time is not known");
                        if (p != std::string::npos) pe.msg.replace(p, 21, "the base-page bytes it uses are not known");
                        throw pe;
                    }
                } else {
                    to = key(segOf(k), (uint32_t)relTarget(sg, off, mode));
                }
                if (mn == "jmp") continue;
                if (mn == "jsr") listAfter(to, key(segOf(k), off + (uint32_t)in.size), &out);
                if (done.insert(to).second) {
                    try {
                        footprint(graph(to, {}), out, done);
                    } catch (PathError& pe) {
                        if (lineAt(pe.where) < 0 && pe.callLine < 0) pe.callLine = lineAt(k);
                        throw;
                    }
                }
            } else if ((mn == "jmp" || mn == "jsr") && mode != AddressingMode::ABSOLUTE) {
                if (lenient_) {
                    note("a call or jump through a pointer");
                    continue;
                }
                throw PathError{"a jump or call through a pointer: the base-page bytes it uses are not known", k};
            }
        }
    }

    // --- total_bytes = n (#773) ---------------------------------------------
    // The bytes of the instructions the paths reach and of every routine they
    // call (its own paths', and on), shared with other code or not, each
    // instruction once; exact's filler after them too. A call outside the
    // program (the ROM's) adds none: that code is not the program's. parts:
    // the budget's own bytes, then the routines' by name, the most first
    std::string routineName(uint64_t k) {
        auto n = in_.names.find({segOf(k), offOf(k)});
        if (n != in_.names.end()) return n->second;
        char buf[32];
        snprintf(buf, sizeof buf, "the routine at $%04X", (unsigned)(segs_[segOf(k)].base + offOf(k)));
        return buf;
    }

    long totalBytes(Graph* top, uint64_t start, std::string& parts) {
        std::map<uint64_t, int> all;              // the instructions counted: their bytes
        std::map<uint64_t, size_t> owner;         // ... and the routine (an index into roots) they count in
        std::vector<std::pair<uint64_t, Graph*>> roots{{start, top}};
        std::vector<std::pair<uint64_t, size_t>> from{{0, 0}};   // a routine's first call: where, in which routine
        std::set<uint64_t> seen{start};
        // (an error in code of no line of the budget's: the line of the call that got there)
        auto callLine = [&](PathError& pe, size_t r) {
            if (lineAt(pe.where) >= 0 || pe.callLine >= 0) return;
            for (; r > 0; r = from[r].second)
                if (lineAt(from[r].first) >= 0) { pe.callLine = lineAt(from[r].first); return; }
        };
        for (size_t r = 0; r < roots.size(); r++) {
            for (const auto& [k, sz] : roots[r].second->sizes) {
                if (!all.emplace(k, sz).second) continue;
                owner[k] = r;
                const Segment& sg = segs_[segOf(k)];
                uint32_t off = offOf(k);
                Ins in = decode(*sg.body, off);
                if (!in.ok) continue;
                const std::string& mn = in.op.mn;
                AddressingMode mode = in.op.mode;
                uint64_t to;
                if ((mn == "jsr" || mn == "jmp") && mode == AddressingMode::ABSOLUTE) {
                    try {
                        target(k, in, to, mn == "jsr" ? "calls" : "jumps to");
                    } catch (PathError pe) {
                        if (pe.external) throw;
                        if (pe.msg.find(", outside the program: ") != std::string::npos) continue;   // (the ROM's)
                        size_t p = pe.msg.find("its time is not known");
                        if (p != std::string::npos) pe.msg.replace(p, 21, "its size is not known");
                        callLine(pe, r);
                        throw pe;
                    }
                    if (mn == "jmp") continue;   // (its code on the paths: in the graph already)
                } else if (mn == "bsr" || mn == "lbsr") {
                    to = key(segOf(k), (uint32_t)relTarget(sg, off, mode));
                } else if (mn == "jmp" || mn == "jsr") {
                    PathError pe{"a jump or call through a pointer: its size is not known", k};
                    callLine(pe, r);
                    throw pe;
                } else {
                    continue;
                }
                if (!seen.insert(to).second) continue;
                roots.push_back({to, graph(to, {})});
                from.push_back({k, r});
            }
        }
        // (exact's filler right after counted code: that code's routine's)
        std::vector<long> own(roots.size(), 0);
        for (const auto& [k, sz] : all) own[owner[k]] += sz;
        std::map<uint64_t, size_t> ends;
        for (const auto& [k, sz] : all) ends[k + (uint64_t)sz] = owner[k];
        for (const auto& [at, n] : in_.fill) {
            auto e = ends.find(key(at.first, at.second));
            if (e == ends.end()) continue;
            own[e->second] += n;
            ends[e->first + n] = e->second;
        }
        long total = 0;
        for (long b : own) total += b;
        // (the routines by their bytes, the most first: at most four by name)
        std::vector<std::pair<long, std::string>> called;
        for (size_t r = 1; r < roots.size(); r++)
            if (own[r] > 0) called.push_back({own[r], routineName(roots[r].first)});
        std::stable_sort(called.begin(), called.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        parts = "its own " + std::to_string(own[0]);
        long rest = 0;
        for (size_t i = 0; i < called.size(); i++) {
            if (i < 4) parts += (i ? ", " : "; ") + called[i].second + " " + std::to_string(called[i].first);
            else rest += called[i].first;
        }
        if (called.size() > 4)
            parts += ", " + std::to_string(called.size() - 4) + " more " + std::to_string(rest);
        return total;
    }

    static std::string zpRanges(const std::set<int>& z) {
        std::string s;
        char buf[16];
        for (auto it = z.begin(); it != z.end();) {
            int a = *it, b = a;
            while (++it != z.end() && *it == b + 1) b++;
            if (a == b) snprintf(buf, sizeof buf, "$%02X", a);
            else snprintf(buf, sizeof buf, "$%02X-$%02X", a, b);
            s += (s.empty() ? "" : ", ") + std::string(buf);
        }
        return s;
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

std::vector<Pad> plan(const Input& in, std::vector<std::string>& errors) { return Checker(in, false).plan(errors); }

std::vector<CallTime> times(const Input& in, const std::vector<std::pair<std::string, std::pair<int, uint32_t>>>& routines) {
    Checker c(in, false);
    std::vector<CallTime> out;
    for (const auto& [name, at] : routines) out.push_back(c.timeOf(name, key(at.first, at.second)));
    return out;
}

std::vector<Usage> usage(const Input& in, const std::vector<std::pair<std::string, std::pair<int, uint32_t>>>& routines) {
    std::vector<Usage> out;
    auto c = std::make_unique<Checker>(in, false);
    for (const auto& [name, at] : routines) {
        bool failed = false;
        out.push_back(c->useOf(name, key(at.first, at.second), failed));
        if (failed) c = std::make_unique<Checker>(in, false);   // (its caches after an error: a fresh walker)
    }
    return out;
}

// OPT_CALLTIME records (O45Types.hpp): entries, each a kind byte, then
//   'T' a routine's time: its name (NUL-terminated), shortest(4) longest(4) cycles
//   'U' a routine whose time is not known: its name, then why (each NUL-terminated)
std::vector<std::vector<uint8_t>> encodeTimes(const std::vector<CallTime>& times) {
    std::vector<std::vector<uint8_t>> recs;
    const size_t max = O45_OPT_PAYLOAD_MAX;
    std::vector<uint8_t> cur;
    for (const auto& t : times) {
        if (t.name.size() > 120) continue;
        std::vector<uint8_t> e{(uint8_t)(t.known ? 'T' : 'U')};
        e.insert(e.end(), t.name.begin(), t.name.end());
        e.push_back(0);
        if (t.known) {
            put32(e, (uint32_t)t.lo);
            put32(e, (uint32_t)t.hi);
        } else {
            std::string w = t.why.substr(0, max - e.size() - 1);
            e.insert(e.end(), w.begin(), w.end());
            e.push_back(0);
        }
        if (cur.size() + e.size() > max) { recs.push_back(cur); cur.clear(); }
        cur.insert(cur.end(), e.begin(), e.end());
    }
    if (!cur.empty()) recs.push_back(cur);
    return recs;
}

bool decodeTimes(const std::vector<uint8_t>& p, std::vector<CallTime>& out) {
    size_t i = 0;
    auto str = [&](std::string& s) {
        while (i < p.size() && p[i]) s += (char)p[i++];
        if (i >= p.size()) return false;
        i++;
        return true;
    };
    while (i < p.size()) {
        CallTime t;
        uint8_t kind = p[i++];
        if ((kind != 'T' && kind != 'U') || !str(t.name)) return false;
        if (kind == 'T') {
            if (i + 8 > p.size()) return false;
            t.known = true;
            t.lo = (long)get32(p, i);
            t.hi = (long)get32(p, i);
        } else if (!str(t.why)) {
            return false;
        }
        out.push_back(t);
    }
    return true;
}

// OPT_BUDGET records (O45Types.hpp): a kind byte, then
//   'F' the file of the budgets after it (NUL-terminated)
//   'B' a budget: offset(4) cycles(4) bytes(4) flags(1: bit 0 exact) line(4)
//       column(2) count(1), then count offsets(4) of its ends
//   'E' more ends of the last budget: offsets(4)
//   'Z' the last budget's stack(4) and zp(4) limits, then total_bytes(4) (when one is set)
//   'L' the line map: offset(4) line(4, signed) pairs, where the line changes
//   'S' the instructions a store writes into: offsets(4)
//   'N' the loops' bounds: offset(4) count(4) pairs
//   'P' exact's filler bytes: offset(4) count(4) pairs
std::vector<std::vector<uint8_t>> encode(const std::vector<Marker>& markers, const std::map<uint32_t, int>& lines,
                                         const std::set<uint32_t>& selfModified, const std::map<uint32_t, uint32_t>& bounds,
                                         const std::map<uint32_t, uint32_t>& fill) {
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
        if (m.stack > 0 || m.zp > 0 || m.total > 0) {   // (the last budget's stack = n, zp = n, total_bytes = n)
            std::vector<uint8_t> z{'Z'};
            put32(z, (uint32_t)m.stack);
            put32(z, (uint32_t)m.zp);
            put32(z, (uint32_t)m.total);
            recs.push_back(z);
        }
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
    std::vector<uint8_t> nb{'N'};
    for (const auto& [off, n] : bounds) {
        if (nb.size() + 8 > max) { recs.push_back(nb); nb = {'N'}; }
        put32(nb, off);
        put32(nb, n);
    }
    if (nb.size() > 1) recs.push_back(nb);
    std::vector<uint8_t> fb{'P'};
    for (const auto& [off, n] : fill) {
        if (fb.size() + 8 > max) { recs.push_back(fb); fb = {'P'}; }
        put32(fb, off);
        put32(fb, n);
    }
    if (fb.size() > 1) recs.push_back(fb);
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
            case 'Z':
                if (out.markers.empty() || p.size() < 9) return false;
                out.markers.back().stack = (long)get32(p, i);
                out.markers.back().zp = (long)get32(p, i);
                if (p.size() >= 13) out.markers.back().total = (long)get32(p, i);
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
            case 'N':
                while (i + 8 <= p.size()) {
                    uint32_t off = get32(p, i);
                    out.bounds[off] = get32(p, i);
                }
                break;
            case 'P':
                while (i + 8 <= p.size()) {
                    uint32_t off = get32(p, i);
                    out.fill[off] = get32(p, i);
                }
                break;
            default:
                return false;
        }
    }
    return true;
}
}  // namespace budget
