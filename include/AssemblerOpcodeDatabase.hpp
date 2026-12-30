#pragma once
#include <string>
#include <vector>
#include <map>
#include <cstdint>
#include "AssemblerTypes.hpp"

class AssemblerOpcodeDatabase {
public:
    static uint8_t getOpcode(const std::string& mnemonic, AddressingMode mode);
    static std::vector<AddressingMode> getValidAddressingModes(const std::string& mnemonic);
    static bool isValidMode(const std::string& mnemonic, AddressingMode mode);
    static std::string AddressingModeToString(AddressingMode mode);

    static const std::map<std::pair<std::string, AddressingMode>, uint8_t>& getOpcodeMap();

    // The NMOS 6502's (6510's) documented instructions (#384, .cpu 6502): the
    // 45GS02 encodes them the same. ($EA, the 6502's NOP, is ca45's eom.)
    static bool isOn6502(const std::string& mnemonic, AddressingMode mode);

    // The NMOS 6502's stable undocumented instructions (#1241, .cpu 6502x /
    // 6510x, --cpu 6502x): LAX SAX DCP ISC SLO RLA SRE RRA ANC ALR ARR SBX
    // and the NOPs with operands; not XAA/ANE, LXA, SHA/SHX/SHY/TAS. Their
    // opcodes are other instructions on the 45GS02, so they are looked up only
    // while on (per thread: the lexer turns it on for a source with .cpu
    // 6502x, ca45 for --cpu 6502x).
    static void setUndocumented(bool on);
    static bool undocumented();
    static const std::map<std::pair<std::string, AddressingMode>, uint8_t>& undocumentedMap();
    static bool isUndocumentedMnemonic(const std::string& mnemonic);
};
