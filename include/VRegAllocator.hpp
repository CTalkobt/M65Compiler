#pragma once
#include "IR.hpp"
#include <map>
#include <set>
#include <vector>
#include <cstdint>

class VRegAllocator {
public:
    // CC45_NO_INPLACE (CodegenOptions::INPLACE): x + c with x dead after it
    // gets its own pool bytes, not x's (#350)
    bool noInplace = false;
    // copy-related temporaries in one pool slot (#1353); off: each its own
    bool noCoalesce = false;
    enum Location { IN_AX, IN_ZP, IN_FRAME, IN_X, IN_Y, IN_Z };

    struct Allocation {
        Location loc = IN_FRAME;
        int offset = 0;       // ZP address (for IN_ZP), frame offset (for IN_FRAME), or 0 (for IN_X/Y/Z)
        ir::Type type = ir::Type::I16;
    };

    struct LiveRange {
        uint32_t vregId;
        int firstDef = -1;    // instruction index of definition
        int lastUse = -1;     // instruction index of last use
        ir::Type type = ir::Type::I16;
        int firstUse = -1;    // the first use, and the first real definition
        int firstWrite = -1;  // (firstDef: whichever comes first)
    };

    // Analyze a function: compute live ranges and assign allocations
    void analyze(const ir::Function& fn, uint8_t zpStart = 0x20, int zpSlots = 64);

    // Set which vregs should be prioritized for ZP allocation (for register keyword)
    void setRegisterVregs(const std::set<uint32_t>& regs) { registerVregs_ = regs; }
    // vregs kept at a fixed ZP address outside the pool (a leaf function's
    // parameters in the ZP parameter block)
    void setFixedZpVregs(const std::map<uint32_t, int>& m) { fixedZpVregs_ = m; }
    // (temporary, local): the temporary placed on the local's ZP bytes, if the
    // local got some (#1242: computed where it is stored, IRCodeGen::findPoolTargets)
    void setHomeShareVregs(const std::map<uint32_t, uint32_t>& m) { homeShareVregs_ = m; }

    // (vreg, until): vreg stays live up to the definition of until
    void setLiveUntil(const std::vector<std::pair<uint32_t, uint32_t>>& v) { liveUntil_ = v; }
    // (vreg, with): vreg stays live as long as with is (a pointer p whose
    // p + k is reached as (p),y with ldy #k: p's byte kept up to the last
    // access, #1345)
    void setLiveWith(const std::vector<std::pair<uint32_t, uint32_t>>& v) { liveWith_ = v; }

    // A stack-frame function's named locals never live at the same time
    // share their frame bytes (#65: an interference graph of their liveness,
    // coloured first fit)
    void setFrameSharing(bool on) { frameSharing_ = on; }
    // the locals placed so (their frame offsets), for -Ralloc
    const std::map<uint32_t, int>& frameShared() const { return frameShared_; }

    // Set which vregs should be allocated to X register (for loop counters)
    void setRegisterXVregs(const std::set<uint32_t>& regs) { registerXVregs_ = regs; }

    // Set which vregs should be allocated to Y register (for nested loop counters)
    void setRegisterYVregs(const std::set<uint32_t>& regs) { registerYVregs_ = regs; }

    // Set which vregs should be allocated to Z register (for deeply nested loop counters)
    void setRegisterZVregs(const std::set<uint32_t>& regs) { registerZVregs_ = regs; }

    // Get the allocation for a vReg
    Allocation getAlloc(uint32_t vregId) const;
    // Was the vReg given a location (false: it is in no instruction any more,
    // and getAlloc's answer for it is only a default)
    bool hasAlloc(uint32_t vregId) const { return allocs_.count(vregId) > 0; }

    // Is the given vReg currently in A:X at this instruction point?
    // (i.e., was it just defined and hasn't been evicted yet)
    bool isInAX(uint32_t vregId, int instIndex) const;

    // Get the vReg currently in A:X at a given instruction, or -1
    int axContents(int instIndex) const;

    // Total frame bytes needed (only for frame-allocated vRegs)
    int frameSize() const { return frameSize_; }

    // Live ranges (for debugging/inspection)
    const std::vector<LiveRange>& liveRanges() const { return ranges_; }

private:
    std::vector<LiveRange> ranges_;
    std::map<uint32_t, Allocation> allocs_;

    // A:X state: which vReg is in A:X at each instruction index
    // -1 means A:X is empty/unknown
    std::vector<int> axState_;

    // vRegs declared with 'register' keyword (should be prioritized for ZP)
    std::set<uint32_t> registerVregs_;

    // vRegs marked for X-register residency (loop counters, etc)
    std::set<uint32_t> registerXVregs_;

    // vRegs marked for Y-register residency (nested loop counters)
    std::set<uint32_t> registerYVregs_;

    // vRegs marked for Z-register residency (deeply nested loop counters)
    std::set<uint32_t> registerZVregs_;
    std::vector<std::pair<uint32_t, uint32_t>> liveUntil_;
    std::vector<std::pair<uint32_t, uint32_t>> liveWith_;

    // ZP pool
    uint8_t zpStart_ = 0x20;
    int zpSlots_ = 8;
    std::vector<bool> zpUsed_;

    int frameSize_ = 0;
    std::vector<std::pair<int,int>> freeFrameSlots_;  // {offset, size} of freed frame slots
    std::map<uint32_t, int> frameSlotSize_;     // frame slot size per vreg (aggregates > 2 bytes)
    std::map<uint32_t, int> fixedZpVregs_;
    std::map<uint32_t, uint32_t> homeShareVregs_;
    std::set<uint32_t> pinnedFrameVregs_;      // locals/params/address-taken: never share their bytes
    bool frameSharing_ = false;
    std::map<uint32_t, int> frameShared_;

    void computeLiveRanges(const ir::Function& fn);
    void extendLiveRangesAcrossLoops(const ir::Function& fn);
    void assignLocations(const ir::Function& fn);
    std::map<uint32_t, int> colorFrameLocals(const ir::Function& fn, uint32_t paramCount, int& regionSize);
public:
    // the locals of cand never live together, and a first-fit layout of them
    // (#65: the frame's named locals; a static-allocation function's base-page
    // block, IRCodeGen)
    static bool localClashes(const ir::Function& fn, const std::vector<uint32_t>& cand,
                             std::vector<std::vector<char>>& clash, std::vector<char>& own);
    static std::vector<int> firstFit(const std::vector<int>& sizes, const std::vector<std::vector<char>>& clash,
                                     const std::vector<char>& own, int& regionSize);
private:

    int allocZpSlot(ir::Type type);
    void freeZpSlot(int zpAddr, ir::Type type);
    int allocFrameSlot(ir::Type type, int overrideSize = 0);
    void freeFrameSlot(int offset, int size);
    int findNonConflictingFrameOffset(const LiveRange& lr, int size,
                                      const std::vector<LiveRange>& allRanges,
                                      const std::map<uint32_t, Allocation>& existingAllocs);

    // Flatten all instructions in a function to a linear index
    struct FlatInst {
        const ir::Inst* inst;
        int blockIdx;
        int instIdx;
    };
    std::vector<FlatInst> flatInsts_;
    void flatten(const ir::Function& fn);
};
