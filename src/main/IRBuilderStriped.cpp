// IRBuilderStriped.cpp — __striped arrays (#767)
//
// T __striped a[N] (N <= 256, static storage: file scope, static or extern)
// keeps its elements as one N-byte plane per byte of T: byte k of a[i] is
// at a + k * N + i. a[i], a[i].m (members of members, member arrays at
// constant indexes) are read with STRIPED_LOAD and written with
// STRIPED_STORE: the index in X and one lda / sta abs,x per byte, with no
// multiply. sizeof is as without the keyword; constant initializers are laid
// out in planes. An element has no address: &a[i], a as a pointer (memcpy
// over the array, passing it) and a member array as a whole are errors. A
// whole struct element is copied (to and from a hidden local); compound
// assignments and ++ / -- work on a hidden local too, written back after.
#include "IRBuilder.hpp"
#include "Diagnostic.hpp"

bool IRBuilder::stripedError(ASTNode& at, const std::string& msg) {
    errors_.push_back(formatDiagnostic(at.sourceFile, at.line, at.column, Severity::Error, msg));
    lastValue_ = ir::Operand::imm(0, ir::Type::I16);
    return true;
}

// A __striped declaration: checked, registered under its symbol, and its
// constant initializer laid out in planes (gv: null for an extern one)
void IRBuilder::declareStriped(VariableDeclaration& node, ir::Module::GlobalVar* gv, const std::string& sym) {
    auto err = [&](const std::string& m) {
        errors_.push_back(formatDiagnostic(node.sourceFile, node.line, node.column, Severity::Error,
                                           "__striped '" + node.name + "': " + m));
    };
    if (node.arrayDims.size() != 1) return err("only a one-dimensional array can be striped");
    int esize = getTypeSize(node.type, node.pointerLevel);
    int n = node.arrayDims[0];
    if (n <= 0 && gv && esize > 0) n = gv->size / esize;
    if (n <= 0) return err("its size must be known");
    if (n > 256) return err("at most 256 elements (" + std::to_string(n) + "): a plane is indexed with X");
    if (node.bank >= 0) return err("not with __bank(n)");
    StripedArray sa;
    sa.n = n;
    sa.type = node.type;
    sa.ptrLevel = node.pointerLevel;
    sa.isSigned = node.isSigned;
    striped_[sym] = sa;
    if (!currentFunc_) stripedGlobal_[node.name] = sym;
    if (!gv || esize <= 1) return;
    // the initializer, element-major, in planes
    if (gv->hasImage) {
        if (!gv->initWords.empty() || !gv->initStrings.empty())
            return err("an initializer with addresses or strings cannot be striped");
    } else if (!gv->initList.empty()) {
        for (const auto& l : gv->initLabels)
            if (!l.empty()) return err("an initializer with addresses cannot be striped");
        if (gv->type == ir::Type::F32) return err("a float initializer cannot be striped (set the elements at run time)");
        int w = ir::typeSize(gv->type);
        gv->initBytes.assign((size_t)gv->size, 0);
        for (size_t i = 0; i < gv->initList.size(); i++)
            for (int k = 0; k < w && (int)(i * w + k) < gv->size; k++)
                gv->initBytes[i * w + k] = (uint8_t)(gv->initList[i] >> (8 * k));
        gv->initList.clear();
        gv->initLabels.clear();
        gv->hasImage = true;
    } else {
        return;   // (BSS: zeros)
    }
    std::vector<uint8_t> in = gv->initBytes;
    in.resize((size_t)gv->size, 0);
    std::vector<uint8_t> out((size_t)gv->size, 0);
    for (int i = 0; i < n; i++)
        for (int k = 0; k < esize; k++)
            if (i * esize + k < gv->size && k * n + i < gv->size) out[(size_t)(k * n + i)] = in[(size_t)(i * esize + k)];
    gv->initBytes = out;
}

// The symbol of the __striped array a variable reference names, or ""
std::string IRBuilder::stripedSym(Expression* e) {
    auto* v = dynamic_cast<VariableReference*>(e);
    if (!v || striped_.empty()) return "";
    auto l = locals_.find(v->name);
    if (l != locals_.end()) {
        if (l->second.kind == ir::OperandKind::GLOBAL && striped_.count(l->second.name)) return l->second.name;
        return "";
    }
    auto g = stripedGlobal_.find(v->name);
    return g == stripedGlobal_.end() ? "" : g->second;
}

bool IRBuilder::stripedAggregate(const FarElem& el) {
    return el.ptrLevel == 0 && el.dims.empty() && structs_.count(getAggregateName(el.type));
}

int IRBuilder::stripedSize(const FarElem& el) {
    int s = getTypeSize(el.type, el.ptrLevel);
    for (int d : el.dims) s *= d;
    return s;
}

ir::Type IRBuilder::stripedMoveType(const FarElem& el) {
    if (el.ptrLevel) return ir::Type::PTR;
    if (stripedAggregate(el)) return ir::Type::VOID;
    return mapType(el.type, 0);
}

// e an element of a __striped array or a part of one: a[i], a[i].m, a[i].m.n,
// a[i].arr[c] (index: evaluated when given, once)
bool IRBuilder::stripedLvalue(Expression* e, StripedRef& r, ir::Operand* index) {
    if (striped_.empty() || !e) return false;
    if (auto* a = dynamic_cast<ArrayAccess*>(e)) {
        Expression* base = a->arrayExpr.get();
        Expression* ix = a->indexExpr.get();
        std::string sym = stripedSym(base);
        if (sym.empty()) {   // (i[a])
            sym = stripedSym(ix);
            if (!sym.empty()) std::swap(base, ix);
        }
        if (!sym.empty()) {
            const StripedArray& sa = striped_[sym];
            r.sym = sym;
            r.n = sa.n;
            r.off = 0;
            r.el = FarElem();
            r.el.type = sa.type;
            r.el.ptrLevel = sa.ptrLevel;
            r.el.isSigned = sa.isSigned;
            if (index) {
                int64_t c;
                if (evalConstInt(ix, c)) *index = ir::Operand::imm(c & 0xFF, ir::Type::I8);
                else {
                    bool saved = computeAddressOnly_;
                    computeAddressOnly_ = false;
                    ix->accept(*this);
                    computeAddressOnly_ = saved;
                    *index = lastValue_;
                }
            }
            return true;
        }
        // a member array of an element, at a constant index
        int64_t c;
        if (!evalConstInt(ix, c)) return false;
        StripedRef br;
        if (!stripedLvalue(base, br, nullptr) || br.el.dims.empty()) return false;
        if (index && !stripedLvalue(base, br, index)) return false;
        r = br;
        r.el.dims.erase(r.el.dims.begin());
        r.off += (int)c * stripedSize(r.el);
        return true;
    }
    if (auto* m = dynamic_cast<MemberAccess*>(e); m && !m->isArrow) {
        StripedRef br;
        if (!stripedLvalue(m->structExpr.get(), br, nullptr) || !stripedAggregate(br.el)) return false;
        int off = 0;
        const IRMemberInfo* mi = findStructMember(getAggregateName(br.el.type), m->memberName, off);
        if (!mi) return false;
        if (index && !stripedLvalue(m->structExpr.get(), br, index)) return false;
        r = br;
        r.off += off + mi->offset;
        r.el = FarElem();
        r.el.type = mi->type;
        r.el.ptrLevel = mi->pointerLevel;
        r.el.isSigned = mi->isSigned;
        r.el.dims = mi->arrayDims;
        r.el.bitWidth = mi->bitWidth;
        r.el.bitOffset = mi->bitOffset;
        return true;
    }
    return false;
}

ir::Operand IRBuilder::stripedLoad(const StripedRef& r, const ir::Operand& index, int off, ir::Type t, ASTNode& at) {
    auto d = allocVreg(t);
    ir::Inst in;
    in.op = ir::Op::STRIPED_LOAD;
    in.dest = d;
    in.resultType = t;
    in.src1 = index;
    in.asmText = r.sym;
    in.elemOffset = (r.off + off) * r.n;
    in.stride = r.n;
    in.loc = loc(at);
    emit(in);
    return d;
}

void IRBuilder::stripedStore(const StripedRef& r, const ir::Operand& index, int off, ir::Type t, const ir::Operand& v,
                             ASTNode& at) {
    ir::Inst in;
    in.op = ir::Op::STRIPED_STORE;
    in.resultType = t;
    in.src1 = v;
    in.src2 = index;
    in.asmText = r.sym;
    in.elemOffset = (r.off + off) * r.n;
    in.stride = r.n;
    in.loc = loc(at);
    emit(in);
}

// A struct element (or member) copied into a hidden local: its name
std::string IRBuilder::stripedCopyIn(const StripedRef& r, const ir::Operand& index, ASTNode& at) {
    std::string tmp = farHiddenLocal(r.el, at);
    auto ref = farRef(tmp, at);
    ir::Operand a = emitAddressOf(ref.get());
    int size = stripedSize(r.el);
    for (int k = 0; k < size; ) {
        ir::Type t = size - k >= 2 ? ir::Type::I16 : ir::Type::I8;
        ir::Operand v = stripedLoad(r, index, k, t, at);
        ir::Inst st;
        st.op = ir::Op::STORE;
        st.resultType = t;
        st.src1 = v;
        st.src2 = a;
        st.elemOffset = 0;
        st.loc = loc(at);
        if (k) {
            auto p = allocVreg(ir::Type::PTR);
            ir::Inst add;
            add.op = ir::Op::ADD;
            add.dest = p;
            add.resultType = ir::Type::PTR;
            add.src1 = a;
            add.src2 = ir::Operand::imm(k, ir::Type::I16);
            add.loc = loc(at);
            emit(add);
            st.src2 = p;
        }
        emit(st);
        k += t == ir::Type::I16 ? 2 : 1;
    }
    return tmp;
}

// A struct element (or member) written from the bytes at from
void IRBuilder::stripedCopyOut(const StripedRef& r, const ir::Operand& index, const ir::Operand& from, ASTNode& at) {
    int size = stripedSize(r.el);
    for (int k = 0; k < size; ) {
        ir::Type t = size - k >= 2 ? ir::Type::I16 : ir::Type::I8;
        ir::Operand p = from;
        if (k) {
            p = allocVreg(ir::Type::PTR);
            ir::Inst add;
            add.op = ir::Op::ADD;
            add.dest = p;
            add.resultType = ir::Type::PTR;
            add.src1 = from;
            add.src2 = ir::Operand::imm(k, ir::Type::I16);
            add.loc = loc(at);
            emit(add);
        }
        auto v = allocVreg(t);
        ir::Inst ld;
        ld.op = ir::Op::LOAD;
        ld.dest = v;
        ld.resultType = t;
        ld.src1 = p;
        ld.loc = loc(at);
        emit(ld);
        stripedStore(r, index, k, t, v, at);
        k += t == ir::Type::I16 ? 2 : 1;
    }
}

// The value of a striped element (or of &element, a whole array: errors):
// true when e is one
bool IRBuilder::emitStripedRead(Expression& e) {
    if (striped_.empty()) return false;
    StripedRef r;
    if (auto* u = dynamic_cast<UnaryOperation*>(&e); u && u->op == "&") {
        if (stripedLvalue(u->operand.get(), r, nullptr) || !stripedSym(u->operand.get()).empty())
            return stripedError(e, "an element of a __striped array has no address (its bytes are a plane apart)");
        return false;
    }
    if (!stripedSym(&e).empty())
        return stripedError(e, "a __striped array has no address: index it (a[i]), it cannot be used as a pointer");
    if (!stripedLvalue(&e, r, nullptr)) return false;
    if (!r.el.dims.empty())
        return stripedError(e, "a member array of a __striped array's element has no address: index it with constants");
    if (r.el.bitWidth) return stripedError(e, "a bit-field in a __striped array's element is not supported");
    ir::Operand index;
    stripedLvalue(&e, r, &index);
    if (stripedAggregate(r.el)) {
        // a struct or union: its copy's value (or address) as read
        auto ref = farRef(stripedCopyIn(r, index, e), e);
        ref->accept(*this);
        return true;
    }
    if (computeAddressOnly_)
        return stripedError(e, "an element of a __striped array has no address (its bytes are a plane apart)");
    lastValue_ = stripedLoad(r, index, 0, stripedMoveType(r.el), e);
    return true;
}

// An update of a striped element through a hidden local: its value read (but
// for '='), the assignment or ++ / -- done on the local, the local written back
void IRBuilder::stripedUpdate(const StripedRef& r, const ir::Operand& index, const std::string& op,
                              std::unique_ptr<Expression>& value, ASTNode& at) {
    bool agg = stripedAggregate(r.el);
    std::string tmp;
    if (agg) {
        if (op != "=") tmp = stripedCopyIn(r, index, at);
        else tmp = farHiddenLocal(r.el, at);
    } else {
        tmp = farHiddenLocal(r.el, at);
        if (op != "=") {
            ir::Operand v = stripedLoad(r, index, 0, stripedMoveType(r.el), at);
            ir::Inst st;
            st.op = ir::Op::STORE;
            st.resultType = locals_[tmp].type;
            st.src1 = emitCast(v, locals_[tmp].type, r.el.isSigned);
            st.src2 = locals_[tmp];
            st.loc = loc(at);
            emit(st);
        }
    }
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
    ir::Operand result = lastValue_;
    auto ref = farRef(tmp, at);
    if (agg) {
        stripedCopyOut(r, index, emitAddressOf(ref.get()), at);
    } else {
        bool saved = computeAddressOnly_;
        computeAddressOnly_ = false;
        ref->accept(*this);
        computeAddressOnly_ = saved;
        ir::Type t = stripedMoveType(r.el);
        stripedStore(r, index, 0, t, emitCast(lastValue_, t, r.el.isSigned), at);
    }
    lastValue_ = result;
}

// target = v / target op= v with target a striped element: true when it is one
bool IRBuilder::emitStripedAssign(Assignment& node) {
    StripedRef r;
    if (!stripedLvalue(node.target.get(), r, nullptr)) {
        if (!stripedSym(node.target.get()).empty()) return stripedError(node, "an array cannot be assigned");
        return false;
    }
    if (!r.el.dims.empty()) return stripedError(node, "an array cannot be assigned");
    if (r.el.bitWidth) return stripedError(node, "a bit-field in a __striped array's element is not supported");
    ir::Operand index;
    stripedLvalue(node.target.get(), r, &index);
    stripedUpdate(r, index, node.op, node.expression, node);
    return true;
}

// ++ / -- of a striped element: true when the operand is one
bool IRBuilder::emitStripedIncDec(UnaryOperation& node) {
    StripedRef r;
    if (!stripedLvalue(node.operand.get(), r, nullptr)) return false;
    if (!r.el.dims.empty()) return stripedError(node, "an array cannot be incremented or decremented");
    if (r.el.bitWidth) return stripedError(node, "a bit-field in a __striped array's element is not supported");
    ir::Operand index;
    stripedLvalue(node.operand.get(), r, &index);
    std::unique_ptr<Expression> none;
    stripedUpdate(r, index, node.op, none, node);
    return true;
}
