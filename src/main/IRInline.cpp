// Inlining on the IR (#1056): see IRInline.hpp
#include "IRInline.hpp"
#include <set>

namespace ir {

namespace {

bool fail(std::string* why, const std::string& r) {
    if (why) *why = r;
    return false;
}

template <class F>
void eachOperand(const Inst& in, F f) {
    f(in.dest); f(in.src1); f(in.src2);
    for (const auto& a : in.args) f(a);
    for (const auto& p : in.phiIncoming) f(p.first);
}

// The blocks inlining made (labels in made) joined to the block before them
// when that is the only way in: one block, as IRBuilder's inlining leaves
// the code (a label is where the code generator forgets what its registers hold)
void joinBlocks(Function& fn, const std::set<std::string>& made) {
    for (bool again = true; again;) {
        again = false;
        std::map<std::string, int> refs;
        for (const auto& b : fn.blocks)
            for (const auto& in : b.insts) {
                for (const Operand* o : {&in.dest, &in.src1, &in.src2})
                    if (o->kind == OperandKind::LABEL) refs[o->name]++;
                for (const auto& a : in.args) if (a.kind == OperandKind::LABEL) refs[a.name]++;
                for (const auto& c : in.switchCases) refs[c.second]++;
                for (const auto& ph : in.phiIncoming) refs[ph.second]++;
            }
        for (size_t i = 0; i + 1 < fn.blocks.size(); i++) {
            Block& a = fn.blocks[i];
            Block& b = fn.blocks[i + 1];
            if (!made.count(a.label) && !made.count(b.label)) continue;
            if (fn.addressTakenLabels.count(b.label) || a.cold != b.cold) continue;
            const Inst* last = a.insts.empty() ? nullptr : &a.insts.back();
            bool brToB = last && last->op == Op::BR && last->src1.kind == OperandKind::LABEL && last->src1.name == b.label;
            bool falls = !last || (last->op != Op::BR && last->op != Op::BR_COND && last->op != Op::SWITCH &&
                                   last->op != Op::RET && last->op != Op::RET_VOID && last->op != Op::BR_INDIRECT);
            if (!(brToB && refs[b.label] == 1) && !(falls && refs[b.label] == 0)) continue;
            if (brToB) a.insts.pop_back();
            a.insts.insert(a.insts.end(), std::make_move_iterator(b.insts.begin()), std::make_move_iterator(b.insts.end()));
            fn.blocks.erase(fn.blocks.begin() + i + 1);
            again = true;
            break;
        }
    }
}

}  // namespace

std::string operandSymbol(const std::string& name) {
    size_t k = name.find_first_of("+-", 1);
    return k == std::string::npos ? name : name.substr(0, k);
}

bool crossInlinable(const Module& m, const Function& callee, int maxSize, std::string* why) {
    if (callee.blocks.empty()) return fail(why, "no body");
    if (callee.isVariadic) return fail(why, "variadic");
    if (callee.isInterrupt || callee.isNaked || callee.isRegparm) return fail(why, "interrupt, naked or regparm");
    if (callee.isFar || callee.bank >= 0 || !callee.section.empty()) return fail(why, "far, banked or in a section");
    if (callee.isNested || callee.staticLinkVreg >= 0) return fail(why, "nested function");
    if (callee.noOptimize) return fail(why, "optimize(off)");
    if (callee.retAddrSlot >= 0 || !callee.addressTakenLabels.empty()) return fail(why, "return address or label addresses");
    if (!callee.asmRefs.empty()) return fail(why, "symbols referenced from assembly");
    if (callee.budgetCycles > 0 || callee.budgetBytes > 0 || callee.budgetStack > 0 || callee.budgetZp > 0 ||
        callee.budgetTotal > 0) return fail(why, "its __budget");   // (#773)

    // what only callee's own file can name
    std::set<std::string> local;
    for (const auto& g : m.globals)
        if (g.isStatic || g.addressSpace == 2 || g.bank >= 0 || !g.section.empty() || g.noescape || g.farLabel)
            local.insert(g.name);   // (a far, banked or placed object: reached as its own file reaches it)
    for (const auto& f : m.functions) if (f.isStatic) local.insert(f.name);
    for (const auto& s : m.strings) local.insert(s.label);

    int size = 0;
    for (const auto& b : callee.blocks)
        for (const auto& in : b.insts) {
            switch (in.op) {
                case Op::NOP: continue;
                case Op::MARK:   // (a loop's .loopbound, #773: true of a copy too; a budget's block: kept as it is)
                    if (in.asmText.compare(0, 10, ".loopbound") == 0) continue;
                    return fail(why, std::string("its ") + opName(in.op));
                case Op::ASM_INLINE: case Op::BR_INDIRECT: case Op::ADDR_LABEL: case Op::ADDR_UPLEVEL:
                case Op::GET_FP: case Op::VA_START: case Op::TRAMPOLINE: case Op::PHI:
                case Op::CPU_REG_READ: case Op::CPU_REG_WRITE: case Op::CPU_FLAG_READ: case Op::CPU_FLAG_WRITE:
                    return fail(why, std::string("its ") + opName(in.op));
                default: break;
            }
            size++;
            if ((in.op == Op::CALL || in.op == Op::CALL_VOID) && in.src1.kind == OperandKind::GLOBAL) {
                const std::string& t = in.src1.name;
                if (t == callee.name) return fail(why, "calls itself");
                if (t.find("setjmp") != std::string::npos || t.find("alloca") != std::string::npos)
                    return fail(why, "calls " + t);
            }
            std::string bad;
            eachOperand(in, [&](const Operand& o) {
                switch (o.kind) {
                    case OperandKind::NONE: case OperandKind::VREG: case OperandKind::IMM: case OperandKind::LABEL:
                        break;
                    case OperandKind::GLOBAL:
                        if (local.count(operandSymbol(o.name))) bad = "the file's own " + o.name;
                        break;
                    default: bad = "a frame-relative operand"; break;
                }
            });
            if (!bad.empty()) return fail(why, bad);
        }
    if (size > maxSize) return fail(why, "too large (" + std::to_string(size) + " instructions)");
    return true;
}

int inlineCalls(Function& caller, const std::map<std::string, const Function*>& callees) {
    if (callees.empty() || caller.noOptimize || caller.isNaked) return 0;
    int done = 0;
    int serial = 0;
    std::set<std::string> made;
    std::set<std::string> labels;
    for (const auto& b : caller.blocks) labels.insert(b.label);
    auto fresh = [&](const std::string& base) {
        std::string l;
        do l = "inl" + std::to_string(serial++) + "_" + base; while (labels.count(l));
        labels.insert(l);
        made.insert(l);
        return l;
    };

    for (size_t bi = 0; bi < caller.blocks.size(); bi++) {
        for (size_t ii = 0; ii < caller.blocks[bi].insts.size(); ii++) {
            const Inst call = caller.blocks[bi].insts[ii];
            if ((call.op != Op::CALL && call.op != Op::CALL_VOID) || call.src1.kind != OperandKind::GLOBAL) continue;
            auto ci = callees.find(call.src1.name);
            if (ci == callees.end() || ci->second->name == caller.name) continue;
            const Function& f = *ci->second;
            if (call.args.size() != f.paramTypes.size()) continue;

            // the callee's vregs as the caller's
            std::map<uint32_t, uint32_t> vmap;
            auto mapV = [&](uint32_t v) {
                auto it = vmap.find(v);
                if (it != vmap.end()) return it->second;
                uint32_t n = caller.allocVreg();
                vmap[v] = n;
                return n;
            };
            for (uint32_t v = 0; v < f.nextVreg; v++) mapV(v);
            // a parameter the callee never assigns nor takes the address of
            // is a plain value (a copy of the argument, as IRBuilder's inlining
            // makes it); one it does is a variable (a slot, stored into)
            std::set<uint32_t> paramVar;
            for (const auto& b : f.blocks)
                for (const auto& in : b.insts) {
                    if (in.op == Op::STORE && in.args.empty() && in.src2.isVreg() && in.src2.vregId < f.paramTypes.size())
                        paramVar.insert(in.src2.vregId);
                    if (in.op == Op::ADDR_LOCAL && in.src1.isVreg() && in.src1.vregId < f.paramTypes.size())
                        paramVar.insert(in.src1.vregId);
                    if (in.dest.isVreg() && in.dest.vregId < f.paramTypes.size()) paramVar.insert(in.dest.vregId);
                }
            for (uint32_t v = 0; v < f.paramTypes.size(); v++)
                if (f.memoryVregs.count(v) || f.vregSizes.count(v)) paramVar.insert(v);
            auto has = [](const auto& set, uint32_t v) { return set.count(v) > 0; };
            // a variable whose address the callee takes stays in memory in
            // the caller: a parameter is (in its own function a parameter is
            // in memory anyway, so not in memoryVregs), and inlined it would
            // otherwise be a local the allocator may give a register-pool
            // slot (its address then a base-page byte, its stores dropped;
            // #1095: GCC's pr89195 split one function per file)
            std::set<uint32_t> addrTaken;
            for (const auto& b : f.blocks)
                for (const auto& in : b.insts)
                    if (in.op == Op::ADDR_LOCAL && in.src1.isVreg()) addrTaken.insert(in.src1.vregId);
            for (uint32_t v = 0; v < f.nextVreg; v++) {
                uint32_t n = vmap[v];
                if (auto t = f.vregTypes.find(v); t != f.vregTypes.end()) caller.vregTypes[n] = t->second;
                if (auto s = f.vregSizes.find(v); s != f.vregSizes.end()) caller.vregSizes[n] = s->second;
                if (auto a = f.vregAlign.find(v); a != f.vregAlign.end()) caller.vregAlign[n] = a->second;
                if (v < f.paramTypes.size() ? paramVar.count(v) > 0 : has(f.localSlotVregs, v))
                    caller.localSlotVregs.insert(n);
                if (has(f.memoryVregs, v) || has(addrTaken, v)) caller.memoryVregs.insert(n);
                if (has(f.volatileVregs, v)) caller.volatileVregs.insert(n);
                if (has(f.sretBufVregs, v)) caller.sretBufVregs.insert(n);
                if (has(f.plainPtrVregs, v)) caller.plainPtrVregs.insert(n);
                if (has(f.registerVregs, v)) caller.registerVregs.insert(n);
                // (restrict holds within the callee's own call only: dropped)
            }
            // its variables' names (debug information, -Ralloc), kept apart
            const std::string prefix = f.name + "." + std::to_string(serial) + ".";
            for (const auto& nm : f.localNamesOrder) {
                auto it = f.localNames.find(nm);
                if (it == f.localNames.end()) continue;
                caller.localNames[prefix + nm] = vmap[it->second];
                caller.localNamesOrder.push_back(prefix + nm);
                if (auto d = f.debugTypes.find(nm); d != f.debugTypes.end()) caller.debugTypes[prefix + nm] = d->second;
            }

            const SourceLoc outer = call.callLoc.valid() ? call.callLoc : call.loc;
            std::map<std::string, std::string> lmap;
            for (const auto& b : f.blocks) lmap[b.label] = fresh(b.label);
            const std::string join = fresh("after_" + f.name);
            auto mapOp = [&](Operand& o) {
                if (o.kind == OperandKind::VREG) o.vregId = vmap[o.vregId];
                else if (o.kind == OperandKind::LABEL) {
                    auto it = lmap.find(o.name);
                    if (it != lmap.end()) o.name = it->second;
                }
            };

            // the head: the code before the call, the arguments stored, a branch in
            Block& cur = caller.blocks[bi];
            std::vector<Inst> after(cur.insts.begin() + ii + 1, cur.insts.end());
            cur.insts.resize(ii);
            for (size_t p = 0; p < f.paramTypes.size(); p++) {
                Inst st;
                st.resultType = f.paramTypes[p];
                st.src1 = call.args[p];
                if (paramVar.count((uint32_t)p)) {
                    st.op = Op::STORE;
                    st.src2 = Operand::vreg(vmap[(uint32_t)p], f.paramTypes[p]);
                } else {
                    st.op = Op::COPY;
                    st.dest = Operand::vreg(vmap[(uint32_t)p], f.paramTypes[p]);
                }
                st.loc = call.loc;
                st.callLoc = call.callLoc;
                cur.insts.push_back(st);
            }
            {
                Inst br;
                br.op = Op::BR;
                br.src1 = Operand::label(lmap[f.blocks.front().label]);
                br.loc = call.loc;
                br.callLoc = call.callLoc;
                cur.insts.push_back(br);
            }
            const bool cold = cur.cold;

            std::vector<Block> body;
            for (const auto& b : f.blocks) {
                Block nb;
                nb.label = lmap[b.label];
                nb.cold = b.cold || cold;
                for (Inst in : b.insts) {
                    mapOp(in.dest); mapOp(in.src1); mapOp(in.src2);
                    for (auto& a : in.args) mapOp(a);
                    for (auto& p : in.phiIncoming) { mapOp(p.first); if (lmap.count(p.second)) p.second = lmap[p.second]; }
                    for (auto& c : in.switchCases) if (lmap.count(c.second)) c.second = lmap[c.second];
                    in.callLoc = outer;
                    in.isTailCall = false;   // (the code after the call follows now)
                    if (in.op == Op::RET || in.op == Op::RET_VOID) {
                        if (in.op == Op::RET && call.op == Op::CALL && call.dest.isVreg()) {
                            Inst cp;
                            cp.op = Op::COPY;
                            cp.dest = call.dest;
                            cp.src1 = in.src1;
                            cp.resultType = call.resultType;
                            cp.loc = in.loc;
                            cp.callLoc = outer;
                            nb.insts.push_back(cp);
                        }
                        Inst br;
                        br.op = Op::BR;
                        br.src1 = Operand::label(join);
                        br.loc = in.loc;
                        br.callLoc = outer;
                        nb.insts.push_back(br);
                        continue;
                    }
                    nb.insts.push_back(std::move(in));
                }
                // (a block that falls off the callee's end: to the code after the call)
                if (&b == &f.blocks.back()) {
                    bool ends = !nb.insts.empty() && (nb.insts.back().op == Op::BR || nb.insts.back().op == Op::SWITCH);
                    if (!ends) {
                        Inst br;
                        br.op = Op::BR;
                        br.src1 = Operand::label(join);
                        br.callLoc = outer;
                        nb.insts.push_back(br);
                    }
                }
                body.push_back(std::move(nb));
            }
            Block tail;
            tail.label = join;
            tail.cold = cold;
            tail.insts = std::move(after);

            body.push_back(std::move(tail));
            caller.blocks.insert(caller.blocks.begin() + bi + 1, std::make_move_iterator(body.begin()),
                                 std::make_move_iterator(body.end()));

            // what the caller calls now
            caller.originalCallees.insert(f.originalCallees.begin(), f.originalCallees.end());
            caller.asmRefs.insert(f.asmRefs.begin(), f.asmRefs.end());
            done++;
            // (on with the code after the call: the tail block, past the body
            // just copied in, whose calls are not inlined in turn)
            bi += f.blocks.size() + 1;
            ii = (size_t)-1;   // (the loop's ++ makes it 0)
        }
    }
    if (done) joinBlocks(caller, made);
    return done;
}

}  // namespace ir
