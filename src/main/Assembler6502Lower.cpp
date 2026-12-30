// ca45 --target=c64: 45GS02 instructions lowered to the 6502's (C64 plan,
// phase 1, layer 1). Runs after each optimizer round of pass 2, so what the
// optimizer makes is lowered too; check6502 then refuses what is left.
//
// The Z register is a base-page byte (__zr, $02). A lowering that needs a
// register takes one that is dead after the instruction (a forward scan along
// the code's paths), else saves it in $03 (and the flags with php / plp when
// they are read before they are set again). The statements it writes are
// .noopt: the optimizer must not turn them back into 45GS02 code.
#include "AssemblerParser.hpp"
#include "AssemblerOpcodeDatabase.hpp"
#include <algorithm>
#include <functional>
#include <map>
#include <set>

namespace {

using S = AssemblerParser::Statement;
using AM = AddressingMode;

// registers and flags: the Z register is __zr
enum : uint16_t { RA = 1, RX = 2, RY = 4, RZ = 8, FN = 16, FZ = 32, FC = 64, FV = 128,
                  REGS = RA | RX | RY | RZ, FLAGS = FN | FZ | FC | FV, ALL = 0xFF };

const char* const ZR = "$02";    // the Z register
const char* const SV = "$03";    // a register saved
const char* const SV2 = "$04";   // the flags saved (push sequences)

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), ::tolower);
    return s;
}

uint16_t indexReads(AM m) {
    switch (m) {
        case AM::BASE_PAGE_X: case AM::ABSOLUTE_X: case AM::BASE_PAGE_X_INDIRECT: case AM::ABSOLUTE_X_INDIRECT:
            return RX;
        case AM::BASE_PAGE_Y: case AM::ABSOLUTE_Y: case AM::BASE_PAGE_INDIRECT_Y:
        case AM::BASE_PAGE_INDIRECT_SP_Y: case AM::STACK_RELATIVE_INDIRECT_Y:
            return RY;
        case AM::BASE_PAGE_INDIRECT_Z: case AM::FLAT_INDIRECT_Z:
            return RZ;
        default:
            return 0;
    }
}

bool isQuad(const std::string& mn) {
    static const std::set<std::string> q = {"ldq", "stq", "adcq", "sbcq", "andq", "oraq", "eorq", "cmpq", "bitq",
                                            "aslq", "lsrq", "rolq", "rorq", "asrq", "inq", "deq", "cpq"};
    return q.count(mn) > 0;
}

// what a native instruction reads and writes; false: not known (all live)
bool effectOf(const std::string& mn, AM m, uint16_t& r, uint16_t& w) {
    const bool acc = m == AM::ACCUMULATOR || m == AM::IMPLIED;
    r = indexReads(m);
    w = 0;
    static const std::map<std::string, std::pair<uint16_t, uint16_t>> t = {
        {"lda", {0, RA | FN | FZ}}, {"ldx", {0, RX | FN | FZ}}, {"ldy", {0, RY | FN | FZ}}, {"ldz", {0, RZ | FN | FZ}},
        {"sta", {RA, 0}}, {"stx", {RX, 0}}, {"sty", {RY, 0}}, {"stz", {RZ, 0}},
        {"adc", {RA | FC, RA | FN | FZ | FC | FV}}, {"sbc", {RA | FC, RA | FN | FZ | FC | FV}},
        {"and", {RA, RA | FN | FZ}}, {"ora", {RA, RA | FN | FZ}}, {"eor", {RA, RA | FN | FZ}},
        {"cmp", {RA, FN | FZ | FC}}, {"cpx", {RX, FN | FZ | FC}}, {"cpy", {RY, FN | FZ | FC}}, {"cpz", {RZ, FN | FZ | FC}},
        {"bit", {RA, FN | FZ | FV}},
        {"inx", {RX, RX | FN | FZ}}, {"dex", {RX, RX | FN | FZ}}, {"iny", {RY, RY | FN | FZ}}, {"dey", {RY, RY | FN | FZ}},
        {"inz", {RZ, RZ | FN | FZ}}, {"dez", {RZ, RZ | FN | FZ}},
        {"tax", {RA, RX | FN | FZ}}, {"txa", {RX, RA | FN | FZ}}, {"tay", {RA, RY | FN | FZ}}, {"tya", {RY, RA | FN | FZ}},
        {"taz", {RA, RZ | FN | FZ}}, {"tza", {RZ, RA | FN | FZ}}, {"tsx", {0, RX | FN | FZ}}, {"txs", {RX, 0}},
        {"tsy", {0, RY | FN | FZ}}, {"tys", {RY, 0}}, {"tba", {0, RA | FN | FZ}}, {"tab", {RA, 0}},
        {"pha", {RA, 0}}, {"phx", {RX, 0}}, {"phy", {RY, 0}}, {"phz", {RZ, 0}}, {"php", {FLAGS, 0}},
        {"pla", {0, RA | FN | FZ}}, {"plx", {0, RX | FN | FZ}}, {"ply", {0, RY | FN | FZ}}, {"plz", {0, RZ | FN | FZ}},
        {"plp", {0, FLAGS}},
        {"clc", {0, FC}}, {"sec", {0, FC}}, {"clv", {0, FV}}, {"cli", {0, 0}}, {"sei", {0, 0}}, {"cld", {0, 0}},
        {"sed", {0, 0}}, {"nop", {0, 0}}, {"cle", {0, 0}}, {"see", {0, 0}},
        {"inw", {0, FN | FZ}}, {"dew", {0, FN | FZ}}, {"asw", {0, FN | FZ | FC}}, {"row", {FC, FN | FZ | FC}},
        {"phw", {0, 0}}, {"tsb", {RA, FZ}}, {"trb", {RA, FZ}}, {"neg", {RA, RA | FN | FZ}},
    };
    if (mn == "asl" || mn == "lsr" || mn == "rol" || mn == "ror" || mn == "asr") {
        r |= (mn == "rol" || mn == "ror") ? FC : 0;
        w |= FN | FZ | FC;
        if (acc) { r |= RA; w |= RA; }
        return true;
    }
    if (mn == "inc" || mn == "dec") {
        w |= FN | FZ;
        if (acc) { r |= RA; w |= RA; }
        return true;
    }
    if (isQuad(mn)) {
        if (mn == "ldq") { w |= REGS | FN | FZ; return true; }
        if (mn == "stq") { r |= REGS; return true; }
        r |= REGS | FC;   // (the rest: read and write Q and the flags)
        w |= REGS | FLAGS;
        return true;
    }
    auto it = t.find(mn);
    if (it == t.end()) return false;
    r |= it->second.first;
    w |= it->second.second;
    if (mn == "bit" && m == AM::IMMEDIATE) w = FZ;
    return true;
}

bool isCondBranch(const std::string& mn, uint16_t& flag) {
    static const std::map<std::string, uint16_t> b = {{"bcc", FC}, {"bcs", FC}, {"beq", FZ}, {"bne", FZ},
                                                      {"bmi", FN}, {"bpl", FN}, {"bvc", FV}, {"bvs", FV}};
    auto it = b.find(mn);
    if (it == b.end()) return false;
    flag = it->second;
    return true;
}

// live: is any of res read after statement i before it is written? (labels: their statements)
bool liveAfter(const std::deque<std::unique_ptr<S>>& statements, const std::map<std::string, size_t>& labels,
               size_t i, uint16_t res) {
    std::vector<std::pair<size_t, uint16_t>> work = {{i + 1, res}};
    std::set<std::pair<size_t, uint16_t>> seen;
    int budget = 600;
    auto jumpTo = [&](const S& s, const std::string& name, uint16_t r) -> bool {
        // (as the parser names labels: in a proc its scope's, an @label
        // outside one its anchor's)
        for (const std::string& k : {s.scopePrefix + name, s.localLabelScope + ":" + name, name}) {
            auto it = labels.find(k);
            if (it == labels.end()) continue;
            work.push_back({it->second, r});
            return true;
        }
        return false;
    };
    while (!work.empty()) {
        auto [j, r] = work.back();
        work.pop_back();
        for (;;) {
            if (--budget < 0) return true;
            if (j >= statements.size()) return true;
            if (!seen.insert({j, r}).second) break;
            const S& s = *statements[j];
            if (s.deleted || s.type == S::NONE) { ++j; continue; }
            if (s.type == S::DIRECTIVE) {
                if (s.size > 0) return true;   // (data: not followed)
                ++j;
                continue;
            }
            if (s.type != S::INSTRUCTION) {
                // a simulated instruction: its registers and the carry may
                // be read; N, Z, V only by branch.16 and select (which
                // branch on them); nothing counted as written
                if (s.type == S::BRANCH16 || s.type == S::SELECT || (r & (REGS | FC))) return true;
                ++j;
                continue;
            }
            std::string mn = lower(s.instr.mnemonic);
            if (mn == "proc") {   // (a jump to a function: a tail call)
                if (r & (REGS | FC)) return true;
                break;
            }
            if (mn == "endproc" || mn == "rts" || mn == "rtn") {
                if (r & REGS) return true;   // (a return value)
                break;
            }
            if (mn == "rti" || mn == "brk") return true;
            if (mn == "jsr" || mn == "bsr") {
                if (r & (REGS | FC)) return true;   // (arguments; a carry in)
                break;                              // (the flags: the callee's)
            }
            if (mn == "jmp" || mn == "bra") {
                if (s.instr.mode == AM::ABSOLUTE_INDIRECT || s.instr.mode == AM::ABSOLUTE_X_INDIRECT)
                    return true;
                if (!jumpTo(s, s.instr.operand, r)) {
                    // a jmp out of the file: a tail call (as jsr: the
                    // registers and the carry may be its arguments)
                    if (mn == "bra" || (r & (REGS | FC))) return true;
                }
                break;
            }
            uint16_t flag;
            if (isCondBranch(mn, flag)) {
                if (r & flag) return true;
                if (!jumpTo(s, s.instr.operand, r)) return true;
                ++j;
                continue;
            }
            if (!s.instr.bitBranchTarget.empty()) {   // bbr / bbs
                if (!jumpTo(s, s.instr.bitBranchTarget, r)) return true;
                ++j;
                continue;
            }
            uint16_t rd, wr;
            if (!effectOf(mn, s.instr.mode, rd, wr)) return true;
            if (rd & r) return true;
            r &= ~wr;
            if (!r) break;
            ++j;
        }
    }
    return false;
}

}  // namespace


bool AssemblerParser::lower6502() {
    if (!cpu6502 || !lower6502_) return false;
    // labels: their statements
    std::map<std::string, size_t> labels;
    for (size_t i = 0; i < statements.size(); ++i)
        if (!statements[i]->deleted && !statements[i]->label.empty())
            labels[statements[i]->label] = i;

    auto live = [&](size_t i, uint16_t res) { return liveAfter(statements, labels, i, res); };

    // tokens for new operands
    auto tokensOf = [&](std::vector<std::pair<AssemblerTokenType, std::string>> ts) {
        int k = (int)tokens.size();
        ts.push_back({AssemblerTokenType::NEWLINE, "\n"});
        for (auto& [ty, v] : ts) {
            AssemblerToken tk;
            tk.type = ty;
            tk.value = v;
            tk.line = 0;
            tk.column = 0;
            tokens.push_back(tk);
        }
        return k;
    };
    // the operand expression's tokens (to its comma / end)
    auto operandTokens = [&](const S& s) {
        std::vector<std::pair<AssemblerTokenType, std::string>> out;
        int depth = 0;
        for (int t = s.instr.operandTokenIndex; t >= 0 && t < (int)tokens.size(); ++t) {
            const auto& tk = tokens[t];
            if (tk.type == AssemblerTokenType::NEWLINE || tk.type == AssemblerTokenType::END_OF_FILE) break;
            if (depth == 0 && (tk.type == AssemblerTokenType::COMMA || tk.type == AssemblerTokenType::CLOSE_BRACKET)) break;
            if (tk.type == AssemblerTokenType::OPEN_PAREN) ++depth;
            if (tk.type == AssemblerTokenType::CLOSE_PAREN) { if (depth == 0) break; --depth; }
            out.push_back({tk.type, tk.value});
        }
        return out;
    };

    struct Op {
        std::string mn;
        AM mode = AM::IMPLIED;
        int tok = -1;
        std::string text;
        std::string label;   // a label statement (mn empty)
    };
    int counter = 0;
    auto newLabel = [&]() { return "__l65_" + std::to_string(tailDedupCounter++) + "_" + std::to_string(counter++); };

    std::vector<std::pair<size_t, std::vector<Op>>> pending;
    for (size_t i = 0; i < statements.size(); ++i) {
        S* st = statements[i].get();
        if (st->deleted || st->type != S::INSTRUCTION) continue;
        std::string mn = lower(st->instr.mnemonic);
        if (mn == "incq") mn = "inq";
        if (mn == "decq") mn = "deq";
        const AM m = st->instr.mode;

        // operands
        auto orig = [&](AM mode) { return Op{"", mode, st->instr.operandTokenIndex, st->instr.operand, ""}; };
        auto zp = [&](const char* a) {
            return Op{"", AM::BASE_PAGE, tokensOf({{AssemblerTokenType::HEX_LITERAL, a}}), a, ""};
        };
        auto imm = [&](const std::string& v) {
            AssemblerTokenType ty = v[0] == '$' ? AssemblerTokenType::HEX_LITERAL : AssemblerTokenType::DECIMAL_LITERAL;
            return Op{"", AM::IMMEDIATE, tokensOf({{ty, v}}), v, ""};
        };
        auto plus = [&](AM mode, int k) {   // the operand + k
            if (k == 0) return orig(mode);
            auto ts = operandTokens(*st);
            std::vector<std::pair<AssemblerTokenType, std::string>> e;
            e.push_back({AssemblerTokenType::OPEN_PAREN, "("});
            e.insert(e.end(), ts.begin(), ts.end());
            e.push_back({AssemblerTokenType::CLOSE_PAREN, ")"});
            e.push_back({AssemblerTokenType::PLUS, "+"});
            e.push_back({AssemblerTokenType::DECIMAL_LITERAL, std::to_string(k)});
            return Op{"", mode, tokensOf(e), "(" + st->instr.operand + ")+" + std::to_string(k), ""};
        };
        auto byteOf = [&](bool hi) {   // #<operand / #>operand
            auto ts = operandTokens(*st);
            std::vector<std::pair<AssemblerTokenType, std::string>> e;
            e.push_back({hi ? AssemblerTokenType::GREATER_THAN : AssemblerTokenType::LESS_THAN, hi ? ">" : "<"});
            if (ts.size() == 1) e.push_back(ts[0]);
            else {
                e.push_back({AssemblerTokenType::OPEN_PAREN, "("});
                e.insert(e.end(), ts.begin(), ts.end());
                e.push_back({AssemblerTokenType::CLOSE_PAREN, ")"});
            }
            return Op{"", AM::IMMEDIATE, tokensOf(e), std::string(hi ? ">" : "<") + st->instr.operand, ""};
        };
        auto I = [](const std::string& mnem, Op o = Op{}) { o.mn = mnem; return o; };
        auto L = [](const std::string& name) { Op o; o.label = name; return o; };
        auto br = [&](const std::string& mnem, const std::string& lbl) {
            Op o{mnem, AM::RELATIVE, tokensOf({{AssemblerTokenType::IDENTIFIER, lbl}}), lbl, ""};
            return o;
        };
        auto reg = [](char r) { return r == 'a' ? RA : r == 'x' ? RX : RY; };
        auto ld = [](char r) { return std::string("ld") + r; };
        auto stv = [](char r) { return std::string("st") + r; };
        auto cp = [](char r) { return r == 'a' ? std::string("cmp") : std::string("cp") + r; };

        const bool nzLive = live(i, FN | FZ);
        auto deadReg = [&](const std::string& allowed) -> char {
            for (char c : allowed)
                if (!live(i, reg(c))) return c;
            return 0;
        };

        // the instruction replaced by ops (applied after the scan, from the
        // end: the indices the liveness scan uses stay valid)
        auto replace = [&](const std::vector<Op>& ops) { pending.push_back({i, ops}); };

        // a body needing a register from `allowed`: a dead one, else one
        // saved in $03 (setsFlags: the body sets N/Z as the instruction does;
        // otherwise the instruction keeps the flags)
        auto withTemp = [&](const std::string& allowed, bool setsFlags, const std::function<std::vector<Op>(char)>& body) {
            std::vector<Op> ops;
            char t = deadReg(allowed);
            bool save = false;
            if (!t) { t = allowed[0]; save = true; }
            bool outer = !setsFlags && nzLive;
            if (outer) ops.push_back(I("php"));
            if (save) ops.push_back(I(stv(t), zp(SV)));
            auto b = body(t);
            ops.insert(ops.end(), b.begin(), b.end());
            if (save) {
                bool wrap = setsFlags && live(i, FLAGS);
                if (wrap) ops.push_back(I("php"));
                ops.push_back(I(ld(t), zp(SV)));
                if (wrap) ops.push_back(I("plp"));
            }
            if (outer) ops.push_back(I("plp"));
            replace(ops);
        };
        // bytes pushed, each loaded into A by its ops (A and the flags kept)
        auto pushes = [&](const std::vector<std::vector<Op>>& loads) {
            std::vector<Op> ops;
            bool aLive = live(i, RA);
            if (nzLive) {
                ops.push_back(I("php"));
                ops.push_back(I("sta", zp(SV)));
                ops.push_back(I("pla"));
                ops.push_back(I("sta", zp(SV2)));
            } else if (aLive) ops.push_back(I("sta", zp(SV)));
            for (const auto& l : loads) {
                ops.insert(ops.end(), l.begin(), l.end());
                ops.push_back(I("pha"));
            }
            if (nzLive) {
                ops.push_back(I("lda", zp(SV2)));
                ops.push_back(I("pha"));
                ops.push_back(I("lda", zp(SV)));
                ops.push_back(I("plp"));
            } else if (aLive) ops.push_back(I("lda", zp(SV)));
            replace(ops);
        };
        // a byte pulled, stored by its ops from A (they set N/Z from it or keep them)
        auto pull = [&](const std::vector<Op>& store) {
            std::vector<Op> ops;
            bool aLive = live(i, RA);
            if (aLive) ops.push_back(I("sta", zp(SV)));
            ops.push_back(I("pla"));
            ops.insert(ops.end(), store.begin(), store.end());
            if (aLive) {
                if (nzLive) ops.push_back(I("php"));
                ops.push_back(I("lda", zp(SV)));
                if (nzLive) ops.push_back(I("plp"));
            }
            replace(ops);
        };
        const bool absX = m == AM::ABSOLUTE_X, bpX = m == AM::BASE_PAGE_X;

        // a Q instruction (the 32-bit value: A, X, Y and Z, Z the byte $02).
        // N and Z as the Q instruction sets them (bit 31; all 32 bits) when
        // they are read: qflags from the registers, qflagsMem from the operand
        auto lowerQ = [&] {
            const bool mem = m == AM::BASE_PAGE || m == AM::ABSOLUTE;
            const bool acc = m == AM::ACCUMULATOR || m == AM::IMPLIED;
            auto qflags = [&](std::vector<Op>& ops) {   // (A, X, Y, C, V kept)
                if (!nzLive) return;
                std::string l = newLabel();
                for (Op o : {I("sta", zp(SV)), I("lda", zp(ZR)), br("bne", l), I("tya"), I("ora", zp(SV)),
                             I("stx", zp(SV2)), I("ora", zp(SV2)), br("beq", l), I("lda", imm("1")), L(l),
                             I("php"), I("lda", zp(SV)), I("plp")})
                    ops.push_back(o);
            };
            auto qflagsMem = [&](std::vector<Op>& ops) {   // (A, X, Y, C, V kept)
                if (!nzLive) return;
                std::string l = newLabel();
                for (Op o : {I("sta", zp(SV)), I("lda", plus(m, 3)), br("bne", l), I("lda", orig(m)),
                             I("ora", plus(m, 1)), I("ora", plus(m, 2)), br("beq", l), I("lda", imm("1")), L(l),
                             I("php"), I("lda", zp(SV)), I("plp")})
                    ops.push_back(o);
            };
            std::vector<Op> ops;
            const bool ind = m == AM::BASE_PAGE_INDIRECT_Z;
            const Op iy = orig(AM::BASE_PAGE_INDIRECT_Y);
            if (mn == "ldq" && ind) {   // the 4 bytes at (zp)+Z
                ops = {I("ldy", zp(ZR)), I("lda", iy), I("sta", zp(SV)), I("iny"), I("lda", iy), I("tax"),
                       I("iny"), I("lda", iy), I("sta", zp(SV2)), I("iny"), I("lda", iy), I("sta", zp(ZR)),
                       I("ldy", zp(SV2)), I("lda", zp(SV))};
                qflags(ops);
            } else if (mn == "stq" && ind) {   // (A, X, Y and the flags kept)
                if (nzLive) ops.push_back(I("php"));
                for (Op o : {I("sta", zp(SV)), I("sty", zp(SV2)), I("ldy", zp(ZR)), I("sta", iy), I("iny"),
                             I("txa"), I("sta", iy), I("iny"), I("lda", zp(SV2)), I("sta", iy), I("iny"),
                             I("lda", zp(ZR)), I("sta", iy), I("ldy", zp(SV2)), I("lda", zp(SV))})
                    ops.push_back(o);
                if (nzLive) ops.push_back(I("plp"));
            } else if (mn == "ldq" && mem) {
                ops = {I("lda", plus(m, 3)), I("sta", zp(ZR)), I("ldy", plus(m, 2)), I("ldx", plus(m, 1)),
                       I("lda", orig(m))};
                qflags(ops);
            } else if (mn == "stq" && mem) {   // (A and the flags kept)
                ops = {I("sta", orig(m)), I("stx", plus(m, 1)), I("sty", plus(m, 2))};
                if (nzLive) ops.push_back(I("php"));
                ops.push_back(I("lda", zp(ZR)));
                ops.push_back(I("sta", plus(m, 3)));
                ops.push_back(I("lda", orig(m)));
                if (nzLive) ops.push_back(I("plp"));
            } else if ((mn == "adcq" || mn == "sbcq" || mn == "andq" || mn == "oraq" || mn == "eorq") && mem) {
                std::string op = mn.substr(0, 3);
                ops = {I(op, orig(m)), I("sta", zp(SV)),
                       I("txa"), I(op, plus(m, 1)), I("tax"),
                       I("tya"), I(op, plus(m, 2)), I("tay"),
                       I("lda", zp(ZR)), I(op, plus(m, 3)), I("sta", zp(ZR)),
                       I("lda", zp(SV))};
                qflags(ops);
            } else if ((mn == "cpq" || mn == "cmpq") && mem) {   // C, Z, N of Q - operand (V changed)
                std::string l = newLabel();
                ops = {I("sta", zp(SV)), I("sec"), I("sbc", orig(m)), I("sta", zp(SV2)),
                       I("txa"), I("sbc", plus(m, 1)), I("ora", zp(SV2)), I("sta", zp(SV2)),
                       I("tya"), I("sbc", plus(m, 2)), I("ora", zp(SV2)), I("sta", zp(SV2)),
                       I("lda", zp(ZR)), I("sbc", plus(m, 3)), br("bne", l),
                       I("lda", zp(SV2)), br("beq", l), I("lda", imm("1")), L(l),
                       I("php"), I("lda", zp(SV)), I("plp")};
            } else if (mn == "inq" && mem) {
                std::string l = newLabel();
                ops = {I("inc", orig(m)), br("bne", l), I("inc", plus(m, 1)), br("bne", l), I("inc", plus(m, 2)),
                       br("bne", l), I("inc", plus(m, 3)), L(l)};
                qflagsMem(ops);
            } else if (mn == "deq" && mem) {
                std::string l = newLabel(), l2 = newLabel(), l3 = newLabel();
                ops = {I("sta", zp(SV)), I("lda", orig(m)), br("bne", l), I("lda", plus(m, 1)), br("bne", l2),
                       I("lda", plus(m, 2)), br("bne", l3), I("dec", plus(m, 3)), L(l3),
                       I("dec", plus(m, 2)), L(l2), I("dec", plus(m, 1)), L(l), I("dec", orig(m)),
                       I("lda", zp(SV))};
                qflagsMem(ops);
            } else if ((mn == "aslq" || mn == "rolq") && mem) {
                ops = {I(mn.substr(0, 3), orig(m)), I("rol", plus(m, 1)), I("rol", plus(m, 2)), I("rol", plus(m, 3))};
                qflagsMem(ops);
            } else if ((mn == "lsrq" || mn == "rorq") && mem) {
                ops = {I(mn.substr(0, 3), plus(m, 3)), I("ror", plus(m, 2)), I("ror", plus(m, 1)), I("ror", orig(m))};
                qflagsMem(ops);
            } else if (mn == "asrq" && mem) {
                ops = {I("sta", zp(SV)), I("lda", plus(m, 3)), I("cmp", imm("$80")), I("ror", plus(m, 3)),
                       I("ror", plus(m, 2)), I("ror", plus(m, 1)), I("ror", orig(m)), I("lda", zp(SV))};
                qflagsMem(ops);
            } else if ((mn == "aslq" || mn == "rolq") && acc) {
                Op A{"", AM::ACCUMULATOR, -1, "", ""};
                ops = {I(mn.substr(0, 3), A), I("sta", zp(SV)), I("txa"), I("rol", A), I("tax"),
                       I("tya"), I("rol", A), I("tay"), I("rol", zp(ZR)), I("lda", zp(SV))};
                qflags(ops);
            } else if ((mn == "lsrq" || mn == "rorq" || mn == "asrq") && acc) {
                Op A{"", AM::ACCUMULATOR, -1, "", ""};
                ops = {I("sta", zp(SV))};
                if (mn == "asrq") { ops.push_back(I("lda", zp(ZR))); ops.push_back(I("cmp", imm("$80"))); ops.push_back(I("ror", zp(ZR))); }
                else ops.push_back(I(mn.substr(0, 3), zp(ZR)));
                for (Op o : {I("tya"), I("ror", A), I("tay"), I("txa"), I("ror", A), I("tax"), I("ror", zp(SV)),
                             I("lda", zp(SV))})
                    ops.push_back(o);
                qflags(ops);
            } else if (mn == "inq" && acc) {
                std::string l = newLabel();
                ops = {I("clc"), I("adc", imm("1")), br("bne", l), I("inx"), br("bne", l), I("iny"), br("bne", l),
                       I("inc", zp(ZR)), L(l)};
                if (live(i, FC | FV)) {   // (inq keeps C and V: the flags back, N/Z after)
                    ops.insert(ops.begin(), I("php"));
                    ops.push_back(I("plp"));
                }
                qflags(ops);
            } else if (mn == "deq" && acc) {
                std::string l = newLabel(), l2 = newLabel(), l3 = newLabel();
                ops = {I("sta", zp(SV)), I("lda", zp(SV)), br("bne", l), I("txa"), br("bne", l2), I("tya"),
                       br("bne", l3), I("dec", zp(ZR)), L(l3), I("dey"), L(l2), I("dex"), L(l), I("dec", zp(SV)),
                       I("lda", zp(SV))};
                qflags(ops);
            } else {
                return;   // (check6502 says so)
            }
            replace(ops);
        };

        if (mn == "bra") {
            replace({I("jmp", orig(AM::ABSOLUTE))});
        } else if ((mn.rfind("bbr", 0) == 0 || mn.rfind("bbs", 0) == 0) && mn.size() == 4 && isdigit((unsigned char)mn[3])) {
            // bbr<n> / bbs<n> zp, target: bit 7 with bit (N), bit 6 (V), the
            // others through a register (the flags kept when they are read)
            int bit = mn[3] - '0';
            bool set = mn[2] == 's';
            Op target{"", AM::RELATIVE, st->instr.bitBranchTokenIndex, st->instr.bitBranchTarget, ""};
            auto branch = [&](const char* b) { Op o = target; o.mn = b; return o; };
            Op byte = orig(AM::BASE_PAGE);
            const bool flagsLive = live(i, FLAGS);
            if ((bit == 7 || bit == 6) && !live(i, FN | FZ | FV)) {
                replace({I("bit", byte), branch(bit == 7 ? (set ? "bmi" : "bpl") : (set ? "bvs" : "bvc"))});
            } else {
                // through A (saved in $03 when it is read): and #bit; the
                // caller's flags back on both paths when they are read
                std::vector<Op> ops;
                if (flagsLive) ops.push_back(I("php"));
                bool save = live(i, RA);
                if (save) ops.push_back(I("sta", zp(SV)));
                ops.push_back(I("lda", byte));
                ops.push_back(I("and", imm(std::to_string(1 << bit))));
                if (save) {   // (A back, the test's Z kept)
                    ops.push_back(I("php"));
                    ops.push_back(I("lda", zp(SV)));
                    ops.push_back(I("plp"));
                }
                if (flagsLive) {
                    std::string stay = newLabel();
                    ops.push_back(br(set ? "beq" : "bne", stay));
                    ops.push_back(I("plp"));
                    ops.push_back(I("jmp", Op{"", AM::ABSOLUTE, st->instr.bitBranchTokenIndex, st->instr.bitBranchTarget, ""}));
                    ops.push_back(L(stay));
                    ops.push_back(I("plp"));
                } else {
                    ops.push_back(branch(set ? "bne" : "beq"));
                }
                replace(ops);
            }
        } else if (mn == "ldz") {
            withTemp(absX || bpX ? "ay" : "xya", true, [&](char t) {
                return std::vector<Op>{I(ld(t), orig(m)), I(stv(t), zp(ZR))};
            });
        } else if (mn == "stz") {
            withTemp(absX ? "a" : bpX ? "ay" : "xya", false, [&](char t) {
                return std::vector<Op>{I(ld(t), zp(ZR)), I(stv(t), orig(m))};
            });
        } else if (mn == "taz") {
            std::vector<Op> ops{I("sta", zp(ZR))};
            if (nzLive) ops.push_back(I("ora", imm("0")));
            replace(ops);
        } else if (mn == "tza") {
            replace({I("lda", zp(ZR))});
        } else if (mn == "inz" || mn == "dez") {
            replace({I(mn == "inz" ? "inc" : "dec", zp(ZR))});
        } else if (mn == "cpz") {
            withTemp("xya", true, [&](char t) { return std::vector<Op>{I(ld(t), zp(ZR)), I(cp(t), orig(m))}; });
        } else if (mn == "phz" || mn == "phx" || mn == "phy") {
            Op load = mn == "phz" ? I("lda", zp(ZR)) : I(mn == "phx" ? "txa" : "tya");
            pushes({{load}});
        } else if (mn == "plz") {
            pull({I("sta", zp(ZR))});
        } else if (mn == "plx" || mn == "ply") {
            pull({I(mn == "plx" ? "tax" : "tay")});
        } else if ((mn == "inc" || mn == "dec") && (m == AM::ACCUMULATOR || m == AM::IMPLIED)) {
            bool inc = mn == "inc";
            if (!live(i, FC | FV))
                replace({I(inc ? "clc" : "sec"), I(inc ? "adc" : "sbc", imm("1"))});
            else if (char t = deadReg("xy"))
                replace({I(std::string("ta") + t), I(std::string(inc ? "in" : "de") + t), I(std::string("t") + t + "a")});
            else
                replace({I("sta", zp(SV)), I(mn, zp(SV)), I("lda", zp(SV))});
        } else if (mn == "neg" && (m == AM::ACCUMULATOR || m == AM::IMPLIED)) {
            if (!live(i, FC | FV))
                replace({I("eor", imm("$FF")), I("clc"), I("adc", imm("1"))});
            else
                replace({I("eor", imm("$FF")), I("sta", zp(SV)), I("inc", zp(SV)), I("lda", zp(SV))});
        } else if (mn == "asr") {
            if (m == AM::ACCUMULATOR || m == AM::IMPLIED)
                replace({I("cmp", imm("$80")), I("ror", Op{"", AM::ACCUMULATOR, -1, "", ""})});
            else
                withTemp(absX || bpX ? "ay" : "axy", true, [&](char t) {
                    return std::vector<Op>{I(ld(t), orig(m)), I(cp(t), imm("$80")), I("ror", orig(m))};
                });
        } else if (mn == "inw") {
            if (live(i, FN)) continue;   // (N from the high byte: not lowered, check6502 says so)
            std::string l = newLabel();
            replace({I("inc", orig(m)), br("bne", l), I("inc", plus(m, 1)), L(l)});
        } else if (mn == "dew") {
            if (live(i, FN)) continue;
            bool zLive = live(i, FZ);
            std::string l = newLabel();
            withTemp(zLive ? "a" : "xya", zLive, [&](char t) {
                std::vector<Op> ops{I(ld(t), orig(m)), br("bne", l), I("dec", plus(m, 1)), L(l), I("dec", orig(m))};
                if (zLive) { ops.push_back(I("lda", orig(m))); ops.push_back(I("ora", plus(m, 1))); }
                return ops;
            });
        } else if (mn == "asw" || mn == "row") {
            if (live(i, FZ)) continue;   // (Z from the word)
            replace({I(mn == "asw" ? "asl" : "rol", orig(m)), I("rol", plus(m, 1))});
        } else if (mn == "phw") {
            if (m == AM::IMMEDIATE || m == AM::IMMEDIATE16)
                pushes({{I("lda", byteOf(false))}, {I("lda", byteOf(true))}});
            else
                pushes({{I("lda", orig(m))}, {I("lda", plus(m, 1))}});
        } else if (mn == "tsy") {
            replace({I("ldy", imm("1"))});   // (the stack's page)
        } else if (mn == "tys" || mn == "cle" || mn == "see" || mn == "tab") {
            replace({});                     // (an 8-bit stack in page 1; the base page is page 0)
        } else if (mn == "tba") {
            replace({I("lda", imm("0"))});
        } else if ((mn == "stx" && (m == AM::ABSOLUTE_Y)) || (mn == "sty" && m == AM::ABSOLUTE_X)) {
            if (st->size == 2) continue;     // (the base-page form: the 6502's)
            withTemp("a", false, [&](char) {
                return std::vector<Op>{I(mn == "stx" ? "txa" : "tya"), I("sta", orig(m))};
            });
        } else if (mn.size() == 4 && (mn.rfind("smb", 0) == 0 || mn.rfind("rmb", 0) == 0) && mn[3] >= '0' &&
                   mn[3] <= '7' && m == AM::BASE_PAGE) {
            // (A and the flags kept)
            int bit = 1 << (mn[3] - '0');
            std::string mask = "$" + std::string(1, "0123456789ABCDEF"[(mn[0] == 's' ? bit : ~bit & 0xFF) >> 4]) +
                               std::string(1, "0123456789ABCDEF"[(mn[0] == 's' ? bit : ~bit & 0xFF) & 15]);
            replace({I("php"), I("sta", zp(SV)), I("lda", orig(m)), I(mn[0] == 's' ? "ora" : "and", imm(mask)),
                     I("sta", orig(m)), I("lda", zp(SV)), I("plp")});
        } else if (mn == "bit" && m == AM::IMMEDIATE) {
            // Z from A AND the value; N and V kept (here: N from the AND)
            if (live(i, FN)) continue;
            if (!live(i, RA)) replace({I("and", orig(m))});
            else replace({I("sta", zp(SV)), I("and", orig(m)), I("php"), I("lda", zp(SV)), I("plp")});
        } else if (mn == "bit" && (m == AM::ABSOLUTE_X || m == AM::BASE_PAGE_X)) {
            // (the 65C02's): the byte through $04, A kept; N, V from it, Z
            // from A AND it, C kept
            replace({I("sta", zp(SV)), I("lda", orig(m)), I("sta", zp(SV2)), I("lda", zp(SV)), I("bit", zp(SV2))});
        } else if (mn == "jmp" && m == AM::ABSOLUTE_X_INDIRECT) {
            // through a vector at $03/$04 (not across a page: the NMOS
            // jmp (abs)'s), A and the flags kept
            Op vec = zp(SV);
            vec.mode = AM::ABSOLUTE_INDIRECT;
            replace({I("php"), I("pha"), I("lda", orig(AM::ABSOLUTE_X)), I("sta", zp(SV)),
                     I("lda", plus(AM::ABSOLUTE_X, 1)), I("sta", zp(SV2)), I("pla"), I("plp"), I("jmp", vec)});
        } else if ((mn == "tsb" || mn == "trb") && !live(i, FN | FZ)) {
            std::vector<Op> ops{I("pha")};
            if (mn == "trb") ops.push_back(I("eor", imm("$FF")));
            ops.push_back(I(mn == "tsb" ? "ora" : "and", orig(m)));
            ops.push_back(I("sta", orig(m)));
            ops.push_back(I("pla"));
            replace(ops);
        } else if ((mn == "tsb" || mn == "trb") && !live(i, FN)) {
            // Z from A AND the old value (N from it too, V kept), A kept
            std::vector<Op> ops{I("sta", zp(SV)), I("and", orig(m)), I("php"), I("lda", zp(SV))};
            if (mn == "trb") ops.push_back(I("eor", imm("$FF")));
            ops.push_back(I(mn == "tsb" ? "ora" : "and", orig(m)));
            ops.push_back(I("sta", orig(m)));
            ops.push_back(I("lda", zp(SV)));
            ops.push_back(I("plp"));
            replace(ops);
        } else if (m == AM::BASE_PAGE_INDIRECT_Z && isQuad(mn)) {
            lowerQ();
        } else if (m == AM::BASE_PAGE_INDIRECT_Z) {
            // (zp),z: (zp),y with Y = Z ([zp],z, a far address, is refused:
            // check6502)
            static const std::set<std::string> sets = {"lda", "adc", "sbc", "and", "ora", "eor", "cmp"};
            bool setsFlags = sets.count(mn) > 0;
            if (!setsFlags && mn != "sta") continue;
            withTemp("y", setsFlags, [&](char) {
                return std::vector<Op>{I("ldy", zp(ZR)), I(mn, orig(AM::BASE_PAGE_INDIRECT_Y))};
            });
        } else if (mn == "ldq" && (m == AM::BASE_PAGE || m == AM::ABSOLUTE) && !nzLive) {
            replace({I("lda", plus(m, 3)), I("sta", zp(ZR)), I("ldy", plus(m, 2)), I("ldx", plus(m, 1)),
                     I("lda", orig(m))});
        } else if (mn == "ldq" && (m == AM::BASE_PAGE || m == AM::ABSOLUTE)) {
            // N from bit 31, Z from all 32 bits: the top byte's when it is not
            // 0, else 0 or 1 from the others' OR (N clear)
            std::string l1 = newLabel();
            replace({I("lda", plus(m, 3)), I("sta", zp(ZR)), br("bne", l1),
                     I("lda", orig(m)), I("ora", plus(m, 1)), I("ora", plus(m, 2)), br("beq", l1),
                     I("lda", imm("1")), L(l1), I("php"),
                     I("ldy", plus(m, 2)), I("ldx", plus(m, 1)), I("lda", orig(m)), I("plp")});
        } else if (mn == "stq" && (m == AM::BASE_PAGE || m == AM::ABSOLUTE)) {
            withTemp("xya", false, [&](char t) {
                std::vector<Op> ops{I("sta", orig(m)), I("stx", plus(m, 1)), I("sty", plus(m, 2)),
                                    I(ld(t), zp(ZR)), I(stv(t), plus(m, 3))};
                return ops;
            });
        } else if (isQuad(mn)) {
            lowerQ();
        }
    }
    for (auto p = pending.rbegin(); p != pending.rend(); ++p) {
        size_t i = p->first;
        S* st = statements[i].get();
        std::vector<std::unique_ptr<S>> made;
        for (const Op& o : p->second) {
            auto s = std::make_unique<S>();
            s->line = st->line;
            s->sourceFile = st->sourceFile;
            s->sourceLine = st->sourceLine;
            s->asmFile = st->asmFile;
            s->segmentName = st->segmentName;
            s->localLabelScope = st->localLabelScope;
            s->scopePrefix = st->scopePrefix;
            s->procCtx = st->procCtx;
            s->bpIndex = st->bpIndex;
            s->noOpt = s->lowered6502 = true;
            if (!o.label.empty()) {
                s->type = S::DIRECTIVE;
                s->label = o.label;
            } else {
                s->type = S::INSTRUCTION;
                s->instr.mnemonic = o.mn;
                s->instr.mode = o.mode;
                s->instr.operand = o.text;
                s->instr.operandTokenIndex = o.tok;
                s->size = o.mode == AM::IMPLIED || o.mode == AM::ACCUMULATOR ? 1
                          : (o.mode == AM::ABSOLUTE || o.mode == AM::ABSOLUTE_X || o.mode == AM::ABSOLUTE_Y ||
                             o.mode == AM::ABSOLUTE_INDIRECT)
                                ? 3
                                : 2;
            }
            made.push_back(std::move(s));
        }
        // the original: a label statement now (or gone)
        st->type = S::DIRECTIVE;
        st->dir = Directive();
        st->instr = Instruction();
        st->size = 0;
        st->noOpt = st->lowered6502 = true;
        if (st->label.empty()) st->deleted = true;
        for (size_t k = 0; k < made.size(); ++k)
            statements.insert(statements.begin() + i + 1 + k, std::move(made[k]));
    }
    return !pending.empty();
}

// out-of-range branches (6502: 8-bit only): the opposite branch over a jmp
bool AssemblerParser::relaxBranches6502() {
    if (!cpu6502 || !lower6502_) return false;
    static const std::map<std::string, std::string> opposite = {{"bcc", "bcs"}, {"bcs", "bcc"}, {"beq", "bne"},
                                                                {"bne", "beq"}, {"bmi", "bpl"}, {"bpl", "bmi"},
                                                                {"bvc", "bvs"}, {"bvs", "bvc"}};
    bool changed = false;
    for (size_t i = 0; i < statements.size(); ++i) {
        S* st = statements[i].get();
        if (st->deleted || st->type != S::INSTRUCTION || st->size <= 2) continue;
        std::string mn = lower(st->instr.mnemonic);
        auto it = opposite.find(mn);
        if (it == opposite.end()) continue;
        std::string l = "__l65_" + std::to_string(tailDedupCounter++) + "_far";
        auto mk = [&](S::Type ty) {
            auto s = std::make_unique<S>();
            s->type = ty;
            s->line = st->line;
            s->sourceFile = st->sourceFile;
            s->sourceLine = st->sourceLine;
            s->asmFile = st->asmFile;
            s->segmentName = st->segmentName;
            s->localLabelScope = st->localLabelScope;
            s->scopePrefix = st->scopePrefix;
            s->procCtx = st->procCtx;
            s->noOpt = s->lowered6502 = true;
            return s;
        };
        auto jmp = mk(S::INSTRUCTION);
        jmp->instr.mnemonic = "jmp";
        jmp->instr.mode = AM::ABSOLUTE;
        jmp->instr.operand = st->instr.operand;
        jmp->instr.operandTokenIndex = st->instr.operandTokenIndex;
        jmp->size = 3;
        auto lbl = mk(S::DIRECTIVE);
        lbl->label = l;
        st->instr.mnemonic = it->second;
        st->instr.operand = l;
        st->instr.operandTokenIndex = addNameToken(l);
        st->size = 2;
        st->noOpt = st->lowered6502 = true;
        statements.insert(statements.begin() + i + 1, std::move(jmp));
        statements.insert(statements.begin() + i + 2, std::move(lbl));
        i += 2;
        changed = true;
    }
    return changed;
}

// -fundocumented (#1241): pairs of 6502 instructions that one stable undocumented instruction does
// exactly (or, for sbx, but for V, which must be dead):
//   lda m / tax, ldx m / txa      -> lax m
//   dec m / cmp m                 -> dcp m        inc m / sbc m -> isc m
//   asl m / ora m                 -> slo m        rol m / and m -> rla m
//   lsr m / eor m                 -> sre m        ror m / adc m -> rra m
//   txa / sec / sbc #n / tax      -> txa / sbx #n / txa  (V dead)
// Runs when the layout has settled (as relaxBranches6502); one rewrite a statement, so pass 2 lays out
// again. The second statement of a pair has no label (nothing branches between them).
bool AssemblerParser::peepUndoc6502() {
    if (!cpu6502 || !lower6502_ || !undocPeep6502_ || !AssemblerOpcodeDatabase::undocumented()) return false;
    std::map<std::string, size_t> labels;
    for (size_t i = 0; i < statements.size(); ++i)
        if (!statements[i]->deleted && !statements[i]->label.empty()) labels[statements[i]->label] = i;
    // the next instruction after i, with no label, data or anything else between (npos: none)
    auto next = [&](size_t i) -> size_t {
        for (size_t j = i + 1; j < statements.size(); ++j) {
            const S& s = *statements[j];
            if (s.deleted) continue;
            if (!s.label.empty()) return std::string::npos;   // (a label on its own line too: a branch target)
            if (s.type == S::NONE) continue;
            if (s.type != S::INSTRUCTION) return std::string::npos;
            return j;
        }
        return std::string::npos;
    };
    auto usable = [](const S& s) {
        return s.type == S::INSTRUCTION && !s.deleted && !s.selfModified && !s.hyperTrap && (!s.noOpt || s.lowered6502);
    };
    auto mn = [](const S& s) { return lower(s.instr.mnemonic); };
    auto sameOperand = [](const S& a, const S& b) { return a.instr.mode == b.instr.mode && a.instr.operand == b.instr.operand; };
    auto rmwMode = [](AM m) {   // dcp isc slo rla sre rra: zp, zp,x, abs, abs,x (as dec / inc / asl ... have)
        return m == AM::BASE_PAGE || m == AM::BASE_PAGE_X || m == AM::ABSOLUTE || m == AM::ABSOLUTE_X;
    };
    auto become = [&](S& s, const char* m) {
        s.instr.mnemonic = m;
        s.lowered6502 = true;
        s.noOpt = true;
    };
    bool changed = false;
    for (size_t i = 0; i < statements.size(); ++i) {
        S& a = *statements[i];
        if (!usable(a)) continue;
        const size_t j = next(i);
        if (j == std::string::npos || !usable(*statements[j])) continue;
        S& b = *statements[j];
        const std::string ma = mn(a), mb = mn(b);
        const AM m = a.instr.mode;
        // lax: zp, zp,y, abs, abs,y, (zp,x), (zp),y
        const bool laxMode = m == AM::BASE_PAGE || m == AM::BASE_PAGE_Y || m == AM::ABSOLUTE || m == AM::ABSOLUTE_Y ||
                             m == AM::BASE_PAGE_X_INDIRECT || m == AM::BASE_PAGE_INDIRECT_Y;
        if (((ma == "lda" && mb == "tax") || (ma == "ldx" && mb == "txa")) && laxMode) {
            become(a, "lax");
            b.deleted = true;
            changed = true;
            continue;
        }
        static const std::map<std::pair<std::string, std::string>, const char*> rmw = {
            {{"dec", "cmp"}, "dcp"}, {{"inc", "sbc"}, "isc"}, {{"asl", "ora"}, "slo"},
            {{"rol", "and"}, "rla"}, {{"lsr", "eor"}, "sre"}, {{"ror", "adc"}, "rra"}};
        if (auto it = rmw.find({ma, mb}); it != rmw.end() && rmwMode(m) && sameOperand(a, b)) {
            become(a, it->second);
            b.deleted = true;
            changed = true;
            continue;
        }
        // txa / sec / sbc #n / tax: X -= n (A as it was: X's new value), N Z C as sbc's; V not set
        if (ma == "txa" && mb == "sec") {
            const size_t k = next(j), l = k == std::string::npos ? k : next(k);
            if (l == std::string::npos || !usable(*statements[k]) || !usable(*statements[l])) continue;
            S& c = *statements[k];
            S& d = *statements[l];
            if (mn(c) != "sbc" || c.instr.mode != AM::IMMEDIATE || mn(d) != "tax") continue;
            if (liveAfter(statements, labels, l, FV)) continue;
            // txa (A = X, so A & X = X) / sbx #n / txa
            become(b, "sbx");
            b.instr.mode = AM::IMMEDIATE;
            b.instr.operand = c.instr.operand;
            b.instr.operandTokenIndex = c.instr.operandTokenIndex;
            become(d, "txa");
            c.deleted = true;
            changed = true;
        }
    }
    return changed;
}
