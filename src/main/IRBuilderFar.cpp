// IRBuilderFar.cpp — far pointers (#68): T __far *p holds a 28-bit address
// in 4 bytes, a scalar cc45 names "__farp T" (FarPointer.hpp). What it
// points to is read and written by FAR_LOAD / FAR_STORE (32-bit indirect
// addressing, [bp],z); *p, p[i], p->m and (far object).m are such far
// lvalues, &lvalue a far pointer; p ± n moves by elements, p - q counts them.
// A normal pointer converts to a far one (bank 0), a far one to a normal
// one by its low 16 bits.
//
// T __near *p is the same with a 1-byte offset into the program's base page
// ("__nearp T"): NEAR_LOAD / NEAR_STORE ($00,x), I8 address arithmetic (it
// stays in the page); converted to a normal or far pointer by NEAR_ADDR (the
// base page register B its high byte), to a near one from a normal pointer
// by its low byte. FarElem::near says which kind of pointer reached it.
#include "IRBuilder.hpp"
#include "Diagnostic.hpp"

static std::string farPtrName(const std::string& type, bool isSigned, bool near = false, int ptrLevel = 0) {
    return std::string(near ? "__nearp " : "__farp ") + (isSigned ? "signed " : "") + type +
           (ptrLevel ? " " + std::string(ptrLevel, '*') : "");
}

// The far or near pointer type of a value ("" for another type)
std::string IRBuilder::farTypeOf(Expression* e) {
    if (!farUsed_ || !e) return "";
    IRTypeInfo ti = getExprTypeInfo(e);
    if (ti.type == ir::Type::I32 && isFarPointerType(ti.typeName)) return ti.typeName;
    if (ti.type == ir::Type::I8 && isNearPointerType(ti.typeName)) return ti.typeName;
    return "";
}

// (a pointer to an array: "__farp T[N]...", the dimensions after the type,
// #347)
IRBuilder::FarElem IRBuilder::farPointeeOf(const std::string& farType) {
    FarElem el;
    el.type = farPointee(farType, &el.isSigned);
    el.near = isNearPointerType(farType);
    el.dims = farArrayDims(el.type);
    // a pointer pointee, "__farp T *" (#990): its levels
    while (!el.type.empty() && el.type.back() == '*') {
        el.ptrLevel++;
        el.type.pop_back();
        while (!el.type.empty() && el.type.back() == ' ') el.type.pop_back();
    }
    return el;
}

// A struct or union (not a pointer to one, not an array of them)
static bool farAggregate(const std::string& type, int ptrLevel, size_t dims) {
    return ptrLevel == 0 && dims == 0 && (type.rfind("struct ", 0) == 0 || type.rfind("union ", 0) == 0);
}

int IRBuilder::farElemSize(const FarElem& el) {
    int n = getTypeSize(el.type, el.ptrLevel);
    for (int d : el.dims) n *= d;
    return n;
}

// The type of a far lvalue's value: an array decays to a far pointer to its
// elements (T[R][C]: to its rows, "__farp T[C]", #347)
IRBuilder::IRTypeInfo IRBuilder::farElemInfo(const FarElem& el) {
    if (!el.dims.empty()) {
        std::string row = el.type;
        for (size_t d = 1; d < el.dims.size(); d++) row += "[" + std::to_string(el.dims[d]) + "]";
        if (el.near) return {ir::Type::I8, farPtrName(row, el.isSigned, true), false, ir::Type::VOID, 1};
        return {ir::Type::I32, farPtrName(row, el.isSigned), false, ir::Type::VOID, 4};
    }
    if (el.ptrLevel > 0) {
        IRTypeInfo t{ir::Type::PTR, el.type, el.isSigned, mapType(el.type, el.ptrLevel - 1), 2};
        t.ptrDepth = el.ptrLevel;
        return t;
    }
    return {mapType(el.type, 0), el.type, el.isSigned, ir::Type::VOID, getTypeSize(el.type, 0)};
}

// e's value as a 32-bit far address (an 8-bit near one)
ir::Operand IRBuilder::farValue(Expression* e, bool near) {
    bool saved = computeAddressOnly_;
    computeAddressOnly_ = false;
    e->accept(*this);
    computeAddressOnly_ = saved;
    return emitCast(lastValue_, near ? ir::Type::I8 : ir::Type::I32, false);
}

ir::Operand IRBuilder::farOffset(const ir::Operand& base, const ir::Operand& offset, bool subtract, ASTNode& at,
                                 bool near) {
    if (offset.isImm() && offset.immVal == 0) return base;
    ir::Type t = near ? ir::Type::I8 : ir::Type::I32;
    auto r = allocVreg(t);
    ir::Inst add;
    add.op = subtract ? ir::Op::SUB : ir::Op::ADD;
    add.dest = r;
    add.resultType = t;
    add.src1 = base;
    add.src2 = offset;
    add.inSeg = !near && !farSpan;
    add.loc = loc(at);
    emit(add);
    return r;
}

// An integer expression times an element size, as a 32-bit offset (8-bit:
// near)
ir::Operand IRBuilder::farScaled(Expression* index, int size, ASTNode& at, bool near) {
    bool saved = computeAddressOnly_;
    computeAddressOnly_ = false;
    index->accept(*this);
    computeAddressOnly_ = saved;
    ir::Type t = near ? ir::Type::I8 : ir::Type::I32;
    ir::Operand i = emitCast(lastValue_, t, getExprTypeInfo(index).isSigned);
    if (size == 1) return i;
    if (i.isImm()) return ir::Operand::imm(near ? (i.immVal * size) & 0xFF : i.immVal * size, t);
    auto r = allocVreg(t);
    ir::Inst mul;
    mul.op = ir::Op::MUL;
    mul.dest = r;
    mul.resultType = t;
    mul.src1 = i;
    mul.src2 = ir::Operand::imm(size, t);
    mul.loc = loc(at);
    emit(mul);
    return r;
}

// A __bank(n) variable (#69): kept in far memory, reached through its
// address in a hidden static global of the file (.dword <sym>, R_LINEAR32)
void IRBuilder::declareBanked(VariableDeclaration& node) {
    farUsed_ = true;
    BankedVar bv;
    bv.ref = "__fa_" + node.name;
    bv.elem.type = node.type;
    bv.elem.ptrLevel = node.pointerLevel;
    bv.elem.isSigned = node.isSigned;
    bv.elem.dims = node.arrayDims;
    if (!bankedVars_.count(node.name)) {
        ir::Module::GlobalVar ref;
        ref.name = bv.ref;
        ref.type = ir::Type::I32;
        ref.size = 4;
        ref.isStatic = true;
        ref.isConst = true;
        ref.hasInitValue = true;
        ref.initLabels.push_back("_" + node.name);
        ref.farLabel = true;
        module_.globals.push_back(ref);
    }
    bankedVars_[node.name] = bv;
}

// Whether e is an object reached through a far pointer: its element (and,
// with addr, the code computing its 32-bit address)
bool IRBuilder::farLvalue(Expression* e, FarElem& el, ir::Operand* addr) {
    if (!farUsed_ || !e) return false;
    if (auto* v = dynamic_cast<VariableReference*>(e)) {
        // a __bank(n) variable (not a local of the name)
        auto it = bankedVars_.find(v->name);
        if (it == bankedVars_.end() || locals_.count(v->name)) return false;
        el = it->second.elem;
        if (addr) {
            auto a = allocVreg(ir::Type::I32);
            ir::Inst ld;
            ld.op = ir::Op::LOAD;
            ld.dest = a;
            ld.resultType = ir::Type::I32;
            ld.src1 = ir::Operand::global(it->second.ref);
            ld.loc = loc(*e);
            emit(ld);
            *addr = a;
        }
        return true;
    }
    if (auto* u = dynamic_cast<UnaryOperation*>(e); u && u->op == "*") {
        std::string ft = farTypeOf(u->operand.get());
        if (ft.empty()) return false;
        el = farPointeeOf(ft);
        if (addr) *addr = farValue(u->operand.get(), el.near);
        return true;
    }
    if (auto* a = dynamic_cast<ArrayAccess*>(e)) {
        std::string ft = farTypeOf(a->arrayExpr.get());
        Expression* base = a->arrayExpr.get();
        Expression* index = a->indexExpr.get();
        if (ft.empty()) {   // (i[p])
            ft = farTypeOf(a->indexExpr.get());
            std::swap(base, index);
        }
        if (ft.empty()) return false;
        el = farPointeeOf(ft);
        if (addr) {
            ir::Operand b = farValue(base, el.near);
            *addr = farOffset(b, farScaled(index, farElemSize(el), *e, el.near), false, *e, el.near);
        }
        return true;
    }
    if (auto* m = dynamic_cast<MemberAccess*>(e)) {
        std::string sname;
        ir::Operand ba;
        bool near;
        if (m->isArrow) {
            std::string ft = farTypeOf(m->structExpr.get());
            if (ft.empty()) return false;
            sname = farPointee(ft);
            near = isNearPointerType(ft);
            if (addr) ba = farValue(m->structExpr.get(), near);
        } else {
            FarElem base;
            if (!farLvalue(m->structExpr.get(), base, addr ? &ba : nullptr)) return false;
            if (base.ptrLevel || !base.dims.empty()) return false;
            sname = base.type;
            near = base.near;
        }
        int off = 0;
        const IRMemberInfo* mi = findStructMember(getAggregateName(sname), m->memberName, off);
        if (!mi) return false;
        el.type = mi->type;
        el.ptrLevel = mi->pointerLevel;
        el.isSigned = mi->isSigned;
        el.dims = mi->arrayDims;
        el.bitWidth = mi->bitWidth;
        el.bitOffset = mi->bitOffset;
        el.near = near;
        if (addr) *addr = farOffset(ba, ir::Operand::imm(off + mi->offset, near ? ir::Type::I8 : ir::Type::I32), false,
                                    *e, near);
        return true;
    }
    return false;
}

// getExprTypeInfo of a far lvalue or of &lvalue
bool IRBuilder::farExprTypeInfo(Expression* e, IRTypeInfo& out) {
    if (!farUsed_) return false;
    FarElem el;
    if (farLvalue(e, el, nullptr)) {
        out = farElemInfo(el);
        // (an array: its size, as for a string literal; sizeof reads it)
        if (!el.dims.empty()) out.totalSize = farElemSize(el);
        return true;
    }
    if (auto* u = dynamic_cast<UnaryOperation*>(e); u && u->op == "&" && farLvalue(u->operand.get(), el, nullptr) &&
        (el.ptrLevel == 0 || el.dims.empty())) {
        if (el.near) out = {ir::Type::I8, farPtrName(el.type, el.isSigned, true, el.ptrLevel), false, ir::Type::VOID, 1};
        else out = {ir::Type::I32, farPtrName(el.type, el.isSigned, false, el.ptrLevel), false, ir::Type::VOID, 4};
        return true;
    }
    return false;
}

bool IRBuilder::farError(ASTNode& at, const std::string& msg) {
    errors_.push_back(formatDiagnostic(at.sourceFile, at.line, at.column, Severity::Error, msg));
    lastValue_ = ir::Operand::imm(0, ir::Type::I16);
    return true;
}

// The IR type a far object's value is moved in (a bit-field: its storage
// unit's; a struct or union: none, it is copied byte by byte)
ir::Type IRBuilder::farMoveType(const FarElem& el) {
    if (el.ptrLevel) return ir::Type::PTR;
    if (farAggregate(el.type, 0, el.dims.size())) return ir::Type::VOID;
    return mapType(el.type, 0);
}

// The value of the scalar far object at a (an integer, pointer, float or
// bit-field; #988)
ir::Operand IRBuilder::farLoadValue(const FarElem& el, const ir::Operand& a, ASTNode& at) {
    ir::Type t = farMoveType(el);
    auto d = allocVreg(t);
    ir::Inst ld;
    ld.op = el.near ? ir::Op::NEAR_LOAD : ir::Op::FAR_LOAD;
    ld.dest = d;
    ld.resultType = t;
    ld.src1 = a;
    ld.loc = loc(at);
    emit(ld);
    if (!el.bitWidth) return d;
    // a bit-field: taken out of its unit, a signed one sign-extended
    auto x = allocVreg(t);
    ir::Inst bf;
    bf.op = ir::Op::BFEXT;
    bf.dest = x;
    bf.resultType = t;
    bf.src1 = d;
    bf.args.push_back(ir::Operand::imm(el.bitOffset, ir::Type::I8));
    bf.args.push_back(ir::Operand::imm(el.bitWidth, ir::Type::I8));
    bf.loc = loc(at);
    emit(bf);
    int unitBits = 8 * ir::typeSize(t);
    if (!el.isSigned || el.bitWidth >= unitBits) return x;
    ir::Operand sh = ir::Operand::imm(unitBits - el.bitWidth, ir::Type::I8);
    auto up = allocVreg(t), down = allocVreg(t);
    ir::Inst shl;
    shl.op = ir::Op::SHL; shl.dest = up; shl.resultType = t; shl.src1 = x; shl.src2 = sh; shl.loc = loc(at);
    emit(shl);
    ir::Inst asr;
    asr.op = ir::Op::ASR; asr.dest = down; asr.resultType = t; asr.src1 = up; asr.src2 = sh; asr.loc = loc(at);
    emit(asr);
    return down;
}

// v stored into the scalar far object at a (a bit-field: merged into its
// unit, the unit read and written back)
void IRBuilder::farStoreValue(const FarElem& el, const ir::Operand& a, ir::Operand v, ASTNode& at) {
    ir::Type t = farMoveType(el);
    v = emitCast(v, t, el.isSigned);
    auto bin = [&](ir::Op op, const ir::Operand& x, const ir::Operand& y) {
        auto r = allocVreg(t);
        ir::Inst i;
        i.op = op; i.dest = r; i.resultType = t; i.src1 = x; i.src2 = y; i.loc = loc(at);
        emit(i);
        return r;
    };
    if (el.bitWidth) {
        int unitBits = 8 * ir::typeSize(t);
        uint64_t mask = el.bitWidth >= 64 ? ~0ull : (1ull << el.bitWidth) - 1;
        uint64_t unitMask = unitBits >= 64 ? ~0ull : (1ull << unitBits) - 1;
        uint64_t keep = ~(mask << el.bitOffset) & unitMask;
        auto u = allocVreg(t);
        ir::Inst ld;
        ld.op = el.near ? ir::Op::NEAR_LOAD : ir::Op::FAR_LOAD;
        ld.dest = u; ld.resultType = t; ld.src1 = a; ld.loc = loc(at);
        emit(ld);
        ir::Operand f = bin(ir::Op::AND, v, ir::Operand::imm((int64_t)mask, t));
        if (el.bitOffset) f = bin(ir::Op::SHL, f, ir::Operand::imm(el.bitOffset, ir::Type::I8));
        v = bin(ir::Op::OR, bin(ir::Op::AND, u, ir::Operand::imm((int64_t)keep, t)), f);
    }
    ir::Inst st;
    st.op = el.near ? ir::Op::NEAR_STORE : ir::Op::FAR_STORE;
    st.resultType = t;
    st.src1 = v;
    st.src2 = a;
    st.loc = loc(at);
    emit(st);
}

// size bytes between near memory at p (a 16-bit address) and the far (or
// near) object at a; toFar: from p to a. Up to 8 bytes moved by loads and
// stores, more by a DMA job (__dma_copy_far) or, for a near object, memcpy
void IRBuilder::farCopy(const ir::Operand& p, const ir::Operand& a, bool toFar, int size, bool near, ASTNode& at) {
    ir::SourceLoc sl = loc(at);
    // (a global's or a buffer's address in a vreg)
    ir::Operand np = p;
    if (np.kind == ir::OperandKind::GLOBAL) {
        auto r = allocVreg(ir::Type::PTR);
        ir::Inst ag;
        ag.op = ir::Op::ADDR_GLOBAL; ag.dest = r; ag.resultType = ir::Type::PTR; ag.src1 = np; ag.loc = sl;
        emit(ag);
        np = r;
    } else if (np.isVreg() && np.type != ir::Type::PTR && currentFunc_ && currentFunc_->memoryVregs.count(np.vregId)) {
        auto r = allocVreg(ir::Type::PTR);
        ir::Inst al;
        al.op = ir::Op::ADDR_LOCAL; al.dest = r; al.resultType = ir::Type::PTR;
        al.src1 = ir::Operand::vreg(np.vregId, ir::Type::PTR); al.loc = sl;
        emit(al);
        np = r;
    }
    if (near) {
        auto q = allocVreg(ir::Type::PTR);
        ir::Inst na;
        na.op = ir::Op::NEAR_ADDR; na.dest = q; na.resultType = ir::Type::PTR; na.src1 = a; na.loc = sl;
        emit(na);
        if (toFar) emitBlockCopy(q, np, size, sl);
        else emitBlockCopy(np, q, size, sl);
        return;
    }
    if (size <= 8) {
        for (int off = 0; off < size;) {
            int n = size - off >= 4 ? 4 : size - off >= 2 ? 2 : 1;
            ir::Type t = n == 4 ? ir::Type::I32 : n == 2 ? ir::Type::I16 : ir::Type::I8;
            ir::Operand pp = emitPtrOffset(np, off, sl);
            ir::Operand fa = farOffset(a, ir::Operand::imm(off, ir::Type::I32), false, at);
            auto v = allocVreg(t);
            ir::Inst ld, st;
            ld.op = toFar ? ir::Op::LOAD : ir::Op::FAR_LOAD;
            ld.dest = v; ld.resultType = t; ld.src1 = toFar ? pp : fa; ld.loc = sl;
            emit(ld);
            st.op = toFar ? ir::Op::FAR_STORE : ir::Op::STORE;
            st.resultType = t; st.src1 = v; st.src2 = toFar ? fa : pp; st.loc = sl;
            emit(st);
            off += n;
        }
        return;
    }
    ir::Operand p32 = emitCast(np, ir::Type::I32, false);   // (bank 0)
    farDmaCopy(toFar ? a : p32, toFar ? p32 : a, size, at);
}

// a DMA job copying size bytes between two 28-bit addresses
void IRBuilder::farDmaCopy(const ir::Operand& dst, const ir::Operand& src, int size, ASTNode& at) {
    ir::Inst call;
    call.op = ir::Op::CALL_VOID;
    call.resultType = ir::Type::VOID;
    call.src1 = ir::Operand::global("___dma_copy_far");
    call.args = {dst, src, ir::Operand::imm(size, ir::Type::I16)};
    call.callConv = ir::CallConv::ZP;   // (__fastcall__ in both libraries)
    call.loc = loc(at);
    emit(call);
    calledFunctions_.insert("___dma_copy_far");
}

// A hidden local of a far object's type (a bit-field: its own type)
std::string IRBuilder::farHiddenLocal(const FarElem& el, ASTNode& at) {
    std::string name = "__fobj" + std::to_string(vecTempCount_++);
    auto decl = std::make_unique<VariableDeclaration>(el.type, name, el.ptrLevel);
    decl->isSigned = el.isSigned;
    decl->line = at.line; decl->column = at.column; decl->sourceFile = at.sourceFile;
    bool saved = computeAddressOnly_;
    computeAddressOnly_ = false;
    decl->accept(*this);
    computeAddressOnly_ = saved;
    return name;
}

std::unique_ptr<Expression> IRBuilder::farRef(const std::string& name, ASTNode& at) {
    auto r = std::make_unique<VariableReference>(name);
    r->line = at.line; r->column = at.column; r->sourceFile = at.sourceFile;
    return r;
}

// A struct or union reached through a far pointer, copied into a hidden
// local: its name
std::string IRBuilder::farAggregateIn(const FarElem& el, const ir::Operand& a, ASTNode& at) {
    std::string tmp = farHiddenLocal(el, at);
    auto ref = farRef(tmp, at);
    farCopy(emitAddressOf(ref.get()), a, false, farElemSize(el), el.near, at);
    return tmp;
}

// The value of a far lvalue (*p, p[i], p->m) or of &lvalue: true when e is one
bool IRBuilder::emitFarRead(Expression& e) {
    FarElem el;
    if (auto* u = dynamic_cast<UnaryOperation*>(&e); u && u->op == "&") {
        if (!farLvalue(u->operand.get(), el, nullptr)) return false;
        if (el.bitWidth) return farError(e, "the address of a bit-field cannot be taken");
        ir::Operand a;
        farLvalue(u->operand.get(), el, &a);
        lastValue_ = a;
        return true;
    }
    if (!farLvalue(&e, el, nullptr)) return false;
    ir::Operand a;
    farLvalue(&e, el, &a);
    if (!el.dims.empty()) {
        lastValue_ = a;   // (an array: its address; its rows' for T[R][C])
        return true;
    }
    if (farAggregate(el.type, el.ptrLevel, el.dims.size())) {
        // a struct or union: its copy's value (or address) as the program
        // reads it (#988)
        auto ref = farRef(farAggregateIn(el, a, e), e);
        ref->accept(*this);
        return true;
    }
    if (computeAddressOnly_)
        return farError(e, "an object reached through a far pointer has no near address");
    lastValue_ = farLoadValue(el, a, e);
    return true;
}

// A hidden local holding an operand (vecTemp's), as a variable reference
std::unique_ptr<Expression> IRBuilder::farTempRef(const ir::Operand& v, ir::Type t, const std::string& typeName,
                                                  int ptrLevel, bool sg, ASTNode& at) {
    auto r = std::make_unique<VariableReference>(vecTemp(v, t, typeName, ptrLevel, sg));
    r->line = at.line; r->column = at.column; r->sourceFile = at.sourceFile;
    return r;
}

// target op= v, ++target, target++ for a far object kept in a hidden local
// while it changes (a pointer, a bit-field, a struct with operator
// methods): read into the local, the operation on it, written back. op: the
// assignment operator, or "++" / "--" / "++_POST" / "--_POST"; value: v
// (nullptr for ++/--)
void IRBuilder::farUpdate(const FarElem& el, const ir::Operand& a, const std::string& op,
                          std::unique_ptr<Expression>& value, ASTNode& at) {
    std::string tmp = farHiddenLocal(el, at);
    bool agg = farAggregate(el.type, el.ptrLevel, el.dims.size());
    if (agg) {
        auto r = farRef(tmp, at);
        farCopy(emitAddressOf(r.get()), a, false, farElemSize(el), el.near, at);
    } else {
        ir::Operand v = farLoadValue(el, a, at);
        ir::Inst st;
        st.op = ir::Op::STORE;
        st.resultType = locals_[tmp].type;
        st.src1 = emitCast(v, locals_[tmp].type, el.isSigned);
        st.src2 = locals_[tmp];
        st.loc = loc(at);
        emit(st);
    }
    ir::Operand result;
    if (value) {
        Assignment as(farRef(tmp, at), std::move(value), op);
        as.line = at.line; as.column = at.column; as.sourceFile = at.sourceFile;
        as.accept(*this);
        value = std::move(as.expression);   // (the AST stays whole)
    } else {
        UnaryOperation u(op, farRef(tmp, at));
        u.line = at.line; u.column = at.column; u.sourceFile = at.sourceFile;
        u.accept(*this);
    }
    result = lastValue_;
    if (agg) {
        auto r = farRef(tmp, at);
        farCopy(emitAddressOf(r.get()), a, true, farElemSize(el), el.near, at);
    } else {
        auto r = farRef(tmp, at);
        bool saved = computeAddressOnly_;
        computeAddressOnly_ = false;
        r->accept(*this);
        computeAddressOnly_ = saved;
        farStoreValue(el, a, lastValue_, at);
    }
    lastValue_ = result;
}

// target = v / target op= v with target a far lvalue: true when it is one
bool IRBuilder::emitFarAssign(Assignment& node) {
    FarElem el;
    Expression* target = node.target.get();
    if (!farLvalue(target, el, nullptr)) {
        // a far pointer: p += n, p -= n (moved by elements)
        if ((node.op == "+=" || node.op == "-=") && !farTypeOf(target).empty()) {
            auto copy = cloneSimpleExpr(target);
            if (!copy) return farError(node, "'" + node.op + "' on a far pointer with side effects: write p = p " +
                                       node.op.substr(0, 1) + " n");
            auto bin = std::make_unique<BinaryOperation>(node.op.substr(0, 1), std::move(copy), std::move(node.expression));
            bin->line = node.line; bin->column = node.column; bin->sourceFile = node.sourceFile;
            node.expression = std::move(bin);
            node.op = "=";
        }
        return false;
    }
    if (!el.dims.empty()) return farError(node, "an array cannot be assigned");
    bool agg = farAggregate(el.type, el.ptrLevel, el.dims.size());
    if (node.op != "=" && (agg || el.ptrLevel || el.bitWidth)) {
        ir::Operand a;
        farLvalue(target, el, &a);
        farUpdate(el, a, node.op, node.expression, node);
        return true;
    }
    if (node.op != "=") {
        // target op= v: *t = *t op v, t the address
        ir::Operand a;
        farLvalue(target, el, &a);
        auto deref = [&]() {
            auto u = std::make_unique<UnaryOperation>("*", farTempRefOnce(a, el, node));
            u->line = node.line; u->column = node.column; u->sourceFile = node.sourceFile;
            return u;
        };
        farTempName_.clear();
        auto lhs = deref();
        auto bin = std::make_unique<BinaryOperation>(node.op.substr(0, node.op.size() - 1), deref(), std::move(node.expression));
        bin->line = node.line; bin->column = node.column; bin->sourceFile = node.sourceFile;
        BinaryOperation* b = bin.get();
        Assignment as(std::move(lhs), std::move(bin), "=");
        as.line = node.line; as.column = node.column; as.sourceFile = node.sourceFile;
        as.accept(*this);
        node.expression = std::move(b->right);   // (the AST stays whole)
        return true;
    }
    ir::Operand a;
    farLvalue(target, el, &a);
    bool saved = computeAddressOnly_;
    computeAddressOnly_ = false;
    if (agg) {
        // a struct or union (#988): from another far one by a DMA job (or
        // loads and stores), else the value assigned to a hidden local and
        // that copied out
        int size = farElemSize(el);
        FarElem src;
        if (!el.near && farLvalue(node.expression.get(), src, nullptr) && !src.near && src.dims.empty() &&
            farAggregate(src.type, src.ptrLevel, 0) && farElemSize(src) == size) {
            ir::Operand sa;
            farLvalue(node.expression.get(), src, &sa);
            if (size > 8) farDmaCopy(a, sa, size, node);
            else
                for (int off = 0; off < size;) {
                    int n = size - off >= 4 ? 4 : size - off >= 2 ? 2 : 1;
                    ir::Type t = n == 4 ? ir::Type::I32 : n == 2 ? ir::Type::I16 : ir::Type::I8;
                    auto v = allocVreg(t);
                    ir::Inst ld, st;
                    ld.op = ir::Op::FAR_LOAD; ld.dest = v; ld.resultType = t; ld.loc = loc(node);
                    ld.src1 = farOffset(sa, ir::Operand::imm(off, ir::Type::I32), false, node);
                    emit(ld);
                    st.op = ir::Op::FAR_STORE; st.resultType = t; st.src1 = v; st.loc = loc(node);
                    st.src2 = farOffset(a, ir::Operand::imm(off, ir::Type::I32), false, node);
                    emit(st);
                    off += n;
                }
            computeAddressOnly_ = saved;
            lastValue_ = a;
            return true;
        }
        std::string tmp = farHiddenLocal(el, node);
        Assignment as(farRef(tmp, node), std::move(node.expression), "=");
        as.line = node.line; as.column = node.column; as.sourceFile = node.sourceFile;
        as.accept(*this);
        node.expression = std::move(as.expression);   // (the AST stays whole)
        auto r = farRef(tmp, node);
        farCopy(emitAddressOf(r.get()), a, true, size, el.near, node);
        r->accept(*this);
        computeAddressOnly_ = saved;
        return true;
    }
    // the value converted as a cast to the object's type does it (_Bool 0/1,
    // fixed point scaled)
    CastExpression conv(el.type, el.ptrLevel, el.isSigned, std::move(node.expression));
    conv.line = node.line; conv.column = node.column; conv.sourceFile = node.sourceFile;
    conv.accept(*this);
    computeAddressOnly_ = saved;
    node.expression = std::move(conv.expression);   // (the AST stays whole)
    ir::Operand v = emitCast(lastValue_, farMoveType(el), el.isSigned);
    farStoreValue(el, a, v, node);
    lastValue_ = v;
    return true;
}

// The hidden far pointer to a far lvalue (made once per operation)
std::unique_ptr<Expression> IRBuilder::farTempRefOnce(const ir::Operand& a, const FarElem& el, ASTNode& at) {
    if (farTempName_.empty()) {
        auto r = farTempRef(a, el.near ? ir::Type::I8 : ir::Type::I32, farPtrName(el.type, el.isSigned, el.near, el.ptrLevel), 0, false, at);
        farTempName_ = static_cast<VariableReference*>(r.get())->name;
        return r;
    }
    auto r = std::make_unique<VariableReference>(farTempName_);
    r->line = at.line; r->column = at.column; r->sourceFile = at.sourceFile;
    return r;
}

// ++/-- of a far lvalue or of a far pointer: true when the operand is one
bool IRBuilder::emitFarIncDec(UnaryOperation& node) {
    bool post = node.op.size() > 2;
    std::string op = node.op.substr(0, 1);
    FarElem el;
    Expression* target = node.operand.get();
    bool lv = farLvalue(target, el, nullptr);
    std::string ft = lv ? "" : farTypeOf(target);
    if (!lv && ft.empty()) return false;
    std::unique_ptr<Expression> place, place2;   // the operand, twice
    if (lv) {
        if (!el.dims.empty()) return farError(node, "an array cannot be incremented or decremented");
        ir::Operand a;
        farLvalue(target, el, &a);
        if (el.ptrLevel || el.bitWidth || farAggregate(el.type, el.ptrLevel, 0)) {
            std::unique_ptr<Expression> none;
            farUpdate(el, a, node.op, none, node);
            return true;
        }
        farTempName_.clear();
        place = std::make_unique<UnaryOperation>("*", farTempRefOnce(a, el, node));
        place2 = std::make_unique<UnaryOperation>("*", farTempRefOnce(a, el, node));
    } else {
        place = cloneSimpleExpr(target);
        place2 = cloneSimpleExpr(target);
        if (!place || !place2) return farError(node, "++/-- of a far pointer with side effects: write p = p " + op + " 1");
    }
    for (auto* p : {place.get(), place2.get()}) { p->line = node.line; p->column = node.column; p->sourceFile = node.sourceFile; }
    IRTypeInfo ti = getExprTypeInfo(place.get());
    ir::Operand old;
    if (post) {
        // the old value, kept in a hidden local (a variable's value is its
        // own slot, which the assignment changes)
        place->accept(*this);
        place = farTempRef(lastValue_, ti.type, ti.typeName, 0, ti.isSigned, node);
        old = locals_[static_cast<VariableReference*>(place.get())->name];
    }
    auto one = std::make_unique<IntegerLiteral>(1);
    auto bin = std::make_unique<BinaryOperation>(op, std::move(place), std::move(one));
    bin->line = node.line; bin->column = node.column; bin->sourceFile = node.sourceFile;
    Assignment as(std::move(place2), std::move(bin), "=");
    as.line = node.line; as.column = node.column; as.sourceFile = node.sourceFile;
    as.accept(*this);
    if (post) lastValue_ = old;
    return true;
}

// p ± n, n + p (moved by elements) and p - q (the elements between): true
// when an operand is a far pointer
bool IRBuilder::emitFarArith(BinaryOperation& node) {
    if (node.op != "+" && node.op != "-") return false;
    std::string lf = farTypeOf(node.left.get()), rf = farTypeOf(node.right.get());
    if (lf.empty() && rf.empty()) return false;
    if (!lf.empty() && !rf.empty()) {
        if (node.op == "+") return farError(node, "two far or near pointers cannot be added");
        bool near = isNearPointerType(lf);
        if (near != isNearPointerType(rf)) return farError(node, "a far and a near pointer cannot be subtracted");
        // (near: the offsets as ints, the difference signed)
        ir::Type t = near ? ir::Type::I16 : ir::Type::I32;
        ir::Operand a = emitCast(farValue(node.left.get(), near), t, false);
        ir::Operand b = emitCast(farValue(node.right.get(), near), t, false);
        auto d = allocVreg(t);
        ir::Inst sub;
        sub.op = ir::Op::SUB;
        sub.dest = d;
        sub.resultType = t;
        sub.src1 = a;
        sub.src2 = b;
        sub.loc = loc(node);
        emit(sub);
        int size = farElemSize(farPointeeOf(lf));
        if (size > 1) {
            auto q = allocVreg(t);
            ir::Inst div;
            div.op = ir::Op::DIV;
            div.dest = q;
            div.resultType = t;
            div.src1 = d;
            div.src2 = ir::Operand::imm(size, t);
            div.loc = loc(node);
            emit(div);
            d = q;
        }
        lastValue_ = d;
        return true;
    }
    if (lf.empty() && node.op == "-") return farError(node, "a far pointer cannot be subtracted from an integer");
    Expression* p = lf.empty() ? node.right.get() : node.left.get();
    Expression* n = lf.empty() ? node.left.get() : node.right.get();
    FarElem el = farPointeeOf(lf.empty() ? rf : lf);
    ir::Operand base = farValue(p, el.near);
    lastValue_ = farOffset(base, farScaled(n, farElemSize(el), node, el.near), node.op == "-", node, el.near);
    return true;
}

// A near pointer as a normal (or far) one: its base-page address
bool IRBuilder::emitNearCast(CastExpression& node) {
    bool toFar = node.pointerLevel == 0 && isFarPointerType(node.targetType);
    if (node.pointerLevel == 0 && !toFar) return false;
    std::string nt = farTypeOf(node.expression.get());
    if (!isNearPointerType(nt)) return false;
    ir::Operand off = farValue(node.expression.get(), true);
    auto a = allocVreg(ir::Type::PTR);
    ir::Inst na;
    na.op = ir::Op::NEAR_ADDR;
    na.dest = a;
    na.resultType = ir::Type::PTR;
    na.src1 = off;
    na.loc = loc(node);
    emit(na);
    lastValue_ = toFar ? emitCast(a, ir::Type::I32, false) : a;
    return true;
}

// nullptr for a target that is no pointer: an error (a cast says so; C23
// lets it become a _Bool, false)
void IRBuilder::nullptrCheck(Expression* e, const std::string& targetType, int ptr, bool funcPtr) {
    auto* lit = dynamic_cast<IntegerLiteral*>(e);
    if (!lit || !lit->isNullptr || ptr > 0 || funcPtr) return;
    if (isFarPointerType(targetType) || isNearPointerType(targetType) || isBoolType(targetType)) return;
    if (targetType.empty() || targetType == "void" || TypeSystem::isAggregate(targetType)) return;   // (others' errors)
    errors_.push_back(formatDiagnostic(e->sourceFile, e->line, e->column, Severity::Error,
        "nullptr converted to '" + targetType + "' without a cast (it is a null pointer constant, not an integer)"));
}

std::string IRBuilder::enumClassOf(Expression* e) {
    if (!e || TypeSystem::enums().empty()) return "";
    if (dynamic_cast<CastExpression*>(e) == nullptr && dynamic_cast<IntegerLiteral*>(e) == nullptr &&
        dynamic_cast<VariableReference*>(e) == nullptr && dynamic_cast<MemberAccess*>(e) == nullptr &&
        dynamic_cast<ArrayAccess*>(e) == nullptr && dynamic_cast<FunctionCall*>(e) == nullptr &&
        dynamic_cast<UnaryOperation*>(e) == nullptr && dynamic_cast<Assignment*>(e) == nullptr &&
        dynamic_cast<ConditionalExpression*>(e) == nullptr)
        return "";   // (arithmetic on one is an error of its own)
    if (auto* u = dynamic_cast<UnaryOperation*>(e); u && u->op != "*") return "";
    IRTypeInfo ti = getExprTypeInfo(e);
    if (ti.type == ir::Type::PTR || !TypeSystem::isEnumClass(ti.typeName)) return "";
    return ti.typeName;
}

void IRBuilder::enumClassCheck(Expression* e, const std::string& targetType, int ptr, bool funcPtr) {
    if (!e || TypeSystem::enums().empty() || dynamic_cast<InitializerList*>(e)) return;
    std::string from = enumClassOf(e);
    std::string to = (ptr == 0 && !funcPtr && TypeSystem::isEnumClass(targetType)) ? targetType : "";
    if (from == to || (from.empty() && to.empty())) return;
    if (auto* lit = dynamic_cast<IntegerLiteral*>(e); lit && lit->isNullptr) return;   // (nullptrCheck's)
    if (!enumClassReported_.insert(e).second) return;
    auto name = [](const std::string& t) { return "enum class " + t.substr(5); };
    std::string tgt = ptr ? targetType + " " + std::string(ptr, '*') : targetType.empty() ? "int" : targetType;
    errors_.push_back(formatDiagnostic(e->sourceFile, e->line, e->column, Severity::Error,
        from.empty() ? "a value converted to '" + name(to) + "' without a cast"
                     : "'" + name(from) + "' converted to '" + (to.empty() ? tgt : name(to)) + "' without a cast"));
}

void IRBuilder::enumClassOpCheck(Expression& node, const std::string& op, Expression* a, Expression* b) {
    if (TypeSystem::enums().empty()) return;
    std::string ea = enumClassOf(a), eb = b ? enumClassOf(b) : "";
    if (ea.empty() && eb.empty()) return;
    bool cmp = op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=";
    if (b && cmp && ea == eb) return;
    if (!enumClassReported_.insert(&node).second) return;
    std::string t = (ea.empty() ? eb : ea).substr(5);
    std::string o = op.size() > 5 && op.compare(op.size() - 5, 5, "_POST") == 0 ? op.substr(0, op.size() - 5) : op;
    if (op == "condition") {
        errors_.push_back(formatDiagnostic(node.sourceFile, node.line, node.column, Severity::Error,
            "'enum class " + t + "' as a condition (compare it with one of its enumerators, or cast it)"));
        return;
    }
    errors_.push_back(formatDiagnostic(node.sourceFile, node.line, node.column, Severity::Error,
        b && cmp ? "'" + op + "' compares 'enum class " + t + "' with another type (cast it)"
                 : "operator '" + o + "' on 'enum class " + t + "' (an enum class has only the comparisons; cast it to an integer)"));
}

// e converted for a pointer or far pointer target: a near pointer value
// wrapped in a cast (its base-page address)
void IRBuilder::nearConvertTo(std::unique_ptr<Expression>& e, const std::string& targetType, int ptr) {
    if (!farUsed_ || !e || (ptr == 0 && !isFarPointerType(targetType))) return;
    std::string ft = farTypeOf(e.get());
    // a far pointer for a normal one: its low 16 bits (a cast says so)
    if (ptr > 0 && isFarPointerType(ft))
        warnings_.push_back(formatDiagnostic(e->sourceFile, e->line, e->column, Severity::Warning,
            "a far pointer converted to a 16-bit pointer keeps its low 16 bits (cast it to say so)"));
    if (!isNearPointerType(ft)) return;
    int line = e->line, col = e->column;
    std::string file = e->sourceFile;
    e = std::make_unique<CastExpression>(ptr ? "void" : targetType, ptr ? 1 : 0, false, std::move(e));
    e->line = line; e->column = col; e->sourceFile = file;
}

// Character encodings (#778): the encoding of the characters an expression
// is (or points at): __petscii 0, __ascii 1, __screen 2; -1 a plain char,
// or not known (arithmetic, an integer: plain, so it mixes with all)
int IRBuilder::exprEncoding(Expression* e) {
    if (!e) return -1;
    if (auto* l = dynamic_cast<IntegerLiteral*>(e)) return l->encoding;
    if (auto* s = dynamic_cast<StringLiteral*>(e)) return s->isWide ? -1 : s->isAscii ? 1 : s->prefixEncoding;
    if (auto* c = dynamic_cast<CastExpression*>(e)) return c->encoding;
    if (auto* v = dynamic_cast<VariableReference*>(e)) {
        if (auto it = localEnc_.find(v->name); it != localEnc_.end()) return it->second;
        if (locals_.count(v->name)) return -1;
        auto it = globalEnc_.find(v->name);
        return it == globalEnc_.end() ? -1 : it->second;
    }
    if (auto* a = dynamic_cast<ArrayAccess*>(e)) {
        int r = exprEncoding(a->arrayExpr.get());
        return r >= 0 ? r : exprEncoding(a->indexExpr.get());   // (i[s])
    }
    if (auto* u = dynamic_cast<UnaryOperation*>(e)) {
        const std::string& o = u->op;
        if (o == "*" || o == "&" || o.rfind("++", 0) == 0 || o.rfind("--", 0) == 0) return exprEncoding(u->operand.get());
        return -1;
    }
    if (auto* as = dynamic_cast<Assignment*>(e)) return exprEncoding(as->target.get());
    if (auto* ce = dynamic_cast<ConditionalExpression*>(e)) {
        int t = exprEncoding(ce->thenExpr.get());
        return t >= 0 ? t : exprEncoding(ce->elseExpr.get());
    }
    if (auto* b = dynamic_cast<BinaryOperation*>(e)) {
        // a pointer and an offset (s + 1): the pointer's
        if ((b->op == "+" || b->op == "-") && getExprTypeInfo(b->left.get()).type == ir::Type::PTR) return exprEncoding(b->left.get());
        if (b->op == "+" && getExprTypeInfo(b->right.get()).type == ir::Type::PTR) return exprEncoding(b->right.get());
        return -1;
    }
    if (auto* f = dynamic_cast<FunctionCall*>(e)) {
        auto it = allFunctions_.find(f->name);
        return it == allFunctions_.end() ? -1 : it->second->returnEncoding;
    }
    if (auto* m = dynamic_cast<MemberAccess*>(e)) {
        std::string sName = getAggregateName(getExprTypeInfo(m->structExpr.get()).typeName);
        if (!structs_.count(sName)) sName = resolveTypedefToStruct(sName);
        int acc = 0;
        auto* mi = structs_.count(sName) ? findStructMember(sName, m->memberName, acc) : nullptr;
        return mi ? mi->encoding : -1;
    }
    return -1;
}

static const char* encodingName(int e) {
    return e == 0 ? "__petscii" : e == 1 ? "__ascii" : "__screen";
}

void IRBuilder::encodingCheck(Expression* e, int to, const std::string& what) {
    if (!e || to < 0) return;
    if (auto* il = dynamic_cast<InitializerList*>(e)) {   // (the elements of a character array)
        for (auto& x : il->elements) encodingCheck(x.get(), to, what);
        return;
    }
    int from = exprEncoding(e);
    if (from < 0 || from == to || !enumClassReported_.insert(e).second) return;
    errors_.push_back(formatDiagnostic(e->sourceFile, e->line, e->column, Severity::Error,
        std::string("'") + encodingName(from) + "' characters where '" + encodingName(to) + "' ones are expected (" +
        what + "); a cast converts"));
}

void IRBuilder::encodingCmpCheck(Expression& node, Expression* a, Expression* b) {
    int ea = exprEncoding(a), eb = exprEncoding(b);
    if (ea < 0 || eb < 0 || ea == eb) return;
    if (getExprTypeInfo(a).type != ir::Type::PTR && getExprTypeInfo(b).type != ir::Type::PTR) return;
    if (!enumClassReported_.insert(&node).second) return;
    errors_.push_back(formatDiagnostic(node.sourceFile, node.line, node.column, Severity::Error,
        std::string("comparing a '") + encodingName(ea) + "' pointer with a '" + encodingName(eb) + "' one"));
}
