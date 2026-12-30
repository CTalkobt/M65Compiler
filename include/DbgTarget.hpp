// DbgTarget.hpp — what dbg45 runs a program on (#1308): xemu's monitor
// (XemuMonitor, the MEGA65) or a C64 Ultimate's REST API with the program's
// own monitor (U64Target). Breakpoints stop before the opcode; memory reads
// show the program's own bytes (not a breakpoint's BRK).
#pragma once
#include "XemuMonitor.hpp"   // CpuRegs
#include <cstdint>
#include <string>
#include <vector>

class DbgTarget {
public:
    virtual ~DbgTarget() = default;
    virtual std::string name() const = 0;            // for messages: "xemu's monitor"
    virtual bool launch(const std::string& prg, std::string& err) = 0;
    virtual void stop() = 0;                         // end the session (the program)
    virtual bool running() const = 0;                // the machine still there
    virtual bool regs(CpuRegs& r) = 0;
    virtual bool read(uint32_t addr, size_t n, std::vector<uint8_t>& out) = 0;
    virtual bool write(uint32_t addr, const std::vector<uint8_t>& bytes) = 0;
    virtual bool hasBreakpointList() = 0;
    virtual bool addBreak(uint16_t pc) = 0;
    virtual bool removeBreak(uint16_t pc) = 0;
    virtual bool pause() = 0;
    virtual bool resume() = 0;
    virtual bool step(CpuRegs& r) = 0;               // one instruction (stopped)
    // after resume(): wait until it stops (its registers); false on a timeout
    // (timeoutMs < 0: none) or when the machine is gone
    virtual bool waitStop(CpuRegs& r, int timeoutMs) = 0;
};
