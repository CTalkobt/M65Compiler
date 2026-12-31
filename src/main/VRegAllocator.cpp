#include "VRegAllocator.hpp"
#include <algorithm>
#include <iostream>

// ============================================================================
// Flatten function instructions into linear sequence
// ============================================================================

void VRegAllocator::flatten(const ir::Function& fn) {
    flatInsts_.clear();
    for (int bi = 0; bi < (int)fn.blocks.size(); bi++) {
        for (int ii = 0; ii < (int)fn.blocks[bi].insts.size(); ii++) {
            flatInsts_.push_back({&fn.blocks[bi].insts[ii], bi, ii});
        }
    }
}

// ============================================================================
// Liveness analysis
// ============================================================================

static void recordUse(std::map<uint32_t, VRegAllocator::LiveRange>& map,
                      uint32_t vregId, int instIdx, ir::Type type) {
    auto& lr = map[vregId];
    lr.vregId = vregId;
    lr.type = type;
    if (lr.firstDef < 0) lr.firstDef = instIdx;
    if (lr.firstUse < 0) lr.firstUse = instIdx;
    lr.lastUse = instIdx;
}

static void recordDef(std::map<uint32_t, VRegAllocator::LiveRange>& map,
                      uint32_t vregId, int instIdx, ir::Type type) {
    auto& lr = map[vregId];
    lr.vregId = vregId;
    lr.type = type;
    if (lr.firstDef < 0) lr.firstDef = instIdx;
    if (lr.firstWrite < 0) lr.firstWrite = instIdx;
    if (lr.lastUse < instIdx) lr.lastUse = instIdx;
}

void VRegAllocator::computeLiveRanges(const ir::Function& fn) {
    std::map<uint32_t, LiveRange> map;

    // Parameters are defined at instruction 0 (start of function)
    for (uint32_t i = 0; i < (uint32_t)fn.paramTypes.size(); i++) {
        recordDef(map, i, 0, fn.paramTypes[i]);
    }

    // Local variables are defined from start (stay reserved throughout function)
    for (const auto& [name, vregId] : fn.localNames) {
        ir::Type t = ir::Type::I16;
        if (fn.vregTypes.count(vregId)) {
            t = fn.vregTypes.at(vregId);
        } else if (fn.vregSizes.count(vregId)) {
            int sz = fn.vregSizes.at(vregId);
            if (sz == 1) t = ir::Type::I8;
            else if (sz == 4) t = ir::Type::I32;
        }
        recordDef(map, vregId, 0, t);
    }

    for (int idx = 0; idx < (int)flatInsts_.size(); idx++) {
        const ir::Inst& inst = *flatInsts_[idx].inst;

        // Record uses (src1, src2, args)
        if (inst.src1.isVreg()) recordUse(map, inst.src1.vregId, idx, inst.src1.type);
        if (inst.src2.isVreg()) recordUse(map, inst.src2.vregId, idx, inst.src2.type);
        for (const auto& arg : inst.args) {
            if (arg.isVreg()) recordUse(map, arg.vregId, idx, arg.type);
        }
        for (const auto& phi : inst.phiIncoming) {
            if (phi.first.isVreg()) recordUse(map, phi.first.vregId, idx, phi.first.type);
        }

        // Record definition (dest)
        if (inst.dest.isVreg()) {
            ir::Type t = inst.resultType != ir::Type::VOID ? inst.resultType : ir::Type::I16;
            // Prefer type from vregTypes if available
            if (fn.vregTypes.count(inst.dest.vregId)) t = fn.vregTypes.at(inst.dest.vregId);
            recordDef(map, inst.dest.vregId, idx, t);
        }
    }

    for (const auto& [v, until] : liveUntil_) {
        auto u = map.find(until), it = map.find(v);
        if (u != map.end() && it != map.end() && it->second.lastUse < u->second.firstDef)
            it->second.lastUse = u->second.firstDef;
    }
    for (const auto& [v, with] : liveWith_) {
        auto w = map.find(with), it = map.find(v);
        if (w != map.end() && it != map.end() && it->second.lastUse < w->second.lastUse)
            it->second.lastUse = w->second.lastUse;
    }

    ranges_.clear();
    for (auto& [id, lr] : map) {
        ranges_.push_back(lr);
    }
    // Sort by firstDef for linear scan, then by vregId for deterministic ordering
    std::sort(ranges_.begin(), ranges_.end(),
              [](const LiveRange& a, const LiveRange& b) {
                  if (a.firstDef != b.firstDef) return a.firstDef < b.firstDef;
                  return a.vregId < b.vregId;
              });
}

// ============================================================================
// Loop-aware liveness extension
// ============================================================================

void VRegAllocator::extendLiveRangesAcrossLoops(const ir::Function& fn) {
    // The linear scan computes live ranges as [firstDef, lastUse] over the
    // flattened instruction sequence. This doesn't account for loops: a vreg
    // defined before a loop and used inside the loop body needs to stay live
    // for the entire loop, not just until the first (linear) use.
    //
    // Fix: detect loops via back-edges, compute the flattened index range of
    // each loop, and extend any live range that overlaps the loop to cover
    // the entire loop body.

    if (flatInsts_.empty()) return;

    // Build block → flattened index range mapping
    // blockStart[b] = first flattened index in block b
    // blockEnd[b]   = last flattened index in block b (inclusive)
    std::map<int, int> blockStart, blockEnd;
    for (int i = 0; i < (int)flatInsts_.size(); i++) {
        int bi = flatInsts_[i].blockIdx;
        if (!blockStart.count(bi)) blockStart[bi] = i;
        blockEnd[bi] = i;
    }

    // Build block label → block index mapping
    std::map<std::string, int> labelToBlock;
    for (int bi = 0; bi < (int)fn.blocks.size(); bi++) {
        labelToBlock[fn.blocks[bi].label] = bi;
    }

    // Find back-edges and compute loop ranges.
    // A back-edge is a branch from block B to block H where H <= B in block order.
    // The loop range in flattened indices is [blockStart[H], blockEnd[B]].
    struct LoopRange { int start; int end; };
    std::vector<LoopRange> loops;

    for (int bi = 0; bi < (int)fn.blocks.size(); bi++) {
        for (const auto& inst : fn.blocks[bi].insts) {
            // Collect branch targets
            std::vector<std::string> targets;
            if (inst.op == ir::Op::BR && !inst.src1.name.empty())
                targets.push_back(inst.src1.name);
            if (inst.op == ir::Op::BR_COND) {
                if (!inst.dest.name.empty()) targets.push_back(inst.dest.name);
                if (!inst.src2.name.empty()) targets.push_back(inst.src2.name);
            }
            for (const auto& t : targets) {
                auto it = labelToBlock.find(t);
                if (it != labelToBlock.end() && it->second <= bi) {
                    // Back-edge: bi → it->second. The loop starts at the
                    // first instruction at or after its header: a header
                    // with none (a rotated loop's latch that falls into the
                    // test, #464) starts it at the next block's
                    int hdr = it->second;
                    auto st = blockStart.lower_bound(hdr);
                    if (st != blockStart.end() && st->first <= bi && blockEnd.count(bi)) {
                        loops.push_back({st->second, blockEnd[bi]});
                    }
                }
            }
        }
    }

    if (loops.empty()) return;

    // Extend live ranges: if a vreg was defined BEFORE a loop header and used
    // inside or past the loop, extend lastUse to cover the loop body so it
    // remains live across all iterations. Loop-local temporaries (defined inside
    // the loop and used before loop.end) do not need extension.
    //
    // A vreg first mentioned inside a loop and used past its end is live
    // around the back-edge too: the loop may run on after the definition and
    // leave by another exit, which reaches the use without passing the
    // definition again (#561: n read in a rotated loop's test at its bottom
    // and compared again after the loop, which a break in the body, laid out
    // before the test, also reaches). It is live over the whole loop: its
    // range starts at the loop's. (Until nothing changes: an inner loop's
    // extension may put the start inside an outer loop.)
    bool moved = false;
    for (bool changed = true; changed;) {
        changed = false;
        for (auto& lr : ranges_) {
            for (const auto& loop : loops) {
                if (lr.firstDef < loop.start && lr.lastUse >= loop.start) {
                    if (lr.lastUse < loop.end) {
                        lr.lastUse = loop.end;
                        changed = true;
                    }
                }
                if (lr.firstDef > loop.start && lr.firstDef <= loop.end && lr.lastUse > loop.end) {
                    lr.firstDef = loop.start;
                    changed = moved = true;
                }
                // read in the loop before it is first written there (a
                // rotated loop's test at the bottom loads m_n[k], which the
                // body reuses: the value comes round the back-edge): live
                // over the whole loop, from its start (the bytes between the
                // loop's start and the read were given to another vreg)
                if (lr.firstUse >= loop.start && lr.firstWrite > lr.firstUse && lr.firstWrite <= loop.end) {
                    if (lr.firstDef > loop.start) { lr.firstDef = loop.start; changed = moved = true; }
                    if (lr.lastUse < loop.end) { lr.lastUse = loop.end; changed = true; }
                }
            }
        }
    }
    // (the linear scan takes the ranges in order of their starts)
    if (moved)
        std::stable_sort(ranges_.begin(), ranges_.end(),
                         [](const LiveRange& a, const LiveRange& b) {
                             if (a.firstDef != b.firstDef) return a.firstDef < b.firstDef;
                             return a.vregId < b.vregId;
                         });
}

// ============================================================================
// Location assignment
// ============================================================================

int VRegAllocator::allocZpSlot(ir::Type type) {
    int size = ir::typeSize(type);
    if (size < 2) size = 2;
    // Find consecutive free ZP bytes
    for (int i = 0; i + size <= (int)zpUsed_.size(); i += 2) {
        bool free = true;
        for (int j = 0; j < size; j++) {
            if (zpUsed_[i + j]) { free = false; break; }
        }
        if (free) {
            for (int j = 0; j < size; j++) zpUsed_[i + j] = true;
            return zpStart_ + i;
        }
    }
    return -1; // no ZP available
}

void VRegAllocator::freeZpSlot(int zpAddr, ir::Type type) {
    int size = ir::typeSize(type);
    if (size < 2) size = 2;
    int base = zpAddr - zpStart_;
    for (int j = 0; j < size && base + j < (int)zpUsed_.size(); j++) {
        zpUsed_[base + j] = false;
    }
}

int VRegAllocator::allocFrameSlot(ir::Type type, int overrideSize) {
    int size = (overrideSize > 0) ? overrideSize : ir::typeSize(type);
    if (size < 2) size = 2;

    // Try to reuse a freed frame slot of matching size
    for (auto it = freeFrameSlots_.begin(); it != freeFrameSlots_.end(); ++it) {
        if (it->second == size) {
            int offset = it->first;
            freeFrameSlots_.erase(it);
            return offset;
        }
    }

    int offset = frameSize_;
    frameSize_ += size;
    return offset;
}

void VRegAllocator::freeFrameSlot(int offset, int size) {
    freeFrameSlots_.push_back({offset, size});
}

// Helper: check if two live ranges overlap
static bool liveRangesOverlap(const VRegAllocator::LiveRange& a, const VRegAllocator::LiveRange& b) {
    // Two ranges [a.first, a.last] and [b.first, b.last] overlap if:
    // NOT (a.last < b.first OR b.last < a.first)
    return !(a.lastUse < b.firstDef || b.lastUse < a.firstDef);
}

// Helper: try to find a non-conflicting offset for a vreg in the frame
// by checking if the vreg's live range overlaps with others using that offset
int VRegAllocator::findNonConflictingFrameOffset(const LiveRange& lr, int size,
                                                   const std::vector<LiveRange>& allRanges,
                                                   const std::map<uint32_t, Allocation>& existingAllocs) {
    // Try each possible offset starting from 0
    for (int candidate = 0; candidate < 256; candidate += 2) {  // 2-byte alignment
        bool conflicts = false;

        // Check if any vreg currently allocated to [candidate, candidate+size) overlaps with lr
        for (const auto& [existingVid, alloc] : existingAllocs) {
            if (alloc.loc != IN_FRAME) continue;

            // Check if offset ranges overlap (using the slot's real size)
            int existingSize = 2;
            auto ss = frameSlotSize_.find(existingVid);
            if (ss != frameSlotSize_.end()) existingSize = ss->second;
            else for (const auto& r : allRanges) {
                if (r.vregId == existingVid) {
                    existingSize = ir::typeSize(r.type);
                    if (existingSize < 2) existingSize = 2;
                    break;
                }
            }

            int existingStart = alloc.offset;
            int existingEnd = alloc.offset + existingSize;
            int candidateEnd = candidate + size;

            // Ranges [existingStart, existingEnd) and [candidate, candidateEnd) overlap if:
            if (!(existingEnd <= candidate || candidateEnd <= existingStart)) {
                // Locals, parameters and address-taken vregs live for the whole
                // function (a pointer to them may be used after their last mention)
                if (pinnedFrameVregs_.count(existingVid)) { conflicts = true; break; }
                // Check if the live ranges actually overlap in time
                for (const auto& existingRange : allRanges) {
                    if (existingRange.vregId == existingVid) {
                        if (liveRangesOverlap(lr, existingRange)) {
                            conflicts = true;
                        }
                        break;
                    }
                }
            }

            if (conflicts) break;
        }

        if (!conflicts) {
            return candidate;
        }
    }

    return -1;  // No conflict-free offset found
}

// ============================================================================
// Frame slot sharing (#65)
// ============================================================================

// The named locals of a stack-frame function that are never live at the same
// time share frame bytes: their offsets in a region of the frame (from 0,
// regionSize bytes), the others left out (a slot of their own, as before).
// A local takes part when it is a plain scalar the IR reads and writes only
// as a slot (not a parameter, not volatile, its address never taken, not an
// array or a struct, not in a register or at a fixed base-page address), in a
// function with no inline assembly, computed goto, label address, phi, call
// to setjmp, nested function (its static link: it reaches the frame) or
// access to an enclosing function's frame.
//
// The liveness is over the blocks (the IR is not SSA: a slot is written by
// each store into it), then two locals interfere when both are live, written
// or read at one instruction. Where the code generator reads or writes a
// slot elsewhere than the instruction that names it, the local counts as
// live there too: a temporary made from it (a load the generator leaves out
// and reads the slot at the use, an address folded into its accesses) keeps
// it live up to the temporary's last use; a value stored into it may be
// computed into the slot from the instruction that computes it. When such a
// temporary or value is in another block, the local keeps its own slot.
// Which of the locals cand never live together (#65): clash[x][y] when x
// and y are live, written, read or held at one instruction; own[x] when x's
// value is held where this cannot follow it (it keeps its own bytes). False
// when the function's control flow or its code is beyond the analysis
// (inline assembly, computed gotos, setjmp, a nested function's frame)
bool VRegAllocator::localClashes(const ir::Function& fn, const std::vector<uint32_t>& cand,
                                 std::vector<std::vector<char>>& clash, std::vector<char>& own) {
    for (const auto& blk : fn.blocks)
        for (const auto& in : blk.insts) {
            switch (in.op) {
                case ir::Op::ASM_INLINE: case ir::Op::BR_INDIRECT: case ir::Op::ADDR_LABEL:
                case ir::Op::ADDR_UPLEVEL: case ir::Op::PHI:
                case ir::Op::GET_FP:   // (a nested function's static link: it reaches the frame)
                    return false;
                default: break;
            }
            if ((in.op == ir::Op::CALL || in.op == ir::Op::CALL_VOID) && in.src1.kind == ir::OperandKind::GLOBAL &&
                in.src1.name.find("setjmp") != std::string::npos)
                return false;
        }

    const int n = (int)cand.size();
    std::map<uint32_t, int> index;
    for (int c = 0; c < n; c++) index[cand[c]] = c;
    auto ci = [&](const ir::Operand& o) { if (!o.isVreg()) return -1; auto it = index.find(o.vregId); return it == index.end() ? -1 : it->second; };

    // The blocks and their successors
    const int nb = (int)fn.blocks.size();
    std::map<std::string, int> labelIdx;
    for (int b = 0; b < nb; b++) labelIdx[fn.blocks[b].label] = b;
    std::vector<std::vector<int>> succ(nb);
    for (int b = 0; b < nb; b++) {
        const auto& insts = fn.blocks[b].insts;
        bool unknown = false;
        auto edge = [&](const std::string& l) {
            auto it = labelIdx.find(l);
            if (it == labelIdx.end()) unknown = true;
            else succ[b].push_back(it->second);
        };
        for (const auto& in : insts) {
            if (in.op == ir::Op::BR || in.op == ir::Op::BR_COND || in.op == ir::Op::SWITCH) {
                for (const ir::Operand* o : {&in.dest, &in.src1, &in.src2})
                    if (o->kind == ir::OperandKind::LABEL) edge(o->name);
                for (const auto& a : in.args) if (a.kind == ir::OperandKind::LABEL) edge(a.name);
            }
            for (const auto& c : in.switchCases) edge(c.second);
        }
        if (unknown) return false;
        bool falls = true;
        if (!insts.empty()) {
            ir::Op last = insts.back().op;
            if (last == ir::Op::BR || last == ir::Op::RET || last == ir::Op::RET_VOID || last == ir::Op::SWITCH) falls = false;
        }
        if (falls && b + 1 < nb) succ[b].push_back(b + 1);
    }

    // Each instruction's reads and writes of the candidates (a write of
    // fewer bytes than the local's is a read too: the rest stays)
    struct Acc { std::vector<int> use, def, kill; };
    std::vector<std::vector<Acc>> acc(nb);
    for (int b = 0; b < nb; b++) {
        const auto& insts = fn.blocks[b].insts;
        acc[b].resize(insts.size());
        for (size_t i = 0; i < insts.size(); i++) {
            const auto& in = insts[i];
            Acc& a = acc[b][i];
            auto write = [&](int c, ir::Type t) {
                a.def.push_back(c);
                if (t != ir::Type::VOID && t != ir::Type::I_N && ir::typeSize(t) >= ir::typeSize(fn.vregTypes.at(cand[c])))
                    a.kill.push_back(c);
                else
                    a.use.push_back(c);
            };
            bool storeInto = in.op == ir::Op::STORE && in.args.empty() && ci(in.src2) >= 0;
            if (storeInto) write(ci(in.src2), in.resultType);
            else if (int c = ci(in.src2); c >= 0) a.use.push_back(c);
            if (int c = ci(in.src1); c >= 0) a.use.push_back(c);
            for (const auto& o : in.args) if (int c = ci(o); c >= 0) a.use.push_back(c);
            if (int c = ci(in.dest); c >= 0) write(c, in.resultType);
        }
    }

    // Where a local is held beyond the instructions naming it (in the same
    // block): extra[b][i] lists the locals held at instruction i
    own.assign(n, 0);
    std::vector<std::vector<std::vector<int>>> extra(nb);
    for (int b = 0; b < nb; b++) {
        const auto& insts = fn.blocks[b].insts;
        extra[b].resize(insts.size());
        // the uses of each temporary in this block, and whether it is used in another
        std::map<uint32_t, int> lastUse;
        std::map<uint32_t, int> defAt;
        for (size_t i = 0; i < insts.size(); i++) {
            const auto& in = insts[i];
            auto note = [&](const ir::Operand& o) { if (o.isVreg() && ci(o) < 0) lastUse[o.vregId] = (int)i; };
            note(in.src1); note(in.src2);
            for (const auto& o : in.args) note(o);
            for (const auto& p : in.phiIncoming) note(p.first);
            if (in.dest.isVreg() && ci(in.dest) < 0) defAt[in.dest.vregId] = (int)i;
        }
        auto usedElsewhere = [&](uint32_t t) {
            for (int ob = 0; ob < nb; ob++) {
                if (ob == b) continue;
                for (const auto& in : fn.blocks[ob].insts) {
                    for (const ir::Operand* o : {&in.dest, &in.src1, &in.src2}) if (o->isVreg() && o->vregId == t) return true;
                    for (const auto& o : in.args) if (o.isVreg() && o.vregId == t) return true;
                }
            }
            return false;
        };
        for (size_t i = 0; i < insts.size(); i++) {
            const auto& in = insts[i];
            // a temporary made from a local (and what is made from it, in turn)
            std::vector<int> from;
            for (int c : acc[b][i].use) from.push_back(c);
            if (in.dest.isVreg() && ci(in.dest) < 0 && !from.empty()) {
                std::set<uint32_t> derived{in.dest.vregId};
                int until = (int)i;
                bool lost = false;
                for (size_t k = i + 1; k < insts.size() && !lost; k++) {
                    const auto& nx = insts[k];
                    bool reads = false;
                    for (const ir::Operand* o : {&nx.src1, &nx.src2}) if (o->isVreg() && derived.count(o->vregId)) reads = true;
                    for (const auto& o : nx.args) if (o.isVreg() && derived.count(o.vregId)) reads = true;
                    if (!reads) continue;
                    until = (int)k;
                    if (nx.dest.isVreg() && ci(nx.dest) < 0) derived.insert(nx.dest.vregId);
                }
                for (uint32_t t : derived) if (usedElsewhere(t)) lost = true;
                for (uint32_t t : derived) if (lastUse.count(t)) until = std::max(until, lastUse[t]);
                for (int c : from) {
                    if (lost) own[c] = 1;
                    else for (int k = (int)i + 1; k <= until; k++) extra[b][k].push_back(c);
                }
            }
            // a value stored into a local: computed into it from its definition on
            if (in.op == ir::Op::STORE && in.args.empty() && ci(in.src2) >= 0 && in.src1.isVreg() && ci(in.src1) < 0) {
                int c = ci(in.src2);
                int j = -1;
                for (int k = (int)i - 1; k >= 0; k--)
                    if (insts[k].dest.isVreg() && insts[k].dest.vregId == in.src1.vregId) { j = k; break; }
                if (j < 0) own[c] = 1;
                else for (int k = j; k < (int)i; k++) extra[b][k].push_back(c);
            }
        }
    }

    // Liveness over the blocks
    std::vector<std::vector<char>> liveIn(nb, std::vector<char>(n, 0)), liveOut(nb, std::vector<char>(n, 0));
    for (bool changed = true; changed;) {
        changed = false;
        for (int b = nb - 1; b >= 0; b--) {
            std::vector<char> o(n, 0);
            for (int s : succ[b]) for (int c = 0; c < n; c++) o[c] |= liveIn[s][c];
            std::vector<char> l = o;
            for (int i = (int)acc[b].size() - 1; i >= 0; i--) {
                for (int c : acc[b][i].kill) l[c] = 0;
                for (int c : acc[b][i].use) l[c] = 1;
            }
            if (o != liveOut[b] || l != liveIn[b]) { liveOut[b] = o; liveIn[b] = l; changed = true; }
        }
    }

    // Interference: live, written, read or held at one instruction (and
    // live together at the entry)
    clash.assign(n, std::vector<char>(n, 0));
    auto together = [&](const std::vector<int>& s) {
        for (size_t x = 0; x < s.size(); x++)
            for (size_t y = x + 1; y < s.size(); y++)
                if (s[x] != s[y]) clash[s[x]][s[y]] = clash[s[y]][s[x]] = 1;
    };
    {
        std::vector<int> s;
        for (int c = 0; c < n; c++) if (nb > 0 && liveIn[0][c]) s.push_back(c);
        together(s);
    }
    for (int b = 0; b < nb; b++) {
        std::vector<char> l = liveOut[b];
        for (int i = (int)acc[b].size() - 1; i >= 0; i--) {
            const Acc& a = acc[b][i];
            std::vector<int> s;
            for (int c = 0; c < n; c++) if (l[c]) s.push_back(c);
            s.insert(s.end(), a.def.begin(), a.def.end());
            s.insert(s.end(), a.use.begin(), a.use.end());
            s.insert(s.end(), extra[b][i].begin(), extra[b][i].end());
            together(s);
            for (int c : a.kill) l[c] = 0;
            for (int c : a.use) l[c] = 1;
        }
    }

    return true;
}

// First fit, largest first (then in candidate order): each one's offset in
// the shared region (-1: own[c], placed by the caller), regionSize its end
std::vector<int> VRegAllocator::firstFit(const std::vector<int>& sizes, const std::vector<std::vector<char>>& clash,
                                         const std::vector<char>& own, int& regionSize) {
    const int n = (int)sizes.size();
    std::vector<int> at(n, -1);
    regionSize = 0;
    std::vector<int> order;
    for (int c = 0; c < n; c++) if (!own[c]) order.push_back(c);
    if (order.size() < 2) return at;
    std::stable_sort(order.begin(), order.end(), [&](int x, int y) { return sizes[x] > sizes[y]; });
    for (int c : order) {
        int sz = sizes[c];
        for (int o = 0;; o++) {
            bool ok = true;
            for (int d : order) {
                if (at[d] < 0 || !clash[c][d]) continue;
                if (o < at[d] + sizes[d] && at[d] < o + sz) { ok = false; break; }
            }
            if (ok) { at[c] = o; break; }
        }
        regionSize = std::max(regionSize, at[c] + sz);
    }
    return at;
}

std::map<uint32_t, int> VRegAllocator::colorFrameLocals(const ir::Function& fn, uint32_t paramCount, int& regionSize) {
    regionSize = 0;
    std::map<uint32_t, int> out;
    // The candidates, in declaration order. A long or a float is a memory
    // vreg of its size (wider than 2 bytes): one whose address is never
    // taken (no addr_local of it) is a scalar as the others
    std::set<uint32_t> addrTaken;
    for (const auto& blk : fn.blocks)
        for (const auto& in : blk.insts)
            if (in.op == ir::Op::ADDR_LOCAL && in.src1.isVreg()) addrTaken.insert(in.src1.vregId);
    auto wideScalar = [&](uint32_t v) {
        auto t = fn.vregTypes.find(v);
        if (t == fn.vregTypes.end() || (t->second != ir::Type::I32 && t->second != ir::Type::F32)) return false;
        auto z = fn.vregSizes.find(v);
        return z != fn.vregSizes.end() && z->second == ir::typeSize(t->second) && !addrTaken.count(v);
    };
    std::vector<uint32_t> cand;
    std::map<uint32_t, int> index;
    std::set<uint32_t> joined;   // (a byte join keeps a vreg live to its root's definition)
    for (const auto& [v, root] : liveUntil_) { joined.insert(v); joined.insert(root); }
    for (const auto& name : fn.localNamesOrder) {
        auto it = fn.localNames.find(name);
        if (it == fn.localNames.end()) continue;
        uint32_t v = it->second;
        if (v < paramCount || index.count(v) || !fn.localSlotVregs.count(v) ||
            ((fn.memoryVregs.count(v) || fn.vregSizes.count(v)) && !wideScalar(v)) ||
            fn.volatileVregs.count(v) || registerVregs_.count(v) ||
            fixedZpVregs_.count(v) || joined.count(v) || !fn.vregTypes.count(v))
            continue;
        index[v] = (int)cand.size();
        cand.push_back(v);
    }
    if (cand.size() < 2) return out;
    const int n = (int)cand.size();

    auto sizeOf = [&](uint32_t v) { int s = ir::typeSize(fn.vregTypes.at(v)); return s < 2 ? 2 : s; };
    std::vector<std::vector<char>> clash;
    std::vector<char> own;
    if (!localClashes(fn, cand, clash, own)) return out;
    std::vector<int> sizes;
    for (uint32_t v : cand) sizes.push_back(sizeOf(v));
    std::vector<int> at = firstFit(sizes, clash, own, regionSize);
    for (int c = 0; c < n; c++) if (at[c] >= 0) out[cand[c]] = at[c];
    return out;
}

void VRegAllocator::assignLocations(const ir::Function& fn) {
    allocs_.clear();
    frameShared_.clear();
    frameSize_ = 0;
    freeFrameSlots_.clear();

    // Initialize ZP pool
    int zpPoolBytes = zpSlots_ * 2;
    zpUsed_.assign(zpPoolBytes, false);

    // Initialize A:X tracking
    axState_.assign(flatInsts_.size() + 1, -1);

    // Identify call instruction indices (A:X is clobbered after calls)
    std::set<int> callIndices;
    std::set<int> zpCallIndices;   // ZP convention: the arguments go straight to $10-$2F
    for (int idx = 0; idx < (int)flatInsts_.size(); idx++) {
        ir::Op op = flatInsts_[idx].inst->op;
        if (op == ir::Op::CALL || op == ir::Op::CALL_VOID || op == ir::Op::CALL_INDIRECT) {
            callIndices.insert(idx);
            // (a stack-convention call stages its arguments in the parameter
            // block: safe when they fit in its 32 bytes)
            int argBytes = 0;
            for (const auto& a : flatInsts_[idx].inst->args) argBytes += std::max(2, (int)ir::typeSize(a.type));
            if (flatInsts_[idx].inst->callConv == ir::CallConv::ZP || argBytes <= 32) zpCallIndices.insert(idx);
        }
    }

    // Track active ZP allocations for freeing
    // Map vregId → zpAddr for ZP-allocated vRegs
    std::map<uint32_t, int> zpAllocMap;

    // Track active frame allocations for reuse
    // Map vregId → {frameOffset, slotSize}
    struct FrameSlotInfo { int offset; int size; };
    std::map<uint32_t, FrameSlotInfo> frameAllocMap;

    uint32_t paramCount = (uint32_t)fn.paramTypes.size();
    int axOccupiedUntil = -1; // instruction index until which A:X is occupied

    // Build a set of "local variable" vRegs — these have long implicit lifetimes
    // and should NOT be reused (they may be accessed via inline asm or address-of)
    std::set<uint32_t> localVarVregs;
    for (const auto& [name, vid] : fn.localNames) localVarVregs.insert(vid);
    for (uint32_t i = 0; i < paramCount; i++) localVarVregs.insert(i);

    // PHASE 1: Pre-allocate frame slots for non-register local variables
    // This prevents temporaries from using frame slots that should belong to locals
    // Process locals in declaration order first (parameters, then locals from localNamesOrder)
    std::vector<uint32_t> localVidOrder;
    for (uint32_t i = 0; i < paramCount; i++) {
        localVidOrder.push_back(i);
    }
    for (const auto& name : fn.localNamesOrder) {
        auto it = fn.localNames.find(name);
        if (it != fn.localNames.end()) {
            localVidOrder.push_back(it->second);
        }
    }

    // Sort non-array locals before array locals to pack small objects first
    // This prevents temporaries from being allocated between small and large locals
    std::stable_sort(localVidOrder.begin() + paramCount, localVidOrder.end(),
        [&fn](uint32_t a, uint32_t b) {
            bool aIsArray = fn.vregSizes.count(a) > 0;
            bool bIsArray = fn.vregSizes.count(b) > 0;
            if (aIsArray != bIsArray) return !aIsArray;  // non-arrays before arrays
            if (aIsArray && bIsArray) {
                // Both arrays: sort by size, smaller first
                int aSize = fn.vregSizes.at(a);
                int bSize = fn.vregSizes.at(b);
                return aSize < bSize;
            }
            return false;  // maintain original order for non-arrays
        });

    // (the locals never live together: one region of the frame, #65)
    int sharedRegion = 0;
    std::map<uint32_t, int> sharedAt;
    if (frameSharing_) sharedAt = colorFrameLocals(fn, paramCount, sharedRegion);
    bool sharedPlaced = false;

    for (uint32_t vid : localVidOrder) {
        if (sharedAt.count(vid)) {
            if (!sharedPlaced) {
                int base = frameSize_;
                for (const auto& [v, off] : sharedAt) {
                    ir::Type t = fn.vregTypes.at(v);
                    int sz = ir::typeSize(t) < 2 ? 2 : ir::typeSize(t);
                    allocs_[v] = {VRegAllocator::IN_FRAME, base + off, t};
                    frameShared_[v] = base + off;
                    frameAllocMap[v] = {base + off, sz};
                    frameSlotSize_[v] = sz;
                    pinnedFrameVregs_.insert(v);
                }
                frameSize_ = base + sharedRegion;
                sharedPlaced = true;
            }
            continue;
        }
        // (a name declared twice, as an inlined copy of the function's own
        // body declares it again, is listed twice: one slot, not a second
        // one with the first left unused; #639)
        if (allocs_.count(vid)) continue;
        if (registerVregs_.count(vid)) continue;        // Skip register vars (handle in phase 2)
        auto fz = fixedZpVregs_.find(vid);
        if (fz != fixedZpVregs_.end()) {                // at a fixed ZP address (no frame slot)
            allocs_[vid] = {IN_ZP, fz->second, fn.vregTypes.count(vid) ? fn.vregTypes.at(vid) : fn.paramTypes[vid]};
            continue;
        }

        // Find this vreg's live range to get type info
        auto it = std::find_if(ranges_.begin(), ranges_.end(),
            [vid](const LiveRange& lr) { return lr.vregId == vid; });

        // Determine type: prefer explicit type info, fall back to live range type
        ir::Type vtype = ir::Type::I16;  // default
        if (fn.vregTypes.count(vid)) {
            vtype = fn.vregTypes.at(vid);
        } else if (it != ranges_.end()) {
            vtype = it->type;
        }

        // Allocate frame slot for this local variable
        int fsize = ir::typeSize(vtype);
        if (fsize < 2) fsize = 2;
        if (fn.vregSizes.count(vid)) {
            fsize = fn.vregSizes.at(vid);
        }

        int foff = allocFrameSlot(vtype, fsize);
        allocs_[vid] = {VRegAllocator::IN_FRAME, foff, vtype};
        frameAllocMap[vid] = {foff, fsize};
        frameSlotSize_[vid] = fsize < 2 ? 2 : fsize;
        pinnedFrameVregs_.insert(vid);
    }

    // PHASE 2: Allocate temporaries and register variables
    // Track frame offsets currently in use for smart coalescing
    std::map<int, uint32_t> offsetToVregId;  // offset → vreg currently using it

    for (auto& lr : ranges_) {
        // Skip if already allocated in phase 1
        if (allocs_.count(lr.vregId)) continue;

        // Skip non-register locals — they were pre-allocated in phase 1
        if (localVarVregs.count(lr.vregId) && !registerVregs_.count(lr.vregId)) {
            continue;  // Skip non-register locals
        }

        int span = lr.lastUse - lr.firstDef;

        // Expire ZP and frame slots for temporaries whose live ranges have ended.
        // Only expire non-local-variable vRegs (temporaries are safe to reuse).
        {
            std::vector<uint32_t> expired;
            for (auto& [vid, zpAddr] : zpAllocMap) {
                if (localVarVregs.count(vid)) continue;
                for (auto& r : ranges_) {
                    if (r.vregId == vid && r.lastUse < lr.firstDef) {
                        expired.push_back(vid);
                        freeZpSlot(zpAddr, allocs_[vid].type);
                        break;
                    }
                }
            }
            for (auto vid : expired) zpAllocMap.erase(vid);
        }
        // Expire frame slots and clean offsetToVregId mapping
        {
            std::vector<uint32_t> expired;
            for (auto& [vid, fsi] : frameAllocMap) {
                // (an array or a variable whose address is taken keeps its
                // slot to the end: a pointer to it may be used long after its
                // last mention. Such a vreg outside localNames -- a name
                // declared again in an inner scope, or by an inlined copy of
                // the function's own body -- lost it to the next one of its
                // size; #664)
                if (localVarVregs.count(vid) || pinnedFrameVregs_.count(vid)) continue;
                for (auto& r : ranges_) {
                    if (r.vregId == vid && r.lastUse < lr.firstDef) {
                        expired.push_back(vid);
                        freeFrameSlot(fsi.offset, fsi.size);
                        // Remove offset mapping
                        for (int off = fsi.offset; off < fsi.offset + fsi.size; off++) {
                            offsetToVregId.erase(off);
                        }
                        break;
                    }
                }
            }
            for (auto vid : expired) frameAllocMap.erase(vid);
        }

        // Check if any call occurs within the live range. A value whose last
        // use is a call is one of its arguments, stored into $10-$2F (ZP
        // convention) or staged there (stack convention) before the JSR: it
        // does not cross it. Not when a stack-convention call's arguments
        // take more than 32 bytes: the staging runs into the register pool.
        // (A range that starts at a call crosses it too, unless the call
        // defines the value: a value live around a loop's back edge starts
        // at the loop's first instruction, which can be a call; #1095: a
        // pointer kept in the pool over jsr _at in test_vt100's row_is,
        // split one function per file)
        bool crossesCall = false;
        for (int ci : callIndices) {
            bool startsHere = ci == lr.firstDef && !(flatInsts_[ci].inst->dest.isVreg() &&
                                                     flatInsts_[ci].inst->dest.vregId == lr.vregId);
            if ((ci > lr.firstDef || startsHere) && (ci < lr.lastUse || (ci == lr.lastUse && !zpCallIndices.count(ci)))) {
                crossesCall = true;
                break;
            }
        }

        // Parameters always go to ZP or frame (they arrive on stack, not in AX)
        bool isParam = (lr.vregId < paramCount);

        // Array vRegs must go to frame (too large for ZP)
        bool isArray = fn.vregSizes.count(lr.vregId) > 0;
        bool isMemory = fn.memoryVregs.count(lr.vregId) > 0;
        if (isArray || isMemory) {
            int size = fn.vregSizes.count(lr.vregId) ? fn.vregSizes.at(lr.vregId) : ir::typeSize(lr.type);
            int foff = allocFrameSlot(lr.type, size);
            allocs_[lr.vregId] = {IN_FRAME, foff, lr.type};
            int fsize = size < 2 ? 2 : size;
            frameSlotSize_[lr.vregId] = fsize;
            pinnedFrameVregs_.insert(lr.vregId);
            frameAllocMap[lr.vregId] = {foff, fsize};
            if (foff + fsize > frameSize_) frameSize_ = foff + fsize;  // reused offsets may lie past the end
            // Mark offsets as occupied
            for (int i = 0; i < fsize; i++) {
                offsetToVregId[foff + i] = lr.vregId;
            }
            continue;
        }

        // Phase 86: Vreg Retention Optimization
        // Re-enable IN_AX allocation for short-lived temporaries to avoid redundant store/load cycles
        // This eliminates the pattern:  shift → store ZP → load ZP → store param
        // Instead generates:            shift (keeps result in A:X) → store param
        // Note: ldax.fp is only used in specific contexts; for short-lived vregs defined by
        // arithmetic ops (shifts, adds, etc.), A:X stays valid until use.
        // IN_AX disabled: intervening CONSTs clobber AX but loadVreg's static
        // isInAX() check doesn't detect this, causing stale operand values (#272).
        // Vregs go to ZP or frame instead. May increase frame size for large functions.
        bool canUseAX = false;

        // a temporary at a fixed ZP address (a call's argument computed in
        // its parameter slot: IRCodeGen::findArgTargets): no pool slot
        if (fixedZpVregs_.count(lr.vregId) && !localVarVregs.count(lr.vregId)) {
            allocs_[lr.vregId] = {IN_ZP, fixedZpVregs_.at(lr.vregId), lr.type};
            continue;
        }
        // a temporary stored into a local in the pool, its one use: on the
        // local's bytes (#1242), if the local got some
        if (auto hs = homeShareVregs_.find(lr.vregId);
            hs != homeShareVregs_.end() && !localVarVregs.count(lr.vregId) && !crossesCall) {
            auto la = allocs_.find(hs->second);
            if (la != allocs_.end() && la->second.loc == IN_ZP &&
                ir::typeSize(la->second.type) == ir::typeSize(lr.type)) {
                allocs_[lr.vregId] = {IN_ZP, la->second.offset, lr.type};
                continue;
            }
        }

        // Bug #179 fix: Locals (including parameters) MUST go to FRAME, never ZP.
        // They may be accessed by linked functions that expect frame offsets,
        // and reusing ZP across different locals causes address mismatches.
        // EXCEPTION: Register variables (register keyword) are explicitly marked for ZP
        bool isLocal = localVarVregs.count(lr.vregId) > 0;
        bool isRegisterVar = registerVregs_.count(lr.vregId) > 0;
        bool isRegisterX = registerXVregs_.count(lr.vregId) > 0;
        bool isRegisterY = registerYVregs_.count(lr.vregId) > 0;
        bool isRegisterZ = registerZVregs_.count(lr.vregId) > 0;

        // Keep short-lived temporaries in A:X to avoid ZP allocation for compound assignments
        // span <= 2 means: defined in one instruction, used in next 1-2 instructions
        // Must not overlap with a prior IN_AX vreg's live range (axOccupiedUntil check)
        if (canUseAX && span <= 2 && !isLocal && !crossesCall &&
            lr.firstDef >= axOccupiedUntil) {
            // Short-lived temporary: keep in A:X (only for non-locals that don't cross calls)
            allocs_[lr.vregId] = {IN_AX, 0, lr.type};
            axOccupiedUntil = lr.lastUse;
            for (int i = lr.firstDef; i <= lr.lastUse && i < (int)axState_.size(); i++) {
                axState_[i] = (int)lr.vregId;
            }
        } else if (isRegisterX) {
            // X-register allocation for loop counters (Phase C5.1)
            // Enables INX/DEX optimization for loop increment operations
            allocs_[lr.vregId] = {IN_X, 0, lr.type};
            // Note: X register usage not tracked in axState_ since it's separate from A:X
        } else if (isRegisterY) {
            // Y-register allocation for nested loop counters (Phase C5.1)
            // Enables INY/DEY optimization for nested loop increments
            allocs_[lr.vregId] = {IN_Y, 0, lr.type};
        } else if (isRegisterZ) {
            // Z-register allocation for deeply nested loop counters (Phase C5.1)
            // 45GS02 extension: enables INZ/DEZ optimization for 3+ level nesting
            allocs_[lr.vregId] = {IN_Z, 0, lr.type};
        } else if (!crossesCall && (!isLocal || isRegisterVar)) {
            // Try ZP for:
            // - medium-lived non-local vRegs that don't cross calls, OR
            // - register variables (even if they're locals, register keyword overrides frame allocation)
            // x +/- c where x is not used after: the result in x's bytes
            // (#350: p + 256 is inc p+1). Its slot passes to the result.
            if (!isLocal && !isParam) {
                const ir::Inst* d = lr.firstDef >= 0 && lr.firstDef < (int)flatInsts_.size()
                                    ? flatInsts_[lr.firstDef].inst : nullptr;
                if (d && d->dest.isVreg() && d->dest.vregId == lr.vregId &&
                    (d->op == ir::Op::ADD || d->op == ir::Op::SUB) && d->src2.isImm() && d->src1.isVreg() &&
                    d->src1.vregId != lr.vregId && !noInplace) {
                    uint32_t v = d->src1.vregId;
                    auto va = allocs_.find(v);
                    auto vr = std::find_if(ranges_.begin(), ranges_.end(),
                                           [v](const LiveRange& r) { return r.vregId == v; });
                    auto zm = zpAllocMap.find(v);
                    if (va != allocs_.end() && va->second.loc == IN_ZP && zm != zpAllocMap.end() &&
                        ir::typeSize(va->second.type) == ir::typeSize(lr.type) && vr != ranges_.end() &&
                        vr->lastUse == lr.firstDef && v >= paramCount && !fixedZpVregs_.count(v) &&
                        (!localVarVregs.count(v) || registerVregs_.count(v))) {
                        allocs_[lr.vregId] = {IN_ZP, va->second.offset, lr.type};
                        zpAllocMap.erase(zm);
                        zpAllocMap[lr.vregId] = va->second.offset;
                        continue;
                    }
                }
            }
            // d = copy s with s a temporary in the pool: d on s's bytes, when
            // every definition of d is a copy of s and no definition of s is
            // in d's live range (wherever d is live the bytes hold both: no
            // copy, #1353). The bytes stay taken until the later of the two
            // ends.
            if (!isLocal && !isParam && !noCoalesce) {
                const ir::Inst* d = lr.firstDef >= 0 && lr.firstDef < (int)flatInsts_.size()
                                    ? flatInsts_[lr.firstDef].inst : nullptr;
                if (d && d->op == ir::Op::COPY && d->dest.isVreg() && d->dest.vregId == lr.vregId &&
                    d->src1.isVreg() && d->src1.vregId != lr.vregId) {
                    uint32_t v = d->src1.vregId;
                    auto va = allocs_.find(v);
                    // the bytes' owner (s, or what s shares them with: a chain)
                    auto zm = zpAllocMap.end();
                    if (va != allocs_.end() && va->second.loc == IN_ZP) {
                        zm = zpAllocMap.find(v);
                        if (zm == zpAllocMap.end())
                            for (auto it = zpAllocMap.begin(); it != zpAllocMap.end(); ++it)
                                if (it->second == va->second.offset &&
                                    ir::typeSize(allocs_[it->first].type) == ir::typeSize(va->second.type)) {
                                    zm = it; break;
                                }
                    }
                    // s a parameter in the ZP parameter block ($10-$2F, kept to the
                    // end): d on it when no call is in d's live range (a call
                    // stages its arguments there)
                    bool paramBlock = va != allocs_.end() && va->second.loc == IN_ZP && v < paramCount &&
                                      fixedZpVregs_.count(v) && fixedZpVregs_.at(v) == va->second.offset;
                    if (paramBlock)
                        for (int ci : callIndices)
                            if (ci >= lr.firstDef && ci <= lr.lastUse) { paramBlock = false; break; }
                    const char* why = va == allocs_.end() ? "s unplaced"
                                    : va->second.loc != IN_ZP ? "s not in the pool"
                                    : paramBlock ? (ir::typeSize(va->second.type) != ir::typeSize(lr.type) ||
                                                    lr.type == ir::Type::F32 ? "sizes"
                                                    : (fixedZpVregs_.count(lr.vregId) || homeShareVregs_.count(lr.vregId))
                                                    ? "fixed / home" : nullptr)
                                    : zm == zpAllocMap.end() ? "s's bytes not its own"
                                    : ir::typeSize(va->second.type) != ir::typeSize(lr.type) ? "sizes"
                                    : (lr.type == ir::Type::F32 || va->second.type == ir::Type::F32) ? "a float"
                                    : v < paramCount ? "s a parameter"
                                    : localVarVregs.count(v) ? "s a local"
                                    : (fixedZpVregs_.count(v) || fixedZpVregs_.count(lr.vregId) ||
                                       homeShareVregs_.count(lr.vregId) || homeShareVregs_.count(v)) ? "fixed / home"
                                    : nullptr;
                    bool ok = !why;
                    // every vreg placed on any of these bytes: none may write them
                    // while d is live (s at d's last use as below excepted)
                    std::set<uint32_t> sharers;
                    if (ok) {
                        int lo = va->second.offset, hi = lo + ir::typeSize(lr.type);
                        for (const auto& [w, a] : allocs_)
                            if (a.loc == IN_ZP && w != lr.vregId && a.offset < hi &&
                                a.offset + std::max(1, (int)ir::typeSize(a.type)) > lo)
                                sharers.insert(w);
                    }
                    for (int i = 0; ok && i < (int)flatInsts_.size(); i++) {
                        const ir::Inst* in = flatInsts_[i].inst;
                        if (!in->dest.isVreg()) continue;
                        if (in->dest.vregId != v && sharers.count(in->dest.vregId) &&
                            i >= lr.firstDef && i <= lr.lastUse)
                            ok = false, why = "the bytes written while d is live";
                        if (in->dest.vregId == lr.vregId &&
                            !(in->op == ir::Op::COPY && in->src1.isVreg() && in->src1.vregId == v))
                            ok = false, why = "d defined otherwise";
                        // (s's definition at d's last use, as x +/- c of d: read before
                        // written, as the in-place rule above has it)
                        if (in->dest.vregId == v && i >= lr.firstDef && i <= lr.lastUse &&
                            !(i == lr.lastUse && (in->op == ir::Op::ADD || in->op == ir::Op::SUB) &&
                              in->src1.isVreg() && in->src1.vregId == lr.vregId && in->src2.isImm() &&
                              !noInplace))
                            ok = false, why = "s redefined while d is live";
                    }
                    if (ok) {
                        auto vr = std::find_if(ranges_.begin(), ranges_.end(),
                                               [v](const LiveRange& r) { return r.vregId == v; });
                        allocs_[lr.vregId] = {IN_ZP, va->second.offset, lr.type};
                        if (paramBlock) continue;   // (the parameter's bytes are its to the end)
                        auto orr = std::find_if(ranges_.begin(), ranges_.end(),
                                                [o = zm->first](const LiveRange& r) { return r.vregId == o; });
                        (void)vr;
                        if (orr != ranges_.end() && orr->lastUse < lr.lastUse) {
                            int off = zm->second;
                            zpAllocMap.erase(zm);
                            zpAllocMap[lr.vregId] = off;
                        }
                        continue;
                    }
                }
            }
            int zpAddr = allocZpSlot(lr.type);
            if (zpAddr >= 0) {
                allocs_[lr.vregId] = {IN_ZP, zpAddr, lr.type};
                zpAllocMap[lr.vregId] = zpAddr;
            } else {
                // ZP pool exhausted, fall back to FRAME with smart coalescing
                int fsize = ir::typeSize(lr.type); if (fsize < 2) fsize = 2;
                int foff = findNonConflictingFrameOffset(lr, fsize, ranges_, allocs_);
                if (foff < 0) {
                    foff = allocFrameSlot(lr.type);
                }
                // Mark offsets as occupied
                for (int i = 0; i < fsize; i++) {
                    offsetToVregId[foff + i] = lr.vregId;
                }
                allocs_[lr.vregId] = {IN_FRAME, foff, lr.type};
                frameAllocMap[lr.vregId] = {foff, fsize};
                if (foff + fsize > frameSize_) frameSize_ = foff + fsize;  // reused offsets may lie past the end
            }
        } else {
            // Either: crosses a call (ZP is clobbered), or is a local (must use frame)
            // In both cases, locals and call-crossing vRegs go to FRAME
            int fsize = ir::typeSize(lr.type); if (fsize < 2) fsize = 2;

            // Smart frame allocation with conflict-aware coalescing:
            // Try to find an offset that doesn't conflict with active live ranges
            int foff = findNonConflictingFrameOffset(lr, fsize, ranges_, allocs_);

            if (foff < 0) {
                // No conflict-free slot found, allocate new space
                foff = allocFrameSlot(lr.type);
            }

            // Mark all bytes of this offset as occupied by this vreg
            for (int i = 0; i < fsize; i++) {
                offsetToVregId[foff + i] = lr.vregId;
            }

            allocs_[lr.vregId] = {IN_FRAME, foff, lr.type};
            frameAllocMap[lr.vregId] = {foff, fsize};
            if (foff + fsize > frameSize_) frameSize_ = foff + fsize;  // reused offsets may lie past the end
        }
    }

    // Free ZP slots after last use (for future functions — not critical for single-function)
    // In practice, ZP pool is reset per function.
}

// ============================================================================
// Public API
// ============================================================================

void VRegAllocator::analyze(const ir::Function& fn, uint8_t zpStart, int zpSlots) {
    frameSlotSize_.clear();
    pinnedFrameVregs_.clear();
    zpStart_ = zpStart;
    zpSlots_ = zpSlots;
    flatten(fn);
    computeLiveRanges(fn);
    extendLiveRangesAcrossLoops(fn);
    assignLocations(fn);
}

VRegAllocator::Allocation VRegAllocator::getAlloc(uint32_t vregId) const {
    auto it = allocs_.find(vregId);
    if (it != allocs_.end()) return it->second;
    return {IN_FRAME, 0, ir::Type::I16};
}

bool VRegAllocator::isInAX(uint32_t vregId, int instIndex) const {
    if (instIndex < 0 || instIndex >= (int)axState_.size()) return false;
    return axState_[instIndex] == (int)vregId;
}

int VRegAllocator::axContents(int instIndex) const {
    if (instIndex < 0 || instIndex >= (int)axState_.size()) return -1;
    return axState_[instIndex];
}
