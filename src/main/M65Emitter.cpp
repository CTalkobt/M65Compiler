#include <functional>
#include "M65Emitter.hpp"
#include "AssemblerOpcodeDatabase.hpp"
#include <iomanip>
#include <sstream>
#include <algorithm>
#include <cctype>
#include <iostream>
#include <stdexcept>

M65Emitter::M65Emitter(std::ostream& out, uint32_t zpStart) : out(&out), mode(Mode::TEXT), zeroPageStart(zpStart) {
    scratchZP_ = (uint8_t)zpStart;
    scratchZP2_ = (uint8_t)zpStart + 2;
    scratchZP3_ = (uint8_t)zpStart + 4;
}
M65Emitter::M65Emitter(std::vector<uint8_t>& binary, uint32_t zpStart) : binary(&binary), mode(Mode::BINARY), zeroPageStart(zpStart) {
    currentAddress = 0; // Will be set by setAddress()
    scratchZP_ = (uint8_t)zpStart;
    scratchZP2_ = (uint8_t)zpStart + 2;
    scratchZP3_ = (uint8_t)zpStart + 4;
}

static std::string hex8(uint8_t val) {
    std::stringstream ss;
    ss << "$" << std::hex << std::uppercase << std::setfill('0') << std::setw(2) << (int)val;
    return ss.str();
}

static std::string hex16(uint16_t val) {
    std::stringstream ss;
    ss << "$" << std::hex << std::uppercase << std::setfill('0') << std::setw(4) << (int)val;
    return ss.str();
}

static std::string hex32(uint32_t val) {
    std::stringstream ss;
    ss << "$" << std::hex << std::uppercase << std::setfill('0') << std::setw(8) << val;
    return ss.str();
}

void M65Emitter::emitDirective(const std::string& name, const std::string& arg) {
    if (mode == Mode::TEXT) {
        *out << "    ." << name;
        if (!arg.empty()) *out << " " << arg;
        *out << std::endl;
    }
}

void M65Emitter::emitRaw(const std::string& text) {
    if (mode == Mode::TEXT) {
        *out << text << std::endl;
    }
}

void M65Emitter::emitByte(uint8_t b) {
    if (mode == Mode::BINARY) {
        binary->push_back(b);
        currentAddress++;
    }
    else emitText(".byte", hex8(b));
}
void M65Emitter::emitWord(uint16_t w) {
    if (mode == Mode::BINARY) {
        binary->push_back(w & 0xFF);
        binary->push_back(w >> 8);
        currentAddress += 2;
    }
    else emitText(".word", hex16(w));
}

void M65Emitter::emitWordReloc(const std::string& symbolName, uint16_t value) {
    if (mode == Mode::BINARY) {
        symbolRelocs_.push_back({currentAddress, symbolName, 0x80, 0, relocScope_, relocLocalScope_}); // R_WORD at current pos
        binary->push_back(value & 0xFF);
        binary->push_back(value >> 8);
        currentAddress += 2;
    }
    else emitText(".word", symbolName);
}

void M65Emitter::setAddress(uint32_t addr) {
    if (!addressSet) {
        currentAddress = addr;
        addressSet = true;
        if (mode == Mode::TEXT) emitText(".org", hex16((uint16_t)addr));
        return;
    }

    if (addr < currentAddress) {
        throw std::runtime_error("Cannot set address backward: current=" + hex16((uint16_t)currentAddress) + " new=" + hex16((uint16_t)addr));
    }

    if (addr > currentAddress) {
        uint32_t gap = addr - currentAddress;
        if (mode == Mode::BINARY) {
            for (uint32_t i = 0; i < gap; ++i) binary->push_back(0);
        } else {
            emitText(".org", hex16((uint16_t)addr));
        }
        currentAddress = addr;
    }
}
void M65Emitter::emitText(const std::string& mnemonic, const std::string& operand) {
    *out << "    " << std::left << std::setw(8) << mnemonic << operand << std::endl;
}

void M65Emitter::emitLabel(const std::string& label) {
    if (mode == Mode::TEXT) *out << label << ":" << std::endl;
}

void M65Emitter::emitComment(const std::string& comment) {
    if (mode == Mode::TEXT) *out << "    ; " << comment << std::endl;
}

thread_local bool M65Emitter::lower6502 = false;

void M65Emitter::emitInstruction(const std::string& mnemonic, AddressingMode amode, uint32_t value, bool hasValue) {
    if (mode == Mode::BINARY && quadPending_ && !lowering_) {
        // a Q instruction (quadPrefix): the operand's relocations, recorded
        // for its one access, are recorded again for each of its 4 bytes
        quadPending_ = false;
        std::string mn = mnemonic;
        std::transform(mn.begin(), mn.end(), mn.begin(), [](unsigned char c) { return std::tolower(c); });
        std::vector<std::string> rel;
        for (size_t k = 0; k < symbolRelocs_.size();)
            if (symbolRelocs_[k].address == currentAddress + 1) { rel.push_back(symbolRelocs_[k].symbolName); symbolRelocs_.erase(symbolRelocs_.begin() + k); }
            else ++k;
        lowering_ = true;
        bool done = false;
        try { done = emitQuad6502(mn, amode, value, hasValue, rel); } catch (...) { lowering_ = false; throw; }
        lowering_ = false;
        if (!done) throw std::runtime_error("'" + mn + "q' (a 45GS02 Q instruction) has no 6502 form here yet (--target=c64)");
        return;
    }
    if (mode == Mode::BINARY && lower6502 && !lowering_) {
        std::string mn = mnemonic;
        std::transform(mn.begin(), mn.end(), mn.begin(), [](unsigned char c) { return std::tolower(c); });
        if (!AssemblerOpcodeDatabase::isOn6502(mn, amode)) {
            // relocations recorded for the operand (at the next byte but one)
            // move with it
            uint32_t start = currentAddress;
            size_t symN = symbolRelocs_.size(), immN = immediateRelocs_.size(), spN = spBaseRelocs_.size();
            lowering_ = true;
            operandAt_ = 0;
            operandMore_.clear();
            bool done = false;
            try { done = emit6502(mn, amode, value, hasValue); } catch (...) { lowering_ = false; throw; }
            lowering_ = false;
            if (done) {
                if (operandAt_) {
                    auto move = [&](auto& v, size_t n) {
                        for (size_t k = 0; k < n; ++k)
                            if (v[k].address == start + 1) {
                                v[k].address = operandAt_;
                                for (uint32_t at : operandMore_) { auto c = v[k]; c.address = at; v.push_back(c); }
                            }
                    };
                    move(symbolRelocs_, symN);
                    move(immediateRelocs_, immN);
                    move(spBaseRelocs_, spN);
                }
                return;
            }
            // (not lowered: written as it is, check6502 reports it)
        }
    }
    if (mode == Mode::TEXT) {
        std::string operand = "";
        if (hasValue) {
            switch (amode) {
                case AddressingMode::IMMEDIATE: operand = "#" + hex8((uint8_t)value); break;
                case AddressingMode::IMMEDIATE16: operand = "#" + hex16((uint16_t)value); break;
                case AddressingMode::BASE_PAGE: operand = hex8((uint8_t)value); break;
                case AddressingMode::BASE_PAGE_X: operand = hex8((uint8_t)value) + ",x"; break;
                case AddressingMode::BASE_PAGE_Y: operand = hex8((uint8_t)value) + ",y"; break;
                case AddressingMode::ABSOLUTE:
                    // Emit ZP-range addresses as 2-digit hex so the assembler
                    // can select base-page addressing (saves 1 byte per instruction)
                    operand = (value < 256) ? hex8((uint8_t)value) : hex16((uint16_t)value);
                    break;
                case AddressingMode::ABSOLUTE_X:
                    operand = ((value < 256) ? hex8((uint8_t)value) : hex16((uint16_t)value)) + ",x";
                    break;
                case AddressingMode::ABSOLUTE_Y:
                    operand = ((value < 256) ? hex8((uint8_t)value) : hex16((uint16_t)value)) + ",y";
                    break;
                case AddressingMode::INDIRECT: operand = "(" + hex8((uint8_t)value) + ")"; break;
                case AddressingMode::BASE_PAGE_X_INDIRECT: operand = "(" + hex8((uint8_t)value) + ",x)"; break;
                case AddressingMode::BASE_PAGE_INDIRECT_Y: operand = "(" + hex8((uint8_t)value) + "),y"; break;
                case AddressingMode::BASE_PAGE_INDIRECT_Z: operand = "(" + hex8((uint8_t)value) + "),z"; break;
                case AddressingMode::BASE_PAGE_INDIRECT_SP_Y: operand = "(" + hex8((uint8_t)value) + ",sp),y"; break;
                case AddressingMode::ABSOLUTE_INDIRECT: operand = "(" + hex16((uint16_t)value) + ")"; break;
                case AddressingMode::ABSOLUTE_X_INDIRECT: operand = "(" + hex16((uint16_t)value) + ",x)"; break;
                case AddressingMode::STACK_RELATIVE: operand = std::to_string((int)value) + ",sp"; break;
                case AddressingMode::FLAT_INDIRECT_Z: operand = "[" + hex8((uint8_t)value) + "],z"; break;
                case AddressingMode::RELATIVE: {
                    int v = (int)(int8_t)value + 2; // +2 for BRA instruction size: offset → target
                    operand = "*" + (v >= 0 ? std::string("+") : "") + std::to_string(v);
                    break;
                }
                case AddressingMode::RELATIVE16: {
                    int v = (int)(int16_t)value + 3; // +3 for BRA word instruction size
                    operand = "*" + (v >= 0 ? std::string("+") : "") + std::to_string(v);
                    break;
                }
                default: operand = hex16((uint16_t)value); break;
            }
        } else if (amode == AddressingMode::ACCUMULATOR) {
            operand = "a";
        }
        emitText(mnemonic, operand);
    } else {
        std::string lowerMnemonic = mnemonic;
        std::transform(lowerMnemonic.begin(), lowerMnemonic.end(), lowerMnemonic.begin(), [](unsigned char c){ return std::tolower(c); });
        uint8_t op = AssemblerOpcodeDatabase::getOpcode(lowerMnemonic, amode);
        if (op == 0 && lowerMnemonic != "brk") {
            std::string msg = "'" + lowerMnemonic + "' does not support addressing mode '"
                + AssemblerOpcodeDatabase::AddressingModeToString(amode) + "'";
            auto validModes = AssemblerOpcodeDatabase::getValidAddressingModes(lowerMnemonic);
            if (!validModes.empty()) {
                msg += "; supported modes: ";
                for (size_t i = 0; i < validModes.size(); ++i) {
                    if (i > 0) msg += ", ";
                    msg += AssemblerOpcodeDatabase::AddressingModeToString(validModes[i]);
                }
            }
            if (amode == AddressingMode::STACK_RELATIVE) {
                msg += " (note: stack-relative is only available via simulated ops for lda/sta/ldx/ldy/ldz/stx/sty/stz/inc/dec/inw/dew/phw)";
            }
            throw std::runtime_error(msg);
        }
        emitByte(op);
        if (hasValue) {
            switch (amode) {
                case AddressingMode::BASE_PAGE:
                case AddressingMode::BASE_PAGE_X:
                case AddressingMode::BASE_PAGE_Y:
                case AddressingMode::INDIRECT:
                case AddressingMode::BASE_PAGE_X_INDIRECT:
                case AddressingMode::BASE_PAGE_INDIRECT_Y:
                case AddressingMode::BASE_PAGE_INDIRECT_Z:
                case AddressingMode::FLAT_INDIRECT_Z: {
                    int width = 1;   // (bytes of the base page the instruction reaches)
                    if (amode == AddressingMode::BASE_PAGE_X || amode == AddressingMode::BASE_PAGE_Y ||
                        amode == AddressingMode::BASE_PAGE_X_INDIRECT)
                        width = indexReach_ > 0 ? indexReach_ : 0x100;   // (indexed: .bpindex, or any byte above it)
                    else if (amode == AddressingMode::FLAT_INDIRECT_Z) width = 4;
                    else if (amode != AddressingMode::BASE_PAGE && amode != AddressingMode::BASE_PAGE_X &&
                             amode != AddressingMode::BASE_PAGE_Y) width = 2;
                    else if (quadNext_) width = 4;
                    else if (lowerMnemonic == "inw" || lowerMnemonic == "dew" ||
                             lowerMnemonic == "asw" || lowerMnemonic == "row") width = 2;
                    emitByte(zarOperand((uint8_t)value, width));
                    break;
                }
                case AddressingMode::IMMEDIATE:
                case AddressingMode::BASE_PAGE_INDIRECT_SP_Y:
                case AddressingMode::STACK_RELATIVE:
                case AddressingMode::RELATIVE:
                    emitByte((uint8_t)value);
                    break;
                case AddressingMode::ABSOLUTE:
                case AddressingMode::ABSOLUTE_X:
                case AddressingMode::ABSOLUTE_Y:
                case AddressingMode::ABSOLUTE_INDIRECT:
                case AddressingMode::ABSOLUTE_X_INDIRECT:
                    emitWord(zpAbsOperand((uint16_t)value));
                    break;
                case AddressingMode::IMMEDIATE16:
                case AddressingMode::RELATIVE16:
                    emitWord((uint16_t)value);
                    break;
                default:
                    break;
            }
        }
    }
}

void M65Emitter::lda_imm(uint8_t val) { ms_.setConst(REG_A, val); emitInstruction("lda", AddressingMode::IMMEDIATE, val, true); }
void M65Emitter::ldx_imm(uint8_t val) { ms_.setConst(REG_X, val); emitInstruction("ldx", AddressingMode::IMMEDIATE, val, true); }
void M65Emitter::ldy_imm(uint8_t val) { ms_.setConst(REG_Y, val); emitInstruction("ldy", AddressingMode::IMMEDIATE, val, true); }
void M65Emitter::ldz_imm(uint8_t val) { ms_.setConst(REG_Z, val); emitInstruction("ldz", AddressingMode::IMMEDIATE, val, true); }
void M65Emitter::phw_imm(uint16_t val) { ms_.spModified(); emitInstruction("phw", AddressingMode::IMMEDIATE16, val, true); }  // PHW changes stack layout; resets push tracking
void M65Emitter::adc_imm(uint8_t val) {
    // ADC depends on carry, so only propagate if both A and C are known
    if (ms_.reg[REG_A].isConst() && ms_.flags.c != FlagState::F_UNKNOWN) {
        int carry = (ms_.flags.c == FlagState::F_SET) ? 1 : 0;
        int result = (int)(ms_.reg[REG_A].constVal & 0xFF) + val + carry;
        ms_.setConst(REG_A, result & 0xFF);
        ms_.flags.setCarry(result > 0xFF);
        // V flag is complex; leave as unknown. setConst already set N/Z.
        ms_.flags.v = FlagState::F_UNKNOWN;
    } else {
        ms_.invalidateReg(REG_A); ms_.flags.invalidate();
    }
    emitInstruction("adc", AddressingMode::IMMEDIATE, val, true);
}
void M65Emitter::sbc_imm(uint8_t val) {
    if (ms_.reg[REG_A].isConst() && ms_.flags.c != FlagState::F_UNKNOWN) {
        int borrow = (ms_.flags.c == FlagState::F_SET) ? 0 : 1;
        int result = (int)(ms_.reg[REG_A].constVal & 0xFF) - val - borrow;
        ms_.setConst(REG_A, result & 0xFF);
        ms_.flags.setCarry(result >= 0);
        ms_.flags.v = FlagState::F_UNKNOWN;
    } else {
        ms_.invalidateReg(REG_A); ms_.flags.invalidate();
    }
    emitInstruction("sbc", AddressingMode::IMMEDIATE, val, true);
}
void M65Emitter::and_imm(uint8_t val) {
    if (ms_.reg[REG_A].isConst()) {
        ms_.setConst(REG_A, (ms_.reg[REG_A].constVal & 0xFF) & val);
    } else if (val == 0) {
        ms_.setConst(REG_A, 0);
    } else {
        ms_.invalidateReg(REG_A);
        // AND preserves nonzero only if both operands have overlapping set bits
        ms_.flags.setNZ(REG_A);
    }
    emitInstruction("and", AddressingMode::IMMEDIATE, val, true);
}
void M65Emitter::ora_imm(uint8_t val) {
    if (ms_.reg[REG_A].isConst()) {
        ms_.setConst(REG_A, (ms_.reg[REG_A].constVal & 0xFF) | val);
    } else if (val != 0) {
        // ORA with non-zero always produces non-zero
        ms_.invalidateMirrorsOfPub(REG_A);
        ms_.reg[REG_A] = ValueInfo::nonZero();
        ms_.flags.setNZFromValue(ms_.reg[REG_A], (int8_t)REG_A);
    } else {
        // ORA #0 is a no-op on A value, but sets N/Z flags
        ms_.flags.setNZFromValue(ms_.reg[REG_A], (int8_t)REG_A);
    }
    emitInstruction("ora", AddressingMode::IMMEDIATE, val, true);
}
void M65Emitter::eor_imm(uint8_t val) {
    if (ms_.reg[REG_A].isConst()) {
        ms_.setConst(REG_A, ((ms_.reg[REG_A].constVal & 0xFF) ^ val));
    } else {
        ms_.invalidateReg(REG_A); ms_.flags.setNZ(REG_A);
    }
    emitInstruction("eor", AddressingMode::IMMEDIATE, val, true);
}
void M65Emitter::cmp_imm(uint8_t val) {
    // CMP sets N/Z/C but doesn't modify A
    if (ms_.reg[REG_A].isConst()) {
        uint8_t a = (uint8_t)(ms_.reg[REG_A].constVal & 0xFF);
        ms_.flags.z = (a == val) ? FlagState::F_SET : FlagState::F_CLEAR;
        ms_.flags.c = (a >= val) ? FlagState::F_SET : FlagState::F_CLEAR;
        uint8_t diff = a - val;
        ms_.flags.n = (diff & 0x80) ? FlagState::F_SET : FlagState::F_CLEAR;
        ms_.flags.nzSourceReg = -1; // CMP result, not a register load
    } else {
        ms_.flags.invalidate();
    }
    emitInstruction("cmp", AddressingMode::IMMEDIATE, val, true);
}
void M65Emitter::cpx_imm(uint8_t val) {
    if (ms_.reg[REG_X].isConst()) {
        uint8_t x = (uint8_t)(ms_.reg[REG_X].constVal & 0xFF);
        ms_.flags.z = (x == val) ? FlagState::F_SET : FlagState::F_CLEAR;
        ms_.flags.c = (x >= val) ? FlagState::F_SET : FlagState::F_CLEAR;
        uint8_t diff = x - val;
        ms_.flags.n = (diff & 0x80) ? FlagState::F_SET : FlagState::F_CLEAR;
        ms_.flags.nzSourceReg = -1;
    } else {
        ms_.flags.invalidate();
    }
    emitInstruction("cpx", AddressingMode::IMMEDIATE, val, true);
}
void M65Emitter::cpx_zp(uint8_t addr) { ms_.flags.invalidate(); emitInstruction("cpx", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::cpx_abs(uint16_t addr) { ms_.flags.invalidate(); emitInstruction("cpx", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::cpy_imm(uint8_t val) {
    if (ms_.reg[REG_Y].isConst()) {
        uint8_t y = (uint8_t)(ms_.reg[REG_Y].constVal & 0xFF);
        ms_.flags.z = (y == val) ? FlagState::F_SET : FlagState::F_CLEAR;
        ms_.flags.c = (y >= val) ? FlagState::F_SET : FlagState::F_CLEAR;
        uint8_t diff = y - val;
        ms_.flags.n = (diff & 0x80) ? FlagState::F_SET : FlagState::F_CLEAR;
        ms_.flags.nzSourceReg = -1;
    } else {
        ms_.flags.invalidate();
    }
    emitInstruction("cpy", AddressingMode::IMMEDIATE, val, true);
}

// --- Absolute Mode ---
void M65Emitter::lda_abs(uint16_t addr) { ms_.invalidateReg(REG_A); emitInstruction("lda", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::ldx_abs(uint16_t addr) { ms_.invalidateReg(REG_X); emitInstruction("ldx", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::ldy_abs(uint16_t addr) { ms_.invalidateReg(REG_Y); emitInstruction("ldy", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::ldz_abs(uint16_t addr) { ms_.invalidateReg(REG_Z); emitInstruction("ldz", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::sta_abs(uint16_t addr) { ms_.storeAbs(addr, REG_A); emitInstruction("sta", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::stx_abs(uint16_t addr) { ms_.storeAbs(addr, REG_X); emitInstruction("stx", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::sty_abs(uint16_t addr) { ms_.storeAbs(addr, REG_Y); emitInstruction("sty", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::stz_abs(uint16_t addr) { ms_.storeAbs(addr, REG_Z); emitInstruction("stz", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::lda_abs_x(uint16_t addr) { ms_.invalidateReg(REG_A); emitInstruction("lda", AddressingMode::ABSOLUTE_X, addr, true); }
void M65Emitter::sta_abs_x(uint16_t addr) {
    // Indexed store — if X is a known constant, track the exact target address
    if (ms_.reg[REG_X].isConst()) {
        uint16_t target = addr + (uint16_t)(ms_.reg[REG_X].constVal & 0xFF);
        ms_.storeAbs(target, REG_A);
    }
    emitInstruction("sta", AddressingMode::ABSOLUTE_X, addr, true);
}
void M65Emitter::stz_abs_x(uint16_t addr) {
    if (ms_.reg[REG_X].isConst()) {
        uint16_t target = addr + (uint16_t)(ms_.reg[REG_X].constVal & 0xFF);
        ms_.storeAbs(target, REG_Z);
    }
    emitInstruction("stz", AddressingMode::ABSOLUTE_X, addr, true);
}
void M65Emitter::adc_abs(uint16_t addr) { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); emitInstruction("adc", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::sbc_abs(uint16_t addr) { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); emitInstruction("sbc", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::and_abs(uint16_t addr) { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); emitInstruction("and", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::ora_abs(uint16_t addr) { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); emitInstruction("ora", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::eor_abs(uint16_t addr) { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); emitInstruction("eor", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::cmp_abs(uint16_t addr) { ms_.flags.invalidate(); emitInstruction("cmp", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::asl_abs(uint16_t addr) { ms_.invalidateAbs(addr); ms_.flags.invalidate(); emitInstruction("asl", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::rol_abs(uint16_t addr) { ms_.invalidateAbs(addr); ms_.flags.invalidate(); emitInstruction("rol", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::lsr_abs(uint16_t addr) { ms_.invalidateAbs(addr); ms_.flags.invalidate(); emitInstruction("lsr", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::ror_abs(uint16_t addr) { ms_.invalidateAbs(addr); ms_.flags.invalidate(); emitInstruction("ror", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::inc_abs(uint16_t addr) { ms_.invalidateAbs(addr); ms_.flags.invalidate(); emitInstruction("inc", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::dec_abs(uint16_t addr) { ms_.invalidateAbs(addr); ms_.flags.invalidate(); emitInstruction("dec", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::inc_abs_x(uint16_t addr) { ms_.invalidateAbs(addr); ms_.flags.invalidate(); emitInstruction("inc", AddressingMode::ABSOLUTE_X, addr, true); }
void M65Emitter::dec_abs_x(uint16_t addr) { ms_.invalidateAbs(addr); ms_.flags.invalidate(); emitInstruction("dec", AddressingMode::ABSOLUTE_X, addr, true); }
void M65Emitter::bit_abs(uint16_t addr) { ms_.flags.invalidate(); emitInstruction("bit", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::asw_abs(uint16_t addr) { ms_.invalidateAbs(addr); ms_.invalidateAbs(addr+1); ms_.flags.invalidate(); emitInstruction("asw", AddressingMode::ABSOLUTE, addr, true); }
void M65Emitter::row_abs(uint16_t addr) { ms_.invalidateAbs(addr); ms_.invalidateAbs(addr+1); ms_.flags.invalidate(); emitInstruction("row", AddressingMode::ABSOLUTE, addr, true); }

// --- Zero Page Mode ---
void M65Emitter::lda_zp(uint8_t addr) { ms_.setRegFromZP(REG_A, addr); emitInstruction("lda", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::ldx_zp(uint8_t addr) { ms_.setRegFromZP(REG_X, addr); emitInstruction("ldx", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::ldy_zp(uint8_t addr) { ms_.setRegFromZP(REG_Y, addr); emitInstruction("ldy", AddressingMode::BASE_PAGE, addr, true); }
// LDZ has no base-page mode ("ldz $xx" is absolute $00xx and ignores the base
// page register), so load through A, preserving A.
void M65Emitter::ldz_zp(uint8_t addr) {
    emitInstruction("pha", AddressingMode::IMPLIED);
    emitInstruction("lda", AddressingMode::BASE_PAGE, addr, true);
    emitInstruction("taz", AddressingMode::IMPLIED);
    emitInstruction("pla", AddressingMode::IMPLIED);
    ms_.setRegFromZP(REG_Z, addr);
    ms_.flags.invalidate();
}
void M65Emitter::sta_zp(uint8_t addr) { ms_.storeZP(addr, REG_A); emitInstruction("sta", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::stx_zp(uint8_t addr) { ms_.storeZP(addr, REG_X); emitInstruction("stx", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::sty_zp(uint8_t addr) { ms_.storeZP(addr, REG_Y); emitInstruction("sty", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::stz_zp(uint8_t addr) { ms_.storeZP(addr, REG_Z); emitInstruction("stz", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::adc_zp(uint8_t addr) { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); emitInstruction("adc", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::sbc_zp(uint8_t addr) { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); emitInstruction("sbc", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::and_zp(uint8_t addr) { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); emitInstruction("and", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::ora_zp(uint8_t addr) { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); emitInstruction("ora", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::eor_zp(uint8_t addr) { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); emitInstruction("eor", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::cmp_zp(uint8_t addr) { ms_.flags.invalidate(); emitInstruction("cmp", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::bit_zp(uint8_t addr) { ms_.flags.invalidate(); emitInstruction("bit", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::asl_zp(uint8_t addr) { ms_.invalidateZP(addr); ms_.flags.invalidate(); emitInstruction("asl", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::lsr_zp(uint8_t addr) { ms_.invalidateZP(addr); ms_.flags.invalidate(); emitInstruction("lsr", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::rol_zp(uint8_t addr) { ms_.invalidateZP(addr); ms_.flags.invalidate(); emitInstruction("rol", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::ror_zp(uint8_t addr) { ms_.invalidateZP(addr); ms_.flags.invalidate(); emitInstruction("ror", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::inc_zp(uint8_t addr) { ms_.invalidateZP(addr); ms_.flags.invalidate(); emitInstruction("inc", AddressingMode::BASE_PAGE, addr, true); }
void M65Emitter::dec_zp(uint8_t addr) { ms_.invalidateZP(addr); ms_.flags.invalidate(); emitInstruction("dec", AddressingMode::BASE_PAGE, addr, true); }

// --- Other Addressing Modes ---
void M65Emitter::recordSpBaseReloc(uint16_t addend) {
    // In BINARY mode, record the address of the upcoming 16-bit operand
    // (currentAddress + 1 for the opcode byte) as an __sp_base relocation site.
    if (mode == Mode::BINARY) {
        spBaseRelocs_.push_back({currentAddress + 1, addend});
    }
}

void M65Emitter::recordSymbolReloc(const std::string& name) {
    // In BINARY mode, record the address of the upcoming 16-bit operand
    // as a symbol relocation site (for simulated ops referencing global symbols).
    if (mode == Mode::BINARY) {
        symbolRelocs_.push_back({currentAddress + 1, name, 0x80, 0, relocScope_, relocLocalScope_}); // R_WORD
    }
}

uint8_t M65Emitter::zarOperand(uint8_t value, int width) {
    if (operandRelocated_) return value;
    if (!zarSym_.empty() && value >= zarStart_ && value < zarStart_ + zarLen_) {
        if (mode == Mode::BINARY)   // (the byte is the next one: currentAddress)
            symbolRelocs_.push_back({currentAddress, zarSym_, 0xE0, 0, relocScope_, relocLocalScope_}); // R_LOWX
        return (uint8_t)(value - zarStart_);
    }
    for (const auto& z : zpRanges_)
        if (value >= z.start && value < z.start + z.len) {
            if (mode == Mode::BINARY)
                symbolRelocs_.push_back({currentAddress, z.sym, 0xE0, 0, relocScope_, relocLocalScope_}); // R_LOWX
            return (uint8_t)(value - z.start);
        }
    if (value + width > 0x30 && value < 0x80)
        bpPoolTop_ = std::max(bpPoolTop_, std::min(value + width, 0x80));
    if (mode == Mode::BINARY) {
        if (procName_.empty()) outsideZpUses_.push_back({currentAddress, value, width});
        else {
            auto& m = procZpUses_[procName_];
            for (int k = 0; k < width && value + k < 0x100; k++) m.set(value + k);
        }
    }
    return value;
}

uint16_t M65Emitter::zpAbsOperand(uint16_t value) {
    if (operandRelocated_) return value;
    for (const auto& z : zpRanges_)
        if (value >= z.start && value < z.start + z.len) {
            if (mode == Mode::BINARY)   // (the word is the next two bytes)
                symbolRelocs_.push_back({currentAddress, z.sym, 0x80, 0, relocScope_, relocLocalScope_}); // R_WORD
            return (uint16_t)(value - z.start);
        }
    return value;
}

void M65Emitter::recordSymbolRelocLo(const std::string& name, int highByte) {
    if (mode == Mode::BINARY) {
        if (highByte >= 0)
            symbolRelocs_.push_back({currentAddress + 1, name, 0xE0, (uint8_t)highByte, relocScope_, relocLocalScope_}); // R_LOWX
        else
            symbolRelocs_.push_back({currentAddress + 1, name, 0x20, 0, relocScope_, relocLocalScope_}); // R_LOW
    }
}

void M65Emitter::recordSymbolRelocHi(const std::string& name, uint8_t lowByte) {
    if (mode == Mode::BINARY) {
        symbolRelocs_.push_back({currentAddress + 1, name, 0x40, lowByte, relocScope_, relocLocalScope_}); // R_HIGH
    }
}

void M65Emitter::recordDataRelocLo(const std::string& name, uint8_t highByte) {
    if (mode == Mode::BINARY)
        symbolRelocs_.push_back({currentAddress, name, 0xE0, highByte, relocScope_, relocLocalScope_}); // R_LOWX
}

void M65Emitter::recordDataRelocHi(const std::string& name, uint8_t lowByte) {
    if (mode == Mode::BINARY)
        symbolRelocs_.push_back({currentAddress, name, 0x40, lowByte, relocScope_, relocLocalScope_}); // R_HIGH
}

void M65Emitter::recordSymbolReloc32Bit(const std::string& name) {
    if (mode == Mode::BINARY) {
        symbolRelocs_.push_back({currentAddress + 1, name, 0xA0, 0, relocScope_, relocLocalScope_}); // R_LINEAR32
    }
}

// Phase 78: Record immediate relocation for SMC parameter
void M65Emitter::recordImmediateReloc(const std::string& symbolName, bool isSixteenBit) {
    if (mode == Mode::BINARY) {
        uint8_t relocType = isSixteenBit ? 0x01 : 0x00;  // R_IMM16 or R_IMM8
        // Offset points to the immediate byte(s) in the instruction
        uint32_t immOffset = isSixteenBit ? (currentAddress - 1) : (currentAddress);
        immediateRelocs_.push_back({immOffset, symbolName, relocType});
    }
}

void M65Emitter::setupFramePointer() {
    // Compute FP from current SP: FP = SP + 1
    uint8_t fp = framePointerZP_;
    tsx();
    txa();
    clc();
    adc_imm(1);
    sta_zp(fp);
    lda_imm((spBase_ >> 8) & 0xFF);
    sta_zp(fp + 1);
}

void M65Emitter::restoreFramePointer() {
    // Pop saved FP from stack (reverse of setupFramePointer save)
    uint8_t fp = framePointerZP_;
    pla();
    sta_zp(fp + 1);
    pla();
    sta_zp(fp);
}

// The frame is reached as (FP),Y. An offset past 255 (a frame or
// parameter area over 255 bytes) goes through $FB/$FC = FP + the offset's
// high byte, with A preserved (the carry is changed). Returns the pointer to
// index and sets Y.
uint8_t M65Emitter::framePtrFor(uint16_t offset) {
    uint8_t fp = (sacMode_ || hasFramePointer()) ? framePointerZP_ : 0xFD;
    if (offset > 0xFF) {
        pha();
        lda_zp(fp);
        sta_zp(0xFB);
        lda_zp(fp + 1);
        clc();
        adc_imm((offset >> 8) & 0xFF);
        sta_zp(0xFC);
        pla();
        ms_.flags.invalidate();
        fp = 0xFB;
    }
    ldy_imm(offset & 0xFF);
    return fp;
}

void M65Emitter::lda_stack(uint16_t offset) {
    uint8_t zp = framePtrFor(offset);
    emitInstruction("lda", AddressingMode::BASE_PAGE_INDIRECT_Y, zp, true);
}

void M65Emitter::lda_stack_noTSX(uint8_t offset) {
    // LDA __sp_base+offset,X — caller must ensure X holds SP
    ms_.invalidateReg(REG_A);
    recordSpBaseReloc(offset);
    emitInstruction("lda", AddressingMode::ABSOLUTE_X, spBase_ + offset, true);
}
void M65Emitter::ldx_stack(uint16_t offset) {
    // No LDX (zp),Y: through A (preserved)
    pha();
    lda_stack(offset);
    tax();
    pla();
    ms_.invalidateReg(REG_X);
}
void M65Emitter::ldy_stack(uint16_t offset) {
    // Y holds the offset for the indirect access: load through A (the frame
    // is always reached through the frame pointer, never page 1)
    lda_stack(offset);
    tay();
}
void M65Emitter::ldz_stack(uint16_t offset) {
    // No LDZ (zp),Y: through A (preserved)
    pha();
    lda_stack(offset);
    taz();
    pla();
}
// The tracked stack copy (8-bit offsets only)
static inline bool trackable(uint16_t offset) { return offset <= 0xFF; }
void M65Emitter::sta_stack(uint16_t offset) {
    if (trackable(offset)) ms_.storeStack((uint8_t)offset, REG_A);
    else ms_.invalidateStack((uint8_t)offset);
    uint8_t zp = framePtrFor(offset);
    emitInstruction("sta", AddressingMode::BASE_PAGE_INDIRECT_Y, zp, true);
}
void M65Emitter::stx_stack(uint16_t offset) {
    // Through A (preserved)
    pha();
    txa();
    sta_stack(offset);
    pla();
    if (trackable(offset)) ms_.storeStack((uint8_t)offset, REG_X);
}
void M65Emitter::sty_stack(uint16_t offset) {
    // Y is needed as the index: store through A (preserved)
    pha();
    tya();
    sta_stack(offset);
    pla();
    if (trackable(offset)) ms_.storeStack((uint8_t)offset, REG_Y);
}
void M65Emitter::stz_stack(uint16_t offset) {
    // STZ has no indirect mode: through A (preserved)
    pha();
    tza();
    sta_stack(offset);
    pla();
    if (trackable(offset)) ms_.storeStack((uint8_t)offset, REG_Z);
}
// Frame-relative increment/decrement through the frame pointer (A and Y
// are clobbered; Z/N reflect the new value). Page-1 addressing ($0100,X)
// would miss a frame on the 16-bit stack.
void M65Emitter::inc_stack(uint16_t offset) {
    lda_stack(offset);
    emitInstruction("inc", AddressingMode::ACCUMULATOR, 0, true);
    sta_stack(offset);
    ms_.invalidateReg(REG_A);
    ms_.invalidateStack((uint8_t)offset);
    ms_.flags.invalidate();
}
void M65Emitter::dec_stack(uint16_t offset) {
    lda_stack(offset);
    emitInstruction("dec", AddressingMode::ACCUMULATOR, 0, true);
    sta_stack(offset);
    ms_.invalidateReg(REG_A);
    ms_.invalidateStack((uint8_t)offset);
    ms_.flags.invalidate();
}
void M65Emitter::lda_frame(uint8_t fpOff, uint16_t yOff) {
    uint16_t totalOff = fpOff + yOff;
    lda_stack(totalOff);
}
void M65Emitter::sta_frame(uint8_t fpOff, uint16_t yOff) {
    uint16_t totalOff = fpOff + yOff;
    sta_stack(totalOff);
}

void M65Emitter::lda_ind_z(uint8_t addr, bool flat) {
    ms_.invalidateReg(REG_A);
    if (mode == Mode::TEXT) {
        if (flat) emitText("lda", "[" + hex8(addr) + "],z");
        else { emitText("ldy", "#$00"); emitText("lda", "(" + hex8(addr) + "),y"); }
    } else {
        if (flat) { eom(); emitByte(0xB2); emitByte(addr); }
        else { ldy_imm(0); emitByte(0xB1); emitByte(addr); }
    }
}
void M65Emitter::sta_ind_z(uint8_t addr, bool flat) {
    if (mode == Mode::TEXT) {
        if (flat) emitText("sta", "[" + hex8(addr) + "],z");
        else { emitText("ldy", "#$00"); emitText("sta", "(" + hex8(addr) + "),y"); }
    } else {
        if (flat) { eom(); emitByte(0x92); emitByte(addr); }
        else { ldy_imm(0); emitByte(0x91); emitByte(addr); }
    }
}

// --- Register Transfers ---
void M65Emitter::tax() { ms_.setTransfer(REG_X, REG_A); emitInstruction("tax", AddressingMode::IMPLIED); }
void M65Emitter::txa() { ms_.setTransfer(REG_A, REG_X); emitInstruction("txa", AddressingMode::IMPLIED); }
void M65Emitter::tay() { ms_.setTransfer(REG_Y, REG_A); emitInstruction("tay", AddressingMode::IMPLIED); }
void M65Emitter::tya() { ms_.setTransfer(REG_A, REG_Y); emitInstruction("tya", AddressingMode::IMPLIED); }
void M65Emitter::taz() { ms_.setTransfer(REG_Z, REG_A); emitInstruction("taz", AddressingMode::IMPLIED); }
void M65Emitter::tza() { ms_.setTransfer(REG_A, REG_Z); emitInstruction("tza", AddressingMode::IMPLIED); }
void M65Emitter::tsx() {
    ms_.setTransfer(REG_X, REG_SP);
    emitInstruction("tsx", AddressingMode::IMPLIED);
}

void M65Emitter::invalidateXSP() { ms_.invalidateReg(REG_X); }

void M65Emitter::tsxCached() {
    // No longer caches — always emit TSX. The assembler optimizer
    // handles redundant TSX elimination with correct MachineState tracking.
    tsx();
}
void M65Emitter::txs() { ms_.setTransfer(REG_SP, REG_X); emitInstruction("txs", AddressingMode::IMPLIED); }
void M65Emitter::tsy() { ms_.setTransfer(REG_Y, REG_SP); emitInstruction("tsy", AddressingMode::IMPLIED); }
void M65Emitter::tys() { ms_.setTransfer(REG_SP, REG_Y); emitInstruction("tys", AddressingMode::IMPLIED); }
void M65Emitter::inx() {
    if (ms_.reg[REG_X].isConst()) ms_.setConst(REG_X, ((ms_.reg[REG_X].constVal & 0xFF) + 1) & 0xFF);
    else { ms_.invalidateReg(REG_X); ms_.flags.setNZ(REG_X); }
    emitInstruction("inx", AddressingMode::IMPLIED);
}
void M65Emitter::dex() {
    if (ms_.reg[REG_X].isConst()) ms_.setConst(REG_X, ((ms_.reg[REG_X].constVal & 0xFF) - 1) & 0xFF);
    else { ms_.invalidateReg(REG_X); ms_.flags.setNZ(REG_X); }
    emitInstruction("dex", AddressingMode::IMPLIED);
}
void M65Emitter::iny() {
    if (ms_.reg[REG_Y].isConst()) ms_.setConst(REG_Y, ((ms_.reg[REG_Y].constVal & 0xFF) + 1) & 0xFF);
    else { ms_.invalidateReg(REG_Y); ms_.flags.setNZ(REG_Y); }
    emitInstruction("iny", AddressingMode::IMPLIED);
}
void M65Emitter::dey() {
    if (ms_.reg[REG_Y].isConst()) ms_.setConst(REG_Y, ((ms_.reg[REG_Y].constVal & 0xFF) - 1) & 0xFF);
    else { ms_.invalidateReg(REG_Y); ms_.flags.setNZ(REG_Y); }
    emitInstruction("dey", AddressingMode::IMPLIED);
}
void M65Emitter::inz() {
    if (ms_.reg[REG_Z].isConst()) ms_.setConst(REG_Z, ((ms_.reg[REG_Z].constVal & 0xFF) + 1) & 0xFF);
    else { ms_.invalidateReg(REG_Z); ms_.flags.setNZ(REG_Z); }
    emitInstruction("inz", AddressingMode::IMPLIED);
}
void M65Emitter::dez() {
    if (ms_.reg[REG_Z].isConst()) ms_.setConst(REG_Z, ((ms_.reg[REG_Z].constVal & 0xFF) - 1) & 0xFF);
    else { ms_.invalidateReg(REG_Z); ms_.flags.setNZ(REG_Z); }
    emitInstruction("dez", AddressingMode::IMPLIED);
}

// --- Stack Operations ---
void M65Emitter::push(const std::string& reg) {
    if (mode == Mode::TEXT) {
        emitText("push", reg);
    } else {
        // Fallback or binary emission if needed, but cc45 mainly uses TEXT for ca45 input.
        // For binary, we'd need to manually call pha/phx/etc.
        if (reg == "a" || reg == ".a") pha();
        else if (reg == "x" || reg == ".x") phx();
        else if (reg == "y" || reg == ".y") phy();
        else if (reg == "z" || reg == ".z") phz();
        else if (reg == ".ax") { pha(); phx(); }
        else if (reg == ".ay") { pha(); phy(); }
        else if (reg == ".az") { pha(); phz(); }
        else if (reg == ".q" || reg == ".axyz") { pha(); phx(); phy(); phz(); }
    }
}

void M65Emitter::pop(const std::string& reg) {
    if (mode == Mode::TEXT) {
        emitText("pop", reg);
    } else {
        if (reg == "a" || reg == ".a") pla();
        else if (reg == "x" || reg == ".x") plx();
        else if (reg == "y" || reg == ".y") ply();
        else if (reg == "z" || reg == ".z") plz();
        else if (reg == ".ax") { plx(); pla(); }
        else if (reg == ".ay") { ply(); pla(); }
        else if (reg == ".az") { plz(); pla(); }
        else if (reg == ".q" || reg == ".axyz") { plz(); ply(); plx(); pla(); }
    }
}

// Push/pull: track values through hardware stack so pha/plx etc. preserve knowledge.
void M65Emitter::pha() { ms_.pushReg(REG_A); emitInstruction("pha", AddressingMode::IMPLIED); }
void M65Emitter::pla() { ms_.pullReg(REG_A); emitInstruction("pla", AddressingMode::IMPLIED); }
void M65Emitter::phx() { ms_.pushReg(REG_X); emitInstruction("phx", AddressingMode::IMPLIED); }
void M65Emitter::plx() { ms_.pullReg(REG_X); emitInstruction("plx", AddressingMode::IMPLIED); }
void M65Emitter::phy() { ms_.pushReg(REG_Y); emitInstruction("phy", AddressingMode::IMPLIED); }
void M65Emitter::ply() { ms_.pullReg(REG_Y); emitInstruction("ply", AddressingMode::IMPLIED); }
void M65Emitter::phz() { ms_.pushReg(REG_Z); emitInstruction("phz", AddressingMode::IMPLIED); }
void M65Emitter::plz() { ms_.pullReg(REG_Z); emitInstruction("plz", AddressingMode::IMPLIED); }

// --- ALU & Branching ---
void M65Emitter::clc() { ms_.flags.setCarry(false); emitInstruction("clc", AddressingMode::IMPLIED); }
void M65Emitter::sec() { ms_.flags.setCarry(true); emitInstruction("sec", AddressingMode::IMPLIED); }
void M65Emitter::cla() { lda_imm(0); }
void M65Emitter::clx() { ldx_imm(0); }
void M65Emitter::cly() { ldy_imm(0); }
void M65Emitter::clz() { ldz_imm(0); }
void M65Emitter::neg_a() {
    if (ms_.reg[REG_A].isConst()) {
        ms_.setConst(REG_A, (-(ms_.reg[REG_A].constVal & 0xFF)) & 0xFF);
    } else { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); }
    emitInstruction("neg", AddressingMode::ACCUMULATOR);
}
void M65Emitter::asl_a() {
    if (ms_.reg[REG_A].isConst()) {
        uint8_t a = (uint8_t)(ms_.reg[REG_A].constVal & 0xFF);
        ms_.flags.setCarry(a & 0x80);
        ms_.setConst(REG_A, (a << 1) & 0xFF);
    } else { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); }
    emitInstruction("asl", AddressingMode::ACCUMULATOR);
}
void M65Emitter::rol_a() { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); emitInstruction("rol", AddressingMode::ACCUMULATOR); }
void M65Emitter::lsr_a() {
    if (ms_.reg[REG_A].isConst()) {
        uint8_t a = (uint8_t)(ms_.reg[REG_A].constVal & 0xFF);
        ms_.flags.setCarry(a & 0x01);
        ms_.setConst(REG_A, a >> 1);
    } else { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); }
    emitInstruction("lsr", AddressingMode::ACCUMULATOR);
}
void M65Emitter::ror_a() { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); emitInstruction("ror", AddressingMode::ACCUMULATOR); }
void M65Emitter::inc_a() {
    if (ms_.reg[REG_A].isConst()) {
        ms_.setConst(REG_A, ((ms_.reg[REG_A].constVal & 0xFF) + 1) & 0xFF);
    } else { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); }
    emitInstruction("inc", AddressingMode::ACCUMULATOR);
}
void M65Emitter::dec_a() {
    if (ms_.reg[REG_A].isConst()) {
        ms_.setConst(REG_A, ((ms_.reg[REG_A].constVal & 0xFF) - 1) & 0xFF);
    } else { ms_.invalidateReg(REG_A); ms_.flags.invalidate(); }
    emitInstruction("dec", AddressingMode::ACCUMULATOR);
}
void M65Emitter::eom() { emitInstruction("eom", AddressingMode::IMPLIED); }

void M65Emitter::bra(int8_t offset) { emitInstruction("bra", AddressingMode::RELATIVE, (uint32_t)offset, true); }
void M65Emitter::bne(int8_t offset) { emitInstruction("bne", AddressingMode::RELATIVE, (uint32_t)offset, true); }
void M65Emitter::beq(int8_t offset) { emitInstruction("beq", AddressingMode::RELATIVE, (uint32_t)offset, true); }
void M65Emitter::bcc(int8_t offset) { emitInstruction("bcc", AddressingMode::RELATIVE, (uint32_t)offset, true); }
void M65Emitter::bcs(int8_t offset) { emitInstruction("bcs", AddressingMode::RELATIVE, (uint32_t)offset, true); }
void M65Emitter::bmi(int8_t offset) { emitInstruction("bmi", AddressingMode::RELATIVE, (uint32_t)offset, true); }
void M65Emitter::bpl(int8_t offset) { emitInstruction("bpl", AddressingMode::RELATIVE, (uint32_t)offset, true); }

void M65Emitter::bra_label(const std::string& label) { emitText("bra", label); }
void M65Emitter::bne_label(const std::string& label) { emitText("bne", label); }
void M65Emitter::beq_label(const std::string& label) { emitText("beq", label); }
void M65Emitter::bcc_label(const std::string& label) { emitText("bcc", label); }
void M65Emitter::bcs_label(const std::string& label) { emitText("bcs", label); }
void M65Emitter::bmi_label(const std::string& label) { emitText("bmi", label); }
void M65Emitter::bpl_label(const std::string& label) { emitText("bpl", label); }

void M65Emitter::add_16_imm(uint16_t val) {
    if (mode == Mode::TEXT) {
        std::stringstream ss;
        ss << "#" << hex16(val);
        emitText("add.16", ".ax, " + ss.str());
    } else {
        clc();
        adc_imm(val & 0xFF);
        pha(); txa();
        adc_imm(val >> 8);
        tax(); pla();
    }
}

void M65Emitter::sub_16_imm(uint16_t val) {
    if (mode == Mode::TEXT) {
        std::stringstream ss;
        ss << "#" << hex16(val);
        emitText("sub.16", ".ax, " + ss.str());
    } else {
        sec();
        sbc_imm(val & 0xFF);
        pha(); txa();
        sbc_imm(val >> 8);
        tax(); pla();
    }
}

void M65Emitter::neg_16() {
    if (mode == Mode::TEXT) emitText("neg.16");
    else { eor_imm(0xFF); sec(); adc_imm(0); pha(); txa(); eor_imm(0xFF); adc_imm(0); tax(); pla(); }
}
void M65Emitter::not_16() {
    if (mode == Mode::TEXT) emitText("not.16");
    else { eor_imm(0xFF); pha(); txa(); eor_imm(0xFF); tax(); pla(); }
}

void M65Emitter::transfer_ax_to_zp(uint8_t addr) { sta_zp(addr); stx_zp(addr + 1); }

void M65Emitter::add_32_imm(uint32_t val) {
    if (mode == Mode::TEXT) {
        emitText("add.32", ".AXYZ, #" + hex32(val));
    } else {
        clc();
        adc_imm(val & 0xFF);
        pha(); txa(); adc_imm((val >> 8) & 0xFF); tax();
        tya(); adc_imm((val >> 16) & 0xFF); tay();
        tza(); adc_imm((val >> 24) & 0xFF); taz(); pla();
    }
}

void M65Emitter::sub_32_imm(uint32_t val) {
    if (mode == Mode::TEXT) {
        emitText("sub.32", ".AXYZ, #" + hex32(val));
    } else {
        sec();
        sbc_imm(val & 0xFF);
        pha(); txa(); sbc_imm((val >> 8) & 0xFF); tax();
        tya(); sbc_imm((val >> 16) & 0xFF); tay();
        tza(); sbc_imm((val >> 24) & 0xFF); taz(); pla();
    }
}

void M65Emitter::neg_32() {
    if (mode == Mode::TEXT) emitText("neg.32");
    else {
        eor_imm(0xFF); clc(); adc_imm(1);
        pha(); txa(); eor_imm(0xFF); adc_imm(0); tax();
        tya(); eor_imm(0xFF); adc_imm(0); tay();
        tza(); eor_imm(0xFF); adc_imm(0); taz(); pla();
    }
}

void M65Emitter::not_32() {
    if (mode == Mode::TEXT) emitText("not.32");
    else {
        eor_imm(0xFF);
        pha(); txa(); eor_imm(0xFF); tax();
        tya(); eor_imm(0xFF); tay();
        tza(); eor_imm(0xFF); taz(); pla();
    }
}

void M65Emitter::sxt_16() {
    if (mode == Mode::TEXT) emitText("sxt.16");
    else {
        pha(); txa(); cmp_imm(0x80);
        lda_imm(0); bcc(0x02); lda_imm(0xFF);
        tay(); taz(); pla();
    }
}

size_t M65Emitter::emitBranchPlaceholder(uint8_t opcode) {
    if (!binary) return 0;
    if (lower6502 && opcode == 0x80) {   // (bra on the 6502: clv / bvc)
        binary->push_back(0xB8);
        currentAddress += 1;
        opcode = 0x50;
    }
    size_t branchPos = binary->size();
    binary->push_back(opcode);
    binary->push_back(0x00);  // placeholder offset
    currentAddress += 2;
    return branchPos;
}

void M65Emitter::patchBranchTarget(size_t branchPos) {
    // The target is a join point: what is known about registers and memory
    // on the fall-through path doesn't hold on the branch path
    // (lda #0 / bcc + / lda #$ff / +: A is not $FF)
    ms_.invalidateAll();
    if (!binary || branchPos + 1 >= binary->size()) return;
    // Relative branch: offset from byte AFTER the branch instruction (branchPos + 2)
    int offset = (int)binary->size() - (int)(branchPos + 2);
    (*binary)[branchPos + 1] = (uint8_t)offset;
}

// The 6502's form of a 45GS02 instruction (lower6502): A, X, Y and the
// flags as the instruction leaves them; $02 is the Z register, $03 / $04
// hold a register / the flags meanwhile. operandAt_: where the instruction's
// operand went (its relocations are moved there). false: no 6502 form here
bool M65Emitter::emit6502(const std::string& mn, AddressingMode m, uint32_t v, bool hasValue) {
    using AM = AddressingMode;
    const uint32_t ZR = 0x02, SV = 0x03, SV2 = 0x04;
    auto I = [&](const char* mnem, AM mode = AM::IMPLIED, uint32_t val = 0) {
        emitInstruction(mnem, mode, val, mode != AM::IMPLIED && mode != AM::ACCUMULATOR);
    };
    auto withOperand = [&](const char* mnem, AM mode) {   // the original operand
        (operandAt_ ? operandMore_.push_back(currentAddress + 1) : (void)(operandAt_ = currentAddress + 1));
        emitInstruction(mnem, mode, v, hasValue);
    };
    auto zp = AM::BASE_PAGE;
    // a byte pushed: its load into A between the saves of A and the flags
    auto push = [&](const std::function<void()>& load) {
        I("php"); I("sta", zp, SV); I("pla"); I("sta", zp, SV2);
        load();
        I("pha"); I("lda", zp, SV2); I("pha"); I("lda", zp, SV); I("plp");
    };
    // a byte pulled into A, stored by `store` (setting N/Z from it), A back
    auto pull = [&](const std::function<void()>& store) {
        I("sta", zp, SV); I("pla");
        store();
        I("php"); I("lda", zp, SV); I("plp");
    };
    const bool imp = m == AM::IMPLIED || m == AM::ACCUMULATOR;
    if (mn == "ldz") {
        I("sta", zp, SV); withOperand("lda", m); I("sta", zp, ZR); I("php"); I("lda", zp, SV); I("plp");
    } else if (mn == "stz") {
        I("php"); I("sta", zp, SV); I("lda", zp, ZR); withOperand("sta", m); I("lda", zp, SV); I("plp");
    } else if (mn == "taz") {
        I("sta", zp, ZR); I("ora", AM::IMMEDIATE, 0);
    } else if (mn == "tza") {
        I("lda", zp, ZR);
    } else if (mn == "inz" || mn == "dez") {
        I(mn == "inz" ? "inc" : "dec", zp, ZR);
    } else if (mn == "cpz") {
        I("sta", zp, SV); I("lda", zp, ZR); withOperand("cmp", m); I("php"); I("lda", zp, SV); I("plp");
    } else if (mn == "phz") {
        push([&] { I("lda", zp, ZR); });
    } else if (mn == "phx" || mn == "phy") {
        push([&] { I(mn == "phx" ? "txa" : "tya"); });
    } else if (mn == "plz") {
        pull([&] { I("sta", zp, ZR); I("ora", AM::IMMEDIATE, 0); });
    } else if (mn == "plx" || mn == "ply") {
        pull([&] { I(mn == "plx" ? "tax" : "tay"); });
    } else if ((mn == "inc" || mn == "dec") && imp) {
        I("sta", zp, SV); I(mn.c_str(), zp, SV); I("lda", zp, SV);
    } else if (mn == "neg" && imp) {
        I("eor", AM::IMMEDIATE, 0xFF); I("sta", zp, SV); I("inc", zp, SV); I("lda", zp, SV);
    } else if (mn == "asr" && imp) {
        I("cmp", AM::IMMEDIATE, 0x80); I("ror", AM::ACCUMULATOR);
    } else if ((mn == "cla" || mn == "clx" || mn == "cly") && imp) {
        I(mn == "cla" ? "lda" : mn == "clx" ? "ldx" : "ldy", AM::IMMEDIATE, 0);
    } else if (mn == "clz" && imp) {
        I("php"); I("sta", zp, SV); I("lda", AM::IMMEDIATE, 0); I("sta", zp, ZR); I("lda", zp, SV); I("plp");
    } else if (mn == "tsy") {
        I("ldy", AM::IMMEDIATE, 1);   // (the stack's page)
    } else if (mn == "tys" || mn == "cle") {
        // (an 8-bit stack in page 1)
    } else if (mn == "tba") {
        I("lda", AM::IMMEDIATE, 0);
    } else if (mn == "tab") {
        // (the base page is page 0)
    } else if (mn == "bra" && m == AM::RELATIVE) {
        // clv / bvc: a byte more, before the branch (a backward offset is a
        // byte longer; a forward one, from the branch's end, the same)
        int8_t off = (int8_t)v;
        if (off < 0 && off == -128) return false;
        I("clv");
        emitInstruction("bvc", AM::RELATIVE, (uint32_t)(uint8_t)(off < 0 ? off - 1 : off), true);
    } else if ((mn == "lda" || mn == "sta" || mn == "adc" || mn == "sbc" || mn == "and" || mn == "ora" ||
                mn == "eor" || mn == "cmp") && m == AM::BASE_PAGE_INDIRECT_Z) {
        // (zp),z: (zp),y with Y = Z (Y saved; the flags as the operation leaves them)
        I("sty", zp, SV); I("ldy", zp, ZR);
        withOperand(mn.c_str(), AM::BASE_PAGE_INDIRECT_Y);
        I("php"); I("ldy", zp, SV); I("plp");
    } else if ((mn == "stx" && m == AM::ABSOLUTE_Y) || (mn == "sty" && m == AM::ABSOLUTE_X)) {
        I("php"); I("sta", zp, SV); I(mn == "stx" ? "txa" : "tya"); withOperand("sta", m); I("lda", zp, SV); I("plp");
    } else if ((mn == "inw" || mn == "dew") && m == AM::BASE_PAGE) {
        // (N, Z from the word: Z right, N from the high byte only when it changed)
        size_t br;
        if (mn == "inw") {
            withOperand("inc", zp);
            br = emitBranchPlaceholder(0xD0);
            I("inc", zp, (v + 1) & 0xFF);
            patchBranchTarget(br);
        } else {
            I("php"); I("sta", zp, SV); I("plp");   // (A kept)
            withOperand("lda", zp);
            br = emitBranchPlaceholder(0xD0);
            I("dec", zp, (v + 1) & 0xFF);
            patchBranchTarget(br);
            I("dec", zp, v & 0xFF);
            I("lda", zp, v & 0xFF); I("ora", zp, (v + 1) & 0xFF);   // (Z from the word)
            I("php"); I("lda", zp, SV); I("plp");
        }
    } else if ((mn == "asw" || mn == "row") && (m == AM::ABSOLUTE || m == AM::BASE_PAGE)) {
        withOperand(mn == "asw" ? "asl" : "rol", m);
        I("rol", m, v + 1);
    } else if ((mn == "tsb" || mn == "trb") && (m == AM::ABSOLUTE || m == AM::BASE_PAGE)) {
        // Z from A AND the old value (N from it too, V kept), A kept
        I("sta", zp, SV); withOperand("and", m); I("php"); I("lda", zp, SV);
        if (mn == "trb") I("eor", AM::IMMEDIATE, 0xFF);
        withOperand(mn == "tsb" ? "ora" : "and", m); withOperand("sta", m);
        I("lda", zp, SV); I("plp");
    } else if (mn.size() == 4 && (mn.rfind("smb", 0) == 0 || mn.rfind("rmb", 0) == 0) && mn[3] >= '0' &&
               mn[3] <= '7' && m == AM::BASE_PAGE) {
        // (A and the flags kept)
        uint32_t bit = 1u << (mn[3] - '0');
        I("php"); I("sta", zp, SV); withOperand("lda", zp);
        if (mn[0] == 's') I("ora", AM::IMMEDIATE, bit); else I("and", AM::IMMEDIATE, ~bit & 0xFF);
        withOperand("sta", zp); I("lda", zp, SV); I("plp");
    } else if (mn == "phw" && (m == AM::IMMEDIATE16 || m == AM::IMMEDIATE)) {
        // (the low byte first: the high one at SP+1)
        push([&] { I("lda", AM::IMMEDIATE, v & 0xFF); I("pha"); I("lda", AM::IMMEDIATE, (v >> 8) & 0xFF); });
    } else {
        return false;
    }
    ms_.invalidateAll();
    return true;
}

// A Q instruction (the 32-bit value in A/X/Y/Z) as the 6502's: Z is $02,
// $03-$05 hold bytes meanwhile. N and Z as the Q instruction leaves them
// (N bit 31, Z all 32 bits), the carry and V too (cpq: V changed). rel: the
// operand's relocations, recorded for each byte read or written
bool M65Emitter::emitQuad6502(const std::string& mn, AddressingMode m, uint32_t v, bool hasValue,
                              const std::vector<std::string>& rel) {
    using AM = AddressingMode;
    const uint32_t ZR = 0x02, S1 = 0x03, S2 = 0x04;
    const AM zp = AM::BASE_PAGE;
    auto I = [&](const char* mnem, AM mode = AM::IMPLIED, uint32_t val = 0) {
        emitInstruction(mnem, mode, val, mode != AM::IMPLIED && mode != AM::ACCUMULATOR);
    };
    const bool mem = hasValue && (m == AM::ABSOLUTE || m == AM::BASE_PAGE);
    auto M = [&](const char* mnem, int k) {   // the operand's byte k
        for (const auto& r : rel) recordSymbolReloc(r);
        emitInstruction(mnem, m, v + k, true);
    };
    // N, Z from the value in A/X/Y/$02 (A kept; C, V kept)
    auto qflags = [&] {
        I("sta", zp, S1);
        I("lda", zp, ZR);
        size_t b1 = emitBranchPlaceholder(0xD0);   // (the top byte not 0: its N, Z)
        I("tya"); I("ora", zp, S1); I("stx", zp, S2); I("ora", zp, S2);
        size_t b2 = emitBranchPlaceholder(0xF0);
        I("lda", AM::IMMEDIATE, 1);
        patchBranchTarget(b1); patchBranchTarget(b2);
        I("php"); I("lda", zp, S1); I("plp");
    };
    // N, Z from the 4 bytes at the operand (A, C, V kept)
    auto qflagsMem = [&] {
        I("sta", zp, S1);
        M("lda", 3);
        size_t b1 = emitBranchPlaceholder(0xD0);
        M("lda", 0); M("ora", 1); M("ora", 2);
        size_t b2 = emitBranchPlaceholder(0xF0);
        I("lda", AM::IMMEDIATE, 1);
        patchBranchTarget(b1); patchBranchTarget(b2);
        I("php"); I("lda", zp, S1); I("plp");
    };
    const bool acc = m == AM::ACCUMULATOR || m == AM::IMPLIED;
    if (mn == "lda" && mem) {                       // ldq
        M("ldy", 2); M("ldx", 1); M("lda", 3); I("sta", zp, ZR); M("lda", 0);
        qflags();
    } else if (mn == "sta" && mem) {                // stq (A, the flags kept)
        M("sta", 0); M("stx", 1); M("sty", 2);
        I("php"); I("lda", zp, ZR); M("sta", 3); M("lda", 0); I("plp");
    } else if ((mn == "adc" || mn == "sbc" || mn == "and" || mn == "ora" || mn == "eor") && mem) {
        const char* op = mn.c_str();
        M(op, 0); I("sta", zp, S1);
        I("txa"); M(op, 1); I("tax");
        I("tya"); M(op, 2); I("tay");
        I("lda", zp, ZR); M(op, 3); I("sta", zp, ZR);
        I("lda", zp, S1);
        qflags();
    } else if (mn == "cmp" && mem) {                // cpq: C, Z, N of Q - operand
        I("sta", zp, S1);
        I("sec"); M("sbc", 0); I("sta", zp, S2);
        I("txa"); M("sbc", 1); I("ora", zp, S2); I("sta", zp, S2);
        I("tya"); M("sbc", 2); I("ora", zp, S2); I("sta", zp, S2);
        I("lda", zp, ZR); M("sbc", 3);
        size_t b1 = emitBranchPlaceholder(0xD0);
        I("lda", zp, S2);
        size_t b2 = emitBranchPlaceholder(0xF0);
        I("lda", AM::IMMEDIATE, 1);
        patchBranchTarget(b1); patchBranchTarget(b2);
        I("php"); I("lda", zp, S1); I("plp");
    } else if ((mn == "asl" || mn == "rol") && acc) {
        I(mn.c_str(), AM::ACCUMULATOR); I("sta", zp, S1);
        I("txa"); I("rol", AM::ACCUMULATOR); I("tax");
        I("tya"); I("rol", AM::ACCUMULATOR); I("tay");
        I("rol", zp, ZR);
        I("lda", zp, S1);
        qflags();
    } else if ((mn == "lsr" || mn == "ror" || mn == "asr") && acc) {
        I("sta", zp, S1);
        if (mn == "asr") { I("lda", zp, ZR); I("cmp", AM::IMMEDIATE, 0x80); I("ror", zp, ZR); }
        else I(mn.c_str(), zp, ZR);
        I("tya"); I("ror", AM::ACCUMULATOR); I("tay");
        I("txa"); I("ror", AM::ACCUMULATOR); I("tax");
        I("ror", zp, S1);
        I("lda", zp, S1);
        qflags();
    } else if ((mn == "asl" || mn == "rol") && mem) {
        M(mn.c_str(), 0); M("rol", 1); M("rol", 2); M("rol", 3);
        qflagsMem();
    } else if ((mn == "lsr" || mn == "ror") && mem) {
        M(mn.c_str(), 3); M("ror", 2); M("ror", 1); M("ror", 0);
        qflagsMem();
    } else if (mn == "inc" && mem) {                // inq
        M("inc", 0);
        size_t b1 = emitBranchPlaceholder(0xD0);
        M("inc", 1);
        size_t b2 = emitBranchPlaceholder(0xD0);
        M("inc", 2);
        size_t b3 = emitBranchPlaceholder(0xD0);
        M("inc", 3);
        patchBranchTarget(b1); patchBranchTarget(b2); patchBranchTarget(b3);
        qflagsMem();
    } else if (mn == "dec" && mem) {                // deq
        I("sta", zp, S1);
        M("lda", 0);
        size_t b1 = emitBranchPlaceholder(0xD0);
        M("lda", 1);
        size_t b2 = emitBranchPlaceholder(0xD0);
        M("lda", 2);
        size_t b3 = emitBranchPlaceholder(0xD0);
        M("dec", 3);
        patchBranchTarget(b3); M("dec", 2);
        patchBranchTarget(b2); M("dec", 1);
        patchBranchTarget(b1); M("dec", 0);
        I("lda", zp, S1);
        qflagsMem();
    } else if (mn == "inc" && acc) {                // inq (Q)
        I("sta", zp, S1); I("inc", zp, S1);
        size_t b1 = emitBranchPlaceholder(0xD0);
        I("inx");
        size_t b2 = emitBranchPlaceholder(0xD0);
        I("iny");
        size_t b3 = emitBranchPlaceholder(0xD0);
        I("inc", zp, ZR);
        patchBranchTarget(b1); patchBranchTarget(b2); patchBranchTarget(b3);
        I("lda", zp, S1);
        qflags();
    } else if (mn == "dec" && acc) {                // deq (Q)
        I("sta", zp, S1);
        size_t b1 = emitBranchPlaceholder(0xD0);   // (A not 0: only it)
        I("txa");
        size_t b2 = emitBranchPlaceholder(0xD0);
        I("tya");
        size_t b3 = emitBranchPlaceholder(0xD0);
        I("dec", zp, ZR);
        patchBranchTarget(b3); I("dey");
        patchBranchTarget(b2); I("dex");
        patchBranchTarget(b1); I("dec", zp, S1);
        I("lda", zp, S1);
        qflags();
    } else {
        return false;
    }
    ms_.invalidateAll();
    return true;
}
