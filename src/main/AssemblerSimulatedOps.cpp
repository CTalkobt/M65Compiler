#include <set>
#include "AssemblerSimulatedOps.hpp"
#include "AssemblerParser.hpp"
#include "M65Emitter.hpp"
#include "AssemblerExpression.hpp"
#include "StringUtil.hpp"
#include "Mega65Registers.hpp"
#include <algorithm>
#include <stdexcept>
#include <sstream>
#include <iostream>
#include <cctype>

// name when it is an address in a relocatable segment (its operand bytes
// need a relocation: M65Emitter::relocNext), else ""
static std::string relOf(AssemblerParser* p, const std::string& name, const std::string& scope) {
    if (name.empty() || name[0] == '.' || name[0] == '$' || isdigit((unsigned char)name[0])) return "";
    return p->isRelocatableSymbolIn(name, scope) ? name : "";
}

void AssemblerSimulatedOps::emitExpressionCode(AssemblerParser* parser, M65Emitter& e, const std::string& target, int tokenIndex, const std::string& scopePrefix) {
    int idx = tokenIndex;
    auto ast = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!ast) return;

    int width = 8;
    if (target == ".AX" || target == ".AY" || target == ".AZ") width = 16;
    else if (target == ".AXY" || target == ".AXZ") width = 24;
    else if (target == ".Q" || target == ".AXYZ") width = 32;
    else if (target[0] != '.') width = 16;

    if (ast->isConstant(parser)) {
        uint32_t val = ast->getValue(parser);
        // byte i goes to the i-th register named by the target (.AY: A, Y;
        // .Q: A, X, Y, Z); a memory target is loaded as .AX
        std::string regs = target[0] == '.' ? target.substr(1) : "AX";
        if (regs == "Q") regs = "AXYZ";
        for (size_t i = 0; i < regs.size() && i < 4; i++) {
            uint8_t b = (uint8_t)(val >> (8 * i));
            char r = (char)toupper((unsigned char)regs[i]);
            if (r == 'A') e.lda_imm(b); else if (r == 'X') e.ldx_imm(b);
            else if (r == 'Y') e.ldy_imm(b); else if (r == 'Z') e.ldz_imm(b);
        }
    } else {
        ast->emit(e, parser, width, target);
    }

    if (target[0] != '.') {
        Symbol* sym = parser->resolveSymbol(target, scopePrefix);
        uint32_t addr = 0; if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(target); } catch(...) { addr = 0; } }
        e.sta_addr(addr);
        if (width >= 16) {
            e.txa();
            e.sta_addr(addr + 1);
        }
    }
}

// A 32-bit value moved with the 45GS02's Q instructions (NEG NEG prefix):
// ldq of a memory operand (a symbol or a number, relocated), stq / ldq of
// an absolute address (the math registers)
static uint32_t quadAddr(AssemblerParser* parser, const std::string& src, const std::string& scopePrefix) {
    Symbol* sym = parser->resolveSymbol(src, scopePrefix);
    if (sym) return sym->value;
    try { return parseNumericLiteral(src); } catch(...) { return 0; }
}
static void quadLoadMem(AssemblerParser* parser, M65Emitter& e, const std::string& src, const std::string& scopePrefix) {
    e.quadPrefix();
    e.relocNext(relOf(parser, src, scopePrefix)).lda_addr(quadAddr(parser, src, scopePrefix));
}
static void quadStoreMem(AssemblerParser* parser, M65Emitter& e, const std::string& dst, const std::string& scopePrefix) {
    e.quadPrefix();
    e.relocNext(relOf(parser, dst, scopePrefix)).sta_addr(quadAddr(parser, dst, scopePrefix));
}
static void quadStoreAbs(M65Emitter& e, uint16_t a) { e.quadPrefix(); e.sta_addr(a); }
static void quadLoadAbs(M65Emitter& e, uint16_t a) { e.quadPrefix(); e.lda_addr(a); }

// The 32-bit quotient into Q, after the divider has finished. The MEGA65's
// divider (Goldschmidt iterations, mega65-core fast_divide.vhdl; xemu models
// it bit for bit) gives one less than the quotient for a divisor of 1 and a
// dividend over $88000000 ($FFFFFFFF / 1 = $FFFFFFFE, #795; all 2^32
// dividends checked against xemu's model); other divisors give the truncated
// quotient (none wrong in 200 million random 32-bit divisions, all of 2). Divided by 1 the quotient is the
// dividend, still in DIV_ARG1. divisor: its value when constant, else -1. A constant 1 is always read
// from DIV_ARG1; a divisor known only at run time is checked for 1 only with fix (.div1_fix, cc45
// -fdiv1-fix): off by default, the divider's result as it is (a known issue of the core, mega65-core #987)
static void quadLoadQuotient(M65Emitter& e, int64_t divisor, bool fix) {
    if (divisor == 1) { quadLoadAbs(e, m65::DIV_ARG1); return; }
    if (divisor >= 0 || !fix) { quadLoadAbs(e, m65::DIV_RES); return; }
    e.lda_abs(m65::DIV_ARG2 + 3); e.ora_abs(m65::DIV_ARG2 + 2); e.ora_abs(m65::DIV_ARG2 + 1);
    auto notOne1 = e.emitBranchPlaceholder(0xD0);          // BNE
    e.lda_abs(m65::DIV_ARG2); e.cmp_imm(1);
    auto notOne2 = e.emitBranchPlaceholder(0xD0);          // BNE
    e.quadPrefix(); e.lda_abs(m65::DIV_ARG1);
    auto done = e.emitBranchPlaceholder(0x80);             // BRA
    e.patchBranchTarget(notOne1);
    e.patchBranchTarget(notOne2);
    e.quadPrefix(); e.lda_abs(m65::DIV_RES);
    e.patchBranchTarget(done);
}

void AssemblerSimulatedOps::emitMulCode(AssemblerParser* parser, M65Emitter& e, int width, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    int bytes = width / 8;
    if (bytes < 1) bytes = 1;
    if (bytes > 4) bytes = 4;
    int idx = tokenIndex;
    bool isImmediate = (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH);
    if (isImmediate) idx++;
    auto srcAst = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!srcAst) return;
    auto storeMath = [&](uint16_t regBase, int i, const std::string& src) {
        if (src == ".A") e.sta_addr(regBase + i);
        else if (src == ".X") e.stx_addr(regBase + i);
        else if (src == ".Y") e.sty_addr(regBase + i);
        else if (src == ".Z") e.stz_addr(regBase + i);
        else {
            Symbol* sym = parser->resolveSymbol(src, scopePrefix);
            uint32_t addr = i; if (sym) addr += sym->value; else { try { addr += parseNumericLiteral(src); } catch(...) { addr += 0; } }
            e.relocNext(relOf(parser, src, scopePrefix)).lda_addr(addr); e.sta_addr(regBase + i);
        }
    };
    bool regs = dest == ".A" || dest == ".AX" || dest == ".AXY" || dest == ".AXYZ" || dest == ".Q";
    // (the second operand in registers: the first is not loaded into Q)
    bool srcRegs = false;
    if (!(isImmediate && srcAst->isConstant(parser))) {
        const auto& t = parser->tokens[isImmediate ? tokenIndex + 1 : tokenIndex];
        srcRegs = t.type == AssemblerTokenType::REGISTER;
    }
    if (bytes == 4 && (regs || !srcRegs)) {   // (all 32 bits: Q moves)
        if (!regs) quadLoadMem(parser, e, dest, scopePrefix);
        quadStoreAbs(e, m65::MULT_ARG1);
    } else if (regs) {
        if (bytes >= 1) storeMath(m65::MULT_ARG1, 0, ".A");
        if (bytes >= 2) storeMath(m65::MULT_ARG1, 1, ".X");
        if (bytes >= 3) storeMath(m65::MULT_ARG1, 2, ".Y");
        if (bytes >= 4) storeMath(m65::MULT_ARG1, 3, ".Z");
    } else for (int i = 0; i < bytes; ++i) storeMath(m65::MULT_ARG1, i, dest);

    if (isImmediate && srcAst->isConstant(parser)) {
        uint32_t val = srcAst->getValue(parser);
        for (int i = 0; i < bytes; ++i) {
            uint8_t b = (val >> (i * 8)) & 0xFF;
            if (i == 0 || b != ((val >> (i * 8 - 8)) & 0xFF)) e.lda_imm(b);
            e.sta_addr(m65::MULT_ARG2 + i);
        }
    } else {
        int srcTokenIdx = isImmediate ? tokenIndex + 1 : tokenIndex;
        std::string srcName = parser->tokens[srcTokenIdx].value;
        if (parser->tokens[srcTokenIdx].type == AssemblerTokenType::REGISTER) srcName = "." + srcName;
        if (srcName == ".A" || srcName == ".AX" || srcName == ".AXY" || srcName == ".AXYZ" || srcName == ".Q") {
            if (bytes >= 1) storeMath(m65::MULT_ARG2, 0, ".A");
            if (bytes >= 2) storeMath(m65::MULT_ARG2, 1, ".X");
            if (bytes >= 3) storeMath(m65::MULT_ARG2, 2, ".Y");
            if (bytes >= 4) storeMath(m65::MULT_ARG2, 3, ".Z");
        } else if (bytes == 4) {
            quadLoadMem(parser, e, srcName, scopePrefix);
            quadStoreAbs(e, m65::MULT_ARG2);
        } else for (int i = 0; i < bytes; ++i) storeMath(m65::MULT_ARG2, i, srcName);
    }
    if (bytes == 4) {
        quadLoadAbs(e, m65::MULT_RES);
        if (!regs) quadStoreMem(parser, e, dest, scopePrefix);
    } else if (dest == ".A" || dest == ".AX" || dest == ".AXY" || dest == ".AXYZ" || dest == ".Q") {
        // Read result into registers: load high bytes first into their
        // target registers, then load the low byte into A last
        if (bytes >= 4) e.ldz_addr(m65::MULT_RES + 3);
        if (bytes >= 3) e.ldy_addr(m65::MULT_RES + 2);
        if (bytes >= 2) e.ldx_addr(m65::MULT_RES + 1);
        e.lda_addr(m65::MULT_RES);
    } else {
        for (int i = 0; i < bytes; ++i) {
            e.lda_addr(m65::MULT_RES + i);
            Symbol* sym = parser->resolveSymbol(dest, scopePrefix);
            uint32_t addr = 0; if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } }
            e.relocNext(relOf(parser, dest, scopePrefix)).sta_addr(addr + i);
        }
    }
}

void AssemblerSimulatedOps::emitDivCode(AssemblerParser* parser, M65Emitter& e, int width, const std::string& dest, int tokenIndex, const std::string& scopePrefix, int saveDividendZp) {
    int bytes = width / 8;
    if (bytes < 1) bytes = 1;
    if (bytes > 4) bytes = 4;
    int idx = tokenIndex;
    bool isImmediate = (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH);
    if (isImmediate) idx++;
    auto srcAst = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!srcAst) return;
    auto storeMath = [&](uint16_t regBase, int i, const std::string& src) {
        if (src == ".A") e.sta_addr(regBase + i);
        else if (src == ".X") e.stx_addr(regBase + i);
        else if (src == ".Y") e.sty_addr(regBase + i);
        else if (src == ".Z") e.stz_addr(regBase + i);
        else {
            Symbol* sym = parser->resolveSymbol(src, scopePrefix);
            uint32_t addr = i; if (sym) addr += sym->value; else { try { addr += parseNumericLiteral(src); } catch(...) { addr += 0; } }
            e.relocNext(relOf(parser, src, scopePrefix)).lda_addr(addr); e.sta_addr(regBase + i);
        }
    };
    bool regs = dest == ".A" || dest == ".AX" || dest == ".AXY" || dest == ".AXYZ" || dest == ".Q";
    // (the second operand in registers: the first is not loaded into Q)
    bool srcRegs = false;
    if (!(isImmediate && srcAst->isConstant(parser))) {
        const auto& t = parser->tokens[isImmediate ? tokenIndex + 1 : tokenIndex];
        srcRegs = t.type == AssemblerTokenType::REGISTER;
    }
    if (bytes == 4 && (regs || !srcRegs)) {   // (all 32 bits: Q moves)
        if (!regs) quadLoadMem(parser, e, dest, scopePrefix);
        quadStoreAbs(e, m65::DIV_ARG1);
    } else if (regs) {
        if (bytes >= 1) storeMath(m65::DIV_ARG1, 0, ".A");
        if (bytes >= 2) storeMath(m65::DIV_ARG1, 1, ".X");
        if (bytes >= 3) storeMath(m65::DIV_ARG1, 2, ".Y");
        if (bytes >= 4) storeMath(m65::DIV_ARG1, 3, ".Z");
    } else for (int i = 0; i < bytes; ++i) storeMath(m65::DIV_ARG1, i, dest);

    if (isImmediate && srcAst->isConstant(parser)) {
        uint32_t val = srcAst->getValue(parser);
        if (val == 0) throw std::runtime_error("Division by zero at line " + std::to_string(parser->tokens[tokenIndex].line));
        for (int i = 0; i < bytes; ++i) {
            uint8_t b = (val >> (i * 8)) & 0xFF;
            if (i == 0 || b != ((val >> (i * 8 - 8)) & 0xFF)) e.lda_imm(b);
            e.sta_addr(m65::DIV_ARG2 + i);
        }
    } else {
        int srcTokenIdx = isImmediate ? tokenIndex + 1 : tokenIndex;
        std::string srcName = parser->tokens[srcTokenIdx].value;
        if (parser->tokens[srcTokenIdx].type == AssemblerTokenType::REGISTER) srcName = "." + srcName;
        if (srcName == ".A" || srcName == ".AX" || srcName == ".AXY" || srcName == ".AXYZ" || srcName == ".Q") {
            if (bytes >= 1) storeMath(m65::DIV_ARG2, 0, ".A");
            if (bytes >= 2) storeMath(m65::DIV_ARG2, 1, ".X");
            if (bytes >= 3) storeMath(m65::DIV_ARG2, 2, ".Y");
            if (bytes >= 4) storeMath(m65::DIV_ARG2, 3, ".Z");
        } else if (bytes == 4) {
            quadLoadMem(parser, e, srcName, scopePrefix);
            quadStoreAbs(e, m65::DIV_ARG2);
        } else for (int i = 0; i < bytes; ++i) storeMath(m65::DIV_ARG2, i, srcName);
    }
    // The divider always uses all 32 bits of both inputs; clear bytes this op didn't write
    if (bytes < 4) {
        bool aZero = isImmediate && srcAst->isConstant(parser) && ((srcAst->getValue(parser) >> (bytes * 8 - 8)) & 0xFF) == 0;
        if (!aZero) e.lda_imm(0);
        for (int i = bytes; i < 4; ++i) { e.sta_addr(m65::DIV_ARG1 + i); e.sta_addr(m65::DIV_ARG2 + i); }
    }
    e.bit_addr(m65::MATH_BUSY_STATUS); e.bmi(-5);  // DIVBUSY is bit 7 → N
    if (bytes == 4) {
        if (saveDividendZp >= 0)
            for (int i = 0; i < 4; i++) { e.lda_abs(m65::MULT_ARG1 + i); e.sta_zp((uint8_t)(saveDividendZp + i)); }
        quadLoadQuotient(e, isImmediate && srcAst->isConstant(parser) ? (int64_t)(uint32_t)srcAst->getValue(parser) : -1, parser->div1Fix);
        if (!regs) quadStoreMem(parser, e, dest, scopePrefix);
    } else if (dest == ".A" || dest == ".AX" || dest == ".AXY" || dest == ".AXYZ" || dest == ".Q") {
        if (bytes >= 4) e.ldz_addr(m65::DIV_RES + 3);
        if (bytes >= 3) e.ldy_addr(m65::DIV_RES + 2);
        if (bytes >= 2) e.ldx_addr(m65::DIV_RES + 1);
        e.lda_addr(m65::DIV_RES);
    } else {
        for (int i = 0; i < bytes; ++i) {
            e.lda_addr(m65::DIV_RES + i);
            Symbol* sym = parser->resolveSymbol(dest, scopePrefix);
            uint32_t addr = 0; if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } }
            e.relocNext(relOf(parser, dest, scopePrefix)).sta_addr(addr + i);
        }
    }
}

void AssemblerSimulatedOps::emitStackIncDecCode(AssemblerParser* parser, M65Emitter& e, bool isInc, int tokenIndex, const std::string& scopePrefix) {
    auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
    if (fa.isFrame) {
        // Frame-relative 16-bit inc/dec: load, modify, store back
        if (isInc) {
            e.lda_frame(fa.fpOff, fa.yOff); e.clc(); e.adc_imm(1); e.sta_frame(fa.fpOff, fa.yOff);
            e.lda_frame(fa.fpOff, fa.yOff + 1); e.adc_imm(0); e.sta_frame(fa.fpOff, fa.yOff + 1);
        } else {
            e.lda_frame(fa.fpOff, fa.yOff); e.sec(); e.sbc_imm(1); e.sta_frame(fa.fpOff, fa.yOff);
            e.lda_frame(fa.fpOff, fa.yOff + 1); e.sbc_imm(0); e.sta_frame(fa.fpOff, fa.yOff + 1);
        }
    } else {
        // offset, sp: through the frame pointer (Y is clobbered); no carry
        // chain, so offsets above 255 work too
        uint32_t offset = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
        if (isInc) {
            e.lda_stack(offset); e.inc_a(); e.sta_stack(offset);
            e.cmp_imm(0);  // (the store's LDY changed Z)
            auto brSkip = e.emitBranchPlaceholder(0xD0); // BNE: no carry into the high byte
            e.lda_stack(offset + 1); e.inc_a(); e.sta_stack(offset + 1);
            e.patchBranchTarget(brSkip);
        } else {
            e.lda_stack(offset);
            auto brSkip = e.emitBranchPlaceholder(0xD0); // BNE: no borrow from the high byte
            e.lda_stack(offset + 1); e.dec_a(); e.sta_stack(offset + 1);
            e.patchBranchTarget(brSkip);
            e.lda_stack(offset); e.dec_a(); e.sta_stack(offset);
        }
    }
}

void AssemblerSimulatedOps::emitStackIncDec8Code(AssemblerParser* parser, M65Emitter& e, bool isInc, int tokenIndex, const std::string& scopePrefix) {
    auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
    if (fa.isFrame) {
        e.lda_frame(fa.fpOff, fa.yOff);
        if (isInc) e.inc_a(); else e.dec_a();
        e.sta_frame(fa.fpOff, fa.yOff);
    } else {
        uint32_t offset = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
        e.lda_stack(offset);
        if (isInc) e.inc_a(); else e.dec_a();
        e.sta_stack(offset);
    }
}

// Helper: Check if symbol is a ZP scratch register and return its address
static bool isZPScratchSymbol(const std::string& name, uint32_t& outAddr) {
    // Match any symbol starting with "__zp_scratch"
    if (name.find("__zp_scratch") == 0) {
        // Extract number suffix (if any)
        std::string suffix = name.substr(12);

        // Parse number from suffix
        int num = 0;  // Default for __zp_scratch
        if (!suffix.empty()) {
            try {
                // Find first non-digit character
                size_t endPos = 0;
                while (endPos < suffix.size() && std::isdigit(suffix[endPos])) {
                    endPos++;
                }
                if (endPos > 0) {
                    num = std::stoi(suffix.substr(0, endPos));
                }
            } catch(...) {}
        }

        // Map number to address
        if (num == 0) {
            outAddr = 0x08;  // __zp_scratch
        } else if (num >= 2 && num <= 4) {
            outAddr = 0x08 + (num - 1) * 2;  // __zp_scratch2-4
        } else if (num == 1) {
            outAddr = 0x06;  // __zp_scratch1 (if used)
        } else {
            return false;  // Unknown zp scratch number
        }

        return true;
    }
    return false;
}

void AssemblerSimulatedOps::emitAddSub16Code(AssemblerParser* parser, M65Emitter& e, bool isAdd, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    //printf("DEBUG emitAddSub16Code: dest='%s', tokenIndex=%d, isAdd=%d\n", dest.c_str(), tokenIndex, isAdd);
    //fflush(stdout);
    int idx = tokenIndex;
    bool isImmediate = (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) ||
                       (idx > 0 && parser->tokens[idx - 1].type == AssemblerTokenType::HASH);
    if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) idx++;

    // Save operand token position BEFORE parseExprAST advances idx
    int operandTokenIdx = idx;
    //std::cerr << "DEBUG add16: tokenIndex=" << tokenIndex << ", idx after hash=" << idx
    //          << ", isImmediate=" << isImmediate;
    //if (operandTokenIdx < (int)parser->tokens.size()) {
    //    std::cerr << ", token[" << operandTokenIdx << "].value='" << parser->tokens[operandTokenIdx].value << "'";
    //}
    //std::cerr << std::endl;

    auto srcAst = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!srcAst) return;
    std::string DEST = dest;
    if (!DEST.empty() && DEST[0] != '.' && DEST[0] != '$' && !isdigit(DEST[0]) && DEST[0] != '#') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);

    auto emitWithTarget = [&](const std::string& target) {
        if (target == ".AX" || target == ".AY" || target == ".AZ") {
            char reg2 = target[2];
            if (isAdd) e.clc(); else e.sec();
            if (isImmediate && srcAst->isConstant(parser)) {
                uint32_t val = srcAst->getValue(parser);
                if (isAdd) e.adc_imm(val & 0xFF); else e.sbc_imm(val & 0xFF);
                e.pha(); if (reg2 == 'X') e.txa(); else if (reg2 == 'Y') e.tya(); else e.tza();
                if (isAdd) e.adc_imm((val >> 8) & 0xFF); else e.sbc_imm((val >> 8) & 0xFF);
                if (reg2 == 'X') e.tax(); else if (reg2 == 'Y') e.tay(); else if (reg2 == 'Z') e.taz();
                e.pla();
            } else {
                uint32_t addr = 0;
                // Use the saved operand token position
                std::string src;
                if (operandTokenIdx < (int)parser->tokens.size()) {
                    src = parser->tokens[operandTokenIdx].value;
                    if (parser->tokens[operandTokenIdx].type == AssemblerTokenType::REGISTER) src = "." + src;
                    //fprintf(stderr, "DEBUG add16: operandTokenIdx=%d, token.value='%s', token.type=%d\n",
                    //        operandTokenIdx, src.c_str(), (int)parser->tokens[operandTokenIdx].type);
                }

                // Check if this is a __zp_scratch<#> symbol — these are always zero page
                bool isZPScratch = false;
                // Direct string matching for __zp_scratch symbols
                if (src.find("__zp_scratch3") != std::string::npos) {
                    addr = 0x0C;
                    isZPScratch = true;
                } else if (src.find("__zp_scratch2") != std::string::npos) {
                    addr = 0x0A;
                    isZPScratch = true;
                } else if (src.find("__zp_scratch4") != std::string::npos) {
                    addr = 0x0E;
                    isZPScratch = true;
                } else if (src.find("__zp_scratch") != std::string::npos && src.find("__zp_scratch2") == std::string::npos && src.find("__zp_scratch3") == std::string::npos && src.find("__zp_scratch4") == std::string::npos) {
                    addr = 0x08;
                    isZPScratch = true;
                }
                if (!isZPScratch) {
                    // Try direct symbol resolution
                    Symbol* sym = parser->resolveSymbol(src, scopePrefix);
                    if (!sym && !scopePrefix.empty()) {
                        sym = parser->resolveSymbol(src, "");  // Try global scope
                    }

                    if (sym) {
                        addr = sym->value;
                    } else {
                        // Fall back to expression evaluation
                        try { addr = parser->evaluateExpressionAt(idx, scopePrefix); }
                        catch(...) {
                            // Final fallback to numeric literal
                            try { addr = parseNumericLiteral(src); }
                            catch(...) { addr = 0; }
                        }
                    }
                }

                // For __zp_scratch symbols, directly emit ZP mode to avoid MachineState caching issues
                std::string rel = isZPScratch ? std::string() : relOf(parser, src, scopePrefix);
                if (isZPScratch) {
                    if (isAdd) e.adc_zp((uint8_t)addr); else e.sbc_zp((uint8_t)addr);
                } else {
                    e.relocNext(rel);
                    if (isAdd) e.adc_addr(addr); else e.sbc_addr(addr);
                }
                e.pha(); if (reg2 == 'X') e.txa(); else if (reg2 == 'Y') e.tya(); else if (reg2 == 'Z') e.tza();
                if (isZPScratch) {
                    if (isAdd) e.adc_zp((uint8_t)(addr + 1)); else e.sbc_zp((uint8_t)(addr + 1));
                } else {
                    e.relocNext(rel);
                    if (isAdd) e.adc_addr(addr + 1); else e.sbc_addr(addr + 1);
                }
                if (reg2 == 'X') e.tax(); else if (reg2 == 'Y') e.tay(); else if (reg2 == 'Z') e.taz();
                e.pla();
            }
        } else {
            // Memory target
            Symbol* sym = parser->resolveSymbol(dest, scopePrefix);
            uint32_t dAddr = 0; if (sym) dAddr = sym->value; else { try { dAddr = parseNumericLiteral(dest); } catch(...) { dAddr = 0; } }
            std::string dRel = relOf(parser, dest, scopePrefix);
            if (isAdd) e.clc(); else e.sec();
            if (isImmediate && srcAst->isConstant(parser)) {
                uint32_t val = srcAst->getValue(parser);
                e.relocNext(dRel).lda_addr(dAddr); if (isAdd) e.adc_imm(val & 0xFF); else e.sbc_imm(val & 0xFF); e.relocNext(dRel).sta_addr(dAddr);
                e.relocNext(dRel).lda_addr(dAddr+1); if (isAdd) e.adc_imm((val >> 8) & 0xFF); else e.sbc_imm((val >> 8) & 0xFF); e.relocNext(dRel).sta_addr(dAddr+1);
            } else {
                uint32_t sAddr = 0;
                // Use the saved operand token position
                std::string src;
                if (operandTokenIdx < (int)parser->tokens.size()) {
                    src = parser->tokens[operandTokenIdx].value;
                    if (parser->tokens[operandTokenIdx].type == AssemblerTokenType::REGISTER) src = "." + src;
                }

                // Check if this is a __zp_scratch<#> symbol — these are always zero page
                bool isZPScratchMem = isZPScratchSymbol(src, sAddr);
                if (!isZPScratchMem) {
                    // Try direct symbol resolution
                    Symbol* symS = parser->resolveSymbol(src, scopePrefix);
                    if (!symS && !scopePrefix.empty()) {
                        symS = parser->resolveSymbol(src, "");  // Try global scope
                    }

                    if (symS) {
                        sAddr = symS->value;
                    } else {
                        // Fall back to expression evaluation
                        try { sAddr = parser->evaluateExpressionAt(idx, scopePrefix); }
                        catch(...) {
                            // Final fallback to numeric literal
                            try { sAddr = parseNumericLiteral(src); }
                            catch(...) { sAddr = 0; }
                        }
                    }
                }

                std::string sRel = isZPScratchMem ? std::string() : relOf(parser, src, scopePrefix);
                e.relocNext(dRel).lda_addr(dAddr);
                if (isZPScratchMem) {
                    if (isAdd) e.adc_zp((uint8_t)sAddr); else e.sbc_zp((uint8_t)sAddr);
                } else {
                    e.relocNext(sRel);
                    if (isAdd) e.adc_addr(sAddr); else e.sbc_addr(sAddr);
                }
                e.relocNext(dRel).sta_addr(dAddr);
                e.relocNext(dRel).lda_addr(dAddr+1);
                if (isZPScratchMem) {
                    if (isAdd) e.adc_zp((uint8_t)(sAddr+1)); else e.sbc_zp((uint8_t)(sAddr+1));
                } else {
                    e.relocNext(sRel);
                    if (isAdd) e.adc_addr(sAddr+1); else e.sbc_addr(sAddr+1);
                }
                e.relocNext(dRel).sta_addr(dAddr+1);
            }
        }
    };
    emitWithTarget(DEST);
}

// and / ora / eor with a constant on a 16- or 32-bit value (A, X, Y, Z:
// bytes 0-3), byte by byte: a byte the constant leaves as it is (and $FF,
// ora / eor $00) is skipped, one it sets (and $00, ora $FF) is loaded
// (ldx #c ...), the others go through A (txa, the op, tax) with A kept on
// the stack; the upper bytes first, then A's, so N / Z are A's as they
// were (A's op is kept for them when nothing else ends setting them).
// x & $00FF is ldx #0 and #$FF (4 bytes, was 8).
static void bitwiseImm(M65Emitter& e, char op, uint32_t val, int nbytes) {
    auto byte = [&](int b) { return (uint8_t)(val >> (8 * b)); };
    auto kind = [&](uint8_t v) {         // 0 as it is, 1 a constant, 2 the op
        if (op == '&') return v == 0xFF ? 0 : v == 0 ? 1 : 2;
        if (op == '|') return v == 0 ? 0 : v == 0xFF ? 1 : 2;
        return v == 0 ? 0 : 2;
    };
    auto doImm = [&](uint8_t v) { if (op == '&') e.and_imm(v); else if (op == '|') e.ora_imm(v); else e.eor_imm(v); };
    uint8_t cv = op == '&' ? 0x00 : 0xFF;
    bool viaA = false;
    for (int b = 1; b < nbytes; b++) if (kind(byte(b)) == 2) viaA = true;
    bool flagsA = false;
    if (viaA) e.pha();
    for (int b = 1; b < nbytes; b++) {
        int k = kind(byte(b));
        if (k == 0) continue;
        if (k == 1) {
            if (b == 1) e.ldx_imm(cv); else if (b == 2) e.ldy_imm(cv); else e.ldz_imm(cv);
        } else {
            if (b == 1) e.txa(); else if (b == 2) e.tya(); else e.tza();
            doImm(byte(b));
            if (b == 1) e.tax(); else if (b == 2) e.tay(); else e.taz();
        }
    }
    if (viaA) { e.pla(); flagsA = true; }
    int k0 = kind(byte(0));
    if (k0 == 2) doImm(byte(0));
    else if (k0 == 1) e.lda_imm(cv);
    else if (!flagsA) doImm(byte(0));    // (as it is: for N / Z)
}

void AssemblerSimulatedOps::emitBitwise16Code(AssemblerParser* parser, M65Emitter& e, const std::string& mnemonic, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    int idx = tokenIndex;
    bool isImmediate = (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) ||
                       (idx > 0 && parser->tokens[idx - 1].type == AssemblerTokenType::HASH);
    if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) idx++;
    auto srcAst = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!srcAst) return;
    std::string DEST = dest;
    if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    std::string M = mnemonic; std::transform(M.begin(), M.end(), M.begin(), ::toupper);
    if (DEST == ".AX") {
        if (isImmediate && srcAst->isConstant(parser)) {
            uint32_t val = srcAst->getValue(parser);
            bitwiseImm(e, M == "AND.16" ? '&' : M == "ORA.16" ? '|' : '^', val, 2);
        } else {
            std::string src = parser->tokens[tokenIndex].value;
            if (parser->tokens[tokenIndex].type == AssemblerTokenType::REGISTER) src = "." + src;
            else if (!src.empty() && src[0] != '.' && (src=="A"||src=="X"||src=="Y"||src=="Z"||src=="a"||src=="x"||src=="y"||src=="z")) src = "." + src;

            // Try to resolve symbol first (most common case)
            Symbol* sym = parser->resolveSymbol(src, scopePrefix);
            if (!sym && !scopePrefix.empty()) {
                sym = parser->resolveSymbol(src, "");  // Try global scope
            }

            uint32_t addr = 0;
            if (sym) {
                addr = sym->value;
            } else {
                try { addr = parseNumericLiteral(src); }
                catch(...) { addr = 0; }
            }
            std::string rel = relOf(parser, src, scopePrefix);
            e.relocNext(rel);
            if (M == "AND.16") e.and_addr(addr); else if (M == "ORA.16") e.ora_addr(addr); else if (M == "EOR.16") e.eor_addr(addr);
            e.pha(); e.txa();
            e.relocNext(rel);
            if (M == "AND.16") e.and_addr(addr + 1); else if (M == "ORA.16") e.ora_addr(addr + 1); else if (M == "EOR.16") e.eor_addr(addr + 1);
            e.tax(); e.pla();
        }
    } else throw std::runtime_error("Simulated bitwise 16-bit only supports .AX destination");
}

void AssemblerSimulatedOps::emitCMP16Code(AssemblerParser* parser, M65Emitter& e, const std::string& src1, int tokenIndex, const std::string& scopePrefix) {
    int idx = tokenIndex;
    bool isImmediate = (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) ||
                       (idx > 0 && parser->tokens[idx - 1].type == AssemblerTokenType::HASH);
    if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) idx++;
    auto src2Ast = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!src2Ast) return;
    std::string SRC1 = src1;
    if (!SRC1.empty() && SRC1[0] != '.') SRC1 = "." + SRC1;
    std::transform(SRC1.begin(), SRC1.end(), SRC1.begin(), ::toupper);
    if (SRC1 == ".AX") {
        if (isImmediate && src2Ast->isConstant(parser)) {
            uint32_t val = src2Ast->getValue(parser);
            // Compare high bytes first (X vs high byte of val)
            e.cpx_imm((val >> 8) & 0xFF); auto br = e.emitBranchPlaceholder(0xD0); e.cmp_imm(val & 0xFF); e.patchBranchTarget(br);
        } else {
            std::string src2 = parser->tokens[tokenIndex].value;
            if (parser->tokens[tokenIndex].type == AssemblerTokenType::REGISTER) src2 = "." + src2;
            else if (!src2.empty() && src2[0] != '.' && (src2=="A"||src2=="X"||src2=="Y"||src2=="Z"||src2=="a"||src2=="x"||src2=="y"||src2=="z")) src2 = "." + src2;
            Symbol* sym = parser->resolveSymbol(src2, scopePrefix);
            uint32_t addr = 0; if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(src2); } catch(...) { addr = 0; } }
            // Compare high bytes first (X vs memory high byte)
            std::string rel = relOf(parser, src2, scopePrefix);
            e.relocNext(rel).cpx_addr(addr + 1); auto br = e.emitBranchPlaceholder(0xD0);
            e.relocNext(rel).cmp_addr(addr); e.patchBranchTarget(br);
        }
    } else throw std::runtime_error("Simulated CMP.16 only supports .AX as first operand");
}

void AssemblerSimulatedOps::emitCMP_S16Code(AssemblerParser* parser, M65Emitter& e, const std::string& src1, int tokenIndex, const std::string& scopePrefix) {
    int idx = tokenIndex;
    bool isImmediate = (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) ||
                       (idx > 0 && parser->tokens[idx - 1].type == AssemblerTokenType::HASH);
    if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) idx++;
    auto src2Ast = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!src2Ast) return;
    std::string SRC1 = src1;
    if (!SRC1.empty() && SRC1[0] != '.') SRC1 = "." + SRC1;
    std::transform(SRC1.begin(), SRC1.end(), SRC1.begin(), ::toupper);
    if (SRC1 == ".AX") {
        if (isImmediate && src2Ast->isConstant(parser)) {
            uint32_t val = src2Ast->getValue(parser);
            e.sta_scratch();
            e.txa();
            e.eor_imm(0x80);
            e.cmp_imm(((val >> 8) & 0xFF) ^ 0x80);
            auto br = e.emitBranchPlaceholder(0xD0); // bne done
            e.lda_scratch();
            e.cmp_imm(val & 0xFF);
            e.patchBranchTarget(br);
        } else {
            uint32_t addr = 0;
            try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
            catch(...) {
                std::string src2 = parser->tokens[tokenIndex].value;
                if (parser->tokens[tokenIndex].type == AssemblerTokenType::REGISTER) src2 = "." + src2;
                Symbol* sym = parser->resolveSymbol(src2, scopePrefix);
                if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(src2); } catch(...) { addr = 0; } }
            }
            std::string rel = relOf(parser, parser->tokens[tokenIndex].value, scopePrefix);
            e.sta_scratch();
            // Biased (x ^ $80) high bytes compare as unsigned in signed order.
            // Operand's high byte goes to scratch3 (the operand is often at scratch2),
            // then compare AX's high byte against it so C = (AX >= operand).
            e.relocNext(rel).lda_addr(addr + 1);
            e.eor_imm(0x80);
            e.sta_scratch3();
            e.txa();
            e.eor_imm(0x80);
            e.cmp_zp(e.scratchZP3());
            auto br = e.emitBranchPlaceholder(0xD0); // bne done
            e.lda_scratch();
            e.relocNext(rel).cmp_addr(addr);
            e.patchBranchTarget(br);
        }
    } else throw std::runtime_error("Simulated CMP.S16 only supports .AX as first operand");
}

void AssemblerSimulatedOps::emitLDWCode(AssemblerParser* parser, M65Emitter& e, const std::string& dest, int tokenIndex, const std::string& scopePrefix, bool forceStack) {
    int idx = tokenIndex;
    uint32_t offset = 0;
    bool isStack = forceStack ? (offset = parser->evaluateExpressionAt(tokenIndex, scopePrefix), true) : parser->isStackRelativeOperand(tokenIndex, offset, scopePrefix);
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AX" || DEST == ".AY" || DEST == ".AZ") {
        char reg2 = DEST[2];
        if (isStack) {
            auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
            if (fa.isFrame) {
                // Frame-relative: use direct stack access
                uint16_t totalOff = fa.fpOff + fa.yOff;
                if (reg2 == 'X') {
                    e.lda_stack(totalOff + 1); e.sta_scratch();
                    e.lda_stack(totalOff); e.ldx_scratch();
                } else if (reg2 == 'Y') {
                    e.lda_stack(totalOff + 1); e.sta_scratch();
                    e.lda_stack(totalOff); e.ldy_zp(e.scratchZP());
                } else { // Z
                    e.lda_stack(totalOff + 1); e.taz();
                    e.lda_stack(totalOff);
                }
            } else if (reg2 == 'Z') {
                // Load hi first into Z, then lo into A
                e.lda_stack(offset + 1); e.taz(); e.lda_stack(offset);
            } else {
                // Load hi into temp (ZP $00), then load lo into A, then move to reg2
                e.lda_stack(offset + 1); e.sta_scratch(); // save hi to the scratch byte
                e.lda_stack(offset); // A = lo byte
                if (reg2 == 'X') e.ldx_scratch();
                else if (reg2 == 'Y') e.ldy_zp(e.scratchZP());
            }
        }
        else {
            bool isImm = false; if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) { isImm = true; idx++; }
            auto srcAst = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
            if (!srcAst) return;
            if (isImm) {
                // Get symbol name from the token after '#'
                int symIdx = tokenIndex;
                if (symIdx < (int)parser->tokens.size() && parser->tokens[symIdx].type == AssemblerTokenType::HASH) symIdx++;
                std::string srcName = (symIdx < (int)parser->tokens.size()) ? parser->tokens[symIdx].value : "";
                bool firstIsSym = symIdx < (int)parser->tokens.size() && parser->tokens[symIdx].type == AssemblerTokenType::IDENTIFIER;
                if (idx == symIdx + 1) {
                    // #sym or #number: emitLoadAddrConst handles symbol relocations
                    emitLoadAddrConst(parser, e, srcName, 0, reg2, scopePrefix);
                } else {
                    // An expression (#<lbl, #$12+1, #lbl+2): its value; "sym +/- n"
                    // of a relocatable symbol keeps the relocation, also in
                    // parentheses: #(sym-7) (cc45's extern a[i - 1], #361)
                    uint32_t v = parser->evaluateExpressionAt(symIdx, scopePrefix);
                    int s0 = symIdx, end = idx;
                    if (end - s0 == 5 && parser->tokens[s0].type == AssemblerTokenType::OPEN_PAREN &&
                        parser->tokens[end - 1].type == AssemblerTokenType::CLOSE_PAREN) {
                        s0++;
                        end--;
                        srcName = parser->tokens[s0].value;
                        firstIsSym = parser->tokens[s0].type == AssemblerTokenType::IDENTIFIER;
                    }
                    Symbol* sym = firstIsSym ? parser->resolveSymbol(srcName, scopePrefix) : nullptr;
                    bool symPlusN = firstIsSym && end == s0 + 3 &&
                        (parser->tokens[s0 + 1].type == AssemblerTokenType::PLUS ||
                         parser->tokens[s0 + 1].type == AssemblerTokenType::MINUS);
                    if (symPlusN && parser->isRelocatableSymbolIn(srcName, scopePrefix))
                        emitLoadAddrConst(parser, e, srcName, (uint16_t)(v - (sym ? sym->value : 0)), reg2, scopePrefix);
                    else {
                        // any other expression of a relocatable symbol has no relocation
                        for (int k = symIdx; k < idx; k++)
                            if (parser->tokens[k].type == AssemblerTokenType::IDENTIFIER &&
                                parser->isRelocatableSymbolIn(parser->tokens[k].value, scopePrefix))
                                throw std::runtime_error("'#" + parser->tokens[k].value + "' in this expression can't be relocated; "
                                                         "use #sym or #sym+n (or lda #<sym / ldx #>sym)");
                        char b[16]; snprintf(b, sizeof b, "$%04X", (unsigned)(v & 0xFFFF));
                        emitLoadAddrConst(parser, e, b, 0, reg2, scopePrefix);
                    }
                }
            } else {
                uint32_t addr = 0;
                try {
                    addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
                } catch (...) {
                    std::string srcName = parser->tokens[tokenIndex].value;
                    if (parser->tokens[tokenIndex].type == AssemblerTokenType::REGISTER) srcName = "." + srcName;
                    else if (!srcName.empty() && srcName[0] != '.' && (srcName=="A"||srcName=="X"||srcName=="Y"||srcName=="Z"||srcName=="a"||srcName=="x"||srcName=="y"||srcName=="z")) srcName = "." + srcName;
                    Symbol* sym = parser->resolveSymbol(srcName, scopePrefix);
                    if (sym) addr = sym->value;
                    else {
                        try { addr = parseNumericLiteral(srcName); }
                        catch(...) { addr = 0; } // Assume 0 for forward references during pass1
                    }
                }
                // Record symbol relocation for each absolute address reference
                std::string symName = parser->tokens[tokenIndex].value;
                Symbol* relSym = parser->resolveSymbol(symName, scopePrefix);
                if (relSym && relSym->isAddress) { e.recordSymbolReloc(symName); }
                e.lda_addr(addr);
                uint32_t addr2 = addr + 1;
                if (relSym && relSym->isAddress) { e.recordSymbolReloc(symName); }
                if (reg2 == 'X') e.ldx_addr(addr2); else if (reg2 == 'Y') e.ldy_addr(addr2); else if (reg2 == 'Z') e.ldz_addr(addr2);
            }
        }
    } else if (DEST == ".XY") {
        // Load 16-bit into X(lo)/Y(hi) — used for KERNAL pointer args
        if (isStack) {
            auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
            if (fa.isFrame) {
                uint16_t totalOff = fa.fpOff + fa.yOff;
                e.lda_stack(totalOff + 1); e.tay();
                e.lda_stack(totalOff); e.tax();
            } else {
                e.lda_stack(offset + 1); e.tay();
                e.lda_stack(offset); e.tax();
            }
        } else {
            bool isImm = false; if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) { isImm = true; idx++; }
            auto srcAst = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
            if (!srcAst) return;
            if (isImm) {
                uint32_t val = srcAst->getValue(parser);
                e.ldx_imm(val & 0xFF); e.ldy_imm((val >> 8) & 0xFF);
            } else {
                uint32_t addr = 0;
                try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
                catch (...) {
                    Symbol* sym = parser->resolveSymbol(parser->tokens[tokenIndex].value, scopePrefix);
                    if (sym) addr = sym->value;
                }
                e.ldx_addr(addr); e.ldy_addr(addr + 1);
            }
        }
    } else throw std::runtime_error("Simulated LDW only supports .AX, .AY, .AZ, .XY");
}

void AssemblerSimulatedOps::emitSTWCode(AssemblerParser* parser, M65Emitter& e, const std::string& src, int tokenIndex, const std::string& scopePrefix, bool forceStack) {
    uint32_t offset = 0;
    bool isStack = forceStack ? (offset = parser->evaluateExpressionAt(tokenIndex, scopePrefix), true) : parser->isStackRelativeOperand(tokenIndex, offset, scopePrefix);
    std::string SRC = src; if (!SRC.empty() && SRC[0] != '.' && SRC[0] != '#') SRC = "." + SRC;
    std::transform(SRC.begin(), SRC.end(), SRC.begin(), ::toupper);
    if (SRC[0] == '#') {
        int valIdx = tokenIndex - 1; while (valIdx >= 0 && parser->tokens[valIdx].type != AssemblerTokenType::HASH) valIdx--;
        if (valIdx >= 0) valIdx++; else valIdx = tokenIndex - 2;
        uint32_t val = parser->evaluateExpressionAt(valIdx, scopePrefix);
        uint8_t low = val & 0xFF, high = (val >> 8) & 0xFF;
        if (isStack) {
            auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
            if (fa.isFrame) {
                e.lda_imm(low); e.sta_frame(fa.fpOff, fa.yOff);
                e.lda_imm(high); e.sta_frame(fa.fpOff, fa.yOff + 1);
            } else {
                e.lda_imm(low); e.sta_stack(offset); if (high != low) e.lda_imm(high); e.sta_stack(offset + 1);  // (STZ would store the Z register)
            }
        }
        else {
            uint32_t addr = 0;
            try {
                addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
            } catch (...) {
                std::string dest = parser->tokens[tokenIndex].value;
                if (parser->tokens[tokenIndex].type == AssemblerTokenType::REGISTER) dest = "." + dest;
                Symbol* sym = parser->resolveSymbol(dest, scopePrefix);
                if (sym) addr = sym->value;
                else {
                    if (!parser->isPass1()) { // Only try to parse numeric literal if not pass1
                        try { addr = parseNumericLiteral(dest); }
                        catch(...) { addr = 0; }
                    } else {
                        addr = 0; // Assume 0 for forward references during pass1
                    }
                }
            }
            e.lda_imm(low); e.sta_addr(addr); if (high != low) e.lda_imm(high); e.sta_addr(addr + 1);  // (STZ would store the Z register)
        }
        return;
    }
    if (SRC == ".AX" || SRC == ".AY" || SRC == ".AZ") {
        char reg2 = SRC[2];
        if (isStack) {
            auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
            if (fa.isFrame) {
                // Frame-relative store: same pattern as non-frame (save hi to scratch first)
                uint16_t totalOff = fa.fpOff + fa.yOff;
                if (reg2 == 'X') { e.stx_scratch(); e.sta_stack(totalOff); e.lda_scratch(); e.sta_stack(totalOff + 1); }
                else if (reg2 == 'Y') { e.sty_scratch(); e.sta_stack(totalOff); e.lda_scratch(); e.sta_stack(totalOff + 1); }
                else if (reg2 == 'Z') { e.sta_stack(totalOff); e.tza(); e.sta_stack(totalOff + 1); }
            } else {
                // Save hi byte register to Z without using stack (PHA would shift SP)
                if (reg2 == 'X') { e.stx_scratch(); e.sta_stack(offset); e.lda_scratch(); e.sta_stack(offset + 1); }
                else if (reg2 == 'Y') { e.sty_scratch(); e.sta_stack(offset); e.lda_scratch(); e.sta_stack(offset + 1); }
                else if (reg2 == 'Z') { e.sta_stack(offset); e.tza(); e.sta_stack(offset + 1); }
            }
        }
        else {
            std::string dest = parser->tokens[tokenIndex].value; if (parser->tokens[tokenIndex].type == AssemblerTokenType::REGISTER) dest = "." + dest;
            else if (!dest.empty() && dest[0] != '.' && (dest=="A"||dest=="X"||dest=="Y"||dest=="Z"||dest=="a"||dest=="x"||dest=="y"||dest=="z")) dest = "." + dest;
            Symbol* sym = parser->resolveSymbol(dest, scopePrefix); uint32_t addr = 0; if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } }
            if (sym && sym->isAddress) { e.recordSymbolReloc(dest); }
            e.sta_addr(addr); uint32_t addr2 = addr + 1;
            if (sym && sym->isAddress) { e.recordSymbolReloc(dest); }
            if (reg2 == 'X') e.stx_addr(addr2); else if (reg2 == 'Y') e.sty_addr(addr2); else if (reg2 == 'Z') e.stz_addr(addr2);
        }
    } else if (SRC == ".XY") {
        // Store X(lo)/Y(hi) to memory
        if (isStack) {
            auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
            if (fa.isFrame) {
                uint16_t totalOff = fa.fpOff + fa.yOff;
                e.txa(); e.sta_stack(totalOff); e.tya(); e.sta_stack(totalOff + 1);
            } else {
                e.txa(); e.sta_stack(offset); e.tya(); e.sta_stack(offset + 1);
            }
        } else {
            uint32_t addr = 0;
            try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
            catch (...) {
                Symbol* sym = parser->resolveSymbol(parser->tokens[tokenIndex].value, scopePrefix);
                if (sym) addr = sym->value;
            }
            e.stx_addr(addr); e.sty_addr(addr + 1);
        }
    } else throw std::runtime_error("Simulated STW only supports .AX, .AY, .AZ, .XY");
}

void AssemblerSimulatedOps::emitLDA_StackCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
    if (fa.isFrame) {
        e.lda_frame(fa.fpOff, fa.yOff);
    } else {
        uint32_t offset = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
        e.lda_stack(offset);
    }
}

void AssemblerSimulatedOps::emitSTA_StackCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
    if (fa.isFrame) {
        e.sta_frame(fa.fpOff, fa.yOff);
    } else {
        uint32_t offset = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
        e.sta_stack(offset);
    }
}

void AssemblerSimulatedOps::emitLDX_StackCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
    if (fa.isFrame) {
        e.lda_frame(fa.fpOff, fa.yOff); e.tax();
    } else {
        uint32_t offset = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
        e.lda_stack(offset); e.tax();
    }
}

void AssemblerSimulatedOps::emitLDY_StackCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
    if (fa.isFrame) {
        e.lda_frame(fa.fpOff, fa.yOff); e.tay();
    } else {
        uint32_t offset = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
        e.lda_stack(offset); e.tay();
    }
}

void AssemblerSimulatedOps::emitLDZ_StackCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
    if (fa.isFrame) {
        e.lda_frame(fa.fpOff, fa.yOff); e.taz();
    } else {
        uint32_t offset = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
        e.lda_stack(offset); e.taz();
    }
}

void AssemblerSimulatedOps::emitSTX_StackCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
    if (fa.isFrame) {
        e.txa(); e.sta_frame(fa.fpOff, fa.yOff);
    } else {
        uint32_t offset = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
        e.txa(); e.sta_stack(offset);
    }
}

void AssemblerSimulatedOps::emitSTY_StackCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
    if (fa.isFrame) {
        e.tya(); e.sta_frame(fa.fpOff, fa.yOff);
    } else {
        uint32_t offset = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
        e.tya(); e.sta_stack(offset);
    }
}

void AssemblerSimulatedOps::emitSTZ_StackCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
    if (fa.isFrame) {
        e.pha(); e.tza(); e.sta_frame(fa.fpOff, fa.yOff); e.pla();
    } else {
        uint32_t offset = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
        e.stz_stack(offset);
    }
}

void AssemblerSimulatedOps::emitSwapCode(AssemblerParser* parser, M65Emitter& e, const std::string& r1, int tokenIndex, const std::string&) {
    std::string r2 = parser->tokens[tokenIndex].value; if (!r2.empty() && r2[0] != '.') r2 = "." + r2;
    std::transform(r2.begin(), r2.end(), r2.begin(), ::toupper);
    std::string R1 = r1; if (!R1.empty() && R1[0] != '.') R1 = "." + R1;
    std::transform(R1.begin(), R1.end(), R1.begin(), ::toupper);
    if (R1 == ".A" || r2 == ".A") {
        std::string other = (R1 == ".A") ? r2 : R1;
        if (other == ".X") { e.pha(); e.txa(); e.plx(); } else if (other == ".Y") { e.pha(); e.tya(); e.ply(); } else if (other == ".Z") { e.pha(); e.tza(); e.plz(); }
        else throw std::runtime_error("SWAP only supports A, X, Y, Z");
    } else {
        // push both, pull them back crossed (A is not touched)
        if ((R1 == ".X" && r2 == ".Y") || (R1 == ".Y" && r2 == ".X")) { e.phx(); e.phy(); e.plx(); e.ply(); }
        else if ((R1 == ".X" && r2 == ".Z") || (R1 == ".Z" && r2 == ".X")) { e.phx(); e.phz(); e.plx(); e.plz(); }
        else if ((R1 == ".Y" && r2 == ".Z") || (R1 == ".Z" && r2 == ".Y")) { e.phy(); e.phz(); e.ply(); e.plz(); }
        else throw std::runtime_error("SWAP only supports A, X, Y, Z");
    }
}

void AssemblerSimulatedOps::emitZeroCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string&) {
    int idx = tokenIndex;
    while (idx < (int)parser->tokens.size()) {
        std::string reg = parser->tokens[idx].value; std::transform(reg.begin(), reg.end(), reg.begin(), ::toupper);
        if (reg == "A") e.cla(); else if (reg == "X") e.clx(); else if (reg == "Y") e.cly(); else if (reg == "Z") e.clz();
        else throw std::runtime_error("ZERO only supports A, X, Y, Z");
        if (idx + 1 < (int)parser->tokens.size() && parser->tokens[idx+1].type == AssemblerTokenType::COMMA) idx += 2; else break;
    }
}

void AssemblerSimulatedOps::emitNegNot16Code(AssemblerParser* parser, M65Emitter& e, bool isNeg, const std::string& operand, int tokenIndex, const std::string& scopePrefix) {
    std::string OP = operand; if (!OP.empty() && OP[0] != '.') OP = "." + OP;
    std::transform(OP.begin(), OP.end(), OP.begin(), ::toupper);
    if (OP == ".AX" || OP == "") { if (isNeg) e.neg_16(); else e.not_16(); return; }
    uint32_t offset = 0;
    if (parser->isStackRelativeOperand(tokenIndex, offset, scopePrefix)) {
        auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
        if (fa.isFrame) {
            if (isNeg) {
                e.lda_frame(fa.fpOff, fa.yOff); e.eor_imm(0xFF); e.clc(); e.adc_imm(1); e.sta_frame(fa.fpOff, fa.yOff);
                e.lda_frame(fa.fpOff, fa.yOff + 1); e.eor_imm(0xFF); e.adc_imm(0); e.sta_frame(fa.fpOff, fa.yOff + 1);
            } else {
                e.lda_frame(fa.fpOff, fa.yOff); e.eor_imm(0xFF); e.sta_frame(fa.fpOff, fa.yOff);
                e.lda_frame(fa.fpOff, fa.yOff + 1); e.eor_imm(0xFF); e.sta_frame(fa.fpOff, fa.yOff + 1);
            }
        } else {
            if (isNeg) {
                e.lda_stack(offset); e.eor_imm(0xFF); e.clc(); e.adc_imm(1); e.sta_stack(offset);
                e.lda_stack(offset + 1); e.eor_imm(0xFF); e.adc_imm(0); e.sta_stack(offset + 1);
            } else {
                e.lda_stack(offset); e.eor_imm(0xFF); e.sta_stack(offset);
                e.lda_stack(offset + 1); e.eor_imm(0xFF); e.sta_stack(offset + 1);
            }
        }
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(operand, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(operand); } catch(...) { addr = 0; } } }
        if (isNeg) { e.lda_addr(addr); e.eor_imm(0xFF); e.clc(); e.adc_imm(1); e.sta_addr(addr); e.lda_addr(addr + 1); e.eor_imm(0xFF); e.adc_imm(0); e.sta_addr(addr + 1); }
        else { e.lda_addr(addr); e.eor_imm(0xFF); e.sta_addr(addr); e.lda_addr(addr + 1); e.eor_imm(0xFF); e.sta_addr(addr + 1); }
    }
}

void AssemblerSimulatedOps::emitABS16Code(AssemblerParser* parser, M65Emitter& e, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AX" || DEST == "") { e.cpx_imm(0x80); auto br720 = e.emitBranchPlaceholder(0x90); e.neg_16(); e.patchBranchTarget(br720); return; }  // BCC: X < $80, positive
    uint32_t offset = 0;
    if (parser->isStackRelativeOperand(tokenIndex, offset, scopePrefix)) {
        auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
        if (fa.isFrame) {
            e.lda_frame(fa.fpOff, fa.yOff + 1); auto br725 = e.emitBranchPlaceholder(0x10); // BPL: skip negation
            e.lda_frame(fa.fpOff, fa.yOff); e.eor_imm(0xFF); e.clc(); e.adc_imm(1); e.sta_frame(fa.fpOff, fa.yOff);
            e.lda_frame(fa.fpOff, fa.yOff + 1); e.eor_imm(0xFF); e.adc_imm(0); e.sta_frame(fa.fpOff, fa.yOff + 1);
            e.patchBranchTarget(br725);
        } else {
            e.lda_stack(offset + 1); auto br731 = e.emitBranchPlaceholder(0x10); // BPL: skip negation
            e.lda_stack(offset); e.eor_imm(0xFF); e.clc(); e.adc_imm(1); e.sta_stack(offset);
            e.lda_stack(offset + 1); e.eor_imm(0xFF); e.adc_imm(0); e.sta_stack(offset + 1);
            e.patchBranchTarget(br731);
        }
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(dest, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } } }
        e.lda_addr(addr + 1); auto br741 = e.emitBranchPlaceholder(0x10); // BPL: skip negation
        e.lda_addr(addr); e.eor_imm(0xFF); e.clc(); e.adc_imm(1); e.sta_addr(addr);
        e.lda_addr(addr + 1); e.eor_imm(0xFF); e.adc_imm(0); e.sta_addr(addr + 1);
        e.patchBranchTarget(br741);
    }
}

void AssemblerSimulatedOps::emitChkZeroCode(AssemblerParser* /*parser*/, M65Emitter& e, bool is16, bool isInverse, int, const std::string&) {
    if (is16) { e.cmp_imm(0); auto br755 = e.emitBranchPlaceholder(0xD0); e.txa(); e.patchBranchTarget(br755); } else e.cmp_imm(0);
    if (isInverse) { auto brCond = e.emitBranchPlaceholder(0xD0); e.lda_imm(0); auto brSkip = e.emitBranchPlaceholder(0x80); e.patchBranchTarget(brCond); e.lda_imm(1); e.patchBranchTarget(brSkip); }
    else { auto brCond = e.emitBranchPlaceholder(0xF0); e.lda_imm(0); auto brSkip = e.emitBranchPlaceholder(0x80); e.patchBranchTarget(brCond); e.lda_imm(1); e.patchBranchTarget(brSkip); }
}

// call name, arg, ... — push the arguments last to first (the first ends up
// at proc's offset 2), each as a little-endian word, then jsr name.
// #expr / W#expr: the value; B#expr: the low byte (in a word slot, as proc
// lays byte parameters out); a plain address: the word stored there.
// (PHW leaves the high byte at the lower address, so a constant is pushed
// with its bytes swapped; an address or a memory word goes through A.)
void AssemblerSimulatedOps::emitCallCode(AssemblerParser* parser, M65Emitter& e, Stmt* s) {
    auto relocName = [&](int tok) -> std::string {
        if (tok >= 0 && tok < (int)parser->tokens.size() && parser->tokens[tok].type == AssemblerTokenType::IDENTIFIER &&
            parser->isRelocatableSymbolIn(parser->tokens[tok].value, s->scopePrefix))
            return parser->tokens[tok].value;
        return "";
    };
    for (int i = (int)s->instr.callArgs.size() - 1; i >= 0; i--) {
        const std::string& kind = s->instr.callArgs[i];
        int tok = s->instr.callArgTokens[i];
        uint32_t v = parser->evaluateExpressionAt(tok, s->scopePrefix) & 0xFFFF;
        std::string rel = relocName(tok);
        if (kind == "B#") v &= 0xFF;
        if (kind == "bp") {
            // the word at base-page address v (below $FF: both bytes in the page)
            e.emitInstruction("lda", AddressingMode::BASE_PAGE, v + 1, true); e.pha();
            e.emitInstruction("lda", AddressingMode::BASE_PAGE, v, true); e.pha();
        } else if (kind.empty()) {
            // the word at address v
            if (!rel.empty()) e.recordSymbolReloc(rel);
            e.emitInstruction("lda", AddressingMode::ABSOLUTE, v + 1, true); e.pha();
            if (!rel.empty()) e.recordSymbolReloc(rel);
            e.emitInstruction("lda", AddressingMode::ABSOLUTE, v, true); e.pha();
        } else if (!rel.empty() && kind != "B#") {
            e.recordSymbolRelocHi(rel, v & 0xFF);
            e.emitInstruction("lda", AddressingMode::IMMEDIATE, v >> 8, true); e.pha();
            e.recordSymbolRelocLo(rel, (v >> 8) & 0xFF);
            e.emitInstruction("lda", AddressingMode::IMMEDIATE, v & 0xFF, true); e.pha();
        } else {
            e.emitInstruction("phw", AddressingMode::IMMEDIATE16, ((v & 0xFF) << 8) | (v >> 8), true);
        }
    }
    uint32_t target = parser->evaluateExpressionAt(s->instr.operandTokenIndex, s->scopePrefix);
    std::string rel = relocName(s->instr.operandTokenIndex);
    if (!rel.empty()) e.recordSymbolReloc(rel);
    e.emitInstruction("jsr", AddressingMode::ABSOLUTE, target & 0xFFFF, true);
    e.machineState().invalidateAll();
}

void AssemblerSimulatedOps::dispatch_Call(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitCallCode(p, e, s);
}

// branch.16 [<cond>,] target — always the 3-byte 16-bit relative form
// (beq bne bcc bcs bpl bmi bvc bvs bra); plain branches already switch to it
// when the target is out of 8-bit range
void AssemblerSimulatedOps::emitBranch16Code(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    int idx = tokenIndex; if (idx >= (int)parser->tokens.size()) return;
    // branch.16 [cond,] target: without a condition it is bra
    std::string cond = parser->tokens[idx].value; std::transform(cond.begin(), cond.end(), cond.begin(), ::tolower);
    static const std::set<std::string> conds = {"beq", "bne", "bcc", "bcs", "bpl", "bmi", "bvc", "bvs", "bra"};
    if (conds.count(cond)) {
        idx++;
        if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::COMMA) idx++;
    } else {
        cond = "bra";
    }
    uint32_t target = parser->evaluateExpressionAt(idx, scopePrefix);
    // (the offset is from the instruction's last byte, as for the other long branches)
    int32_t off = (int32_t)target - (int32_t)(e.getAddress() + 2);
    e.emitInstruction(cond, AddressingMode::RELATIVE16, (uint32_t)(uint16_t)(int16_t)off, true);
    e.machineState().invalidateAll();
}

void AssemblerSimulatedOps::emitSelectCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    int idx = tokenIndex; if (idx >= (int)parser->tokens.size()) return;
    idx++; // Skip reg
    if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::COMMA) idx++;
    if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) idx++;
    auto val1Ast = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::COMMA) idx++;
    if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) idx++;
    auto val2Ast = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!val1Ast || !val2Ast) return;
    auto brCond769 = e.emitBranchPlaceholder(0xD0); e.lda_imm(val2Ast->getValue(parser)); auto brSkip769 = e.emitBranchPlaceholder(0x80); e.patchBranchTarget(brCond769); e.lda_imm(val1Ast->getValue(parser)); e.patchBranchTarget(brSkip769);
}

// Helper: compute effective address of a stack variable into AX.
// When frame pointer is active: FP + addend (simple ZP addition, no relocs).
// Otherwise: TSX; TXA; CLC; ADC #lo(__sp_base+addend); ... with relocs.
static void emitSpBaseAddrCalc(AssemblerParser* parser, M65Emitter& e, uint8_t addend) {
    if (e.hasFramePointer()) {
        // FP-relative: AX = FP + addend
        uint8_t fp = e.framePointerZP();
        e.clc();
        e.lda_zp(fp);
        e.adc_imm(addend);
        e.pha();
        e.lda_zp(fp + 1);
        e.adc_imm(0);
        e.tax();
        e.pla();
        return;
    }
    bool spExtern = parser->isExternSymbol("__sp_base");
    e.tsx(); e.txa(); e.clc();
    if (spExtern) {
        e.recordSymbolRelocLo("__sp_base", (addend >> 8) & 0xFF);
        e.adc_imm(addend);
    } else {
        uint16_t total = e.spBase() + addend;
        e.adc_imm(total & 0xFF);
    }
    e.pha();
    if (spExtern) {
        e.recordSymbolRelocHi("__sp_base", addend);
        e.lda_imm(0);
    } else {
        uint16_t total = e.spBase() + addend;
        e.lda_imm((total >> 8) & 0xFF);
    }
    e.adc_imm(0); e.tax(); e.pla();
}

void AssemblerSimulatedOps::emitPtrStackCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
    if (fa.isFrame) {
        // Frame-relative: compute SP + spBase + fpOff + yOff (direct stack address)
        emitSpBaseAddrCalc(parser, e, fa.fpOff + fa.yOff);
    } else {
        // Check if the operand is a stack-relative variable vs global/absolute address.
        // Stack variables (.var) are always defined before use and will be found by resolveSymbol.
        // If the symbol is not found or is not stack-relative, treat it as a global address.
        std::string baseName = parser->tokens[tokenIndex].value;
        Symbol* sym = parser->resolveSymbol(baseName, scopePrefix);
        // If the symbol is unresolved in pass1, assume it's a stack-relative variable to be conservative.
        // This ensures the largest possible code path is chosen in pass1 to prevent size growth in pass2.
        bool isStack = (sym && (sym->isStackRelative || (!sym->isAddress && sym->isVariable))) ||
                       (!sym && parser->isPass1());
        if (isStack) {
            // Stack-relative variable: compute SP + spBase + offset
            uint32_t offset = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
            emitSpBaseAddrCalc(parser, e, (uint8_t)offset);
        } else {
            // Global/absolute address: load directly into AX
            uint32_t addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
            e.lda_imm(addr & 0xFF);
            e.ldx_imm((addr >> 8) & 0xFF);
        }
    }
}

void AssemblerSimulatedOps::emitPtrDerefCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    std::string src = parser->tokens[tokenIndex].value; if (parser->tokens[tokenIndex].type == AssemblerTokenType::REGISTER) src = "." + src;
    Symbol* sym = parser->resolveSymbol(src, scopePrefix); uint32_t addr = 0; if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(src); } catch(...) { addr = 0; } }
    // Load 16-bit value from address pointed to by ZP pair at addr/addr+1
    // LDY #0; LDA ($addr),Y → lo byte; PHA; LDY #1; LDA ($addr),Y → hi byte; TAX; PLA
    e.ldy_imm(0);
    e.emitInstruction("lda", AddressingMode::BASE_PAGE_INDIRECT_Y, addr, true);
    e.pha();
    e.ldy_imm(1);
    e.emitInstruction("lda", AddressingMode::BASE_PAGE_INDIRECT_Y, addr, true);
    e.tax(); e.pla();
}

// fill dest, len[, value] / move src, dest, len (and fill.sp / move.sp,
// whose addresses are frame offsets): build a 12-byte F018B DMA list on the
// stack, point the DMA controller at it ($D702, $D701, then $D700, which
// starts the job) and drop it again. Operands:
//   address: an expression up to $FFFFFFF (bits 16-19 are the bank, 20-27
//            the megabyte: above 1MB the enhanced job, triggered through
//            $D705, carries it), a register pair (.ax .ay .az .xy .xz .yz: a
//            bank-0 address) or .axy .axz .ayz .axyz/.q (28-bit),
//            (bp) (the address stored at bp) or "n, sp" (frame slot n; in
//            fill.sp / move.sp the #operand, or else the destination, is a
//            frame offset)
//   len:     an expression (#n or n) or a register pair; move's default .xy
//   value:   an expression (#v or v) or .a .x .y .z; default .a
// A, X and Y are changed; register operands are first saved to the scratch
// bytes __zp_scratch..+3 and a frame address goes through __zp_scratch3.
void AssemblerSimulatedOps::emitDmaCode(AssemblerParser* parser, M65Emitter& e, bool isFill, int tokenIndex, const std::string& scopePrefix, bool forceStack) {
    const auto& toks = parser->tokens;
    struct Opnd { enum { NONE, VALUE, REG, FRAME, PTR } kind = NONE; uint32_t value = 0; std::string reg, sym; bool hash = false; };
    auto isEnd = [&](int i) {
        return i >= (int)toks.size() || toks[i].type == AssemblerTokenType::NEWLINE || toks[i].type == AssemblerTokenType::END_OF_FILE;
    };
    int idx = tokenIndex;
    auto parseOperand = [&]() -> Opnd {
        Opnd o;
        if (isEnd(idx)) return o;
        std::string up = toks[idx].value;
        std::transform(up.begin(), up.end(), up.begin(), ::toupper);
        if (toks[idx].type == AssemblerTokenType::REGISTER ||
            (toks[idx].type == AssemblerTokenType::DIRECTIVE && (up == "XZ" || up == "YZ"))) {
            o.kind = Opnd::REG; o.reg = (up == "Q") ? "AXYZ" : up;
            idx++;
        } else if (toks[idx].type == AssemblerTokenType::OPEN_PAREN) {
            // (bp): the address stored at bp, bp+1
            idx++;
            o.kind = Opnd::PTR;
            o.value = parser->evaluateExpressionAt(idx, scopePrefix);
            if (o.value > 0xFF) throw std::runtime_error(std::string(isFill ? "fill" : "move") + ": (bp) needs a base-page address");
            int depth = 1;
            while (!isEnd(idx) && depth > 0) {
                if (toks[idx].type == AssemblerTokenType::OPEN_PAREN) depth++;
                else if (toks[idx].type == AssemblerTokenType::CLOSE_PAREN) depth--;
                idx++;
            }
        } else {
            if (toks[idx].type == AssemblerTokenType::HASH) { idx++; o.hash = true; }
            uint32_t off = 0;
            int start = idx;
            if (parser->isStackRelativeOperand(idx, off, scopePrefix)) {
                o.kind = Opnd::FRAME; o.value = off;
            } else {
                o.kind = Opnd::VALUE;
                o.value = parser->evaluateExpressionAt(idx, scopePrefix);
                if (toks[start].type == AssemblerTokenType::IDENTIFIER &&
                    parser->isRelocatableSymbolIn(toks[start].value, scopePrefix))
                    o.sym = toks[start].value;
            }
            // skip to the operand's comma ("n, sp" includes one)
            int depth = 0;
            while (!isEnd(idx)) {
                auto t = toks[idx].type;
                if (t == AssemblerTokenType::OPEN_PAREN) depth++;
                else if (t == AssemblerTokenType::CLOSE_PAREN) depth--;
                else if (t == AssemblerTokenType::COMMA && depth == 0) {
                    if (idx + 1 < (int)toks.size() && (toks[idx + 1].value == "sp" || toks[idx + 1].value == "SP")) { idx += 2; continue; }
                    break;
                }
                idx++;
            }
        }
        if (!isEnd(idx) && toks[idx].type == AssemblerTokenType::COMMA) idx++;
        return o;
    };
    std::string m = isFill ? "fill" : "move";
    Opnd src, dst, len, val;
    if (isFill) { dst = parseOperand(); len = parseOperand(); val = parseOperand(); }
    else { src = parseOperand(); dst = parseOperand(); len = parseOperand(); }
    if (dst.kind == Opnd::NONE || (isFill && len.kind == Opnd::NONE) || (!isFill && src.kind == Opnd::NONE))
        throw std::runtime_error(isFill ? "fill: expected dest, len[, value]" : "move: expected src, dest[, len]");
    if (len.kind == Opnd::FRAME || len.kind == Opnd::PTR) throw std::runtime_error(m + ": the length must be a value or a register pair");
    // Defaults: fill with A; move .xy bytes
    if (isFill && val.kind == Opnd::NONE) { val.kind = Opnd::REG; val.reg = "A"; }
    if (!isFill && len.kind == Opnd::NONE) { len.kind = Opnd::REG; len.reg = "XY"; }
    // fill.sp / move.sp: the #operand (or else the destination) is a frame offset
    if (forceStack) {
        Opnd* f = (!isFill && src.kind == Opnd::VALUE && src.hash) ? &src : (dst.kind == Opnd::VALUE ? &dst : nullptr);
        if (f) { f->kind = Opnd::FRAME; f->sym.clear(); }
    }

    // Register operands: save A X Y Z first (the list is built through A)
    uint8_t zs = e.scratchZP();
    bool regs = false;
    for (const Opnd* o : {&src, &dst, &len, &val}) if (o->kind == Opnd::REG) regs = true;
    if (regs) { e.sta_zp(zs); e.stx_zp(zs + 1); e.sty_zp(zs + 2); e.stz_zp(zs + 3); }
    auto regByte = [&](const std::string& reg, int i) {
        // byte i (0 = low) of a register operand
        if (i >= (int)reg.size()) { e.lda_imm(0); return; }
        char r = reg[i];
        e.lda_zp(zs + (r == 'A' ? 0 : r == 'X' ? 1 : r == 'Y' ? 2 : 3));
    };
    auto checkReg = [&](const Opnd& o, size_t maxLen) {
        static const std::set<std::string> ok = {"A", "X", "Y", "Z", "AX", "AY", "AZ", "XY", "XZ", "YZ",
                                                 "AXY", "AXZ", "AYZ", "AXYZ"};
        if (o.kind == Opnd::REG && (!ok.count(o.reg) || o.reg.size() > maxLen))
            throw std::runtime_error(m + ": register operand '." + o.reg + "' is not supported here");
    };
    // (a 3-4 register address is 28-bit: bytes 2 and 3 give the bank and
    // megabyte; a longer length register only uses its low 16 bits)
    checkReg(src, 4); checkReg(dst, 4); checkReg(len, 4); checkReg(val, 1);
    for (const Opnd* o : {&src, &dst})
        if (o->kind == Opnd::VALUE && o->value > 0x0FFFFFFF)
            throw std::runtime_error(m + ": address beyond the 28-bit (256MB) DMA range");
    // Above 1MB the job needs the enhanced form (megabyte option bytes)
    auto farAddr = [&](const Opnd& o) {
        return (o.kind == Opnd::VALUE && o.value > 0xFFFFF) || (o.kind == Opnd::REG && o.reg.size() >= 3);
    };
    bool enhanced = farAddr(src) || farAddr(dst);

    // Push an address operand as bank, hi, lo
    auto pushAddr = [&](const Opnd& o) {
        if (o.kind == Opnd::VALUE) {
            e.lda_imm((o.value >> 16) & 0x0F); e.pha();
            if (!o.sym.empty()) e.recordSymbolRelocHi(o.sym, o.value & 0xFF);
            e.lda_imm((o.value >> 8) & 0xFF); e.pha();
            if (!o.sym.empty()) e.recordSymbolRelocLo(o.sym, (o.value >> 8) & 0xFF);
            e.lda_imm(o.value & 0xFF); e.pha();
        } else if (o.kind == Opnd::PTR) {
            e.lda_imm(0); e.pha();
            e.lda_zp((uint8_t)(o.value + 1)); e.pha();
            e.lda_zp((uint8_t)o.value); e.pha();
        } else if (o.kind == Opnd::REG) {
            if (o.reg.size() >= 3) { regByte(o.reg, 2); e.and_imm(0x0F); } else e.lda_imm(0);
            e.pha();
            regByte(o.reg, 1); e.pha();
            regByte(o.reg, 0); e.pha();
        } else { // frame slot: FP + n
            uint8_t fp = e.hasFramePointer() ? e.framePointerZP() : 0xFD;  // (as lda_stack)
            uint8_t t = e.scratchZP3();
            e.lda_imm(0); e.pha();
            e.lda_zp(fp); e.clc(); e.adc_imm(o.value & 0xFF); e.sta_zp(t);
            e.lda_zp(fp + 1); e.adc_imm((o.value >> 8) & 0xFF); e.pha();
            e.lda_zp(t); e.pha();
        }
    };

    // The list, last byte first: modulo (2), command MSB, dest, src, count, command
    e.lda_imm(0); e.pha(); e.pha(); e.pha();
    pushAddr(dst);
    if (isFill) {
        // the fill value is the low byte of the source address
        e.lda_imm(0); e.pha(); e.pha();
        if (val.kind == Opnd::REG) regByte(val.reg, 0);
        else e.lda_imm(val.kind == Opnd::NONE ? 0 : (val.value & 0xFF));
        e.pha();
    } else {
        pushAddr(src);
    }
    if (len.kind == Opnd::REG) { regByte(len.reg, 1); e.pha(); regByte(len.reg, 0); e.pha(); }
    else { e.lda_imm((len.value >> 8) & 0xFF); e.pha(); e.lda_imm(len.value & 0xFF); e.pha(); }
    e.lda_imm(isFill ? 0x03 : 0x00); e.pha();

    // Enhanced job: option bytes in front of the list -- $0B (F018B list),
    // $80 source MB, $81 destination MB, $00 end
    int optBytes = 0;
    auto pushMB = [&](const Opnd& o) {
        if (o.kind == Opnd::VALUE) e.lda_imm((o.value >> 20) & 0xFF);
        else if (o.kind == Opnd::REG && o.reg.size() >= 3) {
            // (byte 2 >> 4) | (byte 3 << 4)
            uint8_t t = e.scratchZP3();
            regByte(o.reg, 2); e.lsr_a(); e.lsr_a(); e.lsr_a(); e.lsr_a(); e.sta_zp(t);
            if (o.reg.size() >= 4) { regByte(o.reg, 3); e.asl_a(); e.asl_a(); e.asl_a(); e.asl_a(); e.ora_zp(t); }
            else e.lda_zp(t);
        } else e.lda_imm(0);
        e.pha();
    };
    if (enhanced) {
        e.lda_imm(0x00); e.pha();
        pushMB(dst); e.lda_imm(0x81); e.pha();
        optBytes = 3;
        if (!isFill) { pushMB(src); e.lda_imm(0x80); e.pha(); optBytes += 2; }
        e.lda_imm(0x0B); e.pha();
        optBytes += 1;
    }

    // List at SP+1 (16 bits: the stack may be on any page) in Y:X; $D700
    // (or the enhanced trigger $D705) last. The registers are written with
    // interrupts held off (php / sei ... plp): an interrupt handler starting
    // a DMA job of its own in between would leave its list address
    e.tsx(); e.tsy();
    e.txa(); e.clc(); e.adc_imm(1); e.tax();
    e.tya(); e.adc_imm(0); e.tay();
    e.emitByte(0x08);   // php
    e.emitByte(0x78);   // sei
    e.lda_imm(0); e.sta_addr(m65::DMA_ADDR_BANK);
    if (enhanced) e.sta_addr(m65::DMA_ADDR_MB);
    e.sty_addr(m65::DMA_ADDR_MSB);
    e.stx_addr(enhanced ? m65::DMA_ETRIG : m65::DMA_ADDR_LSB_TRIG);
    e.emitByte(0x28);   // plp
    for (int i = 0; i < 12 + optBytes; i++) e.pla();
    e.machineState().invalidateAll();
}

void AssemblerSimulatedOps::emitFillCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix, bool forceStack) {
    emitDmaCode(parser, e, true, tokenIndex, scopePrefix, forceStack);
}

void AssemblerSimulatedOps::emitMoveCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix, bool forceStack) {
    emitDmaCode(parser, e, false, tokenIndex, scopePrefix, forceStack);
}

// ldw.f / stw.f / inc.f / dec.f — 28-bit flat access ([bp],z: EOM + (bp),z).
// The operand is either [bp] (through the 32-bit pointer at bp..bp+3) or a
// flat address (put in the scratch pointer __zp_scratch..+3). Z is changed.
//   ldw.f: AX = word        (Z = 0 after)
//   stw.f: word = AX        (A, X kept; Z = 1 after)
//   inc.f / dec.f: byte +/- 1 (A = new value, Z = 0 after)
void AssemblerSimulatedOps::emitFlatMemoryCode(AssemblerParser* parser, M65Emitter& e, const std::string& mnemonic, int tokenIndex, const std::string& scopePrefix) {
    std::string m = mnemonic; std::transform(m.begin(), m.end(), m.begin(), ::tolower);
    uint8_t bp;
    bool viaPtr = tokenIndex < (int)parser->tokens.size() && parser->tokens[tokenIndex].type == AssemblerTokenType::OPEN_BRACKET;
    if (viaPtr) {
        uint32_t addr = parser->evaluateExpressionAt(tokenIndex + 1, scopePrefix);
        if (addr > 0xFF) throw std::runtime_error(m + ": [bp] needs a base-page address");
        bp = (uint8_t)addr;
    } else {
        uint32_t addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
        if (addr > 0x0FFFFFFF) throw std::runtime_error(m + ": address beyond 28 bits");
        bp = e.scratchZP();
        if (m == "stw.f") e.pha();
        for (int i = 0; i < 4; i++) { e.lda_imm((uint8_t)(addr >> (8 * i))); e.sta_zp(bp + i); }
        if (m == "stw.f") e.pla();
    }
    auto flat = [&](const char* op) { e.eom(); e.emitInstruction(op, AddressingMode::BASE_PAGE_INDIRECT_Z, bp, true); };
    if (m == "ldw.f") {
        e.ldz_imm(1); flat("lda"); e.tax();
        e.ldz_imm(0); flat("lda");
    } else if (m == "stw.f") {
        e.ldz_imm(0); flat("sta");
        e.pha(); e.txa(); e.ldz_imm(1); flat("sta"); e.pla();
    } else if (m == "inc.f" || m == "dec.f") {
        e.ldz_imm(0); flat("lda");
        if (m == "inc.f") e.inc_a(); else e.dec_a();
        flat("sta");
    }
    e.machineState().invalidateAll();
}

void AssemblerSimulatedOps::emitPHWStackCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    auto fa = parser->resolveFrameAccess(tokenIndex, scopePrefix);
    if (fa.isFrame) {
        // Push 16-bit frame-relative value: hi byte first, then lo
        uint16_t totalOff = fa.fpOff + fa.yOff;
        e.lda_stack(totalOff + 1); e.pha();
        e.lda_stack(totalOff); e.pha();
    } else {
        uint32_t offset = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
        e.lda_stack(offset + 1); e.pha();
        e.lda_stack(offset); e.pha();
    }
}

void AssemblerSimulatedOps::emitASWCode(AssemblerParser* parser, M65Emitter& e, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AX") {
        e.asl_a(); e.pha(); e.txa(); e.rol_a(); e.tax(); e.pla();
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(dest, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } } }
        e.asw_abs(addr);
    }
}

void AssemblerSimulatedOps::emitROWCode(AssemblerParser* parser, M65Emitter& e, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AX") {
        e.pha(); e.txa(); e.ror_a(); e.tax(); e.pla(); e.ror_a();
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(dest, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } } }
        e.row_abs(addr);
    }
}

void AssemblerSimulatedOps::emitLSL16Code(AssemblerParser* parser, M65Emitter& e, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AX") {
        e.asl_a(); e.pha(); e.txa(); e.rol_a(); e.tax(); e.pla();
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(dest, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } } }
        e.asl_addr(addr); e.rol_addr(addr + 1);
    }
}

void AssemblerSimulatedOps::emitLSR16Code(AssemblerParser* parser, M65Emitter& e, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AX") {
        e.pha(); e.txa(); e.lsr_a(); e.tax(); e.pla(); e.ror_a();
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(dest, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } } }
        e.lsr_addr(addr + 1); e.ror_addr(addr);
    }
}

void AssemblerSimulatedOps::emitROL16Code(AssemblerParser* parser, M65Emitter& e, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AX") {
        e.rol_a(); e.pha(); e.txa(); e.rol_a(); e.tax(); e.pla();
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(dest, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } } }
        e.rol_addr(addr); e.rol_addr(addr + 1);
    }
}

void AssemblerSimulatedOps::emitROR16Code(AssemblerParser* parser, M65Emitter& e, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AX") {
        e.pha(); e.txa(); e.ror_a(); e.tax(); e.pla(); e.ror_a();
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(dest, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } } }
        e.ror_addr(addr + 1); e.ror_addr(addr);
    }
}

void AssemblerSimulatedOps::emitASR16Code(AssemblerParser* parser, M65Emitter& e, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AX") {
        e.pha(); e.txa(); e.cmp_imm(0x80); e.ror_a(); e.tax(); e.pla(); e.ror_a();
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(dest, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } } }
        e.lda_addr(addr + 1); e.cmp_imm(0x80); e.ror_addr(addr + 1); e.ror_addr(addr);
    }
}

// X = A's sign extension ($00 or $FF), A kept, N / Z from A (as before:
// a negative A leaves X = $FF, N set, Z clear): ldx #0, ora #0, bpl +1,
// dex (7 bytes; the stack's pha / pla version was 10)
void AssemblerSimulatedOps::emitSXT8Code(AssemblerParser*, M65Emitter& e, int, const std::string&) {
    e.ldx_imm(0); e.ora_imm(0); auto br = e.emitBranchPlaceholder(0x10); e.dex(); e.patchBranchTarget(br);
}

static std::vector<std::string> getRegistersFromMnemonic(std::string reg) {
    std::transform(reg.begin(), reg.end(), reg.begin(), ::toupper);
    if (!reg.empty() && reg[0] == '.') reg = reg.substr(1);
    
    if (reg == "A") return {"A"};
    if (reg == "X") return {"X"};
    if (reg == "Y") return {"Y"};
    if (reg == "Z") return {"Z"};
    if (reg == "AX") return {"A", "X"};
    if (reg == "AY") return {"A", "Y"};
    if (reg == "AZ") return {"A", "Z"};
    if (reg == "XY") return {"X", "Y"};
    if (reg == "XZ") return {"X", "Z"};
    if (reg == "YZ") return {"Y", "Z"};
    if (reg == "AXY") return {"A", "X", "Y"};
    if (reg == "AXZ") return {"A", "X", "Z"};
    if (reg == "AYZ") return {"A", "Y", "Z"};
    if (reg == "XYZ") return {"X", "Y", "Z"};
    if (reg == "AXYZ" || reg == "Q") return {"A", "X", "Y", "Z"};
    return {};
}

void AssemblerSimulatedOps::emitPushPopCode(AssemblerParser*, M65Emitter& e, bool isPush, const std::string& reg, int, const std::string&) {
    std::vector<std::string> regs = getRegistersFromMnemonic(reg);
    if (isPush) {
        // Push in reverse order so low byte (A) ends up at lower address (little-endian)
        for (int i = (int)regs.size() - 1; i >= 0; --i) {
            const auto& r = regs[i];
            if (r == "A") e.pha();
            else if (r == "X") e.phx();
            else if (r == "Y") e.phy();
            else if (r == "Z") e.phz();
        }
    } else {
        // Pop in forward order (inverse of reversed push)
        for (const auto& r : regs) {
            if (r == "A") e.pla();
            else if (r == "X") e.plx();
            else if (r == "Y") e.ply();
            else if (r == "Z") e.plz();
        }
    }
}

int AssemblerSimulatedOps::getPushPopSize(AssemblerParser*, bool, const std::string& reg, int, const std::string&) {
    return (int)getRegistersFromMnemonic(reg).size();
}

uint32_t AssemblerSimulatedOps::resolveAbsAddr(AssemblerParser* parser, int tokenIndex, const std::string& scopePrefix) {
    std::string srcName = parser->tokens[tokenIndex].value;
    Symbol* sym = parser->resolveSymbol(srcName, scopePrefix);
    if (sym) return sym->value;
    try { return parseNumericLiteral(srcName); } catch(...) { return 0; }
}

// Emit signed 16-bit multiply/divide/mod.
// op: 0=mul, 1=div, 2=mod
// Left in .AX, right from tokenIndex (constant or memory address).
// Hardware (VHDL): mul/div share inputs $D770/$D774. mul→$D778 (combinational), div→$D76C (integer quotient).
// Result sign is kept in Y (mul/div/mod.s16 are declared to clobber Y).
void AssemblerSimulatedOps::emitSignedMathOp(AssemblerParser* parser, M65Emitter& e, int op,
                             const std::string& /*dest*/, int tokenIndex, const std::string& scopePrefix) {
    int idx = tokenIndex;
    bool isImmediate = (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH);
    if (isImmediate) idx++;
    auto srcAst = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!srcAst) return;

    // VHDL: mul and div share input registers $D770/$D774
    uint16_t leftBase  = m65::MULT_ARG1;
    uint16_t rightBase = m65::MULT_ARG2;

    bool srcIsConst = isImmediate && srcAst->isConstant(parser);

    // --- Step 1: Save sign of left operand and compute abs(left) ---
    // Must preserve AX intact for neg_16, so save A before using it.
    e.pha();                              // save original A (byte 0)
    e.txa();                              // A = X = byte 1 (sign byte)
    e.tay();                              // Y = left sign byte (N still reflects it)
    auto brPos = e.emitBranchPlaceholder(0x10); // BPL: left is positive
    e.pla();                              // restore A for neg_16
    e.neg_16();                           // AX = abs(left)
    auto brDone = e.emitBranchPlaceholder(0x80); // BRA: skip positive-path pla
    e.patchBranchTarget(brPos);
    e.pla();                              // restore A (positive case)
    e.patchBranchTarget(brDone);

    // --- Step 2: Store abs(left) in hardware regs ---
    e.sta_addr(leftBase);
    e.stx_addr(leftBase + 1);
    if (op != 0) {
        // The divider uses all 32 bits of both inputs; clear the high bytes
        e.lda_imm(0);
        e.sta_addr(leftBase + 2);  e.sta_addr(leftBase + 3);
        e.sta_addr(rightBase + 2); e.sta_addr(rightBase + 3);
    }

    // --- Step 3: Compute result sign (XOR of operand signs for mul/div) ---
    if (op != 2 && !srcIsConst) {
        uint32_t srcAddr = resolveAbsAddr(parser, tokenIndex, scopePrefix);
        std::string srcRel = relOf(parser, parser->tokens[tokenIndex].value, scopePrefix);
        e.tya();
        e.relocNext(srcRel).eor_addr(srcAddr + 1);      // XOR with right high byte
        e.tay();                      // Y = left_sign ^ right_sign
    } else if (op != 2 && srcIsConst) {
        int32_t val = (int32_t)(int16_t)srcAst->getValue(parser);
        if (val < 0) {
            e.tya();
            e.eor_imm(0x80);
            e.tay();
        }
    }

    // --- Step 4: Store abs(right) in hardware regs ---
    if (srcIsConst) {
        int32_t val = (int32_t)(int16_t)srcAst->getValue(parser);
        if (val < 0) val = -val;
        e.lda_imm(val & 0xFF);        e.sta_addr(rightBase);
        e.lda_imm((val >> 8) & 0xFF); e.sta_addr(rightBase + 1);
    } else {
        uint32_t srcAddr = resolveAbsAddr(parser, tokenIndex, scopePrefix);
        std::string srcRel = relOf(parser, parser->tokens[tokenIndex].value, scopePrefix);
        // Load source low/high into hw regs
        e.relocNext(srcRel).lda_addr(srcAddr);       e.sta_addr(rightBase);       // 3+3=6
        e.relocNext(srcRel).lda_addr(srcAddr + 1);   e.sta_addr(rightBase + 1);   // 3+3=6
        // If source negative, negate the stored 16-bit value in hw regs
        // Check sign: lda_abs already loaded high byte and set N flag
        // Negation block: lda(3)+eor(2)+sec(1)+adc(2)+sta(3)+lda(3)+eor(2)+adc(2)+sta(3) = 21 bytes
        auto br1784 = e.emitBranchPlaceholder(0x10);              // BPL: skip negation
        e.lda_addr(rightBase);     e.eor_imm(0xFF); e.clc(); e.adc_imm(1); e.sta_addr(rightBase);      // 11
        e.lda_addr(rightBase + 1); e.eor_imm(0xFF);            e.adc_imm(0); e.sta_addr(rightBase + 1); // 10
        e.patchBranchTarget(br1784);
    }

    // --- Step 5: Wait for hardware (div/mod only) ---
    if (op != 0) {
        e.bit_addr(m65::MATH_BUSY_STATUS); e.bmi(-5);  // DIVBUSY is bit 7 → N
    }

    // --- Step 6: Read result ---
    if (op == 0) {
        e.lda_addr(m65::MULT_RES); e.ldx_addr(m65::MULT_RES + 1);
    } else if (op == 1) {
        e.lda_addr(m65::DIV_RES); e.ldx_addr(m65::DIV_RES + 1);
    } else {
        // Remainder = dividend - quotient * divisor (no hardware remainder register)
        // Quotient is at DIV_RES. Write it to MULT_ARG1, divisor still in MULT_ARG2.
        // Product = quotient * divisor at MULT_RES (combinational, instant).
        // Save dividend first (it's in MULT_ARG1, will be overwritten).
        e.lda_addr(m65::MULT_ARG1);     e.pha();  // save dividend lo
        e.lda_addr(m65::MULT_ARG1 + 1); e.pha();  // save dividend hi
        // Write quotient to MULT_ARG1
        e.lda_addr(m65::DIV_RES);     e.sta_addr(m65::MULT_ARG1);
        e.lda_addr(m65::DIV_RES + 1); e.sta_addr(m65::MULT_ARG1 + 1);
        e.lda_imm(0); e.sta_addr(m65::MULT_ARG1 + 2); e.sta_addr(m65::MULT_ARG1 + 3);
        // Product = quotient * divisor (combinational)
        // Remainder = dividend - product, the low byte first (its borrow
        // goes into the high byte, #794); Y (the sign) is kept
        e.pla(); e.tax();                         // X = dividend hi
        e.pla();                                  // A = dividend lo
        e.sec();
        e.sbc_addr(m65::MULT_RES); e.pha();       // remainder lo
        e.txa();
        e.sbc_addr(m65::MULT_RES + 1); e.tax();   // X = remainder hi
        e.pla();                                  // A = remainder lo
    }

    // --- Step 7: Sign correction ---
    // If Y bit 7 set, negate .AX
    e.cpy_imm(0x80);
    auto brPosResult = e.emitBranchPlaceholder(0x90); // BCC: Y < $80, result positive
    e.neg_16();
    e.patchBranchTarget(brPosResult);
}

// emitSignedMathOp32 — 32-bit signed mul/div/mod via abs→unsigned hw→sign fixup
// op: 0=mul, 1=div, 2=mod
// Assumes .AXYZ holds left operand; src2 from operand token.
void AssemblerSimulatedOps::emitSignedMathOp32(AssemblerParser* parser, M65Emitter& e, int op,
                             const std::string& /*dest*/, int tokenIndex, const std::string& scopePrefix) {
    int idx = tokenIndex;
    bool isImmediate = (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH);
    if (isImmediate) idx++;
    auto srcAst = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!srcAst) return;

    // Sign byte lives in scratch ZP+4; the mod path below uses ZP+0..+3
    const uint8_t SIGN = e.scratchZP() + 4;
    // VHDL: mul and div share input registers $D770/$D774
    uint16_t leftBase  = m65::MULT_ARG1;
    uint16_t rightBase = m65::MULT_ARG2;
    bool srcIsConst = isImmediate && srcAst->isConstant(parser);

    // --- Step 1: Save sign of left operand and compute abs(left) ---
    // Must preserve AXYZ intact for neg_32, so save A before using it.
    e.pha();                              // save original A (byte 0)
    e.tza();                              // A = Z = byte 3 (sign byte)
    e.sta_zp(SIGN);                     // SIGN = left sign byte
    auto brPos = e.emitBranchPlaceholder(0x10); // BPL: left is positive, skip neg
    e.pla();                              // restore A for neg_32
    e.neg_32();                           // AXYZ = abs(left)
    auto brDone = e.emitBranchPlaceholder(0x80); // BRA: skip positive-path pla
    e.patchBranchTarget(brPos);
    e.pla();                              // restore A (positive case)
    e.patchBranchTarget(brDone);

    // --- Step 2: Store abs(left) in hardware regs ---
    e.sta_addr(leftBase);
    e.stx_addr(leftBase + 1);
    e.sty_addr(leftBase + 2);
    e.stz_addr(leftBase + 3);

    // --- Step 3: Compute result sign (XOR of operand signs for mul/div) ---
    if (op != 2 && !srcIsConst) {
        uint32_t srcAddr = resolveAbsAddr(parser, tokenIndex, scopePrefix);
        std::string srcRel = relOf(parser, parser->tokens[tokenIndex].value, scopePrefix);
        e.relocNext(srcRel).lda_addr(srcAddr + 3);          // right high byte (byte 3)
        e.eor_zp(SIGN);                 // XOR signs
        e.sta_zp(SIGN);                 // SIGN = left_sign ^ right_sign
    } else if (op != 2 && srcIsConst) {
        int64_t val = (int64_t)(int32_t)srcAst->getValue(parser);
        if (val < 0) {
            e.lda_zp(SIGN);
            e.eor_imm(0x80);
            e.sta_zp(SIGN);
        }
    }

    // --- Step 4: Store abs(right) in hardware regs ---
    int64_t divisorAbs = -1;                  // |right| when constant (quadLoadQuotient)
    if (srcIsConst) {
        int64_t val = (int64_t)(int32_t)srcAst->getValue(parser);
        if (val < 0) val = -val;
        divisorAbs = (uint32_t)val;
        for (int i = 0; i < 4; ++i) {
            e.lda_imm((val >> (i * 8)) & 0xFF);
            e.sta_addr(rightBase + i);
        }
    } else {
        uint32_t srcAddr = resolveAbsAddr(parser, tokenIndex, scopePrefix);
        std::string srcRel = relOf(parser, parser->tokens[tokenIndex].value, scopePrefix);
        for (int i = 0; i < 4; ++i) {
            e.relocNext(srcRel).lda_addr(srcAddr + i);
            e.sta_addr(rightBase + i);
        }
        // If source negative, negate the stored 32-bit value in hw regs
        // Last lda loaded byte 3 (sign byte) — N flag is set if negative
        auto br2 = e.emitBranchPlaceholder(0x10); // BPL: skip negation
        e.lda_addr(rightBase);     e.eor_imm(0xFF); e.sec(); e.adc_imm(0); e.sta_addr(rightBase);
        e.lda_addr(rightBase + 1); e.eor_imm(0xFF); e.adc_imm(0); e.sta_addr(rightBase + 1);
        e.lda_addr(rightBase + 2); e.eor_imm(0xFF); e.adc_imm(0); e.sta_addr(rightBase + 2);
        e.lda_addr(rightBase + 3); e.eor_imm(0xFF); e.adc_imm(0); e.sta_addr(rightBase + 3);
        e.patchBranchTarget(br2);
    }

    // --- Step 5: Wait for hardware (div/mod only) ---
    if (op != 0) {
        e.bit_addr(m65::MATH_BUSY_STATUS); e.bmi(-5);  // DIVBUSY is bit 7 → N
    }

    // --- Step 6: Read result into .AXYZ ---
    if (op == 0) {
        e.ldz_addr(m65::MULT_RES + 3);
        e.ldy_addr(m65::MULT_RES + 2);
        e.ldx_addr(m65::MULT_RES + 1);
        e.lda_addr(m65::MULT_RES);
    } else if (op == 1) {
        quadLoadQuotient(e, divisorAbs, parser->div1Fix);
    } else {
        // Remainder = dividend - quotient * divisor (no hardware remainder register)
        // Save dividend to ZP scratch (4 bytes: scratchZP_ .. scratchZP_+3)
        uint8_t zps = e.scratchZP();
        for (int i = 0; i < 4; i++) {
            e.lda_addr(m65::MULT_ARG1 + i);
            e.sta_zp(zps + i);
        }
        // Write quotient to MULT_ARG1
        quadLoadQuotient(e, divisorAbs, parser->div1Fix);
        quadStoreAbs(e, m65::MULT_ARG1);
        // Product = quotient * divisor at MULT_RES (combinational, instant)
        // Remainder = dividend - product (32-bit subtraction)
        e.lda_zp(zps);     e.sec(); e.sbc_addr(m65::MULT_RES);     e.pha();
        e.lda_zp(zps + 1); e.sbc_addr(m65::MULT_RES + 1); e.tax();
        e.lda_zp(zps + 2); e.sbc_addr(m65::MULT_RES + 2); e.tay();
        e.lda_zp(zps + 3); e.sbc_addr(m65::MULT_RES + 3); e.taz();
        e.pla(); // restore byte 0 to A — result in AXYZ
    }

    // --- Step 7: Sign correction ---
    // If SIGN bit 7 set, negate .AXYZ
    e.pha();
    e.lda_zp(SIGN);
    auto br3 = e.emitBranchPlaceholder(0x10); // BPL: skip sign correction
    e.pla();
    e.neg_32();
    auto br4 = e.emitBranchPlaceholder(0x80); // BRA: skip positive-path pla
    e.patchBranchTarget(br3);
    e.pla();
    e.patchBranchTarget(br4);
}

// mul.s16 .ax, src — Signed 16-bit multiply
void AssemblerSimulatedOps::emitMulS16Code(AssemblerParser* parser, M65Emitter& e, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    emitSignedMathOp(parser, e, 0, dest, tokenIndex, scopePrefix);
}

// div.s16 .ax, src — Signed 16-bit divide
void AssemblerSimulatedOps::emitDivS16Code(AssemblerParser* parser, M65Emitter& e, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    emitSignedMathOp(parser, e, 1, dest, tokenIndex, scopePrefix);
}

// mod.16 .ax, src — Unsigned 16-bit modulo (div then read remainder)
// mod.s16 .ax, src — Signed 16-bit modulo
void AssemblerSimulatedOps::emitMod16Code(AssemblerParser* parser, M65Emitter& e, bool isSigned, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    if (isSigned) {
        emitSignedMathOp(parser, e, 2, dest, tokenIndex, scopePrefix);
    } else {
        // Unsigned mod: div.16, then remainder = dividend - quotient * divisor.
        // div.16 leaves the dividend in MULT_ARG1 and the divisor in MULT_ARG2.
        emitDivCode(parser, e, 16, dest, tokenIndex, scopePrefix);
        uint8_t zps = e.scratchZP();
        e.lda_addr(m65::MULT_ARG1);     e.sta_zp(zps);      // dividend
        e.lda_addr(m65::MULT_ARG1 + 1); e.sta_zp(zps + 1);
        e.lda_addr(m65::DIV_RES);     e.sta_addr(m65::MULT_ARG1);
        e.lda_addr(m65::DIV_RES + 1); e.sta_addr(m65::MULT_ARG1 + 1);
        e.lda_imm(0); e.sta_addr(m65::MULT_ARG1 + 2); e.sta_addr(m65::MULT_ARG1 + 3);
        // Product = quotient * divisor (combinational); low byte first
        e.lda_zp(zps);     e.sec(); e.sbc_addr(m65::MULT_RES); e.pha();
        e.lda_zp(zps + 1); e.sbc_addr(m65::MULT_RES + 1); e.tax();
        e.pla();
    }
}

// --- Frame-pointer pseudo-ops ---
// All use ($FP,SP),Y addressing where _fp is the SP-relative offset to the frame base

// lda.fp varOffset — Load 8-bit value from frame-relative offset into A
void AssemblerSimulatedOps::emitLDA_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    Symbol* fpSym = parser->resolveFrameVar(scopePrefix);
    uint8_t fpOff = fpSym ? (uint8_t)fpSym->value : 0;
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    e.lda_frame(fpOff, yOff);
}

// sta.fp varOffset — Store 8-bit value from A to frame-relative offset
void AssemblerSimulatedOps::emitSTA_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    Symbol* fpSym = parser->resolveFrameVar(scopePrefix);
    uint8_t fpOff = fpSym ? (uint8_t)fpSym->value : 0;
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    e.sta_frame(fpOff, yOff);
}

// ldx.fp varOffset — Load 8-bit value from frame into X
void AssemblerSimulatedOps::emitLDX_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    Symbol* fpSym = parser->resolveFrameVar(scopePrefix);
    uint8_t fpOff = fpSym ? (uint8_t)fpSym->value : 0;
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    e.lda_frame(fpOff, yOff);  // Load into A
    e.tax();                    // Transfer A to X
}

// stx.fp varOffset — Store 8-bit value from X to frame-relative offset
void AssemblerSimulatedOps::emitSTX_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    Symbol* fpSym = parser->resolveFrameVar(scopePrefix);
    uint8_t fpOff = fpSym ? (uint8_t)fpSym->value : 0;
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    e.txa();                    // Transfer X to A
    e.sta_frame(fpOff, yOff);   // Store from A
}

// ldy.fp varOffset — Load 8-bit value from frame into Y
void AssemblerSimulatedOps::emitLDY_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    Symbol* fpSym = parser->resolveFrameVar(scopePrefix);
    uint8_t fpOff = fpSym ? (uint8_t)fpSym->value : 0;
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    e.lda_frame(fpOff, yOff);  // Load into A
    e.tay();                    // Transfer A to Y
}

// sty.fp varOffset — Store 8-bit value from Y to frame-relative offset
void AssemblerSimulatedOps::emitSTY_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    Symbol* fpSym = parser->resolveFrameVar(scopePrefix);
    uint8_t fpOff = fpSym ? (uint8_t)fpSym->value : 0;
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    e.tya();                    // Transfer Y to A
    e.sta_frame(fpOff, yOff);   // Store from A
}

// ldz.fp varOffset — Load 8-bit value from frame into Z
void AssemblerSimulatedOps::emitLDZ_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    Symbol* fpSym = parser->resolveFrameVar(scopePrefix);
    uint8_t fpOff = fpSym ? (uint8_t)fpSym->value : 0;
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    e.lda_frame(fpOff, yOff);  // Load into A
    e.taz();                    // Transfer A to Z
}

// stz.fp varOffset — Store 8-bit value from Z to frame-relative offset
void AssemblerSimulatedOps::emitSTZ_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    Symbol* fpSym = parser->resolveFrameVar(scopePrefix);
    uint8_t fpOff = fpSym ? (uint8_t)fpSym->value : 0;
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    e.tza();                    // Transfer Z to A
    e.sta_frame(fpOff, yOff);   // Store from A
}

// ldax.fp varOffset — Load 16-bit value from frame into AX (lo in A, hi in X)
void AssemblerSimulatedOps::emitLDAX_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    if (e.hasFramePointer()) {
        e.lda_stack(yOff + 1);
        e.sta_scratch();
        e.lda_stack(yOff);
        e.ldx_scratch();
    } else {
        // Fallback: use frame pointer indirect addressing (cc45 always uses $FD/$FE)
        // Load hi byte first, save to scratch, then load lo byte
        e.lda_stack(yOff + 1);      // A = hi byte (uses frame pointer indirect)
        e.sta_scratch();             // save hi byte
        e.lda_stack(yOff);           // A = lo byte (uses frame pointer indirect)
        e.ldx_scratch();             // X = hi byte
    }
}

// lday.fp varOffset — Load 16-bit value from frame into AY (lo in A, hi in Y)
// Use when Z must be preserved (e.g., loop counter).
void AssemblerSimulatedOps::emitLDAY_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    e.ldy_stack(yOff + 1);           // Y = hi byte
    e.lda_stack(yOff);               // A = lo byte
}

// stay.fp varOffset — Store AY (lo=A, hi=Y) to frame-relative offset
// Use when Z must be preserved (e.g., loop counter).
void AssemblerSimulatedOps::emitSTAY_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    e.sta_stack(yOff);               // Frame-relative: LDY #yOff; STA ($FD),Y (lo byte)
    e.sty_stack(yOff + 1);           // Frame-relative: STY offset+1 via scratch (hi byte)
}

// ldaz.fp varOffset — Load 16-bit value from frame into AZ (lo in A, hi in Z)
// Preferred over ldax.fp: leaves X free for TSX, no scratch needed.
void AssemblerSimulatedOps::emitLDAZ_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    e.ldz_stack(yOff + 1);           // Z = hi byte
    e.lda_stack(yOff);               // A = lo byte
}

// stax.fp varOffset — Store AX (16-bit) to frame-relative offset
// Transfers X→Z internally for IRQ-safe frame access (no ZP scratch).
// For constant values, prefer staz.fp which avoids the transfer entirely.
void AssemblerSimulatedOps::emitSTAX_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    // Move X (hi byte) to Z via A, preserving A on stack
    e.pha(); e.txa(); e.taz(); e.pla();
    e.sta_stack(yOff);               // Frame-relative: LDY #yOff; STA ($FD),Y (lo byte)
    e.stz_stack(yOff + 1);           // Frame-relative: LDY #yOff+1; STZ ($FD),Y (hi byte)
}

// staz.fp varOffset — Store AZ (lo=A, hi=Z) to frame-relative offset
// Preferred over stax.fp: no ZP scratch needed, IRQ-safe.
void AssemblerSimulatedOps::emitSTAZ_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    e.sta_stack(yOff);               // Frame-relative: LDY #yOff; STA ($FD),Y (lo byte)
    e.stz_stack(yOff + 1);           // Frame-relative: LDY #yOff+1; STZ ($FD),Y (hi byte)
}

// ldaxyz.fp varOffset — Load 32-bit value from frame into A,X,Y,Z
void AssemblerSimulatedOps::emitLDAXYZ_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);

    // Y indexes the frame, so byte 2 goes through the stack. No ZP scratch
    // is used: the generated code keeps operands in __zp_scratch2/3
    e.lda_stack(yOff + 3); e.taz();
    e.lda_stack(yOff + 1); e.tax();
    e.lda_stack(yOff + 2); e.pha();
    e.lda_stack(yOff);     // byte 0 in A
    e.ply();
}

// staxyz.fp varOffset — Store 32-bit value from A,X,Y,Z to frame
void AssemblerSimulatedOps::emitSTAXYZ_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    uint16_t yOff = (uint16_t)parser->evaluateExpressionAt(tokenIndex, scopePrefix);

    // Y indexes the frame, so byte 2 goes through the stack (no ZP scratch)
    e.phy();
    e.sta_stack(yOff);
    e.txa(); e.sta_stack(yOff + 1);
    e.tza(); e.sta_stack(yOff + 3);
    e.pla(); e.sta_stack(yOff + 2);
}

// leax.fp varOffset — Load effective address of frame variable into AX
// leax.fp varOffset — Load frame-relative address into AX
// Computes AX = FP + varOffset using the current frame pointer.
void AssemblerSimulatedOps::emitLEAX_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    uint16_t yOff = parser->evaluateExpressionAt(tokenIndex, scopePrefix);
    emitSpBaseAddrCalc16(parser, e, yOff);
}

// move.fp dest, src, len — copy len bytes between frame slots, through the
// frame pointer as lda.fp / sta.fp (A and Y changed), one byte at a time:
// upwards, or downwards when the destination overlaps above the source.
// (It built a DMA job from an 8-bit TSX and was never emitted: its bytes
// were zeros, #635.)
void AssemblerSimulatedOps::emitMOVE_FPCode(AssemblerParser* parser, M65Emitter& e, int tokenIndex, const std::string& scopePrefix) {
    int idx = tokenIndex;
    if (idx < 0 || idx >= (int)parser->tokens.size()) throw std::runtime_error("move.fp needs dest, src, len");

    Symbol* fpSym = parser->resolveFrameVar(scopePrefix);
    uint8_t fpOff = fpSym ? (uint8_t)fpSym->value : 0;
    auto operand = [&](const char* what) -> uint32_t {
        if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) idx++;
        auto ast = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
        if (!ast) throw std::runtime_error(std::string("move.fp: ") + what + " expected (move.fp dest, src, len)");
        return ast->getValue(parser);
    };
    auto comma = [&]() {
        if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::COMMA) { idx++; return; }
        throw std::runtime_error("move.fp takes three operands: dest, src, len");
    };
    uint32_t destOff = operand("the destination offset"); comma();
    uint32_t srcOff = operand("the source offset"); comma();
    uint32_t len = operand("the length");
    if (len > 256) throw std::runtime_error("move.fp: a length of at most 256 bytes (" + std::to_string(len) + " given)");
    bool down = destOff > srcOff && destOff < srcOff + len;
    for (uint32_t i = 0; i < len; i++) {
        uint32_t k = down ? len - 1 - i : i;
        e.lda_frame(fpOff, (uint16_t)(srcOff + k));
        e.sta_frame(fpOff, (uint16_t)(destOff + k));
    }
}

// ============================================================================
// Bitfield pseudo-ops
// ============================================================================

// bfext #bitoff, #width — extract bitfield from A (8-bit) or AX (16-bit)
// A (or AX) already contains the storage unit. Result in A with upper bits zeroed.
void AssemblerSimulatedOps::emitBFExtCode(AssemblerParser* parser, M65Emitter& e, int unitWidth, int tokenIndex, const std::string& scopePrefix) {
    // unitWidth: 8, 16, or 32 (byte count of storage unit)
    // Parse: #bitoff, #width
    auto parseImm = [&](int& idx) -> uint32_t {
        if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) idx++;
        auto ast = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
        if (!ast) throw std::runtime_error("Expected immediate value in bitfield op");
        return ast->getValue(parser);
    };
    auto skipComma = [&](int& idx) {
        if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::COMMA) idx++;
    };
    int idx = tokenIndex;
    uint32_t bitOff = parseImm(idx);
    skipComma(idx);
    uint32_t bitWidth = parseImm(idx);

    if (unitWidth == 32) {
        // AXYZ contains 32-bit storage unit (A=byte0, X=byte1, Y=byte2, Z=byte3)
        // Save all 4 bytes to scratch ZP area, shift right by bitOff, mask
        uint8_t s0 = e.scratchZP();      // byte 0
        uint8_t s1 = e.scratchZP() + 1;  // byte 1
        uint8_t s2 = e.scratchZP() + 2;  // byte 2 (scratch2)
        uint8_t s3 = e.scratchZP() + 3;  // byte 3 (scratch2+1)
        e.sta_zp(s0);
        e.stx_zp(s1);
        e.sty_zp(s2);
        e.stz_zp(s3);
        for (uint32_t i = 0; i < bitOff; i++) {
            e.emitInstruction("lsr", AddressingMode::BASE_PAGE, s3, true);
            e.emitInstruction("ror", AddressingMode::BASE_PAGE, s2, true);
            e.emitInstruction("ror", AddressingMode::BASE_PAGE, s1, true);
            e.emitInstruction("ror", AddressingMode::BASE_PAGE, s0, true);
        }
        // All four bytes of the field (a field may be wider than 16 bits)
        uint32_t mask = (bitWidth >= 32) ? 0xFFFFFFFF : ((1u << bitWidth) - 1);
        e.lda_zp(s3); e.and_imm((mask >> 24) & 0xFF); e.taz();
        e.lda_zp(s2); e.and_imm((mask >> 16) & 0xFF); e.tay();
        e.lda_zp(s1); e.and_imm((mask >> 8) & 0xFF); e.tax();
        e.lda_zp(s0); e.and_imm(mask & 0xFF);
    } else if (unitWidth == 16) {
        // AX contains 16-bit storage unit (A=lo, X=hi)
        e.stx_scratch();
        for (uint32_t i = 0; i < bitOff; i++) {
            e.emitInstruction("lsr", AddressingMode::BASE_PAGE, e.scratchZP(), true);
            e.ror_a();
        }
        uint16_t mask = (uint16_t)((1u << bitWidth) - 1);
        e.and_imm(mask & 0xFF);
        if (bitWidth > 8) {
            e.pha();
            e.lda_scratch();
            e.and_imm((mask >> 8) & 0xFF);
            e.tax();
            e.pla();
        } else {
            e.ldx_imm(0);
        }
    } else {
        // A contains 8-bit storage unit
        for (uint32_t i = 0; i < bitOff; i++) {
            e.lsr_a();
        }
        uint8_t mask = (uint8_t)((1u << bitWidth) - 1);
        e.and_imm(mask);
        e.ldx_imm(0);
    }
}

// bfins[.sp/.ind] addr, #bitoff, #width
// A contains new value to insert. Performs RMW on the storage unit.
// mode: 0=absolute, 1=stack-relative, 2=indirect (ZP pointer)
// Optimizations:
//   - Single bit on ZP/abs: use SMBn/RMBn when value is constant 0 or 1
//   - Multiple aligned bits on ZP: use multiple SMBn/RMBn when value is constant
//   - Multi-bit on abs/ZP: use TRB+TSB
void AssemblerSimulatedOps::emitBFInsCode(AssemblerParser* parser, M65Emitter& e, int unitWidth, int mode, int tokenIndex, const std::string& scopePrefix) {
    bool is16 = (unitWidth >= 16); // 16 and 32-bit both use the 16-bit RMW path for now
    auto parseImm = [&](int& idx) -> uint32_t {
        if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) idx++;
        auto ast = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
        if (!ast) throw std::runtime_error("Expected immediate value in bitfield op");
        return ast->getValue(parser);
    };
    auto skipComma = [&](int& idx) {
        if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::COMMA) idx++;
    };
    int idx = tokenIndex;

    // Parse address operand
    auto addrAst = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!addrAst) throw std::runtime_error("Expected address in bfins");
    uint32_t addr = addrAst->getValue(parser);
    // an address in a relocatable segment: absolute, with a relocation
    std::string addrRel = mode == 0 ? relOf(parser, parser->tokens[tokenIndex].value, scopePrefix) : std::string();
    bool addrIsZP = (addr < 0x100 && mode != 1 && addrRel.empty()); // ZP addressable (not stack-relative)

    skipComma(idx);
    uint32_t bitOff = parseImm(idx);
    skipComma(idx);
    uint32_t bitWidth = parseImm(idx);

    uint8_t mask8 = (uint8_t)((1u << bitWidth) - 1);
    uint16_t mask16 = (uint16_t)((1u << bitWidth) - 1);
    uint8_t shiftedMask8 = (uint8_t)(mask8 << bitOff);
    uint16_t shiftedMask16 = (uint16_t)(mask16 << bitOff);

    if (is16) {
        // 2- or 4-byte storage unit; the new value is in A/X (Y/Z). It is
        // masked to the field width and shifted into place in the scratch
        // bytes, then only the bytes the field touches are read-modify-
        // written. The whole updated unit is left in A/X (Y/Z), since the
        // compiler stores the result back to the same unit.
        int nb = unitWidth >= 32 ? 4 : 2;
        uint32_t fmask = bitWidth >= 32 ? 0xFFFFFFFFu : ((1u << bitWidth) - 1);
        uint32_t smask = bitOff >= 32 ? 0 : (fmask << bitOff);
        uint8_t z0 = e.scratchZP();  // value bytes at z0 .. z0+nb-1
        e.sta_zp(z0);
        e.stx_zp(z0 + 1);
        if (nb == 4) { e.sty_zp(z0 + 2); e.stz_zp(z0 + 3); }
        for (int i = 0; i < nb; i++) {
            uint8_t m = (uint8_t)(fmask >> (8 * i));
            if (m == 0xFF) continue;
            e.lda_zp(z0 + i); e.and_imm(m); e.sta_zp(z0 + i);
        }
        // Shift into position: whole bytes, then single bits
        uint32_t sh = bitOff;
        while (sh >= 8) {
            for (int i = nb - 1; i > 0; i--) { e.lda_zp(z0 + i - 1); e.sta_zp(z0 + i); }
            e.lda_imm(0); e.sta_zp(z0);
            sh -= 8;
        }
        for (uint32_t k = 0; k < sh; k++) {
            e.emitInstruction("asl", AddressingMode::BASE_PAGE, z0, true);
            for (int i = 1; i < nb; i++) e.emitInstruction("rol", AddressingMode::BASE_PAGE, z0 + i, true);
        }
        auto loadMem = [&](int i) {
            if (mode == 1) e.lda_stack(addr + i);
            else if (mode == 2) { e.ldy_imm(i); e.emitInstruction("lda", AddressingMode::BASE_PAGE_INDIRECT_Y, addr, true); }
            else if (addrIsZP) e.emitInstruction("lda", AddressingMode::BASE_PAGE, addr + i, true);
            else e.relocNext(addrRel).lda_addr(addr + i);
        };
        auto storeMem = [&](int i) {
            if (mode == 1) e.sta_stack(addr + i);
            else if (mode == 2) { e.ldy_imm(i); e.emitInstruction("sta", AddressingMode::BASE_PAGE_INDIRECT_Y, addr, true); }
            else if (addrIsZP) e.emitInstruction("sta", AddressingMode::BASE_PAGE, addr + i, true);
            else e.relocNext(addrRel).sta_addr(addr + i);
        };
        for (int i = 0; i < nb; i++) {
            uint8_t m = (uint8_t)(smask >> (8 * i));
            if (m == 0) continue;
            if (m == 0xFF) { e.lda_zp(z0 + i); storeMem(i); continue; }
            loadMem(i); e.and_imm((uint8_t)~m); e.ora_zp(z0 + i); storeMem(i);
        }
        // Result: the updated unit
        if (nb == 4) {
            loadMem(3); e.taz();
            loadMem(2); e.sta_zp(z0 + 2);
            loadMem(1); e.sta_zp(z0 + 1);
            loadMem(0); e.ldy_zp(z0 + 2); e.ldx_zp(z0 + 1);
        } else {
            loadMem(1); e.sta_zp(z0 + 1);
            loadMem(0); e.ldx_zp(z0 + 1);
        }
        return;
    }

    // 8-bit storage unit. A contains new value (low byte only).
    // Check for constant-foldable optimizations via SMB/RMB
    // The new value to insert is in A. We check if it was loaded from a known constant
    // by examining the preceding instruction context — but since we can't peek backwards,
    // we always attempt the general path and let the assembler itself check.
    //
    // However, for single-bit fields we can use SMB/RMB unconditionally based on the value:
    // The compiler will emit `lda #0` or `lda #1` before bfins for single-bit constant stores.
    // We check the token *before* the address to see if the value was immediate.
    //
    // Optimization strategy for ZP/absolute targets:
    // 1. Single bit, constant value: SMBn/RMBn (ZP only) — 2 bytes, 1 instruction
    // 2. Multi-bit, constant value: multiple SMBn/RMBn (ZP only, ≤ bitWidth instructions)
    // 3. Multi-bit, abs/ZP: TRB + TSB — atomic RMW
    // 4. Stack-relative/indirect: general shift/mask/ORA

    if (mode == 0 && addrIsZP) {
        // ZP target: can potentially use SMBn/RMBn
        // A has new value. Save it, then do the insert.
        // For general case with TRB/TSB on ZP:
        e.and_imm(mask8);            // mask new value to width
        for (uint32_t i = 0; i < bitOff; i++) e.asl_a(); // shift into position
        e.sta_scratch();             // save prepared value

        // Clear field bits with TRB
        e.lda_imm(shiftedMask8);
        e.emitInstruction("trb", AddressingMode::BASE_PAGE, addr, true);

        // Set new bits with TSB
        e.lda_scratch();
        e.emitInstruction("tsb", AddressingMode::BASE_PAGE, addr, true);

        // Load final result from memory into A
        e.emitInstruction("lda", AddressingMode::BASE_PAGE, addr, true);
    } else if (mode == 0) {
        // Absolute (non-ZP) target: use TRB/TSB with absolute mode
        e.and_imm(mask8);
        for (uint32_t i = 0; i < bitOff; i++) e.asl_a();
        e.sta_scratch();

        e.lda_imm(shiftedMask8);
        if (!addrRel.empty()) e.recordSymbolReloc(addrRel);
        e.emitInstruction("trb", AddressingMode::ABSOLUTE, addr, true);

        e.lda_scratch();
        if (!addrRel.empty()) e.recordSymbolReloc(addrRel);
        e.emitInstruction("tsb", AddressingMode::ABSOLUTE, addr, true);

        // Load final result from memory into A
        e.relocNext(addrRel).lda_addr(addr);
    } else if (mode == 1) {
        // Stack-relative: general shift/mask/ORA
        e.and_imm(mask8);
        for (uint32_t i = 0; i < bitOff; i++) e.asl_a();
        e.sta_scratch();             // prepared new value

        e.lda_stack(addr);           // load old storage byte
        e.and_imm(~shiftedMask8 & 0xFF); // clear field bits
        e.ora_zp(e.scratchZP());             // OR in new bits
        e.sta_stack(addr);           // store back
        e.lda_stack(addr);           // load result back into A
    } else {
        // Indirect via ZP pointer
        e.and_imm(mask8);
        for (uint32_t i = 0; i < bitOff; i++) e.asl_a();
        e.sta_scratch();

        e.ldy_imm(0);
        e.emitInstruction("lda", AddressingMode::BASE_PAGE_INDIRECT_Y, addr, true);
        e.and_imm(~shiftedMask8 & 0xFF);
        e.ora_zp(e.scratchZP());
        e.emitInstruction("sta", AddressingMode::BASE_PAGE_INDIRECT_Y, addr, true);
        e.ldy_imm(0);
        e.emitInstruction("lda", AddressingMode::BASE_PAGE_INDIRECT_Y, addr, true);
    }
}

// ========================================================================
// 32-bit simulated operations
// Convention: .AXYZ register quad — A=byte0(lo), X=byte1, Y=byte2, Z=byte3(hi)
// Memory: addr+0..addr+3 (little-endian)
// ========================================================================

// SXT.16 — Sign-extend 16-bit AX to 32-bit AXYZ
void AssemblerSimulatedOps::emitSXT16Code(AssemblerParser*, M65Emitter& e, int, const std::string&) {
    // A=lo, X=hi already set. Sign-extend X into Y,Z.
    e.pha();             // save A
    e.txa();             // A = high byte of 16-bit value
    e.cmp_imm(0x80);     // test sign bit → carry set if negative
    e.lda_imm(0);
    auto br2231 = e.emitBranchPlaceholder(0x90); // BCC: skip sign fill
    e.lda_imm(0xFF);     // A = sign extension byte
    e.patchBranchTarget(br2231);
    e.tay();             // Y = sign
    e.taz();             // Z = sign
    e.pla();             // restore A (lo byte)
}

// ADD.32 / SUB.32 — 32-bit addition/subtraction
void AssemblerSimulatedOps::emitAddSub32Code(AssemblerParser* parser, M65Emitter& e, bool isAdd,
    const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    int idx = tokenIndex;
    bool isImmediate = (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) ||
                       (idx > 0 && parser->tokens[idx - 1].type == AssemblerTokenType::HASH);
    if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) idx++;
    auto srcAst = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!srcAst) return;
    std::string DEST = dest;
    if (!DEST.empty() && DEST[0] != '.' && DEST[0] != '$' && !isdigit(DEST[0]) && DEST[0] != '#') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);

    if (DEST == ".AXYZ" || DEST == ".Q" || DEST == "") {
        if (isAdd) e.clc(); else e.sec();
        if (isImmediate && srcAst->isConstant(parser)) {
            uint32_t val = srcAst->getValue(parser);
            // byte 0 (A)
            if (isAdd) e.adc_imm(val & 0xFF); else e.sbc_imm(val & 0xFF);
            e.pha();
            // byte 1 (X)
            e.txa();
            if (isAdd) e.adc_imm((val >> 8) & 0xFF); else e.sbc_imm((val >> 8) & 0xFF);
            e.tax();
            // byte 2 (Y)
            e.tya();
            if (isAdd) e.adc_imm((val >> 16) & 0xFF); else e.sbc_imm((val >> 16) & 0xFF);
            e.tay();
            // byte 3 (Z)
            e.tza();
            if (isAdd) e.adc_imm((val >> 24) & 0xFF); else e.sbc_imm((val >> 24) & 0xFF);
            e.taz();
            e.pla();
        } else {
            uint32_t addr = 0;
            try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
            catch(...) {
                std::string src = parser->tokens[tokenIndex].value;
                if (parser->tokens[tokenIndex].type == AssemblerTokenType::REGISTER) src = "." + src;
                Symbol* sym = parser->resolveSymbol(src, scopePrefix);
                if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(src); } catch(...) { addr = 0; } }
            }
            if (isAdd) e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).adc_addr(addr); else e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).sbc_addr(addr);
            e.pha(); e.txa();
            if (isAdd) e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).adc_addr(addr + 1); else e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).sbc_addr(addr + 1);
            e.tax(); e.tya();
            if (isAdd) e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).adc_addr(addr + 2); else e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).sbc_addr(addr + 2);
            e.tay(); e.tza();
            if (isAdd) e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).adc_addr(addr + 3); else e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).sbc_addr(addr + 3);
            e.taz(); e.pla();
        }
    } else {
        // Memory destination
        Symbol* sym = parser->resolveSymbol(dest, scopePrefix);
        uint32_t dAddr = 0; if (sym) dAddr = sym->value; else { try { dAddr = parseNumericLiteral(dest); } catch(...) { dAddr = 0; } }
        if (isAdd) e.clc(); else e.sec();
        if (isImmediate && srcAst->isConstant(parser)) {
            uint32_t val = srcAst->getValue(parser);
            e.relocNext(relOf(parser, dest, scopePrefix)).lda_addr(dAddr);   if (isAdd) e.adc_imm(val & 0xFF);         else e.sbc_imm(val & 0xFF);         e.relocNext(relOf(parser, dest, scopePrefix)).sta_addr(dAddr);
            e.relocNext(relOf(parser, dest, scopePrefix)).lda_addr(dAddr+1); if (isAdd) e.adc_imm((val >> 8) & 0xFF);  else e.sbc_imm((val >> 8) & 0xFF);  e.relocNext(relOf(parser, dest, scopePrefix)).sta_addr(dAddr+1);
            e.relocNext(relOf(parser, dest, scopePrefix)).lda_addr(dAddr+2); if (isAdd) e.adc_imm((val >> 16) & 0xFF); else e.sbc_imm((val >> 16) & 0xFF); e.relocNext(relOf(parser, dest, scopePrefix)).sta_addr(dAddr+2);
            e.relocNext(relOf(parser, dest, scopePrefix)).lda_addr(dAddr+3); if (isAdd) e.adc_imm((val >> 24) & 0xFF); else e.sbc_imm((val >> 24) & 0xFF); e.relocNext(relOf(parser, dest, scopePrefix)).sta_addr(dAddr+3);
        } else {
            uint32_t sAddr = 0;
            try { sAddr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
            catch(...) {
                std::string src = parser->tokens[tokenIndex].value;
                if (parser->tokens[tokenIndex].type == AssemblerTokenType::REGISTER) src = "." + src;
                Symbol* symS = parser->resolveSymbol(src, scopePrefix);
                if (symS) sAddr = symS->value; else { try { sAddr = parseNumericLiteral(src); } catch(...) { sAddr = 0; } }
            }
            e.relocNext(relOf(parser, dest, scopePrefix)).lda_addr(dAddr);   if (isAdd) e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).adc_addr(sAddr);   else e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).sbc_addr(sAddr);   e.relocNext(relOf(parser, dest, scopePrefix)).sta_addr(dAddr);
            e.relocNext(relOf(parser, dest, scopePrefix)).lda_addr(dAddr+1); if (isAdd) e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).adc_addr(sAddr+1); else e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).sbc_addr(sAddr+1); e.relocNext(relOf(parser, dest, scopePrefix)).sta_addr(dAddr+1);
            e.relocNext(relOf(parser, dest, scopePrefix)).lda_addr(dAddr+2); if (isAdd) e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).adc_addr(sAddr+2); else e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).sbc_addr(sAddr+2); e.relocNext(relOf(parser, dest, scopePrefix)).sta_addr(dAddr+2);
            e.relocNext(relOf(parser, dest, scopePrefix)).lda_addr(dAddr+3); if (isAdd) e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).adc_addr(sAddr+3); else e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).sbc_addr(sAddr+3); e.relocNext(relOf(parser, dest, scopePrefix)).sta_addr(dAddr+3);
        }
    }
}

// AND.32 / ORA.32 / EOR.32 — 32-bit bitwise operations (AXYZ only)
void AssemblerSimulatedOps::emitBitwise32Code(AssemblerParser* parser, M65Emitter& e,
    const std::string& mnemonic, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    int idx = tokenIndex;
    bool isImmediate = (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) ||
                       (idx > 0 && parser->tokens[idx - 1].type == AssemblerTokenType::HASH);
    if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) idx++;
    auto srcAst = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!srcAst) return;
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    std::string M = mnemonic; std::transform(M.begin(), M.end(), M.begin(), ::toupper);

    auto doOp = [&](auto immFn, auto absFn) {
        if (DEST == ".AXYZ" || DEST == ".Q") {
            if (isImmediate && srcAst->isConstant(parser)) {
                (void)immFn;
                bitwiseImm(e, (M == "AND" || M == "AND.32") ? '&' : (M == "ORA" || M == "ORA.32") ? '|' : '^',
                           srcAst->getValue(parser), 4);
            } else {
                std::string src = parser->tokens[tokenIndex].value;
                if (parser->tokens[tokenIndex].type == AssemblerTokenType::REGISTER) src = "." + src;
                Symbol* sym = parser->resolveSymbol(src, scopePrefix);
                uint32_t addr = 0; if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(src); } catch(...) { addr = 0; } }
                e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)); absFn(addr);
                e.pha(); e.txa(); e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)); absFn(addr + 1); e.tax();
                e.tya(); e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)); absFn(addr + 2); e.tay();
                e.tza(); e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)); absFn(addr + 3); e.taz(); e.pla();
            }
        } else throw std::runtime_error("Simulated bitwise 32-bit only supports .AXYZ destination");
    };

    if (M == "AND" || M == "AND.32") doOp([&](uint8_t v){ e.and_imm(v); }, [&](uint16_t a){ e.and_addr(a); });
    else if (M == "ORA" || M == "ORA.32") doOp([&](uint8_t v){ e.ora_imm(v); }, [&](uint16_t a){ e.ora_addr(a); });
    else if (M == "EOR" || M == "EOR.32") doOp([&](uint8_t v){ e.eor_imm(v); }, [&](uint16_t a){ e.eor_addr(a); });
}

// CMP.32 — 32-bit unsigned comparison (.AXYZ vs immediate or memory)
// Compare byte0(A), if NE→done; else byte1(X), ...; else byte3(Z).
// Uses deferred branch patching via emitBranchPlaceholder/patchBranchTarget.
void AssemblerSimulatedOps::emitCMP32Code(AssemblerParser* parser, M65Emitter& e,
    const std::string& src1, int tokenIndex, const std::string& scopePrefix) {
    int idx = tokenIndex;
    bool isImmediate = (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) ||
                       (idx > 0 && parser->tokens[idx - 1].type == AssemblerTokenType::HASH);
    if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) idx++;
    auto src2Ast = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!src2Ast) return;
    std::string SRC1 = src1; if (!SRC1.empty() && SRC1[0] != '.') SRC1 = "." + SRC1;
    std::transform(SRC1.begin(), SRC1.end(), SRC1.begin(), ::toupper);
    if (SRC1 == ".AXYZ" || SRC1 == ".Q") {
        // Compare high-to-low: Z (byte 3), Y (byte 2), X (byte 1), A (byte 0)
        // Early exit on inequality — the flags from the first unequal byte determine the result
        // Save A (byte 0) to scratch since TZA/TYA/TXA will clobber it
        size_t br0, br1, br2;
        uint8_t zpScratch = e.getZP(0); // __zp_scratch ($08)
        if (isImmediate && src2Ast->isConstant(parser)) {
            uint32_t val = src2Ast->getValue(parser);
            e.sta_zp(zpScratch);
            e.tza(); e.cmp_imm((val >> 24) & 0xFF);
            br0 = e.emitBranchPlaceholder(0xD0); // BNE
            e.tya(); e.cmp_imm((val >> 16) & 0xFF);
            br1 = e.emitBranchPlaceholder(0xD0); // BNE
            e.txa(); e.cmp_imm((val >> 8) & 0xFF);
            br2 = e.emitBranchPlaceholder(0xD0); // BNE
            e.lda_zp(zpScratch); e.cmp_imm(val & 0xFF);
        } else {
            uint32_t addr = 0;
            try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
            catch(...) {
                std::string src = parser->tokens[tokenIndex].value;
                if (parser->tokens[tokenIndex].type == AssemblerTokenType::REGISTER) src = "." + src;
                Symbol* sym = parser->resolveSymbol(src, scopePrefix);
                if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(src); } catch(...) { addr = 0; } }
            }
            // CPQ: C and Z as the byte compares from the top would leave
            // them (N from bit 31 of the difference), A-Z kept
            e.quadPrefix();
            e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).cmp_addr(addr);
            return;
        }
        e.patchBranchTarget(br0);
        e.patchBranchTarget(br1);
        e.patchBranchTarget(br2);
    } else throw std::runtime_error("Simulated CMP.32 only supports .AXYZ as first operand");
}

// CMP.S32 — 32-bit signed comparison
// Compare bytes 0-2 unsigned, then byte 3 with sign-flip (EOR #$80).
void AssemblerSimulatedOps::emitCMP_S32Code(AssemblerParser* parser, M65Emitter& e,
    const std::string& src1, int tokenIndex, const std::string& scopePrefix) {
    int idx = tokenIndex;
    bool isImmediate = (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) ||
                       (idx > 0 && parser->tokens[idx - 1].type == AssemblerTokenType::HASH);
    if (idx < (int)parser->tokens.size() && parser->tokens[idx].type == AssemblerTokenType::HASH) idx++;
    auto src2Ast = parseExprAST(parser->tokens, idx, parser->symbolTable, scopePrefix);
    if (!src2Ast) return;
    std::string SRC1 = src1; if (!SRC1.empty() && SRC1[0] != '.') SRC1 = "." + SRC1;
    std::transform(SRC1.begin(), SRC1.end(), SRC1.begin(), ::toupper);
    if (SRC1 == ".AXYZ" || SRC1 == ".Q") {
        // Signed compare high-to-low: Z^$80 (byte 3, sign-flipped), Y (byte 2), X (byte 1), A (byte 0)
        // Save A (byte 0) to scratch since TZA/TYA/TXA will clobber it
        size_t br0, br1, br2;
        uint8_t zpScratch = e.getZP(0); // __zp_scratch ($08)
        e.sta_zp(zpScratch);
        if (isImmediate && src2Ast->isConstant(parser)) {
            uint32_t val = src2Ast->getValue(parser);
            e.tza(); e.eor_imm(0x80); e.cmp_imm(((val >> 24) & 0xFF) ^ 0x80);
            br0 = e.emitBranchPlaceholder(0xD0); // BNE
            e.tya(); e.cmp_imm((val >> 16) & 0xFF);
            br1 = e.emitBranchPlaceholder(0xD0); // BNE
            e.txa(); e.cmp_imm((val >> 8) & 0xFF);
            br2 = e.emitBranchPlaceholder(0xD0); // BNE
            e.lda_zp(zpScratch); e.cmp_imm(val & 0xFF);
        } else {
            uint32_t addr = 0;
            try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
            catch(...) {
                std::string src = parser->tokens[tokenIndex].value;
                if (parser->tokens[tokenIndex].type == AssemblerTokenType::REGISTER) src = "." + src;
                Symbol* sym = parser->resolveSymbol(src, scopePrefix);
                if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(src); } catch(...) { addr = 0; } }
            }
            e.sta_zp(zpScratch + 1); // save A to scratch+1 (scratch used by sign-flip below)
            // Top bytes biased (^$80); compare AXYZ's against the operand's so C = (AXYZ >= operand)
            e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).lda_addr(addr + 3); e.eor_imm(0x80); e.sta_scratch();
            e.tza(); e.eor_imm(0x80); e.cmp_scratch();
            br0 = e.emitBranchPlaceholder(0xD0); // BNE
            e.tya(); e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).cmp_addr(addr + 2);
            br1 = e.emitBranchPlaceholder(0xD0); // BNE
            e.txa(); e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).cmp_addr(addr + 1);
            br2 = e.emitBranchPlaceholder(0xD0); // BNE
            e.lda_zp(zpScratch + 1); e.relocNext(relOf(parser, parser->tokens[tokenIndex].value, scopePrefix)).cmp_addr(addr);
        }
        e.patchBranchTarget(br0);
        e.patchBranchTarget(br1);
        e.patchBranchTarget(br2);
    } else throw std::runtime_error("Simulated CMP.S32 only supports .AXYZ as first operand");
}

// NEG.32 / NOT.32 — 32-bit negation/complement
void AssemblerSimulatedOps::emitNegNot32Code(AssemblerParser* parser, M65Emitter& e, bool isNeg,
    const std::string& operand, int tokenIndex, const std::string& scopePrefix) {
    std::string OP = operand; if (!OP.empty() && OP[0] != '.') OP = "." + OP;
    std::transform(OP.begin(), OP.end(), OP.begin(), ::toupper);
    if (OP == ".AXYZ" || OP == ".Q" || OP == "") {
        // NOT: invert all 4 bytes
        e.eor_imm(0xFF);
        e.pha(); e.txa(); e.eor_imm(0xFF); e.tax();
        e.tya(); e.eor_imm(0xFF); e.tay();
        e.tza(); e.eor_imm(0xFF); e.taz(); e.pla();
        if (isNeg) {
            // NEG = NOT + 1: add 1 to the result
            e.clc(); e.adc_imm(1);
            e.pha(); e.txa(); e.adc_imm(0); e.tax();
            e.tya(); e.adc_imm(0); e.tay();
            e.tza(); e.adc_imm(0); e.taz(); e.pla();
        }
    } else {
        // Memory operand
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(operand, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(operand); } catch(...) { addr = 0; } } }
        if (isNeg) {
            e.lda_addr(addr);   e.eor_imm(0xFF); e.clc(); e.adc_imm(1); e.sta_addr(addr);
            e.lda_addr(addr+1); e.eor_imm(0xFF); e.adc_imm(0); e.sta_addr(addr+1);
            e.lda_addr(addr+2); e.eor_imm(0xFF); e.adc_imm(0); e.sta_addr(addr+2);
            e.lda_addr(addr+3); e.eor_imm(0xFF); e.adc_imm(0); e.sta_addr(addr+3);
        } else {
            e.lda_addr(addr);   e.eor_imm(0xFF); e.sta_addr(addr);
            e.lda_addr(addr+1); e.eor_imm(0xFF); e.sta_addr(addr+1);
            e.lda_addr(addr+2); e.eor_imm(0xFF); e.sta_addr(addr+2);
            e.lda_addr(addr+3); e.eor_imm(0xFF); e.sta_addr(addr+3);
        }
    }
}

// ABS.32 — 32-bit absolute value
// Uses deferred branch patching for the BPL skip.
void AssemblerSimulatedOps::emitABS32Code(AssemblerParser* parser, M65Emitter& e,
    const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AXYZ" || DEST == ".Q" || DEST == "") {
        // Test sign bit of Z (byte 3)
        e.pha(); e.tza();
        size_t brSkip = e.emitBranchPlaceholder(0x10); // BPL → skip negation
        e.pla();
        // Negate AXYZ: NOT all + add 1
        e.eor_imm(0xFF); e.clc(); e.adc_imm(1);
        e.pha(); e.txa(); e.eor_imm(0xFF); e.adc_imm(0); e.tax();
        e.tya(); e.eor_imm(0xFF); e.adc_imm(0); e.tay();
        e.tza(); e.eor_imm(0xFF); e.adc_imm(0); e.taz(); e.pla();
        size_t brDone = e.emitBranchPlaceholder(0x80); // BRA → skip the positive-path PLA
        e.patchBranchTarget(brSkip);
        e.pla(); // positive path: restore A unchanged
        e.patchBranchTarget(brDone);
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(dest, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } } }
        e.lda_addr(addr + 3);
        size_t brSkip = e.emitBranchPlaceholder(0x10); // BPL → skip
        e.lda_addr(addr);   e.eor_imm(0xFF); e.clc(); e.adc_imm(1); e.sta_addr(addr);
        e.lda_addr(addr+1); e.eor_imm(0xFF); e.adc_imm(0); e.sta_addr(addr+1);
        e.lda_addr(addr+2); e.eor_imm(0xFF); e.adc_imm(0); e.sta_addr(addr+2);
        e.lda_addr(addr+3); e.eor_imm(0xFF); e.adc_imm(0); e.sta_addr(addr+3);
        e.patchBranchTarget(brSkip);
    }
}

// LSL.32 — 32-bit logical shift left (one bit)
void AssemblerSimulatedOps::emitLSL32Code(AssemblerParser* parser, M65Emitter& e,
    const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AXYZ" || DEST == ".Q") {
        e.quadPrefix(); e.asl_a();     // ASLQ
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(dest, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } } }
        e.quadPrefix(); e.asl_addr(addr);     // ASLQ addr
    }
}

// LSR.32 — 32-bit logical shift right (one bit)
void AssemblerSimulatedOps::emitLSR32Code(AssemblerParser* parser, M65Emitter& e,
    const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AXYZ" || DEST == ".Q") {
        e.quadPrefix(); e.lsr_a();     // LSRQ
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(dest, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } } }
        e.quadPrefix(); e.lsr_addr(addr);     // LSRQ addr
    }
}

// ROL.32 — 32-bit rotate left (through carry)
void AssemblerSimulatedOps::emitROL32Code(AssemblerParser* parser, M65Emitter& e,
    const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AXYZ" || DEST == ".Q") {
        e.quadPrefix(); e.rol_a();     // ROLQ
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(dest, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } } }
        e.quadPrefix(); e.rol_addr(addr);     // ROLQ addr
    }
}

// ROR.32 — 32-bit rotate right (through carry)
void AssemblerSimulatedOps::emitROR32Code(AssemblerParser* parser, M65Emitter& e,
    const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AXYZ" || DEST == ".Q") {
        e.quadPrefix(); e.ror_a();     // RORQ
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(dest, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } } }
        e.quadPrefix(); e.ror_addr(addr);     // RORQ addr
    }
}

// ASR.32 — 32-bit arithmetic shift right (preserves sign)
void AssemblerSimulatedOps::emitASR32Code(AssemblerParser* parser, M65Emitter& e,
    const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    std::string DEST = dest; if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST == ".AXYZ" || DEST == ".Q") {
        e.quadPrefix(); e.emitInstruction("asr", AddressingMode::ACCUMULATOR, 0, false);     // ASRQ
    } else {
        uint32_t addr = 0;
        try { addr = parser->evaluateExpressionAt(tokenIndex, scopePrefix); }
        catch(...) { Symbol* sym = parser->resolveSymbol(dest, scopePrefix); if (sym) addr = sym->value; else { try { addr = parseNumericLiteral(dest); } catch(...) { addr = 0; } } }
        e.lda_addr(addr + 3); e.cmp_imm(0x80);
        e.ror_addr(addr + 3); e.ror_addr(addr + 2); e.ror_addr(addr + 1); e.ror_addr(addr);
    }
}

// ============================================================================
// Unified dispatch wrappers
// Each adapts the (parser, emitter, stmt) signature to existing emitXxxCode.
// ============================================================================

using Stmt = AssemblerParser::Statement;

void AssemblerSimulatedOps::dispatch_Expr(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitExpressionCode(p, e, s->exprTarget, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_Mul(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    if (M65Emitter::lower6502)   // (--target=c64: no multiplier or divider; not silently the MEGA65's $D770)
        throw std::runtime_error("'" + s->instr.mnemonic + "': the 6502 has no hardware multiplier or divider (--target=c64): "
                                 "call __mul16 / __mul32 / __divu16 ... (lib/c64/divmod.s45) instead");
    if (s->mulArg2Set) {   // (A:X to the first argument, the product back: 12 bytes)
        e.sta_addr(m65::MULT_ARG1);
        e.stx_addr(m65::MULT_ARG1 + 1);
        e.ldx_addr(m65::MULT_RES + 1);
        e.lda_addr(m65::MULT_RES);
        return;
    }
    emitMulCode(p, e, s->mulWidth, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_Div(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    if (M65Emitter::lower6502)   // (--target=c64: no multiplier or divider; not silently the MEGA65's $D770)
        throw std::runtime_error("'" + s->instr.mnemonic + "': the 6502 has no hardware multiplier or divider (--target=c64): "
                                 "call __mul16 / __mul32 / __divu16 ... (lib/c64/divmod.s45) instead");
    emitDivCode(p, e, s->mulWidth, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_StackIncDec(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitStackIncDecCode(p, e, s->type == Stmt::STACK_INC, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_StackIncDec8(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitStackIncDec8Code(p, e, s->type == Stmt::STACK_INC8, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_AddSub16(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    //printf("DEBUG dispatch_AddSub16: operand='%s', exprTokenIndex=%d\n", s->instr.operand.c_str(), s->exprTokenIndex);
    //fflush(stdout);
    bool isAdd = (s->type == Stmt::ADD16 || s->type == Stmt::ADDS16);
    emitAddSub16Code(p, e, isAdd, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_Bitwise16(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitBitwise16Code(p, e, s->instr.mnemonic, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_CMP16(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitCMP16Code(p, e, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_CMP_S16(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitCMP_S16Code(p, e, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDW(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDWCode(p, e, s->instr.operand, s->exprTokenIndex, s->scopePrefix,
                s->instr.mnemonic == "ldw.sp");
}
void AssemblerSimulatedOps::dispatch_STW(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTWCode(p, e, s->instr.operand, s->exprTokenIndex, s->scopePrefix,
                s->instr.mnemonic == "stw.sp");
}
void AssemblerSimulatedOps::dispatch_Fill(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitFillCode(p, e, s->instr.operandTokenIndex, s->scopePrefix,
                 s->instr.mnemonic == "fill.sp");
}
void AssemblerSimulatedOps::dispatch_Copy(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitMoveCode(p, e, s->instr.operandTokenIndex, s->scopePrefix,
                 s->instr.mnemonic == "move.sp");
}
void AssemblerSimulatedOps::dispatch_Swap(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSwapCode(p, e, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_NegNot16(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    bool isNeg = (s->type == Stmt::NEG16 || s->type == Stmt::NEG_S16);
    emitNegNot16Code(p, e, isNeg, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_ABS16(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitABS16Code(p, e, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_ChkZero(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    bool is16 = (s->type == Stmt::CHKZERO16 || s->type == Stmt::CHKNONZERO16);
    bool isInverse = (s->type == Stmt::CHKNONZERO8 || s->type == Stmt::CHKNONZERO16);
    emitChkZeroCode(p, e, is16, isInverse, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_Branch16(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitBranch16Code(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_Select(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSelectCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_PtrStack(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitPtrStackCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_PtrDeref(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitPtrDerefCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_FlatMemory(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitFlatMemoryCode(p, e, s->instr.mnemonic, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_PHWStack(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitPHWStackCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_ASW(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitASWCode(p, e, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_ROW(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitROWCode(p, e, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_Shift16(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    switch (s->type) {
        case Stmt::LSL16: case Stmt::LSL_S16: emitLSL16Code(p, e, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix); break;
        case Stmt::LSR16: case Stmt::LSR_S16: emitLSR16Code(p, e, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix); break;
        case Stmt::ROL16: case Stmt::ROL_S16: emitROL16Code(p, e, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix); break;
        case Stmt::ROR16: case Stmt::ROR_S16: emitROR16Code(p, e, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix); break;
        case Stmt::ASR16: case Stmt::ASR_S16: emitASR16Code(p, e, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix); break;
        default: break;
    }
}
void AssemblerSimulatedOps::dispatch_SXT8(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSXT8Code(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_SXT16(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSXT16Code(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_AddSub32(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    bool isAdd = (s->type == Stmt::ADD32 || s->type == Stmt::ADDS32);
    emitAddSub32Code(p, e, isAdd, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_Bitwise32(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitBitwise32Code(p, e, s->instr.mnemonic, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_CMP32(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitCMP32Code(p, e, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_CMP_S32(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitCMP_S32Code(p, e, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_NegNot32(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    bool isNeg = (s->type == Stmt::NEG32 || s->type == Stmt::NEG_S32);
    emitNegNot32Code(p, e, isNeg, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_ABS32(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitABS32Code(p, e, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_Shift32(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    switch (s->type) {
        case Stmt::LSL32: case Stmt::LSL_S32: emitLSL32Code(p, e, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix); break;
        case Stmt::LSR32: case Stmt::LSR_S32: emitLSR32Code(p, e, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix); break;
        case Stmt::ROL32: case Stmt::ROL_S32: emitROL32Code(p, e, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix); break;
        case Stmt::ROR32: case Stmt::ROR_S32: emitROR32Code(p, e, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix); break;
        case Stmt::ASR32: case Stmt::ASR_S32: emitASR32Code(p, e, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix); break;
        default: break;
    }
}
void AssemblerSimulatedOps::dispatch_PushPop(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitPushPopCode(p, e, s->type == Stmt::PUSH, s->instr.operand, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDA_Stack(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDA_StackCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STA_Stack(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTA_StackCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDX_Stack(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDX_StackCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDY_Stack(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDY_StackCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDZ_Stack(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDZ_StackCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STX_Stack(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTX_StackCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STY_Stack(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTY_StackCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STZ_Stack(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTZ_StackCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_Zero(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitZeroCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDA_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDA_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STA_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTA_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDAX_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDAX_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STAX_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTAX_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDAY_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDAY_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STAY_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTAY_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDAZ_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDAZ_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STAZ_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTAZ_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDAXYZ_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDAXYZ_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STAXYZ_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTAXYZ_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LEAX_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLEAX_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_MOVE_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitMOVE_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
// inc.fp / dec.fp — 8-bit increment/decrement of frame-relative variable
void AssemblerSimulatedOps::dispatch_INC_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    Symbol* fpSym = p->resolveFrameVar(s->scopePrefix);
    uint8_t fpOff = fpSym ? (uint8_t)fpSym->value : 0;
    uint16_t yOff = (uint16_t)p->evaluateExpressionAt(s->instr.operandTokenIndex, s->scopePrefix);
    e.inc_stack(fpOff + yOff);
}
void AssemblerSimulatedOps::dispatch_DEC_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    Symbol* fpSym = p->resolveFrameVar(s->scopePrefix);
    uint8_t fpOff = fpSym ? (uint8_t)fpSym->value : 0;
    uint16_t yOff = (uint16_t)p->evaluateExpressionAt(s->instr.operandTokenIndex, s->scopePrefix);
    e.dec_stack(fpOff + yOff);
}
// inc.16fp / dec.16fp — 16-bit increment/decrement of frame-relative variable
void AssemblerSimulatedOps::dispatch_INC16_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    Symbol* fpSym = p->resolveFrameVar(s->scopePrefix);
    uint8_t fpOff = fpSym ? (uint8_t)fpSym->value : 0;
    uint16_t yOff = (uint16_t)p->evaluateExpressionAt(s->instr.operandTokenIndex, s->scopePrefix);
    uint16_t off = fpOff + yOff;
    e.inc_stack(off);
    // Z from the new low byte (still in A): the store's ldy #off set the flags
    e.emitInstruction("ora", AddressingMode::IMMEDIATE, 0, true);
    auto br = e.emitBranchPlaceholder(0xD0); // bne skip
    e.inc_stack(off + 1);
    e.patchBranchTarget(br);
}
void AssemblerSimulatedOps::dispatch_DEC16_FP(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    Symbol* fpSym = p->resolveFrameVar(s->scopePrefix);
    uint8_t fpOff = fpSym ? (uint8_t)fpSym->value : 0;
    uint16_t yOff = (uint16_t)p->evaluateExpressionAt(s->instr.operandTokenIndex, s->scopePrefix);
    uint16_t off = fpOff + yOff;
    e.lda_stack(off);                       // check lo byte for borrow
    auto br = e.emitBranchPlaceholder(0xD0); // bne skip
    e.dec_stack(off + 1);                   // borrow: dec hi
    e.patchBranchTarget(br);
    e.dec_stack(off);                       // dec lo
}
void AssemblerSimulatedOps::dispatch_BFExt(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    int unitWidth = (s->type == Stmt::BFEXT32) ? 32 : (s->type == Stmt::BFEXT16) ? 16 : 8;
    emitBFExtCode(p, e, unitWidth, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_BFIns(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    bool is16 = (s->type == Stmt::BFINS16 || s->type == Stmt::BFINS16_SP || s->type == Stmt::BFINS16_IND);
    bool is32 = (s->type == Stmt::BFINS32 || s->type == Stmt::BFINS32_SP || s->type == Stmt::BFINS32_IND);
    int mode = 0;
    if (s->type == Stmt::BFINS_SP || s->type == Stmt::BFINS16_SP || s->type == Stmt::BFINS32_SP) mode = 1;
    else if (s->type == Stmt::BFINS_IND || s->type == Stmt::BFINS16_IND || s->type == Stmt::BFINS32_IND) mode = 2;
    emitBFInsCode(p, e, is32 ? 32 : is16 ? 16 : 8, mode, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_MulS16(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    if (M65Emitter::lower6502)   // (--target=c64: no multiplier or divider; not silently the MEGA65's $D770)
        throw std::runtime_error("'" + s->instr.mnemonic + "': the 6502 has no hardware multiplier or divider (--target=c64): "
                                 "call __mul16 / __mul32 / __divu16 ... (lib/c64/divmod.s45) instead");
    emitMulS16Code(p, e, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_DivS16(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    if (M65Emitter::lower6502)   // (--target=c64: no multiplier or divider; not silently the MEGA65's $D770)
        throw std::runtime_error("'" + s->instr.mnemonic + "': the 6502 has no hardware multiplier or divider (--target=c64): "
                                 "call __mul16 / __mul32 / __divu16 ... (lib/c64/divmod.s45) instead");
    emitDivS16Code(p, e, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_Mod16(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    if (M65Emitter::lower6502)   // (--target=c64: no multiplier or divider; not silently the MEGA65's $D770)
        throw std::runtime_error("'" + s->instr.mnemonic + "': the 6502 has no hardware multiplier or divider (--target=c64): "
                                 "call __mul16 / __mul32 / __divu16 ... (lib/c64/divmod.s45) instead");
    emitMod16Code(p, e, s->type == Stmt::MOD_S16, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}

void AssemblerSimulatedOps::dispatch_MulS32(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    if (M65Emitter::lower6502)   // (--target=c64: no multiplier or divider; not silently the MEGA65's $D770)
        throw std::runtime_error("'" + s->instr.mnemonic + "': the 6502 has no hardware multiplier or divider (--target=c64): "
                                 "call __mul16 / __mul32 / __divu16 ... (lib/c64/divmod.s45) instead");
    emitSignedMathOp32(p, e, 0, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_DivS32(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    if (M65Emitter::lower6502)   // (--target=c64: no multiplier or divider; not silently the MEGA65's $D770)
        throw std::runtime_error("'" + s->instr.mnemonic + "': the 6502 has no hardware multiplier or divider (--target=c64): "
                                 "call __mul16 / __mul32 / __divu16 ... (lib/c64/divmod.s45) instead");
    emitSignedMathOp32(p, e, 1, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_Mod32(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    if (M65Emitter::lower6502)   // (--target=c64: no multiplier or divider; not silently the MEGA65's $D770)
        throw std::runtime_error("'" + s->instr.mnemonic + "': the 6502 has no hardware multiplier or divider (--target=c64): "
                                 "call __mul16 / __mul32 / __divu16 ... (lib/c64/divmod.s45) instead");
    emitMod32Code(p, e, s->type == Stmt::MOD_S32, s->instr.operand, s->exprTokenIndex, s->scopePrefix);
}

void AssemblerSimulatedOps::emitMod32Code(AssemblerParser* parser, M65Emitter& e, bool isSigned, const std::string& dest, int tokenIndex, const std::string& scopePrefix) {
    if (isSigned) {
        // Signed 32-bit modulo: abs→unsigned div→read remainder→sign fixup
        emitSignedMathOp32(parser, e, 2, dest, tokenIndex, scopePrefix);
        return;
    } else {
        // Unsigned mod.32: remainder = dividend - quotient * divisor (no hw remainder)
        // (the dividend saved from MULT_ARG1 to ZP scratch, then the quotient in Q)
        uint8_t zps = e.scratchZP();
        emitDivCode(parser, e, 32, dest, tokenIndex, scopePrefix, zps);
        // Write quotient to MULT_ARG1 for remainder calculation (Q holds it)
        quadStoreAbs(e, m65::MULT_ARG1);
        // Product = quotient * divisor (combinational)
        // Remainder = dividend - product
        e.lda_zp(zps);     e.sec(); e.sbc_addr(m65::MULT_RES);     e.pha();
        e.lda_zp(zps + 1); e.sbc_addr(m65::MULT_RES + 1); e.tax();
        e.lda_zp(zps + 2); e.sbc_addr(m65::MULT_RES + 2); e.tay();
        e.lda_zp(zps + 3); e.sbc_addr(m65::MULT_RES + 3); e.taz();
        e.pla(); // restore byte 0 to A — result in AXYZ
    }
}

void AssemblerSimulatedOps::emitSpBaseAddrCalc16(AssemblerParser* parser, M65Emitter& e, uint16_t addend) {
    if (e.hasFramePointer()) {
        uint8_t fp = e.framePointerZP();
        e.clc();
        e.lda_zp(fp);
        e.adc_imm(addend & 0xFF);
        e.pha();
        e.lda_zp(fp + 1);
        e.adc_imm((addend >> 8) & 0xFF);
        e.tax();
        e.pla();
        return;
    }
    bool spExtern = parser->isExternSymbol("__sp_base");
    e.tsx(); e.txa(); e.clc();
    if (spExtern) {
        e.recordSymbolRelocLo("__sp_base", (addend >> 8) & 0xFF);
        e.adc_imm(addend & 0xFF);
    } else {
        uint16_t total = e.spBase() + addend;
        e.adc_imm(total & 0xFF);
    }
    e.pha();
    if (spExtern) {
        e.recordSymbolRelocHi("__sp_base", addend & 0xFF);
        e.lda_imm((addend >> 8) & 0xFF);
    } else {
        uint16_t total = e.spBase() + addend;
        e.lda_imm((total >> 8) & 0xFF);
    }
    e.adc_imm(0); e.tax(); e.pla();
}

void AssemblerSimulatedOps::emitLoadIndexToAX(AssemblerParser* parser, M65Emitter& e, bool indexIsReg, const std::string& indexRegName, int idxIndexStart, const std::string& scopePrefix) {
    if (indexIsReg) {
        if (indexRegName == ".ax" || indexRegName == "ax") {
            // Already in AX
        } else if (indexRegName == ".a" || indexRegName == "a") {
            e.ldx_imm(0);
        } else if (indexRegName == ".x" || indexRegName == "x") {
            e.txa();
            e.ldx_imm(0);
        } else if (indexRegName == ".y" || indexRegName == "y") {
            e.tya();
            e.ldx_imm(0);
        } else if (indexRegName == ".z" || indexRegName == "z") {
            e.tza();
            e.ldx_imm(0);
        }
    } else {
        uint32_t offset = 0;
        bool isStack = parser->isStackRelativeOperand(idxIndexStart, offset, scopePrefix);
        if (isStack) {
            auto fa = parser->resolveFrameAccess(idxIndexStart, scopePrefix);
            if (fa.isFrame) {
                uint16_t totalOff = fa.fpOff + fa.yOff;
                e.lda_stack(totalOff + 1); e.sta_scratch();
                e.lda_stack(totalOff); e.ldx_scratch();
            } else {
                e.lda_stack(offset + 1); e.sta_scratch();
                e.lda_stack(offset); e.ldx_scratch();
            }
        } else {
            std::string symName = parser->tokens[idxIndexStart].value;
            bool isZP = (!symName.empty() && symName[0] == '$');
            Symbol* sym = parser->resolveSymbol(symName, scopePrefix);
            uint32_t addr = 0;
            if (sym) addr = sym->value;
            else {
                try { addr = parser->evaluateExpressionAt(idxIndexStart, scopePrefix); }
                catch (...) { addr = 0; }
            }
            if (isZP) {
                e.lda_zp(addr & 0xFF);
                e.ldx_zp((addr + 1) & 0xFF);
            } else {
                if (sym && sym->isAddress) { e.recordSymbolReloc(symName); }
                e.lda_abs(addr);
                if (sym && sym->isAddress) { e.recordSymbolReloc(symName); }
                e.ldx_abs(addr + 1);
            }
        }
    }
}

void AssemblerSimulatedOps::emitWriteOperand16(AssemblerParser* parser, M65Emitter& e, bool isReg, const std::string& regName, int idxStart, uint16_t destAddr, const std::string& scopePrefix) {
    if (isReg) {
        if (regName == ".ax" || regName == "ax") {
            e.sta_addr(destAddr);
            e.txa(); e.sta_addr(destAddr + 1);
        } else if (regName == ".a" || regName == "a") {
            e.sta_addr(destAddr);
            e.lda_imm(0); e.sta_addr(destAddr + 1);  // zero-extend (STZ stores Z)
        } else if (regName == ".x" || regName == "x") {
            e.txa(); e.sta_addr(destAddr);
            e.lda_imm(0); e.sta_addr(destAddr + 1);  // zero-extend (STZ stores Z)
        } else if (regName == ".y" || regName == "y") {
            e.tya(); e.sta_addr(destAddr);
            e.lda_imm(0); e.sta_addr(destAddr + 1);  // zero-extend (STZ stores Z)
        } else if (regName == ".z" || regName == "z") {
            e.tza(); e.sta_addr(destAddr);
            e.lda_imm(0); e.sta_addr(destAddr + 1);  // zero-extend (STZ stores Z)
        }
    } else {
        uint32_t offset = 0;
        bool isStack = parser->isStackRelativeOperand(idxStart, offset, scopePrefix);
        if (isStack) {
            auto fa = parser->resolveFrameAccess(idxStart, scopePrefix);
            if (fa.isFrame) {
                uint16_t totalOff = fa.fpOff + fa.yOff;
                e.lda_stack(totalOff); e.sta_addr(destAddr);
                e.lda_stack(totalOff + 1); e.sta_addr(destAddr + 1);
            } else {
                e.lda_stack(offset); e.sta_addr(destAddr);
                e.lda_stack(offset + 1); e.sta_addr(destAddr + 1);
            }
        } else {
            std::string symName = parser->tokens[idxStart].value;
            bool isZP = (!symName.empty() && symName[0] == '$');
            Symbol* sym = parser->resolveSymbol(symName, scopePrefix);
            uint32_t addr = 0; if (sym) addr = sym->value; else { try { addr = parser->evaluateExpressionAt(idxStart, scopePrefix); } catch(...) { addr = 0; } }
            if (isZP) {
                e.lda_zp(addr & 0xFF); e.sta_addr(destAddr);
                e.ldx_zp((addr + 1) & 0xFF); e.stx_addr(destAddr + 1);
            } else {
                if (sym && sym->isAddress) { e.recordSymbolReloc(symName); }
                e.lda_abs(addr); e.sta_addr(destAddr);
                if (sym && sym->isAddress) { e.recordSymbolReloc(symName); }
                e.ldx_abs(addr + 1); e.stx_addr(destAddr + 1);
            }
        }
    }
}

void AssemblerSimulatedOps::emitLoadAddrConst(AssemblerParser* parser, M65Emitter& e, const std::string& name, uint16_t offset, char reg2, const std::string& scopePrefix) {
    // Resolve in the statement's scope: an @label inside a proc lives under it
    Symbol* sym = parser->resolveSymbol(name, scopePrefix);
    uint32_t baseVal = 0;
    bool isReloc = parser->isRelocatableSymbolIn(name, scopePrefix);
    if (sym) {
        baseVal = sym->value;
    } else {
        try { baseVal = parseNumericLiteral(name); } catch (...) {
            // an unknown name: a forward reference in pass 1, else an error
            // (it would silently be 0, with no relocation)
            if (!parser->isPass1_ && !isReloc)
                throw std::runtime_error("undefined symbol '" + name + "' (not defined here or declared .extern)");
            baseVal = 0;
        }
    }
    uint32_t total = baseVal + offset;
    
    if (isReloc) {
        e.recordSymbolRelocLo(name, (total >> 8) & 0xFF);
    }
    e.lda_imm(total & 0xFF);
    
    if (isReloc) {
        e.recordSymbolRelocHi(name, total & 0xFF);
    }
    if (reg2 == 'X') e.ldx_imm((total >> 8) & 0xFF);
    else if (reg2 == 'Y') e.ldy_imm((total >> 8) & 0xFF);
    else if (reg2 == 'Z') e.ldz_imm((total >> 8) & 0xFF);
    if (isReloc) {
        // The bytes are only known after linking: a value tracked as the
        // constant (unrelocated) offset would be folded into later operands
        // (e.g. cmp.16 against the stored pointer) without its relocation
        auto& ms = e.machineState();
        ms.invalidateReg(REG_A);
        if (reg2 == 'X') ms.invalidateReg(REG_X);
        else if (reg2 == 'Y') ms.invalidateReg(REG_Y);
        else if (reg2 == 'Z') ms.invalidateReg(REG_Z);
    }
}

void AssemblerSimulatedOps::dispatch_StructElem(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    int idx = s->exprTokenIndex;
    if (idx < 0 || idx >= (int)p->tokens.size()) return;

    // Extract the actual destination operand from the token (not from s->instr.operand which is just 'EXPR')
    std::string destOperandStr;
    if (s->instr.operandTokenIndex >= 0 && s->instr.operandTokenIndex < (int)p->tokens.size()) {
        destOperandStr = p->tokens[s->instr.operandTokenIndex].value;
    } else {
        destOperandStr = s->instr.operand;  // Fallback to stored operand if token index invalid
    }

    bool baseIsReg = false;
    std::string baseRegName;
    int idxBaseStart = idx;
    bool baseIsImmediate = false;
    if (idx < (int)p->tokens.size() && p->tokens[idx].type == AssemblerTokenType::HASH) {
        baseIsImmediate = true;
        idx++;
    }
    if (idx < (int)p->tokens.size() && p->tokens[idx].type == AssemblerTokenType::REGISTER) {
        baseIsReg = true;
        baseRegName = p->tokens[idx].value;
        idx++;
    } else {
        auto baseAst = parseExprAST(p->tokens, idx, p->symbolTable, s->scopePrefix);
    }
    
    if (idx < (int)p->tokens.size() && p->tokens[idx].type == AssemblerTokenType::COMMA) idx++;
    if (idx < (int)p->tokens.size() && p->tokens[idx].type == AssemblerTokenType::HASH) idx++;
    
    auto offsetAst = parseExprAST(p->tokens, idx, p->symbolTable, s->scopePrefix);
    uint16_t offsetVal = offsetAst ? offsetAst->getValue(p) : 0;
    
    auto baseFa = p->resolveFrameAccess(idxBaseStart, s->scopePrefix);
    if (baseFa.isFrame) {
        emitSpBaseAddrCalc16(p, e, baseFa.fpOff + baseFa.yOff + offsetVal);
    } else if (baseIsReg) {
        if (offsetVal > 0) {
            e.clc();
            e.adc_imm(offsetVal & 0xFF);
            e.pha(); e.txa(); e.adc_imm((offsetVal >> 8) & 0xFF); e.tax(); e.pla();
        }
    } else {
        std::string baseSymName = baseIsImmediate ? p->tokens[idxBaseStart + 1].value : p->tokens[idxBaseStart].value;
        Symbol* baseSym = p->resolveSymbol(baseSymName, s->scopePrefix);
        uint32_t baseAddr = 0;
        if (baseSym) baseAddr = baseSym->value;
        else {
            try { baseAddr = p->evaluateExpressionAt(idxBaseStart + (baseIsImmediate ? 1 : 0), s->scopePrefix); }
            catch (...) { baseAddr = 0; }
        }
        if (baseIsImmediate) {
            emitLoadAddrConst(p, e, baseSymName, offsetVal, 'X', s->scopePrefix);
        } else {
            // (a base-page name too, __zp_scratch2: read as absolute it is
            // bank 0's byte, not the relocated base page's -- the MEGA65
            // program's base page is not page 0, #1345)
            bool isZP = (!baseSymName.empty() && baseSymName[0] == '$') ||
                        (baseSym && !baseSym->isAddress && baseAddr <= 0xFF);
            if (isZP) {
                e.lda_zp(baseAddr & 0xFF);
                e.ldx_zp((baseAddr + 1) & 0xFF);
            } else {
                Symbol* relSym = p->resolveSymbol(baseSymName, s->scopePrefix);
                if (relSym && relSym->isAddress) { e.recordSymbolReloc(baseSymName); }
                e.lda_abs(baseAddr);
                if (relSym && relSym->isAddress) { e.recordSymbolReloc(baseSymName); }
                e.ldx_abs(baseAddr + 1);
            }
            if (offsetVal > 0) {
                e.clc();
                e.adc_imm(offsetVal & 0xFF);
                e.pha(); e.txa(); e.adc_imm((offsetVal >> 8) & 0xFF); e.tax(); e.pla();
            }
        }
    }
    
    std::string DEST = destOperandStr;
    if (!DEST.empty() && DEST[0] != '.') DEST = "." + DEST;
    std::transform(DEST.begin(), DEST.end(), DEST.begin(), ::toupper);
    if (DEST != ".AX") {
        uint32_t destOffset = 0;
        bool destIsStack = p->isStackRelativeOperand(s->instr.operandTokenIndex, destOffset, s->scopePrefix);
        if (destIsStack) {
            auto destFa = p->resolveFrameAccess(s->instr.operandTokenIndex, s->scopePrefix);
            if (destFa.isFrame) {
                uint8_t totalOff = destFa.fpOff + destFa.yOff;
                e.stx_scratch(); e.sta_stack(totalOff); e.lda_scratch(); e.sta_stack(totalOff + 1);
            } else {
                e.stx_scratch(); e.sta_stack(destOffset); e.lda_scratch(); e.sta_stack(destOffset + 1);
            }
        } else {
            std::string destSymName = destOperandStr;
            Symbol* destSym = p->resolveSymbol(destSymName, s->scopePrefix);
            uint32_t destAddr = 0;
            if (destSym) destAddr = destSym->value;
            else {
                try { destAddr = p->evaluateExpressionAt(s->instr.operandTokenIndex, s->scopePrefix); }
                catch (...) { destAddr = 0; }
            }
            bool isZP = (destAddr < 0x100);
            if (isZP) {
                e.sta_zp(destAddr & 0xFF);
                e.txa(); e.sta_zp((destAddr + 1) & 0xFF);
            } else {
                if (destSym && destSym->isAddress) { e.recordSymbolReloc(destSymName); }
                e.sta_abs(destAddr);
                if (destSym && destSym->isAddress) { e.recordSymbolReloc(destSymName); }
                e.txa(); e.sta_abs(destAddr + 1);
            }
        }
    }
}

// ============================================================================
// Parameter and Local Variable Access (Method-Agnostic Instructions)
// ============================================================================
// These instructions are interpreted based on function flags:
// - SAC mode (.sac directive): use absolute SP+offset addressing
// - Stack mode (default): use frame-pointer relative addressing (.fp)

// Dispatch functions for .param instructions (delegate to .fp for now)
void AssemblerSimulatedOps::dispatch_LDA_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDA_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STA_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTA_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDX_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    // For now, delegate to FP behavior (parameters at same stack offsets in both modes)
    // In stack mode: load from stack via FP
    // In SAC mode: parameters at same stack locations, different offset calculation
    // Both work the same in the assembler - offsets are precalculated by compiler
}
void AssemblerSimulatedOps::dispatch_STX_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    // Same as LDX.param - delegate to FP behavior
}
void AssemblerSimulatedOps::dispatch_LDY_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    // Same as LDX.param - delegate to FP behavior
}
void AssemblerSimulatedOps::dispatch_STY_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    // Same as LDX.param - delegate to FP behavior
}
void AssemblerSimulatedOps::dispatch_LDZ_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    // Same as LDX.param - delegate to FP behavior
}
void AssemblerSimulatedOps::dispatch_STZ_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    // Same as LDX.param - delegate to FP behavior
}
void AssemblerSimulatedOps::dispatch_LDAX_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    if (e.isSACMode()) {
        // SAC: Parameters are on stack, NOT in FP-relative location
        // Load using stack-relative addressing (like stack convention but with explicit offsets)
        uint16_t offset = (uint16_t)p->evaluateExpressionAt(s->instr.operandTokenIndex, s->scopePrefix);
        // Load hi byte first, save to scratch, then load lo byte
        e.lda_stack(offset + 1);      // hi byte at stack[offset+1]
        e.sta_scratch();               // save hi to scratch
        e.lda_stack(offset);           // lo byte at stack[offset]
        e.ldx_scratch();               // X = hi byte
    } else {
        // Stack mode: Use FP-relative addressing
        emitLDAX_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
    }
}
void AssemblerSimulatedOps::dispatch_STAX_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTAX_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDAY_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDAY_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STAY_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTAY_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDAZ_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDAZ_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STAZ_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTAZ_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDAXYZ_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDAXYZ_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STAXYZ_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTAXYZ_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LEAX_Param(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLEAX_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}

// Dispatch functions for .local instructions (delegate to .fp for now)
void AssemblerSimulatedOps::dispatch_LDA_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDA_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STA_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTA_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDX_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDX_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STX_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTX_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDY_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDY_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STY_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTY_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDZ_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDZ_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STZ_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTZ_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDAX_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDAX_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STAX_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTAX_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDAY_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDAY_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STAY_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTAY_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDAZ_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDAZ_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STAZ_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTAZ_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LDAXYZ_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLDAXYZ_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_STAXYZ_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitSTAXYZ_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}
void AssemblerSimulatedOps::dispatch_LEAX_Local(AssemblerParser* p, M65Emitter& e, Stmt* s) {
    emitLEAX_FPCode(p, e, s->instr.operandTokenIndex, s->scopePrefix);
}

