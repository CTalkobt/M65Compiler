// The IR record (#1026): see IRSerializer.hpp. Layout:
//   "IR45", format (varint), the strings (count, then each: length + bytes),
//   then the body, in which a string is its index in the table and every
//   integer a LEB128 varint (signed ones zig-zag encoded). The body: the
//   writer's build id, ca45's arguments, the options, the module.
#include "IRSerializer.hpp"
#include <map>
#include <stdexcept>
#include <type_traits>

namespace {

struct Out {
    std::vector<uint8_t> body;
    std::map<std::string, uint32_t> index;
    std::vector<const std::string*> table;

    void u(uint64_t v) {
        do {
            uint8_t b = v & 0x7F;
            v >>= 7;
            body.push_back(b | (v ? 0x80 : 0));
        } while (v);
    }
    void s(int64_t v) { u(((uint64_t)v << 1) ^ (uint64_t)(v >> 63)); }
    void b(bool v) { u(v ? 1 : 0); }
    void str(const std::string& t) {
        auto it = index.find(t);
        if (it == index.end()) {
            it = index.emplace(t, (uint32_t)table.size()).first;
            table.push_back(&it->first);
        }
        u(it->second);
    }
    template <class E> void e(E v) { u((uint64_t)static_cast<std::underlying_type_t<E>>(v)); }
};

struct In {
    const std::vector<uint8_t>& d;
    size_t at = 0;
    std::vector<std::string> table;

    explicit In(const std::vector<uint8_t>& data) : d(data) {}
    uint64_t u() {
        uint64_t v = 0;
        for (int shift = 0;; shift += 7) {
            if (at >= d.size() || shift > 63) throw std::runtime_error("the record ends early");
            uint8_t b = d[at++];
            v |= (uint64_t)(b & 0x7F) << shift;
            if (!(b & 0x80)) return v;
        }
    }
    // a count of elements: each takes at least a byte, so one over the bytes
    // left is a damaged record (not a vector of that size, #1099)
    size_t n() {
        uint64_t v = u();
        if (v > d.size() - at) throw std::runtime_error("a count past the record's end");
        return (size_t)v;
    }
    int64_t s() { uint64_t v = u(); return (int64_t)(v >> 1) ^ -(int64_t)(v & 1); }
    bool b() { return u() != 0; }
    int i() { return (int)s(); }
    const std::string& str() {
        uint64_t k = u();
        if (k >= table.size()) throw std::runtime_error("a string out of the table");
        return table[k];
    }
    template <class E> E e() { return static_cast<E>(static_cast<std::underlying_type_t<E>>(u())); }
};

// --- writing ---------------------------------------------------------------

void put(Out& o, const ir::Operand& x) {
    o.e(x.kind);
    if (x.kind == ir::OperandKind::NONE) return;
    o.e(x.type);
    o.u(x.vregId);
    o.s(x.immVal);
    o.str(x.name);
    o.u(x.byteWidth);
}

void put(Out& o, const ir::SourceLoc& x) {
    o.str(x.file);
    o.s(x.line);
    o.s(x.column);
}

void put(Out& o, const ir::Inst& x) {
    o.e(x.op);
    put(o, x.dest);
    put(o, x.src1);
    put(o, x.src2);
    o.e(x.resultType);
    o.u(x.resultByteWidth);
    o.s(x.elemOffset);
    o.s(x.stride);
    o.b(x.inSeg);
    o.u(x.aliasClass);
    o.u(x.args.size());
    for (const auto& a : x.args) put(o, a);
    o.e(x.callConv);
    o.b(x.isRegparm);
    o.b(x.isTailCall);
    o.str(x.callSig);
    o.u(x.switchCases.size());
    for (const auto& [v, l] : x.switchCases) { o.s(v); o.str(l); }
    o.u(x.phiIncoming.size());
    for (const auto& [v, l] : x.phiIncoming) { put(o, v); o.str(l); }
    o.str(x.asmText);
    put(o, x.loc);
    put(o, x.callLoc);
}

template <class T> void putSet(Out& o, const std::set<T>& v) {
    o.u(v.size());
    for (const auto& x : v) {
        if constexpr (std::is_same_v<T, std::string>) o.str(x); else o.u(x);
    }
}

void put(Out& o, const ir::Function& f) {
    o.str(f.name);
    o.e(f.returnType);
    o.e(f.conv);
    o.u(f.paramTypes.size());
    for (auto t : f.paramTypes) o.e(t);
    o.u(f.paramNames.size());
    for (const auto& n : f.paramNames) o.str(n);
    o.b(f.isVariadic);
    o.str(f.ptrSig);
    o.b(f.isStatic);
    o.b(f.isWeak);
    o.b(f.isMethod);
    o.b(f.noOptimize);
    o.b(f.isInterrupt);
    o.b(f.isNaked);
    o.b(f.isRegparm);
    o.b(f.retCarry);
    o.b(f.retRegs);
    o.s(f.budgetCycles);
    o.s(f.budgetBytes);
    o.s(f.budgetStack);
    o.s(f.budgetZp);
    o.s(f.budgetTotal);
    o.b(f.budgetExact);
    o.str(f.budgetFile);
    o.s(f.budgetLine);
    o.s(f.budgetColumn);
    o.b(f.isFar);
    o.s(f.bank);
    o.str(f.section);
    o.b(f.isNested);
    o.b(f.coldAtEnd);
    putSet(o, f.asmRefs);
    o.b(f.isRecurse);
    o.b(f.inlineCandidate);
    o.b(f.noInline);
    o.u(f.optOverrides.size());
    for (const auto& [k, v] : f.optOverrides) { o.str(k); o.b(v); }
    o.b(f.argLists);
    o.b(f.inlineVars);
    o.u(f.askedVarNames.size());
    for (const auto& [k, v] : f.askedVarNames) { o.u(k); o.str(v); }
    o.u(f.askedVarLocs.size());
    for (const auto& [k, v] : f.askedVarLocs) { o.u(k); put(o, v); }
    putSet(o, f.addressTakenLabels);
    o.s(f.retAddrSlot);
    o.s(f.align);
    o.s(f.staticLinkVreg);
    o.s(f.declLine);
    o.str(f.declFile);
    o.s(f.declColumn);
    o.u(f.blocks.size());
    for (const auto& bl : f.blocks) {
        o.str(bl.label);
        o.b(bl.cold);
        o.u(bl.insts.size());
        for (const auto& in : bl.insts) put(o, in);
    }
    o.u(f.nextVreg);
    putSet(o, f.localSlotVregs);
    o.u(f.vregOffsets.size());
    for (const auto& [k, v] : f.vregOffsets) { o.u(k); o.s(v); }
    o.u(f.vregTypes.size());
    for (const auto& [k, v] : f.vregTypes) { o.u(k); o.e(v); }
    o.u(f.vregSizes.size());
    for (const auto& [k, v] : f.vregSizes) { o.u(k); o.s(v); }
    o.u(f.assumedZero.size());
    for (const auto& [k, v] : f.assumedZero) { o.u(k); o.u(v); }
    o.u(f.vregAlign.size());
    for (const auto& [k, v] : f.vregAlign) { o.u(k); o.s(v); }
    o.u(f.localNames.size());
    for (const auto& [k, v] : f.localNames) { o.str(k); o.u(v); }
    o.u(f.debugTypes.size());
    for (const auto& [k, v] : f.debugTypes) { o.str(k); o.str(v); }
    o.u(f.localNamesOrder.size());
    for (const auto& n : f.localNamesOrder) o.str(n);
    putSet(o, f.memoryVregs);
    putSet(o, f.volatileVregs);
    putSet(o, f.sretBufVregs);
    putSet(o, f.plainPtrVregs);
    putSet(o, f.restrictVregs);
    putSet(o, f.registerVregs);
    putSet(o, f.registerXVregs);
    putSet(o, f.registerYVregs);
    putSet(o, f.registerZVregs);
    o.b(f.originalIsLeaf);
    putSet(o, f.originalCallees);
}

void put(Out& o, const ir::Module::GlobalVar& g) {
    o.str(g.name);
    o.e(g.type);
    o.s(g.size);
    o.b(g.isConst);
    o.b(g.isStatic);
    o.b(g.hasInitValue);
    o.s(g.initValue);
    o.u(g.initList.size());
    for (auto v : g.initList) o.s(v);
    o.u(g.initLabels.size());
    for (const auto& l : g.initLabels) o.str(l);
    o.u(g.vtableMethodNames.size());
    for (const auto& l : g.vtableMethodNames) o.str(l);
    o.s(g.addressSpace);
    o.s(g.align);
    o.b(g.hasImage);
    o.u(g.initBytes.size());
    for (auto v : g.initBytes) o.u(v);
    o.u(g.initWords.size());
    for (const auto& [k, v] : g.initWords) { o.s(k); o.str(v); }
    o.u(g.initStrings.size());
    for (const auto& [k, v] : g.initStrings) { o.s(k); o.str(v.value); o.str(v.escMask); o.s(v.encoding); }
    o.b(g.noescape);
    o.str(g.section);
    o.s(g.bank);
    o.b(g.farLabel);
}

void put(Out& o, const ir::Module& m) {
    o.str(m.sourceFile);
    o.u(m.debugGlobals.size());
    for (const auto& g : m.debugGlobals) { o.str(g.name); o.str(g.symbol); o.str(g.type); o.str(g.function); o.b(g.fileStatic); }
    o.u(m.debugTypes.size());
    for (const auto& t : m.debugTypes) o.str(t);
    o.b(m.saveZP);
    o.b(m.fastFloat);
    o.b(m.floatVarArg);
    o.b(m.floatSprintfArg);
    o.b(m.floatScanfArg);
    o.b(m.callsVscanf);
    o.u(m.fileAsm.size());
    for (const auto& a : m.fileAsm) o.str(a);
    o.u(m.unpackSites.size());
    for (const auto& u : m.unpackSites) { o.s(u.format); o.str(u.file); o.s(u.line); o.s(u.column); o.str(u.what); }
    o.s(m.setBP);
    o.s(m.stackTop);
    putSet(o, m.asmRefs);
    o.str(m.overlay);
    o.s(m.stackSize);
    o.s(m.bssFill);
    o.s(m.maxUnrollBytes);
    o.u(m.functions.size());
    for (const auto& f : m.functions) put(o, f);
    o.u(m.externs.size());
    for (const auto& x : m.externs) o.str(x);
    o.u(m.zpExterns.size());
    for (const auto& [k, v] : m.zpExterns) { o.str(k); o.s(v); }
    o.u(m.externSizes.size());
    for (const auto& [k, v] : m.externSizes) { o.str(k); o.s(v); }
    o.u(m.pureFunctions.size());
    for (const auto& [k, v] : m.pureFunctions) { o.str(k); o.s(v); }
    putSet(o, m.volatileGlobals);
    putSet(o, m.carryFunctions);
    putSet(o, m.regsFunctions);
    o.u(m.globals.size());
    for (const auto& g : m.globals) put(o, g);
    o.u(m.sections.size());
    for (const auto& [k, v] : m.sections) { o.str(k); o.s(v); }
    o.u(m.strings.size());
    for (const auto& s : m.strings) {
        o.str(s.label); o.str(s.value); o.str(s.escMask); o.s(s.encoding);
        o.b(s.isAscii); o.b(s.wide); o.b(s.noescape); o.b(s.far);
    }
}

void put(Out& o, const CodegenOptions& c) {
    o.b(c.relocMode); o.b(c.zpCall); o.b(c.staticAlloc); o.b(c.emitReasons); o.b(c.sacDebug);
    o.u(c.zpStart); o.u(c.prgBase); o.str(c.target);
    o.b(c.functionSections); o.b(c.div1Fix); o.b(c.f32PtrCall);
    o.s(c.mulCall);
    o.b(c.zpLocals); o.s(c.zpLocalsMax);
    o.u(c.zpPlan.size());
    for (const auto& [f, vars] : c.zpPlan) { o.str(f); putSet(o, vars); }
    o.u(c.zpPlanHash);
    o.b(c.opmark); o.b(c.clobberTrace);
    o.b(c.zpArgs); o.b(c.inlineVars); o.e(c.askedVars); o.e(c.loopRotation); o.b(c.sacSlotSharing); o.b(c.frameSlotSharing); o.b(c.floatCopyCall); o.b(c.floatCopyCallAlways);
    o.s(c.linkInlineSize);
    putSet(o, c.irPassesOn);
    o.s(c.irUnrollBytes);
    o.b(c.linkInlineNoGrow);
    o.b(c.lint); o.b(c.allocReport);
    o.u(c.off);
}

// --- reading ---------------------------------------------------------------

void get(In& i, ir::Operand& x) {
    x.kind = i.e<ir::OperandKind>();
    if (x.kind == ir::OperandKind::NONE) return;
    x.type = i.e<ir::Type>();
    x.vregId = (uint32_t)i.u();
    x.immVal = i.s();
    x.name = i.str();
    x.byteWidth = (uint8_t)i.u();
}

void get(In& i, ir::SourceLoc& x) {
    x.file = i.str();
    x.line = i.i();
    x.column = i.i();
}

void get(In& i, ir::Inst& x) {
    x.op = i.e<ir::Op>();
    get(i, x.dest);
    get(i, x.src1);
    get(i, x.src2);
    x.resultType = i.e<ir::Type>();
    x.resultByteWidth = (uint8_t)i.u();
    x.elemOffset = i.i();
    x.stride = i.i();
    x.inSeg = i.b();
    x.aliasClass = (uint8_t)i.u();
    x.args.resize(i.n());
    for (auto& a : x.args) get(i, a);
    x.callConv = i.e<ir::CallConv>();
    x.isRegparm = i.b();
    x.isTailCall = i.b();
    x.callSig = i.str();
    x.switchCases.resize(i.n());
    for (auto& [v, l] : x.switchCases) { v = i.s(); l = i.str(); }
    x.phiIncoming.resize(i.n());
    for (auto& [v, l] : x.phiIncoming) { get(i, v); l = i.str(); }
    x.asmText = i.str();
    get(i, x.loc);
    get(i, x.callLoc);
}

template <class T> void getSet(In& i, std::set<T>& v) {
    v.clear();
    for (uint64_t n = i.u(); n; n--) {
        if constexpr (std::is_same_v<T, std::string>) v.insert(i.str()); else v.insert((T)i.u());
    }
}

void get(In& i, ir::Function& f) {
    f.name = i.str();
    f.returnType = i.e<ir::Type>();
    f.conv = i.e<ir::CallConv>();
    f.paramTypes.resize(i.n());
    for (auto& t : f.paramTypes) t = i.e<ir::Type>();
    f.paramNames.resize(i.n());
    for (auto& n : f.paramNames) n = i.str();
    f.isVariadic = i.b();
    f.ptrSig = i.str();
    f.isStatic = i.b();
    f.isWeak = i.b();
    f.isMethod = i.b();
    f.noOptimize = i.b();
    f.isInterrupt = i.b();
    f.isNaked = i.b();
    f.isRegparm = i.b();
    f.retCarry = i.b();
    f.retRegs = i.b();
    f.budgetCycles = i.s();
    f.budgetBytes = i.s();
    f.budgetStack = i.s();
    f.budgetZp = i.s();
    f.budgetTotal = i.s();
    f.budgetExact = i.b();
    f.budgetFile = i.str();
    f.budgetLine = (int)i.s();
    f.budgetColumn = (int)i.s();
    f.isFar = i.b();
    f.bank = i.i();
    f.section = i.str();
    f.isNested = i.b();
    f.coldAtEnd = i.b();
    getSet(i, f.asmRefs);
    f.isRecurse = i.b();
    f.inlineCandidate = i.b();
    f.noInline = i.b();
    for (uint64_t n = i.u(); n; n--) { std::string k = i.str(); f.optOverrides[k] = i.b(); }
    f.argLists = i.b();
    f.inlineVars = i.b();
    for (uint64_t n = i.u(); n; n--) { uint32_t k = (uint32_t)i.u(); f.askedVarNames[k] = i.str(); }
    for (uint64_t n = i.u(); n; n--) { uint32_t k = (uint32_t)i.u(); get(i, f.askedVarLocs[k]); }
    getSet(i, f.addressTakenLabels);
    f.retAddrSlot = i.i();
    f.align = i.i();
    f.staticLinkVreg = i.i();
    f.declLine = i.i();
    f.declFile = i.str();
    f.declColumn = i.i();
    f.blocks.resize(i.n());
    for (auto& bl : f.blocks) {
        bl.label = i.str();
        bl.cold = i.b();
        bl.insts.resize(i.n());
        for (auto& in : bl.insts) get(i, in);
    }
    f.nextVreg = (uint32_t)i.u();
    getSet(i, f.localSlotVregs);
    for (uint64_t n = i.u(); n; n--) { uint32_t k = (uint32_t)i.u(); f.vregOffsets[k] = i.i(); }
    for (uint64_t n = i.u(); n; n--) { uint32_t k = (uint32_t)i.u(); f.vregTypes[k] = i.e<ir::Type>(); }
    for (uint64_t n = i.u(); n; n--) { uint32_t k = (uint32_t)i.u(); f.vregSizes[k] = i.i(); }
    for (uint64_t n = i.u(); n; n--) { uint32_t k = (uint32_t)i.u(); f.assumedZero[k] = i.u(); }
    for (uint64_t n = i.u(); n; n--) { uint32_t k = (uint32_t)i.u(); f.vregAlign[k] = i.i(); }
    for (uint64_t n = i.u(); n; n--) { std::string k = i.str(); f.localNames[k] = (uint32_t)i.u(); }
    for (uint64_t n = i.u(); n; n--) { std::string k = i.str(); f.debugTypes[k] = i.str(); }
    f.localNamesOrder.resize(i.n());
    for (auto& n : f.localNamesOrder) n = i.str();
    getSet(i, f.memoryVregs);
    getSet(i, f.volatileVregs);
    getSet(i, f.sretBufVregs);
    getSet(i, f.plainPtrVregs);
    getSet(i, f.restrictVregs);
    getSet(i, f.registerVregs);
    getSet(i, f.registerXVregs);
    getSet(i, f.registerYVregs);
    getSet(i, f.registerZVregs);
    f.originalIsLeaf = i.b();
    getSet(i, f.originalCallees);
}

void get(In& i, ir::Module::GlobalVar& g) {
    g.name = i.str();
    g.type = i.e<ir::Type>();
    g.size = i.i();
    g.isConst = i.b();
    g.isStatic = i.b();
    g.hasInitValue = i.b();
    g.initValue = i.s();
    g.initList.resize(i.n());
    for (auto& v : g.initList) v = i.s();
    g.initLabels.resize(i.n());
    for (auto& l : g.initLabels) l = i.str();
    g.vtableMethodNames.resize(i.n());
    for (auto& l : g.vtableMethodNames) l = i.str();
    g.addressSpace = i.i();
    g.align = i.i();
    g.hasImage = i.b();
    g.initBytes.resize(i.n());
    for (auto& v : g.initBytes) v = (uint8_t)i.u();
    for (uint64_t n = i.u(); n; n--) { int k = i.i(); g.initWords[k] = i.str(); }
    for (uint64_t n = i.u(); n; n--) {
        int k = i.i();
        auto& v = g.initStrings[k];
        v.value = i.str(); v.escMask = i.str(); v.encoding = i.i();
    }
    g.noescape = i.b();
    g.section = i.str();
    g.bank = i.i();
    g.farLabel = i.b();
}

void get(In& i, ir::Module& m) {
    m.sourceFile = i.str();
    m.debugGlobals.resize(i.n());
    for (auto& g : m.debugGlobals) { g.name = i.str(); g.symbol = i.str(); g.type = i.str(); g.function = i.str(); g.fileStatic = i.b(); }
    m.debugTypes.resize(i.n());
    for (auto& t : m.debugTypes) t = i.str();
    m.saveZP = i.b();
    m.fastFloat = i.b();
    m.floatVarArg = i.b();
    m.floatSprintfArg = i.b();
    m.floatScanfArg = i.b();
    m.callsVscanf = i.b();
    m.fileAsm.resize(i.n());
    for (auto& a : m.fileAsm) a = i.str();
    m.unpackSites.resize(i.n());
    for (auto& u : m.unpackSites) { u.format = i.i(); u.file = i.str(); u.line = i.i(); u.column = i.i(); u.what = i.str(); }
    m.setBP = i.i();
    m.stackTop = i.i();
    getSet(i, m.asmRefs);
    m.overlay = i.str();
    m.stackSize = i.i();
    m.bssFill = i.i();
    m.maxUnrollBytes = i.i();
    m.functions.clear();
    for (uint64_t n = i.u(); n; n--) { m.functions.emplace_back(); get(i, m.functions.back()); }
    m.externs.resize(i.n());
    for (auto& x : m.externs) x = i.str();
    for (uint64_t n = i.u(); n; n--) { std::string k = i.str(); m.zpExterns[k] = i.i(); }
    for (uint64_t n = i.u(); n; n--) { std::string k = i.str(); m.externSizes[k] = i.i(); }
    for (uint64_t n = i.u(); n; n--) { std::string k = i.str(); m.pureFunctions[k] = i.i(); }
    getSet(i, m.volatileGlobals);
    getSet(i, m.carryFunctions);
    getSet(i, m.regsFunctions);
    m.globals.resize(i.n());
    for (auto& g : m.globals) get(i, g);
    for (uint64_t n = i.u(); n; n--) { std::string k = i.str(); m.sections[k] = (long)i.s(); }
    m.strings.resize(i.n());
    for (auto& s : m.strings) {
        s.label = i.str(); s.value = i.str(); s.escMask = i.str(); s.encoding = i.i();
        s.isAscii = i.b(); s.wide = i.b(); s.noescape = i.b(); s.far = i.b();
    }
}

void get(In& i, CodegenOptions& c) {
    c.relocMode = i.b(); c.zpCall = i.b(); c.staticAlloc = i.b(); c.emitReasons = i.b(); c.sacDebug = i.b();
    c.zpStart = (uint32_t)i.u(); c.prgBase = (uint32_t)i.u(); c.target = i.str();
    c.functionSections = i.b(); c.div1Fix = i.b(); c.f32PtrCall = i.b();
    c.mulCall = i.i();
    c.zpLocals = i.b(); c.zpLocalsMax = i.i();
    c.zpPlan.clear();
    for (uint64_t n = i.u(); n; n--) { std::string f = i.str(); getSet(i, c.zpPlan[f]); }
    c.zpPlanHash = (uint32_t)i.u();
    c.opmark = i.b(); c.clobberTrace = i.b();
    c.zpArgs = i.b(); c.inlineVars = i.b(); c.askedVars = i.e<CodegenOptions::AskedVars>(); c.loopRotation = i.e<CodegenOptions::Rotation>(); c.sacSlotSharing = i.b(); c.frameSlotSharing = i.b();
    c.floatCopyCall = i.b(); c.floatCopyCallAlways = i.b();
    c.linkInlineSize = (int)i.s();
    getSet(i, c.irPassesOn);
    c.irUnrollBytes = (int)i.s();
    c.linkInlineNoGrow = i.b();
    c.lint = i.b(); c.allocReport = i.b();
    c.off = (uint32_t)i.u();
}

}  // namespace

std::vector<uint8_t> irser::write(const ir::Module& module, const CodegenOptions& opts, const std::string& buildId,
                                  const std::string& assemblerArgs, const std::set<std::string>& rotated) {
    Out o;
    o.str(buildId);
    o.str(assemblerArgs);
    put(o, opts);
    put(o, module);
    o.u(rotated.size());
    for (const auto& f : rotated) o.str(f);
    Out head;   // (the magic, the format and the string table before the body)
    std::vector<uint8_t> out{'I', 'R', '4', '5'};
    head.u(FORMAT);
    head.u(o.table.size());
    for (const std::string* t : o.table) {
        head.u(t->size());
        head.body.insert(head.body.end(), t->begin(), t->end());
    }
    out.insert(out.end(), head.body.begin(), head.body.end());
    out.insert(out.end(), o.body.begin(), o.body.end());
    return out;
}

bool irser::read(const std::vector<uint8_t>& data, Record& record, std::string& error) {
    try {
        if (data.size() < 4 || data[0] != 'I' || data[1] != 'R' || data[2] != '4' || data[3] != '5')
            throw std::runtime_error("not an IR record");
        In i(data);
        i.at = 4;
        uint64_t format = i.u();
        if (format != FORMAT) throw std::runtime_error("IR record format " + std::to_string(format) + ", not " +
                                                       std::to_string(FORMAT));
        i.table.resize(i.n());
        for (auto& t : i.table) {
            uint64_t n = i.u();
            if (n > data.size() - i.at) throw std::runtime_error("the record ends early");
            t.assign(data.begin() + i.at, data.begin() + i.at + n);
            i.at += n;
        }
        record.buildId = i.str();
        record.assemblerArgs = i.str();
        get(i, record.opts);
        record.module = ir::Module{};
        get(i, record.module);
        record.rotated.clear();
        for (uint64_t n = i.u(); n > 0; n--) record.rotated.insert(i.str());
        if (i.at != data.size()) throw std::runtime_error("bytes after the module");
        validate(record.module);
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

// --- validate (#1114) ------------------------------------------------------
// The checks of a read module that the code generator assumes of cc45's IR
namespace {

[[noreturn]] void invalid(const ir::Function* f, const std::string& what) {
    throw std::runtime_error((f ? "function '" + f->name + "': " : std::string()) + what);
}

void checkType(const ir::Function* f, ir::Type t) {
    if ((unsigned)t > (unsigned)ir::Type::F32) invalid(f, "a type out of range");
}

void checkOperand(const ir::Function& f, const ir::Operand& o) {
    if ((unsigned)o.kind > (unsigned)ir::OperandKind::FRAME_RELATIVE) invalid(&f, "an operand kind out of range");
    checkType(&f, o.type);
    if (o.kind == ir::OperandKind::VREG && o.vregId >= f.nextVreg)
        invalid(&f, "virtual register %" + std::to_string(o.vregId) + " out of range");
}

}  // namespace

void irser::validate(const ir::Module& m) {
    for (const auto& g : m.globals) checkType(nullptr, g.type);
    for (const auto& f : m.functions) {
        checkType(&f, f.returnType);
        if ((unsigned)f.conv > (unsigned)ir::CallConv::STATIC) invalid(&f, "a convention out of range");
        for (auto t : f.paramTypes) checkType(&f, t);
        if (f.paramNames.size() != f.paramTypes.size()) invalid(&f, "its parameters' names and types differ in number");
        if (f.blocks.empty()) invalid(&f, "no blocks");
        std::set<std::string> labels;
        for (const auto& b : f.blocks)
            if (!labels.insert(b.label).second) invalid(&f, "block '" + b.label + "' twice");
        auto vreg = [&](uint32_t v, const char* what) {
            if (v >= f.nextVreg) invalid(&f, std::string(what) + " %" + std::to_string(v) + " out of range");
        };
        for (const auto& [k, v] : f.vregTypes) { vreg(k, "a virtual register's type:"); checkType(&f, v); }
        for (const auto& [k, v] : f.vregSizes) vreg(k, "a virtual register's size:");
        for (const auto& [k, v] : f.vregOffsets) vreg(k, "a virtual register's offset:");
        for (const auto& [k, v] : f.vregAlign) vreg(k, "a virtual register's alignment:");
        for (const auto& [k, v] : f.assumedZero) vreg(k, "an assumption's virtual register");
        for (const auto& [k, v] : f.localNames) vreg(v, "a local's virtual register");
        for (const auto& [k, v] : f.askedVarNames) vreg(k, "an __inline_var's virtual register");
        for (const auto& [k, v] : f.askedVarLocs) vreg(k, "an __inline_var's virtual register");
        for (const auto* s : {&f.localSlotVregs, &f.memoryVregs, &f.volatileVregs, &f.sretBufVregs, &f.plainPtrVregs,
                              &f.restrictVregs, &f.registerVregs, &f.registerXVregs, &f.registerYVregs,
                              &f.registerZVregs})
            for (uint32_t v : *s) vreg(v, "a virtual register");
        if (f.staticLinkVreg >= 0) vreg((uint32_t)f.staticLinkVreg, "the static link's virtual register");
        auto label = [&](const ir::Operand& o, const char* what) {
            if (o.kind != ir::OperandKind::LABEL) invalid(&f, std::string(what) + " not a label");
            if (!labels.count(o.name)) invalid(&f, std::string(what) + " '" + o.name + "' not a block of it");
        };
        auto need = [&](const ir::Operand& o, const char* what) {
            if (o.isNone()) invalid(&f, std::string("an instruction without its ") + what);
        };
        for (const auto& b : f.blocks)
            for (const auto& in : b.insts) {
                if ((unsigned)in.op > (unsigned)ir::Op::ASSUME) invalid(&f, "an instruction out of range");
                checkType(&f, in.resultType);
                if ((unsigned)in.callConv > (unsigned)ir::CallConv::STATIC) invalid(&f, "a convention out of range");
                checkOperand(f, in.dest);
                checkOperand(f, in.src1);
                checkOperand(f, in.src2);
                for (const auto& a : in.args) checkOperand(f, a);
                for (const auto& [v, l] : in.phiIncoming) {
                    checkOperand(f, v);
                    if (!labels.count(l)) invalid(&f, "a phi's block '" + l + "' not a block of it");
                }
                for (const auto& [v, l] : in.switchCases)
                    if (!labels.count(l)) invalid(&f, "a switch's case '" + l + "' not a block of it");
                switch (in.op) {
                    case ir::Op::BR: label(in.src1, "a branch's target"); break;
                    case ir::Op::BR_COND:
                        need(in.src1, "condition");
                        label(in.dest, "a branch's target");
                        label(in.src2, "a branch's target");
                        break;
                    case ir::Op::SWITCH: need(in.src1, "value"); label(in.src2, "a switch's default"); break;
                    case ir::Op::ADDR_UPLEVEL: if (in.args.size() < 2) invalid(&f, "addr_uplevel without its operands"); break;
                    case ir::Op::ADDR_ELEM: case ir::Op::TRAMPOLINE:
                        if (in.args.empty()) invalid(&f, std::string(ir::opName(in.op)) + " without its operands");
                        break;
                    case ir::Op::ASSUME: if (in.args.size() < 3) invalid(&f, "assume without its range"); break;
                    default: break;
                }
            }
    }
}
