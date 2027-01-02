#include "IRInline.hpp"
#include <cstdio>
#include "Logger.hpp"
#include <functional>
#include <optional>
#include "IROptimizer.hpp"
#include <algorithm>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <vector>

namespace ir {

std::ostream* optTrace = nullptr;
std::function<bool(const Function&, const char*)> passEnabled;

static bool runOn(const Function& fn, const char* pass) {
    if (fn.noOptimize) return false;    // #pragma cc45 optimize(off)
    return !passEnabled || passEnabled(fn, pass);
}

// A direct call of a __pure / __attribute__((pure)) function: 1, or of an
// __attribute__((const)) one: 2; else 0 (Issue #76)
static int purityOf(const Module& mod, const Inst& in) {
    if ((in.op != Op::CALL && in.op != Op::CALL_VOID) || in.src1.kind != OperandKind::GLOBAL) return 0;
    auto it = mod.pureFunctions.find(in.src1.name);
    return it == mod.pureFunctions.end() ? 0 : it->second;
}

static bool sameOperand(const Operand& a, const Operand& b) {
    return a.kind == b.kind && a.vregId == b.vregId && a.immVal == b.immVal && a.name == b.name;
}

static void trace(const char* pass, const std::string& func, const std::string& action,
                  const SourceLoc& loc = {}) {
    if (optTrace) {
        *optTrace << "[" << pass << "] " << func;
        if (loc.valid()) {
            std::string f = loc.file;
            auto slash = f.rfind('/');
            if (slash != std::string::npos) f = f.substr(slash + 1);
            *optTrace << " (" << f << ":" << loc.line << ")";
        }
        *optTrace << ": " << action << "\n";
    }
}

namespace {

struct ExprKey {
    Op op;
    Operand src1;
    Operand src2;
    Type type;
    uint8_t byteWidth;
    std::string name;
    int elemOffset = 0;   // ADDR_ELEM / LOAD: bytes added to a global base
    std::string base;     // LOAD: the global its address is in (#320)
    // the instruction's args (ADDR_ELEM: its element size; &p[i] of a char
    // and of an int are not one address)
    std::string args;

    bool operator==(const ExprKey& o) const {
        return op == o.op && elemOffset == o.elemOffset && args == o.args &&
               src1.kind == o.src1.kind && src1.vregId == o.src1.vregId && src1.immVal == o.src1.immVal && src1.name == o.src1.name &&
               src2.kind == o.src2.kind && src2.vregId == o.src2.vregId && src2.immVal == o.src2.immVal && src2.name == o.src2.name &&
               type == o.type &&
               byteWidth == o.byteWidth &&
               name == o.name;
    }
};

bool isCSECandidate(Op op);

// Instructions that never write memory (#320: loads of globals stay valid
// across them); anything else may. (Not BFINS: it writes the field into its
// storage unit in memory, with a result or without one -- g.mode++ is a
// BFINS alone, no store after it: a load of g.mode after it was the value
// before, #659)
bool memoryNeutral(Op op) {
    if (isCSECandidate(op)) return true;
    switch (op) {
        case Op::CONST: case Op::FCONST: case Op::LOAD: case Op::LOAD_ZP: case Op::ADDR_LOCAL:
        case Op::ADDR_UPLEVEL: case Op::BFEXT: case Op::COPY: case Op::DEREF: case Op::BR:
        case Op::BR_COND: case Op::SWITCH: case Op::RET: case Op::RET_VOID: case Op::PHI: case Op::GET_FP:
        case Op::NOP: case Op::MARK: case Op::ASSUME: case Op::CPU_REG_READ: case Op::CPU_FLAG_READ: case Op::FADD: case Op::FSUB:
        case Op::FMUL: case Op::FDIV: case Op::FCMP: case Op::FNEG: case Op::FTOI: case Op::ITOF:
            return true;
        default:
            return false;
    }
}

bool isCSECandidate(Op op) {
    switch (op) {
        // CONST/FCONST excluded: cheap to recompute (lda #imm), CSE wastes ZP slots
        // ADDR_LOCAL excluded: frame-offset computation, CSE extends live range unnecessarily
        case Op::ADD: case Op::SUB: case Op::MUL: case Op::DIV: case Op::MOD:
        case Op::MUL_U: case Op::DIV_U: case Op::MOD_U:
        case Op::AND: case Op::OR: case Op::XOR:
        case Op::LSL: case Op::LSR: case Op::ASR:
        case Op::SHL: case Op::SHR:
        case Op::NEG: case Op::NOT:
        case Op::CMP_EQ: case Op::CMP_NE:
        case Op::CMP_LT: case Op::CMP_LE: case Op::CMP_GT: case Op::CMP_GE:
        case Op::CMP_LTU: case Op::CMP_LEU: case Op::CMP_GTU: case Op::CMP_GEU:
        case Op::SEXT: case Op::ZEXT: case Op::TRUNC:
        case Op::ADDR_GLOBAL: case Op::ADDR_LABEL: case Op::ADDR_ELEM:
            return true;
        default:
            return false;
    }
}

void propagateOperand(Operand& op, const std::map<uint32_t, Operand>& copies) {
    if (op.isVreg()) {
        auto it = copies.find(op.vregId);
        if (it != copies.end()) {
            // The use keeps its own type: a copy may change the width
            // (copy i8 of an i16 value is its low byte)
            Type useType = op.type;
            op = it->second;
            if (op.isVreg()) op.type = useType;
            // Recursively resolve
            propagateOperand(op, copies);
        }
    }
}


// Vregs that are constants: defined once, by a CONST, never stored to and not
// a variable's slot (vregs are not SSA: a && b's result is CONST 0 on one path)
std::map<uint32_t, int64_t> singleDefConsts(const Function& fn) {
    std::map<uint32_t, int64_t> consts;
    std::map<uint32_t, int> defs;
    for (const auto& b : fn.blocks)
        for (const auto& i : b.insts) {
            if (i.dest.isVreg()) defs[i.dest.vregId]++;
            if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg()) defs[i.src2.vregId] += 2;
            if (i.op == Op::CONST && i.dest.isVreg() && i.src1.isImm()) consts[i.dest.vregId] = i.src1.immVal;
        }
    for (auto it = consts.begin(); it != consts.end();) {
        if (defs[it->first] != 1 || fn.localSlotVregs.count(it->first)) it = consts.erase(it);
        else ++it;
    }
    // A variable (a local's or parameter's slot) assigned a constant exactly
    // once, before anything reads it: that constant everywhere (one = 1;
    // one * x). The store must be in the entry block ahead of every read
    // there, and nothing branches back to the entry block, so it comes
    // first on every path (a parameter's incoming value is never seen). Not
    // for a variable whose address is taken, that is volatile or that a
    // nested function reaches (memoryVregs), register variables, nor in a
    // function with inline assembly (it may name a variable's slot).
    if (!fn.blocks.empty()) {
        bool unsafe = false;
        const std::string& entryLabel = fn.blocks[0].label;
        if (fn.addressTakenLabels.count(entryLabel)) unsafe = true;
        auto isEntry = [&](const Operand& o) { return o.kind == OperandKind::LABEL && o.name == entryLabel; };
        std::map<uint32_t, int> slotDefs;
        for (const auto& b : fn.blocks)
            for (const auto& i : b.insts) {
                if (i.op == Op::ASM_INLINE) unsafe = true;
                if (isEntry(i.src1) || isEntry(i.src2)) unsafe = true;
                for (const auto& a2 : i.args) if (isEntry(a2)) unsafe = true;
                if (i.dest.isVreg() && fn.localSlotVregs.count(i.dest.vregId)) slotDefs[i.dest.vregId] += 2;
                if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg() &&
                    fn.localSlotVregs.count(i.src2.vregId))
                    slotDefs[i.src2.vregId]++;
            }
        if (!unsafe) {
            std::set<uint32_t> readSoFar;
            const auto& entry = fn.blocks[0];
            for (const auto& i : entry.insts) {
                bool store = (i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg();
                if (store) {
                    uint32_t slot = i.src2.vregId;
                    int64_t v = 0;
                    bool known = false;
                    if (i.src1.isImm()) { v = i.src1.immVal; known = true; }
                    else if (i.src1.isVreg() && consts.count(i.src1.vregId)) { v = consts[i.src1.vregId]; known = true; }
                    auto st = fn.vregTypes.find(slot);
                    if (known && fn.localSlotVregs.count(slot) && slotDefs[slot] == 1 && !readSoFar.count(slot) &&
                        !fn.memoryVregs.count(slot) && !fn.registerVregs.count(slot) &&
                        !fn.registerXVregs.count(slot) && !fn.registerYVregs.count(slot) &&
                        !fn.registerZVregs.count(slot) && st != fn.vregTypes.end() && st->second == i.resultType &&
                        i.resultType != Type::F32)
                        consts[slot] = v;
                }
                auto reads = [&](const Operand& o) { if (o.isVreg()) readSoFar.insert(o.vregId); };
                reads(i.src1);
                if (!store) reads(i.src2);
                for (const auto& a2 : i.args) reads(a2);
            }
        }
    }

    // A zext/sext/trunc of such a constant (a 0 of another width: x ^ 0 on a
    // char or long) is the converted constant, followed through chains
    auto bits = [](Type t) -> int {
        switch (t) {
            case Type::I8: return 8;
            case Type::I16: case Type::PTR: return 16;
            case Type::I32: return 32;
            default: return 0;
        }
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& b : fn.blocks)
            for (const auto& i : b.insts) {
                if ((i.op != Op::ZEXT && i.op != Op::SEXT && i.op != Op::TRUNC) || !i.dest.isVreg() ||
                    !i.src1.isVreg() || consts.count(i.dest.vregId) || defs[i.dest.vregId] != 1 ||
                    fn.localSlotVregs.count(i.dest.vregId))
                    continue;
                auto c = consts.find(i.src1.vregId);
                if (c == consts.end()) continue;
                auto st = fn.vregTypes.find(i.src1.vregId);
                int from = st != fn.vregTypes.end() ? bits(st->second) : 0;
                int to = bits(i.resultType);
                if (!from || !to) continue;
                int64_t v = c->second;
                int w = i.op == Op::TRUNC ? to : from;
                int64_t mask = (w >= 64) ? -1 : ((int64_t)1 << w) - 1;
                v &= mask;
                if (i.op == Op::SEXT && (v >> (from - 1)) & 1) v |= ~mask;
                /* as a value of the destination width, sign-extended: a top
                   bit set reads as negative, so no pass takes 0x8000 for the
                   power of two 32768 in a signed division */
                v &= ((int64_t)1 << to) - 1;
                if ((v >> (to - 1)) & 1) v |= ~(((int64_t)1 << to) - 1);
                consts[i.dest.vregId] = v;
                changed = true;
            }
    }
    return consts;
}
} // namespace

// restrict pointer parameters (Issue #77) whose address the function never
// takes and that it assigns only by stepping them (p++, p += k, p = p - 1:
// still into the same object): what each points to is an object of its own
static std::set<uint32_t> restrictParams(const Function& fn) {
    std::set<uint32_t> r(fn.restrictVregs.begin(), fn.restrictVregs.end());
    if (r.empty()) return r;
    std::map<uint32_t, int> nDefs;
    std::map<uint32_t, const Inst*> defOf;
    for (const auto& b : fn.blocks)
        for (const auto& in : b.insts)
            if (in.dest.isVreg()) { nDefs[in.dest.vregId]++; defOf[in.dest.vregId] = &in; }
    // v is p + / - an integer (through temporaries defined once)
    std::function<bool(const Operand&, uint32_t, int)> stepOf = [&](const Operand& v, uint32_t p, int depth) {
        if (!v.isVreg() || depth > 4) return false;
        auto n = nDefs.find(v.vregId);
        if (n == nDefs.end() || n->second != 1) return false;
        const Inst& d = *defOf[v.vregId];
        if (d.op == Op::DEREF) return d.src1.isVreg() && d.src1.vregId == p;   // (p's value read before it changes)
        if (d.op == Op::COPY) return stepOf(d.src1, p, depth + 1);
        if ((d.op != Op::ADD && d.op != Op::SUB) || d.resultType != Type::PTR) return false;
        if (d.src2.isVreg() && d.src2.type == Type::PTR) return false;
        return d.src1.isVreg() && (d.src1.vregId == p || stepOf(d.src1, p, depth + 1));
    };
    for (const auto& b : fn.blocks)
        for (const auto& in : b.insts)
            if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.src2.isVreg() && r.count(in.src2.vregId) &&
                !stepOf(in.src1, in.src2.vregId, 0)) {
                r.erase(in.src2.vregId);
            }
    for (uint32_t v : fn.memoryVregs) r.erase(v);
    return r;
}

// The restrict parameter an address is made from (its value, + / - an
// offset, an element of it, through temporaries defined once): its vreg; -2
// a global's address; -1 unknown
static long addressRoot(const Operand& o, const std::set<uint32_t>& restrictSlots,
                        const std::map<uint32_t, int>& nDefs, const std::map<uint32_t, const Inst*>& defOf, int depth = 0) {
    if (o.kind == OperandKind::GLOBAL) return -2;
    if (!o.isVreg() || depth > 8) return -1;
    if (restrictSlots.count(o.vregId)) return o.vregId;
    auto n = nDefs.find(o.vregId);
    if (n == nDefs.end() || n->second != 1) return -1;
    const Inst& d = *defOf.at(o.vregId);
    switch (d.op) {
        case Op::ADDR_GLOBAL: return -2;
        case Op::DEREF:   // (a variable's value, read where it changes next: *p++)
        case Op::ADDR_ELEM: case Op::COPY: return addressRoot(d.src1, restrictSlots, nDefs, defOf, depth + 1);
        case Op::ADD: case Op::SUB:
            return d.resultType == Type::PTR ? addressRoot(d.src1, restrictSlots, nDefs, defOf, depth + 1) : -1;
        default: return -1;
    }
}

// An element address of a global array by a variable (&units[u]) computed
// in two or more blocks none of which dominates another -- the arms of a
// switch or of an if / else -- is computed once in the block that dominates
// them all, when no write of the index reaches an arm from there (#566).
// CSE reuses an address only from a block that computed it; here no arm
// did before the others. The first arm's instruction moves to the end of
// the dominator (before the compare its branch tests); the other arms use
// its result. Not in functions whose blocks can be entered in ways the
// branches do not show (asm, a computed goto, setjmp, nested functions).
static bool hoistArmAddresses(const Module& mod, Function& fn) {
    const size_t nb = fn.blocks.size();
    if (nb < 3 || !fn.addressTakenLabels.empty()) return false;
    for (const auto& f : mod.functions) if (f.isNested || f.staticLinkVreg != -1) return false;
    const auto& slots = fn.localSlotVregs;
    std::map<std::string, size_t> labelIdx;
    for (size_t b = 0; b < nb; b++) labelIdx[fn.blocks[b].label] = b;
    std::map<uint32_t, int> nDefs;
    std::set<uint32_t> exposed(fn.memoryVregs.begin(), fn.memoryVregs.end());
    for (const auto& b : fn.blocks)
        for (const auto& in : b.insts) {
            if (in.op == Op::ASM_INLINE || in.op == Op::BR_INDIRECT || in.op == Op::ADDR_UPLEVEL ||
                in.op == Op::ADDR_LABEL || in.op == Op::PHI)
                return false;
            if ((in.op == Op::CALL || in.op == Op::CALL_VOID) && in.src1.name.find("setjmp") != std::string::npos)
                return false;
            if (in.op == Op::ADDR_LOCAL && in.src1.isVreg()) exposed.insert(in.src1.vregId);
            if (in.dest.isVreg()) nDefs[in.dest.vregId]++;
        }
    // the branches
    std::vector<std::set<size_t>> pred(nb), succ(nb);
    for (size_t b = 0; b < nb; b++) {
        const auto& insts = fn.blocks[b].insts;
        auto edge = [&](const std::string& l) {
            auto it = labelIdx.find(l);
            if (it != labelIdx.end()) { succ[b].insert(it->second); pred[it->second].insert(b); }
        };
        bool falls = true;
        for (const auto& in : insts) {
            if (in.op == Op::BR || in.op == Op::BR_COND || in.op == Op::SWITCH) {
                for (const Operand* o : {&in.dest, &in.src1, &in.src2}) if (o->kind == OperandKind::LABEL) edge(o->name);
                for (const auto& a : in.args) if (a.kind == OperandKind::LABEL) edge(a.name);
            }
            for (const auto& c : in.switchCases) edge(c.second);
        }
        if (!insts.empty()) {
            Op last = insts.back().op;
            if (last == Op::BR || last == Op::RET || last == Op::RET_VOID || last == Op::SWITCH) falls = false;
        }
        if (falls && b + 1 < nb) { succ[b].insert(b + 1); pred[b + 1].insert(b); }
    }
    // dominators
    std::vector<std::vector<bool>> dom(nb, std::vector<bool>(nb, true));
    dom[0].assign(nb, false);
    dom[0][0] = true;
    for (bool ch = true; ch;) {
        ch = false;
        for (size_t b = 1; b < nb; b++) {
            std::vector<bool> d(nb, !pred[b].empty());
            for (size_t p : pred[b]) for (size_t k = 0; k < nb; k++) d[k] = d[k] && dom[p][k];
            d[b] = true;
            if (d != dom[b]) { dom[b] = d; ch = true; }
        }
    }
    auto writes = [](const Inst& in, uint32_t v) {
        return (in.dest.isVreg() && in.dest.vregId == v) ||
               ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.src2.isVreg() && in.src2.vregId == v);
    };
    // the candidates: the first of each address in a block, its index a
    // variable no call or store through a pointer can change, not written
    // in the block before it
    struct Cand { size_t b, i; };
    std::map<std::string, std::vector<Cand>> groups;
    // (the blocks that compute an address and leave its index alone after:
    // what they dominate reuses theirs, CSE)
    std::map<std::string, std::set<size_t>> computedIn;
    for (size_t b = 0; b < nb; b++) {
        const auto& insts = fn.blocks[b].insts;
        std::set<std::string> here;
        for (size_t i = 0; i < insts.size(); i++) {
            const auto& in = insts[i];
            if (in.op != Op::ADDR_ELEM || !in.dest.isVreg() || in.src1.kind != OperandKind::GLOBAL || !in.src2.isVreg())
                continue;
            uint32_t d = in.dest.vregId, ix = in.src2.vregId;
            if (nDefs[d] != 1 || slots.count(d) || fn.memoryVregs.count(d)) continue;
            if (!(slots.count(ix) || ix < fn.paramTypes.size()) || exposed.count(ix)) continue;
            std::string key = in.src1.name + "|" + std::to_string(ix) + "|" + std::to_string(in.elemOffset) + "|" +
                              std::to_string((int)in.resultType) + "|" + std::to_string((int)in.src2.type);
            bool plain = true;
            for (const auto& a : in.args) {
                if (!a.isImm()) plain = false;
                key += "|" + std::to_string(a.immVal);
            }
            if (!plain) continue;
            bool written = false, after = false;
            for (size_t k = 0; k < i; k++) written = written || writes(insts[k], ix);
            for (size_t k = i + 1; k < insts.size(); k++) after = after || writes(insts[k], ix);
            if (!after) computedIn[key].insert(b);
            if (!written && here.insert(key).second) groups[key].push_back({b, i});
        }
    }
    for (auto& [key, cands] : groups) {
        // (an arm that another dominates reuses that one's: CSE)
        std::vector<Cand> arms;
        for (const auto& c : cands) {
            bool dominated = false;
            for (size_t o : computedIn[key]) if (o != c.b && dom[c.b][o]) dominated = true;
            if (!dominated) arms.push_back(c);
        }
        size_t D = 0;
        while (arms.size() >= 2) {
            // the deepest block that dominates every arm
            long best = -1;
            for (size_t c = 0; c < nb; c++) {
                bool all = true;
                for (const auto& a : arms) all = all && a.b != c && dom[a.b][c];
                if (all && (best < 0 || dom[c][(size_t)best])) best = (long)c;
            }
            if (best < 0) { arms.clear(); break; }
            D = (size_t)best;
            // no write of the index on the paths from D to an arm (not
            // through D again), nor in an arm such a path comes back to
            uint32_t ix = fn.blocks[arms[0].b].insts[arms[0].i].src2.vregId;
            std::vector<bool> fwd(nb, false);
            std::vector<size_t> todo;
            for (size_t n : succ[D]) if (n != D && !fwd[n]) { fwd[n] = true; todo.push_back(n); }
            while (!todo.empty()) {
                size_t x = todo.back(); todo.pop_back();
                for (size_t n : succ[x]) if (n != D && !fwd[n]) { fwd[n] = true; todo.push_back(n); }
            }
            size_t before = arms.size();
            for (size_t ai = 0; ai < arms.size();) {
                size_t B = arms[ai].b;
                std::vector<bool> bwd(nb, false);
                bwd[B] = true;
                todo.push_back(B);
                while (!todo.empty()) {
                    size_t x = todo.back(); todo.pop_back();
                    for (size_t p2 : pred[x]) if (p2 != D && !bwd[p2]) { bwd[p2] = true; todo.push_back(p2); }
                }
                bool ok = fwd[B];
                for (size_t x = 0; x < nb && ok; x++) {
                    if (x == D || !fwd[x] || !bwd[x]) continue;
                    if (x == B) {
                        bool loops = false;
                        for (size_t p2 : pred[B]) if (p2 != D && fwd[p2] && bwd[p2]) loops = true;
                        if (!loops) continue;
                    }
                    for (const auto& in : fn.blocks[x].insts) if (writes(in, ix)) ok = false;
                }
                if (ok) ai++; else arms.erase(arms.begin() + ai);
            }
            if (arms.size() == before) break;
        }
        if (arms.size() < 2) continue;
        // the first arm's instruction to the end of D, before the compare
        // its branch tests; the others use its result
        Inst moved = fn.blocks[arms[0].b].insts[arms[0].i];
        uint32_t h = moved.dest.vregId;
        fn.blocks[arms[0].b].insts[arms[0].i] = Inst();
        fn.blocks[arms[0].b].insts[arms[0].i].op = Op::NOP;
        std::map<uint32_t, uint32_t> same;
        for (size_t ai = 1; ai < arms.size(); ai++) {
            Inst& in = fn.blocks[arms[ai].b].insts[arms[ai].i];
            same[in.dest.vregId] = h;
            in = Inst();
            in.op = Op::NOP;
        }
        for (auto& b : fn.blocks)
            for (auto& in : b.insts) {
                auto fix = [&](Operand& o) {
                    if (!o.isVreg()) return;
                    auto it = same.find(o.vregId);
                    if (it != same.end()) o.vregId = it->second;
                };
                fix(in.src1); fix(in.src2);
                for (auto& a : in.args) fix(a);
            }
        auto& dinsts = fn.blocks[D].insts;
        size_t at = dinsts.size();
        if (at > 0) {
            Op last = dinsts.back().op;
            if (last == Op::BR || last == Op::BR_COND || last == Op::SWITCH || last == Op::RET || last == Op::RET_VOID) {
                at--;
                const Inst& t = dinsts.back();
                if (at > 0 && dinsts[at - 1].dest.isVreg() && dinsts[at - 1].op != Op::STORE &&
                    ((t.src1.isVreg() && t.src1.vregId == dinsts[at - 1].dest.vregId) ||
                     (t.src2.isVreg() && t.src2.vregId == dinsts[at - 1].dest.vregId)) &&
                    !writes(dinsts[at - 1], moved.src2.vregId))
                    at--;
            }
        }
        trace("cse", fn.name, "v" + std::to_string(h) + " (an element address of " + moved.src1.name + ") computed once in " +
              fn.blocks[D].label + " for " + std::to_string(arms.size()) + " blocks", moved.loc);
        dinsts.insert(dinsts.begin() + at, moved);
        return true;    // (the blocks changed: look again)
    }
    return false;
}

// A __striped array's element read again with nothing between that could
// change it (#1272): while (j > 0 && a[j - 1] > v) { a[j] = a[j - 1]; ... }
// reads a[j - 1] for the test and again for the copy. A STRIPED_LOAD is the
// earlier one's value (a COPY) when it has the same array, offset, type and
// index, in the same block or along blocks of one predecessor each, with no
// STRIPED_STORE to that array, call or asm between, the index not written
// (a variable whose address is not taken), the earlier result defined once.
// A striped array has no address: only a STRIPED_STORE (or a call, asm)
// writes it.
static void blockGraph(const Function& fn, std::vector<std::vector<size_t>>& succs,
                       std::vector<std::vector<size_t>>& preds);
static void reuseStripedLoads(Function& fn) {
    for (const auto& b : fn.blocks)
        for (const auto& in : b.insts)
            if (in.op == Op::BR_INDIRECT) return;   // (a computed goto: blocks of unknown predecessors)
    std::vector<std::vector<size_t>> succs, preds;
    blockGraph(fn, succs, preds);
    // the one predecessor of a block, -1 if none or several
    std::vector<int> onlyPred(fn.blocks.size(), -1);
    for (size_t b = 1; b < fn.blocks.size(); b++) {
        std::set<size_t> ps(preds[b].begin(), preds[b].end());
        if (ps.size() == 1) onlyPred[b] = (int)*ps.begin();
    }
    std::set<uint32_t> addrTaken(fn.memoryVregs.begin(), fn.memoryVregs.end());
    std::map<uint32_t, int> nDefs;
    for (const auto& b : fn.blocks)
        for (const auto& in : b.insts) {
            if (in.op == Op::ADDR_LOCAL && in.src1.isVreg()) addrTaken.insert(in.src1.vregId);
            if (in.dest.isVreg()) nDefs[in.dest.vregId]++;
        }
    struct Avail { std::string sym; int off; Type t; Operand ix; uint32_t v; };
    std::vector<std::vector<Avail>> out(fn.blocks.size());
    auto sameIx = [](const Operand& a, const Operand& b) {
        if (a.kind != b.kind) return false;
        if (a.isImm()) return a.immVal == b.immVal;
        return a.isVreg() && a.vregId == b.vregId;
    };
    for (size_t b = 0; b < fn.blocks.size(); b++) {
        std::vector<Avail> av;
        if (onlyPred[b] >= 0 && (size_t)onlyPred[b] < b) av = out[onlyPred[b]];
        for (auto& in : fn.blocks[b].insts) {
            if (in.op == Op::STRIPED_LOAD && in.dest.isVreg()) {
                bool done = false;
                for (const auto& a : av)
                    if (a.sym == in.asmText && a.off == in.elemOffset && a.t == in.resultType && sameIx(a.ix, in.src1)) {
                        trace("cse", fn.name, "v" + std::to_string(in.dest.vregId) + " = v" + std::to_string(a.v) +
                              ": " + in.asmText + "'s element read again", in.loc);
                        Operand d = in.dest;
                        Type t = in.resultType;
                        SourceLoc l = in.loc;
                        in = Inst();
                        in.op = Op::COPY;
                        in.dest = d;
                        in.resultType = t;
                        in.src1 = Operand::vreg(a.v, t);
                        in.loc = l;
                        done = true;
                        break;
                    }
                if (done) continue;
                if (nDefs[in.dest.vregId] == 1 && (in.src1.isImm() || (in.src1.isVreg() && !addrTaken.count(in.src1.vregId))))
                    av.push_back({in.asmText, in.elemOffset, in.resultType, in.src1, in.dest.vregId});
                continue;
            }
            if (in.op == Op::CALL || in.op == Op::CALL_VOID || in.op == Op::CALL_INDIRECT || in.op == Op::ASM_INLINE ||
                in.op == Op::TRAMPOLINE || in.op == Op::VEC_BIN) { av.clear(); continue; }
            if (in.op == Op::STRIPED_STORE) {
                av.erase(std::remove_if(av.begin(), av.end(), [&](const Avail& a) { return a.sym == in.asmText; }), av.end());
                continue;
            }
            // the index written (or the value's vreg)
            auto writes = [&](uint32_t v) {
                return (in.dest.isVreg() && in.dest.vregId == v) ||
                       ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.src2.isVreg() && in.src2.vregId == v);
            };
            av.erase(std::remove_if(av.begin(), av.end(), [&](const Avail& a) {
                return (a.ix.isVreg() && writes(a.ix.vregId)) || writes(a.v);
            }), av.end());
        }
        out[b] = av;
    }
}

// &b[x + c] (an index plus a constant: a loop unrolled, b[k + j] with j
// a constant in each copy) as &b[x] + c*s: the copies share &b[x] (CSE),
// and the constant is the access's Y (ldy #c) -- AES's AddRoundKey, #1345
void optimizeAddrElemConstIndex(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "CommonSubexprElim") || fn.noOptimize) continue;
        // (rounds: a rewrite leaves x + c unread, and x + c then an index
        // read by elements alone -- a row's base k + 4 under its four
        // copies' k + 4 + j)
        for (int round = 0; round < 4; round++) {
        bool changed = false;
        // (by value, not pointers into the blocks: the rewrite below inserts)
        std::map<uint32_t, int> nDefs, nUses, nIndexUses, raw;
        std::map<uint32_t, Inst> defOf;
        auto pureOp = [](Op o) {
            return o == Op::ADD || o == Op::SUB || o == Op::COPY || o == Op::ZEXT || o == Op::SEXT ||
                   o == Op::TRUNC || o == Op::SHL || o == Op::MUL || o == Op::CONST || o == Op::ADDR_ELEM;
        };
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts) {
                for (const Operand* o : {&in.src1, &in.src2}) if (o->isVreg()) raw[o->vregId]++;
                for (const auto& a : in.args) if (a.isVreg()) raw[a.vregId]++;
                if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.dest.isVreg()) raw[in.dest.vregId]++;
            }
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts) {
                if (in.dest.isVreg() && in.op != Op::STORE && in.op != Op::STORE_ZP) { nDefs[in.dest.vregId]++; defOf[in.dest.vregId] = in; }
                // (a pure temp no one reads: its reads not counted)
                if (pureOp(in.op) && in.dest.isVreg() && raw[in.dest.vregId] == 0 &&
                    !fn.localSlotVregs.count(in.dest.vregId) && !fn.memoryVregs.count(in.dest.vregId)) continue;
                if (in.op == Op::ADDR_ELEM && in.src2.isVreg() && !(in.src1.isVreg() && in.src1.vregId == in.src2.vregId))
                    nIndexUses[in.src2.vregId]++;
                for (const Operand* o : {&in.src1, &in.src2}) if (o->isVreg()) nUses[o->vregId]++;
                for (const auto& a : in.args) if (a.isVreg()) nUses[a.vregId]++;
                if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.dest.isVreg()) nUses[in.dest.vregId]++;
            }
        for (auto& b : fn.blocks) {
            std::vector<Inst> out;
            out.reserve(b.insts.size());
            for (const Inst& in : b.insts) {
                auto keep = [&]() { out.push_back(in); };
                // (a pointer base: a global's takes the constant as its offset
                // already, name+c,y -- foldElemIndexOffset)
                if (in.op != Op::ADDR_ELEM || !in.dest.isVreg() || in.args.size() != 1 || !in.args[0].isImm() ||
                    !in.src2.isVreg() || in.elemOffset != 0 || !in.src1.isVreg()) { keep(); continue; }
                int64_t s = in.args[0].immVal;
                uint32_t t = in.src2.vregId;
                auto dt = defOf.find(t);
                // (t read by nothing but elements' indices: each rewritten alike,
                // t then unread -- a row's base k + 4 shared by its four
                // unrolled copies, #1345)
                if (s < 1 || s > 255 || dt == defOf.end() || nDefs[t] != 1 || nUses[t] != nIndexUses[t] ||
                    fn.localSlotVregs.count(t) || fn.memoryVregs.count(t)) { keep(); continue; }
                const Inst d = dt->second;
                if (d.op != Op::ADD || d.resultType != Type::I16 || !d.src1.isVreg() || !d.src2.isImm()) { keep(); continue; }
                int64_t c = d.src2.immVal & 0xFFFF;
                const uint32_t x = d.src1.vregId;
                // (x itself: a value at the ADDR_ELEM as at the ADD -- a temp
                // defined once, not a variable's slot)
                auto dx = defOf.find(x);
                if (c < 1 || c * s > 255 || fn.localSlotVregs.count(x) || fn.memoryVregs.count(x) ||
                    nDefs[x] != 1 || dx == defOf.end()) { keep(); continue; }
                // (not a byte's extension: p[k + i] is (p + k),y with Y = i
                // already, #1132)
                if (dx->second.op == Op::ZEXT) { keep(); continue; }
                uint32_t nv = fn.allocVreg();
                fn.vregTypes[nv] = Type::PTR;
                Inst ae = in;
                ae.dest = Operand::vreg(nv, Type::PTR);
                ae.src2 = d.src1;
                Inst add = in;
                add.op = Op::ADD;
                add.resultType = Type::PTR;
                add.src1 = Operand::vreg(nv, Type::PTR);
                add.src2 = Operand::imm(c * s, Type::I16);
                add.args.clear();
                add.elemOffset = 0;
                trace("addrc", fn.name, "&b[x + " + std::to_string(c) + "] as &b[x] + " + std::to_string(c * s), in.loc);
                out.push_back(ae);
                out.push_back(add);
                changed = true;
            }
            b.insts.swap(out);
        }
        if (!changed) break;
        }
    }
}

void optimizeCSE(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "CommonSubexprElim")) continue;
        reuseStripedLoads(fn);
        for (int round = 0; round < 64 && hoistArmAddresses(mod, fn); round++) {}
        const auto& slots = fn.localSlotVregs;
        // The global an address is in (#320): @g, addr_global @g, addr_elem
        // of @g, a pointer added to one of those, through temporaries defined
        // once; "#" for a local's (no global changes through it), "" unknown.
        // A load from a global not declared volatile can be reused until a
        // store into the same global (or through an unknown pointer, a call,
        // asm) -- distinct objects do not overlap in C
        std::map<uint32_t, int> nDefs;
        std::map<uint32_t, const Inst*> defOf;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts)
                if (in.dest.isVreg()) { nDefs[in.dest.vregId]++; defOf[in.dest.vregId] = &in; }
        auto isVolatileGlobal = [&](const std::string& g) {
            if (mod.volatileGlobals.count(g)) return true;
            size_t at = g.rfind("__local_");    // a function's static local (_<f>__local_<name>)
            return at != std::string::npos && mod.volatileGlobals.count("_" + g.substr(at + 8));
        };
        // A restrict pointer parameter the function never assigns (Issue
        // #77): what it points to is an object of its own ("&r<vreg>"),
        // which no store into a global or through another restrict pointer
        // changes (only a store through it, or a pointer made from it, or
        // through an unknown pointer, a call, asm)
        const std::set<uint32_t> restrictSlots = restrictParams(fn);
        // The variables a store through a pointer, a call or asm may change:
        // those whose address is taken (or that live in memory: volatile).
        // Every variable in a function with inline asm (it can name one) or
        // that calls setjmp, and in a file with nested functions (they reach
        // their parent's variables through the static chain)
        std::set<uint32_t> exposedSlots(fn.memoryVregs.begin(), fn.memoryVregs.end());
        bool allExposed = std::any_of(mod.functions.begin(), mod.functions.end(),
                                      [](const Function& f) { return f.isNested || f.staticLinkVreg != -1; });
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts) {
                if (in.op == Op::ADDR_LOCAL && in.src1.isVreg()) exposedSlots.insert(in.src1.vregId);
                if (in.op == Op::ASM_INLINE || in.op == Op::ADDR_UPLEVEL || in.op == Op::BR_INDIRECT) allExposed = true;
                if ((in.op == Op::CALL || in.op == Op::CALL_VOID) && in.src1.name.find("setjmp") != std::string::npos)
                    allExposed = true;
            }
        if (allExposed) exposedSlots.insert(slots.begin(), slots.end());
        auto exposed = [&](uint32_t v) { return exposedSlots.count(v) && !restrictSlots.count(v); };
        // Variables that keep their value through the whole function: never
        // assigned, address not taken (a parameter only read)
        std::set<uint32_t> fixedSlots;
        for (uint32_t v : slots)
            if (!exposedSlots.count(v) && !fn.memoryVregs.count(v)) fixedSlots.insert(v);
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts)
                if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.src2.isVreg()) fixedSlots.erase(in.src2.vregId);
        // An operand by its value (#361): a temp defined once by cheap
        // arithmetic (extensions, + - & | ^, shifts) of values that never
        // change in the function (constants, globals' addresses, variables
        // never assigned whose address is not taken, parameters only read)
        // keys as that arithmetic, so &a[m - 1] computed in two blocks, each
        // with its own zext and subtract of m, is the same expression
        std::function<std::string(const Operand&, int)> vkey = [&](const Operand& o, int depth) -> std::string {
            if (o.isImm()) return "#" + std::to_string(o.immVal) + ":" + std::to_string((int)o.type);
            if (o.kind == OperandKind::GLOBAL) return "@" + o.name;
            if (!o.isVreg() || depth > 5) return "";
            if (slots.count(o.vregId)) return fixedSlots.count(o.vregId) ? "s" + std::to_string(o.vregId) : "";
            auto n = nDefs.find(o.vregId);
            if (n == nDefs.end())   // (a parameter not in a slot: defined by the call)
                return o.vregId < fn.paramTypes.size() ? "p" + std::to_string(o.vregId) : "";
            if (n->second != 1) return "";
            const Inst& d = *defOf[o.vregId];
            // (a local's address never changes: &L in two places is one value,
            // and so is &L + 2, the address of a member; #659)
            if (d.op == Op::ADDR_LOCAL && d.src1.isVreg() && d.args.empty())
                return "L" + std::to_string(d.src1.vregId);
            switch (d.op) {
                case Op::ZEXT: case Op::SEXT: case Op::TRUNC: case Op::ADD: case Op::SUB: case Op::AND:
                case Op::OR: case Op::XOR: case Op::SHL: case Op::SHR: case Op::LSL: case Op::LSR: case Op::ASR:
                    break;
                default: return "";
            }
            if (!d.args.empty()) return "";
            std::string a = vkey(d.src1, depth + 1);
            if (a.empty()) return "";
            std::string b;
            if (d.src2.kind != OperandKind::NONE) {
                b = vkey(d.src2, depth + 1);
                if (b.empty()) return "";
            }
            return std::to_string((int)d.op) + "(" + a + "," + b + "):" + std::to_string((int)d.resultType);
        };
        auto valueKey = [&](const Operand& o) -> Operand {
            if (!o.isVreg() || slots.count(o.vregId) || !nDefs.count(o.vregId)) return o;
            std::string k = vkey(o, 0);
            if (k.empty()) return o;
            Operand r = o;
            r.vregId = 0xFFFFFFFFu;     // (names no vreg: nothing it reads ever changes)
            r.name = "\x01" + k;
            return r;
        };
        // A pointer variable assigned once, its address not taken: what it
        // is given is what it points into wherever it is read (#567:
        // col = &cols[c]; col->goods[g] is a load from cols)
        std::map<uint32_t, const Inst*> onlyStoreOf;
        {
            std::map<uint32_t, int> nStores;
            for (const auto& b : fn.blocks)
                for (const auto& in : b.insts)
                    if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.src2.isVreg() && slots.count(in.src2.vregId)) {
                        nStores[in.src2.vregId]++;
                        onlyStoreOf[in.src2.vregId] = &in;
                    }
            for (auto it = onlyStoreOf.begin(); it != onlyStoreOf.end();) {
                uint32_t v = it->first;
                if (nStores[v] != 1 || exposedSlots.count(v) || fn.memoryVregs.count(v) || v < fn.paramTypes.size() ||
                    it->second->op != Op::STORE || it->second->resultType != Type::PTR || !it->second->args.empty())
                    it = onlyStoreOf.erase(it);
                else
                    ++it;
            }
        }
        // (CC45_NO_LOCAL_LOADS=1: local objects as before #659, to compare the code)
        const bool localObjectsOff = getenv("CC45_NO_LOCAL_LOADS") != nullptr;
        // (a global with an offset, @x+6, is x: the passes after CSE make
        // them, and ln45 runs the passes again on such IR after inlining
        // across files: a load of @x+6 was reused past a store into x;
        // #1095, test_load_reuse split)
        auto globalSym = [](const std::string& n) {
            size_t k = n.find_first_of("+-", 1);
            return k == std::string::npos ? n : n.substr(0, k);
        };
        std::function<std::string(const Operand&, int)> baseOf = [&](const Operand& o, int depth) -> std::string {
            if (o.kind == OperandKind::GLOBAL) return globalSym(o.name);
            if (o.isVreg() && restrictSlots.count(o.vregId)) return "&r" + std::to_string(o.vregId);
            if (o.isVreg() && depth <= 8 && slots.count(o.vregId)) {
                auto os = onlyStoreOf.find(o.vregId);
                if (os != onlyStoreOf.end()) {
                    std::string b = baseOf(os->second->src1, depth + 1);
                    return b == "#" ? "" : b;     // ("#L<slot>": that local, as &L itself)
                }
            }
            if (!o.isVreg() || depth > 8 || slots.count(o.vregId) || fn.memoryVregs.count(o.vregId)) return "";
            auto n = nDefs.find(o.vregId);
            if (n == nDefs.end() || n->second != 1) return "";
            const Inst& d = *defOf[o.vregId];
            switch (d.op) {
                case Op::ADDR_GLOBAL: return globalSym(d.src1.name);
                // (#659: a local is an object as a global is, "#L<slot>": a
                // load of one of its members is reused until a store into it,
                // or anything that may write anywhere. Not a local that must
                // be read each time, volatile: "#", as before)
                case Op::ADDR_LOCAL:
                    return d.src1.isVreg() && !fn.volatileVregs.count(d.src1.vregId) && !localObjectsOff
                        ? "#L" + std::to_string(d.src1.vregId) : "#";
                case Op::DEREF:   // (a restrict parameter's value: its object)
                    return d.src1.isVreg() && restrictSlots.count(d.src1.vregId) ? baseOf(d.src1, depth + 1) : "";
                case Op::ADDR_ELEM: case Op::COPY: return baseOf(d.src1, depth + 1);
                case Op::ADD: case Op::SUB:
                    return d.resultType == Type::PTR ? baseOf(d.src1, depth + 1) : "";
                default: return "";
            }
        };
        // a store's effect on loads of globals: the global it writes ("#": none), "" any
        auto storeBase = [&](const Inst& in) -> std::string {
            // (a variable assigned: the loads of that local made through its
            // address, #659; of nothing else)
            if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.src2.isVreg() && slots.count(in.src2.vregId) &&
                !fn.memoryVregs.count(in.src2.vregId))
                return localObjectsOff ? "#" : "#L" + std::to_string(in.src2.vregId);
            if (in.op == Op::STORE || in.op == Op::BFINS) return baseOf(in.src2, 0);   // (BFINS: the unit at src2)
            return "";
        };
        // Extended blocks: a block whose one predecessor is the block before
        // it in the list starts with that block's expressions and copies
        // (an address computed before an if is reused in it: map[y][x]). Its
        // predecessors: the branches to its label (switch cases, phi edges),
        // the fall-through from the block before; a label whose address is
        // taken has unknown ones.
        std::map<std::string, size_t> labelIdx;
        for (size_t bi = 0; bi < fn.blocks.size(); bi++) labelIdx[fn.blocks[bi].label] = bi;
        std::vector<int> predCount(fn.blocks.size(), 0);
        std::vector<long> onlyPred(fn.blocks.size(), -1);
        std::vector<std::set<size_t>> predSet(fn.blocks.size());
        auto addPred = [&](size_t to, size_t from) {
            if (predCount[to]++ == 0) onlyPred[to] = (long)from;
            else if (onlyPred[to] != (long)from) onlyPred[to] = -2;
            if (from < fn.blocks.size()) predSet[to].insert(from);
        };
        for (size_t bi = 0; bi < fn.blocks.size(); bi++) {
            const auto& b = fn.blocks[bi];
            bool falls = true;
            for (const auto& in : b.insts) {
                auto target = [&](const Operand& o) {
                    if (o.kind == OperandKind::LABEL) {
                        auto it = labelIdx.find(o.name);
                        if (it != labelIdx.end()) addPred(it->second, bi);
                    }
                };
                if (in.op == Op::BR || in.op == Op::BR_COND || in.op == Op::SWITCH) {
                    target(in.dest); target(in.src1); target(in.src2);
                    for (const auto& a : in.args) target(a);
                }
                for (const auto& c : in.switchCases) {
                    auto it = labelIdx.find(c.second);
                    if (it != labelIdx.end()) { addPred(it->second, bi); addPred(it->second, bi + 100000); }
                }
            }
            if (!b.insts.empty()) {
                Op last = b.insts.back().op;
                if (last == Op::BR || last == Op::RET || last == Op::RET_VOID || last == Op::BR_INDIRECT ||
                    last == Op::SWITCH)
                    falls = false;
            }
            if (falls && bi + 1 < fn.blocks.size()) addPred(bi + 1, bi);
        }
        for (const auto& l : fn.addressTakenLabels) {
            auto it = labelIdx.find(l);
            if (it != labelIdx.end()) predCount[it->second] += 2;
        }
        // any other way into a block (asm naming labels): no carrying
        bool anyAsm = false;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts)
                if (in.op == Op::ASM_INLINE || in.op == Op::BR_INDIRECT) anyAsm = true;
        // Dominators (Issue #294): a block starts with what its immediate
        // dominator computed, when nothing on the paths between them (nor
        // the block itself, in a loop) changes the operands. Blocks with
        // other ways in (an address-taken label, asm) start empty.
        const size_t nb = fn.blocks.size();
        std::vector<bool> unknownIn(nb, false);
        for (const auto& l : fn.addressTakenLabels) {
            auto it = labelIdx.find(l);
            if (it != labelIdx.end()) unknownIn[it->second] = true;
        }
        std::vector<std::vector<bool>> dom(nb, std::vector<bool>(nb, true));
        if (nb) { dom[0].assign(nb, false); dom[0][0] = true; }
        for (bool ch = true; ch; ) {
            ch = false;
            for (size_t b = 1; b < nb; b++) {
                std::vector<bool> d(nb, !predSet[b].empty() && !unknownIn[b]);
                for (size_t p : predSet[b]) for (size_t k = 0; k < nb; k++) d[k] = d[k] && dom[p][k];
                d[b] = true;
                if (d != dom[b]) { dom[b] = d; ch = true; }
            }
        }
        auto idomOf = [&](size_t b) -> long {
            if (unknownIn[b] || predSet[b].empty()) return -1;
            for (size_t d = 0; d < nb; d++) {
                if (d == b || !dom[b][d]) continue;
                bool imm = true;   // every other strict dominator dominates d
                for (size_t o = 0; o < nb && imm; o++)
                    if (o != b && o != d && dom[b][o] && !dom[d][o]) imm = false;
                if (imm) return (long)d;
            }
            return -1;
        };
        std::vector<std::vector<size_t>> succOf(nb);
        for (size_t b = 0; b < nb; b++) for (size_t p : predSet[b]) succOf[p].push_back(b);
        // what each block changes: the vregs it defines or stores, and
        // whether it writes memory (a store elsewhere, a call, asm)
        std::vector<std::set<uint32_t>> blockDefs(nb);
        std::vector<bool> blockMem(nb, false), blockMemPure(nb, false);
        // the globals each block stores into, or memory it may write anywhere
        std::vector<std::set<std::string>> blockStores(nb);
        std::vector<bool> blockAnyStore(nb, false);
        for (size_t b = 0; b < nb; b++)
            for (const auto& in : fn.blocks[b].insts) {
                if (!memoryNeutral(in.op) && !purityOf(mod, in)) {
                    std::string sb = storeBase(in);
                    if (sb.empty()) blockAnyStore[b] = true;
                    else if (sb != "#") blockStores[b].insert(sb);
                }
                if (in.dest.isVreg()) blockDefs[b].insert(in.dest.vregId);
                bool st = in.op == Op::STORE || in.op == Op::STORE_ZP;
                if (in.op == Op::BFINS) { blockMem[b] = true; blockMemPure[b] = true; }   // (a write through its address)
                if (st && in.src2.isVreg() && slots.count(in.src2.vregId)) {
                    blockDefs[b].insert(in.src2.vregId);
                    if (fn.memoryVregs.count(in.src2.vregId)) blockMemPure[b] = true;
                } else if ((st || in.op == Op::CALL || in.op == Op::CALL_VOID || in.op == Op::CALL_INDIRECT ||
                            in.op == Op::ASM_INLINE || in.op == Op::CPU_REG_WRITE || in.op == Op::CPU_FLAG_WRITE) &&
                           !purityOf(mod, in)) {
                    blockMem[b] = true;
                    blockMemPure[b] = true;
                }
            }
        std::vector<std::map<uint32_t, Operand>> endCopies(fn.blocks.size());
        std::vector<std::vector<std::pair<ExprKey, Operand>>> endExprs(fn.blocks.size());
        // calls of pure / const functions and their results (Issue #76)
        struct PureCall { std::string name; std::vector<Operand> args; Type type; int purity; Operand result; };
        std::vector<std::vector<PureCall>> endCalls(fn.blocks.size());
        // (an argument that is a constant compares by its value: each call
        // gets its own const vreg)
        const std::map<uint32_t, int64_t> callConsts = singleDefConsts(fn);
        auto argKey = [&](const Operand& o) {
            if (o.isVreg()) {
                auto c = callConsts.find(o.vregId);
                if (c != callConsts.end()) return Operand::imm(c->second, o.type);
            }
            return o;
        };
        // An address in an object that is not volatile (#825): through a
        // pointer variable whose target is not (plainPtrVregs), into a
        // global or a local not declared volatile, by element addresses and
        // pointer arithmetic on one, through temps defined once. Anything
        // else (a cast constant, a pointer loaded from memory, a call's
        // result) may be a volatile register
        std::function<bool(const Operand&, int)> plainAddr = [&](const Operand& o, int depth) -> bool {
            if (o.kind == OperandKind::GLOBAL) return !isVolatileGlobal(o.name);
            if (!o.isVreg() || depth > 8) return false;
            // (a parameter only read is no slot: defined by the call)
            if (slots.count(o.vregId) || fn.plainPtrVregs.count(o.vregId))
                return fn.plainPtrVregs.count(o.vregId) && !fn.volatileVregs.count(o.vregId);
            auto n = nDefs.find(o.vregId);
            if (n == nDefs.end() || n->second != 1) return false;
            const Inst& d = *defOf[o.vregId];
            if (!d.args.empty() && d.op != Op::ADDR_ELEM) return false;   // (addr_elem: its element size)
            switch (d.op) {
                case Op::ADDR_GLOBAL: return d.src1.kind == OperandKind::GLOBAL && !isVolatileGlobal(d.src1.name);
                case Op::ADDR_LOCAL: return d.src1.isVreg() && !fn.volatileVregs.count(d.src1.vregId);
                case Op::ADDR_ELEM: case Op::COPY: case Op::DEREF: return plainAddr(d.src1, depth + 1);
                case Op::ADD: case Op::SUB: return d.resultType == Type::PTR && plainAddr(d.src1, depth + 1);
                default: return false;
            }
        };
        const bool forwardStores = !getenv("CC45_NO_STORE_FORWARD");
        const bool elemOffsetsOn = !getenv("CC45_NO_ELEM_OFFSETS");
        for (size_t blockIdx = 0; blockIdx < fn.blocks.size(); blockIdx++) {
            auto& block = fn.blocks[blockIdx];
            std::map<uint32_t, Operand> copies;
            // Values stored through pointers in this block (#825): a load of
            // the same address, nothing written to memory since, is the value
            struct Stored { Operand addr; int elemOffset; Type type; uint8_t width; Operand value; };
            std::vector<Stored> stored;
            // deref temps of pointer variables: the variable, while it keeps its value
            std::map<uint32_t, uint32_t> derefOf;
            // #824: 16-bit index temps x + c / x - c computed in this block
            // (while x keeps its value), and the element addresses computed
            // through a base that is not a global (&B[x + c]): another
            // element of B differing by a constant index is one of them plus
            // that many elements
            std::map<uint32_t, std::pair<Operand, int64_t>> indexOf;
            // (and pointers made in this block as another plus a constant:
            // &b[l + 20][l] is in the row &b[l] + 2000)
            std::map<uint32_t, std::pair<Operand, int64_t>> ptrPlus;
            struct Elem { Operand base; int64_t baseOff; Operand x; int64_t c; std::string args; int elemOffset; Type type; Operand at; };
            std::vector<Elem> elems;
            auto addrKey = [&](const Operand& o) -> Operand {
                if (o.isVreg()) {
                    auto it = derefOf.find(o.vregId);
                    if (it != derefOf.end()) return Operand::vreg(it->second, Type::PTR);
                }
                return o;
            };
            std::vector<std::pair<ExprKey, Operand>> activeExprs;
            std::vector<PureCall> activeCalls;
            long dIdx = anyAsm || blockIdx == 0 ? -1 : idomOf(blockIdx);
            if (dIdx >= 0 && (size_t)dIdx < blockIdx) {
                const size_t D = (size_t)dIdx;
                // the blocks on a path D -> ... -> blockIdx (not through D
                // again), and blockIdx itself when it is in a loop without D
                std::vector<bool> fwd(nb, false), bwd(nb, false);
                std::vector<size_t> todo;
                for (size_t s2 : succOf[D]) if (s2 != D && !fwd[s2]) { fwd[s2] = true; todo.push_back(s2); }
                while (!todo.empty()) {
                    size_t x = todo.back(); todo.pop_back();
                    for (size_t s2 : succOf[x]) if (s2 != D && !fwd[s2]) { fwd[s2] = true; todo.push_back(s2); }
                }
                bwd[blockIdx] = true;
                todo.push_back(blockIdx);
                while (!todo.empty()) {
                    size_t x = todo.back(); todo.pop_back();
                    for (size_t p2 : predSet[x]) if (p2 != D && !bwd[p2]) { bwd[p2] = true; todo.push_back(p2); }
                }
                std::set<uint32_t> killed;
                bool mem = false, memPure = false, anyStore = false;
                std::set<std::string> stored;
                // blockIdx is in a loop without D when a path from it comes
                // back to it (not through D). (#659: the test was "a
                // predecessor on a path from D", which every join has: a
                // store or call in a join block after an if made it forget
                // what D computed, even before them)
                bool selfLoop = false;
                if (!getenv("CC45_OLD_JOIN_CARRY")) {
                    std::vector<bool> from(nb, false);
                    for (size_t s2 : succOf[blockIdx]) if (s2 != D && !from[s2]) { from[s2] = true; todo.push_back(s2); }
                    while (!todo.empty()) {
                        size_t x = todo.back(); todo.pop_back();
                        for (size_t s2 : succOf[x]) if (s2 != D && !from[s2]) { from[s2] = true; todo.push_back(s2); }
                    }
                    selfLoop = from[blockIdx];
                } else {
                    for (size_t p2 : predSet[blockIdx]) if (p2 != D && fwd[p2] && bwd[p2]) selfLoop = true;
                }
                for (size_t x = 0; x < nb; x++) {
                    if (x == D || !fwd[x] || !bwd[x]) continue;
                    // (blockIdx itself only when a path from it comes back)
                    if (x == blockIdx && !selfLoop) continue;
                    killed.insert(blockDefs[x].begin(), blockDefs[x].end());
                    mem = mem || blockMem[x];
                    memPure = memPure || blockMemPure[x];
                    anyStore = anyStore || blockAnyStore[x];
                    stored.insert(blockStores[x].begin(), blockStores[x].end());
                }
                auto alive = [&](const Operand& o) {
                    if (!o.isVreg()) return true;
                    if (killed.count(o.vregId)) return false;
                    // (a variable may change through a write; not a restrict parameter)
                    return !(mem && slots.count(o.vregId) && exposed(o.vregId));
                };
                for (const auto& c : endCalls[D]) {
                    bool ok = alive(c.result) && !(c.purity < 2 && memPure);
                    for (const auto& a : c.args) ok = ok && alive(a);
                    if (ok) activeCalls.push_back(c);   // (a call is expensive to repeat)
                }
                // only what is expensive to compute again (a multiply, an
                // element address, a division): a reused cheap value lives
                // longer and spills more than it saves
                // The right-hand side of && / || and the block it guards
                // (#551): cheap expressions too. A condition repeats its
                // operands' arithmetic (x + t >= 0 && x + t < 80), and the
                // value lives only across the short chain of tests
                auto rhs = [&](size_t x) {
                    const std::string& l = fn.blocks[x].label;
                    return l.rfind("and_rhs", 0) == 0 || l.rfind("or_rhs", 0) == 0;
                };
                bool shortCircuit = rhs(blockIdx) || rhs(D);
                for (size_t p2 : predSet[blockIdx]) if (p2 < nb && rhs(p2)) shortCircuit = true;
                // An arm of ?: entered only from the block of its condition
                // (#567): the condition's operands again (x > 100 ? 100 : x),
                // their value live across the one branch. (Not the arms of
                // an if: measured on the library, that is 170 bytes larger.)
                {
                    const std::string& l = block.label;
                    bool arm = l.rfind("tern_then", 0) == 0 || l.rfind("tern_else", 0) == 0;
                    if (arm && predSet[blockIdx].size() == 1 && *predSet[blockIdx].begin() == D) shortCircuit = true;
                }
                // A loop body's unrolled copy entered only from the copy
                // before it: the same counter's arithmetic in each (i * 4
                // in AES's AddRoundKey, four times, #1345)
                {
                    auto copyOf = [](const std::string& l) {
                        size_t u = l.rfind("_u");
                        return u != std::string::npos && u + 2 < l.size() &&
                               l.find_first_not_of("0123456789", u + 2) == std::string::npos;
                    };
                    if (copyOf(block.label) && D < nb && copyOf(fn.blocks[D].label) &&
                        predSet[blockIdx].size() == 1 && *predSet[blockIdx].begin() == D)
                        shortCircuit = true;
                }
                for (const auto& e : endExprs[D]) {
                    Op o = e.first.op;
                    // (measured on vim2 and the library: carrying cheap ones
                    // too, or only from a direct predecessor, is larger)
                    bool cheap = o == Op::ADD || o == Op::SUB || o == Op::ZEXT || o == Op::SEXT || o == Op::TRUNC ||
                                 o == Op::AND || o == Op::OR || o == Op::XOR || o == Op::SHL || o == Op::SHR ||
                                 o == Op::LSL || o == Op::LSR || o == Op::ASR || o == Op::ADDR_GLOBAL;
                    if (!(o == Op::MUL || o == Op::MUL_U || o == Op::ADDR_ELEM || o == Op::DIV ||
                          o == Op::DIV_U || o == Op::MOD || o == Op::MOD_U || o == Op::LOAD || (shortCircuit && cheap)))
                        continue;
                    // a load of a global: nothing on the way wrote it (#320)
                    if (o == Op::LOAD && (anyStore || stored.count(e.first.base))) continue;
                    if (alive(e.first.src1) && alive(e.first.src2) && alive(e.second)) activeExprs.push_back(e);
                }
            }

            // Vregs are not SSA (a variable's slot vreg is assigned by STORE, a
            // temp can be defined on several paths): forget every recorded
            // expression and copy that reads or names vreg v once v changes
            auto uses = [](const Operand& o, uint32_t v) { return o.isVreg() && o.vregId == v; };
            auto invalidate = [&](uint32_t v) {
                for (auto* m : {&indexOf, &ptrPlus})
                    for (auto it = m->begin(); it != m->end();) {
                        if (it->first == v || uses(it->second.first, v)) it = m->erase(it);
                        else ++it;
                    }
                elems.erase(std::remove_if(elems.begin(), elems.end(), [&](const Elem& e) {
                    return uses(e.base, v) || uses(e.x, v) || uses(e.at, v);
                }), elems.end());
                stored.erase(std::remove_if(stored.begin(), stored.end(),
                    [&](const Stored& f) { return uses(f.addr, v) || uses(f.value, v); }), stored.end());
                for (auto it = derefOf.begin(); it != derefOf.end();) {
                    if (it->first == v || it->second == v) it = derefOf.erase(it);
                    else ++it;
                }
                activeExprs.erase(std::remove_if(activeExprs.begin(), activeExprs.end(),
                    [&](const auto& e) { return uses(e.first.src1, v) || uses(e.first.src2, v) || uses(e.second, v); }),
                    activeExprs.end());
                for (auto it = copies.begin(); it != copies.end();) {
                    if (it->first == v || uses(it->second, v)) it = copies.erase(it);
                    else ++it;
                }
                activeCalls.erase(std::remove_if(activeCalls.begin(), activeCalls.end(), [&](const PureCall& c) {
                    if (uses(c.result, v)) return true;
                    for (const auto& a : c.args) if (uses(a, v)) return true;
                    return false;
                }), activeCalls.end());
            };
            // A store through a pointer, a call or inline asm may change a
            // variable whose address is taken (exposedSlots)
            auto invalidateVariables = [&]() {
                for (uint32_t v : slots) if (exposed(v)) invalidate(v);
            };

            for (size_t instIdx = 0; instIdx < block.insts.size(); instIdx++) {
                auto& inst = block.insts[instIdx];
                // 1. Apply copy propagation to operands. A variable's slot vreg
                // as the address of a LOAD/STORE (or ADDR_LOCAL's operand) names
                // the variable itself, so a copy of it is not propagated there
                bool src1IsAddr = inst.op == Op::LOAD || inst.op == Op::LOAD_ZP || inst.op == Op::ADDR_LOCAL;
                bool src2IsAddr = inst.op == Op::STORE || inst.op == Op::STORE_ZP;
                auto prop = [&](Operand& op, bool addrRole) {
                    Operand before = op;
                    propagateOperand(op, copies);
                    if (addrRole && op.isVreg() && slots.count(op.vregId)) op = before;
                };
                prop(inst.src1, src1IsAddr);
                prop(inst.src2, src2IsAddr);
                for (auto& arg : inst.args) prop(arg, false);
                for (auto& pair : inst.phiIncoming) prop(pair.first, false);

                // 2. Handle memory stores invalidating load expressions (a
                // call of a pure / const function changes nothing)
                const int purity = purityOf(mod, inst);
                if ((inst.op == Op::STORE || inst.op == Op::STORE_ZP ||
                     inst.op == Op::CALL || inst.op == Op::CALL_INDIRECT || inst.op == Op::CALL_VOID ||
                     inst.op == Op::ASM_INLINE || inst.op == Op::CPU_REG_WRITE || inst.op == Op::CPU_FLAG_WRITE) &&
                    !purity) {
                    // (a pure function's result depends on memory too; not on
                    // a local variable whose address is not taken)
                    bool plainLocal = (inst.op == Op::STORE || inst.op == Op::STORE_ZP) && inst.src2.isVreg() &&
                                      slots.count(inst.src2.vregId) && !fn.memoryVregs.count(inst.src2.vregId);
                    if (!plainLocal)
                        activeCalls.erase(std::remove_if(activeCalls.begin(), activeCalls.end(),
                            [](const PureCall& c) { return c.purity < 2; }), activeCalls.end());
                    
                }
                // loads of globals: a store into one forgets those of that
                // global only (#320), a store into a local none; anything
                // else that may write memory forgets them all
                if (!memoryNeutral(inst.op) && !purity) {
                    // (#825: what may write memory forgets the values stored;
                    // not an assignment to a variable in no memory)
                    bool plainLocal = (inst.op == Op::STORE || inst.op == Op::STORE_ZP) && inst.src2.isVreg() &&
                                      slots.count(inst.src2.vregId) && !fn.memoryVregs.count(inst.src2.vregId);
                    if (!plainLocal) stored.clear();
                    std::string sb = storeBase(inst);
                    if (sb != "#")
                        activeExprs.erase(std::remove_if(activeExprs.begin(), activeExprs.end(), [&](const auto& pair) {
                            return pair.first.op == Op::LOAD && (sb.empty() || pair.first.base == sb);
                        }), activeExprs.end());
                }
                if ((inst.op == Op::STORE || inst.op == Op::STORE_ZP || inst.op == Op::BFINS ||
                     inst.op == Op::CALL || inst.op == Op::CALL_INDIRECT || inst.op == Op::CALL_VOID ||
                     inst.op == Op::ASM_INLINE || inst.op == Op::CPU_REG_WRITE || inst.op == Op::CPU_FLAG_WRITE) &&
                    !purity) {
                    // A STORE to a slot vreg assigns that variable (a BFINS
                    // writes through its address, as a STORE through a pointer)
                    if ((inst.op == Op::STORE || inst.op == Op::STORE_ZP) && inst.src2.isVreg() &&
                        slots.count(inst.src2.vregId))
                        invalidate(inst.src2.vregId);
                    else
                        invalidateVariables();
                }

                // The instruction (re)defines its destination
                if (inst.dest.isVreg()) invalidate(inst.dest.vregId);

                // #825: a store through a pointer into an object not volatile
                // records its value; a load of the same address takes it
                auto forwardable = [](Type t) {
                    return t == Type::I8 || t == Type::I16 || t == Type::I32 || t == Type::PTR;
                };
                if (forwardStores && inst.op == Op::STORE && !purity && inst.args.empty() &&
                    !(inst.src2.isVreg() && slots.count(inst.src2.vregId)) && forwardable(inst.resultType) &&
                    (inst.src1.isImm() || (inst.src1.isVreg() && !fn.memoryVregs.count(inst.src1.vregId))) &&
                    plainAddr(inst.src2, 0)) {
                    bool sameType = true;
                    if (inst.src1.isVreg()) {
                        auto vt = fn.vregTypes.find(inst.src1.vregId);
                        sameType = (vt != fn.vregTypes.end() ? vt->second : inst.src1.type) == inst.resultType;
                    }
                    Operand k = addrKey(inst.src2);
                    if (sameType && !uses(inst.src1, k.vregId))
                        stored.push_back({k, inst.elemOffset, inst.resultType, inst.resultByteWidth, inst.src1});
                }
                if (inst.op == Op::DEREF && inst.dest.isVreg() && !slots.count(inst.dest.vregId) &&
                    inst.src1.isVreg() && slots.count(inst.src1.vregId) && inst.args.empty())
                    derefOf[inst.dest.vregId] = inst.src1.vregId;
                // (#824: a 16-bit index plus or minus a constant)
                if ((inst.op == Op::ADD || inst.op == Op::SUB) && inst.resultType == Type::I16 && inst.dest.isVreg() &&
                    !slots.count(inst.dest.vregId) && inst.args.empty()) {
                    auto constOf = [&](const Operand& o, int64_t& c) {
                        if (o.isImm()) { c = o.immVal; return true; }
                        if (o.isVreg()) {
                            auto k = callConsts.find(o.vregId);
                            if (k != callConsts.end()) { c = k->second; return true; }
                        }
                        return false;
                    };
                    int64_t c = 0;
                    if (constOf(inst.src2, c) && inst.src1.isVreg() && !uses(inst.src1, inst.dest.vregId))
                        indexOf[inst.dest.vregId] = {inst.src1, inst.op == Op::SUB ? -c : c};
                    else if (inst.op == Op::ADD && constOf(inst.src1, c) && inst.src2.isVreg() &&
                             !uses(inst.src2, inst.dest.vregId))
                        indexOf[inst.dest.vregId] = {inst.src2, c};
                }
                if (inst.op == Op::ADD && inst.resultType == Type::PTR && inst.dest.isVreg() && !slots.count(inst.dest.vregId) &&
                    inst.args.empty() && inst.src1.isVreg() && inst.src2.isImm() && !uses(inst.src1, inst.dest.vregId)) {
                    // (through a chain: the first pointer and the sum)
                    auto up = ptrPlus.find(inst.src1.vregId);
                    if (up != ptrPlus.end()) ptrPlus[inst.dest.vregId] = {up->second.first, up->second.second + inst.src2.immVal};
                    else ptrPlus[inst.dest.vregId] = {inst.src1, inst.src2.immVal};
                }
                if (forwardStores && inst.op == Op::LOAD && inst.dest.isVreg() && !slots.count(inst.dest.vregId) &&
                    !fn.memoryVregs.count(inst.dest.vregId) && inst.args.empty() && !stored.empty()) {
                    Operand k = addrKey(inst.src1);
                    const Stored* hit = nullptr;
                    for (auto it = stored.rbegin(); it != stored.rend() && !hit; ++it)
                        if (sameOperand(it->addr, k) && it->elemOffset == inst.elemOffset && it->type == inst.resultType &&
                            it->width == inst.resultByteWidth)
                            hit = &*it;
                    // (a read-modify-write, the address stored again later in
                    // the block, loads afresh as #320's do: the update stays
                    // in place, tsb / trb of __bit flags, inc)
                    for (size_t k = instIdx + 1; hit && k < block.insts.size(); k++) {
                        const Inst& later = block.insts[k];
                        if ((later.op == Op::STORE || later.op == Op::STORE_ZP) && sameOperand(later.src2, inst.src1) &&
                            later.elemOffset == inst.elemOffset)
                            hit = nullptr;
                    }
                    if (hit) {
                        Operand v = hit->value;
                        trace("cse", fn.name, "v" + std::to_string(inst.dest.vregId) + " is the value stored there (" +
                              (v.isImm() ? std::to_string(v.immVal) : "v" + std::to_string(v.vregId)) + ")", inst.loc);
                        uint32_t d = inst.dest.vregId;
                        Type t = inst.resultType;
                        SourceLoc where = inst.loc, callWhere = inst.callLoc;
                        inst = Inst();
                        inst.op = v.isImm() ? Op::CONST : Op::COPY;
                        inst.dest = Operand::vreg(d, t);
                        inst.src1 = v;
                        if (v.isImm()) inst.src1.type = t;
                        inst.resultType = t;
                        inst.loc = where;
                        inst.callLoc = callWhere;
                        if (v.isVreg()) copies[d] = v;   // (a variable's value: until it changes)
                        continue;
                    }
                }

                // A call of a pure / const function with the arguments of an
                // earlier one (nothing changed in between): its result
                if (purity && inst.op == Op::CALL && inst.dest.isVreg()) {
                    bool found = false;
                    for (const auto& c : activeCalls) {
                        if (c.name != inst.src1.name || c.type != inst.resultType || c.args.size() != inst.args.size()) continue;
                        bool same = true;
                        for (size_t a = 0; a < c.args.size() && same; a++) same = sameOperand(c.args[a], argKey(inst.args[a]));
                        if (!same) continue;
                        trace("cse", fn.name, "v" + std::to_string(inst.dest.vregId) + " reuses the result of a call of " +
                              inst.src1.name + " (v" + std::to_string(c.result.vregId) + ")", inst.loc);
                        Operand result = c.result;
                        uint32_t d = inst.dest.vregId;
                        Type t = inst.dest.type;
                        SourceLoc where = inst.loc;
                        inst = Inst();
                        inst.op = Op::COPY;
                        inst.dest = Operand::vreg(d, t);
                        inst.src1 = result;
                        inst.resultType = t;
                        inst.loc = where;
                        if (!slots.count(d)) copies[d] = result;
                        found = true;
                        break;
                    }
                    if (found) continue;
                    if (!slots.count(inst.dest.vregId)) {
                        bool self = false;
                        for (const auto& a : inst.args) self = self || uses(a, inst.dest.vregId);
                        std::vector<Operand> keys;
                        for (const auto& a : inst.args) keys.push_back(argKey(a));
                        if (!self) activeCalls.push_back({inst.src1.name, keys, inst.resultType, purity, inst.dest});
                    }
                    continue;
                }

                // 3. Record new copies directly
                if (inst.op == Op::COPY) {
                    if (inst.dest.isVreg() && !slots.count(inst.dest.vregId) &&
                        !(inst.src1.isVreg() && inst.src1.vregId == inst.dest.vregId))
                        copies[inst.dest.vregId] = inst.src1;
                    continue;
                }

                // 4. Try to match expression for CSE (a load: from a global
                // not declared volatile, #320)
                std::string loadBase;
                if (inst.op == Op::LOAD && inst.dest.isVreg() && !slots.count(inst.dest.vregId) &&
                    !fn.memoryVregs.count(inst.dest.vregId) && inst.args.empty()) {
                    loadBase = baseOf(inst.src1, 0);
                    if (loadBase == "#" || isVolatileGlobal(loadBase)) loadBase.clear();
                    // a read-modify-write (x--, x += k: the same address stored
                    // later in the block) loads afresh, so it can update in place
                    // (a variable's slot as a store's target is the variable,
                    // not the memory it points to: p++ after *p)
                    bool slotAddr = inst.src1.isVreg() && slots.count(inst.src1.vregId);
                    for (size_t k = instIdx + 1; k < block.insts.size() && !loadBase.empty() && !slotAddr; k++) {
                        const Inst& later = block.insts[k];
                        if ((later.op == Op::STORE || later.op == Op::STORE_ZP) && sameOperand(later.src2, inst.src1) &&
                            later.elemOffset == inst.elemOffset)
                            loadBase.clear();
                    }
                }
                if ((isCSECandidate(inst.op) || !loadBase.empty()) && inst.dest.isVreg()) {
                    ExprKey key;
                    key.op = inst.op;
                    // (a constant operand by its value: each use has its own
                    // const vreg)
                    key.src1 = valueKey(argKey(inst.src1));
                    key.src2 = valueKey(argKey(inst.src2));
                    key.type = inst.resultType;
                    key.byteWidth = inst.resultByteWidth;
                    key.elemOffset = inst.elemOffset;
                    key.base = loadBase;
                    for (const auto& a : inst.args)
                        key.args += (a.isImm() ? "#" + std::to_string(a.immVal) : "v" + std::to_string(a.vregId) + a.name) + ",";
                    // (through a copy of a restrict parameter: the parameter's
                    // value, as every other copy of it; "*" tells it from a
                    // load of the variable itself)
                    if (inst.op == Op::LOAD && loadBase.rfind("&r", 0) == 0 && inst.src1.isVreg()) {
                        auto n = nDefs.find(inst.src1.vregId);
                        const Inst* d = n != nDefs.end() && n->second == 1 ? defOf[inst.src1.vregId] : nullptr;
                        if (d && d->op == Op::COPY && d->src1.isVreg() && restrictSlots.count(d->src1.vregId)) {
                            key.src1 = d->src1;
                            key.name = "*";
                        }
                    }
                    
                    // If call or memory-indexed, carry label or symbol info
                    if (inst.op == Op::ADDR_GLOBAL || inst.op == Op::ADDR_LABEL) {
                        key.name = inst.src1.name;
                    }

                    // Check if already computed in this block
                    bool found = false;
                    for (const auto& pair : activeExprs) {
                        if (pair.first == key) {
                            // Match found! Replace instruction with COPY
                            trace("cse", fn.name, "v" + std::to_string(inst.dest.vregId) + " reuses v" + std::to_string(pair.second.vregId), inst.loc);
                            inst.op = Op::COPY;
                            inst.src1 = pair.second;
                            inst.src2 = Operand::none();
                            if (!slots.count(inst.dest.vregId)) copies[inst.dest.vregId] = pair.second;
                            // std::printf("    Matched CSE! Replace with copy of %d\n", pair.second.vregId);
                            found = true;
                            break;
                        }
                    }

                    // #824: &B[x + c] with &B[x + c'] computed: that address
                    // plus (c - c') elements (B not a global: an element of
                    // one is its address plus a constant already, elemOffset)
                    if (!found && inst.op == Op::ADDR_ELEM && elemOffsetsOn && inst.src1.kind != OperandKind::GLOBAL &&
                        inst.src2.isVreg() && inst.args.size() == 1 && inst.args[0].isImm() &&
                        !slots.count(inst.dest.vregId) && !uses(inst.src1, inst.dest.vregId) &&
                        !uses(inst.src2, inst.dest.vregId)) {
                        Operand x = inst.src2;
                        int64_t c = 0;
                        auto ix = indexOf.find(inst.src2.vregId);
                        if (ix != indexOf.end()) { x = ix->second.first; c = ix->second.second; }
                        Operand base = inst.src1;
                        int64_t baseOff = 0;
                        if (base.isVreg()) {
                            auto pp = ptrPlus.find(base.vregId);
                            if (pp != ptrPlus.end()) { base = pp->second.first; baseOff = pp->second.second; }
                        }
                        auto xt = fn.vregTypes.find(x.isVreg() ? x.vregId : 0xFFFFFFFFu);
                        bool wide = x.isVreg() && (xt != fn.vregTypes.end() ? xt->second : x.type) == Type::I16;
                        const int64_t size = inst.args[0].immVal;
                        // (from the element computed in full: each such address one
                        // constant from it, which the load or store takes as its
                        // offset, (p),y)
                        for (auto e = elems.begin(); wide && e != elems.end(); ++e) {
                            if (!sameOperand(e->base, base) || !sameOperand(e->x, x) || e->args != key.args ||
                                e->elemOffset != inst.elemOffset || e->type != inst.resultType)
                                continue;
                            int64_t delta = ((c - e->c) * size + baseOff - e->baseOff) & 0xFFFF;
                            trace("cse", fn.name, "v" + std::to_string(inst.dest.vregId) + " (an element address) is v" +
                                  std::to_string(e->at.vregId) + " + " + std::to_string(delta), inst.loc);
                            Operand at = e->at;
                            inst.op = Op::ADD;
                            inst.src1 = at;
                            inst.src2 = Operand::imm(delta, Type::I16);
                            inst.args.clear();
                            inst.elemOffset = 0;
                            if (!uses(at, inst.dest.vregId)) ptrPlus[inst.dest.vregId] = {at, delta};
                            found = true;
                            break;
                        }
                        if (!found && wide)
                            elems.push_back({base, baseOff, x, c, key.args, inst.elemOffset, inst.resultType, inst.dest});
                    }

                    // A slot vreg's value changes with each assignment: only a
                    // temp can stand for the expression
                    if (!found && !slots.count(inst.dest.vregId) &&
                        !uses(inst.src1, inst.dest.vregId) && !uses(inst.src2, inst.dest.vregId)) {
                        activeExprs.push_back({key, inst.dest});
                    }
                }
            }
            endCopies[blockIdx] = std::move(copies);
            endExprs[blockIdx] = std::move(activeExprs);
            endCalls[blockIdx] = std::move(activeCalls);
        }
    }
}

// ============================================================================
// Parameter Narrowing
// An int or long parameter of a static function every call of which passes
// a value that fits in fewer bytes (0-255, 0-65535): the parameter gets that
// type, each call truncates its argument to it, and each use in the function
// zero-extends it again. Only for parameters the function never assigns or
// takes the address of, and functions called only directly in this file;
// only an int parameter whose every use costs nothing zero-extended (byte
// uses, 16-bit add/sub/and/xor and compares, which IRCodeGen computes from
// the byte where it lives), so the function does not grow.
// ============================================================================

// The bytes (1, 2, 4) an unsigned value is known to fit in; 0 if unknown
static int fitBytes(const Operand& o, const std::map<uint32_t, const Inst*>& defs, int depth = 0) {
    auto ofValue = [](int64_t v) { return v < 0 ? 0 : v <= 0xFF ? 1 : v <= 0xFFFF ? 2 : v <= 0xFFFFFFFFLL ? 4 : 0; };
    if (o.isImm()) return ofValue(o.immVal);
    if (!o.isVreg() || depth > 8) return 0;
    auto it = defs.find(o.vregId);
    if (it == defs.end() || !it->second) return 0;
    const Inst& in = *it->second;
    switch (in.op) {
        case Op::CONST: return ofValue(in.src1.immVal);
        case Op::ZEXT: {
            int s = typeSize(in.src1.type);
            return s == 1 || s == 2 ? s : 0;
        }
        case Op::COPY: return typeSize(in.resultType) < typeSize(in.src1.type) ? 0 : fitBytes(in.src1, defs, depth + 1);
        case Op::AND: {
            int a = fitBytes(in.src1, defs, depth + 1), b = fitBytes(in.src2, defs, depth + 1);
            return a && b ? std::min(a, b) : std::max(a, b);
        }
        case Op::MOD_U: {
            int b = fitBytes(in.src2, defs, depth + 1);
            int64_t d = in.src2.isImm() ? in.src2.immVal : -1;
            if (in.src2.isVreg()) {
                auto dt = defs.find(in.src2.vregId);
                if (dt != defs.end() && dt->second && dt->second->op == Op::CONST) d = dt->second->src1.immVal;
            }
            return d == 256 ? 1 : d == 65536 ? 2 : b;
        }
        default: return 0;
    }
}

static bool namesSymbol(const std::string& text, const std::string& sym) {
    auto ident = [](char c) { return isalnum((unsigned char)c) || c == '_'; };
    for (size_t p = text.find(sym); p != std::string::npos; p = text.find(sym, p + 1))
        if ((p == 0 || !ident(text[p - 1])) && (p + sym.size() >= text.size() || !ident(text[p + sym.size()])))
            return true;
    return false;
}

// Functions whose address is taken (code, data, asm): they may be called
// with anything, from anywhere
static std::set<std::string> addressTakenFunctions(const Module& mod) {
    std::set<std::string> addressTaken;
    auto mentions = [&](const std::string& text) {
        for (const auto& fn : mod.functions) if (namesSymbol(text, fn.name)) addressTaken.insert(fn.name);
    };
    for (const auto& s : mod.fileAsm) mentions(s);
    for (const auto& s : mod.asmRefs) mentions(s);
    for (const auto& g : mod.globals) {
        for (const auto& l : g.initLabels) mentions(l);
        for (const auto& l : g.vtableMethodNames) mentions(l);
        for (const auto& w : g.initWords) mentions(w.second);
    }
    for (const auto& fn : mod.functions)
        for (const auto& blk : fn.blocks)
            for (const auto& in : blk.insts) {
                bool direct = in.op == Op::CALL || in.op == Op::CALL_VOID;
                if (!direct && in.src1.kind == OperandKind::GLOBAL) addressTaken.insert(in.src1.name);
                for (const Operand* o : {&in.src2, &in.dest})
                    if (o->kind == OperandKind::GLOBAL) addressTaken.insert(o->name);
                for (const auto& a : in.args) if (a.kind == OperandKind::GLOBAL) addressTaken.insert(a.name);
                if (in.op == Op::ASM_INLINE) mentions(in.asmText);
            }
    return addressTaken;
}

// A static function every call of which passes the same constant for a
// parameter (#823): the parameter is that constant in its body (an integer,
// or a global's address: Dhrystone's Proc_8(Arr_1_Glob, Arr_2_Glob, ...)),
// which the passes after fold (addr_elem of a global, constant indexes).
// Only a function no other file can call (static) and whose address is not
// taken; a parameter the body assigns or takes the address of keeps its
// value as passed. The calls still pass it (ignored).
// A variable assigned a constant once, in the entry block ahead of every
// read (singleDefConsts: not volatile, its address not taken, no asm), is
// that constant wherever it is read (#823: l = v + 5 with v a constant
// argument): each read takes a constant temp, and the variable, read no
// more, is not stored. Under AlgebraicSimplify's switch.
void optimizeConstVariables(Module& mod) {
    if (getenv("CC45_NO_CONST_VARS")) return;
    for (auto& fn : mod.functions) {
        if (fn.blocks.empty() || !runOn(fn, "AlgebraicSimplify")) continue;
        const std::map<uint32_t, int64_t> consts = singleDefConsts(fn);
        std::map<uint32_t, Operand> value;     // slot -> the constant temp it reads as
        auto& entry = fn.blocks[0].insts;
        for (size_t i = 0; i < entry.size(); i++) {
            Inst& st = entry[i];
            if (st.op != Op::STORE || !st.src2.isVreg() || !fn.localSlotVregs.count(st.src2.vregId) || !st.args.empty())
                continue;
            uint32_t slot = st.src2.vregId;
            auto c = consts.find(slot);
            if (c == consts.end() || value.count(slot) || fn.registerVregs.count(slot) ||
                fn.registerXVregs.count(slot) || fn.registerYVregs.count(slot) || fn.registerZVregs.count(slot))
                continue;
            Type t = st.resultType;
            if (t != Type::I8 && t != Type::I16 && t != Type::I32 && t != Type::PTR) continue;
            if (st.src1.isVreg() && !fn.localSlotVregs.count(st.src1.vregId) && consts.count(st.src1.vregId)) {
                auto vt = fn.vregTypes.find(st.src1.vregId);
                if ((vt != fn.vregTypes.end() ? vt->second : st.src1.type) == t) { value[slot] = st.src1; continue; }
            }
            // a constant temp of its own, just before the store
            uint32_t nv = fn.allocVreg();
            fn.vregTypes[nv] = t;
            Inst def;
            def.op = Op::CONST;
            def.dest = Operand::vreg(nv, t);
            def.resultType = t;
            int64_t v = c->second;
            if (t == Type::I8) v &= 0xFF;
            else if (t == Type::I16 || t == Type::PTR) v &= 0xFFFF;
            else v &= 0xFFFFFFFFll;
            def.src1 = Operand::imm(v, t);
            def.loc = st.loc;
            def.callLoc = st.callLoc;
            entry.insert(entry.begin() + i, def);
            i++;
            value[slot] = def.dest;
        }
        if (value.empty()) continue;
        for (auto& b : fn.blocks)
            for (auto& in : b.insts) {
                bool store = in.op == Op::STORE || in.op == Op::STORE_ZP;
                auto sub = [&](Operand& o) {
                    if (!o.isVreg()) return;
                    auto it = value.find(o.vregId);
                    if (it == value.end()) return;
                    Type useType = o.type;
                    o = it->second;
                    o.type = useType;
                };
                if (in.op == Op::DEREF && in.src1.isVreg() && value.count(in.src1.vregId)) {
                    // (the variable's value: a copy of the constant)
                    in.op = Op::COPY;
                    sub(in.src1);
                    continue;
                }
                sub(in.src1);
                if (!store) sub(in.src2);
                for (auto& a : in.args) sub(a);
                for (auto& p : in.phiIncoming) sub(p.first);
            }
        // the variable's store: nothing reads it now
        for (auto& in : entry)
            if (in.op == Op::STORE && in.src2.isVreg() && value.count(in.src2.vregId)) {
                trace("constvar", fn.name, "v" + std::to_string(in.src2.vregId) + " is a constant everywhere", in.loc);
                in = Inst();
                in.op = Op::NOP;
            }
    }
}

// the static copies ConstArgClone made in this file (StaticInline inlines
// one called twice as well, #1345)
static std::set<std::string> constArgCopies;

// A static function called once in its file (or a static copy of
// ConstArgClone's called at most twice): its IR spliced into the caller
// (IRInline's inlineCalls, ln45's across files), after ConstArgs put its
// constants in, so the caller's passes see its code and constants (puff2's
// bits(s, 1) copy in decode: no call, no argument list). IRBuilder inlines
// on the syntax tree, up to -fmax-inline-ir-size, before the copies exist
// (#1345)
void optimizeStaticInline(Module& mod) {
    std::set<std::string> addressTaken = addressTakenFunctions(mod);
    std::map<std::string, int> calls;
    std::set<std::string> named;   // (named other than by a direct call)
    bool anyAsm = false;
    for (const auto& fn : mod.functions)
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts) {
                bool call = (in.op == Op::CALL || in.op == Op::CALL_VOID) && in.src1.kind == OperandKind::GLOBAL;
                if (call) calls[in.src1.name]++;
                for (const Operand* o : {&in.dest, &in.src1, &in.src2})
                    if (o->kind == OperandKind::GLOBAL && !(call && o == &in.src1)) named.insert(operandSymbol(o->name));
                for (const auto& a : in.args) if (a.kind == OperandKind::GLOBAL) named.insert(operandSymbol(a.name));
                if (in.op == Op::ASM_INLINE) anyAsm = true;
            }
    if (anyAsm) return;   // (asm may name a function)
    for (const auto& g : mod.globals) {
        for (const auto& l : g.initLabels) named.insert(l);
        for (const auto& m : g.vtableMethodNames) named.insert(m);
        for (const auto& [off, w] : g.initWords) named.insert(operandSymbol(w));
    }
    // a nested function's parent (its frame reached through the static
    // chain: ADDR_UPLEVEL's operand names it) or a function that calls or
    // names one (it passes its frame as the static link) stays: inlined,
    // its frame would be its caller's
    std::set<std::string> nestedNames, chained;
    for (const auto& fn : mod.functions) if (fn.isNested) nestedNames.insert(fn.name);
    for (const auto& fn : mod.functions)
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts) {
                bool touches = false;
                auto see = [&](const Operand& o) {
                    if (o.kind == OperandKind::FRAME_RELATIVE) chained.insert(o.name);
                    if (o.kind == OperandKind::GLOBAL && nestedNames.count(operandSymbol(o.name))) touches = true;
                };
                see(in.dest); see(in.src1); see(in.src2);
                for (const auto& a : in.args) see(a);
                if (in.op == Op::ADDR_UPLEVEL) touches = true;
                if (touches) chained.insert(fn.name);
            }
    std::map<std::string, const Function*> callees;
    for (const auto& fn : mod.functions) {
        if (chained.count(fn.name)) continue;
        if (!fn.isStatic || fn.isWeak || fn.isMethod || fn.isNested || fn.isVariadic || fn.isInterrupt || fn.isNaked ||
            fn.isRegparm || fn.isFar || fn.noOptimize || fn.noInline || fn.blocks.empty() || fn.name == "_main" ||
            addressTaken.count(fn.name) || named.count(fn.name) || !runOn(fn, "StaticInline") ||
            !runOn(fn, "InlineSmallFunctions"))
            continue;
        auto c = calls.find(fn.name);
        if (c == calls.end()) continue;
        if (c->second > (constArgCopies.count(fn.name) ? 2 : 1)) continue;
        size_t n = 0;
        bool ok = true;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts) {
                if (in.op != Op::NOP) n++;
                if (in.op == Op::BR_INDIRECT || in.op == Op::VA_START || in.op == Op::TRAMPOLINE || in.op == Op::ADDR_LABEL)
                    ok = false;
                if ((in.op == Op::CALL || in.op == Op::CALL_VOID) && in.src1.kind == OperandKind::GLOBAL && in.src1.name == fn.name)
                    ok = false;
            }
        if (!ok || n > 200 || !fn.addressTakenLabels.empty()) continue;
        callees[fn.name] = &fn;
    }
    if (callees.empty()) return;
    for (auto& fn : mod.functions) {
        if (callees.count(fn.name) || fn.noOptimize || fn.isNested) continue;
        std::map<std::string, const Function*> mine;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts)
                if ((in.op == Op::CALL || in.op == Op::CALL_VOID) && in.src1.kind == OperandKind::GLOBAL && callees.count(in.src1.name))
                    mine[in.src1.name] = callees[in.src1.name];
        // a leaf with a loop stays out of a caller that still calls
        // something else: a leaf's locals are zero-page registers, a
        // non-leaf's not (sieve's loop in benchmark(): 10.7 -> 16.7 s)
        bool otherCalls = false;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts)
                if ((in.op == Op::CALL || in.op == Op::CALL_VOID || in.op == Op::CALL_INDIRECT) &&
                    !(in.src1.kind == OperandKind::GLOBAL && mine.count(in.src1.name)))
                    otherCalls = true;
        if (otherCalls)
            for (auto it = mine.begin(); it != mine.end();) {
                const Function& c = *it->second;
                bool leaf = true;
                for (const auto& b : c.blocks)
                    for (const auto& in : b.insts)
                        if (in.op == Op::CALL || in.op == Op::CALL_VOID || in.op == Op::CALL_INDIRECT) leaf = false;
                if (leaf && !naturalLoops(c).empty()) it = mine.erase(it);
                else ++it;
            }
        if (mine.empty()) continue;
        int k = inlineCalls(fn, mine);
        if (k) trace("staticinline", fn.name, std::to_string(k) + " call(s) inlined");
    }
    // the inlined functions nothing calls now
    std::set<std::string> left;
    for (const auto& fn : mod.functions)
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts)
                if ((in.op == Op::CALL || in.op == Op::CALL_VOID) && in.src1.kind == OperandKind::GLOBAL) left.insert(in.src1.name);
    for (auto it = mod.functions.begin(); it != mod.functions.end();) {
        if (callees.count(it->name) && !left.count(it->name)) {
            trace("staticinline", it->name, "removed (every call inlined)");
            it = mod.functions.erase(it);
        } else ++it;
    }
}

void optimizeConstArgs(Module& mod) {
    constArgCopies.clear();
    for (const auto& fn : mod.functions) if (fn.isNested || fn.staticLinkVreg != -1) return;
    std::set<std::string> addressTaken = addressTakenFunctions(mod);
    // A function other files may call, called in this one with the same
    // constant for a parameter in every call (c-bench-64's sieve(SIZE) from
    // benchmark): those calls go to a static copy of it, which the
    // constant is put into below; the function itself stays for the other
    // files' calls (#1345)
    {
        size_t n = mod.functions.size();
        auto fit = mod.functions.begin();
        for (size_t fi = 0; fi < n; fi++, ++fit) {
            Function& fn = *fit;
            if (fn.isStatic || fn.isWeak || fn.isMethod || fn.blocks.empty() || fn.isVariadic || fn.isInterrupt ||
                fn.isNaked || fn.isRegparm || fn.isFar || fn.noOptimize || fn.name == "_main" ||
                addressTaken.count(fn.name) || fn.paramTypes.empty() || !runOn(fn, "ConstArgClone"))
                continue;
            bool self = false;
            size_t insts = 0;
            for (const auto& b : fn.blocks)
                for (const auto& in : b.insts) {
                    insts++;
                    if ((in.op == Op::CALL || in.op == Op::CALL_VOID) && in.src1.kind == OperandKind::GLOBAL &&
                        in.src1.name == fn.name) self = true;
                    if (in.op == Op::ASM_INLINE) self = true;   // (it may name its own labels)
                }
            if (self || insts > 400) continue;
            const std::string name = fn.name;
            const size_t np = fn.paramTypes.size();
            // a parameter with one constant value (an immediate) in every call here
            std::vector<int64_t> val(np);
            std::vector<bool> ok(np, true);
            int calls = 0;
            for (const auto& caller : mod.functions)
                for (const auto& b : caller.blocks)
                    for (const auto& in : b.insts) {
                        if ((in.op != Op::CALL && in.op != Op::CALL_VOID) || in.src1.kind != OperandKind::GLOBAL ||
                            in.src1.name != name)
                            continue;
                        calls++;
                        for (size_t p = 0; p < np; p++) {
                            if (!ok[p]) continue;
                            int64_t v = 0;
                            bool k = false;
                            if (p < in.args.size()) {
                                const Operand& a = in.args[p];
                                if (a.isImm()) { k = true; v = a.immVal; }
                                else if (a.isVreg() && !caller.localSlotVregs.count(a.vregId)) {
                                    int defs = 0;
                                    const Inst* d = nullptr;
                                    for (const auto& b2 : caller.blocks)
                                        for (const auto& i2 : b2.insts)
                                            if (i2.dest.isVreg() && i2.dest.vregId == a.vregId && i2.op != Op::BR_COND) { defs++; d = &i2; }
                                    if (defs == 1 && d->op == Op::CONST && d->src1.isImm()) { k = true; v = d->src1.immVal; }
                                }
                            }
                            if (!k || (calls > 1 && v != val[p])) ok[p] = false;
                            else val[p] = v;
                        }
                    }
            // worth a copy only when the constant bounds a loop over a global
            // array, k < n with a[k] (LoopFill, LoopPointerBound use it): the
            // parameter, or a variable set from it alone (size = n)
            bool any = false;
            for (size_t p = 0; p < np && !any; p++) {
                if (!ok[p]) continue;
                std::set<uint32_t> asP = {(uint32_t)p};
                for (const auto& b : fn.blocks)
                    for (const auto& in : b.insts)
                        if (in.op == Op::STORE && in.src1.isVreg() && in.src1.vregId == p && in.src2.isVreg() &&
                            fn.localSlotVregs.count(in.src2.vregId)) {
                            int stores = 0;
                            for (const auto& b2 : fn.blocks)
                                for (const auto& i2 : b2.insts)
                                    if ((i2.op == Op::STORE || i2.op == Op::STORE_ZP) && i2.src2.isVreg() &&
                                        i2.src2.vregId == in.src2.vregId) stores++;
                            if (stores == 1) asP.insert(in.src2.vregId);
                        }
                std::set<uint32_t> idx;   // what indexes a global byte array
                for (const auto& b : fn.blocks)
                    for (const auto& in : b.insts)
                        if (in.op == Op::ADDR_ELEM && in.src1.kind == OperandKind::GLOBAL && in.src2.isVreg() &&
                            in.args.size() == 1 && in.args[0].isImm() && in.args[0].immVal == 1)
                            idx.insert(in.src2.vregId);   // (a byte array's: what those passes take)
                for (const auto& b : fn.blocks)
                    for (const auto& in : b.insts)
                        if ((in.op == Op::CMP_LTU || in.op == Op::CMP_LEU || in.op == Op::CMP_LT || in.op == Op::CMP_LE) &&
                            in.src2.isVreg() && asP.count(in.src2.vregId) && in.src1.isVreg() && idx.count(in.src1.vregId))
                            any = true;
            }
            if (!calls || !any) continue;
            Function copy = fn;
            // named as a static function of this file would be (IRBuilder's
            // staticFunctionName: name__<file>): unique in the link, since
            // no static of this name is in this file (the name is f's own);
            // a bare tag such as __k would be another file k.c's statics'
            std::string tag = mod.sourceFile;
            size_t slash = tag.find_last_of("/\\");
            if (slash != std::string::npos) tag = tag.substr(slash + 1);
            size_t dot = tag.find('.');
            if (dot != std::string::npos) tag = tag.substr(0, dot);
            for (auto& c : tag) if (!isalnum((unsigned char)c)) c = '_';
            copy.name = name + "__" + (tag.empty() ? std::string("k") : tag);
            bool clash = false;
            for (const auto& g : mod.functions) if (g.name == copy.name) clash = true;
            if (clash) continue;
            copy.isStatic = true;
            for (auto& caller : mod.functions)
                for (auto& b : caller.blocks)
                    for (auto& in : b.insts)
                        if ((in.op == Op::CALL || in.op == Op::CALL_VOID) && in.src1.kind == OperandKind::GLOBAL &&
                            in.src1.name == name)
                            in.src1.name = copy.name;
            constArgCopies.insert(copy.name);
            trace("constarg", name, "a static copy " + copy.name + " for this file's calls (a constant parameter)");
            mod.functions.push_back(std::move(copy));
        }
    }
    // A parameter that is a shift's count, passed a constant by some calls
    // but not by all with one value (puff2's bits(s, need): bits(s, 1) for
    // every bit of a Huffman code, bits(s, 5) ... elsewhere): the calls
    // with its most frequent constant go to a static copy, which ConstArgs
    // gives the constant, its shifts by a variable count then by a
    // constant (one copy a function: the code is that much larger; #1345)
    {
        size_t n = mod.functions.size();
        auto fit = mod.functions.begin();
        for (size_t fi = 0; fi < n; fi++, ++fit) {
            Function& fn = *fit;
            if (fn.isWeak || fn.isMethod || fn.blocks.empty() || fn.isVariadic || fn.isInterrupt || fn.isNaked ||
                fn.isRegparm || fn.isFar || fn.noOptimize || fn.name == "_main" || addressTaken.count(fn.name) ||
                fn.paramTypes.empty() || !runOn(fn, "ConstArgClone"))
                continue;
            bool self = false;
            size_t insts = 0;
            for (const auto& b : fn.blocks)
                for (const auto& in : b.insts) {
                    insts++;
                    if ((in.op == Op::CALL || in.op == Op::CALL_VOID) && in.src1.kind == OperandKind::GLOBAL &&
                        in.src1.name == fn.name) self = true;
                    if (in.op == Op::ASM_INLINE) self = true;
                }
            if (self || insts > 400) continue;
            const std::string name = fn.name;
            const size_t np = fn.paramTypes.size();
            // the parameters a shift counts by (directly or through a
            // conversion or copy)
            std::set<uint32_t> shiftParams;
            for (size_t p = 0; p < np; p++) {
                std::set<uint32_t> from = {(uint32_t)p};
                // (a variable set from it alone: a byte parameter kept in its slot)
                std::set<uint32_t> slots;
                for (const auto& b : fn.blocks)
                    for (const auto& in : b.insts)
                        if (in.op == Op::STORE && in.src1.isVreg() && in.src1.vregId == p && in.src2.isVreg() &&
                            fn.localSlotVregs.count(in.src2.vregId)) {
                            int stores = 0;
                            for (const auto& b2 : fn.blocks)
                                for (const auto& i2 : b2.insts)
                                    if ((i2.op == Op::STORE || i2.op == Op::STORE_ZP) && i2.src2.isVreg() &&
                                        i2.src2.vregId == in.src2.vregId) stores++;
                            if (stores == 1) slots.insert(in.src2.vregId);
                        }
                for (int round = 0; round < 3; round++)
                    for (const auto& b : fn.blocks)
                        for (const auto& in : b.insts) {
                            if ((in.op == Op::SEXT || in.op == Op::ZEXT || in.op == Op::TRUNC || in.op == Op::COPY) &&
                                in.dest.isVreg() && in.src1.isVreg() && from.count(in.src1.vregId))
                                from.insert(in.dest.vregId);
                            if ((in.op == Op::DEREF || in.op == Op::LOAD) && in.dest.isVreg() && in.src1.isVreg() &&
                                slots.count(in.src1.vregId))
                                from.insert(in.dest.vregId);
                        }
                for (const auto& b : fn.blocks)
                    for (const auto& in : b.insts)
                        if ((in.op == Op::SHL || in.op == Op::SHR || in.op == Op::ASR || in.op == Op::LSL ||
                             in.op == Op::LSR) && in.src2.isVreg() && from.count(in.src2.vregId))
                            shiftParams.insert((uint32_t)p);
            }
            if (shiftParams.empty()) continue;
            // (an immediate, or a vreg set once from a constant, through
            // conversions and copies: take(1) for a byte is trunc(const 1))
            auto constArg = [&](const Function& caller, const Inst& in, size_t p, int64_t& v) {
                if (p >= in.args.size()) return false;
                Operand a = in.args[p];
                bool conv = false;   // (through a conversion: only a value it keeps, 0 .. 127)
                for (int depth = 0; depth < 4; depth++) {
                    if (a.isImm()) { v = a.immVal; return !conv || (v >= 0 && v <= 127); }
                    if (!a.isVreg() || caller.localSlotVregs.count(a.vregId)) return false;
                    int defs = 0;
                    const Inst* d = nullptr;
                    for (const auto& b2 : caller.blocks)
                        for (const auto& i2 : b2.insts)
                            if (i2.dest.isVreg() && i2.dest.vregId == a.vregId && i2.op != Op::BR_COND) { defs++; d = &i2; }
                    if (defs != 1) return false;
                    if (d->op == Op::CONST && d->src1.isImm()) { v = d->src1.immVal; return !conv || (v >= 0 && v <= 127); }
                    if (d->op != Op::TRUNC && d->op != Op::ZEXT && d->op != Op::SEXT && d->op != Op::COPY) return false;
                    if (d->op != Op::COPY) conv = true;
                    a = d->src1;
                }
                return false;
            };
            size_t bestP = 0;
            int64_t bestV = 0;
            int bestN = 0;
            for (uint32_t p : shiftParams) {
                std::map<int64_t, int> byVal;
                int calls = 0;
                for (const auto& caller : mod.functions)
                    for (const auto& b : caller.blocks)
                        for (const auto& in : b.insts)
                            if ((in.op == Op::CALL || in.op == Op::CALL_VOID) && in.src1.kind == OperandKind::GLOBAL &&
                                in.src1.name == name) {
                                calls++;
                                int64_t v;
                                if (constArg(caller, in, p, v)) byVal[v]++;
                            }
                // (all with one constant: ConstArgs' own, or ConstArgClone's)
                if (byVal.size() == 1 && byVal.begin()->second == calls) continue;
                for (const auto& [v, k] : byVal)
                    if (k > bestN) { bestN = k; bestV = v; bestP = p; }
            }
            if (!bestN) continue;
            std::string tag = mod.sourceFile;
            size_t slash = tag.find_last_of("/\\");
            if (slash != std::string::npos) tag = tag.substr(slash + 1);
            size_t dot = tag.find('.');
            if (dot != std::string::npos) tag = tag.substr(0, dot);
            for (auto& c : tag) if (!isalnum((unsigned char)c)) c = '_';
            Function copy = fn;
            copy.name = name + "__" + (tag.empty() ? std::string("k") : tag);
            bool clash = false;
            for (const auto& g : mod.functions) if (g.name == copy.name) clash = true;
            if (clash) continue;
            copy.isStatic = true;
            for (auto& caller : mod.functions)
                for (auto& b : caller.blocks)
                    for (auto& in : b.insts) {
                        int64_t v;
                        if ((in.op == Op::CALL || in.op == Op::CALL_VOID) && in.src1.kind == OperandKind::GLOBAL &&
                            in.src1.name == name && constArg(caller, in, bestP, v) && v == bestV)
                            in.src1.name = copy.name;
                    }
            constArgCopies.insert(copy.name);
            trace("constarg", name, "a static copy " + copy.name + " for the " + std::to_string(bestN) +
                  " calls whose shift count " + fn.paramNames[bestP] + " is " + std::to_string(bestV));
            mod.functions.push_back(std::move(copy));
        }
    }
    // a call's argument as a constant: kind 1 an integer, 2 a global's address
    struct K { int kind = 0; int64_t v = 0; std::string name; Type t = Type::VOID; };
    auto constArg = [](const Function& caller, const Operand& a) -> K {
        K k;
        if (a.isImm()) { k.kind = 1; k.v = a.immVal; k.t = a.type; return k; }
        if (a.kind == OperandKind::GLOBAL) { k.kind = 2; k.name = a.name; k.v = a.immVal; return k; }
        if (!a.isVreg() || caller.localSlotVregs.count(a.vregId) || caller.memoryVregs.count(a.vregId)) return k;
        const Inst* d = nullptr;
        int defs = 0;
        for (const auto& b : caller.blocks)
            for (const auto& in : b.insts)
                if (in.dest.isVreg() && in.dest.vregId == a.vregId && in.op != Op::BR_COND) { defs++; d = &in; }
        if (defs != 1 || !d) return k;
        if (d->op == Op::CONST && d->src1.isImm()) { k.kind = 1; k.v = d->src1.immVal; k.t = d->resultType; }
        else if (d->op == Op::ADDR_GLOBAL && d->src1.kind == OperandKind::GLOBAL) { k.kind = 2; k.name = d->src1.name; k.v = d->src1.immVal; }
        return k;
    };
    for (auto& fn : mod.functions) {
        if (!fn.isStatic || fn.isWeak || fn.isMethod || fn.blocks.empty() || fn.isVariadic || fn.isInterrupt ||
            fn.isNaked || fn.isRegparm || fn.isFar || fn.noOptimize || addressTaken.count(fn.name) ||
            !runOn(fn, "ConstArgs"))
            continue;
        const size_t np = fn.paramTypes.size();
        if (!np) continue;
        std::vector<K> same(np);
        std::vector<bool> ok(np, true);
        int calls = 0;
        for (const auto& caller : mod.functions)
            for (const auto& b : caller.blocks)
                for (const auto& in : b.insts) {
                    if ((in.op != Op::CALL && in.op != Op::CALL_VOID) || in.src1.kind != OperandKind::GLOBAL ||
                        in.src1.name != fn.name)
                        continue;
                    calls++;
                    for (size_t p = 0; p < np; p++) {
                        if (!ok[p]) continue;
                        if (p >= in.args.size()) { ok[p] = false; continue; }
                        K k = constArg(caller, in.args[p]);
                        if (!k.kind) { ok[p] = false; continue; }
                        if (calls == 1) same[p] = k;
                        else if (k.kind != same[p].kind || k.v != same[p].v || k.name != same[p].name) ok[p] = false;
                    }
                }
        if (!calls) continue;
        for (size_t p = 0; p < np; p++) {
            if (!ok[p]) continue;
            uint32_t pv = (uint32_t)p;   // (the parameters are %0 .. %n-1)
            // (a parameter is a slot: assigned by a store to it, checked below)
            if (fn.memoryVregs.count(pv) || fn.restrictVregs.count(pv)) continue;
            bool written = false;
            for (const auto& b : fn.blocks)
                for (const auto& in : b.insts) {
                    if (in.dest.isVreg() && in.dest.vregId == pv && in.op != Op::BR_COND) written = true;
                    if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.src2.isVreg() && in.src2.vregId == pv &&
                        fn.localSlotVregs.count(pv))
                        written = true;
                    if (in.op == Op::ADDR_LOCAL && in.src1.isVreg() && in.src1.vregId == pv) written = true;
                }
            if (written) continue;
            Type t = fn.paramTypes[p];
            uint32_t nv = fn.allocVreg();
            fn.vregTypes[nv] = t;
            Inst def;
            def.dest = Operand::vreg(nv, t);
            def.resultType = t;
            if (same[p].kind == 1) {
                def.op = Op::CONST;
                int64_t v = same[p].v;
                if (t == Type::I8) v &= 0xFF;
                else if (t == Type::I16 || t == Type::PTR) v &= 0xFFFF;
                def.src1 = Operand::imm(v, t);
            } else {
                def.op = Op::ADDR_GLOBAL;
                def.src1 = Operand::global(same[p].name);
                def.src1.immVal = same[p].v;
            }
            auto& entry = fn.blocks[0].insts;
            if (!entry.empty()) def.loc = entry.front().loc;
            for (auto& b : fn.blocks)
                for (auto& in : b.insts) {
                    for (Operand* o : {&in.src1, &in.src2, &in.dest})
                        if (o->isVreg() && o->vregId == pv && !(o == &in.dest && in.op != Op::STORE)) {
                            Type ot = o->type;
                            *o = Operand::vreg(nv, ot);
                        }
                    for (auto& a : in.args)
                        if (a.isVreg() && a.vregId == pv) a = Operand::vreg(nv, a.type);
                }
            entry.insert(entry.begin(), def);
            trace("constarg", fn.name, "parameter " + (p < fn.paramNames.size() ? fn.paramNames[p] : std::to_string(p)) +
                  ": " + (same[p].kind == 1 ? std::to_string(same[p].v) : "@" + same[p].name) + " in every call",
                  def.loc);
        }
    }
}

void optimizeParamNarrowing(Module& mod) {
    // (a nested function reaches its parent's parameters from its own frame)
    for (const auto& fn : mod.functions) if (fn.isNested || fn.staticLinkVreg != -1) return;
    std::set<std::string> addressTaken = addressTakenFunctions(mod);

    // Narrowing a function makes the arguments of its own calls zero-extended
    // values: again until nothing changes
    for (int round = 0; round < 8; round++) {
        bool changed = false;
        for (auto& fn : mod.functions) {
            if (!fn.isStatic || fn.blocks.empty() || fn.isVariadic || fn.isInterrupt || fn.isNaked ||
                fn.isRegparm || fn.isFar || addressTaken.count(fn.name) || !runOn(fn, "ParamNarrowing"))
                continue;
            const size_t np = fn.paramTypes.size();
            std::vector<int> want(np, 0);   // bytes every call's argument fits in (0: not narrowable)
            for (size_t p = 0; p < np; p++)
                if (fn.paramTypes[p] == Type::I16 || fn.paramTypes[p] == Type::I32) want[p] = 1;

            // the parameter is only read, in plain instructions
            for (const auto& blk : fn.blocks)
                for (const auto& in : blk.insts) {
                    if (in.op == Op::ASM_INLINE || in.op == Op::VA_START) std::fill(want.begin(), want.end(), 0);
                    auto kill = [&](const Operand& o) { if (o.isVreg() && o.vregId < np) want[o.vregId] = 0; };
                    kill(in.dest);
                    if (in.op == Op::STORE) kill(in.src2);
                    if (in.op == Op::ADDR_LOCAL || in.op == Op::ADDR_UPLEVEL || in.op == Op::DEREF ||
                        in.op == Op::BFINS || in.op == Op::PHI) { kill(in.src1); kill(in.src2); }
                    for (const auto& ph : in.phiIncoming) kill(ph.first);
                    // each use must cost nothing zero-extended: a byte use, or
                    // a 16-bit add/sub, and/xor or compare (which read the byte
                    // where it lives and 0 for the high byte)
                    for (size_t p = 0; p < np; p++) {
                        int n = 0;
                        for (const Operand* o : {&in.src1, &in.src2}) if (o->isVreg() && o->vregId == p) n++;
                        for (const auto& a : in.args) if (a.isVreg() && a.vregId == p) n += 2;
                        if (n == 0 || !want[p]) continue;
                        bool cheap = false;
                        if (n == 1 && fn.paramTypes[p] == Type::I16 && in.args.empty()) switch (in.op) {
                            case Op::TRUNC:
                                cheap = in.resultType == Type::I8; break;
                            case Op::ADD: case Op::SUB: case Op::AND: case Op::XOR:
                                cheap = in.resultType == Type::I16 || in.resultType == Type::PTR; break;
                            case Op::CMP_EQ: case Op::CMP_NE: case Op::CMP_LT: case Op::CMP_GE:
                            case Op::CMP_LTU: case Op::CMP_LEU: case Op::CMP_GTU: case Op::CMP_GEU:
                                cheap = true; break;
                            default: break;
                        }
                        if (!cheap) want[p] = 0;
                    }
                }
            for (size_t p = 0; p < np; p++)
                if (fn.memoryVregs.count(p) || fn.registerVregs.count(p) || fn.registerXVregs.count(p) ||
                    fn.registerYVregs.count(p) || fn.registerZVregs.count(p) || fn.retAddrSlot == (int)p)
                    want[p] = 0;
            if (std::none_of(want.begin(), want.end(), [](int w) { return w != 0; })) continue;

            // every call passes a value that fits
            int calls = 0;
            for (const auto& caller : mod.functions) {
                std::map<uint32_t, const Inst*> defs;   // single definitions (nullptr: several)
                for (const auto& blk : caller.blocks)
                    for (const auto& in : blk.insts)
                        if (in.dest.isVreg()) {
                            auto [it, fresh] = defs.emplace(in.dest.vregId, &in);
                            if (!fresh) it->second = nullptr;
                        }
                for (uint32_t s : caller.localSlotVregs) defs[s] = nullptr;
                for (uint32_t p = 0; p < caller.paramTypes.size(); p++) defs[p] = nullptr;
                for (const auto& blk : caller.blocks)
                    for (const auto& in : blk.insts) {
                        if (!(in.op == Op::CALL || in.op == Op::CALL_VOID) || in.src1.kind != OperandKind::GLOBAL ||
                            in.src1.name != fn.name)
                            continue;
                        calls++;
                        if (in.args.size() != np) { std::fill(want.begin(), want.end(), 0); continue; }
                        for (size_t p = 0; p < np; p++) {
                            if (!want[p]) continue;
                            int b = fitBytes(in.args[p], defs);
                            if (b == 0 || b >= typeSize(fn.paramTypes[p])) want[p] = 0;
                            else want[p] = std::max(want[p], b);
                        }
                    }
            }
            if (calls == 0) continue;

            for (uint32_t p = 0; p < np; p++) {
                if (!want[p]) continue;
                Type wide = fn.paramTypes[p];
                Type narrow = want[p] == 1 ? Type::I8 : Type::I16;
                std::string pName = p < fn.paramNames.size() && !fn.paramNames[p].empty() ? fn.paramNames[p] : std::to_string(p);
                trace("param", fn.name, "parameter " + pName + " narrowed to " + (narrow == Type::I8 ? "i8" : "i16") +
                      " (every call passes a value that fits)");

                // the function: each use reads the zero-extended parameter
                fn.paramTypes[p] = narrow;
                fn.vregTypes[p] = narrow;
                if (fn.vregSizes.count(p)) fn.vregSizes[p] = typeSize(narrow);
                for (auto& blk : fn.blocks)
                    for (size_t i = 0; i < blk.insts.size(); i++) {
                        std::vector<Operand*> ops;
                        Inst& in = blk.insts[i];
                        for (Operand* o : {&in.src1, &in.src2}) if (o->isVreg() && o->vregId == p) ops.push_back(o);
                        for (auto& a : in.args) if (a.isVreg() && a.vregId == p) ops.push_back(&a);
                        if (ops.empty()) continue;
                        uint32_t t = fn.allocVreg();
                        fn.vregTypes[t] = wide;
                        for (Operand* o : ops) *o = Operand::vreg(t, wide);
                        Inst ext;
                        ext.op = Op::ZEXT;
                        ext.resultType = wide;
                        ext.dest = Operand::vreg(t, wide);
                        ext.src1 = Operand::vreg(p, narrow);
                        ext.loc = in.loc;
                        blk.insts.insert(blk.insts.begin() + i, ext);
                        i++;
                    }

                // the calls: the argument truncated to the parameter's type (a
                // constant: the constant of that type)
                for (auto& caller : mod.functions) {
                    std::map<uint32_t, int64_t> consts;   // single CONST definitions
                    std::map<uint32_t, int> ndefs;
                    for (const auto& blk : caller.blocks)
                        for (const auto& in : blk.insts)
                            if (in.dest.isVreg()) {
                                ndefs[in.dest.vregId]++;
                                if (in.op == Op::CONST) consts[in.dest.vregId] = in.src1.immVal;
                            }
                    for (auto& blk : caller.blocks)
                        for (size_t i = 0; i < blk.insts.size(); i++) {
                            Inst& in = blk.insts[i];
                            if (!(in.op == Op::CALL || in.op == Op::CALL_VOID) || in.src1.kind != OperandKind::GLOBAL ||
                                in.src1.name != fn.name)
                                continue;
                            Operand arg = in.args[p];
                            if (arg.isVreg() && consts.count(arg.vregId) && ndefs[arg.vregId] == 1 &&
                                !caller.localSlotVregs.count(arg.vregId) && arg.vregId >= caller.paramTypes.size())
                                arg = Operand::imm(consts[arg.vregId], wide);
                            uint32_t t = caller.allocVreg();
                            caller.vregTypes[t] = narrow;
                            Inst cv;
                            cv.dest = Operand::vreg(t, narrow);
                            cv.resultType = narrow;
                            cv.loc = in.loc;
                            if (arg.isImm()) {
                                cv.op = Op::CONST;
                                cv.src1 = Operand::imm(arg.immVal, narrow);
                            } else {
                                cv.op = Op::TRUNC;
                                cv.src1 = arg;
                                cv.src1.type = wide;
                            }
                            in.args[p] = Operand::vreg(t, narrow);
                            blk.insts.insert(blk.insts.begin() + i, cv);
                            i++;
                        }
                }
                changed = true;
            }
        }
        if (!changed) break;
    }
}

// ============================================================================
// Strength Reduction
// A commutative operation (+ * & | ^) with a constant first operand and a
// non-constant second one gets its operands swapped, so the simplifications
// that look at the second operand see 0 ^ x, 1 * x, 4 * x as x ^ 0 ...
static void constantSecond(Inst& inst, const std::map<uint32_t, int64_t>& constVals) {
    switch (inst.op) {
        case Op::ADD: case Op::MUL: case Op::MUL_U: case Op::AND: case Op::OR: case Op::XOR: break;
        default: return;
    }
    auto isConst = [&](const Operand& o) {
        return o.isImm() || (o.isVreg() && constVals.count(o.vregId));
    };
    if (isConst(inst.src1) && !isConst(inst.src2) && inst.src2.kind != OperandKind::NONE)
        std::swap(inst.src1, inst.src2);
}

// ============================================================================

void optimizeStrengthReduction(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "StrengthReduction")) continue;
        // Build constant value map: vreg → immediate value
        // (for looking up CONST operands of MUL/DIV/MOD)
        std::map<uint32_t, int64_t> constVals = singleDefConsts(fn);

        // A byte's top bit times a constant (#1338: AES's xtime,
        // ((x >> 7) & 1) * 0x1b): b = x >> 7 is 0 or 1, so b * K is the
        // sign mask and K: b = x >>a 7 (0 or $FF), (b & 1) * K = b & K. In
        // place, when each step's result has that one use: no multiply.
        {
            std::map<uint32_t, int> nDef, nUse;
            std::map<uint32_t, Inst*> defAt;
            for (auto& blk : fn.blocks)
                for (auto& in : blk.insts) {
                    if (in.dest.isVreg() && in.op != Op::STORE) { nDef[in.dest.vregId]++; defAt[in.dest.vregId] = &in; }
                    for (const Operand* o : {&in.src1, &in.src2}) if (o->isVreg()) nUse[o->vregId]++;
                    for (const auto& a : in.args) if (a.isVreg()) nUse[a.vregId]++;
                    for (const auto& ph : in.phiIncoming) if (ph.first.isVreg()) nUse[ph.first.vregId] += 2;
                }
            auto temp = [&](const Operand& o) {
                return o.isVreg() && o.vregId >= fn.paramTypes.size() && nDef[o.vregId] == 1 && nUse[o.vregId] == 1 &&
                       !fn.localSlotVregs.count(o.vregId) && !fn.memoryVregs.count(o.vregId) && defAt.count(o.vregId);
            };
            auto constOf = [&](const Operand& o, int64_t& v) {
                if (o.isImm()) { v = o.immVal; return true; }
                auto it = o.isVreg() ? constVals.find(o.vregId) : constVals.end();
                if (it == constVals.end()) return false;
                v = it->second;
                return true;
            };
            for (auto& blk : fn.blocks)
                for (auto& in : blk.insts) {
                    if ((in.op != Op::MUL && in.op != Op::MUL_U) || in.resultType != Type::I8 || !in.dest.isVreg()) continue;
                    int64_t k = 0;
                    Operand b;
                    if (constOf(in.src2, k)) b = in.src1;
                    else if (constOf(in.src1, k)) b = in.src2;
                    else continue;
                    if (!temp(b)) continue;
                    Inst* bd = defAt[b.vregId];
                    Inst* andI = nullptr;
                    int64_t one = 0;
                    if (bd->op == Op::AND && bd->resultType == Type::I8 && constOf(bd->src2, one) && one == 1 && temp(bd->src1)) {
                        andI = bd;
                        bd = defAt[bd->src1.vregId];
                    }
                    if (bd->op != Op::SHR || bd->resultType != Type::I8 || !bd->src2.isImm() || bd->src2.immVal != 7 ||
                        (bd->src1.isVreg() && bd->src1.type != Type::I8 && bd->src1.type != Type::VOID && bd->src1.type != Type::I_N))
                        continue;
                    trace("strength", fn.name, "v" + std::to_string(in.dest.vregId) + " = (x >> 7) * " + std::to_string(k) +
                          " → (x >>a 7) & " + std::to_string(k), in.loc);
                    bd->op = Op::ASR;                         // 0 or $FF
                    if (andI) {
                        andI->src2 = Operand::imm(k & 0xFF, Type::I8);
                        in.op = Op::COPY;
                        in.src1 = andI->dest;
                        in.src2 = Operand::none();
                    } else {
                        in.op = Op::AND;
                        in.src1 = b;
                        in.src2 = Operand::imm(k & 0xFF, Type::I8);
                    }
                }
        }

        // Signed x / 2^k and x % 2^k (C rounds toward zero): a negative x
        // gets the bias 2^k - 1 first, taken from its sign by an arithmetic
        // shift:  b = (x >>a (w-1)) & (2^k - 1);  x / 2^k = (x + b) >>a k;
        // x % 2^k = x - ((x + b) & -2^k). No call of the division routine.
        for (auto& block : fn.blocks) {
            std::vector<Inst> out;
            out.reserve(block.insts.size());
            for (auto& inst : block.insts) {
                int64_t val = 0;
                bool cand = (inst.op == Op::DIV || inst.op == Op::MOD) && inst.src2.isVreg() &&
                            (inst.resultType == Type::I16 || inst.resultType == Type::I32) && inst.dest.isVreg();
                if (cand) {
                    auto it = constVals.find(inst.src2.vregId);
                    cand = it != constVals.end();
                    if (cand) val = it->second;
                }
                int w = inst.resultType == Type::I32 ? 32 : 16;
                int k = 0;
                if (cand && val >= 2 && (val & (val - 1)) == 0) {
                    while ((int64_t(1) << k) < val) k++;
                    cand = k < w - 1;
                } else cand = false;
                if (!cand) { out.push_back(inst); continue; }
                Type t = inst.resultType;
                int64_t mask = val - 1;
                auto mk = [&](Op op, const Operand& a, const Operand& b) {
                    Inst n;
                    n.op = op;
                    n.resultType = t;
                    n.dest = Operand::vreg(fn.allocVreg(), t);
                    fn.vregTypes[n.dest.vregId] = t;
                    n.src1 = a;
                    n.src2 = b;
                    n.loc = inst.loc;
                    out.push_back(n);
                    return n.dest;
                };
                Operand x = inst.src1;
                Operand sgn = mk(Op::ASR, x, Operand::imm(w - 1, Type::I8));
                Operand bias = mk(Op::AND, sgn, Operand::imm(mask, t));
                Operand xb = mk(Op::ADD, x, bias);
                Inst fin = inst;
                if (inst.op == Op::DIV) {
                    trace("strength", fn.name, "v" + std::to_string(inst.dest.vregId) + " = DIV /" +
                          std::to_string(val) + " → bias, ASR " + std::to_string(k), inst.loc);
                    fin.op = Op::ASR;
                    fin.src1 = xb;
                    fin.src2 = Operand::imm(k, Type::I8);
                } else {
                    trace("strength", fn.name, "v" + std::to_string(inst.dest.vregId) + " = MOD %" +
                          std::to_string(val) + " → x - ((x + bias) & -" + std::to_string(val) + ")", inst.loc);
                    int64_t hiMask = (w == 32 ? 0xFFFFFFFFLL : 0xFFFFLL) & ~mask;
                    Operand down = mk(Op::AND, xb, Operand::imm(hiMask, t));
                    fin.op = Op::SUB;
                    fin.src1 = x;
                    fin.src2 = down;
                }
                out.push_back(fin);
            }
            block.insts = std::move(out);
        }

        // Rewrite instructions
        for (auto& block : fn.blocks) {
            for (auto& inst : block.insts) {
                // x / x → 1, x % x → 0 (when both operands are the same vreg)
                if (inst.src1.isVreg() && inst.src2.isVreg() &&
                    inst.src1.vregId == inst.src2.vregId) {
                    if (inst.op == Op::DIV || inst.op == Op::DIV_U) {
                        trace("strength", fn.name, "v" + std::to_string(inst.dest.vregId) + " = v/v → 1", inst.loc);
                        inst.op = Op::CONST;
                        inst.src1 = Operand::imm(1, inst.resultType);
                        inst.src2 = Operand::none();
                        continue;
                    }
                    if (inst.op == Op::MOD || inst.op == Op::MOD_U) {
                        trace("strength", fn.name, "v" + std::to_string(inst.dest.vregId) + " = v%v → 0", inst.loc);
                        inst.op = Op::CONST;
                        inst.src1 = Operand::imm(0, inst.resultType);
                        inst.src2 = Operand::none();
                        continue;
                    }
                }

                // A constant first operand of a commutative op goes second
                constantSecond(inst, constVals);

                // Only handle ops whose src2 is a constant (immediate, or a vreg
                // with one constant definition)
                int64_t val;
                if (inst.src2.isImm()) {
                    val = inst.src2.immVal;
                } else {
                    if (!inst.src2.isVreg()) continue;
                    auto it = constVals.find(inst.src2.vregId);
                    if (it == constVals.end()) continue;
                    val = it->second;
                }

                auto vd = [&]() { return "v" + std::to_string(inst.dest.vregId); };
                switch (inst.op) {
                    case Op::MUL:
                    case Op::MUL_U: {
                        if (val == 0) {
                            trace("strength", fn.name, vd() + " = MUL *0 → CONST 0", inst.loc);
                            inst.op = Op::CONST;
                            inst.src1 = Operand::imm(0, inst.resultType);
                            inst.src2 = Operand::none();
                        } else if (val == 1) {
                            trace("strength", fn.name, vd() + " = MUL *1 → COPY", inst.loc);
                            inst.op = Op::COPY;
                            inst.src2 = Operand::none();
                        } else if (val > 0 && (val & (val - 1)) == 0) {
                            int shift = 0;
                            int64_t v = val;
                            while (v > 1) { v >>= 1; shift++; }
                            trace("strength", fn.name, vd() + " = MUL *" + std::to_string(val) + " → SHL " + std::to_string(shift), inst.loc);
                            inst.op = Op::SHL;
                            inst.src2 = Operand::imm(shift, inst.resultType);
                        }
                        break;
                    }
                    case Op::DIV:
                    case Op::DIV_U: {
                        if (val == 1) {
                            trace("strength", fn.name, vd() + " = DIV /1 → COPY", inst.loc);
                            inst.op = Op::COPY;
                            inst.src2 = Operand::none();
                        } else if (inst.op == Op::DIV_U && val > 0 && (val & (val - 1)) == 0) {
                            int shift = 0;
                            int64_t v = val;
                            while (v > 1) { v >>= 1; shift++; }
                            trace("strength", fn.name, vd() + " = DIV_U /" + std::to_string(val) + " → SHR " + std::to_string(shift), inst.loc);
                            inst.op = Op::SHR;
                            inst.src2 = Operand::imm(shift, inst.resultType);
                        }
                        break;
                    }
                    case Op::MOD:
                    case Op::MOD_U: {
                        if (val == 1) {
                            trace("strength", fn.name, vd() + " = MOD %1 → CONST 0", inst.loc);
                            inst.op = Op::CONST;
                            inst.src1 = Operand::imm(0, inst.resultType);
                            inst.src2 = Operand::none();
                        } else if (inst.op == Op::MOD_U && val > 0 && (val & (val - 1)) == 0) {
                            trace("strength", fn.name, vd() + " = MOD_U %" + std::to_string(val) + " → AND " + std::to_string(val - 1), inst.loc);
                            inst.op = Op::AND;
                            inst.src2 = Operand::imm(val - 1, inst.resultType);
                        }
                        break;
                    }
                    default:
                        break;
                }
            }
        }
    }
}

// ============================================================================
// Algebraic Simplification
// ============================================================================


// A long built from bytes, t = zext(b3) << 24 | zext(b2) << 16 | zext(b1)
// << 8 | zext(b0) (any of them left out: 0), stored in a local and read
// back in the same block as (u8)t and (u8)(t >> 8k): each read the byte
// itself (t_stop's CIA timer bytes, ~al ...: no long put together and
// taken apart again). The byte values single definitions, not variables;
// the store and the ORs are left to the passes that drop unread code
static void forwardBuiltLongBytes(Function& fn) {
    std::set<uint32_t> forwarded;
    std::map<uint32_t, int> defs;
    std::map<uint32_t, const Inst*> def1;
    for (const auto& b : fn.blocks)
        for (const auto& i : b.insts) if (i.dest.isVreg()) { defs[i.dest.vregId]++; def1[i.dest.vregId] = &i; }
    auto single = [&](uint32_t v) -> const Inst* {
        if (defs[v] != 1 || fn.localSlotVregs.count(v) || fn.memoryVregs.count(v)) return nullptr;
        return def1[v];
    };
    // the bytes of an OR tree: position (0-3) -> an i8 vreg
    std::function<bool(const Operand&, std::map<int, uint32_t>&, int)> bytesOf =
        [&](const Operand& o, std::map<int, uint32_t>& out, int depth) -> bool {
        if (!o.isVreg() || depth > 8) return false;
        const Inst* d = single(o.vregId);
        if (!d || d->resultType != Type::I32) return false;
        if (d->op == Op::OR) return bytesOf(d->src1, out, depth + 1) && bytesOf(d->src2, out, depth + 1);
        int pos = 0;
        const Inst* z = d;
        if (d->op == Op::SHL || d->op == Op::LSL) {
            if (!d->src2.isImm() || d->src2.immVal % 8 || d->src2.immVal < 8 || d->src2.immVal > 24) return false;
            pos = (int)d->src2.immVal / 8;
            if (!d->src1.isVreg() || !(z = single(d->src1.vregId))) return false;
        }
        if (z->op != Op::ZEXT || !z->src1.isVreg() || z->src1.type != Type::I8) return false;
        uint32_t b = z->src1.vregId;
        if (!single(b) || out.count(pos)) return false;
        out[pos] = b;
        return true;
    };
    for (auto& blk : fn.blocks) {
        auto& insts = blk.insts;
        for (size_t s = 0; s < insts.size(); s++) {
            const Inst& st = insts[s];
            if (st.op != Op::STORE || !st.args.empty() || st.resultType != Type::I32 || !st.src2.isVreg()) continue;
            uint32_t t = st.src2.vregId;
            if (!fn.localSlotVregs.count(t) || fn.memoryVregs.count(t) || fn.volatileVregs.count(t)) continue;
            std::map<int, uint32_t> bytes;
            if (!bytesOf(st.src1, bytes, 0)) continue;
            std::map<uint32_t, int> shrOf;   // vreg = t >> 8k: k
            for (size_t k = s + 1; k < insts.size(); k++) {
                Inst& i = insts[k];
                if (i.op == Op::CALL || i.op == Op::CALL_VOID || i.op == Op::CALL_INDIRECT || i.op == Op::ASM_INLINE) break;
                if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg() && i.src2.vregId == t) break;
                if (i.dest.isVreg() && i.dest.vregId == t) break;
                if ((i.op == Op::SHR || i.op == Op::LSR) && i.src1.isVreg() && i.src1.vregId == t && i.src2.isImm() &&
                    i.src2.immVal % 8 == 0 && i.src2.immVal >= 8 && i.src2.immVal <= 24 && i.dest.isVreg() &&
                    single(i.dest.vregId))
                    shrOf[i.dest.vregId] = (int)i.src2.immVal / 8;
                if (i.op != Op::TRUNC || i.resultType != Type::I8 || !i.src1.isVreg()) continue;
                int pos = -1;
                if (i.src1.vregId == t) pos = 0;
                else if (shrOf.count(i.src1.vregId)) pos = shrOf[i.src1.vregId];
                if (pos < 0) continue;
                trace("longbytes", fn.name, blk.label + ": byte " + std::to_string(pos) + " of %" + std::to_string(t), i.loc);
                Operand src = bytes.count(pos) ? Operand::vreg(bytes[pos], Type::I8) : Operand::imm(0, Type::I8);
                i.op = bytes.count(pos) ? Op::COPY : Op::CONST;
                i.src1 = src;
                i.src2 = Operand();
                forwarded.insert(t);
            }
        }
    }
    if (forwarded.empty()) return;
    auto dce = [&]() {
    for (bool changed = true; changed;) {
        changed = false;
        std::map<uint32_t, int> uses;
        for (const auto& b : fn.blocks)
            for (const auto& i : b.insts) {
                for (const Operand* o : {&i.src1, &i.src2}) if (o->isVreg()) uses[o->vregId]++;
                for (const auto& a : i.args) if (a.isVreg()) uses[a.vregId]++;
                if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.dest.isVreg()) uses[i.dest.vregId]++;
            }
        for (auto& b : fn.blocks)
            for (auto& i : b.insts) {
                bool pure = i.op == Op::OR || i.op == Op::SHL || i.op == Op::LSL || i.op == Op::ZEXT || i.op == Op::SHR ||
                            i.op == Op::LSR;
                if (!pure || !i.dest.isVreg() || uses[i.dest.vregId] || defs[i.dest.vregId] != 1 ||
                    fn.localSlotVregs.count(i.dest.vregId) || fn.memoryVregs.count(i.dest.vregId) ||
                    fn.volatileVregs.count(i.dest.vregId)) continue;
                Type ty = i.resultType;
                i = Inst();
                i.op = Op::NOP;
                i.resultType = ty;
                changed = true;
            }
    }
    };
    dce();
    // a local now never read: its stores and what only they read go
    for (uint32_t t : forwarded) {
        bool read = false;
        for (const auto& b : fn.blocks)
            for (const auto& i : b.insts) {
                if (i.src1.isVreg() && i.src1.vregId == t) read = true;
                if (i.src2.isVreg() && i.src2.vregId == t && !((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.args.empty())) read = true;
                if (i.dest.isVreg() && i.dest.vregId == t) read = true;
                for (const auto& a : i.args) if (a.isVreg() && a.vregId == t) read = true;
            }
        if (read) continue;
        for (auto& b : fn.blocks)
            for (auto& i : b.insts)
                if (i.op == Op::STORE && i.src2.isVreg() && i.src2.vregId == t) {
                    trace("longbytes", fn.name, "%" + std::to_string(t) + " never read: its store dropped", i.loc);
                    i = Inst();
                    i.op = Op::NOP;
                }
    }
    dce();
}

// A byte value computed early and stored once later in its block (t_stop's
// ~al ... ~bh, each to a temporary and back): computed just before the
// store (lda al / eor #$ff / sta), where nothing between writes what it reads
static void sinkByteValues(Function& fn) {
    std::map<uint32_t, int> defs1;
    for (const auto& b : fn.blocks)
        for (const auto& i : b.insts) if (i.dest.isVreg()) defs1[i.dest.vregId]++;
    for (auto& blk : fn.blocks) {
        auto& insts = blk.insts;
        for (size_t d = 0; d < insts.size(); d++) {
            Inst& di = insts[d];
            if (!di.dest.isVreg() || di.resultType != Type::I8 || defs1[di.dest.vregId] != 1 ||
                fn.localSlotVregs.count(di.dest.vregId) || fn.memoryVregs.count(di.dest.vregId)) continue;
            if (di.op != Op::NOT && di.op != Op::XOR && di.op != Op::AND && di.op != Op::OR && di.op != Op::ADD &&
                di.op != Op::SUB) continue;
            uint32_t v = di.dest.vregId;
            auto readsOK = [&](const Operand& o) {
                return !o.isVreg() || (!fn.memoryVregs.count(o.vregId) && !fn.volatileVregs.count(o.vregId));
            };
            if (!readsOK(di.src1) || !readsOK(di.src2)) continue;
            size_t use = SIZE_MAX, n = 0;
            for (const auto& b : fn.blocks)
                for (size_t k = 0; k < b.insts.size(); k++) {
                    const auto& i = b.insts[k];
                    int c = (i.src1.isVreg() && i.src1.vregId == v) + (i.src2.isVreg() && i.src2.vregId == v);
                    for (const auto& a : i.args) c += a.isVreg() && a.vregId == v;
                    if (c) { n += c; if (&b == &blk && k > d) use = k; }
                }
            if (n != 1 || use == SIZE_MAX || use == d + 1) continue;
            if (insts[use].op != Op::STORE || !insts[use].src1.isVreg() || insts[use].src1.vregId != v) continue;
            bool ok = true;
            for (size_t k = d + 1; k < use && ok; k++) {
                const auto& i = insts[k];
                if (i.op == Op::CALL || i.op == Op::CALL_VOID || i.op == Op::CALL_INDIRECT || i.op == Op::ASM_INLINE ||
                    i.op == Op::STORE_ZP) ok = false;
                for (const Operand* o : {&di.src1, &di.src2}) {
                    if (!o->isVreg()) continue;
                    if (i.dest.isVreg() && i.dest.vregId == o->vregId) ok = false;
                    if (i.op == Op::STORE && i.src2.isVreg() && i.src2.vregId == o->vregId) ok = false;
                }
            }
            if (!ok) continue;
            Inst moved = di;
            insts.insert(insts.begin() + use, moved);
            insts.erase(insts.begin() + d);
            d--;
        }
    }
}

// IncrementSink (#1353): t = copy x; x = t + c; ... t's uses: the update
// of x moved after t's last use in the block, when nothing between mentions
// x. t and x then never live together and the register allocator gives
// them one location (a post-increment whose old value is read after it:
// puff2's s->incnt++ indexing the input with the old count).
// A byte or int operation's second operand a constant defined once (#1345):
// the immediate itself, the constant's own instruction then dead -- not
// loaded into A/X and stored for nothing (puff2's val & 1, whose mask the
// passes fold to a constant only late)
static void constOperandsToImm(Function& fn) {
    std::map<uint32_t, int> defs;
    for (const auto& b : fn.blocks)
        for (const auto& i : b.insts) {
            if (i.dest.isVreg()) defs[i.dest.vregId]++;
            if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg()) defs[i.src2.vregId] += 2;
        }
    std::map<uint32_t, int64_t> k1;
    for (const auto& b : fn.blocks)
        for (const auto& i : b.insts)
            if (i.op == Op::CONST && i.dest.isVreg() && i.src1.isImm() && defs[i.dest.vregId] == 1 &&
                !fn.localSlotVregs.count(i.dest.vregId) && !fn.memoryVregs.count(i.dest.vregId))
                k1[i.dest.vregId] = i.src1.immVal;
    for (auto& block : fn.blocks)
        for (auto& inst : block.insts) {
            if (!(inst.op == Op::AND || inst.op == Op::OR || inst.op == Op::XOR || inst.op == Op::ADD || inst.op == Op::SUB))
                continue;
            if (inst.resultType != Type::I8 && inst.resultType != Type::I16) continue;
            if (!inst.src2.isVreg() || !inst.src1.isVreg()) continue;
            auto cv = k1.find(inst.src2.vregId);
            if (cv == k1.end()) continue;
            inst.src2 = Operand::imm(cv->second & (inst.resultType == Type::I8 ? 0xFF : 0xFFFF), inst.resultType);
        }
}

// ============================================================================
// Exit peeling (#1345)
// ============================================================================
// A while loop whose header only tests (copies, constants, a compare and the
// branch), entered from a block that stores a value X into a local V the
// exit reads: the "not entered" way gets its own test and its own copy of
// the exit block, where V is X (so later folds see what V holds), and the
// store moves to the way into the loop. puff2's bits(s, 1): val = bitbuf;
// while (bitcnt < need) ...; bitbuf = val >> need; return val & 1 -- the
// refill loop runs one bit in 8, the others now shift bitbuf itself rather
// than a long made from it. The exit block is copied (at most 48
// instructions); not in functions with asm, a computed goto or setjmp.
void optimizeExitPeel(Module& mod) {
    auto isTerm = [](Op op) {
        return op == Op::BR || op == Op::BR_COND || op == Op::BR_INDIRECT || op == Op::SWITCH ||
               op == Op::RET || op == Op::RET_VOID;
    };
    auto mentions = [](const Inst& in, uint32_t v) {
        auto is = [v](const Operand& o) { return o.isVreg() && o.vregId == v; };
        if (is(in.dest) || is(in.src1) || is(in.src2)) return true;
        for (const auto& a : in.args) if (is(a)) return true;
        for (const auto& ph : in.phiIncoming) if (is(ph.first)) return true;
        return false;
    };
    auto isCmp = [](Op op) {
        return op == Op::CMP_EQ || op == Op::CMP_NE || op == Op::CMP_LT || op == Op::CMP_LE || op == Op::CMP_GT ||
               op == Op::CMP_GE || op == Op::CMP_LTU || op == Op::CMP_LEU || op == Op::CMP_GTU || op == Op::CMP_GEU;
    };
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "ExitPeel")) continue;
        if (!fn.addressTakenLabels.empty() || fn.isNested || fn.staticLinkVreg != -1) continue;
        bool bad = false;
        std::set<uint32_t> exposed(fn.memoryVregs.begin(), fn.memoryVregs.end());
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts) {
                if (in.op == Op::ASM_INLINE || in.op == Op::BR_INDIRECT || in.op == Op::ADDR_UPLEVEL ||
                    in.op == Op::ADDR_LABEL || in.op == Op::PHI || in.op == Op::SWITCH)
                    bad = true;
                if ((in.op == Op::CALL || in.op == Op::CALL_VOID) && in.src1.name.find("setjmp") != std::string::npos)
                    bad = true;
                if (in.op == Op::ADDR_LOCAL && in.src1.isVreg()) exposed.insert(in.src1.vregId);
            }
        if (bad) continue;
        for (int round = 0; round < 4; round++) {
            const size_t nb = fn.blocks.size();
            std::map<std::string, size_t> labelIdx;
            for (size_t b = 0; b < nb; b++) labelIdx[fn.blocks[b].label] = b;
            std::vector<std::set<size_t>> pred(nb), succ(nb);
            for (size_t b = 0; b < nb; b++) {
                const auto& insts = fn.blocks[b].insts;
                for (const auto& in : insts)
                    if (in.op == Op::BR || in.op == Op::BR_COND)
                        for (const Operand* o : {&in.dest, &in.src1, &in.src2})
                            if (o->kind == OperandKind::LABEL) {
                                auto it = labelIdx.find(o->name);
                                if (it != labelIdx.end()) { succ[b].insert(it->second); pred[it->second].insert(b); }
                            }
                bool falls = insts.empty() || !isTerm(insts.back().op);
                if (falls && b + 1 < nb) { succ[b].insert(b + 1); pred[b + 1].insert(b); }
            }
            // each vreg's definitions, and the blocks that mention it
            std::map<uint32_t, int> nDefs;
            std::map<uint32_t, std::set<size_t>> where;
            for (size_t b = 0; b < nb; b++)
                for (const auto& in : fn.blocks[b].insts) {
                    if (in.dest.isVreg()) nDefs[in.dest.vregId]++;
                    for (const Operand* o : {&in.dest, &in.src1, &in.src2}) if (o->isVreg()) where[o->vregId].insert(b);
                    for (const auto& a : in.args) if (a.isVreg()) where[a.vregId].insert(b);
                }
            bool did = false;
            for (size_t h = 1; h < nb && !did; h++) {
                const Block& H = fn.blocks[h];
                if (H.insts.empty() || H.insts.back().op != Op::BR_COND) continue;
                bool testOnly = true;
                for (size_t i = 0; i + 1 < H.insts.size(); i++) {
                    Op op = H.insts[i].op;
                    if (!(op == Op::NOP || op == Op::MARK || op == Op::COPY || op == Op::CONST || isCmp(op))) testOnly = false;
                }
                if (!testOnly) continue;
                // one way in from before it, the others back from the loop
                std::vector<size_t> in, back;
                for (size_t q : pred[h]) (q < h ? in : back).push_back(q);
                if (in.size() != 1 || back.empty()) continue;
                size_t P = in[0];
                // the natural loop: H and what reaches a branch back without H
                std::set<size_t> loop = {h};
                std::vector<size_t> work(back.begin(), back.end());
                while (!work.empty()) {
                    size_t x = work.back(); work.pop_back();
                    if (!loop.insert(x).second) continue;
                    for (size_t q : pred[x]) if (!loop.count(q)) work.push_back(q);
                }
                if (loop.count(P)) continue;
                const Inst& bc = H.insts.back();
                if (bc.dest.kind != OperandKind::LABEL || bc.src2.kind != OperandKind::LABEL) continue;
                auto ti = labelIdx.find(bc.dest.name), fi = labelIdx.find(bc.src2.name);
                if (ti == labelIdx.end() || fi == labelIdx.end()) continue;
                bool exitOnFalse = loop.count(ti->second) && !loop.count(fi->second);
                bool exitOnTrue = loop.count(fi->second) && !loop.count(ti->second);
                if (exitOnFalse == exitOnTrue) continue;
                size_t E = exitOnFalse ? fi->second : ti->second;
                if (pred[E].size() != 1 || E == h) continue;
                size_t nE = 0;
                for (const auto& x : fn.blocks[E].insts) if (x.op != Op::NOP && x.op != Op::MARK) nE++;
                if (nE > 48) continue;
                // the store: in P, or in the block before P's plain branches
                size_t Q = P;
                auto plain = [&](size_t b) {
                    for (const auto& x : fn.blocks[b].insts)
                        if (x.op != Op::NOP && x.op != Op::MARK && x.op != Op::BR) return false;
                    return true;
                };
                while (plain(Q) && pred[Q].size() == 1 && *pred[Q].begin() < Q && succ[*pred[Q].begin()].size() == 1)
                    Q = *pred[Q].begin();
                const auto& qi = fn.blocks[Q].insts;
                int si = -1;
                for (int i = (int)qi.size() - 1; i >= 0; i--) {
                    const Inst& x = qi[i];
                    if (x.op == Op::STORE && x.src2.isVreg() && fn.localSlotVregs.count(x.src2.vregId) &&
                        !exposed.count(x.src2.vregId) && !fn.volatileVregs.count(x.src2.vregId) &&
                        (x.src1.isVreg() || x.src1.isImm())) { si = i; break; }
                    if (x.op == Op::CALL || x.op == Op::CALL_VOID || x.op == Op::CALL_INDIRECT) break;
                }
                if (si < 0) continue;
                const Inst st = qi[si];
                uint32_t V = st.src2.vregId;
                bool ok = true;
                for (size_t i = si + 1; i < qi.size(); i++) if (mentions(qi[i], V)) ok = false;
                for (const auto& x : H.insts) if (mentions(x, V)) ok = false;
                // V read nowhere but the loop, the exit and the store's block
                for (size_t b : where[V]) if (!loop.count(b) && b != E && b != Q) ok = false;
                if (!ok) continue;
                // X still what was stored where the exit's copy starts
                uint32_t X = st.src1.isVreg() ? st.src1.vregId : UINT32_MAX;
                auto redefX = [&](const Inst& x) { return X != UINT32_MAX && x.dest.isVreg() && x.dest.vregId == X; };
                for (size_t i = si + 1; i < qi.size(); i++) if (redefX(qi[i])) ok = false;
                for (size_t b = Q + 1; b <= P && ok; b++)
                    if (b != Q) for (const auto& x : fn.blocks[b].insts) if (redefX(x)) ok = false;
                for (const auto& x : H.insts) if (redefX(x)) ok = false;
                if (!ok) continue;
                // the header's and the exit's temporaries (one definition, no
                // use elsewhere) get new vregs in the copies; a value defined
                // once in the exit and read after it: not done
                std::map<uint32_t, uint32_t> renH, renE;
                for (const auto& x : H.insts)
                    if (x.dest.isVreg()) {
                        uint32_t d = x.dest.vregId;
                        if (nDefs[d] != 1 || where[d].size() != 1) ok = false;
                    }
                for (const auto& x : fn.blocks[E].insts)
                    if (x.dest.isVreg() && x.dest.vregId != V) {
                        uint32_t d = x.dest.vregId;
                        if (nDefs[d] == 1 && where[d].size() != 1) ok = false;
                    }
                if (!ok) continue;
                // the exit's reads of V before it is written: any?
                bool reads = false;
                for (const auto& x : fn.blocks[E].insts) {
                    bool w = (x.op == Op::STORE && x.src2.isVreg() && x.src2.vregId == V) ||
                             (x.dest.isVreg() && x.dest.vregId == V);
                    auto is = [&](const Operand& o) { return o.isVreg() && o.vregId == V; };
                    if ((x.op != Op::STORE && (is(x.src1) || is(x.src2))) || (x.op == Op::STORE && is(x.src1))) reads = true;
                    for (const auto& a : x.args) if (is(a)) reads = true;
                    if (w || reads) break;
                }
                if (!reads) continue;
                // X made by a pure operation read only by the store: that
                // operation moves with the store, and is made again in the copy
                int xd = -1;
                if (X != UINT32_MAX && nDefs[X] == 1 && where[X].size() == 1) {
                    for (int i = 0; i < si; i++)
                        if (qi[i].dest.isVreg() && qi[i].dest.vregId == X) xd = i;
                    if (xd >= 0) {
                        const Inst& d = qi[xd];
                        bool pure = d.op == Op::SEXT || d.op == Op::ZEXT || d.op == Op::COPY || d.op == Op::TRUNC;
                        int uses = 0;
                        for (const auto& x : qi) if (mentions(x, X)) uses++;
                        if (!pure || uses != 2 || (d.src1.isVreg() && fn.localSlotVregs.count(d.src1.vregId))) xd = -1;
                        // its operand unchanged from there to the copy
                        if (xd >= 0 && d.src1.isVreg()) {
                            uint32_t o = d.src1.vregId;
                            for (size_t i = xd + 1; i < qi.size(); i++) if (qi[i].dest.isVreg() && qi[i].dest.vregId == o) xd = -1;
                            for (const auto& x : H.insts) if (x.dest.isVreg() && x.dest.vregId == o) xd = -1;
                            for (size_t b = Q + 1; b <= P; b++)
                                for (const auto& x : fn.blocks[b].insts) if (x.dest.isVreg() && x.dest.vregId == o) xd = -1;
                        }
                    }
                }
                // build: H' (the test again), S (the store, into the loop), E' (the exit, V = X)
                static int peelN = 0;
                std::string sfx = "_xp" + std::to_string(peelN++);
                Block Hp, S, Ep;
                Hp.label = H.label + sfx + "h";
                S.label = H.label + sfx + "s";
                Ep.label = fn.blocks[E].label + sfx;
                for (const auto& x : H.insts) {
                    Inst c = x;
                    if (c.dest.isVreg()) { uint32_t nv = fn.allocVreg(); renH[x.dest.vregId] = nv; fn.vregTypes[nv] = fn.vregTypes[x.dest.vregId]; }
                    for (Operand* o : {&c.dest, &c.src1, &c.src2})
                        if (o->isVreg() && renH.count(o->vregId)) o->vregId = renH[o->vregId];
                    Hp.insts.push_back(c);
                }
                Inst& hb = Hp.insts.back();
                std::string bodyL = exitOnFalse ? bc.dest.name : bc.src2.name;
                if (exitOnFalse) { hb.dest = Operand::label(S.label); hb.src2 = Operand::label(Ep.label); }
                else { hb.src2 = Operand::label(S.label); hb.dest = Operand::label(Ep.label); }
                Inst store = st;
                if (xd >= 0) S.insts.push_back(qi[xd]);
                S.insts.push_back(store);
                Inst sb; sb.op = Op::BR; sb.src1 = Operand::label(bodyL); sb.loc = st.loc;
                S.insts.push_back(sb);
                // E': V read as NV, made from what was stored
                uint32_t NV = fn.allocVreg();
                Type vt = st.resultType != Type::VOID ? st.resultType : st.src1.type;
                fn.vregTypes[NV] = vt;
                Inst mk;
                if (xd >= 0) { mk = qi[xd]; mk.dest = Operand::vreg(NV, vt); }
                else { mk.op = Op::COPY; mk.resultType = vt; mk.dest = Operand::vreg(NV, vt); mk.src1 = st.src1; mk.loc = st.loc; }
                Ep.insts.push_back(mk);
                bool written = false;
                for (const auto& x : fn.blocks[E].insts) {
                    Inst c = x;
                    if (c.dest.isVreg() && c.dest.vregId != V && nDefs[c.dest.vregId] == 1) {
                        uint32_t nv = fn.allocVreg(); renE[x.dest.vregId] = nv; fn.vregTypes[nv] = fn.vregTypes[x.dest.vregId];
                    }
                    auto sub = [&](Operand& o, bool isRead) {
                        if (!o.isVreg()) return;
                        if (o.vregId == V && isRead && !written) { o.vregId = NV; o.type = o.type == Type::VOID ? vt : o.type; }
                        else if (renE.count(o.vregId)) o.vregId = renE[o.vregId];
                    };
                    bool w = (x.op == Op::STORE && x.src2.isVreg() && x.src2.vregId == V) || (x.dest.isVreg() && x.dest.vregId == V);
                    sub(c.src1, true);
                    sub(c.src2, c.op != Op::STORE);
                    for (auto& a : c.args) sub(a, true);
                    sub(c.dest, false);
                    if (w) written = true;
                    Ep.insts.push_back(c);
                }
                if (Ep.insts.empty() || !isTerm(Ep.insts.back().op)) {
                    if (E + 1 >= nb) continue;
                    Inst fb; fb.op = Op::BR; fb.src1 = Operand::label(fn.blocks[E + 1].label);
                    Ep.insts.push_back(fb);
                }
                // P's way to H goes to H'
                Block& Pb = fn.blocks[P];
                bool redirected = false;
                for (auto& x : Pb.insts)
                    if (x.op == Op::BR || x.op == Op::BR_COND)
                        for (Operand* o : {&x.dest, &x.src1, &x.src2})
                            if (o->kind == OperandKind::LABEL && o->name == H.label) { o->name = Hp.label; redirected = true; }
                if (!redirected) {
                    if (!Pb.insts.empty() && isTerm(Pb.insts.back().op)) continue;
                    Inst pb; pb.op = Op::BR; pb.src1 = Operand::label(Hp.label);
                    Pb.insts.push_back(pb);
                }
                // the store (and what made X) leave Q
                auto& qm = fn.blocks[Q].insts;
                qm.erase(qm.begin() + si);
                if (xd >= 0) qm.erase(qm.begin() + xd);
                std::string hl = H.label, el = fn.blocks[E].label;
                fn.blocks.insert(fn.blocks.begin() + h, {Hp, S, Ep});
                trace("exit-peel", fn.name, "@" + hl + ": the way past the loop has its own test and a copy of @" + el +
                      ", where v" + std::to_string(V) + " is what was stored", st.loc);
                did = true;
            }
            if (!did) break;
        }
    }
}

void optimizeIncrementSink(Module& mod) {
    auto isTerm = [](Op op) {
        return op == Op::BR || op == Op::BR_COND || op == Op::BR_INDIRECT || op == Op::SWITCH ||
               op == Op::RET || op == Op::RET_VOID;
    };
    auto mentions = [](const Inst& in, uint32_t v) {
        auto is = [v](const Operand& o) { return o.isVreg() && o.vregId == v; };
        if (is(in.dest) || is(in.src1) || is(in.src2)) return true;
        for (const auto& a : in.args) if (is(a)) return true;
        for (const auto& ph : in.phiIncoming) if (is(ph.first)) return true;
        return false;
    };
    for (auto& fn : mod.functions) {
        if (runOn(fn, "AlgebraicSimplify")) constOperandsToImm(fn);
        if (!runOn(fn, "IncrementSink")) continue;
        // where each vreg is mentioned: (block, count), and its definitions
        std::map<uint32_t, std::set<size_t>> blocksOf;
        std::map<uint32_t, int> defs;
        std::set<uint32_t> addrTaken;
        for (size_t bi = 0; bi < fn.blocks.size(); bi++)
            for (const auto& in : fn.blocks[bi].insts) {
                auto note = [&](const Operand& o) { if (o.isVreg()) blocksOf[o.vregId].insert(bi); };
                note(in.dest); note(in.src1); note(in.src2);
                for (const auto& a : in.args) note(a);
                for (const auto& ph : in.phiIncoming) note(ph.first);
                if (in.dest.isVreg()) defs[in.dest.vregId]++;
                if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.src2.isVreg()) defs[in.src2.vregId] += 2;
                if (in.op == Op::ADDR_LOCAL && in.src1.isVreg()) addrTaken.insert(in.src1.vregId);
            }
        for (size_t bi = 0; bi < fn.blocks.size(); bi++) {
            auto& insts = fn.blocks[bi].insts;
            for (size_t i = 0; i + 1 < insts.size(); i++) {
                const Inst& c = insts[i];
                if (c.op != Op::COPY || !c.dest.isVreg() || !c.src1.isVreg() || c.dest.vregId == c.src1.vregId)
                    continue;
                uint32_t t = c.dest.vregId, x = c.src1.vregId;
                if (defs[t] != 1 || blocksOf[t].size() != 1 || fn.memoryVregs.count(x) ||
                    fn.volatileVregs.count(x) || addrTaken.count(x) || fn.vregSizes.count(x))
                    continue;
                size_t j = i + 1;
                while (j < insts.size() && insts[j].op == Op::NOP) j++;
                if (j >= insts.size()) continue;
                const Inst& u = insts[j];
                if (!(u.op == Op::ADD || u.op == Op::SUB) || !u.dest.isVreg() || u.dest.vregId != x ||
                    !u.src1.isVreg() || u.src1.vregId != t || !u.src2.isImm() || u.inSeg)
                    continue;
                // t's last use, after the update
                size_t k = j;
                for (size_t m = j + 1; m < insts.size(); m++) if (mentions(insts[m], t)) k = m;
                if (k == j || isTerm(insts[k].op)) continue;
                bool ok = true;
                for (size_t m = j + 1; m <= k && ok; m++) if (mentions(insts[m], x)) ok = false;
                if (!ok) continue;
                Inst moved = insts[j];
                insts.erase(insts.begin() + j);
                insts.insert(insts.begin() + k, moved);   // (k moved up by one: after t's last use)
                trace("increment-sink", fn.name, "v" + std::to_string(x) + " = v" + std::to_string(t) +
                      (moved.op == Op::ADD ? " + " : " - ") + std::to_string(moved.src2.immVal) +
                      " moved after v" + std::to_string(t) + "'s last use", moved.loc);
            }
        }
        // And across blocks (#1345): t = copy x defined once (in a block
        // before), x written again in a block that reads t after the write
        // (puff2's decode: bitbuf's old value kept for its low bit, the new
        // one written first): the write moves after t's last read there, so
        // t and x never differ while both are live and t can share x's
        // bytes (no copy). Nothing between may touch x or redefine what the
        // write reads.
        std::map<uint32_t, uint32_t> copyOf;   // t -> x
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts)
                if (in.op == Op::COPY && in.dest.isVreg() && in.src1.isVreg() && defs[in.dest.vregId] == 1 &&
                    in.dest.vregId != in.src1.vregId)
                    copyOf[in.dest.vregId] = in.src1.vregId;
        for (size_t bi = 0; bi < fn.blocks.size(); bi++) {
            auto& insts = fn.blocks[bi].insts;
            for (size_t j = 0; j + 1 < insts.size(); j++) {
                const Inst& w = insts[j];
                if (!w.dest.isVreg() || isTerm(w.op) || w.op == Op::CALL || w.op == Op::CALL_VOID ||
                    w.op == Op::CALL_INDIRECT || w.op == Op::STORE || w.op == Op::ASM_INLINE)
                    continue;
                if (!(w.op == Op::COPY || w.op == Op::ADD || w.op == Op::SUB || w.op == Op::ASR || w.op == Op::SHR ||
                      w.op == Op::SHL || w.op == Op::AND || w.op == Op::OR || w.op == Op::XOR))
                    continue;
                uint32_t x = w.dest.vregId;
                if (defs[x] < 2 || fn.memoryVregs.count(x) || fn.volatileVregs.count(x) || addrTaken.count(x) ||
                    fn.vregSizes.count(x) || fn.localSlotVregs.count(x))
                    continue;
                // (its operands nothing a store through a pointer may change)
                auto inMemory = [&](const Operand& o) {
                    return o.isVreg() && (fn.memoryVregs.count(o.vregId) || addrTaken.count(o.vregId) ||
                                          fn.volatileVregs.count(o.vregId) || fn.localSlotVregs.count(o.vregId));
                };
                if (inMemory(w.src1) || inMemory(w.src2)) continue;
                // a t copied from x, read after the write in this block
                uint32_t t = UINT32_MAX;
                size_t k = j;
                for (size_t m = j + 1; m < insts.size(); m++)
                    for (const Operand* o : {&insts[m].src1, &insts[m].src2})
                        if (o->isVreg() && copyOf.count(o->vregId) && copyOf[o->vregId] == x &&
                            (t == UINT32_MAX || t == o->vregId)) { t = o->vregId; k = m; }
                if (t == UINT32_MAX || k == j || isTerm(insts[k].op)) continue;
                // (copies of t made after the write, defined once: t too --
                // the last read is theirs)
                {
                    std::set<uint32_t> ts{t};
                    for (size_t m = j + 1; m < insts.size(); m++) {
                        const Inst& u = insts[m];
                        bool reads = false;
                        for (const Operand* o : {&u.src1, &u.src2}) if (o->isVreg() && ts.count(o->vregId)) reads = true;
                        if (!reads) continue;
                        if (isTerm(u.op)) { k = j; break; }
                        k = std::max(k, m);
                        if (u.op == Op::COPY && u.dest.isVreg() && defs[u.dest.vregId] == 1) ts.insert(u.dest.vregId);
                    }
                    if (k == j) continue;
                }
                // t not defined in this block (its value from before the write)
                bool here = false;
                for (const auto& in : insts) if (in.dest.isVreg() && in.dest.vregId == t) here = true;
                if (here) continue;
                bool ok = true;
                for (size_t m = j + 1; m <= k && ok; m++) {
                    if (mentions(insts[m], x)) ok = false;
                    const Inst& u = insts[m];
                    if (u.dest.isVreg())
                        for (const Operand* o : {&w.src1, &w.src2}) if (o->isVreg() && o->vregId == u.dest.vregId) ok = false;
                    if (u.op == Op::STORE && u.src2.isVreg())
                        for (const Operand* o : {&w.src1, &w.src2}) if (o->isVreg() && o->vregId == u.src2.vregId) ok = false;
                    if (u.op == Op::CALL || u.op == Op::CALL_VOID || u.op == Op::CALL_INDIRECT || u.op == Op::ASM_INLINE) ok = false;
                }
                if (!ok) continue;
                Inst moved = w;
                insts.erase(insts.begin() + j);
                insts.insert(insts.begin() + k, moved);
                trace("increment-sink", fn.name, "v" + std::to_string(x) + "'s write moved after v" + std::to_string(t) +
                      "'s last use (a copy of its old value)", moved.loc);
                // (what the write copies, a temporary made just for it before
                // in this block, moves down with it: computed where x is
                // written, its operands unchanged on the way)
                if (moved.op == Op::COPY && moved.src1.isVreg() && defs[moved.src1.vregId] == 1) {
                    uint32_t d = moved.src1.vregId;
                    size_t wi = k;   // the write's index now
                    int di = -1, uses = 0;
                    for (size_t m = 0; m < insts.size(); m++) {
                        if (insts[m].dest.isVreg() && insts[m].dest.vregId == d) di = (int)m;
                        if (mentions(insts[m], d) && !(insts[m].dest.isVreg() && insts[m].dest.vregId == d)) uses++;
                    }
                    if (di >= 0 && (size_t)di < wi && uses == 1 && blocksOf[d].size() == 1) {
                        const Inst& dd = insts[di];
                        bool pure = dd.op == Op::ASR || dd.op == Op::SHR || dd.op == Op::SHL || dd.op == Op::ADD ||
                                    dd.op == Op::SUB || dd.op == Op::AND || dd.op == Op::OR || dd.op == Op::XOR ||
                                    dd.op == Op::COPY || dd.op == Op::TRUNC || dd.op == Op::ZEXT || dd.op == Op::SEXT;
                        bool ok2 = pure && !inMemory(dd.src1) && !inMemory(dd.src2);
                        for (size_t m = di + 1; m < wi && ok2; m++) {
                            const Inst& u = insts[m];
                            if (u.op == Op::CALL || u.op == Op::CALL_VOID || u.op == Op::CALL_INDIRECT || u.op == Op::ASM_INLINE) ok2 = false;
                            for (const Operand* o : {&dd.src1, &dd.src2}) {
                                if (!o->isVreg()) continue;
                                if (u.dest.isVreg() && u.dest.vregId == o->vregId) ok2 = false;
                                if (u.op == Op::STORE && u.src2.isVreg() && u.src2.vregId == o->vregId) ok2 = false;
                            }
                        }
                        if (ok2) {
                            Inst dm = dd;
                            insts.erase(insts.begin() + di);
                            insts.insert(insts.begin() + (wi - 1), dm);   // (just before the write)
                        }
                    }
                }
                j--;   // (the next instruction now at j)
            }
        }
    }
}

void optimizeAlgebraic(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "AlgebraicSimplify")) continue;
        forwardBuiltLongBytes(fn);
        sinkByteValues(fn);
        // Build constant value map
        std::map<uint32_t, int64_t> constVals = singleDefConsts(fn);
        // (vregs are not SSA: only a single definition becomes a constant)
        std::map<uint32_t, int> defCount;
        // the definitions alone: a store through a vreg assigns it only when
        // it is a variable's slot (localSlotVregs, memoryVregs), never folded
        std::map<uint32_t, int> destDefs;
        for (const auto& b : fn.blocks)
            for (const auto& i : b.insts) {
                if (i.dest.isVreg()) { defCount[i.dest.vregId]++; destDefs[i.dest.vregId]++; }
                if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg()) defCount[i.src2.vregId] += 2;
            }

        // An element address with a constant index (after loop unrolling,
        // for example) on a global or pointer base: base + index * stride,
        // which the codegen folds into an absolute address. (A local array's
        // slot as the base means the variable's address: left alone.)
        for (auto& block : fn.blocks) {
            for (auto& inst : block.insts) {
                if (inst.op != Op::ADDR_ELEM || inst.args.empty() || !inst.args[0].isImm()) continue;
                int64_t idx;
                if (inst.src2.isImm()) idx = inst.src2.immVal;
                else if (inst.src2.isVreg() && constVals.count(inst.src2.vregId)) idx = constVals[inst.src2.vregId];
                else continue;
                bool baseOk = inst.src1.kind == OperandKind::GLOBAL ||
                    (inst.src1.isVreg() && !fn.localSlotVregs.count(inst.src1.vregId) &&
                     !fn.memoryVregs.count(inst.src1.vregId));
                if (!baseOk) continue;
                // (its elemOffset too: a member's offset in the global, as
                // LoopStrengthReduction's start value carries it at link time)
                int64_t off = idx * inst.args[0].immVal + inst.elemOffset;
                trace("algebraic", fn.name, "v" + std::to_string(inst.dest.vregId) +
                      " = ADDR_ELEM [const " + std::to_string(idx) + "] → ADD +" + std::to_string(off), inst.loc);
                inst.op = Op::ADD;
                inst.resultType = Type::PTR;
                inst.src2 = Operand::imm(off & 0xFFFF, Type::I16);
                inst.args.clear();
                inst.elemOffset = 0;
            }
        }

        for (auto& block : fn.blocks)
            for (auto& inst : block.insts) constantSecond(inst, constVals);
        // A value widened and narrowed back (#1345; ExitPeel's copy of
        // puff2's bits()): trunc T (sext / zext x), x of type T, is x;
        // trunc T (asr (sext x), k) is asr T x, k and trunc T (shr (zext
        // x), k) is shr T x, k, k below T's bits -- the bits the trunc keeps
        // are x's. Each vreg on the way defined once (x too: the value the
        // widening read), none a variable's slot
        {
            std::map<uint32_t, const Inst*> def1;
            for (const auto& b : fn.blocks)
                for (const auto& i : b.insts)
                    if (i.dest.isVreg() && defCount[i.dest.vregId] == 1) def1[i.dest.vregId] = &i;
            auto stable = [&](const Operand& o) {
                return o.isVreg() && defCount[o.vregId] == 1 && !fn.localSlotVregs.count(o.vregId) &&
                       !fn.memoryVregs.count(o.vregId) && !fn.volatileVregs.count(o.vregId);
            };
            auto def = [&](const Operand& o) -> const Inst* {
                if (!stable(o)) return nullptr;
                auto it = def1.find(o.vregId);
                return it == def1.end() ? nullptr : it->second;
            };
            for (auto& block : fn.blocks)
                for (auto& inst : block.insts) {
                    if (inst.op != Op::TRUNC || !inst.dest.isVreg()) continue;
                    Type T = inst.resultType;
                    if (T != Type::I8 && T != Type::I16) continue;
                    int bits = T == Type::I8 ? 8 : 16;
                    const Inst* w = def(inst.src1);
                    if (!w) continue;
                    if ((w->op == Op::SEXT || w->op == Op::ZEXT) && w->src1.type == T && stable(w->src1)) {
                        Operand x = w->src1;
                        inst.op = Op::COPY;
                        inst.src1 = x;
                        trace("algebraic", fn.name, "v" + std::to_string(inst.dest.vregId) +
                              " = trunc of a widened v" + std::to_string(x.vregId) + " → copy", inst.loc);
                        continue;
                    }
                    if ((w->op == Op::ASR || w->op == Op::SHR) && w->src2.isImm() && w->src2.immVal >= 1 &&
                        w->src2.immVal < bits) {
                        const Inst* e = def(w->src1);
                        Op want = w->op == Op::ASR ? Op::SEXT : Op::ZEXT;
                        if (!e || e->op != want || e->src1.type != T || !stable(e->src1)) continue;
                        Operand x = e->src1;
                        int64_t k = w->src2.immVal;
                        Op sh = w->op;
                        inst.op = sh;
                        inst.src1 = x;
                        inst.src2 = Operand::imm(k, T);
                        trace("algebraic", fn.name, "v" + std::to_string(inst.dest.vregId) +
                              " = trunc of a widened v" + std::to_string(x.vregId) + " shifted right → shift it", inst.loc);
                    }
                }
        }

        // (x + c1) + c2 as x + (c1 + c2), likewise with subtracts (#351:
        // pl.items[7] is @_pl + 11 + 7, one address @_pl+18; #353: x - 25 +
        // 23 is x - 2). Modular arithmetic: the same at any width, the
        // constant wrapped to the type. Only when the inner operation is
        // defined once and its own operand (x) is a global, a constant or a
        // value defined once: a local's slot could change between the two.
        // A parameter nothing writes (no definition, no store into it, its
        // address not taken) is as stable: p->in.b is p + 4 + 2, p + 6
        // (#1371: then every member of p->in is (p),y, no p + 4 kept)
        {
            std::map<uint32_t, Inst*> def1;
            std::set<uint32_t> written;   // (parameters stored into)
            for (auto& b : fn.blocks)
                for (auto& in : b.insts) {
                    if (in.dest.isVreg() && defCount[in.dest.vregId] == 1 && !fn.localSlotVregs.count(in.dest.vregId) &&
                        !fn.memoryVregs.count(in.dest.vregId))
                        def1[in.dest.vregId] = &in;
                    if (in.op == Op::STORE && in.src2.isVreg()) written.insert(in.src2.vregId);
                }
            auto stable = [&](const Operand& o) {
                if (o.kind == OperandKind::GLOBAL || o.isImm()) return true;
                if (!o.isVreg() || fn.memoryVregs.count(o.vregId) || fn.volatileVregs.count(o.vregId)) return false;
                if (o.vregId < fn.paramTypes.size())
                    return defCount[o.vregId] == 0 && !written.count(o.vregId);
                return defCount[o.vregId] == 1 && !fn.localSlotVregs.count(o.vregId);
            };
            // an add / sub of a constant: its operand and the signed constant
            auto split = [&](const Inst& in, Operand& x, int64_t& c) {
                if (in.op == Op::ADD && in.src2.isImm()) { x = in.src1; c = in.src2.immVal; return true; }
                if (in.op == Op::ADD && in.src1.isImm()) { x = in.src2; c = in.src1.immVal; return true; }
                if (in.op == Op::SUB && in.src2.isImm()) { x = in.src1; c = -in.src2.immVal; return true; }
                return false;
            };
            auto width = [](Type t) { return t == Type::I8 ? 8 : t == Type::I32 ? 32 : t == Type::I16 || t == Type::PTR ? 16 : 0; };
            for (auto& b : fn.blocks)
                for (auto& in : b.insts) {
                    Operand x, y;
                    int64_t c2, c1;
                    if (!split(in, x, c2) || !x.isVreg() || !in.args.empty()) continue;
                    auto d = def1.find(x.vregId);
                    if (d == def1.end() || !d->second->args.empty() || !split(*d->second, y, c1) || !stable(y)) continue;
                    int w = width(in.resultType);
                    if (!w || width(d->second->resultType) != w) continue;
                    if (y.isVreg() && width(y.type) && width(y.type) != w) continue;   // (no width change between)
                    uint64_t m = w == 32 ? 0xFFFFFFFFull : ((1ull << w) - 1);
                    int64_t c = c1 + c2;
                    trace("algebraic", fn.name, "v" + std::to_string(in.dest.vregId) + " = (x " +
                          (c1 < 0 ? "- " + std::to_string(-c1) : "+ " + std::to_string(c1)) + ") " +
                          (c2 < 0 ? "- " + std::to_string(-c2) : "+ " + std::to_string(c2)) + " → x " +
                          (c < 0 ? "- " + std::to_string(-c) : "+ " + std::to_string(c)), in.loc);
                    Type ct = in.resultType == Type::PTR ? Type::I16 : in.resultType;
                    in.src1 = y;
                    if (c < 0) { in.op = Op::SUB; in.src2 = Operand::imm((int64_t)((uint64_t)(-c) & m), ct); }
                    else { in.op = Op::ADD; in.src2 = Operand::imm((int64_t)((uint64_t)c & m), ct); }
                }
            // (x & c1) & c2 as x & (c1 & c2), likewise | and ^; (x << c1) <<
            // c2 as x << (c1 + c2), likewise >> (logical or arithmetic: the
            // same operation both times), while the sum stays below the width
            auto bitwise = [](Op o) { return o == Op::AND || o == Op::OR || o == Op::XOR; };
            auto shift = [](Op o) { return o == Op::SHL || o == Op::LSL || o == Op::SHR || o == Op::LSR || o == Op::ASR; };
            auto splitOp = [&](const Inst& in, Operand& x, int64_t& c) {
                if (!bitwise(in.op) && !shift(in.op)) return false;
                if (in.src2.isImm()) { x = in.src1; c = in.src2.immVal; return true; }
                if (bitwise(in.op) && in.src1.isImm()) { x = in.src2; c = in.src1.immVal; return true; }
                return false;
            };
            for (auto& b : fn.blocks)
                for (auto& in : b.insts) {
                    Operand x, y;
                    int64_t c2, c1;
                    if (!splitOp(in, x, c2) || !x.isVreg() || !in.args.empty()) continue;
                    auto d = def1.find(x.vregId);
                    if (d == def1.end() || d->second->op != in.op || !d->second->args.empty() ||
                        !splitOp(*d->second, y, c1) || !stable(y))
                        continue;
                    int w = width(in.resultType);
                    if (!w || width(d->second->resultType) != w) continue;
                    if (y.isVreg() && width(y.type) && width(y.type) != w) continue;
                    uint64_t m = w == 32 ? 0xFFFFFFFFull : ((1ull << w) - 1);
                    int64_t c;
                    if (shift(in.op)) {
                        if (c1 < 0 || c2 < 0 || c1 + c2 >= w) continue;
                        c = c1 + c2;
                    } else {
                        c = in.op == Op::AND ? (c1 & c2) : in.op == Op::OR ? (c1 | c2) : (c1 ^ c2);
                        c = (int64_t)((uint64_t)c & m);
                    }
                    trace("algebraic", fn.name, "v" + std::to_string(in.dest.vregId) + " = a chain of " +
                          opName(in.op) + " by constants → one, by " + std::to_string(c), in.loc);
                    Type ct = in.resultType == Type::PTR ? Type::I16 : in.resultType;
                    if (shift(in.op) && in.src2.isImm()) ct = in.src2.type;
                    in.src1 = y;
                    in.src2 = Operand::imm(c, ct);
                }
        }

        // Helper: get constant value of an operand, if known
        auto getConst = [&](const Operand& op, int64_t& out) -> bool {
            if (op.isImm()) { out = op.immVal; return true; }
            if (op.isVreg()) {
                auto it = constVals.find(op.vregId);
                if (it != constVals.end()) { out = it->second; return true; }
            }
            return false;
        };

        // Full-width mask for a given type
        auto fullMask = [](Type t) -> int64_t {
            switch (t) {
                case Type::I8:  return 0xFF;
                case Type::I16: case Type::PTR: return 0xFFFF;
                case Type::I32: return 0xFFFFFFFF;
                default: return 0xFFFF;
            }
        };

        for (auto& block : fn.blocks) {
            for (auto& inst : block.insts) {
                // Same-operand patterns (x op x)
                if (inst.src1.isVreg() && inst.src2.isVreg() &&
                    inst.src1.vregId == inst.src2.vregId) {
                    switch (inst.op) {
                        case Op::SUB:   // x - x → 0
                        case Op::XOR:   // x ^ x → 0
                            trace("algebraic", fn.name, "v" + std::to_string(inst.dest.vregId) + " = x^x/x-x → 0", inst.loc);
                            inst.op = Op::CONST;
                            inst.src1 = Operand::imm(0, inst.resultType);
                            inst.src2 = Operand::none();
                            continue;
                        case Op::AND:   // x & x → x
                        case Op::OR:    // x | x → x
                            trace("algebraic", fn.name, "v" + std::to_string(inst.dest.vregId) + " = x&x/x|x → COPY", inst.loc);
                            inst.op = Op::COPY;
                            inst.src2 = Operand::none();
                            continue;
                        default: break;
                    }
                }

                // Both operands constant (c + 1 on a pointer assigned a
                // constant address): the result, as a constant; also an
                // address stored through (R->m = v on a register overlay, #1164)
                int64_t c1, c2;
                bool fold = false;
                int64_t r = 0;
                if (inst.dest.isVreg() && inst.args.empty() && inst.resultType != Type::F32 &&
                    !fn.localSlotVregs.count(inst.dest.vregId) && !fn.memoryVregs.count(inst.dest.vregId) &&
                    destDefs[inst.dest.vregId] == 1 && getConst(inst.src1, c1)) {
                    if (inst.op == Op::COPY) { r = c1; fold = true; }
                    else if (getConst(inst.src2, c2)) {
                        int64_t m = fullMask(inst.resultType);
                        fold = true;
                        switch (inst.op) {
                            case Op::ADD: r = c1 + c2; break;
                            case Op::SUB: r = c1 - c2; break;
                            case Op::MUL: case Op::MUL_U: r = c1 * c2; break;
                            case Op::AND: r = c1 & c2; break;
                            case Op::OR:  r = c1 | c2; break;
                            case Op::XOR: r = c1 ^ c2; break;
                            case Op::SHL: case Op::LSL: r = (c2 >= 0 && c2 < 32) ? (c1 << c2) : 0; break;
                            case Op::SHR: case Op::LSR: r = (c2 >= 0 && c2 < 32) ? ((c1 & m) >> c2) : 0; break;
                            default: fold = false;
                        }
                    }
                    if (fold && (inst.resultType == Type::I8 || inst.resultType == Type::I16 ||
                                 inst.resultType == Type::PTR || inst.resultType == Type::I32)) {
                        trace("algebraic", fn.name, "v" + std::to_string(inst.dest.vregId) + " = constants → CONST " +
                              std::to_string(r & fullMask(inst.resultType)), inst.loc);
                        inst.op = Op::CONST;
                        inst.src1 = Operand::imm(r & fullMask(inst.resultType), inst.resultType);
                        inst.src2 = Operand::none();
                        continue;
                    }
                }

                // Constant-operand patterns: check src2
                int64_t val2;
                if (getConst(inst.src2, val2)) {
                    auto vd = [&]() { return "v" + std::to_string(inst.dest.vregId); };
                    switch (inst.op) {
                        case Op::ADD:
                        case Op::SUB:
                            if (val2 == 0) {
                                // x + 0 → x, x - 0 → x
                                trace("algebraic", fn.name, vd() + " = ADD/SUB +0 → COPY", inst.loc);
                                inst.op = Op::COPY;
                                inst.src2 = Operand::none();
                            }
                            break;
                        case Op::AND:
                            if (val2 == 0) {
                                // x & 0 → 0
                                trace("algebraic", fn.name, vd() + " = AND &0 → CONST 0", inst.loc);
                                inst.op = Op::CONST;
                                inst.src1 = Operand::imm(0, inst.resultType);
                                inst.src2 = Operand::none();
                            } else if ((val2 & fullMask(inst.resultType)) == fullMask(inst.resultType)) {
                                // x & 0xFFFF (I16; also written -1) → x
                                trace("algebraic", fn.name, vd() + " = AND &mask → COPY", inst.loc);
                                inst.op = Op::COPY;
                                inst.src2 = Operand::none();
                            }
                            break;
                        case Op::OR:
                            if (val2 == 0) {
                                // x | 0 → x
                                trace("algebraic", fn.name, vd() + " = OR |0 → COPY", inst.loc);
                                inst.op = Op::COPY;
                                inst.src2 = Operand::none();
                            } else if ((val2 & fullMask(inst.resultType)) == fullMask(inst.resultType)) {
                                // x | 0xFFFF (also written -1) → 0xFFFF
                                trace("algebraic", fn.name, vd() + " = OR |mask → CONST mask", inst.loc);
                                inst.op = Op::CONST;
                                inst.src1 = Operand::imm(fullMask(inst.resultType), inst.resultType);
                                inst.src2 = Operand::none();
                            }
                            break;
                        case Op::MUL:
                        case Op::MUL_U:
                            if (val2 == 1) {
                                // x * 1 → x
                                trace("algebraic", fn.name, vd() + " = MUL *1 → COPY", inst.loc);
                                inst.op = Op::COPY;
                                inst.src2 = Operand::none();
                            } else if (val2 == 0) {
                                // x * 0 → 0
                                trace("algebraic", fn.name, vd() + " = MUL *0 → CONST 0", inst.loc);
                                inst.op = Op::CONST;
                                inst.src1 = Operand::imm(0, inst.resultType);
                                inst.src2 = Operand::none();
                            }
                            break;
                        case Op::XOR:
                            if (val2 == 0) {
                                // x ^ 0 → x
                                trace("algebraic", fn.name, vd() + " = XOR ^0 → COPY", inst.loc);
                                inst.op = Op::COPY;
                                inst.src2 = Operand::none();
                            }
                            break;
                        case Op::SHL:
                        case Op::SHR:
                        case Op::LSL:
                        case Op::LSR:
                        case Op::ASR:
                            if (val2 == 0) {
                                // x << 0 → x, x >> 0 → x
                                trace("algebraic", fn.name, vd() + " = shift <<0 → COPY", inst.loc);
                                inst.op = Op::COPY;
                                inst.src2 = Operand::none();
                            }
                            break;
                        default: break;
                    }
                }

                // Constant-operand patterns: check src1 (for commutative ops)
                int64_t val1;
                if (getConst(inst.src1, val1)) {
                    auto vd = [&]() { return "v" + std::to_string(inst.dest.vregId); };
                    switch (inst.op) {
                        case Op::ADD:
                            if (val1 == 0) {
                                // 0 + x → x
                                trace("algebraic", fn.name, vd() + " = 0+x → COPY", inst.loc);
                                inst.op = Op::COPY;
                                inst.src1 = inst.src2;
                                inst.src2 = Operand::none();
                            }
                            break;
                        case Op::AND:
                            if (val1 == 0) {
                                // 0 & x → 0
                                trace("algebraic", fn.name, vd() + " = 0&x → CONST 0", inst.loc);
                                inst.op = Op::CONST;
                                inst.src1 = Operand::imm(0, inst.resultType);
                                inst.src2 = Operand::none();
                            }
                            break;
                        case Op::OR:
                            if (val1 == 0) {
                                // 0 | x → x
                                trace("algebraic", fn.name, vd() + " = 0|x → COPY", inst.loc);
                                inst.op = Op::COPY;
                                inst.src1 = inst.src2;
                                inst.src2 = Operand::none();
                            }
                            break;
                        default: break;
                    }
                }
            }
        }
    }
}

// ============================================================================
// ADDR_ELEM Fusion with LOAD/STORE
// ============================================================================

// shl i16 (zext i8 k), c with k a byte for-loop counter whose test keeps
// k << c within a byte (forCounterMax): shl i8 k, c, zero-extended after --
// and a stride-1 addr_elem's index the byte itself (index + base, X never
// widened). AES's RoundKey[round * 16 + i * 4 + j]: asl; asl, not the high
// byte's rol / rol / rol / and #3 (#1345)
static void narrowCounterShifts(Function& fn) {
    const auto cmax = forCounterMax(fn);
    for (size_t b = 0; b < fn.blocks.size(); b++) {
        auto cb = cmax.find(b);
        if (cb == cmax.end()) continue;
        auto& insts = fn.blocks[b].insts;
        for (size_t i = 0; i < insts.size(); i++) {
            const Inst sh = insts[i];   // (a copy: insts changes below)
            if (sh.op != Op::SHL || !sh.dest.isVreg() || !sh.src1.isVreg() || !sh.src2.isImm() ||
                sh.resultType != Type::I16 || sh.src2.immVal < 1 || sh.src2.immVal > 7)
                continue;
            // the zext before it in this block, its counter not written between
            size_t z = i;
            while (z > 0) {
                --z;
                if (insts[z].dest.isVreg() && insts[z].dest.vregId == sh.src1.vregId) break;
            }
            if (z == i || !(insts[z].dest.isVreg() && insts[z].dest.vregId == sh.src1.vregId)) continue;
            const Inst ze = insts[z];
            if (ze.op != Op::ZEXT || !ze.src1.isVreg() || ze.src1.type != Type::I8) continue;
            const uint32_t k = ze.src1.vregId;
            auto m = cb->second.find(k);
            if (m == cb->second.end() || m->second < 0 || (m->second << sh.src2.immVal) > 255) continue;
            bool ok = true;
            for (size_t j = z + 1; j < i && ok; j++) {
                const Inst& x = insts[j];
                if (x.dest.isVreg() && x.dest.vregId == k) ok = false;
                if ((x.op == Op::STORE || x.op == Op::STORE_ZP) && x.src2.isVreg() && x.src2.vregId == k) ok = false;
                if (x.op == Op::CALL || x.op == Op::CALL_VOID || x.op == Op::CALL_INDIRECT || x.op == Op::ASM_INLINE) ok = false;
            }
            if (!ok) continue;
            // t = shl i8 k, c; d = zext i16 t
            const uint32_t d = sh.dest.vregId, t = fn.allocVreg();
            fn.vregTypes[t] = Type::I8;
            Inst bs = sh;
            bs.dest = Operand::vreg(t, Type::I8);
            bs.src1 = ze.src1;
            bs.src2 = Operand::imm(sh.src2.immVal, Type::I8);
            bs.resultType = Type::I8;
            Inst zx = ze;
            zx.dest = sh.dest;
            zx.src1 = Operand::vreg(t, Type::I8);
            insts[i] = zx;
            insts.insert(insts.begin() + (long)i, bs);
            i++;
            // a stride-1 addr_elem reads the byte
            int n = 0;
            for (auto& blk : fn.blocks)
                for (auto& x : blk.insts)
                    if (x.op == Op::ADDR_ELEM && x.src2.isVreg() && x.src2.vregId == d && !x.args.empty() &&
                        x.args[0].isImm() && x.args[0].immVal == 1) {
                        x.src2 = Operand::vreg(t, Type::I8);
                        n++;
                    }
            trace("counter-shift", fn.name, "a counter <= " + std::to_string(m->second) + " << " +
                  std::to_string(sh.src2.immVal) + ": a byte shift" + (n ? " (an element's byte index)" : ""));
        }
    }
}

void optimizeAddrElemFusion(Module& mod) {
    for (auto& fn : mod.functions)
        if (runOn(fn, "AddrElemFusion") && !fn.noOptimize) narrowCounterShifts(fn);
    // When ADDR_ELEM result is used exactly once by the immediately following
    // LOAD or STORE, embed the ADDR_ELEM info into the LOAD/STORE instruction's
    // args and remove the ADDR_ELEM. This allows the codegen to compute the
    // address inline without allocating a ZP slot for the intermediate pointer.
    //
    // Pattern:
    //   %5 = addr_elem %base, %idx, stride
    //   %6 = load i16 %5             (or: store i8 %val, %5)
    //
    // After fusion:
    //   %5 = nop                      (removed)
    //   %6 = load i16 %5             (with args[0]=base, args[1]=idx, args[2]=stride)
    //   The codegen detects args.size() >= 3 on LOAD/STORE as "fused addr_elem".

    for (auto& fn : mod.functions) {
        if (!runOn(fn, "AddrElemFusion")) continue;
        // Build use counts for each vreg
        std::map<uint32_t, int> useCount;
        for (auto& block : fn.blocks) {
            for (auto& inst : block.insts) {
                if (inst.src1.isVreg()) useCount[inst.src1.vregId]++;
                if (inst.src2.isVreg()) useCount[inst.src2.vregId]++;
                for (auto& arg : inst.args)
                    if (arg.isVreg()) useCount[arg.vregId]++;
            }
        }

        for (auto& block : fn.blocks) {
            for (size_t i = 0; i + 1 < block.insts.size(); i++) {
                auto& addrInst = block.insts[i];
                auto& nextInst = block.insts[i + 1];

                if (addrInst.op != Op::ADDR_ELEM) continue;
                if (!addrInst.dest.isVreg()) continue;
                uint32_t addrVreg = addrInst.dest.vregId;

                // Must be used exactly once
                if (useCount[addrVreg] != 1) continue;
                // Don't fuse local slot vregs
                if (fn.localSlotVregs.count(addrVreg)) continue;
                // A base that is a local's slot vreg is the variable's address in
                // ADDR_ELEM (an array or vector local); the fused access would
                // read the variable's contents as a pointer instead
                if (addrInst.src1.isVreg() && (fn.localSlotVregs.count(addrInst.src1.vregId) ||
                                               fn.memoryVregs.count(addrInst.src1.vregId))) continue;

                // Next instruction must be LOAD or STORE using this vreg as address
                bool isLoad = (nextInst.op == Op::LOAD && nextInst.src1.isVreg() &&
                               nextInst.src1.vregId == addrVreg);
                bool isStore = (nextInst.op == Op::STORE && nextInst.src2.isVreg() &&
                                nextInst.src2.vregId == addrVreg);
                if (!isLoad && !isStore) continue;
                // The codegen computes a fused address only for 1/2/4-byte
                // integer and pointer accesses (a float or I_N access keeps
                // its address vreg)
                // (and for loads only: the fused 4-byte store is not implemented)
                Type t = nextInst.resultType;
                if (t != Type::I8 && t != Type::I16 && t != Type::PTR && !(isLoad && t == Type::I32)) continue;
                if (!nextInst.args.empty()) continue;   // already carries other operands

                // Fuse: copy ADDR_ELEM params into the LOAD/STORE args
                trace("fusion", fn.name, "v" + std::to_string(addrVreg) + " ADDR_ELEM fused into " + (isLoad ? "LOAD" : "STORE"), addrInst.loc);
                int elemSize = (addrInst.args.size() > 0) ? (int)addrInst.args[0].immVal : 2;
                nextInst.args.clear();
                nextInst.args.push_back(addrInst.src1); // base
                nextInst.args.push_back(addrInst.src2); // index
                nextInst.args.push_back(Operand::imm(elemSize, Type::I16)); // stride

                // Remove the ADDR_ELEM
                addrInst.op = Op::NOP;
                addrInst.dest = Operand::none();
                addrInst.src1 = Operand::none();
                addrInst.src2 = Operand::none();
                addrInst.args.clear();
            }
        }
    }
}

// ============================================================================
// COPY Chain Elimination
// ============================================================================

void optimizeCopyChains(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "CopyPropagation")) continue;
        // Build forwarding map: follow COPY chains to the root operand.
        // %a = COPY %b; %c = COPY %a → %c should reference %b directly.
        // The map is used across the whole function, so (vregs not being SSA)
        // only a copy defined once whose root is a temp defined at most once
        // — never a variable's slot vreg, which assignments change — is
        // forwarded.
        std::map<uint32_t, int> defCount;
        for (auto& block : fn.blocks)
            for (auto& inst : block.insts) {
                if (inst.dest.isVreg()) defCount[inst.dest.vregId]++;
                if ((inst.op == Op::STORE || inst.op == Op::STORE_ZP) && inst.src2.isVreg())
                    defCount[inst.src2.vregId] += 2;   // assigned: never a fixed value
            }
        auto fixedTemp = [&](uint32_t v) {
            return !fn.localSlotVregs.count(v) && defCount[v] <= 1;
        };
        // Backward: %t = op ...; %d = copy %t (the copy right after, %t used
        // only there) is %d = op ...: the arms of a ternary (x ? a - b : c)
        // compute into its result instead of a temp copied to it (Issue #293)
        {
            std::map<uint32_t, int> useCount;
            for (auto& block : fn.blocks)
                for (auto& inst : block.insts) {
                    for (const Operand* o : {&inst.src1, &inst.src2})
                        if (o->isVreg()) useCount[o->vregId]++;
                    for (auto& a : inst.args) if (a.isVreg()) useCount[a.vregId]++;
                    for (auto& ph : inst.phiIncoming) if (ph.first.isVreg()) useCount[ph.first.vregId] += 2;
                }
            for (auto& block : fn.blocks) {
                auto& insts = block.insts;
                for (size_t k = 0; k < insts.size(); k++) {
                    Inst& def = insts[k];
                    // Arithmetic and logic only: the codegen takes a CONST's vreg
                    // for its value (allocated nowhere, an immediate operand) and a
                    // ZEXT/TRUNC's result for its source byte, which needs their
                    // one definition (x ? 1 : 0 keeps its constants copied)
                    switch (def.op) {
                        case Op::ADD: case Op::SUB: case Op::MUL: case Op::MUL_U:
                        case Op::AND: case Op::OR: case Op::XOR: case Op::SHL: case Op::SHR:
                        case Op::ASR: case Op::NEG: case Op::NOT:
                            break;
                        default:
                            continue;
                    }
                    if (!def.dest.isVreg()) continue;
                    uint32_t t = def.dest.vregId;
                    if (!fixedTemp(t) || useCount[t] != 1 || fn.memoryVregs.count(t)) continue;
                    size_t j = k + 1;
                    while (j < insts.size() && insts[j].op == Op::NOP) j++;
                    if (j >= insts.size()) continue;
                    Inst& cp = insts[j];
                    if (cp.op != Op::COPY || !cp.src1.isVreg() || cp.src1.vregId != t || !cp.dest.isVreg()) continue;
                    uint32_t d = cp.dest.vregId;
                    if (d == t || fn.localSlotVregs.count(d) || fn.memoryVregs.count(d) ||
                        cp.resultType != def.resultType)
                        continue;
                    // (an operation that reads %d itself keeps its temp)
                    bool reads = (def.src1.isVreg() && def.src1.vregId == d) || (def.src2.isVreg() && def.src2.vregId == d);
                    for (auto& a : def.args) if (a.isVreg() && a.vregId == d) reads = true;
                    if (reads) continue;
                    trace("copy", fn.name, "v" + std::to_string(t) + " computed into v" + std::to_string(d), def.loc);
                    def.dest = cp.dest;
                    cp.op = Op::NOP;
                    cp.src1 = Operand::none();
                    cp.src2 = Operand::none();
                    cp.dest = Operand::none();
                }
            }
        }

        std::map<uint32_t, Operand> copyRoot;
        for (auto& block : fn.blocks) {
            for (auto& inst : block.insts) {
                if (inst.op == Op::COPY && inst.dest.isVreg() && inst.src1.isVreg() &&
                    fixedTemp(inst.dest.vregId) && fixedTemp(inst.src1.vregId)) {
                    // Follow chain to root
                    Operand root = inst.src1;
                    int depth = 16;
                    while (root.isVreg() && --depth > 0) {
                        auto it = copyRoot.find(root.vregId);
                        if (it != copyRoot.end())
                            root = it->second;
                        else
                            break;
                    }
                    copyRoot[inst.dest.vregId] = root;
                }
            }
        }

        if (copyRoot.empty()) continue;

        for (auto& [dest, root] : copyRoot) {
            trace("copy", fn.name, "v" + std::to_string(dest) + " chain → v" + std::to_string(root.vregId));
        }

        // Rewrite all operands using the forwarding map
        auto rewrite = [&](Operand& op) {
            if (op.isVreg()) {
                auto it = copyRoot.find(op.vregId);
                if (it != copyRoot.end()) {
                    op.vregId = it->second.vregId;
                }
            }
        };

        for (auto& block : fn.blocks) {
            for (auto& inst : block.insts) {
                rewrite(inst.src1);
                rewrite(inst.src2);
                for (auto& arg : inst.args) rewrite(arg);
                for (auto& phi : inst.phiIncoming) rewrite(phi.first);
            }
        }

        // Mark COPYs whose dest is no longer referenced as NOP
        std::set<uint32_t> usedVregs;
        for (auto& block : fn.blocks) {
            for (auto& inst : block.insts) {
                if (inst.src1.isVreg()) usedVregs.insert(inst.src1.vregId);
                if (inst.src2.isVreg()) usedVregs.insert(inst.src2.vregId);
                for (auto& arg : inst.args)
                    if (arg.isVreg()) usedVregs.insert(arg.vregId);
                for (auto& phi : inst.phiIncoming)
                    if (phi.first.isVreg()) usedVregs.insert(phi.first.vregId);
            }
        }
        for (auto& block : fn.blocks) {
            for (auto& inst : block.insts) {
                if (inst.op == Op::COPY && inst.dest.isVreg() &&
                    !usedVregs.count(inst.dest.vregId) &&
                    !fn.localSlotVregs.count(inst.dest.vregId)) {
                    trace("copy", fn.name, "v" + std::to_string(inst.dest.vregId) + " dead COPY removed", inst.loc);
                    inst.op = Op::NOP;
                    inst.src1 = Operand::none();
                    inst.src2 = Operand::none();
                    inst.dest = Operand::none();
                }
            }
        }
    }
}

// ============================================================================
// Type Narrowing (I16/I32 → I8)
// ============================================================================

static void forwardNarrowing(Function& fn);

void optimizeTypeNarrowing(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "TypeNarrowing")) continue;
        // Build use map: for each vreg, collect all instructions that use it
        // and what role (src1, src2, arg, store-value)
        struct UseInfo {
            Inst* inst;
            enum Role { SRC1, SRC2, ARG, STORE_VAL, PHI, OTHER };
            Role role;
        };
        std::map<uint32_t, std::vector<UseInfo>> uses;
        // (pointers into the blocks' instruction vectors: built again after
        // anything inserts instructions)
        auto buildUses = [&]() {
            uses.clear();
            for (auto& block : fn.blocks) {
                for (auto& inst : block.insts) {
                    if (inst.src1.isVreg())
                        uses[inst.src1.vregId].push_back({&inst, UseInfo::SRC1});
                    if (inst.src2.isVreg())
                        uses[inst.src2.vregId].push_back({&inst, UseInfo::SRC2});
                    for (auto& arg : inst.args) {
                        if (arg.isVreg())
                            uses[arg.vregId].push_back({&inst, UseInfo::ARG});
                    }
                }
            }
        };
        buildUses();

        // a vreg's one definition, if it has exactly one
        std::map<uint32_t, int> defCount;
        std::map<uint32_t, const Inst*> defOf;
        for (const auto& block : fn.blocks)
            for (const auto& in : block.insts)
                if (in.dest.isVreg()) { defCount[in.dest.vregId]++; defOf[in.dest.vregId] = &in; }
        auto zextByte = [&](const Operand& o) {
            if (!o.isVreg() || defCount[o.vregId] != 1 || fn.localSlotVregs.count(o.vregId)) return false;
            const Inst* d = defOf[o.vregId];
            return d->op == Op::ZEXT && d->src1.type == Type::I8;
        };
        // Narrowable arithmetic ops (safe to compute in I8 when result is truncated)
        auto isNarrowable = [](Op op) -> bool {
            // (only when every use is a truncation to 8 bits: the low byte of
            // a sum, difference, product, ... does not depend on the high
            // bytes; a result used wider, e.g. a char difference compared as
            // a signed int, is not narrowed)
            switch (op) {
                case Op::ADD: case Op::SUB: case Op::NEG:
                case Op::MUL: case Op::MUL_U:
                case Op::AND: case Op::OR: case Op::XOR:
                case Op::SHL:   // not SHR: the low byte of x >> n comes from x's high bits
                case Op::NOT:
                    return true;
                default:
                    return false;
            }
        };

        // The bits of each temporary its uses need (#547: demanded bits), from
        // the uses backwards: a byte's use (a truncation, a byte operation)
        // its low byte; & m those of m; x >> k (logical, k constant) the
        // needed bits k higher, x << k k lower; + - * and negation every bit
        // up to the highest one needed (carries go up only); | ^ ~ the same
        // bits; anything else (a comparison, a store, a call, a division, a
        // variable, a temporary of several definitions) all of them
        const uint64_t ALL = ~0ULL;
        std::map<uint32_t, uint64_t> demand;
        {
            std::map<uint32_t, int> nd;
            for (const auto& block : fn.blocks)
                for (const auto& in : block.insts)
                    if (in.dest.isVreg()) nd[in.dest.vregId]++;
            auto widthMask = [](Type t) -> uint64_t {
                return t == Type::I8 ? 0xFF : t == Type::I16 || t == Type::PTR ? 0xFFFF : t == Type::I32 ? 0xFFFFFFFFULL : ALL;
            };
            auto upTo = [](uint64_t d) -> uint64_t {   // every bit up to d's highest
                if (!d) return 0;
                int hb = 63;
                while (!(d >> hb & 1)) hb--;
                return hb >= 63 ? ~0ULL : ((1ULL << (hb + 1)) - 1);
            };
            for (bool ch = true; ch;) {
                ch = false;
                for (auto bi = fn.blocks.rbegin(); bi != fn.blocks.rend(); ++bi)
                    for (auto ii = bi->insts.rbegin(); ii != bi->insts.rend(); ++ii) {
                        const Inst& in = *ii;
                        bool temp = in.dest.isVreg() && nd[in.dest.vregId] == 1 && !fn.localSlotVregs.count(in.dest.vregId);
                        uint64_t D = temp ? demand[in.dest.vregId] : ALL;
                        if (!temp || D == ALL) D = ALL;
                        D &= widthMask(in.resultType);
                        auto need = [&](const Operand& o, uint64_t m) {
                            if (!o.isVreg()) return;
                            uint64_t& cur = demand[o.vregId];
                            uint64_t nw = cur | (m & widthMask(o.type == Type::VOID ? in.resultType : o.type));
                            if (fn.localSlotVregs.count(o.vregId) || nd[o.vregId] != 1) nw = ALL;
                            if (nw != cur) { cur = nw; ch = true; }
                        };
                        bool k2 = in.src2.isImm() && in.src2.immVal >= 0 && in.src2.immVal < 64;
                        int k = k2 ? (int)in.src2.immVal : 0;
                        switch (in.op) {
                            // (by the real widths: a trunc to 16 bits reads 16, a
                            // zext of a word its 16 -- not only a byte, #1352)
                            case Op::TRUNC:
                                need(in.src1, D);
                                break;
                            case Op::ZEXT:
                                need(in.src1, D & widthMask(in.src1.type));
                                break;
                            case Op::COPY:
                                need(in.src1, D);
                                break;
                            case Op::SEXT:
                                {
                                    uint64_t sm = widthMask(in.src1.type);
                                    need(in.src1, (D & sm) | ((D & ~sm) ? ((sm >> 1) + 1) : 0));
                                }
                                break;
                            case Op::ADD: case Op::SUB: case Op::MUL: case Op::MUL_U: case Op::NEG:
                                need(in.src1, upTo(D));
                                need(in.src2, upTo(D));
                                break;
                            case Op::AND:
                                need(in.src1, in.src2.isImm() ? D & (uint64_t)in.src2.immVal : D);
                                need(in.src2, in.src1.isImm() ? D & (uint64_t)in.src1.immVal : D);
                                break;
                            case Op::OR: case Op::XOR: case Op::NOT:
                                need(in.src1, D);
                                need(in.src2, D);
                                break;
                            case Op::SHL: case Op::LSL:
                                need(in.src1, k2 ? D >> k : upTo(D));
                                need(in.src2, ALL);
                                break;
                            case Op::SHR: case Op::LSR:
                                need(in.src1, k2 ? D << k : ALL);
                                need(in.src2, ALL);
                                break;
                            default:
                                need(in.src1, ALL);
                                need(in.src2, ALL);
                                if (in.op == Op::STORE || in.op == Op::STORE_ZP) need(in.dest, ALL);
                                break;
                        }
                        for (const auto& a : in.args) need(a, ALL);
                        for (const auto& ph : in.phiIncoming) need(ph.first, ALL);
                    }
            }
        }
        auto demandOf = [&](uint32_t v) -> uint64_t {
            auto it = demand.find(v);
            return it == demand.end() ? ALL : it->second;
        };

        // Check if ALL uses of a vreg read only its low byte: TRUNCs to I8,
        // and byte operations whose low byte depends only on their operands'
        // low bytes (#342: (char)(v << 4 | v >> 4)); a byte's x >> k whose
        // needed bits come from x's low byte (#547)
        auto lowByteUse = [&](const UseInfo& u) {
            if ((u.inst->op == Op::TRUNC || u.inst->op == Op::COPY) && u.inst->resultType == Type::I8 &&
                u.role == UseInfo::SRC1)
                return true;
            if (u.inst->resultType != Type::I8 || (u.role != UseInfo::SRC1 && u.role != UseInfo::SRC2)) return false;
            switch (u.inst->op) {
                case Op::ADD: case Op::SUB: case Op::MUL: case Op::MUL_U:
                case Op::AND: case Op::OR: case Op::XOR: case Op::NOT: case Op::NEG:
                    return true;
                case Op::SHL: case Op::LSL:   // (the value, not the count)
                    return u.role == UseInfo::SRC1;
                case Op::SHR: case Op::LSR:
                    return u.role == UseInfo::SRC1 && u.inst->src2.isImm() && u.inst->src2.immVal >= 0 &&
                           u.inst->src2.immVal < 8 && u.inst->dest.isVreg() &&
                           ((demandOf(u.inst->dest.vregId) & 0xFF) << u.inst->src2.immVal) <= 0xFF;
                default:
                    return false;
            }
        };
        auto allUsesTruncI8 = [&](uint32_t vregId) -> bool {
            auto it = uses.find(vregId);
            if (it == uses.end()) return false;
            for (auto& u : it->second)
                if (!lowByteUse(u)) return false;   // a wider use — can't narrow
            return true;
        };
        // the byte operations reading it: their operand is a byte now
        auto retypeUses = [&](uint32_t vregId) {
            for (auto& u : uses[vregId]) {
                if (u.inst->op == Op::TRUNC) continue;
                for (Operand* o : {&u.inst->src1, &u.inst->src2})
                    if (o->isVreg() && o->vregId == vregId) o->type = Type::I8;
            }
        };

        // Pass: narrow I16/I32 ops whose result is only used via TRUNC I8
        // (again until none: narrowing a use can make its operands narrowable)
        for (bool again = true; again;) {
        again = false;
        for (auto& block : fn.blocks) {
            for (auto& inst : block.insts) {
                if (!inst.dest.isVreg()) continue;
                if (inst.resultType != Type::I16 && inst.resultType != Type::I32) continue;
                // (x >> n of a zero-extended byte: its low byte is the byte's)
                bool shrByte = (inst.op == Op::SHR || inst.op == Op::LSR) && zextByte(inst.src1) &&
                               (inst.src2.isImm() || inst.src2.isVreg());
                // (x >> k whose needed bits are bits of x's low byte, #547)
                bool shrLow = (inst.op == Op::SHR || inst.op == Op::LSR) && inst.src2.isImm() &&
                              inst.src2.immVal >= 0 && inst.src2.immVal < 8 &&
                              (demandOf(inst.dest.vregId) << inst.src2.immVal) <= 0xFF;
                if (!isNarrowable(inst.op) && !shrByte && !shrLow) continue;

                // Don't narrow local slot vregs
                if (fn.localSlotVregs.count(inst.dest.vregId)) continue;

                // x & K, K a byte's mask, tested as a condition only (#1243:
                // if (x & 1) of a long, not a 32-bit and and a test of 4
                // bytes): the result's other bytes are 0, so it is the low
                // byte's and
                auto byteMask = [](const Operand& o) { return o.isImm() && o.immVal >= 0 && o.immVal <= 0xFF; };
                bool maskTest = false;
                if (inst.op == Op::AND && (byteMask(inst.src1) || byteMask(inst.src2))) {
                    auto it = uses.find(inst.dest.vregId);
                    maskTest = it != uses.end();
                    if (maskTest)
                        for (auto& u : it->second)
                            if (!lowByteUse(u) && !(u.inst->op == Op::BR_COND && u.role == UseInfo::SRC1)) maskTest = false;
                }
                if (!maskTest && !allUsesTruncI8(inst.dest.vregId)) continue;

                // Narrow: change result type to I8
                trace("narrow", fn.name, "v" + std::to_string(inst.dest.vregId) + " narrowed to I8", inst.loc);
                inst.resultType = Type::I8;
                retypeUses(inst.dest.vregId);
                again = true;

                // Its operands extended from a byte: the byte itself (only the
                // low byte is read), when the byte keeps its value up to here
                size_t at = &inst - &block.insts[0];
                for (Operand* o : {&inst.src1, &inst.src2}) {
                    if (!o->isVreg()) continue;
                    size_t d = at;
                    while (d-- > 0) {
                        const Inst& x = block.insts[d];
                        if (x.dest.isVreg() && x.dest.vregId == o->vregId) break;
                    }
                    if (d == (size_t)-1) continue;
                    const Inst& ext = block.insts[d];
                    if ((ext.op != Op::ZEXT && ext.op != Op::SEXT) || !ext.src1.isVreg() ||
                        ext.src1.type != Type::I8 || fn.localSlotVregs.count(o->vregId))
                        continue;
                    uint32_t src = ext.src1.vregId;
                    bool keeps = true;
                    for (size_t k = d + 1; k < at && keeps; k++) {
                        const Inst& x = block.insts[k];
                        if ((x.dest.isVreg() && (x.dest.vregId == src || x.dest.vregId == o->vregId)) ||
                            (x.op == Op::STORE && x.src2.isVreg() && x.src2.vregId == src) ||
                            x.op == Op::CALL || x.op == Op::CALL_VOID || x.op == Op::CALL_INDIRECT ||
                            x.op == Op::ASM_INLINE)
                            keeps = false;
                        // (memory it shares with pointers: only instructions that write no memory)
                        if (fn.memoryVregs.count(src) &&
                            !(x.op == Op::CONST || x.op == Op::COPY || x.op == Op::ADD || x.op == Op::SUB ||
                              x.op == Op::TRUNC || x.op == Op::ZEXT || x.op == Op::SEXT || x.op == Op::DEREF ||
                              x.op == Op::NOP || (x.op == Op::LOAD && x.args.empty())))
                            keeps = false;
                    }
                    if (keeps) *o = Operand::vreg(src, Type::I8);
                }

                // Convert each TRUNC consumer to COPY (the result is already I8)
                auto& useList = uses[inst.dest.vregId];
                for (auto& u : useList) {
                    if (u.inst->op == Op::TRUNC && u.inst->resultType == Type::I8) {
                        u.inst->op = Op::COPY;
                        u.inst->resultType = Type::I8;
                        // the operand is an I8 value now (copy propagation
                        // passes this operand on to the copy's users)
                        u.inst->src1.type = Type::I8;
                    }
                }
            }
        }
        // a vreg of several definitions (a ?: result) whose uses read its low
        // byte only, each definition narrowable, a copy or extension of a
        // byte, or a constant: all of them in 8 bits (#342)
        buildUses();
        defCount.clear();
        std::map<uint32_t, std::vector<Inst*>> defsOf;
        for (auto& block : fn.blocks)
            for (auto& in : block.insts)
                if (in.dest.isVreg()) { defCount[in.dest.vregId]++; defsOf[in.dest.vregId].push_back(&in); }
        // a copy of a constant (c ? 100 : x arrives as %k = const 100;
        // %r = copy %k): the constant itself (#567)
        auto constCopy = [&](const Inst& d) {
            if (d.op != Op::COPY || !d.src1.isVreg() || defCount[d.src1.vregId] != 1 ||
                fn.localSlotVregs.count(d.src1.vregId))
                return false;
            auto it = defOf.find(d.src1.vregId);
            return it != defOf.end() && it->second->op == Op::CONST && it->second->src1.isImm();
        };
        for (auto& [v, defs] : defsOf) {
            if (defs.size() < 2 || fn.localSlotVregs.count(v) || !allUsesTruncI8(v)) continue;
            bool ok = true;
            bool wide = false;
            for (const Inst* d : defs) {
                if (d->resultType == Type::I8) continue;   // (narrowed already)
                if (d->resultType != Type::I16 && d->resultType != Type::I32) { ok = false; break; }
                wide = true;
                bool byteCopy = (d->op == Op::COPY && d->src1.isVreg() && zextByte(d->src1)) ||
                                (d->op == Op::ZEXT && d->src1.type == Type::I8) || d->op == Op::CONST ||
                                constCopy(*d);
                if (!isNarrowable(d->op) && !byteCopy) { ok = false; break; }
            }
            if (!ok || !wide) continue;
            for (Inst* d : defs) {
                if (d->resultType == Type::I8) continue;
                if (constCopy(*d)) {
                    int64_t k = defOf[d->src1.vregId]->src1.immVal;
                    d->op = Op::CONST;
                    d->src1 = Operand::imm(k, Type::I8);
                }
                if (d->op == Op::ZEXT) d->op = Op::COPY;
                if (d->op == Op::CONST) d->src1 = Operand::imm(d->src1.immVal & 0xFF, Type::I8);
                if (d->op == Op::COPY) d->src1.type = Type::I8;
                d->resultType = Type::I8;
                d->dest.type = Type::I8;
            }
            if (fn.vregTypes.count(v)) fn.vregTypes[v] = Type::I8;
            trace("narrow", fn.name, "v" + std::to_string(v) + " (" + std::to_string(defs.size()) + " definitions) narrowed to I8");
            retypeUses(v);
            for (auto& u : uses[v])
                if (u.inst->op == Op::TRUNC && u.inst->resultType == Type::I8) {
                    u.inst->op = Op::COPY;
                    u.inst->src1.type = Type::I8;
                }
            again = true;
        }
        if (again) buildUses();
        }

        // Pass 1b: operations on zero-extended bytes on the bytes; constant
        // operands as immediates
        forwardNarrowing(fn);
        buildUses();   // (forwardNarrowing inserts instructions)

        // Pass 2: Eliminate redundant ZEXT/SEXT where the extended value is
        // only used in I8 context (TRUNC back to I8)
        for (auto& block : fn.blocks) {
            for (auto& inst : block.insts) {
                if (inst.op != Op::ZEXT && inst.op != Op::SEXT) continue;
                if (!inst.dest.isVreg()) continue;
                // Check if src1 is I8 and all uses are TRUNC back to I8
                if (inst.src1.type != Type::I8) continue;

                if (!allUsesTruncI8(inst.dest.vregId)) continue;

                // The ZEXT/SEXT is pointless — replace with COPY
                trace("narrow", fn.name, "v" + std::to_string(inst.dest.vregId) + " redundant ZEXT/SEXT → COPY", inst.loc);
                inst.op = Op::COPY;
                inst.resultType = Type::I8;
                retypeUses(inst.dest.vregId);

                // Convert TRUNC consumers to COPY
                auto& useList = uses[inst.dest.vregId];
                for (auto& u : useList) {
                    if (u.inst->op == Op::TRUNC && u.inst->resultType == Type::I8) {
                        u.inst->op = Op::COPY;
                        u.inst->resultType = Type::I8;
                        // the operand is an I8 value now (copy propagation
                        // passes this operand on to the copy's users)
                        u.inst->src1.type = Type::I8;
                    }
                }
            }
        }

        // Immediate operands of the byte operations as bytes: p & ~0x80 arrives
        // as a 16-bit AND with -129, which is $7F once the AND is narrowed
        // (Issue #288; the low byte of the result depends only on it)
        for (auto& block : fn.blocks)
            for (auto& inst : block.insts) {
                if (inst.resultType != Type::I8) continue;
                switch (inst.op) {
                    case Op::ADD: case Op::SUB: case Op::MUL: case Op::MUL_U:
                    case Op::AND: case Op::OR: case Op::XOR:
                        for (Operand* o : {&inst.src1, &inst.src2})
                            if (o->isImm() && (o->immVal < 0 || o->immVal > 0xFF))
                                *o = Operand::imm(o->immVal & 0xFF, Type::I8);
                        break;
                    default:
                        break;
                }
            }
    }
}

// Forward narrowing and constant operands (part of TypeNarrowing).
//
// C promotes a byte to int before & | ^ and comparisons, so `flags & 1` or
// `c == 'a'` arrive as 16-bit operations on zero-extended bytes, with the
// constant in a vreg of its own. Here:
// - a ZEXT of a constant becomes a wider constant;
// - a vreg defined by one CONST becomes an immediate second operand of the
//   ops IRCodeGen takes immediates for (commutative ops with a constant first
//   operand are swapped);
// - AND/OR/XOR of zero-extended bytes (or a byte and a constant) are computed
//   on the bytes and zero-extended once: %t = op i8 a, b ; %d = zext %t;
// - comparisons of zero-extended bytes (and constants 0..255) compare the
//   bytes (unsigned: zero-extended values are never negative);
// - a branch on a zero-extended byte tests the byte.
// A vreg counts as fixed only with exactly one definition and no STORE to it
// (the IR is not SSA).
static void forwardNarrowing(Function& fn) {
    std::map<uint32_t, int> defCount;
    std::set<uint32_t> storedTo;
    for (auto& block : fn.blocks)
        for (auto& inst : block.insts) {
            if (inst.dest.isVreg()) defCount[inst.dest.vregId]++;
            if ((inst.op == Op::STORE || inst.op == Op::STORE_ZP) && inst.src2.isVreg())
                storedTo.insert(inst.src2.vregId);
        }
    auto single = [&](uint32_t v) {
        auto it = defCount.find(v);
        return it != defCount.end() && it->second == 1 && !storedTo.count(v) && !fn.localSlotVregs.count(v);
    };
    // the one definition of each single-def vreg
    std::map<uint32_t, Inst*> def;
    for (auto& block : fn.blocks)
        for (auto& inst : block.insts)
            if (inst.dest.isVreg() && single(inst.dest.vregId)) def[inst.dest.vregId] = &inst;
    auto constOf = [&](const Operand& o, int64_t& v) -> bool {
        if (o.isImm()) { v = o.immVal; return true; }
        if (!o.isVreg()) return false;
        auto it = def.find(o.vregId);
        if (it == def.end() || it->second->op != Op::CONST || !it->second->src1.isImm()) return false;
        v = it->second->src1.immVal;
        return true;
    };
    // a zero-extended byte: the I8 source vreg
    auto zextByte = [&](const Operand& o, Operand& src) -> bool {
        if (!o.isVreg()) return false;
        auto it = def.find(o.vregId);
        if (it == def.end() || it->second->op != Op::ZEXT) return false;
        const Operand& s1 = it->second->src1;
        if (!s1.isVreg() || s1.type != Type::I8) return false;
        src = s1;
        return true;
    };
    // a sign-extended byte (#826): the I8 source vreg, when the sext is in
    // this block before position `at` and nothing between may change the byte
    // (the IR is not SSA: a variable's vreg is assigned by its store)
    auto sextByte = [&](const Operand& o, Operand& src, const Block& blk, size_t at) -> bool {
        if (!o.isVreg()) return false;
        auto it = def.find(o.vregId);
        if (it == def.end() || it->second->op != Op::SEXT) return false;
        const Operand& s1 = it->second->src1;
        if (!s1.isVreg() || s1.type != Type::I8) return false;
        for (size_t j = at; j-- > 0; ) {
            const Inst& x = blk.insts[j];
            if (&x == it->second) { src = s1; return true; }
            if (x.dest.isVreg() && x.dest.vregId == s1.vregId) return false;
            if ((x.op == Op::STORE || x.op == Op::STORE_ZP) && x.src2.isVreg() && x.src2.vregId == s1.vregId)
                return false;
            if (x.op == Op::CALL || x.op == Op::CALL_INDIRECT || x.op == Op::CALL_VOID || x.op == Op::ASM_INLINE)
                return false;
        }
        return false;
    };
    auto isInt = [](Type t) { return t == Type::I8 || t == Type::I16 || t == Type::I32; };

    // 1. ZEXT/SEXT/TRUNC of a constant: a constant of the new width (a
    // constant argument, operate('d', 'l', n), is then an immediate stored
    // into the parameter block, not a constant in a register-pool temp
    // truncated and copied there: Issue #290)
    for (auto& block : fn.blocks)
        for (auto& inst : block.insts) {
            int64_t v;
            if (!inst.dest.isVreg() || !isInt(inst.resultType) || !isInt(inst.src1.type) || !constOf(inst.src1, v))
                continue;
            int64_t from = inst.src1.type == Type::I8 ? 0xFF : inst.src1.type == Type::I16 ? 0xFFFF : 0xFFFFFFFF;
            int64_t to = inst.resultType == Type::I8 ? 0xFF : inst.resultType == Type::I16 ? 0xFFFF : 0xFFFFFFFF;
            if (inst.op == Op::ZEXT && inst.src1.type != Type::I32) {
                inst.op = Op::CONST;
                inst.src1 = Operand::imm(v & from, inst.resultType);
            } else if (inst.op == Op::SEXT && inst.src1.type != Type::I32) {
                int64_t sign = (from + 1) >> 1;
                int64_t x = v & from;
                if (x & sign) x -= from + 1;
                inst.op = Op::CONST;
                inst.src1 = Operand::imm(x & to, inst.resultType);
            } else if (inst.op == Op::TRUNC) {
                inst.op = Op::CONST;
                inst.src1 = Operand::imm(v & to, inst.resultType);
            }
        }

    // 2. narrowing of AND/OR/XOR, comparisons, branches. The byte
    // operations are inserted after the scan of every block: def holds
    // pointers into the blocks' instruction vectors (of later blocks' operands
    // too), which an insert would move
    std::map<size_t, std::vector<std::pair<size_t, Inst>>> inserts;   // block -> (before index, instruction)
    for (size_t bi = 0; bi < fn.blocks.size(); bi++) {
        auto& block = fn.blocks[bi];
        for (size_t i = 0; i < block.insts.size(); i++) {
            Inst& inst = block.insts[i];
            bool bitwise = inst.op == Op::AND || inst.op == Op::OR || inst.op == Op::XOR;
            bool cmp = inst.op >= Op::CMP_EQ && inst.op <= Op::CMP_GEU;
            if (inst.op == Op::BR_COND) {
                Operand b;
                if (zextByte(inst.src1, b)) inst.src1 = b;
                // br_cond (cmp_ne x, 0) on a byte x: br_cond x (cmp_eq: the
                // targets swapped), the compare just before (NOPs between)
                // and read only here: the branch then tests x itself (bit 7
                // of x & 0x80 on N, #820)
                // (counted now: the narrowing above makes vregs of its own;
                // a use by a value nothing reads, the zext the narrowing left
                // in the old and's place, does not count)
                auto readers = [&](uint32_t v, bool skipDead, auto& self) -> int {
                    int u = 0;
                    for (const auto& b2 : fn.blocks)
                        for (const auto& x : b2.insts) {
                            int here = 0;
                            for (const Operand* o : {&x.src1, &x.src2}) if (o->isVreg() && o->vregId == v) here++;
                            for (const auto& a : x.args) if (a.isVreg() && a.vregId == v) here++;
                            if (x.op == Op::STORE && x.dest.isVreg() && x.dest.vregId == v) here++;
                            if (!here) continue;
                            bool pure = x.op == Op::ZEXT || x.op == Op::SEXT || x.op == Op::TRUNC || x.op == Op::COPY ||
                                        x.op == Op::AND || x.op == Op::OR || x.op == Op::XOR ||
                                        (x.op >= Op::CMP_EQ && x.op <= Op::CMP_GEU);
                            if (skipDead && pure && x.dest.isVreg() && x.dest.vregId != v &&
                                !fn.localSlotVregs.count(x.dest.vregId) && self(x.dest.vregId, false, self) == 0)
                                continue;
                            u += here;
                        }
                    return u;
                };
                auto usesNow = [&](uint32_t v) { return readers(v, true, readers); };
                if (inst.src1.isVreg() && usesNow(inst.src1.vregId) == 1) {
                    auto it = def.find(inst.src1.vregId);
                    size_t j = i;
                    while (j > 0 && block.insts[j - 1].op == Op::NOP) j--;
                    if (it != def.end() && j > 0 && &block.insts[j - 1] == it->second) {
                        Inst& c = *it->second;
                        int64_t k;
                        // (only an and's result, read only by the compare: a
                        // load compared with 0 is already its flags, fused with
                        // the compare; a switch compares the and's byte again)
                        auto ad = c.src1.isVreg() ? def.find(c.src1.vregId) : def.end();
                        if ((c.op == Op::CMP_NE || c.op == Op::CMP_EQ) && c.src1.isVreg() &&
                            c.src1.type == Type::I8 && constOf(c.src2, k) && (k & 0xFF) == 0 &&
                            ad != def.end() && ad->second->op == Op::AND && usesNow(c.src1.vregId) == 1) {
                            inst.src1 = c.src1;
                            if (c.op == Op::CMP_EQ) std::swap(inst.dest, inst.src2);
                            trace("narrow", fn.name, "branch on a byte compared with 0: on the byte", inst.loc);
                            // (the compare, read only by this branch, is gone)
                            uint32_t cv = c.dest.vregId;
                            def.erase(cv);
                            c.op = Op::NOP;
                            c.dest = Operand::none();
                            c.src1 = Operand::none();
                            c.src2 = Operand::none();
                            c.resultType = Type::VOID;
                        }
                    }
                }
                continue;
            }
            if (!bitwise && !cmp) continue;
            if (inst.src1.type != Type::I16 && inst.src1.type != Type::I32) continue;
            Operand a, b;
            int64_t k;
            // signed bytes compared (#826): both sides sign-extended, or one
            // a constant in -128..127, compare as the bytes; promotion does
            // not change the order or equality
            if (cmp && sextByte(inst.src1, a, block, i)) {
                bool ok = sextByte(inst.src2, b, block, i);
                if (!ok && constOf(inst.src2, k) && k >= -128 && k <= 127) {
                    b = Operand::imm(k & 0xFF, Type::I8);
                    ok = true;
                }
                if (ok && (inst.op == Op::CMP_EQ || inst.op == Op::CMP_NE || inst.op == Op::CMP_LT ||
                           inst.op == Op::CMP_LE || inst.op == Op::CMP_GT || inst.op == Op::CMP_GE)) {
                    inst.src1 = a;
                    inst.src2 = b;
                    trace("narrow", fn.name, "compare of sign-extended bytes on the bytes", inst.loc);
                    continue;
                }
            }
            bool aByte = zextByte(inst.src1, a);
            bool bByte = zextByte(inst.src2, b);
            bool bConst = constOf(inst.src2, k);
            if (!aByte) continue;
            if (!bByte) {
                if (!bConst) continue;
                if (inst.op == Op::AND) k &= 0xFF;          // the high bits of a are 0
                else if (k < 0 || k > 0xFF) continue;
                b = Operand::imm(k, Type::I8);
            }
            if (cmp) {
                // zero-extended values compare as unsigned bytes
                switch (inst.op) {
                    case Op::CMP_LT: inst.op = Op::CMP_LTU; break;
                    case Op::CMP_LE: inst.op = Op::CMP_LEU; break;
                    case Op::CMP_GT: inst.op = Op::CMP_GTU; break;
                    case Op::CMP_GE: inst.op = Op::CMP_GEU; break;
                    default: break;
                }
                inst.src1 = a;
                inst.src2 = b;
                trace("narrow", fn.name, "compare of zero-extended bytes on the bytes", inst.loc);
                continue;
            }
            if (!inst.dest.isVreg() || fn.localSlotVregs.count(inst.dest.vregId)) continue;
            if (inst.resultType == Type::I8) {
                // the result is a byte already: only the operands change
                inst.src1 = a;
                inst.src2 = b;
                continue;
            }
            // %t = op i8 a, b ; %d = zext %t
            uint32_t t = fn.allocVreg();
            Inst narrow = inst;
            narrow.dest = Operand::vreg(t, Type::I8);
            narrow.resultType = Type::I8;
            narrow.src1 = a;
            narrow.src2 = b;
            Inst ext;
            ext.op = Op::ZEXT;
            ext.dest = inst.dest;
            ext.resultType = inst.resultType;
            ext.src1 = Operand::vreg(t, Type::I8);
            ext.loc = inst.loc;
            trace("narrow", fn.name, "v" + std::to_string(inst.dest.vregId) + " computed on bytes", inst.loc);
            block.insts[i] = ext;
            inserts[bi].push_back({i, narrow});
        }
    }
    for (auto& [bi, list] : inserts)
        for (auto it = list.rbegin(); it != list.rend(); ++it)
            fn.blocks[bi].insts.insert(fn.blocks[bi].insts.begin() + it->first, it->second);
    // (the blocks changed: the definitions again)
    defCount.clear();
    storedTo.clear();
    for (auto& block : fn.blocks)
        for (auto& inst : block.insts) {
            if (inst.dest.isVreg()) defCount[inst.dest.vregId]++;
            if ((inst.op == Op::STORE || inst.op == Op::STORE_ZP) && inst.src2.isVreg())
                storedTo.insert(inst.src2.vregId);
        }
    def.clear();
    for (auto& block : fn.blocks)
        for (auto& inst : block.insts)
            if (inst.dest.isVreg() && single(inst.dest.vregId)) def[inst.dest.vregId] = &inst;

    // 3. constant second operands as immediates
    for (auto& block : fn.blocks) {
        for (auto& inst : block.insts) {
            bool commutative = inst.op == Op::ADD || inst.op == Op::AND || inst.op == Op::OR ||
                               inst.op == Op::XOR || inst.op == Op::CMP_EQ || inst.op == Op::CMP_NE;
            bool takesImm = commutative || inst.op == Op::SUB || inst.op == Op::SHL || inst.op == Op::SHR ||
                            inst.op == Op::ASR || (inst.op >= Op::CMP_EQ && inst.op <= Op::CMP_GEU);
            if (!takesImm || (!isInt(inst.src1.type) && inst.src1.type != Type::PTR)) continue;
            int64_t v;
            if (commutative && !inst.src2.isImm() && constOf(inst.src1, v) && inst.src2.isVreg())
                std::swap(inst.src1, inst.src2);
            if (inst.src2.isVreg() && constOf(inst.src2, v)) {
                Type t = inst.src2.type;
                inst.src2 = Operand::imm(v, t);
            }
        }
    }

    // 4. unsigned comparisons with 0 or 1: an unsigned value is never below 0,
    // so x > 0 is x != 0 (the Z flag alone, no carry), x >= 0 is true, ...
    for (auto& block : fn.blocks) {
        for (auto& inst : block.insts) {
            if (inst.op != Op::CMP_LTU && inst.op != Op::CMP_LEU &&
                inst.op != Op::CMP_GTU && inst.op != Op::CMP_GEU) continue;
            if (!inst.dest.isVreg() || fn.localSlotVregs.count(inst.dest.vregId)) continue;
            int64_t v;
            Op op = inst.op;
            Operand x;
            if (constOf(inst.src2, v) && !constOf(inst.src1, v)) {
                constOf(inst.src2, v);
                x = inst.src1;
            } else if (constOf(inst.src1, v) && !constOf(inst.src2, v)) {
                constOf(inst.src1, v);
                x = inst.src2;
                // k OP x  ->  x OP' k
                op = op == Op::CMP_LTU ? Op::CMP_GTU : op == Op::CMP_LEU ? Op::CMP_GEU :
                     op == Op::CMP_GTU ? Op::CMP_LTU : Op::CMP_LEU;
            } else continue;
            int result = -1;          // 0 / 1: always false / true
            Op eq = Op::NOP;          // or x == 0 / x != 0
            if (v == 0) {
                if (op == Op::CMP_GTU) eq = Op::CMP_NE;
                else if (op == Op::CMP_LEU) eq = Op::CMP_EQ;
                else if (op == Op::CMP_GEU) result = 1;
                else result = 0;
            } else if (v == 1) {
                if (op == Op::CMP_LTU) eq = Op::CMP_EQ;
                else if (op == Op::CMP_GEU) eq = Op::CMP_NE;
                else continue;
            } else continue;
            if (result >= 0) {
                inst.op = Op::CONST;
                inst.src1 = Operand::imm(result, inst.resultType);
                inst.src2 = Operand::none();
                trace("narrow", fn.name, "unsigned compare with 0 is constant", inst.loc);
            } else {
                inst.op = eq;
                inst.src1 = x;
                inst.src2 = Operand::imm(0, x.type);
                trace("narrow", fn.name, "unsigned compare with 0/1 is a test for 0", inst.loc);
            }
        }
    }
}

// ============================================================================
// Branch Folding and Dead Block Elimination
// ============================================================================

void optimizeBranchFold(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "BranchFolding")) continue;
        bool changed = true;
        int maxIter = 16;
        while (changed && --maxIter > 0) {
            changed = false;

            // Build constant value map. Vregs are not SSA: a vreg is a constant
            // only when its one definition is a CONST and nothing stores to it
            // (a && b's result gets CONST 0 on one path and a value on the other;
            // a STORE to a local's slot vreg assigns the variable)
            std::map<uint32_t, int64_t> constVals;
            std::map<uint32_t, int> defCount;
            std::set<uint32_t> storedTo;
            for (auto& block : fn.blocks) {
                for (auto& inst : block.insts) {
                    if (inst.dest.isVreg()) defCount[inst.dest.vregId]++;
                    if ((inst.op == Op::STORE || inst.op == Op::STORE_ZP) && inst.src2.isVreg())
                        storedTo.insert(inst.src2.vregId);
                    if (inst.op == Op::CONST && inst.dest.isVreg() && inst.src1.isImm())
                        constVals[inst.dest.vregId] = inst.src1.immVal;
                }
            }
            for (auto it = constVals.begin(); it != constVals.end();) {
                if (defCount[it->first] != 1 || storedTo.count(it->first) || fn.localSlotVregs.count(it->first))
                    it = constVals.erase(it);
                else
                    ++it;
            }

            // Pass 0: instructions after a block's first terminator never run
            // (break inside if: "br @while_end; br @if_end"); later passes and
            // the codegen treat the last instruction as the terminator
            for (auto& blk : fn.blocks) {
                for (size_t k = 0; k + 1 < blk.insts.size(); k++) {
                    Op op = blk.insts[k].op;
                    if (op == Op::BR || op == Op::BR_COND || op == Op::BR_INDIRECT || op == Op::SWITCH ||
                        op == Op::RET || op == Op::RET_VOID) {
                        trace("branch", fn.name, "unreachable instructions after the terminator of " + blk.label + " removed");
                        blk.insts.erase(blk.insts.begin() + k + 1, blk.insts.end());
                        changed = true;
                        break;
                    }
                }
            }

            // Pass 0b: a comparison of two constants (a constant vreg or an
            // immediate) is a constant 0 / 1 (basic45's arguments: SCREEN 320,
            // ...'s form, a depth's range), which Pass 1 then branches on.
            // The operands at their type's width, signed for CMP_LT ... GE
            for (auto& blk : fn.blocks) {
                for (auto& inst : blk.insts) {
                    if (inst.op < Op::CMP_EQ || inst.op > Op::CMP_GEU || !inst.dest.isVreg() || !inst.args.empty())
                        continue;
                    uint32_t d = inst.dest.vregId;
                    if (defCount[d] != 1 || storedTo.count(d) || fn.localSlotVregs.count(d)) continue;
                    auto val = [&](const Operand& o, int64_t& v) {
                        if (o.isImm()) { v = o.immVal; return true; }
                        if (!o.isVreg()) return false;
                        auto c = constVals.find(o.vregId);
                        if (c == constVals.end()) return false;
                        v = c->second;
                        return true;
                    };
                    int64_t a, b;
                    if (!val(inst.src1, a) || !val(inst.src2, b)) continue;
                    // (the compare's width: its first operand's type)
                    Type t = inst.src1.type;
                    int bits = t == Type::I8 ? 8 : t == Type::I32 ? 32 : t == Type::I16 || t == Type::PTR ? 16 : 0;
                    if (!bits) continue;
                    uint64_t mask = bits == 32 ? 0xFFFFFFFFull : (1ull << bits) - 1;
                    uint64_t ua = (uint64_t)a & mask, ub = (uint64_t)b & mask;
                    auto sx = [&](uint64_t u) { return (int64_t)(u ^ (1ull << (bits - 1))) - (int64_t)(1ull << (bits - 1)); };
                    int64_t sa = sx(ua), sb = sx(ub);
                    bool r;
                    switch (inst.op) {
                        case Op::CMP_EQ: r = ua == ub; break;
                        case Op::CMP_NE: r = ua != ub; break;
                        case Op::CMP_LT: r = sa < sb; break;
                        case Op::CMP_LE: r = sa <= sb; break;
                        case Op::CMP_GT: r = sa > sb; break;
                        case Op::CMP_GE: r = sa >= sb; break;
                        case Op::CMP_LTU: r = ua < ub; break;
                        case Op::CMP_LEU: r = ua <= ub; break;
                        case Op::CMP_GTU: r = ua > ub; break;
                        case Op::CMP_GEU: r = ua >= ub; break;
                        default: continue;
                    }
                    trace("branch", fn.name, "compare of constants -> " + std::to_string(r ? 1 : 0), inst.loc);
                    Type rt = inst.resultType == Type::VOID ? Type::I8 : inst.resultType;
                    inst.op = Op::CONST;
                    inst.src1 = Operand::imm(r ? 1 : 0, rt);
                    inst.src2 = Operand::none();
                    inst.resultType = rt;
                    constVals[d] = r ? 1 : 0;
                    changed = true;
                }
            }

            // Pass 1: Fold BR_COND on constant condition
            // If target is the next block, remove the branch entirely (fallthrough).
            // Otherwise, replace with unconditional BR.
            for (size_t bi = 0; bi < fn.blocks.size(); bi++) {
                for (auto it = fn.blocks[bi].insts.begin(); it != fn.blocks[bi].insts.end(); ++it) {
                    if (it->op != Op::BR_COND) continue;
                    // both ways to one block (an if whose arm was emptied: puff2's
                    // `if (s->incnt == s->inlen) stop();` with stop() inlined
                    // away): a BR, the condition's computation left dead (#1345)
                    {
                        const std::string& f = it->src2.name.empty() && bi + 1 < fn.blocks.size()
                                                   ? fn.blocks[bi + 1].label : it->src2.name;
                        if (!it->dest.name.empty() && it->dest.name == f) {
                            trace("branch", fn.name, "BR_COND both ways to " + f + " → BR");
                            std::string target = f;
                            it->op = Op::BR;
                            it->src1 = Operand::label(target);
                            it->src2 = Operand::none();
                            it->dest = Operand::none();
                            changed = true;
                            break;
                        }
                    }
                    if (!it->src1.isVreg()) continue;
                    auto cv = constVals.find(it->src1.vregId);
                    if (cv == constVals.end()) continue;

                    std::string target = (cv->second != 0) ? it->dest.name : it->src2.name;

                    // If target is the next block, just remove the branch (fallthrough)
                    if (bi + 1 < fn.blocks.size() && fn.blocks[bi + 1].label == target) {
                        trace("branch", fn.name, "BR_COND const → fallthrough");
                        fn.blocks[bi].insts.erase(it);
                        break;   // (the terminator: the iterator is gone)
                    } else {
                        trace("branch", fn.name, "BR_COND const → BR " + target);
                        it->op = Op::BR;
                        it->src1 = Operand::label(target);
                        it->src2 = Operand::none();
                        it->dest = Operand::none();
                    }
                    changed = true;
                    break; // block's terminator changed, move on
                }
            }

            // Pass 2: Thread jump chains — BR to a block that only contains BR
            {
                // Build label → block index map
                std::map<std::string, size_t> blockIndex;
                for (size_t i = 0; i < fn.blocks.size(); i++)
                    blockIndex[fn.blocks[i].label] = i;

                for (auto& block : fn.blocks) {
                    for (auto& inst : block.insts) {
                        auto threadLabel = [&](std::string& label) {
                            int depth = 8; // limit chain depth
                            while (--depth > 0) {
                                auto bi = blockIndex.find(label);
                                if (bi == blockIndex.end()) break;
                                auto& target = fn.blocks[bi->second];
                                // Block contains only a single BR instruction?
                                if (target.insts.size() == 1 && target.insts[0].op == Op::BR &&
                                    !target.insts[0].src1.name.empty() &&
                                    target.insts[0].src1.name != label) {
                                    trace("branch", fn.name, "thread " + label + " → " + target.insts[0].src1.name);
                                    label = target.insts[0].src1.name;
                                    changed = true;
                                } else {
                                    break;
                                }
                            }
                        };

                        // An edge of br_cond %v to a block that only tests %v
                        // again: the test is decided on that edge (if (!block
                        // && !len) ... else if (!block || ...): Issue #295)
                        auto threadCond = [&](std::string& label, uint32_t v, bool truth) {
                            int depth = 8;
                            while (--depth > 0) {
                                auto bi = blockIndex.find(label);
                                if (bi == blockIndex.end()) break;
                                const Inst* only = nullptr;
                                bool other = false;
                                for (const auto& x : fn.blocks[bi->second].insts) {
                                    if (x.op == Op::NOP) continue;
                                    if (only) { other = true; break; }
                                    only = &x;
                                }
                                if (other || !only || only->op != Op::BR_COND || !only->src1.isVreg() ||
                                    only->src1.vregId != v)
                                    break;
                                const std::string& next = truth ? only->dest.name : only->src2.name;
                                if (next.empty() || next == label) break;
                                trace("branch", fn.name, "thread " + label + " → " + next + " (condition known)");
                                label = next;
                                changed = true;
                            }
                        };

                        if (inst.op == Op::BR && !inst.src1.name.empty()) {
                            threadLabel(inst.src1.name);
                        } else if (inst.op == Op::BR_COND) {
                            if (!inst.dest.name.empty()) threadLabel(inst.dest.name);
                            if (!inst.src2.name.empty()) threadLabel(inst.src2.name);
                            if (inst.src1.isVreg()) {
                                if (!inst.dest.name.empty()) threadCond(inst.dest.name, inst.src1.vregId, true);
                                if (!inst.src2.name.empty()) threadCond(inst.src2.name, inst.src1.vregId, false);
                            }
                        }
                    }
                }
            }

            // Pass 2b: tests whose outcome is known where they run (Issue #295).
            // Forward dataflow over the blocks: a fact "%v != 0" / "%v == 0"
            // holds on the edges of a br_cond on %v and lasts until %v is
            // assigned; a block's facts are those of all its predecessors. A
            // test of a known %v becomes a plain branch (if (block) ...
            // if (!block && !len) ... else if (!block || cap < len) tested
            // block three times on paths where it was known).
            {
                size_t nb = fn.blocks.size();
                std::map<std::string, size_t> at;
                for (size_t i = 0; i < nb; i++) at[fn.blocks[i].label] = i;
                // vregs whose value memory can change (address taken): no facts
                std::set<uint32_t> mem(fn.memoryVregs.begin(), fn.memoryVregs.end());
                // labels whose address is taken (here, or by a nested function
                // for its goto to a label of this one): entered from anywhere
                std::set<std::string> taken;
                for (const auto& f : mod.functions)
                    for (const auto& b : f.blocks)
                        for (const auto& x : b.insts)
                            if (x.op == Op::ADDR_LABEL) taken.insert(x.src1.name);
                for (const auto& b : fn.blocks)
                    for (const auto& x : b.insts)
                        if (x.op == Op::ADDR_LOCAL && x.src1.isVreg()) mem.insert(x.src1.vregId);
                using Facts = std::map<uint32_t, bool>;
                auto isTerm = [](Op op) {
                    return op == Op::BR || op == Op::BR_COND || op == Op::BR_INDIRECT || op == Op::SWITCH ||
                           op == Op::RET || op == Op::RET_VOID;
                };
                auto kill = [&](Facts& f, const Inst& x) {
                    if (x.op == Op::ASM_INLINE) { f.clear(); return; }   // (it may name any local)
                    if (x.dest.isVreg()) f.erase(x.dest.vregId);
                    if ((x.op == Op::STORE || x.op == Op::STORE_ZP) && x.src2.isVreg()) f.erase(x.src2.vregId);
                };
                // successors with the fact each edge adds
                struct Edge { size_t to; bool hasFact; uint32_t v; bool truth; };
                std::vector<std::vector<Edge>> succ(nb);
                for (size_t i = 0; i < nb; i++) {
                    const auto& insts = fn.blocks[i].insts;
                    const Inst* t = insts.empty() || !isTerm(insts.back().op) ? nullptr : &insts.back();
                    auto add = [&](const std::string& l, bool hf, uint32_t v, bool tr) {
                        auto it = at.find(l);
                        if (it != at.end()) succ[i].push_back({it->second, hf, v, tr});
                    };
                    if (!t) { if (i + 1 < nb) succ[i].push_back({i + 1, false, 0, false}); continue; }
                    if (t->op == Op::BR) add(t->src1.name, false, 0, false);
                    else if (t->op == Op::BR_COND) {
                        bool hf = t->src1.isVreg() && !mem.count(t->src1.vregId) && t->dest.name != t->src2.name;
                        uint32_t v = t->src1.isVreg() ? t->src1.vregId : 0;
                        add(t->dest.name, hf, v, true);
                        add(t->src2.name, hf, v, false);
                    } else if (t->op == Op::SWITCH) {
                        // the default and the cases: no facts
                        add(t->src2.name, false, 0, false);
                        for (const auto& sc : t->switchCases) add(sc.second, false, 0, false);
                    }
                }
                bool opaque = false;   // a terminator whose targets are not all known
                for (const auto& b : fn.blocks)
                    if (!b.insts.empty() && b.insts.back().op == Op::BR_INDIRECT) opaque = true;
                if (!opaque && nb > 1) {
                    std::vector<std::optional<Facts>> in(nb);
                    in[0] = Facts{};
                    for (size_t i = 0; i < nb; i++) if (taken.count(fn.blocks[i].label)) in[i] = Facts{};
                    bool moved = true;
                    for (int round = 0; moved && round < 32; round++) {
                        moved = false;
                        for (size_t i = 0; i < nb; i++) {
                            if (!in[i]) continue;
                            Facts out = *in[i];
                            for (const auto& x : fn.blocks[i].insts) kill(out, x);
                            for (const auto& e : succ[i]) {
                                Facts f = out;
                                if (e.hasFact) f[e.v] = e.truth;
                                if (taken.count(fn.blocks[e.to].label) || e.to == 0) continue;
                                if (!in[e.to]) { in[e.to] = f; moved = true; continue; }
                                Facts& d = *in[e.to];
                                for (auto it = d.begin(); it != d.end();) {
                                    auto g = f.find(it->first);
                                    if (g == f.end() || g->second != it->second) { it = d.erase(it); moved = true; }
                                    else ++it;
                                }
                            }
                        }
                    }
                    for (size_t i = 0; i < nb; i++) {
                        auto& insts = fn.blocks[i].insts;
                        if (!in[i] || insts.empty() || insts.back().op != Op::BR_COND) continue;
                        Facts f = *in[i];
                        for (size_t k = 0; k + 1 < insts.size(); k++) kill(f, insts[k]);
                        Inst& br = insts.back();
                        if (!br.src1.isVreg()) continue;
                        auto it = f.find(br.src1.vregId);
                        if (it == f.end()) continue;
                        std::string target = it->second ? br.dest.name : br.src2.name;
                        trace("branch", fn.name, "test of v" + std::to_string(br.src1.vregId) + " in " +
                              fn.blocks[i].label + " known: br " + target, br.loc);
                        br.op = Op::BR;
                        br.src1 = Operand::label(target);
                        br.src2 = Operand::none();
                        br.dest = Operand::none();
                        changed = true;
                    }
                }
            }

            // Pass 2a: a conditional branch on a constant (if (0) { ... } kept
            // for a case label inside it) becomes a plain branch
            for (auto& blk : fn.blocks) {
                if (blk.insts.empty() || blk.insts.back().op != Op::BR_COND) continue;
                auto& br = blk.insts.back();
                bool known = false;
                int64_t v = 0;
                if (br.src1.isImm()) { known = true; v = br.src1.immVal; }
                else if (br.src1.isVreg()) {
                    for (size_t k = blk.insts.size() - 1; k-- > 0;) {
                        const auto& d = blk.insts[k];
                        if (d.dest.isVreg() && d.dest.vregId == br.src1.vregId) {
                            if (d.op == Op::CONST && d.src1.isImm()) { known = true; v = d.src1.immVal; }
                            break;
                        }
                    }
                }
                if (!known || br.dest.name.empty() || br.src2.name.empty()) continue;
                std::string target = v ? br.dest.name : br.src2.name;
                trace("branch", fn.name, "constant condition: br " + target, br.loc);
                Inst b;
                b.op = Op::BR;
                b.src1 = Operand::label(target);
                b.loc = br.loc;
                br = b;
                changed = true;
            }

            // Pass 2b: Remove redundant BR to next block (fallthrough)
            for (size_t bi = 0; bi + 1 < fn.blocks.size(); bi++) {
                auto& insts = fn.blocks[bi].insts;
                if (!insts.empty() && insts.back().op == Op::BR &&
                    insts.back().src1.name == fn.blocks[bi + 1].label) {
                    insts.pop_back();
                    changed = true;
                }
            }

            // Pass 3: Remove unreachable blocks (no predecessors except entry)
            if (fn.blocks.size() > 1) {
                // Collect all referenced labels
                std::set<std::string> referenced;
                referenced.insert(fn.blocks[0].label); // entry is always reachable
                // A label whose address is taken can be reached by goto *
                referenced.insert(fn.addressTakenLabels.begin(), fn.addressTakenLabels.end());

                for (size_t i = 0; i < fn.blocks.size(); i++) {
                    auto& block = fn.blocks[i];
                    bool hasTerminator = false;
                    for (auto& inst : block.insts) {
                        if (inst.op == Op::ADDR_LABEL) referenced.insert(inst.src1.name);
                        // (a call's data naming a label: basic45's jsr __bas_stmt / .word <next>)
                        if ((inst.op == Op::CALL || inst.op == Op::CALL_VOID) && inst.src2.kind == OperandKind::LABEL)
                            referenced.insert(inst.src2.name);
                        if (inst.op == Op::BR) {
                            referenced.insert(inst.src1.name);
                            hasTerminator = true;
                        } else if (inst.op == Op::BR_COND) {
                            referenced.insert(inst.dest.name);
                            referenced.insert(inst.src2.name);
                            hasTerminator = true;
                        } else if (inst.op == Op::SWITCH) {
                            referenced.insert(inst.src2.name);
                            for (auto& sc : inst.switchCases)
                                referenced.insert(sc.second);
                            hasTerminator = true;
                        } else if (inst.op == Op::RET || inst.op == Op::RET_VOID) {
                            hasTerminator = true;
                        }
                    }
                    // Fallthrough: if no terminator, the next block is reachable
                    if (!hasTerminator && i + 1 < fn.blocks.size()) {
                        referenced.insert(fn.blocks[i + 1].label);
                    }
                }

                // Remove blocks that aren't referenced
                auto it = fn.blocks.begin();
                while (it != fn.blocks.end()) {
                    if (!referenced.count(it->label)) {
                        trace("branch", fn.name, "dead block " + it->label + " removed");
                        it = fn.blocks.erase(it);
                        changed = true;
                    } else {
                        ++it;
                    }
                }
            }

            // Pass 4: an inlined call's join block reached only by falling
            // through from the block before it (a body with one return) is
            // part of that block: the code of two inlined calls on one value
            // in one block, where CSE reuses even cheap results (AES's
            // xtime(a) in every Multiply(a, k): the shift was computed again
            // in each join block, #1345)
            for (size_t bi = 0; bi + 1 < fn.blocks.size(); bi++) {
                Block& nb = fn.blocks[bi + 1];
                if (nb.label.rfind("inline_end", 0) != 0 || fn.addressTakenLabels.count(nb.label)) continue;
                bool term = false;
                for (const auto& in : fn.blocks[bi].insts)
                    if (in.op == Op::BR || in.op == Op::BR_COND || in.op == Op::SWITCH || in.op == Op::BR_INDIRECT ||
                        in.op == Op::RET || in.op == Op::RET_VOID) term = true;
                if (term) continue;
                bool named = false;
                for (const auto& b : fn.blocks)
                    for (const auto& in : b.insts) {
                        if ((in.op == Op::BR || in.op == Op::ADDR_LABEL) && in.src1.name == nb.label) named = true;
                        if (in.op == Op::BR_COND && (in.dest.name == nb.label || in.src2.name == nb.label)) named = true;
                        if (in.op == Op::SWITCH) {
                            if (in.src2.name == nb.label) named = true;
                            for (const auto& sc : in.switchCases) if (sc.second == nb.label) named = true;
                        }
                        if ((in.op == Op::CALL || in.op == Op::CALL_VOID) && in.src2.kind == OperandKind::LABEL &&
                            in.src2.name == nb.label) named = true;
                        for (const auto& pi : in.phiIncoming) if (pi.second == nb.label) named = true;
                    }
                if (named) continue;
                trace("branch", fn.name, "join block " + nb.label + " merged into " + fn.blocks[bi].label);
                auto& dst = fn.blocks[bi].insts;
                dst.insert(dst.end(), nb.insts.begin(), nb.insts.end());
                fn.blocks.erase(fn.blocks.begin() + (long)(bi + 1));
                changed = true;
                bi--;   // (the block may take the next join too)
            }
        }
    }
}

// ============================================================================
// LICM — Loop-Invariant Code Motion
// ============================================================================

namespace {

// Collect branch targets from a block's terminator instruction
void collectSuccessors(const Block& block, std::vector<std::string>& succs) {
    for (const auto& inst : block.insts) {
        switch (inst.op) {
            case Op::BR:
                if (!inst.src1.name.empty())
                    succs.push_back(inst.src1.name);
                break;
            case Op::BR_COND:
                // BR_COND: src1=condition, dest=true label, src2=false label
                if (!inst.dest.name.empty())
                    succs.push_back(inst.dest.name);   // true label
                if (!inst.src2.name.empty())
                    succs.push_back(inst.src2.name);   // false label
                break;
            case Op::SWITCH:
                if (!inst.src2.name.empty())
                    succs.push_back(inst.src2.name);  // default label
                for (const auto& sc : inst.switchCases)
                    succs.push_back(sc.second);
                break;
            case Op::BR_INDIRECT:
                // Computed goto — target unknown at compile time; no successors to track
                break;
            default:
                break;
        }
    }
}

// Check if an instruction is pure (no side effects) and safe to hoist
bool isHoistCandidate(Op op) {
    switch (op) {
        // CONST and FCONST are marked as hoist candidates for invariance
        // analysis (so dependents can be hoisted), but are DUPLICATED not MOVED
        // during the actual hoisting phase to avoid wasting ZP registers.
        case Op::CONST:
        case Op::FCONST:
        case Op::ADD: case Op::SUB: case Op::MUL: case Op::DIV: case Op::MOD:
        case Op::MUL_U: case Op::DIV_U: case Op::MOD_U:
        case Op::AND: case Op::OR: case Op::XOR:
        case Op::LSL: case Op::LSR: case Op::ASR:
        case Op::SHL: case Op::SHR:
        case Op::NEG: case Op::NOT:
        case Op::CMP_EQ: case Op::CMP_NE:
        case Op::CMP_LT: case Op::CMP_LE: case Op::CMP_GT: case Op::CMP_GE:
        case Op::CMP_LTU: case Op::CMP_LEU: case Op::CMP_GTU: case Op::CMP_GEU:
        case Op::SEXT: case Op::ZEXT: case Op::TRUNC:
        case Op::ADDR_GLOBAL: case Op::ADDR_LOCAL: case Op::ADDR_LABEL:
        case Op::ADDR_ELEM:
        case Op::COPY:
        case Op::FNEG:
            return true;
        default:
            return false;
    }
}

} // namespace

// The CFG of fn: successors and predecessors by block index
static void blockGraph(const Function& fn, std::vector<std::vector<size_t>>& succs,
                       std::vector<std::vector<size_t>>& preds) {
    std::map<std::string, size_t> blockIndex;
    for (size_t i = 0; i < fn.blocks.size(); i++) blockIndex[fn.blocks[i].label] = i;
    succs.assign(fn.blocks.size(), {});
    preds.assign(fn.blocks.size(), {});
    for (size_t i = 0; i < fn.blocks.size(); i++) {
        std::vector<std::string> targets;
        collectSuccessors(fn.blocks[i], targets);
        bool terminated = false;
        for (const auto& inst : fn.blocks[i].insts)
            if (inst.op == Op::BR || inst.op == Op::BR_INDIRECT || inst.op == Op::SWITCH ||
                inst.op == Op::RET || inst.op == Op::RET_VOID) terminated = true;
        if (!terminated && i + 1 < fn.blocks.size()) { succs[i].push_back(i + 1); preds[i + 1].push_back(i); }
        for (const auto& t : targets) {
            auto it = blockIndex.find(t);
            if (it != blockIndex.end()) { succs[i].push_back(it->second); preds[it->second].push_back(i); }
        }
    }
}

std::map<size_t, std::set<size_t>> naturalLoops(const Function& fn) {
    std::map<size_t, std::set<size_t>> loops;
    size_t n = fn.blocks.size();
    if (n == 0) return loops;
    std::vector<std::vector<size_t>> succs, preds;
    blockGraph(fn, succs, preds);
    // dominators (iterative; block 0 the entry; blocks it never reaches
    // dominate nothing and are in no loop)
    std::vector<bool> reach(n, false);
    std::vector<size_t> work{0};
    reach[0] = true;
    while (!work.empty()) {
        size_t b = work.back();
        work.pop_back();
        for (size_t s : succs[b]) if (!reach[s]) { reach[s] = true; work.push_back(s); }
    }
    std::vector<std::vector<bool>> dom(n, std::vector<bool>(n, true));
    dom[0].assign(n, false);
    dom[0][0] = true;
    for (bool more = true; more;) {
        more = false;
        for (size_t b = 1; b < n; b++) {
            if (!reach[b]) continue;
            std::vector<bool> d(n, true);
            bool any = false;
            for (size_t p : preds[b]) {
                if (!reach[p]) continue;
                any = true;
                for (size_t k = 0; k < n; k++) d[k] = d[k] && dom[p][k];
            }
            if (!any) d.assign(n, false);
            d[b] = true;
            if (d != dom[b]) { dom[b] = d; more = true; }
        }
    }
    // a back edge: tail -> header, header dominating tail
    for (size_t tail = 0; tail < n; tail++) {
        if (!reach[tail]) continue;
        for (size_t header : succs[tail]) {
            if (!dom[tail][header]) continue;
            std::set<size_t>& loop = loops[header];
            loop.insert(header);
            std::vector<size_t> w;
            if (loop.insert(tail).second || tail != header) w.push_back(tail);
            while (!w.empty()) {
                size_t b = w.back();
                w.pop_back();
                if (b == header) continue;
                for (size_t p : preds[b])
                    if (reach[p] && loop.insert(p).second) w.push_back(p);
            }
        }
    }
    return loops;
}

std::set<size_t> loopBlocks(const Function& fn) {
    std::set<size_t> in;
    std::map<std::string, size_t> blockIndex;
    for (size_t i = 0; i < fn.blocks.size(); i++) blockIndex[fn.blocks[i].label] = i;
    std::vector<std::vector<size_t>> succs(fn.blocks.size()), preds(fn.blocks.size());
    blockGraph(fn, succs, preds);
    for (size_t tail = 0; tail < fn.blocks.size(); tail++)
        for (size_t header : succs[tail]) {
            if (header > tail) continue;
            // the blocks that reach the back edge's source without passing its header
            std::vector<size_t> work{tail};
            std::set<size_t> loop{header, tail};
            while (!work.empty()) {
                size_t b = work.back();
                work.pop_back();
                if (b == header) continue;
                for (size_t p : preds[b])
                    if (loop.insert(p).second) work.push_back(p);
            }
            in.insert(loop.begin(), loop.end());
        }
    return in;
}

// ============================================================================
// Loop strength reduction
// ============================================================================

// An element address g[v] whose element size is not a power of 2, or v * K,
// in a loop where the variable v changes only by v = v ± c: a new variable
// w holds it, set once before the loop (the multiply there) and stepped by
// c * size right after v's update, the uses read w. v is a 16-bit local
// whose address is never taken (its value wraps as w's does); the base a
// global or a value the loop does not change. Loops innermost first.
static void slotConstsIntoPreheaders(Function& fn);
void optimizeLoopStrengthReduction(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "LoopStrengthReduction") || fn.blocks.size() < 2 || fn.staticLinkVreg >= 0) continue;
        bool asmIn = false;
        for (const auto& blk : fn.blocks)
            for (const auto& in : blk.insts) if (in.op == Op::ASM_INLINE) asmIn = true;
        if (asmIn) continue;

        // the CFG (as loopBlocks)
        size_t nb = fn.blocks.size();
        std::map<std::string, size_t> blockIndex;
        for (size_t i = 0; i < nb; i++) blockIndex[fn.blocks[i].label] = i;
        std::vector<std::vector<size_t>> succs(nb), preds(nb);
        for (size_t i = 0; i < nb; i++) {
            std::vector<std::string> targets;
            collectSuccessors(fn.blocks[i], targets);
            bool terminated = false;
            for (const auto& inst : fn.blocks[i].insts)
                if (inst.op == Op::BR || inst.op == Op::BR_INDIRECT || inst.op == Op::SWITCH ||
                    inst.op == Op::RET || inst.op == Op::RET_VOID) terminated = true;
            if (!terminated && i + 1 < nb) { succs[i].push_back(i + 1); preds[i + 1].push_back(i); }
            for (const auto& t : targets) {
                auto it = blockIndex.find(t);
                if (it != blockIndex.end()) { succs[i].push_back(it->second); preds[it->second].push_back(i); }
            }
        }
        // natural loops, one per header (the back edges' sources merged)
        std::map<size_t, std::set<size_t>> loops;
        for (size_t tail = 0; tail < nb; tail++)
            for (size_t header : succs[tail]) {
                if (header > tail) continue;
                std::vector<size_t> work{tail};
                auto& loop = loops[header];
                loop.insert(header);
                loop.insert(tail);
                while (!work.empty()) {
                    size_t b = work.back();
                    work.pop_back();
                    if (b == header) continue;
                    for (size_t p : preds[b])
                        if (loop.insert(p).second) work.push_back(p);
                }
            }
        std::vector<std::pair<size_t, std::set<size_t>>> order(loops.begin(), loops.end());
        std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second.size() < b.second.size(); });

        std::map<uint32_t, int> defCount;
        std::set<uint32_t> addrTaken;
        for (const auto& blk : fn.blocks)
            for (const auto& in : blk.insts) {
                if (in.dest.isVreg()) defCount[in.dest.vregId]++;
                if (in.op == Op::ADDR_LOCAL && in.src1.isVreg()) addrTaken.insert(in.src1.vregId);
            }
        auto isPow2 = [](int64_t k) { return k > 0 && !(k & (k - 1)); };

        for (const auto& [header, L] : order) {
            // the variables stored in the loop: how often, and each one's update
            std::map<uint32_t, int> stores;
            std::map<uint32_t, std::pair<size_t, size_t>> storeAt;   // block, index
            for (size_t bi : L)
                for (size_t ii = 0; ii < fn.blocks[bi].insts.size(); ii++) {
                    const auto& in = fn.blocks[bi].insts[ii];
                    if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.src2.isVreg() && in.args.empty()) {
                        stores[in.src2.vregId]++;
                        storeAt[in.src2.vregId] = {bi, ii};
                    }
                }
            // the header goes into the loop only when v < N (an unsigned byte
            // compare with a constant), else out of it
            auto guardedBelow = [&](uint32_t v) {
                const auto& hi = fn.blocks[header].insts;
                for (size_t k = 0; k < hi.size(); k++) {
                    const auto& br = hi[k];
                    if (br.op != Op::BR_COND || !br.src1.isVreg()) continue;
                    // (BR_COND: dest the true label, src2 the false one)
                    bool inT = blockIndex.count(br.dest.name) && L.count(blockIndex[br.dest.name]);
                    bool inF = blockIndex.count(br.src2.name) && L.count(blockIndex[br.src2.name]);
                    if (!inT || inF) return false;
                    for (size_t j = 0; j < k; j++) {
                        const auto& c = hi[j];
                        if (c.dest.isVreg() && c.dest.vregId == br.src1.vregId)
                            return defCount[c.dest.vregId] == 1 && c.op == Op::CMP_LTU && c.src1.isVreg() &&
                                   c.src1.vregId == v && c.src2.isImm() && c.src2.immVal >= 0 && c.src2.immVal <= 255;
                    }
                    return false;
                }
                return false;
            };
            // v = v ± c, the only change of v in the loop: c, else 0
            auto stepOf = [&](uint32_t v) -> int64_t {
                if (!fn.localSlotVregs.count(v) || fn.memoryVregs.count(v) || addrTaken.count(v)) return 0;
                auto vt = fn.vregTypes.find(v);
                if (vt == fn.vregTypes.end() || (vt->second != Type::I16 && vt->second != Type::I8)) return 0;
                bool byte = vt->second == Type::I8;
                // (a byte: v++ only, the loop entered at its header only while
                // v < N, so v never wraps where the loop uses it)
                if (byte && !guardedBelow(v)) return 0;
                if (stores[v] != 1) return 0;
                auto [bi, ii] = storeAt[v];
                const auto& st = fn.blocks[bi].insts[ii];
                if (st.resultType != vt->second || !st.src1.isVreg()) return 0;
                uint32_t t = st.src1.vregId;
                if (defCount[t] != 1) return 0;
                // v itself, or its copy (x++ keeps the old value) made before in the block
                auto isV = [&](const Operand& o, size_t before) {
                    if (!o.isVreg()) return false;
                    if (o.vregId == v) return true;
                    if (defCount[o.vregId] != 1) return false;
                    for (size_t k = 0; k < before; k++) {
                        const auto& d = fn.blocks[bi].insts[k];
                        if (d.dest.isVreg() && d.dest.vregId == o.vregId)
                            return (d.op == Op::COPY || d.op == Op::DEREF) && d.src1.isVreg() && d.src1.vregId == v;
                    }
                    return false;
                };
                for (size_t k = 0; k < ii; k++) {
                    const auto& d = fn.blocks[bi].insts[k];
                    if (!d.dest.isVreg() || d.dest.vregId != t) continue;
                    if ((d.op != Op::ADD && d.op != Op::SUB) || !isV(d.src1, k) ||
                        !d.src2.isImm() || d.resultType != vt->second) return 0;
                    int64_t c = d.op == Op::ADD ? d.src2.immVal : -d.src2.immVal;
                    if (byte) return (c & 0xFF) == 1 ? 1 : 0;
                    return (c & 0xFFFF) ? c : 0;
                }
                return 0;
            };
            // a base the loop does not change: a global or a temporary (a
            // local's slot as ADDR_ELEM's base may be the local array itself,
            // not its value: left alone)
            auto invariant = [&](const Operand& o) {
                if (o.kind == OperandKind::GLOBAL) return true;
                if (!o.isVreg() || fn.localSlotVregs.count(o.vregId) || fn.memoryVregs.count(o.vregId)) return false;
                if (defCount[o.vregId] != 1) return false;
                for (size_t bi : L)
                    for (const auto& in : fn.blocks[bi].insts)
                        if (in.dest.isVreg() && in.dest.vregId == o.vregId) return false;
                return true;
            };
            // the variable an index or factor is: v itself, or zext(v) of a byte v
            auto varOf = [&](const Operand& o, uint32_t& v, bool& widened) {
                if (!o.isVreg()) return false;
                widened = false;
                if (fn.localSlotVregs.count(o.vregId)) { v = o.vregId; return true; }
                if (defCount[o.vregId] != 1) return false;
                for (size_t bi : L)
                    for (const auto& d : fn.blocks[bi].insts)
                        if (d.dest.isVreg() && d.dest.vregId == o.vregId) {
                            if (d.op != Op::ZEXT || !d.src1.isVreg() || !fn.localSlotVregs.count(d.src1.vregId) ||
                                d.resultType != Type::I16) return false;
                            auto vt = fn.vregTypes.find(d.src1.vregId);
                            if (vt == fn.vregTypes.end() || vt->second != Type::I8) return false;
                            v = d.src1.vregId;
                            widened = true;
                            return true;
                        }
                return false;
            };
            // a constant factor: an immediate or a CONST
            auto constOf = [&](const Operand& o, int64_t& k) {
                if (o.isImm()) { k = o.immVal; return true; }
                if (!o.isVreg() || defCount[o.vregId] != 1) return false;
                for (const auto& blk : fn.blocks)
                    for (const auto& d : blk.insts)
                        if (d.dest.isVreg() && d.dest.vregId == o.vregId) {
                            if (d.op != Op::CONST || !d.src1.isImm()) return false;
                            k = d.src1.immVal;
                            return true;
                        }
                return false;
            };
            struct Group { uint32_t w; int64_t inc; Inst init; int64_t mul; uint32_t v; bool widened; };
            struct Copy { size_t bi; uint32_t dest, w, v; Type t; };
            std::vector<Copy> copies;
            std::vector<Group> groups;
            std::map<std::string, size_t> groupOf;
            std::map<uint32_t, std::vector<size_t>> groupsOfVar;
            for (size_t bi : L)
                for (auto& in : fn.blocks[bi].insts) {
                    if (!in.dest.isVreg()) continue;
                    uint32_t v = 0;
                    bool widened = false;
                    int64_t k = 0;
                    std::string key;
                    bool elem = in.op == Op::ADDR_ELEM;
                    if (elem && !in.args.empty() && in.args[0].isImm()) {
                        k = in.args[0].immVal;
                        // (a byte array too, #1244: a pointer stepped by 1 is one inw, not
                        // base + index into a pointer on every pass; only for a 16-bit
                        // index into a global of more than 256 bytes: a smaller one, or
                        // a byte index, is read as abs,X / abs,Y)
                        // (16-bit elements too, #1272: the index's doubling
                        // and add each pass, 15 bytes, for a step of 2)
                        if (k < 1 || (k > 2 && isPow2(k)) || !invariant(in.src1) || !varOf(in.src2, v, widened)) continue;
                        if (k <= 2) {
                            auto vt1 = fn.vregTypes.find(v);
                            if (widened || vt1 == fn.vregTypes.end() || vt1->second != Type::I16) continue;
                            // (a global of more than 256 bytes, or a pointer
                            // the loop does not change -- a temporary, its
                            // load hoisted: puff2's h->count[len], #1345)
                            const bool tempBase = in.src1.isVreg();
                            if (!tempBase) {
                                auto gv = std::find_if(mod.globals.begin(), mod.globals.end(),
                                                       [&](const Module::GlobalVar& g) { return g.name == in.src1.name; });
                                if (gv == mod.globals.end() || gv->size <= 256) continue;
                            }
                            // (16-bit elements: only where the loop reaches the
                            // array by v alone; a[j - 1] beside a[j] shares
                            // one address computed each pass, a[j] at +2)
                            bool other = false;
                            for (size_t b2 : L)
                                for (const auto& o : fn.blocks[b2].insts)
                                    if (o.op == Op::ADDR_ELEM && o.src1.kind == in.src1.kind &&
                                        (tempBase ? o.src1.vregId == in.src1.vregId : o.src1.name == in.src1.name) &&
                                        !(o.src2.isVreg() && o.src2.vregId == in.src2.vregId) &&
                                        !(o.src2.isVreg() && o.src2.vregId == v))
                                        other = true;
                            if (k == 2 && other) continue;
                        }
                        key = "e " + (in.src1.kind == OperandKind::GLOBAL ? in.src1.name : "%" + std::to_string(in.src1.vregId)) +
                              " " + std::to_string(in.elemOffset) + " " + std::to_string(k);
                    } else if ((in.op == Op::MUL || in.op == Op::MUL_U) && in.resultType == Type::I16) {
                        if (constOf(in.src2, k) && varOf(in.src1, v, widened)) {}
                        else if (constOf(in.src1, k) && varOf(in.src2, v, widened)) {}
                        else continue;
                        k &= 0xFFFF;
                        if (k <= 1 || isPow2(k)) continue;
                        key = "m " + std::to_string(k);
                    } else continue;
                    // (a 16-bit v as itself; a byte v through its zero extension,
                    // or as an element's index itself: ADDR_ELEM takes a byte
                    // index unsigned, as its extension, #548)
                    auto vt = fn.vregTypes.find(v);
                    if (vt == fn.vregTypes.end() || ((vt->second == Type::I8) != widened && !(elem && vt->second == Type::I8)))
                        continue;
                    int64_t c = stepOf(v);
                    if (!c) continue;
                    key += " %" + std::to_string(v);
                    auto g = groupOf.find(key);
                    size_t gi;
                    Type t = elem ? Type::PTR : Type::I16;
                    if (g == groupOf.end()) {
                        uint32_t w = fn.allocVreg();
                        fn.localSlotVregs.insert(w);
                        fn.vregTypes[w] = t;
                        std::string name = "__lsr_" + std::to_string(w);
                        fn.localNames[name] = w;
                        fn.localNamesOrder.push_back(name);
                        // the value before the loop: the same computation on v there
                        Inst init = in;
                        init.args.clear();
                        if (elem) {
                            init.args.push_back(Operand::imm(k, Type::I16));
                        } else {
                            init.op = Op::MUL_U;
                            init.resultType = Type::I16;
                            init.src2 = Operand::imm(k, Type::I16);
                        }
                        groups.push_back({w, (c * k) & 0xFFFF, init, k, v, widened});
                        gi = groups.size() - 1;
                        groupOf[key] = gi;
                        groupsOfVar[v].push_back(gi);
                        trace("lsr", fn.name, "v" + std::to_string(in.dest.vregId) + " = " +
                              (elem ? "ADDR_ELEM" : "MUL") + " *" + std::to_string(k) +
                              " → variable v" + std::to_string(w) + " stepped by " + std::to_string(groups[gi].inc), in.loc);
                    } else gi = g->second;
                    in.op = Op::COPY;
                    in.resultType = t;
                    in.src1 = Operand::vreg(groups[gi].w, t);
                    in.src2 = Operand::none();
                    in.args.clear();
                    in.elemOffset = 0;
                    copies.push_back({bi, in.dest.vregId, groups[gi].w, v, t});
                }
            if (groups.empty()) continue;
            // A copy of w whose every use no path from w's step reaches
            // without passing the copy (#548): the uses read w itself, the
            // copy goes (w is a variable in the base page: (w),y, no second
            // pointer per pass)
            for (const auto& cp : copies) {
                if (defCount[cp.dest] != 1 || fn.localSlotVregs.count(cp.dest)) continue;
                size_t S = storeAt[cp.v].first, D = cp.bi, Sidx = storeAt[cp.v].second;
                // the blocks reachable from the step without passing D
                std::set<size_t> reach;
                std::vector<size_t> work;
                for (size_t x : succs[S]) if (x != D && L.count(x) && reach.insert(x).second) work.push_back(x);
                while (!work.empty()) {
                    size_t x = work.back();
                    work.pop_back();
                    for (size_t y : succs[x]) if (y != D && L.count(y) && reach.insert(y).second) work.push_back(y);
                }
                bool ok = true;
                auto usesD = [&](const Operand& o) { return o.isVreg() && o.vregId == cp.dest; };
                for (size_t bi = 0; bi < nb && ok; bi++) {
                    const auto& insts = fn.blocks[bi].insts;
                    for (size_t ii = 0; ii < insts.size() && ok; ii++) {
                        const auto& x = insts[ii];
                        bool u = usesD(x.src1) || usesD(x.src2) || (x.op == Op::STORE && usesD(x.dest));
                        for (const auto& a : x.args) u = u || usesD(a);
                        for (const auto& ph : x.phiIncoming) u = u || usesD(ph.first);
                        if (!u) continue;
                        if (!L.count(bi) || reach.count(bi) || (bi == S && (bi != D || ii > Sidx))) ok = false;
                    }
                }
                if (!ok) continue;
                // (only as a value: a variable's slot as a load's or store's
                // address names the variable itself, so the copy stays for
                // those, and IRCodeGen reads (w),y through it)
                bool addrUse = false;
                for (auto& blk : fn.blocks)
                    for (auto& x : blk.insts) {
                        bool src1Addr = x.op == Op::LOAD || x.op == Op::LOAD_ZP || x.op == Op::ADDR_LOCAL;
                        bool src2Addr = x.op == Op::STORE || x.op == Op::STORE_ZP;
                        if (usesD(x.src1)) { if (src1Addr) addrUse = true; else x.src1 = Operand::vreg(cp.w, cp.t); }
                        if (usesD(x.src2)) { if (src2Addr) addrUse = true; else x.src2 = Operand::vreg(cp.w, cp.t); }
                        if (x.op == Op::STORE && usesD(x.dest)) addrUse = true;
                        for (auto& a : x.args) if (usesD(a)) a = Operand::vreg(cp.w, cp.t);
                        for (auto& ph : x.phiIncoming) if (usesD(ph.first)) addrUse = true;
                    }
                if (!addrUse)
                    for (auto& blk : fn.blocks)
                        for (auto& x : blk.insts)
                            if (x.dest.isVreg() && x.dest.vregId == cp.dest) {
                                x.op = Op::NOP;
                                x.dest = Operand::none();
                                x.src1 = Operand::none();
                            }
                trace("lsr", fn.name, "v" + std::to_string(cp.dest) + " read as v" + std::to_string(cp.w) + " itself");
            }
            std::set<uint32_t> groupVar;
            for (const auto& gv : groupsOfVar) groupVar.insert(gv.first);
            // each w stepped right after its variable's update
            for (const auto& [v, gis] : groupsOfVar) {
                auto [bi, ii] = storeAt[v];
                auto& insts = fn.blocks[bi].insts;
                std::vector<Inst> add;
                for (size_t gi : gis) {
                    const auto& g = groups[gi];
                    Type t = fn.vregTypes[g.w];
                    uint32_t tmp = fn.allocVreg();
                    fn.vregTypes[tmp] = t;
                    Inst a;
                    a.op = Op::ADD;
                    a.resultType = t;
                    a.dest = Operand::vreg(tmp, t);
                    a.src1 = Operand::vreg(g.w, t);
                    a.src2 = Operand::imm(g.inc, Type::I16);
                    a.loc = insts[ii].loc;
                    Inst s;
                    s.op = Op::STORE;
                    s.resultType = t;
                    s.src1 = Operand::vreg(tmp, t);
                    s.src2 = Operand::vreg(g.w, t);
                    s.loc = a.loc;
                    add.push_back(a);
                    add.push_back(s);
                }
                insts.insert(insts.begin() + ii + 1, add.begin(), add.end());
            }
            // each w set before the loop: at the end of each block entering it
            for (size_t p : preds[header]) {
                if (L.count(p)) continue;
                auto& insts = fn.blocks[p].insts;
                size_t at = insts.size();
                if (at && (insts[at - 1].op == Op::BR || insts[at - 1].op == Op::BR_COND ||
                           insts[at - 1].op == Op::SWITCH || insts[at - 1].op == Op::BR_INDIRECT)) {
                    at--;
                    // (a branch's compare kept next to it)
                    const auto& br = insts[at];
                    if (br.op == Op::BR_COND && at && br.src1.isVreg() && insts[at - 1].dest.isVreg() &&
                        insts[at - 1].dest.vregId == br.src1.vregId) at--;
                }
                // v's value here when the block sets it to a constant (for (v = 0; ...)):
                // the initial address or product a constant too
                bool known = false;
                int64_t kv = 0;
                for (size_t k = at; k-- > 0;) {
                    const auto& x = insts[k];
                    if ((x.op == Op::STORE || x.op == Op::STORE_ZP) && x.src2.isVreg() && groupVar.count(x.src2.vregId)) {
                        // (the last store to one of the variables: only when it is the one)
                        if (x.src1.isImm()) { known = true; kv = x.src1.immVal; }
                        else if (x.src1.isVreg() && defCount[x.src1.vregId] == 1)
                            for (size_t j = 0; j < k; j++)
                                if (insts[j].dest.isVreg() && insts[j].dest.vregId == x.src1.vregId &&
                                    insts[j].op == Op::CONST) { known = true; kv = insts[j].src1.immVal; }
                        if (known) known = groupVar.size() == 1;
                        break;
                    }
                    if (x.op == Op::CALL || x.op == Op::CALL_VOID || x.op == Op::CALL_INDIRECT) break;
                }
                std::vector<Inst> init;
                for (const auto& g : groups) {
                    Type t = fn.vregTypes[g.w];
                    uint32_t tmp = fn.allocVreg();
                    fn.vregTypes[tmp] = t;
                    Inst i0 = g.init;
                    i0.dest = Operand::vreg(tmp, t);
                    Type vt = fn.vregTypes[g.v];
                    if (g.widened || vt == Type::I8) kv &= 0xFF;
                    Operand idx = Operand::vreg(g.v, vt);
                    if (!known && g.widened) {
                        uint32_t z = fn.allocVreg();
                        fn.vregTypes[z] = Type::I16;
                        Inst ze;
                        ze.op = Op::ZEXT;
                        ze.resultType = Type::I16;
                        ze.dest = Operand::vreg(z, Type::I16);
                        ze.src1 = idx;
                        ze.loc = i0.loc;
                        init.push_back(ze);
                        idx = ze.dest;
                    }
                    if (known && i0.op == Op::ADDR_ELEM) {
                        i0.src2 = Operand::imm(kv & 0xFFFF, Type::I16);
                    } else if (known) {
                        i0.op = Op::CONST;
                        i0.src1 = Operand::imm((kv * g.mul) & 0xFFFF, Type::I16);
                        i0.src2 = Operand::none();
                    } else if (i0.op == Op::ADDR_ELEM) {
                        i0.src2 = idx;
                    } else {
                        i0.src1 = idx;
                    }
                    Inst s;
                    s.op = Op::STORE;
                    s.resultType = t;
                    s.src1 = Operand::vreg(tmp, t);
                    s.src2 = Operand::vreg(g.w, t);
                    s.loc = i0.loc;
                    init.push_back(i0);
                    init.push_back(s);
                }
                insts.insert(insts.begin() + at, init.begin(), init.end());
            }
            // (block contents changed: the counts again for the next loop)
            defCount.clear();
            for (const auto& blk : fn.blocks)
                for (const auto& in : blk.insts) if (in.dest.isVreg()) defCount[in.dest.vregId]++;
        }
        slotConstsIntoPreheaders(fn);
    }
}

// b[x + j] in a loop where b and x do not change and j does (AES's
// RoundKey[round*16 + i*4 + j]): the element's address is (b + x)[j], b + x
// computed once in the loop's preheader (#1338). Exact (addresses wrap at 16
// bits either way). Innermost loops first: b + x in an inner loop's
// preheader is split again by the loop around it. A byte j (a zero-extended
// char) is the index itself, so the code generator can put it in Y.
void optimizeAddrElemSplit(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "AddrElemSplit") || fn.blocks.size() < 2 || fn.staticLinkVreg >= 0) continue;
        std::set<uint32_t> addrTaken;
        bool asmAny = false;
        for (const auto& blk : fn.blocks)
            for (const auto& in : blk.insts) {
                if (in.op == Op::ADDR_LOCAL && in.src1.isVreg()) addrTaken.insert(in.src1.vregId);
                if (in.op == Op::ASM_INLINE) asmAny = true;
            }
        if (asmAny) continue;
        auto loops = naturalLoops(fn);
        std::vector<std::pair<size_t, std::set<size_t>>> order(loops.begin(), loops.end());
        std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second.size() < b.second.size(); });
        std::vector<std::vector<size_t>> succs, preds;
        blockGraph(fn, succs, preds);
        for (const auto& [header, L] : order) {
            // the preheader: the header's one predecessor outside the loop,
            // which goes only to it
            size_t ph = SIZE_MAX;
            int outside = 0;
            for (size_t p : preds[header])
                if (!L.count(p)) { ph = p; outside++; }
            if (outside != 1 || succs[ph].size() != 1 || succs[ph][0] != header) continue;
            // what the loop writes, and the definitions (recounted: earlier
            // splits added some)
            std::set<uint32_t> written;
            std::map<uint32_t, int> nDef;
            std::map<uint32_t, std::pair<size_t, size_t>> defAt;
            for (size_t bi = 0; bi < fn.blocks.size(); bi++)
                for (size_t ii = 0; ii < fn.blocks[bi].insts.size(); ii++) {
                    const auto& in = fn.blocks[bi].insts[ii];
                    if (in.dest.isVreg()) {
                        nDef[in.dest.vregId]++;
                        defAt[in.dest.vregId] = {bi, ii};
                        if (L.count(bi)) written.insert(in.dest.vregId);
                    }
                    if (L.count(bi) && (in.op == Op::STORE || in.op == Op::STORE_ZP) && in.src2.isVreg())
                        written.insert(in.src2.vregId);
                }
            auto invariant = [&](const Operand& o) {
                if (o.isImm() || o.kind == OperandKind::GLOBAL) return true;
                if (!o.isVreg()) return false;
                uint32_t v = o.vregId;
                return !written.count(v) && !addrTaken.count(v) && !fn.memoryVregs.count(v) && !fn.volatileVregs.count(v);
            };
            std::vector<Inst> pre;   // for the preheader
            for (size_t bi : L) {
                auto& insts = fn.blocks[bi].insts;
                for (size_t ii = 0; ii < insts.size(); ii++) {
                    Inst& in = insts[ii];
                    if (in.op != Op::ADDR_ELEM || in.resultType != Type::PTR || !in.dest.isVreg() ||
                        in.args.size() != 1 || !in.args[0].isImm() || !in.src2.isVreg() || !invariant(in.src1))
                        continue;
                    if (in.src1.isVreg() && (fn.localSlotVregs.count(in.src1.vregId) && fn.memoryVregs.count(in.src1.vregId)))
                        continue;
                    uint32_t x = in.src2.vregId;
                    if (nDef[x] != 1 || !defAt.count(x) || !L.count(defAt[x].first)) continue;
                    const Inst& add = fn.blocks[defAt[x].first].insts[defAt[x].second];
                    if (add.op != Op::ADD || add.resultType != Type::I16) continue;
                    Operand inv, var;
                    if (invariant(add.src1) && !invariant(add.src2)) { inv = add.src1; var = add.src2; }
                    else if (invariant(add.src2) && !invariant(add.src1)) { inv = add.src2; var = add.src1; }
                    else continue;
                    if (inv.isImm()) continue;   // (a constant: the element offset's)
                    // j zero-extended from a byte, in this block before the
                    // access with no write of j between: j itself
                    if (var.isVreg() && nDef[var.vregId] == 1 && defAt.count(var.vregId) && defAt[var.vregId].first == bi &&
                        defAt[var.vregId].second < ii) {
                        const Inst& z = insts[defAt[var.vregId].second];
                        if (z.op == Op::ZEXT && z.src1.isVreg() && fn.vregTypes.count(z.src1.vregId) &&
                            fn.vregTypes[z.src1.vregId] == Type::I8) {
                            bool clean = true;
                            for (size_t k = defAt[var.vregId].second + 1; k < ii && clean; k++) {
                                const Inst& w = insts[k];
                                if ((w.dest.isVreg() && w.dest.vregId == z.src1.vregId) ||
                                    ((w.op == Op::STORE || w.op == Op::STORE_ZP) && w.src2.isVreg() && w.src2.vregId == z.src1.vregId) ||
                                    w.op == Op::CALL || w.op == Op::CALL_VOID || w.op == Op::CALL_INDIRECT)
                                    clean = false;
                            }
                            if (clean) var = Operand::vreg(z.src1.vregId, Type::I8);
                        }
                    }
                    Inst r;
                    r.op = Op::ADDR_ELEM;
                    r.resultType = Type::PTR;
                    r.dest = Operand::vreg(fn.allocVreg(), Type::PTR);
                    fn.vregTypes[r.dest.vregId] = Type::PTR;
                    r.src1 = in.src1;
                    r.src2 = inv;
                    r.args = in.args;
                    r.loc = in.loc;
                    trace("addrsplit", fn.name, "v" + std::to_string(in.dest.vregId) + " = b[x + j] → (b + x)[j], b + x v" +
                          std::to_string(r.dest.vregId) + " before the loop", in.loc);
                    in.src1 = r.dest;
                    in.src2 = var;
                    pre.push_back(r);
                }
            }
            if (pre.empty()) continue;
            auto& pi = fn.blocks[ph].insts;
            size_t at = pi.size();
            if (at && (pi.back().op == Op::BR || pi.back().op == Op::BR_COND)) at--;
            pi.insert(pi.begin() + at, pre.begin(), pre.end());
        }
    }
}

// A pointer variable the loop steps by a constant (p = p + c, as
// LoopStrengthReduction's &b[k][0]) whose every read in it is p[i], one i
// the loop does not change (b[k][j] in the k loop): i's offset added to p
// once before the loop, the reads p itself (#1272: no doubling of j on
// every pass). p read nowhere else.
static void foldInvariantIndex(Function& fn);
void optimizeLoopIndexFold(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "LoopIndexFold") || fn.staticLinkVreg >= 0) continue;
        foldInvariantIndex(fn);
    }
}

static void foldInvariantIndex(Function& fn) {
    if (fn.blocks.size() < 2) return;
    std::set<uint32_t> addrTaken;
    for (const auto& blk : fn.blocks)
        for (const auto& in : blk.insts)
            if (in.op == Op::ADDR_LOCAL && in.src1.isVreg()) addrTaken.insert(in.src1.vregId);
    auto plainSlot = [&](uint32_t v) {
        return fn.localSlotVregs.count(v) && !fn.memoryVregs.count(v) && !fn.volatileVregs.count(v) &&
               !addrTaken.count(v);
    };
    for (bool again = true; again;) {
        again = false;
        auto loops = naturalLoops(fn);
        std::vector<std::pair<size_t, std::set<size_t>>> order(loops.begin(), loops.end());
        std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second.size() < b.second.size(); });
        std::vector<std::vector<size_t>> succs, preds;
        blockGraph(fn, succs, preds);
        std::map<uint32_t, int> defCount;
        for (const auto& blk : fn.blocks)
            for (const auto& in : blk.insts) if (in.dest.isVreg()) defCount[in.dest.vregId]++;
        for (const auto& [header, L] : order) {
            bool asmIn = false;
            std::map<uint32_t, int> storedIn;   // the slots the loop stores
            for (size_t bi : L)
                for (const auto& in : fn.blocks[bi].insts) {
                    if (in.op == Op::ASM_INLINE) asmIn = true;
                    if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.src2.isVreg()) storedIn[in.src2.vregId]++;
                }
            if (asmIn) continue;
            for (auto [p, nStores] : storedIn) {
                if (nStores != 1 || !plainSlot(p)) continue;
                auto pt = fn.vregTypes.find(p);
                if (pt == fn.vregTypes.end() || pt->second != Type::PTR) continue;
                // every appearance of p: its step and p[i] in the loop, stores outside it
                bool ok = true;
                uint32_t stepTmp = 0;
                const Inst* elem = nullptr;
                std::vector<std::pair<size_t, size_t>> elems;
                auto isP = [&](const Operand& o) { return o.isVreg() && o.vregId == p; };
                for (size_t bi = 0; bi < fn.blocks.size() && ok; bi++) {
                    bool in = L.count(bi);
                    const auto& insts = fn.blocks[bi].insts;
                    for (size_t ii = 0; ii < insts.size() && ok; ii++) {
                        const auto& x = insts[ii];
                        bool any = isP(x.src1) || isP(x.src2) || isP(x.dest);
                        for (const auto& a : x.args) any = any || isP(a);
                        for (const auto& ph : x.phiIncoming) any = any || isP(ph.first);
                        if (!any) continue;
                        if (x.op == Op::STORE && isP(x.src2) && !isP(x.src1) && !isP(x.dest) && x.args.empty()) {
                            if (in) {
                                if (!x.src1.isVreg()) ok = false;
                                else stepTmp = x.src1.vregId;
                            }
                            continue;
                        }
                        bool extra = isP(x.dest) || !x.phiIncoming.empty() || isP(x.src2);
                        for (const auto& a : x.args) extra = extra || isP(a);
                        if (!in || extra) { ok = false; break; }
                        if (x.op == Op::ADD && x.src2.isImm() && x.dest.isVreg()) continue;   // (the step: below)
                        if (x.op == Op::ADDR_ELEM && x.args.size() == 1 && x.args[0].isImm() && x.dest.isVreg() &&
                            x.src2.isVreg()) {
                            if (elem && (elem->src2.vregId != x.src2.vregId || elem->args[0].immVal != x.args[0].immVal ||
                                         elem->elemOffset != x.elemOffset)) { ok = false; break; }
                            elem = &x;
                            elems.push_back({bi, ii});
                            continue;
                        }
                        ok = false;
                    }
                }
                if (!ok || !elem || !stepTmp || defCount[stepTmp] != 1) continue;
                // the step: stepTmp = p + c, p's store its only reader
                bool stepOk = false;
                int stepReads = 0;
                for (const auto& blk : fn.blocks)
                    for (const auto& x : blk.insts) {
                        if (x.dest.isVreg() && x.dest.vregId == stepTmp)
                            stepOk = L.count(&blk - &fn.blocks[0]) && x.op == Op::ADD && isP(x.src1) && x.src2.isImm();
                        auto r = [&](const Operand& o) { return o.isVreg() && o.vregId == stepTmp; };
                        if (r(x.src1) || r(x.src2) || (x.dest.isVreg() && x.op == Op::STORE && r(x.dest))) stepReads++;
                        for (const auto& a : x.args) if (r(a)) stepReads++;
                        for (const auto& ph : x.phiIncoming) if (r(ph.first)) stepReads++;
                    }
                if (!stepOk || stepReads != 1) continue;
                // the index: a local the loop does not set
                uint32_t iv = elem->src2.vregId;
                if (!plainSlot(iv) || storedIn.count(iv)) continue;
                auto it = fn.vregTypes.find(iv);
                if (it == fn.vregTypes.end() || (it->second != Type::I8 && it->second != Type::I16)) continue;
                // the ways in from outside: each adds the offset in
                std::vector<size_t> ins;
                for (size_t pb : preds[header]) if (!L.count(pb)) ins.push_back(pb);
                if (ins.empty()) continue;
                Inst proto = *elem;
                // i below N where p's start is set (pb): an enclosing loop
                // entered only while i < N (an unsigned compare with a
                // constant in its header), i set in it nowhere a path to pb
                // takes without passing that test. Then i * size fits a byte
                // (no carry into a high byte to add)
                auto boundAt = [&](size_t pb) -> int64_t {
                    const std::set<size_t>* L2 = nullptr;
                    size_t h2 = 0;
                    for (const auto& [h, LL] : loops)
                        if (h != header && LL.count(pb) && LL.count(header) && h != pb &&
                            (!L2 || LL.size() < L2->size())) { L2 = &LL; h2 = h; }
                    if (!L2) return -1;
                    const auto& hi = fn.blocks[h2].insts;
                    if (hi.empty() || hi.back().op != Op::BR_COND || !hi.back().src1.isVreg()) return -1;
                    const auto& br = hi.back();
                    auto bi1 = std::find_if(fn.blocks.begin(), fn.blocks.end(), [&](const Block& b) { return b.label == br.dest.name; });
                    auto bi2 = std::find_if(fn.blocks.begin(), fn.blocks.end(), [&](const Block& b) { return b.label == br.src2.name; });
                    if (bi1 == fn.blocks.end() || bi2 == fn.blocks.end()) return -1;
                    if (!L2->count(bi1 - fn.blocks.begin()) || L2->count(bi2 - fn.blocks.begin())) return -1;
                    int64_t n = -1;
                    for (const auto& c : hi)
                        if (c.dest.isVreg() && c.dest.vregId == br.src1.vregId) {
                            if (defCount[c.dest.vregId] == 1 && c.op == Op::CMP_LTU && c.src1.isVreg() &&
                                c.src1.vregId == iv && c.src2.isImm() && c.src2.immVal > 0 && c.src2.immVal <= 0xFFFF)
                                n = c.src2.immVal;
                            else return -1;
                        }
                    if (n < 0) return -1;
                    // (the header's own stores of i before its test, and every store's way to pb)
                    for (size_t bi : *L2)
                        for (const auto& x : fn.blocks[bi].insts) {
                            if (!((x.op == Op::STORE || x.op == Op::STORE_ZP) && x.src2.isVreg() && x.src2.vregId == iv) &&
                                !(x.dest.isVreg() && x.dest.vregId == iv))
                                continue;
                            if (bi == pb || bi == h2) return -1;
                            std::set<size_t> seen;
                            std::vector<size_t> w;
                            for (size_t y : succs[bi]) if (y != h2 && seen.insert(y).second) w.push_back(y);
                            while (!w.empty()) {
                                size_t y = w.back();
                                w.pop_back();
                                if (y == pb) return -1;
                                for (size_t z : succs[y]) if (z != h2 && seen.insert(z).second) w.push_back(z);
                            }
                        }
                    return n - 1;
                };
                for (size_t pb : ins) {
                    auto& insts = fn.blocks[pb].insts;
                    size_t at = insts.size();
                    if (at && (insts[at - 1].op == Op::BR || insts[at - 1].op == Op::BR_COND ||
                               insts[at - 1].op == Op::SWITCH || insts[at - 1].op == Op::BR_INDIRECT)) {
                        at--;
                        const auto& br = insts[at];
                        if (br.op == Op::BR_COND && at && br.src1.isVreg() && insts[at - 1].dest.isVreg() &&
                            insts[at - 1].dest.vregId == br.src1.vregId) at--;
                    }
                    uint32_t t = fn.allocVreg();
                    fn.vregTypes[t] = Type::PTR;
                    Inst a = proto;
                    a.dest = Operand::vreg(t, Type::PTR);
                    a.src1 = Operand::vreg(p, Type::PTR);
                    // p just set here to a global's address (p = &b[0][0]): its
                    // element, that store gone (p set again before any read)
                    size_t deadStore = SIZE_MAX;
                    for (size_t k = at; k-- > 0;) {
                        const auto& x = insts[k];
                        if (x.op == Op::STORE && isP(x.src2)) {
                            deadStore = k;
                            if (x.src1.isVreg() && defCount[x.src1.vregId] == 1)
                                for (size_t j = 0; j < k; j++)
                                    if (insts[j].dest.isVreg() && insts[j].dest.vregId == x.src1.vregId &&
                                        insts[j].src1.kind == OperandKind::GLOBAL) {
                                        const auto& d = insts[j];
                                        if (d.op == Op::COPY && proto.elemOffset == 0) {
                                            a.src1 = d.src1;
                                        } else if (d.op == Op::ADDR_ELEM && d.src2.isImm() && d.args.size() == 1 &&
                                                   d.args[0].isImm() && proto.elemOffset == 0) {
                                            // (&g[c]: g, c's bytes its offset)
                                            int64_t off = d.elemOffset + d.src2.immVal * d.args[0].immVal;
                                            if (off >= 0 && off <= 0x7FFF) { a.src1 = d.src1; a.elemOffset = (int)off; }
                                        }
                                    }
                            break;
                        }
                        if (x.op == Op::CALL || x.op == Op::CALL_VOID || x.op == Op::CALL_INDIRECT ||
                            x.op == Op::ASM_INLINE || isP(x.src1) || isP(x.src2)) break;
                    }
                    if (a.src1.kind == OperandKind::GLOBAL && deadStore != SIZE_MAX) {
                        insts[deadStore].op = Op::NOP;
                        insts[deadStore].src1 = Operand::none();
                        insts[deadStore].src2 = Operand::none();
                    }
                    // a byte's offset in a byte (i * size below 256): shifted
                    // there, the element of that byte
                    int64_t sz = proto.args[0].immVal;
                    int64_t mx = fn.vregTypes[iv] == Type::I8 && sz > 1 && !(sz & (sz - 1)) ? boundAt(pb) : -1;
                    std::vector<Inst> pre;
                    if (mx >= 0 && mx * sz <= 255) {
                        int sh = 0;
                        while ((1LL << sh) < sz) sh++;
                        uint32_t b = fn.allocVreg();
                        fn.vregTypes[b] = Type::I8;
                        Inst shl;
                        shl.op = Op::SHL;
                        shl.resultType = Type::I8;
                        shl.dest = Operand::vreg(b, Type::I8);
                        shl.src1 = Operand::vreg(iv, Type::I8);
                        shl.src2 = Operand::imm(sh, Type::I8);
                        shl.loc = a.loc;
                        pre.push_back(shl);
                        a.src2 = shl.dest;
                        a.args[0] = Operand::imm(1, Type::I16);
                    }
                    if (!pre.empty()) {
                        insts.insert(insts.begin() + at, pre.begin(), pre.end());
                        at += pre.size();
                    }
                    Inst s;
                    s.op = Op::STORE;
                    s.resultType = Type::PTR;
                    s.src1 = Operand::vreg(t, Type::PTR);
                    s.src2 = Operand::vreg(p, Type::PTR);
                    s.loc = a.loc;
                    insts.insert(insts.begin() + at, {a, s});
                }
                for (auto [bi, ii] : elems) {
                    auto& x = fn.blocks[bi].insts[ii];
                    x.op = Op::COPY;
                    x.resultType = Type::PTR;
                    x.src1 = Operand::vreg(p, Type::PTR);
                    x.src2 = Operand::none();
                    x.args.clear();
                    x.elemOffset = 0;
                }
                trace("loop-index-fold", fn.name, "v" + std::to_string(p) + "[v" + std::to_string(iv) +
                      "]: the index added before the loop, read as v" + std::to_string(p), proto.loc);
                again = true;
                break;
            }
            if (again) break;   // (the blocks changed: the loops again)
        }
    }
}

// A loop's preheader (LICM's, LoopStrengthReduction's: the starting
// pointer &a[k][0]) reading a local that the one block before it has just
// set to a constant (k = 0 for an inner loop): the constant read instead,
// for the later passes to fold (no multiply of 0 at run time)
static void slotConstsIntoPreheaders(Function& fn) {
    for (size_t b = 1; b < fn.blocks.size(); b++) {
        Block& ph = fn.blocks[b];
        if (ph.label.size() < 3 || ph.label.compare(ph.label.size() - 3, 3, "_ph") != 0) continue;
        if (fn.addressTakenLabels.count(ph.label)) continue;
        // its one way in: the block before it (falling in or branching to it)
        bool other = false;
        for (size_t k = 0; k < fn.blocks.size() && !other; k++)
            for (const auto& i : fn.blocks[k].insts) {
                bool to = (i.op == Op::BR && i.src1.name == ph.label) ||
                          (i.op == Op::BR_COND && (i.dest.name == ph.label || i.src2.name == ph.label));
                if (i.op == Op::SWITCH) {
                    if (i.src2.name == ph.label) to = true;
                    for (const auto& sc : i.switchCases) if (sc.second == ph.label) to = true;
                }
                if (i.op == Op::BR_INDIRECT) to = true;
                if (to && (k != b - 1 || i.op != Op::BR)) other = true;
            }
        if (other) continue;
        const Block& P = fn.blocks[b - 1];
        std::map<uint32_t, int64_t> constOf;   // CONST vregs of P
        std::map<uint32_t, int64_t> known;     // slot -> the constant it was set to
        for (const auto& i : P.insts) {
            if (i.op == Op::CONST && i.dest.isVreg() && i.src1.isImm()) constOf[i.dest.vregId] = i.src1.immVal;
            if (i.op == Op::CALL || i.op == Op::CALL_VOID || i.op == Op::CALL_INDIRECT || i.op == Op::ASM_INLINE) {
                known.clear();
                continue;
            }
            if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg()) {
                uint32_t v = i.src2.vregId;
                known.erase(v);
                if (i.op == Op::STORE && i.args.empty() && fn.localSlotVregs.count(v) && !fn.memoryVregs.count(v) &&
                    !fn.volatileVregs.count(v)) {
                    if (i.src1.isImm()) known[v] = i.src1.immVal;
                    else if (i.src1.isVreg() && constOf.count(i.src1.vregId)) known[v] = constOf[i.src1.vregId];
                }
            }
            if (i.dest.isVreg()) known.erase(i.dest.vregId);
        }
        if (known.empty()) continue;
        for (auto& i : ph.insts) {
            if (i.op == Op::CALL || i.op == Op::CALL_VOID || i.op == Op::CALL_INDIRECT || i.op == Op::ASM_INLINE) break;
            auto sub = [&](Operand& o) {
                if (!o.isVreg()) return;
                auto it = known.find(o.vregId);
                if (it != known.end() && (o.type == Type::I8 || o.type == Type::I16)) {
                    trace("slotconst", fn.name, ph.label + ": %" + std::to_string(o.vregId) + " = " +
                          std::to_string(it->second), i.loc);
                    o = Operand::imm(it->second, o.type);
                }
            };
            if (i.op == Op::ADDR_ELEM || i.op == Op::ADD || i.op == Op::SUB || i.op == Op::MUL ||
                i.op == Op::SHL || i.op == Op::LSL) {
                sub(i.src2);
                if (i.op != Op::ADDR_ELEM) sub(i.src1);
            }
            if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg()) known.erase(i.src2.vregId);
            if (i.dest.isVreg()) known.erase(i.dest.vregId);
        }
    }
}

void optimizeLICM(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "LICM")) continue;
        // Restart loop: after inserting a pre-header block, indices shift,
        // so we rebuild the CFG and scan for the next back-edge.
        bool restart = true;
        int maxPasses = 32; // safety limit for deeply nested loops
        while (restart && --maxPasses > 0) {
            restart = false;
            if (fn.blocks.size() < 2) break;

        // Build block index: label → position in fn.blocks
        std::map<std::string, size_t> blockIndex;
        for (size_t i = 0; i < fn.blocks.size(); i++) {
            blockIndex[fn.blocks[i].label] = i;
        }

        // Build successor/predecessor maps
        std::vector<std::vector<size_t>> succs(fn.blocks.size());
        std::vector<std::vector<size_t>> preds(fn.blocks.size());
        for (size_t i = 0; i < fn.blocks.size(); i++) {
            std::vector<std::string> targets;
            collectSuccessors(fn.blocks[i], targets);

            // If the block has no explicit branch/return, it falls through
            // to the next block (implicit edge)
            if (targets.empty() && i + 1 < fn.blocks.size()) {
                bool hasTerminator = false;
                for (const auto& inst : fn.blocks[i].insts) {
                    if (inst.op == Op::BR || inst.op == Op::BR_COND ||
                        inst.op == Op::BR_INDIRECT || inst.op == Op::SWITCH ||
                        inst.op == Op::RET || inst.op == Op::RET_VOID) {
                        hasTerminator = true;
                        break;
                    }
                }
                if (!hasTerminator) {
                    succs[i].push_back(i + 1);
                    preds[i + 1].push_back(i);
                }
            }

            for (const auto& t : targets) {
                auto it = blockIndex.find(t);
                if (it != blockIndex.end()) {
                    succs[i].push_back(it->second);
                    preds[it->second].push_back(i);
                }
            }
        }

        // Find back-edges: edge i→j where j <= i (target is at or before source
        // in block order; works for structured code from cc45)
        struct BackEdge { size_t from; size_t to; };
        std::vector<BackEdge> backEdges;
        for (size_t i = 0; i < fn.blocks.size(); i++) {
            for (size_t s : succs[i]) {
                if (s <= i) {
                    backEdges.push_back({i, s});
                }
            }
        }

        if (backEdges.empty()) break;

        // Process back-edges. If we hoist anything, restart.
        for (const auto& be : backEdges) {
            size_t header = be.to;
            size_t tail = be.from;

            // Skip pre-header blocks we already inserted
            if (fn.blocks[header].label.find("_ph") != std::string::npos) continue;

            std::set<size_t> loopBlocks;
            loopBlocks.insert(header);

            if (header != tail) {
                // Reverse DFS from tail, collecting blocks that reach tail
                // without passing through header
                std::vector<size_t> worklist;
                loopBlocks.insert(tail);
                worklist.push_back(tail);

                while (!worklist.empty()) {
                    size_t b = worklist.back();
                    worklist.pop_back();
                    for (size_t p : preds[b]) {
                        if (loopBlocks.find(p) == loopBlocks.end()) {
                            loopBlocks.insert(p);
                            worklist.push_back(p);
                        }
                    }
                }
            }

            if (loopBlocks.size() < 2) continue; // trivial loop, skip

            // Collect all vregs defined inside the loop, and
            // local slot vregs that are STORED TO inside the loop.
            // Local slots are memory locations (stack variables). Even though the
            // slot vreg (address) is defined outside the loop, reads from mutated
            // slots are NOT loop-invariant.
            std::set<uint32_t> loopDefinedVregs;
            std::set<uint32_t> loopMutatedSlots;
            bool loopWritesMemory = false;   // a call, asm or store through a pointer
            for (size_t bi : loopBlocks) {
                for (const auto& inst : fn.blocks[bi].insts) {
                    if (inst.dest.isVreg()) {
                        loopDefinedVregs.insert(inst.dest.vregId);
                    }
                    // STORE to a local slot vreg mutates that variable
                    if ((inst.op == Op::STORE || inst.op == Op::STORE_ZP) &&
                        inst.src2.isVreg() && fn.localSlotVregs.count(inst.src2.vregId)) {
                        loopMutatedSlots.insert(inst.src2.vregId);
                    } else if ((inst.op == Op::STORE || inst.op == Op::STORE_ZP ||
                                inst.op == Op::CALL || inst.op == Op::CALL_VOID ||
                                inst.op == Op::CALL_INDIRECT || inst.op == Op::ASM_INLINE ||
                                inst.op == Op::CPU_REG_WRITE) && !purityOf(mod, inst)) {
                        loopWritesMemory = true;
                    }
                }
            }
            // A variable whose address is taken changes through such a write
            if (loopWritesMemory) {
                for (const auto& blk : fn.blocks)
                    for (const auto& inst : blk.insts)
                        if (inst.op == Op::ADDR_LOCAL && inst.src1.isVreg())
                            loopMutatedSlots.insert(inst.src1.vregId);
                for (uint32_t v : fn.memoryVregs) loopMutatedSlots.insert(v);
            }
            // Vregs are not SSA: only an instruction that is its destination's
            // one definition can move
            std::map<uint32_t, int> defCount;
            for (const auto& blk : fn.blocks)
                for (const auto& inst : blk.insts)
                    if (inst.dest.isVreg()) defCount[inst.dest.vregId]++;
            // Loads through restrict parameters (Issue #77): what one points to
            // changes in the loop only by a store through it (or a pointer
            // made from it), through an unknown pointer, a call or asm --
            // not by stores into globals or through other restrict pointers
            const std::set<uint32_t> restrictSlots = restrictParams(fn);
            std::map<uint32_t, const Inst*> defOf;
            for (const auto& blk : fn.blocks)
                for (const auto& inst : blk.insts)
                    if (inst.dest.isVreg()) defOf[inst.dest.vregId] = &inst;
            std::set<long> restrictWritten;   // their objects the loop writes (-1: any)
            if (!restrictSlots.empty())
                for (size_t bi : loopBlocks)
                    for (const auto& inst : fn.blocks[bi].insts) {
                        if (purityOf(mod, inst)) continue;
                        bool st = inst.op == Op::STORE || inst.op == Op::STORE_ZP;
                        if (st && inst.src2.isVreg() && fn.localSlotVregs.count(inst.src2.vregId) &&
                            !fn.memoryVregs.count(inst.src2.vregId))
                            continue;   // (a variable)
                        if (st) {
                            long r = addressRoot(inst.src2, restrictSlots, defCount, defOf);
                            if (r != -2) restrictWritten.insert(r);
                        } else if (inst.op == Op::CALL || inst.op == Op::CALL_VOID || inst.op == Op::CALL_INDIRECT ||
                                   inst.op == Op::ASM_INLINE || inst.op == Op::CPU_REG_WRITE || inst.op == Op::BR_INDIRECT) {
                            restrictWritten.insert(-1);
                        }
                    }
            // Under -fstrict-aliasing, a typed load (Inst::aliasClass 1-7)
            // in a loop with no call, inline asm or other write of memory
            // than stores of other classes (each its class known, not a
            // byte's): no store in the loop writes what it reads (h->count
            // in puff2's decode, stored to are s's ints and long, #1345)
            std::set<uint8_t> tbaaWritten;
            bool tbaaAny = !runOn(fn, "StrictAliasing");
            for (size_t bi : loopBlocks)
                for (const auto& inst : fn.blocks[bi].insts) {
                    if (tbaaAny) break;
                    if (purityOf(mod, inst)) continue;
                    if (inst.op == Op::STORE) {
                        if (inst.src2.isVreg() && fn.localSlotVregs.count(inst.src2.vregId) &&
                            !fn.memoryVregs.count(inst.src2.vregId))
                            continue;   // (a variable)
                        if (inst.aliasClass == 0 || inst.aliasClass == 8) tbaaAny = true;
                        else tbaaWritten.insert(inst.aliasClass);
                    } else if (!memoryNeutral(inst.op)) {
                        tbaaAny = true;
                    }
                }
            auto tbaaLoad = [&](const Inst& inst) {
                return !tbaaAny && inst.op == Op::LOAD && inst.args.empty() && inst.aliasClass >= 1 &&
                       inst.aliasClass <= 7 && !tbaaWritten.count(inst.aliasClass);
            };
            auto restrictLoad = [&](const Inst& inst) {
                if (inst.op != Op::LOAD || !inst.args.empty() || restrictSlots.empty() || restrictWritten.count(-1))
                    return false;
                long r = addressRoot(inst.src1, restrictSlots, defCount, defOf);
                return r >= 0 && !restrictWritten.count(r);
            };

            // Iteratively find loop-invariant instructions.
            // An instruction is invariant if:
            //   1. It is a pure (side-effect-free) operation
            //   2. All its source operands are either:
            //      - Constants/immediates/globals
            //      - Defined outside the loop (and not a mutated local slot)
            //      - Defined by another already-identified invariant instruction
            //   3. No source reads a local slot mutated inside the loop
            //   4. Its dest vreg is not a local slot or memory-pinned vreg
            std::set<uint32_t> invariantVregs;
            // vregs with one definition, a constant
            std::map<uint32_t, int64_t> loopConsts = singleDefConsts(fn);
            bool changed = true;
            while (changed) {
                changed = false;
                for (size_t bi : loopBlocks) {
                    for (const auto& inst : fn.blocks[bi].insts) {
                        if (!inst.dest.isVreg()) continue;
                        if (invariantVregs.count(inst.dest.vregId)) continue;
                        // A call of a const function, or of a pure one in a
                        // loop that writes no memory (Issue #76): only from
                        // the header, which runs whenever the loop is entered
                        // (one in a conditional block, or in a loop that
                        // runs no times, would then run when it did not)
                        const int purity = purityOf(mod, inst);
                        const bool pureCall = purity && inst.op == Op::CALL && bi == header &&
                                              (purity == 2 || !loopWritesMemory);
                        if (!isHoistCandidate(inst.op) && !pureCall && !restrictLoad(inst) && !tbaaLoad(inst)) continue;
                        // A global's address (+ a constant) costs nothing where it
                        // is used (name+off): hoisted, it and the address arithmetic
                        // on it would be variables live across the loop (across its
                        // calls in memory, copied to zero page for each use)
                        if (inst.op == Op::ADDR_GLOBAL ||
                            ((inst.op == Op::ADD || inst.op == Op::SUB) && inst.src1.kind == OperandKind::GLOBAL &&
                             inst.src2.isImm()))
                            continue;
                        // A pointer parameter + a byte constant used only as a
                        // load's or store's address: the code generator reads it as
                        // (p),y with Y = the constant, nothing to compute; hoisted, it
                        // is a pointer of its own made on every call and kept across
                        // the loop (puff2's s->bitcnt, s->incnt: six in bits(), #1345)
                        if (inst.op == Op::ADD && inst.src1.isVreg() && inst.src1.vregId < fn.paramTypes.size() &&
                            fn.paramTypes[inst.src1.vregId] == Type::PTR && inst.src2.isImm() &&
                            !fn.restrictVregs.count(inst.src1.vregId) &&   // (a restrict pointer's loads are hoisted: their address with them)
                            inst.src2.immVal >= 0 && inst.src2.immVal < 256 && inst.dest.isVreg()) {
                            const uint32_t d = inst.dest.vregId;
                            bool addrOnly = true;
                            for (const auto& b2 : fn.blocks)
                                for (const auto& u : b2.insts) {
                                    auto is = [&](const Operand& o) { return o.isVreg() && o.vregId == d; };
                                    bool asAddr = (u.op == Op::LOAD && is(u.src1) && !is(u.src2)) ||
                                                  (u.op == Op::STORE && is(u.src2) && !is(u.src1));
                                    if (asAddr) continue;
                                    if (is(u.src1) || is(u.src2)) addrOnly = false;
                                    for (const auto& a : u.args) if (is(a)) addrOnly = false;
                                }
                            if (addrOnly) continue;
                        }
                        // An element of a static array by a byte index: the code
                        // generator reads it as name+off,y (a byte stride, or an
                        // array of at most 256 bytes); hoisted, the element's
                        // address would be a pointer kept across the loop and
                        // copied to zero page for each use (#549)
                        if (inst.op == Op::ADDR_ELEM && inst.src1.kind == OperandKind::GLOBAL && inst.src2.isVreg() &&
                            inst.src2.type == Type::I8 && !inst.args.empty() && inst.elemOffset >= 0 &&
                            inst.elemOffset < 256) {
                            int stride = (int)inst.args[0].immVal;
                            int size = 0;
                            for (const auto& g : mod.globals)
                                if (g.name == inst.src1.name) { size = g.addressSpace == 0 ? g.size : 0; break; }
                            if (!size) {
                                auto es = mod.externSizes.find(inst.src1.name);
                                if (es != mod.externSizes.end() && !mod.zpExterns.count(inst.src1.name)) size = es->second;
                            }
                            if (stride == 1 || (size > 0 && size <= 256 && (stride == 2 || stride == 4))) continue;
                        }
                        // Likewise anything computed from constants alone (a
                        // conversion of a constant): only an instruction with a
                        // variable operand (k * 7) is worth a variable
                        if (inst.op != Op::CONST && inst.op != Op::FCONST && !pureCall) {
                            bool hasVar = false;
                            auto isVar = [&](const Operand& o) {
                                return o.isVreg() && !loopConsts.count(o.vregId);
                            };
                            if (isVar(inst.src1) || isVar(inst.src2)) hasVar = true;
                            for (const auto& a : inst.args) if (isVar(a)) hasVar = true;
                            if (!hasVar) continue;
                        }

                        // Don't hoist local slot vregs (they represent stack addresses)
                        if (fn.localSlotVregs.count(inst.dest.vregId)) continue;
                        // Don't hoist memory-pinned vregs (volatile, address-taken)
                        if (fn.memoryVregs.count(inst.dest.vregId)) continue;
                        if (defCount[inst.dest.vregId] != 1) continue;

                        auto isInvariantOrExternal = [&](const Operand& op) -> bool {
                            if (op.isNone() || op.isImm()) return true;
                            if (op.kind == OperandKind::GLOBAL || op.kind == OperandKind::LABEL) return true;
                            if (op.isVreg()) {
                                // Local slot mutated inside the loop → value changes each iteration
                                if (loopMutatedSlots.count(op.vregId))
                                    return false;
                                // Defined outside loop?
                                if (loopDefinedVregs.find(op.vregId) == loopDefinedVregs.end())
                                    return true;
                                // Defined by another invariant instruction?
                                if (invariantVregs.count(op.vregId))
                                    return true;
                                return false;
                            }
                            return true;
                        };

                        if (isInvariantOrExternal(inst.src1) && isInvariantOrExternal(inst.src2)) {
                            // Also check args (for ADDR_ELEM etc.)
                            bool allArgsOk = true;
                            for (const auto& arg : inst.args) {
                                if (!isInvariantOrExternal(arg)) { allArgsOk = false; break; }
                            }
                            if (allArgsOk) {
                                invariantVregs.insert(inst.dest.vregId);
                                changed = true;
                            }
                        }
                    }
                }
            }

            if (invariantVregs.empty()) continue;

            // Collect invariant CONST definitions (for duplication, not movement).
            // CONST instructions stay in the loop body but are duplicated in the
            // pre-header so that hoisted dependents can reference them.
            // So is the zero extension of a variable (a char parameter used
            // as an int): read where it is used, it costs an ldx #0; hoisted,
            // a 16-bit copy live across the loop.
            std::map<uint32_t, Inst> constDefs;
            for (size_t bi : loopBlocks) {
                for (const auto& inst : fn.blocks[bi].insts) {
                    bool cheap = inst.op == Op::CONST || inst.op == Op::FCONST ||
                                 (inst.op == Op::ZEXT && inst.src1.isVreg() &&
                                  (fn.localSlotVregs.count(inst.src1.vregId) || inst.src1.vregId < fn.paramTypes.size()));
                    if (cheap && inst.dest.isVreg() && invariantVregs.count(inst.dest.vregId)) {
                        constDefs[inst.dest.vregId] = inst;
                    }
                }
            }

            // Remove CONST-only invariants from the hoist set — they stay in the loop
            std::set<uint32_t> nonConstInvariants;
            for (uint32_t v : invariantVregs) {
                if (!constDefs.count(v)) nonConstInvariants.insert(v);
            }

            if (nonConstInvariants.empty()) continue;

            for (uint32_t v : nonConstInvariants) {
                trace("licm", fn.name, "v" + std::to_string(v) + " hoisted to pre-header");
            }

            // Collect non-CONST invariant instructions (MOVE from loop body)
            std::vector<Inst> hoisted;
            for (size_t bi : loopBlocks) {
                auto& insts = fn.blocks[bi].insts;
                auto it = insts.begin();
                while (it != insts.end()) {
                    if (it->dest.isVreg() && nonConstInvariants.count(it->dest.vregId)) {
                        hoisted.push_back(std::move(*it));
                        it = insts.erase(it);
                    } else {
                        ++it;
                    }
                }
            }

            // For hoisted instructions that reference CONST vregs still in the
            // loop body, create fresh CONSTs in the pre-header with new vregs
            // to avoid double-definition of the same vreg.
            std::set<uint32_t> neededConsts;
            for (const auto& inst : hoisted) {
                auto checkOp = [&](const Operand& op) {
                    if (op.isVreg() && constDefs.count(op.vregId))
                        neededConsts.insert(op.vregId);
                };
                checkOp(inst.src1);
                checkOp(inst.src2);
                for (const auto& arg : inst.args) checkOp(arg);
            }

            // Allocate new vregs for duplicated CONSTs and build a rewrite map
            std::map<uint32_t, uint32_t> constRemap; // old vreg → new vreg
            std::vector<Inst> withConsts;
            for (uint32_t cv : neededConsts) {
                uint32_t newVreg = fn.allocVreg();
                constRemap[cv] = newVreg;
                Inst dup = constDefs[cv];
                dup.dest = Operand::vreg(newVreg, dup.dest.type);
                withConsts.push_back(dup);
            }

            // Rewrite operands in hoisted instructions to use new CONST vregs
            auto remapOp = [&](Operand& op) {
                if (op.isVreg()) {
                    auto it = constRemap.find(op.vregId);
                    if (it != constRemap.end())
                        op.vregId = it->second;
                }
            };
            for (auto& inst : hoisted) {
                remapOp(inst.src1);
                remapOp(inst.src2);
                for (auto& arg : inst.args) remapOp(arg);
            }

            withConsts.insert(withConsts.end(), hoisted.begin(), hoisted.end());
            hoisted = std::move(withConsts);

            // Check if a pre-header already exists (from a prior pass)
            std::string preheaderLabel = fn.blocks[header].label + "_ph";
            auto phIt = blockIndex.find(preheaderLabel);
            if (phIt != blockIndex.end()) {
                // Pre-header exists — insert hoisted instructions before its terminal BR
                auto& phBlock = fn.blocks[phIt->second];
                auto brIt = phBlock.insts.end();
                for (auto rit = phBlock.insts.begin(); rit != phBlock.insts.end(); ++rit) {
                    if (rit->op == Op::BR || rit->op == Op::BR_COND) {
                        brIt = rit;
                        break;
                    }
                }
                phBlock.insts.insert(brIt, hoisted.begin(), hoisted.end());
            } else {
                // Create a new pre-header block
                Block preheader;
                preheader.label = preheaderLabel;
                preheader.insts = std::move(hoisted);

                // Add branch from pre-header to header
                Inst brToHeader;
                brToHeader.op = Op::BR;
                brToHeader.src1 = Operand::label(fn.blocks[header].label);
                preheader.insts.push_back(brToHeader);

                // Redirect non-loop predecessors of header to the pre-header
                for (size_t pi : preds[header]) {
                    if (loopBlocks.count(pi)) continue;

                    auto& predBlock = fn.blocks[pi];
                    for (auto& inst : predBlock.insts) {
                        auto rewriteLabel = [&](Operand& op) {
                            if (op.kind == OperandKind::LABEL && op.name == fn.blocks[header].label)
                                op.name = preheaderLabel;
                        };
                        auto rewriteName = [&](std::string& name) {
                            if (name == fn.blocks[header].label)
                                name = preheaderLabel;
                        };

                        switch (inst.op) {
                            case Op::BR:
                                rewriteLabel(inst.src1);
                                break;
                            case Op::BR_COND:
                                rewriteName(inst.dest.name);
                                rewriteLabel(inst.src2);
                                break;
                            case Op::SWITCH:
                                rewriteLabel(inst.src2);
                                for (auto& sc : inst.switchCases)
                                    rewriteName(sc.second);
                                break;
                            default:
                                break;
                        }
                    }
                }

                // Insert pre-header just before the header
                fn.blocks.insert(fn.blocks.begin() + header, std::move(preheader));
            }

            // Note: hoisted vregs' liveness across the loop is handled by
            // VRegAllocator::extendLiveRangesAcrossLoops(), which extends
            // live ranges that overlap loop bodies to cover the entire loop.

                restart = true;
                break; // Indices shifted — restart CFG analysis
            }
        } // while (restart)
        slotConstsIntoPreheaders(fn);
    }
}


// ============================================================================
// Loop unrolling (-floop-unrolling)
// ============================================================================
//
// Fully unrolls a counted for loop when the unrolled code is estimated to fit
// unrollMaxBytes. IRBuilder lowers `for (init; cond; inc) body` to
//
//   <pred>:        ... store <const>, %v ; br @for_condN
//   @for_condN:    <v compared with a constant> ; br_cond %c, @for_bodyN, @for_endN
//   @for_bodyN ... (the body's blocks)
//   @for_incN:     %x = deref %v ; %y = add/sub %x, <const> ; store %y, %v ; br @for_condN
//   @for_endN:
//
// with %v the loop variable's slot. The trip count is simulated from the
// constants. Each copy of the body gets its own labels and reads the
// variable's value for that iteration from a fresh CONST temp (so the other
// passes can fold indexes and conditions with it); `continue` jumps to the
// next copy, `break` to @for_endN. The variable gets its final value after
// the last copy (and, when the body can break out, at the start of each copy).
//
// Not unrolled: a body that assigns the variable, takes its address, contains
// asm, address-taken labels or labels reached from outside the loop; a
// variable in memory (volatile, address-taken); values that would wrap or
// cross the sign bit; more than 255 iterations.

int unrollMaxBytes = 128;

namespace {

struct ForLoop {
    size_t cond, body, inc, end;   // block indexes
    uint32_t var;                  // the loop variable's slot vreg
    std::vector<int64_t> values;   // the variable's value in each iteration
    int64_t finalValue;
    Type varType;
    bool assumedBound = false;     // the bound a variable's, its __assume value (#768)
};

// __assume's facts (#768): a variable's interval, from an assume
// instruction until the variable is next written. The facts in force at
// each block's start: on every way into it (an interval: the smallest
// holding each way's); none at the entry, at a block reached by a computed
// goto, or after inline assembly. A variable whose address is taken, in
// memory or volatile has none
struct AssumedRange { int64_t lo, hi; };
using AssumeFacts = std::map<uint32_t, AssumedRange>;

static std::set<uint32_t> noAssumeFacts(const Function& fn) {
    std::set<uint32_t> no(fn.memoryVregs.begin(), fn.memoryVregs.end());
    no.insert(fn.volatileVregs.begin(), fn.volatileVregs.end());
    for (const auto& b : fn.blocks)
        for (const auto& i : b.insts)
            if (i.op == Op::ADDR_LOCAL && i.src1.isVreg()) no.insert(i.src1.vregId);
    return no;
}

// the facts after instruction i
static void stepAssumeFacts(const Inst& i, AssumeFacts& f, const std::set<uint32_t>& no) {
    if (i.op == Op::ASM_INLINE) { f.clear(); return; }
    if (i.op == Op::ASSUME) {
        if (!i.src1.isVreg() || i.args.size() < 2 || no.count(i.src1.vregId)) return;
        AssumedRange r{i.args[0].immVal, i.args[1].immVal};
        auto it = f.find(i.src1.vregId);
        if (it != f.end()) { r.lo = std::max(r.lo, it->second.lo); r.hi = std::min(r.hi, it->second.hi); }
        if (r.lo <= r.hi) f[i.src1.vregId] = r;
        return;
    }
    if (i.op != Op::STORE && i.op != Op::STORE_ZP && i.dest.isVreg()) f.erase(i.dest.vregId);
    if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg()) f.erase(i.src2.vregId);
}

static std::vector<AssumeFacts> assumeFactsIn(const Function& fn) {
    size_t n = fn.blocks.size();
    std::vector<AssumeFacts> in(n);
    bool any = false;
    for (const auto& b : fn.blocks)
        for (const auto& i : b.insts) if (i.op == Op::ASSUME) any = true;
    if (!any || n == 0) return in;
    std::set<uint32_t> no = noAssumeFacts(fn);
    std::map<std::string, size_t> at;
    for (size_t b = 0; b < n; b++) at[fn.blocks[b].label] = b;
    std::vector<std::vector<size_t>> succ(n);
    std::vector<bool> open(n, false);   // (reached by a computed goto: no facts)
    for (size_t b = 0; b < n; b++) {
        const auto& insts = fn.blocks[b].insts;
        auto to = [&](const std::string& l) { auto it = at.find(l); if (it != at.end()) succ[b].push_back(it->second); };
        const Inst* t = insts.empty() ? nullptr : &insts.back();
        if (fn.addressTakenLabels.count(fn.blocks[b].label)) open[b] = true;
        if (t && t->op == Op::BR) to(t->src1.name);
        else if (t && t->op == Op::BR_COND) { to(t->dest.name); to(t->src2.name); }
        else if (t && t->op == Op::SWITCH) { to(t->src2.name); for (const auto& c : t->switchCases) to(c.second); }
        else if (t && (t->op == Op::RET || t->op == Op::RET_VOID || t->op == Op::BR_INDIRECT)) {}
        else if (b + 1 < n) succ[b].push_back(b + 1);
    }
    std::vector<bool> seen(n, false);
    seen[0] = true;
    for (int round = 0; round < 64; round++) {
        bool changed = false;
        std::vector<AssumeFacts> next(n);
        std::vector<bool> got(n, false);
        for (size_t b = 0; b < n; b++) {
            if (!seen[b]) continue;
            AssumeFacts f = in[b];
            for (const auto& i : fn.blocks[b].insts) stepAssumeFacts(i, f, no);
            for (size_t s : succ[b]) {
                if (!got[s]) { next[s] = f; got[s] = true; continue; }
                for (auto it = next[s].begin(); it != next[s].end();) {
                    auto o = f.find(it->first);
                    if (o == f.end()) { it = next[s].erase(it); continue; }
                    it->second.lo = std::min(it->second.lo, o->second.lo);
                    it->second.hi = std::max(it->second.hi, o->second.hi);
                    ++it;
                }
            }
        }
        for (size_t b = 1; b < n; b++) {
            if (!got[b]) continue;
            if (open[b]) next[b].clear();
            if (!seen[b] || next[b].size() != in[b].size() ||
                !std::equal(next[b].begin(), next[b].end(), in[b].begin(), [](const auto& x, const auto& y) {
                    return x.first == y.first && x.second.lo == y.second.lo && x.second.hi == y.second.hi; })) {
                in[b] = next[b]; seen[b] = true; changed = true;
            }
        }
        if (!changed) break;
    }
    return in;
}

bool isConstOperand(const Function& fn, const Operand& o, int64_t& v,
                    const std::map<uint32_t, int>& defCount) {
    if (o.isImm()) { v = o.immVal; return true; }
    if (!o.isVreg()) return false;
    auto dc = defCount.find(o.vregId);
    if (dc == defCount.end() || dc->second != 1) return false;
    for (const auto& b : fn.blocks)
        for (const auto& i : b.insts)
            if (i.dest.isVreg() && i.dest.vregId == o.vregId) {
                if (i.op == Op::CONST && i.src1.isImm()) { v = i.src1.immVal; return true; }
                // an extension of a constant (the callers only accept small
                // non-negative bounds, for which zext/sext/copy keep the value)
                if (i.op == Op::ZEXT || i.op == Op::SEXT || i.op == Op::COPY)
                    return isConstOperand(fn, i.src1, v, defCount);
                return false;
            }
    return false;
}

// unsignedVals (__budget's count, #1165): a variable tested unsigned (an
// unsigned compare, or zero-extended and compared) may take any value of its
// type, 0 to 2^bits - 1, not only those below the sign bit; still no wrap
bool matchForLoop(const Function& fn, size_t condIdx, const std::map<uint32_t, int>& defCount, ForLoop& L,
                  size_t maxTrips = 255, bool truncInit = false, bool unsignedVals = false,
                  const std::map<uint32_t, int64_t>* assumed = nullptr, bool fallIn = false,
                  bool exitAnywhere = false, bool anyBody = false) {
    const std::string& cl = fn.blocks[condIdx].label;
    if (cl.compare(0, 8, "for_cond") != 0) return false;
    // (the labels share one counter: for_cond0, for_body1, for_inc2, for_end3)
    const Block& cb = fn.blocks[condIdx];
    if (cb.insts.empty() || cb.insts.back().op != Op::BR_COND) return false;
    const Inst& br = cb.insts.back();
    L.cond = condIdx;
    L.body = L.inc = L.end = SIZE_MAX;
    for (size_t k = condIdx + 1; k < fn.blocks.size(); k++) {
        if (fn.blocks[k].label == br.dest.name && L.body == SIZE_MAX) L.body = k;
        if (fn.blocks[k].label == br.src2.name) { L.end = k; break; }
    }
    // (exitAnywhere: the exit may be a block before the loop, an outer
    // loop's test the for's end was merged into: the increment is then the
    // first for_inc after the body branching back to the condition)
    if (exitAnywhere && L.body == condIdx + 1 && L.end == SIZE_MAX) {
        for (size_t k = L.body + 1; k < fn.blocks.size(); k++) {
            const Block& B = fn.blocks[k];
            if (B.label.compare(0, 7, "for_inc") == 0 && !B.insts.empty() && B.insts.back().op == Op::BR &&
                B.insts.back().src1.name == cl) { L.end = k + 1; break; }
        }
        bool inside = false;
        for (size_t k = condIdx; k < L.end && L.end != SIZE_MAX; k++)
            if (fn.blocks[k].label == br.src2.name) inside = true;
        if (inside) return false;
    }
    if (L.body != condIdx + 1 || L.end == SIZE_MAX || L.end < L.body + 2) return false;
    L.inc = L.end - 1;
    // (anyBody: the body's first block may be another's -- an inner loop's
    // test the empty for_body was merged into, puff2's decode, #1345)
    if ((!anyBody && fn.blocks[L.body].label.compare(0, 8, "for_body") != 0) ||
        fn.blocks[L.inc].label.compare(0, 7, "for_inc") != 0) return false;

    // Condition block: v (through deref/copy/zext/sext) compared with a constant
    std::map<uint32_t, uint32_t> fromVar;   // vreg -> the slot it reads
    std::map<uint32_t, int> extOf;          // vreg -> 1 zero-extended on the way, 2 sign-extended
    const Inst* cmp = nullptr;
    for (size_t k = 0; k + 1 < cb.insts.size(); k++) {
        const Inst& i = cb.insts[k];
        if (i.op == Op::CONST || i.op == Op::MARK) continue;   // (MARK: its .loopbound, #773)
        if ((i.op == Op::DEREF || i.op == Op::COPY || i.op == Op::ZEXT || i.op == Op::SEXT) &&
            i.src1.isVreg() && i.dest.isVreg()) {
            uint32_t s = i.src1.vregId;
            int64_t cv;
            int ext = i.op == Op::ZEXT ? 1 : i.op == Op::SEXT ? 2 : 0;
            if (fn.localSlotVregs.count(s)) { fromVar[i.dest.vregId] = s; extOf[i.dest.vregId] = ext; }
            else if (fromVar.count(s)) { fromVar[i.dest.vregId] = fromVar[s]; extOf[i.dest.vregId] = std::max(ext, extOf[s]); }
            else if (!isConstOperand(fn, i.src1, cv, defCount)) return false;   // (zext of the bound)
            continue;
        }
        if (i.op >= Op::CMP_EQ && i.op <= Op::CMP_GEU && i.dest.isVreg() && br.src1.isVreg() &&
            i.dest.vregId == br.src1.vregId && !cmp) { cmp = &i; continue; }
        return false;
    }
    if (!cmp) return false;
    int64_t bound;
    uint32_t var;
    int ext = 0;   // how the compare reads the variable
    bool direct = false;
    if (cmp->src1.isVreg() && fn.localSlotVregs.count(cmp->src1.vregId)) { var = cmp->src1.vregId; direct = true; }
    else if (cmp->src1.isVreg() && fromVar.count(cmp->src1.vregId)) { var = fromVar[cmp->src1.vregId]; ext = extOf[cmp->src1.vregId]; }
    else return false;
    L.assumedBound = false;
    if (!isConstOperand(fn, cmp->src2, bound, defCount)) {
        // (a variable bound: its value from assumed, an end of its
        // __assume interval in force at the test, #768)
        uint32_t bv = UINT32_MAX;
        if (cmp->src2.isVreg() && fn.localSlotVregs.count(cmp->src2.vregId)) bv = cmp->src2.vregId;
        else if (cmp->src2.isVreg() && fromVar.count(cmp->src2.vregId)) bv = fromVar[cmp->src2.vregId];
        auto a = assumed && bv != UINT32_MAX && bv != var ? assumed->find(bv) : std::map<uint32_t, int64_t>::const_iterator{};
        if (!assumed || bv == UINT32_MAX || bv == var || a == assumed->end()) return false;
        bound = a->second;
        L.assumedBound = true;
    }
    if (fn.memoryVregs.count(var)) return false;
    L.var = var;

    // Increment block: v = v +/- step
    const Block& ib = fn.blocks[L.inc];
    if (ib.insts.empty() || ib.insts.back().op != Op::BR || ib.insts.back().src1.name != cl) return false;
    std::map<uint32_t, int64_t> varPlus;    // vreg -> v + offset
    int64_t step = 0;
    bool stored = false;
    for (size_t k = 0; k + 1 < ib.insts.size(); k++) {
        const Inst& i = ib.insts[k];
        if (i.op == Op::CONST) continue;
        // (anyBody: another variable's step there -- a pointer
        // LoopStrengthReduction made -- not the counter's business)
        if (anyBody && (i.op == Op::ADD || i.op == Op::SUB || i.op == Op::STORE || i.op == Op::COPY || i.op == Op::NOP)) {
            bool touches = false;
            for (const Operand* o : {&i.dest, &i.src1, &i.src2})
                if (o->isVreg() && (o->vregId == var || varPlus.count(o->vregId))) touches = true;
            if (!touches) continue;
        }
        if ((i.op == Op::DEREF || i.op == Op::COPY) && i.src1.isVreg() && i.src1.vregId == var && i.dest.isVreg()) {
            varPlus[i.dest.vregId] = 0; continue;
        }
        // widening/narrowing of v + offset (c++ on a char): the values are
        // checked below to stay in range, so the offset is unchanged
        if ((i.op == Op::ZEXT || i.op == Op::SEXT || i.op == Op::TRUNC || i.op == Op::COPY) &&
            i.src1.isVreg() && varPlus.count(i.src1.vregId) && i.dest.isVreg()) {
            varPlus[i.dest.vregId] = varPlus[i.src1.vregId]; continue;
        }
        if ((i.op == Op::ADD || i.op == Op::SUB) && i.dest.isVreg()) {
            int64_t c;
            int64_t base;
            if (i.src1.isVreg() && i.src1.vregId == var) base = 0;
            else if (i.src1.isVreg() && varPlus.count(i.src1.vregId)) base = varPlus[i.src1.vregId];
            else return false;
            if (!isConstOperand(fn, i.src2, c, defCount)) return false;
            varPlus[i.dest.vregId] = base + (i.op == Op::ADD ? c : -c);
            continue;
        }
        if (i.op == Op::STORE && i.src2.isVreg() && i.src2.vregId == var && i.src1.isVreg() &&
            varPlus.count(i.src1.vregId) && !stored) {
            step = varPlus[i.src1.vregId]; stored = true; continue;
        }
        return false;
    }
    if (!stored || step == 0) return false;

    // Initial value: the block before the condition stores a constant into v
    if (condIdx == 0) return false;
    const Block& pb = fn.blocks[condIdx - 1];
    // (fallIn: the block may fall into the condition, ending in no branch)
    bool falls = fallIn && !pb.insts.empty() && pb.insts.back().op != Op::BR && pb.insts.back().op != Op::BR_COND &&
                 pb.insts.back().op != Op::BR_INDIRECT && pb.insts.back().op != Op::SWITCH &&
                 pb.insts.back().op != Op::RET && pb.insts.back().op != Op::RET_VOID;
    if (!falls && (pb.insts.empty() || pb.insts.back().op != Op::BR || pb.insts.back().src1.name != cl)) return false;
    int64_t init = 0;
    bool haveInit = false;
    for (size_t k = falls ? pb.insts.size() : pb.insts.size() - 1; k-- > 0;) {
        const Inst& i = pb.insts[k];
        if (i.op == Op::STORE && i.src2.isVreg() && i.src2.vregId == var) {
            haveInit = isConstOperand(fn, i.src1, init, defCount);
            // (truncInit: a constant truncated, as for (unsigned char i = 0;
            // ...) stores it; its low bits, which the range check below takes)
            if (!haveInit && truncInit && i.src1.isVreg()) {
                auto dc = defCount.find(i.src1.vregId);
                for (const auto& tb : fn.blocks)
                    for (const auto& t : tb.insts)
                        if (dc != defCount.end() && dc->second == 1 && t.op == Op::TRUNC && t.dest.isVreg() &&
                            t.dest.vregId == i.src1.vregId && isConstOperand(fn, t.src1, init, defCount)) {
                            int tbits = t.resultType == Type::I8 ? 8 : t.resultType == Type::I16 ? 16 : 0;
                            if (tbits) {
                                init &= ((int64_t)1 << tbits) - 1;
                                haveInit = true;
                            }
                        }
            }
            break;
        }
        if (i.op == Op::CALL || i.op == Op::CALL_VOID || i.op == Op::CALL_INDIRECT || i.op == Op::ASM_INLINE) break;
    }
    // (anyBody: the start stored further back, through blocks that only run
    // into the next and do not touch v -- a preheader LICM filled, #1345)
    for (size_t pbi = condIdx - 1, back = 0; anyBody && !haveInit && pbi > 0 && back < 2; back++) {
        const Block& cur = fn.blocks[pbi];
        bool clean = true;
        for (const auto& x : cur.insts)
            for (const Operand* o : {&x.dest, &x.src1, &x.src2}) if (o->isVreg() && o->vregId == var) clean = false;
        const Block& pp = fn.blocks[pbi - 1];
        bool into = pp.insts.empty() ||
                    (pp.insts.back().op != Op::BR && pp.insts.back().op != Op::BR_COND && pp.insts.back().op != Op::SWITCH &&
                     pp.insts.back().op != Op::RET && pp.insts.back().op != Op::RET_VOID) ||
                    (pp.insts.back().op == Op::BR && pp.insts.back().src1.name == cur.label);
        for (size_t b2 = 0; b2 < fn.blocks.size() && into; b2++) {
            if (b2 == pbi - 1) continue;
            for (const auto& x : fn.blocks[b2].insts)
                for (const Operand* o : {&x.dest, &x.src1, &x.src2})
                    if (o->kind == OperandKind::LABEL && o->name == cur.label) into = false;
        }
        if (!clean || !into) break;
        pbi--;
        for (size_t k = pp.insts.size(); k-- > 0;) {
            const Inst& x = pp.insts[k];
            if (x.op == Op::STORE && x.src2.isVreg() && x.src2.vregId == var) {
                haveInit = isConstOperand(fn, x.src1, init, defCount);
                break;
            }
            if (x.op == Op::CALL || x.op == Op::CALL_VOID || x.op == Op::CALL_INDIRECT || x.op == Op::ASM_INLINE) break;
        }
        if (!haveInit) {
            bool touched = false;
            for (const auto& x : pp.insts)
                for (const Operand* o : {&x.dest, &x.src1, &x.src2}) if (o->isVreg() && o->vregId == var) touched = true;
            if (touched) break;
        }
    }
    if (!haveInit) return false;
    // The only other edges into the condition: the increment (and the pred)
    for (size_t b = 0; b < fn.blocks.size(); b++) {
        if (b == condIdx - 1 || b == L.inc) continue;
        for (const auto& i : fn.blocks[b].insts) {
            if ((i.op == Op::BR && i.src1.name == cl) ||
                (i.op == Op::BR_COND && (i.dest.name == cl || i.src2.name == cl))) return false;
        }
    }

    // Trip count: every value non-negative and below the sign bit of its type
    auto vt = fn.vregTypes.find(var);
    L.varType = vt != fn.vregTypes.end() ? vt->second : Type::I16;
    int bits = L.varType == Type::I8 ? 8 : L.varType == Type::I32 ? 32 : 16;
    int64_t limit = (int64_t)1 << (bits - 1);
    // unsigned: an unsigned compare of the variable (not sign-extended), or
    // the variable zero-extended for the compare; == and != of the variable
    // itself are the same either way. Its values then 0 to 2^bits - 1
    // (the start and an == / != bound taken as such); no wrap either way
    bool uns = unsignedVals && ext != 2 &&
               (ext == 1 || cmp->op >= Op::CMP_LTU ||
                (direct && (cmp->op == Op::CMP_EQ || cmp->op == Op::CMP_NE)));
    if (uns) {
        int64_t mask = ((int64_t)1 << bits) - 1;
        init &= mask;
        if (direct) bound &= mask;
        if (bound < 0) return false;
    } else if (bound < 0 || bound >= limit) return false;
    int64_t v = init;
    L.values.clear();
    for (;;) {
        if (uns ? (v < 0 || v >= 2 * limit) : (v < -limit || v >= limit)) return false;
        bool go;
        switch (cmp->op) {
            case Op::CMP_LT: case Op::CMP_LTU: go = v < bound; break;
            case Op::CMP_LE: case Op::CMP_LEU: go = v <= bound; break;
            case Op::CMP_GT: case Op::CMP_GTU: go = v > bound; break;
            case Op::CMP_GE: case Op::CMP_GEU: go = v >= bound; break;
            case Op::CMP_NE: go = v != bound; break;
            case Op::CMP_EQ: go = v == bound; break;
            default: return false;
        }
        if (!go) break;
        if (v < 0) return false;                 // a negative value of a (maybe) unsigned variable
        L.values.push_back(v);
        if (L.values.size() > maxTrips) return false;
        v += step;
    }
    // An unsigned comparison of a final value below zero would have wrapped
    if (v < 0 && cmp->op >= Op::CMP_LTU) return false;
    L.finalValue = v;
    return true;
}

} // namespace

// Loop pointer bound (#1244 item 1): a loop over a byte array whose index
// steps by a loop-invariant amount and is read nowhere but as the array's
// index, its own step and its test against a constant,
//     H: c = k <= K (or k < K); br_cond c, B, X
//     B: ... addr_elem @a, k, 1 ...        (no branch, falls into I)
//     I: t = k + s; store t, k; br H
// steps a pointer p = &a[k] instead and tests p <= &a[K]: no address
// computed each pass, no index kept. Exact, on its own conditions: K below
// a's length (&a[K] does not wrap); on the way in, p = &a + k wrapping past
// $FFFF skips the loop (k is then past K: the loop would not run), and
// &a[K] + s carrying runs the loop as written (kept: versioned). k unread
// after the loop (only stored outside it), not volatile, its address not
// taken; s a constant or a variable the loop does not store. Not at -Os
// (the loop is there twice). sieve's mark loop: 317,934 -> 281,141 ticks
void optimizeLoopPointerBound(Module& mod) {
    std::map<std::string, int> arrayLen;
    for (const auto& g : mod.globals) if (g.size > 0) arrayLen[g.name] = g.size;
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "LoopPointerBound") || fn.blocks.size() < 3 || fn.staticLinkVreg >= 0) continue;
        bool skip = false;
        for (const auto& blk : fn.blocks)
            for (const auto& in : blk.insts)
                if (in.op == Op::ASM_INLINE || in.op == Op::BR_INDIRECT || in.op == Op::PHI)
                    skip = true;
        if (skip) continue;
        // A while loop's body ends with its step (sieve's mark loop: while
        // (k < size) { flags[k] = 0; k += prime; }): the step, its own block
        // after the body, as a for loop's increment is (#1345)
        for (size_t h = 0; h + 1 < fn.blocks.size(); h++) {
            Block& Hb = fn.blocks[h];
            Block& Bb = fn.blocks[h + 1];
            if (Bb.insts.size() < 3 || Bb.insts.back().op != Op::BR || Bb.insts.back().src1.name != Hb.label) continue;
            if (h + 2 < fn.blocks.size() && fn.blocks[h + 2].insts.size() && fn.blocks[h + 2].insts.back().op == Op::BR &&
                fn.blocks[h + 2].insts.back().src1.name == Hb.label)
                continue;   // (a for loop's increment already)
            size_t n = Bb.insts.size();
            const Inst& st = Bb.insts[n - 2];
            const Inst& ad = Bb.insts[n - 3];
            if (st.op != Op::STORE || !st.src2.isVreg() || !st.src1.isVreg() || ad.op != Op::ADD || !ad.dest.isVreg() ||
                ad.dest.vregId != st.src1.vregId || !ad.src1.isVreg() || ad.src1.vregId != st.src2.vregId)
                continue;
            bool branchIn = false;
            for (size_t i = 0; i + 3 < n; i++) {
                Op o = Bb.insts[i].op;
                if (o == Op::BR || o == Op::BR_COND || o == Op::SWITCH || o == Op::RET || o == Op::RET_VOID) branchIn = true;
            }
            if (branchIn) continue;
            Block inc;
            inc.label = Bb.label + "_step";
            inc.insts.assign(Bb.insts.end() - 3, Bb.insts.end());
            Bb.insts.erase(Bb.insts.end() - 3, Bb.insts.end());
            fn.blocks.insert(fn.blocks.begin() + h + 2, std::move(inc));
        }
        int made = 0;
        std::map<uint32_t, int64_t> lpbConsts = singleDefConsts(fn);
        for (size_t h = 0; h + 2 < fn.blocks.size() && made < 4; h++) {
            Block& H = fn.blocks[h];
            Block& B = fn.blocks[h + 1];
            Block& I = fn.blocks[h + 2];
            // I: ... br H
            if (I.insts.empty() || I.insts.back().op != Op::BR || I.insts.back().src1.name != H.label) continue;
            // H: (nops) c = cmp k, K; br_cond c, B, X
            // (its .loopbound, a counted loop's: the new loop's too, #1272)
            std::vector<size_t> hReal, hConst;
            const Inst* hMark = nullptr;
            for (size_t i = 0; i < H.insts.size(); i++) {
                if (H.insts[i].op == Op::NOP) continue;
                if (H.insts[i].op == Op::MARK && H.insts[i].asmText.compare(0, 11, ".loopbound ") == 0 && !hMark) {
                    hMark = &H.insts[i];
                    continue;
                }
                if (H.insts[i].op == Op::CONST && H.insts[i].dest.isVreg()) { hConst.push_back(i); continue; }
                hReal.push_back(i);
            }
            if (hReal.size() != 2) continue;
            const Inst& cmp = H.insts[hReal[0]];
            const Inst& brc = H.insts[hReal[1]];
            // (the bound an immediate, or a vreg defined once as a constant:
            // a parameter ConstArgs made one, #1345)
            int64_t Kc = 0;
            bool kConst = cmp.src2.isImm();
            if (kConst) Kc = cmp.src2.immVal;
            else if (cmp.src2.isVreg()) {
                auto kc = lpbConsts.find(cmp.src2.vregId);
                if (kc != lpbConsts.end()) { kConst = true; Kc = kc->second; }
            }
            if ((cmp.op != Op::CMP_LEU && cmp.op != Op::CMP_LTU) || !cmp.src1.isVreg() || !kConst ||
                !cmp.dest.isVreg() || brc.op != Op::BR_COND || !brc.src1.isVreg() || brc.src1.vregId != cmp.dest.vregId ||
                brc.dest.name != B.label || brc.src2.name == B.label || brc.src2.name == H.label ||
                brc.src2.name == I.label)
                continue;
            const uint32_t k = cmp.src1.vregId;
            const std::string X = brc.src2.name;
            const int64_t K = Kc;
            auto vt = fn.vregTypes.find(k);
            if (vt == fn.vregTypes.end() || vt->second != Type::I16 || !fn.localSlotVregs.count(k) ||
                fn.memoryVregs.count(k) || fn.volatileVregs.count(k) || K < 0 || K > 0xFFFF)
                continue;
            bool bad = false;
            for (const auto& blk : fn.blocks)
                for (const auto& in : blk.insts)
                    if (in.op == Op::ADDR_LOCAL && in.src1.isVreg() && in.src1.vregId == k) bad = true;
            if (bad) continue;
            // B: no branch, no call; k only as addr_elem @a, k, sz (one array,
            // one size: 16-bit elements too, #1272)
            std::string arr;
            int64_t sz = 0;
            std::set<uint32_t> bDefs;
            for (const auto& in : B.insts) {
                if (in.op == Op::BR || in.op == Op::BR_COND || in.op == Op::SWITCH || in.op == Op::RET ||
                    in.op == Op::RET_VOID || in.op == Op::CALL || in.op == Op::CALL_VOID || in.op == Op::CALL_INDIRECT ||
                    in.op == Op::STORE_ZP)
                    bad = true;
                if (in.dest.isVreg() && in.op != Op::STORE) {
                    if (fn.localSlotVregs.count(in.dest.vregId)) bad = true;
                    bDefs.insert(in.dest.vregId);
                }
                bool asIndex = in.op == Op::ADDR_ELEM && in.src1.kind == OperandKind::GLOBAL && in.src2.isVreg() &&
                               in.src2.vregId == k && in.args.size() == 1 && in.args[0].isImm() &&
                               in.args[0].immVal >= 1 && in.args[0].immVal <= 255;
                if (asIndex) {
                    if (in.elemOffset != 0) bad = true;   // (g[k + c]: not &g[k])
                    if (!arr.empty() && (arr != in.src1.name || sz != in.args[0].immVal)) bad = true;
                    arr = in.src1.name;
                    sz = in.args[0].immVal;
                    continue;
                }
                auto uses = [&](const Operand& o) { return o.isVreg() && o.vregId == k; };
                if (uses(in.src1) || uses(in.src2) || (in.op != Op::STORE && uses(in.dest))) bad = true;
                if (in.op == Op::STORE && uses(in.src2)) bad = true;
                // (H's test: not run on the new way in)
                auto usesC = [&](const Operand& o) { return o.isVreg() && o.vregId == cmp.dest.vregId; };
                if (usesC(in.src1) || usesC(in.src2) || usesC(in.dest)) bad = true;
                for (const auto& a : in.args) if (usesC(a)) bad = true;
                for (const auto& a : in.args) if (uses(a)) bad = true;
                if (B.insts.size() > 12) bad = true;
            }
            if (bad || arr.empty()) continue;
            // (wider elements: an array of more than 256 bytes, a smaller
            // one read as abs,Y with the index doubled into Y)
            auto al = arrayLen.find(arr);
            if (al == arrayLen.end() || (sz > 1 && al->second <= 256)) continue;
            // the pointer's bound, &a[KB]: k < K as k <= K - 1 when &a[K]
            // is past the array's end (it might be $10000)
            int64_t KB = K;
            Op cmpB = cmp.op;
            if (cmp.op == Op::CMP_LTU && K * sz >= al->second && K >= 1) { KB = K - 1; cmpB = Op::CMP_LEU; }
            if (KB * sz >= al->second) continue;
            // B's values only in B
            for (size_t ob = 0; ob < fn.blocks.size() && !bad; ob++) {
                if (ob == h + 1) continue;
                for (const auto& in : fn.blocks[ob].insts) {
                    auto usesB = [&](const Operand& o) { return o.isVreg() && bDefs.count(o.vregId); };
                    if (usesB(in.src1) || usesB(in.src2) || usesB(in.dest)) bad = true;
                    for (const auto& a : in.args) if (usesB(a)) bad = true;
                }
            }
            // (H's constants: used in the loop only; the new loop makes its own)
            for (size_t ci : hConst) {
                uint32_t cv = H.insts[ci].dest.vregId;
                for (size_t ob = 0; ob < fn.blocks.size() && !bad; ob++) {
                    if (ob >= h && ob <= h + 2) continue;
                    for (const auto& in : fn.blocks[ob].insts) {
                        auto u = [&](const Operand& o) { return o.isVreg() && o.vregId == cv; };
                        if (u(in.src1) || u(in.src2) || u(in.dest)) bad = true;
                        for (const auto& a : in.args) if (u(a)) bad = true;
                    }
                }
            }
            if (bad) continue;
            // I: (nops) t = add k, s; store t, k; br H
            // (a constant made there, the step: its value)
            std::vector<size_t> iReal;
            std::map<uint32_t, int64_t> iConst;
            for (size_t i = 0; i < I.insts.size(); i++) {
                const Inst& x = I.insts[i];
                if (x.op == Op::NOP) continue;
                if (x.op == Op::CONST && x.dest.isVreg() && x.src1.isImm()) { iConst[x.dest.vregId] = x.src1.immVal; continue; }
                iReal.push_back(i);
            }
            // (k++ reading k first: t = k; t2 = add t, s, t read by the add
            // alone)
            uint32_t kRead = k;
            if (iReal.size() == 4) {
                const Inst& rd = I.insts[iReal[0]];
                const Inst& a2 = I.insts[iReal[1]];
                if ((rd.op != Op::COPY && rd.op != Op::DEREF) || !rd.dest.isVreg() || !rd.src1.isVreg() ||
                    rd.src1.vregId != k || rd.resultType != Type::I16 || a2.op != Op::ADD || !a2.src1.isVreg() ||
                    a2.src1.vregId != rd.dest.vregId)
                    continue;
                kRead = rd.dest.vregId;
                int reads = 0, defs = 0;
                for (const auto& blk : fn.blocks)
                    for (const auto& in : blk.insts) {
                        if (in.dest.isVreg() && in.dest.vregId == kRead && in.op != Op::STORE) defs++;
                        for (const Operand* o : {&in.src1, &in.src2}) if (o->isVreg() && o->vregId == kRead) reads++;
                        if (in.op == Op::STORE && in.dest.isVreg() && in.dest.vregId == kRead) reads++;
                        for (const auto& a : in.args) if (a.isVreg() && a.vregId == kRead) reads++;
                        for (const auto& ph : in.phiIncoming) if (ph.first.isVreg() && ph.first.vregId == kRead) reads++;
                    }
                if (defs != 1 || reads != 1) continue;
                iReal.erase(iReal.begin());
            }
            if (iReal.size() != 3) continue;
            const Inst& ad = I.insts[iReal[0]];
            const Inst& sto = I.insts[iReal[1]];
            if (ad.op != Op::ADD || !ad.dest.isVreg() || ad.resultType != Type::I16 || !ad.src1.isVreg() ||
                ad.src1.vregId != kRead || sto.op != Op::STORE || !sto.src1.isVreg() || sto.src1.vregId != ad.dest.vregId ||
                !sto.src2.isVreg() || sto.src2.vregId != k || !sto.args.empty())
                continue;
            Operand step = ad.src2;
            if (step.isVreg() && iConst.count(step.vregId)) step = Operand::imm(iConst[step.vregId], Type::I16);
            if (step.isVreg()) {
                // (a variable or a value made before the loop: not set in it)
                uint32_t sv = step.vregId;
                if (fn.memoryVregs.count(sv) || fn.volatileVregs.count(sv) || sv == k || bDefs.count(sv))
                    continue;
                for (size_t b2 : {h, h + 1, h + 2})
                    for (const auto& in : fn.blocks[b2].insts)
                        if ((in.op == Op::STORE && in.src2.isVreg() && in.src2.vregId == sv) ||
                            (in.op != Op::STORE && in.dest.isVreg() && in.dest.vregId == sv))
                            bad = true;
            } else if (!step.isImm()) {
                continue;
            }
            if (bad || (sz > 1 && !step.isImm())) continue;   // (a variable step times sz: a multiply)
            // the pointer's step
            const Operand pstep = step.isImm() ? Operand::imm((step.immVal * sz) & 0xFFFF, Type::I16)
                                               : Operand::vreg(step.vregId, Type::I16);
            // the add's value only stored
            for (size_t ob = 0; ob < fn.blocks.size() && !bad; ob++)
                for (size_t ii = 0; ii < fn.blocks[ob].insts.size(); ii++) {
                    const auto& in = fn.blocks[ob].insts[ii];
                    if (ob == h + 2 && ii == iReal[1]) continue;
                    auto usesT = [&](const Operand& o) { return o.isVreg() && o.vregId == ad.dest.vregId; };
                    if (usesT(in.src1) || usesT(in.src2) || (ob != h + 2 && usesT(in.dest))) bad = true;
                    for (const auto& a : in.args) if (usesT(a)) bad = true;
                }
            // k elsewhere: only stored; the cmp's value only the branch's
            auto readsK = [&](const Inst& in) {
                auto uses = [&](const Operand& o) { return o.isVreg() && o.vregId == k; };
                if (uses(in.src1) || (in.op != Op::STORE && uses(in.src2))) return true;
                for (const auto& a : in.args) if (uses(a)) return true;
                for (const auto& ph : in.phiIncoming) if (uses(ph.first)) return true;
                return false;
            };
            for (size_t ob = 0; ob < fn.blocks.size() && !bad; ob++) {
                if (ob >= h && ob <= h + 2) continue;
                for (const auto& in : fn.blocks[ob].insts) {
                    if (in.op != Op::STORE && in.dest.isVreg() && in.dest.vregId == k) bad = true;
                    if (in.dest.isVreg() && in.dest.vregId == cmp.dest.vregId) bad = true;
                    if (in.src1.isVreg() && in.src1.vregId == cmp.dest.vregId) bad = true;
                }
            }
            if (bad) continue;
            // and read after the loop only once stored again (the variable
            // of the next loop too, #1272): on no path from X before a store
            {
                std::map<std::string, size_t> bix;
                for (size_t ob = 0; ob < fn.blocks.size(); ob++) bix[fn.blocks[ob].label] = ob;
                std::vector<std::vector<size_t>> sc, pr;
                blockGraph(fn, sc, pr);
                auto xi = bix.find(X);
                if (xi == bix.end()) continue;
                std::vector<size_t> todo{xi->second};
                std::set<size_t> seen;
                while (!todo.empty() && !bad) {
                    size_t b = todo.back();
                    todo.pop_back();
                    if (!seen.insert(b).second) continue;
                    bool stored = false;
                    for (const auto& in : fn.blocks[b].insts) {
                        if (readsK(in) || in.op == Op::ASM_INLINE) { bad = true; break; }
                        if (in.op == Op::STORE && in.src2.isVreg() && in.src2.vregId == k) { stored = true; break; }
                    }
                    if (bad) break;
                    if (!stored) for (size_t x : sc[b]) todo.push_back(x);
                }
            }
            if (bad) continue;
            // k set on every way into the loop (or the function's entry: a
            // parameter): the pointer loop leaves k as it found it, so a way
            // back in with k as the loop left it (an outer loop not setting
            // it again) would run it again where the loop as written would not
            if (h == 0) continue;
            {
                auto storesK = [&](const Block& blk) {
                    for (const auto& in : blk.insts)
                        if (in.op == Op::STORE && in.src2.isVreg() && in.src2.vregId == k) return true;
                    return false;
                };
                const Block& prev = fn.blocks[h - 1];
                bool falls = prev.insts.empty() ||
                             (prev.insts.back().op != Op::BR && prev.insts.back().op != Op::BR_COND &&
                              prev.insts.back().op != Op::RET && prev.insts.back().op != Op::RET_VOID &&
                              prev.insts.back().op != Op::SWITCH && prev.insts.back().op != Op::BR_INDIRECT);
                if (falls && !(h - 1 == 0 || storesK(prev))) continue;
                for (size_t ob = 0; ob < fn.blocks.size() && !bad; ob++) {
                    if (ob == h + 2) continue;
                    const Block& blk = fn.blocks[ob];
                    bool toH = false;
                    for (const auto& in : blk.insts) {
                        if (in.op != Op::BR && in.op != Op::BR_COND && in.op != Op::SWITCH) continue;
                        for (const Operand* o : {&in.dest, &in.src1, &in.src2})
                            if (o->kind == OperandKind::LABEL && o->name == H.label) toH = true;
                        for (const auto& a : in.args) if (a.kind == OperandKind::LABEL && a.name == H.label) toH = true;
                        for (const auto& c : in.switchCases) if (c.second == H.label) toH = true;
                    }
                    if (toH && ob != h + 2 && !(ob == 0 || storesK(blk))) bad = true;
                    if (toH && ob >= h && ob <= h + 1) bad = true;   // (H or B: not the loop's shape)
                }
                if (bad) continue;
            }
            // (nothing in the loop branches into it but I, nothing but H leaves it)
            // A counted loop (k set to a constant in the block before, the
            // only way in from outside; a constant step; its trips known):
            // p stepped from &a[first] and tested != &a[after the last],
            // exact as the pointer wraps, the loop not kept (#1272)
            bool known = false;
            int64_t kFirst = 0, kAfter = 0;
            if (step.isImm()) {
                std::map<uint32_t, int> dc;
                for (const auto& b2 : fn.blocks)
                    for (const auto& i2 : b2.insts) {
                        if (i2.dest.isVreg()) dc[i2.dest.vregId]++;
                        if ((i2.op == Op::STORE || i2.op == Op::STORE_ZP) && i2.src2.isVreg()) dc[i2.src2.vregId] += 2;
                    }
                ForLoop FL;
                std::vector<std::vector<size_t>> sc, pr;
                blockGraph(fn, sc, pr);
                bool onlyPb = !pr[h].empty();
                for (size_t q : pr[h]) if (q != h - 1 && q != h + 2) onlyPb = false;
                if (onlyPb && matchForLoop(fn, h, dc, FL, 65536, false, true, nullptr, true) && FL.var == k &&
                    FL.body == h + 1 && FL.inc == h + 2 && !FL.values.empty()) {
                    known = true;
                    kFirst = FL.values.front();
                    kAfter = FL.finalValue;
                }
            }
            // the new blocks
            const SourceLoc loc = cmp.loc;
            const std::string tag = "__lpb" + std::to_string(fn.allocVreg());
            const std::string g1 = tag + "_in", g2 = tag + "_chk", nbL = tag + "_body", ni = tag + "_inc";
            auto nv = [&](Type t) { uint32_t v = fn.allocVreg(); fn.vregTypes[v] = t; return v; };
            uint32_t pv = nv(Type::PTR);
            fn.localSlotVregs.insert(pv);
            {
                std::string name = "__lpb_" + std::to_string(pv);
                fn.localNames[name] = pv;
                fn.localNamesOrder.push_back(name);
            }
            auto mk = [&](Op op, Type t) { Inst x; x.op = op; x.resultType = t; x.loc = loc; return x; };
            auto elem = [&](uint32_t d, Operand idx) {
                Inst x = mk(Op::ADDR_ELEM, Type::PTR);
                x.dest = Operand::vreg(d, Type::PTR);
                x.src1 = Operand::global(arr);
                x.src2 = idx;
                x.args.push_back(Operand::imm(sz, Type::I16));
                return x;
            };
            auto brc2 = [&](uint32_t c, const std::string& t, const std::string& f) {
                Inst x = mk(Op::BR_COND, Type::VOID);
                x.src1 = Operand::vreg(c, Type::I8);
                x.dest = Operand::label(t);
                x.src2 = Operand::label(f);
                return x;
            };
            auto cmpI = [&](Op op, uint32_t d, Operand a, Operand b) {
                Inst x = mk(op, Type::I8);
                x.dest = Operand::vreg(d, Type::I8);
                x.src1 = a;
                x.src2 = b;
                return x;
            };
            // G1: k <= K (k < K), else X (the loop as written would not run
            // either); then &a + k does not wrap, and the loop runs once at least
            Block G1; G1.label = g1;
            uint32_t w0 = nv(Type::I8);
            G1.insts.push_back(cmpI(cmp.op, w0, Operand::vreg(k, Type::I16), Operand::imm(K, Type::I16)));
            G1.insts.push_back(brc2(w0, g2, X));
            // G2: p = &a[k]; &a[K] + s carrying -> H (as written), else the body
            Block G2; G2.label = g2;
            uint32_t p0 = nv(Type::PTR), e = nv(Type::PTR), es = nv(Type::PTR), w1 = nv(Type::I8);
            G2.insts.push_back(elem(p0, known ? Operand::imm(kFirst & 0xFFFF, Type::I16) : Operand::vreg(k, Type::I16)));
            {
                Inst st = mk(Op::STORE, Type::PTR);
                st.src1 = Operand::vreg(p0, Type::PTR);
                st.src2 = Operand::vreg(pv, Type::PTR);
                G2.insts.push_back(st);
            }
            G2.insts.push_back(elem(e, Operand::imm((known ? kAfter : KB) & 0xFFFF, Type::I16)));
            if (!known) {
                Inst a = mk(Op::ADD, Type::PTR);
                a.dest = Operand::vreg(es, Type::PTR);
                a.src1 = Operand::vreg(e, Type::PTR);
                a.src2 = pstep;
                G2.insts.push_back(a);
            }
            if (!known) {
                G2.insts.push_back(cmpI(Op::CMP_LTU, w1, Operand::vreg(es, Type::PTR), Operand::vreg(e, Type::PTR)));
                G2.insts.push_back(brc2(w1, H.label, nbL));
            }
            std::map<uint32_t, Operand> ren;
            for (size_t ci : hConst) {   // (H's constants, under names of the new loop's own)
                Inst x = H.insts[ci];
                Type t = fn.vregTypes.count(x.dest.vregId) ? fn.vregTypes[x.dest.vregId] : x.dest.type;
                uint32_t d = nv(t);
                ren[x.dest.vregId] = Operand::vreg(d, x.dest.type);
                x.dest = Operand::vreg(d, x.dest.type);
                G2.insts.insert(known ? G2.insts.end() : G2.insts.end() - 2, x);
            }
            // NB: B with its values renamed, &a[k] as p
            Block NB; NB.label = nbL;
            if (hMark) {
                // (the new loop's header the body: it runs n times, H n + 1)
                Inst m = *hMark;
                size_t sp = m.asmText.find_first_of(", ", 11);
                long hn = std::strtol(m.asmText.c_str() + 11, nullptr, 10);
                if (hn > 1) {
                    m.asmText = ".loopbound " + std::to_string(hn - 1) + (sp == std::string::npos ? "" : m.asmText.substr(sp));
                    NB.insts.push_back(m);
                }
            }
            for (const auto& in : B.insts) {
                bool asIndex = in.op == Op::ADDR_ELEM && in.src1.kind == OperandKind::GLOBAL && in.src2.isVreg() &&
                               in.src2.vregId == k;
                if (asIndex) {
                    // (p's value in a temporary: a store to p itself would assign p)
                    uint32_t t = nv(Type::PTR);
                    Inst cp = mk(Op::COPY, Type::PTR);
                    cp.dest = Operand::vreg(t, Type::PTR);
                    cp.src1 = Operand::vreg(pv, Type::PTR);
                    NB.insts.push_back(cp);
                    ren[in.dest.vregId] = Operand::vreg(t, Type::PTR);
                    continue;
                }
                Inst x = in;
                auto fix = [&](Operand& o) {
                    if (!o.isVreg()) return;
                    auto r = ren.find(o.vregId);
                    if (r != ren.end()) { Type t = o.type; bool ptr = fn.vregTypes.count(r->second.vregId) && fn.vregTypes[r->second.vregId] == Type::PTR; o = r->second; if (!ptr) o.type = t; }
                };
                fix(x.src1); fix(x.src2);
                if (x.op == Op::STORE) fix(x.dest);
                for (auto& a : x.args) fix(a);
                if (x.dest.isVreg() && x.op != Op::STORE && bDefs.count(x.dest.vregId)) {
                    Type t = fn.vregTypes.count(x.dest.vregId) ? fn.vregTypes[x.dest.vregId] : x.dest.type;
                    uint32_t d = nv(t);
                    if (fn.vregSizes.count(x.dest.vregId)) fn.vregSizes[d] = fn.vregSizes[x.dest.vregId];
                    ren[x.dest.vregId] = Operand::vreg(d, x.dest.type);
                    x.dest = Operand::vreg(d, x.dest.type);
                }
                NB.insts.push_back(x);
            }
            // NI: p = p + s; p <= &a[K] (p < &a[K]) -> NB, else X (the test at the bottom)
            Block NI; NI.label = ni;
            {
                uint32_t t2 = nv(Type::PTR), c2 = nv(Type::I8);
                Inst a = mk(Op::ADD, Type::PTR);
                a.dest = Operand::vreg(t2, Type::PTR);
                a.src1 = Operand::vreg(pv, Type::PTR);
                a.src2 = pstep;
                NI.insts.push_back(a);
                Inst st = mk(Op::STORE, Type::PTR);
                st.src1 = Operand::vreg(t2, Type::PTR);
                st.src2 = Operand::vreg(pv, Type::PTR);
                NI.insts.push_back(st);
                // (p itself after the store: the add computed in its place; &a[K] from G2, in a register)
                NI.insts.push_back(cmpI(known ? Op::CMP_NE : cmpB, c2, Operand::vreg(pv, Type::PTR), Operand::vreg(e, Type::PTR)));
                NI.insts.push_back(brc2(c2, nbL, X));
            }
            // the ways into H from outside the loop: to G1 (falling in: G1
            // sits before H); a counted loop's to G2, H, B and I dropped
            const std::string hl = H.label;
            if (known) {
                std::vector<Block> blocks;
                for (size_t ob = 0; ob < fn.blocks.size(); ob++) {
                    if (ob == h) {
                        blocks.push_back(std::move(G2));
                        blocks.push_back(std::move(NB));
                        blocks.push_back(std::move(NI));
                    }
                    if (ob >= h && ob <= h + 2) continue;
                    for (auto& in : fn.blocks[ob].insts) {
                        auto re = [&](Operand& o) { if (o.kind == OperandKind::LABEL && o.name == hl) o.name = g2; };
                        if (in.op == Op::BR || in.op == Op::BR_COND || in.op == Op::SWITCH) {
                            re(in.dest); re(in.src1); re(in.src2);
                            for (auto& a : in.args) re(a);
                        }
                        for (auto& c : in.switchCases) if (c.second == hl) c.second = g2;
                    }
                    blocks.push_back(std::move(fn.blocks[ob]));
                }
                fn.blocks = std::move(blocks);
                trace("loop-pointer-bound", fn.name, "@" + hl + ": " + arr + "[k], k from " + std::to_string(kFirst) +
                      " stepped and tested against " + std::to_string(K) + ": a pointer from &" + arr + "[" +
                      std::to_string(kFirst) + "] tested != &" + arr + "[" + std::to_string(kAfter) + "]", loc);
                made++;
                h += 2;
                continue;
            }
            for (size_t ob = 0; ob < fn.blocks.size(); ob++) {
                if (ob == h + 2) continue;   // (I's branch back stays)
                for (auto& in : fn.blocks[ob].insts) {
                    auto re = [&](Operand& o) { if (o.kind == OperandKind::LABEL && o.name == hl) o.name = g1; };
                    if (in.op == Op::BR || in.op == Op::BR_COND || in.op == Op::SWITCH) {
                        re(in.dest); re(in.src1); re(in.src2);
                        for (auto& a : in.args) re(a);
                    }
                    for (auto& c : in.switchCases) if (c.second == hl) c.second = g1;
                }
            }
            std::vector<Block> blocks;
            blocks.reserve(fn.blocks.size() + 5);
            for (size_t ob = 0; ob < fn.blocks.size(); ob++) {
                if (ob == h) { blocks.push_back(G1); blocks.push_back(G2); }
                blocks.push_back(std::move(fn.blocks[ob]));
                if (ob == h + 2) {
                    blocks.push_back(std::move(NB));
                    blocks.push_back(std::move(NI));
                }
            }
            fn.blocks = std::move(blocks);
            trace("loop-pointer-bound", fn.name, "@" + hl + ": " + arr + "[k], k stepped and tested against " +
                  std::to_string(K) + ": a pointer stepped and tested against &" + arr + "[" + std::to_string(KB) +
                  "] (the loop as written kept for a step past $FFFF)", loc);
            made++;
            h += 6;   // (past the new blocks)
        }
    }
}

// Loop count-down: a counted loop whose variable is only its counter (set
// before the loop, tested, stepped; read nowhere else, its value after the
// loop unused) counts its trips down to 0: for (b = 0; b < 8; b++) is
// b = 8 ... b = b - 1; b != 0, which is dec / bne, not inc / lda / cmp #8 /
// bcc (crc32's bit loop, #1251)
void optimizeLoopCountDown(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "LoopCountDown") || fn.blocks.size() < 4 || fn.staticLinkVreg >= 0) continue;
        bool asmIn = false;
        for (const auto& blk : fn.blocks)
            for (const auto& in : blk.insts) if (in.op == Op::ASM_INLINE || in.op == Op::BR_INDIRECT) asmIn = true;
        if (asmIn) continue;
        // (the nops earlier passes left in a for's condition and increment:
        // no code, but matchForLoop takes them for other work)
        for (auto& b : fn.blocks)
            if (b.label.compare(0, 8, "for_cond") == 0 || b.label.compare(0, 7, "for_inc") == 0)
                b.insts.erase(std::remove_if(b.insts.begin(), b.insts.end(), [](const Inst& i) {
                    return i.op == Op::NOP && !i.dest.isVreg() && !i.src1.isVreg() && !i.src2.isVreg() && i.args.empty();
                }), b.insts.end());
        for (size_t c = 1; c + 2 < fn.blocks.size(); c++) {
            std::map<uint32_t, int> defCount;
            for (const auto& b : fn.blocks)
                for (const auto& i : b.insts) {
                    if (i.dest.isVreg()) defCount[i.dest.vregId]++;
                    if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg()) defCount[i.src2.vregId] += 2;
                }
            ForLoop L;
            if (!matchForLoop(fn, c, defCount, L, 65535, true, true, nullptr, true, true, true)) continue;
            size_t n = L.values.size();
            if (n < 2 || (L.varType != Type::I8 && L.varType != Type::I16) ||
                (L.varType == Type::I8 && n > 255) || fn.volatileVregs.count(L.var) ||
                fn.memoryVregs.count(L.var))
                continue;
            uint32_t v = L.var;
            auto usesVar = [&](const Inst& i) {
                auto is = [&](const Operand& o) { return o.isVreg() && o.vregId == v; };
                if (is(i.src1) || is(i.src2) || is(i.dest)) return true;
                for (const auto& a : i.args) if (is(a)) return true;
                return false;
            };
            // the condition: <consts / marks / nops> cmp v, const ; br_cond
            Block& cb = fn.blocks[L.cond];
            // (v read directly or through a zext / sext / copy of it: read by
            // the compare alone, or by nothing)
            Inst* cmp = nullptr;
            std::set<uint32_t> exts;
            bool ok = true;
            for (size_t k = 0; k + 1 < cb.insts.size() && ok; k++) {
                Inst& i = cb.insts[k];
                if (i.op == Op::MARK || i.op == Op::NOP) { if (usesVar(i)) ok = false; continue; }
                if (i.op == Op::CONST && !usesVar(i)) continue;
                if ((i.op == Op::ZEXT || i.op == Op::SEXT || i.op == Op::COPY || i.op == Op::DEREF) &&
                    i.src1.isVreg() && i.src1.vregId == v && i.dest.isVreg() && !cmp) {
                    exts.insert(i.dest.vregId); continue;
                }
                if (i.op >= Op::CMP_EQ && i.op <= Op::CMP_GEU && i.src1.isVreg() &&
                    (i.src1.vregId == v || exts.count(i.src1.vregId)) && !cmp &&
                    cb.insts.back().src1.isVreg() && i.dest.isVreg() && i.dest.vregId == cb.insts.back().src1.vregId) {
                    cmp = &i; continue;
                }
                ok = false;
            }
            if (!ok || !cmp) continue;
            for (uint32_t e : exts) {
                int uses = 0;
                for (const auto& b : fn.blocks)
                    for (const auto& i : b.insts) {
                        if (i.src1.isVreg() && i.src1.vregId == e) uses++;
                        if (i.src2.isVreg() && i.src2.vregId == e) uses++;
                        for (const auto& a : i.args) if (a.isVreg() && a.vregId == e) uses++;
                    }
                if (uses != (cmp->src1.vregId == e ? 1 : 0)) ok = false;
            }
            if (!ok) continue;
            // the increment: v's step alone (no other instruction there)
            // (v, or a copy of it, plus or minus a constant, stored back:
            // matchForLoop has checked the shape)
            Block& ib = fn.blocks[L.inc];
            std::set<uint32_t> vcopy{v};
            // (other instructions there -- a pointer LoopStrengthReduction
            // steps, puff2's decode, #1345 -- kept, before the new step)
            std::vector<Inst> keep;
            for (size_t k = 0; k + 1 < ib.insts.size() && ok; k++) {
                const Inst& i = ib.insts[k];
                if (i.op == Op::NOP || i.op == Op::CONST) continue;
                bool fromV = i.src1.isVreg() && vcopy.count(i.src1.vregId);
                if ((i.op == Op::DEREF || i.op == Op::COPY || i.op == Op::ZEXT || i.op == Op::SEXT ||
                     i.op == Op::TRUNC || i.op == Op::ADD || i.op == Op::SUB) && fromV && i.dest.isVreg()) {
                    vcopy.insert(i.dest.vregId); continue;
                }
                if (i.op == Op::STORE && i.src2.isVreg() && i.src2.vregId == v) continue;
                bool touches = false;
                for (const Operand* o : {&i.dest, &i.src1, &i.src2}) if (o->isVreg() && vcopy.count(o->vregId)) touches = true;
                for (const auto& a2 : i.args) if (a2.isVreg() && vcopy.count(a2.vregId)) touches = true;
                if (!touches && (i.op == Op::ADD || i.op == Op::SUB || i.op == Op::STORE || i.op == Op::COPY)) {
                    keep.push_back(i); continue;
                }
                ok = false;
            }
            // v read or written nowhere else: not in the body, not after the
            // loop (only the store of its start before the condition; in the
            // block before it, or further back through blocks that only run
            // into the next and do not read v -- a preheader)
            size_t pbi = L.cond - 1;
            Inst* init = nullptr;
            for (int back = 0; back < 3 && !init; back++) {
                Block& pb = fn.blocks[pbi];
                for (size_t k = pb.insts.size(); k-- > 0;)
                    if (pb.insts[k].op == Op::STORE && pb.insts[k].src2.isVreg() && pb.insts[k].src2.vregId == v) {
                        init = &pb.insts[k]; break;
                    }
                if (init || pbi == 0) break;
                bool clean = true;
                for (const auto& i : pb.insts) if (usesVar(i)) clean = false;
                // (reached only from the block before it, which runs into it alone)
                const Block& pp = fn.blocks[pbi - 1];
                bool into = pp.insts.empty() || (pp.insts.back().op != Op::BR && pp.insts.back().op != Op::BR_COND &&
                                                 pp.insts.back().op != Op::RET && pp.insts.back().op != Op::RET_VOID &&
                                                 pp.insts.back().op != Op::SWITCH) ||
                            (pp.insts.back().op == Op::BR && pp.insts.back().src1.name == pb.label);
                for (size_t b2 = 0; b2 < fn.blocks.size() && into; b2++) {
                    if (b2 == pbi - 1) continue;
                    for (const auto& i : fn.blocks[b2].insts)
                        for (const Operand* o : {&i.dest, &i.src1, &i.src2})
                            if (o->kind == OperandKind::LABEL && o->name == pb.label) into = false;
                }
                if (!clean || !into) break;
                pbi--;
            }
            Block& pb = fn.blocks[pbi];
            if (!ok || !init) continue;
            for (size_t b = 0; b < fn.blocks.size() && ok; b++) {
                if (b == L.cond || b == L.inc) continue;
                for (const auto& i : fn.blocks[b].insts)
                    if (&i != init && usesVar(i)) { ok = false; break; }
            }
            if (!ok) continue;
            Type t = L.varType;
            // (an int counting at most 255 trips: a byte -- dec / bne, not
            // dew / lda / ora / bne; v is read nowhere else now. Not with -g,
            // where the debugger reads the variable's two bytes: puff2's
            // decode, for (len = 1; len <= 15; len++), #1345)
            bool narrowed = false;
            if (t == Type::I16 && n <= 255 && v >= fn.paramTypes.size() && fn.localSlotVregs.count(v) &&
                runOn(fn, "CountDownByte")) {
                t = Type::I8;
                fn.vregTypes[v] = Type::I8;
                init->resultType = Type::I8;
                narrowed = true;
            }
            uint32_t nv = fn.allocVreg();
            fn.vregTypes[nv] = t;
            Inst k0;
            k0.op = Op::CONST;
            k0.resultType = t;
            k0.dest = Operand::vreg(nv, t);
            k0.src1 = Operand::imm((int64_t)n, t);
            k0.loc = init->loc;
            init->src1 = Operand::vreg(nv, t);
            size_t at = (size_t)(init - &pb.insts[0]);
            pb.insts.insert(pb.insts.begin() + at, k0);
            // a do-while: n >= 1 trips, so the first test always holds. The
            // condition block keeps no test (it falls into the body), the
            // step tests: v = v - 1; v != 0 -> body, else out (dec / bne;
            // no branch into the test, none back to it)
            std::string bodyLabel = fn.blocks[L.body].label, outLabel = cb.insts.back().src2.name;
            Type ct = cmp->resultType;
            SourceLoc cloc = cmp->loc;
            uint32_t cv = cmp->dest.vregId;
            Inst mark;
            bool haveMark = false;
            for (auto it = cb.insts.begin(); it != cb.insts.end();) {
                if (it->op == Op::MARK && it->asmText.compare(0, 11, ".loopbound ") == 0) {
                    // (the header the body now: it runs n times, not n + 1)
                    mark = *it;
                    size_t sp = mark.asmText.find_first_of(", ", 11);
                    mark.asmText = ".loopbound " + std::to_string(n) + (sp == std::string::npos ? "" : mark.asmText.substr(sp));
                    haveMark = true;
                    it = cb.insts.erase(it);
                } else if (it->op == Op::BR_COND || (it->dest.isVreg() && (it->dest.vregId == cv || exts.count(it->dest.vregId)))) {
                    it = cb.insts.erase(it);
                } else {
                    ++it;
                }
            }
            if (haveMark) fn.blocks[L.body].insts.insert(fn.blocks[L.body].insts.begin(), mark);
            // the step: v = v - 1
            Inst br = ib.insts.back();
            SourceLoc loc = br.loc;
            ib.insts.clear();
            for (const auto& k2 : keep) ib.insts.push_back(k2);
            uint32_t dv = fn.allocVreg();
            fn.vregTypes[dv] = t;
            Inst sub;
            sub.op = Op::SUB; sub.resultType = t; sub.loc = loc;
            sub.dest = Operand::vreg(dv, t); sub.src1 = Operand::vreg(v, t); sub.src2 = Operand::imm(1, t);
            Inst st;
            st.op = Op::STORE; st.resultType = t; st.loc = loc;
            st.src1 = Operand::vreg(dv, t); st.src2 = Operand::vreg(v, t);
            ib.insts.push_back(sub);
            ib.insts.push_back(st);
            Inst ne;
            ne.op = Op::CMP_NE; ne.resultType = ct; ne.loc = cloc;
            ne.dest = Operand::vreg(cv, ct); ne.src1 = Operand::vreg(v, t); ne.src2 = Operand::imm(0, t);
            Inst bc;
            bc.op = Op::BR_COND; bc.loc = br.loc;
            bc.src1 = Operand::vreg(cv, ct); bc.dest = Operand::label(bodyLabel); bc.src2 = Operand::label(outLabel);
            ib.insts.push_back(ne);
            ib.insts.push_back(bc);
            trace("loop-count-down", fn.name, "@" + cb.label + ": " + std::to_string(n) +
                  " trips, counted down to 0 at the bottom" + (narrowed ? " (a byte)" : ""), cloc);
        }
    }
}

// A loop that fills a byte array with a constant (#1244):
//   for (i = A; i <= B; i++) g[i] = c;      (or <, i of 8 or 16 bits)
// is one call of memset(&g[A], c, n) (a DMA fill job) and i = its final
// value. Taken when g is a global of more than 256 bytes (not volatile), i a
// local in no memory, the trip count known and at least 16, and the body
// nothing but the store (its constant and its address computed for it).
void optimizeLoopFill(Module& mod) {
    for (const auto& f : mod.functions)
        if (f.name == "_memset" || f.name == "memset") return;   // (a memset of the program's own)
    bool used = false;
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "LoopFill") || fn.blocks.size() < 4 || fn.staticLinkVreg >= 0) continue;
        bool asmIn = false;
        for (const auto& blk : fn.blocks)
            for (const auto& in : blk.insts) if (in.op == Op::ASM_INLINE || in.op == Op::BR_INDIRECT) asmIn = true;
        if (asmIn) continue;
        for (size_t c = 0; c + 3 < fn.blocks.size(); c++) {
            std::map<uint32_t, int> defCount, useCount, defs;
            for (const auto& b : fn.blocks)
                for (const auto& i : b.insts) {
                    if (i.dest.isVreg()) { defCount[i.dest.vregId]++; defs[i.dest.vregId]++; }
                    if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg()) defCount[i.src2.vregId] += 2;
                    if (i.src1.isVreg()) useCount[i.src1.vregId]++;
                    if (i.src2.isVreg()) useCount[i.src2.vregId]++;
                    for (const auto& a : i.args) if (a.isVreg()) useCount[a.vregId]++;
                }
            ForLoop L;
            if (!matchForLoop(fn, c, defCount, L, 1u << 16, false, true, nullptr, true)) continue;
            if (L.values.size() < 16 || L.inc != L.body + 1) continue;
            bool consecutive = true;
            for (size_t k = 1; k < L.values.size(); k++)
                if (L.values[k] != L.values[k - 1] + 1) { consecutive = false; break; }
            if (!consecutive || fn.volatileVregs.count(L.var)) continue;
            // the body: g[i] = c alone
            const Block& bb = fn.blocks[L.body];
            std::map<uint32_t, const Inst*> defIn;   // the body's definitions
            const Inst* st = nullptr;
            bool ok = true;
            for (size_t k = 0; k < bb.insts.size() && ok; k++) {
                const Inst& i = bb.insts[k];
                if (i.op == Op::NOP || i.op == Op::MARK) continue;
                if (i.op == Op::BR && k + 1 == bb.insts.size() && i.src1.name == fn.blocks[L.inc].label) continue;
                if ((i.op == Op::CONST || i.op == Op::ADDR_ELEM || i.op == Op::ZEXT) && i.dest.isVreg() &&
                    defs[i.dest.vregId] == 1 && useCount[i.dest.vregId] == 1) {
                    defIn[i.dest.vregId] = &i;
                    continue;
                }
                if (i.op == Op::STORE && i.resultType == Type::I8 && !st) { st = &i; continue; }
                ok = false;
            }
            if (!ok || !st || !st->src1.isVreg() || !defIn.count(st->src1.vregId)) continue;
            const Inst* cv = defIn[st->src1.vregId];
            if (cv->op != Op::CONST || !cv->src1.isImm()) continue;
            // the address: g + i (an addr_elem, or one fused into the store)
            Operand base, idx;
            int64_t stride = 0;
            if (st->args.size() >= 3) {
                base = st->args[0]; idx = st->args[1];
                stride = st->args[2].isImm() ? st->args[2].immVal : 0;
            } else if (st->src2.isVreg() && defIn.count(st->src2.vregId) && defIn[st->src2.vregId]->op == Op::ADDR_ELEM) {
                const Inst* ae = defIn[st->src2.vregId];
                base = ae->src1; idx = ae->src2;
                stride = ae->args.empty() ? 2 : (ae->args[0].isImm() ? ae->args[0].immVal : 0);
            } else continue;
            if (stride != 1 || base.kind != OperandKind::GLOBAL || base.name.empty() ||
                base.name.find_first_of("+-()<> ") != std::string::npos || mod.volatileGlobals.count(base.name))
                continue;
            // (an array of more than 256 bytes: a smaller one is filled by
            // sta g,x / g,y, 4 instructions a byte, and a __budget can count it)
            auto gv = std::find_if(mod.globals.begin(), mod.globals.end(),
                                   [&](const Module::GlobalVar& g) { return g.name == base.name; });
            if (gv == mod.globals.end() || gv->size <= 256) continue;
            bool idxOk = idx.isVreg() && idx.vregId == L.var;
            if (!idxOk && idx.isVreg() && defIn.count(idx.vregId)) {
                const Inst* z = defIn[idx.vregId];
                idxOk = z->op == Op::ZEXT && z->src1.isVreg() && z->src1.vregId == L.var;
            }
            if (!idxOk) continue;
            // no way into the body or the increment but the loop's own
            for (size_t b = 0; b < fn.blocks.size() && ok; b++) {
                if (b == L.cond || b == L.body) continue;
                for (const auto& i : fn.blocks[b].insts) {
                    for (size_t t : {L.body, L.inc}) {
                        const std::string& lb = fn.blocks[t].label;
                        if (b == L.body && t == L.inc) continue;
                        if ((i.op == Op::BR && i.src1.name == lb) ||
                            (i.op == Op::BR_COND && (i.dest.name == lb || i.src2.name == lb)) ||
                            (i.op == Op::SWITCH)) ok = false;
                    }
                }
            }
            if (!ok || fn.addressTakenLabels.count(fn.blocks[L.body].label) ||
                fn.addressTakenLabels.count(fn.blocks[L.inc].label)) continue;

            int64_t first = L.values.front(), n = (int64_t)L.values.size();
            ir::SourceLoc loc = st->loc;
            std::string endLabel = fn.blocks[L.end].label;
            std::vector<Inst> out;
            Operand addr = Operand::vreg(fn.allocVreg(), Type::PTR);
            {
                Inst a; a.op = Op::ADDR_GLOBAL; a.dest = addr; a.resultType = Type::PTR;
                a.src1 = Operand::global(base.name); a.loc = loc;
                out.push_back(a);
                fn.vregTypes[addr.vregId] = Type::PTR;
            }
            if (first) {
                Operand a2 = Operand::vreg(fn.allocVreg(), Type::PTR);
                Inst a; a.op = Op::ADD; a.dest = a2; a.resultType = Type::PTR;
                a.src1 = addr; a.src2 = Operand::imm(first, Type::I16); a.loc = loc;
                out.push_back(a);
                fn.vregTypes[a2.vregId] = Type::PTR;
                addr = a2;
            }
            {
                Inst call; call.op = Op::CALL_VOID; call.resultType = Type::VOID;
                call.src1 = Operand::global("_memset");
                call.args = {addr, Operand::imm(cv->src1.immVal & 0xFF, Type::I16), Operand::imm(n, Type::I16)};
                call.callConv = CallConv::ZP;
                call.loc = loc;
                out.push_back(call);
            }
            {
                Operand fv = Operand::vreg(fn.allocVreg(), L.varType);
                fn.vregTypes[fv.vregId] = L.varType;
                int64_t mask = L.varType == Type::I8 ? 0xFF : 0xFFFF;
                Inst k; k.op = Op::CONST; k.dest = fv; k.resultType = L.varType;
                k.src1 = Operand::imm(L.finalValue & mask, L.varType); k.loc = loc;
                out.push_back(k);
                Inst s; s.op = Op::STORE; s.resultType = L.varType; s.src1 = fv;
                s.src2 = Operand::vreg(L.var, L.varType); s.loc = loc;
                out.push_back(s);
            }
            {
                Inst br; br.op = Op::BR; br.resultType = Type::VOID; br.src1 = Operand::label(endLabel); br.loc = loc;
                out.push_back(br);
            }
            trace("loop-fill", fn.name, base.name + "[" + std::to_string(first) + ".." +
                  std::to_string(first + n - 1) + "] = " + std::to_string(cv->src1.immVal & 0xFF) +
                  ": memset (#1244)", loc);
            fn.blocks[L.cond].insts = std::move(out);
            fn.blocks.erase(fn.blocks.begin() + (long)L.body, fn.blocks.begin() + (long)L.inc + 1);
            used = true;
        }
    }
    if (used && std::find(mod.externs.begin(), mod.externs.end(), "_memset") == mod.externs.end())
        mod.externs.push_back("_memset");
}

namespace {

// __budget's loops (#773), the others: a natural loop (a while / do loop, a
// for loop its matcher did not take) whose variable %v (a local in no memory)
// changes by the same constant on every way round. From its header, every
// way through the loop is followed with what was added to %v since the
// header: the same at each block, whichever way it is reached (so a write
// inside an inner loop, or on only some ways, takes the loop out), and the
// same, its step, at each jump back. A test of %v (plus a constant) against
// a constant, with a way out of the loop, that every way back passes,
// bounds it; %v's value on entry: the constant the one block jumping in
// last stores into it. Then the header runs once for each test that stays
// in, plus once. The values that the stores and the test compute are kept
// below the sign bit of every type they pass through (no wrap).
size_t typeBits(Type t) { return t == Type::I8 ? 8 : t == Type::I16 || t == Type::PTR ? 16 : t == Type::I32 ? 32 : 0; }

// The ways on from each block: its branches up to the first that ends it
// (not those after it, which never run), else the next block; SIZE_MAX: out
// of the function
std::vector<std::vector<size_t>> waysOn(const Function& fn) {
    size_t n = fn.blocks.size();
    std::map<std::string, size_t> at;
    for (size_t b = 0; b < n; b++) at[fn.blocks[b].label] = b;
    auto label = [&](const std::string& l) -> size_t { auto it = at.find(l); return it == at.end() ? SIZE_MAX : it->second; };
    std::vector<std::vector<size_t>> to(n);
    for (size_t b = 0; b < n; b++) {
        bool ended = false;
        for (const Inst& i : fn.blocks[b].insts) {
            if (i.op == Op::BR) to[b].push_back(label(i.src1.name));
            else if (i.op == Op::BR_COND) { to[b].push_back(label(i.dest.name)); to[b].push_back(label(i.src2.name)); }
            else if (i.op == Op::SWITCH) {
                to[b].push_back(label(i.src2.name));
                for (const auto& sc : i.switchCases) to[b].push_back(label(sc.second));
            } else if (i.op != Op::RET && i.op != Op::RET_VOID && i.op != Op::BR_INDIRECT) continue;
            ended = true;
            break;
        }
        if (!ended) to[b].push_back(b + 1 < n ? b + 1 : SIZE_MAX);
    }
    return to;
}

// Whether the only way out of a loop (its blocks) is the branch ending
// block t: no other branch out, no return (then a count from t's test is
// the exact number of times round, for __budget's exact)
bool onlyWayOut(const Function& fn, const std::set<size_t>& loop, size_t t, const std::vector<std::vector<size_t>>& ways) {
    for (size_t b : loop) {
        for (const Inst& i : fn.blocks[b].insts) {
            if (i.op == Op::RET || i.op == Op::RET_VOID || i.op == Op::BR_INDIRECT) return false;
            if (i.op == Op::BR || i.op == Op::BR_COND || i.op == Op::SWITCH) break;
        }
        if (b == t) continue;
        for (size_t s : ways[b]) if (s == SIZE_MAX || !loop.count(s)) return false;
    }
    return true;
}

// What a loop does to a variable of the loop around it (#773): the step of
// each way round (the least, the most), and on each way out what was added
// since the header on that pass, with the values computed from it (offsets
// from it at the header, bits) and those stored
using LoopChain = std::set<std::pair<int64_t, size_t>>;
struct LoopWalk {
    bool haveStep = false;
    int64_t stepLo = 0, stepHi = 0;
    struct Exit { size_t to; int64_t lo, hi; LoopChain chain; };
    std::vector<Exit> exits;
    std::vector<LoopChain> stores;
};

// (factsIn: __assume's facts, #768: a test's bound in a variable, or the
// start copied from one, taken at an end of its interval: pick bit 0 the
// start's (0 low, 1 high), bit 1 the bounds'; *assumedUsed set when one was;
// walkOut: only what the loop does to var, for the loop around it, #773)
bool countLoop(const Function& fn, size_t h, const std::set<size_t>& natural, const std::map<uint32_t, int>& defCount,
               uint32_t var, size_t maxPasses, size_t& passes, bool& exact,
               const std::vector<AssumeFacts>* factsIn = nullptr, int pick = 0, bool* assumedUsed = nullptr,
               LoopWalk* walkOut = nullptr, const std::map<size_t, std::set<size_t>>* loopsIn = nullptr) {
    const std::set<uint32_t> noFacts = factsIn ? noAssumeFacts(fn) : std::set<uint32_t>{};
    // (a read of a variable with a fact: its interval; the copies, zero-
    // extensions and sign-extensions that keep its value)
    auto factRead = [&](const Inst& i, const AssumeFacts& f, std::map<uint32_t, AssumedRange>& from) {
        if (!factsIn || !i.dest.isVreg()) return;
        from.erase(i.dest.vregId);
        if ((i.op != Op::DEREF && i.op != Op::COPY && i.op != Op::ZEXT && i.op != Op::SEXT) || !i.src1.isVreg()) return;
        auto s = f.find(i.src1.vregId);
        AssumedRange r;
        if (s != f.end() && i.src1.vregId != var) r = s->second;
        else if (auto d = from.find(i.src1.vregId); d != from.end()) r = d->second;
        else return;
        size_t sb = typeBits(i.src1.type);
        if (i.op == Op::ZEXT && r.lo < 0) return;
        if (i.op == Op::SEXT && (r.lo < 0 || !sb || r.hi >= ((int64_t)1 << (sb - 1)))) return;
        from[i.dest.vregId] = r;
    };
    auto factValue = [&](const Operand& o, const AssumeFacts& f, const std::map<uint32_t, AssumedRange>& from,
                         bool start, int64_t& c) {
        if (!factsIn || !o.isVreg() || o.vregId == var) return false;
        const AssumedRange* r = nullptr;
        if (auto s = f.find(o.vregId); s != f.end()) r = &s->second;
        else if (auto d = from.find(o.vregId); d != from.end()) r = &d->second;
        if (!r) return false;
        c = (pick & (start ? 1 : 2)) ? r->hi : r->lo;
        if (assumedUsed) *assumedUsed = true;
        return true;
    };
    size_t n = fn.blocks.size();
    std::map<std::string, size_t> at;
    for (size_t b = 0; b < n; b++) at[fn.blocks[b].label] = b;
    // the loop: its blocks that come back to the header by the ways that run
    // (naturalLoops counts the branches after a block's end too)
    auto ways = waysOn(fn);
    std::set<size_t> loop{h};
    for (bool more = true; more;) {
        more = false;
        for (size_t b : natural)
            if (!loop.count(b))
                for (size_t s : ways[b])
                    if (s != SIZE_MAX && loop.count(s) && loop.insert(b).second) more = true;
    }
    auto vt = fn.vregTypes.find(var);
    size_t vbits = typeBits(vt != fn.vregTypes.end() ? vt->second : Type::I16);
    if (!vbits) return false;
    using Chain = LoopChain;   // (offset from %v at the header, bits): each value computed
    // the loops inside that change %v (#773): each taken as one step, from
    // its header to its ways out: what it adds each time round (its own
    // walk) times the times round its count allows (exact: all of them; else
    // 0 to all), plus what its last pass adds to the way out
    struct Inner { LoopWalk w; int64_t rmin, rmax; };
    std::map<size_t, Inner> inner;
    {
        std::map<size_t, std::set<size_t>> own;
        if (!loopsIn) own = naturalLoops(fn);
        const auto& nl = loopsIn ? *loopsIn : own;
        std::vector<std::pair<size_t, std::set<size_t>>> cands;
        for (const auto& [ih, nat] : nl) {
            if (ih == h || !loop.count(ih)) continue;
            std::set<size_t> L{ih};
            for (bool more = true; more;) {
                more = false;
                for (size_t b : nat)
                    if (!L.count(b))
                        for (size_t s : ways[b])
                            if (s != SIZE_MAX && L.count(s) && L.insert(b).second) more = true;
            }
            if (L.count(h) || !std::includes(loop.begin(), loop.end(), L.begin(), L.end())) continue;
            bool writes = false;
            for (size_t b : L)
                for (const Inst& i : fn.blocks[b].insts)
                    if ((i.op == Op::STORE && i.src2.isVreg() && i.src2.vregId == var) ||
                        (i.op != Op::STORE && i.dest.isVreg() && i.dest.vregId == var)) writes = true;
            if (writes) cands.push_back({ih, L});
        }
        std::set<uint32_t> addressed;
        for (const auto& b : fn.blocks)
            for (const auto& i : b.insts)
                if (i.op == Op::ADDR_LOCAL && i.src1.isVreg()) addressed.insert(i.src1.vregId);
        for (const auto& [ih, L] : cands) {
            bool nested = false;   // (inside another: that one's walk takes it)
            for (const auto& [oh, O] : cands)
                if (oh != ih && O.count(ih) && O.size() > L.size()) nested = true;
            if (nested) continue;
            // entered only at its header
            for (size_t b : loop)
                if (!L.count(b))
                    for (size_t s : ways[b])
                        if (s != ih && s != SIZE_MAX && L.count(s)) return false;
            Inner in;
            size_t ip;
            bool ie;
            if (!countLoop(fn, ih, nl.at(ih), defCount, var, maxPasses, ip, ie, nullptr, 0, nullptr, &in.w, &nl) || !in.w.haveStep)
                return false;
            // its count: by any variable it steps (markLoopBounds' way)
            size_t best = SIZE_MAX;
            bool bestExact = false;
            std::set<uint32_t> vs;
            for (size_t b : L)
                for (const Inst& i : fn.blocks[b].insts) {
                    uint32_t w = i.op == Op::STORE && i.src2.isVreg() ? i.src2.vregId : i.dest.isVreg() ? i.dest.vregId : UINT32_MAX;
                    if (w != UINT32_MAX && w != var && fn.localSlotVregs.count(w) && !fn.memoryVregs.count(w) && !addressed.count(w))
                        vs.insert(w);
                }
            for (uint32_t v : vs) {
                size_t p;
                bool ex;
                if (!countLoop(fn, ih, nl.at(ih), defCount, v, maxPasses, p, ex, nullptr, 0, nullptr, nullptr, &nl)) continue;
                if (ex) { best = p; bestExact = true; break; }
                best = std::min(best, p);
            }
            if (best == SIZE_MAX || best == 0) return false;
            in.rmax = (int64_t)best - 1;
            in.rmin = bestExact ? in.rmax : 0;
            inner[ih] = std::move(in);
        }
    }
    // ext: 1 zero-extended on the way from %v, 2 sign-extended (#1165)
    // (off to hi: what was added to %v since the header, the least and the
    // most, as the ways to a block add different amounts, #773)
    struct Val { int64_t off; size_t bits; Chain chain; int ext = 0; int64_t hi = 0; };
    struct Test { int64_t off; size_t bits; Chain chain; Op op; int64_t bound; bool stayIfTrue; size_t block; int ext = 0; int64_t hi = 0;
                  int writes = 0; bool last = false; };   // (writes: %v's in the block before it; last: the next pass starts from what it read)
    std::map<size_t, std::vector<Test>> testsIn;    // per block (followed again: replaced)
    std::map<size_t, std::vector<Chain>> storesIn;
    std::map<size_t, std::pair<int64_t, int64_t>> delta;   // block -> added to %v since the header, at its start: the least, the most
    std::map<size_t, size_t> regrown;         // (a block whose range grew again: an inner loop that steps %v gives up)
    std::map<size_t, Chain> entryChain;       // block -> the values %v at its start was computed from
    std::vector<std::vector<size_t>> succ(n);   // the ways on (inside the loop or out)
    std::set<size_t> latches;
    bool haveStep = false;
    int64_t stepLo = 0, stepHi = 0;   // (the step of each way round: the least, the most)
    std::vector<size_t> work{h};
    delta[h] = {0, 0};
    entryChain[h] = {{0, vbits}};
    auto isConst = [&](const Operand& o, int64_t& c) { return isConstOperand(fn, o, c, defCount); };
    // a way on from block `from` with lo to hi added: out (a way out, for
    // walkOut), back to the header, into a block (followed), or into a loop
    // inside (its ways out followed with what it adds)
    std::function<bool(size_t, size_t, int64_t, int64_t, const Chain&)> goTo =
        [&](size_t from, size_t s, int64_t lo, int64_t hi, const Chain& ch) -> bool {
        if (s == SIZE_MAX || !loop.count(s)) {
            if (walkOut) walkOut->exits.push_back({s, lo, hi, ch});
            return true;
        }
        if (s == h) {
            stepLo = haveStep ? std::min(stepLo, lo) : lo;
            stepHi = haveStep ? std::max(stepHi, hi) : hi;
            haveStep = true;
            latches.insert(from);
            return true;
        }
        if (std::find(succ[from].begin(), succ[from].end(), s) == succ[from].end()) succ[from].push_back(s);
        auto d = delta.find(s);
        bool grew = d == delta.end();
        if (grew) delta[s] = {lo, hi};
        else if (lo < d->second.first || hi > d->second.second) {
            d->second = {std::min(d->second.first, lo), std::max(d->second.second, hi)};
            grew = true;
            if (++regrown[s] > 4 * n + 16) return false;   // (a loop inside adds to %v each time round)
        }
        size_t had = entryChain[s].size();
        entryChain[s].insert(ch.begin(), ch.end());
        if (!grew && entryChain[s].size() == had) return true;
        auto in = inner.find(s);
        if (in == inner.end()) { work.push_back(s); return true; }
        const LoopWalk& w = in->second.w;
        const int64_t rmin = in->second.rmin, rmax = in->second.rmax;
        const auto D = delta[s];
        const Chain base = entryChain[s];
        // (its values: r times round, r from 0 to the most; at a way out, r
        // the times round it can have made then)
        auto span = [&](int64_t r0, int64_t r1, int64_t& a, int64_t& b) {
            a = std::min(r0 * w.stepLo, r1 * w.stepLo);
            b = std::max(r0 * w.stepHi, r1 * w.stepHi);
        };
        auto shift = [&](const Chain& c, int64_t a, int64_t b) {
            Chain o;
            for (const auto& [off, bits] : c) { o.insert({D.first + a + off, bits}); o.insert({D.second + b + off, bits}); }
            return o;
        };
        int64_t ma, mb, ea, eb;
        span(0, rmax, ma, mb);
        span(rmin, rmax, ea, eb);
        auto& st = storesIn[s];
        st.clear();
        for (const auto& c : w.stores) st.push_back(shift(c, ma, mb));
        for (const auto& e : w.exits) {
            Chain c = base;
            Chain sc = shift(e.chain, ea, eb);
            c.insert(sc.begin(), sc.end());
            if (!goTo(s, e.to, D.first + ea + e.lo, D.second + eb + e.hi, c)) return false;
        }
        return true;
    };
    while (!work.empty()) {
        size_t b = work.back();
        work.pop_back();
        int64_t cur = delta[b].first, curHi = delta[b].second;
        Chain curChain = entryChain[b];
        auto& tests = testsIn[b];
        auto& stores = storesIn[b];
        tests.clear();
        stores.clear();
        succ[b].clear();
        std::map<uint32_t, Val> vals;
        std::map<uint32_t, Test> cmps;
        int writes = 0;   // (%v's in this block so far)
        auto val = [&](const Operand& o, Val& v) {
            if (!o.isVreg()) return false;
            if (o.vregId == var) { v = {cur, vbits, curChain, 0, curHi}; return true; }
            auto it = vals.find(o.vregId);
            if (it == vals.end()) return false;
            v = it->second;
            return true;
        };
        // what an instruction computes from %v, if it does
        auto derive = [&](const Inst& i, Val& out) {
            Val a;
            int64_t c;
            size_t rb = typeBits(i.resultType);
            switch (i.op) {
                case Op::DEREF: case Op::COPY: case Op::ZEXT: case Op::SEXT: case Op::TRUNC:
                    if (!val(i.src1, a)) return false;
                    out = a;
                    if (i.op == Op::TRUNC) { if (!rb) return false; out.bits = std::min(out.bits, rb); }
                    if (i.op == Op::ZEXT) out.ext = std::max(out.ext, 1);
                    if (i.op == Op::SEXT) out.ext = 2;
                    return true;
                case Op::ADD: case Op::SUB:
                    if (val(i.src1, a) && isConst(i.src2, c)) out = a;
                    else if (i.op == Op::ADD && val(i.src2, a) && isConst(i.src1, c)) out = a;
                    else return false;
                    if (!rb) return false;
                    out.off += i.op == Op::ADD ? c : -c;
                    out.hi += i.op == Op::ADD ? c : -c;
                    out.bits = std::min(out.bits, rb);
                    out.chain.insert({out.off, out.bits});
                    out.chain.insert({out.hi, out.bits});
                    return true;
                default:
                    return false;
            }
        };
        std::vector<size_t> to;
        bool ended = false;
        const auto& insts = fn.blocks[b].insts;
        AssumeFacts bf = factsIn ? (*factsIn)[b] : AssumeFacts{};   // (#768: before insts[k])
        std::map<uint32_t, AssumedRange> fromFact;
        for (size_t k = 0; k < insts.size() && !ended; k++) {
            const Inst& i = insts[k];
            if (factsIn && k > 0) stepAssumeFacts(insts[k - 1], bf, noFacts);
            switch (i.op) {
                case Op::ASM_INLINE: case Op::ADDR_LABEL: case Op::BR_INDIRECT: case Op::STORE_ZP:
                    return false;
                default: break;
            }
            Val v;
            if ((i.op == Op::STORE && i.src2.isVreg() && i.src2.vregId == var) ||
                (i.dest.isVreg() && i.dest.vregId == var)) {
                bool st = i.op == Op::STORE;
                if (st ? !val(i.src1, v) : !derive(i, v)) return false;
                cur = v.off;
                curHi = v.hi;
                writes++;
                v.chain.insert({v.off, vbits});
                v.chain.insert({v.hi, vbits});
                stores.push_back(v.chain);
                curChain = v.chain;
                continue;
            }
            if (i.dest.isVreg()) { vals.erase(i.dest.vregId); cmps.erase(i.dest.vregId); }
            factRead(i, bf, fromFact);
            if (i.dest.isVreg() && derive(i, v)) { vals[i.dest.vregId] = v; continue; }
            if (i.op >= Op::CMP_EQ && i.op <= Op::CMP_GEU && i.dest.isVreg()) {
                int64_t c;
                Op op = i.op;
                bool ok = false;
                auto bnd = [&](const Operand& o, int64_t& x) { return isConst(o, x) || factValue(o, bf, fromFact, false, x); };
                if (val(i.src1, v) && bnd(i.src2, c)) ok = true;
                else if (val(i.src2, v) && bnd(i.src1, c)) {
                    ok = true;   // c < v: v > c
                    switch (op) {
                        case Op::CMP_LT: op = Op::CMP_GT; break;   case Op::CMP_GT: op = Op::CMP_LT; break;
                        case Op::CMP_LE: op = Op::CMP_GE; break;   case Op::CMP_GE: op = Op::CMP_LE; break;
                        case Op::CMP_LTU: op = Op::CMP_GTU; break; case Op::CMP_GTU: op = Op::CMP_LTU; break;
                        case Op::CMP_LEU: op = Op::CMP_GEU; break; case Op::CMP_GEU: op = Op::CMP_LEU; break;
                        default: break;
                    }
                }
                size_t cb = typeBits(i.resultType);
                if (ok && cb) cmps[i.dest.vregId] = {v.off, std::min(v.bits, cb), v.chain, op, c, true, b, v.ext, v.hi, writes};
                continue;
            }
            auto label = [&](const std::string& l) -> size_t { auto it = at.find(l); return it == at.end() ? SIZE_MAX : it->second; };
            if (i.op == Op::BR) { to.push_back(label(i.src1.name)); ended = true; }
            else if (i.op == Op::BR_COND) {
                size_t t = label(i.dest.name), f = label(i.src2.name);
                to.push_back(t);
                to.push_back(f);
                ended = true;
                bool tIn = t != SIZE_MAX && loop.count(t), fIn = f != SIZE_MAX && loop.count(f);
                if (tIn != fIn) {
                    auto cm = cmps.find(i.src1.isVreg() ? i.src1.vregId : UINT32_MAX);
                    if (cm != cmps.end()) { tests.push_back(cm->second); tests.back().stayIfTrue = tIn; }
                    else if (val(i.src1, v)) tests.push_back({v.off, v.bits, v.chain, Op::CMP_NE, 0, tIn, b, v.ext, v.hi, writes});
                    // (back to the header straight after the test, %v not
                    // written since it read it: the next pass starts from it)
                    if (!tests.empty() && tests.back().block == b && tests.back().writes == writes && (tIn ? t : f) == h &&
                        tests.back().bits == vbits)
                        tests.back().last = true;
                }
            } else if (i.op == Op::SWITCH) {
                to.push_back(label(i.src2.name));
                for (const auto& sc : i.switchCases) to.push_back(label(sc.second));
                ended = true;
            } else if (i.op == Op::RET || i.op == Op::RET_VOID) ended = true;
        }
        if (!ended) to.push_back(b + 1 < n ? b + 1 : SIZE_MAX);
        for (size_t s : to)
            if (!goTo(b, s, cur, curHi, curChain)) return false;
    }
    std::vector<Test> tests;
    std::vector<Chain> stores;
    for (auto& [b, t] : testsIn) tests.insert(tests.end(), t.begin(), t.end());
    for (auto& [b, c] : storesIn) stores.insert(stores.end(), c.begin(), c.end());
    if (walkOut) {   // (what the loop does to %v, for the loop around it)
        walkOut->haveStep = haveStep;
        walkOut->stepLo = stepLo;
        walkOut->stepHi = stepHi;
        walkOut->stores = stores;
        return true;
    }
    // (every way round steps the same way: up, or down)
    if (!haveStep || (stepLo <= 0 && stepHi >= 0) || tests.empty()) return false;
    const int64_t step = stepLo;   // (when every way round steps the same)
    // dominators in the loop, from its header (the ways followed above)
    std::vector<size_t> blocks;
    for (const auto& [b, d] : delta) blocks.push_back(b);
    std::map<size_t, std::set<size_t>> dom;
    std::map<size_t, std::vector<size_t>> pred;
    for (size_t b : blocks) for (size_t s : succ[b]) pred[s].push_back(b);
    std::set<size_t> all(blocks.begin(), blocks.end());
    for (size_t b : blocks) dom[b] = b == h ? std::set<size_t>{h} : all;
    for (bool more = true; more;) {
        more = false;
        for (size_t b : blocks) {
            if (b == h) continue;
            std::set<size_t> d = all;
            for (size_t p : pred[b]) {
                std::set<size_t> x;
                std::set_intersection(d.begin(), d.end(), dom[p].begin(), dom[p].end(), std::inserter(x, x.begin()));
                d = std::move(x);
            }
            d.insert(b);
            if (d != dom[b]) { dom[b] = std::move(d); more = true; }
        }
    }
    // the value on entry: the one block jumping in from outside stores a constant
    size_t entry = SIZE_MAX;
    for (size_t b = 0; b < n; b++) {
        if (loop.count(b)) continue;
        bool into = std::find(ways[b].begin(), ways[b].end(), h) != ways[b].end();
        if (!into) continue;
        if (entry != SIZE_MAX) return false;
        entry = b;
    }
    if (entry == SIZE_MAX) return false;
    int64_t init = 0;
    bool haveInit = false;
    AssumeFacts ef = factsIn ? (*factsIn)[entry] : AssumeFacts{};   // (#768: before the instruction)
    std::map<uint32_t, AssumedRange> efrom;
    for (size_t k = 0; k < fn.blocks[entry].insts.size(); k++) {
        const Inst& i = fn.blocks[entry].insts[k];
        if (factsIn && k > 0) stepAssumeFacts(fn.blocks[entry].insts[k - 1], ef, noFacts);
        if (i.op == Op::BR || i.op == Op::BR_COND || i.op == Op::SWITCH) break;
        factRead(i, ef, efrom);
        if (i.op == Op::ASM_INLINE) haveInit = false;
        bool st = i.op == Op::STORE && i.src2.isVreg() && i.src2.vregId == var;
        if (!st && !(i.dest.isVreg() && i.dest.vregId == var) &&
            !(i.op == Op::STORE_ZP && i.src2.isVreg() && i.src2.vregId == var)) continue;
        const Operand& src = i.src1;
        haveInit = (st || i.op == Op::CONST || i.op == Op::COPY) && isConst(src, init);
        // (i = n, n with a fact: an end of its interval, #768)
        if (!haveInit && (st || i.op == Op::COPY)) haveInit = factValue(src, ef, efrom, true, init);
        if (!haveInit && st && src.isVreg()) {   // (a constant truncated: for a char)
            auto dc = defCount.find(src.vregId);
            for (const auto& tb : fn.blocks)
                for (const auto& t : tb.insts)
                    if (dc != defCount.end() && dc->second == 1 && t.op == Op::TRUNC && t.dest.isVreg() &&
                        t.dest.vregId == src.vregId && isConst(t.src1, init)) {
                        size_t tbits = typeBits(t.resultType);
                        if (tbits == 8 || tbits == 16) { init &= ((int64_t)1 << tbits) - 1; haveInit = true; }
                    }
        }
    }
    // (its own fact where the block jumps in: the facts there follow the
    // block's writes, n = count; __assume(n <= 40), #768)
    if (!haveInit && factsIn) {
        if (auto f = ef.find(var); f != ef.end()) {
            init = (pick & 1) ? f->second.hi : f->second.lo;
            if (assumedUsed) *assumedUsed = true;
            haveInit = true;
        }
    }
    if (!haveInit) return false;
    // each test that every way back passes: the passes it allows, the fewest
    // (exact: the loop's only way out is that test's)
    bool found = false;
    passes = SIZE_MAX;
    exact = false;
    for (const Test& t : tests) {
        bool every = true;
        for (size_t l : latches) if (!dom[l].count(t.block)) every = false;
        if (!every) continue;
        int64_t limit = (int64_t)1 << (t.bits - 1);
        // unsigned (#1165): a test that reads %v unsigned (an unsigned compare,
        // or zero-extended; == and != at its own width), not sign-extended:
        // its values 0 to 2^bits - 1, not only below the sign bit (no wrap)
        bool uns = t.ext != 2 && (t.ext == 1 || t.op >= Op::CMP_LTU || t.op == Op::CMP_EQ || t.op == Op::CMP_NE);
        int64_t bound = t.bound;
        int64_t start = init;
        if (uns) {
            start &= ((int64_t)1 << vbits) - 1;
            if (t.ext == 0) bound &= ((int64_t)1 << t.bits) - 1;
            if (bound < 0) continue;
        } else if (bound < 0 || bound >= limit) continue;
        Chain own = t.chain;
        own.insert({t.off, t.bits});
        own.insert({t.hi, t.bits});
        if (stepLo != stepHi || t.off != t.hi) {
            // steps that differ between the ways round (#773): the most
            // passes are those of the least step, the test reading the
            // least added (up; the most, down), for a test that keeps the
            // loop going while %v is below a bound (up) or above it (down).
            // Never exact. %v's values: from the start to the last that
            // passes the test, plus the largest step (or the most passes
            // at the largest step), each value computed from them fitting
            bool up = stepLo > 0;
            bool less = t.op == Op::CMP_LT || t.op == Op::CMP_LE || t.op == Op::CMP_LTU || t.op == Op::CMP_LEU;
            bool more = t.op == Op::CMP_GT || t.op == Op::CMP_GE || t.op == Op::CMP_GTU || t.op == Op::CMP_GEU;
            bool orEq = t.op == Op::CMP_LE || t.op == Op::CMP_LEU || t.op == Op::CMP_GE || t.op == Op::CMP_GEU;
            bool below = (less && t.stayIfTrue) || (more && !t.stayIfTrue);   // (stays while x <= L)
            bool above = (more && t.stayIfTrue) || (less && !t.stayIfTrue);   // (stays while x >= G)
            if (up ? !below : !above) continue;
            // L (G): the last x that stays: x < b stays to b - 1, !(x > b) to b
            int64_t edge = up ? (t.stayIfTrue == orEq ? bound : bound - 1) : (t.stayIfTrue == orEq ? bound : bound + 1);
            int64_t s = up ? stepLo : stepHi, w = up ? t.off : t.hi;
            size_t p = 0;
            bool ok = true;
            for (int64_t k = 0;; k++) {
                int64_t x = start + k * s + w;
                p++;
                if (up ? x > edge : x < edge) break;
                if (p > maxPasses) { ok = false; break; }
            }
            if (!ok) continue;
            int64_t lo = start, hi = start;
            // (the test the only way back, the next pass starting from the
            // value it read: that value passed it)
            bool fromTest = t.last && latches.size() == 1 && latches.count(t.block);
            if (up) hi = std::min(start + (int64_t)(p - 1) * stepHi, fromTest ? edge : edge - t.off + stepHi);
            else lo = std::max(start + (int64_t)(p - 1) * stepLo, fromTest ? edge : edge - t.hi + stepLo);
            hi = std::max(hi, start);
            lo = std::min(lo, start);
            auto fitsAll = [&](const Chain& c) {
                for (const auto& [off, bits] : c)
                    for (int64_t v : {lo, hi}) {
                        int64_t x = v + off;
                        if (x < 0 || x >= ((int64_t)1 << (uns ? bits : bits - 1))) return false;
                    }
                return true;
            };
            if (!fitsAll(own)) continue;
            for (const auto& c : stores) if (!fitsAll(c)) ok = false;
            if (!ok) continue;
            if (!found || p < passes) exact = false;
            found = true;
            passes = std::min(passes, p);
            continue;
        }
        // (the stores: on each pass that goes round again; the last one's
        // only where the test reads them, in its chain)
        size_t p = 0;
        bool ok = true;
        auto fits = [&](const Chain& c, int64_t v) {
            for (const auto& [off, bits] : c) {
                int64_t x = v + off;
                if (x < 0 || x >= ((int64_t)1 << (uns ? bits : bits - 1))) return false;
            }
            return true;
        };
        for (int64_t k = 0;; k++) {
            int64_t v = start + k * step;
            if (!fits(own, v)) { ok = false; break; }
            int64_t x = v + t.off;
            bool r;
            switch (t.op) {
                case Op::CMP_LT: case Op::CMP_LTU: r = x < bound; break;
                case Op::CMP_LE: case Op::CMP_LEU: r = x <= bound; break;
                case Op::CMP_GT: case Op::CMP_GTU: r = x > bound; break;
                case Op::CMP_GE: case Op::CMP_GEU: r = x >= bound; break;
                case Op::CMP_NE: r = x != bound; break;
                case Op::CMP_EQ: r = x == bound; break;
                default: ok = false; r = false; break;
            }
            if (!ok) break;
            p++;
            if (r != t.stayIfTrue) break;
            for (const auto& c : stores) if (!fits(c, v)) ok = false;
            if (!ok || p > maxPasses) { ok = false; break; }
        }
        if (!ok) continue;
        bool only = onlyWayOut(fn, loop, t.block, ways);
        if (!found || p < passes || (p == passes && only)) exact = only;
        found = true;
        passes = std::min(passes, p);
    }
    return found;
}

} // namespace

// __budget's loops (#773): a counted for loop (matchForLoop: a constant
// start, end and step, the variable written only by its increment, the
// body entered only at its top) gets .loopbound N at the start of its
// condition, N the times the condition runs (its iterations + 1), for the
// check of the code's time (BudgetCheck.hpp); the other loops (while, do)
// that countLoop counts get .loopbound N at their header, N the times it
// runs. Always on: a budget in another
// file can call the function. A copy of the condition (inlined, unrolled)
// runs at most as often, so the tag stays true where passes copy it.
// __assume's facts in the code (#768), where a variable's interval is in
// force (assumeFactsIn): a value that copies or extends the variable,
// defined once, has the interval's top bits known 0 (fn.assumedZero, for
// KnownBits: x << 2 of an x below 40 fits a byte); a 16-bit (32-bit)
// variable whose interval, not negative, fits a byte (16 bits) is read as
// zext(trunc v) in arithmetic, compares and element addresses, which
// TypeNarrowing and the code generator then do in fewer bytes (the low
// byte of a variable costs nothing to read)
void optimizeAssumeFacts(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "AssumeFacts")) continue;
        const std::vector<AssumeFacts> factsIn = assumeFactsIn(fn);
        if (std::all_of(factsIn.begin(), factsIn.end(), [](const AssumeFacts& f) { return f.empty(); }) &&
            std::none_of(fn.blocks.begin(), fn.blocks.end(), [](const Block& b) {
                return std::any_of(b.insts.begin(), b.insts.end(), [](const Inst& i) { return i.op == Op::ASSUME; }); }))
            continue;
        const std::set<uint32_t> no = noAssumeFacts(fn);
        std::map<uint32_t, int> defs;
        for (const auto& b : fn.blocks)
            for (const auto& i : b.insts)
                if (i.dest.isVreg() && i.op != Op::STORE && i.op != Op::STORE_ZP) defs[i.dest.vregId]++;
        auto bitLen = [](int64_t v) { int n = 0; while (v > 0) { n++; v >>= 1; } return n; };
        auto widthOf = [](Type t) { return t == Type::I8 ? 8 : t == Type::I16 || t == Type::PTR ? 16 : t == Type::I32 ? 32 : 0; };
        auto zeroAbove = [&](int64_t hi, int w) -> uint64_t {
            int n = bitLen(hi);
            if (w <= 0 || n >= w) return 0;
            uint64_t m = w >= 64 ? ~0ULL : ((1ULL << w) - 1);
            return ~((1ULL << n) - 1) & m;
        };
        auto note = [&](uint32_t v, uint64_t z) { if (z) fn.assumedZero[v] |= z; };
        for (size_t b = 0; b < fn.blocks.size(); b++) {
            AssumeFacts f = factsIn[b];
            auto& insts = fn.blocks[b].insts;
            for (size_t k = 0; k < insts.size(); k++) {
                // (the facts before insts[k]; insts[k] stays the instruction
                // being looked at as reads are inserted before it)
                Inst& i = insts[k];
                if (i.op == Op::ASSUME || f.empty()) { stepAssumeFacts(i, f, no); continue; }
                auto factOf = [&](const Operand& o) -> const AssumedRange* {
                    if (!o.isVreg()) return nullptr;
                    auto it = f.find(o.vregId);
                    return it == f.end() ? nullptr : &it->second;
                };
                // a copy or an extension of the variable: known top bits
                if ((i.op == Op::ZEXT || i.op == Op::COPY || i.op == Op::DEREF || i.op == Op::TRUNC || i.op == Op::SEXT) &&
                    i.dest.isVreg() && defs[i.dest.vregId] == 1 && !fn.localSlotVregs.count(i.dest.vregId) &&
                    !fn.memoryVregs.count(i.dest.vregId)) {
                    const AssumedRange* r = factOf(i.src1);
                    int sw = widthOf(i.src1.type);
                    if (r && r->lo >= 0 && (i.op != Op::SEXT || (sw && r->hi < ((int64_t)1 << (sw - 1))))) {
                        note(i.dest.vregId, zeroAbove(r->hi, widthOf(i.resultType)));
                        trace("assume", fn.name, "%" + std::to_string(i.dest.vregId) + " below " + std::to_string(r->hi + 1), i.loc);
                    }
                }
                // a wide variable read in fewer bytes
                bool narrowUse = false;
                switch (i.op) {
                    case Op::ADD: case Op::SUB: case Op::MUL: case Op::MUL_U: case Op::DIV_U: case Op::MOD_U:
                    case Op::AND: case Op::OR: case Op::XOR: case Op::SHL: case Op::LSL: case Op::SHR: case Op::LSR:
                    case Op::ADDR_ELEM:
                        narrowUse = true; break;
                    default:
                        narrowUse = i.op >= Op::CMP_EQ && i.op <= Op::CMP_GEU;
                }
                if (narrowUse) {
                    std::vector<Operand*> ops;
                    if (i.op == Op::ADDR_ELEM) ops = {&i.src2};
                    else if (i.op == Op::SHL || i.op == Op::LSL || i.op == Op::SHR || i.op == Op::LSR) ops = {&i.src1};
                    else ops = {&i.src1, &i.src2};
                    std::map<uint32_t, Operand> made;   // (a variable read twice: once)
                    std::vector<Inst> before;
                    for (Operand* o : ops) {
                        const AssumedRange* r = factOf(*o);
                        Type wt = o->type;
                        if (!r || r->lo < 0 || !fn.localSlotVregs.count(o->vregId)) continue;
                        // (a byte variable as an element's index: zext(v), which
                        // costs nothing, carries what is known of it)
                        if (wt == Type::I8 && i.op == Op::ADDR_ELEM && r->hi < 0xFF) {
                            uint32_t z = fn.allocVreg();
                            fn.vregTypes[z] = Type::I16;
                            Inst ze;
                            ze.op = Op::ZEXT;
                            ze.resultType = Type::I16;
                            ze.dest = Operand::vreg(z, Type::I16);
                            ze.src1 = *o;
                            ze.loc = i.loc;
                            note(z, zeroAbove(r->hi, 16));
                            trace("assume", fn.name, "%" + std::to_string(o->vregId) + " an index below " + std::to_string(r->hi + 1), i.loc);
                            *o = ze.dest;
                            before.push_back(ze);
                            continue;
                        }
                        Type nt = wt == Type::I16 && r->hi <= 0xFF ? Type::I8
                                : wt == Type::I32 && r->hi <= 0xFF ? Type::I8
                                : wt == Type::I32 && r->hi <= 0xFFFF ? Type::I16 : Type::VOID;
                        if (nt == Type::VOID) continue;
                        auto m = made.find(o->vregId);
                        if (m != made.end()) { *o = m->second; continue; }
                        uint32_t t = fn.allocVreg(), z = fn.allocVreg();
                        fn.vregTypes[t] = nt;
                        fn.vregTypes[z] = wt;
                        Inst tr;
                        tr.op = Op::TRUNC;
                        tr.resultType = nt;
                        tr.dest = Operand::vreg(t, nt);
                        tr.src1 = *o;
                        tr.loc = i.loc;
                        Inst ze;
                        ze.op = Op::ZEXT;
                        ze.resultType = wt;
                        ze.dest = Operand::vreg(z, wt);
                        ze.src1 = Operand::vreg(t, nt);
                        ze.loc = i.loc;
                        note(t, zeroAbove(r->hi, widthOf(nt)));
                        note(z, zeroAbove(r->hi, widthOf(wt)));
                        trace("assume", fn.name, "%" + std::to_string(o->vregId) + " read in " + std::to_string(widthOf(nt)) +
                              " bits (below " + std::to_string(r->hi + 1) + ")", i.loc);
                        made[o->vregId] = ze.dest;
                        *o = ze.dest;
                        before.push_back(tr);
                        before.push_back(ze);
                    }
                    if (!before.empty()) {
                        Inst cur = insts[k];
                        insts.insert(insts.begin() + k, before.begin(), before.end());
                        k += before.size();
                        (void)cur;
                    }
                }
                stepAssumeFacts(insts[k], f, no);
            }
        }
    }
}

void markLoopBounds(Module& mod) {
    for (auto& fn : mod.functions) {
        const std::vector<AssumeFacts> factsIn = assumeFactsIn(fn);   // (#768)
        std::map<uint32_t, int> defCount;
        for (const auto& b : fn.blocks)
            for (const auto& i : b.insts) {
                if (i.dest.isVreg()) defCount[i.dest.vregId]++;
                if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg()) defCount[i.src2.vregId] += 2;
            }
        for (size_t c = 0; c < fn.blocks.size(); c++) {
            Block& cb = fn.blocks[c];
            if (!cb.insts.empty() && cb.insts.front().op == Op::MARK &&
                cb.insts.front().asmText.compare(0, 10, ".loopbound") == 0) continue;   // (link time: tagged)
            ForLoop L;
            if (!matchForLoop(fn, c, defCount, L, 1u << 20, true, true)) {
                // (a bound in a variable: counted at each end of its
                // __assume interval, the larger count; never exact, #768)
                if (factsIn[c].empty()) continue;
                std::map<uint32_t, int64_t> lo, hi;
                for (const auto& [v, r] : factsIn[c]) { lo[v] = r.lo; hi[v] = r.hi; }
                ForLoop La, Lb;
                bool a = matchForLoop(fn, c, defCount, La, 1u << 20, true, true, &lo);
                bool b = matchForLoop(fn, c, defCount, Lb, 1u << 20, true, true, &hi);
                if (!a && !b) continue;
                L = !b || (a && La.values.size() >= Lb.values.size()) ? La : Lb;
            }
            std::set<std::string> bodyLabels;
            for (size_t b = L.body; b < L.inc; b++) bodyLabels.insert(fn.blocks[b].label);
            bool ok = true;
            for (size_t b = L.body; b < L.inc && ok; b++) {
                if (fn.addressTakenLabels.count(fn.blocks[b].label)) ok = false;
                for (const auto& i : fn.blocks[b].insts) {
                    if (i.op == Op::ASM_INLINE || i.op == Op::ADDR_LABEL || i.op == Op::BR_INDIRECT) ok = false;
                    if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg() && i.src2.vregId == L.var) ok = false;
                    if (i.op == Op::ADDR_LOCAL && i.src1.isVreg() && i.src1.vregId == L.var) ok = false;
                    if (i.dest.isVreg() && i.dest.vregId == L.var) ok = false;
                }
            }
            for (size_t b = 0; b < fn.blocks.size() && ok; b++) {
                if (b >= L.body && b < L.inc) continue;
                for (const auto& i : fn.blocks[b].insts) {
                    auto into = [&](const std::string& t) { if (bodyLabels.count(t) && t != fn.blocks[L.body].label) ok = false; };
                    if (i.op == Op::BR) into(i.src1.name);
                    if (i.op == Op::BR_COND) { into(i.dest.name); into(i.src2.name); }
                    if (i.op == Op::SWITCH) { into(i.src2.name); for (const auto& sc : i.switchCases) into(sc.second); }
                }
            }
            if (!ok) continue;
            // (exact: no break, return or goto out; the condition the only way out)
            std::set<size_t> forBlocks;
            for (size_t b = L.cond; b <= L.inc; b++) forBlocks.insert(b);
            bool exact = !L.assumedBound && onlyWayOut(fn, forBlocks, L.cond, waysOn(fn));
            Inst m;
            m.op = Op::MARK;
            m.asmText = ".loopbound " + std::to_string(L.values.size() + 1) + (exact ? ", exact" : "");
            if (!cb.insts.empty()) m.loc = cb.insts.front().loc;
            cb.insts.insert(cb.insts.begin(), m);
            trace("loopbound", fn.name, cb.label + ": " + std::to_string(L.values.size()) + " iterations", m.loc);
        }
        // the other loops: while, do (countLoop)
        std::set<uint32_t> addressed;
        for (const auto& b : fn.blocks)
            for (const auto& i : b.insts)
                if (i.op == Op::ADDR_LOCAL && i.src1.isVreg()) addressed.insert(i.src1.vregId);
        const auto loops = naturalLoops(fn);
        for (const auto& [h, loop] : loops) {
            Block& hb = fn.blocks[h];
            if (!hb.insts.empty() && hb.insts.front().op == Op::MARK &&
                hb.insts.front().asmText.compare(0, 10, ".loopbound") == 0) continue;
            bool ok = true;
            for (size_t b : loop) if (fn.addressTakenLabels.count(fn.blocks[b].label)) ok = false;
            if (!ok) continue;
            // the variables written in the loop: each tried
            std::set<uint32_t> vars;
            for (size_t b : loop)
                for (const auto& i : fn.blocks[b].insts) {
                    uint32_t w = i.op == Op::STORE && i.src2.isVreg() ? i.src2.vregId : i.dest.isVreg() ? i.dest.vregId : UINT32_MAX;
                    if (w != UINT32_MAX && fn.localSlotVregs.count(w) && !fn.memoryVregs.count(w) && !addressed.count(w)) vars.insert(w);
                }
            size_t best = SIZE_MAX;
            bool exact = false;
            for (uint32_t v : vars) {
                size_t p;
                bool ex;
                if (!countLoop(fn, h, loop, defCount, v, 1u << 20, p, ex, nullptr, 0, nullptr, nullptr, &loops)) {
                    // (a bound or a start from __assume's facts: counted at
                    // each end of the intervals, the most; never exact, #768)
                    bool counted = false;
                    size_t most = 0;
                    for (int pick = 0; pick < 4; pick++) {
                        size_t q;
                        bool e2, used = false;
                        if (!countLoop(fn, h, loop, defCount, v, 1u << 20, q, e2, &factsIn, pick, &used, nullptr, &loops) || !used) {
                            counted = false;
                            break;
                        }
                        counted = true;
                        most = std::max(most, q);
                    }
                    if (!counted) continue;
                    p = most;
                    ex = false;
                }
                if (ex) { best = p; exact = true; break; }   // (the number of times: any other count is at least it)
                best = std::min(best, p);
            }
            if (best == SIZE_MAX) continue;
            Inst m;
            m.op = Op::MARK;
            m.asmText = ".loopbound " + std::to_string(best) + (exact ? ", exact" : "");
            if (!hb.insts.empty()) m.loc = hb.insts.front().loc;
            hb.insts.insert(hb.insts.begin(), m);
            trace("loopbound", fn.name, hb.label + ": runs at most " + std::to_string(best) + " times", m.loc);
        }
    }
}

// Whether a loop's first test is known to pass (#1272): the variable the
// test (block h) compares with a constant was set to a constant on the way
// in -- in block pred, the one the loop is entered from, or in the blocks
// only falling into it. A rotated loop's entry then goes to the body, not
// to the test (optimizeLoopRotation; forCounterMax takes that entry). The
// test may also be the variable itself, with no compare (for (j = 8; j;
// j--): not zero, at the width it was stored with, #1379).
static bool loopEntryTestHolds(const Function& fn, size_t h, size_t pred, const std::string& bodyLabel) {
    const Block& H = fn.blocks[h];
    const Inst* cmp = nullptr;
    for (size_t k = 0; k + 1 < H.insts.size(); k++) {
        const Inst& in = H.insts[k];
        if (in.op == Op::NOP || in.op == Op::MARK) continue;
        if (cmp) return false;          // (one instruction: the compare)
        cmp = &in;
    }
    const Inst& bc = H.insts.back();
    if (!bc.src1.isVreg()) return false;
    const bool bare = !cmp;             // (br_cond %j: j != 0)
    uint32_t v = bc.src1.vregId;
    int bytes = 0;
    if (!bare) {
        if (!cmp->dest.isVreg() || cmp->dest.vregId != bc.src1.vregId) return false;
        switch (cmp->op) {
            case Op::CMP_EQ: case Op::CMP_NE: case Op::CMP_LT: case Op::CMP_LE: case Op::CMP_GT: case Op::CMP_GE:
            case Op::CMP_LTU: case Op::CMP_LEU: case Op::CMP_GTU: case Op::CMP_GEU:
                break;
            default:
                return false;
        }
        if (!cmp->src1.isVreg() || !cmp->src2.isImm()) return false;
        v = cmp->src1.vregId;
        bytes = typeSize(cmp->resultType);
        if (bytes != 1 && bytes != 2 && bytes != 4) return false;
    }
    // the blocks' entries: one from a block that falls or branches into
    // the next is the only one (labels taken, switches: no)
    std::map<std::string, int> refs;
    for (const auto& b : fn.blocks)
        for (const auto& in : b.insts) {
            if (in.op == Op::SWITCH || in.op == Op::BR_INDIRECT || in.op == Op::ADDR_LABEL) return false;
            for (const Operand* o : {&in.dest, &in.src1, &in.src2})
                if (o->kind == OperandKind::LABEL) refs[o->name]++;
        }
    auto terminates = [](const Block& b) {
        if (b.insts.empty()) return false;
        switch (b.insts.back().op) {
            case Op::BR: case Op::BR_COND: case Op::RET: case Op::RET_VOID: return true;
            default: return false;
        }
    };
    // the variable's value at the end of the block before H: its last store
    // there, or (none) at the end of the one block leading into it
    bool known = false;
    int64_t val = 0;
    for (size_t j = pred + 1; j-- > 0;) {
        const Block& P = fn.blocks[j];
        std::map<uint32_t, int64_t> consts;   // (a CONST's value, for a store of it)
        bool stored = false;
        for (const auto& in : P.insts) {
            if (in.op == Op::ASM_INLINE || in.op == Op::CALL_INDIRECT) return false;
            if (in.op == Op::CONST && in.dest.isVreg()) consts[in.dest.vregId] = in.src1.immVal;
            if (in.op == Op::STORE && in.src2.isVreg() && in.src2.vregId == v) {
                stored = true;
                if (bare) {
                    bytes = typeSize(in.resultType);
                    if (bytes != 1 && bytes != 2 && bytes != 4) return false;
                }
                if (in.src1.isImm()) val = in.src1.immVal;
                else if (in.src1.isVreg() && consts.count(in.src1.vregId)) val = consts[in.src1.vregId];
                else return false;          // (set to what is not known)
            } else if (in.dest.isVreg() && in.dest.vregId == v) {
                return false;
            }
        }
        if (stored) { known = true; break; }
        if (j == 0 || pred - j > 4) return false;
        const Block& Q = fn.blocks[j - 1];
        bool qBranches = !Q.insts.empty() && Q.insts.back().op == Op::BR && Q.insts.back().src1.name == P.label;
        if (terminates(Q) && !qBranches) return false;
        auto r = refs.find(P.label);
        if ((r == refs.end() ? 0 : r->second) != (qBranches ? 1 : 0)) return false;   // (entered from elsewhere too)
    }
    if (!known) return false;
    uint64_t mask = bytes == 4 ? 0xFFFFFFFFull : (1ull << (8 * bytes)) - 1;
    if (bare) {
        bool nz = ((uint64_t)val & mask) != 0;
        return bc.dest.name == bodyLabel ? nz : (bc.src2.name == bodyLabel && !nz);
    }
    uint64_t a = (uint64_t)val & mask, b = (uint64_t)cmp->src2.immVal & mask;
    int64_t sa = (int64_t)a, sb = (int64_t)b;
    uint64_t sign = 1ull << (8 * bytes - 1);
    if (a & sign) sa = (int64_t)(a | ~mask);
    if (b & sign) sb = (int64_t)(b | ~mask);
    bool r;
    switch (cmp->op) {
        case Op::CMP_EQ: r = a == b; break;
        case Op::CMP_NE: r = a != b; break;
        case Op::CMP_LT: r = sa < sb; break;
        case Op::CMP_LE: r = sa <= sb; break;
        case Op::CMP_GT: r = sa > sb; break;
        case Op::CMP_GE: r = sa >= sb; break;
        case Op::CMP_LTU: r = a < b; break;
        case Op::CMP_LEU: r = a <= b; break;
        case Op::CMP_GTU: r = a > b; break;
        default: r = a >= b; break;
    }
    // (the branch's true arm the body, or its false one)
    return bc.dest.name == bodyLabel ? r : (bc.src2.name == bodyLabel && !r);
}

// The largest value of each for-loop counter in each block of the loop's
// body: the test (k < K, k <= K, unsigned, K a constant) has just passed
// there, and the body does not write k, take its address or let anything
// in but the test (a branch, or a block falling in); its start and step do
// not matter. A byte index scaled into Y, lda (p),y (IRCodeGen's foldedAddrs_)
std::map<size_t, std::map<uint32_t, int64_t>> forCounterMax(const Function& fn) {
    std::map<size_t, std::map<uint32_t, int64_t>> out;
    std::map<std::string, size_t> at;
    for (size_t b = 0; b < fn.blocks.size(); b++) at[fn.blocks[b].label] = b;
    for (size_t c = 0; c < fn.blocks.size(); c++) {
        const Block& cb = fn.blocks[c];
        const std::string& cl = cb.label;
        if (cl.compare(0, 8, "for_cond") != 0 || cl.size() == 8 || cb.insts.empty()) continue;
        const Inst& br = cb.insts.back();
        if (br.op != Op::BR_COND || !br.src1.isVreg() || br.dest.kind != OperandKind::LABEL) continue;
        int n = 0;
        try { n = std::stoi(cl.substr(8)); } catch (...) { continue; }
        auto bi = at.find(br.dest.name), ii = at.find("for_inc" + std::to_string(n + 2));
        if (bi == at.end() || ii == at.end() || br.dest.name != "for_body" + std::to_string(n + 1)) continue;
        size_t body = bi->second, inc = ii->second;
        if (inc <= body || body == c) continue;
        // the test: k < K or k <= K of the counter, nothing writing it after
        const Inst* cmp = nullptr;
        size_t ck = 0;
        for (size_t k = cb.insts.size() - 1; k-- > 0;)
            if (cb.insts[k].dest.isVreg() && cb.insts[k].dest.vregId == br.src1.vregId) { cmp = &cb.insts[k]; ck = k; break; }
        if (!cmp || (cmp->op != Op::CMP_LTU && cmp->op != Op::CMP_LEU) || !cmp->src1.isVreg() || !cmp->src2.isImm())
            continue;
        uint32_t var = cmp->src1.vregId;
        if (!fn.localSlotVregs.count(var) || fn.memoryVregs.count(var) || fn.volatileVregs.count(var)) continue;
        int64_t hi = cmp->src2.immVal - (cmp->op == Op::CMP_LTU ? 1 : 0);
        if (hi < 0) continue;
        bool ok = true;
        auto writes = [&](const Inst& i) {
            return (i.dest.isVreg() && i.dest.vregId == var) ||
                   ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg() && i.src2.vregId == var) ||
                   (i.op == Op::ADDR_LOCAL && i.src1.isVreg() && i.src1.vregId == var) ||
                   i.op == Op::ASM_INLINE;
        };
        for (size_t k = ck + 1; k < cb.insts.size(); k++) if (writes(cb.insts[k])) ok = false;
        std::set<std::string> bodyLabels;
        for (size_t b = body; b < inc; b++) bodyLabels.insert(fn.blocks[b].label);
        for (size_t b = body; b < inc && ok; b++) {
            if (fn.addressTakenLabels.count(fn.blocks[b].label)) ok = false;
            for (const auto& i : fn.blocks[b].insts)
                if (writes(i) || i.op == Op::ADDR_LABEL || i.op == Op::BR_INDIRECT) ok = false;
        }
        // nothing else in: no branch from outside but the test's, and the
        // block before the body the test or one ending in a jump
        for (size_t b = 0; b < fn.blocks.size() && ok; b++) {
            if (b >= body && b < inc) continue;
            for (const auto& i : fn.blocks[b].insts) {
                auto into = [&](const std::string& t) {
                    if (bodyLabels.count(t) && !(b == c && &i == &br && t == br.dest.name)) ok = false;
                };
                if (i.op == Op::BR) into(i.src1.name);
                if (i.op == Op::BR_COND) { into(i.dest.name); into(i.src2.name); }
                if (i.op == Op::SWITCH) { into(i.src2.name); for (const auto& sc : i.switchCases) into(sc.second); }
            }
        }
        // (the counter live through the body: the increment reads it
        // before writing it, or does not write it; the test reads it next)
        {
            bool wrote = false, readFirst = false;
            for (const auto& i : fn.blocks[inc].insts) {
                bool rd = (i.src1.isVreg() && i.src1.vregId == var) ||
                          (i.src2.isVreg() && i.src2.vregId == var && i.op != Op::STORE && i.op != Op::STORE_ZP);
                for (const auto& a : i.args) rd = rd || (a.isVreg() && a.vregId == var);
                if (rd && !wrote) readFirst = true;
                if (writes(i)) wrote = true;
            }
            // (back to the test: a branch, or rotated, #138, falling into it)
            const Inst& ib = fn.blocks[inc].insts.empty() ? br : fn.blocks[inc].insts.back();
            bool back = ib.op == Op::BR && ib.src1.name == cl;
            bool falls = c == inc + 1 && (fn.blocks[inc].insts.empty() ||
                                          (ib.op != Op::BR && ib.op != Op::BR_COND && ib.op != Op::RET &&
                                           ib.op != Op::RET_VOID && ib.op != Op::BR_INDIRECT && ib.op != Op::SWITCH));
            if ((wrote && !readFirst) || !(back || falls)) ok = false;
        }
        if (!ok) continue;
        if (body != c + 1) {
            // the block before the body ends in a jump, or falls in with the
            // first test known to pass (a rotated loop's entry, #1272)
            const Block& pb = fn.blocks[body - 1];
            Op last = pb.insts.empty() ? Op::NOP : pb.insts.back().op;
            if (last != Op::BR && last != Op::RET && last != Op::RET_VOID && last != Op::BR_INDIRECT &&
                (last == Op::BR_COND || last == Op::SWITCH || !loopEntryTestHolds(fn, c, body - 1, br.dest.name)))
                continue;
        }
        if (br.src2.kind == OperandKind::LABEL && br.src2.name == br.dest.name) continue;
        for (size_t b = body; b < inc; b++) {
            auto& m = out[b];
            auto e = m.find(var);
            m[var] = e == m.end() ? hi : std::min(e->second, hi);
        }
    }
    return out;
}

void optimizeLoopUnroll(Module& mod) {
    for (auto& fn : mod.functions) {
        // (-O2: only loops of at most 4 passes, as AES's 4 x 4 state's --
        // the inner one, then the outer one holding its copies -- in four
        // times the budget: -floop-unrolling's every loop from -O4, #1345)
        const bool full = runOn(fn, "LoopUnrolling");
        // (-fno-loop-unrolling, optimize(no-loop-unrolling): none at all)
        auto noUnroll = fn.optOverrides.find("LoopUnrolling");
        const bool small = !full && !(noUnroll != fn.optOverrides.end() && !noUnroll->second) &&
                           runOn(fn, "LoopUnrollSmall");
        if (!full && !small) continue;
        bool changed = true;
        int guard = 64;
        while (changed && --guard > 0) {
            changed = false;
            std::map<uint32_t, int> defCount;
            for (const auto& b : fn.blocks)
                for (const auto& i : b.insts) {
                    if (i.dest.isVreg()) defCount[i.dest.vregId]++;
                    if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg()) defCount[i.src2.vregId] += 2;
                }
            for (size_t c = 0; c < fn.blocks.size() && !changed; c++) {
                ForLoop L;
                if (!matchForLoop(fn, c, defCount, L)) continue;
                // Innermost first: no other loop condition inside the body
                // (a loop: a block of the body a later one branches back to --
                // not a label's name: an inner loop unrolled leaves its
                // for_cond, now a plain branch into its copies, #1345)
                bool inner = false;
                {
                    std::map<std::string, size_t> at;
                    for (size_t b = L.body; b < L.inc; b++) at[fn.blocks[b].label] = b;
                    for (size_t b = L.body; b < L.inc && !inner; b++)
                        for (const auto& i : fn.blocks[b].insts) {
                            auto back = [&](const Operand& o) {
                                if (o.kind != OperandKind::LABEL) return;
                                auto it = at.find(o.name);
                                if (it != at.end() && it->second <= b) inner = true;
                            };
                            if (i.op == Op::BR) back(i.src1);
                            if (i.op == Op::BR_COND) { back(i.dest); back(i.src2); }
                            if (i.op == Op::SWITCH) {
                                back(i.src2);
                                for (const auto& sc : i.switchCases) { Operand o = Operand::label(sc.second); back(o); }
                            }
                        }
                }
                if (inner) continue;

                // The body: no asm, no assignment / address of the variable,
                // labels only reached from inside the loop
                std::set<std::string> bodyLabels;
                for (size_t b = L.body; b < L.inc; b++) bodyLabels.insert(fn.blocks[b].label);
                bool ok = true, breaks = false, calls = false;
                int size = 0;
                // (the bytes an instruction comes to, roughly: a copy or a
                // constant often none, a pointer plus a constant the Y of
                // its access, a load or store one instruction; #1345)
                auto estBytes = [](const Inst& i) -> int {
                    switch (i.op) {
                        case Op::NOP: case Op::MARK: return 0;
                        case Op::COPY: case Op::CONST: return 2;
                        case Op::LOAD: case Op::STORE: return 3;
                        case Op::ADD: case Op::SUB:
                            return i.resultType == Type::PTR && i.src2.isImm() ? 2 : 4;
                        default: return 4;
                    }
                };
                int sizeBytes = 0;
                for (size_t b = L.body; b < L.inc && ok; b++) {
                    if (fn.addressTakenLabels.count(fn.blocks[b].label)) ok = false;
                    for (const auto& i : fn.blocks[b].insts) {
                        if (i.op == Op::NOP) continue;
                        size++;
                        sizeBytes += estBytes(i);
                        if (i.op == Op::CALL || i.op == Op::CALL_VOID || i.op == Op::CALL_INDIRECT) calls = true;
                        if (i.op == Op::ASM_INLINE || i.op == Op::ADDR_LABEL || i.op == Op::BR_INDIRECT) ok = false;
                        if ((i.op == Op::STORE || i.op == Op::STORE_ZP) && i.src2.isVreg() && i.src2.vregId == L.var) ok = false;
                        if (i.op == Op::ADDR_LOCAL && i.src1.isVreg() && i.src1.vregId == L.var) ok = false;
                        if (i.dest.isVreg() && i.dest.vregId == L.var) ok = false;
                        auto target = [&](const std::string& t) {
                            if (t == fn.blocks[L.end].label) breaks = true;
                        };
                        if (i.op == Op::BR) target(i.src1.name);
                        if (i.op == Op::BR_COND) { target(i.dest.name); target(i.src2.name); }
                    }
                }
                for (size_t b = 0; b < fn.blocks.size() && ok; b++) {
                    if (b >= L.body && b < L.inc) continue;
                    for (const auto& i : fn.blocks[b].insts) {
                        auto into = [&](const std::string& t) { if (bodyLabels.count(t) && t != fn.blocks[L.body].label) ok = false; };
                        if (i.op == Op::BR) into(i.src1.name);
                        if (i.op == Op::BR_COND) { into(i.dest.name); into(i.src2.name); }
                        if (i.op == Op::SWITCH) { into(i.src2.name); for (const auto& sc : i.switchCases) into(sc.second); }
                    }
                }
                if (!ok) continue;
                // Arithmetic that does not depend on the counter: once, not in
                // each copy (CSE shares it between the copies, LICM hoists it:
                // AES's RoundKey[round * 16 + i * 4 + j], #1345)
                int invariantSize = 0, invariantBytes = 0, foldedBytes = 0;
                if (!breaks) {
                    std::set<uint32_t> dep{L.var};
                    // (computed from the counter and constants alone: a
                    // constant in each copy, no code -- an inner loop's
                    // copies' index arithmetic, i * 4 + j, #1345)
                    std::set<uint32_t> folded{L.var}, affine;
                    auto foldable = [&](const Inst& i) {
                        if (i.op == Op::CONST) return true;
                        bool pureOp = i.op == Op::ADD || i.op == Op::SUB || i.op == Op::MUL || i.op == Op::MUL_U ||
                                      i.op == Op::SHL || i.op == Op::ZEXT || i.op == Op::SEXT || i.op == Op::TRUNC ||
                                      i.op == Op::COPY || i.op == Op::AND || i.op == Op::OR;
                        if (!pureOp || !i.dest.isVreg() || fn.localSlotVregs.count(i.dest.vregId)) return false;
                        for (const Operand* o : {&i.src1, &i.src2}) {
                            if (o->isImm() || o->kind == OperandKind::NONE) continue;
                            if (!o->isVreg() || !folded.count(o->vregId)) return false;
                        }
                        return true;
                    };
                    auto reads = [&](const Inst& i) {
                        for (const Operand* o : {&i.src1, &i.src2}) if (o->isVreg() && dep.count(o->vregId)) return true;
                        for (const auto& a2 : i.args) if (a2.isVreg() && dep.count(a2.vregId)) return true;
                        return false;
                    };
                    for (size_t b = L.body; b < L.inc; b++)
                        for (const auto& i : fn.blocks[b].insts) {
                            if (i.op == Op::NOP) continue;
                            bool pure = i.op == Op::ADD || i.op == Op::SUB || i.op == Op::MUL || i.op == Op::MUL_U ||
                                        i.op == Op::SHL || i.op == Op::ZEXT || i.op == Op::SEXT || i.op == Op::TRUNC ||
                                        i.op == Op::CONST || i.op == Op::ADDR_ELEM || i.op == Op::ADDR_GLOBAL;
                            bool d = reads(i);
                            // (constants and the counter: folded; bytes only for those
                            // of the counter -- the rest the invariant count has)
                            if (i.dest.isVreg() && foldable(i)) {
                                folded.insert(i.dest.vregId);
                                if (d) foldedBytes += estBytes(i);
                            } else if (d && i.dest.isVreg() && !fn.localSlotVregs.count(i.dest.vregId) &&
                                       (i.op == Op::ADD || i.op == Op::SUB || i.op == Op::ADDR_ELEM || i.op == Op::COPY ||
                                        i.op == Op::ZEXT || i.op == Op::SEXT || i.op == Op::TRUNC)) {
                                // (an invariant plus a counter's constant: an address
                                // and its offset, the Y of its access, in each copy)
                                bool aff = true;
                                for (const Operand* o : {&i.src1, &i.src2}) {
                                    if (!o->isVreg()) continue;
                                    if (folded.count(o->vregId) || affine.count(o->vregId)) continue;
                                    if (dep.count(o->vregId) || fn.localSlotVregs.count(o->vregId)) aff = false;
                                }
                                if (aff) { affine.insert(i.dest.vregId); foldedBytes += estBytes(i); }
                            }
                            if (i.dest.isVreg() && (d || !pure)) dep.insert(i.dest.vregId);
                            if (pure && !d && i.dest.isVreg() && !fn.localSlotVregs.count(i.dest.vregId)) {
                                invariantSize++;
                                invariantBytes += estBytes(i);
                            }
                        }
                }
                // Estimate: estBytes per instruction in each copy (the invariant once, the
                // counter's arithmetic none), and 2 per copy for a CONST/store
                int64_t bytes = (int64_t)L.values.size() * ((sizeBytes - invariantBytes - foldedBytes) + (breaks ? 6 : 2)) +
                                invariantBytes;
                // (-O2's: a loop without calls, whose overhead is what unrolling saves)
                if (small && (calls || L.values.size() > 4 || bytes > 4 * (int64_t)unrollMaxBytes)) continue;
                if (!small && bytes > unrollMaxBytes) continue;

                // Temporaries the body defines get fresh vregs in each copy, so
                // the unrolled code has one definition per temp, like straight
                // code (the register allocator's live ranges expect that)
                std::set<uint32_t> bodyTemps;
                for (size_t b = L.body; b < L.inc; b++)
                    for (const auto& i : fn.blocks[b].insts)
                        if (i.dest.isVreg() && !fn.localSlotVregs.count(i.dest.vregId) &&
                            !fn.memoryVregs.count(i.dest.vregId))
                            bodyTemps.insert(i.dest.vregId);
                // ... unless one is also used outside the body
                for (size_t b = 0; b < fn.blocks.size(); b++) {
                    if (b >= L.body && b < L.inc) continue;
                    for (const auto& i : fn.blocks[b].insts) {
                        auto out = [&](const Operand& o) { if (o.isVreg()) bodyTemps.erase(o.vregId); };
                        out(i.dest); out(i.src1); out(i.src2);
                        for (const auto& a : i.args) out(a);
                    }
                }

                // Build the copies
                std::string incLabel = fn.blocks[L.inc].label, endLabel = fn.blocks[L.end].label;
                std::vector<Block> out;
                size_t n = L.values.size();
                auto copyLabel = [&](const std::string& l, size_t k) { return l + "_u" + std::to_string(k); };
                for (size_t k = 0; k < n; k++) {
                    uint32_t t = fn.allocVreg();
                    fn.vregTypes[t] = L.varType;
                    std::map<uint32_t, uint32_t> fresh;
                    for (uint32_t v : bodyTemps) {
                        uint32_t nv = fn.allocVreg();
                        fresh[v] = nv;
                        auto ti = fn.vregTypes.find(v);
                        if (ti != fn.vregTypes.end()) fn.vregTypes[nv] = ti->second;
                        auto si = fn.vregSizes.find(v);
                        if (si != fn.vregSizes.end()) fn.vregSizes[nv] = si->second;
                        auto ai = fn.vregAlign.find(v);
                        if (ai != fn.vregAlign.end()) fn.vregAlign[nv] = ai->second;
                        if (fn.registerVregs.count(v)) fn.registerVregs.insert(nv);
                    }
                    auto renameTemp = [&](Operand& o) {
                        if (o.isVreg()) { auto f = fresh.find(o.vregId); if (f != fresh.end()) o.vregId = f->second; }
                    };
                    std::string next = (k + 1 < n) ? copyLabel(fn.blocks[L.body].label, k + 1) : incLabel;
                    for (size_t b = L.body; b < L.inc; b++) {
                        Block nb = fn.blocks[b];
                        nb.label = copyLabel(nb.label, k);
                        if (b == L.body) {
                            Inst ci;
                            ci.op = Op::CONST;
                            ci.dest = Operand::vreg(t, L.varType);
                            ci.src1 = Operand::imm(L.values[k], L.varType);
                            ci.resultType = L.varType;
                            std::vector<Inst> pre{ci};
                            if (breaks) {
                                Inst st;
                                st.op = Op::STORE;
                                st.resultType = L.varType;
                                st.src1 = Operand::vreg(t, L.varType);
                                st.src2 = Operand::vreg(L.var, L.varType);
                                pre.push_back(st);
                            }
                            nb.insts.insert(nb.insts.begin(), pre.begin(), pre.end());
                        }
                        auto relabel = [&](std::string& l) {
                            if (bodyLabels.count(l)) l = copyLabel(l, k);
                            else if (l == incLabel) l = next;
                        };
                        for (auto& i : nb.insts) {
                            if (i.op == Op::BR) relabel(i.src1.name);
                            if (i.op == Op::BR_COND) { relabel(i.dest.name); relabel(i.src2.name); }
                            if (i.op == Op::SWITCH) { relabel(i.src2.name); for (auto& sc : i.switchCases) relabel(sc.second); }
                            // The variable's value in this iteration
                            if (i.op == Op::CONST && i.dest.isVreg() && i.dest.vregId == t) continue;
                            if (i.op == Op::STORE && i.src2.isVreg() && i.src2.vregId == L.var) continue;
                            if ((i.op == Op::DEREF || i.op == Op::LOAD) && i.src1.isVreg() && i.src1.vregId == L.var) {
                                i.op = Op::COPY;
                                i.src1 = Operand::vreg(t, L.varType);
                                continue;
                            }
                            auto sub = [&](Operand& o) { if (o.isVreg() && o.vregId == L.var) o.vregId = t; };
                            sub(i.src1); sub(i.src2);
                            for (auto& a : i.args) sub(a);
                        }
                        for (auto& i : nb.insts) {
                            renameTemp(i.dest); renameTemp(i.src1); renameTemp(i.src2);
                            for (auto& a : i.args) renameTemp(a);
                            for (auto& ph : i.phiIncoming) renameTemp(ph.first);
                        }
                        out.push_back(std::move(nb));
                    }
                }
                // The increment block becomes: v = final value
                Block fin;
                fin.label = incLabel;
                {
                    uint32_t t = fn.allocVreg();
                    fn.vregTypes[t] = L.varType;
                    Inst ci;
                    ci.op = Op::CONST;
                    ci.dest = Operand::vreg(t, L.varType);
                    ci.src1 = Operand::imm(L.finalValue, L.varType);
                    ci.resultType = L.varType;
                    Inst st;
                    st.op = Op::STORE;
                    st.resultType = L.varType;
                    st.src1 = Operand::vreg(t, L.varType);
                    st.src2 = Operand::vreg(L.var, L.varType);
                    fin.insts = {ci, st};
                }
                out.push_back(std::move(fin));

                // The condition block jumps straight into the first copy
                Block& cb = fn.blocks[L.cond];
                cb.insts.clear();
                Inst jb;
                jb.op = Op::BR;
                jb.src1 = Operand::label(n ? copyLabel(fn.blocks[L.body].label, 0) : incLabel);
                cb.insts.push_back(jb);

                trace("unroll", fn.name, "loop at " + fn.blocks[L.cond].label + " unrolled " +
                      std::to_string(n) + " times");
                fn.blocks.erase(fn.blocks.begin() + L.body, fn.blocks.begin() + L.inc + 1);
                fn.blocks.insert(fn.blocks.begin() + L.body, out.begin(), out.end());
                changed = true;
            }
        }
    }
}


// ============================================================================
// Dead temporaries
// ============================================================================

// Removes pure instructions whose temporary result is never used (left by
// the other passes: a loop unroll's per-copy constant that every use folded
// away, a copy whose users were redirected). Loads (maybe volatile),
// variables' slots and memory-pinned vregs are never removed.
// *p++ / *p-- on a pointer variable S builds
//     %t = deref S;  %u = add %t, c;  store %u, S;  ... accesses through %t
// so the access goes through a copy of the old pointer. When nothing between
// the store and the last use of %t reads or writes S (or calls, or is asm),
// the increment moves after that use and %t becomes S + 0, which IRCodeGen
// folds into the accesses ((S),y with S in ZP):
//     %t = add S, 0;  ... accesses through %t;  %u = add S, c;  store %u, S
// ++/-- on an integer (or pointer) variable S, updated in place (codegen:
// inc/dec/inw/dew on S) instead of through a temporary:
//   post (n--):  %t = deref S; %u = op %t, c; store %u, S
//                → %u = op S, c   (S has %t's value there; %t stays for its uses)
//   pre  (--n):  %u = op S, c; store %u, S; ...uses of %u
//                → the uses read S (it holds %u until written again), so %u
//                  is used only by the store
static void incDecInPlace(Function& fn) {
    auto isTerm = [](Op op) { return op == Op::BR || op == Op::BR_COND || op == Op::SWITCH || op == Op::RET; };
    std::map<uint32_t, int> defs;
    for (const auto& blk : fn.blocks)
        for (const auto& in : blk.insts) if (in.dest.isVreg()) defs[in.dest.vregId]++;
    auto isVar = [&](const Operand& o) {
        return o.isVreg() && fn.localSlotVregs.count(o.vregId) && !fn.memoryVregs.count(o.vregId) &&
               !fn.vregSizes.count(o.vregId);
    };
    for (auto& blk : fn.blocks) {
        auto& insts = blk.insts;
        for (size_t i = 0; i + 1 < insts.size(); i++) {
            Inst& a = insts[i];
            const Inst& st = insts[i + 1];
            // a call's result stored into a variable (c = getc()): its later
            // uses read the variable too (the result goes from A/X into it only)
            bool isCall = (a.op == Op::CALL || a.op == Op::CALL_INDIRECT) && a.dest.isVreg();
            if (!isCall && ((a.op != Op::ADD && a.op != Op::SUB) || !a.dest.isVreg() || !a.src2.isImm()))
                continue;
            if (a.resultType == Type::F32 || a.resultType == Type::I32 ||
                st.op != Op::STORE || !st.src1.isVreg() || st.src1.vregId != a.dest.vregId || !st.src2.isVreg())
                continue;
            const Operand S = st.src2;
            if (!isVar(S) || defs[a.dest.vregId] != 1 || fn.localSlotVregs.count(a.dest.vregId)) continue;
            if (isCall) {
                auto vt = fn.vregTypes.find(S.vregId);
                if (vt == fn.vregTypes.end() || vt->second != a.resultType || st.resultType != a.resultType) continue;
            }
            uint32_t u = a.dest.vregId;
            // post: the operand is a copy of S read just before
            if (!isCall && a.src1.isVreg() && a.src1.vregId != S.vregId && i > 0) {
                const Inst& d = insts[i - 1];
                if ((d.op == Op::DEREF || d.op == Op::COPY) && d.dest.isVreg() && d.dest.vregId == a.src1.vregId &&
                    d.src1.isVreg() && d.src1.vregId == S.vregId && d.resultType == a.resultType) {
                    a.src1 = S;
                    a.src1.type = a.resultType;
                    trace("incdec", fn.name, "update of a variable in place (post)", a.loc);
                }
            }
            // pre: the uses of %u after the store read S
            if (!isCall && (!a.src1.isVreg() || a.src1.vregId != S.vregId)) continue;
            std::vector<std::pair<size_t, Operand*>> uses;
            bool ok = true, sWritten = false;
            for (size_t j = i + 2; j < insts.size() && ok; j++) {
                Inst& x = insts[j];
                auto note = [&](Operand& o, bool valuePos) {
                    if (!o.isVreg() || o.vregId != u) return;
                    if (sWritten || !valuePos) ok = false;
                    else uses.push_back({j, &o});
                };
                note(x.src1, true);
                note(x.src2, !(x.op == Op::STORE));                 // a store's target: no
                if (x.op == Op::STORE && x.dest.isVreg() && x.dest.vregId == u) ok = false;
                for (auto& o : x.args) note(o, true);
                for (auto& ph : x.phiIncoming) if (ph.first.isVreg() && ph.first.vregId == u) ok = false;
                if (x.op == Op::CALL || x.op == Op::CALL_VOID || x.op == Op::CALL_INDIRECT || x.op == Op::ASM_INLINE)
                    sWritten = true;   // (not written by a call: S is not address-taken; be careful anyway)
                if ((x.dest.isVreg() && x.dest.vregId == S.vregId) ||
                    (x.op == Op::STORE && x.src2.isVreg() && x.src2.vregId == S.vregId))
                    sWritten = true;
                (void)isTerm;
            }
            if (!ok || uses.empty()) continue;
            // every use of %u: the store and these (none in other blocks)
            int total = 0;
            for (const auto& b2 : fn.blocks)
                for (const auto& x : b2.insts) {
                    auto is = [&](const Operand& o) { return o.isVreg() && o.vregId == u; };
                    if (is(x.src1)) total++;
                    if (is(x.src2)) total++;
                    for (const auto& o : x.args) if (is(o)) total++;
                    for (const auto& ph : x.phiIncoming) if (is(ph.first)) total++;
                }
            if (total != (int)uses.size() + 1) continue;
            for (auto& [j, o] : uses) { Type t = o->type; *o = S; o->type = t; }
            trace("incdec", fn.name, isCall ? "a call's result read from the variable it is stored in"
                                            : "update of a variable in place (pre)", a.loc);
        }
    }
}

void optimizePostIncrementSink(Module& mod) {
    auto isTerm = [](Op op) { return op == Op::BR || op == Op::BR_COND || op == Op::SWITCH || op == Op::RET; };
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "PostIncrementSink")) continue;
        std::map<uint32_t, int> defs, useCount;
        for (const auto& blk : fn.blocks)
            for (const auto& in : blk.insts) {
                if (in.dest.isVreg()) defs[in.dest.vregId]++;
                for (const Operand* o : {&in.src1, &in.src2})
                    if (o->isVreg()) useCount[o->vregId]++;
                for (const auto& a : in.args) if (a.isVreg()) useCount[a.vregId]++;
                for (const auto& ph : in.phiIncoming) if (ph.first.isVreg()) useCount[ph.first.vregId]++;
            }
        auto reads = [](const Inst& in, uint32_t v) {
            auto is = [v](const Operand& o) { return o.isVreg() && o.vregId == v; };
            if (is(in.src1) || is(in.src2)) return true;
            for (const auto& a : in.args) if (is(a)) return true;
            for (const auto& ph : in.phiIncoming) if (is(ph.first)) return true;
            return false;
        };
        for (auto& blk : fn.blocks) {
            auto& insts = blk.insts;
            for (size_t i = 0; i + 3 < insts.size(); i++) {
                Inst& d = insts[i];
                if (d.op != Op::DEREF || d.resultType != Type::PTR || !d.dest.isVreg() || !d.src1.isVreg()) continue;
                uint32_t t = d.dest.vregId, S = d.src1.vregId;
                if (!fn.localSlotVregs.count(S) || fn.memoryVregs.count(S) || fn.localSlotVregs.count(t) ||
                    defs[t] != 1) continue;
                Inst& a = insts[i + 1];
                const Inst& st = insts[i + 2];
                if ((a.op != Op::ADD && a.op != Op::SUB) || !a.dest.isVreg() || !a.src1.isVreg() ||
                    a.src1.vregId != t || !a.src2.isImm()) continue;
                uint32_t u = a.dest.vregId;
                if (defs[u] != 1 || useCount[u] != 1 || fn.localSlotVregs.count(u)) continue;
                if (st.op != Op::STORE || !st.src1.isVreg() || st.src1.vregId != u ||
                    !st.src2.isVreg() || st.src2.vregId != S) continue;
                // every other use of %t is in this block after the store
                int found = 0;
                size_t last = 0;
                for (size_t j = i + 3; j < insts.size(); j++)
                    if (reads(insts[j], t)) {
                        for (const Operand* o : {&insts[j].src1, &insts[j].src2})
                            if (o->isVreg() && o->vregId == t) found++;
                        for (const auto& x : insts[j].args) if (x.isVreg() && x.vregId == t) found++;
                        for (const auto& ph : insts[j].phiIncoming) if (ph.first.isVreg() && ph.first.vregId == t) found++;
                        last = j;
                    }
                if (found == 0 || found != useCount[t] - 1 || isTerm(insts[last].op)) continue;
                bool ok = true;
                for (size_t j = i + 3; j <= last && ok; j++) {
                    const Inst& x = insts[j];
                    if (x.op == Op::CALL || x.op == Op::CALL_VOID || x.op == Op::CALL_INDIRECT ||
                        x.op == Op::ASM_INLINE || x.op == Op::PHI || isTerm(x.op)) ok = false;
                    if ((x.dest.isVreg() && x.dest.vregId == S) || reads(x, S)) ok = false;
                    if (x.dest.isVreg() && x.dest.vregId == u) ok = false;
                }
                if (!ok) continue;
                d.op = Op::ADD;
                d.src2 = Operand::imm(0, Type::I16);
                a.src1 = Operand::vreg(S, Type::PTR);
                Inst ma = a, ms = st;
                trace("postinc", fn.name, "access before the increment of the pointer", d.loc);
                insts.insert(insts.begin() + last + 1, {ma, ms});
                insts.erase(insts.begin() + i + 1, insts.begin() + i + 3);
                useCount[t]--;   // (the increment no longer reads %t)
                useCount[S]++;
            }
        }
        // A counter tested before its update (#1128): while (n--) is
        //   %t = deref S; %u = sub %t, k; store %u, S; br_cond %t, @T, @F
        // with %t read by nothing else: the block branches on S, and the
        // update moves to the start of @T and of @F (there only when S may
        // be read after it; each target reached from this block alone). On
        // the 45GS02 the test is then lda n / beq, the update dec n, where
        // the old value had to be kept apart from the new (11 bytes)
        {
            std::map<std::string, size_t> at;
            for (size_t b = 0; b < fn.blocks.size(); b++) at[fn.blocks[b].label] = b;
            std::vector<std::vector<size_t>> succ(fn.blocks.size());
            std::vector<int> npred(fn.blocks.size(), 0);
            bool known = true;
            for (size_t b = 0; b < fn.blocks.size(); b++) {
                const auto& in = fn.blocks[b].insts;
                auto edge = [&](const std::string& l) {
                    auto it = at.find(l);
                    if (it == at.end()) { known = false; return; }
                    succ[b].push_back(it->second);
                    npred[it->second]++;
                };
                for (const auto& x : in) {
                    if (x.op == Op::BR || x.op == Op::BR_COND || x.op == Op::SWITCH) {
                        for (const Operand* o : {&x.dest, &x.src1, &x.src2}) if (o->kind == OperandKind::LABEL) edge(o->name);
                        for (const auto& a : x.args) if (a.kind == OperandKind::LABEL) edge(a.name);
                        for (const auto& c : x.switchCases) edge(c.second);
                    }
                    if (x.op == Op::ADDR_LABEL || x.op == Op::BR_INDIRECT) known = false;   // (computed goto)
                }
                Op last = in.empty() ? Op::NOP : in.back().op;
                if (last != Op::BR && last != Op::BR_COND && last != Op::SWITCH && last != Op::RET && last != Op::RET_VOID &&
                    b + 1 < fn.blocks.size()) { succ[b].push_back(b + 1); npred[b + 1]++; }
            }
            for (size_t b = 0; known && b < fn.blocks.size(); b++) {
                auto& in = fn.blocks[b].insts;
                size_t k = in.size();
                if (k < 4) continue;
                Inst& br = in[k - 1];
                Inst& d = in[k - 4];
                Inst& a = in[k - 3];
                const Inst& st = in[k - 2];
                if (br.op != Op::BR_COND || !br.src1.isVreg() || d.op != Op::DEREF || !d.dest.isVreg() || !d.src1.isVreg() ||
                    d.dest.vregId != br.src1.vregId) continue;
                uint32_t t = d.dest.vregId, S = d.src1.vregId;
                if ((d.resultType != Type::I8 && d.resultType != Type::I16 && d.resultType != Type::I32) ||
                    !fn.localSlotVregs.count(S) || fn.memoryVregs.count(S) || fn.localSlotVregs.count(t) ||
                    defs[t] != 1 || useCount[t] != 2) continue;
                if ((a.op != Op::ADD && a.op != Op::SUB) || !a.dest.isVreg() || !a.src1.isVreg() || a.src1.vregId != t ||
                    !a.src2.isImm()) continue;
                uint32_t u = a.dest.vregId;
                if (defs[u] != 1 || useCount[u] != 1 || fn.localSlotVregs.count(u)) continue;
                if (st.op != Op::STORE || !st.src1.isVreg() || st.src1.vregId != u || !st.src2.isVreg() ||
                    st.src2.vregId != S) continue;
                if (br.dest.kind != OperandKind::LABEL || br.src2.kind != OperandKind::LABEL ||
                    br.dest.name == br.src2.name) continue;
                size_t T = at[br.dest.name], F = at[br.src2.name];
                if (T == b || F == b || npred[T] != 1 || npred[F] != 1) continue;
                // S read after @F (before something writes it)? Any block
                // reached from @F that reads S counts
                bool liveF = false;
                {
                    std::vector<bool> seen(fn.blocks.size(), false);
                    std::vector<size_t> work = {F};
                    seen[F] = true;
                    while (!work.empty() && !liveF) {
                        size_t c = work.back();
                        work.pop_back();
                        for (const auto& x : fn.blocks[c].insts)
                            if (reads(x, S) || x.op == Op::CALL || x.op == Op::CALL_VOID || x.op == Op::CALL_INDIRECT ||
                                x.op == Op::ASM_INLINE) { liveF = true; break; }
                        for (size_t sc : succ[c]) if (!seen[sc]) { seen[sc] = true; work.push_back(sc); }
                    }
                }
                Inst upd = a, sto = st;
                upd.src1 = Operand::vreg(S, d.resultType);
                br.src1 = Operand::vreg(S, d.resultType);
                Inst updF = upd, stoF = sto;
                in.erase(in.begin() + (k - 4), in.begin() + (k - 1));
                auto& tin = fn.blocks[T].insts;
                tin.insert(tin.begin(), {upd, sto});
                if (liveF) {
                    uint32_t u2 = fn.allocVreg();
                    fn.vregTypes[u2] = fn.vregTypes.count(u) ? fn.vregTypes[u] : upd.dest.type;
                    updF.dest = Operand::vreg(u2, upd.dest.type);
                    stoF.src1 = Operand::vreg(u2, sto.src1.type);
                    auto& fin = fn.blocks[F].insts;
                    fin.insert(fin.begin(), {updF, stoF});
                }
                defs[t] = 0;
                trace("postinc", fn.name, std::string("counter tested before its update") +
                                              (liveF ? "" : " (not read after the loop)"), br.loc);
            }
        }
    }
    for (auto& fn : mod.functions)
        if (runOn(fn, "PostIncrementSink")) incDecInPlace(fn);
}

// A leaf function (no calls, no inline asm) keeps its pointer locals in the
// ZP register pool (IRCodeGen: like register variables). Its pointer
// parameters arrive in their own storage (static allocation: _f__param_p,
// which same-file callers fill before entering at _f__sac; or a stack frame):
// one used twice or more is stored at the start of the body into a new local,
// a register variable, that every other use refers to.
// Inline asm of only implied-mode instructions that touch no memory and no
// register (sei / cli and the carry, decimal and overflow flags': a
// harness's SEI() / CLI()): it overwrites no parameter block, no base-page
// block, unlike a call (other asm is taken as one; not see / cle, which
// change the stack)
bool asmIsInert(const std::string& text) {
    static const char* ok[] = {"sei", "cli", "clc", "sec", "cld", "sed", "clv"};
    bool any = false;
    size_t at = 0;
    while (at <= text.size()) {
        size_t nl = text.find('\n', at);
        std::string line = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
        at = nl == std::string::npos ? text.size() + 1 : nl + 1;
        size_t sc = line.find(';');
        if (sc != std::string::npos) line = line.substr(0, sc);
        size_t b = line.find_first_not_of(" \t\r"), e = line.find_last_not_of(" \t\r");
        if (b == std::string::npos) continue;
        line = line.substr(b, e - b + 1);
        for (auto& ch : line) ch = (char)std::tolower((unsigned char)ch);
        bool known = false;
        for (const char* m : ok) if (line == m) known = true;
        if (!known) return false;
        any = true;
    }
    return any;
}

bool paramsStayInZp(const Function& fn) {
    if (getenv("CC45_NO_ZP_PARAMS")) return false;
    if (fn.conv != CallConv::ZP || fn.isVariadic || fn.isRegparm || fn.isNaked || fn.isInterrupt ||
        fn.isNested || fn.paramTypes.empty() || fn.blocks.empty())
        return false;
    for (auto t : fn.paramTypes) if (t == Type::F32) return false;
    for (const auto& [v, t] : fn.vregTypes) if (t == Type::F32) return false;
    for (const auto& blk : fn.blocks)
        for (const auto& in : blk.insts) {
            // a call or asm can overwrite the block; float operations call the runtime
            if (in.op == Op::CALL || in.op == Op::CALL_VOID || in.op == Op::CALL_INDIRECT ||
                (in.op == Op::ASM_INLINE && !asmIsInert(in.asmText)) || in.resultType == Type::F32 ||
                in.src1.type == Type::F32 || in.src2.type == Type::F32)
                return false;
        }
    return true;
}

void leafPointerParamsToZp(Module& mod) {
    if (getenv("CC45_NO_ZP_POINTERS")) return;
    for (auto& fn : mod.functions) {
        if (fn.blocks.empty() || fn.isNaked) continue;
        bool leaf = true;
        for (const auto& blk : fn.blocks)
            for (const auto& in : blk.insts)
                if (in.op == Op::CALL || in.op == Op::CALL_VOID || in.op == Op::CALL_INDIRECT ||
                    (in.op == Op::ASM_INLINE && !asmIsInert(in.asmText)))
                    leaf = false;
        if (!leaf) continue;
        // the copy must run once: no branch (or label address) to the entry block
        const std::string& entryLabel = fn.blocks[0].label;
        bool reentered = false;
        for (const auto& blk : fn.blocks)
            for (const auto& in : blk.insts) {
                for (const Operand* o : {&in.src1, &in.src2, &in.dest})
                    if (o->kind == OperandKind::LABEL && o->name == entryLabel) reentered = true;
                for (const auto& a : in.args)
                    if (a.kind == OperandKind::LABEL && a.name == entryLabel) reentered = true;
                for (const auto& c : in.switchCases) if (c.second == entryLabel) reentered = true;
            }
        if (reentered) continue;
        // (parameters left in the ZP parameter block are in ZP already)
        if (paramsStayInZp(fn)) continue;
        for (uint32_t p = 0; p < fn.paramTypes.size(); p++) {
            if (fn.paramTypes[p] != Type::PTR || fn.memoryVregs.count(p) || fn.registerVregs.count(p)) continue;
            auto uses = [&](const Operand& o) { return o.isVreg() && o.vregId == p; };
            int n = 0;
            for (const auto& blk : fn.blocks)
                for (const auto& in : blk.insts) {
                    if (uses(in.src1)) n++;
                    if (uses(in.src2)) n++;
                    if (uses(in.dest)) n++;
                    for (const auto& a : in.args) if (uses(a)) n++;
                    for (const auto& ph : in.phiIncoming) if (uses(ph.first)) n++;
                }
            if (n < 2) continue;
            uint32_t v = fn.allocVreg();
            for (auto& blk : fn.blocks)
                for (auto& in : blk.insts) {
                    if (uses(in.src1)) in.src1.vregId = v;
                    if (uses(in.src2)) in.src2.vregId = v;
                    if (uses(in.dest)) in.dest.vregId = v;
                    for (auto& a : in.args) if (uses(a)) a.vregId = v;
                    for (auto& ph : in.phiIncoming) if (uses(ph.first)) ph.first.vregId = v;
                }
            Inst st;
            st.op = Op::STORE;
            st.resultType = Type::PTR;
            st.src1 = Operand::vreg(p, Type::PTR);
            st.src2 = Operand::vreg(v, Type::PTR);
            // (no line of its own: the copy is part of the function's entry,
            // under the function's line. With the first statement's line a
            // breakpoint there stopped before the copy, and a debugger showed
            // the parameter's ZP register as it was left by the caller, #657)
            auto& entry = fn.blocks[0].insts;
            SourceLoc firstLoc = entry.empty() ? SourceLoc() : entry[0].loc;
            entry.insert(entry.begin(), st);
            fn.localSlotVregs.insert(v);
            fn.registerVregs.insert(v);
            fn.vregTypes[v] = Type::PTR;
            std::string name = "__zp_" + (p < fn.paramNames.size() && !fn.paramNames[p].empty()
                                          ? fn.paramNames[p] : std::to_string(p));
            fn.localNames[name] = v;
            fn.localNamesOrder.push_back(name);
            trace("zp", fn.name, "pointer parameter " + name.substr(5) + " in a ZP register (leaf)", firstLoc);
        }
    }
}

// Dead stores to local variables (#1390): a store to a local's slot that no
// path reads before the next store to it or the return is not made (the
// value's arithmetic is then unused: removeDeadTemps). Slots alone, not in
// memory (address taken) or volatile; not in a function with asm, a computed
// goto, an address-taken label or a static link (nested functions). Dhrystone's
// Int_2_Loc = 7 * (Int_2_Loc - Int_3_Loc) - Int_1_Loc, set again before it
// is read. Part of dead-code elimination, under CopyPropagation's switch
void removeDeadLocalStores(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "CopyPropagation") || fn.staticLinkVreg >= 0 || !fn.addressTakenLabels.empty()) continue;
        const size_t nb = fn.blocks.size();
        if (nb == 0) continue;
        bool skip = false;
        std::set<uint32_t> addrTaken;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts) {
                if (in.op == Op::ASM_INLINE || in.op == Op::BR_INDIRECT) skip = true;
                if (in.op == Op::ADDR_LOCAL && in.src1.isVreg()) addrTaken.insert(in.src1.vregId);
            }
        if (skip) continue;
        auto isSlot = [&](const Operand& o) {
            if (!o.isVreg()) return false;
            uint32_t v = o.vregId;
            return fn.localSlotVregs.count(v) && !fn.memoryVregs.count(v) && !fn.volatileVregs.count(v) &&
                   !addrTaken.count(v) && (int)v != fn.staticLinkVreg && (int)v != fn.retAddrSlot;
        };
        // successors (as the forward passes find them)
        std::map<std::string, size_t> labelIdx;
        for (size_t bi = 0; bi < nb; bi++) labelIdx[fn.blocks[bi].label] = bi;
        std::vector<std::vector<size_t>> succ(nb);
        bool unknown = false;
        for (size_t bi = 0; bi < nb; bi++) {
            const auto& b = fn.blocks[bi];
            auto target = [&](const Operand& o) {
                if (o.kind != OperandKind::LABEL) return;
                auto it = labelIdx.find(o.name);
                if (it != labelIdx.end()) succ[bi].push_back(it->second); else unknown = true;
            };
            for (const auto& in : b.insts) {
                if (in.op == Op::BR || in.op == Op::BR_COND || in.op == Op::SWITCH) {
                    target(in.dest); target(in.src1); target(in.src2);
                    for (const auto& a : in.args) target(a);
                }
                for (const auto& c : in.switchCases) {
                    auto it = labelIdx.find(c.second);
                    if (it != labelIdx.end()) succ[bi].push_back(it->second); else unknown = true;
                }
            }
            bool falls = true;
            if (!b.insts.empty()) {
                Op last = b.insts.back().op;
                if (last == Op::BR || last == Op::RET || last == Op::RET_VOID || last == Op::BR_INDIRECT ||
                    last == Op::SWITCH) falls = false;
            }
            if (falls && bi + 1 < nb) succ[bi].push_back(bi + 1);
        }
        if (unknown) continue;
        // live slots into each block: read before written
        std::vector<std::set<uint32_t>> liveIn(nb);
        auto uses = [&](const Inst& in, std::set<uint32_t>& live) {
            bool store = in.op == Op::STORE && in.args.empty() && isSlot(in.src2);
            if (isSlot(in.src1)) live.insert(in.src1.vregId);
            if (!store && isSlot(in.src2)) live.insert(in.src2.vregId);
            for (const auto& a : in.args) if (isSlot(a)) live.insert(a.vregId);
            for (const auto& ph : in.phiIncoming) if (isSlot(ph.first)) live.insert(ph.first.vregId);
        };
        auto step = [&](const Inst& in, std::set<uint32_t>& live) {   // backwards over one instruction
            if (in.op == Op::STORE && in.args.empty() && isSlot(in.src2)) live.erase(in.src2.vregId);
            else if (isSlot(in.dest)) live.erase(in.dest.vregId);
            uses(in, live);
        };
        for (bool more = true; more; ) {
            more = false;
            for (size_t bi = nb; bi-- > 0; ) {
                std::set<uint32_t> live;
                for (size_t s2 : succ[bi]) live.insert(liveIn[s2].begin(), liveIn[s2].end());
                const auto& insts = fn.blocks[bi].insts;
                for (size_t k = insts.size(); k-- > 0; ) step(insts[k], live);
                if (live != liveIn[bi]) { liveIn[bi] = std::move(live); more = true; }
            }
        }
        for (size_t bi = 0; bi < nb; bi++) {
            std::set<uint32_t> live;
            for (size_t s2 : succ[bi]) live.insert(liveIn[s2].begin(), liveIn[s2].end());
            auto& insts = fn.blocks[bi].insts;
            for (size_t k = insts.size(); k-- > 0; ) {
                Inst& in = insts[k];
                if (in.op == Op::STORE && in.args.empty() && isSlot(in.src2) && !live.count(in.src2.vregId)) {
                    std::string name;
                    for (const auto& ln : fn.localNames) if (ln.second == in.src2.vregId) { name = ln.first; break; }
                    trace("dead-store", fn.name, "a store to " + (name.empty() ? "%" + std::to_string(in.src2.vregId) : name) +
                                                  " that nothing reads", in.loc);
                    in = Inst();
                    in.op = Op::NOP;
                    continue;
                }
                step(in, live);
            }
        }
    }
}

void removeDeadTemps(Module& mod) {
    auto pure = [](Op op) {
        switch (op) {
            case Op::CONST: case Op::FCONST: case Op::COPY:
            case Op::ADD: case Op::SUB: case Op::MUL: case Op::MUL_U:
            case Op::AND: case Op::OR: case Op::XOR:
            case Op::LSL: case Op::LSR: case Op::ASR: case Op::SHL: case Op::SHR:
            case Op::NEG: case Op::NOT:
            case Op::CMP_EQ: case Op::CMP_NE: case Op::CMP_LT: case Op::CMP_LE:
            case Op::CMP_GT: case Op::CMP_GE: case Op::CMP_LTU: case Op::CMP_LEU:
            case Op::CMP_GTU: case Op::CMP_GEU:
            case Op::SEXT: case Op::ZEXT: case Op::TRUNC:
            case Op::ADDR_GLOBAL: case Op::ADDR_LOCAL: case Op::ADDR_LABEL: case Op::ADDR_ELEM:
                return true;
            default:
                return false;
        }
    };
    for (auto& fn : mod.functions) {
        if (fn.noOptimize) continue;
        bool changed = true;
        while (changed) {
            changed = false;
            std::set<uint32_t> used;
            for (const auto& b : fn.blocks)
                for (const auto& i : b.insts) {
                    if (i.src1.isVreg()) used.insert(i.src1.vregId);
                    if (i.src2.isVreg()) used.insert(i.src2.vregId);
                    for (const auto& a : i.args) if (a.isVreg()) used.insert(a.vregId);
                    for (const auto& p : i.phiIncoming) if (p.first.isVreg()) used.insert(p.first.vregId);
                }
            // addresses through a pointer to nothing volatile (the pointer,
            // or it + a constant): a load from one whose value nothing uses
            // reads nothing that matters (an if emptied by inlining: puff2's
            // s->incnt == s->inlen, #1345)
            // (pointer parameters only: this pass leaves a local pointer set
            // from a number alone, unsigned char *p = 0xDC0D; *p; -- a CIA's
            // interrupt flags acknowledged; declare such registers volatile)
            std::set<uint32_t> plainAddr;
            for (uint32_t v : fn.plainPtrVregs)
                if (v < fn.paramTypes.size()) plainAddr.insert(v);
            for (const auto& b : fn.blocks)
                for (const auto& i : b.insts)
                    if (i.op == Op::ADD && i.dest.isVreg() && i.src1.isVreg() && i.src1.vregId < fn.paramTypes.size() &&
                        fn.plainPtrVregs.count(i.src1.vregId) && i.src2.isImm())
                        plainAddr.insert(i.dest.vregId);
            for (auto& b : fn.blocks)
                for (auto& i : b.insts) {
                    if (i.op == Op::LOAD && i.dest.isVreg() && i.src1.isVreg() && plainAddr.count(i.src1.vregId) &&
                        !i.src2.isVreg() && i.args.empty() && !used.count(i.dest.vregId) &&
                        !fn.localSlotVregs.count(i.dest.vregId) && !fn.memoryVregs.count(i.dest.vregId)) {
                        i = Inst();
                        i.op = Op::NOP;
                        changed = true;
                        continue;
                    }
                    // a read of a local variable (deref of its slot: the value
                    // of x++ when nothing uses it), unless the variable is
                    // volatile or in memory
                    bool slotRead = i.op == Op::DEREF && i.src1.isVreg() &&
                                    fn.localSlotVregs.count(i.src1.vregId) &&
                                    !fn.memoryVregs.count(i.src1.vregId);
                    // a call of a pure / const function whose result nothing
                    // uses (or that returns nothing): no effect (Issue #76)
                    if (purityOf(mod, i) && (i.op == Op::CALL_VOID || !i.dest.isVreg())) {
                        i = Inst();
                        i.op = Op::NOP;
                        changed = true;
                        continue;
                    }
                    bool pureCall = purityOf(mod, i) > 0;
                    if ((!pure(i.op) && !slotRead && !pureCall) || !i.dest.isVreg()) continue;
                    uint32_t d = i.dest.vregId;
                    if (used.count(d) || fn.localSlotVregs.count(d) || fn.memoryVregs.count(d)) continue;
                    if ((int)d == fn.staticLinkVreg || (int)d == fn.retAddrSlot) continue;
                    i = Inst();
                    i.op = Op::NOP;
                    changed = true;
                }
        }
    }
}

// A member of a global struct or an element of a global array at a constant
// index: %p = add ptr @g, c used only as the address of loads and stores
// (and defined once) is @g+c in them, an absolute address, not a pointer
// computed into a register (g.y = 5 is sta _g+2). Only for globals in the
// default address space (not __zp: base-page addressing; not __far): this
// file's, and extern ones (#356: their address is a link-time constant
// too; not an extern __zp). Runs after the other passes, which see the
// add; the add is then dead (removeDeadTemps). Under AddrElemFusion's switch.
void foldGlobalOffsetAccess(Module& mod) {
    std::set<std::string> plain;
    for (const auto& g : mod.globals)
        if (g.addressSpace == 0) plain.insert(g.name);
    for (const auto& e : mod.externs)
        if (!mod.zpExterns.count(e)) plain.insert(e);
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "AddrElemFusion")) continue;
        std::map<uint32_t, int> defCount;
        std::map<uint32_t, const Inst*> def;
        std::set<uint32_t> other;          // used other than as a load's / store's address
        // (#658) ... or as the base of an element: addr_elem's, or that of a
        // load / store an addr_elem was fused into (args: base, index, stride)
        auto fusedBase = [](const Inst& in) {
            return (in.op == Op::LOAD || in.op == Op::STORE) && in.args.size() >= 3 && in.args[0].isVreg();
        };
        const bool elemBaseOn = !getenv("CC45_NO_ELEM_BASE");
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts) {
                if (in.dest.isVreg()) { defCount[in.dest.vregId]++; def[in.dest.vregId] = &in; }
                bool addr1 = in.op == Op::LOAD && in.args.empty();
                bool addr2 = in.op == Op::STORE && in.args.empty();
                bool base1 = elemBaseOn && in.op == Op::ADDR_ELEM;
                if (in.src1.isVreg() && !addr1 && !base1) other.insert(in.src1.vregId);
                if (in.src2.isVreg() && !addr2) other.insert(in.src2.vregId);
                for (size_t ai = 0; ai < in.args.size(); ai++)
                    if (in.args[ai].isVreg() && !(elemBaseOn && ai == 0 && fusedBase(in))) other.insert(in.args[ai].vregId);
            }
        std::map<uint32_t, std::string> at;   // vreg -> "@g+c"
        std::map<uint32_t, std::pair<std::string, int>> atOff;   // vreg -> g, c
        for (const auto& [v, n] : defCount) {
            if (n != 1 || other.count(v) || fn.localSlotVregs.count(v) || fn.memoryVregs.count(v)) continue;
            const Inst* d = def[v];
            if (d->op != Op::ADD || d->resultType != Type::PTR || d->src1.kind != OperandKind::GLOBAL ||
                !d->src2.isImm() || !plain.count(d->src1.name)) continue;
            int64_t c = d->src2.immVal;
            if (c <= 0 || c > 0xFFFF) continue;
            at[v] = d->src1.name + "+" + std::to_string(c);
            atOff[v] = {d->src1.name, (int)c};
        }
        // (#823: a global's address in a temp, addr_global @g -- a constant
        // argument -- and pointers made from one by adding constants, &a[l] +
        // 2 with a = @A1: the global at the sum. Their loads and stores are
        // absolute ones whatever else uses the temps)
        std::map<uint32_t, std::pair<std::string, int64_t>> chain;
        std::function<bool(uint32_t, int, std::pair<std::string, int64_t>&)> globalAt =
            [&](uint32_t v, int depth, std::pair<std::string, int64_t>& r) -> bool {
                auto known = chain.find(v);
                if (known != chain.end()) { r = known->second; return true; }
                if (depth > 8 || defCount[v] != 1 || fn.localSlotVregs.count(v) || fn.memoryVregs.count(v)) return false;
                const Inst* d = def[v];
                if (!d->args.empty()) return false;
                if (d->op == Op::ADDR_GLOBAL && d->src1.kind == OperandKind::GLOBAL && plain.count(d->src1.name)) {
                    r = {d->src1.name, d->src1.immVal};
                } else if (d->op == Op::ADD && d->resultType == Type::PTR && d->src2.isImm()) {
                    std::pair<std::string, int64_t> up;
                    if (d->src1.kind == OperandKind::GLOBAL && plain.count(d->src1.name) && d->src1.immVal == 0)
                        up = {d->src1.name, 0};
                    else if (!d->src1.isVreg() || !globalAt(d->src1.vregId, depth + 1, up))
                        return false;
                    r = {up.first, up.second + d->src2.immVal};
                } else {
                    return false;
                }
                if (r.second < 0 || r.second > 0xFFFF) return false;
                chain[v] = r;
                return true;
            };
        if (!getenv("CC45_NO_GLOBAL_CHAIN"))
            for (const auto& [v, n] : defCount) {
                std::pair<std::string, int64_t> r;
                if (at.count(v) || !globalAt(v, 0, r)) continue;
                at[v] = r.second ? r.first + "+" + std::to_string(r.second) : r.first;
                atOff[v] = {r.first, (int)r.second};
            }
        if (at.empty()) continue;
        for (auto& b : fn.blocks)
            for (auto& in : b.insts) {
                // (#658: g.rows[i] was the element i of a pointer @g + 100
                // computed first, on every pass of a loop; it is the element
                // of @g at the offset 100 -- sta _g+100,y for a small one)
                if (in.op == Op::ADDR_ELEM && in.src1.isVreg() && atOff.count(in.src1.vregId)) {
                    const auto& go = atOff[in.src1.vregId];
                    trace("globaloff", fn.name, "an element's base v" + std::to_string(in.src1.vregId) + " is " + at[in.src1.vregId], in.loc);
                    in.src1 = Operand::global(go.first);
                    in.elemOffset += go.second;
                    continue;
                }
                if (fusedBase(in) && atOff.count(in.args[0].vregId)) {
                    const auto& go = atOff[in.args[0].vregId];
                    trace("globaloff", fn.name, "an element's base v" + std::to_string(in.args[0].vregId) + " is " + at[in.args[0].vregId], in.loc);
                    in.args[0] = Operand::global(go.first);
                    in.elemOffset += go.second;
                    continue;
                }
                ir::Operand* a = in.op == Op::LOAD ? &in.src1 : in.op == Op::STORE ? &in.src2 : nullptr;
                if (!a || !a->isVreg() || !at.count(a->vregId)) continue;
                trace("globaloff", fn.name, "v" + std::to_string(a->vregId) + " is " + at[a->vregId], in.loc);
                *a = Operand::global(at[a->vregId]);
            }
    }
}

// x op y with op commutative (add, and, or, xor, mul) and y the result of
// the instruction just before (x not): y op x, so the operand loaded into
// A/X first is the one already there; ca45 then drops its store and reload
// (#350: y << 9 | x << 2 stored x << 2 and loaded y << 9 back). Runs last,
// on the order code generation sees. Under AlgebraicSimplify's switch.
// LoadOpSink (#1345): y = (load p) op m, a byte, m computed earlier in the
// block and read only there: m's computation moved down to just before the
// load, so the code generator has m in A at the op and reads the byte in
// place (lda bitv,x / eor #$ff / and (p),y, planLoadOp), not m through a
// temporary. sieve_bit's flags[k / 8] &= ~bitv[k & 7]: the mask was made
// before the address. Only temporaries defined and read once move; not past
// anything that writes what they read, nor a load past a store or a call
static bool lsPure(Op op) {
    switch (op) {
        case Op::CONST: case Op::ADD: case Op::SUB: case Op::AND: case Op::OR: case Op::XOR:
        case Op::SHL: case Op::SHR: case Op::LSL: case Op::LSR: case Op::ASR: case Op::NOT: case Op::NEG:
        case Op::ZEXT: case Op::SEXT: case Op::TRUNC: case Op::COPY:
        case Op::CMP_EQ: case Op::CMP_NE: case Op::CMP_LT: case Op::CMP_LE: case Op::CMP_GT: case Op::CMP_GE:
        case Op::CMP_LTU: case Op::CMP_LEU: case Op::CMP_GTU: case Op::CMP_GEU:
        case Op::ADDR_ELEM: case Op::ADDR_GLOBAL: case Op::ADDR_LOCAL: case Op::NOP:
            return true;
        default:
            return false;
    }
}

static void lsForReads(const Inst& in, const std::function<void(uint32_t)>& f) {
    if (in.src1.isVreg()) f(in.src1.vregId);
    if (in.src2.isVreg()) f(in.src2.vregId);
    for (const auto& a : in.args) if (a.isVreg()) f(a.vregId);
    if (in.op == Op::STORE && in.dest.isVreg()) f(in.dest.vregId);   // (its address)
}

void optimizeLoadOpSink(Module& mod) {
    for (auto& fn : mod.functions) {
        if (fn.noOptimize || !runOn(fn, "LoadOpSink")) continue;
        std::map<uint32_t, int> uses, defs;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts) {
                lsForReads(in, [&](uint32_t v) { uses[v]++; });
                if (in.dest.isVreg() && in.op != Op::STORE) defs[in.dest.vregId]++;
            }
        auto temp = [&](uint32_t v) {
            return v >= fn.paramTypes.size() && !fn.localSlotVregs.count(v) && !fn.memoryVregs.count(v) &&
                   defs[v] == 1 && uses[v] == 1;
        };
        for (auto& b : fn.blocks) {
            auto& in = b.insts;
            for (size_t i = 0; i < in.size(); i++) {
                const Inst& L = in[i];
                if (L.op != Op::LOAD || L.resultType != Type::I8 || !L.dest.isVreg() || !L.src1.isVreg() ||
                    !L.args.empty() || L.elemOffset != 0 || !L.asmText.empty())
                    continue;
                size_t j = i + 1;
                while (j < in.size() && in[j].op == Op::NOP) j++;
                if (j >= in.size()) continue;
                const Inst& X = in[j];
                if ((X.op != Op::AND && X.op != Op::OR && X.op != Op::XOR && X.op != Op::ADD) ||
                    X.resultType != Type::I8 || !X.dest.isVreg() || !X.args.empty())
                    continue;
                const uint32_t v = L.dest.vregId;
                bool s1 = X.src1.isVreg() && X.src1.vregId == v, s2 = X.src2.isVreg() && X.src2.vregId == v;
                if (s1 == s2) continue;
                const Operand& o = s1 ? X.src2 : X.src1;
                if (!o.isVreg() || o.vregId == L.src1.vregId || !temp(o.vregId)) continue;
                // the chain: o's definition and, back from it, those of the
                // temporaries it reads that nothing else reads
                std::set<uint32_t> want{o.vregId};
                std::vector<size_t> chain;
                bool ok = true;
                for (size_t k = i; k-- > 0 && ok;) {
                    const Inst& m = in[k];
                    if (!m.dest.isVreg() || m.op == Op::STORE || !want.count(m.dest.vregId)) continue;
                    want.erase(m.dest.vregId);
                    if (!(lsPure(m.op) || m.op == Op::LOAD)) { ok = false; break; }
                    // (no address: a pointer's moved add no longer folds
                    // with the others, p[1] + p[64] as ldy #1 / ldy #64;
                    // a load only of a global's element, bitv[k & 7])
                    bool gElem = m.op == Op::ADDR_ELEM && m.src1.kind == OperandKind::GLOBAL &&
                                 !mod.volatileGlobals.count(m.src1.name);
                    if (!gElem && (m.resultType == Type::PTR || m.op == Op::ADDR_ELEM || m.op == Op::ADDR_GLOBAL ||
                                   m.op == Op::ADDR_LOCAL)) { ok = false; break; }
                    if (m.op == Op::LOAD) {
                        bool fusedG = !m.args.empty() && m.args[0].kind == OperandKind::GLOBAL;   // (bitv[i], fused)
                        const std::string& g = fusedG ? m.args[0].name : m.src1.name;
                        if ((fusedG || m.src1.kind == OperandKind::GLOBAL) ? mod.volatileGlobals.count(g) > 0
                                                                           : !m.src1.isVreg()) { ok = false; break; }
                    }
                    chain.push_back(k);
                    lsForReads(m, [&](uint32_t r) {
                        if (temp(r)) want.insert(r);
                    });
                    if (want.empty()) break;
                }
                // (a temporary read by the chain whose definition is not in
                // this block before it stays where it is: an input)
                if (!ok || chain.empty() || chain.front() + 1 == i) continue;
                std::sort(chain.begin(), chain.end());
                // (a load through a vreg: its address a global's element
                // computed in the chain, moving with it)
                for (size_t a : chain) {
                    const Inst& m = in[a];
                    if (m.op != Op::LOAD || !m.src1.isVreg() || (!m.args.empty() && m.args[0].kind == OperandKind::GLOBAL)) continue;
                    bool found = false;
                    for (size_t c : chain)
                        if (in[c].op == Op::ADDR_ELEM && in[c].dest.isVreg() && in[c].dest.vregId == m.src1.vregId) found = true;
                    if (!found) ok = false;
                }
                if (!ok) continue;
                std::set<size_t> inChain(chain.begin(), chain.end());
                for (size_t a : chain) {
                    const Inst& m = in[a];
                    std::set<uint32_t> reads;
                    lsForReads(m, [&](uint32_t r) { reads.insert(r); });
                    for (size_t t = a + 1; t < i && ok; t++) {
                        if (inChain.count(t)) continue;
                        const Inst& T = in[t];
                        if (T.dest.isVreg() && T.op != Op::STORE && reads.count(T.dest.vregId)) ok = false;
                        if (m.op == Op::LOAD && !(lsPure(T.op) || T.op == Op::LOAD)) ok = false;
                        // (nothing between reads what moves: it is read once, by the chain or the op)
                        bool readsM = false;
                        lsForReads(T, [&](uint32_t r) { if (r == m.dest.vregId) readsM = true; });
                        if (readsM) ok = false;
                    }
                    if (!ok) break;
                }
                if (!ok) continue;
                const uint32_t ov = o.vregId;
                const SourceLoc xl = X.loc;
                std::vector<Inst> moved;
                for (size_t a : chain) moved.push_back(in[a]);
                for (size_t a = chain.size(); a-- > 0;) in.erase(in.begin() + chain[a]);
                size_t at = i - chain.size();
                in.insert(in.begin() + at, moved.begin(), moved.end());
                trace("loadopsink", fn.name, "v" + std::to_string(ov) + "'s " + std::to_string(moved.size()) +
                      " instruction(s) moved down to the load of v" + std::to_string(v), xl);
                i = at + moved.size();   // (the load, now here)
            }
        }
    }
}

void orderCommutativeOperands(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "AlgebraicSimplify")) continue;
        for (auto& b : fn.blocks) {
            const Inst* prev = nullptr;
            for (auto& in : b.insts) {
                if (in.op == Op::NOP) continue;
                bool comm = in.op == Op::ADD || in.op == Op::AND || in.op == Op::OR || in.op == Op::XOR ||
                            in.op == Op::MUL || in.op == Op::MUL_U;
                if (comm && prev && prev->dest.isVreg() && in.src1.isVreg() && in.src2.isVreg() &&
                    in.src2.vregId == prev->dest.vregId && in.src1.vregId != prev->dest.vregId &&
                    in.args.empty()) {
                    trace("commute", fn.name, "v" + std::to_string(in.src2.vregId) + " (just computed) first", in.loc);
                    std::swap(in.src1, in.src2);
                }
                prev = &in;
            }
        }
    }
}

// x / c and x % c of the same x and constant c in a block (#352: k % 3, k
// / 3 made two calls of the divide): the divide once, before both, and
// x % c as x - (x / c) * c (C's truncating division: the same for signed
// values), the multiply by a constant shifts and adds. Only when x is not
// written between them and both results are defined once. Under
// StrengthReduction's switch.
void optimizeShareDivMod(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "StrengthReduction")) continue;
        std::map<uint32_t, int64_t> constVals = singleDefConsts(fn);
        std::map<uint32_t, int> defCount;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts) {
                if (in.dest.isVreg()) defCount[in.dest.vregId]++;
                if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.src2.isVreg()) defCount[in.src2.vregId] += 2;
            }
        auto constOf = [&](const Operand& o, int64_t& v) {
            if (o.isImm()) { v = o.immVal; return true; }
            if (o.isVreg() && constVals.count(o.vregId)) { v = constVals[o.vregId]; return true; }
            return false;
        };
        for (auto& b : fn.blocks) {
            for (size_t i = 0; i < b.insts.size(); i++) {
                Inst& a = b.insts[i];
                bool aDiv = a.op == Op::DIV || a.op == Op::DIV_U, aMod = a.op == Op::MOD || a.op == Op::MOD_U;
                if ((!aDiv && !aMod) || !a.src1.isVreg() || !a.dest.isVreg() || defCount[a.dest.vregId] != 1) continue;
                int64_t c;
                if (!constOf(a.src2, c) || c == 0) continue;
                bool sg = a.op == Op::DIV || a.op == Op::MOD;
                uint32_t x = a.src1.vregId;
                for (size_t j = i + 1; j < b.insts.size(); j++) {
                    Inst& w = b.insts[j];
                    if ((w.dest.isVreg() && w.dest.vregId == x) ||
                        ((w.op == Op::STORE || w.op == Op::STORE_ZP) && w.src2.isVreg() && w.src2.vregId == x))
                        break;   // (x written: no longer the same value)
                    bool wDiv = w.op == (sg ? Op::DIV : Op::DIV_U), wMod = w.op == (sg ? Op::MOD : Op::MOD_U);
                    int64_t c2;
                    if (!(wDiv && aMod) && !(wMod && aDiv)) continue;
                    if (!w.src1.isVreg() || w.src1.vregId != x || !constOf(w.src2, c2) || c2 != c ||
                        w.resultType != a.resultType || !w.dest.isVreg() || defCount[w.dest.vregId] != 1)
                        continue;
                    Type t = a.resultType;
                    Inst div = aDiv ? a : w;
                    Inst mod = aMod ? a : w;
                    div.src2 = Operand::imm(c, t);   // (moved: the divisor's own constant may come after)
                    uint32_t prod = fn.allocVreg();
                    Inst mul;
                    mul.op = sg ? Op::MUL : Op::MUL_U;
                    mul.dest = Operand::vreg(prod, t);
                    mul.src1 = div.dest;
                    mul.src2 = Operand::imm(c, t);
                    mul.resultType = t;
                    mul.loc = mod.loc;
                    Inst sub;
                    sub.op = Op::SUB;
                    sub.dest = mod.dest;
                    sub.src1 = mod.src1;
                    sub.src2 = Operand::vreg(prod, t);
                    sub.resultType = t;
                    sub.loc = mod.loc;
                    fn.vregTypes[prod] = t;
                    trace("divmod", fn.name, "v" + std::to_string(mod.dest.vregId) + " = x % " + std::to_string(c) +
                          " as x - (x / " + std::to_string(c) + ") * " + std::to_string(c), mod.loc);
                    Inst nop;
                    nop.op = Op::NOP;
                    if (aMod) {
                        // the divide first, then the remainder from it
                        b.insts[j] = nop;
                        b.insts[i] = div;
                        b.insts.insert(b.insts.begin() + i + 1, {mul, sub});
                    } else {
                        b.insts[j] = mul;
                        b.insts.insert(b.insts.begin() + j + 1, sub);
                    }
                    break;
                }
            }
        }
    }
}

// p[c] through a far pointer (#348): a FAR_LOAD / FAR_STORE whose address
// is p + c (an add of a constant, or a copy of p) is the access at p with
// the byte offset c in its elemOffset, Z's start (the far pointer is not
// recomputed: ldz #c). c >= 256: the address p + (c & $FF00) and the offset
// c & $FF, that address computed once for the accesses of a block (p[128],
// p[129]). Only in a block, the add (or copy) before the access, p not
// written between; the add is then dead (removeDeadTemps). Under
// AddrElemFusion's switch.
// A load of @g+o (after foldGlobalOffsetAccess) of what a store in the block
// just wrote there (#841): CSE's forwarding (#825) stops at any store whose
// address it cannot tell from the one it recorded (a[l + 30] between a[l] = w
// and a[l]); at their addresses, two stores into different globals, or into
// non-overlapping bytes of one, do not touch each other. Not volatile
// globals; a store through a pointer, a call, asm (anything not
// memoryNeutral) clears what is recorded; a value's vreg defined again too
// (vregs are not SSA)
void forwardGlobalStores(Module& mod) {
    if (getenv("CC45_NO_GLOBAL_FORWARD")) return;
    std::set<std::string> plain;
    for (const auto& g : mod.globals)
        if (g.addressSpace == 0) plain.insert(g.name);
    for (const auto& e : mod.externs)
        if (!mod.zpExterns.count(e)) plain.insert(e);
    auto isVolatileGlobal = [&](const std::string& g) {
        if (mod.volatileGlobals.count(g)) return true;
        size_t at = g.rfind("__local_");
        return at != std::string::npos && mod.volatileGlobals.count("_" + g.substr(at + 8));
    };
    // an address as (global, offset): foldGlobalOffsetAccess writes g+N in
    // the symbol's name ("_A1+16"), an operand's immVal adds to it
    auto split = [](const Operand& o, std::string& g, int64_t& off) {
        g = o.name;
        off = o.immVal;
        size_t plus = g.rfind('+');
        if (plus != std::string::npos && plus + 1 < g.size() &&
            g.find_first_not_of("0123456789", plus + 1) == std::string::npos) {
            off += std::stoll(g.substr(plus + 1));
            g = g.substr(0, plus);
        }
    };
    auto plainAt = [&](const Operand& o) {
        if (o.kind != OperandKind::GLOBAL) return false;
        std::string g; int64_t off;
        split(o, g, off);
        return plain.count(g) && !isVolatileGlobal(g);
    };
    auto width = [](Type t) -> int {
        switch (t) {
            case Type::I8: return 1;
            case Type::I16: case Type::PTR: return 2;
            case Type::I32: return 4;
            default: return 0;
        }
    };
    struct Stored { std::string g; int64_t off; int w; Type t; Operand v; };
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "CommonSubexprElim") || fn.noOptimize) continue;
        // (a value that is a constant, a vreg defined once by a CONST and not
        // a slot: the load becomes the constant, no register kept for it)
        std::map<uint32_t, int> nDefs;
        std::map<uint32_t, int64_t> constOf;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts)
                if (in.dest.isVreg()) {
                    nDefs[in.dest.vregId]++;
                    if (in.op == Op::CONST && in.src1.isImm()) constOf[in.dest.vregId] = in.src1.immVal;
                }
        auto constValue = [&](const Operand& v, int64_t& c) {
            if (v.isImm()) { c = v.immVal; return true; }
            if (!v.isVreg() || nDefs[v.vregId] != 1 || !constOf.count(v.vregId) ||
                fn.localSlotVregs.count(v.vregId) || fn.memoryVregs.count(v.vregId))
                return false;
            c = constOf[v.vregId];
            return true;
        };
        for (auto& b : fn.blocks) {
            std::vector<Stored> st;
            for (size_t ii = 0; ii < b.insts.size(); ii++) {
                auto& in = b.insts[ii];
                // a load of a recorded store's bytes, of its width and type
                if (in.op == Op::LOAD && in.args.empty() && plainAt(in.src1) && in.dest.isVreg()) {
                    int w = width(in.resultType);
                    std::string lg; int64_t loff;
                    split(in.src1, lg, loff);
                    // (not one the block stores to again later: a read-modify-
                    // write, x |= 1 after x &= 2, stays one in place, tsb / trb)
                    bool rmw = false;
                    for (size_t jj = ii + 1; jj < b.insts.size() && !rmw; jj++) {
                        const auto& later = b.insts[jj];
                        if (later.op != Op::STORE || later.src2.kind != OperandKind::GLOBAL) continue;
                        std::string sg; int64_t soff;
                        split(later.src2, sg, soff);
                        rmw = sg == lg && soff == loff;
                    }
                    if (rmw) w = 0;
                    for (const auto& e : st)
                        if (w && e.g == lg && e.off == loff && e.w == w && e.t == in.resultType) {
                            trace("cse", fn.name, "v" + std::to_string(in.dest.vregId) + " is the value stored at @" +
                                  e.g + "+" + std::to_string(e.off), in.loc);
                            int64_t c;
                            if (constValue(e.v, c)) {
                                in.op = Op::CONST;
                                in.src1 = Operand::imm(c, in.resultType);
                            } else {
                                in.op = Op::COPY;
                                in.src1 = e.v;
                                in.src1.type = in.resultType;
                            }
                            in.src2 = Operand::none();
                            break;
                        }
                }
                // a vreg defined again: values recorded as it are gone
                if (in.dest.isVreg())
                    st.erase(std::remove_if(st.begin(), st.end(), [&](const Stored& e) {
                        return e.v.isVreg() && e.v.vregId == in.dest.vregId; }), st.end());
                if (in.op == Op::STORE && in.args.empty() && plainAt(in.src2)) {
                    // (a store's width: its type, else its value's)
                    Type stT = width(in.resultType) ? in.resultType : in.src1.type;
                    int w = width(stT);
                    std::string g; int64_t off;
                    split(in.src2, g, off);
                    int span = w ? w : 256;
                    // (what it overlaps is gone)
                    st.erase(std::remove_if(st.begin(), st.end(), [&](const Stored& e) {
                        return e.g == g && e.off < off + span && off < e.off + e.w; }), st.end());
                    if (w && (in.src1.isImm() || in.src1.isVreg()) && !(in.src1.isVreg() &&
                        (fn.localSlotVregs.count(in.src1.vregId) || fn.memoryVregs.count(in.src1.vregId))))
                        st.push_back({g, off, w, stT, in.src1});
                    continue;
                }
                if (!memoryNeutral(in.op)) st.clear();
            }
        }
    }
}

void foldFarOffset(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "AddrElemFusion")) continue;
        std::map<uint32_t, int> defCount;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts)
                if (in.dest.isVreg()) defCount[in.dest.vregId]++;
        for (auto& b : fn.blocks) {
            // (p, c & $FF00) -> the vreg holding p + it in this block
            std::map<std::pair<uint32_t, int64_t>, std::pair<uint32_t, size_t>> made;
            auto writes = [&](const Inst& w, uint32_t v) {
                return (w.dest.isVreg() && w.dest.vregId == v) ||
                       (w.op == Op::STORE && w.src2.isVreg() && w.src2.vregId == v && w.args.empty()) ||
                       w.op == Op::CALL || w.op == Op::CALL_VOID || w.op == Op::CALL_INDIRECT || w.op == Op::ASM_INLINE;
            };
            auto unchanged = [&](uint32_t v, size_t from, size_t to) {
                for (size_t k = from + 1; k < to; k++)
                    if (writes(b.insts[k], v)) return false;
                return true;
            };
            for (size_t ui = 0; ui < b.insts.size(); ui++) {
                Inst& use = b.insts[ui];
                if (use.op != Op::FAR_LOAD && use.op != Op::FAR_STORE) continue;
                Operand& addr = use.op == Op::FAR_LOAD ? use.src1 : use.src2;
                if (!addr.isVreg() || defCount[addr.vregId] != 1) continue;
                int size = use.resultType == Type::I8 ? 1 : use.resultType == Type::I32 ? 4 :
                           use.resultType == Type::F32 ? 5 : 2;
                // the address's definition, earlier in this block
                size_t di = ui;
                for (size_t k = 0; k < ui; k++)
                    if (b.insts[k].dest.isVreg() && b.insts[k].dest.vregId == addr.vregId) di = k;
                if (di == ui) continue;
                const Inst& def = b.insts[di];
                Operand base;
                int64_t c = 0;
                if (def.op == Op::COPY && def.resultType == Type::I32 && def.src1.isVreg()) base = def.src1;
                else if (def.op == Op::ADD && def.resultType == Type::I32 && def.src1.isVreg() && def.src2.isImm())
                    { base = def.src1; c = def.src2.immVal; }
                else if (def.op == Op::ADD && def.resultType == Type::I32 && def.src2.isVreg() && def.src1.isImm())
                    { base = def.src2; c = def.src1.immVal; }
                else continue;
                c += use.elemOffset;
                if (c < 0 || c > 0xFFFFFF || fn.memoryVregs.count(base.vregId)) continue;
                if (!unchanged(base.vregId, di, ui)) continue;
                int64_t lo = c & 0xFF, hi = c - lo;
                if (lo + size > 256) { lo = 0; hi = c; }   // (Z would wrap)
                if (lo && size == 4 && use.op == Op::FAR_LOAD) { lo = 0; hi = c; }   // (ldq [bp],z: no Z offset)
                if (hi == 0) {
                    trace("faroff", fn.name, "far access at v" + std::to_string(base.vregId) + " + " + std::to_string(lo), use.loc);
                    addr = base;
                    use.elemOffset = (int)lo;
                    continue;
                }
                // p + hi: an earlier one of this block, or the add (now p + hi)
                auto key = std::make_pair(base.vregId, hi);
                auto m = made.find(key);
                if (m != made.end() && defCount[m->second.first] == 1 && unchanged(base.vregId, m->second.second, ui)) {
                    addr = Operand::vreg(m->second.first, Type::I32);
                } else {
                    if (def.op != Op::ADD) continue;
                    // (the add's other uses would see p + hi: only when this is its one use)
                    int uses = 0;
                    for (const auto& b2 : fn.blocks)
                        for (const auto& in : b2.insts) {
                            auto u = [&](const Operand& o) { return o.isVreg() && o.vregId == addr.vregId; };
                            if (u(in.src1) || u(in.src2) || (in.op == Op::STORE && u(in.dest))) uses++;
                            for (const auto& a : in.args) if (u(a)) uses++;
                            for (const auto& ph : in.phiIncoming) if (u(ph.first)) uses++;
                        }
                    if (uses != 1) continue;
                    Inst& d = b.insts[di];
                    d.src1 = base;
                    d.src2 = Operand::imm(hi, Type::I32);
                    made[key] = {addr.vregId, di};
                }
                trace("faroff", fn.name, "far access at v" + std::to_string(base.vregId) + " + " + std::to_string(hi) +
                      ", offset " + std::to_string(lo), use.loc);
                use.elemOffset = (int)lo;
            }
        }
    }
}

// p[-k], k 1..255, through a near pointer: p - k is (p - 256) + (256 - k),
// so one p - 256 serves every such access of the block while p is
// unchanged, and each is ldy #256-k / (q),y (IRCodeGen's folded addresses)
// instead of a 16-bit add per access (#545). Only an address used once, by
// the load or store right after its add (the fold IRCodeGen makes).
void foldNegOffset(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "AddrElemFusion")) continue;
        std::map<uint32_t, int> defCount, useCount;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts) {
                if (in.dest.isVreg()) defCount[in.dest.vregId]++;
                auto u = [&](const Operand& o) { if (o.isVreg()) useCount[o.vregId]++; };
                u(in.src1);
                u(in.src2);
                if (in.op == Op::STORE) u(in.dest);
                for (const auto& a : in.args) u(a);
                for (const auto& ph : in.phiIncoming) u(ph.first);
            }
        for (auto& b : fn.blocks) {
            std::map<uint32_t, std::pair<uint32_t, size_t>> made;   // p -> (p - 256, where)
            auto writes = [&](const Inst& w, uint32_t v) {
                return (w.dest.isVreg() && w.dest.vregId == v) ||
                       (w.op == Op::STORE && w.src2.isVreg() && w.src2.vregId == v && w.args.empty()) ||
                       w.op == Op::CALL || w.op == Op::CALL_VOID || w.op == Op::CALL_INDIRECT || w.op == Op::ASM_INLINE;
            };
            for (size_t ui = 1; ui < b.insts.size(); ui++) {
                const Inst& use = b.insts[ui];
                if (!use.args.empty() || use.resultType == Type::F32) continue;
                Operand addr;
                if (use.op == Op::LOAD) addr = use.src1;
                else if (use.op == Op::STORE && !(use.src1.isVreg() && use.src2.isVreg() && use.src1.vregId == use.src2.vregId))
                    addr = use.src2;
                else continue;
                if (!addr.isVreg() || defCount[addr.vregId] != 1 || useCount[addr.vregId] != 1) continue;
                size_t di = ui - 1;
                const Inst& def = b.insts[di];
                if (def.op != Op::ADD || def.resultType != Type::PTR || !def.dest.isVreg() ||
                    def.dest.vregId != addr.vregId || !def.src1.isVreg() || !def.src2.isImm())
                    continue;
                int64_t c = def.src2.immVal;
                if (c > 0x7FFF) c -= 0x10000;
                int size = use.resultType == Type::I8 ? 1 : use.resultType == Type::I32 ? 4 : 2;
                if (c >= 0 || c < -255 || -c < size) continue;   // ((q),y + size - 1 within the page)
                uint32_t base = def.src1.vregId;
                if (fn.memoryVregs.count(base) || fn.localSlotVregs.count(addr.vregId)) continue;
                uint32_t q;
                auto m = made.find(base);
                bool reuse = m != made.end();
                for (size_t k = reuse ? m->second.second + 1 : di; reuse && k < di; k++)
                    if (writes(b.insts[k], base) || writes(b.insts[k], m->second.first)) reuse = false;
                if (reuse) {
                    q = m->second.first;
                } else {
                    q = fn.allocVreg();
                    Inst qi = def;
                    qi.dest = Operand::vreg(q, Type::PTR);
                    qi.src2 = Operand::imm(-256, def.src2.type);
                    b.insts.insert(b.insts.begin() + di, qi);
                    di++;
                    ui++;
                    made[base] = {q, di - 1};
                }
                Inst& d = b.insts[di];
                d.src1 = Operand::vreg(q, Type::PTR);
                d.src2 = Operand::imm(256 + c, d.src2.type);
                trace("negoff", fn.name, "v" + std::to_string(base) + " - " + std::to_string(-c) + " as (v" +
                      std::to_string(q) + " = v" + std::to_string(base) + " - 256) + " + std::to_string(256 + c), d.loc);
            }
        }
    }
}

// a[x + c] (also a[x - c]) with a global base: element x of the array
// shifted by c*stride bytes, so the index is x itself and the base address
// carries the constant (bubble sort's a[j] / a[j + 1] use the same index).
// Only when x + c is defined once, in the same block before the access, x
// is not written between, and the add is 16-bit (no 8-bit wraparound). Runs
// after the other passes (CSE would not see the offset)
// #1132: p[k + i] with p a pointer, i a byte and k a constant: element i
// of p + k (add ptr p, k before the access), so the access is (p'),y with
// Y = i, not i + k worked out in 16 bits and added to p. Only when i + k
// is defined once in this block, from a ZEXT of i (also once, here), and i
// is unchanged up to the access; the add goes just before the access, so p
// is read where the access read it
static bool ptrIndexByte(Function& fn, Block& b, size_t ui, std::map<uint32_t, int>& defCount) {
    Inst& use = b.insts[ui];
    auto defIn = [&](uint32_t v, size_t before) -> long {
        if (defCount[v] != 1 || fn.localSlotVregs.count(v)) return -1;
        for (size_t k = 0; k < before; k++)
            if (b.insts[k].dest.isVreg() && b.insts[k].dest.vregId == v) return (long)k;
        return -1;
    };
    long di = defIn(use.src2.vregId, ui);
    if (di < 0) return false;
    const Inst& add = b.insts[di];
    if (add.op != Op::ADD || (add.resultType != Type::I16 && add.resultType != Type::PTR)) return false;
    Operand x;
    int64_t c;
    if (add.src1.isVreg() && add.src2.isImm()) { x = add.src1; c = add.src2.immVal; }
    else if (add.src2.isVreg() && add.src1.isImm()) { x = add.src2; c = add.src1.immVal; }
    else return false;
    if (c <= 0 || c > 0x7FFF) return false;
    long zi = defIn(x.vregId, di);
    if (zi < 0) return false;
    const Inst& z = b.insts[zi];
    if (z.op != Op::ZEXT || !z.src1.isVreg() || z.src1.type != Type::I8) return false;
    Operand y = z.src1;
    if (fn.memoryVregs.count(y.vregId) || fn.memoryVregs.count(use.src1.vregId)) return false;
    // i unchanged from the ZEXT to the access
    for (size_t k = zi + 1; k < ui; k++) {
        const Inst& w = b.insts[k];
        if ((w.dest.isVreg() && w.dest.vregId == y.vregId) ||
            (w.op == Op::STORE && w.src2.isVreg() && w.src2.vregId == y.vregId) ||
            w.op == Op::CALL || w.op == Op::CALL_VOID || w.op == Op::CALL_INDIRECT || w.op == Op::ASM_INLINE)
            return false;
    }
    trace("elemoff", fn.name, "p[v" + std::to_string(y.vregId) + " + " + std::to_string(c) + "]: (p + " +
          std::to_string(c) + ")[v" + std::to_string(y.vregId) + "]", use.loc);
    uint32_t nv = fn.allocVreg();
    fn.vregTypes[nv] = Type::PTR;
    defCount[nv] = 1;
    Inst pa;
    pa.op = Op::ADD;
    pa.resultType = Type::PTR;
    pa.dest = Operand::vreg(nv, Type::PTR);
    pa.src1 = use.src1;
    pa.src2 = Operand::imm(c, Type::I16);
    pa.loc = use.loc;
    use.src1 = Operand::vreg(nv, Type::PTR);
    use.src2 = y;
    b.insts.insert(b.insts.begin() + ui, pa);
    return true;
}

void foldElemIndexOffset(Module& mod) {
    for (auto& fn : mod.functions) {
        if (fn.noOptimize) continue;
        std::map<uint32_t, int> defCount;
        for (const auto& b : fn.blocks)
            for (const auto& i : b.insts)
                if (i.dest.isVreg()) defCount[i.dest.vregId]++;
        for (auto& b : fn.blocks) {
            for (size_t ui = 0; ui < b.insts.size(); ui++) {
                Inst& use = b.insts[ui];
                Operand* base = nullptr;
                Operand* index = nullptr;
                int stride = 0;
                if ((use.op == Op::LOAD || use.op == Op::STORE) && use.args.size() >= 3) {
                    base = &use.args[0]; index = &use.args[1]; stride = (int)use.args[2].immVal;
                } else if (use.op == Op::ADDR_ELEM && !use.args.empty()) {
                    base = &use.src1; index = &use.src2; stride = (int)use.args[0].immVal;
                }
                if (base && base->isVreg() && use.op == Op::ADDR_ELEM && stride == 1 && use.elemOffset == 0 &&
                    index->isVreg() && use.dest.isVreg() && !fn.localSlotVregs.count(use.dest.vregId)) {
                    if (ptrIndexByte(fn, b, ui, defCount)) ui++;
                    continue;
                }
                if (!base || base->kind != OperandKind::GLOBAL || !index->isVreg() || stride <= 0) continue;
                uint32_t iv = index->vregId;
                if (defCount[iv] != 1 || fn.localSlotVregs.count(iv)) continue;
                // the definition, earlier in this block
                size_t di = ui;
                for (size_t k = 0; k < ui; k++)
                    if (b.insts[k].dest.isVreg() && b.insts[k].dest.vregId == iv) di = k;
                if (di == ui) continue;
                const Inst& def = b.insts[di];
                if ((def.op != Op::ADD && def.op != Op::SUB) || (def.resultType != Type::I16 && def.resultType != Type::PTR))
                    continue;
                Operand x;
                int64_t c;
                if (def.src1.isVreg() && def.src2.isImm()) { x = def.src1; c = def.src2.immVal; }
                else if (def.op == Op::ADD && def.src2.isVreg() && def.src1.isImm()) { x = def.src2; c = def.src1.immVal; }
                else continue;
                if (def.op == Op::SUB) c = -c;
                if (fn.memoryVregs.count(x.vregId)) continue;
                // x unchanged from the add to the access
                bool written = false;
                for (size_t k = di + 1; k < ui && !written; k++) {
                    const Inst& w = b.insts[k];
                    if (w.dest.isVreg() && w.dest.vregId == x.vregId) written = true;
                    if (w.op == Op::STORE && w.src2.isVreg() && w.src2.vregId == x.vregId) written = true;
                    if (w.op == Op::CALL || w.op == Op::CALL_VOID || w.op == Op::CALL_INDIRECT || w.op == Op::ASM_INLINE)
                        written = true;
                }
                if (written) continue;
                int64_t off = (int64_t)use.elemOffset + c * stride;
                if (off < -32768 || off > 32767) continue;
                trace("elemoff", fn.name, "a[v" + std::to_string(x.vregId) + (c >= 0 ? " + " : " - ") +
                      std::to_string(c >= 0 ? c : -c) + "]: base " + base->name + " + " + std::to_string(off), use.loc);
                *index = x;
                use.elemOffset = (int)off;
                // (#1417: x a byte zero-extended, once, in this block and
                // unchanged up to here: the byte is the index, abs,y / abs,x,
                // not x added to the base in 16 bits)
                if (defCount[x.vregId] == 1 && !fn.localSlotVregs.count(x.vregId)) {
                    long zi = -1;
                    for (size_t k = 0; k < di; k++)
                        if (b.insts[k].dest.isVreg() && b.insts[k].dest.vregId == x.vregId) zi = (long)k;
                    if (zi >= 0 && b.insts[zi].op == Op::ZEXT && b.insts[zi].src1.isVreg() &&
                        b.insts[zi].src1.type == Type::I8 && !fn.memoryVregs.count(b.insts[zi].src1.vregId)) {
                        Operand y = b.insts[zi].src1;
                        bool yw = false;
                        for (size_t k = (size_t)zi + 1; k < ui && !yw; k++) {
                            const Inst& w = b.insts[k];
                            if ((w.dest.isVreg() && w.dest.vregId == y.vregId) ||
                                (w.op == Op::STORE && w.src2.isVreg() && w.src2.vregId == y.vregId) ||
                                w.op == Op::CALL || w.op == Op::CALL_VOID || w.op == Op::CALL_INDIRECT ||
                                w.op == Op::ASM_INLINE)
                                yw = true;
                        }
                        if (!yw) {
                            trace("elemoff", fn.name, "a[v" + std::to_string(x.vregId) + "]: v" + std::to_string(x.vregId) +
                                  " is byte v" + std::to_string(y.vregId) + " zero-extended: v" + std::to_string(y.vregId) +
                                  " the index (#1417)", use.loc);
                            *index = y;
                        }
                    }
                }
            }
        }
    }
}

// Loop rotation (#138): a loop's test at its bottom. A for / while loop is
// built as
//   @cond:  <test> ; br_cond %c, @body, @end     (H)
//   @body:  ...
//   @inc:   ... ; br @cond                       (the latch)
//   @end:
// so every iteration runs a branch back and the test's branch. With H moved
// after the latch, the latch falls into the test, whose branch goes back to
// the body; the block before the loop branches to the test once. The same
// code (the latch's branch becomes the entry's), one branch less an
// iteration. Only a one-block test whose branch goes to the block after it
// and out of the loop (past the latch or before the test), and the last
// branch back to it (a continue's stay).
// The functions on decides; returns those it changed. (Run by CodegenStage
// on the finished IR, which keeps a function's rotation only when it is no
// larger in the assembled object.)
std::set<std::string> speedBudgetBlocks(const Function& fn) {
    std::set<std::string> in;
    // (1 size, 2 speed, 0 neither: the one around; first the function's)
    auto prefOf = [](long cyc, long byt, int around) { return byt > 0 && cyc <= 0 ? 1 : cyc > 0 && byt <= 0 ? 2 : around; };
    std::vector<int> pref{prefOf(fn.budgetCycles, fn.budgetBytes, 0)};
    for (const auto& b : fn.blocks) {
        if (pref.back() == 2) in.insert(b.label);
        for (const auto& i : b.insts) {
            if (i.op != Op::MARK) continue;
            if (i.asmText.compare(0, 8, ".budget ") == 0) {
                long cyc = 0, byt = 0;
                std::sscanf(i.asmText.c_str() + 8, "%*ld , %ld , %ld", &cyc, &byt);
                pref.push_back(prefOf(cyc, byt, pref.back()));
            } else if (i.asmText.compare(0, 11, ".endbudget ") == 0 && pref.size() > 1) {
                pref.pop_back();
            }
        }
    }
    return in;
}

// Whether the loop at head (its test) ends its latch by adding a byte
// constant (3-255; +1 is inw, +2 two) to a 16-bit value in place (a pointer
// stepped by its row, #548: lda / clc / adc #k / sta / bcc / inc). Unrotated, that bcc goes to the
// test at the top, which falls into the body: one branch a pass. Rotated,
// it skips the inc into the test, whose branch goes back: two, both taken
// (matmul's inner loop: 944 CIA ticks more, #1272). -O2 leaves such a loop
// as it is; the rotation saves only its bra's 2 bytes there.
bool loopLatchStepsByCarry(const Function& fn, const std::string& head) {
    size_t latch = SIZE_MAX;
    for (size_t b = 0; b < fn.blocks.size(); b++) {
        const Block& B = fn.blocks[b];
        if (!B.insts.empty() && B.insts.back().op == Op::BR && B.insts.back().src1.name == head) latch = b;
    }
    if (latch == SIZE_MAX) return false;
    const auto& ins = fn.blocks[latch].insts;
    // the last instruction before the branch: store %x, %v
    size_t k = ins.size() - 1;
    while (k-- > 0 && (ins[k].op == Op::NOP || ins[k].op == Op::MARK)) {}
    if (k >= ins.size()) return false;
    const Inst& st = ins[k];
    if (st.op != Op::STORE || !st.src1.isVreg() || !st.src2.isVreg() || typeSize(st.resultType) != 2) return false;
    for (size_t j = k; j-- > 0;) {
        const Inst& a = ins[j];
        if (!a.dest.isVreg() || a.dest.vregId != st.src1.vregId) continue;
        return a.op == Op::ADD && a.src1.isVreg() && a.src1.vregId == st.src2.vregId && a.src2.isImm() &&
               a.src2.immVal > 2 && a.src2.immVal < 256;   // (+1, +2: inw, no branch, #1272)
    }
    return false;
}

std::set<std::string> optimizeLoopRotation(Module& mod, const std::function<bool(const Function&)>& on,
                                           const std::function<bool(const Function&, const std::string&)>& loop) {
    std::set<std::string> rotated;
    auto ends = [](const Block& b) {
        if (b.insts.empty()) return false;
        switch (b.insts.back().op) {
            case Op::BR: case Op::BR_COND: case Op::BR_INDIRECT: case Op::SWITCH:
            case Op::RET: case Op::RET_VOID:
                return true;
            default:
                return false;
        }
    };
    for (auto& fn : mod.functions) {
        if (!on(fn) || fn.blocks.size() < 3) continue;
        std::set<std::string> done;
        for (size_t h = 1; h + 1 < fn.blocks.size(); h++) {
            Block& H = fn.blocks[h];
            if (done.count(H.label) || H.insts.empty() || H.insts.back().op != Op::BR_COND) continue;
            if (loop && !loop(fn, H.label)) continue;
            const Inst& bc = H.insts.back();
            // the latch: the last block branching back to H
            size_t latch = 0;
            for (size_t b = h + 1; b < fn.blocks.size(); b++) {
                const Block& B = fn.blocks[b];
                if (!B.insts.empty() && B.insts.back().op == Op::BR && B.insts.back().src1.name == H.label) latch = b;
            }
            if (!latch) continue;
            // the test goes to the next block (the body) and past the latch (out)
            std::map<std::string, size_t> at;
            for (size_t b = 0; b < fn.blocks.size(); b++) at[fn.blocks[b].label] = b;
            auto t = at.find(bc.dest.name), f = at.find(bc.src2.name);
            if (t == at.end() || f == at.end()) continue;
            size_t in = t->second, out = f->second;
            if (in != h + 1) std::swap(in, out);
            // (the exit after the latch, or before the loop: an outer loop's
            // test the inner one's end was merged into, #1251)
            if (in != h + 1 || (out <= latch && out >= h)) continue;
            // the block before falls into H: it branches there now -- or,
            // the first test known to pass, falls into the body (#1272)
            Block& P = fn.blocks[h - 1];
            const bool skip = loopEntryTestHolds(fn, h, h - 1, fn.blocks[in].label);
            const bool brH = !P.insts.empty() && P.insts.back().op == Op::BR && P.insts.back().src1.name == H.label;
            if (skip && (brH || !ends(P))) {
                if (brH) P.insts.pop_back();
                // (the loop's head is the body now: its bound goes there,
                // where the cycle budget looks for it -- one less: the test
                // ran once more than the body, the last time failing; now
                // each run of the body is one of the test's)
                Block& body = fn.blocks[in];
                for (size_t k = 0; k < H.insts.size();) {
                    if (H.insts[k].op == Op::MARK && H.insts[k].asmText.compare(0, 11, ".loopbound ") == 0) {
                        Inst m = H.insts[k];
                        long n = std::strtol(m.asmText.c_str() + 11, nullptr, 10);
                        size_t e = m.asmText.find_first_not_of("0123456789", 11);
                        std::string rest = e == std::string::npos ? std::string() : m.asmText.substr(e);
                        if (n > 1) m.asmText = ".loopbound " + std::to_string(n - 1) + rest;
                        body.insts.insert(body.insts.begin(), m);
                        H.insts.erase(H.insts.begin() + k);
                    } else {
                        k++;
                    }
                }
                trace("rotate", fn.name, "@" + H.label + ": the first test passes, into @" + fn.blocks[in].label, bc.loc);
            } else if (!ends(P)) {
                Inst br;
                br.op = Op::BR;
                br.src1 = Operand::label(H.label);
                br.loc = P.insts.empty() ? bc.loc : P.insts.back().loc;
                P.insts.push_back(br);
            }
            fn.blocks[latch].insts.pop_back();      // falls into the test
            done.insert(H.label);
            rotated.insert(fn.name);
            trace("rotate", fn.name, "@" + H.label + " after @" + fn.blocks[latch].label, bc.loc);
            Block moved = std::move(fn.blocks[h]);
            fn.blocks.erase(fn.blocks.begin() + h);
            fn.blocks.insert(fn.blocks.begin() + latch, std::move(moved));
            h--;    // (the block now at h)
        }
    }
    return rotated;
}

// Cold loop arms (#1407): an if's arm inside a loop that holds a loop of its
// own is marked cold, so block reordering moves it after the expected code.
// Such an arm costs a loop's passes whenever it runs; a jump there and back
// is little beside that. The path that skips it, taken most passes, then
// falls through: sieve's outer loop was ldy / lda (p),y / bne +3 / jmp over
// the prime's arm (out of branch range), then bcs +3 / jmp back to the top.
// The arm must be entered only from the test; a function with computed
// gotos or a switch is left alone
static bool coldArmSuccs(const Function& fn, size_t b, const std::map<std::string, size_t>& idx,
                         std::vector<size_t>& out) {
    out.clear();
    const auto& in = fn.blocks[b].insts;
    auto lab = [&](const Operand& o) {
        if (o.kind != OperandKind::LABEL) return false;
        auto it = idx.find(o.name);
        if (it == idx.end()) return o.name == "__return";
        out.push_back(it->second);
        return true;
    };
    if (!in.empty()) {
        const Inst& t = in.back();
        switch (t.op) {
            case Op::BR: return lab(t.src1);
            case Op::BR_COND: return lab(t.dest) && lab(t.src2);
            case Op::RET: case Op::RET_VOID: return true;
            case Op::BR_INDIRECT: case Op::SWITCH: return false;
            default: break;
        }
    }
    if (b + 1 < fn.blocks.size()) out.push_back(b + 1);
    return true;
}

void markColdLoopArms(Module& mod) {
    for (auto& fn : mod.functions) {
        if (fn.noOptimize || !runOn(fn, "ColdLoopArms") || fn.blocks.size() < 4 || !fn.addressTakenLabels.empty())
            continue;
        const size_t n = fn.blocks.size();
        std::map<std::string, size_t> idx;
        for (size_t b = 0; b < n; b++) idx[fn.blocks[b].label] = b;
        std::vector<std::vector<size_t>> succ(n), pred(n);
        bool ok = true;
        for (size_t b = 0; b < n && ok; b++) ok = coldArmSuccs(fn, b, idx, succ[b]);
        if (!ok) continue;
        for (size_t b = 0; b < n; b++) for (size_t s : succ[b]) pred[s].push_back(b);
        // the loops, as back edges latch -> header (the header first in the block order)
        std::vector<std::pair<size_t, size_t>> back;
        for (size_t b = 0; b < n; b++) for (size_t s : succ[b]) if (s <= b) back.push_back({s, b});
        if (back.empty()) continue;
        int marked = 0;
        for (size_t c = 0; c < n; c++) {
            const auto& ci = fn.blocks[c].insts;
            if (ci.empty() || ci.back().op != Op::BR_COND || succ[c].size() != 2 || fn.blocks[c].cold) continue;
            // the innermost loop around the test
            size_t h = SIZE_MAX, u = 0;
            for (auto [hh, uu] : back)
                if (hh <= c && c <= uu && (h == SIZE_MAX || hh > h)) { h = hh; u = uu; }
            if (h == SIZE_MAX) continue;
            for (int k = 0; k < 2; k++) {
                size_t A = succ[c][k], O = succ[c][1 - k];
                if (A <= c || A > u || O <= c || A == O || fn.blocks[A].cold) continue;
                // the arm: what A reaches short of O and the loop's header
                std::set<size_t> R;
                std::vector<size_t> work{A};
                bool good = true;
                while (!work.empty() && good) {
                    size_t x = work.back(); work.pop_back();
                    if (x == O || x == h || R.count(x)) continue;
                    if (x <= c || x > u) { good = false; break; }   // (leaves the loop another way)
                    R.insert(x);
                    for (size_t y : succ[x]) work.push_back(y);
                }
                if (!good || R.empty() || R.count(u)) continue;
                // entered only from the test
                for (size_t x : R)
                    for (size_t p : pred[x])
                        if (!R.count(p) && !(p == c && x == A)) good = false;
                if (!good) continue;
                // a loop of its own inside
                bool inner = false;
                for (auto [hh, uu] : back) if (R.count(hh) && R.count(uu)) inner = true;
                if (!inner) continue;
                for (size_t x : R) fn.blocks[x].cold = true;
                marked++;
                trace("coldarm", fn.name, "@" + fn.blocks[A].label + " (" + std::to_string(R.size()) +
                      " block(s), a loop inside) out of the loop at @" + fn.blocks[h].label, ci.back().loc);
                break;
            }
        }
        (void)marked;
    }
}

// Block reordering: the cold blocks (the branch of an if that __unlikely /
// __likely says is not expected to run) after the others, so the expected
// path falls through its branches. A block that falls into the next one
// gets a branch to it first (the last one: to the epilogue).
void optimizeBlockReorder(Module& mod) {
    auto ends = [](const Block& b) {
        if (b.insts.empty()) return false;
        switch (b.insts.back().op) {
            case Op::BR: case Op::BR_COND: case Op::BR_INDIRECT: case Op::SWITCH:
            case Op::RET: case Op::RET_VOID:
                return true;
            default:
                return false;
        }
    };
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "BlockReordering") || fn.blocks.size() < 3) continue;
        // the entry block stays first; is a cold block before a hot one?
        bool cold = false, move = false;
        for (size_t i = 1; i < fn.blocks.size() && !move; i++) {
            if (fn.blocks[i].cold) cold = true;
            else if (cold) move = true;
        }
        if (!move) continue;
        for (size_t i = 0; i < fn.blocks.size(); i++) {
            if (ends(fn.blocks[i])) continue;
            Inst br;
            br.op = Op::BR;
            br.src1 = Operand::label(i + 1 < fn.blocks.size() ? fn.blocks[i + 1].label : "__return");
            if (!fn.blocks[i].insts.empty()) br.loc = fn.blocks[i].insts.back().loc;
            fn.blocks[i].insts.push_back(br);
        }
        std::vector<Block> hot, coldBlocks;
        for (size_t i = 0; i < fn.blocks.size(); i++)
            (i > 0 && fn.blocks[i].cold ? coldBlocks : hot).push_back(std::move(fn.blocks[i]));
        trace("reorder", fn.name, std::to_string(coldBlocks.size()) + " cold block(s) moved to the end");
        fn.blocks = std::move(hot);
        for (auto& b : coldBlocks) fn.blocks.push_back(std::move(b));
        fn.coldAtEnd = true;
    }
}

// Purity inference (-fipa-pure-const): a function of this module is const
// when it reads nothing but its parameters and its own locals, writes
// nothing but its own locals, always returns (no loops, no recursion) and
// calls only const functions; pure when it calls pure ones too. It never
// reads memory itself (the IR does not mark volatile loads: a function
// reading a hardware register must not be merged or hoisted), so it is pure
// only through the functions it calls (declared __pure / const, or
// inferred). The result joins mod.pureFunctions for CSE, LICM and the
// removal of unused calls.
void inferPurity(Module& mod) {
    std::map<std::string, Function*> defs;
    for (auto& fn : mod.functions)
        if (!fn.blocks.empty()) defs[fn.name] = &fn;
    // the functions that may qualify, each with its first estimate (2)
    std::map<std::string, int> level;
    for (auto& [name, fn] : defs) {
        if (!runOn(*fn, "PurityInference")) continue;
        if (fn->isInterrupt || fn->isNaked || fn->isVariadic || fn->isWeak || fn->isNested) continue;
        if (fn->returnType == Type::F32 || !fn->memoryVregs.empty()) continue;
        if (!fn->paramNames.empty() && fn->paramNames[0] == "__sret") continue;
        bool ok = true;
        std::map<std::string, size_t> idx;
        for (size_t b = 0; b < fn->blocks.size(); b++) idx[fn->blocks[b].label] = b;
        auto slot = [&](const Operand& o) { return o.isVreg() && fn->localSlotVregs.count(o.vregId); };
        for (size_t b = 0; b < fn->blocks.size() && ok; b++)
            for (const auto& in : fn->blocks[b].insts) {
                // (a branch back: a loop, which might not end)
                for (const Operand* o : {&in.dest, &in.src1, &in.src2})
                    if ((in.op == Op::BR || in.op == Op::BR_COND) && o->kind == OperandKind::LABEL) {
                        auto t = idx.find(o->name);
                        if (t == idx.end() || t->second <= b) ok = false;
                    }
                for (const auto& c : in.switchCases) {
                    auto t = idx.find(c.second);
                    if (t == idx.end() || t->second <= b) ok = false;
                }
                switch (in.op) {
                    case Op::CONST: case Op::ADD: case Op::SUB: case Op::MUL: case Op::DIV: case Op::MOD:
                    case Op::MUL_U: case Op::DIV_U: case Op::MOD_U: case Op::AND: case Op::OR: case Op::XOR:
                    case Op::LSL: case Op::LSR: case Op::ASR: case Op::SHL: case Op::SHR: case Op::NEG: case Op::NOT:
                    case Op::CMP_EQ: case Op::CMP_NE: case Op::CMP_LT: case Op::CMP_LE: case Op::CMP_GT:
                    case Op::CMP_GE: case Op::CMP_LTU: case Op::CMP_LEU: case Op::CMP_GTU: case Op::CMP_GEU:
                    case Op::SEXT: case Op::ZEXT: case Op::TRUNC: case Op::COPY: case Op::PHI: case Op::NOP:
                    case Op::BR: case Op::BR_COND: case Op::SWITCH: case Op::RET: case Op::RET_VOID:
                    case Op::ADDR_GLOBAL:   // (an address, passed on: reading through it is the callee's)
                        break;
                    case Op::LOAD: case Op::DEREF:    // only of its own variables
                        if (!slot(in.src1) || !in.args.empty()) ok = false;
                        break;
                    case Op::STORE:                   // only to its own variables
                        if (!slot(in.src2) || !in.args.empty()) ok = false;
                        break;
                    case Op::CALL: case Op::CALL_VOID:
                        if (in.src1.kind != OperandKind::GLOBAL) ok = false;
                        break;
                    default:
                        ok = false;
                }
                if (!ok) break;
            }
        if (ok) level[name] = 2;
    }
    // the fixed point: a function is at most what it calls
    for (bool changed = true; changed; ) {
        changed = false;
        for (auto& [name, lv] : level) {
            if (!lv) continue;
            int l = 2;
            for (const auto& blk : defs[name]->blocks)
                for (const auto& in : blk.insts) {
                    if (in.op != Op::CALL && in.op != Op::CALL_VOID) continue;
                    const std::string& callee = in.src1.name;
                    int c = 0;
                    auto d = mod.pureFunctions.find(callee);
                    if (d != mod.pureFunctions.end()) c = d->second;
                    auto inf = level.find(callee);
                    if (inf != level.end()) c = std::max(c, inf->second);
                    if (callee == name) c = 0;   // (recursion)
                    l = std::min(l, c);
                }
            if (l < lv) { lv = l; changed = true; }
        }
    }
    // (mutual recursion: a cycle of qualifying functions keeps its first
    // estimate above; such a function may not end, so it does not qualify)
    std::map<std::string, std::set<std::string>> calls;
    for (const auto& [name, lv] : level)
        for (const auto& blk : defs[name]->blocks)
            for (const auto& in : blk.insts)
                if ((in.op == Op::CALL || in.op == Op::CALL_VOID) && level.count(in.src1.name)) calls[name].insert(in.src1.name);
    for (auto& [name, lv] : level) {
        if (!lv) continue;
        std::set<std::string> seen;
        std::vector<std::string> todo(calls[name].begin(), calls[name].end());
        bool cycle = false;
        while (!todo.empty() && !cycle) {
            std::string n = todo.back(); todo.pop_back();
            if (n == name) cycle = true;
            else if (seen.insert(n).second) for (const auto& c : calls[n]) todo.push_back(c);
        }
        if (cycle) lv = 0;
    }
    for (const auto& [name, lv] : level) {
        if (!lv) continue;
        int& p = mod.pureFunctions[name];
        if (lv > p) {
            trace("purity", name, std::string("inferred ") + (lv == 2 ? "const" : "pure"));
            p = lv;
        }
    }
}

// Scalar promotion through pointers (#1351): a scalar at a constant offset
// from a pointer that does not change in a loop (s->bitcnt), read and
// written there, kept in a temp for the loop -- loaded before it, its loads
// and stores copies of the temp, stored on each way out. Where something
// in the loop may read the object (a load through another pointer, of an
// alias class that can reach it) the temp is stored first; where something
// may write it (a store through another pointer, a call, inline asm) it is
// stored before and loaded again after: done where those cost less than the
// loads and stores taken away (each loop level counted as 8 passes). Only
// objects every load of which in the loop is a non-volatile typed one
// (Inst::aliasClass), not partly overlapped by another access through the
// pointer. Classes are taken to keep objects apart only under
// -fstrict-aliasing; without it any load may read the object.
void optimizeScalarPromotion(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "ScalarPromotion") || fn.staticLinkVreg >= 0) continue;
        const bool strict = runOn(fn, "StrictAliasing");
        auto mayAlias = [&](uint8_t a, uint8_t b) {
            return !strict || a == 0 || b == 0 || a == 8 || b == 8 || a == b;
        };
        for (int round = 0; round < 16; round++) {
            const size_t nb = fn.blocks.size();
            if (nb < 2) break;
            std::map<std::string, size_t> blockIndex;
            for (size_t i = 0; i < nb; i++) blockIndex[fn.blocks[i].label] = i;
            std::vector<std::vector<size_t>> succs(nb), preds(nb);
            bool known = true;
            for (size_t i = 0; i < nb; i++) {
                std::vector<std::string> targets;
                collectSuccessors(fn.blocks[i], targets);
                bool term = false;
                for (const auto& inst : fn.blocks[i].insts) {
                    if (inst.op == Op::BR || inst.op == Op::BR_COND || inst.op == Op::BR_INDIRECT ||
                        inst.op == Op::SWITCH || inst.op == Op::RET || inst.op == Op::RET_VOID) term = true;
                    if (inst.op == Op::BR_INDIRECT || inst.op == Op::ADDR_LABEL || inst.op == Op::ASM_INLINE ||
                        inst.op == Op::VA_START || inst.op == Op::TRAMPOLINE) known = false;
                }
                if (!term && i + 1 < nb) { succs[i].push_back(i + 1); preds[i + 1].push_back(i); }
                for (const auto& t : targets) {
                    auto it = blockIndex.find(t);
                    if (it == blockIndex.end()) { known = false; continue; }
                    succs[i].push_back(it->second);
                    preds[it->second].push_back(i);
                }
            }
            if (!known) break;
            // the loops: a back edge's header and what reaches its tail without it
            struct Loop { size_t header; std::set<size_t> blocks; };
            std::vector<Loop> loops;
            for (size_t tail = 0; tail < nb; tail++)
                for (size_t header : succs[tail]) {
                    if (header > tail) continue;
                    std::set<size_t> blocks = {header};
                    std::vector<size_t> work;
                    if (blocks.insert(tail).second) work.push_back(tail);
                    while (!work.empty()) {
                        size_t b = work.back(); work.pop_back();
                        for (size_t p : preds[b]) if (blocks.insert(p).second) work.push_back(p);
                    }
                    bool merged = false;   // (two back edges to one header: one loop)
                    for (auto& l : loops)
                        if (l.header == header) { l.blocks.insert(blocks.begin(), blocks.end()); merged = true; }
                    if (!merged) loops.push_back({header, blocks});
                }
            if (loops.empty()) break;
            // outer loops first
            std::sort(loops.begin(), loops.end(), [](const Loop& a, const Loop& b) { return a.blocks.size() > b.blocks.size(); });
            // a loop's way in: a block outside it going only to the header
            auto preheaderOf = [&](const Loop& l) -> long {
                long pre = -1;
                for (size_t p : preds[l.header])
                    if (!l.blocks.count(p)) { if (pre >= 0) return -1; pre = (long)p; }
                if (pre < 0 || succs[pre].size() != 1) return -1;
                return pre;
            };
            std::map<uint32_t, int> defCount;
            std::map<uint32_t, const Inst*> defOf;
            for (const auto& blk : fn.blocks)
                for (const auto& in : blk.insts)
                    if (in.dest.isVreg() && in.op != Op::BR_COND) { defCount[in.dest.vregId]++; defOf[in.dest.vregId] = &in; }
            // (a parameter is its value while nothing stores into it)
            std::set<uint32_t> storedInto;
            for (const auto& blk : fn.blocks)
                for (const auto& in : blk.insts)
                    if ((in.op == Op::STORE || in.op == Op::STORE_ZP) && in.src2.isVreg()) storedInto.insert(in.src2.vregId);
            auto plainVreg = [&](uint32_t v) {
                if (fn.memoryVregs.count(v) || fn.volatileVregs.count(v)) return false;
                if (v < fn.paramTypes.size()) return !storedInto.count(v);
                return !fn.localSlotVregs.count(v);
            };
            bool did = false;
            for (const Loop& L : loops) {
                if (did) break;
                long pre = preheaderOf(L);
                if (pre < 0) continue;
                // ways out: blocks reached from the loop alone
                std::set<size_t> exits;
                bool ok = true;
                for (size_t b : L.blocks)
                    for (size_t sc : succs[b]) if (!L.blocks.count(sc)) exits.insert(sc);
                for (size_t e : exits)
                    for (size_t p : preds[e]) if (!L.blocks.count(p)) ok = false;
                // (a phi at a way out names the loop's blocks: they would change)
                for (size_t e : exits)
                    if (!fn.blocks[e].insts.empty() && fn.blocks[e].insts.front().op == Op::PHI) ok = false;
                if (!ok || exits.empty()) continue;
                // a pointer and an offset an address is, the pointer one the
                // loop does not change: a parameter never written, or a vreg
                // with one definition outside the loop (through copies and
                // additions of constants with one definition)
                std::set<const Inst*> inLoop;
                for (size_t b : L.blocks) for (const auto& in : fn.blocks[b].insts) inLoop.insert(&in);
                std::function<bool(const Operand&, uint32_t&, int64_t&, int)> rootOf =
                    [&](const Operand& o, uint32_t& r, int64_t& off, int depth) -> bool {
                    if (!o.isVreg() || depth > 8 || !plainVreg(o.vregId)) return false;
                    uint32_t v = o.vregId;
                    int dc = defCount.count(v) ? defCount[v] : 0;
                    if (dc == 0) {
                        if (v >= fn.paramTypes.size() || fn.paramTypes[v] != Type::PTR) return false;
                        r = v; return true;
                    }
                    if (dc != 1) return false;
                    const Inst* d = defOf[v];
                    if (d->op == Op::COPY && d->src1.isVreg()) return rootOf(d->src1, r, off, depth + 1);
                    if (d->op == Op::ADD && d->src2.isImm() && d->resultType == Type::PTR && d->args.empty()) {
                        if (!rootOf(d->src1, r, off, depth + 1)) return false;
                        off += d->src2.immVal;
                        return true;
                    }
                    if (inLoop.count(d)) return false;
                    if (fn.paramTypes.size() > v || d->resultType != Type::PTR) return false;
                    r = v; return true;
                };
                // what the loop does with memory
                struct Acc { size_t b; size_t i; bool store; uint32_t r; int64_t off; int w; Type t; uint8_t cls; };
                std::vector<Acc> accs;
                struct Other { size_t b; size_t i; bool write; uint8_t cls; };
                std::vector<Other> others;
                for (size_t b : L.blocks) {
                    const auto& insts = fn.blocks[b].insts;
                    for (size_t i = 0; i < insts.size() && ok; i++) {
                        const Inst& in = insts[i];
                        auto slotVar = [&](const Operand& a) {
                            return a.isVreg() && fn.localSlotVregs.count(a.vregId) && !fn.memoryVregs.count(a.vregId);
                        };
                        switch (in.op) {
                            case Op::LOAD: case Op::STORE: {
                                bool st = in.op == Op::STORE;
                                const Operand& a = st ? in.src2 : in.src1;
                                // (a store into a variable's slot is its assignment; a
                                // load through one reads where the pointer in it
                                // points -- the variable itself is read by DEREF)
                                if (st && slotVar(a)) break;
                                uint32_t r = 0; int64_t off = 0;
                                if (in.args.empty() && in.elemOffset == 0 && (st || in.src2.kind == OperandKind::NONE) &&
                                    (in.resultType == Type::I8 || in.resultType == Type::I16 || in.resultType == Type::I32 ||
                                     in.resultType == Type::PTR || in.resultType == Type::F32) &&
                                    rootOf(a, r, off, 0)) {
                                    accs.push_back({b, i, st, r, off, typeSize(in.resultType), in.resultType, st ? (uint8_t)255 : in.aliasClass});
                                } else {
                                    others.push_back({b, i, st, st ? (uint8_t)0 : in.aliasClass});
                                }
                                break;
                            }
                            case Op::CALL: case Op::CALL_VOID: case Op::CALL_INDIRECT: case Op::CPU_REG_WRITE: {
                                int p = purityOf(mod, in);
                                if (p == 2) break;   // (const: no memory)
                                others.push_back({b, i, p == 0, 0});
                                break;
                            }
                            case Op::PHI: case Op::RET: case Op::RET_VOID: case Op::BR_INDIRECT:
                                ok = false;
                                break;
                            case Op::FAR_LOAD: case Op::LOAD_ZP:
                                others.push_back({b, i, false, 0});
                                break;
                            default:
                                if (!memoryNeutral(in.op)) others.push_back({b, i, true, 0});
                                break;
                        }
                    }
                    if (!ok) break;
                }
                if (!ok) continue;
                // the objects: (pointer, offset), their accesses alike
                struct Obj { uint32_t r; int64_t off; int w; Type t; uint8_t cls = 255; int loads = 0, stores = 0; bool bad = false; };
                std::vector<Obj> objs;
                for (const auto& a : accs) {
                    Obj* o = nullptr;
                    for (auto& x : objs) if (x.r == a.r && x.off == a.off && x.w == a.w) o = &x;
                    if (!o) { objs.push_back({a.r, a.off, a.w, a.t}); o = &objs.back(); }
                    if (o->t != a.t) o->bad = true;
                    if (a.store) o->stores++;
                    else {
                        o->loads++;
                        if (a.cls == 0) o->bad = true;   // (volatile or not known)
                        else if (o->cls == 255) o->cls = a.cls;
                        else if (o->cls != a.cls) o->bad = true;
                    }
                }
                for (auto& x : objs)
                    for (auto& y : objs)
                        if (&x != &y && x.r == y.r && x.off < y.off + y.w && y.off < x.off + x.w) x.bad = y.bad = true;
                // the depth of a block in the loop: the loops inside it it is in
                std::vector<const Loop*> inner;
                for (const auto& l2 : loops)
                    if (&l2 != &L && l2.blocks.size() < L.blocks.size() &&
                        std::includes(L.blocks.begin(), L.blocks.end(), l2.blocks.begin(), l2.blocks.end()))
                        inner.push_back(&l2);
                auto weight = [&](size_t b) {
                    long w = 1;
                    for (const Loop* l2 : inner) if (l2->blocks.count(b)) w *= 8;
                    return w;
                };
                for (auto& o : objs) {
                    if (o.bad || o.loads == 0 || o.cls == 255) continue;
                    if (o.stores && o.t == Type::F32) continue;   // (stored back only if changed: an integer compare)
                    // where the temp is stored first (reads) or stored and loaded again (writes)
                    std::vector<std::pair<size_t, size_t>> flushAt, reloadAt;   // (block, before inst i)
                    std::set<size_t> flushPre;   // inner loops' ways in
                    long cost = 0, gain = 0;
                    for (const auto& a : accs)
                        if (a.r == o.r && a.off == o.off && a.w == o.w) gain += weight(a.b);
                    // (through another pointer: may be the object -- a store of any
                    // class, a load of its own)
                    std::vector<Other> others2 = others;
                    for (const auto& a : accs)
                        if (a.r != o.r) others2.push_back({a.b, a.i, a.store, a.store ? (uint8_t)0 : a.cls});
                    for (const auto& x : others2) {
                        if (!x.write) {
                            if (!mayAlias(x.cls, o.cls) || o.stores == 0) continue;
                            // in an inner loop that neither stores the object nor writes
                            // memory: at its way in
                            const Loop* best = nullptr;
                            for (const Loop* l2 : inner) {
                                if (!l2->blocks.count(x.b)) continue;
                                bool clean = preheaderOf(*l2) >= 0;
                                for (const auto& a : accs)
                                    if (a.store && a.r == o.r && a.off == o.off && l2->blocks.count(a.b)) clean = false;
                                for (const auto& y : others2) if (y.write && l2->blocks.count(y.b)) clean = false;
                                if (clean && (!best || l2->blocks.size() > best->blocks.size())) best = l2;
                            }
                            // (a large inner loop -- puff2's refill of its bit
                            // buffer, a long shifted in a loop -- that may not run
                            // at all: stored back before the read instead, a
                            // compare each pass and a store once, not a store on
                            // each way in: the compare a small part of a pass, #1345)
                            // (the loop's cost, roughly: a long's operation 4, a
                            // shift by a variable 16 more)
                            long bestSize = 0;
                            if (best)
                                for (size_t lb : best->blocks)
                                    for (const auto& li : fn.blocks[lb].insts) {
                                        if (li.op == Op::NOP || li.op == Op::MARK) continue;
                                        bestSize += li.resultType == Type::I32 ? 4 : 1;
                                        if ((li.op == Op::SHL || li.op == Op::SHR || li.op == Op::ASR) && !li.src2.isImm())
                                            bestSize += 16;
                                    }
                            if (best && bestSize >= 32) {
                                flushAt.push_back({x.b, x.i});
                                cost += weight(preheaderOf(*best));
                            } else if (best) {
                                size_t p = (size_t)preheaderOf(*best);
                                if (flushPre.insert(p).second) cost += weight(p);
                            } else {
                                flushAt.push_back({x.b, x.i});
                                cost += weight(x.b);
                            }
                        } else {
                            if (o.stores) { flushAt.push_back({x.b, x.i}); cost += weight(x.b); }
                            reloadAt.push_back({x.b, x.i + 1});
                            cost += weight(x.b);
                        }
                    }
                    if (gain <= cost) continue;
                    // the temp
                    const Type T = o.t;
                    uint32_t tmp = fn.allocVreg();
                    fn.vregTypes[tmp] = T;
                    // what memory holds, as of the last load or store of it: at
                    // a way out the temp is stored only when it differs, so a
                    // loop that runs no times or does not store it writes
                    // nothing (no store the program did not make, through a
                    // pointer perhaps not valid then). The load before the loop
                    // is made even so: on the MEGA65 a load cannot fault -- only
                    // an I/O register with a read side effect would see it
                    uint32_t held = fn.allocVreg();
                    fn.vregTypes[held] = T;
                    auto syncHeld = [&]() {
                        Inst c;
                        c.op = Op::COPY; c.dest = Operand::vreg(held, T); c.src1 = Operand::vreg(tmp, T); c.resultType = T;
                        return c;
                    };
                    SourceLoc loc;
                    for (const auto& a : accs)
                        if (a.r == o.r && a.off == o.off && a.w == o.w) {
                            Inst& in = fn.blocks[a.b].insts[a.i];
                            if (!loc.valid()) loc = in.loc;
                            if (a.store) {
                                Operand v = in.src1;
                                in = Inst();
                                in.op = Op::COPY; in.dest = Operand::vreg(tmp, T); in.src1 = v; in.resultType = T; in.loc = loc;
                            } else {
                                Operand d = in.dest;
                                SourceLoc l = in.loc;
                                in = Inst();
                                in.op = Op::COPY; in.dest = d; in.src1 = Operand::vreg(tmp, T); in.resultType = T; in.loc = l;
                            }
                        }
                    // the object's address, made where it is needed
                    auto access = [&](bool store) {
                        std::vector<Inst> v;
                        // (always a vreg of its own: a parameter's vreg as an address
                        // is the parameter itself, a store into it its assignment)
                        Operand addr = Operand::vreg(o.r, Type::PTR);
                        {
                            uint32_t a = fn.allocVreg();
                            fn.vregTypes[a] = Type::PTR;
                            Inst add;
                            if (o.off) {
                                add.op = Op::ADD; add.src2 = Operand::imm(o.off, Type::I16);
                            } else {
                                add.op = Op::COPY;
                            }
                            add.dest = Operand::vreg(a, Type::PTR); add.src1 = addr;
                            add.resultType = Type::PTR; add.loc = loc;
                            v.push_back(add);
                            addr = add.dest;
                        }
                        Inst m;
                        m.op = store ? Op::STORE : Op::LOAD;
                        if (store) { m.src1 = Operand::vreg(tmp, T); m.src2 = addr; }
                        else { m.dest = Operand::vreg(tmp, T); m.src1 = addr; m.aliasClass = o.cls; }
                        m.resultType = T; m.loc = loc;
                        v.push_back(m);
                        v.push_back(syncHeld());
                        v.back().loc = loc;
                        return v;
                    };
                    // insertions, the last in each block first so indices hold.
                    // A store back is marked here and made below as a test and a
                    // store: only when the temp differs from what memory holds --
                    // then the program has stored it (no store it did not make,
                    // through a pointer perhaps not valid where it does not)
                    auto marker = [&]() {
                        Inst m;
                        m.op = Op::NOP; m.callSig = "__sp_flush"; m.loc = loc;
                        return std::vector<Inst>{m};
                    };
                    std::map<size_t, std::vector<std::pair<size_t, std::vector<Inst>>>> ins;
                    for (auto [b, i] : flushAt) ins[b].push_back({i, marker()});
                    for (auto [b, i] : reloadAt) ins[b].push_back({i, access(false)});
                    for (size_t p : flushPre) {
                        auto& pin = fn.blocks[p].insts;
                        size_t at = pin.size();
                        if (!pin.empty() && (pin.back().op == Op::BR || pin.back().op == Op::BR_COND)) at--;
                        ins[p].push_back({at, marker()});
                    }
                    {
                        auto& pin = fn.blocks[pre].insts;
                        size_t at = pin.size();
                        if (!pin.empty() && (pin.back().op == Op::BR || pin.back().op == Op::BR_COND)) at--;
                        ins[pre].push_back({at, access(false)});
                    }
                    if (o.stores)   // (each way out: at its start)
                        for (size_t e : exits) ins[e].push_back({0, marker()});
                    for (auto& [b, list] : ins) {
                        std::stable_sort(list.begin(), list.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
                        auto& v = fn.blocks[b].insts;
                        for (auto& [i, seq] : list) v.insert(v.begin() + std::min(i, v.size()), seq.begin(), seq.end());
                    }
                    // each mark: the block up to it, then the test; the store; the
                    // rest of the block (its terminator, fall-through and cold
                    // flag) under a label of its own. Last blocks and marks first
                    static int spSplit = 0;
                    const Type ct = T == Type::PTR ? Type::I16 : T;
                    for (size_t b = fn.blocks.size(); b-- > 0; ) {
                        for (size_t i = fn.blocks[b].insts.size(); i-- > 0; ) {
                            const Inst& mk = fn.blocks[b].insts[i];
                            if (mk.op != Op::NOP || mk.callSig != "__sp_flush") continue;
                            const std::string n = std::to_string(spSplit++);
                            const std::string lab = fn.blocks[b].label;
                            const std::string stLab = lab + "_sps" + n, contLab = lab + "_spc" + n;
                            Block stb, cont;
                            stb.label = stLab; cont.label = contLab;
                            stb.cold = cont.cold = fn.blocks[b].cold;
                            cont.insts.assign(fn.blocks[b].insts.begin() + i + 1, fn.blocks[b].insts.end());
                            fn.blocks[b].insts.resize(i);
                            uint32_t cv = fn.allocVreg();
                            fn.vregTypes[cv] = ct;
                            Inst ne;
                            ne.op = Op::CMP_NE; ne.resultType = ct; ne.loc = loc;
                            ne.dest = Operand::vreg(cv, ct); ne.src1 = Operand::vreg(tmp, T); ne.src2 = Operand::vreg(held, T);
                            Inst bc;
                            bc.op = Op::BR_COND; bc.loc = loc;
                            bc.src1 = Operand::vreg(cv, ct); bc.dest = Operand::label(stLab); bc.src2 = Operand::label(contLab);
                            fn.blocks[b].insts.push_back(ne);
                            fn.blocks[b].insts.push_back(bc);
                            stb.insts = access(true);   // (the store, then held = the temp)
                            Inst br;
                            br.op = Op::BR; br.src1 = Operand::label(contLab); br.loc = loc;
                            stb.insts.push_back(br);
                            fn.blocks.insert(fn.blocks.begin() + b + 1, {stb, cont});
                            // (marks before it in the block: in the first part, still at b)
                        }
                    }
                    trace("scalar-promotion", fn.name, "*(%" + std::to_string(o.r) + " + " + std::to_string(o.off) +
                          ") kept in a temp for the loop (" + std::to_string(o.loads) + " loads, " +
                          std::to_string(o.stores) + " stores; " + std::to_string(flushAt.size() + flushPre.size()) +
                          " stores and " + std::to_string(reloadAt.size()) + " loads kept, #1351)", loc);
                    did = true;
                    break;
                }
            }
            if (!did) break;
        }
    }
}

// Scalar promotion (#1128, under LICM): a global a loop reads and writes,
// in nothing but whole loads and stores of it, kept in a temp for the loop
// -- loaded before it, stored on each way out. For a loop with no call, no
// inline asm, no load or store through a (near) pointer and no return, one
// way in (a block that goes only to the header) and ways out to blocks
// reached only from the loop. Stores through far pointers are taken not to
// reach the global (a far pointer at a variable's own bytes in bank 0).
// span_ptr[0] = v; span_ptr[1] = v; span_ptr += 8 in a loop then read the
// far pointer from a base-page temp, not copied in from its home each time
void optimizeLoopGlobals(Module& mod) {
    for (auto& fn : mod.functions) {
        if (!runOn(fn, "LICM")) continue;
        for (int round = 0; round < 16; round++) {
            const size_t nb = fn.blocks.size();
            if (nb < 2) break;
            std::map<std::string, size_t> blockIndex;
            for (size_t i = 0; i < nb; i++) blockIndex[fn.blocks[i].label] = i;
            std::vector<std::vector<size_t>> succs(nb), preds(nb);
            bool known = true;
            for (size_t i = 0; i < nb; i++) {
                std::vector<std::string> targets;
                collectSuccessors(fn.blocks[i], targets);
                bool term = false;
                for (const auto& inst : fn.blocks[i].insts) {
                    if (inst.op == Op::BR || inst.op == Op::BR_COND || inst.op == Op::BR_INDIRECT ||
                        inst.op == Op::SWITCH || inst.op == Op::RET || inst.op == Op::RET_VOID) term = true;
                    if (inst.op == Op::BR_INDIRECT || inst.op == Op::ADDR_LABEL) known = false;
                }
                if (!term && i + 1 < nb) { succs[i].push_back(i + 1); preds[i + 1].push_back(i); }
                for (const auto& t : targets) {
                    auto it = blockIndex.find(t);
                    if (it == blockIndex.end()) { known = false; continue; }
                    succs[i].push_back(it->second);
                    preds[it->second].push_back(i);
                }
            }
            if (!known) break;
            bool did = false;
            for (size_t tail = 0; tail < nb && !did; tail++)
                for (size_t header : succs[tail]) {
                    if (header > tail || did) continue;
                    // the loop: the header and what reaches the tail without it
                    std::set<size_t> loop = {header};
                    std::vector<size_t> work;
                    if (loop.insert(tail).second) work.push_back(tail);
                    while (!work.empty()) {
                        size_t b = work.back();
                        work.pop_back();
                        for (size_t p : preds[b]) if (loop.insert(p).second) work.push_back(p);
                    }
                    // one way in
                    long pre = -1;
                    bool ok = true;
                    for (size_t p : preds[header])
                        if (!loop.count(p)) { if (pre >= 0) ok = false; pre = (long)p; }
                    if (!ok || pre < 0 || succs[pre].size() != 1) continue;
                    // ways out: blocks reached from the loop alone
                    std::set<size_t> exits;
                    for (size_t b : loop)
                        for (size_t sc : succs[b])
                            if (!loop.count(sc)) exits.insert(sc);
                    for (size_t e : exits)
                        for (size_t p : preds[e]) if (!loop.count(p)) ok = false;
                    if (!ok || exits.empty()) continue;
                    // what the loop does with memory
                    struct Use { Type t = Type::VOID; int loads = 0, stores = 0; bool bad = false; };
                    std::map<std::string, Use> globals;
                    auto other = [&](const Operand& o) {
                        if (o.kind == OperandKind::GLOBAL) globals[o.name].bad = true;   // (its address)
                    };
                    for (size_t b : loop) {
                        for (const auto& in : fn.blocks[b].insts) {
                            switch (in.op) {
                                case Op::CALL: case Op::CALL_VOID: case Op::CALL_INDIRECT: case Op::ASM_INLINE:
                                case Op::RET: case Op::RET_VOID: case Op::PHI: case Op::BR_INDIRECT:
                                    ok = false;
                                    break;
                                case Op::LOAD:
                                    if (in.src1.kind == OperandKind::GLOBAL) {
                                        Use& u = globals[in.src1.name];
                                        if (!in.args.empty() || in.elemOffset || in.src2.kind != OperandKind::NONE ||
                                            (u.t != Type::VOID && u.t != in.resultType)) u.bad = true;
                                        u.t = in.resultType;
                                        u.loads++;
                                    } else if (!(in.src1.isVreg() && fn.localSlotVregs.count(in.src1.vregId) &&
                                                 !fn.memoryVregs.count(in.src1.vregId))) {
                                        ok = false;   // (through a pointer)
                                    }
                                    for (const auto& a : in.args) other(a);
                                    break;
                                case Op::STORE:
                                    if (in.src2.kind == OperandKind::GLOBAL) {
                                        Use& u = globals[in.src2.name];
                                        if (!in.args.empty() || in.elemOffset ||
                                            (u.t != Type::VOID && u.t != in.resultType)) u.bad = true;
                                        u.t = in.resultType;
                                        u.stores++;
                                    } else if (!(in.src2.isVreg() && fn.localSlotVregs.count(in.src2.vregId) &&
                                                 !fn.memoryVregs.count(in.src2.vregId))) {
                                        ok = false;
                                    }
                                    other(in.src1);
                                    for (const auto& a : in.args) other(a);
                                    break;
                                case Op::FAR_LOAD: case Op::FAR_STORE:
                                    other(in.src1);
                                    other(in.src2);
                                    break;
                                default:
                                    if (!memoryNeutral(in.op) || in.op == Op::LOAD_ZP) ok = false;
                                    other(in.src1);
                                    other(in.src2);
                                    for (const auto& a : in.args) other(a);
                                    break;
                            }
                            if (!ok) break;
                        }
                        if (!ok) break;
                    }
                    if (!ok) continue;
                    for (auto& [name, u] : globals) {
                        if (u.bad || u.stores == 0 || u.loads == 0 || mod.volatileGlobals.count(name)) continue;
                        if (u.t != Type::I8 && u.t != Type::I16 && u.t != Type::I32 && u.t != Type::PTR) continue;
                        const Module::GlobalVar* g = nullptr;
                        for (const auto& x : mod.globals) if (x.name == name) g = &x;
                        if (!g || g->size != typeSize(u.t) || g->addressSpace == 2 || g->bank >= 0 || !g->section.empty())
                            continue;
                        // the temp
                        uint32_t T = fn.allocVreg();
                        fn.vregTypes[T] = u.t;
                        Operand gop = Operand::global(name);
                        SourceLoc loc;
                        for (size_t b : loop)
                            for (auto& in : fn.blocks[b].insts) {
                                if (in.op == Op::LOAD && in.src1.kind == OperandKind::GLOBAL && in.src1.name == name) {
                                    gop = in.src1;
                                    loc = in.loc;
                                    in.op = Op::COPY;
                                    in.src1 = Operand::vreg(T, u.t);
                                } else if (in.op == Op::STORE && in.src2.kind == OperandKind::GLOBAL && in.src2.name == name) {
                                    in.op = Op::COPY;
                                    in.dest = Operand::vreg(T, u.t);
                                    in.src2 = Operand();
                                }
                            }
                        Inst ld;
                        ld.op = Op::LOAD;
                        ld.dest = Operand::vreg(T, u.t);
                        ld.src1 = gop;
                        ld.resultType = u.t;
                        ld.loc = loc;
                        auto& pin = fn.blocks[pre].insts;
                        size_t at = pin.size();
                        if (!pin.empty() && (pin.back().op == Op::BR || pin.back().op == Op::BR_COND)) at--;
                        pin.insert(pin.begin() + at, ld);
                        for (size_t e : exits) {
                            Inst st;
                            st.op = Op::STORE;
                            st.src1 = Operand::vreg(T, u.t);
                            st.src2 = gop;
                            st.resultType = u.t;
                            st.loc = loc;
                            auto& ein = fn.blocks[e].insts;
                            ein.insert(ein.begin(), st);
                        }
                        // a load's copy of T read only in its block, before T
                        // is written again there: T itself (T has several
                        // definitions, so copy propagation leaves these)
                        for (size_t b : loop) {
                            auto& in = fn.blocks[b].insts;
                            for (size_t i = 0; i < in.size(); i++) {
                                Inst& c = in[i];
                                if (c.op != Op::COPY || !c.src1.isVreg() || c.src1.vregId != T || !c.dest.isVreg() ||
                                    fn.localSlotVregs.count(c.dest.vregId) || fn.memoryVregs.count(c.dest.vregId)) continue;
                                uint32_t x = c.dest.vregId;
                                // every read and definition of x
                                int defsX = 0, usesAll = 0, usesHere = 0;
                                for (size_t b2 = 0; b2 < fn.blocks.size(); b2++)
                                    for (size_t j = 0; j < fn.blocks[b2].insts.size(); j++) {
                                        const Inst& y = fn.blocks[b2].insts[j];
                                        if (y.dest.isVreg() && y.dest.vregId == x && y.op != Op::BR_COND) defsX++;
                                        int r = 0;
                                        for (const Operand* o : {&y.src1, &y.src2}) if (o->isVreg() && o->vregId == x) r++;
                                        for (const auto& a : y.args) if (a.isVreg() && a.vregId == x) r++;
                                        for (const auto& ph : y.phiIncoming) if (ph.first.isVreg() && ph.first.vregId == x) r++;
                                        if (y.op == Op::STORE && y.dest.isVreg() && y.dest.vregId == x) r++;
                                        usesAll += r;
                                        if (b2 == b && j > i) usesHere += r;
                                    }
                                if (defsX != 1 || usesAll != usesHere || usesAll == 0) continue;
                                // T not written between the copy and x's last read
                                size_t lastUse = i;
                                for (size_t j = i + 1; j < in.size(); j++) {
                                    const Inst& y = in[j];
                                    bool r = (y.src1.isVreg() && y.src1.vregId == x) || (y.src2.isVreg() && y.src2.vregId == x);
                                    for (const auto& a : y.args) if (a.isVreg() && a.vregId == x) r = true;
                                    if (r) lastUse = j;
                                }
                                bool clean = true;
                                for (size_t j = i + 1; j < lastUse && clean; j++)
                                    if (in[j].dest.isVreg() && in[j].dest.vregId == T && in[j].op != Op::BR_COND) clean = false;
                                // (the last read may itself write T: %T = add %x, 8)
                                if (!clean) continue;
                                for (size_t j = i + 1; j <= lastUse; j++) {
                                    Inst& y = in[j];
                                    for (Operand* o : {&y.src1, &y.src2})
                                        if (o->isVreg() && o->vregId == x) { Type t = o->type; *o = Operand::vreg(T, t); }
                                    for (auto& a : y.args)
                                        if (a.isVreg() && a.vregId == x) { Type t = a.type; a = Operand::vreg(T, t); }
                                }
                                c.op = Op::NOP;
                                c.dest = Operand();
                                c.src1 = Operand();
                            }
                        }
                        // a store's copy (%T = copy %v) of a value made just
                        // for it in its block (%v = add %T, 8): made in T
                        for (size_t b : loop) {
                            auto& in = fn.blocks[b].insts;
                            for (size_t i = 0; i < in.size(); i++) {
                                Inst& c = in[i];
                                if (c.op != Op::COPY || !c.dest.isVreg() || c.dest.vregId != T || !c.src1.isVreg()) continue;
                                uint32_t v = c.src1.vregId;
                                if (fn.localSlotVregs.count(v) || fn.memoryVregs.count(v)) continue;
                                long d = -1;
                                for (size_t j = i; j-- > 0; )
                                    if (in[j].dest.isVreg() && in[j].dest.vregId == v && in[j].op != Op::BR_COND) { d = (long)j; break; }
                                if (d < 0) continue;
                                int defsV = 0, usesV = 0;
                                for (const auto& b2 : fn.blocks)
                                    for (const auto& y : b2.insts) {
                                        if (y.dest.isVreg() && y.dest.vregId == v && y.op != Op::BR_COND) defsV++;
                                        for (const Operand* o : {&y.src1, &y.src2}) if (o->isVreg() && o->vregId == v) usesV++;
                                        for (const auto& a : y.args) if (a.isVreg() && a.vregId == v) usesV++;
                                        for (const auto& ph : y.phiIncoming) if (ph.first.isVreg() && ph.first.vregId == v) usesV++;
                                    }
                                if (defsV != 1 || usesV != 1) continue;
                                // T neither read nor written between them
                                bool clean = true;
                                for (size_t j = (size_t)d + 1; j < i && clean; j++) {
                                    const Inst& y = in[j];
                                    if ((y.dest.isVreg() && y.dest.vregId == T) || (y.src1.isVreg() && y.src1.vregId == T) ||
                                        (y.src2.isVreg() && y.src2.vregId == T)) clean = false;
                                    for (const auto& a : y.args) if (a.isVreg() && a.vregId == T) clean = false;
                                }
                                if (!clean) continue;
                                Type t = in[d].dest.type;
                                in[d].dest = Operand::vreg(T, t);
                                c.op = Op::NOP;
                                c.dest = Operand();
                                c.src1 = Operand();
                            }
                        }
                        trace("licm", fn.name, "global " + name + " kept in a temp for the loop (#1128)", loc);
                        did = true;
                        break;
                    }
                }
            if (!did) break;
        }
    }
}



// The IR passes in cc45's order, and the steps after them (#1056: cc45's
// CodegenStage and ln45's link-time inlining run the same)
void runPasses(Module& mod, const PassConfig& cfg) {
    struct Pass { const char* name; void (*run)(Module&); };
    static const Pass passes[] = {
        {"LoopUnrolling",     optimizeLoopUnroll},   // first: its constants feed the others
        // before TypeNarrowing, which then computes on the narrowed bytes
        // a static function's parameters every call passes the same constant for (#823)
        {"ConstArgs",         optimizeConstArgs},
        {"ParamNarrowing",    optimizeParamNarrowing},
        // (__assume's facts, #768: before the passes that narrow)
        {"AssumeFacts",       optimizeAssumeFacts},
        {"StrengthReduction", optimizeStrengthReduction},
        {"AlgebraicSimplify", optimizeAlgebraic},
        {"TypeNarrowing",     optimizeTypeNarrowing},
        {"BranchFolding",     optimizeBranchFold},
        // a variable assigned one constant before any read: the constant (#823)
        {"AlgebraicSimplify", optimizeConstVariables},
        {"CommonSubexprElim", optimizeAddrElemConstIndex},
        {"CommonSubexprElim", optimizeCSE},
        // (after CSE: x / 3 and x % 3 of one x, one divide)
        {"StrengthReduction", optimizeShareDivMod},
        {"LICM",              optimizeLICM},
        // after it: b[x + j], x invariant, as (b + x)[j] (#1338)
        {"AddrElemSplit",     optimizeAddrElemSplit},
        // again: what LICM hoisted out of a loop's unrolled copies, one
        // computation each (AES's AddRoundKey: round * 16 four times, #1345)
        {"CommonSubexprElim", optimizeAddrElemConstIndex},
        {"CommonSubexprElim", optimizeCSE},
        // a global the loop reads and writes, in a temp for it (#1128)
        {"LICM",              optimizeLoopGlobals},
        // after LICM: g[r] hoisted out of an inner loop is reduced in the outer one
        // a byte array filled with a constant: memset (#1244; before
        // LoopStrengthReduction, which would step a pointer through it)
        {"LoopFill",          optimizeLoopFill},
        // a byte array's index stepped by an invariant and tested against a
        // constant: a pointer and its bound (#1244; before
        // LoopStrengthReduction, which steps a pointer but keeps the index
        // for the test)
        {"LoopPointerBound",  optimizeLoopPointerBound},
        {"LoopStrengthReduction", optimizeLoopStrengthReduction},
        // after it: its pointers' invariant indices into their starts (#1272)
        {"LoopIndexFold",     optimizeLoopIndexFold},
        // (after the loop passes, which a callee's loops had with its
        // constants: inlined, the bound is a store into its parameter;
        // #1345)
        {"StaticInline",      optimizeStaticInline},
        // again after it: an inlined callee's loop-invariant loads (and
        // the induction variables they free), its call no longer in the
        // loop (puff2's decode: bits(s, 1) inlined, h->count hoisted, #1345)
        {"LICM",              optimizeLICM},
        {"LoopStrengthReduction", optimizeLoopStrengthReduction},
        // (after it: a callee's loads and stores through its pointer
        // parameter are the caller's, in its loop; #1351)
        {"ScalarPromotion",   optimizeScalarPromotion},
        {"CopyPropagation",   optimizeCopyChains},
        // again: copies merged (a ?: result's definitions are one vreg now),
        // and the copies its narrowing leaves
        {"TypeNarrowing",     optimizeTypeNarrowing},
        // the widths the known and demanded bits allow (#1352)
        {"KnownBits",         optimizeKnownBits},
        {"CopyPropagation",   optimizeCopyChains},
        // a counted loop's counter alone: down to 0 (#1251; after
        // LoopStrengthReduction, which can leave the index only counting)
        {"LoopCountDown",     optimizeLoopCountDown},
        {"AddrElemFusion",    optimizeAddrElemFusion},
        // a loop's "not entered" way with its own copy of the exit, the
        // value stored before the loop known there (#1345)
        {"ExitPeel",          optimizeExitPeel},
        {"CopyPropagation",   optimizeCopyChains},
        // again: constants the passes above made visible (a char divided by
        // a constant: the promoted divisor became a constant only now)
        {"StrengthReduction", optimizeStrengthReduction},
        // and again: a char's x & x is (zext x) & (zext x), the same operand
        // only after TypeNarrowing / CSE
        {"AlgebraicSimplify", optimizeAlgebraic},
        // last: a post-increment after its old value's last use (#1353)
        {"IncrementSink",     optimizeIncrementSink},
    };

    optTrace = cfg.trace;
    unrollMaxBytes = cfg.unrollMaxBytes;
    auto optOn = [&](const char* name) { return cfg.fileOn(name); };
    passEnabled = [&](const Function& fn, const char* name) {
        auto it = fn.optOverrides.find(name);
        if (it != fn.optOverrides.end()) return it->second;
        return cfg.fileOn(name);
    };
    // first: which functions are const / pure (the passes use it)
    if (!cfg.linkTime && optOn("PurityInference") || std::any_of(mod.functions.begin(), mod.functions.end(),
            [](const Function& f) { auto it = f.optOverrides.find("PurityInference");
                                        return it != f.optOverrides.end() && it->second; }))
        inferPurity(mod);
    bool ranAny = false;
    bool boundsMarked = false;
    for (const auto& p : passes) {
        // (after unrolling, which takes the loops it unrolls away; on at every level)
        if (!boundsMarked && p.run != optimizeLoopUnroll) {
            markLoopBounds(mod);
            boundsMarked = true;
        }
        // (at link time the module holds only the functions that took
        // inlined code: a pass that changes a static function by its calls
        // would not see the others)
        if (cfg.linkTime && (std::string(p.name) == "ConstArgs" || std::string(p.name) == "ParamNarrowing")) continue;
        bool any = optOn(p.name);
        for (const auto& fn : mod.functions) {
            auto it = fn.optOverrides.find(p.name);
            if (it != fn.optOverrides.end() && it->second) any = true;
        }
        // (the unroller's -O2 form runs under its own name, #1345)
        if (p.run == optimizeLoopUnroll && !any) {
            any = optOn("LoopUnrollSmall");
            for (const auto& fn : mod.functions) {
                auto it = fn.optOverrides.find("LoopUnrollSmall");
                if (it != fn.optOverrides.end() && it->second) any = true;
            }
        }
        if (!any) continue;
        if (cfg.log) Logger::stream(LogLevel::DEBUG) << p.name << std::endl;
        p.run(mod);
        ranAny = true;
    }
    // What the passes left unused (part of dead-code elimination, always on)
    if (ranAny) { removeDeadLocalStores(mod); removeDeadTemps(mod); }
    // a leaf function's pointer parameters in ZP registers (allocation, always on)
    leafPointerParamsToZp(mod);
    // after it, so *p++ on such a parameter uses its ZP register
    if (optOn("PostIncrementSink") || std::any_of(mod.functions.begin(), mod.functions.end(),
            [](const Function& f) { auto it = f.optOverrides.find("PostIncrementSink");
                                        return it != f.optOverrides.end() && it->second; }))
        optimizePostIncrementSink(mod);
    // what the sinking left unused (the old value of x++ as a statement)
    if (ranAny) removeDeadTemps(mod);
    // a[x + c] as element x of a shifted base (after the passes: CSE does not
    // see the offset), then the add it leaves unused
    if (ranAny && !getenv("CC45_NO_ELEM_OFFSET")) {
        foldElemIndexOffset(mod);
        removeDeadTemps(mod);
    }
    // g.y and a[3] at their addresses (after the passes: they see the add)
    if (ranAny) {
        foldGlobalOffsetAccess(mod);
        // (at the addresses it leaves: stores into other bytes keep a value, #841)
        forwardGlobalStores(mod);
        foldFarOffset(mod);
        foldNegOffset(mod);
        removeDeadTemps(mod);
        orderCommutativeOperands(mod);
        // (last: the IR the code generator sees, #1345)
        optimizeLoadOpSink(mod);
    }
    // last: the blocks __unlikely / __likely say are cold at the end (loop
    // rotation follows in generateAssembly)
    markColdLoopArms(mod);
    optimizeBlockReorder(mod);
    // __assume's instructions (#768): read by the passes above; no code
    for (auto& fn : mod.functions)
        for (auto& b : fn.blocks)
            b.insts.erase(std::remove_if(b.insts.begin(), b.insts.end(), [](const Inst& i) { return i.op == Op::ASSUME; }),
                          b.insts.end());
    passEnabled = nullptr;
    optTrace = nullptr;
}

} // namespace ir
