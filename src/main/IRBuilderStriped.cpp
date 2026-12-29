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
    // (an array -fauto-striped striped: the scan let through a use it should
    // not have; the hint says how to build it meanwhile)
    std::string hint = autoStripedNames_.empty() ? ""
        : " (an array striped by -fauto-striped: -fno-auto-striped keeps it as written)";
    errors_.push_back(formatDiagnostic(at.sourceFile, at.line, at.column, Severity::Error, msg + hint));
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
            r.ixOff = 0;
            if (index) {
                int64_t c;
                // a[i + c], a[c + i], a[i - c]: the index i, c in the
                // planes' addresses (no 16-bit sum for an 8-bit index, #1272)
                auto* bo = dynamic_cast<BinaryOperation*>(ix);
                int64_t k = 0;
                Expression* var = nullptr;
                if (bo && (bo->op == "+" || bo->op == "-") && !evalConstInt(ix, c)) {
                    if (evalConstInt(bo->right.get(), k) && k > -256 && k < 256) {
                        var = bo->left.get();
                        if (bo->op == "-") k = -k;
                    } else if (bo->op == "+" && evalConstInt(bo->left.get(), k) && k > -256 && k < 256) {
                        var = bo->right.get();
                    }
                }
                if (evalConstInt(ix, c)) *index = ir::Operand::imm(c & 0xFF, ir::Type::I8);
                else if (var) {
                    bool saved = computeAddressOnly_;
                    computeAddressOnly_ = false;
                    var->accept(*this);
                    computeAddressOnly_ = saved;
                    ir::Operand v = lastValue_;
                    if (v.type == ir::Type::I8 && !lastValueSigned_) {
                        // (0..255 in Y, c in the address: the element i + c)
                        *index = v;
                        r.ixOff = (int)k;
                    } else {
                        // a signed or wider i: -3 is 253 in Y and an int
                        // wraps at 16 bits, so c in the address would miss
                        // (#1173); Y = the low byte of i + c, added in 8 bits
                        if (v.type != ir::Type::I8 && !v.isImm()) {
                            auto t = allocVreg(ir::Type::I8);
                            ir::Inst tr;
                            tr.op = ir::Op::TRUNC;
                            tr.dest = t;
                            tr.resultType = ir::Type::I8;
                            tr.src1 = v;
                            tr.loc = loc(*e);
                            emit(tr);
                            v = t;
                        }
                        if (v.isImm()) *index = ir::Operand::imm((v.immVal + k) & 0xFF, ir::Type::I8);
                        else {
                            auto sum = allocVreg(ir::Type::I8);
                            ir::Inst add;
                            add.op = ir::Op::ADD;
                            add.dest = sum;
                            add.resultType = ir::Type::I8;
                            add.src1 = v;
                            add.src2 = ir::Operand::imm(k & 0xFF, ir::Type::I8);
                            add.loc = loc(*e);
                            emit(add);
                            *index = sum;
                        }
                    }
                } else {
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
    in.elemOffset = (r.off + off) * r.n + r.ixOff;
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
    in.elemOffset = (r.off + off) * r.n + r.ixOff;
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

// Is e an integer for certain (no float, no pointer, no _Bool) whose
// signedness is known: a literal, -literal, an integer variable, a striped
// integer element, a cast to an integer type. false: not known (the hidden
// local's path then, whose operators work signedness out)
bool IRBuilder::surelyIntExpr(Expression* e, bool& isSigned) {
    auto intType = [](ir::Type t) { return t == ir::Type::I8 || t == ir::Type::I16 || t == ir::Type::I32; };
    auto aggName = [](const std::string& t) { return t.rfind("struct ", 0) == 0 || t.rfind("union ", 0) == 0; };
    isSigned = false;
    if (!e) return false;
    if (auto* l = dynamic_cast<IntegerLiteral*>(e)) { isSigned = l->value < 0; return l->castType.empty(); }
    if (auto* u = dynamic_cast<UnaryOperation*>(e); u && u->op == "-") {
        auto* l = dynamic_cast<IntegerLiteral*>(u->operand.get());
        isSigned = true;
        return l && l->castType.empty();
    }
    if (auto* v = dynamic_cast<VariableReference*>(e)) {
        auto t = localTypes_.find(v->name);
        auto tn = localTypeNames_.find(v->name);
        auto pl = localPtrLevel_.find(v->name);
        auto sg = localSigned_.find(v->name);
        if (t == localTypes_.end() || !intType(t->second) || localArrayDims_.count(v->name) ||
            (pl != localPtrLevel_.end() && pl->second != 0) || tn == localTypeNames_.end() ||
            isBoolType(tn->second) || aggName(tn->second) || sg == localSigned_.end())
            return false;
        isSigned = sg->second;
        return true;
    }
    if (dynamic_cast<ArrayAccess*>(e) || dynamic_cast<MemberAccess*>(e)) {
        StripedRef r;
        if (!stripedLvalue(e, r, nullptr) || r.el.ptrLevel || !r.el.dims.empty() || r.el.bitWidth ||
            stripedAggregate(r.el) || isBoolType(r.el.type) || !intType(mapType(r.el.type, 0)))
            return false;
        isSigned = r.el.isSigned;
        return true;
    }
    if (auto* c = dynamic_cast<CastExpression*>(e)) {
        if (c->pointerLevel != 0 || isBoolType(c->targetType) || aggName(c->targetType) || !intType(mapType(c->targetType, 0)))
            return false;
        isSigned = c->isSigned;
        return true;
    }
    return false;
}

// An update of a striped element through a hidden local: its value read (but
// for '='), the assignment or ++ / -- done on the local, the local written back.
// An integer element's += -= &= |= ^= ++ -- with an integer value: the
// element's bytes op the value's, in the element's width, straight to the
// store (the low bytes of a sum, a difference or a bitwise result depend only
// on the operands' low bytes): no hidden local, which lived in memory, the
// sum computed into it there (mobs' m[i].x += m[i].dx, #1272)
void IRBuilder::stripedUpdate(const StripedRef& r, const ir::Operand& index, const std::string& op,
                              std::unique_ptr<Expression>& value, ASTNode& at) {
    bool agg = stripedAggregate(r.el);
    static const std::map<std::string, ir::Op> direct = {
        {"+=", ir::Op::ADD}, {"-=", ir::Op::SUB}, {"&=", ir::Op::AND}, {"|=", ir::Op::OR}, {"^=", ir::Op::XOR},
        {"++", ir::Op::ADD}, {"--", ir::Op::SUB}, {"++_POST", ir::Op::ADD}, {"--_POST", ir::Op::SUB}};
    ir::Type et = agg ? ir::Type::VOID : stripedMoveType(r.el);
    auto dop = direct.find(op);
    bool rhsSigned = false;
    if (!agg && dop != direct.end() && !r.el.ptrLevel && !r.el.bitWidth && r.el.dims.empty() &&
        !isBoolType(r.el.type) && (et == ir::Type::I8 || et == ir::Type::I16 || et == ir::Type::I32) &&
        (value ? surelyIntExpr(value.get(), rhsSigned) : true)) {
        ir::Operand old = stripedLoad(r, index, 0, et, at);
        ir::Operand rhs;
        if (value) {
            bool saved = computeAddressOnly_;
            computeAddressOnly_ = false;
            value->accept(*this);
            computeAddressOnly_ = saved;
            rhs = emitCast(lastValue_, et, rhsSigned);
        } else {
            rhs = ir::Operand::imm(1, et);
        }
        auto nv = allocVreg(et);
        ir::Inst in;
        in.op = dop->second;
        in.dest = nv;
        in.resultType = et;
        in.src1 = old;
        in.src2 = rhs;
        in.loc = loc(at);
        emit(in);
        stripedStore(r, index, 0, et, nv, at);
        lastValue_ = (op == "++_POST" || op == "--_POST") ? old : nv;
        lastValueSigned_ = r.el.isSigned;
        return;
    }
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

// -fauto-striped (#1272): a static array (file scope or a static local) kept
// as if declared __striped when nothing needs its elements contiguous. The
// scan here, over the whole unit before any IR, keeps the declarations whose
// every use is a[i] (i[a]), a member of a[i] (not its address), or under
// sizeof, with indexes not a literal at least as many as literal ones; whose name no other
// declaration in the unit has (a shadowing local, a parameter, a function,
// a second declaration); not named in any asm text; not the array of a
// range-based for. autoStripe then checks the type and the initializer at
// the declaration (autoStripeFits) and sets isStriped.
void IRBuilder::scanAutoStriped(TranslationUnit& unit) {
    struct Scan : ASTWalker {
        using ASTWalker::visit;
        std::map<std::string, int> names;                      // declarations of each name
        std::map<std::string, const VariableDeclaration*> cand; // the static arrays
        std::set<std::string> bad;
        std::map<std::string, int> runIndex;                   // a[i] with i not a literal
        std::map<std::string, int> constIndex;                 // a[3]
        std::map<std::string, int> whole;                      // a[i] not under .m
        std::set<const VariableReference*> okRef;
        std::set<const ArrayAccess*> memberOf;
        std::vector<std::string> asmTexts;
        bool collecting = true;
        const char* name(Expression* e) {
            auto* v = dynamic_cast<VariableReference*>(e);
            return v ? v->name.c_str() : nullptr;
        }
        bool isCand(Expression* e) { const char* n = name(e); return n && cand.count(n); }
        void visit(VariableDeclaration& d) override {
            if (collecting) {
                names[d.name]++;
                if (d.isStatic && !d.isExtern && !d.isStriped && !d.isVolatile && !d.isRegister &&
                    d.arrayDims.size() == 1 && d.vlaDimExprs.empty() && d.section.empty() && d.bank < 0 &&
                    d.alignment == 0 && !d.alignmentExpr && !d.isFunctionPointer && !d.isNoescape &&
                    !d.rangeForElem)
                    cand[d.name] = &d;
            } else if (d.rangeForArray) {
                if (const char* n = name(d.rangeForArray.get())) bad.insert(n);
            }
            ASTWalker::visit(d);
        }
        void visit(FunctionDeclaration& f) override {
            if (collecting) {
                names[f.name]++;
                for (auto& p : f.parameters) names[p.name]++;
            }
            ASTWalker::visit(f);
        }
        void visit(EnumDefinition& e) override {
            if (collecting) for (auto& en : e.enumerators) names[en.first]++;
        }
        void visit(AsmStatement& a) override { asmTexts.push_back(a.code); }
        void visit(SizeofExpression&) override {}   // (not evaluated: sizeof a, sizeof a[0])
        void visit(VariableReference& v) override {
            if (!collecting && cand.count(v.name) && !okRef.count(&v)) bad.insert(v.name);
        }
        void visit(MemberAccess& m) override {
            if (!collecting && !m.isArrow)
                if (auto* a = dynamic_cast<ArrayAccess*>(m.structExpr.get())) memberOf.insert(a);
            ASTWalker::visit(m);
        }
        void visit(ArrayAccess& a) override {
            if (!collecting) {
                Expression* base = a.arrayExpr.get();
                Expression* ix = a.indexExpr.get();
                if (!isCand(base) && isCand(ix)) std::swap(base, ix);
                if (isCand(base)) {
                    std::string n = name(base);
                    okRef.insert(static_cast<VariableReference*>(base));
                    if (!dynamic_cast<IntegerLiteral*>(ix)) runIndex[n]++;
                    else constIndex[n]++;
                    if (!memberOf.count(&a)) whole[n]++;
                }
            }
            ASTWalker::visit(a);
        }
        void visit(UnaryOperation& u) override {
            if (!collecting && u.op == "&") {
                // &a[i], &a[i].m, &a[i].m.n: an element's address
                Expression* e = u.operand.get();
                while (true) {
                    if (auto* m = dynamic_cast<MemberAccess*>(e); m && !m->isArrow) { e = m->structExpr.get(); continue; }
                    break;
                }
                if (auto* a = dynamic_cast<ArrayAccess*>(e)) {
                    if (const char* n = name(a->arrayExpr.get()); n && cand.count(n)) bad.insert(n);
                    if (const char* n = name(a->indexExpr.get()); n && cand.count(n)) bad.insert(n);
                }
            }
            ASTWalker::visit(u);
        }
    } scan;
    unit.accept(scan);
    scan.collecting = false;
    unit.accept(scan);
    for (const auto& [n, d] : scan.cand) {
        std::string why;
        if (scan.names[n] != 1) why = "its name is declared more than once in the file";
        else if (scan.bad.count(n)) why = "used other than as a[i] (an address, a pointer, a range-based for)";
        else if (!scan.runIndex.count(n)) why = "no index computed at run time";
        // (a constant index is an absolute address either way, and a 4-byte
        // element at one loses ldq / stq: striped when the run-time indexes
        // are at least as many)
        else if (scan.runIndex[n] < scan.constIndex[n])
            why = "more constant indexes (" + std::to_string(scan.constIndex[n]) + ") than run-time ones (" +
                  std::to_string(scan.runIndex[n]) + ")";
        else for (const auto& t : scan.asmTexts) if (t.find(n) != std::string::npos) { why = "named in asm"; break; }
        if (why.empty()) {
            autoStripeOk_.insert(d);
            // (a struct element copied whole: autoStripe decides by its type)
            if (scan.whole.count(n)) autoStripeWhole_.insert(d);
        } else {
            autoStripeWhy_[d] = why;
        }
    }
}

bool IRBuilder::autoStripeFits(VariableDeclaration& node, const ir::Module::GlobalVar* gv, std::string& why) {
    int esize = getTypeSize(node.type, node.pointerLevel);
    int n = node.arrayDims.empty() ? 0 : node.arrayDims[0];
    if (n <= 0 && gv && esize > 0) n = gv->size / esize;
    if (esize < 2) { why = "an element of one byte (nothing to gain)"; return false; }
    if (n <= 0 || n > 256) { why = std::to_string(n) + " elements (at most 256)"; return false; }
    if (node.pointerLevel == 0) {
        if (const IRStructInfo* si = structOf(node.type)) {
            // members striped as __striped allows: no bit-field, no member
            // array (its decay would be an error), no union, no base struct
            std::function<bool(const IRStructInfo*, int)> ok = [&](const IRStructInfo* s, int depth) {
                if (!s || s->isUnion || !s->parent.empty() || depth > 8) return false;
                for (const auto& [mn, m] : s->members) {
                    if (m.bitWidth || !m.arrayDims.empty()) return false;
                    if (m.pointerLevel == 0)
                        if (const IRStructInfo* sub = structOf(m.type); sub && !ok(sub, depth + 1)) return false;
                }
                return true;
            };
            if (!ok(si, 0)) { why = "its struct has a bit-field, a member array or is a union"; return false; }
        }
    }
    if (gv) {
        if (gv->hasImage && (!gv->initWords.empty() || !gv->initStrings.empty())) { why = "an initializer with addresses"; return false; }
        for (const auto& l : gv->initLabels)
            if (!l.empty()) { why = "an initializer with addresses"; return false; }
        if (gv->type == ir::Type::F32 && !gv->initList.empty()) { why = "a float initializer"; return false; }
    }
    return true;
}

// at the declaration: striped when the scan allowed it and its type fits
void IRBuilder::autoStripe(VariableDeclaration& node, const ir::Module::GlobalVar* gv) {
    // (byte elements: nothing to gain, and nothing said of them)
    if (!autoStriped || node.isStriped || getTypeSize(node.type, node.pointerLevel) < 2) return;
    std::string why;
    bool fits;
    if (autoStripeOk_.count(&node)) fits = autoStripeFits(node, gv, why);
    else if (auto w = autoStripeWhy_.find(&node); w != autoStripeWhy_.end()) {
        // (the scan's reason, said only of an array its type would let be striped)
        if (!autoStripeFits(node, gv, why)) return;
        fits = false;
        why = w->second;
    } else return;
    // a struct element read or written whole goes through a hidden local
    // byte by byte: not striped (the scan counted such a use)
    if (fits && autoStripeWhole_.count(&node) && node.pointerLevel == 0 && structOf(node.type)) {
        fits = false;
        why = "an element of it used whole";
    }
    if (!fits) {
        if (autoStripedTrace) *autoStripedTrace << "[auto-striped] " << node.name << ": not striped, " << why << "\n";
        return;
    }
    node.isStriped = true;
    autoStripedNames_.insert(node.name);
    if (autoStripedTrace)
        *autoStripedTrace << "[auto-striped] " << node.name << ": " << getTypeSize(node.type, node.pointerLevel)
                          << "-byte elements kept as one plane per byte\n";
}
