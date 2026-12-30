// U64Target.cpp — dbg45 on a C64 Ultimate (U64Target.hpp, #1308)
//
// The Ultimate resets the machine and loads the program (runners:load_prg);
// once BASIC's READY. is on the screen the breakpoints go in (BRKs, the
// bytes under them kept here) and RUN is typed into the KERNAL's keyboard
// buffer. crt0_c64 points the KERNAL's BRK and IRQ vectors at the monitor
// (lib/c64/dbgmon.s45) before main. A stop is seen by polling the mailbox
// (machine:readmem); a resume writes the registers and the command byte
// (machine:writemem). A step plants BRKs where the instruction can go (both
// ways of a branch, a JSR's routine, RTS's / RTI's return address from the
// stack) and resumes. No BRK goes at $D000 and up (I/O, the KERNAL's ROM)
// or where it does not read back (BASIC's ROM banked in): a JSR into ROM is
// stepped over. Memory reads show the program's bytes, not the BRKs.
#include "U64Target.hpp"
#include "U64Http.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <thread>

namespace {
// the mailbox (lib/c64/dbgmon.s45; m65ide's C64Monitor.h layout)
enum { kState = 0, kCommand = 1, kRequest = 2, kA = 3, kX = 4, kY = 5, kP = 6, kSp = 7, kPcLo = 8, kPcHi = 9,
       kStops = 12, kMagic = 13, kBox = 15 };

std::string hex4(uint32_t v) {
    char b[8];
    std::snprintf(b, sizeof b, "%04X", (unsigned)(v & 0xFFFF));
    return b;
}

// the 6502's instruction lengths (undocumented opcodes by their modes; the
// JAMs 1)
const uint8_t kLen[256] = {
    1,2,1,2,2,2,2,2,1,2,1,2,3,3,3,3, 2,2,1,2,2,2,2,2,1,3,1,3,3,3,3,3,
    3,2,1,2,2,2,2,2,1,2,1,2,3,3,3,3, 2,2,1,2,2,2,2,2,1,3,1,3,3,3,3,3,
    1,2,1,2,2,2,2,2,1,2,1,2,3,3,3,3, 2,2,1,2,2,2,2,2,1,3,1,3,3,3,3,3,
    1,2,1,2,2,2,2,2,1,2,1,2,3,3,3,3, 2,2,1,2,2,2,2,2,1,3,1,3,3,3,3,3,
    2,2,2,2,2,2,2,2,1,2,1,2,3,3,3,3, 2,2,1,2,2,2,2,2,1,3,1,3,3,3,3,3,
    2,2,2,2,2,2,2,2,1,2,1,2,3,3,3,3, 2,2,1,2,2,2,2,2,1,3,1,3,3,3,3,3,
    2,2,2,2,2,2,2,2,1,2,1,2,3,3,3,3, 2,2,1,2,2,2,2,2,1,3,1,3,3,3,3,3,
    2,2,2,2,2,2,2,2,1,2,1,2,3,3,3,3, 2,2,1,2,2,2,2,2,1,3,1,3,3,3,3,3,
};
}  // namespace

bool U64Target::rawRead(uint32_t addr, size_t n, std::vector<uint8_t>& out) {
    out.clear();
    if (addr > 0xFFFF || addr + n > 0x10000) { lastError = "the Ultimate reads the C64's 64 KB"; return false; }
    while (out.size() < n) {
        size_t k = std::min<size_t>(n - out.size(), 4096);
        std::string path = "v1/machine:readmem?address=" + hex4(addr + (uint32_t)out.size()) + "&length=" + std::to_string(k);
        HttpResult r = http(host, "GET", path, password, "", timeoutSec, "dbg45");
        if (!r.error.empty() || r.status != 200) r = http(host, "GET", path, password, "", timeoutSec, "dbg45");   // (once more)
        if (!r.error.empty()) { lastError = r.error; return false; }
        if (r.status == 403) { lastError = "refused (403): wrong network password (--u64-password or U64_PASSWORD)"; return false; }
        if (r.status != 200 || r.body.size() < k) { lastError = "readmem: HTTP " + std::to_string(r.status); return false; }
        out.insert(out.end(), r.body.begin(), r.body.begin() + (long)k);
    }
    return true;
}

bool U64Target::rawWrite(uint32_t addr, const std::vector<uint8_t>& bytes) {
    if (bytes.empty()) return true;
    if (addr < 2 || addr + bytes.size() > 0x10000) { lastError = "the Ultimate writes $0002-$FFFF"; return false; }
    // (POST, else the bytes in the URL when the Ultimate refuses uploads: U64Http.hpp)
    return u64WriteMem(host, password, addr, std::string(bytes.begin(), bytes.end()), timeoutSec, "dbg45", lastError);
}

bool U64Target::read(uint32_t addr, size_t n, std::vector<uint8_t>& out) {
    if (!rawRead(addr, n, out)) return false;
    for (const auto& [a, b] : brk_)                     // the program's bytes, not the BRKs
        if (a >= addr && a < addr + n) out[a - addr] = b;
    return true;
}

bool U64Target::write(uint32_t addr, const std::vector<uint8_t>& bytes) {
    std::vector<uint8_t> out = bytes;
    for (auto& [a, b] : brk_)                           // under a breakpoint: the new byte is the one kept
        if (a >= addr && a < addr + out.size()) { b = out[a - addr]; out[a - addr] = 0x00; }
    return rawWrite(addr, out);
}

bool U64Target::plant(uint16_t pc) {
    if (brk_.count(pc)) return true;
    if (pc >= 0xD000) return false;                     // I/O, the KERNAL
    std::vector<uint8_t> b;
    if (!rawRead(pc, 1, b)) return false;
    if (!rawWrite(pc, {0x00})) return false;
    if (pc >= 0xA000) {                                 // BASIC's ROM banked in: the BRK is not there
        std::vector<uint8_t> c;
        if (!rawRead(pc, 1, c) || c[0] != 0x00) return false;
    }
    brk_[pc] = b[0];
    return true;
}

bool U64Target::lift(uint16_t pc) {
    auto it = brk_.find(pc);
    if (it == brk_.end()) return true;
    bool ok = rawWrite(pc, {it->second});
    brk_.erase(it);
    return ok;
}

bool U64Target::addBreak(uint16_t pc) {
    wanted_.insert(pc);
    if (!launched_) return true;
    if (!plant(pc)) { lastError = "no breakpoint at $" + hex4(pc) + " (not RAM there)"; return false; }
    return true;
}

bool U64Target::removeBreak(uint16_t pc) {
    wanted_.erase(pc);
    return launched_ ? lift(pc) : true;
}

bool U64Target::launch(const std::string& prg, std::string& err) {
    stop();
    if (!mailbox) { err = "the program has no dbg45 monitor (__dbgmon): link it with -g --target=c64, without --no-dbgmon"; return false; }
    std::ifstream in(prg, std::ios::binary);
    std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (data.size() < 3) { err = "cannot read " + prg; return false; }
    std::vector<std::string> temp;   // /Temp before the upload: the file it leaves is deleted after (U64Http.hpp)
    std::string ftpErr;
    const bool listed = u64TempFiles(host, password, timeoutSec, temp, ftpErr);
    HttpResult r = http(host, "POST", "v1/runners:load_prg", password, data, timeoutSec, "dbg45");
    if (r.status == 403) { err = "refused (403): wrong network password (--u64-password or U64_PASSWORD)"; return false; }
    if (u64Refused(r)) {
        // an Ultimate that no longer takes uploads (U64Http.hpp): the program written by DMA instead
        std::string why = r.error.empty() ? "HTTP " + std::to_string(r.status) + " " + r.body.substr(0, 120) : r.error;
        if (!u64LoadByDma(host, password, data, false, timeoutSec, "dbg45", err)) { err = "load_prg: " + why + "; by DMA: " + err; return false; }
    }
    // (READY. after the LOAD"/TEMP/..." the Ultimate types: then the program is in, and BASIC waits; the
    // boot screen's READY. above it comes first)
    static const uint8_t ready[] = {18, 5, 1, 4, 25, 46};   // READY. (screen codes)
    static const uint8_t loading[] = {12, 15, 1, 4, 9, 14, 7};   // LOADING
    bool atReady = false;
    for (int i = 0; i < 100 && !atReady; i++) {
        std::vector<uint8_t> scr;
        if (!rawRead(0x0400, 1000, scr)) { err = "the screen: " + lastError; return false; }
        auto l = std::search(scr.begin(), scr.end(), std::begin(loading), std::end(loading));
        auto from = l == scr.end() ? scr.begin() : l;
        atReady = std::search(from, scr.end(), std::begin(ready), std::end(ready)) != scr.end() && (l != scr.end() || i >= 15);
        if (!atReady) std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    if (!atReady) { err = "the C64 did not come back to READY. after load_prg"; return false; }
    if (listed) u64RemoveNewTemp(host, password, timeoutSec, temp, ftpErr);   // (the program is in memory)
    std::vector<uint8_t> box;
    if (!rawRead(mailbox, kBox, box)) { err = "the monitor's mailbox: " + lastError; return false; }
    if (box[kMagic] != 'D' || box[kMagic + 1] != 'M') {
        err = "no dbg45 monitor at $" + hex4(mailbox) + " (__dbgmon): was the program loaded whole?";
        return false;
    }
    stops_ = box[kStops];
    launched_ = true;
    stopped_ = pendingStop_ = false;
    for (uint16_t pc : wanted_)
        if (!plant(pc)) { err = "no breakpoint at $" + hex4(pc) + " (not RAM there)"; launched_ = false; return false; }
    notRun_ = true;                                     // (RUN at the first resume: the breakpoints first)
    return true;
}

void U64Target::stop() {
    if (!launched_) return;
    for (auto it = brk_.begin(); it != brk_.end();) { rawWrite(it->first, {it->second}); it = brk_.erase(it); }
    http(host, "PUT", "v1/machine:reset", password, "", timeoutSec, "dbg45");
    launched_ = stopped_ = pendingStop_ = false;
}

bool U64Target::readBox(std::vector<uint8_t>& box) { return rawRead(mailbox, kBox, box); }

bool U64Target::regs(CpuRegs& r) {
    if (!stopped_) { lastError = "the program runs"; return false; }
    std::vector<uint8_t> z;
    if (rawRead(0x02, 1, z)) cur_.z = z[0];             // (the 6502's stand-in for the Z register)
    r = cur_;
    return true;
}

bool U64Target::go() {
    // one write, command to PC (one DMA: the monitor never sees the command
    // without the registers; and a request costs up to seconds on firmware 3.14)
    std::vector<uint8_t> w = {1, 0, cur_.a, cur_.x, cur_.y, cur_.p, (uint8_t)cur_.sp,
                              (uint8_t)cur_.pc, (uint8_t)(cur_.pc >> 8)};
    if (!rawWrite(mailbox + kCommand, w)) return false;
    stopped_ = false;
    return true;
}

bool U64Target::waitStop(CpuRegs& r, int timeoutMs) {
    if (pendingStop_) { pendingStop_ = false; stopped_ = true; r = cur_; return true; }
    if (stopped_) { r = cur_; return true; }
    auto t0 = std::chrono::steady_clock::now();
    for (;;) {
        std::vector<uint8_t> box;
        if (!readBox(box)) return false;
        if (box[kState] && box[kStops] != stops_) {
            stops_ = box[kStops];
            cur_ = CpuRegs{};
            cur_.a = box[kA];
            cur_.x = box[kX];
            cur_.y = box[kY];
            cur_.p = box[kP];
            cur_.sp = (uint16_t)(0x100 | box[kSp]);
            cur_.pc = (uint16_t)(box[kPcLo] | (box[kPcHi] << 8));
            std::vector<uint8_t> op;
            if (rawRead(cur_.pc, 1, op)) cur_.lastOp = op[0];
            if (brk_.count(cur_.pc)) cur_.lastOp = brk_[cur_.pc];
            stopped_ = true;
            r = cur_;
            return true;
        }
        if (timeoutMs >= 0 && std::chrono::steady_clock::now() - t0 >= std::chrono::milliseconds(timeoutMs)) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

std::vector<uint16_t> U64Target::successors(uint16_t pc, const CpuRegs& r) {
    std::vector<uint8_t> code;
    if (!read(pc, 3, code) && !read(pc, 1, code)) return {};
    while (code.size() < 3) code.push_back(0);
    uint8_t op = code[0];
    uint16_t next = (uint16_t)(pc + kLen[op]);
    uint16_t abs = (uint16_t)(code[1] | (code[2] << 8));
    auto word = [&](uint16_t a) -> long {
        std::vector<uint8_t> w;
        if (!read(a, 1, w)) return -1;
        std::vector<uint8_t> h;
        // (JMP ($xxFF): the 6502 takes the high byte from $xx00)
        if (!read((uint16_t)((a & 0xFF00) | ((a + 1) & 0xFF)), 1, h)) return -1;
        return w[0] | (h[0] << 8);
    };
    auto stackWord = [&](int off) -> long {
        std::vector<uint8_t> s;
        uint16_t sp = (uint16_t)(0x100 | (r.sp & 0xFF));
        if (!read((uint16_t)(0x100 | ((sp + off) & 0xFF)), 1, s)) return -1;
        std::vector<uint8_t> h;
        if (!read((uint16_t)(0x100 | ((sp + off + 1) & 0xFF)), 1, h)) return -1;
        return s[0] | (h[0] << 8);
    };
    switch (op) {
        case 0x10: case 0x30: case 0x50: case 0x70: case 0x90: case 0xB0: case 0xD0: case 0xF0:
            return {next, (uint16_t)(next + (int8_t)code[1])};
        case 0x4C: return {abs};
        case 0x6C: { long t = word(abs); return t < 0 ? std::vector<uint16_t>{} : std::vector<uint16_t>{(uint16_t)t}; }
        case 0x20: return {abs, next};                  // (the routine; its return if it cannot have a BRK)
        case 0x60: { long t = stackWord(1); return t < 0 ? std::vector<uint16_t>{} : std::vector<uint16_t>{(uint16_t)(t + 1)}; }
        case 0x40: { long t = stackWord(2); return t < 0 ? std::vector<uint16_t>{} : std::vector<uint16_t>{(uint16_t)t}; }
        default: return {next};
    }
}

bool U64Target::stepRaw(bool /*keepBreaks*/) {
    uint16_t pc = cur_.pc;
    std::vector<uint8_t> op;
    if (!read(pc, 1, op)) return false;
    std::vector<uint16_t> to = successors(pc, cur_);
    if (to.empty()) { lastError = "cannot step the instruction at $" + hex4(pc); return false; }
    bool wasBrk = brk_.count(pc) != 0;
    if (wasBrk && !lift(pc)) return false;
    std::vector<uint16_t> temp;
    bool call = op[0] == 0x20;
    for (size_t i = 0; i < to.size(); i++) {
        if (call && i == 1) break;                      // (a JSR's return: only when its routine took none)
        if (brk_.count(to[i])) continue;
        if (plant(to[i])) temp.push_back(to[i]);
        else if (call) { if (!brk_.count(to[1]) && plant(to[1])) temp.push_back(to[1]); }   // into ROM: over it
        else { lastError = "cannot step to $" + hex4(to[i]) + " (not RAM there)"; return false; }
    }
    bool ok = go();
    CpuRegs r;
    if (ok) ok = waitStop(r, 5000);
    for (uint16_t a : temp) if (!wanted_.count(a)) lift(a);
    if (wasBrk && wanted_.count(pc)) plant(pc);
    if (!ok && lastError.empty()) lastError = "the step did not stop";
    return ok;
}

bool U64Target::step(CpuRegs& r) {
    if (!stopped_) { lastError = "the program runs"; return false; }
    if (!stepRaw(true)) return false;
    r = cur_;
    return true;
}

bool U64Target::resume() {
    if (!launched_) { lastError = "not running"; return false; }
    if (notRun_) {                                      // RUN, through the KERNAL's keyboard buffer
        notRun_ = false;
        if (!rawWrite(0x0277, {'R', 'U', 'N', 13}) || !rawWrite(0x00C6, {4})) { lastError = "RUN: " + lastError; return false; }
        return true;
    }
    if (!stopped_) return true;
    if (brk_.count(cur_.pc)) {                          // stopped at a breakpoint: past it first
        if (!stepRaw(true)) return false;
        if (wanted_.count(cur_.pc)) { pendingStop_ = true; return true; }   // the next one at once
    }
    return go();
}

bool U64Target::pause() {
    if (!launched_) return false;
    if (stopped_) return true;
    if (!rawWrite(mailbox + kRequest, {1})) return false;
    CpuRegs r;
    return waitStop(r, 3000);
}
