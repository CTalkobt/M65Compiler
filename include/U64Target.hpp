// U64Target.hpp — dbg45 on a C64 Ultimate (#1308): its REST API reads and
// writes memory (by DMA, the CPU running on) and loads programs, but has no
// CPU monitor. The program brings one (lib/c64/dbgmon.s45, which ln45 -g
// links into a C64 program): a breakpoint is a BRK written over the opcode,
// a stop leaves the registers in the monitor's mailbox (__dbgmon) and waits
// for a command; a step puts temporary BRKs where the instruction can go.
#pragma once
#include "DbgTarget.hpp"
#include <map>
#include <set>

class U64Target : public DbgTarget {
public:
    std::string host;                 // name[:port]
    std::string password;             // X-Password (the network password)
    uint16_t mailbox = 0;             // __dbgmon (the .dbg file's symbol)
    int timeoutSec = 10;

    std::string name() const override { return "the C64 Ultimate (" + host + ")"; }
    bool launch(const std::string& prg, std::string& err) override;
    void stop() override;
    bool running() const override { return launched_; }
    bool regs(CpuRegs& r) override;
    bool read(uint32_t addr, size_t n, std::vector<uint8_t>& out) override;
    bool write(uint32_t addr, const std::vector<uint8_t>& bytes) override;
    bool hasBreakpointList() override { return true; }
    bool addBreak(uint16_t pc) override;
    bool removeBreak(uint16_t pc) override;
    bool pause() override;
    bool resume() override;
    bool step(CpuRegs& r) override;
    bool waitStop(CpuRegs& r, int timeoutMs) override;

    // (tests) where the instruction at pc can go next: the 6502's, with the
    // stack for RTS / RTI and the pointer of JMP ($nnnn)
    std::vector<uint16_t> successors(uint16_t pc, const CpuRegs& r);
    std::string lastError;

private:
    bool launched_ = false, stopped_ = false, pendingStop_ = false, notRun_ = false;
    uint8_t stops_ = 0;               // the mailbox's count at the last stop
    CpuRegs cur_;
    std::set<uint16_t> wanted_;       // dbg45's breakpoints
    std::map<uint16_t, uint8_t> brk_; // BRKs written: the byte under each

    bool rawRead(uint32_t addr, size_t n, std::vector<uint8_t>& out);
    bool rawWrite(uint32_t addr, const std::vector<uint8_t>& bytes);
    bool plant(uint16_t pc);          // a BRK at pc (false: not RAM there)
    bool lift(uint16_t pc);           // the byte under it back
    bool readBox(std::vector<uint8_t>& box);
    bool go();                        // the registers to the mailbox, then the command
    bool stepRaw(bool keepBreaks);    // one instruction by temporary BRKs
};
