#pragma once
// The machine a program is built for (C64 target, phase 0): its CPU, its
// memory map's fixed points and its predefined macro. cc45, ca45 and ln45 take
// --target=NAME (the environment's CC45_TARGET when not given); mega65 is the
// default, so nothing changes without it. The C64U is the c64 target with
// -DC64U: its extended features are seen in the library through that macro,
// the code and the library otherwise the same (C64_PLAN.md, "Decided").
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
};

inline const Target& mega65() {
    static const Target t{"mega65", Cpu::M45GS02, "45gs02", "__MEGA65__", 0x2001, 0x2000, 0xC000,
                          "$C000-$CFFF reads as ROM in C65 mode", true,
                          0x80, 0xF2, 0xF2, 0xF6};
    return t;
}

inline const Target& c64() {
    static const Target t{"c64", Cpu::M6502, "6502", "__C64__", 0x0801, 0x0801, 0xA000,
                          "$A000-$BFFF is the BASIC ROM", false,
                          0x70, 0x84, 0x84, 0x88};
    return t;
}

// the target named NAME (case as given: mega65, m65, c64), nullptr if none
inline const Target* byName(const std::string& n) {
    if (n == "mega65" || n == "m65" || n == "MEGA65") return &mega65();
    if (n == "c64" || n == "C64") return &c64();
    return nullptr;
}

// the target without --target: CC45_TARGET's, else mega65 (an unknown name in
// CC45_TARGET: nullptr, for the tool to report)
inline const Target* fromEnvironment() {
    const char* e = std::getenv("CC45_TARGET");
    if (!e || !*e) return &mega65();
    return byName(e);
}

inline const char* names() { return "mega65, c64"; }

}  // namespace cc45target
