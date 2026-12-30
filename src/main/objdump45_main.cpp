#include "cc45cg.hpp"
#include <iostream>
#include "Logger.hpp"
#include <fstream>
#include <sstream>
#include "MiniJson.hpp"
#include <vector>
#include <string>
#include <iomanip>
#include <algorithm>
#include <map>
#include <set>
#include <cstdio>
#include <cstdarg>
#include <sys/stat.h>
#include <unistd.h>
#include <cstring>
#include <cctype>
#include "O45Reader.hpp"
#include "O45OverlayFile.hpp"
#include "O45Archive.hpp"
#include "O45Linker.hpp"
#include "O45FormatUtil.hpp"
#include "AssemblerOpcodeDatabase.hpp"
#include "CpuCycles.hpp"
#include "AssemblerTypes.hpp"
#include "BasicTokenizer.hpp"
#include "BasicEmitter.hpp"
#include "Version.hpp"
#include "SelfPath.hpp"

// An ifstream opens a directory but throws on the first read.
static bool isDirectory(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// ─── Helpers shared with nm45 ───────────────────────────────────────────────

static const char* segmentName(uint8_t seg) {
    switch (seg) {
        case SEG_EXTERNAL: return "EXTERN";
        case SEG_ABSOLUTE: return "ABS";
        case SEG_TEXT: return "TEXT";
        case SEG_DATA: return "DATA";
        case SEG_BSS:  return "BSS";
        case SEG_ZP:   return "ZP";
        default:       return "???";
    }
}

static char segmentLetter(uint8_t seg) {
    switch (seg) {
        case SEG_TEXT: return 'T';
        case SEG_DATA: return 'D';
        case SEG_BSS:  return 'B';
        case SEG_ZP:   return 'Z';
        default:       return 'A';
    }
}

static const char* relocTypeName(uint8_t rtype) {
    // Phase 78: Check for immediate relocation types first (stored in low bits)
    if ((rtype & ~O45_RSEG_MASK) == 0) {
        switch (rtype) {
            case R_IMM8:  return "R_IMM8";
            case R_IMM16: return "R_IMM16";
            default: break;
        }
    }

    switch (rtype & O45_RTYPE_MASK) {
        case R_LOW:      return "R_LOW";
        case R_HIGH:     return "R_HIGH";
        case R_LOWX:     return "R_LOWX";
        case R_WORD:     return "R_WORD";
        case R_LINEAR24: return "R_LINEAR24";
        case R_LINEAR32: return "R_LINEAR32";
        case R_SEGADR:   return "R_SEGADR";
        default:         return "R_???";
    }
}

static const char* cpuName(uint8_t id) {
    switch (id) {
        case 0x00: return "6502";
        case 0x01: return "6502";
        case 0x02: return "65C02";
        case 0x03: return "65CE02";
        case 0x04: return "65816";
        case 0x45: return "45GS02";
        default:   return "unknown";
    }
}

// ─── Reverse opcode table for disassembly ───────────────────────────────────

struct OpcodeInfo {
    std::string mnemonic;
    AddressingMode mode;
    bool undocumented = false;  // a 6510 opcode outside the documented set
};

// The CPU objdump45 decodes for (#144): the 45GS02 (the default), the 65CE02
// (no quad or flat-memory prefixes; $5C is AUG, $EA NOP), the 6502 (the
// documented opcodes only) and the 6510 (with the NMOS undocumented ones)
enum class DisCpu { CPU45GS02, CPU65CE02, CPU6502, CPU6510 };

static bool parseDisCpu(std::string name, DisCpu& cpu) {
    std::transform(name.begin(), name.end(), name.begin(), ::tolower);
    if (name == "45gs02" || name == "4510" || name == "m65") cpu = DisCpu::CPU45GS02;
    else if (name == "65ce02") cpu = DisCpu::CPU65CE02;
    else if (name == "6502") cpu = DisCpu::CPU6502;
    else if (name == "6510" || name == "6502x") cpu = DisCpu::CPU6510;
    else return false;
    return true;
}

static const char* disCpuName(DisCpu cpu) {
    switch (cpu) {
        case DisCpu::CPU65CE02: return "65ce02";
        case DisCpu::CPU6502:   return "6502";
        case DisCpu::CPU6510:   return "6510";
        default:                return "45gs02";
    }
}

// Returns the number of operand bytes for a given addressing mode
static int operandSize(AddressingMode mode) {
    switch (mode) {
        case AddressingMode::IMPLIED:
        case AddressingMode::ACCUMULATOR:
            return 0;
        case AddressingMode::IMMEDIATE:
        case AddressingMode::BASE_PAGE:
        case AddressingMode::BASE_PAGE_X:
        case AddressingMode::BASE_PAGE_Y:
        case AddressingMode::BASE_PAGE_X_INDIRECT:
        case AddressingMode::BASE_PAGE_INDIRECT_Y:
        case AddressingMode::BASE_PAGE_INDIRECT_Z:
        case AddressingMode::BASE_PAGE_INDIRECT_SP_Y:
        case AddressingMode::FLAT_INDIRECT_Z:
        case AddressingMode::RELATIVE:
        case AddressingMode::STACK_RELATIVE:
            return 1;
        case AddressingMode::IMMEDIATE16:
        case AddressingMode::ABSOLUTE:
        case AddressingMode::ABSOLUTE_X:
        case AddressingMode::ABSOLUTE_Y:
        case AddressingMode::ABSOLUTE_INDIRECT:
        case AddressingMode::ABSOLUTE_X_INDIRECT:
        case AddressingMode::RELATIVE16:
        case AddressingMode::STACK_RELATIVE_INDIRECT_Y:
            return 2;
        case AddressingMode::BASE_PAGE_RELATIVE:
            return 2; // zp byte + rel byte
        case AddressingMode::LINEAR_ABSOLUTE:
        case AddressingMode::LINEAR_ABSOLUTE_X:
        case AddressingMode::LINEAR_ABSOLUTE_Y:
            return 3;
        default:
            return 0;
    }
}

// Build reverse lookup: opcode byte → (mnemonic, mode)
// For duplicate opcodes (e.g. BASE_PAGE_INDIRECT_Z vs FLAT_INDIRECT_Z),
// we prefer the more common form.
static std::map<uint8_t, OpcodeInfo> buildReverseOpcodeTable() {
    std::map<uint8_t, OpcodeInfo> table;
    const auto& opcodeMap = AssemblerOpcodeDatabase::getOpcodeMap();

    // First pass: populate all entries
    for (const auto& entry : opcodeMap) {
        uint8_t opcode = entry.second;
        const std::string& mnemonic = entry.first.first;
        AddressingMode mode = entry.first.second;

        // Skip FLAT_INDIRECT_Z if we already have BASE_PAGE_INDIRECT_Z for same opcode
        // (they share opcodes; prefer the (zp),Z syntax)
        auto it = table.find(opcode);
        if (it != table.end()) {
            // Prefer non-flat form, and prefer non-Q form (ldq/stq share opcodes with lda/sta)
            if (mode == AddressingMode::FLAT_INDIRECT_Z) continue;
            if (mnemonic == "ldq" || mnemonic == "stq") continue;
        }
        table[opcode] = {mnemonic, mode};
    }

    return table;
}

// The NMOS 6502's undocumented opcodes (the 6510's: 105, with the 151
// documented ones all 256), named as in the "NMOS 6510 Unintended Opcodes"
// reference (groepaz): the read-modify-write combinations, the immediate
// ones, the unstable stores, JAM and the NOPs
static void addUndocumented6510(std::map<uint8_t, OpcodeInfo>& table) {
    using M = AddressingMode;
    auto add = [&](uint8_t op, const char* mn, M mode) { table[op] = {mn, mode, true}; };
    // SLO RLA SRE RRA DCP ISC: zp, zp,x, abs, abs,x, abs,y, (zp,x), (zp),y
    const struct { const char* mn; uint8_t base; } rmw[] = {
        {"slo", 0x00}, {"rla", 0x20}, {"sre", 0x40}, {"rra", 0x60}, {"dcp", 0xC0}, {"isc", 0xE0}};
    for (const auto& r : rmw) {
        add(r.base + 0x07, r.mn, M::BASE_PAGE);
        add(r.base + 0x17, r.mn, M::BASE_PAGE_X);
        add(r.base + 0x0F, r.mn, M::ABSOLUTE);
        add(r.base + 0x1F, r.mn, M::ABSOLUTE_X);
        add(r.base + 0x1B, r.mn, M::ABSOLUTE_Y);
        add(r.base + 0x03, r.mn, M::BASE_PAGE_X_INDIRECT);
        add(r.base + 0x13, r.mn, M::BASE_PAGE_INDIRECT_Y);
    }
    add(0x87, "sax", M::BASE_PAGE); add(0x97, "sax", M::BASE_PAGE_Y);
    add(0x8F, "sax", M::ABSOLUTE);  add(0x83, "sax", M::BASE_PAGE_X_INDIRECT);
    add(0xA7, "lax", M::BASE_PAGE); add(0xB7, "lax", M::BASE_PAGE_Y);
    add(0xAF, "lax", M::ABSOLUTE);  add(0xBF, "lax", M::ABSOLUTE_Y);
    add(0xA3, "lax", M::BASE_PAGE_X_INDIRECT); add(0xB3, "lax", M::BASE_PAGE_INDIRECT_Y);
    add(0x0B, "anc", M::IMMEDIATE); add(0x2B, "anc", M::IMMEDIATE);
    add(0x4B, "alr", M::IMMEDIATE); add(0x6B, "arr", M::IMMEDIATE);
    add(0xCB, "sbx", M::IMMEDIATE); add(0xEB, "sbc", M::IMMEDIATE);
    add(0x8B, "ane", M::IMMEDIATE); add(0xAB, "lxa", M::IMMEDIATE);
    add(0x9F, "sha", M::ABSOLUTE_Y); add(0x93, "sha", M::BASE_PAGE_INDIRECT_Y);
    add(0x9E, "shx", M::ABSOLUTE_Y); add(0x9C, "shy", M::ABSOLUTE_X);
    add(0x9B, "tas", M::ABSOLUTE_Y); add(0xBB, "las", M::ABSOLUTE_Y);
    for (uint8_t op : {0x02, 0x12, 0x22, 0x32, 0x42, 0x52, 0x62, 0x72, 0x92, 0xB2, 0xD2, 0xF2})
        add(op, "jam", M::IMPLIED);
    for (uint8_t op : {0x1A, 0x3A, 0x5A, 0x7A, 0xDA, 0xFA}) add(op, "nop", M::IMPLIED);
    for (uint8_t op : {0x80, 0x82, 0x89, 0xC2, 0xE2}) add(op, "nop", M::IMMEDIATE);
    for (uint8_t op : {0x04, 0x44, 0x64}) add(op, "nop", M::BASE_PAGE);
    for (uint8_t op : {0x14, 0x34, 0x54, 0x74, 0xD4, 0xF4}) add(op, "nop", M::BASE_PAGE_X);
    add(0x0C, "nop", M::ABSOLUTE);
    for (uint8_t op : {0x1C, 0x3C, 0x5C, 0x7C, 0xDC, 0xFC}) add(op, "nop", M::ABSOLUTE_X);
}

// The opcode table of a CPU
static std::map<uint8_t, OpcodeInfo> buildOpcodeTable(DisCpu cpu) {
    std::map<uint8_t, OpcodeInfo> table = buildReverseOpcodeTable();
    if (cpu == DisCpu::CPU45GS02) return table;
    if (cpu == DisCpu::CPU65CE02) {
        // the 4510's MAP is the 65CE02's AUG (a 4-byte no-op), its EOM a NOP
        table[0x5C] = {"aug", AddressingMode::LINEAR_ABSOLUTE};
        table[0xEA] = {"nop", AddressingMode::IMPLIED};
        return table;
    }
    // the 6502: the 45GS02's opcodes that are the 6502's documented ones (ca45 --cpu 6502)
    std::map<uint8_t, OpcodeInfo> nmos;
    for (const auto& e : AssemblerOpcodeDatabase::getOpcodeMap()) {
        if (!AssemblerOpcodeDatabase::isOn6502(e.first.first, e.first.second)) continue;
        std::string mn = e.first.first;
        std::transform(mn.begin(), mn.end(), mn.begin(), ::tolower);
        if (mn == "eom") mn = "nop";
        nmos[e.second] = {mn, e.first.second};
    }
    if (cpu == DisCpu::CPU6510) addUndocumented6510(nmos);
    return nmos;
}

// Format an operand based on addressing mode and raw bytes
static std::string formatOperand(AddressingMode mode, const uint8_t* bytes, int nbytes,
                                  uint32_t pc) {
    char buf[64];
    (void)nbytes;
    switch (mode) {
        case AddressingMode::IMPLIED:
            return "";
        case AddressingMode::ACCUMULATOR:
            return "a";
        case AddressingMode::IMMEDIATE:
            snprintf(buf, sizeof(buf), "#$%02x", bytes[0]);
            return buf;
        case AddressingMode::IMMEDIATE16:
            snprintf(buf, sizeof(buf), "#$%04x", bytes[0] | (bytes[1] << 8));
            return buf;
        case AddressingMode::BASE_PAGE:
            snprintf(buf, sizeof(buf), "$%02x", bytes[0]);
            return buf;
        case AddressingMode::BASE_PAGE_X:
            snprintf(buf, sizeof(buf), "$%02x,x", bytes[0]);
            return buf;
        case AddressingMode::BASE_PAGE_Y:
            snprintf(buf, sizeof(buf), "$%02x,y", bytes[0]);
            return buf;
        case AddressingMode::ABSOLUTE:
            snprintf(buf, sizeof(buf), "$%04x", bytes[0] | (bytes[1] << 8));
            return buf;
        case AddressingMode::ABSOLUTE_X:
            snprintf(buf, sizeof(buf), "$%04x,x", bytes[0] | (bytes[1] << 8));
            return buf;
        case AddressingMode::ABSOLUTE_Y:
            snprintf(buf, sizeof(buf), "$%04x,y", bytes[0] | (bytes[1] << 8));
            return buf;
        case AddressingMode::ABSOLUTE_INDIRECT:
            snprintf(buf, sizeof(buf), "($%04x)", bytes[0] | (bytes[1] << 8));
            return buf;
        case AddressingMode::ABSOLUTE_X_INDIRECT:
            snprintf(buf, sizeof(buf), "($%04x,x)", bytes[0] | (bytes[1] << 8));
            return buf;
        case AddressingMode::BASE_PAGE_X_INDIRECT:
            snprintf(buf, sizeof(buf), "($%02x,x)", bytes[0]);
            return buf;
        case AddressingMode::BASE_PAGE_INDIRECT_Y:
            snprintf(buf, sizeof(buf), "($%02x),y", bytes[0]);
            return buf;
        case AddressingMode::BASE_PAGE_INDIRECT_Z:
            snprintf(buf, sizeof(buf), "($%02x),z", bytes[0]);
            return buf;
        case AddressingMode::FLAT_INDIRECT_Z:
            snprintf(buf, sizeof(buf), "[$%02x],z", bytes[0]);
            return buf;
        case AddressingMode::BASE_PAGE_INDIRECT_SP_Y:
            snprintf(buf, sizeof(buf), "($%02x,sp),y", bytes[0]);
            return buf;
        case AddressingMode::RELATIVE: {
            int8_t offset = (int8_t)bytes[0];
            uint32_t target = pc + 2 + offset;
            snprintf(buf, sizeof(buf), "$%04x", target & 0xFFFF);
            return buf;
        }
        case AddressingMode::RELATIVE16: {
            int16_t offset = (int16_t)(bytes[0] | (bytes[1] << 8));
            uint32_t target = pc + 2 + offset;
            snprintf(buf, sizeof(buf), "$%04x", target & 0xFFFF);
            return buf;
        }
        case AddressingMode::BASE_PAGE_RELATIVE: {
            int8_t rel = (int8_t)bytes[1];
            uint32_t target = pc + 3 + rel;
            snprintf(buf, sizeof(buf), "$%02x,$%04x", bytes[0], target & 0xFFFF);
            return buf;
        }
        case AddressingMode::STACK_RELATIVE:
            snprintf(buf, sizeof(buf), "$%02x,sp", bytes[0]);
            return buf;
        case AddressingMode::STACK_RELATIVE_INDIRECT_Y:
            snprintf(buf, sizeof(buf), "($%02x,sp),y", bytes[0]);
            return buf;
        case AddressingMode::LINEAR_ABSOLUTE:
            snprintf(buf, sizeof(buf), "$%06x",
                     bytes[0] | (bytes[1] << 8) | (bytes[2] << 16));
            return buf;
        case AddressingMode::LINEAR_ABSOLUTE_X:
            snprintf(buf, sizeof(buf), "$%06x,x",
                     bytes[0] | (bytes[1] << 8) | (bytes[2] << 16));
            return buf;
        case AddressingMode::LINEAR_ABSOLUTE_Y:
            snprintf(buf, sizeof(buf), "$%06x,y",
                     bytes[0] | (bytes[1] << 8) | (bytes[2] << 16));
            return buf;
        default:
            return "";
    }
}

// ─── Display functions ──────────────────────────────────────────────────────

static void printFileHeader(const O45File& obj, const std::string& filename) {
    bool is32 = (obj.mode & O45_MODE_SIZE32) != 0;
    std::cout << std::endl;
    std::cout << filename << ":     file format "
              << (is32 ? "o45-32" : "o65-16") << std::endl;
    printf("architecture: %s, ", cpuName(obj.cpuId));
    std::string flags;
    if (obj.mode & O45_MODE_SIZE32)  flags += ", SIZE32";
    if (obj.mode & O45_MODE_CPUEXT)  flags += ", CPUEXT";
    if (obj.mode & O45_MODE_BSSZERO) flags += ", BSSZERO";
    if (obj.mode & O45_MODE_PAGED)   flags += ", PAGED";
    if (obj.mode & O45_MODE_CHAIN)   flags += ", CHAIN";
    if (obj.mode & O45_MODE_SIMPLE)  flags += ", SIMPLE";
    printf("flags $%04x", obj.mode);
    if (!flags.empty()) std::cout << " (" << flags.substr(2) << ")";
    std::cout << std::endl;

    if (!obj.options.empty()) {
        for (const auto& opt : obj.options) {
            const char* name = "USER";
            switch (opt.type) {
                case OPT_FNAME:   name = "FNAME"; break;
                case OPT_OS:      name = "OS"; break;
                case OPT_ASM:     name = "ASM"; break;
                case OPT_AUTHOR:  name = "AUTHOR"; break;
                case OPT_CREATED: name = "CREATED"; break;
                case OPT_LINEINFO: name = "LINEINFO"; break;
                case OPT_DEBUG_SYMBOLS: name = "DEBUG_SYMBOLS"; break;
                case OPT_DEBUG_TYPES: name = "DEBUG_TYPES"; break;
                case OPT_DEBUG_VARS: name = "DEBUG_VARS"; break;
            }
            printf("  option: %s", name);
            bool isText = true;
            for (size_t i = 0; i < opt.data.size(); i++) {
                uint8_t c = opt.data[i];
                if (c == 0 && i == opt.data.size() - 1) continue;
                if (c < 0x20 || c > 0x7E) { isText = false; break; }
            }
            if (isText && !opt.data.empty()) {
                std::string s(opt.data.begin(), opt.data.end());
                if (!s.empty() && s.back() == '\0') s.pop_back();
                std::cout << " \"" << s << "\"";
            }
            std::cout << std::endl;
        }
    }
}

static void printSectionHeaders(const O45File& obj, const std::string& filename) {
    std::cout << std::endl;
    std::cout << filename << ":" << std::endl;
    std::cout << "Sections:" << std::endl;
    printf("Idx %-8s %-10s %-10s %-10s %-6s\n",
           "Name", "Size", "VMA", "Type", "Relocs");

    auto relocCount = [](const std::vector<uint8_t>& raw) -> size_t {
        return O45RelocDecoder::decode(raw).size();
    };

    int idx = 0;
    if (obj.tlen > 0) {
        printf("%3d %-8s %08X   %08X   %-10s %zu\n",
               idx++, "TEXT", obj.tlen, obj.tbase, "CODE",
               relocCount(obj.textRelocs));
    }
    if (obj.dlen > 0) {
        printf("%3d %-8s %08X   %08X   %-10s %zu\n",
               idx++, "DATA", obj.dlen, obj.dbase, "DATA",
               relocCount(obj.dataRelocs));
    }
    if (obj.blen > 0) {
        printf("%3d %-8s %08X   %08X   %-10s %d\n",
               idx++, "BSS", obj.blen, obj.bbase, "NOBITS", 0);
    }
    if (obj.zlen > 0) {
        printf("%3d %-8s %08X   %08X   %-10s %d\n",
               idx++, "ZP", obj.zlen, obj.zbase, "NOBITS", 0);
    }
    // Per-function/data sections (OPT_SECTIONS) ln45 keeps or drops as a whole
    if (!obj.sections.empty()) {
        static const char* segName[] = {"?", "?", "TEXT", "DATA", "BSS", "ZP"};
        std::cout << "Link sections (" << obj.sections.size() << "; the rest of each segment is kept with any of them):" << std::endl;
        printf("Idx %-5s %-10s %-10s %-5s %s\n", "Seg", "Offset", "Size", "Align", "Name");
        for (size_t i = 0; i < obj.sections.size(); i++) {
            const auto& sc = obj.sections[i];
            std::string cond;   // (.linkif: kept only when another object defines the name)
            for (const auto& c : obj.sectConds) if (c.section == i) cond = " [linkif " + c.name + "]";
            printf("%3zu %-5s %08X   %08X   %-5u %s%s%s\n", i, sc.segId <= 5 ? segName[sc.segId] : "?",
                   sc.offset, sc.length, 1u << sc.alignLog2, sc.name.c_str(), sc.keep ? " [keep]" : "", cond.c_str());
        }
    }
}

static void printSymbolTable(const O45File& obj, const std::string& filename) {
    std::cout << std::endl;
    std::cout << "SYMBOL TABLE (" << filename << "):" << std::endl;

    for (const auto& imp : obj.imports) {
        printf("         U %s\n", imp.name.c_str());
    }
    for (const auto& exp : obj.exports) {
        char letter = exp.isWeak() ? 'W' : segmentLetter(exp.segmentId());
        printf("%08X %c %s", exp.offset, letter, exp.name.c_str());
        if (exp.hasFuncAttr) {
            printf("  %s", formatFuncAttr(exp.funcAttr).c_str());
        }
        printf("\n");
    }

    if (obj.imports.empty() && obj.exports.empty()) {
        std::cout << "no symbols" << std::endl;
    }
}

static void printRelocations(const O45File& obj, const std::string& filename) {
    auto printRelocs = [&](const std::vector<uint8_t>& raw, const char* segLabel) {
        auto relocs = O45RelocDecoder::decode(raw);
        if (relocs.empty()) return;
        std::cout << std::endl;
        printf("RELOCATION RECORDS FOR [%s] (%s):\n", segLabel, filename.c_str());
        printf("%-10s %-12s %-8s %s\n", "OFFSET", "TYPE", "SEGMENT", "SYMBOL");
        for (const auto& r : relocs) {
            printf("%08X   %-12s %-8s",
                   r.offset, relocTypeName((uint8_t)r.type),
                   segmentName((uint8_t)r.segment));
            if (r.segment == SEG_EXTERNAL) {
                if (r.symbolIndex < obj.imports.size()) {
                    std::cout << " " << obj.imports[r.symbolIndex].name;
                } else {
                    printf(" [index %u]", r.symbolIndex);
                }
            }
            if (o45RelocHasExtra(r.type)) {
                printf("  extra=$%02x", r.extra);
            }
            std::cout << std::endl;
        }
    };

    printRelocs(obj.textRelocs, "TEXT");
    printRelocs(obj.dataRelocs, "DATA");
}

static void hexDump(const std::vector<uint8_t>& body, uint32_t base,
                    const std::string& label) {
    if (body.empty()) return;
    std::cout << std::endl;
    std::cout << "Contents of section " << label << ":" << std::endl;
    for (size_t i = 0; i < body.size(); i += 16) {
        printf(" %04x ", (unsigned)(base + i));
        for (size_t j = 0; j < 16; j++) {
            if (i + j < body.size()) printf("%02x", body[i + j]);
            else printf("  ");
            if (j % 4 == 3) printf(" ");
        }
        printf(" ");
        for (size_t j = 0; j < 16 && i + j < body.size(); j++) {
            uint8_t c = body[i + j];
            printf("%c", (c >= 0x20 && c < 0x7F) ? c : '.');
        }
        printf("\n");
    }
}

static void printSectionContents(const O45File& obj) {
    hexDump(obj.textBody, obj.tbase, "TEXT");
    hexDump(obj.dataBody, obj.dbase, "DATA");
}

// ─── BASIC SYS stub detection ───────────────────────────────────────────────

// Detect a BASIC SYS stub at the start of a PRG body.
// Format: next-line-ptr(2) + line-number(2) + $9E(SYS) + ASCII digits + $00 + $00 $00
// Returns the stub size in bytes (0 if no stub detected), and fills sysAddr
// with the parsed SYS target address.
static size_t detectBasicStub(const std::vector<uint8_t>& body, uint32_t base,
                               uint32_t& sysAddr) {
    // Minimum stub: 2(next) + 2(line#) + 1($9E) + 1(digit) + 1(NUL) + 2(end) = 9
    if (body.size() < 9) return 0;
    // BASIC SYS token must be at offset 4
    if (body[4] != 0x9E) return 0;

    // Extract ASCII digits after the SYS token
    size_t i = 5;
    // Skip optional space after SYS token
    if (i < body.size() && body[i] == 0x20) i++;
    size_t digitStart = i;
    while (i < body.size() && body[i] >= '0' && body[i] <= '9') i++;
    if (i == digitStart) return 0;  // no digits found

    // Must be followed by $00 (end of BASIC line)
    if (i >= body.size() || body[i] != 0x00) return 0;
    i++;
    // Must be followed by $00 $00 (end of BASIC program)
    if (i + 1 >= body.size() || body[i] != 0x00 || body[i + 1] != 0x00) return 0;
    size_t stubSize = i + 2;

    // Verify next-line pointer is consistent (points to end-of-program marker)
    uint16_t nextLine = body[0] | (body[1] << 8);
    if (nextLine != base + stubSize - 2) return 0;

    // Parse the SYS address
    std::string digits(body.begin() + digitStart, body.begin() + digitStart + (i - 1 - digitStart));
    try {
        sysAddr = (uint32_t)std::stoul(digits);
    } catch (...) {
        return 0;
    }
    return stubSize;
}

// ─── Disassembly ────────────────────────────────────────────────────────────

// One section's labels: the exports defined in it (not those of the other
// sections or absolute ones, which would land at their numbers in it, #354)
static std::map<uint32_t, std::string> sectionSymbols(const O45File& obj, uint8_t seg) {
    std::map<uint32_t, std::string> syms;
    uint32_t base = seg == SEG_TEXT ? obj.tbase : obj.dbase;
    for (const auto& exp : obj.exports)
        if (exp.segmentId() == seg && !syms.count(base + exp.offset)) syms[base + exp.offset] = exp.name;
    return syms;
}

// What each relocated operand refers to, by the address of its first byte:
// the relocation's own symbol (an import, or the export of the target
// segment at or below the placeholder's address), not whatever symbol has
// the placeholder's value (#354)
static std::map<uint32_t, std::string> relocationNames(const O45File& obj, const std::vector<uint8_t>& raw,
                                                       const std::vector<uint8_t>& body, uint32_t base) {
    std::map<uint32_t, std::string> names;
    auto word = [&](uint32_t o) -> uint32_t { return o + 1 < body.size() ? body[o] | (body[o + 1] << 8) : 0; };
    auto plus = [](std::string n, int32_t k) {
        if (k == 0) return n;
        char b[16];
        snprintf(b, sizeof b, k > 0 ? "+%d" : "%d", k);
        return n + b;
    };
    for (const auto& r : O45RelocDecoder::decode(raw)) {
        if (r.offset >= body.size()) continue;
        // the value the placeholder holds (a full one where the type keeps it)
        uint32_t v;
        const char* part = "";   // (" lo" / " hi": a byte of it)
        switch (r.type) {
            case R_WORD: v = word(r.offset); break;
            case R_LOW: v = body[r.offset]; part = " lo"; break;
            case R_LOWX: v = body[r.offset] | (r.extra << 8); part = " lo"; break;
            case R_HIGH: v = (body[r.offset] << 8) | r.extra; part = " hi"; break;
            case R_LINEAR24: case R_LINEAR32: case R_SEGADR:
                v = word(r.offset) | (r.offset + 2 < body.size() ? body[r.offset + 2] << 16 : 0); break;
            default: continue;
        }
        std::string n;
        if (r.segment == SEG_EXTERNAL) {
            if (r.symbolIndex >= obj.imports.size()) continue;
            // (a byte keeps only part of the addend: named without it)
            n = r.type == R_LOW ? obj.imports[r.symbolIndex].name : plus(obj.imports[r.symbolIndex].name, (int16_t)v);
        } else {
            uint32_t sb = 0;
            const char* sn = "?";
            switch (r.segment) {
                case SEG_TEXT: sb = obj.tbase; sn = "TEXT"; break;
                case SEG_DATA: sb = obj.dbase; sn = "DATA"; break;
                case SEG_BSS:  sb = obj.bbase; sn = "BSS"; break;
                case SEG_ZP:   sb = obj.zbase; sn = "ZP"; break;
                default: continue;
            }
            if (r.type == R_LOW) {
                names[base + r.offset] = std::string("<") + sn + "> lo";   // (the low byte of an address in it)
                continue;
            }
            // (the export at or before it, plus the offset: a static has no
            // symbol, so one shows as the export before it)
            int64_t off = (int64_t)v - sb, best = -1;
            for (const auto& e : obj.exports)
                if (e.segmentId() == r.segment && (int64_t)e.offset <= off &&
                    ((int64_t)e.offset > best || ((int64_t)e.offset == best && e.name < n))) {
                    best = e.offset;
                    n = e.name;
                }
            if (best < 0) {
                char b[24];
                snprintf(b, sizeof b, "%s+$%x", sn, (unsigned)off);
                n = b;
            } else {
                n = plus(n, (int32_t)(off - best));
            }
        }
        names[base + r.offset] = "<" + n + ">" + part;
    }
    return names;
}

// Parse symbols from a linker map file (ln45 -M output).
// Looks for the "Symbols (by address)" section and parses lines like:
//   $200D  _main                          main_jmp.o45  [uses:- clob:- ...]
// Parse TEXT segment end address from map file Memory Layout section
static uint32_t loadMapTextEnd(const std::string& mapFile) {
    std::ifstream in(mapFile);
    if (!in.is_open()) return 0;
    std::string line;
    while (std::getline(in, line)) {
        // Look for: "  TEXT   $XXXX - $YYYY  (N bytes)"
        if (line.find("TEXT") != std::string::npos && line.find('$') != std::string::npos) {
            size_t dash = line.find('-');
            if (dash == std::string::npos) continue;
            size_t dollar = line.find('$', dash);
            if (dollar == std::string::npos) continue;
            try {
                uint32_t endAddr = (uint32_t)std::stoul(line.substr(dollar + 1), nullptr, 16);
                return endAddr + 1; // end is inclusive, return exclusive
            } catch (...) {}
        }
    }
    return 0;
}

static std::map<uint32_t, std::string> loadMapSymbols(const std::string& mapFile) {
    std::map<uint32_t, std::string> syms;
    std::ifstream in(mapFile);
    if (!in.is_open()) {
        std::cerr << "objdump45: warning: cannot open map file: " << mapFile << std::endl;
        return syms;
    }

    bool inSymbols = false;
    std::string line;
    while (std::getline(in, line)) {
        if (line.find("Symbols (by address)") != std::string::npos) {
            inSymbols = true;
            std::getline(in, line); // skip "----" underline
            continue;
        }
        if (inSymbols) {
            // Empty line or next section header ends the symbol block
            if (line.empty() || (!line.empty() && line[0] != ' ')) {
                break;
            }
            // Parse: "  $XXXX  name  ..."
            std::istringstream iss(line);
            std::string addrStr, name;
            iss >> addrStr >> name;
            if (addrStr.empty() || addrStr[0] != '$' || name.empty()) continue;
            try {
                uint32_t addr = (uint32_t)std::stoul(addrStr.substr(1), nullptr, 16);
                syms[addr] = name;
            } catch (...) {
                continue;
            }
        }
    }
    return syms;
}

// Source line info: address → (file, line)
struct SourceLineEntry {
    std::string file;
    int line;
};
using SourceLineMap = std::map<uint32_t, SourceLineEntry>;

// The resident functions (as symbols) and source lines of ln45 -g's debug
// file (<program>.dbg, #202): what the map gives, when there is no map
static bool loadDebugFile(const std::string& path, std::map<uint32_t, std::string>& symbols,
                          std::map<uint32_t, struct SourceLineEntry>& lines);

// Parse "Source Lines" section from a linker map file
static SourceLineMap loadMapSourceLines(const std::string& mapFile) {
    SourceLineMap lines;
    std::ifstream in(mapFile);
    if (!in.is_open()) return lines;

    bool inSection = false;
    std::string line;
    while (std::getline(in, line)) {
        if (line.find("Source Lines") != std::string::npos) {
            inSection = true;
            std::getline(in, line); // skip "----" underline
            continue;
        }
        if (inSection) {
            if (line.empty() || line[0] != ' ') break;
            // Parse: "  $XXXX  file.c:NN"
            std::istringstream iss(line);
            std::string addrStr, fileLine;
            iss >> addrStr >> fileLine;
            if (addrStr.empty() || addrStr[0] != '$' || fileLine.empty()) continue;
            auto colon = fileLine.rfind(':');
            if (colon == std::string::npos) continue;
            try {
                uint32_t addr = (uint32_t)std::stoul(addrStr.substr(1), nullptr, 16);
                std::string file = fileLine.substr(0, colon);
                int lineNum = std::stoi(fileLine.substr(colon + 1));
                lines[addr] = {file, lineNum};
            } catch (...) { continue; }
        }
    }
    return lines;
}

// -g: an object's debug information (#202): its source files and line
// table, the struct / union layouts and the variables with their locations
static void printDebugInfo(const O45File& obj, const std::string& filename) {
    std::cout << std::endl << filename << ":" << std::endl << "Debug information:" << std::endl;
    std::cout << "  Source files:" << std::endl;
    for (size_t i = 0; i < obj.lineFiles.size(); i++) printf("    %zu  %s\n", i, obj.lineFiles[i].c_str());
    std::cout << "  Lines (text offset  file:line):" << std::endl;
    for (const auto& li : obj.lineInfos)
        printf("    %04x  %s:%u\n", li.textOffset,
               li.fileIndex < obj.lineFiles.size() ? obj.lineFiles[li.fileIndex].c_str() : "?", li.line);
    std::cout << "  Types:" << std::endl;
    for (const auto& t : obj.debugTypes) {
        std::istringstream ws(t);
        std::string kind, name, size, m;
        ws >> kind >> name >> size;
        printf("    %s %s (%s bytes)\n", kind.c_str(), name.c_str(), size.c_str());
        while (ws >> m) {
            size_t at = m.find('@'), colon = m.find(':', at);
            if (at == std::string::npos || colon == std::string::npos) continue;
            printf("      %-16s +%-8s %s\n", m.substr(0, at).c_str(), m.substr(at + 1, colon - at - 1).c_str(),
                   m.substr(colon + 1).c_str());
        }
    }
    std::cout << "  Functions (label  location  length):" << std::endl;
    for (const auto& v : obj.debugVars) {
        std::istringstream ws(v);
        std::string kind, name, loc, len;
        ws >> kind >> name >> loc >> len;
        if (kind == "func") printf("    %-26s %-16s %s\n", name.c_str(), loc.c_str(), len.c_str());
    }
    std::cout << "  Variables (kind  scope  name  type  location):" << std::endl;
    for (const auto& v : obj.debugVars) {
        std::istringstream ws(v);
        std::string kind, scope, name, type, loc;
        ws >> kind >> scope >> name >> type >> loc;
        if (kind == "func") continue;
        printf("    %-7s %-18s %-14s %-16s %s\n", kind.c_str(), scope.c_str(), name.c_str(), type.c_str(), loc.c_str());
    }
}

static bool loadDebugFile(const std::string& path, std::map<uint32_t, std::string>& symbols,
                          std::map<uint32_t, SourceLineEntry>& lines) {
    std::ifstream in(path);
    if (!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    Json root;
    if (!Json::parse(text, root) || root.kind != Json::OBJ) {
        std::cerr << "objdump45: " << path << ": not a debug file" << std::endl;
        return false;
    }
    std::vector<std::string> files;
    if (const Json* f = root.at("files"))
        for (const auto& v : f->arr) files.push_back(v.str);
    if (const Json* l = root.at("lines"))
        for (const auto& e : l->arr) {
            if (e.arr.size() < 3 || (e.arr.size() > 3 && e.arr[3].kind != Json::NUL)) continue;   // (an overlay's)
            uint32_t a = (uint32_t)e.arr[0].num;
            size_t fi = (size_t)e.arr[1].num;
            if (!lines.count(a)) lines[a] = {fi < files.size() ? files[fi] : "?", (int)e.arr[2].num};
        }
    if (const Json* fs = root.at("functions"))
        for (const auto& f : fs->arr) {
            const Json *n = f.at("name"), *st = f.at("start"), *ov = f.at("overlay");
            if (!n || !st || (ov && ov->kind != Json::NUL)) continue;
            if (!symbols.count((uint32_t)st->num)) symbols[(uint32_t)st->num] = n->str;
        }
    return true;
}

// Build source line map from .o45 line info
static SourceLineMap buildSourceLineMap(const O45File& obj) {
    SourceLineMap lines;
    for (const auto& li : obj.lineInfos) {
        std::string file;
        if (li.fileIndex < obj.lineFiles.size())
            file = obj.lineFiles[li.fileIndex];
        uint32_t addr = obj.tbase + li.textOffset;
        if (lines.find(addr) == lines.end())
            lines[addr] = {file, (int)li.line};
    }
    return lines;
}

// Cache for reading source file lines on demand
static std::map<std::string, std::vector<std::string>> sourceFileCache_;

static std::string getSourceLine(const std::string& file, int lineNum) {
    auto it = sourceFileCache_.find(file);
    if (it == sourceFileCache_.end()) {
        std::vector<std::string> fileLines;
        std::ifstream in(file);
        if (in.is_open()) {
            std::string l;
            while (std::getline(in, l)) fileLines.push_back(l);
        }
        it = sourceFileCache_.emplace(file, std::move(fileLines)).first;
    }
    if (lineNum >= 1 && lineNum <= (int)it->second.size())
        return it->second[lineNum - 1];
    return "";
}

// ─── Symbol files (-S, #144) ────────────────────────────────────────────────
// The names a symbol file gives addresses (ROM routines, I/O registers): an
// operand that is one of them is shown by its name (jsr CHROUT ; $ffd2), and
// a disassembled address that has one is labelled with it. The program's own
// symbols (an object's, a map's, a debug file's) come first.
static std::map<uint32_t, std::string> g_fileSyms;

// --cycles (#144): a cycle count per instruction; the 45GS02's speed
// (--cycles=40, 3.5, 2 or 1). --vice: lines as VICE's monitor shows them
static bool g_cycles = false;
static cpucycles::Clock g_clock45 = cpucycles::Clock::Fast;
static bool g_vice = false;

// a quad instruction (the MEGA65 Book's name) in that mode: ca45 has it
// with this opcode (the book's modes only)
static bool quadModeOk(const std::string& q, AddressingMode mode, uint8_t op) {
    std::string c = q == "inq" ? "incq" : q == "deq" ? "decq" : q == "orq" ? "oraq" : q;
    return AssemblerOpcodeDatabase::getOpcode(c, mode) == op;
}

static cpucycles::Clock cycleClock(DisCpu cpu) {
    if (cpu == DisCpu::CPU6502 || cpu == DisCpu::CPU6510) return cpucycles::Clock::Nmos;
    if (cpu == DisCpu::CPU65CE02) return cpucycles::Clock::C65;
    return g_clock45;
}

static const char* clockName(cpucycles::Clock c) {
    switch (c) {
        case cpucycles::Clock::Nmos: return "the 6502";
        case cpucycles::Clock::Slow: return "the 45GS02 at 1/2 MHz";
        case cpucycles::Clock::C65:  return "the 45GS02 at 3.5 MHz / the 65CE02";
        default:                     return "the 45GS02 at 40 MHz";
    }
}

// "$addr NAME [comment]" (also 0xaddr, or plain hex), VICE's "al C:addr .name",
// or "NAME = $addr"; # and ; start comment lines. false: cannot be read
static bool loadSymbolFile(const std::string& path, std::map<uint32_t, std::string>& out, std::string& error) {
    std::ifstream in(path);
    if (!in) { error = "cannot read " + path; return false; }
    auto number = [](std::string t, uint32_t& v) -> bool {
        int radix = 16;
        if (!t.empty() && t[0] == '$') t = t.substr(1);
        else if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) t = t.substr(2);
        else if (t.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return false;
        if (t.empty() || t.size() > 8 || t.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return false;
        v = (uint32_t)std::stoul(t, nullptr, radix);
        return true;
    };
    auto isName = [](const std::string& n) {
        if (n.empty() || !(std::isalpha((unsigned char)n[0]) || n[0] == '_' || n[0] == '.')) return false;
        for (char c : n) if (!(std::isalnum((unsigned char)c) || c == '_' || c == '.')) return false;
        return true;
    };
    std::string line;
    int lineNo = 0;
    while (std::getline(in, line)) {
        lineNo++;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t f = line.find_first_not_of(" \t");
        if (f == std::string::npos || line[f] == '#' || line[f] == ';') continue;
        std::istringstream ls(line);
        std::string a, b, c;
        ls >> a >> b;
        uint32_t v;
        if (a == "al" && ls >> c) {                       // VICE: al C:ffd2 .chrout
            size_t colon = b.find(':');
            std::string addr = colon == std::string::npos ? b : b.substr(colon + 1);
            if (!c.empty() && c[0] == '.') c = c.substr(1);
            if (number(addr, v) && isName(c)) { out[v] = c; continue; }
        } else if (b == "=" || (b.size() > 1 && b[0] == '=') || (a.find('=') != std::string::npos)) {
            std::string rest = line.substr(f);           // NAME = $addr
            size_t eq = rest.find('=');
            std::string n = rest.substr(0, eq), val = rest.substr(eq + 1);
            n.erase(n.find_last_not_of(" \t") + 1);
            std::istringstream vs(val);
            std::string vt;
            vs >> vt;
            if (isName(n) && number(vt, v)) { out[v] = n; continue; }
        } else if (number(a, v) && isName(b)) {          // $addr NAME [comment]
            out[v] = b;
            continue;
        }
        error = path + ":" + std::to_string(lineNo) + ": not a symbol line (\"$addr NAME\", \"al C:addr .name\" or \"NAME = $addr\")";
        return false;
    }
    return true;
}

// argv[0], for selfpath when the platform has no /proc/self/exe (#503)
static const char* selfArgv0 = nullptr;

// -S NAME without a file of that name: lib/symbols/NAME.sym beside the tools
// (the build tree, or an installed one's lib/cc45/symbols)
static std::string shippedSymbolFile(const std::string& name) {
    if (name.find('/') != std::string::npos) return "";
    std::string bin = selfpath::exeDir(selfArgv0);   // (#503)
    if (bin.empty()) return "";
    for (const char* d : {"../lib/symbols/", "../lib/cc45/symbols/"}) {
        std::string p = bin + d + name + ".sym";
        if (std::ifstream(p)) return p;
    }
    return "";
}

// --html / --json (#201): the disassembly as records instead of text
struct DisRec {
    char t = 0;             // 'L' a label, 'S' a source line, 'I' an instruction, 'B' a byte
    uint32_t a = 0;         // its address
    std::string name;       // L: the label; S: the file
    int line = 0;           // S: the line
    std::string text;       // S: the line's text
    std::string bytes, m, op, note, cyc;   // I / B
    long target = -1;       // I: the address a branch, jump or call goes to
    bool undoc = false;
};
static std::vector<DisRec>* g_sink = nullptr;

static void disassembleSection(const std::vector<uint8_t>& body, uint32_t base,
                               const char* sectionName,
                               const std::map<uint8_t, OpcodeInfo>& opcodeTable,
                               const std::map<uint32_t, std::string>& symbols,
                               const std::string& filename,
                               const SourceLineMap& sourceLines = {},
                               const std::map<uint32_t, std::string>* relocNames = nullptr,
                               DisCpu cpu = DisCpu::CPU45GS02, const char* note = nullptr) {
    if (body.empty()) return;
    if (!g_vice && !g_sink) {
        std::cout << std::endl;
        printf("Disassembly of section %s (%s):\n", sectionName, filename.c_str());
        if (note) printf("; %s\n", note);
        if (g_cycles)
            printf("; cycles: %s; n/m: a branch not taken / taken; *: one more when a page is crossed\n",
                   clockName(cycleClock(cpu)));
    }
    LOG_INFO("objdump45", sectionName << ": decoded for the " << disCpuName(cpu));

    int lastSourceLine = -1;
    std::string lastSourceFile;

    size_t i = 0;
    while (i < body.size()) {
        uint32_t pc = base + (uint32_t)i;

        // Print label if a symbol exists at this address (else a symbol file's name)
        auto symIt = symbols.find(pc);
        if (g_vice) {
            // (no labels or source lines: VICE's lines only)
        } else if (g_sink && (symIt != symbols.end() || g_fileSyms.count(pc))) {
            DisRec r;
            r.t = 'L';
            r.a = pc;
            r.name = symIt != symbols.end() ? symIt->second : g_fileSyms.at(pc);
            g_sink->push_back(r);
        } else if (symIt != symbols.end()) {
            std::cout << std::endl;
            printf("%08x <%s>:\n", pc, symIt->second.c_str());
        } else if (g_fileSyms.count(pc)) {
            std::cout << std::endl;
            printf("%08x <%s>:\n", pc, g_fileSyms.at(pc).c_str());
        }

        // Print source line comment when location changes (range-based lookup)
        if (!sourceLines.empty() && !g_vice) {
            auto slIt = sourceLines.upper_bound(pc);
            if (slIt != sourceLines.begin()) {
                --slIt; // most recent entry at or before pc
                if (slIt->second.line != lastSourceLine || slIt->second.file != lastSourceFile) {
                    lastSourceFile = slIt->second.file;
                    lastSourceLine = slIt->second.line;
                    std::string srcText = getSourceLine(lastSourceFile, lastSourceLine);
                    size_t start = srcText.find_first_not_of(" \t");
                    if (start != std::string::npos) srcText = srcText.substr(start);
                    if (g_sink) {
                        DisRec r;
            r.t = 'S';
                        r.a = pc; r.name = lastSourceFile; r.line = lastSourceLine; r.text = srcText;
                        g_sink->push_back(r);
                    } else printf("; %s:%d  %s\n", lastSourceFile.c_str(), lastSourceLine, srcText.c_str());
                }
            }
        }

        // the 45GS02's 32-bit instructions: NEG NEG ($42 $42) before one
        // that has a Q form in that mode (ldq, stq, adcq, cmpq, aslq, ...: the
        // MEGA65 Book's names and modes; another mode stays neg, neg and the instruction)
        size_t pre = 0;
        std::string qname;
        if (cpu == DisCpu::CPU45GS02 && i + 2 < body.size() && body[i] == 0x42 && body[i + 1] == 0x42) {
            size_t q = i + 2;   // (past a NOP: ldq [$nn],z)
            if (body[q] == 0xEA && q + 1 < body.size()) {
                auto f = opcodeTable.find(body[q + 1]);
                if (f != opcodeTable.end() && f->second.mode == AddressingMode::BASE_PAGE_INDIRECT_Z) q++;
            }
            auto qit = opcodeTable.find(body[q]);
            if (qit != opcodeTable.end()) {
                std::string m = qit->second.mnemonic;
                std::transform(m.begin(), m.end(), m.begin(), ::tolower);
                static const std::map<std::string, std::string> qform = {
                    {"lda", "ldq"}, {"sta", "stq"}, {"cmp", "cmpq"}, {"ora", "orq"}, {"inc", "inq"}, {"dec", "deq"},
                    {"adc", "adcq"}, {"sbc", "sbcq"}, {"and", "andq"}, {"eor", "eorq"}, {"bit", "bitq"},
                    {"asl", "aslq"}, {"lsr", "lsrq"}, {"rol", "rolq"}, {"ror", "rorq"}, {"asr", "asrq"}};
                uint8_t qop = body[q];
                auto q = qform.find(m);
                if (q != qform.end() && quadModeOk(q->second, qit->second.mode, qop)) {
                    pre = 2;
                    qname = q->second;
                }
            }
        }
        // the 45GS02's flat-memory form: NOP ($EA) before a ($nn),z instruction
        // makes it [$nn],z (a 32-bit pointer); after NEG NEG too (ldq [$nn],z)
        bool flat = false;
        if (cpu == DisCpu::CPU45GS02 && i + pre + 2 < body.size() && body[i + pre] == 0xEA) {
            auto fit = opcodeTable.find(body[i + pre + 1]);
            if (fit != opcodeTable.end() && fit->second.mode == AddressingMode::BASE_PAGE_INDIRECT_Z &&
                (pre || fit->second.mnemonic != "eom")) {
                flat = true;
                pre++;
            }
        }
        uint8_t opcode = body[i + pre];
        auto it = opcodeTable.find(opcode);

        if (it == opcodeTable.end()) {
            // Unknown opcode — emit as .byte
            if (g_sink) {
                DisRec r;
            r.t = 'B';
                char x[4]; snprintf(x, sizeof x, "%02x", opcode);
                r.a = pc; r.bytes = x;
                g_sink->push_back(r);
            } else if (g_vice) printf(".C:%04x  %02X          .BYTE $%02X\n", pc, opcode, opcode);
            else printf("    %04x:\t%02x          \t%s.byte\t$%02x\n", pc, opcode, g_cycles ? "\t" : "", opcode);
            i++;
            continue;
        }

        const OpcodeInfo& info = it->second;
        int opSize = operandSize(info.mode);
        int instrSize = (int)pre + 1 + opSize;

        // Check if we have enough bytes
        if (i + instrSize > body.size()) {
            // Not enough bytes — dump remainder as .byte
            for (size_t j = i; j < body.size(); j++) {
                if (g_sink) {
                    DisRec r;
            r.t = 'B';
                    char x[4]; snprintf(x, sizeof x, "%02x", body[j]);
                    r.a = (uint32_t)(base + j); r.bytes = x;
                    g_sink->push_back(r);
                } else if (g_vice) printf(".C:%04x  %02X          .BYTE $%02X\n", (unsigned)(base + j), body[j], body[j]);
                else printf("    %04x:\t%02x          \t%s.byte\t$%02x\n",
                            (unsigned)(base + j), body[j], g_cycles ? "\t" : "", body[j]);
            }
            break;
        }

        // Format hex bytes column (the instruction's bytes, padded)
        char hexCol[24];
        {
            std::string h;
            for (int b = 0; b < instrSize; b++) {
                char x[4];
                snprintf(x, sizeof(x), b ? " %02x" : "%02x", body[i + b]);
                h += x;
            }
            if (instrSize < 4) while (h.size() < 12) h += ' ';   // (the widths before)
            snprintf(hexCol, sizeof(hexCol), "%s", h.c_str());
        }

        size_t o = i + pre;     // the instruction after any prefix
        const uint8_t* operandBytes = (opSize > 0) ? &body[o + 1] : nullptr;
        std::string operand = formatOperand(flat ? AddressingMode::FLAT_INDIRECT_Z : info.mode, operandBytes, opSize, pc);

        // Annotate operands with symbol names where the address matches (in
        // an object: a relocated operand by its relocation, any other by none)
        std::string annotation;
        if (relocNames && opSize > 0 && info.mode != AddressingMode::RELATIVE &&
            info.mode != AddressingMode::RELATIVE16 && info.mode != AddressingMode::BASE_PAGE_RELATIVE) {
            for (int b = 0; b < opSize && annotation.empty(); b++) {
                auto rn = relocNames->find(pc + (uint32_t)pre + 1 + b);
                if (rn != relocNames->end()) annotation = "\t; " + rn->second;
            }
        } else if (info.mode == AddressingMode::RELATIVE ||
            info.mode == AddressingMode::RELATIVE16) {
            uint32_t target;
            if (info.mode == AddressingMode::RELATIVE) {
                int8_t offset = (int8_t)body[o + 1];
                target = pc + (uint32_t)pre + 2 + offset;
            } else {
                int16_t offset = (int16_t)(body[o + 1] | (body[o + 2] << 8));
                target = pc + (uint32_t)pre + 2 + offset;     // as formatOperand: from pc + 2
            }
            target &= 0xFFFF;
            auto tgtSym = symbols.find(target);
            if (tgtSym != symbols.end()) {
                annotation = "\t; <" + tgtSym->second + ">";
            }
        } else if (info.mode == AddressingMode::ABSOLUTE ||
                   info.mode == AddressingMode::ABSOLUTE_X ||
                   info.mode == AddressingMode::ABSOLUTE_Y ||
                   info.mode == AddressingMode::ABSOLUTE_INDIRECT ||
                   info.mode == AddressingMode::ABSOLUTE_X_INDIRECT) {
            uint32_t target = body[o + 1] | (body[o + 2] << 8);
            auto tgtSym = symbols.find(target);
            if (tgtSym != symbols.end()) {
                annotation = "\t; <" + tgtSym->second + ">";
            }
        } else if (info.mode == AddressingMode::IMMEDIATE16) {
            uint32_t val = body[o + 1] | (body[o + 2] << 8);
            auto tgtSym = symbols.find(val);
            if (tgtSym != symbols.end()) {
                annotation = "\t; <" + tgtSym->second + ">";
            }
        } else if (info.mode == AddressingMode::BASE_PAGE_RELATIVE) {
            int8_t rel = (int8_t)body[o + 2];
            uint32_t target = (pc + 3 + rel) & 0xFFFF;
            auto tgtSym = symbols.find(target);
            if (tgtSym != symbols.end()) {
                annotation = "\t; <" + tgtSym->second + ">";
            }
        }

        // a symbol file's name for the address the operand names (not an
        // immediate), when the program has none there: jsr CHROUT ; $ffd2
        if (!g_fileSyms.empty() && annotation.empty() && opSize > 0 && info.mode != AddressingMode::IMMEDIATE &&
            info.mode != AddressingMode::IMMEDIATE16 && info.mode != AddressingMode::BASE_PAGE_RELATIVE) {
            uint32_t addr;
            char hex[8];
            if (info.mode == AddressingMode::RELATIVE || info.mode == AddressingMode::RELATIVE16) {
                int off = info.mode == AddressingMode::RELATIVE ? (int8_t)body[o + 1]
                                                                : (int16_t)(body[o + 1] | (body[o + 2] << 8));
                addr = (pc + (uint32_t)pre + 2 + off) & 0xFFFF;
                snprintf(hex, sizeof hex, "$%04x", addr);
            } else if (opSize == 1) {
                addr = body[o + 1];
                snprintf(hex, sizeof hex, "$%02x", addr);
            } else {
                addr = body[o + 1] | (body[o + 2] << 8);
                snprintf(hex, sizeof hex, "$%04x", addr);
            }
            auto fs = g_fileSyms.find(addr);
            size_t at = operand.find(hex);
            if (fs != g_fileSyms.end() && !symbols.count(addr) && at != std::string::npos) {
                operand = operand.substr(0, at) + fs->second + operand.substr(at + strlen(hex));
                annotation = std::string("\t; ") + hex;
            }
        }
        std::string mnemonic = qname.empty() ? info.mnemonic : qname;
        std::string cycles;
        if (g_cycles) {
            std::string mn = info.mnemonic;
            std::transform(mn.begin(), mn.end(), mn.begin(), ::tolower);
            int prefix = (qname.empty() ? 0 : 2) + (flat ? 1 : 0);
            cycles = cpucycles::format(cpucycles::timing(cycleClock(cpu), opcode, mn, info.mode, prefix));
        }
        if (g_vice) {
            // .C:0801  A9 00       LDA #$00 (VICE's monitor: its byte columns, upper case)
            static const char* cols[] = {"%02X          ", "%02X %02X       ", "%02X %02X %02X    ",
                                         "%02X %02X %02X %02X ", "%02X%02X%02X %02X%02X "};
            const uint8_t* b = &body[i];
            char hx[32];
            if (instrSize > 5) {
                std::string h;
                for (int k = 0; k < instrSize; k++) { char x[4]; snprintf(x, sizeof x, "%02X", b[k]); h += x; }
                snprintf(hx, sizeof hx, "%s ", h.c_str());
            } else snprintf(hx, sizeof hx, cols[instrSize - 1], b[0], instrSize > 1 ? b[1] : 0, instrSize > 2 ? b[2] : 0,
                     instrSize > 3 ? b[3] : 0, instrSize > 4 ? b[4] : 0);
            std::string text = (info.undocumented ? "*" : "") + mnemonic + (operand.empty() ? "" : " " + operand);
            std::transform(text.begin(), text.end(), text.begin(), ::toupper);
            if (g_cycles) text += "  ; " + cycles;
            printf(".C:%04x  %s%s\n", pc, hx, text.c_str());
            i += instrSize;
            continue;
        }
        if (g_sink) {
            DisRec r;
            r.t = 'I';
            r.a = pc;
            for (int b = 0; b < instrSize; b++) {
                char x[4]; snprintf(x, sizeof x, b ? " %02x" : "%02x", body[i + b]);
                r.bytes += x;
            }
            r.m = mnemonic;
            std::transform(r.m.begin(), r.m.end(), r.m.begin(), ::tolower);
            r.op = operand;
            r.note = annotation;
            size_t semi = r.note.find("; ");
            if (semi != std::string::npos) r.note = r.note.substr(semi + 2);
            r.cyc = cycles;
            r.undoc = info.undocumented;
            // where it goes: a branch's target, a jmp / jsr's address
            if (info.mode == AddressingMode::RELATIVE)
                r.target = (pc + (uint32_t)pre + 2 + (int8_t)body[o + 1]) & 0xFFFF;
            else if (info.mode == AddressingMode::RELATIVE16)
                r.target = (pc + (uint32_t)pre + 2 + (int16_t)(body[o + 1] | (body[o + 2] << 8))) & 0xFFFF;
            else if (info.mode == AddressingMode::BASE_PAGE_RELATIVE)
                r.target = (pc + 3 + (int8_t)body[o + 2]) & 0xFFFF;
            else if (info.mode == AddressingMode::ABSOLUTE && (r.m == "jmp" || r.m == "jsr"))
                r.target = body[o + 1] | (body[o + 2] << 8);
            g_sink->push_back(r);
            i += instrSize;
            continue;
        }
        if (info.undocumented)
            annotation += annotation.empty() ? "\t; undocumented" : " (undocumented)";
        if (g_cycles) cycles += "\t";
        printf("    %04x:\t%s\t%s%s\t%s%s\n",
               pc, hexCol, cycles.c_str(), mnemonic.c_str(), operand.c_str(),
               annotation.c_str());

        i += instrSize;
    }
}

// ─── --source: assemblable ca45 source (#144) ──────────────────────────────
// The PRG or binary as ca45 source that assembles back to its bytes
// (ca45 out.s45 -o same.prg): the code reachable from its entry points
// (a BASIC stub's SYS target, else its start, and --entry) as instructions,
// labels L_xxxx (or the program's / a symbol file's name) at the targets
// inside it, the names outside it as equates; the rest (and --data ranges)
// as .byte. Where ca45 would assemble an instruction otherwise it is .byte
// with the instruction in a comment: a 16-bit branch whose target an 8-bit
// one reaches (ca45 picks the shorter), an undocumented 6510 opcode, the
// 65CE02's AUG. An absolute operand below $100 gets .abs (ca45 would use the
// base-page form). All of it between .noopt_start and .noopt_end; 6502/6510
// code under .cpu 6502.
struct SourceRange { uint32_t lo, hi; };   // [lo, hi]

static void writeSource(const std::vector<uint8_t>& body, uint32_t base, bool isPrg, size_t stubSize,
                        uint32_t sysTarget, const std::map<uint8_t, OpcodeInfo>& table, DisCpu cpu,
                        const std::map<uint32_t, std::string>& programSyms, const std::vector<SourceRange>& dataRanges,
                        const std::vector<uint32_t>& entries, const std::string& filename) {
    const uint32_t end = base + (uint32_t)body.size();
    auto inRange = [&](uint32_t a) { return a >= base && a < end; };
    auto isData = [&](uint32_t a) {
        if (a < base + stubSize) return true;
        for (const auto& r : dataRanges) if (a >= r.lo && a <= r.hi) return true;
        return false;
    };
    struct Ins { bool ok = false; int size = 1; int pre = 0; OpcodeInfo info; };
    // (the 45GS02's NEG NEG before an instruction with a Q form: one
    // instruction, ldq $12; the round trips of every mode check ca45 takes it)
    static const std::map<std::string, std::string> qform = {
        {"lda", "ldq"}, {"sta", "stq"}, {"cmp", "cmpq"}, {"ora", "orq"}, {"inc", "inq"}, {"dec", "deq"},
        {"adc", "adcq"}, {"sbc", "sbcq"}, {"and", "andq"}, {"eor", "eorq"}, {"bit", "bitq"},
        {"asl", "aslq"}, {"lsr", "lsrq"}, {"rol", "rolq"}, {"ror", "rorq"}, {"asr", "asrq"}};
    auto decode = [&](uint32_t a) {
        Ins in;
        size_t i = a - base;
        int pre = 0;
        std::string q;
        if (cpu == DisCpu::CPU45GS02 && i + 2 < body.size() && body[i] == 0x42 && body[i + 1] == 0x42) {
            auto qi = table.find(body[i + 2]);
            if (qi != table.end()) {
                std::string m = qi->second.mnemonic;
                std::transform(m.begin(), m.end(), m.begin(), ::tolower);
                auto f = qform.find(m);
                // (and that mode: ca45's opcode for the Q form there is this one)
                if (f != qform.end() && quadModeOk(f->second, qi->second.mode, body[i + 2])) {
                    pre = 2;
                    q = f->second;
                }
            }
        }
        auto it = table.find(body[i + pre]);
        if (it == table.end()) return in;
        int sz = pre + 1 + operandSize(it->second.mode);
        if (i + sz > body.size()) return in;
        in.ok = true;
        in.size = sz;
        in.pre = pre;
        in.info = it->second;
        if (pre) in.info.mnemonic = q;
        return in;
    };
    auto lower = [](std::string m) { std::transform(m.begin(), m.end(), m.begin(), ::tolower); return m; };
    // where a branch, jump or call goes (-1: nowhere known)
    auto target = [&](uint32_t a, const Ins& in) -> long {
        size_t i = a - base + in.pre;
        a += in.pre;
        switch (in.info.mode) {
        case AddressingMode::RELATIVE: return (long)((a + 2 + (int8_t)body[i + 1]) & 0xFFFF);
        case AddressingMode::RELATIVE16: return (long)((a + 2 + (int16_t)(body[i + 1] | body[i + 2] << 8)) & 0xFFFF);
        case AddressingMode::BASE_PAGE_RELATIVE: return (long)((a + 3 + (int8_t)body[i + 2]) & 0xFFFF);
        default: break;
        }
        std::string m = lower(in.info.mnemonic);
        if ((m == "jmp" || m == "jsr") && in.info.mode == AddressingMode::ABSOLUTE) return body[i + 1] | body[i + 2] << 8;
        return -1;
    };

    // the code: what the entry points reach
    std::vector<uint8_t> kind(body.size(), 0);   // 0 data, 1 an instruction's first byte, 2 its others
    std::vector<uint32_t> work;
    if (stubSize && inRange(sysTarget)) work.push_back(sysTarget);
    for (uint32_t e : entries) if (inRange(e)) work.push_back(e);
    if (work.empty() && !stubSize) work.push_back(base);
    while (!work.empty()) {
        uint32_t a = work.back();
        work.pop_back();
        while (inRange(a) && !isData(a) && kind[a - base] == 0) {
            Ins in = decode(a);
            if (!in.ok || in.info.undocumented && cpu == DisCpu::CPU6502) break;
            bool fits = true;
            for (int k = 0; k < in.size; k++)
                if (!inRange(a + k) || kind[a + k - base] || isData(a + k)) fits = false;
            if (!fits) break;
            kind[a - base] = 1;
            for (int k = 1; k < in.size; k++) kind[a + k - base] = 2;
            std::string m = lower(in.info.mnemonic);
            long t = target(a, in);
            if (t >= 0 && inRange((uint32_t)t)) work.push_back((uint32_t)t);
            if (m == "rts" || m == "rti" || m == "rtn" || m == "brk" || m == "bra" || m == "brl" || m == "jmp" ||
                in.info.mode == AddressingMode::NONE)
                break;
            a += in.size;
        }
    }

    // the names: a label where an operand points inside, an equate outside
    std::map<uint32_t, std::string> labels;     // at a unit's first byte
    std::map<uint32_t, std::string> equates;
    auto unitStart = [&](uint32_t a) {          // the instruction holding a (data: a itself)
        while (a > base && kind[a - base] == 2) a--;
        return a;
    };
    auto nameAt = [&](uint32_t a) -> std::string {
        auto p = programSyms.find(a);
        if (p != programSyms.end()) return p->second;
        auto f = g_fileSyms.find(a);
        if (f != g_fileSyms.end()) return f->second;
        return "";
    };
    auto valid = [](const std::string& n) {     // (a name ca45 takes: not a map's "file.c:12" or the like)
        if (n.empty() || !(std::isalpha((unsigned char)n[0]) || n[0] == '_')) return false;
        for (char c : n) if (!(std::isalnum((unsigned char)c) || c == '_' || c == '.')) return false;
        return true;
    };
    std::set<std::string> used;
    auto labelFor = [&](uint32_t a) -> std::string {   // a's operand text: L_xxxx, a name, +n
        uint32_t u = unitStart(a);
        if (!labels.count(u)) {
            std::string n = nameAt(u);
            if (!valid(n) || used.count(n)) {
                char b[16];
                snprintf(b, sizeof b, "L_%04X", u);
                n = b;
            }
            used.insert(n);
            labels[u] = n;
        }
        return labels[u] + (a == u ? "" : "+" + std::to_string(a - u));
    };
    auto outside = [&](uint32_t a) -> std::string {   // a name outside the range, as an equate
        std::string n = nameAt(a);
        if (!valid(n)) return "";
        if (!equates.count(a)) {
            if (used.count(n)) return "";
            used.insert(n);
            equates[a] = n;
        }
        return equates[a];
    };
    // (the entry points: labelled, after the program's own names)
    std::vector<uint32_t> starts = entries;
    if (stubSize && inRange(sysTarget)) starts.insert(starts.begin(), sysTarget);
    // (the labels of the program's own symbols at units, first, so they win)
    for (uint32_t a = base; a < end; a++)
        if ((kind[a - base] != 2) && valid(nameAt(a)) && !labels.count(a) && !used.count(nameAt(a))) {
            labels[a] = nameAt(a);
            used.insert(labels[a]);
        }

    for (uint32_t e : starts) if (inRange(e) && kind[e - base] == 1) labelFor(e);
    // each unit's text: instruction or .byte
    struct Line { uint32_t at; int size; std::string text; };
    std::vector<Line> lines;
    std::vector<uint8_t> dataRun;
    uint32_t dataAt = 0;
    auto flushData = [&]() {
        for (size_t k = 0; k < dataRun.size(); k += 8) {
            std::string t = ".byte ";
            for (size_t j = k; j < dataRun.size() && j < k + 8; j++) {
                char b[8];
                snprintf(b, sizeof b, "%s$%02x", j > k ? ", " : "", dataRun[j]);
                t += b;
            }
            lines.push_back({dataAt + (uint32_t)k, (int)std::min<size_t>(8, dataRun.size() - k), t});
        }
        dataRun.clear();
    };
    auto rawBytes = [&](uint32_t a, int n) {
        std::string t = ".byte ";
        for (int k = 0; k < n; k++) {
            char b[8];
            snprintf(b, sizeof b, "%s$%02x", k ? ", " : "", body[a - base + k]);
            t += b;
        }
        return t;
    };
    // (first pass: the labels operands need, so data runs split at them)
    std::vector<std::pair<uint32_t, std::string>> texts;   // instruction start → text
    for (uint32_t a = base; a < end; a++) {
        if (kind[a - base] != 1) continue;
        Ins in = decode(a);
        size_t i = a - base + in.pre;    // (the instruction after a NEG NEG prefix)
        const OpcodeInfo& info = in.info;
        std::string m = lower(info.mnemonic);
        int opSize = in.size - 1 - in.pre;
        std::string operand = formatOperand(info.mode, opSize ? &body[i + 1] : nullptr, opSize, a + in.pre);
        std::string comment;
        bool raw = false;
        // the operand's address, and the text of it in the operand
        long addr = -1;
        char hex[8] = "";
        switch (info.mode) {
        case AddressingMode::RELATIVE: case AddressingMode::RELATIVE16: case AddressingMode::BASE_PAGE_RELATIVE:
            addr = target(a, in);
            snprintf(hex, sizeof hex, "$%04lx", addr);
            break;
        case AddressingMode::ABSOLUTE: case AddressingMode::ABSOLUTE_X: case AddressingMode::ABSOLUTE_Y:
        case AddressingMode::ABSOLUTE_INDIRECT: case AddressingMode::ABSOLUTE_X_INDIRECT:
            addr = body[i + 1] | body[i + 2] << 8;
            snprintf(hex, sizeof hex, "$%04lx", addr);
            break;
        case AddressingMode::BASE_PAGE: case AddressingMode::BASE_PAGE_X: case AddressingMode::BASE_PAGE_Y:
        case AddressingMode::BASE_PAGE_X_INDIRECT: case AddressingMode::BASE_PAGE_INDIRECT_Y:
        case AddressingMode::BASE_PAGE_INDIRECT_Z: case AddressingMode::FLAT_INDIRECT_Z:
        case AddressingMode::BASE_PAGE_INDIRECT_SP_Y:
            addr = body[i + 1];
            snprintf(hex, sizeof hex, "$%02lx", addr);
            break;
        default: break;
        }
        bool absForm = info.mode == AddressingMode::ABSOLUTE || info.mode == AddressingMode::ABSOLUTE_X ||
                       info.mode == AddressingMode::ABSOLUTE_Y;
        // (an undocumented one ca45 assembles to the same byte under .cpu
        // 6510x, #1241: by name; the others, $2B anc, $EB sbc, the unstable
        // ones and the extra NOPs, as bytes)
        bool undocByName = false;
        if (info.undocumented && cpu == DisCpu::CPU6510) {
            auto u = AssemblerOpcodeDatabase::undocumentedMap().find({m, info.mode});
            undocByName = u != AssemblerOpcodeDatabase::undocumentedMap().end() && u->second == body[i];
        }
        if ((info.undocumented && !undocByName) || info.mode == AddressingMode::LINEAR_ABSOLUTE || info.mode == AddressingMode::NONE ||
            info.mode == AddressingMode::STACK_RELATIVE || info.mode == AddressingMode::STACK_RELATIVE_INDIRECT_Y)
            raw = true;
        if (info.mode == AddressingMode::RELATIVE16 && m != "bsr") {   // (ca45 makes it 8-bit when it can)
            long off = addr - (long)(a + 2);
            if (off >= -128 && off <= 127) raw = true;
        }
        if (addr >= 0 && hex[0] && !raw) {
            std::string name;
            if (inRange((uint32_t)addr) && info.mode != AddressingMode::BASE_PAGE &&
                info.mode != AddressingMode::BASE_PAGE_X && info.mode != AddressingMode::BASE_PAGE_Y &&
                info.mode != AddressingMode::BASE_PAGE_X_INDIRECT && info.mode != AddressingMode::BASE_PAGE_INDIRECT_Y &&
                info.mode != AddressingMode::BASE_PAGE_INDIRECT_Z && info.mode != AddressingMode::FLAT_INDIRECT_Z &&
                info.mode != AddressingMode::BASE_PAGE_INDIRECT_SP_Y)
                name = labelFor((uint32_t)addr);
            else if (!inRange((uint32_t)addr))
                name = outside((uint32_t)addr);
            // (ca45 takes no expression as a BBR/BBS target: label+n stays an address)
            if (info.mode == AddressingMode::BASE_PAGE_RELATIVE && name.find('+') != std::string::npos) name.clear();
            size_t at = operand.find(hex);
            if (!name.empty() && at != std::string::npos) {
                operand = operand.substr(0, at) + name + operand.substr(at + strlen(hex));
                comment = hex;
            }
        }
        std::string t;
        if (raw) {
            t = rawBytes(a, in.size);
            comment = info.mnemonic + (operand.empty() ? "" : " " + operand) +
                      (info.undocumented ? " (undocumented)" : info.mode == AddressingMode::RELATIVE16 ? " (16-bit)" : "");
        } else if (m == "nop" && cpu != DisCpu::CPU6502 && cpu != DisCpu::CPU6510) {
            t = "eom";                 // ($EA: ca45 writes the 65CE02's NOP as the 45GS02's EOM)
            comment = "nop";
        } else {
            t = m + (absForm && addr >= 0 && addr < 0x100 ? ".abs" : "");
            if (!operand.empty()) t += " " + operand;
        }
        if (!comment.empty()) t += std::string(t.size() < 24 ? 24 - t.size() : 1, ' ') + "; " + comment;
        texts.push_back({a, t});
    }
    // (then every unit in order: instructions, data runs split at labels)
    size_t ti = 0;
    for (uint32_t a = base; a < end;) {
        if (kind[a - base] == 1) {
            flushData();
            const auto& tx = texts[ti++];
            lines.push_back({a, decode(a).size, tx.second});
            a += decode(a).size;
            continue;
        }
        if (labels.count(a) && !dataRun.empty()) flushData();
        if (dataRun.empty()) dataAt = a;
        dataRun.push_back(body[a - base]);
        a++;
    }
    flushData();

    printf("; %s as ca45 source (objdump45 --source, %s): ca45 %s -o <out>%s assembles it back\n",
           filename.c_str(), disCpuName(cpu), "<this>", isPrg ? ".prg" : ".bin");
    if (cpu == DisCpu::CPU6502) printf("        .cpu 6502\n");
    if (cpu == DisCpu::CPU6510) printf("        .cpu 6510x\n");   // (its undocumented instructions by name, #1241)
    for (const auto& [a, n] : equates) printf("%s = $%04X\n", n.c_str(), a);
    printf("        * = $%04X\n        .noopt_start\n", base);
    for (const auto& l : lines) {
        // a label inside a line (data: a unit is a byte) cannot be: lines split at labels
        auto lb = labels.find(l.at);
        if (lb != labels.end()) printf("%s:\n", lb->second.c_str());
        printf("        %s\n", l.text.c_str());
    }
    printf("        .noopt_end\n");
}

// ─── Main ───────────────────────────────────────────────────────────────────

// ─── Raw binary / PRG support ───────────────────────────────────────────────

static bool hasExtension(const std::string& filename, const std::string& ext) {
    if (filename.size() < ext.size()) return false;
    std::string tail = filename.substr(filename.size() - ext.size());
    for (auto& c : tail) c = std::tolower(c);
    return tail == ext;
}

// ─── BASIC Program Dumping ──────────────────────────────────────────────────

// Convert raw BASIC program bytes to BasicToken objects
static std::vector<BasicToken> bytesToTokens(const std::vector<uint8_t>& bytes, const BasicTokenizer& tokenizer) {
    std::vector<BasicToken> tokens;
    const auto& keywords = tokenizer.getKeywords();
    const auto& escapeKeywords = tokenizer.getEscapeKeywords();

    for (size_t i = 0; i < bytes.size(); i++) {
        uint8_t byte = bytes[i];
        BasicToken token;

        if (byte == 0) break;  // End of line

        if (byte >= 0x80) {
            // Keyword token
            if ((byte == 0xFE || byte == 0xCE) && i + 1 < bytes.size()) {
                // Escape keyword (two-byte sequence: $FE or BASIC 65's $CE functions)
                uint8_t escapeByte = bytes[i + 1];
                token.type = BasicToken::KEYWORD;
                token.tokenByte = byte;
                token.escapeByte = escapeByte;
                // Find keyword name
                for (const auto& [name, code] : byte == 0xFE ? escapeKeywords : tokenizer.getCeKeywords()) {
                    if (code == escapeByte) {
                        token.value = name;
                        break;
                    }
                }
                if (byte == 0xFE && (escapeByte == 0x52 || escapeByte == 0x53)) token.value = escapeByte == 0x52 ? "<<" : ">>";
                i++;  // Skip next byte since we consumed it
            } else {
                // Single-byte keyword
                token.type = BasicToken::KEYWORD;
                token.tokenByte = byte;
                // Find keyword name
                for (const auto& [name, code] : keywords) {
                    if (code == byte) {
                        token.value = name;
                        break;
                    }
                }
            }
        } else if (byte == '"') {
            // String token - read until closing quote
            token.type = BasicToken::STRING;
            token.value = "\"";
            i++;
            while (i < bytes.size() && bytes[i] != '"') {
                token.value += (char)bytes[i];
                i++;
            }
            if (i < bytes.size()) token.value += '"';
        } else if (std::isdigit(byte)) {
            // Number token
            token.type = BasicToken::NUMBER;
            token.value = (char)byte;
            while (i + 1 < bytes.size() && std::isdigit(bytes[i + 1])) {
                i++;
                token.value += (char)bytes[i];
            }
        } else if (std::isalpha(byte) || byte == '_') {
            // Identifier token
            token.type = BasicToken::IDENTIFIER;
            token.value = (char)byte;
            while (i + 1 < bytes.size() && (std::isalnum(bytes[i + 1]) || bytes[i + 1] == '_')) {
                i++;
                token.value += (char)bytes[i];
            }
        } else {
            // Operator or other character
            token.type = BasicToken::OPERATOR;
            token.value = (char)byte;
        }

        tokens.push_back(token);
    }

    return tokens;
}

static bool readBasicPrg(const std::string& filename, std::vector<BasicLine>& lines) {
    std::ifstream file(filename, std::ios::binary);
    if (!file) return false;

    uint8_t loadLow, loadHigh;
    file.read((char*)&loadLow, 1);
    file.read((char*)&loadHigh, 1);
    if (!file) return false;

    uint16_t loadAddr = loadLow | (loadHigh << 8);
    uint16_t currentAddr = loadAddr;

    BasicTokenizer tokenizer;

    while (file) {
        uint8_t nextLow, nextHigh;
        file.read((char*)&nextLow, 1);
        file.read((char*)&nextHigh, 1);
        if (!file || (nextLow == 0 && nextHigh == 0)) break;

        uint16_t nextAddr = nextLow | (nextHigh << 8);

        uint8_t lineLow, lineHigh;
        file.read((char*)&lineLow, 1);
        file.read((char*)&lineHigh, 1);
        if (!file) break;

        uint16_t lineNum = lineLow | (lineHigh << 8);

        std::vector<uint8_t> rawBytes;
        uint8_t byte;
        while (file.read((char*)&byte, 1)) {
            if (byte == 0) break;
            rawBytes.push_back(byte);
        }

        BasicLine line;
        line.lineNumber = lineNum;
        line.tokens = bytesToTokens(rawBytes, tokenizer);
        lines.push_back(line);

        currentAddr = nextAddr;
    }

    return true;
}

static void dumpBasicProgram(const std::string& filename, bool showHex) {
    std::vector<BasicLine> lines;
    if (!readBasicPrg(filename, lines)) {
        std::cerr << "objdump45: Cannot read BASIC program: " << filename << std::endl;
        return;
    }

    printf("\nBASIC Program: %s (%zu lines)\n", filename.c_str(), lines.size());
    printf("─────────────────────────────────\n");
    printf("Format: LineNum [TOKENS...]\n\n");

    for (const auto& line : lines) {
        if (showHex) {
            printf("%5u [HEX] ", line.lineNumber);
            for (const auto& token : line.tokens) {
                if ((token.tokenByte == 0xFE || token.tokenByte == 0xCE) && token.escapeByte != 0) {
                    printf("%02X%02X ", token.tokenByte, token.escapeByte);
                } else if (token.tokenByte != 0) {
                    printf("%02X ", token.tokenByte);
                } else {
                    // Non-keyword token - just show first char if available
                    if (!token.value.empty()) {
                        printf("%02X ", (uint8_t)token.value[0]);
                    }
                }
            }
            printf("\n");
        }

        printf("%5u ", line.lineNumber);
        printf(" ");

        for (const auto& token : line.tokens) {
            // Print token value or raw representation
            if (!token.value.empty()) {
                printf("%s ", token.value.c_str());
            } else if ((token.tokenByte == 0xFE || token.tokenByte == 0xCE) && token.escapeByte != 0) {
                printf("[%02X%02X] ", token.tokenByte, token.escapeByte);
            } else if (token.tokenByte != 0) {
                printf("[%02X] ", token.tokenByte);
            }
        }

        printf("\n");
    }
}

// ─── -D: two programs, objects or binaries compared (#766) ─────────────────
// Two of a kind: two objects (TEXT and DATA by symbol, the relocations, the
// symbols and imports), two PRGs (by symbol from their maps or debug files,
// else by address) or two binaries (by address). The differing bytes of a
// symbol are shown as both disassemblies side by side (data as hex). Exit
// status as cmp's: 0 identical, 1 different, 2 an error.

namespace {

std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string fmt(const char* f, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, f);
    vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    return buf;
}

struct DiffSeg {
    std::string name;                           // TEXT / DATA (an object), PRG, BIN
    uint32_t base = 0;
    std::vector<uint8_t> body;
    bool code = true;                           // disassembled (else hex)
    uint32_t codeEnd = UINT32_MAX;              // a PRG's map: data from here on
    std::map<uint32_t, std::string> labels;     // address -> the symbol that starts a region there
    std::map<uint32_t, std::string> relocs;     // address -> "R_WORD _printf"
    std::map<uint32_t, std::string> relocNames; // address -> what the operand names (the disassembly's)
    std::map<uint32_t, std::string> names;      // a PRG's symbols, for the operands
    uint32_t end() const { return base + (uint32_t)body.size(); }
    int at(uint32_t a) const { return a >= base && a < end() ? body[a - base] : -1; }
};

struct DiffSym { std::string seg; uint32_t addr; };

struct DiffSide {
    std::string file;
    std::string kind;                           // "object", "prg", "binary"
    std::vector<uint8_t> raw;
    std::vector<DiffSeg> segs;
    std::map<std::string, DiffSym> syms;        // every symbol (an object's exports, a map's)
    std::set<std::string> imports;
    std::string symSource;                      // the map or debug file of a PRG
    uint32_t loadAddr = 0;
    bool hasSyms() const {
        for (const auto& s : segs) if (!s.labels.empty()) return true;
        return false;
    }
};

std::string stem(const std::string& f) {
    size_t dot = f.rfind('.'), slash = f.rfind('/');
    return dot == std::string::npos || (slash != std::string::npos && dot < slash) ? f : f.substr(0, dot);
}

bool loadDiffSide(const std::string& file, const std::string& mapFile, uint32_t binBase, DiffSide& s,
                  std::string& err) {
    s.file = file;
    if (isDirectory(file)) { err = file + ": is a directory"; return false; }
    std::ifstream in(file, std::ios::binary);
    if (!in) { err = file + ": cannot open"; return false; }
    s.raw.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    O45File obj;
    std::string rerr;
    if (O45Reader::read(s.raw, obj, rerr)) {
        s.kind = "object";
        for (const auto& im : obj.imports) s.imports.insert(im.name);
        for (const auto& e : obj.exports) {
            uint8_t sg = e.segmentId();
            uint32_t b = sg == SEG_TEXT ? obj.tbase : sg == SEG_DATA ? obj.dbase : sg == SEG_BSS ? obj.bbase
                       : sg == SEG_ZP ? obj.zbase : 0;
            s.syms[e.name] = {segmentName(sg), b + e.offset};
        }
        auto addSeg = [&](const char* name, uint8_t sg, uint32_t base, const std::vector<uint8_t>& body,
                          const std::vector<uint8_t>& raw) {
            DiffSeg g;
            g.name = name;
            g.base = base;
            g.body = body;
            g.code = sg == SEG_TEXT;
            g.labels = sectionSymbols(obj, sg);
            g.relocNames = relocationNames(obj, raw, body, base);
            for (const auto& r : O45RelocDecoder::decode(raw)) {
                std::string d = relocTypeName((uint8_t)r.type);
                if (r.segment == SEG_EXTERNAL)
                    d += " " + (r.symbolIndex < obj.imports.size() ? obj.imports[r.symbolIndex].name
                                                                   : fmt("[import %u]", r.symbolIndex));
                else
                    d += std::string(" <") + segmentName((uint8_t)r.segment) + ">";
                if (o45RelocHasExtra(r.type)) d += fmt(" extra=$%02x", r.extra);
                g.relocs[base + r.offset] = d;
            }
            s.segs.push_back(std::move(g));
        };
        addSeg("TEXT", SEG_TEXT, obj.tbase, obj.textBody, obj.textRelocs);
        addSeg("DATA", SEG_DATA, obj.dbase, obj.dataBody, obj.dataRelocs);
        return true;
    }
    DiffSeg g;
    if (hasExtension(file, ".prg")) {
        if (s.raw.size() < 2) { err = file + ": PRG file too small"; return false; }
        s.kind = "prg";
        s.loadAddr = s.raw[0] | (s.raw[1] << 8);
        g.name = "PRG";
        g.base = s.loadAddr;
        g.body.assign(s.raw.begin() + 2, s.raw.end());
        // its symbols: the -m map, else <prog>.map, else <prog>.dbg
        std::string map = mapFile;
        if (map.empty() && std::ifstream(stem(file) + ".map").good()) map = stem(file) + ".map";
        std::map<uint32_t, std::string> syms;
        if (!map.empty()) {
            if (!std::ifstream(map).good()) { err = map + ": cannot open"; return false; }
            syms = loadMapSymbols(map);
            uint32_t te = loadMapTextEnd(map);
            if (te) g.codeEnd = te;
            s.symSource = map;
        } else {
            SourceLineMap lines;
            if (loadDebugFile(stem(file) + ".dbg", syms, lines)) s.symSource = stem(file) + ".dbg";
        }
        g.names = syms;
        for (const auto& [a, n] : syms) {
            s.syms[n] = {"", a};
            if (a >= g.base && a < g.end()) g.labels[a] = n;
        }
        // the code before the first symbol (the BASIC stub) and the data past the code: hex
        if (!g.labels.empty() && g.codeEnd > g.base && g.codeEnd < g.end() && !g.labels.count(g.codeEnd))
            g.labels[g.codeEnd] = "(data)";
        if (!s.symSource.empty())
            LOG_INFO("objdump45", file << ": symbols from " << s.symSource << " (" << syms.size() << ")");
    } else {
        s.kind = "binary";
        g.name = "BIN";
        g.base = binBase;
        g.body = s.raw;
    }
    s.segs.push_back(std::move(g));
    return true;
}

struct Region { std::string name; uint32_t addr = 0, size = 0; };

// A segment cut at its labels: each symbol's bytes up to the next one; the
// bytes before the first a region of their own
std::vector<Region> regionsOf(const DiffSeg& g) {
    std::vector<Region> out;
    if (g.body.empty()) return out;
    auto it = g.labels.lower_bound(g.base);
    uint32_t first = it == g.labels.end() || it->first >= g.end() ? g.end() : it->first;
    if (first > g.base) out.push_back({"(start of " + g.name + ")", g.base, first - g.base});
    for (; it != g.labels.end() && it->first < g.end(); ++it) {
        auto nx = std::next(it);
        uint32_t e = nx == g.labels.end() || nx->first > g.end() ? g.end() : nx->first;
        out.push_back({it->second, it->first, e - it->first});
    }
    return out;
}

struct DisLine { uint32_t a = 0, len = 0; std::string bytes, text; };

std::vector<DisLine> disasmRegion(const DiffSeg& g, uint32_t addr, uint32_t size,
                                  const std::map<uint8_t, OpcodeInfo>& table, DisCpu cpu,
                                  const std::string& file) {
    std::vector<uint8_t> b(g.body.begin() + (addr - g.base), g.body.begin() + (addr - g.base + size));
    std::vector<DisRec> recs;
    g_sink = &recs;
    disassembleSection(b, addr, g.name.c_str(), table, g.names, file, {}, g.names.empty() ? &g.relocNames : nullptr, cpu);
    g_sink = nullptr;
    std::vector<DisLine> out;
    for (const auto& r : recs) {
        if (r.t != 'I' && r.t != 'B') continue;
        DisLine l;
        l.a = r.a;
        l.len = (uint32_t)(r.bytes.size() + 1) / 3;
        l.bytes = r.bytes;
        if (r.t == 'B') l.text = ".byte $" + r.bytes;
        else {
            l.text = r.m + (r.op.empty() ? "" : " " + r.op);
            if (!r.note.empty()) l.text += " ; " + r.note;
        }
        out.push_back(std::move(l));
    }
    return out;
}

std::string hexBytes(const DiffSeg& g, uint32_t from, uint32_t n) {
    std::string s;
    for (uint32_t i = 0; i < n; i++) {
        int v = g.at(from + i);
        s += (i ? " " : "") + (v < 0 ? std::string("--") : fmt("%02x", v));
    }
    return s;
}

// The runs of differing offsets, those within `gap` bytes of each other joined
std::vector<std::pair<uint32_t, uint32_t>> runsOf(const std::vector<bool>& d, uint32_t gap) {
    std::vector<std::pair<uint32_t, uint32_t>> runs;   // (offset, length)
    for (uint32_t i = 0; i < d.size(); i++) {
        if (!d[i]) continue;
        if (!runs.empty() && i - (runs.back().first + runs.back().second) <= gap)
            runs.back().second = i + 1 - runs.back().first;
        else
            runs.push_back({i, 1});
    }
    return runs;
}

const size_t kMaxLines = 40;   // a region's lines shown (the rest counted)

struct Differ {
    const DiffSide &A, &B;
    const std::map<uint8_t, OpcodeInfo>& table;
    DisCpu cpu;
    bool json;
    Json jsym = Json::array(), jranges = Json::array();
    size_t bytesDiffer = 0, relocsDiffer = 0, symsDiffer = 0;

    // The hex of a run, both sides: a's bytes at aAddr, b's at bAddr
    void printHexRun(const DiffSeg& ga, uint32_t aAddr, const DiffSeg& gb, uint32_t bAddr, uint32_t len,
                     const char* indent) {
        for (uint32_t o = 0; o < len; o += 16) {
            uint32_t n = std::min<uint32_t>(16, len - o);
            printf("%sa $%04x: %s\n", indent, aAddr + o, hexBytes(ga, aAddr + o, n).c_str());
            printf("%sb $%04x: %s\n", indent, bAddr + o, hexBytes(gb, bAddr + o, n).c_str());
        }
    }

    Json jsonRuns(const DiffSeg& ga, uint32_t aAddr, const DiffSeg& gb, uint32_t bAddr,
                  const std::vector<std::pair<uint32_t, uint32_t>>& runs) {
        Json arr = Json::array();
        for (const auto& [o, n] : runs) {
            Json j = Json::object();
            j.set("off", (double)o).set("len", (double)n)
             .set("a", hexBytes(ga, aAddr + o, n)).set("b", hexBytes(gb, bAddr + o, n));
            arr.push(std::move(j));
        }
        return arr;
    }

    // One symbol's bytes in both: true if they differ
    bool region(const DiffSeg& ga, const Region& ra, const DiffSeg& gb, const Region& rb) {
        uint32_t n = std::max(ra.size, rb.size);
        std::vector<bool> d(n, false), mark(n, false);
        size_t nb = 0;
        for (uint32_t i = 0; i < n; i++) {
            int x = i < ra.size ? ga.at(ra.addr + i) : -1, y = i < rb.size ? gb.at(rb.addr + i) : -1;
            if (x != y) { d[i] = mark[i] = true; nb++; }
        }
        // the relocations at the same offset in each
        std::map<uint32_t, std::pair<std::string, std::string>> rd;
        for (auto it = ga.relocs.lower_bound(ra.addr); it != ga.relocs.end() && it->first < ra.addr + ra.size; ++it)
            rd[it->first - ra.addr].first = it->second;
        for (auto it = gb.relocs.lower_bound(rb.addr); it != gb.relocs.end() && it->first < rb.addr + rb.size; ++it)
            rd[it->first - rb.addr].second = it->second;
        for (auto it = rd.begin(); it != rd.end();)
            if (it->second.first == it->second.second) it = rd.erase(it);
            else { if (it->first < n) mark[it->first] = true; ++it; }
        if (!nb && rd.empty()) return false;
        bytesDiffer += nb;
        relocsDiffer += rd.size();
        symsDiffer++;

        bool code = ga.code && gb.code && ra.addr < ga.codeEnd && rb.addr < gb.codeEnd && ra.name[0] != '(';
        std::vector<DisLine> la, lb;
        auto pick = [&](const std::vector<DisLine>& all, uint32_t base) {
            std::vector<DisLine> out;
            for (const auto& l : all) {
                bool hit = false;
                for (uint32_t k = 0; k < l.len && !hit; k++) {
                    uint32_t o = l.a - base + k;
                    hit = o < n && mark[o];
                }
                if (hit) out.push_back(l);
            }
            return out;
        };
        if (code) {
            la = pick(disasmRegion(ga, ra.addr, ra.size, table, cpu, A.file), ra.addr);
            lb = pick(disasmRegion(gb, rb.addr, rb.size, table, cpu, B.file), rb.addr);
        }
        auto runs = runsOf(mark, 8);

        if (json) {
            Json j = Json::object();
            j.set("name", ra.name).set("segment", ga.name)
             .set("a", (double)ra.addr).set("b", (double)rb.addr)
             .set("size_a", (double)ra.size).set("size_b", (double)rb.size)
             .set("bytes_differ", (double)nb);
            j.set("ranges", jsonRuns(ga, ra.addr, gb, rb.addr, runs));
            Json jr = Json::array();
            for (const auto& [o, p] : rd) {
                Json r = Json::object();
                r.set("off", (double)o);
                r.set("a", p.first.empty() ? Json::null() : Json::string(p.first));
                r.set("b", p.second.empty() ? Json::null() : Json::string(p.second));
                jr.push(std::move(r));
            }
            j.set("relocs", std::move(jr));
            if (code) {
                for (int side = 0; side < 2; side++) {
                    Json arr = Json::array();
                    for (const auto& l : side ? lb : la) {
                        Json x = Json::object();
                        x.set("a", (double)l.a).set("bytes", l.bytes).set("text", l.text);
                        arr.push(std::move(x));
                    }
                    j.set(side ? "lines_b" : "lines_a", std::move(arr));
                }
            }
            jsym.push(std::move(j));
            return true;
        }

        std::cout << std::endl;
        std::string where = ra.addr == rb.addr ? fmt("$%04x", ra.addr) : fmt("a $%04x, b $%04x", ra.addr, rb.addr);
        std::string sizes = ra.size == rb.size ? fmt("%u bytes", ra.size) : fmt("%u bytes vs %u", ra.size, rb.size);
        printf("%s  (%s %s, %s): %zu byte%s differ%s", ra.name.c_str(), ga.name.c_str(), where.c_str(),
               sizes.c_str(), nb, nb == 1 ? "" : "s", nb == 1 ? "s" : "");
        if (!rd.empty()) printf(", %zu relocation%s", rd.size(), rd.size() == 1 ? "" : "s");
        printf("\n");
        for (const auto& [o, p] : rd)
            printf("    reloc +$%04x: a %s | b %s\n", o, p.first.empty() ? "(none)" : p.first.c_str(),
                   p.second.empty() ? "(none)" : p.second.c_str());
        if (code) {
            auto fmtLine = [](const DisLine& l) { return fmt("%04x  %-14s %s", l.a, l.bytes.c_str(), l.text.c_str()); };
            std::vector<std::string> sa, sb;
            for (const auto& l : la) sa.push_back(fmtLine(l));
            for (const auto& l : lb) sb.push_back(fmtLine(l));
            size_t w = 1;
            for (const auto& s : sa) w = std::max(w, s.size());
            w = std::max(w, A.file.size() + 2);
            size_t rows = std::max(sa.size(), sb.size());
            printf("    %-*s | %s\n", (int)w, ("a " + A.file).c_str(), ("b " + B.file).c_str());
            for (size_t k = 0; k < rows && k < kMaxLines; k++)
                printf("    %-*s | %s\n", (int)w, k < sa.size() ? sa[k].c_str() : "",
                       k < sb.size() ? sb[k].c_str() : "");
            if (rows > kMaxLines) printf("    ... %zu more lines (--json lists them all)\n", rows - kMaxLines);
        } else {
            size_t shown = 0;
            for (const auto& [o, len] : runs) {
                if (shown >= kMaxLines) { printf("    ... (--json lists them all)\n"); break; }
                printf("    +$%04x (%u byte%s):\n", o, len, len == 1 ? "" : "s");
                printHexRun(ga, ra.addr + o, gb, rb.addr + o, len, "      ");
                shown += 1 + 2 * ((len + 15) / 16);
            }
        }
        return true;
    }

    // No symbols: the segments compared by address
    void byAddress(const DiffSeg& ga, const DiffSeg& gb) {
        uint32_t lo = std::min(ga.base, gb.base), hi = std::max(ga.end(), gb.end());
        if (ga.body.empty()) lo = gb.base;
        if (gb.body.empty()) lo = ga.base;
        std::vector<bool> d(hi > lo ? hi - lo : 0, false);
        for (uint32_t a = lo; a < hi; a++)
            if (ga.at(a) != gb.at(a)) { d[a - lo] = true; bytesDiffer++; }
        auto runs = runsOf(d, 16);
        if (json) {
            for (const auto& [o, n] : runs) {
                Json j = Json::object();
                j.set("segment", ga.name).set("addr", (double)(lo + o)).set("len", (double)n)
                 .set("a", hexBytes(ga, lo + o, n)).set("b", hexBytes(gb, lo + o, n));
                jranges.push(std::move(j));
            }
            return;
        }
        for (const auto& [o, n] : runs) {
            uint32_t a = lo + o;
            std::cout << std::endl;
            bool onlyA = gb.at(a) < 0 && gb.at(a + n - 1) < 0 && (a + n <= gb.base || a >= gb.end());
            bool onlyB = ga.at(a) < 0 && ga.at(a + n - 1) < 0 && (a + n <= ga.base || a >= ga.end());
            printf("%s $%04x-$%04x (%u byte%s)%s\n", ga.name.c_str(), a, a + n - 1, n, n == 1 ? "" : "s",
                   onlyA ? ": only in a" : onlyB ? ": only in b" : "");
            if (n > 16 * kMaxLines / 2) {
                printHexRun(ga, a, gb, a, 16 * kMaxLines / 2, "    ");
                printf("    ... (--json lists them all)\n");
            } else {
                printHexRun(ga, a, gb, a, n, "    ");
            }
        }
    }
};

}  // namespace

static int diffFiles(const std::string& fa, const std::string& fb, const std::vector<std::string>& maps,
                     uint32_t binBase, const std::map<uint8_t, OpcodeInfo>& table, DisCpu cpu, bool json) {
    DiffSide A, B;
    std::string err;
    // (-m once: the map of both; twice: a's and b's)
    std::string ma = maps.empty() ? "" : maps[0], mb = maps.size() > 1 ? maps[1] : ma;
    if (!loadDiffSide(fa, ma, binBase, A, err) || !loadDiffSide(fb, mb, binBase, B, err)) {
        std::cerr << "objdump45: " << err << std::endl;
        return 2;
    }
    if (A.kind != B.kind) {
        auto what = [](const DiffSide& s) {
            return s.kind == "object" ? "an object" : s.kind == "prg" ? "a PRG" : "a binary";
        };
        std::cerr << "objdump45: -D compares two files of a kind: " << fa << " is " << what(A) << ", "
                  << fb << " " << what(B) << std::endl;
        return 2;
    }
    LOG_INFO("objdump45", "-D: " << A.kind << "s, " << A.raw.size() << " and " << B.raw.size() << " bytes");
    bool identical = A.raw == B.raw;
    Differ D{A, B, table, cpu, json};

    // the symbols: moved, only in one
    std::vector<std::string> moved, onlyA, onlyB, impA, impB;
    for (const auto& [n, s] : A.syms) {
        auto it = B.syms.find(n);
        if (it == B.syms.end()) onlyA.push_back(n);
        else if (it->second.addr != s.addr || it->second.seg != s.seg) moved.push_back(n);
    }
    for (const auto& [n, s] : B.syms) if (!A.syms.count(n)) onlyB.push_back(n);
    for (const auto& n : A.imports) if (!B.imports.count(n)) impA.push_back(n);
    for (const auto& n : B.imports) if (!A.imports.count(n)) impB.push_back(n);
    auto byAddr = [](const DiffSide& s, std::vector<std::string>& v) {
        std::stable_sort(v.begin(), v.end(), [&](const std::string& x, const std::string& y) {
            const auto &p = s.syms.at(x), &q = s.syms.at(y);
            return p.seg != q.seg ? p.seg < q.seg : p.addr < q.addr;
        });
    };
    byAddr(A, moved); byAddr(A, onlyA); byAddr(B, onlyB);
    auto symText = [](const DiffSym& s) { return (s.seg.empty() ? "" : s.seg + " ") + fmt("$%04x", s.addr); };

    Json doc = Json::object();
    if (json) {
        doc.set("a", fa).set("b", fb).set("kind", A.kind).set("identical", identical);
        if (A.kind == "prg") doc.set("load_a", (double)A.loadAddr).set("load_b", (double)B.loadAddr);
        if (!A.symSource.empty()) doc.set("symbols_a", A.symSource);
        if (!B.symSource.empty()) doc.set("symbols_b", B.symSource);
        Json segs = Json::array();
        for (size_t i = 0; i < A.segs.size(); i++) {
            Json j = Json::object();
            j.set("name", A.segs[i].name).set("base_a", (double)A.segs[i].base).set("size_a", (double)A.segs[i].body.size())
             .set("base_b", (double)B.segs[i].base).set("size_b", (double)B.segs[i].body.size());
            segs.push(std::move(j));
        }
        doc.set("segments", std::move(segs));
        Json jm = Json::array();
        for (const auto& n : moved) {
            Json j = Json::object();
            j.set("name", n).set("a", (double)A.syms.at(n).addr).set("b", (double)B.syms.at(n).addr);
            if (!A.syms.at(n).seg.empty()) j.set("segment_a", A.syms.at(n).seg).set("segment_b", B.syms.at(n).seg);
            jm.push(std::move(j));
        }
        doc.set("moved", std::move(jm));
        auto only = [](const DiffSide& s, const std::vector<std::string>& v) {
            Json arr = Json::array();
            for (const auto& n : v) {
                Json j = Json::object();
                j.set("name", n).set("addr", (double)s.syms.at(n).addr);
                if (!s.syms.at(n).seg.empty()) j.set("segment", s.syms.at(n).seg);
                arr.push(std::move(j));
            }
            return arr;
        };
        doc.set("only_a", only(A, onlyA)).set("only_b", only(B, onlyB));
        if (A.kind == "object") {
            Json ia = Json::array(), ib = Json::array();
            for (const auto& n : impA) ia.push(Json::string(n));
            for (const auto& n : impB) ib.push(Json::string(n));
            doc.set("imports_only_a", std::move(ia)).set("imports_only_b", std::move(ib));
        }
    } else {
        const char* kindName = A.kind == "object" ? "objects" : A.kind == "prg" ? "PRGs" : "binaries";
        printf("Binary diff of two %s: a = %s (%zu bytes), b = %s (%zu bytes)\n", kindName, fa.c_str(),
               A.raw.size(), fb.c_str(), B.raw.size());
        if (identical) {
            printf("Files are identical\n");
            return 0;
        }
        if (A.kind == "prg") {
            if (A.loadAddr != B.loadAddr) printf("Load address: a $%04x, b $%04x\n", A.loadAddr, B.loadAddr);
            if (!A.symSource.empty() || !B.symSource.empty())
                printf("Symbols: a from %s, b from %s\n", A.symSource.empty() ? "(none)" : A.symSource.c_str(),
                       B.symSource.empty() ? "(none)" : B.symSource.c_str());
        }
        for (size_t i = 0; i < A.segs.size(); i++) {
            const auto &ga = A.segs[i], &gb = B.segs[i];
            if (ga.body.size() != gb.body.size() || ga.base != gb.base)
                printf("%s: a $%04x, %zu bytes; b $%04x, %zu bytes\n", ga.name.c_str(), ga.base, ga.body.size(),
                       gb.base, gb.body.size());
        }
        if (!moved.empty()) {
            printf("\nSymbols moved (%zu):\n", moved.size());
            for (const auto& n : moved) {
                const auto &p = A.syms.at(n), &q = B.syms.at(n);
                std::string delta = p.seg == q.seg ? fmt(" (%+d)", (int)((int64_t)q.addr - p.addr)) : "";
                printf("  %-28s %s -> %s%s\n", n.c_str(), symText(p).c_str(), symText(q).c_str(), delta.c_str());
            }
        }
        if (!onlyA.empty()) {
            printf("\nSymbols only in a (%zu):\n", onlyA.size());
            for (const auto& n : onlyA) printf("  %-28s %s\n", n.c_str(), symText(A.syms.at(n)).c_str());
        }
        if (!onlyB.empty()) {
            printf("\nSymbols only in b (%zu):\n", onlyB.size());
            for (const auto& n : onlyB) printf("  %-28s %s\n", n.c_str(), symText(B.syms.at(n)).c_str());
        }
        if (!impA.empty() || !impB.empty()) {
            printf("\nImports:");
            for (const auto& n : impA) printf(" -%s", n.c_str());
            for (const auto& n : impB) printf(" +%s", n.c_str());
            printf("  (- only in a, + only in b)\n");
        }
    }

    // the bytes: by symbol when both have symbols, else by address
    bool bySymbol = A.hasSyms() && B.hasSyms();
    for (size_t i = 0; i < A.segs.size(); i++) {
        const auto &ga = A.segs[i], &gb = B.segs[i];
        if (!bySymbol) { D.byAddress(ga, gb); continue; }
        auto ra = regionsOf(ga), rb = regionsOf(gb);
        std::map<std::string, const Region*> inB;
        for (const auto& r : rb) inB[r.name] = &r;
        for (const auto& r : ra) {
            auto it = inB.find(r.name);
            if (it != inB.end()) D.region(ga, r, gb, *it->second);
        }
    }

    if (json) {
        doc.set("by", bySymbol ? "symbol" : "address");
        doc.set("symbols", std::move(D.jsym));
        doc.set("ranges", std::move(D.jranges));
        Json t = Json::object();
        t.set("bytes", (double)D.bytesDiffer).set("relocs", (double)D.relocsDiffer).set("symbols", (double)D.symsDiffer)
         .set("moved", (double)moved.size()).set("only_a", (double)onlyA.size()).set("only_b", (double)onlyB.size());
        doc.set("totals", std::move(t));
        std::cout << doc.dump() << std::endl;
        return identical ? 0 : 1;
    }
    std::cout << std::endl;
    if (bySymbol)
        printf("Summary: %zu symbol%s differ%s (%zu byte%s, %zu relocation%s), %zu moved, %zu only in a, %zu only in b\n",
               D.symsDiffer, D.symsDiffer == 1 ? "" : "s", D.symsDiffer == 1 ? "s" : "", D.bytesDiffer,
               D.bytesDiffer == 1 ? "" : "s", D.relocsDiffer, D.relocsDiffer == 1 ? "" : "s",
               moved.size(), onlyA.size(), onlyB.size());
    else
        printf("Summary: %zu byte%s differ%s\n", D.bytesDiffer, D.bytesDiffer == 1 ? "" : "s",
               D.bytesDiffer == 1 ? "s" : "");
    if (!D.bytesDiffer && !D.relocsDiffer && moved.empty() && onlyA.empty() && onlyB.empty())
        printf("(the code, data, symbols and relocations are the same: the files differ elsewhere, e.g. debug or line information)\n");
    return 1;
}

// ─── --html / --json: the file as one model (#201) ─────────────────────────
// What -f -h -t -r -d -s show, as data: an object (header, segments, link
// sections, symbols with their function attributes, relocations, the
// disassembly as records, the data's bytes), a .lib (its members), a PRG or
// binary, an overlay file. --json writes it; --html a page that shows it.

static std::string hex2(const std::vector<uint8_t>& b) {
    static const char* d = "0123456789abcdef";
    std::string s;
    s.reserve(b.size() * 2);
    for (uint8_t c : b) { s += d[c >> 4]; s += d[c & 15]; }
    return s;
}

// the disassembly of a section, as records
static Json disasmModel(const std::vector<uint8_t>& body, uint32_t base, const std::string& name,
                        const std::map<uint8_t, OpcodeInfo>& table, const std::map<uint32_t, std::string>& symbols,
                        const std::string& filename, const SourceLineMap& src,
                        const std::map<uint32_t, std::string>* relocNames, DisCpu cpu, const char* note = nullptr) {
    std::vector<DisRec> recs;
    g_sink = &recs;
    disassembleSection(body, base, name.c_str(), table, symbols, filename, src, relocNames, cpu, note);
    g_sink = nullptr;
    // (in an object an operand a relocation names goes there, not to the
    // address it holds before linking: jsr $0000 ; <__mul16>)
    for (auto& r : recs) {
        if (r.t != 'I' || r.target < 0 || r.note.size() < 3 || r.note[0] != '<' || r.m[0] == 'b' || r.m[0] == 'l') continue;
        auto sy = symbols.find((uint32_t)r.target);
        if (sy == symbols.end() || "<" + sy->second + ">" != r.note) r.target = -1;
    }
    Json sec = Json::object();
    sec.set("name", name).set("base", (double)base).set("size", (double)body.size()).set("cpu", disCpuName(cpu));
    if (note) sec.set("note", note);
    Json lines = Json::array();
    for (const auto& r : recs) {
        Json l = Json::object();
        l.set("t", std::string(1, r.t)).set("a", (double)r.a);
        switch (r.t) {
        case 'L': l.set("name", r.name); break;
        case 'S': l.set("file", r.name).set("line", r.line).set("text", r.text); break;
        case 'B': l.set("b", r.bytes); break;
        default:
            l.set("b", r.bytes).set("m", r.m);
            if (!r.op.empty()) l.set("o", r.op);
            if (!r.note.empty()) l.set("n", r.note);
            if (r.target >= 0) l.set("g", (double)r.target);
            if (!r.cyc.empty()) l.set("c", r.cyc);
            if (r.undoc) l.set("u", true);
        }
        lines.push(std::move(l));
    }
    sec.set("lines", std::move(lines));
    return sec;
}

static Json funcAttrModel(const O45FuncAttr& fa) {
    Json a = Json::object();
    a.set("conv", (fa.flags & FUNC_FLAG_ZP_CONV) ? "zp" : "stack");
    Json flags = Json::array();
    if (fa.flags & FUNC_FLAG_LEAF) flags.push(Json::string("leaf"));
    if (fa.flags & FUNC_FLAG_REENTRANT) flags.push(Json::string("reentrant"));
    if (fa.flags & FUNC_FLAG_STATIC_ALLOC) flags.push(Json::string("static_alloc"));
    if (fa.flags & FUNC_FLAG_ZERO_ALLOC) flags.push(Json::string("zeroalloc"));
    if (fa.flags & FUNC_FLAG_ISR) flags.push(Json::string("isr"));
    if (fa.flags & FUNC_FLAG_RET_CARRY) flags.push(Json::string("ret_carry"));
    if (fa.flags & FUNC_FLAG_RET_REGS) flags.push(Json::string("ret_regs"));
    a.set("flags", std::move(flags));
    std::string regs, fl;
    for (int i = 0; i < 4; i++) if (fa.regClobbers & (1 << i)) regs += "AXYZ"[i];
    for (int i = 0; i < 4; i++) if (fa.flagClobbers & (1 << i)) fl += "CNZV"[i];
    a.set("regs", regs).set("cflags", fl);
    a.set("zpUses", fa.zpUses.str()).set("zpClobbers", fa.zpClobbers.str()).set("zpRelease", fa.zpRelease.str());
    a.set("params", (int)fa.paramSize).set("frame", (int)fa.frameSize);
    return a;
}

static Json objectModel(const O45File& obj, const std::string& filename,
                        const std::map<uint8_t, OpcodeInfo>& table, DisCpu cpu) {
    Json m = Json::object();
    m.set("file", filename).set("kind", "object");
    m.set("format", (obj.mode & O45_MODE_SIZE32) ? "o45-32" : "o65-16").set("cpu", cpuName(obj.cpuId));
    m.set("mode", (double)obj.mode);
    Json opts = Json::array();
    for (const auto& opt : obj.options) {
        static const std::map<int, const char*> names = {{OPT_FNAME, "FNAME"}, {OPT_OS, "OS"}, {OPT_ASM, "ASM"},
            {OPT_AUTHOR, "AUTHOR"}, {OPT_CREATED, "CREATED"}, {OPT_LINEINFO, "LINEINFO"}, {OPT_DEBUG_SYMBOLS, "DEBUG_SYMBOLS"},
            {OPT_DEBUG_TYPES, "DEBUG_TYPES"}, {OPT_DEBUG_VARS, "DEBUG_VARS"}};
        auto n = names.find(opt.type);
        Json o = Json::object();
        o.set("name", n != names.end() ? n->second : "USER").set("size", (double)opt.data.size());
        bool text = !opt.data.empty();
        for (size_t i = 0; i < opt.data.size(); i++) {
            uint8_t c = opt.data[i];
            if (c == 0 && i == opt.data.size() - 1) continue;
            if (c < 0x20 || c > 0x7E) { text = false; break; }
        }
        if (text) {
            std::string s(opt.data.begin(), opt.data.end());
            if (!s.empty() && s.back() == '\0') s.pop_back();
            o.set("text", s);
        }
        opts.push(std::move(o));
    }
    m.set("options", std::move(opts));
    Json segs = Json::array();
    auto seg = [&](const char* name, const char* type, uint32_t base, uint32_t len, size_t relocs) {
        if (!len) return;
        Json s = Json::object();
        s.set("name", name).set("type", type).set("base", (double)base).set("size", (double)len).set("relocs", (double)relocs);
        segs.push(std::move(s));
    };
    auto textRel = O45RelocDecoder::decode(obj.textRelocs), dataRel = O45RelocDecoder::decode(obj.dataRelocs);
    seg("TEXT", "code", obj.tbase, obj.tlen, textRel.size());
    seg("DATA", "data", obj.dbase, obj.dlen, dataRel.size());
    seg("BSS", "bss", obj.bbase, obj.blen, 0);
    seg("ZP", "zp", obj.zbase, obj.zlen, 0);
    m.set("segments", std::move(segs));
    Json secs = Json::array();
    static const char* segName[] = {"?", "?", "TEXT", "DATA", "BSS", "ZP"};
    for (size_t i = 0; i < obj.sections.size(); i++) {
        const auto& sc = obj.sections[i];
        Json s = Json::object();
        s.set("name", sc.name).set("seg", sc.segId <= 5 ? segName[sc.segId] : "?").set("offset", (double)sc.offset)
         .set("size", (double)sc.length).set("align", (double)(1u << sc.alignLog2)).set("keep", sc.keep);
        for (const auto& c : obj.sectConds) if (c.section == i) s.set("linkif", c.name);
        secs.push(std::move(s));
    }
    m.set("sections", std::move(secs));
    Json syms = Json::array();
    for (const auto& imp : obj.imports) {
        Json s = Json::object();
        s.set("name", imp.name).set("seg", "U");
        syms.push(std::move(s));
    }
    for (const auto& exp : obj.exports) {
        Json s = Json::object();
        s.set("name", exp.name).set("value", (double)exp.offset).set("seg", segmentName(exp.segmentId()));
        if (exp.isWeak()) s.set("weak", true);
        if (exp.hasFuncAttr) s.set("attr", funcAttrModel(exp.funcAttr));
        syms.push(std::move(s));
    }
    m.set("symbols", std::move(syms));
    Json rels = Json::array();
    auto relocs = [&](const std::vector<O45Reloc>& list, const char* segLabel) {
        for (const auto& r : list) {
            Json j = Json::object();
            j.set("seg", segLabel).set("offset", (double)r.offset).set("type", relocTypeName((uint8_t)r.type));
            if (r.segment == SEG_EXTERNAL)
                j.set("symbol", r.symbolIndex < obj.imports.size() ? obj.imports[r.symbolIndex].name : "[" + std::to_string(r.symbolIndex) + "]");
            else j.set("target", segmentName((uint8_t)r.segment));
            if (o45RelocHasExtra(r.type)) j.set("extra", (double)r.extra);
            rels.push(std::move(j));
        }
    };
    relocs(textRel, "TEXT");
    relocs(dataRel, "DATA");
    m.set("relocs", std::move(rels));
    auto srcLines = buildSourceLineMap(obj);
    auto textNames = relocationNames(obj, obj.textRelocs, obj.textBody, obj.tbase);
    auto dataNames = relocationNames(obj, obj.dataRelocs, obj.dataBody, obj.dbase);
    Json dis = Json::array();
    if (!obj.textBody.empty())
        dis.push(disasmModel(obj.textBody, obj.tbase, "TEXT", table, sectionSymbols(obj, SEG_TEXT), filename, srcLines, &textNames, cpu));
    m.set("disasm", std::move(dis));
    Json data = Json::array();
    if (!obj.dataBody.empty()) {
        Json d = Json::object();
        d.set("name", "DATA").set("base", (double)obj.dbase).set("hex", hex2(obj.dataBody));
        Json labels = Json::array();
        for (const auto& [a, n] : sectionSymbols(obj, SEG_DATA)) {
            Json l = Json::object();
            l.set("a", (double)a).set("name", n);
            labels.push(std::move(l));
        }
        d.set("labels", std::move(labels));
        Json names = Json::array();
        for (const auto& [a, n] : dataNames) {
            Json l = Json::object();
            l.set("a", (double)a).set("name", n);
            names.push(std::move(l));
        }
        d.set("relocNames", std::move(names));
        data.push(std::move(d));
    }
    m.set("data", std::move(data));
    return m;
}

std::string objdump45HtmlPage(const std::string& title, const std::string& modelJson);   // objdump45_html.cpp
int objdump45Tree(const Json& models);                                                     // objdump45_tree.cpp
void objdump45Checks(Json& models);                                                        // objdump45_analysis.cpp
Json objdump45Compare(const Json& a, const Json& b);

static void printUsage(const char* progName) {
    std::cout << "Usage: " << progName << " [options] <file> [...]" << std::endl;
    std::cout << "Display information from .o45 object files, .lib archives, .prg files, overlay files or raw binaries." << std::endl;
    std::cout << std::endl;
    std::cout << "Options:" << std::endl;
    std::cout << "  -f       Display file header" << std::endl;
    std::cout << "  -h       Display section headers" << std::endl;
    std::cout << "  -t       Display symbol table" << std::endl;
    std::cout << "  -r       Display relocation entries" << std::endl;
    std::cout << "  -s       Display full contents of all sections (hex dump)" << std::endl;
    std::cout << "  -d       Disassemble executable sections" << std::endl;
    std::cout << "  -g       Display debug information (source lines, types, variables)" << std::endl;
    std::cout << "  -a       Display all information" << std::endl;
    std::cout << "  -D A B   Compare two objects, PRGs or binaries: the differing bytes by symbol (both" << std::endl;
    std::cout << "           disassemblies), relocations, moved symbols; -m A.map [-m B.map]; --json. Exit" << std::endl;
    std::cout << "           0 identical, 1 different, 2 an error" << std::endl;
    std::cout << "  -bas     Dump BASIC program (for .prg files only)" << std::endl;
    std::cout << "  -x       Show hex dump (with -bas option)" << std::endl;
    std::cout << "  -b ADDR  Set base address for raw binary files (default: $0000)" << std::endl;
    std::cout << "  -m FILE  Load symbols from linker map file (ln45 -M output)" << std::endl;
    std::cout << "  -S FILE  Name ROM routines and I/O registers from a symbol file ($addr NAME lines, VICE's" << std::endl;
    std::cout << "           al C:addr .name, or NAME = $addr; again for more): jsr CHROUT ; $ffd2. The shipped" << std::endl;
    std::cout << "           sets: -S c64, -S mega65 (default: the CPU's, a $0801 PRG's c64); -S none: none" << std::endl;
    std::cout << "  --source Disassemble a PRG or binary as ca45 source that assembles back to its bytes:" << std::endl;
    std::cout << "           labels, .org, the code reachable from its SYS / start / --entry ADDR, the rest" << std::endl;
    std::cout << "           (and --data A-B ranges) as .byte" << std::endl;
    std::cout << "  --entry ADDR  With --source: code a pointer reaches starts at ADDR ($0900, 0x900; again for more)" << std::endl;
    std::cout << "  --data A-B    With --source: the range A-B is data ($0900-$09ff; again for more)" << std::endl;
    std::cout << "  --cycles[=MHZ]  -d with each instruction's cycles: the 6502's (--cpu 6502/6510), the 65CE02's," << std::endl;
    std::cout << "           the 45GS02's at 40 MHz (the default; measured, MEGAcyc), 3.5, 2 or 1 MHz; 2/3: a branch" << std::endl;
    std::cout << "           not taken / taken, 4*: one more when a page is crossed" << std::endl;
    std::cout << "  --vice   -d as VICE's monitor shows it: .C:0801  A9 00       LDA #$00 (no labels)" << std::endl;
    std::cout << "  --html FILE, --html=FILE  Everything in the files as one page to browse (- for the standard output)" << std::endl;
    std::cout << "  --tree   The same as a tree in the terminal (arrow keys; Enter follows a jump; / finds; q quits)" << std::endl;
    std::cout << "  --json   The same as JSON" << std::endl;
    std::cout << "  --ir     An object's IR record (link-time code generation): its header and its IR, as" << std::endl;
    std::cout << "           cc45's CC45_DUMP_IR prints it" << std::endl;
    std::cout << "  --compare A B  What changed from A to B (sizes, symbols, relocations, each function's code)" << std::endl;
    std::cout << "  --cpu=CPU  Decode for 45gs02 (the default), 65ce02, 6502 (documented opcodes; others as" << std::endl;
    std::cout << "           .byte) or 6510 (with the undocumented ones, marked); a .prg loading at $0801 is 6510" << std::endl;
    std::cout << "  -V, --version  Display version" << std::endl;
    std::cout << "  -?, --help     Display this help message" << std::endl;
    std::cout << "  -v ... -vvvv  Log to stderr ([objdump45:INFO] ...): each file's format, the map or" << std::endl;
    std::cout << "           debug file used for symbols; -v0 off" << std::endl;
    std::cout << std::endl;
    std::cout << "Supported formats:" << std::endl;
    std::cout << "  .o45       Relocatable object files (full header/symbol/reloc support)" << std::endl;
    std::cout << "  .prg       PRG files (2-byte load address header, auto-detected, -bas for BASIC dump)" << std::endl;
    std::cout << "  .bin       Raw binary files (use -b to set base address)" << std::endl;
    std::cout << "  .ovd .ov1  Code overlay files (ln45): a section per overlay, at its run address" << std::endl;
}

int main(int argc, char** argv) {
    selfArgv0 = argv[0];
    bool showFileHeader = false;
    bool showSections = false;
    bool showSymbols = false;
    bool showRelocs = false;
    bool showContents = false;
    bool showDisasm = false;
    bool showAll = false;
    bool showDebug = false;
    bool showBasic = false;
    bool showHex = false;
    bool showDiff = false;
    uint32_t baseAddr = 0;
    bool baseAddrSet = false;
    std::string mapFile;
    std::vector<std::string> mapFiles;   // (-D: a's and b's)
    DisCpu cpu = DisCpu::CPU45GS02;
    bool cpuSet = false;
    std::vector<std::string> symFiles;   // -S (none: no symbol file)
    bool symNone = false;
    bool sourceMode = false;             // --source
    std::vector<SourceRange> dataRanges; // --data A-B
    std::vector<uint32_t> entries;       // --entry A
    bool jsonMode = false;               // --json: the files as data (#201)
    bool irMode = false;                 // --ir: the IR record (#1052)
    bool treeMode = false;               // --tree: them as a tree to browse in the terminal
    bool compareMode = false;            // --compare A B: what changed from A to B
    std::string htmlOut;                 // --html FILE: a page showing them
    auto parseAddr = [](std::string t, uint32_t& v) -> bool {
        try {
            size_t used = 0;
            if (!t.empty() && t[0] == '$') { v = (uint32_t)std::stoul(t.substr(1), &used, 16); return used == t.size() - 1; }
            v = (uint32_t)std::stoul(t, &used, 0);
            return used == t.size();
        } catch (...) { return false; }
    };
    std::vector<std::string> files;
    int verbosity = 0;
    Logger::setTool("objdump45");

    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (standardFlag(arg, false) == StdFlag::Version) {     // (-h: the section headers)
            std::cout << suiteVersionString("objdump45") << std::endl;
            return 0;
        } else if (standardFlag(arg, false) == StdFlag::Help) {
            printUsage(argv[0]);
            return 0;
        } else if (arg == "-b") {
            if (i + 1 >= argc) {
                std::cerr << "objdump45: -b requires an address argument" << std::endl;
                return 1;
            }
            std::string addrStr = argv[++i];
            // Accept $XXXX or 0xXXXX or plain decimal
            // (a std::stoul exception ended objdump45 on a non-number, #734)
            std::string digits = !addrStr.empty() && addrStr[0] == '$' ? addrStr.substr(1) : addrStr;
            size_t used = 0;
            try { baseAddr = (uint32_t)std::stoul(digits, &used, addrStr[0] == '$' ? 16 : 0); } catch (...) { used = 0; }
            if (digits.empty() || used != digits.size()) {
                std::cerr << "objdump45: -b: '" << addrStr << "' is not an address ($XXXX, 0xXXXX or decimal)" << std::endl;
                return 1;
            }
            baseAddrSet = true;
        } else if (arg == "-m") {
            if (i + 1 >= argc) {
                std::cerr << "objdump45: -m requires a map file argument" << std::endl;
                return 1;
            }
            mapFile = argv[++i];
            mapFiles.push_back(mapFile);
        } else if (arg == "--source") {
            sourceMode = true;
        } else if (arg == "--cycles" || arg.rfind("--cycles=", 0) == 0) {
            g_cycles = true;
            if (arg != "--cycles") {
                std::string v = arg.substr(9);
                if (v == "40") g_clock45 = cpucycles::Clock::Fast;
                else if (v == "3.5") g_clock45 = cpucycles::Clock::C65;
                else if (v == "1" || v == "2") g_clock45 = cpucycles::Clock::Slow;
                else {
                    std::cerr << "objdump45: --cycles=" << v << ": not a 45GS02 speed (40, 3.5, 2, 1)" << std::endl;
                    return 1;
                }
            }
        } else if (arg == "--vice") {
            g_vice = true;
        } else if (arg == "--json") {
            jsonMode = true;
        } else if (arg == "--ir") {
            irMode = true;
        } else if (arg == "--tree") {
            treeMode = true;
        } else if (arg == "--compare") {
            compareMode = true;
        } else if (arg == "--html" || arg.rfind("--html=", 0) == 0) {
            if (arg == "--html") {
                if (i + 1 >= argc) {
                    std::cerr << "objdump45: --html requires an output file (- for the standard output)" << std::endl;
                    return 1;
                }
                htmlOut = argv[++i];
            } else htmlOut = arg.substr(7);
        } else if (arg == "--data" || arg == "--entry") {
            if (i + 1 >= argc) {
                std::cerr << "objdump45: " << arg << " requires " << (arg == "--data" ? "a range (A-B)" : "an address") << std::endl;
                return 1;
            }
            std::string v = argv[++i];
            if (arg == "--entry") {
                uint32_t a;
                if (!parseAddr(v, a)) { std::cerr << "objdump45: --entry " << v << ": not an address" << std::endl; return 1; }
                entries.push_back(a);
            } else {
                size_t dash = v.find('-', 1);
                SourceRange r;
                if (dash == std::string::npos || !parseAddr(v.substr(0, dash), r.lo) || !parseAddr(v.substr(dash + 1), r.hi) ||
                    r.hi < r.lo) {
                    std::cerr << "objdump45: --data " << v << ": not a range (A-B, as $0900-$09ff)" << std::endl;
                    return 1;
                }
                dataRanges.push_back(r);
            }
        } else if (arg == "-S") {
            if (i + 1 >= argc) {
                std::cerr << "objdump45: -S requires a symbol file (a file, c64, mega65 or none)" << std::endl;
                return 1;
            }
            std::string f = argv[++i];
            if (f == "none") symNone = true;
            else symFiles.push_back(f);
        } else if (arg == "--cpu" || arg.rfind("--cpu=", 0) == 0) {
            std::string name;
            if (arg == "--cpu") {
                if (i + 1 >= argc) {
                    std::cerr << "objdump45: --cpu requires a CPU (45gs02, 65ce02, 6502, 6510)" << std::endl;
                    return 1;
                }
                name = argv[++i];
            } else {
                name = arg.substr(6);
            }
            if (!parseDisCpu(name, cpu)) {
                std::cerr << "objdump45: unknown CPU '" << name << "' (45gs02, 65ce02, 6502, 6510)" << std::endl;
                return 1;
            }
            cpuSet = true;
        } else if (arg == "-bas") {
            showBasic = true;
        } else if (arg == "-D") {
            showDiff = true;
        } else if (arg == "-x") {
            showHex = true;
        } else if (Logger::parseFlag(arg, verbosity)) {
            Logger::setLevel(verbosity);
        } else if (arg[0] == '-' && arg.size() > 1) {
            // Parse combined flags like -fdh
            for (size_t j = 1; j < arg.size(); j++) {
                switch (arg[j]) {
                    case 'f': showFileHeader = true; break;
                    case 'h': showSections = true; break;
                    case 't': showSymbols = true; break;
                    case 'r': showRelocs = true; break;
                    case 's': showContents = true; break;
                    case 'd': showDisasm = true; break;
                    case 'g': showDebug = true; break;
                    case 'a': showAll = true; break;
                    case 'x': showHex = true; break;
                    default:
                        std::cerr << "objdump45: unknown option '-" << arg[j] << "'" << std::endl;
                        return 1;
                }
            }
        } else {
            files.push_back(arg);
        }
    }

    if (showAll) {
        showFileHeader = showSections = showSymbols = showRelocs = showContents = showDisasm = showDebug = true;
    }

    // -D (#766): exactly two files; exit 0 identical, 1 different, 2 an error
    if (showDiff) {
        if (files.size() != 2) {
            std::cerr << "objdump45: -D requires exactly 2 files" << std::endl;
            return 2;
        }
        if (treeMode || !htmlOut.empty() || sourceMode || g_vice || showBasic || compareMode) {
            std::cerr << "objdump45: -D takes --json, -m, -b and --cpu, not the other display options" << std::endl;
            return 2;
        }
        if (mapFiles.size() > 2) {
            std::cerr << "objdump45: -D takes at most two -m maps (a's and b's)" << std::endl;
            return 2;
        }
        return diffFiles(files[0], files[1], mapFiles, baseAddr, buildOpcodeTable(cpu), cpu, jsonMode);
    }

    if (sourceMode && (g_cycles || g_vice)) {
        std::cerr << "objdump45: --cycles and --vice are for the disassembly (-d), not --source" << std::endl;
        return 1;
    }
    if (compareMode && !jsonMode && htmlOut.empty()) treeMode = true;   // (alone: the comparison as text)
    if (compareMode && files.size() != 2) {
        std::cerr << "objdump45: --compare takes two files" << std::endl;
        return 1;
    }
    bool modelMode = jsonMode || treeMode || !htmlOut.empty();
    if (modelMode && (sourceMode || g_vice || showBasic || showDiff)) {
        std::cerr << "objdump45: --json, --html and --tree are not for --source, --vice, -bas or -D" << std::endl;
        return 1;
    }
    if (modelMode) {   // (everything there is: the other display options do not matter)
        showFileHeader = false;
        showSections = showSymbols = showRelocs = showContents = showDebug = false;
        showDisasm = true;
    }
    if (sourceMode || g_cycles || g_vice) showDisasm = true;
    if (g_vice && symFiles.empty()) symNone = true;   // VICE without labels: the addresses
    // If no display options given, default to showing file header (unless -bas is specified)
    if (!showFileHeader && !showSections && !showSymbols && !showRelocs &&
        !showContents && !showDisasm && !showBasic && !showDebug && !irMode) {
        std::cerr << "objdump45: no display option specified (use -f, -h, -t, -r, -s, -d, -a, -bas, --ir, --html, --tree or --json)" << std::endl;
        printUsage(argv[0]);
        return 1;
    }

    if (files.empty()) {
        std::cerr << "objdump45: no input files" << std::endl;
        printUsage(argv[0]);
        return 1;
    }

    // The opcode table of the CPU (--cpu); a C64 PRG's own when no --cpu is given
    auto opcodeTable = buildOpcodeTable(cpu);
    std::map<uint8_t, OpcodeInfo> table6510;

    // Symbol files (-S, #144): the ones named (a file, or a shipped set: c64,
    // mega65), else the CPU's shipped set (6502/6510: c64, else mega65; a
    // $0801 PRG's: c64); -S none: none
    auto loadSyms = [&](const std::string& name, std::map<uint32_t, std::string>& into, bool quiet) -> bool {
        std::string path = std::ifstream(name) ? name : shippedSymbolFile(name);
        if (path.empty()) {
            if (!quiet) std::cerr << "objdump45: -S " << name << ": no such file, and no shipped set of that name (c64, mega65)" << std::endl;
            return false;
        }
        std::string err;
        if (!loadSymbolFile(path, into, err)) { std::cerr << "objdump45: " << err << std::endl; return false; }
        LOG_INFO("objdump45", "symbols from " << path << " (" << into.size() << ")");
        return true;
    };
    std::map<uint32_t, std::string> c64Syms;
    bool c64Loaded = false;
    if (!symFiles.empty()) {
        for (const auto& f : symFiles)
            if (!loadSyms(f, g_fileSyms, false)) return 1;
    } else if (!symNone) {
        loadSyms(cpu == DisCpu::CPU6502 || cpu == DisCpu::CPU6510 ? "c64" : "mega65", g_fileSyms, true);
    }

    int exitCode = 0;
    Json models = Json::array();

    for (const auto& filename : files) {
        if (isDirectory(filename)) {
            std::cerr << "objdump45: " << filename << ": is a directory" << std::endl;
            exitCode = 1;
            continue;
        }
        std::ifstream in(filename, std::ios::binary);
        if (!in.is_open()) {
            std::cerr << "objdump45: " << filename << ": cannot open" << std::endl;
            exitCode = 1;
            continue;
        }

        std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)),
                                   std::istreambuf_iterator<char>());
        in.close();

        // (--source: a PRG or binary only: an object's code is not yet at its address)
        if (sourceMode) {
            O45File probe;
            std::string perr;
            if (O45OverlayFile::is(filename, data) || O45Reader::read(data, probe, perr)) {
                std::cerr << "objdump45: " << filename << ": --source takes a PRG or a binary (link the object first)" << std::endl;
                exitCode = 1;
                continue;
            }
        }
        // A code overlay file (ln45 <program>.ovd / .ov1, or a version 1 .ovl): a section per overlay,
        // at the address it runs at
        if (O45OverlayFile::is(filename, data)) {
            O45OverlayFile ov;
            std::string oerr;
            if (!O45OverlayFile::open(filename, data, ov, oerr)) {
                std::cerr << "objdump45: " << filename << ": " << oerr << std::endl;
                exitCode = 1;
                continue;
            }
            LOG_INFO("objdump45", filename << ": code overlay file (" << (ov.mapped ? "mapped" : "copied") << "), "
                                  << ov.overlays.size() << " overlay(s)");
            if (modelMode) {
                Json m = Json::object();
                m.set("file", filename).set("kind", "overlays").set("mapped", ov.mapped)
                 .set("region", (double)ov.region).set("loadAddress", (double)ov.loadAddress);
                Json ovs = Json::array(), syms = Json::array(), dis = Json::array();
                for (size_t i = 0; i < ov.overlays.size(); i++) {
                    const auto& o = ov.overlays[i];
                    Json j = Json::object();
                    j.set("name", o.name).set("size", (double)o.length).set("at", (double)o.at);
                    ovs.push(std::move(j));
                    std::map<uint32_t, std::string> osyms;
                    for (const auto& sy : ov.symbols)
                        if (sy.overlay == (int)i + 1 && !osyms.count(sy.address)) osyms[sy.address] = sy.name;
                    std::vector<uint8_t> body = ov.code(i);
                    if (!body.empty())
                        dis.push(disasmModel(body, ov.region, "overlay " + o.name, opcodeTable, osyms, filename, {}, nullptr, cpu));
                }
                for (const auto& sy : ov.symbols) {
                    Json j = Json::object();
                    j.set("name", sy.name).set("value", (double)sy.address)
                     .set("seg", sy.overlay >= 1 && sy.overlay <= (int)ov.overlays.size() ? ov.overlays[sy.overlay - 1].name : "?");
                    syms.push(std::move(j));
                }
                m.set("overlays", std::move(ovs)).set("symbols", std::move(syms)).set("disasm", std::move(dis));
                models.push(std::move(m));
                continue;
            }
            if (showFileHeader) {
                std::cout << std::endl;
                std::cout << filename << ":     file format code overlays (" << (ov.mapped ? "mapped" : "copied") << ")" << std::endl;
                printf("run address: $%04x, loaded at: $%05x, %zu overlays, %zu symbols\n",
                       ov.region, ov.loadAddress, ov.overlays.size(), ov.symbols.size());
            }
            if (showSections) {
                std::cout << std::endl << filename << ":" << std::endl << "Sections:" << std::endl;
                printf("Idx Name             Size       VMA        LMA\n");
                for (size_t i = 0; i < ov.overlays.size(); i++)
                    printf("%3zu %-16s %08x   %08x   %08x\n", i + 1, ov.overlays[i].name.c_str(),
                           ov.overlays[i].length, ov.region, ov.overlays[i].at);
            }
            if (showSymbols) {
                std::cout << std::endl << "SYMBOL TABLE:" << std::endl;
                for (const auto& s : ov.symbols)
                    printf("%08x g     %-16s %s\n", s.address,
                           s.overlay >= 1 && s.overlay <= (int)ov.overlays.size() ? ov.overlays[s.overlay - 1].name.c_str() : "?",
                           s.name.c_str());
            }
            for (size_t i = 0; i < ov.overlays.size(); i++) {
                const auto& o = ov.overlays[i];
                std::vector<uint8_t> body = ov.code(i);
                std::string label = "overlay " + o.name;
                if (body.empty() && o.length && (showContents || showDisasm)) {
                    std::cerr << "objdump45: " << filename << ": overlay " << o.name << ": its code file (.ov"
                              << o.file << ") was not found" << std::endl;
                    exitCode = 1;
                    continue;
                }
                if (showContents) hexDump(body, ov.region, label);
                if (showDisasm) {
                    std::map<uint32_t, std::string> syms;
                    for (const auto& s : ov.symbols)
                        if (s.overlay == (int)i + 1 && !syms.count(s.address)) syms[s.address] = s.name;
                    disassembleSection(body, ov.region, label.c_str(), opcodeTable, syms, filename, {}, nullptr, cpu);
                }
            }
            continue;
        }

        // a .lib archive: its members (--html / --json)
        if (modelMode && data.size() >= 4 && std::equal(AR45_MAGIC, AR45_MAGIC + 4, data.begin())) {
            Ar45Archive ar;
            std::string aerr;
            if (!Ar45Reader::read(data, ar, aerr)) {
                std::cerr << "objdump45: " << filename << ": " << aerr << std::endl;
                exitCode = 1;
                continue;
            }
            Json m = Json::object(), members = Json::array(), index = Json::array();
            m.set("file", filename).set("kind", "library");
            for (const auto& mem : ar.members) {
                O45File mo;
                std::string merr;
                if (O45Reader::read(mem.data, mo, merr)) members.push(objectModel(mo, mem.name, opcodeTable, cpu));
                else {
                    Json bad = Json::object();
                    bad.set("file", mem.name).set("kind", "unreadable").set("error", merr);
                    members.push(std::move(bad));
                }
            }
            for (const auto& e : ar.symbols) {
                Json j = Json::object();
                j.set("name", e.name).set("member", (double)e.memberIndex);
                index.push(std::move(j));
            }
            m.set("members", std::move(members)).set("index", std::move(index));
            models.push(std::move(m));
            continue;
        }
        if (irMode) {
            // (the record, read and printed by the back end)
            std::string ierr;
            if (files.size() > 1) std::cout << "\n" << filename << ":\n";
            if (!cc45cg::printIrRecord(data, std::cout, ierr)) {
                std::cerr << "objdump45: " << filename << ": " << ierr << std::endl;
                exitCode = 1;
            }
            continue;
        }
        // Try .o45/.o65 first
        O45File obj;
        std::string err;
        bool isObject = O45Reader::read(data, obj, err);
        if (isObject && modelMode) {
            models.push(objectModel(obj, filename, opcodeTable, cpu));
            continue;
        }
        if (isObject) {
            // ── .o45 / .o65 object file ──
            LOG_INFO("objdump45", filename << ": object, text " << obj.tlen << " bytes at $" << std::hex << obj.tbase
                                  << ", data " << std::dec << obj.dlen << " bytes");
            if (showFileHeader) printFileHeader(obj, filename);
            if (showSections)   printSectionHeaders(obj, filename);
            if (showSymbols)    printSymbolTable(obj, filename);
            if (showRelocs)     printRelocations(obj, filename);
            if (showContents)   printSectionContents(obj);
            if (showDebug)      printDebugInfo(obj, filename);
            if (showDisasm) {
                auto srcLines = buildSourceLineMap(obj);
                auto textNames = relocationNames(obj, obj.textRelocs, obj.textBody, obj.tbase);
                auto dataNames = relocationNames(obj, obj.dataRelocs, obj.dataBody, obj.dbase);
                disassembleSection(obj.textBody, obj.tbase, "TEXT", opcodeTable,
                                 sectionSymbols(obj, SEG_TEXT), filename, srcLines, &textNames, cpu);
                disassembleSection(obj.dataBody, obj.dbase, "DATA", opcodeTable,
                                 sectionSymbols(obj, SEG_DATA), filename, {}, &dataNames, cpu);
            }
        } else {
            // ── Raw binary or PRG ──
            bool isPrg = hasExtension(filename, ".prg");
            LOG_DEBUG("objdump45", filename << ": not an object (" << err << ")");

            // Check for BASIC dump mode
            if (showBasic && isPrg) {
                dumpBasicProgram(filename, showHex);
                continue;
            }

            uint32_t base = baseAddr;
            std::vector<uint8_t> body;

            if (isPrg) {
                if (data.size() < 2) {
                    std::cerr << "objdump45: " << filename << ": PRG file too small" << std::endl;
                    exitCode = 1;
                    continue;
                }
                uint16_t loadAddr = data[0] | (data[1] << 8);
                base = baseAddrSet ? baseAddr : loadAddr;
                body.assign(data.begin() + 2, data.end());
                LOG_INFO("objdump45", filename << ": PRG, " << body.size() << " bytes loaded at $" << std::hex << loadAddr);
            } else if (hasExtension(filename, ".bin") || baseAddrSet) {
                body = data;
                LOG_INFO("objdump45", filename << ": raw binary, " << body.size() << " bytes at $" << std::hex << base);
            } else {
                // Not a recognized format and no -b flag
                std::cerr << "objdump45: " << filename << ": " << err << std::endl;
                std::cerr << "  (use -b ADDR for raw binary files, or .prg/.bin extension)" << std::endl;
                exitCode = 1;
                continue;
            }

            if (modelMode) {
                Json m = Json::object();
                m.set("file", filename).set("kind", isPrg ? "prg" : "binary").set("base", (double)base).set("size", (double)body.size());
                std::map<uint32_t, std::string> prgSymbols;
                SourceLineMap srcLines;
                uint32_t textEnd = 0;
                std::string effectiveMap = mapFile;
                if (effectiveMap.empty() && isPrg && std::ifstream(filename.substr(0, filename.size() - 4) + ".map").good())
                    effectiveMap = filename.substr(0, filename.size() - 4) + ".map";
                if (!effectiveMap.empty()) {
                    prgSymbols = loadMapSymbols(effectiveMap);
                    srcLines = loadMapSourceLines(effectiveMap);
                    textEnd = loadMapTextEnd(effectiveMap);
                    m.set("map", effectiveMap);
                } else if (isPrg) {
                    loadDebugFile(filename.substr(0, filename.size() - 4) + ".dbg", prgSymbols, srcLines);
                }
                size_t stubSkip = 0;
                if (isPrg) {
                    uint32_t sysTarget = 0;
                    size_t stubSize = detectBasicStub(body, base, sysTarget);
                    if (stubSize) {
                        Json st = Json::object();
                        st.set("size", (double)stubSize).set("line", (double)(body[2] | (body[3] << 8))).set("sys", (double)sysTarget)
                          .set("hex", hex2(std::vector<uint8_t>(body.begin(), body.begin() + stubSize)));
                        m.set("stub", std::move(st));
                        stubSkip = stubSize;
                    }
                }
                size_t codeLen = body.size() - stubSkip;
                if (textEnd > 0 && textEnd > base + stubSkip && textEnd - (base + stubSkip) < codeLen) codeLen = textEnd - (base + stubSkip);
                std::vector<uint8_t> codeBody(body.begin() + stubSkip, body.begin() + stubSkip + codeLen);
                bool c64 = isPrg && !cpuSet && !baseAddrSet && base == 0x0801;
                if (c64 && table6510.empty()) table6510 = buildOpcodeTable(DisCpu::CPU6510);
                std::map<uint32_t, std::string> kept;
                bool swap = c64 && symFiles.empty() && !symNone;
                if (swap) {
                    if (!c64Loaded) { loadSyms("c64", c64Syms, true); c64Loaded = true; }
                    kept.swap(g_fileSyms);
                    g_fileSyms = c64Syms;
                }
                Json dis = Json::array();
                dis.push(disasmModel(codeBody, base + (uint32_t)stubSkip, stubSkip ? "code" : (isPrg ? "PRG" : "BIN"),
                                     c64 ? table6510 : opcodeTable, prgSymbols, filename, srcLines, nullptr,
                                     c64 ? DisCpu::CPU6510 : cpu,
                                     c64 ? "loaded at $0801: decoded as 6510 (C64) code; --cpu=45gs02 for MEGA65 code" : nullptr));
                if (swap) g_fileSyms.swap(kept);
                m.set("disasm", std::move(dis));
                Json syms = Json::array();
                for (const auto& [a, n] : prgSymbols) {
                    Json j = Json::object();
                    j.set("name", n).set("value", (double)a);
                    syms.push(std::move(j));
                }
                m.set("symbols", std::move(syms));
                if (stubSkip + codeLen < body.size()) {   // (past the map's text: data)
                    Json d = Json::object();
                    d.set("name", "DATA").set("base", (double)(base + stubSkip + codeLen))
                     .set("hex", hex2(std::vector<uint8_t>(body.begin() + stubSkip + codeLen, body.end())));
                    Json arr = Json::array();
                    arr.push(std::move(d));
                    m.set("data", std::move(arr));
                }
                models.push(std::move(m));
                continue;
            }
            if (showFileHeader) {
                std::cout << std::endl;
                std::cout << filename << ":     file format "
                          << (isPrg ? "prg" : "raw binary") << std::endl;
                printf("base address: $%04x, size: %zu bytes\n", base, body.size());
            }
            if (showContents) {
                hexDump(body, base, isPrg ? "PRG" : "BIN");
            }
            if (showDisasm) {
                std::map<uint32_t, std::string> prgSymbols;
                std::string effectiveMap = mapFile;
                // Auto-discover map file: foo.prg → foo.map
                if (effectiveMap.empty() && isPrg) {
                    std::string autoMap = filename.substr(0, filename.size() - 4) + ".map";
                    std::ifstream probe(autoMap);
                    if (probe.good()) {
                        effectiveMap = autoMap;
                    }
                }
                SourceLineMap srcLines;
                uint32_t textEnd = 0;
                if (!effectiveMap.empty()) {
                    LOG_INFO("objdump45", "symbols from the map " << effectiveMap);
                    prgSymbols = loadMapSymbols(effectiveMap);
                    srcLines = loadMapSourceLines(effectiveMap);
                    textEnd = loadMapTextEnd(effectiveMap);
                } else if (isPrg) {
                    // no map: the debug file (ln45 -g), foo.prg -> foo.dbg
                    LOG_INFO("objdump45", "symbols from the debug file " << filename.substr(0, filename.size() - 4) << ".dbg, if there");
                    loadDebugFile(filename.substr(0, filename.size() - 4) + ".dbg", prgSymbols, srcLines);
                }
                // Detect and render BASIC SYS stub before disassembly
                size_t stubSkip = 0;
                if (isPrg) {
                    uint32_t sysTarget = 0;
                    size_t stubSize = detectBasicStub(body, base, sysTarget);
                    if (stubSize > 0 && sourceMode) {
                        bool c64 = isPrg && !cpuSet && !baseAddrSet && base == 0x0801;
                        if (c64 && table6510.empty()) table6510 = buildOpcodeTable(DisCpu::CPU6510);
                        std::map<uint32_t, std::string> kept;
                        bool swap = c64 && symFiles.empty() && !symNone;
                        if (swap) {
                            if (!c64Loaded) { loadSyms("c64", c64Syms, true); c64Loaded = true; }
                            kept.swap(g_fileSyms);
                            g_fileSyms = c64Syms;
                        }
                        writeSource(body, base, isPrg, stubSize, sysTarget, c64 ? table6510 : opcodeTable,
                                    c64 ? DisCpu::CPU6510 : cpu, prgSymbols, dataRanges, entries, filename);
                        if (swap) g_fileSyms.swap(kept);
                        continue;
                    }
                    if (stubSize > 0 && !g_vice) {   // (VICE: its bytes as instructions too)
                        stubSkip = stubSize;
                        std::cout << std::endl;
                        printf("Disassembly of section PRG (%s):\n", filename.c_str());
                        printf("\n%08x <BASIC stub>:\n", base);
                        // Show raw bytes
                        printf("    %04x:\t", base);
                        for (size_t b = 0; b < stubSize; b++)
                            printf("%02x ", body[b]);
                        uint16_t lineNum = body[2] | (body[3] << 8);
                        printf("\t; %u SYS %u ($%04x)\n", lineNum, sysTarget, sysTarget);
                    }
                }

                // Limit disassembly to TEXT segment if map provides boundary
                size_t codeLen = body.size() - stubSkip;
                if (textEnd > 0 && textEnd > base + stubSkip) {
                    size_t textSize = textEnd - (base + stubSkip);
                    if (textSize < codeLen) codeLen = textSize;
                }
                std::vector<uint8_t> codeBody(body.begin() + stubSkip, body.begin() + stubSkip + codeLen);
                uint32_t codeBase = base + (uint32_t)stubSkip;
                // a C64 program (loaded at $0801) is 6510 code unless --cpu says otherwise
                bool c64 = isPrg && !cpuSet && !baseAddrSet && base == 0x0801;
                if (c64 && table6510.empty()) table6510 = buildOpcodeTable(DisCpu::CPU6510);
                if (sourceMode) {   // (no BASIC stub: all of it)
                    std::map<uint32_t, std::string> kept;
                    bool swap = c64 && symFiles.empty() && !symNone;
                    if (swap) {
                        if (!c64Loaded) { loadSyms("c64", c64Syms, true); c64Loaded = true; }
                        kept.swap(g_fileSyms);
                        g_fileSyms = c64Syms;
                    }
                    writeSource(body, base, isPrg, 0, 0, c64 ? table6510 : opcodeTable, c64 ? DisCpu::CPU6510 : cpu,
                                prgSymbols, dataRanges, entries, filename);
                    if (swap) g_fileSyms.swap(kept);
                    continue;
                }
                // (its symbols: the C64's, unless -S named some)
                std::map<uint32_t, std::string> kept;
                bool swap = c64 && symFiles.empty() && !symNone;
                if (swap) {
                    if (!c64Loaded) { loadSyms("c64", c64Syms, true); c64Loaded = true; }
                    kept.swap(g_fileSyms);
                    g_fileSyms = c64Syms;
                }
                disassembleSection(codeBody, codeBase,
                                 stubSkip ? "code" : (isPrg ? "PRG" : "BIN"),
                                 c64 ? table6510 : opcodeTable, prgSymbols, filename, srcLines, nullptr,
                                 c64 ? DisCpu::CPU6510 : cpu,
                                 c64 ? "loaded at $0801: decoded as 6510 (C64) code; --cpu=45gs02 for MEGA65 code" : nullptr);
                if (swap) g_fileSyms.swap(kept);
            }
            // -h, -t, -r silently produce no output for raw binaries
        }
    }
    if (modelMode) {
        objdump45Checks(models);
        if (compareMode && models.arr.size() == 2)
            models.arr.insert(models.arr.begin(), objdump45Compare(models.arr[0], models.arr[1]));
        std::string doc = models.dump();
        if (jsonMode) std::cout << doc << std::endl;
        if (treeMode) {
            std::cout.flush();
            objdump45Tree(models);
        }
        if (!htmlOut.empty()) {
            std::string title = compareMode ? files[0] + " → " + files[1]
                              : files.size() == 1 ? files[0] : std::to_string(files.size()) + " files";
            std::string page = objdump45HtmlPage(title, doc);
            if (htmlOut == "-") std::cout << page;
            else {
                std::ofstream out(htmlOut, std::ios::binary);
                if (!out || !(out << page)) {
                    std::cerr << "objdump45: " << htmlOut << ": cannot write" << std::endl;
                    return 1;
                }
                LOG_INFO("objdump45", "wrote " << htmlOut << " (" << page.size() << " bytes)");
            }
        }
    }

    return exitCode;
}
