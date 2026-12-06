// IRBuilderFixed.cpp — fixed-point types (#72): __fixed(I, F), a signed
// integer of I + F bits (16 or 32) whose value is the integer / 2^F;
// __fixed8_8 and __fixed16_16 are __fixed(8,8) and __fixed(16,16). A type is
// named __fixedI_F inside cc45 and coded as (bits << 8) | F (0: not fixed).
// Constants are scaled when compiled; + - and comparisons are the integers';
// * and / scale (16 bits inline, 32 bits by __fx32_mul / __fx32_div of
// <fixed.h>); int, float and other fixed types convert to and from them
// (casts, assignments, initializers, arguments, returns, ?:).
#include "IRBuilder.hpp"
#include "Diagnostic.hpp"
#include "ConstEval.hpp"
#include "FixedType.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>

// "__fixedI_F" with I + F 16 or 32, I and F at least 1: its code
int IRBuilder::fixedFracOf(const std::string& typeName) {
    int f = 0, bits = fixedTypeBits(typeName, &f);
    return bits ? (bits << 8) | f : 0;
}

// as written in C: __fixed(I, F)
static std::string fixedShown(int code) {
    int bits = code >> 8, f = code & 0xFF;
    return "__fixed(" + std::to_string(bits - f) + ", " + std::to_string(f) + ")";
}

std::string IRBuilder::fixedTypeName(int code) {
    int bits = code >> 8, f = code & 0xFF;
    return "__fixed" + std::to_string(bits - f) + "_" + std::to_string(f);
}

// two operands' fixed types: the wider; of one width, the same one (-1: two
// different ones of one width, which need a cast)
int IRBuilder::fixedCombine(int a, int b) {
    if (!a) return b;
    if (!b) return a;
    if ((a >> 8) != (b >> 8)) return (a >> 8) > (b >> 8) ? a : b;
    return a == b ? a : -1;
}

IRBuilder::IRTypeInfo IRBuilder::fixedInfo(int code) {
    bool w32 = (code >> 8) == 32;
    return {w32 ? ir::Type::I32 : ir::Type::I16, fixedTypeName(code), true, ir::Type::VOID, w32 ? 4 : 2};
}

int IRBuilder::fixedFrac(Expression* e) {
    if (!e) return 0;
    IRTypeInfo ti = getExprTypeInfo(e);
    if (ti.type == ir::Type::PTR) return 0;
    return fixedFracOf(ti.typeName);
}

// A constant e as a fixed value: the integer, rounded to the nearest step
bool IRBuilder::fixedConstRaw(Expression* e, int code, int64_t& raw) {
    // ((__fixed8_8)1.5 and a fixed constant of the same type: the value inside)
    while (auto* c = dynamic_cast<CastExpression*>(e)) {
        if (c->pointerLevel || !fixedFracOf(c->targetType)) break;
        e = c->expression.get();
    }
    if (fixedFrac(e)) return false;                       // (a fixed variable)
    // (a float constant as it is: evalConstInt would drop its fraction)
    ConstValue cv;
    if (!ConstEval::eval(e, *this, cv)) return false;
    double v;
    if (cv.isFloat()) v = cv.fvalue;
    else if (cv.isInt()) v = (double)cv.intValue();
    else return false;
    int bits = code >> 8, frac = code & 0xFF;
    double scaled = std::round(v * std::ldexp(1.0, frac));
    // (out of the type's range: a warning; the integer wraps)
    double lim = std::ldexp(1.0, bits - 1);
    if (scaled >= lim || scaled < -lim) {
        long r = (long)std::ldexp(1.0, bits - 1 - frac);
        warnings_.push_back(formatDiagnostic(e->sourceFile, e->line, e->column, Severity::Warning,
            "the constant does not fit " + fixedShown(code) + " (-" + std::to_string(r) + " to below " +
            std::to_string(r) + "): it wraps"));
    }
    raw = (int64_t)scaled & (bits == 32 ? 0xFFFFFFFFLL : 0xFFFFLL);
    return true;
}

ir::Operand IRBuilder::fixedOp(ir::Op op, ir::Operand a, ir::Operand b, ir::Type t, const ir::SourceLoc& sl) {
    ir::Inst i;
    i.op = op;
    i.dest = allocVreg(t);
    i.resultType = t;
    i.src1 = a;
    i.src2 = b;
    i.loc = sl;
    emit(i);
    return i.dest;
}

// a float constant (FCONST)
static ir::Inst floatConst(ir::Operand dest, double d, const ir::SourceLoc& sl) {
    ir::Inst k;
    k.op = ir::Op::FCONST;
    k.dest = dest;
    k.resultType = ir::Type::F32;
    int64_t bits;
    std::memcpy(&bits, &d, sizeof bits);
    k.src1 = ir::Operand::imm(bits, ir::Type::F32);
    k.loc = sl;
    return k;
}

// a signed integer shifted toward 0 by n bits (a negative one gets 2^n - 1
// added first: the sign spread over the word, masked)
ir::Operand IRBuilder::fixedShiftDown(ir::Operand v, int n, ir::Type t, const ir::SourceLoc& sl) {
    if (n <= 0) return v;
    int bits = 8 * ir::typeSize(t);
    ir::Operand sign = fixedOp(ir::Op::ASR, v, ir::Operand::imm(bits - 1, t), t, sl);
    ir::Operand bias = fixedOp(ir::Op::AND, sign, ir::Operand::imm((int64_t)((1ULL << n) - 1), t), t, sl);
    ir::Operand adj = fixedOp(ir::Op::ADD, v, bias, t, sl);
    return fixedOp(ir::Op::ASR, adj, ir::Operand::imm(n, t), t, sl);
}

// e as a fixed value of type code: its integer (I16 / I32)
ir::Operand IRBuilder::fixedValue(Expression* e, int code, const ir::SourceLoc& sl) {
    int bits = code >> 8, frac = code & 0xFF;
    ir::Type t = bits == 32 ? ir::Type::I32 : ir::Type::I16;
    int64_t raw;
    if (fixedConstRaw(e, code, raw)) return ir::Operand::imm(raw, t);
    int from = fixedFrac(e);
    IRTypeInfo ti = getExprTypeInfo(e);
    e->accept(*this);
    ir::Operand v = lastValue_;
    if (from == code) return emitCast(v, t, true);
    if (from) {
        // another fixed type: in 32 bits, its fraction to this one's
        int ff = from & 0xFF;
        v = emitCast(v, ir::Type::I32, true);
        if (frac > ff) v = fixedOp(ir::Op::SHL, v, ir::Operand::imm(frac - ff, ir::Type::I32), ir::Type::I32, sl);
        else if (ff > frac) v = fixedShiftDown(v, ff - frac, ir::Type::I32, sl);
        return emitCast(v, t, true);
    }
    if (v.type == ir::Type::F32) {
        // a float: times 2^frac, to an integer
        ir::Operand k = allocVreg(ir::Type::F32);
        emit(floatConst(k, std::ldexp(1.0, frac), sl));
        ir::Operand f = fixedOp(ir::Op::FMUL, v, k, ir::Type::F32, sl);
        return emitCast(f, t, true);
    }
    // an integer: in the fixed type's width (by its signedness), shifted up
    v = emitCast(v, t, ti.isSigned);
    return fixedOp(ir::Op::SHL, v, ir::Operand::imm(frac, t), t, sl);
}

// The fixed integer raw (type code) as type t: a float, or an integer (the
// fraction dropped, toward 0 as a float's cast does)
ir::Operand IRBuilder::fixedTo(ir::Operand raw, int code, ir::Type t, bool isSigned, const ir::SourceLoc& sl) {
    int frac = code & 0xFF;
    ir::Type ft = (code >> 8) == 32 ? ir::Type::I32 : ir::Type::I16;
    raw = emitCast(raw, ft, true);
    if (t == ir::Type::F32) {
        ir::Operand f = emitCast(raw, ir::Type::F32, true);
        ir::Operand k = allocVreg(ir::Type::F32);
        emit(floatConst(k, std::ldexp(1.0, -frac), sl));
        return fixedOp(ir::Op::FMUL, f, k, ir::Type::F32, sl);
    }
    (void)isSigned;
    return emitCast(fixedShiftDown(raw, frac, ft, sl), t, true);
}

// The fixed-point arithmetic of a binary operation (true: lastValue_ is
// its value); not one of fixed operands: false
bool IRBuilder::emitFixedBinary(BinaryOperation& node) {
    const std::string& op = node.op;
    int fl = fixedFrac(node.left.get()), fr = fixedFrac(node.right.get());
    if (!fl && !fr) return false;
    // (a pointer or a struct on the other side: not fixed arithmetic)
    IRTypeInfo li = getExprTypeInfo(node.left.get()), ri = getExprTypeInfo(node.right.get());
    if (li.type == ir::Type::PTR || ri.type == ir::Type::PTR) return false;
    bool arith = op == "+" || op == "-" || op == "*" || op == "/";
    bool cmp = op == "<" || op == ">" || op == "<=" || op == ">=" || op == "==" || op == "!=";
    if (!arith && !cmp) {
        if (op == "<<" || op == ">>" || op == "&&" || op == "||" || op == ",") return false;   // (the integer's)
        errors_.push_back(formatDiagnostic(node.sourceFile, node.line, node.column, Severity::Error,
            "'" + op + "' is not defined on fixed-point values"));
        lastValue_ = ir::Operand::imm(0, ir::Type::I16);
        return true;
    }
    int code = fixedCombine(fl, fr);
    if (code < 0) {
        errors_.push_back(formatDiagnostic(node.sourceFile, node.line, node.column, Severity::Error,
            fixedShown(fl) + " and " + fixedShown(fr) + " in one operation: cast one to the other"));
        lastValue_ = ir::Operand::imm(0, ir::Type::I16);
        return true;
    }
    int bits = code >> 8, frac = code & 0xFF;
    ir::Type t = bits == 32 ? ir::Type::I32 : ir::Type::I16;
    ir::SourceLoc sl = loc(node);
    // fixed * integer, fixed / integer: the integer times / over the fixed
    // value's integer (exact, nothing scaled: -160 * step with step in
    // __fixed(4, 28) does not make -160 a __fixed(4, 28) first)
    auto isInteger = [&](const IRTypeInfo& ti, Expression* e) {
        ConstValue cv;   // (-0.5 is not one, whatever its type says)
        if (ConstEval::eval(e, *this, cv) && cv.isFloat()) return false;
        return !fixedFrac(e) && (ti.type == ir::Type::I8 || ti.type == ir::Type::I16 || ti.type == ir::Type::I32) &&
               !structOf(ti.typeName);
    };
    bool intRight = isInteger(ri, node.right.get()), intLeft = isInteger(li, node.left.get());
    if ((op == "*" && (intRight || intLeft)) || (op == "/" && intRight)) {
        Expression* fx = intRight ? node.left.get() : node.right.get();
        Expression* n = intRight ? node.right.get() : node.left.get();
        bool nSigned = (intRight ? ri : li).isSigned;
        ir::Operand a = fixedValue(fx, code, sl);
        int64_t c;
        ir::Operand b;
        if (evalConstInt(n, c)) b = ir::Operand::imm(c, t);
        else {
            n->accept(*this);
            b = emitCast(lastValue_, t, nSigned);
        }
        lastValue_ = fixedOp(op == "*" ? ir::Op::MUL : ir::Op::DIV, a, b, t, sl);
        lastValueSigned_ = true;
        return true;
    }
    // 32 bits, * and /: the library (the hardware multiplier / divider)
    if (bits == 32 && (op == "*" || op == "/")) {
        const char* fn = op == "*" ? "__fx32_mul" : "__fx32_div";
        if (!functionReturnTypes_.count(fn)) {
            errors_.push_back(formatDiagnostic(node.sourceFile, node.line, node.column, Severity::Error,
                std::string(fn) + " is not declared (#include <fixed.h>)"));
            lastValue_ = ir::Operand::imm(0, t);
            return true;
        }
        // __fx32_mul(a, b, F): a and b as the type (their integers)
        std::string tn = fixedTypeName(code);
        FunctionCall call(fn);
        call.line = node.line; call.column = node.column; call.sourceFile = node.sourceFile;
        auto la = std::make_unique<CastExpression>(tn, 0, true, std::move(node.left));
        auto ra = std::make_unique<CastExpression>(tn, 0, true, std::move(node.right));
        auto fa = std::make_unique<IntegerLiteral>(frac);
        for (Expression* c : {(Expression*)la.get(), (Expression*)ra.get(), (Expression*)fa.get()}) {
            c->line = node.line; c->column = node.column; c->sourceFile = node.sourceFile;
        }
        call.arguments.push_back(std::move(la));
        call.arguments.push_back(std::move(ra));
        call.arguments.push_back(std::move(fa));
        visit(call);
        // (the AST stays whole)
        node.left = std::move(static_cast<CastExpression*>(call.arguments[0].get())->expression);
        node.right = std::move(static_cast<CastExpression*>(call.arguments[1].get())->expression);
        lastValue_ = emitCast(lastValue_, ir::Type::I32, true);
        lastValueSigned_ = true;
        return true;
    }
    ir::Operand a = fixedValue(node.left.get(), code, sl);
    ir::Operand b = fixedValue(node.right.get(), code, sl);
    if (cmp) {
        ir::Op c = op == "<" ? ir::Op::CMP_LT : op == ">" ? ir::Op::CMP_GT : op == "<=" ? ir::Op::CMP_LE
                 : op == ">=" ? ir::Op::CMP_GE : op == "==" ? ir::Op::CMP_EQ : ir::Op::CMP_NE;
        lastValue_ = fixedOp(c, a, b, ir::Type::I8, sl);
        lastValueSigned_ = false;
        return true;
    }
    if (op == "+" || op == "-") {
        lastValue_ = fixedOp(op == "+" ? ir::Op::ADD : ir::Op::SUB, a, b, t, sl);
    } else if (op == "*") {
        // 16 bits: the 32-bit product, F bits down (toward 0)
        ir::Operand wa = emitCast(a, ir::Type::I32, true), wb = emitCast(b, ir::Type::I32, true);
        ir::Operand p = fixedOp(ir::Op::MUL, wa, wb, ir::Type::I32, sl);
        lastValue_ = emitCast(fixedShiftDown(p, frac, ir::Type::I32, sl), ir::Type::I16, true);
    } else {
        // 16 bits: (a << F) / b in 32 bits
        ir::Operand wa = emitCast(a, ir::Type::I32, true), wb = emitCast(b, ir::Type::I32, true);
        wa = fixedOp(ir::Op::SHL, wa, ir::Operand::imm(frac, ir::Type::I32), ir::Type::I32, sl);
        ir::Operand q = fixedOp(ir::Op::DIV, wa, wb, ir::Type::I32, sl);
        lastValue_ = emitCast(q, ir::Type::I16, true);
    }
    lastValueSigned_ = true;
    return true;
}

// e converted for a target of type targetType (pointer level ptr): wrapped
// in a cast when a fixed-point value meets another type (either way)
void IRBuilder::fixedConvertTo(std::unique_ptr<Expression>& e, const std::string& targetType, int ptr) {
    if (!e || ptr) return;
    int to = fixedFracOf(targetType), from = fixedFrac(e.get());
    if (to == from) return;
    if (!to && !from) return;
    if (to && dynamic_cast<InitializerList*>(e.get())) return;
    IRTypeInfo ti = getExprTypeInfo(e.get());
    if (ti.type == ir::Type::PTR || structOf(ti.typeName)) return;
    if (!to && structOf(targetType)) return;
    int line = e->line, col = e->column;
    std::string file = e->sourceFile;
    e = std::make_unique<CastExpression>(targetType, 0, true, std::move(e));
    e->line = line; e->column = col; e->sourceFile = file;
}

// ---------------------------------------------------------------------------
// BCD (#771): __bcd(D), D packed decimal digits (2, 4, 8: I8, I16, I32),
// unsigned, the low digits first. Integer constants are encoded when
// compiled; a run-time integer converts by __bin2bcd16/32, a BCD value to an
// integer only by a cast (__bcd2bin16/32); + - (and += -= ++ --) call
// <bcd.h>'s decimal-mode routines; comparisons are the bytes' (unsigned,
// right for packed BCD); other operators are errors.

static std::string bcdShown(int d) { return "__bcd(" + std::to_string(d) + ")"; }

static ir::Type bcdIrType(int d) { return d == 2 ? ir::Type::I8 : d == 4 ? ir::Type::I16 : ir::Type::I32; }

IRBuilder::IRTypeInfo IRBuilder::bcdInfo(int d) {
    return {bcdIrType(d), "__bcd" + std::to_string(d), false, ir::Type::VOID, d / 2};
}

int IRBuilder::bcdDigits(Expression* e) {
    if (!e) return 0;
    IRTypeInfo ti = getExprTypeInfo(e);
    if (ti.type == ir::Type::PTR) return 0;
    return bcdTypeDigits(ti.typeName);
}

// a constant (not a BCD value) encoded in d digits: raw; an error for a
// negative one or one of more digits (reported at e)
bool IRBuilder::bcdConstRaw(Expression* e, int d, int64_t& raw) {
    if (bcdDigits(e)) return false;
    int64_t c;
    if (!evalConstInt(e, c)) return false;
    int64_t lim = d == 2 ? 100 : d == 4 ? 10000 : 100000000;
    if (c < 0 || c >= lim) {
        errors_.push_back(formatDiagnostic(e->sourceFile, e->line, e->column, Severity::Error,
            std::to_string(c) + " does not fit " + bcdShown(d) + " (0 to " + std::to_string(lim - 1) + ")"));
        c = 0;
    }
    raw = 0;
    for (int s = 0; c; s += 4, c /= 10) raw |= (int64_t)(c % 10) << s;
    return true;
}

// fn(args...) called with the AST's expressions: its value in lastValue_
// (the expressions moved back after)
void IRBuilder::bcdCall(const char* fn, Expression& at, std::vector<std::unique_ptr<Expression>*> args) {
    FunctionCall call(fn);
    call.line = at.line; call.column = at.column; call.sourceFile = at.sourceFile;
    for (auto* a : args) call.arguments.push_back(std::move(*a));
    visit(call);
    for (size_t i = 0; i < args.size(); i++) *args[i] = std::move(call.arguments[i]);
}

// e as a d-digit BCD value: a constant encoded, a BCD value widened or narrowed
ir::Operand IRBuilder::bcdValue(Expression* e, int d) {
    int64_t raw;
    if (bcdConstRaw(e, d, raw)) return ir::Operand::imm(raw, bcdIrType(d));
    e->accept(*this);
    return emitCast(lastValue_, bcdIrType(d), false);
}

bool IRBuilder::emitBcdBinary(BinaryOperation& node) {
    const std::string& op = node.op;
    int dl = bcdDigits(node.left.get()), dr = bcdDigits(node.right.get());
    if (!dl && !dr) return false;
    IRTypeInfo li = getExprTypeInfo(node.left.get()), ri = getExprTypeInfo(node.right.get());
    if (li.type == ir::Type::PTR || ri.type == ir::Type::PTR) return false;
    if (op == "&&" || op == "||" || op == ",") return false;
    bool arith = op == "+" || op == "-";
    bool cmp = op == "<" || op == ">" || op == "<=" || op == ">=" || op == "==" || op == "!=";
    int d = std::max(dl, dr);
    ir::Type t = bcdIrType(d);
    if (!arith && !cmp) {
        errors_.push_back(formatDiagnostic(node.sourceFile, node.line, node.column, Severity::Error,
            "operator '" + op + "' on '" + bcdShown(d) + "' (BCD values have + - and comparisons)"));
        lastValue_ = ir::Operand::imm(0, t);
        return true;
    }
    // the other operand: a BCD value or an integer constant
    for (Expression* e : {node.left.get(), node.right.get()}) {
        int64_t c;
        if (bcdDigits(e) || evalConstInt(e, c)) continue;
        errors_.push_back(formatDiagnostic(e->sourceFile, e->line, e->column, Severity::Error,
            "an integer with a '" + bcdShown(d) + "' value: convert it first ((" + bcdShown(d) + ")n)"));
        lastValue_ = ir::Operand::imm(0, t);
        return true;
    }
    ir::SourceLoc sl = loc(node);
    if (cmp) {
        ir::Operand a = bcdValue(node.left.get(), d), b = bcdValue(node.right.get(), d);
        ir::Op c = op == "<" ? ir::Op::CMP_LTU : op == ">" ? ir::Op::CMP_GTU : op == "<=" ? ir::Op::CMP_LEU
                 : op == ">=" ? ir::Op::CMP_GEU : op == "==" ? ir::Op::CMP_EQ : ir::Op::CMP_NE;
        lastValue_ = fixedOp(c, a, b, ir::Type::I8, sl);
        lastValueSigned_ = false;
        return true;
    }
    std::string fn = std::string(op == "+" ? "__bcd_add" : "__bcd_sub") + std::to_string(d * 4);
    if (!functionReturnTypes_.count(fn)) {
        errors_.push_back(formatDiagnostic(node.sourceFile, node.line, node.column, Severity::Error,
            fn + " is not declared (#include <bcd.h>)"));
        lastValue_ = ir::Operand::imm(0, t);
        return true;
    }
    // the operands as the type: casts (a constant encoded, a BCD value widened)
    std::string tn = "__bcd" + std::to_string(d);
    auto wrap = [&](std::unique_ptr<Expression>& e) {
        auto c = std::make_unique<CastExpression>(tn, 0, false, std::move(e));
        c->line = node.line; c->column = node.column; c->sourceFile = node.sourceFile;
        e = std::move(c);
    };
    wrap(node.left);
    wrap(node.right);
    bcdCall(fn.c_str(), node, {&node.left, &node.right});
    node.left = std::move(static_cast<CastExpression*>(node.left.get())->expression);
    node.right = std::move(static_cast<CastExpression*>(node.right.get())->expression);
    lastValue_ = emitCast(lastValue_, t, false);
    lastValueSigned_ = false;
    return true;
}

// (T)e with T or e BCD; false: neither
bool IRBuilder::emitBcdCast(CastExpression& node) {
    int to = bcdTypeDigits(node.targetType), from = bcdDigits(node.expression.get());
    if (!to && !from) return false;
    if (!to && isBoolType(node.targetType)) return false;   // ((_Bool)v: not zero)
    IRTypeInfo ti = getExprTypeInfo(node.expression.get());
    if (ti.type == ir::Type::PTR || structOf(node.targetType) || structOf(ti.typeName)) return false;
    ir::SourceLoc sl = loc(node);
    if (to) {
        ir::Type t = bcdIrType(to);
        if (from) {   // another BCD width: zero digits added, or the high ones dropped
            node.expression->accept(*this);
            lastValue_ = emitCast(lastValue_, t, false);
        } else if (int64_t raw; bcdConstRaw(node.expression.get(), to, raw)) {
            lastValue_ = ir::Operand::imm(raw, t);
        } else if (ti.type == ir::Type::F32) {
            errors_.push_back(formatDiagnostic(node.sourceFile, node.line, node.column, Severity::Error,
                "a float converted to '" + bcdShown(to) + "': convert it to an integer first"));
            lastValue_ = ir::Operand::imm(0, t);
        } else {
            // a run-time integer: its decimal digits (modulo 10^4 / 10^8)
            bool wide = to == 8 || ti.type == ir::Type::I32;
            const char* fn = wide ? "__bin2bcd32" : "__bin2bcd16";
            auto c = std::make_unique<CastExpression>(wide ? "long" : "int", 0, false, std::move(node.expression));
            c->line = node.line; c->column = node.column; c->sourceFile = node.sourceFile;
            node.expression = std::move(c);
            bcdCall(fn, node, {&node.expression});
            node.expression = std::move(static_cast<CastExpression*>(node.expression.get())->expression);
            lastValue_ = emitCast(lastValue_, t, false);
        }
        lastValueSigned_ = false;
        return true;
    }
    // a BCD value to an integer or a float: its value
    ir::Type t = mapType(node.targetType, 0);
    if (t != ir::Type::I8 && t != ir::Type::I16 && t != ir::Type::I32 && t != ir::Type::F32) return false;
    bcdCall(from == 8 ? "__bcd2bin32" : "__bcd2bin16", node, {&node.expression});
    lastValue_ = emitCast(lastValue_, t, false);
    lastValueSigned_ = node.isSigned;
    (void)sl;
    return true;
}

// ++ -- on a BCD lvalue (x = x + 1; the old value for a postfix one), - and
// ~ errors; false: not a BCD operand
bool IRBuilder::emitBcdUnary(UnaryOperation& node) {
    int d = bcdDigits(node.operand.get());
    if (!d) return false;
    const std::string& op = node.op;
    if (op == "-" || op == "~") {
        errors_.push_back(formatDiagnostic(node.sourceFile, node.line, node.column, Severity::Error,
            "operator '" + op + "' on '" + bcdShown(d) + "' (BCD values have + - and comparisons)"));
        lastValue_ = ir::Operand::imm(0, bcdIrType(d));
        return true;
    }
    bool post = op == "++_POST" || op == "--_POST";
    if (op != "++" && op != "--" && !post) return false;
    auto target = cloneSimpleExpr(node.operand.get());
    auto source = cloneSimpleExpr(node.operand.get());
    if (!target || !source) {
        errors_.push_back(formatDiagnostic(node.sourceFile, node.line, node.column, Severity::Error,
            "'" + op.substr(0, 2) + "' on a BCD lvalue with side effects: write x = x + 1"));
        lastValue_ = ir::Operand::imm(0, bcdIrType(d));
        return true;
    }
    ir::Operand old;
    if (post) {
        node.operand->accept(*this);
        old = allocVreg(bcdIrType(d));
        ir::Inst cp;
        cp.op = ir::Op::COPY;
        cp.dest = old;
        cp.resultType = bcdIrType(d);
        cp.src1 = emitCast(lastValue_, bcdIrType(d), false);
        cp.loc = loc(node);
        emit(cp);
    }
    auto one = std::make_unique<IntegerLiteral>(1);
    auto bin = std::make_unique<BinaryOperation>(op[0] == '+' ? "+" : "-", std::move(source), std::move(one));
    Assignment as(std::move(target), std::move(bin));
    for (Expression* x : {(Expression*)&as, as.target.get(), as.expression.get(),
                          static_cast<BinaryOperation*>(as.expression.get())->left.get(),
                          static_cast<BinaryOperation*>(as.expression.get())->right.get()}) {
        x->line = node.line; x->column = node.column; x->sourceFile = node.sourceFile;
    }
    visit(as);
    if (post) lastValue_ = old;
    lastValueSigned_ = false;
    return true;
}

// e converted for a target of type targetType: wrapped in a cast when a
// BCD target takes another value; a BCD value to another type is an error
// (a cast says it is meant)
void IRBuilder::bcdConvertTo(std::unique_ptr<Expression>& e, const std::string& targetType, int ptr) {
    if (!e || ptr) return;
    int to = bcdTypeDigits(targetType), from = bcdDigits(e.get());
    if (to == from) return;
    if (dynamic_cast<InitializerList*>(e.get())) return;
    IRTypeInfo ti = getExprTypeInfo(e.get());
    if (ti.type == ir::Type::PTR || structOf(ti.typeName) || structOf(targetType)) return;
    if (!to) {
        if (isBoolType(targetType)) return;
        if (!enumClassReported_.insert(e.get()).second) return;
        errors_.push_back(formatDiagnostic(e->sourceFile, e->line, e->column, Severity::Error,
            "a '" + bcdShown(from) + "' value converted to '" + (targetType.empty() ? "int" : targetType) +
            "' without a cast: write (" + (targetType.empty() ? "int" : targetType) + ")v for its value"));
        return;
    }
    int line = e->line, col = e->column;
    std::string file = e->sourceFile;
    e = std::make_unique<CastExpression>(targetType, 0, false, std::move(e));
    e->line = line; e->column = col; e->sourceFile = file;
}
