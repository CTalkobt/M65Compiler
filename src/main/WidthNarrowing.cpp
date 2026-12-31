// WidthNarrowing.cpp — the KnownBits pass (#1352): an integer operation
// computed at the narrowest width its result needs.
//
// Two facts per temporary (a vreg defined once, not a variable's slot):
//  - the bits that can be nonzero (KnownBits.cpp's analysis, #350);
//  - the bits its uses read (demanded bits, worked out here backwards:
//    (int)x reads x's low 16 bits, x & 0xFF its low byte, x + y every bit
//    up to the highest one read -- a carry goes up, never down).
// An operation whose low w bits depend only on its operands' low w bits
// (+ - * & | ^ ~ neg, << by any count; >> by a constant from bits up to
// w) is done at w = 8 or 16 when no bit above w is both read and possibly
// nonzero; its result is zero-extended back, and a truncation of it reads
// the narrow value. Comparisons of values whose high bytes are known 0 are
// made on the low bytes; x & m is x when m covers every bit x can have.
//
// puff2's bits(): (int)(val & ((1L << need) - 1)) -- a 32-bit shift loop,
// decrement and and, of which (int) reads 16 bits -- is a 16-bit one.
//
// Only where it pays: a narrowed operation whose result some use still
// reads at the full width (a store, a call, a 32-bit comparison) keeps the
// zero-extension, so it is narrowed only when it is costly at its width
// (a multiplication, a shift by a variable count).
#include "IROptimizer.hpp"
#include "KnownBits.hpp"
#include <map>
#include <set>
#include <vector>

namespace ir {

namespace {

uint64_t widthMask(Type t) {
    switch (t) {
        case Type::I8: return 0xFF;
        case Type::I16: case Type::PTR: return 0xFFFF;
        case Type::I32: return 0xFFFFFFFFULL;
        default: return ~0ULL;
    }
}

uint64_t maskOf(int w) { return w >= 64 ? ~0ULL : ((1ULL << w) - 1); }

Type typeOfWidth(int w) { return w == 8 ? Type::I8 : w == 16 ? Type::I16 : Type::I32; }

int widthOf(Type t) { return KnownBits::width(t); }

uint64_t upTo(uint64_t d) {   // every bit up to d's highest
    if (!d) return 0;
    int hb = 63;
    while (!(d >> hb & 1)) hb--;
    return hb >= 63 ? ~0ULL : ((1ULL << (hb + 1)) - 1);
}

bool isShift(Op op) { return op == Op::SHL || op == Op::LSL || op == Op::SHR || op == Op::LSR; }
bool isRightShift(Op op) { return op == Op::SHR || op == Op::LSR; }
bool isCompare(Op op) {
    switch (op) {
        case Op::CMP_EQ: case Op::CMP_NE: case Op::CMP_LT: case Op::CMP_LE: case Op::CMP_GT: case Op::CMP_GE:
        case Op::CMP_LTU: case Op::CMP_LEU: case Op::CMP_GTU: case Op::CMP_GEU:
            return true;
        default:
            return false;
    }
}
bool isSignedCompare(Op op) {
    return op == Op::CMP_LT || op == Op::CMP_LE || op == Op::CMP_GT || op == Op::CMP_GE;
}
// low w bits of the result from the operands' low w bits alone
bool lowBitsOp(Op op) {
    switch (op) {
        case Op::ADD: case Op::SUB: case Op::MUL: case Op::MUL_U:
        case Op::AND: case Op::OR: case Op::XOR: case Op::NOT: case Op::NEG:
        case Op::SHL: case Op::LSL:
            return true;
        default:
            return false;
    }
}

void trace(const std::string& func, const std::string& action, const SourceLoc& loc) {
    if (!optTrace) return;
    *optTrace << "[known-bits] " << func;
    if (loc.valid()) {
        std::string f = loc.file;
        auto slash = f.rfind('/');
        if (slash != std::string::npos) f = f.substr(slash + 1);
        *optTrace << " (" << f << ":" << loc.line << ")";
    }
    *optTrace << ": " << action << "\n";
}

struct Narrowing {
    Function& fn;
    KnownBits kb;
    std::map<uint32_t, int> defCount;
    std::map<uint32_t, const Inst*> defOf;
    std::map<uint32_t, uint64_t> demand;

    explicit Narrowing(Function& f) : fn(f) {}

    // a temporary: defined once, not a variable, a parameter or in memory
    bool temp(uint32_t v) const {
        auto it = defCount.find(v);
        return it != defCount.end() && it->second == 1 && !fn.localSlotVregs.count(v) &&
               !fn.memoryVregs.count(v) && !fn.volatileVregs.count(v) && v >= fn.paramTypes.size() &&
               !fn.vregSizes.count(v) && !fn.registerVregs.count(v);
    }
    // the bits an operand can have nonzero, within width w
    uint64_t possible(const Operand& o, int w) const {
        if (o.isImm()) return (uint64_t)o.immVal & maskOf(w);
        return ~kb.of(o, w) & maskOf(w);
    }
    uint64_t demandOf(uint32_t v) const {
        auto it = demand.find(v);
        return it == demand.end() ? ~0ULL : it->second;
    }

    void analyse() {
        defCount.clear(); defOf.clear(); demand.clear();
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts)
                if (in.dest.isVreg() && in.op != Op::STORE) { defCount[in.dest.vregId]++; defOf[in.dest.vregId] = &in; }
        kb = computeKnownBits(fn);
        // demanded bits, from the uses backwards (a temporary nothing reads: 0)
        for (bool ch = true; ch;) {
            ch = false;
            for (auto bi = fn.blocks.rbegin(); bi != fn.blocks.rend(); ++bi)
                for (auto ii = bi->insts.rbegin(); ii != bi->insts.rend(); ++ii) {
                    const Inst& in = *ii;
                    const bool t = in.dest.isVreg() && in.op != Op::STORE && temp(in.dest.vregId);
                    uint64_t D = t ? (demand.count(in.dest.vregId) ? demand[in.dest.vregId] : 0) : ~0ULL;
                    D &= widthMask(in.resultType);
                    auto need = [&](const Operand& o, uint64_t m) {
                        if (!o.isVreg()) return;
                        uint64_t nw = m & widthMask(o.type);
                        if (!temp(o.vregId)) nw = ~0ULL;
                        uint64_t& cur = demand[o.vregId];
                        if ((cur | nw) != cur) { cur |= nw; ch = true; }
                    };
                    const bool k2 = in.src2.isImm() && in.src2.immVal >= 0 && in.src2.immVal < 64;
                    const int k = k2 ? (int)in.src2.immVal : 0;
                    const uint64_t M = widthMask(in.resultType);
                    switch (in.op) {
                        case Op::TRUNC: case Op::COPY:
                            need(in.src1, D);
                            break;
                        case Op::ZEXT:
                            need(in.src1, D & widthMask(in.src1.type));
                            break;
                        case Op::SEXT: {
                            uint64_t sm = widthMask(in.src1.type);
                            need(in.src1, (D & sm) | ((D & ~sm) ? ((sm >> 1) + 1) : 0));
                            break;
                        }
                        case Op::ADD: case Op::SUB: case Op::MUL: case Op::MUL_U: case Op::NEG:
                            need(in.src1, upTo(D));
                            need(in.src2, upTo(D));
                            break;
                        case Op::AND:
                            // (a bit the other operand has 0 is not read)
                            need(in.src1, D & ~kb.of(in.src2, widthOf(in.resultType)));
                            need(in.src2, D & ~kb.of(in.src1, widthOf(in.resultType)));
                            break;
                        case Op::OR: case Op::XOR: case Op::NOT:
                            need(in.src1, D);
                            need(in.src2, D);
                            break;
                        case Op::SHL: case Op::LSL:
                            need(in.src1, k2 ? D >> k : upTo(D));
                            need(in.src2, ~0ULL);
                            break;
                        case Op::SHR: case Op::LSR:
                            need(in.src1, k2 ? (D << k) & M : ~0ULL);
                            need(in.src2, ~0ULL);
                            break;
                        case Op::ASR:
                            need(in.src1, k2 ? ((D << k) & M) | ((D & ~(M >> k)) ? ((M >> 1) + 1) : 0) : ~0ULL);
                            need(in.src2, ~0ULL);
                            break;
                        default:
                            need(in.src1, ~0ULL);
                            need(in.src2, ~0ULL);
                            if (in.op == Op::STORE || in.op == Op::STORE_ZP) need(in.dest, ~0ULL);
                            break;
                    }
                    for (const auto& a : in.args) need(a, ~0ULL);
                    for (const auto& ph : in.phiIncoming) need(ph.first, ~0ULL);
                }
        }
    }

    // the width (8 or 16) inst can be computed at, or 0
    int narrowWidth(const Inst& in) const {
        if (!in.dest.isVreg() || !temp(in.dest.vregId)) return 0;
        if (in.resultType != Type::I16 && in.resultType != Type::I32) return 0;
        if (!in.args.empty() || in.elemOffset || in.inSeg) return 0;
        const int W = widthOf(in.resultType);
        const uint64_t D = demandOf(in.dest.vregId) & maskOf(W);
        const uint64_t K = possible(in.dest, W);
        for (int w : {8, 16}) {
            if (w >= W) break;
            const uint64_t wm = maskOf(w);
            if (lowBitsOp(in.op)) {
                // (a constant count of w or more: not a narrow shift's count)
                if ((in.op == Op::SHL || in.op == Op::LSL) && in.src2.isImm() &&
                    (in.src2.immVal < 0 || in.src2.immVal >= w))
                    continue;
                if (!(D & K & ~wm)) return w;
            } else if (isRightShift(in.op)) {
                if (in.src2.isImm() && in.src2.immVal >= 0 && in.src2.immVal < w) {
                    if (!(D & K & ~(wm >> in.src2.immVal))) return w;
                } else if (!(possible(in.src1, W) & ~wm) && !(D & K & ~wm)) {
                    return w;   // (a variable count: the value fits w bits)
                }
            }
        }
        return 0;
    }

    // the width (8 or 16) a comparison can be made at, or 0
    int compareWidth(const Inst& in) const {
        if (!isCompare(in.op)) return 0;
        Type ot = in.src1.isVreg() ? in.src1.type : in.src2.type;
        if (ot != Type::I16 && ot != Type::I32) return 0;
        if ((in.src1.isVreg() && in.src1.type != ot) || (in.src2.isVreg() && in.src2.type != ot)) return 0;
        if (!in.src1.isVreg() && !in.src1.isImm()) return 0;
        if (!in.src2.isVreg() && !in.src2.isImm()) return 0;
        const int W = widthOf(ot);
        uint64_t K = possible(in.src1, W) | possible(in.src2, W);
        for (int w : {8, 16}) {
            if (w >= W) break;
            // (signed: both non-negative at w, then at W too)
            uint64_t fit = isSignedCompare(in.op) ? maskOf(w - 1) : maskOf(w);
            if (!(K & ~fit)) return w;
        }
        return 0;
    }

    // costly at its width: worth a zero-extension the uses still need
    static bool costly(const Inst& in) {
        if (in.op == Op::MUL || in.op == Op::MUL_U) return true;
        return isShift(in.op) && !in.src2.isImm();
    }

    bool run();
};

bool Narrowing::run() {
    analyse();
    bool changed = false;

    // x & m, m covering every bit x can have: x
    for (auto& b : fn.blocks)
        for (auto& in : b.insts) {
            if (in.op != Op::AND || !in.dest.isVreg()) continue;
            const int W = widthOf(in.resultType);
            if (W >= 64) continue;
            for (int s = 0; s < 2; s++) {
                const Operand& x = s ? in.src2 : in.src1;
                const Operand& m = s ? in.src1 : in.src2;
                if (!m.isImm() || !x.isVreg() || x.type != in.resultType) continue;
                if (possible(x, W) & ~((uint64_t)m.immVal & maskOf(W))) continue;
                trace(fn.name, "v" + std::to_string(in.dest.vregId) + " = v" + std::to_string(x.vregId) +
                      " & " + std::to_string(m.immVal) + ": the mask keeps every bit it can have", in.loc);
                Operand keep = x;
                in.op = Op::COPY;
                in.src1 = keep;
                in.src2 = Operand::none();
                changed = true;
                break;
            }
        }
    if (changed) analyse();

    // the operations to narrow, and their widths
    std::map<uint32_t, int> width;   // dest vreg -> w
    for (const auto& b : fn.blocks)
        for (const auto& in : b.insts)
            if (int w = narrowWidth(in)) width[in.dest.vregId] = w;
    std::set<const Inst*> cmps;
    for (const auto& b : fn.blocks)
        for (const auto& in : b.insts)
            if (compareWidth(in)) cmps.insert(&in);

    // a use that can read the narrow value: a truncation, an operation
    // narrowed too, a narrowed comparison, an element's index
    std::map<uint32_t, std::vector<const Inst*>> uses;
    for (const auto& b : fn.blocks)
        for (const auto& in : b.insts) {
            for (const Operand* o : {&in.src1, &in.src2})
                if (o->isVreg()) uses[o->vregId].push_back(&in);
            for (const auto& a : in.args) if (a.isVreg()) uses[a.vregId].push_back(&in);
            for (const auto& ph : in.phiIncoming) if (ph.first.isVreg()) uses[ph.first.vregId].push_back(&in);
            if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.dest.isVreg()) uses[in.dest.vregId].push_back(&in);
        }
    auto narrowUse = [&](uint32_t v, const Inst* u) {
        if (u->op == Op::TRUNC && u->src1.isVreg() && u->src1.vregId == v) return true;
        if (u->dest.isVreg() && width.count(u->dest.vregId) &&
            !(u->args.size()) && !(u->op == Op::STORE || u->op == Op::STORE_ZP)) return true;
        if (cmps.count(u)) return true;
        // an element's index (an unsigned byte index is passed as i8; a use
        // reading every bit was narrowed only if every bit it can have fits)
        if (u->op == Op::ADDR_ELEM && u->src2.isVreg() && u->src2.vregId == v &&
            !(u->src1.isVreg() && u->src1.vregId == v)) return true;
        return false;
    };
    for (bool ch = true; ch;) {
        ch = false;
        for (auto it = width.begin(); it != width.end();) {
            const Inst* d = defOf[it->first];
            bool wide = false;
            for (const Inst* u : uses[it->first]) if (!narrowUse(it->first, u)) wide = true;
            if (wide && !costly(*d)) { it = width.erase(it); ch = true; }
            else ++it;
        }
    }
    if (width.empty() && cmps.empty()) return changed;

    // the narrow vregs
    std::map<uint32_t, uint32_t> narrowOf;
    for (const auto& [v, w] : width) {
        uint32_t n = fn.allocVreg();
        fn.vregTypes[n] = typeOfWidth(w);
        narrowOf[v] = n;
    }
    // (the definitions lower() looks at, copied: the blocks are rebuilt
    // one by one below)
    std::map<uint32_t, Inst> snap;
    for (const auto& [v, d] : defOf)
        if (temp(v) && (d->op == Op::CONST || d->op == Op::ZEXT || d->op == Op::SEXT)) snap[v] = *d;
    // a vreg whose value is the same wherever it is read: a temporary, or a
    // parameter nothing assigns
    std::set<uint32_t> written;
    for (const auto& b : fn.blocks)
        for (const auto& in : b.insts) {
            if (in.dest.isVreg() && in.op != Op::STORE) written.insert(in.dest.vregId);
            if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.src2.isVreg()) written.insert(in.src2.vregId);
            if (in.op == Op::ADDR_LOCAL && in.src1.isVreg()) written.insert(in.src1.vregId);
        }
    auto stable = [&](uint32_t v) {
        if (temp(v)) return true;
        return v < fn.paramTypes.size() && !written.count(v) && !fn.memoryVregs.count(v) && !fn.volatileVregs.count(v);
    };
    // an operand at width w, instructions to make it put in pre
    auto lower = [&](const Operand& o, int w, std::vector<Inst>& pre, const SourceLoc& loc) -> Operand {
        const Type T = typeOfWidth(w);
        if (o.isImm()) return Operand::imm((int64_t)((uint64_t)o.immVal & maskOf(w)), T);
        if (!o.isVreg()) return o;
        auto nit = narrowOf.find(o.vregId);
        Operand src = o;
        int sw = widthOf(o.type);
        if (nit != narrowOf.end()) {
            src = Operand::vreg(nit->second, typeOfWidth(width[o.vregId]));
            sw = width[o.vregId];
        } else if (snap.count(o.vregId)) {
            const Inst* d = &snap[o.vregId];
            if (d->op == Op::CONST && d->src1.isImm())
                return Operand::imm((int64_t)((uint64_t)d->src1.immVal & maskOf(w)), T);
            // (a byte or word zero- or sign-extended: its own bits)
            if ((d->op == Op::ZEXT || d->op == Op::SEXT) && d->src1.isVreg() && !stable(d->src1.vregId)) {
                // (its source may have changed since: the extended value itself)
            } else if ((d->op == Op::ZEXT || d->op == Op::SEXT) && d->src1.isVreg() && widthOf(d->src1.type) >= w) {
                src = d->src1;
                sw = widthOf(d->src1.type);
            } else if ((d->op == Op::ZEXT || d->op == Op::SEXT) && d->src1.isVreg() && widthOf(d->src1.type) < w) {
                src = d->src1;   // (then extended to w the same way)
                sw = widthOf(d->src1.type);
                uint32_t t = fn.allocVreg();
                fn.vregTypes[t] = T;
                Inst e;
                e.op = d->op; e.dest = Operand::vreg(t, T); e.src1 = src; e.resultType = T; e.loc = loc;
                pre.push_back(e);
                return e.dest;
            }
        }
        if (sw == w) return src;
        uint32_t t = fn.allocVreg();
        fn.vregTypes[t] = T;
        Inst c;
        c.op = sw > w ? Op::TRUNC : Op::ZEXT;
        c.dest = Operand::vreg(t, T); c.src1 = src; c.resultType = T; c.loc = loc;
        pre.push_back(c);
        return c.dest;
    };

    for (auto& b : fn.blocks) {
        std::vector<Inst> out;
        out.reserve(b.insts.size());
        for (auto& in : b.insts) {
            std::vector<Inst> pre;
            if (in.dest.isVreg() && narrowOf.count(in.dest.vregId) && in.op != Op::STORE) {
                const int w = width[in.dest.vregId];
                const Type T = typeOfWidth(w);
                const Type wide = in.resultType;
                const Operand oldDest = in.dest;
                Inst n = in;
                n.src1 = lower(in.src1, w, pre, in.loc);
                if (!(isShift(in.op))) n.src2 = lower(in.src2, w, pre, in.loc);
                n.dest = Operand::vreg(narrowOf[in.dest.vregId], T);
                n.resultType = T;
                trace(fn.name, "v" + std::to_string(oldDest.vregId) + " computed in " + std::to_string(w) +
                      " bits (of " + std::to_string(widthOf(wide)) + ")", in.loc);
                Inst z;
                z.op = Op::ZEXT; z.dest = oldDest; z.src1 = n.dest; z.resultType = wide; z.loc = in.loc;
                for (auto& p : pre) out.push_back(p);
                out.push_back(n);
                out.push_back(z);
                changed = true;
                continue;
            }
            if (cmps.count(&in)) {
                const int w = compareWidth(in);
                Inst n = in;
                n.src1 = lower(in.src1, w, pre, in.loc);
                n.src2 = lower(in.src2, w, pre, in.loc);
                trace(fn.name, "comparison in " + std::to_string(w) + " bits (its operands' high bytes are 0)", in.loc);
                for (auto& p : pre) out.push_back(p);
                out.push_back(n);
                changed = true;
                continue;
            }
            // a truncation of a narrowed value: from the narrow one
            if (in.op == Op::TRUNC && in.src1.isVreg() && narrowOf.count(in.src1.vregId)) {
                const int w = width[in.src1.vregId];
                const int tw = widthOf(in.resultType);
                Operand n = Operand::vreg(narrowOf[in.src1.vregId], typeOfWidth(w));
                in.src1 = n;
                if (tw == w) in.op = Op::COPY;
                else if (tw > w) in.op = Op::ZEXT;
                changed = true;
            }
            // an element index that was narrowed (sieve_bit's flags[k / 8] &=
            // ~bitv[k & 7]: k & 7 a byte)
            if (in.op == Op::ADDR_ELEM && in.src2.isVreg() && narrowOf.count(in.src2.vregId) &&
                !(in.src1.isVreg() && narrowOf.count(in.src1.vregId))) {
                in.src2 = Operand::vreg(narrowOf[in.src2.vregId], typeOfWidth(width[in.src2.vregId]));
                changed = true;
            }
            // (a shift's count stays the full-width value: the code generator
            // reads a count at the shift's width -- tgi_bpsetup.c's
            // 0xFF00u >> ((x2 & 7) + 1) with a byte count drew wrong ends)
            out.push_back(in);
        }
        b.insts.swap(out);
    }

    // extensions and truncations nothing reads any more
    for (bool ch = true; ch;) {
        ch = false;
        std::map<uint32_t, int> used;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts) {
                for (const Operand* o : {&in.src1, &in.src2}) if (o->isVreg()) used[o->vregId]++;
                for (const auto& a : in.args) if (a.isVreg()) used[a.vregId]++;
                for (const auto& ph : in.phiIncoming) if (ph.first.isVreg()) used[ph.first.vregId]++;
                if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.dest.isVreg()) used[in.dest.vregId]++;
            }
        std::map<uint32_t, int> defs;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts)
                if (in.dest.isVreg() && in.op != Op::STORE) defs[in.dest.vregId]++;
        for (auto& b : fn.blocks)
            for (auto& in : b.insts) {
                if (in.op != Op::ZEXT && in.op != Op::TRUNC && in.op != Op::SEXT && in.op != Op::COPY &&
                    in.op != Op::CONST)
                    continue;
                if (!in.dest.isVreg() || used[in.dest.vregId] || defs[in.dest.vregId] != 1) continue;
                uint32_t v = in.dest.vregId;
                if (fn.localSlotVregs.count(v) || fn.memoryVregs.count(v) || v < fn.paramTypes.size() ||
                    fn.registerVregs.count(v))
                    continue;
                in = Inst();
                in.op = Op::NOP;
                ch = true;
            }
    }
    return changed;
}

}  // namespace

void optimizeKnownBits(Module& mod) {
    for (auto& fn : mod.functions) {
        if (fn.noOptimize || (passEnabled && !passEnabled(fn, "KnownBits"))) continue;
        bool phi = false;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts)
                if (in.op == Op::PHI) phi = true;
        if (phi) continue;
        for (int round = 0; round < 4; round++) {
            Narrowing n(fn);
            if (!n.run()) break;
        }
    }
}

}  // namespace ir
