#pragma once
// The machine a program is built for (C64 target, phase 0): its CPU, its
// memory map's fixed points and its predefined macro. cc45, ca45 and ln45 take
// --target=NAME (the environment's CC45_TARGET when not given); mega65 is the
// default, so nothing changes without it. The C64U is the c64 target with
// -DC64U: its extended features are seen in the library through that macro,
// the code and the library otherwise the same (C64_PLAN.md, "Decided").
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace cc45target {

enum class Cpu { M45GS02, M6502 };

struct Target {
    const char* name;          // "mega65", "c64"
    Cpu cpu;
    const char* cpuName;       // ca45's --cpu: "45gs02", "6502"
    const char* predefine;     // __MEGA65__ / __C64__
    uint32_t basicStart;       // where BASIC's program text starts: the -basic stub ($2001 / $0801)
    uint32_t prgBase;          // ln45 -prg's code without -t ($2000 / $0801)
    uint32_t ramTop;           // the end of the RAM a program may fill ($C000 in C65 mode; $A000 below
                               // the C64's BASIC ROM, kept in for its floats)
    const char* ramTopWhy;     // why the RAM ends there (ln45's messages)
    bool relocatableBasePage;  // the B register (MEGA65 only)
    // the base page (the C64's KERNAL and its interrupt keep $90-$FA: the
    // program has $02-$8F and $FB-$FE)
    uint32_t poolEnd;          // the register pool's end ($30 up); the functions' blocks (.zar) start here
    uint32_t zarHi;            // the blocks' and __zp variables' area ends below this
    uint32_t temp32;           // cc45's 4-byte temp
    uint32_t libTemp;          // the library's temps (5 bytes)
    // the machine's runtime (#1427: what cc45 used to test the name "c64" for)
    const char* libName;       // the standard library under lib/build: NAME.lib / NAME_stack.lib ("c45", "c64/c64")
    uint32_t softStackPtr;     // the software stack's pointer __csp (crt0), 0: none (frames on the CPU's stack)
    bool hasDma;               // a DMA copy: cc45 may turn strcpy of a literal into memcpy (#1370)
};

// the 6502 family: no Z or B register, no Q instructions, no hardware multiply
// or divide (ca45 lowers the 45GS02's code; cc45 calls the library's routines)
inline bool is6502(const Target& t) { return t.cpu == Cpu::M6502; }

inline const Target& mega65() {
    static const Target t{"mega65", Cpu::M45GS02, "45gs02", "__MEGA65__", 0x2001, 0x2000, 0xC000,
                          "$C000-$CFFF reads as ROM in C65 mode", true,
                          0x80, 0xF2, 0xF2, 0xF6, "c45", 0, true};
    return t;
}

inline const Target& c64() {
    static const Target t{"c64", Cpu::M6502, "6502", "__C64__", 0x0801, 0x0801, 0xA000,
                          "$A000-$BFFF is the BASIC ROM", false,
                          0x70, 0x84, 0x84, 0x88, "c64/c64", 0x8E, false};
    return t;
}

// every target, the default first (a new machine: its function above and a line here)
inline const Target* const* all(size_t& n) {
    static const Target* const ts[] = {&mega65(), &c64()};
    n = sizeof ts / sizeof ts[0];
    return ts;
}

// the target named NAME (its name, in lower or upper case; m65 for mega65),
// nullptr if none
inline const Target* byName(const std::string& n) {
    if (n == "m65") return &mega65();
    size_t k;
    const Target* const* ts = all(k);
    for (size_t i = 0; i < k; i++) {
        std::string lo = ts[i]->name, up = lo;
        for (char& c : up) c = (char)std::toupper((unsigned char)c);
        if (n == lo || n == up) return ts[i];
    }
    return nullptr;
}

// the target cc45's --target value names: "" (none given) is the MEGA65
inline const Target& byNameOrDefault(const std::string& n) {
    const Target* t = n.empty() ? nullptr : byName(n);
    return t ? *t : mega65();
}

// the target without --target: CC45_TARGET's, else mega65 (an unknown name in
// CC45_TARGET: nullptr, for the tool to report)
inline const Target* fromEnvironment() {
    const char* e = std::getenv("CC45_TARGET");
    if (!e || !*e) return &mega65();
    return byName(e);
}

inline const char* names() {
    static const std::string s = [] {
        std::string r;
        size_t k;
        const Target* const* ts = all(k);
        for (size_t i = 0; i < k; i++) r += (i ? ", " : "") + std::string(ts[i]->name);
        return r;
    }();
    return s.c_str();
}

}  // namespace cc45target
