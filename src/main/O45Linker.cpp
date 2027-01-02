#include <bitset>
#include "BudgetCheck.hpp"
#include "O45Linker.hpp"
#include "Pack45.hpp"
#include "UnpackFormats.hpp"
#include "O45OverlayFile.hpp"
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <numeric>
#include <queue>
#include <sstream>
#include <cstring>
#include <cstdint>
#include <set>
#include <map>
#include <functional>
#include "LinkerLog.hpp"
#include <iostream>
#include <streambuf>
#include <cstdarg>
#include <cstdio>

// printf into a std::string, as long as it needs to be (#709: messages and
// map lines with names and paths in them were cut at a fixed buffer's size)
static std::string strprintf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static std::string strprintf(const char* fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    std::string r;
    if (n > 0) {
        r.resize((size_t)n + 1);
        vsnprintf(&r[0], r.size(), fmt, ap2);
        r.resize((size_t)n);
    }
    va_end(ap2);
    return r;
}

// ln45's verbosity (-v, -vv); see LinkerLog.hpp

// =============================================================================
// O45RelocDecoder — inverse of O45RelocEncoder
// =============================================================================

std::vector<O45Reloc> O45RelocDecoder::decode(const std::vector<uint8_t>& raw) {
    std::vector<O45Reloc> out;
    size_t pos = 0;
    uint32_t offset = 0;

    while (pos < raw.size()) {
        uint8_t delta = raw[pos++];
        if (delta == O45_RELOC_END) break;

        // Handle escape sequences ($FF $00: an entry at the current offset,
        // the first at offset 0)
        if (delta == O45_RELOC_ESCAPE && pos < raw.size() && raw[pos] == 0x00) {
            pos++;
            delta = 0;
        }
        while (delta == O45_RELOC_ESCAPE) {
            offset += O45_RELOC_SKIP;
            if (pos >= raw.size()) return out;
            delta = raw[pos++];
        }
        offset += delta;

        if (pos >= raw.size()) break;
        uint8_t typeSeg = raw[pos++];

        O45Reloc r;
        r.offset = offset;
        r.type = (O45RelocType)(typeSeg & O45_RTYPE_MASK);
        r.segment = (O45Segment)(typeSeg & O45_RSEG_MASK);

        // R_HIGH and R_LOWX have an extra byte
        if (o45RelocHasExtra(r.type)) {
            if (pos >= raw.size()) break;
            r.extra = raw[pos++];
        }

        // External references have a 4-byte symbol index
        // (O45Reader always widens 16-bit .o65 indices to 4 bytes)
        if (r.segment == SEG_EXTERNAL) {
            if (pos + 4 > raw.size()) break;
            r.symbolIndex = raw[pos] | (raw[pos+1] << 8) | (raw[pos+2] << 16) | (raw[pos+3] << 24);
            pos += 4;
        }

        out.push_back(r);
    }

    return out;
}

// =============================================================================
// O45Linker
// =============================================================================

void O45Linker::addObject(const std::string& filename, const O45File& obj) {
    objects_.push_back({filename, obj, 0, 0, 0, 0, {}});
}

void O45Linker::addLibrary(const std::string& filename, const Ar45Archive& lib) {
    libraries_.push_back({filename, lib});
}

// Selectively pull library members that resolve undefined symbols.
// Iterates until no more symbols can be resolved (handles chains where
// pulling member A introduces a new import satisfied by member B).
bool O45Linker::resolveLibraries(std::string& errorMsg) {
    // Collect all defined symbols from current objects
    std::set<std::string> defined;
    for (const auto& input : objects_) {
        for (const auto& exp : input.obj.exports) {
            defined.insert(exp.name);
        }
    }

    // Collect all undefined symbols from current objects
    std::set<std::string> undefined;
    for (const auto& input : objects_) {
        for (const auto& imp : input.obj.imports) {
            if (!defined.count(imp.name)) undefined.insert(imp.name);
            // __thunk_s2z_<f> (#1335): ln45 makes it, from <f>
            if (imp.name.rfind("__thunk_s2z_", 0) == 0 && !defined.count(imp.name.substr(12)))
                undefined.insert(imp.name.substr(12));
        }
    }
    for (const auto& n : forcedUndefined_) undefined.insert(n);   // (the overlay runtime)
    for (const auto& n : required_) undefined.insert(n);          // (addRequired)

    // Track which library members have been pulled in
    std::set<std::string> pulledMembers; // "libname:membername"

    bool changed = true;
    while (changed && !undefined.empty()) {
        changed = false;
        for (const auto& libEntry : libraries_) {
            for (const auto& sym : libEntry.lib.symbols) {
                if (!undefined.count(sym.name)) continue;

                std::string key = libEntry.filename + ":" + libEntry.lib.members[sym.memberIndex].name;
                if (pulledMembers.count(key)) continue;

                // Pull this member
                const auto& member = libEntry.lib.members[sym.memberIndex];
                O45File obj;
                std::string err;
                if (!O45Reader::read(member.data, obj, err)) {
                    errorMsg = "error reading " + member.name + " from " +
                               libEntry.filename + ": " + err;
                    return false;
                }

                objects_.push_back({libEntry.filename + "(" + member.name + ")", obj, 0, 0, 0, 0, {}});
                pulledMembers.insert(key);
                changed = true;

                // Update defined/undefined sets (a required name, addRequired:
                // only by a strong definition, not crt0's weak default)
                for (const auto& exp : obj.exports) {
                    defined.insert(exp.name);
                    if (!(exp.isWeak() && required_.count(exp.name))) undefined.erase(exp.name);
                }
                for (const auto& imp : obj.imports) {
                    if (!defined.count(imp.name)) undefined.insert(imp.name);
                    if (imp.name.rfind("__thunk_s2z_", 0) == 0 && !defined.count(imp.name.substr(12)))
                        undefined.insert(imp.name.substr(12));   // (#1335)
                }
            }
        }
    }

    // A library member's reference bound to the program's own definition of
    // a name a library defines (not weak: those are meant to be replaced),
    // e.g. a program's unpack() taking the overlay loader's call (#346)
    if (warnStream_ && warnOverride_ && !pulledMembers.empty()) {
        std::map<std::string, std::string> progDef;   // strong definitions of the objects given
        for (const auto& input : objects_) {
            if (input.filename.find(".lib(") != std::string::npos) continue;
            for (const auto& exp : input.obj.exports)
                if (!exp.isWeak() && exp.segmentId() != SEG_ABSOLUTE) progDef.emplace(exp.name, input.filename);
        }
        // (a name a linked object defines weakly, as crt0 does _init_features,
        // whose strong library definition is in a member the link did not
        // pull in: the program's replaces only the weak default, as
        // crt0_mega65.o45 named with the program does, #741. A program's
        // own putchar, which nothing defines weakly, still warns; so does a
        // strong member that was linked anyway.)
        std::set<std::string> linkedMembers, weakDef;
        for (const auto& input : objects_) {
            if (input.filename.find(".lib(") != std::string::npos) linkedMembers.insert(input.filename);
            for (const auto& exp : input.obj.exports)
                if (exp.isWeak()) weakDef.insert(exp.name);
        }
        std::set<std::string> warned;
        for (const auto& input : objects_) {
            if (input.filename.find(".lib(") == std::string::npos) continue;
            for (const auto& imp : input.obj.imports) {
                auto d = progDef.find(imp.name);
                if (d == progDef.end() || warned.count(imp.name)) continue;
                std::string libDef;   // the library member defining it (not weak)
                for (const auto& libEntry : libraries_) {
                    for (const auto& sym : libEntry.lib.symbols) {
                        if (sym.name != imp.name) continue;
                        const auto& member = libEntry.lib.members[sym.memberIndex];
                        O45File obj;
                        std::string err;
                        if (!O45Reader::read(member.data, obj, err)) continue;
                        for (const auto& exp : obj.exports)
                            if (exp.name == imp.name && !exp.isWeak())
                                libDef = libEntry.filename + "(" + member.name + ")";
                        if (!libDef.empty()) break;
                    }
                    if (!libDef.empty()) break;
                }
                if (libDef.empty() || (weakDef.count(imp.name) && !linkedMembers.count(libDef))) continue;
                warned.insert(imp.name);
                *warnStream_ << "ln45: warning: '" << imp.name << "' of " << d->second << " overrides the library's ("
                             << libDef << "), which " << input.filename << " uses" << std::endl;
            }
        }
    }

    (void)errorMsg;
    return true;
}

// Dead code removal before layout. resolveLibraries pulls a member for every
// undefined name, also names only a member pulled earlier needs, and keeps a
// member whose weak definitions all lost to strong ones; a member's unused
// functions come along too. ln45 keeps what is reachable from the roots --
// the command-line objects (whole), the startup code (an "init"
// sub-segment) and KEEP sections -- and drops the rest.
//
// The units: each section of a sectioned object (OPT_SECTIONS), and per
// object its residual (the bytes no section covers, live whenever anything
// of the object is). An unsectioned object is just its residual. A live
// unit's relocations make their targets live: an import through the
// definition the link uses (the first strong one, else the first weak one;
// X__ar / X__ar_N reach X), an internal relocation through its section
// reference (OPT_SECTREF) or the section its stored value lies in.
//
// Objects with nothing live are dropped; a sectioned object with dead
// sections is rewritten without them (compactObject), so the later stages
// see ordinary objects.
namespace {
struct UnitMap {
    // sections of one segment, sorted by offset: [offset, end) -> section index
    std::map<uint8_t, std::vector<std::pair<std::pair<uint32_t, uint32_t>, int>>> bySeg;
    int residual = 0;   // the residual's unit index (= number of sections)
    int unitAt(uint8_t seg, uint32_t off) const {
        auto it = bySeg.find(seg);
        if (it == bySeg.end()) return residual;
        for (const auto& [range, idx] : it->second)
            if (off >= range.first && off < range.second) return idx;
        return residual;
    }
};
}

static bool compactable(const O45File& o) {
    if (o.sections.empty()) return false;
    int textParts = 0;
    for (const auto& sa : o.segAttrs) if (sa.segId == SEG_TEXT) textParts++;
    return textParts <= 1;
}

static UnitMap unitMapOf(const O45File& o) {
    UnitMap m;
    if (!compactable(o)) return m;   // residual only (unit 0)
    for (size_t i = 0; i < o.sections.size(); i++) {
        const auto& s = o.sections[i];
        m.bySeg[s.segId].push_back({{s.offset, s.offset + s.length}, (int)i});
    }
    for (auto& [seg, v] : m.bySeg) std::sort(v.begin(), v.end());
    m.residual = (int)o.sections.size();
    return m;
}

// An internal relocation's stored value as the linker reads it (applyRelocs)
static uint32_t storedValue(const O45Reloc& r, const std::vector<uint8_t>& body) {
    if (r.offset >= body.size()) return 0;
    if (r.type == R_HIGH) return (uint32_t)(body[r.offset] << 8) | r.extra;
    if (r.type == R_LOWX) return ((uint32_t)r.extra << 8) | body[r.offset];
    uint32_t v = 0;
    int n = o45RelocPatchSize((uint8_t)r.type);
    for (int i = 0; i < n && r.offset + i < body.size(); i++) v |= (uint32_t)body[r.offset + i] << (8 * i);
    return v;
}

static uint32_t segOrigBase(const O45File& o, uint8_t seg) {
    switch (seg) {
        case SEG_TEXT: return o.tbase;
        case SEG_DATA: return o.dbase;
        case SEG_BSS:  return o.bbase;
        case SEG_ZP:   return o.zbase;
        default:       return 0;
    }
}

void O45Linker::gcSections(size_t numRoots) {
    size_t n = objects_.size();
    std::vector<UnitMap> maps(n);
    std::vector<std::vector<O45Reloc>> textR(n), dataR(n);
    std::vector<std::map<std::pair<uint8_t, uint32_t>, int>> refUnit(n);   // (kind, key) -> unit
    std::vector<std::vector<std::pair<int, uint32_t>>> importRefs(n);     // .ref: (unit, import index)
    std::vector<std::set<uint32_t>> refImports(n);                          // imports with a .ref
    for (size_t i = 0; i < n; i++) {
        const auto& o = objects_[i].obj;
        maps[i] = unitMapOf(o);
        textR[i] = O45RelocDecoder::decode(o.textRelocs);
        dataR[i] = O45RelocDecoder::decode(o.dataRelocs);
        if (compactable(o))
            for (const auto& r : o.sectRefs) {
                int u = r.section == O45_SECT_RESIDUAL ? maps[i].residual : r.section;
                if (r.kind == O45_SECTREF_IMPORT) {
                    importRefs[i].push_back({u, r.key});
                    refImports[i].insert(r.key);
                } else {
                    refUnit[i][{r.kind, r.key}] = u;
                }
            }
    }
    // the definition each name binds to
    std::map<std::string, std::pair<size_t, size_t>> strongDef, weakDef;   // name -> (object, export)
    for (size_t i = 0; i < n; i++)
        for (size_t e = 0; e < objects_[i].obj.exports.size(); e++) {
            const auto& exp = objects_[i].obj.exports[e];
            (exp.isWeak() ? weakDef : strongDef).emplace(exp.name, std::make_pair(i, e));
            // a __section variable (cc45.sectvar.NAME.<sym>): ln45 defines
            // <sym>; its object is what a reference to it needs
            if (exp.name.rfind("cc45.sectvar.", 0) == 0) {
                size_t dot = exp.name.find('.', 13);
                if (dot != std::string::npos) strongDef.emplace(exp.name.substr(dot + 1), std::make_pair(i, e));
            }
        }
    // A strong definition overrides a weak one only when its object is live
    // (#358): a member pulled in by a reference from code that is then
    // dropped must not replace a weak default. The walk is repeated, a strong
    // definition counted only in an object the walk before found live (the
    // first: the roots), until no more objects become live
    std::vector<bool> strongOk(n, false);
    std::function<bool(const std::string&, std::pair<size_t, size_t>&)> definer;
    definer = [&](const std::string& name, std::pair<size_t, size_t>& out) -> bool {
        // __thunk_s2z_<f>, a ZP function's address taken in stack-convention
        // code (#1335): made at link time, it keeps <f>
        if (name.rfind("__thunk_s2z_", 0) == 0 && !strongDef.count(name) && !weakDef.count(name))
            return definer(name.substr(12), out);
        auto it = strongDef.find(name);
        auto wk = weakDef.find(name);
        if (it != strongDef.end() && (strongOk[it->second.first] || wk == weakDef.end())) {
            out = it->second;
            return true;
        }
        if (wk == weakDef.end()) return false;
        out = wk->second;
        return true;
    };
    auto exportUnit = [&](size_t i, size_t e) {
        auto r = refUnit[i].find({O45_SECTREF_EXPORT, (uint32_t)e});
        if (r != refUnit[i].end()) return r->second;
        const auto& exp = objects_[i].obj.exports[e];
        uint8_t seg = exp.segmentId();
        if (seg < SEG_TEXT || seg > SEG_ZP) return maps[i].residual;
        return maps[i].unitAt(seg, exp.offset);
    };
    // the unit an internal relocation (in the text or data table) points into
    auto internalTarget = [&](size_t i, bool inText, const O45Reloc& r) {
        auto ref = refUnit[i].find({(uint8_t)(inText ? O45_SECTREF_TEXT_RELOC : O45_SECTREF_DATA_RELOC), r.offset});
        if (ref != refUnit[i].end()) return ref->second;
        const auto& o = objects_[i].obj;
        uint32_t v = storedValue(r, inText ? o.textBody : o.dataBody);
        return maps[i].unitAt((uint8_t)r.segment, v - segOrigBase(o, (uint8_t)r.segment));
    };

    std::vector<std::vector<bool>> live(n);
    std::vector<std::pair<size_t, int>> work;
    // .linkif sections (#1264): kept only when another object defines their
    // name, never by a reference (one to its start is to the code after it)
    // (a reference to one keeps the code that runs into it; the code on its
    // two sides -- a function's parts -- is kept together)
    struct CondSec { std::string name; int before, after; };
    std::vector<std::map<int, CondSec>> condOf(n);
    std::vector<std::map<int, std::vector<int>>> tiedTo(n);
    for (size_t i = 0; i < n; i++)
        if (compactable(objects_[i].obj)) {
            int res = maps[i].residual;
            for (const auto& c : objects_[i].obj.sectConds) {
                int b = c.before == O45_SECT_RESIDUAL ? res : c.before, a = c.after == O45_SECT_RESIDUAL ? res : c.after;
                condOf[i][c.section] = {c.name, b, a};
                if (a != b && a != res && b != res) { tiedTo[i][a].push_back(b); tiedTo[i][b].push_back(a); }
            }
        }
    std::function<void(size_t, int)> mark = [&](size_t i, int u) {
        auto co = condOf[i].find(u);
        if (co != condOf[i].end()) u = co->second.before;
        if (live[i][u]) return;
        live[i][u] = true;
        work.push_back({i, u});
        int res = maps[i].residual;
        if (!live[i][res]) { live[i][res] = true; work.push_back({i, res}); }   // the residual comes along
        auto tt = tiedTo[i].find(u);
        if (tt != tiedTo[i].end()) for (int v : tt->second) mark(i, v);
    };
    for (size_t i = 0; i < n && i < numRoots; i++) strongOk[i] = true;
    // --gc-inputs: the input objects are not roots themselves -- when there
    // is startup code to reach them from (else they stay whole)
    if (gcInputs_) {
        bool hasInit = false;
        for (size_t i = 0; i < n; i++)
            for (const auto& sa : objects_[i].obj.segAttrs) if (sa.name == "init") hasInit = true;
        if (hasInit) numRoots = 0;
    }
    for (bool again = true; again; ) {
    for (size_t i = 0; i < n; i++) live[i].assign(maps[i].residual + 1, false);
    work.clear();
    for (const auto& name : keepSymbols_) {   // -u
        std::pair<size_t, size_t> d;
        // (a required name, addRequired: its strong definition, over a weak
        // default the live code would otherwise bind to)
        auto sd = strongDef.find(name);
        if (required_.count(name) && sd != strongDef.end()) d = sd->second;
        else if (!definer(name, d)) continue;
        mark(d.first, exportUnit(d.first, d.second));
    }
    // the initial values of __section variables are copied at startup,
    // used or not (a section can hold data for the hardware: a character set)
    for (size_t i = 0; i < n; i++)
        for (size_t e = 0; e < objects_[i].obj.exports.size(); e++)
            if (objects_[i].obj.exports[e].name.rfind("cc45.sectinit.", 0) == 0) mark(i, exportUnit(i, e));
    for (size_t i = 0; i < n; i++) {
        bool root = i < numRoots;
        for (const auto& sa : objects_[i].obj.segAttrs) if (sa.name == "init") root = true;
        // (startup code with .linkif sections, #1264: its other sections
        // too are linked only when something uses them -- crt0's defaults)
        if (root && !condOf[i].empty() && i >= numRoots) {
            mark(i, maps[i].residual);
            for (size_t s = 0; s < objects_[i].obj.sections.size(); s++)
                if (objects_[i].obj.sections[s].keep) mark(i, (int)s);
            continue;
        }
        if (root) { for (int u = 0; u <= maps[i].residual; u++) mark(i, u); continue; }   // (not its .linkif sections)
        if (compactable(objects_[i].obj))
            for (size_t s = 0; s < objects_[i].obj.sections.size(); s++)
                if (objects_[i].obj.sections[s].keep) mark(i, (int)s);
    }
    // a .linkif section's condition: the name's definition is a strong one
    // -- a weak default (the object's own, or a library member of defaults)
    // does nothing the call needs; no definition at all keeps the call (its
    // error stays) -- or, __zp_init, ln45 generates it (a live object has a
    // __zp or __section variable with an initial value, or __section code)
    auto condHolds = [&](size_t i, const std::string& name) {
        (void)i;
        if (name == "__zp_init") {
            for (size_t k = 0; k < n; k++) {
                if (!live[k][maps[k].residual]) continue;
                for (const auto& e : objects_[k].obj.exports)
                    if (e.name.rfind("cc45.zpinit.", 0) == 0 || e.name.rfind("cc45.sectinit.", 0) == 0) return true;
                for (const auto& sa : objects_[k].obj.segAttrs)
                    if (sa.segId == SEG_TEXT && sa.name.rfind("sect.", 0) == 0) return true;
            }
        }
        std::pair<size_t, size_t> d;
        if (!definer(name, d)) return true;
        return !objects_[d.first].obj.exports[d.second].isWeak();
    };
    for (bool more = true; more; ) {
    more = false;
    while (!work.empty()) {
        auto [i, u] = work.back();
        work.pop_back();
        const auto& o = objects_[i].obj;
        for (int t = 0; t < 2; t++) {
            bool inText = t == 0;
            for (const auto& r : inText ? textR[i] : dataR[i]) {
                if (maps[i].unitAt(inText ? SEG_TEXT : SEG_DATA, r.offset) != u) continue;
                if (r.segment == SEG_EXTERNAL) {
                    if (r.symbolIndex >= o.imports.size()) continue;
                    std::string name = o.imports[r.symbolIndex].name;
                    std::pair<size_t, size_t> d;
                    bool found = definer(name, d);
                    if (!found) {
                        size_t ar = name.rfind("__ar");
                        if (ar != std::string::npos) found = definer(name.substr(0, ar), d);
                    }
                    if (found) mark(d.first, exportUnit(d.first, d.second));
                } else {
                    mark(i, internalTarget(i, inText, r));
                }
            }
        }
        // .ref: the unit needs an import's definition (no relocation)
        for (const auto& [ru, k] : importRefs[i]) {
            if (ru != u || k >= o.imports.size()) continue;
            std::pair<size_t, size_t> d;
            if (definer(o.imports[k].name, d)) mark(d.first, exportUnit(d.first, d.second));
        }
        // an import no relocation uses (a .extern for its side effect) still pulls its definer
        if (u == maps[i].residual)
            for (size_t k = 0; k < o.imports.size(); k++) {
                const auto& imp = o.imports[k];
                if (refImports[i].count((uint32_t)k)) continue;   // tied to a section by .ref
                std::pair<size_t, size_t> d;
                bool found = definer(imp.name, d);
                if (!found) {
                    size_t ar = imp.name.rfind("__ar");
                    if (ar != std::string::npos) found = definer(imp.name.substr(0, ar), d);
                }
                bool used = false;
                for (const auto* tab : {&textR[i], &dataR[i]})
                    for (const auto& r : *tab) if (r.segment == SEG_EXTERNAL && r.symbolIndex < o.imports.size() &&
                                                   o.imports[r.symbolIndex].name == imp.name) { used = true; break; }
                if (found && !used) mark(d.first, exportUnit(d.first, d.second));
            }
    }
    for (size_t i = 0; i < n; i++) {
        if (!live[i][maps[i].residual]) continue;
        for (const auto& [u, cs] : condOf[i])
            if (!live[i][u] && live[i][cs.before] && condHolds(i, cs.name)) {
                live[i][u] = true;
                work.push_back({i, u});
                more = true;
            }
    }
    }
    // the objects found live now count their strong definitions: walk again
    // when that adds any
    again = false;
    for (size_t i = 0; i < n; i++)
        if (live[i][maps[i].residual] && !strongOk[i]) { strongOk[i] = true; again = true; }
    }

    for (size_t i = 0; i < n; i++)
        if (live[i][maps[i].residual])
            for (const auto& [u, cs] : condOf[i])
                if (!live[i][u]) droppedLinkIfs_.insert(cs.name);
    std::vector<InputObject> kept;
    for (size_t i = 0; i < n; i++) {
        if (!live[i][maps[i].residual]) { discardedObjects_.push_back(objects_[i].filename); continue; }
        if (compactable(objects_[i].obj)) {
            std::vector<bool> keepSec(live[i].begin(), live[i].end() - 1);
            uint32_t before = objects_[i].obj.tlen + objects_[i].obj.dlen;
            size_t dropped = std::count(keepSec.begin(), keepSec.end(), false);
            if (dropped) {
                std::string err;
                O45File compacted;
                if (!compactObject(objects_[i].obj, keepSec, textR[i], dataR[i], refUnit[i], importRefs[i], compacted, err)) {
                    gcErrors_.push_back(objects_[i].filename + ": " + err);
                } else {
                    discardedSections_.push_back({objects_[i].filename, dropped,
                        before - (compacted.tlen + compacted.dlen)});
                    for (size_t s = 0; s < keepSec.size(); s++)
                        if (!keepSec[s]) discardedSectionNames_.push_back(objects_[i].filename + ": " +
                            objects_[i].obj.sections[s].name + " (" + std::to_string(objects_[i].obj.sections[s].length) + " bytes)");
                    objects_[i].obj = std::move(compacted);
                }
            }
        }
        kept.push_back(std::move(objects_[i]));
    }
    objects_ = std::move(kept);
}

// Rewrite a sectioned object without its dead sections: segment bodies and
// lengths shrink (a kept section keeps its offset modulo its alignment),
// relocation sites, exports, line info and the text sub-segment move, and the
// stored values of internal relocations follow their targets
bool O45Linker::compactObject(const O45File& o, const std::vector<bool>& keepSec,
                              const std::vector<O45Reloc>& textRel, const std::vector<O45Reloc>& dataRel,
                              const std::map<std::pair<uint8_t, uint32_t>, int>& refUnit,
                              const std::vector<std::pair<int, uint32_t>>& importRefs,
                              O45File& out, std::string& err) {
    UnitMap m = unitMapOf(o);
    int residual = m.residual;
    // pieces per segment: [oldStart, oldEnd) -> newStart, unit
    struct Piece { uint32_t oldStart, oldEnd, newStart; int unit; };
    std::map<uint8_t, std::vector<Piece>> pieces;
    std::map<uint8_t, uint32_t> newLen;
    auto segLen = [&](uint8_t seg) -> uint32_t {
        return seg == SEG_TEXT ? o.tlen : seg == SEG_DATA ? o.dlen : seg == SEG_BSS ? o.blen : o.zlen;
    };
    for (uint8_t seg : {(uint8_t)SEG_TEXT, (uint8_t)SEG_DATA, (uint8_t)SEG_BSS, (uint8_t)SEG_ZP}) {
        uint32_t len = segLen(seg), pos = 0, np = 0;
        auto& v = pieces[seg];
        const auto& secs = m.bySeg[seg];
        size_t k = 0;
        while (pos < len) {
            if (k < secs.size() && secs[k].first.first == pos) {
                int s = secs[k].second;
                uint32_t end = secs[k].first.second;
                if (keepSec[s]) {
                    uint32_t a = 1u << o.sections[s].alignLog2;
                    while (np % a != pos % a) np++;   // the same offset modulo its alignment
                    v.push_back({pos, end, np, s});
                    np += end - pos;
                }
                pos = end;
                k++;
            } else {
                uint32_t end = k < secs.size() ? secs[k].first.first : len;
                v.push_back({pos, end, np, residual});
                np += end - pos;
                pos = end;
            }
        }
        newLen[seg] = np;
    }
    // new offset of an old offset in a unit (an end offset maps to the piece it ends)
    auto mapOff = [&](uint8_t seg, uint32_t off, int unit, uint32_t& outOff) {
        const Piece* best = nullptr;
        for (const auto& p : pieces[seg]) {
            if (p.unit != unit) continue;
            if (off >= p.oldStart && off < p.oldEnd) { best = &p; break; }
            if (off == p.oldEnd && !best) best = &p;
        }
        if (!best) {   // an empty residual (or an offset outside every piece)
            if (unit == residual) { outOff = off; return true; }
            return false;
        }
        outOff = best->newStart + (off - best->oldStart);
        return true;
    };
    auto siteNew = [&](uint8_t seg, uint32_t off, uint32_t& outOff) -> bool {
        int u = m.unitAt(seg, off);
        if (u != residual && !keepSec[u]) return false;   // dead
        return mapOff(seg, off, u, outOff);
    };
    // A dropped .linkif section (#1264): a label at its start is the code
    // after it -- the first byte kept from there on
    std::set<int> condSecs;
    for (const auto& c : o.sectConds) condSecs.insert(c.section);
    auto droppedCondStart = [&](int unit, uint32_t off) {
        return unit != residual && !keepSec[unit] && condSecs.count(unit) && off == o.sections[unit].offset;
    };
    auto mapAfter = [&](uint8_t seg, uint32_t off) -> uint32_t {
        for (const auto& p : pieces[seg])
            if (p.oldStart >= off) return p.newStart;
        return newLen[seg];
    };

    out = o;
    out.sections.clear();
    out.sectRefs.clear();
    out.sectConds.clear();
    // bodies
    for (uint8_t seg : {(uint8_t)SEG_TEXT, (uint8_t)SEG_DATA}) {
        const auto& src = seg == SEG_TEXT ? o.textBody : o.dataBody;
        std::vector<uint8_t> body(newLen[seg], 0);
        for (const auto& p : pieces[seg])
            for (uint32_t b = p.oldStart; b < p.oldEnd && b < src.size(); b++) body[p.newStart + (b - p.oldStart)] = src[b];
        (seg == SEG_TEXT ? out.textBody : out.dataBody) = std::move(body);
    }
    out.tlen = newLen[SEG_TEXT];
    out.dlen = newLen[SEG_DATA];
    out.blen = newLen[SEG_BSS];
    out.zlen = newLen[SEG_ZP];
    // imports: those only dropped code used go (an import no relocation used
    // at all stays: it may be there for its definition's sake); renumber
    std::vector<bool> usedBefore(o.imports.size(), false), usedAfter(o.imports.size(), false);
    for (int t = 0; t < 2; t++)
        for (const auto& r : t == 0 ? textRel : dataRel) {
            if (r.segment != SEG_EXTERNAL || r.symbolIndex >= o.imports.size()) continue;
            usedBefore[r.symbolIndex] = true;
            uint32_t ns;
            if (siteNew(t == 0 ? SEG_TEXT : SEG_DATA, r.offset, ns)) usedAfter[r.symbolIndex] = true;
        }
    for (const auto& [u, k] : importRefs) {   // .ref uses
        if (k >= o.imports.size()) continue;
        usedBefore[k] = true;
        if (u == residual || keepSec[u]) usedAfter[k] = true;
    }
    std::vector<uint32_t> newImportIndex(o.imports.size(), 0);
    out.imports.clear();
    for (size_t k = 0; k < o.imports.size(); k++) {
        if (usedBefore[k] && !usedAfter[k]) continue;
        newImportIndex[k] = (uint32_t)out.imports.size();
        out.imports.push_back(o.imports[k]);
    }

    // relocations: drop dead sites, move live ones, retarget internal values
    for (int t = 0; t < 2; t++) {
        bool inText = t == 0;
        uint8_t siteSeg = inText ? SEG_TEXT : SEG_DATA;
        const auto& srcBody = inText ? o.textBody : o.dataBody;
        auto& body = inText ? out.textBody : out.dataBody;
        std::vector<O45Reloc> kept;
        for (O45Reloc r : inText ? textRel : dataRel) {
            uint32_t ns;
            if (!siteNew(siteSeg, r.offset, ns)) continue;
            uint32_t oldSite = r.offset;
            r.offset = ns;
            if (r.segment == SEG_EXTERNAL && r.symbolIndex < newImportIndex.size())
                r.symbolIndex = newImportIndex[r.symbolIndex];
            if (r.segment != SEG_EXTERNAL) {
                auto ref = refUnit.find({(uint8_t)(inText ? O45_SECTREF_TEXT_RELOC : O45_SECTREF_DATA_RELOC), oldSite});
                O45Reloc probe = r;
                probe.offset = oldSite;
                uint32_t v = storedValue(probe, srcBody);
                uint32_t base = segOrigBase(o, (uint8_t)r.segment);
                uint32_t rel = v - base;
                int unit = ref != refUnit.end() ? ref->second : m.unitAt((uint8_t)r.segment, rel);
                if (r.type != R_LOW && droppedCondStart(unit, rel)) {
                    uint32_t nv = (uint32_t)((int64_t)v + ((int64_t)mapAfter((uint8_t)r.segment, rel) - rel));
                    if (r.type == R_HIGH) {
                        body[r.offset] = (uint8_t)(nv >> 8);
                        r.extra = (uint8_t)nv;
                    } else if (r.type == R_LOWX) {
                        body[r.offset] = (uint8_t)nv;
                        r.extra = (uint8_t)(nv >> 8);
                    } else {
                        int sz = o45RelocPatchSize((uint8_t)r.type);
                        for (int b = 0; b < sz && r.offset + b < body.size(); b++) body[r.offset + b] = (uint8_t)(nv >> (8 * b));
                    }
                    kept.push_back(r);
                    continue;
                }
                if (unit != residual && !keepSec[unit]) {
                    err = "a kept relocation (offset " + std::to_string(oldSite) + ") points into dropped section '" +
                          o.sections[unit].name + "'";
                    return false;
                }
                // the target section's (or residual piece's) move
                int64_t delta = 0;
                if (r.type == R_LOW && ref != refUnit.end()) {
                    // only the low byte is stored: the section's start moves the value
                    // (the residual's pieces must all move alike then: a
                    // dropped .linkif section in it moves the code after it)
                    int64_t moved = INT64_MIN;
                    if (unit == residual && !condSecs.empty()) {
                        for (const auto& p : pieces[(uint8_t)r.segment]) {
                            if (p.unit != residual) continue;
                            int64_t dp = (int64_t)p.newStart - p.oldStart;
                            if (moved != INT64_MIN && dp != moved) {
                                err = "the low byte of an address in the residual (offset " + std::to_string(oldSite) +
                                      ") with a .linkif section dropped before part of it: put its label in a section of its own (.split)";
                                return false;
                            }
                            moved = dp;
                        }
                    }
                    if (moved != INT64_MIN) {
                        delta = moved;
                    } else {
                        uint32_t start = unit == residual ? 0 : o.sections[unit].offset, ns2;
                        if (!mapOff((uint8_t)r.segment, start, unit, ns2)) { err = "unmapped R_LOW target"; return false; }
                        delta = (int64_t)ns2 - start;
                    }
                } else {
                    uint32_t nrel;
                    // a value outside the target unit (one past the end, a negative addend):
                    // move it with the unit's first piece
                    if (!mapOff((uint8_t)r.segment, rel, unit, nrel)) {
                        uint32_t start = unit == residual ? 0 : o.sections[unit].offset;
                        if (!mapOff((uint8_t)r.segment, start, unit, nrel)) { err = "unmapped relocation target"; return false; }
                        nrel = nrel + (rel - start);
                    }
                    delta = (int64_t)nrel - rel;
                }
                uint32_t nv = (uint32_t)((int64_t)v + delta);
                if (r.type == R_HIGH) {
                    body[r.offset] = (uint8_t)(nv >> 8);
                    r.extra = (uint8_t)nv;
                } else if (r.type == R_LOWX) {
                    body[r.offset] = (uint8_t)nv;
                    r.extra = (uint8_t)(nv >> 8);
                } else {
                    int sz = o45RelocPatchSize((uint8_t)r.type);
                    for (int b = 0; b < sz && r.offset + b < body.size(); b++) body[r.offset + b] = (uint8_t)(nv >> (8 * b));
                }
            }
            kept.push_back(r);
        }
        std::sort(kept.begin(), kept.end(), [](const O45Reloc& a, const O45Reloc& b) { return a.offset < b.offset; });
        (inText ? out.textRelocs : out.dataRelocs) = O45RelocEncoder::encode(kept);
    }
    // exports
    out.exports.clear();
    for (size_t e = 0; e < o.exports.size(); e++) {
        auto exp = o.exports[e];
        uint8_t seg = exp.segmentId();
        if (seg >= SEG_TEXT && seg <= SEG_ZP) {
            auto ref = refUnit.find({O45_SECTREF_EXPORT, (uint32_t)e});
            int unit = ref != refUnit.end() ? ref->second : m.unitAt(seg, exp.offset);
            if (droppedCondStart(unit, exp.offset)) {
                exp.offset = mapAfter(seg, exp.offset);
                out.exports.push_back(exp);
                continue;
            }
            if (unit != residual && !keepSec[unit]) continue;
            uint32_t no;
            if (!mapOff(seg, exp.offset, unit, no)) continue;
            exp.offset = no;
        }
        out.exports.push_back(exp);
    }
    // line info and the text sub-segment
    out.lineInfos.clear();
    for (auto li : o.lineInfos) {
        uint32_t no;
        if (!siteNew(SEG_TEXT, li.textOffset, no)) continue;
        li.textOffset = no;
        out.lineInfos.push_back(li);
    }
    for (auto& sa : out.segAttrs)
        if (sa.segId == SEG_TEXT) { sa.offset = 0; sa.length = out.tlen; }
    // debug information (#202): seg:SEGMENT+offset locations move with their
    // sections; one in a dropped section is gone (none; a function's entry
    // goes)
    out.debugVars.clear();
    for (const auto& v : o.debugVars) {
        size_t at = v.find(" seg:"), plus = at == std::string::npos ? at : v.find('+', at);
        if (plus == std::string::npos) { out.debugVars.push_back(v); continue; }
        size_t end = v.find(' ', plus);
        std::string segName = v.substr(at + 5, plus - at - 5);
        uint8_t seg = segName == "text" ? SEG_TEXT : segName == "data" ? SEG_DATA : segName == "bss" ? SEG_BSS : SEG_ZP;
        std::string tail = end == std::string::npos ? "" : v.substr(end);
        uint32_t no;
        if (!siteNew(seg, (uint32_t)std::stoul(v.substr(plus + 1, end - plus - 1)), no)) {
            if (v.rfind("func ", 0) != 0) out.debugVars.push_back(v.substr(0, at) + " none" + tail);
            continue;
        }
        out.debugVars.push_back(v.substr(0, plus + 1) + std::to_string(no) + tail);
    }
    // __budget's records (#773): their text offsets move with their sections;
    // a budget, a line, a loop's bound in a dropped section is gone
    {
        std::vector<std::vector<uint8_t>> recs;
        for (const auto& op : o.options)
            if (op.type == OPT_BUDGET) recs.push_back(op.data);
        budget::ObjectBudgets b, nb;
        if (!recs.empty() && budget::decode(recs, b)) {
            for (auto m : b.markers) {
                uint32_t no;
                if (!siteNew(SEG_TEXT, m.off, no)) continue;
                m.off = no;
                std::vector<uint32_t> ends;
                for (uint32_t e : m.ends) {
                    if (siteNew(SEG_TEXT, e, no)) ends.push_back(no);
                    else if (e > 0 && siteNew(SEG_TEXT, e - 1, no)) ends.push_back(no + 1);   // (its section's end)
                }
                m.ends = ends;
                nb.markers.push_back(m);
            }
            uint32_t no;
            for (const auto& [off, line] : b.lines) if (siteNew(SEG_TEXT, off, no)) nb.lines[no] = line;
            for (uint32_t off : b.selfModified) if (siteNew(SEG_TEXT, off, no)) nb.selfModified.insert(no);
            for (const auto& [off, n] : b.bounds) if (siteNew(SEG_TEXT, off, no)) nb.bounds[no] = n;
            for (const auto& [off, n] : b.fill) if (siteNew(SEG_TEXT, off, no)) nb.fill[no] = n;
            out.options.erase(std::remove_if(out.options.begin(), out.options.end(),
                                             [](const auto& op) { return op.type == OPT_BUDGET; }),
                              out.options.end());
            for (auto& rec : budget::encode(nb.markers, nb.lines, nb.selfModified, nb.bounds, nb.fill)) {
                O45File::Option op;
                op.type = OPT_BUDGET;
                op.data = rec;
                out.options.push_back(op);
            }
        }
    }
    return true;
}

// Largest alignment an object asks for in a segment (cc45.align.data / .bss)
static uint32_t objAlign(const O45File& o, const char* marker) {
    uint32_t a = 1;
    for (const auto& exp : o.exports)
        if (exp.name == marker && exp.offset > a) a = exp.offset;
    return a;
}

// BSS: each object's part in order (on its cc45.align.bss boundary), less
// the SAC blocks computeSacOverlay moved, then the SAC overlay area
void O45Linker::layoutBss() {
    mergedBssLen_ = 0;
    bssLenBeforeZpPage_ = -1;
    for (int idx = 0; idx < (int)objects_.size(); idx++) {
        auto& input = objects_[idx];
        uint32_t ba = objAlign(input.obj, "cc45.align.bss");
        mergedBssLen_ = (mergedBssLen_ + ba - 1) / ba * ba;
        input.bssOffset = mergedBssLen_;
        input.bssRemaps.clear();
        auto it = sacMoves_.find(idx);
        if (it == sacMoves_.end()) {
            input.bssKeptLen = input.obj.blen;
            mergedBssLen_ += input.obj.blen;
            continue;
        }
        auto moves = it->second;
        std::sort(moves.begin(), moves.end(),
                  [](const SacMove& a, const SacMove& b) { return a.srcOffset < b.srcOffset; });
        uint32_t cursor = 0, dest = input.bssOffset;
        for (const auto& m : moves) {
            if (m.srcOffset > cursor) {
                input.bssRemaps.push_back({cursor, m.srcOffset - cursor, dest, false});
                dest += m.srcOffset - cursor;
            }
            cursor = m.srcOffset + m.len;
        }
        if (input.obj.blen > cursor) {
            input.bssRemaps.push_back({cursor, input.obj.blen - cursor, dest, false});
            dest += input.obj.blen - cursor;
        }
        input.bssKeptLen = dest - input.bssOffset;
        mergedBssLen_ = dest;
    }
    sacOverlayOffset_ = mergedBssLen_;
    mergedBssLen_ += sacOverlayLen_;
    for (auto& [idx, moves] : sacMoves_)
        for (const auto& m : moves)
            objects_[idx].bssRemaps.push_back(
                {m.srcOffset, m.len, sacOverlayOffset_ + m.overlayOffset, true});
}

uint32_t O45Linker::segmentBase(O45Segment seg) const {
    switch (seg) {
        case SEG_TEXT: return textBase_;
        case SEG_DATA: return dataBase_;
        case SEG_BSS:  return bssBase_;
        case SEG_ZP:   return zpBase_;
        default:       return 0;
    }
}

// --- Step 1: Layout segments ---
// Concatenate each object's segment bodies and assign per-object offsets.

bool O45Linker::layoutSegments(std::string& errorMsg) {
    mergedText_.clear();
    for (auto& t : ovlText_) t.clear();
    sectCodeNames_.clear();
    sectCode_.clear();
    sectCodeImage_.clear();
    mergedData_.clear();
    mergedBssLen_ = 0;
    bssLenBeforeZpPage_ = -1;
    mergedZpLen_ = 0;

    // --- Text segment: sub-segment-aware layout ---
    // Priority order for named text sub-segments. "init" comes first.
    static const std::vector<std::string> textSubSegOrder = {"init", "code"};

    // Collect sub-segment chunks from all objects, grouped by sub-segment name.
    struct TextChunk {
        size_t objectIdx;
        uint32_t srcOffset;     // offset within object's textBody
        uint32_t srcLen;        // byte length
        std::string subSegName; // "init", "code", etc.
    };
    std::map<std::string, std::vector<TextChunk>> chunksByName;
    std::vector<TextChunk> defaultChunks; // objects without segAttrs

    for (size_t i = 0; i < objects_.size(); i++) {
        auto& input = objects_[i];
        if (input.obj.textBody.empty()) continue;

        // Check for OPT_SEGATTR records covering the text segment
        std::vector<O45File::SegAttr> textAttrs;
        for (const auto& sa : input.obj.segAttrs) {
            if (sa.segId == SEG_TEXT) textAttrs.push_back(sa);
        }

        // (--far-object: the object's code "far")
        const std::string codeName = i < farObject_.size() && farObject_[i] ? "far" : "code";
        if (textAttrs.empty()) {
            // No sub-segments — entire text body is one chunk ("code")
            defaultChunks.push_back({i, 0, (uint32_t)input.obj.textBody.size(), codeName});
        } else {
            // Sort by offset within text body
            std::sort(textAttrs.begin(), textAttrs.end(),
                      [](const O45File::SegAttr& a, const O45File::SegAttr& b) {
                          return a.offset < b.offset;
                      });
            for (const auto& sa : textAttrs) {
                const std::string n = sa.name == "code" ? codeName : sa.name;
                chunksByName[n].push_back({i, sa.offset, sa.length, n});
            }

            // Check if segAttrs cover the entire text body.
            // If not, add any uncovered bytes as a "code" chunk.
            uint32_t textLen = (uint32_t)input.obj.textBody.size();
            uint32_t covered = 0;
            for (const auto& sa : textAttrs) {
                uint32_t segEnd = sa.offset + sa.length;
                if (segEnd > covered) covered = segEnd;
            }
            if (covered < textLen) {
                // There are uncovered bytes at the end — add them as "code" chunk
                chunksByName[codeName].push_back({i, covered, textLen - covered, codeName});
            }
        }
    }

    // Add default chunks (no segAttrs) to "code" group
    for (auto& dc : defaultChunks) {
        chunksByName[dc.subSegName].push_back(dc);
    }
    // --far-object: its code is reached by calls only (through the stubs);
    // an absolute operand elsewhere (lda / sta of its bytes) would read the
    // stub, or the window unmapped
    if (!farObjectError_.empty()) {
        errorMsg = farObjectError_;
        return false;
    }
    for (size_t i = 0; i < objects_.size() && i < farObject_.size(); i++) {
        if (farObject_[i]) continue;
        const auto& o = objects_[i].obj;
        for (const auto& r : O45RelocDecoder::decode(o.textRelocs)) {
            if (r.type != R_WORD || r.segment != SEG_EXTERNAL || r.symbolIndex >= o.imports.size()) continue;
            if (r.offset > 0 && r.offset - 1 < o.textBody.size() &&
                (o.textBody[r.offset - 1] == 0x20 || o.textBody[r.offset - 1] == 0x4C)) continue;
            const std::string& name = o.imports[r.symbolIndex].name;
            for (size_t j = 0; j < objects_.size(); j++) {
                if (!farObject_[j]) continue;
                for (const auto& exp : objects_[j].obj.exports)
                    if (exp.name == name && exp.segmentId() == SEG_TEXT && !exp.isWeak()) {
                        errorMsg = "--far-object: " + objects_[i].filename + " reads or writes " + name + " in " +
                                   objects_[j].filename + "'s code (an absolute operand, not a call): it cannot be far";
                        return false;
                    }
            }
        }
    }

    // Build merged text in priority order: known names first, then any remaining
    std::vector<std::string> orderedNames;
    for (const auto& name : textSubSegOrder) {
        if (chunksByName.count(name)) orderedNames.push_back(name);
    }
    for (const auto& [name, chunks] : chunksByName) {
        bool found = false;
        for (const auto& n : orderedNames) if (n == name) { found = true; break; }
        if (!found) orderedNames.push_back(name);
    }

    // __far code: each object's "far" chunk goes to an automatic mapped
    // overlay (far1, far2, ...) of 8 KB (16 KB when one chunk needs more).
    // The packing follows the calls: a chunk is one file's far code (it may
    // use relative BSRs inside: never split), and chunks that call each
    // other share an overlay when they fit, so those calls need no change
    // of the map.
    //   1. weights: JSR/JMP sites from one chunk to a far function of
    //      another count 4, other references (an address taken) 1
    //   2. clusters: from the heaviest pair down, two clusters are merged
    //      when they fit in one window together
    //   3. overlays: the clusters, largest first, each into the overlay it
    //      has the most calls with that has room for it (none: the first
    //      with room; no room: a new overlay)
    ovlNames_.resize(ovlUserCount_);
    ovlBank_.resize(ovlUserCount_);
    ovlData_.resize(ovlUserCount_);
    // (object, sub-segment) -> the overlay of its far chunk / banked data
    std::map<std::pair<size_t, std::string>, int> farOvl;
    // (a bank's number in hex, as the map shows it: bank4, bank800)
    auto bankName = [](int b) { char t[16]; snprintf(t, sizeof t, "bank%X", (unsigned)b); return std::string(t); };
    // a group of far chunks ("far", or "far.n": __bank(n) functions, kept in
    // bank n, #69) packed into overlays
    auto packFar = [&](const std::vector<TextChunk>& fc, int bank) -> bool {
        size_t n = fc.size();
        uint32_t cap = 0x2000;
        for (const auto& c : fc) {
            if (c.srcLen > 0x4000) {
                errorMsg = "__far code of " + objects_[c.objectIdx].filename + " (" + std::to_string(c.srcLen) +
                           " bytes) is larger than the 16 KB window";
                return false;
            }
            if (c.srcLen > cap) cap = 0x4000;
        }
        // which chunk defines each far symbol
        std::map<std::string, size_t> farDef;
        for (size_t k = 0; k < n; k++)
            for (const auto& exp : objects_[fc[k].objectIdx].obj.exports)
                if (exp.segmentId() == SEG_TEXT && exp.offset >= fc[k].srcOffset &&
                    exp.offset < fc[k].srcOffset + fc[k].srcLen)
                    farDef.emplace(exp.name, k);
        // 1. weights between chunks
        std::map<std::pair<size_t, size_t>, uint32_t> weight;
        for (size_t k = 0; k < n; k++) {
            const auto& in = objects_[fc[k].objectIdx];
            const auto& body = in.obj.textBody;
            for (const auto& r : O45RelocDecoder::decode(in.obj.textRelocs)) {
                if (r.offset < fc[k].srcOffset || r.offset >= fc[k].srcOffset + fc[k].srcLen) continue;
                if (r.segment != SEG_EXTERNAL || r.symbolIndex >= in.obj.imports.size()) continue;
                auto d = farDef.find(in.obj.imports[r.symbolIndex].name);
                if (d == farDef.end() || d->second == k) continue;
                bool call = r.type == R_WORD && r.offset > 0 && r.offset - 1 < body.size() &&
                            (body[r.offset - 1] == 0x20 || body[r.offset - 1] == 0x4C);
                weight[{std::min(k, d->second), std::max(k, d->second)}] += call ? 4 : 1;
            }
        }
        // 2. clusters (union-find), heaviest pairs first
        std::vector<size_t> root(n);
        std::vector<uint32_t> size(n);
        for (size_t k = 0; k < n; k++) { root[k] = k; size[k] = fc[k].srcLen; }
        auto find = [&](size_t x) { while (root[x] != x) x = root[x] = root[root[x]]; return x; };
        std::vector<std::pair<uint32_t, std::pair<size_t, size_t>>> edges;
        for (const auto& [pr, w] : weight) edges.push_back({w, pr});
        std::stable_sort(edges.begin(), edges.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (const auto& [w, pr] : edges) {
            size_t a = find(pr.first), b = find(pr.second);
            if (a == b || size[a] + size[b] > cap) continue;
            if (b < a) std::swap(a, b);
            root[b] = a;
            size[a] += size[b];
        }
        // 3. clusters into overlays
        std::vector<size_t> first;   // each overlay's index in ovlNames_
        std::vector<size_t> clusters;
        for (size_t k = 0; k < n; k++) if (find(k) == k) clusters.push_back(k);
        std::stable_sort(clusters.begin(), clusters.end(), [&](size_t a, size_t b) { return size[a] > size[b]; });
        std::vector<uint32_t> used;
        std::vector<int> groupOf(n, -1);   // cluster root -> overlay
        for (size_t c : clusters) {
            std::vector<uint32_t> link(used.size(), 0);
            for (const auto& [pr, w] : weight) {
                size_t a = find(pr.first), b = find(pr.second);
                if (a == c && groupOf[b] >= 0) link[groupOf[b]] += w;
                else if (b == c && groupOf[a] >= 0) link[groupOf[a]] += w;
            }
            int best = -1;
            for (size_t g = 0; g < used.size(); g++)
                if (used[g] + size[c] <= cap && (best < 0 || link[g] > link[best])) best = (int)g;
            if (best < 0) {
                best = (int)used.size();
                used.push_back(0);
                first.push_back(ovlNames_.size());
                ovlNames_.push_back((bank < 0 ? std::string("far") : bankName(bank) + "far") + std::to_string(best + 1));
                ovlBank_.push_back(bank);
                ovlData_.push_back(false);
            }
            used[best] += size[c];
            groupOf[c] = best;
        }
        for (size_t k = 0; k < n; k++)
            farOvl[{fc[k].objectIdx, fc[k].subSegName}] = (int)(first[groupOf[find(k)]] + 1);
        return true;
    };
    for (const auto& [name, chunks] : chunksByName) {
        if (name == "far" && !packFar(chunks, -1)) return false;
        if (name.rfind("far.", 0) == 0 && !packFar(chunks, (int)std::stol(name.substr(4)))) return false;
        // __bank(n) variables: a data overlay per bank, kept there
        if (name.rfind("bank.", 0) == 0) {
            int bank = (int)std::stol(name.substr(5));
            ovlNames_.push_back(bankName(bank));
            ovlBank_.push_back(bank);
            ovlData_.push_back(true);
            for (const auto& c : chunks) farOvl[{c.objectIdx, c.subSegName}] = (int)ovlNames_.size();
        }
    }
    ovlText_.resize(ovlNames_.size());

    // Concatenate chunks in order, building remaps for each object. An
    // object with aligned functions (cc45.align.text) keeps its code at the
    // same address modulo that alignment as its offset in the object
    auto textAlignOf = [](const O45File& o) -> uint32_t {
        uint32_t a = 1;
        for (const auto& exp : o.exports)
            if (exp.name == "cc45.align.text" && exp.offset > a) a = exp.offset;
        return a;
    };
    // a chunk's bytes appended to a text (overlay, section or the
    // program's), with its alignment, and its remap
    auto insertChunk = [&](const TextChunk& chunk, int chunkOvl, int sect) {
        auto& input = objects_[chunk.objectIdx];
        auto& text = sect >= 0 ? sectCode_[sect] : chunkOvl ? ovlText_[chunkOvl - 1] : mergedText_;
        uint32_t tbase = chunkOvl || sect >= 0 ? 0 : textBase_;
        uint32_t ta = textAlignOf(input.obj);
        if (ta > 1)
            while ((tbase + (uint32_t)text.size() - chunk.srcOffset) % ta) text.push_back(0);
        uint32_t destOffset = (uint32_t)text.size();
        auto begin = input.obj.textBody.begin() + chunk.srcOffset;
        text.insert(text.end(), begin, begin + chunk.srcLen);
        input.textRemaps.push_back({chunk.srcOffset, chunk.srcLen, destOffset, chunk.subSegName, chunkOvl, sect});
    };
    // the program's own (resident) chunks are placed once the data and BSS
    // are known (code under the mapped overlays' window, #944)
    std::vector<TextChunk> resident;
    std::vector<TextChunk> allChunks;          // (for the window's call graph)
    std::vector<int> allOvl;                   // each one's overlay (0: resident or a section)
    for (const auto& name : orderedNames) {
        for (const auto& chunk : chunksByName[name]) {
            auto& input = objects_[chunk.objectIdx];
            // (a code overlay's: in its own text, at the region's address,
            // which is page-aligned; __far code: in its automatic overlay)
            auto fo = farOvl.find({chunk.objectIdx, chunk.subSegName});
            int chunkOvl = fo != farOvl.end() ? fo->second : input.ovl;
            // a __section function's code: in its section's (resident, not
            // in a code overlay)
            int sect = -1;
            if (chunk.subSegName.rfind("sect.", 0) == 0) {
                std::string n = chunk.subSegName.substr(5);
                auto it = std::find(sectCodeNames_.begin(), sectCodeNames_.end(), n);
                sect = (int)(it - sectCodeNames_.begin());
                if (it == sectCodeNames_.end()) { sectCodeNames_.push_back(n); sectCode_.emplace_back(); }
                chunkOvl = 0;
            }
            allChunks.push_back(chunk);
            allOvl.push_back(chunkOvl);
            if (!chunkOvl && sect < 0) { resident.push_back(chunk); continue; }
            insertChunk(chunk, chunkOvl, sect);
        }
    }

    // --- Data, BSS, ZP: concatenation. An object whose data/BSS holds aligned
    // variables (_Alignas, __attribute__((aligned))) exports cc45.align.data /
    // cc45.align.bss: its part starts on that boundary, and the segment bases
    // are aligned to the largest such value.
    dataAlign_ = bssAlign_ = 1;
    for (auto& input : objects_) {
        uint32_t da = objAlign(input.obj, "cc45.align.data");
        uint32_t ba = objAlign(input.obj, "cc45.align.bss");
        dataAlign_ = std::max(dataAlign_, da);
        bssAlign_ = std::max(bssAlign_, ba);
        while (mergedData_.size() % da) mergedData_.push_back(0);
        input.dataOffset = (uint32_t)mergedData_.size();
        mergedData_.insert(mergedData_.end(),
                           input.obj.dataBody.begin(), input.obj.dataBody.end());

        input.zpOffset = mergedZpLen_;
        mergedZpLen_ += input.obj.zlen;
    }
    layoutBss();

    // the program's text: in order, or around the mapped overlays' window
    // (#944). Mapped overlays are seen in a window of $4000-$7FFF (8 KB
    // blocks ending at $8000) that MAP points at bank 5 while one runs;
    // the bank-0 bytes under it are hidden then, and back when it returns
    // (ovl.s45's __ovl_ret unmaps it on a return to resident code, through
    // __ovl_unmapper). A program that would reach into the window keeps
    // there code that never runs while an overlay is mapped: no overlay
    // code reaches it (calls or any other reference), nor the overlay
    // runtime, nor an __interrupt handler, and nothing takes its address (a
    // pointer, a vector, a table: it could be called from anywhere). The
    // rest goes below the window and after it, the data and BSS above it.
    underLo_ = underHi_ = underCode_ = underPad_ = 0;
    {
        uint32_t winLo = 0, big = 0;
        for (size_t i = 0; i < ovlText_.size(); i++)
            if (!ovlData_[i]) big = std::max(big, (uint32_t)ovlText_[i].size());
        if (ovlMap_ && big && big <= 0x4000) winLo = 0x8000 - ((big + 0x1FFF) & ~0x1FFFu);
        // does the program, placed as it is, reach the window? (its text, a
        // stub per overlay function, the data, BSS and the base page)
        uint32_t need = 0;
        if (winLo) {
            uint32_t text = 0, stubs = 0;
            for (const auto& c : resident) text += c.srcLen + textAlignOf(objects_[c.objectIdx].obj) - 1;
            for (size_t k = 0; k < allChunks.size(); k++) {
                if (!allOvl[k] || ovlData_[allOvl[k] - 1]) continue;
                const auto& c = allChunks[k];
                for (const auto& exp : objects_[c.objectIdx].obj.exports)
                    if (exp.segmentId() == SEG_TEXT && exp.offset >= c.srcOffset && exp.offset < c.srcOffset + c.srcLen)
                        stubs += ovlFastStubs_ ? 21 : 6;
            }
            for (const auto& code : sectCode_) text += (uint32_t)code.size();
            need = textBase_ + text + stubs + 0x100 + (uint32_t)mergedData_.size() + dataAlign_ + mergedBssLen_ +
                   bssAlign_ + 0x200;
        }
        std::vector<bool> eligible(resident.size(), false);
        uint32_t eligibleBytes = 0;
        bool wantUnder = winLo && need > winLo;
        if (wantUnder && underMode_ == UNDER_NEVER) {
            underWanted_ = true;
            wantUnder = false;
        }
        if (wantUnder) {
            // Reachability by unit: an object's text sections (functions,
            // with -ffunction-sections and in assembly procs) or, outside
            // them, the rest of a chunk; a chunk may go under the window
            // only when none of its units can run with an overlay mapped
            size_t nc = allChunks.size();
            std::vector<std::vector<size_t>> chunksOf(objects_.size());
            for (size_t k = 0; k < nc; k++) chunksOf[allChunks[k].objectIdx].push_back(k);
            auto chunkAt = [&](size_t obj, uint32_t off) -> long {
                for (size_t k : chunksOf[obj])
                    if (off >= allChunks[k].srcOffset && off < allChunks[k].srcOffset + allChunks[k].srcLen) return (long)k;
                return -1;
            };
            std::map<std::pair<size_t, long>, size_t> unitId;   // (object, section, or -1 - chunk) -> unit
            std::vector<long> unitChunk;
            auto unitAt = [&](size_t obj, uint32_t off) -> long {
                long ch = chunkAt(obj, off);
                if (ch < 0) return -1;
                long key = -1 - ch;
                const auto& secs = objects_[obj].obj.sections;
                for (size_t si = 0; si < secs.size(); si++)
                    if (secs[si].segId == SEG_TEXT && off >= secs[si].offset && off < secs[si].offset + secs[si].length) {
                        key = (long)si;
                        break;
                    }
                auto it = unitId.find({obj, key});
                if (it != unitId.end()) return (long)it->second;
                unitId[{obj, key}] = unitChunk.size();
                unitChunk.push_back(ch);
                return (long)unitChunk.size() - 1;
            };
            // which unit each text symbol is in (the strong definition, else a weak one)
            std::map<std::string, std::pair<long, bool>> defUnit;
            for (size_t i = 0; i < objects_.size(); i++)
                for (const auto& exp : objects_[i].obj.exports) {
                    if (exp.segmentId() != SEG_TEXT) continue;
                    long u = unitAt(i, exp.offset);
                    if (u < 0) continue;
                    auto d = defUnit.find(exp.name);
                    if (d == defUnit.end() || (d->second.second && !exp.isWeak())) defUnit[exp.name] = {u, exp.isWeak()};
                }
            auto target = [&](size_t obj, const O45Reloc& r, bool inText) -> long {
                const auto& o = objects_[obj].obj;
                if (r.segment == SEG_EXTERNAL) {
                    if (r.symbolIndex >= o.imports.size()) return -1;
                    auto d = defUnit.find(o.imports[r.symbolIndex].name);
                    return d == defUnit.end() ? -1 : d->second.first;
                }
                if (r.segment != SEG_TEXT) return -1;
                return unitAt(obj, storedValue(r, inText ? o.textBody : o.dataBody) - segOrigBase(o, SEG_TEXT));
            };
            struct Edge { long from, to; };
            std::vector<Edge> refs;
            std::vector<long> roots, pins;
            for (size_t i = 0; i < objects_.size(); i++) {
                const auto& o = objects_[i].obj;
                // the overlay runtime (ovl*.s45, strong __ovl_ definitions:
                // crt0's weak stand-ins are not it) runs with an overlay mapped
                bool runtime = false;
                for (const auto& exp : o.exports)
                    if (exp.segmentId() == SEG_TEXT && !exp.isWeak() && exp.name.rfind("__ovl_", 0) == 0) runtime = true;
                // every unit of overlay code (data overlays too) and of the
                // runtime, and interrupt handlers
                for (size_t k : chunksOf[i]) {
                    const auto& c = allChunks[k];
                    if (!runtime && !allOvl[k]) continue;
                    for (uint32_t off = c.srcOffset; off < c.srcOffset + c.srcLen; ) {
                        long u = unitAt(i, off);
                        roots.push_back(u);
                        uint32_t next = c.srcOffset + c.srcLen;   // (the next unit's start)
                        for (const auto& sc : o.sections)
                            if (sc.segId == SEG_TEXT && sc.offset > off && sc.offset < next) next = sc.offset;
                        for (const auto& sc : o.sections)
                            if (sc.segId == SEG_TEXT && off >= sc.offset && off < sc.offset + sc.length)
                                next = std::min(next, sc.offset + sc.length);
                        off = next;
                    }
                }
                for (const auto& exp : o.exports)
                    if (exp.hasFuncAttr && (exp.funcAttr.flags & FUNC_FLAG_ISR) && exp.segmentId() == SEG_TEXT) {
                        long u = unitAt(i, exp.offset);
                        if (u >= 0) roots.push_back(u);
                    }
                // a reference from code: a call (jsr / jmp: the target runs
                // when the caller does), an absolute operand (lda, sta, jmp
                // (...), a .word: bytes there are read or written, so they
                // stay out of the window), or an address built in registers
                // (#< / #>: it may be called from anywhere, as an interrupt
                // vector or a pointer)
                for (const auto& r : O45RelocDecoder::decode(o.textRelocs)) {
                    long from = unitAt(i, r.offset), to = target(i, r, true);
                    if (from < 0 || to < 0 || from == to) continue;
                    bool word = r.type == R_WORD;
                    bool call = word && r.offset > 0 && r.offset - 1 < o.textBody.size() &&
                                (o.textBody[r.offset - 1] == 0x20 || o.textBody[r.offset - 1] == 0x4C);
                    // (the startup's call of main: before any overlay is
                    // mapped; crt0 is one unit with __exit, which overlay
                    // code reaches, and main is not reached through it)
                    if (call && r.segment == SEG_EXTERNAL && r.symbolIndex < o.imports.size() &&
                        o.imports[r.symbolIndex].name == "_main" && allChunks[unitChunk[from]].subSegName == "init")
                        continue;
                    if (call) refs.push_back({from, to});
                    else if (word) pins.push_back(to);
                    else roots.push_back(to);
                }
                for (const auto& r : O45RelocDecoder::decode(o.dataRelocs)) {
                    long to = target(i, r, false);
                    if (to >= 0) roots.push_back(to);   // an address in the data (a pointer, a vector)
                }
            }
            size_t nu = unitChunk.size();
            std::vector<std::vector<long>> edges(nu);
            for (const auto& e : refs) edges[e.from].push_back(e.to);
            std::vector<bool> unsafeUnit(nu, false);
            std::vector<long> work;
            for (long u : roots) if (u >= 0 && !unsafeUnit[u]) { unsafeUnit[u] = true; work.push_back(u); }
            while (!work.empty()) {
                long u = work.back();
                work.pop_back();
                for (long t : edges[u]) if (!unsafeUnit[t]) { unsafeUnit[t] = true; work.push_back(t); }
            }
            std::vector<bool> unsafe(nc, false);
            for (long u : pins) unsafe[unitChunk[u]] = true;   // (read or written: not run)
            for (size_t u = 0; u < nu; u++)
                if (unsafeUnit[u]) unsafe[unitChunk[u]] = true;
            // resident chunks are allChunks' with no overlay and no section,
            // in the same order
            size_t r = 0;
            for (size_t k = 0; k < nc && r < resident.size(); k++) {
                const auto& c = allChunks[k];
                if (c.objectIdx != resident[r].objectIdx || c.srcOffset != resident[r].srcOffset ||
                    c.subSegName != resident[r].subSegName)
                    continue;
                eligible[r] = !unsafe[k] && c.subSegName != "init";
                if (eligible[r]) eligibleBytes += c.srcLen;
                r++;
            }
        }
        // (the startup code runs __exit, which overlay code reaches: it must
        // fit below the window, else the program is reported as before)
        if (eligibleBytes) {
            uint32_t init = textBase_;
            for (const auto& c : resident)
                if (c.subSegName == "init") init += c.srcLen + textAlignOf(objects_[c.objectIdx].obj) - 1;
            if (init > winLo) eligibleBytes = 0;
        }
        if (!eligibleBytes) {
            for (const auto& c : resident) insertChunk(c, 0, -1);
        } else {
            const uint32_t winHi = 0x8000;
            std::vector<bool> placed(resident.size(), false);
            auto at = [&]() { return textBase_ + (uint32_t)mergedText_.size(); };
            auto padOf = [&](size_t k, uint32_t pos) {
                uint32_t ta = textAlignOf(objects_[resident[k].objectIdx].obj);
                return ta > 1 ? (ta - (pos - resident[k].srcOffset) % ta) % ta : 0u;
            };
            auto put = [&](size_t k) { insertChunk(resident[k], 0, -1); placed[k] = true; };
            auto padTo = [&](uint32_t a) {
                uint32_t n = a > at() ? a - at() : 0;
                mergedText_.insert(mergedText_.end(), n, 0);
                return n;
            };
            // below the window: the startup code first, then what fits of
            // the rest (code that may not go under it first; code that may,
            // only beyond what fills the window)
            for (size_t k = 0; k < resident.size(); k++)
                if (resident[k].subSegName == "init") put(k);
            for (size_t k = 0; k < resident.size(); k++)
                if (!placed[k] && !eligible[k] && at() + padOf(k, at()) + resident[k].srcLen <= winLo) put(k);
            uint32_t spare = eligibleBytes > winHi - winLo ? eligibleBytes - (winHi - winLo) : 0;
            for (size_t k = 0; k < resident.size(); k++)
                if (!placed[k] && eligible[k] && resident[k].srcLen <= spare &&
                    at() + padOf(k, at()) + resident[k].srcLen <= winLo) {
                    spare -= resident[k].srcLen;
                    put(k);
                }
            padTo(winLo);
            // the window: code that may be there, to its end (the last one
            // may run past it)
            for (size_t k = 0; k < resident.size() && at() < winHi; k++)
                if (!placed[k] && eligible[k]) { underCode_ += resident[k].srcLen; put(k); }
            underPad_ = (winHi - winLo) - std::min(underCode_, winHi - winLo);
            padTo(winHi);
            // after it: the rest, in order
            for (size_t k = 0; k < resident.size(); k++) if (!placed[k]) put(k);
            underLo_ = winLo;
            underHi_ = winHi;
        }
        // each object's chunks in their first order (textRemaps[0] is the
        // object's textOffset)
        std::map<std::pair<size_t, std::pair<std::string, uint32_t>>, size_t> rank;
        for (size_t k = 0; k < allChunks.size(); k++)
            rank[{allChunks[k].objectIdx, {allChunks[k].subSegName, allChunks[k].srcOffset}}] = k;
        for (size_t i = 0; i < objects_.size(); i++)
            std::stable_sort(objects_[i].textRemaps.begin(), objects_[i].textRemaps.end(), [&](const auto& x, const auto& y) {
                return rank[{i, {x.name, x.srcOffset}}] < rank[{i, {y.name, y.srcOffset}}];
            });
    }
    // the section code's copies in the program's text (filled in by
    // copySectionCode once relocated; copied into place at startup)
    for (const auto& code : sectCode_) {
        sectCodeImage_.push_back((uint32_t)mergedText_.size());
        mergedText_.insert(mergedText_.end(), code.size(), 0);
    }
    for (auto& input : objects_) {
        if (input.textRemaps.empty() && !input.obj.textBody.empty()) {
            // Shouldn't happen — all objects should have been processed above
            auto& text = input.ovl ? ovlText_[input.ovl - 1] : mergedText_;
            input.textOffset = (uint32_t)text.size();
            text.insert(text.end(), input.obj.textBody.begin(), input.obj.textBody.end());
        } else if (!input.textRemaps.empty()) {
            // textOffset: the first chunk's (a single chunk: the object's)
            input.textOffset = input.textRemaps[0].destOffset;
        }
    }

    // Auto-place data right after text if not explicitly set
    auto alignUp = [](uint32_t v, uint32_t a) { return (v + a - 1) / a * a; };
    if (!dataBaseSet_) {
        dataBase_ = alignUp(textBase_ + (uint32_t)mergedText_.size(), dataAlign_);
    }
    if (!bssBaseSet_) {
        // after the data, or after the text when -d put the data below it
        bssBase_ = alignUp(std::max(dataBase_ + (uint32_t)mergedData_.size(),
                                    textBase_ + (uint32_t)mergedText_.size()), bssAlign_);
    }
    if (!zpBaseSet_) {
        zpBase_ = 0x02; // default ZP start
    }

    return true;
}

// --- Step 2: Resolve symbols ---
// Build a global symbol map from all exports. Check imports.

// Symbols of different segments at the same address (an assembler segment
// bug), on the final addresses: resolveSymbols runs before the SAC overlay
// shrinks BSS too, when BSS can still reach into the code overlays' region
// (#316). Absolute symbols (constants) and the linker's own (the region's
// bounds, base-page blocks: on a boundary by design) are not placed
void O45Linker::checkAddressCollisions() {
    if (!warnStream_) return;
    std::map<uint32_t, std::pair<std::string, uint8_t>> addrMap;
    for (const auto& [name, addr] : globalSymbols_) {
        auto segIt = symbolSegment_.find(name);
        if (segIt == symbolSegment_.end()) continue;   // (the linker's own: bounds, blocks)
        uint8_t seg = segIt->second;
        if (seg == SEG_ABSOLUTE) continue;
        auto it = addrMap.find(addr);
        if (it == addrMap.end()) { addrMap[addr] = {name, seg}; continue; }
        if (it->second.second == seg) continue;
        *warnStream_ << "ln45: warning: symbols '" << it->second.first << "' and '" << name << "' overlap at $"
                     << std::hex << std::uppercase << std::setfill('0') << std::setw(4) << addr << std::dec
                     << std::setfill(' ') << " (different segments)" << std::endl;
    }
}

bool O45Linker::resolveSymbols(std::string& errorMsg) {
    globalSymbols_.clear();
    symbolSource_.clear();
    symbolWeak_.clear();
    symbolSegment_.clear();
    symOvl_.clear();
    realAddr_.clear();

    // The zp segments in the program's base page (placeZpVars): at __zp_page
    // (where it will be, below) + their address there, so a base-page
    // operand's byte (R_LOWX) is that address and a full one (R_WORD) the
    // byte's address in memory
    if (zpSegAt_ >= 0) {
        if (bssLenBeforeZpPage_ < 0) bssLenBeforeZpPage_ = (int64_t)mergedBssLen_;
        zpBase_ = ((bssBase_ + (uint32_t)bssLenBeforeZpPage_ + 0xFF) & ~0xFFu) + (uint32_t)zpSegAt_;
    }

    // Collect all exports, handling weak-vs-strong resolution
    for (const auto& input : objects_) {
        for (const auto& exp : input.obj.exports) {
            bool isWeak = exp.isWeak();
            uint8_t segId = exp.segmentId();

            // Compute final absolute address
            uint32_t base = 0;
            uint32_t objOffset = 0;
            switch ((O45Segment)segId) {
                case SEG_TEXT: base = textBaseOf(input); objOffset = input.textOffset; break;
                case SEG_DATA: base = dataBase_; objOffset = input.dataOffset; break;
                case SEG_BSS:  base = bssBase_;  objOffset = input.bssOffset;  break;
                case SEG_ZP:   base = zpBase_;   objOffset = input.zpOffset;   break;
                default:       base = 0; objOffset = 0; break;
            }
            uint32_t finalAddr;
            if (segId == SEG_TEXT && !input.textRemaps.empty()) {
                // Symbol offset is within the object's original text body;
                // remap to position in the merged text body (or its overlay's)
                finalAddr = textAddrOf(input, exp.offset);
            } else if (segId == SEG_BSS) {
                finalAddr = base + input.remapBssOffset(exp.offset);
            } else {
                finalAddr = base + objOffset + exp.offset;
            }

            if (globalSymbols_.count(exp.name)) {
                bool existingWeak = symbolWeak_[exp.name];
                // a code overlay's marker (cc45.overlay.<name>) only names the
                // overlay: every object of it defines it (#328)
                if (exp.name.rfind("cc45.overlay.", 0) == 0) continue;
                if (!existingWeak && !isWeak) {
                    // Two strong definitions = error
                    errorMsg = "duplicate symbol '" + exp.name + "' (defined in " +
                               symbolSource_[exp.name] + " and " + input.filename + ")";
                    return false;
                }
                if (existingWeak && !isWeak) {
                    // Strong overrides weak
                    globalSymbols_[exp.name] = finalAddr;
                    symbolSource_[exp.name] = input.filename;
                    symbolWeak_[exp.name] = false;
                }
                // else: existing is strong, or both weak — keep existing
                continue;
            }

            globalSymbols_[exp.name] = finalAddr;
            symbolSource_[exp.name] = input.filename;
            symbolWeak_[exp.name] = isWeak;
            symbolSegment_[exp.name] = segId;
            if (segId == SEG_TEXT) { symOvl_[exp.name] = input.ovlAt(exp.offset); realAddr_[exp.name] = finalAddr; }
        }
    }
    // (a strong definition replacing a weak one: its object decides)
    for (const auto& input : objects_)
        for (const auto& exp : input.obj.exports)
            if (exp.segmentId() == SEG_TEXT && symbolSource_[exp.name] == input.filename) {
                symOvl_[exp.name] = input.ovlAt(exp.offset);
                realAddr_[exp.name] = globalSymbols_[exp.name];
            }

    // __zp_page: a page-aligned 256-byte block at the end of BSS. The CRT moves
    // the base page register there (TAB) so the program's zero page never
    // overlaps the ROM's. Only allocated when some object references it.
    if (!globalSymbols_.count("__zp_page")) {
        bool wanted = false;
        for (const auto& input : objects_)
            for (const auto& imp : input.obj.imports)
                if (imp.name == "__zp_page") wanted = true;
        if (wanted) {
            if (bssLenBeforeZpPage_ < 0) bssLenBeforeZpPage_ = (int64_t)mergedBssLen_;
            uint32_t page = (bssBase_ + (uint32_t)bssLenBeforeZpPage_ + 0xFF) & ~0xFFu;
            // __interrupt handlers run on their own base page (__zp_page_isr),
            // the page after __zp_page, so they never clobber the zero page
            // (parameters, temporaries, frame pointer) of the code they interrupt
            bool hasIsr = false;
            for (const auto& input : objects_)
                for (const auto& exp : input.obj.exports)
                    if (exp.hasFuncAttr && (exp.funcAttr.flags & FUNC_FLAG_ISR)) hasIsr = true;
            mergedBssLen_ = page + (hasIsr ? 0x200 : 0x100) - bssBase_;
            globalSymbols_["__zp_page"] = page;
            symbolSource_["__zp_page"] = "<linker>";
            symbolWeak_["__zp_page"] = false;
            if (!globalSymbols_.count("__zp_page_isr")) {
                globalSymbols_["__zp_page_isr"] = hasIsr ? page + 0x100 : page;
                symbolSource_["__zp_page_isr"] = "<linker>";
                symbolWeak_["__zp_page_isr"] = false;
            }
        }
    }

    // <f>__zar: function f's private base-page block (cc45 .zar), placed by
    // computeZarOverlay in $80-$F1 of the program's base page (__zp_page is
    // page-aligned: the low byte of the address is the base-page address)
    {
        uint32_t page = globalSymbols_.count("__zp_page") ? globalSymbols_["__zp_page"] : 0;
        for (const auto& input : objects_)
            for (const auto& imp : input.obj.imports) {
                const std::string& n = imp.name;
                if (n.size() <= 5 || n.compare(n.size() - 5, 5, "__zar") != 0 || globalSymbols_.count(n)) continue;
                auto it = zarOffset_.find(n.substr(0, n.size() - 5));
                // (no cc45.zarsize.<f>: no bytes reserved, other blocks may take them, #716)
                bool sized = false;
                for (const auto& o : objects_)
                    for (const auto& exp : o.obj.exports)
                        if (exp.offset > 0 && exp.name.size() == n.size() + 8 && exp.name.rfind("cc45.zarsize.", 0) == 0 &&
                            exp.name.compare(13, std::string::npos, n, 0, n.size() - 5) == 0) sized = true;
                if (!sized && warnStream_ && zarUnsizedWarned_.insert(n).second)
                    *warnStream_ << "ln45: warning: '" << n << "' (in " << input.filename << "): no cc45.zarsize."
                                 << n.substr(0, n.size() - 5) << " gives the size of its base-page block, so no bytes"
                                 << " are reserved for it and other blocks may use them" << std::endl;
                globalSymbols_[n] = page + (it != zarOffset_.end() ? it->second : zarLo_);
                symbolSource_[n] = "<linker>";
                symbolWeak_[n] = false;
            }
    }

    // __zp variables: __zp_page + their base-page address (placeZpVars)
    {
        uint32_t page = globalSymbols_.count("__zp_page") ? globalSymbols_["__zp_page"] : 0;
        for (const auto& [sym, at] : zpVarAddr_) {
            if (globalSymbols_.count(sym) && symbolSource_[sym] != "<linker>") continue;
            globalSymbols_[sym] = page + at;
            symbolSource_[sym] = "<linker>";
            symbolWeak_[sym] = false;
        }
    }

    // __section variables: their places in their sections (placeSections)
    for (const auto& [sym, v] : sectVars_) {
        auto g = globalSymbols_.find(sym);
        if (g != globalSymbols_.end() && symbolSource_[sym] != "<linker>" && !symbolWeak_[sym]) {
            errorMsg = "'" + sym + "' is a variable of section " + v.section + " (" + v.object + ") and is also defined in " +
                       symbolSource_[sym];
            return false;
        }
        globalSymbols_[sym] = v.addr;
        symbolSource_[sym] = "<linker>";
        symbolWeak_[sym] = false;
    }

    // Inject linker-defined BSS boundary symbols.
    // These are used by _init_bss in the CRT to zero BSS at startup.
    if (!globalSymbols_.count("__bss_start")) {
        globalSymbols_["__bss_start"] = bssBase_;
        symbolSource_["__bss_start"] = "<linker>";
        symbolWeak_["__bss_start"] = false;
    }
    if (!globalSymbols_.count("__bss_end")) {
        globalSymbols_["__bss_end"] = bssBase_ + mergedBssLen_;
        symbolSource_["__bss_end"] = "<linker>";
        symbolWeak_["__bss_end"] = false;
    }
    // (its length: crt0's DMA fill job's count; never 0 with crt0, whose
    // base page, __zp_page, is in BSS)
    if (!globalSymbols_.count("__bss_size")) {
        globalSymbols_["__bss_size"] = (globalSymbols_["__bss_end"] - globalSymbols_["__bss_start"]) & 0xFFFF;
        symbolSource_["__bss_size"] = "<linker>";
        symbolWeak_["__bss_size"] = false;
    }
    // The stack's share below __stack_top (malloc's heap ends there):
    // --stack-size (default 4096), unless an object defines it (cc45
    // -fstack-size=N in the module defining main)
    if (!globalSymbols_.count("__stack_size")) {
        globalSymbols_["__stack_size"] = stackSize_;
        symbolSource_["__stack_size"] = "<linker>";
        symbolWeak_["__stack_size"] = false;
    }
    // crt0 maps the ROM at $C000 out (ram_c000.s45, #1020; by default,
    // #1090): $C000-$CFFF is the program's RAM, so bank 0's RAM ends at
    // $D000 (the library's default stack top is $CFFF; before --stack-page,
    // whose heap ends at the top of RAM)
    if (ramC000()) ramTop_ = std::max<uint32_t>(ramTop_, 0xD000);
    // --stack-page: it wins over an object's or the library's __stack_top.
    // A page: the stack is that page (__stack_size 256); below the program,
    // malloc's automatic heap would end below its start (__stack_top + 1 -
    // __stack_size), so it ends at the top of RAM instead (__heap_end, unless
    // an object places the heap). basic: the caller's 8-bit page-1 stack
    // (__stack_top 0), whose heap already ends at $C000
    if (stackPage_ != STACK_PAGE_NONE) {
        uint32_t top = stackPage_ == STACK_PAGE_BASIC ? 0 : (uint32_t)stackPage_ * 0x100 + 0xFF;
        globalSymbols_["__stack_top"] = top;
        symbolSource_["__stack_top"] = "<linker: --stack-page>";
        symbolWeak_["__stack_top"] = false;
        if (top) {
            globalSymbols_["__stack_size"] = 0x100;
            symbolSource_["__stack_size"] = "<linker: --stack-page>";
            symbolWeak_["__stack_size"] = false;
            auto he = globalSymbols_.find("__heap_end");
            if (top < textBase_ && (he == globalSymbols_.end() || he->second == 0)) {
                globalSymbols_["__heap_end"] = std::min<uint32_t>(ramTop_, 0xFFFF);
                symbolSource_["__heap_end"] = "<linker: --stack-page>";
                symbolWeak_["__heap_end"] = false;
            }
        }
    }
    // The byte crt0 fills BSS with: --bss-fill (default 0), unless an object
    // defines it (cc45 -fbss-fill=V in the module defining main)
    if (!globalSymbols_.count("__bss_fill")) {
        globalSymbols_["__bss_fill"] = bssFill_;
        symbolSource_["__bss_fill"] = "<linker>";
        symbolWeak_["__bss_fill"] = false;
    }

    // Code overlays: references from outside an overlay go to the stubs
    if (!ovlNames_.empty()) {
        for (const auto& [n, a] : ovlStubs_) globalSymbols_[n] = a;
        auto def = [&](const std::string& n, uint32_t v) {
            globalSymbols_[n] = v; symbolSource_[n] = "<linker>"; symbolWeak_[n] = false;
        };
        def("__ovl_region", ovlBase_);
        def("___ovl_region", ovlBase_);   // (C: __ovl_region, <overlay.h>)
        def("__ovl_region_end", ovlBase_ + ovlSize_);
        def("__ovl_mapped", ovlMap_ ? 1 : 0);
        for (int k = 0; k < 6; k++) def("__ovl_table" + std::to_string(k), ovlTableAddr_[k]);
        def("__ovl_file", ovlFileAddr_);
        // the runtime's optional parts (ovl.s45 calls them when not 0, #689)
        // and the overlay return stack (generateOverlayStubs)
        auto addrOr0 = [&](const char* n) -> uint32_t {
            auto it = globalSymbols_.find(n);
            return it == globalSymbols_.end() ? 0 : it->second;
        };
        def("__ovl_loader", ovlNoLoad_ ? 0 : addrOr0("__ovl_files"));
        def("__ovl_mapper", ovlMap_ ? addrOr0("__ovl_mload") : 0);
        def("__ovl_mapinit", ovlMap_ ? addrOr0("__ovl_minit") : 0);
        // code under the window (#944): returns to resident code unmap it
        def("__ovl_unmapper", ovlMap_ && underHi_ ? addrOr0("__ovl_munmap") : 0);
        def("__ovl_depth", (uint32_t)ovlDepth_);
        for (int k = 0; k < 4; k++) def(ovlRstkName(k), ovlRstkAddr_ ? ovlRstkAddr_ + k * (uint32_t)ovlDepth_ : 0);
        // the routine __ovl_init unpacks packed files with (0: not packed)
        def("__ovl_unpacker", packOverlays_ && globalSymbols_.count("__ovl_unpack") ? globalSymbols_["__ovl_unpack"] : 0);
        // the far memory the overlay files take (C: __ovl_store_bank, ...,
        // __ovl_store2_bank, ... in banks 4 and 5, where far_malloc hands
        // memory out; __ovl_attic_bank, _first, _last_bank, _last: from the
        // first attic RAM file to the end of the last, which far_attic_init
        // leaves out): far_malloc leaves them alone
        std::map<uint32_t, std::pair<uint32_t, uint32_t>> inBank;
        uint32_t atticFirst = 0, atticEnd = 0;
        for (size_t f = 0; f < ovlFileRange_.size(); f++) {
            uint32_t first = ovlFileRange_[f].first, end = std::max(ovlFileEnd_[f], first + 1);
            if (first >= 0x8000000) {
                if (!atticEnd || first < atticFirst) atticFirst = first;
                atticEnd = std::max(atticEnd, end);
            } else if ((first >> 16) >= 4) {
                auto [it, fresh] = inBank.insert({first >> 16, {first, end}});
                if (!fresh) it->second = {std::min(it->second.first, first), std::max(it->second.second, end)};
            }
        }
        auto bank = inBank.begin();
        for (size_t r = 0; r < 2; r++) {
            std::string k = r ? "2" : "";
            bool used = bank != inBank.end();
            def("___ovl_store" + k + "_bank", used ? bank->first : 0);
            def("___ovl_store" + k + "_first", used ? bank->second.first & 0xFFFF : 0);
            def("___ovl_store" + k + "_last", used ? (bank->second.second - 1) & 0xFFFF : 0);
            if (used) ++bank;
        }
        def("___ovl_attic_bank", atticEnd ? atticFirst >> 16 : 0);
        def("___ovl_attic_first", atticEnd ? atticFirst & 0xFFFF : 0);
        def("___ovl_attic_last_bank", atticEnd ? (atticEnd - 1) >> 16 : 0);
        def("___ovl_attic_last", atticEnd ? (atticEnd - 1) & 0xFFFF : 0);
        if (ovlMap_) {
            // the heap starts above the window ($8000)
            auto hs = globalSymbols_.find("__heap_start");
            if (hs == globalSymbols_.end() || hs->second == 0 || hs->second < 0x8000) def("__heap_start", 0x8000);
        } else {
            // the heap ends below the region
            auto he = globalSymbols_.find("__heap_end");
            // (--overlay-region: the heap as it is, #685)
            if (!ovlRegionSet_ && (he == globalSymbols_.end() || he->second == 0 || he->second > ovlBase_))
                def("__heap_end", ovlBase_);
        }
    }
    // Check that all imports are satisfied
    std::set<std::string> importedSymbols;
    for (const auto& input : objects_) {
        for (const auto& imp : input.obj.imports) {
            bool satisfied = false;

            // Check if this symbol exists directly
            if (globalSymbols_.count(imp.name)) {
                satisfied = true;
            } else if (imp.name.rfind("__thunk_s2z_", 0) == 0 && globalSymbols_.count(imp.name.substr(12))) {
                // a ZP function's s2z bridge, its address taken in stack-convention
                // code (#1335): generateThunks makes it (the function itself, till
                // then, and for a function that takes the stack convention)
                globalSymbols_[imp.name] = globalSymbols_[imp.name.substr(12)];
                addrThunks_.insert(imp.name);
                satisfied = true;
            } else {
                // Check if this is an AR symbol with embedded offset (e.g., "_add__ar_2")
                // If so, try to resolve the base AR symbol instead
                size_t arPos = imp.name.find("__ar_");
                if (arPos != std::string::npos && arPos + 5 < imp.name.length()) {
                    std::string baseName = imp.name.substr(0, arPos + 4);  // Get symbolname__ar
                    if (globalSymbols_.count(baseName)) {
                        satisfied = true;
                    }
                }
            }

            if (!satisfied) {
                errorMsg = "undefined symbol '" + imp.name + "' (referenced in " +
                           input.filename + ")";
                return false;
            }
            importedSymbols.insert(imp.name);
        }
    }

    // Check for unused global symbols
    if (warnStream_) {
        for (const auto& [name, addr] : globalSymbols_) {
            (void)addr;
            if (name != "_main" &&
                !(name.size() >= 2 && name[0] == '_' && name[1] == '_') &&
                name.rfind("cc45.", 0) != 0 &&
                !(name.size() > 4 && name.compare(name.size() - 4, 4, "__ar") == 0) &&
                importedSymbols.find(name) == importedSymbols.end() &&
                symbolSource_[name] != "<linker>") {
                // informational (most are library internals and C globals
                // used only in their own object): only with -v
                if (Logger::isEnabled(LogLevel::INFO) && warnStream_ && unusedWarned_.insert(name).second)
                    *warnStream_ << "ln45: warning: unused global symbol '" << name << "' (defined in " << symbolSource_[name] << ")" << std::endl;
            }
        }
    }

    // An interrupt handler in $C000-$CFFF (#1090): crt0 maps the ROM there
    // out, but a ROM call (__rom_call: disk I/O, cbm_k_*) maps it in while
    // the routine runs, and an interrupt then would run the ROM's bytes
    if (warnStream_ && ramC000())
        for (const auto& input : objects_)
            for (const auto& exp : input.obj.exports) {
                if (!exp.hasFuncAttr || !(exp.funcAttr.flags & FUNC_FLAG_ISR) || exp.segmentId() != SEG_TEXT) continue;
                auto a = globalSymbols_.find(exp.name);
                if (a == globalSymbols_.end() || a->second < 0xC000 || a->second >= 0xD000) continue;
                if (!isrC000Warned_.insert(exp.name).second) continue;
                *warnStream_ << "ln45: warning: interrupt handler '" << exp.name << "' is at $" << std::hex << std::uppercase
                             << a->second << std::dec << ", in $C000-$CFFF: a ROM call (disk I/O, cbm_k_*) maps the ROM in "
                             << "there while it runs, and an interrupt then runs the ROM's bytes; keep it below $C000 "
                             << "(a smaller program, or code in overlays)" << std::endl;
            }

    checkUnpackFormats();
    return true;
}

// pack45 streams cc45 saw unpacked (cc45.unpackfmt.<format>.<line>.<file>,
// #666) whose format's decoder the program does not link (unpack1.s45's
// ___unpack_format1, unpack2.s45's ___unpack_format2): unpack() returns
// UNPACK_ERROR
// for them. (Once a link; the other way round, a decoder no stream needs,
// is not reported: load_unpack's names are often not known)
void O45Linker::checkUnpackFormats() {
    if (unpackChecked_ || !warnStream_) return;
    unpackChecked_ = true;
    std::set<int> linked;
    std::vector<unpackfmt::Site> sites;
    std::set<std::string> seen;
    for (const auto& input : objects_)
        for (const auto& exp : input.obj.exports) {
            if (exp.name == "___unpack_format1") linked.insert(1);
            else if (exp.name == "___unpack_format2") linked.insert(2);
            unpackfmt::Site s;
            if (unpackfmt::parseRecord(exp.name, s) && seen.insert(exp.name).second) sites.push_back(s);
        }
    for (const auto& s : sites) {
        if (linked.count(s.format)) continue;
        std::string n = std::to_string(s.format);
        *warnStream_ << "ln45: warning: format " << n << " stream unpacked at " << s.file << ":" << s.line
                     << ", but the program links no format " << n << " decoder (UNPACK_FORMAT" << n
                     << "; at file scope, <unpack.h>): unpack() returns UNPACK_ERROR for it" << std::endl;
    }
}

// --- Step 3: Apply relocations ---
// Decode each object's reloc tables and patch the merged segment bodies.

bool O45Linker::applyRelocs(const std::vector<O45Reloc>& relocs,
                             std::vector<uint8_t>& bodyArg,
                             uint32_t /*bodyBase*/,
                             uint32_t objOffset,
                             const InputObject& input,
                             std::string& errorMsg,
                             int objIdx) {
    for (int rIdx = 0; rIdx < (int)relocs.size(); rIdx++) {
        const auto& r = relocs[rIdx];

        // Log TEXT relocations too
        const char* segName = "";
        if (objIdx >= 0 && r.segment == SEG_TEXT) segName = "TEXT";
        else if (r.segment == SEG_DATA) segName = "DATA";
        else if (r.segment == SEG_EXTERNAL) segName = "EXTERNAL";

        // The relocation offset is relative to the object's segment start.
        // Text (objIdx >= 0): its chunk decides where it went -- the merged
        // text or an overlay's (sub-segments, __far code)
        int siteOvl = objIdx >= 0 ? input.ovlAt(r.offset) : 0;
        int siteSect = objIdx >= 0 ? input.sectAt(r.offset) : -1;
        auto& body = objIdx >= 0 ? (siteSect >= 0 ? sectCode_[siteSect] : siteOvl ? ovlText_[siteOvl - 1] : mergedText_)
                                 : bodyArg;
        uint32_t patchPos = objIdx >= 0 ? input.remapTextOffset(r.offset) : objOffset + r.offset;

        // Log all relocations before processing (disabled for production)
        //if (r.segment == SEG_TEXT || r.segment == SEG_DATA) {
        //    std::cerr << "DEBUG [Reloc " << rIdx << "]: " << segName
        //              << " reloc in " << input.filename
        //              << " at offset 0x" << std::hex << r.offset << " (patch pos 0x" << patchPos << ")"
        //              << " type=" << (int)r.type << " seg=" << (int)r.segment << std::dec << std::endl;
        //}

        if ((uint8_t)r.segment > SEG_ZP) {
            errorMsg = "unknown relocation segment " + std::to_string((int)r.segment) +
                       " in " + input.filename;
            return false;
        }

        if (patchPos >= body.size()) {
            errorMsg = "relocation offset " + std::to_string(patchPos) +
                       " out of range in " + input.filename;
            return false;
        }

        // Determine the target address
        uint32_t targetAddr = 0;
        int targetOvl = 0;   // an address in a code overlay's region: which
        // a JSR/JMP (patched in text): may go straight into its own overlay
        bool isCall = objIdx >= 0 && r.type == R_WORD && patchPos > 0 &&
                      (body[patchPos - 1] == 0x20 || body[patchPos - 1] == 0x4C);

        if (r.segment == SEG_EXTERNAL) {
            // Look up the import name
            if (r.symbolIndex >= input.obj.imports.size()) {
                errorMsg = "invalid symbol index " + std::to_string(r.symbolIndex) +
                           " in " + input.filename;
                return false;
            }
            const std::string& symName = input.obj.imports[r.symbolIndex].name;

            // Check if this is an AR symbol with embedded offset (e.g., "_add__ar_2")
            // and resolve to the base symbol if needed
            std::string lookupName = symName;
            uint32_t arOffset = 0;
            size_t arPos = symName.find("__ar_");
            if (arPos != std::string::npos && arPos + 5 < symName.length()) {
                std::string offsetStr = symName.substr(arPos + 5);
                try {
                    arOffset = std::stoi(offsetStr);
                    lookupName = symName.substr(0, arPos + 4);  // Get symbolname__ar
                } catch (...) {
                    // Failed to parse, use original name
                }
            }

            auto it = globalSymbols_.find(lookupName);
            if (it == globalSymbols_.end()) {
                errorMsg = "undefined symbol '" + symName + "' in " + input.filename;
                return false;
            }
            // a function of a code overlay: its stub, but for a call from
            // inside the same overlay (resident then)
            uint32_t symAddr = it->second;
            {
                auto o = symOvl_.find(lookupName);
                // __bank(n) data (#69): its far address, 32 bits only
                if (o != symOvl_.end() && isDataOvl(o->second) && r.type != R_LINEAR32 && r.type != R_LINEAR24 &&
                    r.type != R_SEGADR) {
                    errorMsg = "'" + lookupName + "' is kept in bank " + std::to_string(ovlBank_[o->second - 1]) +
                               " (__bank): " + input.filename + " refers to it by a 16-bit address (only its far address reaches it)";
                    return false;
                }
                if (o != symOvl_.end() && o->second && !isDataOvl(o->second)) {
                    bool stubbed = ovlStubs_.count(lookupName) > 0;
                    if (!stubbed || (isCall && siteOvl == o->second)) {
                        symAddr = realAddr_[lookupName];
                        targetOvl = o->second;
                        if (!(isCall && siteOvl == o->second)) {
                            errorMsg = "'" + lookupName + "' (code overlay " + ovlNames_[o->second - 1] +
                                       ") is referenced from " + input.filename + " without a stub";
                            return false;
                        }
                    }
                }
            }
            ln45debug() << "External reloc: Symbol '" << symName << "' = 0x" << std::hex << it->second << std::dec << std::endl;

            // If AR offset was parsed from symbol name, use it as the addend.
            // Otherwise, read the addend from the patch site.
            uint32_t addend = 0;
            if (arOffset > 0) {
                // AR symbol with offset (e.g., "_add_short__ar_1") — use extracted offset
                addend = arOffset;
            } else if (r.addend != 0) {
                // Use explicit addend from relocation record if available
                addend = (uint32_t)r.addend;
            } else {
                // Read existing value at patch site as addend (e.g., __sp_base+offset
                // has the offset baked in by the assembler)
                if (r.type == R_HIGH) {
                    // For R_HIGH relocations, reconstruct 16-bit addend from:
                    // - High byte at patch site
                    // - Low byte stored in extra field (see issue #36)
                    uint8_t hi = body[patchPos];
                    uint8_t lo = r.extra;
                    uint16_t w = (hi << 8) | lo;
                    addend = (uint32_t)(int32_t)(int16_t)w; // sign-extend 16-bit addend
                } else if (r.type == R_LOWX) {
                    // low byte at the patch site, high byte in extra
                    uint16_t w = (uint16_t)((r.extra << 8) | body[patchPos]);
                    addend = (uint32_t)(int32_t)(int16_t)w;
                } else {
                    int pSize = o45RelocPatchSize((uint8_t)r.type);
                    for (int i = 0; i < pSize && (patchPos + i) < body.size(); i++) {
                        addend |= ((uint32_t)body[patchPos + i]) << (i * 8);
                    }
                    // Sign-extend addend if it's smaller than 32-bit
                    if (pSize == 1) addend = (uint32_t)(int32_t)(int8_t)(uint8_t)addend;
                    else if (pSize == 2) addend = (uint32_t)(int32_t)(int16_t)(uint16_t)addend;
                    else if (pSize == 3) {
                        if (addend & 0x800000) addend |= 0xFF000000;
                    }
                }
            }
            targetAddr = symAddr + addend;

            if (arOffset > 0) {
                ln45debug() << "Archive reloc: Symbol '" << symName << "' base=0x" << std::hex << it->second
                         << " arOffset=" << std::dec << arOffset << " targetAddr=0x" << std::hex << targetAddr << std::dec << std::endl;
            }

            // Check for thunk override (convention bridge)
            if (objIdx >= 0) {
                auto overIt = callSiteOverrides_.find({objIdx, rIdx});
                if (overIt != callSiteOverrides_.end()) {
                    targetAddr = overIt->second;
                    targetOvl = 0;
                }
            }
        } else {
            // Internal relocation — read the current value at the patch site
            // and add the segment base + object offset for that segment.
            uint32_t segBase = r.segment == SEG_TEXT ? textBase_ : segmentBase(r.segment);
            uint32_t segObjOff = 0;
            switch (r.segment) {
                case SEG_TEXT: segObjOff = input.textOffset; break;
                case SEG_DATA: segObjOff = input.dataOffset; break;
                case SEG_BSS:  segObjOff = input.bssOffset;  break;
                case SEG_ZP:   segObjOff = input.zpOffset;   break;
                default: break;
            }

            // Determine the segment-relative offset by reading from patch site
            // The existing value is the assembly-time absolute address of the target.
            // We subtract the object's original segment base to get the segment-relative
            // offset, then add the final segment base + object's offset in merged segment.
            uint32_t existingVal = 0;
            uint32_t origBase = 0;

            if (r.type == R_HIGH) {
                // extra = original low byte, patch site = high byte
                uint8_t hi = body[patchPos];
                uint8_t lo = r.extra;
                existingVal = (hi << 8) | lo;
            } else if (r.type == R_LOWX) {
                // patch site = low byte, extra = original high byte
                existingVal = (r.extra << 8) | body[patchPos];
            } else {
                int patchSize = o45RelocPatchSize((uint8_t)r.type);
                for (int i = 0; i < patchSize && (patchPos + i) < body.size(); i++) {
                    existingVal |= ((uint32_t)body[patchPos + i]) << (i * 8);
                }
            }

            // Subtract the object's original base for the target segment to get
            // the segment-relative offset
            switch (r.segment) {
                case SEG_TEXT: origBase = input.obj.tbase; break;
                case SEG_DATA: origBase = input.obj.dbase; break;
                case SEG_BSS:  origBase = input.obj.bbase; break;
                case SEG_ZP:   origBase = input.obj.zbase; break;
                default: break;
            }

            uint32_t segRelOff = existingVal - origBase;

            if (r.segment == SEG_TEXT && !input.textRemaps.empty()) {
                targetAddr = textAddrOf(input, segRelOff);
            } else if (r.segment == SEG_BSS) {
                targetAddr = segBase + input.remapBssOffset(segRelOff);
            } else {
                targetAddr = segBase + segObjOff + segRelOff;
            }
            // into a code overlay's text: a function's address taken (not a
            // JSR/JMP), or called from outside that overlay, is its stub
            int tOvl = r.segment == SEG_TEXT ? input.ovlAt(segRelOff) : 0;
            if (isDataOvl(tOvl) && r.type != R_LINEAR32 && r.type != R_LINEAR24 && r.type != R_SEGADR) {
                errorMsg = "a 16-bit address in " + input.filename + " of __bank(" + std::to_string(ovlBank_[tOvl - 1]) +
                           ") data (only its far address reaches it)";
                return false;
            }
            if (tOvl && !isDataOvl(tOvl)) {
                targetOvl = tOvl;
                if (!isCall || siteOvl != tOvl) {
                    bool stubbed = false;
                    for (const auto& exp : input.obj.exports)
                        if (exp.segmentId() == SEG_TEXT && exp.offset == segRelOff && ovlStubs_.count(exp.name)) {
                            targetAddr = ovlStubs_[exp.name];
                            targetOvl = 0;
                            stubbed = true;
                            break;
                        }
                    if (!stubbed && isCall) {
                        errorMsg = "a call in " + input.filename + " into code overlay " + ovlNames_[tOvl - 1] +
                                   " has no stub (not at a function's start)";
                        return false;
                    }
                }
            }

            // DEBUG: Log ALL DATA relocations
            if (r.segment == SEG_DATA) {
                // Log all DATA relocations with detailed information
                ln45debug() << "DATA relocation at offset 0x" << std::hex << patchPos << std::dec << " ===" << std::endl;
                ln45debug() << "  RelType: " << (int)r.type << " (32=R_LOW, 64=R_HIGH, 128=R_WORD)" << std::endl;
                ln45debug() << "  Extra: 0x" << std::hex << (int)r.extra << std::dec << std::endl;
                ln45debug() << "  PatchPos: 0x" << std::hex << patchPos << std::dec << std::endl;
                ln45debug() << "  ExistingVal: 0x" << std::hex << existingVal << std::dec << std::endl;
                ln45debug() << "  SegBase (dataBase_): 0x" << std::hex << segBase << std::dec << std::endl;
                ln45debug() << "  SegObjOff (dataOffset): 0x" << std::hex << segObjOff << std::dec << std::endl;
                ln45debug() << "  OrigBase (dbase): 0x" << std::hex << origBase << std::dec << std::endl;
                ln45debug() << "  SegRelOff (existingVal - origBase): 0x" << std::hex << segRelOff << std::dec << std::endl;
                ln45debug() << "  TargetAddr (segBase + segObjOff + segRelOff): 0x" << std::hex << targetAddr << std::dec << std::endl;

                // Show context: what's before this patch in the body (likely code)
                ln45debug() << "  Context (bytes -2 to +3 around patch): ";
                for (int i = -2; i <= 3; i++) {
                    int pos = (int)patchPos + i;
                    if (pos >= 0 && pos < (int)body.size()) {
                        if (i == 0) ln45debug() << "[";
                        ln45debug() << std::hex << (int)body[pos] << " ";
                        if (i == o45RelocPatchSize((uint8_t)r.type) - 1) ln45debug() << "]";
                    }
                }
                ln45debug() << std::dec << std::endl;

                ln45debug() << "  Bytes before patch: 0x" << std::hex;
                int patchSize = o45RelocPatchSize((uint8_t)r.type);
                for (int i = 0; i < patchSize && (patchPos + i) < body.size(); i++) {
                    ln45debug() << (int)body[patchPos + i] << " ";
                }
                ln45debug() << std::dec << std::endl;
            }
        }

        // A reference to a function reached through its base-page wrapper
        if (!zarWrapAt_.empty() && r.type != R_LOW) {
            auto w = zarWrapAt_.find(zarKey(targetOvl, targetAddr));
            if (w != zarWrapAt_.end()) targetAddr = w->second;
        }

        // Patch the bytes at the relocation site
        int patchSize = o45RelocPatchSize((uint8_t)r.type);
        if (patchPos + patchSize > body.size()) {
            errorMsg = "relocation patch overflows segment in " + input.filename;
            return false;
        }

        // DEBUG: Log bytes being patched for DATA relocations
        bool shouldLogPatch = false;
        if (r.segment == SEG_DATA) {
            shouldLogPatch = true;
            ln45debug() << "DATA patch at 0x" << std::hex << patchPos << " type=" << (int)r.type << " targetAddr=0x" << targetAddr << std::dec << "\n";
            ln45debug() << "  Bytes BEFORE patch: 0x" << std::hex;
            for (int i = 0; i < patchSize && (patchPos + i) < body.size(); i++) {
                ln45debug() << std::setw(2) << std::setfill('0') << (int)body[patchPos + i] << " ";
            }
            ln45debug() << std::dec << std::endl;
        }

        switch (r.type) {
            case R_WORD:
                // The 6502's JMP ($xxFF) takes the high byte from $xx00, not
                // the next page: a vector placed there is jumped through to
                // the wrong place, silently (the 45GS02 has no such bug)
                if (cpu6502_ && objIdx >= 0 && patchPos > 0 && body[patchPos - 1] == 0x6C &&
                    (targetAddr & 0xFF) == 0xFF) {
                    std::ostringstream m;
                    m << "jmp ($" << std::hex << std::uppercase << std::setw(4) << std::setfill('0')
                      << (targetAddr & 0xFFFF) << ") in " << input.filename
                      << ": a 6502 takes the vector's high byte from $" << std::setw(4)
                      << (targetAddr & 0xFF00)
                      << " (put the vector at an even address: .align 2 before it)";
                    errorMsg = m.str();
                    return false;
                }
                body[patchPos]     = (uint8_t)(targetAddr & 0xFF);
                body[patchPos + 1] = (uint8_t)((targetAddr >> 8) & 0xFF);
                break;
            case R_LOW:
            case R_LOWX:
                body[patchPos] = (uint8_t)(targetAddr & 0xFF);
                break;
            case R_HIGH:
                body[patchPos] = (uint8_t)((targetAddr >> 8) & 0xFF);
                break;
            case R_LINEAR24:
                body[patchPos]     = (uint8_t)(targetAddr & 0xFF);
                body[patchPos + 1] = (uint8_t)((targetAddr >> 8) & 0xFF);
                body[patchPos + 2] = (uint8_t)((targetAddr >> 16) & 0xFF);
                break;
            case R_LINEAR32:
                body[patchPos]     = (uint8_t)(targetAddr & 0xFF);
                body[patchPos + 1] = (uint8_t)((targetAddr >> 8) & 0xFF);
                body[patchPos + 2] = (uint8_t)((targetAddr >> 16) & 0xFF);
                body[patchPos + 3] = (uint8_t)((targetAddr >> 24) & 0xFF);
                break;
            case R_SEGADR:
                body[patchPos]     = (uint8_t)(targetAddr & 0xFF);
                body[patchPos + 1] = (uint8_t)((targetAddr >> 8) & 0xFF);
                body[patchPos + 2] = (uint8_t)((targetAddr >> 16) & 0xFF);
                break;
            // Phase 78: SMC immediate relocation patching
            case R_IMM8:
                // Patch 8-bit immediate with low byte of parameter value
                body[patchPos] = (uint8_t)(targetAddr & 0xFF);
                break;
            case R_IMM16:
                // Patch 16-bit immediate with low word of parameter value
                body[patchPos]     = (uint8_t)(targetAddr & 0xFF);
                body[patchPos + 1] = (uint8_t)((targetAddr >> 8) & 0xFF);
                break;
            default:
                errorMsg = "unknown relocation type in " + input.filename;
                return false;
        }

        // DEBUG: Complete logging for DATA relocations
        if (shouldLogPatch) {
            for (int i = 0; i < patchSize && (patchPos + i) < body.size(); i++) {
                ln45debug() << (int)body[patchPos + i] << " ";
            }
            ln45debug() << std::dec << std::endl;
            ln45debug() << "==================================================\n" << std::endl;
        }

        // DEBUG: Log TEXT relocations patch result (disabled for production)
        //if (objIdx >= 0 && r.segment == SEG_TEXT) {
        //    std::cerr << "DEBUG [TEXT Patch]: Patched 0x" << std::hex << patchPos << " with targetAddr=0x" << targetAddr;
        //    std::cerr << " type=" << (int)r.type << std::dec << " (" << (int)patchSize << " bytes)" << std::endl;
        //}
    }

    return true;
}

bool O45Linker::applyRelocations(std::string& errorMsg) {
    //std::cout << "DEBUG: applyRelocations called with " << objects_.size() << " objects" << std::endl;
    for (int objIdx = 0; objIdx < (int)objects_.size(); objIdx++) {
        auto& input = objects_[objIdx];
        //std::cout << "DEBUG: Processing object " << objIdx << ": " << input.filename << std::endl;
        // Text relocations
        auto textRelocs = O45RelocDecoder::decode(input.obj.textRelocs);
        //std::cout << "DEBUG: Decoded " << textRelocs.size() << " TEXT relocations from " << input.filename << std::endl;
        for (const auto& r : textRelocs) {
            const char* segName = "";
            if (r.segment == SEG_EXTERNAL) segName = "EXTERN";
            else if (r.segment == SEG_TEXT) segName = "TEXT";
            else if (r.segment == SEG_DATA) segName = "DATA";
            //std::cout << "  TEXT Reloc at offset 0x" << std::hex << r.offset << " type 0x" << (int)r.type
            //          << " seg " << segName << " extra 0x" << (int)r.extra << std::dec << std::endl;
        }
        if (!applyRelocs(textRelocs, mergedText_, textBase_,
                         input.textOffset, input, errorMsg, objIdx)) {
            return false;
        }

        // Data relocations
        auto dataRelocs = O45RelocDecoder::decode(input.obj.dataRelocs);
        //std::cout << "DEBUG: Decoded " << dataRelocs.size() << " DATA relocations from " << input.filename << std::endl;
        for (const auto& r : dataRelocs) {
            //std::cout << "  DATA Reloc at offset 0x" << std::hex << r.offset << " type 0x" << (int)r.type << " seg " << (int)r.segment << " extra 0x" << (int)r.extra << std::dec << std::endl;
        }
        if (!applyRelocs(dataRelocs, mergedData_, dataBase_, input.dataOffset,
                         input, errorMsg, -1)) {
            return false;
        }
    }

    return true;
}

// --- Main link entry point ---

std::vector<uint8_t> O45Linker::link(std::string& errorMsg, bool isPrg) {
    // (#944) the program as it is first; code under the
    // window only when that does not fit and the estimate wanted it (the
    // estimate is an upper bound: BSS shrinks once the SAC storage of
    // functions never active together is overlaid, and not every overlay
    // function gets a stub)
    // (mapped overlays are known only once the libraries are resolved:
    // __far code turns them on)
    if (underMode_ != UNDER_AUTO) return linkOnce(errorMsg, isPrg);
    O45Linker under = *this;
    std::ostream* warn = warnStream_;
    std::ostringstream held;
    if (warn) warnStream_ = &held;   // (null: no warnings)
    underMode_ = UNDER_NEVER;
    auto out = linkOnce(errorMsg, isPrg);
    warnStream_ = warn;
    if (!out.empty() || !underWanted_) {
        if (warn) *warn << held.str();
        return out;
    }
    std::string plainErr = errorMsg;
    *this = std::move(under);
    underMode_ = UNDER_ALLOWED;
    out = linkOnce(errorMsg, isPrg);
    if (out.empty())
        errorMsg = plainErr + "; and with the code that never runs while an overlay is mapped under the window "
                   "(the data and BSS then above it): " + errorMsg;
    return out;
}

std::vector<uint8_t> O45Linker::linkOnce(std::string& errorMsg, bool isPrg) {
    if (objects_.empty()) {
        errorMsg = "no input objects";
        return {};
    }

    // Selectively pull library members to resolve undefined symbols, then
    // drop the members only dead code needed
    size_t numCommandLine = objects_.size();
    if (!resolveLibraries(errorMsg)) return {};
    // Code overlays: their runtime (lib/stdlib_asm/ovl.s45), which the stubs
    // generated later call: pulled in and kept
    assignOverlays();
    if (!ovlNames_.empty() || hasFar_ || hasBanked_) {
        bool have = false;
        for (const auto& input : objects_)
            for (const auto& exp : input.obj.exports)
                if (exp.name == "__ovl_call") have = true;
        if (!have) {
            forcedUndefined_ = {"__ovl_call"};
            if (!resolveLibraries(errorMsg)) return {};
            forcedUndefined_.clear();
        }
        // (#689: the rest only when needed: the files' loader unless the
        // program loads them itself, the mapped overlays' parts, setjmp's)
        auto has = [&](const char* n) {
            for (const auto& input : objects_)
                for (const auto& exp : input.obj.exports)
                    if (exp.name == n && !exp.isWeak()) return true;
            return false;
        };
        auto imported = [&](const char* n) {
            for (const auto& input : objects_)
                for (const auto& imp : input.obj.imports)
                    if (imp.name == n) return true;
            return false;
        };
        std::vector<std::string> want;
        if (!ovlNoLoad_ && !has("__ovl_files")) want.push_back("__ovl_files");
        if (ovlMap_ && !has("__ovl_mload")) want.push_back("__ovl_mload");
        ovlJmpLinked_ = imported("__ovl_jsave") || has("__ovl_jsave");
        // (by a label only ovl_jmp.s45 defines: crt0 has weak __ovl_jsave too)
        if (ovlJmpLinked_ && !has("__ovl_jsave")) want.push_back("__ovl_jmp");
        if (!want.empty()) {
            forcedUndefined_ = std::set<std::string>(want.begin(), want.end());
            if (!resolveLibraries(errorMsg)) return {};
            forcedUndefined_.clear();
        }
        std::vector<std::string> keep = {"__ovl_call", "__ovl_calli", "__ovl_init", "__ovl_sa"};
        if (!ovlNoLoad_) keep.push_back("__ovl_files");
        if (ovlMap_) for (const char* k : {"__ovl_mload", "__ovl_minit", "__ovl_rom_leave", "__ovl_exit", "__ovl_dma_fix"}) keep.push_back(k);
        if (ovlJmpLinked_) for (const char* k : {"__ovl_jmp", "__ovl_jsave", "__ovl_jrestore"}) keep.push_back(k);
        for (const auto& k : keep)
            if (std::find(keepSymbols_.begin(), keepSymbols_.end(), k) == keepSymbols_.end()) keepSymbols_.push_back(k);
        // packed overlay files: their unpacking (lib/stdlib_asm/ovl_unpack.s45, unpack())
        if (packOverlays_) {
            bool have = false;
            for (const auto& input : objects_)
                for (const auto& exp : input.obj.exports)
                    if (exp.name == "__ovl_unpack") have = true;
            if (!have) {
                forcedUndefined_ = {"__ovl_unpack"};
                if (!resolveLibraries(errorMsg)) return {};
                forcedUndefined_.clear();
            }
            if (std::find(keepSymbols_.begin(), keepSymbols_.end(), "__ovl_unpack") == keepSymbols_.end())
                keepSymbols_.push_back("__ovl_unpack");
        }
    }
    if (gcObjectsOn_) {
        gcSections(numCommandLine);
        if (!gcErrors_.empty()) {
            errorMsg = "dropping unused sections: " + gcErrors_[0];
            return {};
        }
    }
    assignOverlays();

    if (!layoutSegments(errorMsg)) return {};
    if (!placeOverlayRegion(errorMsg)) return {};
    if (!placeOverlayStore(errorMsg)) return {};
    if (!placeZpVars(errorMsg)) return {};
    if (!placeSections(errorMsg)) return {};
    if (!resolveSymbols(errorMsg)) return {};

    // Phase 3: function attribute integration and debug info
    mergeLineMaps();
    buildFuncAttrs();
    buildCallGraph();
    computeTransitiveClobbers();
    emitDiagnostics();
    verifyStaticAllocSafety();  // Verify SAC constraints before thunk generation
    checkZpVarsInIsr();
    validateSACParameters();      // Phase 3: Validate SAC parameter metadata
    validateImmediateRelocations(); // Phase 78.4: Validate immediate relocation symbols

    // Check for calling convention errors and SAC violations
    if (!convErrors_.empty()) {
        errorMsg = convErrors_[0];
        for (size_t i = 1; i < convErrors_.size(); i++)
            errorMsg += "\n" + convErrors_[i];
        return {};
    }

    // SAC storage of functions never active at the same time is shared:
    // the blocks move into the overlay area at the end of BSS
    computeSacOverlay();
    if (!sacMoves_.empty()) {
        layoutBss();
        if (!resolveSymbols(errorMsg)) return {};
    }
    // and their private base-page blocks
    if (!computeZarOverlay(errorMsg)) return {};
    if (!zarOffset_.empty() && !resolveSymbols(errorMsg)) return {};

    // Stubs of the code overlays' functions (appended to mergedText_)
    if (!generateOverlayStubs(errorMsg)) return {};
    // Wrappers of functions whose base-page blocks are shared (appended to mergedText_)
    generateZarWrappers();
    // Generate thunks for convention mismatches (appends to mergedText_)
    generateThunks();
    // The C64's interrupt handlers' base-page save (appended to mergedText_)
    generateIsrZpSave();
    // Copies of the __zp variables' initial values (appended to mergedText_)
    try { generateZpInit(); } catch (const std::runtime_error& e) { errorMsg = e.what(); return {}; }
    // (crt0's call of it is a .linkif section: kept when the walk saw a
    // reason for one, #1264)
    if (zpInitAt_ && droppedLinkIfs_.count("__zp_init")) {
        errorMsg = "internal error: __zp_init generated, but the startup code's call of it was dropped";
        return {};
    }

    // Thunks were appended to the text after data/BSS were placed: if they now
    // overlap automatically placed data or BSS, move them up and re-resolve.
    {
        uint32_t textEnd = textBase_ + (uint32_t)mergedText_.size();
        bool moved = false;
        if (!dataBaseSet_ && dataBase_ < textEnd) {
            dataBase_ = (textEnd + dataAlign_ - 1) / dataAlign_ * dataAlign_;
            moved = true;
        }
        uint32_t after = std::max(textEnd, dataBase_ + (uint32_t)mergedData_.size());
        if (!bssBaseSet_ && bssBase_ < after) {
            bssBase_ = (after + bssAlign_ - 1) / bssAlign_ * bssAlign_;
            moved = true;
        }
        if (moved) {
            if (!resolveSymbols(errorMsg)) return {};
            for (const auto& [name, addr] : thunkAddresses_) globalSymbols_[name] = addr;
        }
    }

    patchZpInit();
    if (!checkSections(errorMsg)) return {};
    checkAddressCollisions();

    // A weak absolute symbol an object's code was assembled with (ca45
    // OPT_WEAKUSE: .weak x / x = value, used there) must keep that value:
    // another definition would leave that object using the old one
    for (const auto& input : objects_)
        for (const auto& opt : input.obj.options) {
            if (opt.type != OPT_WEAKUSE) continue;
            size_t i = 0;
            while (i < opt.data.size()) {
                std::string name;
                while (i < opt.data.size() && opt.data[i]) name += (char)opt.data[i++];
                i++;
                if (i + 4 > opt.data.size()) break;
                uint32_t used = opt.data[i] | (opt.data[i + 1] << 8) | (opt.data[i + 2] << 16) | ((uint32_t)opt.data[i + 3] << 24);
                i += 4;
                auto g = globalSymbols_.find(name);
                if (g == globalSymbols_.end() || g->second == used) continue;
                auto hex = [](uint32_t v) { char b[12]; snprintf(b, sizeof b, "$%X", (unsigned)v); return std::string(b); };
                errorMsg = "'" + name + "' is weak in " + input.filename + ", whose code was assembled with its value there (" +
                           hex(used) + "), but the program defines it as " + hex(g->second) + " (" +
                           (symbolSource_.count(name) ? symbolSource_[name] : std::string("?")) +
                           "): a weak absolute symbol cannot be overridden where it is used; declare it .extern there "
                           "(and define its default elsewhere), or remove the other definition";
                return {};
            }
        }

    if (!applyRelocations(errorMsg)) return {};
    copySectionCode();
    checkBudgets();

    // Code overlays: the program (to the end of BSS and its base page) stays
    // below the region; the images go to the overlay file
    if (!ovlNames_.empty()) {
        uint32_t end = bssBase_ + mergedBssLen_;
        auto zp = globalSymbols_.find("__zp_page");
        if (zp != globalSymbols_.end()) end = std::max(end, zp->second + 0x100);
        end = std::max(end, dataBase_ + (uint32_t)mergedData_.size());
        if (underHi_) {
            // code under the window (#944): the data, BSS and base page
            // out of the window (above it, or below it where an address
            // given puts them: -d, -b, __section)
            uint32_t at = 0;
            auto in = [&](uint32_t lo, uint32_t len) {
                if (len && lo < underHi_ && lo + len > underLo_ && !at) at = std::max(lo, underLo_);
            };
            in(dataBase_, (uint32_t)mergedData_.size());
            in(bssBase_, mergedBssLen_);
            auto zpp = globalSymbols_.find("__zp_page");
            if (zpp != globalSymbols_.end()) in(zpp->second, 0x100);
            if (ovlBase_ != underLo_ || at) {
                errorMsg = strprintf("code overlays: code under the window $%04X-$%04X: the data or BSS reach into it "
                                     "($%04X; the region is $%04X)", (unsigned)underLo_, (unsigned)underHi_ - 1,
                                     (unsigned)at, (unsigned)ovlBase_);
                return {};
            }
            if (!globalSymbols_.count("__ovl_munmap")) {
                errorMsg = "code overlays: code under the window needs ovl_map.s45's __ovl_munmap (a library "
                           "older than ln45: rebuild it)";
                return {};
            }
            end = 0;   // (the program goes on above the window)
        }
        if (end > ovlBase_ && !ovlRegionSet_) {   // (--overlay-region: the program's own choice)
            // (the region is as large as the largest overlay: below the
            // stack's share when copied, at the start of MAP's window when mapped)
            errorMsg = strprintf("code overlays: the program ends at $%04X, above the overlay region $%04X-$%04X "
                                 "(the largest overlay's %u bytes, ", (unsigned)end, (unsigned)ovlBase_,
                                 (unsigned)(ovlBase_ + ovlSize_ - 1), (unsigned)ovlSize_);
            if (ovlMap_)
                errorMsg += strprintf("in the window MAP points at $%04X-$7FFF): move more code into overlays",
                                      (unsigned)ovlBase_);
            else
                errorMsg += "placed below the stack's share): move more code into overlays or shrink the stack's "
                            "share (--stack-size)";
            return {};
        }
        buildOverlayFile();
    }

    // Build the output binary: text + data (BSS is not emitted)
    std::vector<uint8_t> binary;

    // The image holds text and data at their addresses, the gap between
    // them filled with zeros: data after the text (the default, or -d above
    // it), or below it (-d under the text base: the image then starts at
    // the data base, imageBase_). Data overlapping the text is an error.
    uint32_t textEnd = textBase_ + (uint32_t)mergedText_.size();
    uint32_t dataEnd = dataBase_ + (uint32_t)mergedData_.size();
    imageBase_ = textBase_;
    auto hex4 = [](uint32_t v) {
        char b[12]; snprintf(b, sizeof b, "$%04X", (unsigned)v); return std::string(b);
    };
    if (!mergedData_.empty() && dataBase_ < textEnd && dataEnd > textBase_) {
        errorMsg = "data segment " + hex4(dataBase_) + "-" + hex4(dataEnd - 1) +
                   " overlaps the text segment " + hex4(textBase_) + "-" + hex4(textEnd - 1);
        return {};
    }
    if (!mergedData_.empty() && dataBase_ < textBase_) {
        imageBase_ = dataBase_;
        binary.insert(binary.end(), mergedData_.begin(), mergedData_.end());
        binary.insert(binary.end(), textBase_ - dataEnd, 0x00);
        binary.insert(binary.end(), mergedText_.begin(), mergedText_.end());
    } else {
        binary.insert(binary.end(), mergedText_.begin(), mergedText_.end());
        if (!mergedData_.empty()) {
            binary.insert(binary.end(), dataBase_ - textEnd, 0x00);
            binary.insert(binary.end(), mergedData_.begin(), mergedData_.end());
        }
    }

    if (isPrg) {
        // 2-byte load address header (little-endian): where the image starts
        binary.insert(binary.begin(), (uint8_t)((imageBase_ >> 8) & 0xFF));
        binary.insert(binary.begin(), (uint8_t)(imageBase_ & 0xFF));
    }

    return binary;
}

// =============================================================================
// Phase 3: Function attribute integration
// =============================================================================

// 3.1 — Extract function attributes from all loaded objects into a global map.
void O45Linker::buildFuncAttrs() {
    // Compilation mode of each object (cc45.mode_zp / cc45.mode_stack marker)
    funcObjMode_.clear();
    funcZpCalls_.clear();
    funcStackCalls_.clear();
    funcCarryCalls_.clear();
    funcRegsCalls_.clear();
    for (const auto& input : objects_) {
        int mode = -1;
        for (const auto& exp : input.obj.exports) {
            if (exp.name == "cc45.mode_zp") mode = 1;
            else if (exp.name == "cc45.mode_stack") mode = 0;
        }
        if (mode < 0) continue;
        std::set<std::string> zpCalls;   // cc45.zpcall.<callee>: __fastcall__ calls of a stack-mode object
        std::set<std::string> stackCalls;   // cc45.stackcall.<callee>: stack-convention calls of a ZP-mode object (#1060)
        std::set<std::string> carryCalls;   // cc45.carrycall.<callee>: calls that read a __carry result (#770)
        std::set<std::string> regsCalls;    // cc45.regscall.<callee>: calls that read a __regs result (#770)
        for (const auto& exp : input.obj.exports) {
            if (exp.name.rfind("cc45.zpcall.", 0) == 0) zpCalls.insert(exp.name.substr(12));
            if (exp.name.rfind("cc45.stackcall.", 0) == 0) stackCalls.insert(exp.name.substr(15));
            if (exp.name.rfind("cc45.carrycall.", 0) == 0) carryCalls.insert(exp.name.substr(15));
            if (exp.name.rfind("cc45.regscall.", 0) == 0) regsCalls.insert(exp.name.substr(14));
        }
        for (const auto& exp : input.obj.exports) {
            if (exp.segmentId() != SEG_TEXT) continue;
            // (a weak definition a strong one replaces: the call follows the
            // strong one's convention, maybe of a hand-written object, #357)
            if (exp.isWeak() && symbolWeak_.count(exp.name) && !symbolWeak_.at(exp.name)) continue;
            funcObjMode_[exp.name] = mode;
            if (!zpCalls.empty()) funcZpCalls_[exp.name] = zpCalls;
            if (!stackCalls.empty()) funcStackCalls_[exp.name] = stackCalls;
            funcCarryCalls_[exp.name] = carryCalls;
            funcRegsCalls_[exp.name] = regsCalls;
        }
    }

    funcAttrs_.clear();
    for (const auto& input : objects_) {
        for (const auto& exp : input.obj.exports) {
            if (exp.hasFuncAttr) {
                // Use the first (or strong) definition's attributes
                if (!funcAttrs_.count(exp.name)) {
                    funcAttrs_[exp.name] = exp.funcAttr;
                } else if (!symbolWeak_.count(exp.name) || !symbolWeak_[exp.name]) {
                    // Strong definition overrides weak's attributes
                    funcAttrs_[exp.name] = exp.funcAttr;
                }
            }
        }
    }
}

// 3.2 — Build a call graph by scanning JSR relocation entries.
// A JSR instruction is 3 bytes: opcode ($20) + 16-bit address.
// We identify call sites as R_WORD relocations to SEG_EXTERNAL where the
// byte preceding the relocation target is the JSR opcode ($20).
// We also need to determine which function "owns" each call site.
void O45Linker::buildCallGraph() {
    callGraph_.clear();
    tailOnlyEdges_.clear();
    asmTailEdges_.clear();
    std::set<std::pair<std::string, std::string>> asmTails;   // tail calls in hand-written objects
    // caller -> callees reached by a JSR (the rest of an entry of callGraph_
    // are tail calls: JMP)
    std::map<std::string, std::set<std::string>> jsrEdges;

    for (const auto& input : objects_) {
        bool isCc45 = false;
        for (const auto& exp : input.obj.exports)
            if (exp.name == "cc45.mode_zp" || exp.name == "cc45.mode_stack") isCc45 = true;
        // Build a map of text-segment offset -> function name for this object.
        // Exports in text segment, sorted by offset, define function boundaries.
        struct FuncRange {
            std::string name;
            uint32_t startOff; // offset within merged text
            uint32_t endOff;   // exclusive
        };
        std::vector<FuncRange> funcs;
        for (const auto& exp : input.obj.exports) {
            // cc45 exports a function's computed-goto labels (f__lbl_name,
            // for &&name in a static table): they are inside f, not new
            // functions (calls after one belong to f)
            if (exp.name.find("__lbl_") != std::string::npos) continue;
            if (exp.segmentId() == SEG_TEXT) {
                funcs.push_back({exp.name, input.textOffset + exp.offset, 0});
            }
        }
        // Sort by start offset
        std::sort(funcs.begin(), funcs.end(),
                  [](const FuncRange& a, const FuncRange& b) { return a.startOff < b.startOff; });
        // Set end offsets (each function ends where the next begins, or at object's text end)
        uint32_t objTextEnd = input.textOffset + input.obj.tlen;
        for (size_t i = 0; i < funcs.size(); i++) {
            funcs[i].endOff = (i + 1 < funcs.size()) ? funcs[i + 1].startOff : objTextEnd;
        }

        // Decode text relocations and identify the call sites: a JSR, or a
        // JMP to a function's entry (a tail call: cc45's JSR + RTS made a
        // JMP), as the graph of the storage overlays counts them (#615)
        auto textRelocs = O45RelocDecoder::decode(input.obj.textRelocs);
        for (const auto& r : textRelocs) {
            if (r.type != R_WORD) continue;

            // The relocation offset is relative to the object's text body.
            // Check if the byte before the relocation target is JSR ($20).
            if (r.offset == 0) continue; // can't look back
            if (r.offset - 1 >= input.obj.textBody.size()) continue;
            uint8_t opcode = input.obj.textBody[r.offset - 1];
            if (opcode != 0x20 && opcode != 0x4C) continue; // not JSR / JMP
            bool tail = opcode == 0x4C;

            // Resolve the callee name based on relocation segment type
            std::string callee;
            if (r.segment == SEG_EXTERNAL) {
                // External call — look up in imports
                if (r.symbolIndex >= input.obj.imports.size()) continue;
                callee = input.obj.imports[r.symbolIndex].name;
            } else if (r.segment == SEG_TEXT) {
                // Internal call — use reverse lookup to find target function
                // The relocation points to a 16-bit address within the text segment.
                // Read the relocated value and find which function it belongs to.
                if (r.offset + 1 >= input.obj.textBody.size()) continue;

                // Read the 16-bit value at the relocation site (little-endian)
                uint16_t targetOff = input.obj.textBody[r.offset] |
                                     (input.obj.textBody[r.offset + 1] << 8);

                // Find which export this offset falls within
                bool found = false;
                for (const auto& exp : input.obj.exports) {
                    if (exp.segmentId() != SEG_TEXT) continue;
                    // Check if targetOff is within this function's range
                    // For now, assume each function spans from its offset to the next export's offset
                    // This is approximate but good enough for call graph detection
                    if (exp.offset == targetOff) {
                        callee = exp.name;
                        found = true;
                        break;
                    }
                }
                if (!found) continue; // Could not resolve target
            } else {
                continue; // Ignore other segment types
            }

            // Find which function owns this call site. A SAC function's
            // X__sac label (its body past the parameter thunk) is the same
            // function as X: SAC frame overlap and thunk decisions need one node
            auto sacBase = [this](std::string n) {
                if (n.size() > 5 && n.compare(n.size() - 5, 5, "__sac") == 0 &&
                    funcAttrs_.count(n.substr(0, n.size() - 5)))
                    n.resize(n.size() - 5);
                return n;
            };
            uint32_t siteInMerged = input.textOffset + r.offset;
            for (const auto& fn : funcs) {
                if (siteInMerged >= fn.startOff && siteInMerged < fn.endOff) {
                    if (!callee.empty()) {
                        std::string from = sacBase(fn.name), to = sacBase(callee);
                        // a JMP that stays in its function (to its own entry:
                        // a loop; to its X__sac body; to one of its
                        // computed-goto labels) is no call
                        if (tail && (from == to || callee.find("__lbl_") != std::string::npos)) break;
                        callGraph_[from].insert(to);
                        if (!tail) jsrEdges[from].insert(to);
                        else if (!isCc45) asmTails.insert({from, to});
                    }
                    break;
                }
            }
        }
    }
    for (const auto& [from, tos] : callGraph_) {
        auto j = jsrEdges.find(from);
        for (const auto& to : tos)
            if (j == jsrEdges.end() || !j->second.count(to)) {
                tailOnlyEdges_.insert({from, to});
                if (asmTails.count({from, to})) asmTailEdges_.insert({from, to});
            }
    }
}

// 3.2 — Compute transitive clobber sets through call chains.
// For each function, its effective clobber is the union of its own clobbers
// plus all callees' transitive clobbers.
void O45Linker::computeTransitiveClobbers() {
    transitiveClobbers_.clear();

    // Seed with direct attributes
    for (const auto& [name, attr] : funcAttrs_) {
        transitiveClobbers_[name] = attr;
    }

    // Iterate until stable (handles cycles via convergence)
    bool changed = true;
    int iterations = 0;
    const int maxIterations = 100; // safety limit
    while (changed && iterations++ < maxIterations) {
        changed = false;
        for (const auto& [caller, callees] : callGraph_) {
            auto& callerAttr = transitiveClobbers_[caller];
            for (const auto& callee : callees) {
                auto it = transitiveClobbers_.find(callee);
                if (it == transitiveClobbers_.end()) continue;
                const auto& calleeAttr = it->second;

                // Merge: union of clobber sets
                uint8_t newRegClob = callerAttr.regClobbers | calleeAttr.regClobbers;
                uint8_t newFlagClob = callerAttr.flagClobbers | calleeAttr.flagClobbers;
                ZpMask newZpClob = callerAttr.zpClobbers | calleeAttr.zpClobbers;

                if (newRegClob != callerAttr.regClobbers ||
                    newFlagClob != callerAttr.flagClobbers ||
                    newZpClob != callerAttr.zpClobbers) {
                    callerAttr.regClobbers = newRegClob;
                    callerAttr.flagClobbers = newFlagClob;
                    callerAttr.zpClobbers = newZpClob;
                    changed = true;
                }
            }
        }
    }
}

// Convention a call site used, and whether it needs a bridge thunk.
// An object built by cc45 exports cc45.mode_zp or cc45.mode_stack. Its calls to
// functions of an object with the same mode already follow the callee's
// convention. Otherwise a cc45 caller used its module's mode, and a hand-written
// (unmarked) caller is assumed to use its own convention.
int O45Linker::funcMode(const std::string& fn) const {
    auto it = funcObjMode_.find(fn);
    return it == funcObjMode_.end() ? -1 : it->second;
}

bool O45Linker::callNeedsThunk(const std::string& callerName, const std::string& callee, bool& callerIsZp) const {
    // A call inside a SAC function lies past its __sac entry label
    std::string caller = callerName;
    if (!funcAttrs_.count(caller) && caller.size() > 5 && caller.compare(caller.size() - 5, 5, "__sac") == 0)
        caller = caller.substr(0, caller.size() - 5);
    // A JMP from one routine of a hand-written object to another is a
    // continuation: the registers and the stack go on as they are, whatever
    // conventions the two declare (the library's __dma_mem ends in
    // jmp __dma_start). Only cc45's tail calls are calls to bridge (#615).
    // But a jump into a function cc45 compiled is a call (ca45's tail-call
    // pass makes jsr + rts a jmp; a C function is no continuation, #753)
    if (asmTailEdges_.count({caller, callee}) && funcMode(callee) < 0) return false;
    auto callerIt = funcAttrs_.find(caller);
    auto calleeIt = funcAttrs_.find(callee);
    int callerMode = funcMode(caller);
    if (callerMode < 0 && callerIt == funcAttrs_.end()) callerMode = funcMode(callerName);
    // Static functions export no attributes; their object's mode marker decides
    if ((callerIt == funcAttrs_.end() && callerMode < 0) || calleeIt == funcAttrs_.end()) return false;
    bool calleeIsZp = (calleeIt->second.flags & FUNC_FLAG_ZP_CONV) != 0;
    int calleeMode = funcMode(callee);
    // a __fastcall__ call from a stack-mode object (cc45.zpcall.<callee>)
    auto zc = funcZpCalls_.find(caller);
    if (zc == funcZpCalls_.end()) zc = funcZpCalls_.find(callerName);
    if (zc != funcZpCalls_.end() && zc->second.count(callee)) { callerIsZp = true; return !calleeIsZp; }
    // a stack-convention call from a ZP-mode object (cc45.stackcall.<callee>:
    // a variadic callee, or one with more than 32 bytes of parameters; #1060)
    auto sc = funcStackCalls_.find(caller);
    if (sc == funcStackCalls_.end()) sc = funcStackCalls_.find(callerName);
    if (sc != funcStackCalls_.end() && sc->second.count(callee)) { callerIsZp = false; return calleeIsZp; }
    if (callerMode < 0) callerIsZp = (callerIt->second.flags & FUNC_FLAG_ZP_CONV) != 0;
    else if (calleeMode == callerMode) callerIsZp = calleeIsZp;
    else callerIsZp = callerMode == 1;
    return callerIsZp != calleeIsZp;
}

// The static-allocation functions the last link found on a call cycle (B5, #1054)
std::set<std::string> O45Linker::recursiveSacFunctions() const { return recursiveSac_; }

std::map<std::string, bool> O45Linker::funcConventions() const {
    std::map<std::string, bool> conv;
    for (const auto& [name, attr] : funcAttrs_) conv[name] = (attr.flags & FUNC_FLAG_ZP_CONV) != 0;
    return conv;
}

std::set<std::pair<std::string, std::string>> O45Linker::thunkedCalls() const {
    std::set<std::pair<std::string, std::string>> calls;
    for (const auto& [caller, callees] : callGraph_)
        for (const auto& callee : callees) {
            bool callerIsZp = false;
            if (callNeedsThunk(caller, callee, callerIsZp)) calls.insert({caller, callee});
        }
    return calls;
}

// 3.3 — Emit diagnostics: enforce calling convention compatibility.
// Detect all mismatches (both directions). In THUNK_ERROR mode, report them
// as errors. In THUNK_AUTO/THUNK_WARN mode, record them for thunk generation.
void O45Linker::emitDiagnostics() {
    convErrors_.clear();

    for (const auto& [caller, callees] : callGraph_) {
        for (const auto& callee : callees) {
            bool callerIsZp = false;
                    if (!callNeedsThunk(caller, callee, callerIsZp)) continue;

            std::string direction = callerIsZp ? "zp_call -> stack_call" : "stack_call -> zp_call";
            std::string msg = "calling convention mismatch: '" + caller + "' calls '" + callee + "' (" + direction + ")";

            if (thunkMode_ == THUNK_ERROR) {
                convErrors_.push_back(msg);
            } else if (warnStream_) {
                *warnStream_ << "ln45: warning: " << msg << " (generating thunk)" << std::endl;
            }
        }
    }

    // __carry (#770): a call reads the result from the carry when its file's
    // declaration says __carry, from A when it does not; the definition must
    // say the same (.func_flags ret_carry). A cc45 caller (its object has a
    // mode marker) against a callee with attributes; a hand-written routine
    // with no attributes is taken as its C declaration says
    std::set<std::pair<std::string, std::string>> carryReported;
    for (const auto& [callerName, callees] : callGraph_) {
        std::string caller = callerName;
        if (!funcCarryCalls_.count(caller) && caller.size() > 5 && caller.compare(caller.size() - 5, 5, "__sac") == 0)
            caller = caller.substr(0, caller.size() - 5);
        auto cc = funcCarryCalls_.find(caller);
        if (cc == funcCarryCalls_.end()) continue;   // (not a cc45 object's function)
        for (const auto& callee : callees) {
            auto ca = funcAttrs_.find(callee);
            if (ca == funcAttrs_.end()) continue;
            bool defCarry = (ca->second.flags & FUNC_FLAG_RET_CARRY) != 0;
            bool callCarry = cc->second.count(callee) > 0;
            if (defCarry == callCarry || !carryReported.insert({caller, callee}).second) continue;
            std::string c = callee.size() > 1 && callee[0] == '_' ? callee.substr(1) : callee;
            std::string r = caller.size() > 1 && caller[0] == '_' ? caller.substr(1) : caller;
            convErrors_.push_back(defCarry
                ? "error: '" + r + "' calls '" + c + "', which is defined __carry (its result is the carry), but '" + r +
                      "''s file declares it without __carry and reads its result from A"
                : "error: '" + r + "' calls '" + c + "' as __carry (its file's declaration), but '" + c +
                      "' is not defined __carry: its result is in A, not the carry");
        }
    }

    // __regs (#770): likewise a call reads a struct result from A, X, Y, Z
    // when its file's declaration says __regs, and passes __sret when it
    // does not; the definition must say the same (.func_flags ret_regs)
    std::set<std::pair<std::string, std::string>> regsReported;
    for (const auto& [callerName, callees] : callGraph_) {
        std::string caller = callerName;
        if (!funcRegsCalls_.count(caller) && caller.size() > 5 && caller.compare(caller.size() - 5, 5, "__sac") == 0)
            caller = caller.substr(0, caller.size() - 5);
        auto rc = funcRegsCalls_.find(caller);
        if (rc == funcRegsCalls_.end()) continue;   // (not a cc45 object's function)
        for (const auto& callee : callees) {
            auto ca = funcAttrs_.find(callee);
            if (ca == funcAttrs_.end()) continue;
            bool defRegs = (ca->second.flags & FUNC_FLAG_RET_REGS) != 0;
            bool callRegs = rc->second.count(callee) > 0;
            if (defRegs == callRegs || !regsReported.insert({caller, callee}).second) continue;
            std::string c = callee.size() > 1 && callee[0] == '_' ? callee.substr(1) : callee;
            std::string r = caller.size() > 1 && caller[0] == '_' ? caller.substr(1) : caller;
            convErrors_.push_back(defRegs
                ? "error: '" + r + "' calls '" + c + "', which is defined __regs (its result is in A, X, Y, Z), but '" + r +
                      "''s file declares it without __regs and passes __sret for it"
                : "error: '" + r + "' calls '" + c + "' as __regs (its file's declaration), but '" + c +
                      "' is not defined __regs: it returns its result through __sret");
        }
    }
}

// 3.3b — Verify Static Allocation Convention (SAC) constraints
// SAC functions must not be recursive (directly or indirectly) and must not be reachable from ISRs
void O45Linker::verifyStaticAllocSafety() {
    recursiveSac_.clear();
    // Collect functions using SAC (static allocation convention)
    std::set<std::string> sacFuncs;
    for (const auto& [name, attrs] : funcAttrs_) {
        if ((attrs.flags & FUNC_FLAG_STATIC_ALLOC) != 0) {
            sacFuncs.insert(name);
        }
    }

    if (sacFuncs.empty()) return;  // No SAC functions, nothing to verify

    // Find ISR functions (interrupt handlers)
    std::set<std::string> isrFuncs;
    for (const auto& [name, attrs] : funcAttrs_) {
        if ((attrs.flags & FUNC_FLAG_ISR) != 0) {
            isrFuncs.insert(name);
        }
    }

    // A function cc45 marks cc45.selfrec.<f> saves what it still needs
    // around its own direct calls (its static bytes pushed and pulled, #1013):
    // its call to itself is no recursion here. Any other way back to it is.
    std::set<std::string> selfRec;
    for (const auto& input : objects_)
        for (const auto& exp : input.obj.exports)
            if (exp.name.rfind("cc45.selfrec.", 0) == 0) selfRec.insert(exp.name.substr(13));

    // Check 1: Recursive cycle detection via simple DFS
    // For each SAC function, check if it can reach itself
    for (const auto& sacFunc : sacFuncs) {
        // BFS/DFS from sacFunc to detect if it calls itself transitively
        std::set<std::string> visited;
        std::vector<std::string> toVisit;
        bool hasRecursion = false;

        // The function is entered again while it is active when something
        // it calls by JSR reaches it, by any calls. What it only jumps to (a
        // tail call) runs after it has finished: a cycle of tail calls alone
        // (a -> b -> a, each a JMP) is a loop, not a recursion (#615)
        auto it = callGraph_.find(sacFunc);
        if (it != callGraph_.end()) {
            for (const auto& callee : it->second) {
                if (tailOnlyEdges_.count({sacFunc, callee})) continue;
                if (callee == sacFunc && selfRec.count(sacFunc)) continue;
                toVisit.push_back(callee);
            }
        }

        while (!toVisit.empty() && !hasRecursion) {
            std::string curr = toVisit.back();
            toVisit.pop_back();

            if (visited.count(curr)) continue;
            visited.insert(curr);

            if (curr == sacFunc) {
                hasRecursion = true;
                break;
            }

            auto it2 = callGraph_.find(curr);
            if (it2 != callGraph_.end()) {
                for (const auto& next : it2->second) {
                    if (!visited.count(next)) {
                        toVisit.push_back(next);
                    }
                }
            }
        }

        if (hasRecursion) {
            recursiveSac_.insert(sacFunc);
            convErrors_.push_back("error: '" + sacFunc + "' uses static allocation but is recursive "
                                  "(add #pragma cc45 recurse before function declaration to opt out)");
        }
    }

    // Check 2: ISR reachability detection
    // Build set of functions reachable from any ISR
    std::set<std::string> isrReachable;
    for (const auto& isr : isrFuncs) {
        std::set<std::string> visited;
        std::vector<std::string> toVisit;
        toVisit.push_back(isr);

        while (!toVisit.empty()) {
            std::string curr = toVisit.back();
            toVisit.pop_back();

            if (visited.count(curr)) continue;
            visited.insert(curr);
            isrReachable.insert(curr);

            auto it = callGraph_.find(curr);
            if (it != callGraph_.end()) {
                for (const auto& next : it->second) {
                    if (!visited.count(next)) {
                        toVisit.push_back(next);
                    }
                }
            }
        }
    }

    // Check if any SAC function is reachable from an ISR
    for (const auto& sacFunc : sacFuncs) {
        if (isrReachable.count(sacFunc)) {
            convErrors_.push_back("error: '" + sacFunc + "' uses static allocation but is reachable from ISR handler "
                                  "(add #pragma cc45 recurse before function declaration to opt out)");
        }
    }
}

// 3.3c — Validate SAC parameter metadata
// Phase 3: Checks that SAC parameters are properly defined and accessible
void O45Linker::validateSACParameters() {
    // Collect SAC functions and their parameter metadata
    std::map<std::string, const O45SACMetadata*> sacParamMetadata;

    for (const auto& [name, attr] : funcAttrs_) {
        if ((attr.flags & FUNC_FLAG_STATIC_ALLOC) != 0 && !attr.sacMetadata.parameters.empty()) {
            sacParamMetadata[name] = &attr.sacMetadata;
        }
    }

    if (sacParamMetadata.empty()) return;  // No SAC parameter metadata to validate

    // For each SAC function with parameter metadata
    for (const auto& [funcName, metadata] : sacParamMetadata) {
        for (const auto& param : metadata->parameters) {
            // Check if parameter symbol is defined in the symbol table
            auto symIt = globalSymbols_.find(param.symbolName);
            if (symIt == globalSymbols_.end()) {
                convErrors_.push_back("warning: SAC function '" + funcName +
                    "' references undefined parameter symbol '" + param.symbolName + "'");
            } else {
                // Verify parameter is in BSS or DATA segment
                auto segIt = symbolSegment_.find(param.symbolName);
                if (segIt != symbolSegment_.end()) {
                    uint8_t seg = segIt->second;
                    if (seg != SEG_BSS && seg != SEG_DATA) {
                        convErrors_.push_back("error: SAC parameter '" + param.symbolName +
                            "' must be in BSS or DATA segment, but is in segment " + std::to_string(seg));
                    }
                }

                // Check that offset matches symbol value
                uint32_t expectedOffset = symIt->second;
                if (expectedOffset != param.offset) {
                    if (warnStream_) {
                        *warnStream_ << "warning: SAC parameter '" << param.symbolName <<
                            "' offset mismatch: metadata says " << param.offset <<
                            " but symbol is at " << expectedOffset << std::endl;
                    }
                }
            }
        }
    }
}

// Phase 78.4: Validate immediate relocations for SMC parameters
void O45Linker::validateImmediateRelocations() {
    // Scan through all objects and their relocations for R_IMM8/R_IMM16 types
    // Validate that referenced symbols exist and are resolvable

    int immediatRelocCount = 0;
    int validationErrors = 0;

    for (int objIdx = 0; objIdx < (int)objects_.size(); objIdx++) {
        const auto& input = objects_[objIdx];

        // Check text relocations
        auto textRelocs = O45RelocDecoder::decode(input.obj.textRelocs);
        for (const auto& r : textRelocs) {
            if (r.type != R_IMM8 && r.type != R_IMM16) continue;

            immediatRelocCount++;

            // Validate symbol resolution for external immediate relocations
            if (r.segment == SEG_EXTERNAL) {
                if (r.symbolIndex >= input.obj.imports.size()) {
                    convErrors_.push_back("error: invalid symbol index in immediate relocation in " +
                                        input.filename);
                    validationErrors++;
                    continue;
                }

                const std::string& symName = input.obj.imports[r.symbolIndex].name;
                auto symIt = globalSymbols_.find(symName);

                if (symIt == globalSymbols_.end()) {
                    convErrors_.push_back("error: undefined symbol '" + symName +
                                        "' in immediate relocation in " + input.filename);
                    validationErrors++;
                }
            }
        }

        // Check data relocations (less common for immediates, but be thorough)
        auto dataRelocs = O45RelocDecoder::decode(input.obj.dataRelocs);
        for (const auto& r : dataRelocs) {
            if (r.type != R_IMM8 && r.type != R_IMM16) continue;

            immediatRelocCount++;

            if (r.segment == SEG_EXTERNAL) {
                if (r.symbolIndex >= input.obj.imports.size()) {
                    convErrors_.push_back("error: invalid symbol index in immediate relocation in " +
                                        input.filename);
                    validationErrors++;
                    continue;
                }

                const std::string& symName = input.obj.imports[r.symbolIndex].name;
                auto symIt = globalSymbols_.find(symName);

                if (symIt == globalSymbols_.end()) {
                    convErrors_.push_back("error: undefined symbol '" + symName +
                                        "' in immediate relocation in " + input.filename);
                    validationErrors++;
                }
            }
        }
    }

    // Log diagnostics if any immediate relocations were found
    if (immediatRelocCount > 0 && warnStream_) {
        ln45info() << "Phase 78: Found " << immediatRelocCount << " immediate relocations";
        if (validationErrors > 0) {
            ln45info() << " (" << validationErrors << " validation errors)";
        }
        ln45info() << std::endl;
    }
}

void O45Linker::buildCallGraph(std::map<std::string, std::set<std::string>>& graph,
                               std::set<std::string>& addrTaken, bool pointerCalls) {
    auto sacBase = [this](std::string n) {
        if (n.size() > 5 && n.compare(n.size() - 5, 5, "__sac") == 0 &&
            funcAttrs_.count(n.substr(0, n.size() - 5)))
            n.resize(n.size() - 5);
        return n;
    };

    graph = callGraph_;
    addrTaken.clear();

    for (const auto& input : objects_) {
        bool isCc45 = false;
        for (const auto& exp : input.obj.exports)
            if (exp.name == "cc45.mode_zp" || exp.name == "cc45.mode_stack") isCc45 = true;

        // text labels by offset in the object's text body
        std::map<uint32_t, std::vector<std::string>> labels;
        for (const auto& exp : input.obj.exports)
            if (exp.segmentId() == SEG_TEXT) labels[exp.offset].push_back(sacBase(exp.name));

        if (!isCc45 && labels.size() > 1) {
            for (auto it = labels.begin(); std::next(it) != labels.end(); ++it)
                for (const auto& a : it->second)
                    for (const auto& b : std::next(it)->second)
                        graph[a].insert(b);
        }

        auto owners = [&](uint32_t off) -> const std::vector<std::string>* {
            auto it = labels.upper_bound(off);
            if (it == labels.begin()) return nullptr;
            return &std::prev(it)->second;
        };

        // the function names a relocation refers to
        auto targets = [&](const O45Reloc& r, const std::vector<uint8_t>& body,
                           std::vector<std::string>& out) {
            out.clear();
            if (r.segment == SEG_EXTERNAL) {
                if (r.symbolIndex < input.obj.imports.size())
                    out.push_back(sacBase(input.obj.imports[r.symbolIndex].name));
                return;
            }
            if (r.segment != SEG_TEXT) return;
            uint32_t v;
            if (r.type == R_WORD) {
                if (r.offset + 1 >= body.size()) return;
                v = body[r.offset] | (body[r.offset + 1] << 8);
            } else if (r.type == R_HIGH) {
                if (r.offset >= body.size()) return;
                v = (body[r.offset] << 8) | r.extra;
            } else if (r.type == R_LOWX) {
                if (r.offset >= body.size()) return;
                v = (r.extra << 8) | body[r.offset];
            } else {
                return;   // R_LOW: its R_HIGH partner names the target
            }
            auto it = labels.find((v - input.obj.tbase) & 0xFFFF);
            if (it != labels.end()) out = it->second;
        };

        // A JSR/JMP into a function's body (ca45's tail deduplication: a
        // tail shared with another function) runs the calls made from there
        // on: they are calls of the jumping function too
        std::map<uint32_t, std::vector<std::string>> callsAt;   // call site -> callees
        std::vector<std::pair<uint32_t, uint32_t>> innerJumps;  // site -> target (no label there)
        std::vector<std::string> tgt;
        for (const auto& r : O45RelocDecoder::decode(input.obj.textRelocs)) {
            targets(r, input.obj.textBody, tgt);
            uint8_t op = (r.offset > 0 && r.offset - 1 < input.obj.textBody.size())
                         ? input.obj.textBody[r.offset - 1] : 0;
            bool call = r.type == R_WORD && (op == 0x20 || op == 0x4C);   // JSR / JMP
            if (tgt.empty()) {
                if (call && r.segment == SEG_TEXT && r.offset + 1 < input.obj.textBody.size())
                    innerJumps.push_back({r.offset, (uint32_t)((input.obj.textBody[r.offset] |
                        (input.obj.textBody[r.offset + 1] << 8)) - input.obj.tbase) & 0xFFFF});
                continue;
            }
            if (call) {
                callsAt[r.offset] = tgt;
                if (const auto* own = owners(r.offset))
                    for (const auto& o : *own)
                        for (const auto& t : tgt) graph[o].insert(t);
            } else {
                addrTaken.insert(tgt.begin(), tgt.end());
            }
        }
        for (const auto& [site, target] : innerJumps) {
            const auto* own = owners(site);
            if (!own) continue;
            std::set<uint32_t> seen;
            std::vector<uint32_t> todo{target};
            while (!todo.empty()) {
                uint32_t from = todo.back();
                todo.pop_back();
                if (!seen.insert(from).second) continue;
                auto next = labels.upper_bound(from);   // the end of the function jumped into
                uint32_t end = next == labels.end() ? 0x10000 : next->first;
                for (auto it = callsAt.lower_bound(from); it != callsAt.end() && it->first < end; ++it)
                    for (const auto& o : *own)
                        for (const auto& t : it->second) graph[o].insert(t);
                for (const auto& [s2, t2] : innerJumps)
                    if (s2 >= from && s2 < end) todo.push_back(t2);
            }
        }
        for (const auto& r : O45RelocDecoder::decode(input.obj.dataRelocs)) {
            targets(r, input.obj.dataBody, tgt);
            addrTaken.insert(tgt.begin(), tgt.end());
        }
    }
    // __bank(n) variables (a data overlay, never run, #69) are no functions:
    // no calls to them, none of theirs, no address of a function (#349: an
    // extern one, reached through an import, was a target of every call
    // through a pointer)
    auto dataSym = [this](const std::string& n) {
        auto o = symOvl_.find(n);
        return o != symOvl_.end() && isDataOvl(o->second);
    };
    for (auto it = addrTaken.begin(); it != addrTaken.end();) it = dataSym(*it) ? addrTaken.erase(it) : std::next(it);
    for (auto it = graph.begin(); it != graph.end();) {
        if (dataSym(it->first)) { it = graph.erase(it); continue; }
        for (auto c = it->second.begin(); c != it->second.end();) c = dataSym(*c) ? it->second.erase(c) : std::next(c);
        ++it;
    }

    // Calls through pointers: a function that makes them (cc45:
    // cc45.icall.<f>; any label of an object not made by cc45, or made by a
    // cc45 that did not mark them, cc45.icallinfo) can call every function
    // whose address is used. One that calls only through prototyped
    // pointers (cc45.isig.<f>.<sig>) calls those with the same parameter
    // slots (cc45.fsig.<g>.<sig>, or "any"), and the labels that do not say
    // theirs except those of an object with cc45.icallinfo (cc45's
    // functions all say theirs; a marked asm object vouches that its labels
    // are not called through pointers unless they say "any")
    std::set<std::string> icallers;
    std::set<std::string> vouched;
    std::map<std::string, std::set<std::string>> sigCallers;   // function -> the signatures it calls through
    std::map<std::string, std::string> funcSig;                 // function -> its signature
    auto split = [](const std::string& rest, std::string& f, std::string& sig) {
        size_t dot = rest.rfind('.');
        if (dot == std::string::npos || dot == 0) return false;
        f = rest.substr(0, dot);
        sig = rest.substr(dot + 1);
        return true;
    };
    for (const auto& input : objects_) {
        bool marked = false;
        for (const auto& exp : input.obj.exports)
            if (exp.name == "cc45.icallinfo") marked = true;
        for (const auto& exp : input.obj.exports) {
            std::string f, sig;
            if (marked && exp.segmentId() == SEG_TEXT) vouched.insert(sacBase(exp.name));
            if (marked && exp.name.rfind("cc45.icall.", 0) == 0) icallers.insert(exp.name.substr(11));
            else if (marked && exp.name.rfind("cc45.isig.", 0) == 0 && split(exp.name.substr(10), f, sig))
                sigCallers[f].insert(sig);
            else if (exp.name.rfind("cc45.fsig.", 0) == 0 && split(exp.name.substr(10), f, sig))
                funcSig[f] = sig;
            else if (!marked && exp.segmentId() == SEG_TEXT) icallers.insert(sacBase(exp.name));
        }
    }
    // (the lines of the -vv log and of the -M map, #595)
    mapPointerCalls_.clear();
    for (const auto& c : icallers) mapPointerCalls_.push_back("call graph: " + c + " calls through any pointer");
    for (const auto& [c, sigs] : sigCallers)
        for (const auto& sig : sigs) mapPointerCalls_.push_back("call graph: " + c + " calls through pointers " + sig);
    for (const auto& t : addrTaken)
        mapPointerCalls_.push_back("call graph: address of " + t + " used" +
                                   (funcSig.count(t) ? ", parameters " + funcSig[t] : std::string()));
    for (const auto& l : mapPointerCalls_) Logger::stream(LogLevel::DEBUG) << l << "\n";
    if (!pointerCalls) return;
    for (const auto& c : icallers)
        for (const auto& t : addrTaken)
            if (c != t) graph[c].insert(t);
    for (const auto& [c, sigs] : sigCallers) {
        if (icallers.count(c)) continue;
        for (const auto& t : addrTaken) {
            auto it = funcSig.find(t);
            bool may = it == funcSig.end() ? !vouched.count(t) : it->second == "any" || sigs.count(it->second);
            if (c != t && may) graph[c].insert(t);
        }
    }
}

// Base-page blocks (cc45 .zar, size cc45.zarsize.<f>): a static-allocation
// function keeps variables (pointers) in base-page bytes of its own, which
// no callee touches, so they survive calls. The blocks are placed first-fit
// in the program's base page above the register pool it uses (computeZarLo)
// up to $F1: two functions share bytes when
// neither reaches the other through calls. A function whose address is used
// (callable from anywhere) and everything it reaches share with nothing.
// When a block does not fit, it goes where it shares the fewest bytes with
// blocks of functions active together with it, and the function on the
// inside of each such pair (the callee; both when an address-taken function
// is involved) is reached through a wrapper that saves and restores its
// block around the call (generateZarWrappers): a warning, slower calls.
bool O45Linker::computeZarOverlay(std::string& errorMsg) {
    (void)errorMsg;   // (no longer an error: see generateZarWrappers)
    zarOffset_.clear();
    zarWrapped_.clear();
    zarWrapAt_.clear();
    zarUsed_ = zarTotal_ = 0;
    std::map<std::string, uint32_t> sizes;
    for (const auto& input : objects_)
        for (const auto& exp : input.obj.exports)
            if (exp.name.rfind("cc45.zarsize.", 0) == 0 && exp.offset > 0) {
                auto& sz = sizes[exp.name.substr(13)];
                sz = std::max(sz, (uint32_t)exp.offset);
            }
    zarSize_ = sizes;
    if (sizes.empty()) return true;

    std::map<std::string, std::set<std::string>> graph;
    std::set<std::string> addrTaken;
    buildCallGraph(graph, addrTaken);
    auto reachFrom = [&](const std::string& start) {
        std::set<std::string> seen;
        std::vector<std::string> todo{start};
        while (!todo.empty()) {
            std::string n = todo.back();
            todo.pop_back();
            auto it = graph.find(n);
            if (it == graph.end()) continue;
            for (const auto& c : it->second)
                if (seen.insert(c).second) todo.push_back(c);
        }
        return seen;
    };
    // (calls through pointers are edges of the graph: buildCallGraph)
    std::set<std::string> unsafe;
    std::map<std::string, std::set<std::string>> reach;
    for (const auto& [f, len] : sizes) reach[f] = reachFrom(f);
    auto conflict = [&](const std::string& a, const std::string& b) {
        return unsafe.count(a) || unsafe.count(b) || reach[a].count(b) || reach[b].count(a);
    };

    // Callers before callees (a function then lands just above the blocks of
    // the functions active when it runs, so the area needed is the heaviest
    // call path); largest first among unrelated ones and inside cycles
    std::vector<std::pair<std::string, uint32_t>> blocks = zarOrder(sizes, reach);
    const uint32_t area = zarHi_ - zarLo_ - zpVarTotal_;   // (the __zp variables are above)
    if (!zpPlanOut_.empty() || zpChoiceOn_) buildZpPlan(reach, area);
    // cc45 -fzp-plan's records (#1026): the plan each object was compiled
    // with (cc45.zpplan.<hash>) and the functions whose blocks are the plan's
    // (cc45.zpplanned.<f>). A plan fits the link it was made from; in another
    // one its blocks may not fit, and ln45 says so, naming them
    std::set<std::string> planned;
    // (an object of each plan, in the order the objects were given)
    std::vector<std::pair<std::string, std::string>> planObject;   // plan hash, an object compiled with it
    for (const auto& input : objects_)
        for (const auto& exp : input.obj.exports) {
            if (exp.name.rfind("cc45.zpplanned.", 0) == 0) planned.insert(exp.name.substr(15));
            else if (exp.name.rfind("cc45.zpplan.", 0) == 0 &&
                     std::none_of(planObject.begin(), planObject.end(),
                                  [&](const auto& p) { return p.first == exp.name.substr(12); }))
                planObject.push_back({exp.name.substr(12), input.filename});
        }
    if (planObject.size() > 1 && warnStream_) {
        *warnStream_ << "ln45: warning: objects compiled with different base-page plans (cc45 -fzp-plan):";
        int n = 0;
        for (const auto& [h, file] : planObject) *warnStream_ << (n++ ? ", " : " ") << file;
        *warnStream_ << std::endl;
    }
    std::set<std::string> planMiss;   // planned functions involved in a wrapper
    for (const auto& [f, len] : blocks) {
        std::vector<std::pair<uint32_t, uint32_t>> busy;
        for (const auto& [g, at] : zarOffset_)
            if (conflict(f, g)) busy.push_back({at - zarLo_, at - zarLo_ + sizes[g]});
        std::sort(busy.begin(), busy.end());
        uint32_t at = 0;
        for (const auto& [lo, hi] : busy) {
            if (at + len <= lo) break;
            at = std::max(at, hi);
        }
        if (at + len > area) {
            // fewest bytes shared with conflicting blocks
            uint32_t best = 0, bestShared = UINT32_MAX;
            for (uint32_t pos = 0; pos + len <= area; pos++) {
                uint32_t shared = 0;
                for (const auto& [lo, hi] : busy)
                    shared += std::max<int64_t>(0, (int64_t)std::min(hi, pos + len) - (int64_t)std::max(lo, pos));
                if (shared < bestShared) { bestShared = shared; best = pos; }
            }
            at = best;
            std::string wrapped;
            for (const auto& [g, gat] : zarOffset_) {
                uint32_t glo = gat - zarLo_, ghi = glo + sizes[g];
                if (!conflict(f, g) || ghi <= at || glo >= at + len) continue;
                bool fInside = reach[g].count(f) || unsafe.count(f) || unsafe.count(g);
                bool gInside = reach[f].count(g) || unsafe.count(f) || unsafe.count(g);
                if (fInside && zarWrapped_.insert(f).second) wrapped += (wrapped.empty() ? "" : ", ") + f;
                if (gInside && zarWrapped_.insert(g).second) wrapped += (wrapped.empty() ? "" : ", ") + g;
                if (planned.count(g)) planMiss.insert(g);
            }
            if (planned.count(f)) planMiss.insert(f);
            if (warnStream_)
                *warnStream_ << "ln45: warning: base-page storage: " << f << " needs " << len
                             << " bytes of the base page that functions active together with it use; calls to "
                             << (wrapped.empty() ? f : wrapped)
                             << " save and restore the bytes they share"
                             << (!ltoInputs_.empty() ? " (the blocks chosen at link time and the machine-code objects' need more of "
                                              "the base page than the program has)"
                                            : " (compile with cc45 -fno-zp-locals to avoid this)")
                             << std::endl;
        }
        zarOffset_[f] = zarLo_ + at;
        zarUsed_ = std::max(zarUsed_, at + len);
        zarTotal_ += len;
        {
            std::ostringstream l;
            l << "base-page block: " << f << " at $" << std::hex << (zarLo_ + at) << std::dec << " len " << len;
            mapBasePage_.push_back(l.str());
            Logger::stream(LogLevel::DEBUG) << l.str() << "\n";
        }
    }
    if (!planMiss.empty() && warnStream_) {
        *warnStream_ << "ln45: warning: the base-page plan (cc45 -fzp-plan) does not fit this link: the blocks of ";
        int n = 0;
        for (const auto& f : planMiss) {
            if (n == 4) { *warnStream_ << " (and " << planMiss.size() - 4 << " more)"; break; }
            *warnStream_ << (n++ ? ", " : "") << f;
        }
        *warnStream_ << " are the plan's and share bytes with functions active together with them; make the plan "
                        "from this link (ln45 --zp-plan-out)" << std::endl;
    }
    ln45info() << "base-page blocks: " << blocks.size() << " functions, " << zarTotal_ << " bytes in "
               << zarUsed_ << "\n";
    return true;
}

std::vector<std::pair<std::string, uint32_t>> O45Linker::zarOrder(
        const std::map<std::string, uint32_t>& sizes, std::map<std::string, std::set<std::string>>& reach) {
    std::vector<std::pair<std::string, uint32_t>> blocks;
    for (const auto& [f, len] : sizes) if (len) blocks.push_back({f, len});
    std::sort(blocks.begin(), blocks.end(), [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    // the blocks that must come first: their functions reach it (and it does
    // not reach them)
    std::map<std::string, std::vector<std::string>> before;
    for (const auto& b : blocks)
        for (const auto& o : blocks)
            if (o.first != b.first && reach[o.first].count(b.first) && !reach[b.first].count(o.first))
                before[b.first].push_back(o.first);
    std::vector<std::pair<std::string, uint32_t>> ordered;
    std::set<std::string> done;
    while (ordered.size() < blocks.size()) {
        bool progress = false;
        for (const auto& b : blocks) {
            if (done.count(b.first)) continue;
            bool ready = true;   // every block function that reaches it is placed
            for (const auto& o : before[b.first])
                if (!done.count(o)) { ready = false; break; }
            if (!ready) continue;
            ordered.push_back(b);
            done.insert(b.first);
            progress = true;
        }
        if (!progress)   // (a cycle through calls via pointers: take the next as it comes)
            for (const auto& b : blocks)
                if (!done.count(b.first)) { ordered.push_back(b); done.insert(b.first); break; }
    }
    return ordered;
}

// --zp-plan-out=FILE (#304): which variables go into the base-page blocks,
// chosen for the whole program -- cc45 chose them one function at a time
// (pointers first, then by use, 16 bytes at most), so the blocks of deep call
// chains overflowed the area into wrappers while bytes elsewhere stayed
// unused. The candidates are cc45's records (cc45.zc.<storage symbol>: size,
// pointer, uses, loads/stores through it), each worth its uses times its
// size (an absolute access takes a byte more per byte) plus, for a pointer,
// 10 bytes per load or store through it (the copy to __zp_scratch it saves).
// Greedy by value per byte: a variable joins its function's block when every
// block still fits in the area where computeZarOverlay places them (no
// wrapper). Library functions keep their blocks (they are not recompiled).
// The file lists every planned function with its variables, for cc45
// -fzp-plan: two builds converge; a stale plan only costs bytes (blocks that
// do not fit are still wrapped).
void O45Linker::buildZpPlan(std::map<std::string, std::set<std::string>>& reach, uint32_t area) {
    struct Cand { std::string fn, sym; uint32_t size, value; };
    std::vector<Cand> cands;
    std::set<std::string> planned;
    std::map<std::string, uint32_t> fixedSizes;
    for (const auto& input : objects_) {
        // (the candidates: under link-time code generation those of the
        // objects it generates again, else every object but the library's)
        bool library = zpChoiceOn_ ? !ltoInputs_.count(input.filename)
                                   : input.filename.find(".lib(") != std::string::npos;
        // (an object link-time code generation makes: the candidates in its IR, #1052)
        auto fromIr = zpChoiceOn_ ? zpCandidates_.find(input.filename) : zpCandidates_.end();
        if (!library && fromIr != zpCandidates_.end()) {
            for (const auto& c : fromIr->second) {
                planned.insert(c.fn);
                if (!c.size) continue;
                uint32_t value = c.uses * c.size + (c.ptr ? 10 * c.derefs : 0);
                if (value) cands.push_back({c.fn, c.sym, c.size, value});
            }
            continue;
        }
        for (const auto& exp : input.obj.exports) {
            if (exp.name.rfind("cc45.zc.", 0) == 0) {
                std::string sym = exp.name.substr(8);
                size_t at = std::max(sym.rfind("__local_") == std::string::npos ? 0 : sym.rfind("__local_"),
                                     sym.rfind("__param_") == std::string::npos ? 0 : sym.rfind("__param_"));
                if (!at) continue;
                std::string fn = sym.substr(0, at);
                if (library) continue;
                uint32_t rec = exp.offset, size = rec & 0x0F, uses = (rec >> 8) & 0xFFF, derefs = (rec >> 20) & 0xFFF;
                bool ptr = rec & 0x10;
                planned.insert(fn);
                if (!size) continue;
                uint32_t value = uses * size + (ptr ? 10 * derefs : 0);
                if (value) cands.push_back({fn, sym, size, value});
            }
        }
    }
    // (only functions that are linked: reach knows them)
    for (const auto& [f, len] : zarSize_)
        if (!planned.count(f)) fixedSizes[f] = len;
    std::map<std::string, std::set<std::string>> graph;
    std::set<std::string> addrTaken;
    buildCallGraph(graph, addrTaken);
    for (const auto& f : planned)
        if (!reach.count(f)) {
            std::set<std::string> seen;   // (a function no block had: its reach)
            std::vector<std::string> todo{f};
            while (!todo.empty()) {
                std::string n = todo.back();
                todo.pop_back();
                auto it = graph.find(n);
                if (it == graph.end()) continue;
                for (const auto& c : it->second)
                    if (seen.insert(c).second) todo.push_back(c);
            }
            reach[f] = seen;
        }
    std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
        uint64_t l = (uint64_t)a.value * b.size, r = (uint64_t)b.value * a.size;
        return l != r ? l > r : a.value > b.value;
    });
    // Whether the blocks fit the area: zarOrder's order, then each block
    // first-fit above the blocks of the functions active together with it
    // (computeZarOverlay's placement). On indices and a reach matrix, since
    // it runs for every candidate (#1110: astrocrash's 3.6 s); the same
    // order and places as zarOrder on the names
    std::vector<std::string> names;   // (every function that can have a block, by name)
    {
        std::set<std::string> all;
        for (const auto& [f, len] : fixedSizes) all.insert(f);
        for (const auto& c : cands) all.insert(c.fn);
        names.assign(all.begin(), all.end());
    }
    const size_t nf = names.size();
    std::map<std::string, size_t> index;
    for (size_t i = 0; i < nf; i++) index[names[i]] = i;
    // R[i * nf + j]: i reaches j (reach[...] as zarOrder reads it)
    std::vector<char> R(nf * nf, 0);
    for (size_t i = 0; i < nf; i++) {
        const auto& r = reach[names[i]];
        for (size_t j = 0; j < nf; j++) R[i * nf + j] = r.count(names[j]) ? 1 : 0;
    }
    std::vector<uint32_t> len(nf, 0);
    std::vector<size_t> blocks, ordered;
    std::vector<char> done(nf);
    std::vector<uint32_t> at(nf);
    std::vector<std::pair<uint32_t, uint32_t>> busy;
    auto fitsIdx = [&]() {
        // zarOrder: the blocks by size (largest first), then name; a block
        // after every block function that reaches it (and that it does not reach)
        blocks.clear();
        for (size_t i = 0; i < nf; i++) if (len[i]) blocks.push_back(i);
        std::sort(blocks.begin(), blocks.end(), [&](size_t a, size_t b) {
            return len[a] != len[b] ? len[a] > len[b] : a < b;
        });
        ordered.clear();
        std::fill(done.begin(), done.end(), 0);
        while (ordered.size() < blocks.size()) {
            bool progress = false;
            for (size_t b : blocks) {
                if (done[b]) continue;
                bool ready = true;
                for (size_t o : blocks)
                    if (o != b && !done[o] && R[o * nf + b] && !R[b * nf + o]) { ready = false; break; }
                if (!ready) continue;
                ordered.push_back(b);
                done[b] = 1;
                progress = true;
            }
            if (!progress)
                for (size_t b : blocks)
                    if (!done[b]) { ordered.push_back(b); done[b] = 1; break; }
        }
        std::vector<size_t> placed;
        for (size_t f : ordered) {
            busy.clear();
            for (size_t g : placed)
                if (R[f * nf + g] || R[g * nf + f]) busy.push_back({at[g], at[g] + len[g]});
            std::sort(busy.begin(), busy.end());
            uint32_t pos = 0;
            for (const auto& [lo, hi] : busy) {
                if (pos + len[f] <= lo) break;
                pos = std::max(pos, hi);
            }
            if (pos + len[f] > area) return false;
            at[f] = pos;
            placed.push_back(f);
        }
        return true;
    };
    std::map<std::string, uint32_t> sizes = fixedSizes;
    std::map<std::string, std::vector<std::string>> chosen;
    uint64_t total = 0, bytes = 0;
    // (a block is assembled at $80 up: at most $80-$F1, less the file's __zp
    // variables, which cc45 then keeps out of it)
    const uint32_t blockMax = 0xF2 - 0x80;
    for (const auto& [f, l] : fixedSizes) len[index.at(f)] = l;
    for (const auto& c : cands) {
        if (sizes[c.fn] + c.size > blockMax) continue;
        sizes[c.fn] += c.size;
        len[index.at(c.fn)] += c.size;
        if (!fitsIdx()) { sizes[c.fn] -= c.size; len[index.at(c.fn)] -= c.size; continue; }
        chosen[c.fn].push_back(c.sym);
        total += c.value;
        bytes += c.size;
    }
    zpPlan_.clear();
    zpPlanValue_.clear();
    for (const auto& c : cands) zpPlanValue_[c.sym] = c.value;
    zpPlanArea_ = area;
    for (const auto& f : planned) {
        auto& vars = zpPlan_[f];
        for (const auto& v : chosen[f]) vars.insert(v);
    }
    if (zpChoiceOn_)
        ln45info() << "base-page blocks chosen at link time: " << planned.size() << " functions, " << bytes
                   << " bytes of " << area << " (about " << total << " bytes of code)\n";
    if (zpPlanOut_.empty()) return;
    std::ofstream out(zpPlanOut_);
    if (!out) {
        if (warnStream_) *warnStream_ << "ln45: warning: cannot write the base-page plan '" << zpPlanOut_ << "'" << std::endl;
        return;
    }
    out << "# base-page block plan (ln45 --zp-plan-out): cc45 -fzp-plan=" << zpPlanOut_ << "\n";
    out << "# " << bytes << " bytes of " << area << " chosen, worth about " << total << " bytes of code\n";
    for (const auto& f : planned) {
        out << "fn " << f;
        for (const auto& v : chosen[f]) out << " " << v;
        out << "\n";
    }
    ln45info() << "base-page plan: " << planned.size() << " functions, " << bytes << " bytes chosen (about "
               << total << " bytes of code), written to " << zpPlanOut_ << "\n";
}

// The bottom of the area: the end of the register pool the program's
// objects name (ca45's cc45.bptop; an object without it, from an older
// ca45, counts as naming all of $30-$7F)
void O45Linker::computeZarLo() {
    zarLo_ = std::max<uint32_t>(0x30, zarLoFloor_);
    for (const auto& input : objects_) {
        uint32_t top = poolEndMax_;
        for (const auto& exp : input.obj.exports)
            if (exp.name == "cc45.bptop") { top = std::min<uint32_t>(std::max<uint32_t>(exp.offset, 0x30), poolEndMax_); break; }
        zarLo_ = std::max(zarLo_, top);
    }
    // .bpreserve (#1075): bytes an object keeps at fixed addresses. The area
    // ends below the lowest range in it (blocks, __zp variables and zp
    // segments stay under it); a range over the register pool the program
    // uses, the parameters and scratch below it or the temps from $F2 is an
    // error (those are the compiled code's own)
    zarHi_ = zarHiMax_;
    bpReserveError_.clear();
    for (const auto& input : objects_)
        for (const auto& exp : input.obj.exports) {
            if (exp.name.rfind("cc45.bpreserve.", 0) != 0) continue;
            uint32_t lo = (uint32_t)std::stoul(exp.name.substr(15), nullptr, 16), end = exp.offset;
            if (lo < zarLo_ || end > zarHiMax_) {
                char m[400];
                snprintf(m, sizeof(m), "%s: .bpreserve $%02X-$%02X is outside the base-page area the program leaves free "
                         "($%02X-$%02X: below it the register pool, parameters and scratch, from $F2 the temps)",
                         input.filename.c_str(), lo, end - 1, zarLo_, zarHiMax_ - 1);
                if (bpReserveError_.empty()) bpReserveError_ = m;
                continue;
            }
            zarHi_ = std::min(zarHi_, lo);
        }
    ln45info() << "base-page area: $" << std::hex << zarLo_ << "-$" << (zarHi_ - 1) << std::dec << "\n";
}

// __zp variables (cc45 cc45.zpvar.<sym> = size, one definition each): at
// the top of the area in name order; the base-page blocks share what is left
bool O45Linker::placeZpVars(std::string& errorMsg) {
    computeZarLo();
    if (!bpReserveError_.empty()) {
        errorMsg = bpReserveError_;
        return false;
    }
    zpVarAddr_.clear();
    zpVarSize_.clear();
    zpVarTotal_ = 0;
    zpSegAt_ = -1;
    std::map<std::string, std::string> definedIn;
    for (const auto& input : objects_)
        for (const auto& exp : input.obj.exports) {
            if (exp.name.rfind("cc45.zpvar.", 0) != 0) continue;
            std::string sym = exp.name.substr(11);
            if (definedIn.count(sym)) {
                errorMsg = "__zp variable '" + sym + "' is defined in " + definedIn[sym] + " and " + input.filename;
                return false;
            }
            definedIn[sym] = input.filename;
            zpVarSize_[sym] = exp.offset;
            zpVarTotal_ += exp.offset;
        }
    // The objects' "zp" segments (ca45 .segment "zp"): in the program's base
    // page too, below the variables, when there is one (crt0's __zp_page)
    // and no -z address for them
    uint32_t zpSeg = 0;
    if (mergedZpLen_ > 0 && !zpBaseSet_) {
        bool page = false;
        for (const auto& input : objects_)
            for (const auto& imp : input.obj.imports)
                if (imp.name == "__zp_page") page = true;
        if (page) zpSeg = mergedZpLen_;
    }
    if (zpVarTotal_ + zpSeg == 0) return true;
    if (zpVarTotal_ + zpSeg > zarHi_ - zarLo_) {
        char range[16];
        snprintf(range, sizeof(range), "$%02X-$%02X", zarLo_, zarHi_ - 1);
        errorMsg = std::string(zpSeg ? "__zp variables and zp segments" : "__zp variables") + " need " + std::to_string(zpVarTotal_ + zpSeg) +
                   " bytes; the program's base page has " + std::to_string(zarHi_ - zarLo_) + " (" + range + ")";
        return false;
    }
    if (zpSeg) {
        zpSegAt_ = zarHi_ - zpVarTotal_ - zpSeg;
        ln45info() << "zp segments: " << zpSeg << " bytes at $" << std::hex << zpSegAt_ << std::dec << "\n";
    }
    if (zpVarTotal_ == 0) { zpVarTotal_ = zpSeg; return true; }
    if (zpVarTotal_ > zarHi_ - zarLo_) {
        char range[16];
        snprintf(range, sizeof(range), "$%02X-$%02X", zarLo_, zarHi_ - 1);
        errorMsg = "__zp variables need " + std::to_string(zpVarTotal_) + " bytes; the program's base page has " +
                   std::to_string(zarHi_ - zarLo_) + " (" + range + ")";
        return false;
    }
    uint32_t at = zarHi_ - zpVarTotal_;
    for (const auto& [sym, size] : zpVarSize_) {
        zpVarAddr_[sym] = at;
        {
            std::ostringstream l;
            l << "__zp variable: " << sym << " at $" << std::hex << at << std::dec << " len " << size;
            mapBasePage_.push_back(l.str());
            Logger::stream(LogLevel::DEBUG) << l.str() << "\n";
        }
        at += size;
    }
    ln45info() << "__zp variables: " << zpVarAddr_.size() << ", " << zpVarTotal_ << " bytes\n";
    zpVarTotal_ += zpSeg;   // (the base-page blocks share what is below both)
    return true;
}

// An __interrupt handler runs with its own base page (__zp_page_isr): a
// base-page operand of a __zp variable (R_LOWX against it) in code a handler
// reaches would use that page's byte. Absolute references are fine.
void O45Linker::checkZpVarsInIsr() {
    if (cpu6502_) return;   // (the C64: a handler uses the program's base page, #1419)
    if (zpVarAddr_.empty() && zpSegAt_ < 0) return;
    std::set<std::string> isrFuncs;
    for (const auto& [name, attrs] : funcAttrs_)
        if (attrs.flags & FUNC_FLAG_ISR) isrFuncs.insert(name);
    if (isrFuncs.empty()) return;
    std::map<std::string, std::string> reachedBy;   // function -> a handler reaching it
    for (const auto& isr : isrFuncs) {
        std::vector<std::string> todo{isr};
        while (!todo.empty()) {
            std::string f = todo.back();
            todo.pop_back();
            if (!reachedBy.emplace(f, isr).second) continue;
            auto it = callGraph_.find(f);
            if (it != callGraph_.end()) for (const auto& c : it->second) todo.push_back(c);
        }
    }
    std::set<std::string> reported;
    for (const auto& input : objects_) {
        std::vector<std::pair<uint32_t, std::string>> funcs;   // text offset, function
        for (const auto& exp : input.obj.exports)
            if (exp.segmentId() == SEG_TEXT && exp.name.find("__lbl_") == std::string::npos)
                funcs.push_back({exp.offset, exp.name});
        std::sort(funcs.begin(), funcs.end());
        for (const auto& r : O45RelocDecoder::decode(input.obj.textRelocs)) {
            if (r.type != R_LOWX) continue;
            std::string var;
            if (r.segment == SEG_ZP && zpSegAt_ >= 0) var = "zp segment";   // (ca45 .segment "zp")
            else if (r.segment == SEG_EXTERNAL && r.symbolIndex < input.obj.imports.size() &&
                     zpVarAddr_.count(input.obj.imports[r.symbolIndex].name))
                var = input.obj.imports[r.symbolIndex].name;
            else continue;
            std::string f;
            for (const auto& [off, name] : funcs) if (off <= r.offset) f = name;
            if (f.size() > 5 && f.compare(f.size() - 5, 5, "__sac") == 0) f.resize(f.size() - 5);
            auto it = reachedBy.find(f);
            if (it == reachedBy.end() || !reported.insert(f + " " + var).second) continue;
            convErrors_.push_back("error: '" + f + "' uses " + (var == "zp segment" ? std::string("its object's zp segment")
                                  : "the __zp variable '" + var + "'") + " and is reachable from "
                                  "interrupt handler '" + it->second + "', which runs on its own base page "
                                  "(share data with interrupt handlers in plain globals)");
        }
    }
}

// __section variables (cc45 __section("NAME"), Issue #70). A section's
// address: its objects' cc45.section.NAME (one value), or --section
// NAME=ADDR; each object's part (cc45.sectsize.NAME bytes) follows the
// previous object's, its variables at cc45.sectvar.NAME.<sym> in it
bool O45Linker::placeSections(std::string& errorMsg) {
    sections_.clear();
    sectVars_.clear();
    auto hex = [](uint32_t v) { char b[12]; snprintf(b, sizeof b, "$%04X", (unsigned)v); return std::string(b); };
    const std::string SECT = "cc45.section.", SIZE = "cc45.sectsize.", VAR = "cc45.sectvar.";
    std::map<std::string, bool> addressed;
    for (size_t k = 0; k < sectCodeNames_.size(); k++) sections_[sectCodeNames_[k]].code = (uint32_t)sectCode_[k].size();
    for (const auto& input : objects_)
        for (const auto& exp : input.obj.exports) {
            if (exp.name.rfind(SIZE, 0) == 0) sections_[exp.name.substr(SIZE.size())];
            if (exp.name.rfind(SECT, 0) != 0) continue;
            std::string n = exp.name.substr(SECT.size());
            auto& sec = sections_[n];
            if (!addressed[n]) {
                sec.addr = exp.offset;
                sec.from = input.filename;
                addressed[n] = true;
            } else if (sec.addr != exp.offset && !sectionAddrOpt_.count(n)) {
                errorMsg = "section " + n + " is at " + hex(sec.addr) + " in " + sec.from + " and at " + hex(exp.offset) +
                           " in " + input.filename;
                return false;
            }
        }
    for (auto& [n, sec] : sections_) {
        auto o = sectionAddrOpt_.find(n);
        if (o != sectionAddrOpt_.end()) { sec.addr = o->second; sec.from = "--section"; }
        else if (!addressed[n]) {
            errorMsg = "section " + n + " has no address: #pragma section(\"" + n +
                       "\", address) in one of its files, or ln45 --section " + n + "=address";
            return false;
        }
        sec.size = sec.code;   // (its functions' code first)
    }
    for (const auto& input : objects_) {
        std::map<std::string, uint32_t> part;                                         // section -> its bytes here
        std::map<std::string, std::vector<std::pair<uint32_t, std::string>>> vars;    // section -> (offset, symbol)
        for (const auto& exp : input.obj.exports) {
            if (exp.name.rfind(SIZE, 0) == 0) part[exp.name.substr(SIZE.size())] = exp.offset;
            if (exp.name.rfind(VAR, 0) != 0) continue;
            std::string rest = exp.name.substr(VAR.size());
            size_t dot = rest.find('.');
            if (dot == std::string::npos) continue;
            vars[rest.substr(0, dot)].push_back({exp.offset, rest.substr(dot + 1)});
        }
        for (const auto& [n, len] : part) {
            auto& sec = sections_[n];
            auto& vs = vars[n];
            std::sort(vs.begin(), vs.end());
            for (size_t k = 0; k < vs.size(); k++) {
                const std::string& sym = vs[k].second;
                auto prev = sectVars_.find(sym);
                if (prev != sectVars_.end()) {
                    errorMsg = "section variable '" + sym + "' is defined in " + prev->second.object + " and " + input.filename;
                    return false;
                }
                uint32_t end = k + 1 < vs.size() ? vs[k + 1].first : len;
                sectVars_[sym] = {sec.addr + sec.size + vs[k].first, end - vs[k].first, n, input.filename};
            }
            sec.size += len;
        }
    }
    std::vector<std::pair<uint32_t, std::string>> order;
    for (const auto& [n, sec] : sections_) {
        if (sec.addr + sec.size > 0x10000) {
            errorMsg = "section " + n + " (" + std::to_string(sec.size) + " bytes at " + hex(sec.addr) +
                       ") goes past $FFFF (its variables are reached with 16-bit addresses)";
            return false;
        }
        if (sec.size) order.push_back({sec.addr, n});
        ln45info() << "section " << n << ": " << sec.size << " bytes at " << hex(sec.addr) << "\n";
    }
    std::sort(order.begin(), order.end());
    for (size_t k = 1; k < order.size(); k++) {
        const auto& a = sections_[order[k - 1].second];
        if (a.addr + a.size > order[k].first) {
            errorMsg = "sections " + order[k - 1].second + " (" + hex(a.addr) + "-" + hex(a.addr + a.size - 1) + ") and " +
                       order[k].second + " (at " + hex(order[k].first) + ") overlap";
            return false;
        }
    }
    return true;
}

// The sections, once the program is laid out: not in the program (its text,
// data, BSS and base page), the CPU stack's share or the code overlays'
// region; in malloc's heap a warning
bool O45Linker::checkSections(std::string& errorMsg) {
    if (sections_.empty()) return true;
    auto hex = [](uint32_t v) { char b[12]; snprintf(b, sizeof b, "$%04X", (unsigned)v); return std::string(b); };
    uint32_t start = std::min(textBase_, dataBase_);
    uint32_t end = std::max({textBase_ + (uint32_t)mergedText_.size(), dataBase_ + (uint32_t)mergedData_.size(),
                             bssBase_ + mergedBssLen_});
    auto zp = globalSymbols_.find("__zp_page");
    if (zp != globalSymbols_.end()) end = std::max(end, zp->second + 0x100);
    auto st = globalSymbols_.find("__stack_top");
    uint32_t top = st != globalSymbols_.end() ? st->second : 0;
    auto ss = globalSymbols_.find("__stack_size");
    uint32_t size = ss != globalSymbols_.end() ? ss->second : stackSize_;
    uint32_t stackLow = top ? (top + 1 > size ? top + 1 - size : 0) : 0;
    for (const auto& [n, sec] : sections_) {
        if (!sec.size) continue;
        uint32_t a = sec.addr, b = sec.addr + sec.size;
        std::string what = "section " + n + " (" + hex(a) + "-" + hex(b - 1) + ")";
        if (a < end && b > start) {
            errorMsg = what + " overlaps the program (" + hex(start) + "-" + hex(end - 1) + ")";
            return false;
        }
        if (top && a <= top && b > stackLow) {
            errorMsg = what + " overlaps the CPU stack's share (" + hex(stackLow) + "-" + hex(top) +
                       "; --stack-size, cc45 -fstack-size)";
            return false;
        }
        if (!ovlNames_.empty() && !ovlRegionProbe_ && a < ovlBase_ + ovlSize_ && b > ovlBase_) {
            errorMsg = what + " overlaps the code overlays' region (" + hex(ovlBase_) + "-" + hex(ovlBase_ + ovlSize_ - 1) + ")";
            return false;
        }
        uint32_t heapEnd = top ? stackLow : 0xC000;
        if (globalSymbols_.count("__heap_ptr") && a < heapEnd && b > end)
            *warnStream_ << "ln45: warning: " << what << " is in malloc's heap (" << hex(end) << "-" << hex(heapEnd - 1)
                         << "): set __heap_start / __heap_end to keep the heap off it" << std::endl;
    }
    return true;
}

// __zp_init: the initial values of __zp variables (cc45.zpinit.<sym>, in
// data) copied into the base page, one loop per variable:
//   LDX #n-1 / LDA src,X / STA dst,X / DEX / BPL (n <= 106) ... RTS
// The addresses are written by patchZpInit, once data and BSS are final.
void O45Linker::generateZpInit() {
    zpInitAt_ = 0;
    zpInitPatches_.clear();
    std::vector<std::string> inits, sectInits;
    for (const auto& [sym, size] : zpVarSize_)
        if (size > 0 && globalSymbols_.count("cc45.zpinit." + sym)) inits.push_back(sym);
    for (const auto& [sym, v] : sectVars_)
        if (v.size > 0 && globalSymbols_.count("cc45.sectinit." + sym)) sectInits.push_back(sym);
    // (a section's code: copied as an initial value from its copy in the text)
    for (size_t k = 0; k < sectCode_.size(); k++)
        if (!sectCode_[k].empty()) sectInits.push_back("<code>" + std::to_string(k));
    if (inits.empty() && sectInits.empty()) return;
    auto& t = mergedText_;
    zpInitAt_ = textBase_ + (uint32_t)t.size();
    for (const auto& sym : inits) {
        t.push_back(0xA2); t.push_back((uint8_t)(zpVarSize_[sym] - 1));   // LDX #n-1
        t.push_back(0xBD); zpInitPatches_.push_back({(uint32_t)t.size(), "cc45.zpinit." + sym});
        t.push_back(0); t.push_back(0);                                   // LDA src,X
        t.push_back(0x9D); zpInitPatches_.push_back({(uint32_t)t.size(), sym});
        t.push_back(0); t.push_back(0);                                   // STA dst,X
        t.push_back(0xCA);                                                // DEX
        t.push_back(0x10); t.push_back(0xF7);                             // BPL (to the LDA)
    }
    if (cpu6502_ && !sectInits.empty()) {
        generateSectInit6502(sectInits);
        return;
    }
    // section variables' initial values: a DMA copy job each (as crt0's
    // BSS fill: the list's bank, high byte, then its low byte starts it)
    std::vector<uint32_t> jobRefs;   // text offsets of each job's LDA #< / LDA #> operands
    for (size_t k = 0; k < sectInits.size(); k++) {
        t.push_back(0x08); t.push_back(0x78);                             // PHP / SEI
        t.push_back(0xA9); t.push_back(0x00);                             // LDA #0
        t.push_back(0x8D); t.push_back(0x02); t.push_back(0xD7);          // STA $D702
        t.push_back(0xA9); jobRefs.push_back((uint32_t)t.size()); t.push_back(0);   // LDA #>job
        t.push_back(0x8D); t.push_back(0x01); t.push_back(0xD7);          // STA $D701
        t.push_back(0xA9); jobRefs.push_back((uint32_t)t.size()); t.push_back(0);   // LDA #<job
        t.push_back(0x8D); t.push_back(0x00); t.push_back(0xD7);          // STA $D700
        t.push_back(0x28);                                                // PLP
    }
    t.push_back(0x60);                                                    // RTS
    for (size_t k = 0; k < sectInits.size(); k++) {
        uint32_t size, dest, src = 0;
        if (sectInits[k].rfind("<code>", 0) == 0) {
            size_t c = std::stoul(sectInits[k].substr(6));
            size = (uint32_t)sectCode_[c].size();
            dest = sections_[sectCodeNames_[c]].addr;
            src = textBase_ + sectCodeImage_[c];
        } else {
            const auto& v = sectVars_[sectInits[k]];
            size = v.size;
            dest = v.addr;
        }
        uint32_t job = textBase_ + (uint32_t)t.size();
        t[jobRefs[2 * k]] = (job >> 8) & 0xFF;
        t[jobRefs[2 * k + 1]] = job & 0xFF;
        t.push_back(0x00);                                                // copy
        t.push_back(size & 0xFF); t.push_back((size >> 8) & 0xFF);       // count
        if (!src) zpInitPatches_.push_back({(uint32_t)t.size(), "cc45.sectinit." + sectInits[k]});
        t.push_back(src & 0xFF); t.push_back((src >> 8) & 0xFF); t.push_back(0);     // source, bank 0
        t.push_back(dest & 0xFF); t.push_back((dest >> 8) & 0xFF); t.push_back(0);   // destination, bank 0
        t.push_back(0); t.push_back(0); t.push_back(0);                   // command high, modulo
    }
    Logger::stream(LogLevel::DEBUG) << "__zp_init at $" << std::hex << zpInitAt_ << std::dec << "\n";
}

// The 6502's section initial values (--target=c64, #1421: no DMA): each
// section's setup writes its source, destination and count into one copy
// loop after the RTS, then calls it. The loop's addresses are set again on
// each run (the C64's RUN a second time copies again); the source of a
// variable's initial value is a word after the loop, patched as the DMA
// jobs' is.
void O45Linker::generateSectInit6502(const std::vector<std::string>& sectInits) {
    auto& t = mergedText_;
    auto absAt = [&](size_t off) { return textBase_ + (uint32_t)off; };
    auto emitAbs = [&](uint8_t op, uint32_t a) {
        t.push_back(op); t.push_back(a & 0xFF); t.push_back((a >> 8) & 0xFF);
    };
    struct Fix { size_t off; int what; size_t k; };   // what: 0 the loop (+ k), 1 CLO, 2 CHI, 3 / 4 source word k (+ 1)
    std::vector<Fix> fixes;
    auto emitRef = [&](uint8_t op, int what, size_t k) {
        t.push_back(op); fixes.push_back({t.size(), what, k}); t.push_back(0); t.push_back(0);
    };
    std::vector<uint32_t> dests, sizes, srcs;
    for (const auto& name : sectInits) {
        uint32_t size, dest, src = 0;
        if (name.rfind("<code>", 0) == 0) {
            size_t c = std::stoul(name.substr(6));
            size = (uint32_t)sectCode_[c].size();
            dest = sections_[sectCodeNames_[c]].addr;
            src = textBase_ + sectCodeImage_[c];
        } else {
            const auto& v = sectVars_[name];
            size = v.size;
            dest = v.addr;
        }
        dests.push_back(dest); sizes.push_back(size); srcs.push_back(src);
    }
    for (size_t k = 0; k < sectInits.size(); k++) {
        emitRef(0xAD, 3, k);                    // LDA src word
        emitRef(0x8D, 0, 1);                    // STA loop's LDA operand
        emitRef(0xAD, 4, k);                    // LDA src word + 1
        emitRef(0x8D, 0, 2);
        t.push_back(0xA9); t.push_back(dests[k] & 0xFF);          // LDA #<dest
        emitRef(0x8D, 0, 4);
        t.push_back(0xA9); t.push_back((dests[k] >> 8) & 0xFF);   // LDA #>dest
        emitRef(0x8D, 0, 5);
        t.push_back(0xA9); t.push_back(sizes[k] & 0xFF);          // LDA #<size
        emitRef(0x8D, 1, 0);
        t.push_back(0xA9); t.push_back((sizes[k] >> 8) & 0xFF);   // LDA #>size
        emitRef(0x8D, 2, 0);
        emitRef(0x20, 0, 0);                    // JSR the loop
    }
    t.push_back(0x60);                          // RTS
    size_t loop = t.size();
    t.push_back(0xA0); t.push_back(0x00);       // LDY #0
    size_t l = t.size();
    emitAbs(0xB9, 0);                           // L: LDA src,Y
    emitAbs(0x99, 0);                           //    STA dest,Y
    t.push_back(0xC8);                          //    INY
    t.push_back(0xD0); t.push_back(0x06);       //    BNE N
    emitAbs(0xEE, absAt(l + 2));                //    INC L+2
    emitAbs(0xEE, absAt(l + 5));                //    INC L+5
    size_t cloRef = t.size() + 1;
    emitAbs(0xAD, 0);                           // N: LDA CLO
    t.push_back(0xD0); t.push_back(0x03);       //    BNE M
    size_t chiRef1 = t.size() + 1;
    emitAbs(0xCE, 0);                           //    DEC CHI
    size_t cloRef2 = t.size() + 1;
    emitAbs(0xCE, 0);                           // M: DEC CLO
    size_t cloRef3 = t.size() + 1;
    emitAbs(0xAD, 0);                           //    LDA CLO
    size_t chiRef2 = t.size() + 1;
    emitAbs(0x0D, 0);                           //    ORA CHI
    t.push_back(0xD0);                          //    BNE L
    t.push_back((uint8_t)(int8_t)((int)l - (int)(t.size() + 1)));
    t.push_back(0x60);                          //    RTS
    size_t clo = t.size(); t.push_back(0);
    size_t chi = t.size(); t.push_back(0);
    std::vector<size_t> words;
    for (size_t k = 0; k < sectInits.size(); k++) {
        words.push_back(t.size());
        if (!srcs[k]) zpInitPatches_.push_back({(uint32_t)t.size(), "cc45.sectinit." + sectInits[k]});
        t.push_back(srcs[k] & 0xFF); t.push_back((srcs[k] >> 8) & 0xFF);
    }
    auto put = [&](size_t off, uint32_t a) { t[off] = a & 0xFF; t[off + 1] = (a >> 8) & 0xFF; };
    for (size_t r : {cloRef, cloRef2, cloRef3}) put(r, absAt(clo));
    for (size_t r : {chiRef1, chiRef2}) put(r, absAt(chi));
    for (const auto& f : fixes) {
        uint32_t a = 0;
        if (f.what == 0) a = f.k == 0 ? absAt(loop) : absAt(l + f.k);
        else if (f.what == 1) a = absAt(clo);
        else if (f.what == 2) a = absAt(chi);
        else if (f.what == 3) a = absAt(words[f.k]);
        else a = absAt(words[f.k] + 1);
        put(f.off, a);
    }
    Logger::stream(LogLevel::DEBUG) << "__zp_init at $" << std::hex << zpInitAt_ << std::dec << " (6502 section copies)\n";
}

void O45Linker::patchZpInit() {
    if (!zpInitAt_) return;
    globalSymbols_["__zp_init"] = zpInitAt_;   // (replaces crt0's weak RTS)
    symbolSource_["__zp_init"] = "<linker>";
    symbolWeak_["__zp_init"] = false;
    for (const auto& [off, sym] : zpInitPatches_) {
        uint32_t v = globalSymbols_.count(sym) ? globalSymbols_[sym] : 0;
        mergedText_[off] = v & 0xFF;
        mergedText_[off + 1] = (v >> 8) & 0xFF;
    }
}

// The wrapper of a function whose base-page block is shared with a function
// active together with it: save the block's bytes, take the caller's return
// address off the stack (stack-convention arguments are then where the
// function expects them), call it, keep A/X/Y/Z (the result), put the
// return address back, restore the bytes. One per entry (<f>, <f>__sac),
// with its save area after its code; a SAC function is not reentrant.
// applyRelocations sends every reference to the entry (calls, addresses
// in code and data) to the wrapper.
void O45Linker::generateZarWrappers() {
    zarWrapAt_.clear();
    for (const auto& f : zarWrapped_) {
        uint32_t base = zarOffset_[f], len = zarSize_[f];
        for (const std::string& entry : {f, f + "__sac"}) {
            auto it = globalSymbols_.find(entry);
            if (it == globalSymbols_.end()) continue;
            uint32_t wrap = textBase_ + (uint32_t)mergedText_.size();
            // (a function of a code overlay: reached through its stub when it
            // has one, its address in the region from inside the overlay)
            int fOvl = symOvl_.count(entry) ? symOvl_[entry] : 0;
            bool stubbed = ovlStubs_.count(entry) > 0;
            // code size: 5L (save) + 8 + 3 + 12 + 8 + 5L (restore) + 12 + 1
            // (--target=c64: Z is the byte $02, moved through A: 4 more)
            uint32_t save = wrap + 10 * len + 44 + (cpu6502_ ? 4 : 0);
            uint32_t ret = save + len, regs = ret + 2;
            auto& t = mergedText_;
            auto abs = [&](uint8_t op, uint32_t a) { t.push_back(op); t.push_back(a & 0xFF); t.push_back((a >> 8) & 0xFF); };
            for (uint32_t k = 0; k < len; k++) { t.push_back(0xA5); t.push_back((uint8_t)(base + k)); abs(0x8D, save + k); }
            t.push_back(0x68); abs(0x8D, ret);           // PLA; STA ret      (return address, low first)
            t.push_back(0x68); abs(0x8D, ret + 1);       // PLA; STA ret+1
            abs(0x20, it->second);                       // JSR entry
            abs(0x8D, regs); abs(0x8E, regs + 1);        // STA/STX/STY/STZ regs
            abs(0x8C, regs + 2);
            if (cpu6502_) { t.push_back(0xA5); t.push_back(0x02); abs(0x8D, regs + 3); }   // LDA $02; STA regs+3
            else abs(0x9C, regs + 3);
            abs(0xAD, ret + 1); t.push_back(0x48);       // LDA ret+1; PHA
            abs(0xAD, ret); t.push_back(0x48);           // LDA ret; PHA
            for (uint32_t k = 0; k < len; k++) { abs(0xAD, save + k); t.push_back(0x85); t.push_back((uint8_t)(base + k)); }
            if (cpu6502_) { abs(0xAD, regs + 3); t.push_back(0x85); t.push_back(0x02); }   // LDA regs+3; STA $02
            else abs(0xAB, regs + 3);
            abs(0xAC, regs + 2);                         // LDZ/LDY/LDX/LDA regs
            abs(0xAE, regs + 1); abs(0xAD, regs);
            t.push_back(0x60);                           // RTS
            if (textBase_ + t.size() != save) {
                Logger::stream(LogLevel::DEBUG) << "base-page wrapper size mismatch for " << entry << "\n";
            }
            for (uint32_t k = 0; k < len + 6; k++) t.push_back(0);
            if (fOvl) {
                zarWrapAt_[zarKey(fOvl, realAddr_[entry])] = wrap;
                if (stubbed) zarWrapAt_[zarKey(0, it->second)] = wrap;
            } else {
                zarWrapAt_[zarKey(0, it->second)] = wrap;
            }
            Logger::stream(LogLevel::DEBUG) << "base-page wrapper for " << entry << " at $" << std::hex << wrap << std::dec << "\n";
        }
    }
}

// An __interrupt handler on the C64 (#1419) has no base page of its own (the
// MEGA65's B register): it calls __isr_zpsave on entry and __isr_zprestore
// before its RTI (cc45), which crt0_c64 defines as RTS. With handlers in the
// program they are made here: push, and pull, each base-page byte in the
// program's area ($02-$8F, $FB-$FE) that the handlers or anything they reach
// names: ca45's cc45.zpuse.<f> (its fixed bytes: the register pool, Z's $02,
// the scratch and temps), and the blocks (.zar) of the functions they call.
// (A handler's own block shares bytes with no other: its address is taken.)
// A function reached without a record (an object from an older ca45, or
// other code) makes them save the whole area: a warning. The return address
// goes through X and Y, which the handler has pushed, so a handler that
// interrupts another (an NMI's) is safe. __zp variables are not saved: data
// the handler shares with the program, like any global.
void O45Linker::generateIsrZpSave() {
    isrZpBytes_.clear();
    if (!cpu6502_) return;
    std::vector<std::string> isrs;
    for (const auto& [name, attrs] : funcAttrs_)
        if (attrs.flags & FUNC_FLAG_ISR) isrs.push_back(name);
    if (isrs.empty()) return;
    // each function's fixed bytes (cc45.zpuse.<f>.<k>: bit b = byte 32k + b)
    std::map<std::string, std::bitset<256>> uses;
    const std::string ZU = "cc45.zpuse.";
    for (const auto& input : objects_)
        for (const auto& exp : input.obj.exports) {
            if (exp.name.rfind(ZU, 0) != 0) continue;
            size_t dot = exp.name.rfind('.');
            if (dot == std::string::npos || dot <= ZU.size()) continue;
            int k = std::atoi(exp.name.c_str() + dot + 1);
            if (k < 0 || k > 7) continue;
            auto& m = uses[exp.name.substr(ZU.size(), dot - ZU.size())];
            for (int b = 0; b < 32; b++) if (exp.offset & (1u << b)) m.set(k * 32 + b);
        }
    auto plain = [](std::string f) {
        if (f.size() > 5 && f.compare(f.size() - 5, 5, "__sac") == 0) f.resize(f.size() - 5);
        return f;
    };
    std::bitset<256> save;
    std::string unknown;
    std::set<std::string> seen;
    for (const auto& isr : isrs) {
        std::vector<std::string> todo{isr};
        while (!todo.empty()) {
            std::string f = plain(todo.back());
            todo.pop_back();
            if (!seen.insert(f).second) continue;
            auto u = uses.find(f);
            if (u != uses.end()) save |= u->second;
            else if (globalSymbols_.count(f) && unknown.empty()) unknown = f;
            auto z = zarOffset_.find(f);
            if (z != zarOffset_.end() && f != isr)
                for (uint32_t k = 0; k < zarSize_[f]; k++) save.set((z->second + k) & 0xFF);
            for (const std::string& name : {f, f + "__sac"}) {
                auto it = callGraph_.find(name);
                if (it != callGraph_.end()) for (const auto& c : it->second) todo.push_back(c);
            }
        }
    }
    auto inArea = [&](int b) { return (b >= 0x02 && b < 0x90) || (b >= 0xFB && b <= 0xFE); };
    if (!unknown.empty()) {
        for (int b = 0; b < 0x100; b++) if (inArea(b)) save.set(b);
        if (warnStream_)
            *warnStream_ << "ln45: warning: interrupt handler '" << isrs[0] << "' reaches '" << unknown
                         << "', which has no record of its base-page bytes (assembled by an older ca45?): "
                            "the handlers save the whole base-page area on entry" << std::endl;
    }
    for (int b = 0; b < 0x100; b++) if (save.test(b) && inArea(b)) isrZpBytes_.push_back((uint8_t)b);
    if (isrZpBytes_.empty()) return;   // (crt0_c64's RTS stand)
    auto& t = mergedText_;
    auto routine = [&](const std::string& name, bool push) {
        uint32_t at = textBase_ + (uint32_t)t.size();
        thunkAddresses_[name] = at;
        globalSymbols_[name] = at;
        t.insert(t.end(), {0x68, 0xAA, 0x68, 0xA8});           // PLA; TAX; PLA; TAY (the return address)
        if (push)
            for (uint8_t b : isrZpBytes_) t.insert(t.end(), {0xA5, b, 0x48});    // LDA b; PHA
        else
            for (auto it = isrZpBytes_.rbegin(); it != isrZpBytes_.rend(); ++it)
                t.insert(t.end(), {0x68, 0x85, *it});                          // PLA; STA b
        t.insert(t.end(), {0x98, 0x48, 0x8A, 0x48, 0x60});     // TYA; PHA; TXA; PHA; RTS
    };
    routine("__isr_zpsave", true);
    routine("__isr_zprestore", false);
    ln45info() << "interrupt handlers save " << isrZpBytes_.size() << " base-page bytes\n";
}

// =============================================================================
// Code overlays
// =============================================================================
//
// An object exporting cc45.overlay.<name> (cc45 #pragma cc45 overlay(name),
// -foverlay=name, ca45 .overlay) has its code in overlay <name>: linked to
// run in one region of bank 0 shared by all overlays (__ovl_region, below
// the stack's share; the heap ends there), kept in far memory (from
// --overlay-store, default $50000: bank 1 is BASIC's and the ROM's) and
// copied into the region by DMA when
// a call needs it (lib/stdlib_asm/ovl.s45). Its data and BSS stay resident.
// A reference to an overlay's function from anywhere but a JSR/JMP in the
// same overlay (a call from other code, an address taken, a pointer in
// data) goes to a resident stub, which loads the overlay and calls through
// __ovl_call. The images go to a file of their own (overlayFile()), which
// the program loads at start (__ovl_init).

uint32_t O45Linker::textBaseOf(const InputObject& in) const {
    return in.ovl ? ovlBase_ : textBase_;
}

void O45Linker::assignOverlays() {
    ovlNames_.clear();
    for (auto& input : objects_) {
        input.ovl = 0;
        for (const auto& exp : input.obj.exports) {
            if (exp.name.rfind("cc45.overlay.", 0) != 0) continue;
            std::string name = exp.name.substr(13);
            auto it = std::find(ovlNames_.begin(), ovlNames_.end(), name);
            if (it == ovlNames_.end()) { ovlNames_.push_back(name); it = ovlNames_.end() - 1; }
            input.ovl = (int)(it - ovlNames_.begin()) + 1;
        }
    }
    ovlUserCount_ = ovlNames_.size();
    // __far functions (cc45): a "far" text sub-segment, packed into
    // automatic mapped overlays when the text is laid out
    hasFar_ = hasBanked_ = false;
    for (const auto& input : objects_)
        for (const auto& sa : input.obj.segAttrs) {
            if (sa.segId != SEG_TEXT || !sa.length) continue;
            if (sa.name == "far" || sa.name.rfind("far.", 0) == 0) hasFar_ = true;
            // (__bank(n): its code "far.n", its variables "bank.n", #69)
            if (sa.name.rfind("far.", 0) == 0 || sa.name.rfind("bank.", 0) == 0) hasBanked_ = true;
        }
    // --far-object: the objects named, their code made far (as cc45's
    // __far functions: the chunk "code" packed into far1, far2, ...)
    farObject_.assign(objects_.size(), false);
    farObjectError_.clear();
    for (const auto& want : farObjectNames_) {
        bool found = false;
        for (size_t i = 0; i < objects_.size(); i++) {
            const auto& input = objects_[i];
            std::string f = input.filename;
            size_t lp = f.rfind('(');
            if (lp != std::string::npos && f.back() == ')') f = f.substr(lp + 1, f.size() - lp - 2);
            else if (f.rfind('/') != std::string::npos) f = f.substr(f.rfind('/') + 1);
            bool hit = f == want || f == want + ".o45";
            for (const auto& exp : input.obj.exports)
                if (!hit && exp.name == want && exp.segmentId() == SEG_TEXT && !exp.isWeak()) hit = true;
            if (!hit) continue;
            found = true;
            for (const auto& exp : input.obj.exports) {
                if (exp.segmentId() != SEG_TEXT) continue;
                if (exp.hasFuncAttr && (exp.funcAttr.flags & FUNC_FLAG_ISR))
                    farObjectError_ = "--far-object=" + want + ": " + input.filename + " has an interrupt handler (" +
                                      exp.name + ")";
                if (!exp.isWeak() && exp.name.rfind("__ovl_", 0) == 0)
                    farObjectError_ = "--far-object=" + want + ": " + input.filename + " is the overlay runtime";
            }
            if (input.ovl) farObjectError_ = "--far-object=" + want + ": " + input.filename + " is in an overlay already";
            farObject_[i] = true;
            hasFar_ = true;
        }
        if (!found && farObjectError_.empty())
            farObjectError_ = "--far-object=" + want + ": no object of that name or defining that symbol (linked)";
    }
    if (hasFar_) ovlMap_ = true;
    ovlText_.assign(ovlNames_.size(), {});
    ovlBank_.assign(ovlNames_.size(), -1);
    ovlData_.assign(ovlNames_.size(), false);
}

uint32_t O45Linker::textAddrOf(const InputObject& in, uint32_t origOff) const {
    int sect = in.sectAt(origOff);
    if (sect >= 0) {
        auto it = sections_.find(sectCodeNames_[sect]);
        return (it != sections_.end() ? it->second.addr : 0) + in.remapTextOffset(origOff);
    }
    // (__bank(n) data: where it is kept, #69)
    int ovl = in.ovlAt(origOff);
    if (isDataOvl(ovl)) return (ovl <= (int)ovlAt_.size() ? ovlAt_[ovl - 1] : 0) + in.remapTextOffset(origOff);
    return (ovl ? ovlBase_ : textBase_) + in.remapTextOffset(origOff);
}

// The section code, relocated, into its copy in the program's text
void O45Linker::copySectionCode() {
    for (size_t k = 0; k < sectCode_.size(); k++)
        std::copy(sectCode_[k].begin(), sectCode_[k].end(), mergedText_.begin() + sectCodeImage_[k]);
}

// A linked object defines ___ram_c000 (crt0: the ROM at $C000 mapped out, #1090)
bool O45Linker::ramC000() const {
    for (const auto& input : objects_)
        for (const auto& exp : input.obj.exports)
            if (exp.name == "___ram_c000") return true;
    return false;
}

// The region: the largest overlay, page-aligned, right below the stack's
// share (__stack_size below __stack_top; $C000 with the 8-bit stack)
bool O45Linker::placeOverlayRegion(std::string& errorMsg) {
    if (ovlNames_.empty()) return true;
    ovlSize_ = 0;
    for (size_t i = 0; i < ovlText_.size(); i++)
        if (!ovlData_[i]) ovlSize_ = std::max(ovlSize_, (uint32_t)ovlText_[i].size());   // (data overlays never run)
    // --overlay-region (#685): where the program says (copied overlays only)
    if (ovlRegionSet_) {
        if (ovlMap_) {
            errorMsg = std::string("code overlays: --overlay-region is for copied overlays: not with ") +
                       (hasFar_ ? "__far functions (mapped overlays)" : "--overlay-map");
            return false;
        }
        ovlBase_ = ovlRegionAddr_;
        uint32_t room = ovlRegionEnd_ + 1 - ovlRegionAddr_;
        if (!ovlRegionProbe_ && ovlSize_ > room) {
            errorMsg = strprintf("code overlays: the largest overlay (%u bytes) does not fit in the region "
                                 "$%04X-$%04X (%u bytes, --overlay-region)", (unsigned)ovlSize_, (unsigned)ovlRegionAddr_,
                                 (unsigned)ovlRegionEnd_, (unsigned)room);
            return false;
        }
        return true;
    }
    uint32_t top = 0xCFFF, size = stackSize_;   // (the library's __stack_top)
    bool topStrong = false;
    for (const auto& input : objects_)
        for (const auto& exp : input.obj.exports) {
            if (exp.segmentId() != SEG_ABSOLUTE) continue;
            if (exp.name == "__stack_top" && (!topStrong || !exp.isWeak())) {
                top = exp.offset; topStrong = !exp.isWeak();
            }
            if (exp.name == "__stack_size") size = exp.offset;
        }
    // (--stack-page: that page, or the page-1 stack; a page below the
    // program leaves all the RAM above it, as the 8-bit stack does)
    if (stackPage_ == STACK_PAGE_BASIC) top = 0;
    else if (stackPage_ >= 0) { top = (uint32_t)stackPage_ * 0x100 + 0xFF; size = 0x100; }
    uint32_t ramEnd = 0xC000;
    if (ramC000()) ramEnd = 0xD000;   // (crt0's RAM to $CFFF, #1090)
    uint32_t end = top ? (top + 1 > size ? top + 1 - size : 0) : ramEnd;
    if (stackPage_ >= 0 && top < textBase_) end = ramEnd;
    if (ovlMap_) {
        // whole 8 KB blocks of the map's lower half ending at $8000: $6000
        // or $4000 (the upper half keeps the KERNAL mapped at $E000, and
        // blocks 0-1 hold the zero page, the stack page, the screen and the
        // program's start); the heap goes above it
        uint32_t winSize = (ovlSize_ + 0x1FFF) & ~0x1FFFu;
        if (winSize > 0x4000) {
            errorMsg = "code overlays: mapped overlays run in $4000-$7FFF: the largest (" +
                       std::to_string(ovlSize_) + " bytes) is over 16 KB";
            return false;
        }
        if (end < 0x8000) {
            errorMsg = "code overlays: mapped overlays need RAM to $7FFF below the stack's share";
            return false;
        }
        ovlBase_ = 0x8000 - winSize;
        return true;
    }
    if (end < ovlSize_ + textBase_) {
        errorMsg = "code overlays: the largest overlay (" + std::to_string(ovlSize_) +
                   " bytes) does not fit below the stack";
        return false;
    }
    ovlBase_ = (end - ovlSize_) & ~0xFFu;
    return true;
}

// Where each overlay is kept in far memory: the store ranges (--overlay-store)
// cut where a bank ends (a file holds one bank's part: its load address is
// 16 bits), each overlay in the first part it fits in (never across a
// bank). A __bank(n) overlay (#69: "far.n" code, "bank.n" data) goes in a
// part of bank n, which is added when no range has it. Before the symbols
// are resolved: a data overlay's symbols are at its far address.
bool O45Linker::placeOverlayStore(std::string& errorMsg) {
    storeParts_.clear();
    storeCur_.clear();
    ovlPartOf_.clear();
    ovlAt_.clear();
    if (ovlNames_.empty()) return true;
    if (ovlText_.size() > 255) {
        errorMsg = "code overlays: " + std::to_string(ovlText_.size()) +
                   " overlays (with the __far functions' far1, far2, ...); an overlay's id is a byte: at most 255";
        return false;
    }
    auto& parts = storeParts_;
    for (const auto& [first, last] : ovlStores_)
        for (uint32_t p = first; p <= last; p = (p | 0xFFFF) + 1)
            parts.push_back({p, std::min(last, p | 0xFFFF)});
    for (int b : ovlBank_) {
        if (b < 0) continue;
        bool have = false;
        for (const auto& pr : parts) have |= (int)(pr.first >> 16) == b;
        if (!have) parts.push_back({(uint32_t)b << 16, ((uint32_t)b << 16) | 0xFFFF});
    }
    auto& cur = storeCur_;
    for (const auto& r : parts) cur.push_back(r.first);
    for (size_t i = 0; i < ovlText_.size(); i++) {
        const auto& img = ovlText_[i];
        bool mapped = ovlMap_ && !ovlData_[i];
        if (ovlData_[i] && img.size() > 0x10000) {
            errorMsg = "__bank(" + std::to_string(ovlBank_[i]) + ") variables: " + std::to_string(img.size()) +
                       " bytes, more than a 64 KB bank";
            return false;
        }
        size_t r = 0;
        uint32_t at = 0;
        for (; r < cur.size(); r++) {
            if (ovlBank_[i] >= 0 && (int)(parts[r].first >> 16) != ovlBank_[i]) continue;
            if (mapped && parts[r].first >= 0x8000000) continue;
            at = mapped ? (cur[r] + 0xFF) & ~0xFFu : cur[r];   // (MAP offsets are whole pages)
            if (at + img.size() <= (uint64_t)parts[r].second + 1) break;
        }
        if (r == cur.size()) {
            if (ovlBank_[i] >= 0) {
                errorMsg = "code overlays: " + std::string(ovlData_[i] ? "the __bank(" : "the code of __bank(") +
                           std::to_string(ovlBank_[i]) + ")" + (ovlData_[i] ? " variables" : " functions") + " (" +
                           std::to_string(img.size()) + " bytes, " + ovlNames_[i] + ") does not fit in what is left of bank " +
                           std::to_string(ovlBank_[i]);
                return false;
            }
            bool attic = false;
            for (const auto& pr : parts) attic |= pr.first >= 0x8000000;
            if (attic && ovlMap_) {
                errorMsg = std::string("code overlays: attic RAM (--overlay-store) holds copied overlays only: MAP reaches the "
                                       "first megabyte (") + (hasFar_ ? "__far functions are mapped" : "--overlay-map") + ")";
                return false;
            }
            uint32_t room = 0;
            for (size_t k = 0; k < cur.size(); k++) room += parts[k].second + 1 - cur[k];
            errorMsg = "code overlays: overlay " + ovlNames_[i] + " (" + std::to_string(img.size()) +
                       " bytes) does not fit in the overlay store (" + std::to_string(room) + " bytes left in " +
                       std::to_string(cur.size()) + (cur.size() == 1 ? " bank" : " banks") + ")";
            if (cur.size() == 1 && (parts[0].first >> 16) < 5) {
                errorMsg += strprintf("; the next bank as a second range: --overlay-store=0x%X-0x%X,0x%X0000-0x%XFFFF",
                         parts[0].first, parts[0].second, (parts[0].first >> 16) + 1, (parts[0].first >> 16) + 1);
            } else if (!ovlMap_ && !attic) {
                errorMsg += "; attic RAM as a range too: --overlay-store=...,0x8000000-0x803FFFF";
            }
            return false;
        }
        cur[r] = at + (uint32_t)img.size();
        ovlAt_.push_back(at);
        ovlPartOf_.push_back(r);
    }
    // (copied overlays only in attic RAM: MAP reaches the first megabyte)
    if (ovlMap_)
        for (size_t i = 0; i < ovlAt_.size(); i++)
            if (!ovlData_[i] && ovlAt_[i] >= 0x8000000) {
                errorMsg = std::string("code overlays: attic RAM (--overlay-store) holds copied overlays only: MAP reaches the "
                                       "first megabyte (") + (hasFar_ ? "__far functions are mapped" : "--overlay-map") + ")";
                return false;
            }
    return true;
}

bool O45Linker::generateOverlayStubs(std::string& errorMsg) {
    ovlStubs_.clear();
    if (ovlNames_.empty()) return true;
    for (const auto& input : objects_)
        for (const auto& exp : input.obj.exports)
            if (exp.segmentId() == SEG_TEXT && exp.hasFuncAttr && (exp.funcAttr.flags & FUNC_FLAG_ISR) &&
                input.ovlAt(exp.offset)) {
                errorMsg = "interrupt handler '" + exp.name + "' is in code overlay '" +
                           ovlNames_[input.ovlAt(exp.offset) - 1] + "' (it must stay resident)";
                return false;
            }
    // Nor may an interrupt handler reach an overlay's function, through any
    // chain of calls (calls through pointers included): the overlay runtime
    // keeps its state in single variables (__ovl_sa, __ovl_want, __ovl_tgt,
    // the overlay return stack) and an interrupt could arrive in the middle
    // of a call of the main program
    {
        std::map<std::string, std::set<std::string>> graph;
        std::set<std::string> addrTaken;
        buildCallGraph(graph, addrTaken);
        auto ovlOf = [&](const std::string& n) {
            auto o = symOvl_.find(n);
            return o == symOvl_.end() ? 0 : o->second;
        };
        for (const auto& [isr, attrs] : funcAttrs_) {
            if (!(attrs.flags & FUNC_FLAG_ISR)) continue;
            std::map<std::string, std::string> from;   // breadth first: the shortest chain
            std::vector<std::string> queue = {isr};
            from[isr] = "";
            for (size_t q = 0; q < queue.size(); q++) {
                const std::string cur = queue[q];
                if (cur != isr && ovlOf(cur)) {
                    std::string chain = cur;
                    for (std::string p = from[cur]; !p.empty(); p = from[p]) chain = p + " -> " + chain;
                    errorMsg = "'" + cur + "' (code overlay " + ovlNames_[ovlOf(cur) - 1] +
                               ") is reachable from interrupt handler '" + isr + "' (" + chain +
                               "): the overlay runtime is not reentrant; keep what an interrupt handler calls resident";
                    return false;
                }
                auto g = graph.find(cur);
                if (g == graph.end()) continue;
                for (const auto& next : g->second)
                    if (!from.count(next)) { from[next] = cur; queue.push_back(next); }
            }
        }
        // Nor may the overlay loader (__ovl_init, run before main) reach an
        // overlay's function: no overlay is loaded yet (Issue #346: a
        // program's own unpack() in an overlay took __ovl_unpack's call)
        // (direct calls: the loader's calls through pointers, __rom_call's
        // to the ROM, reach no function of the program)
        {
            std::map<std::string, std::set<std::string>> direct;
            std::set<std::string> taken;
            buildCallGraph(direct, taken, false);
            if (packOverlays_) direct["__ovl_unpacker"].insert("__ovl_unpack");   // (ln45 defines it)
            // (__ovl_init's optional parts, through ln45's symbols, #689)
            if (!ovlNoLoad_) direct["__ovl_init"].insert("__ovl_files");
            if (ovlMap_) direct["__ovl_init"].insert("__ovl_minit");
            const std::string root = "__ovl_init";
            std::map<std::string, std::string> from;
            std::vector<std::string> queue = {root};
            from[root] = "";
            for (size_t q = 0; q < queue.size(); q++) {
                const std::string cur = queue[q];
                if (ovlOf(cur) && !isDataOvl(ovlOf(cur))) {
                    std::string chain = cur;
                    for (std::string p = from[cur]; !p.empty(); p = from[p]) chain = p + " -> " + chain;
                    errorMsg = "'" + cur + "' (code overlay " + ovlNames_[ovlOf(cur) - 1] +
                               ") is reachable from the overlay loader (" + chain +
                               "), which runs before main, when no overlay is loaded; keep it resident";
                    return false;
                }
                // (the overlay runtime's calls load their overlay: ovl.s45's
                // labels follow one another in the graph, __ovl_init's too)
                if (cur.rfind("__ovl_call", 0) == 0) continue;
                auto g = direct.find(cur);
                if (g == direct.end()) continue;
                for (const auto& next : g->second)
                    if (!from.count(next)) { from[next] = cur; queue.push_back(next); }
            }
        }
        // The address of __noescape data passed to a function that can call
        // into another overlay (cc45 cc45.nesc.<caller>.<callee> = the line;
        // "icall": through a pointer): while that overlay runs, the data is
        // not in the region (Issue #301). A warning: the call may not reach
        // it, or not while the pointer is used.
        if (warnStream_)
            for (const auto& input : objects_)
                for (const auto& exp : input.obj.exports) {
                    if (exp.name.rfind("cc45.nesc.", 0) != 0) continue;
                    std::string rest = exp.name.substr(10);
                    size_t dot = rest.find('.');
                    if (dot == std::string::npos) continue;
                    std::string caller = rest.substr(0, dot), callee = rest.substr(dot + 1);
                    int home = ovlOf(caller);
                    if (!home) continue;
                    std::map<std::string, std::string> from;
                    std::vector<std::string> queue;
                    if (callee == "icall") { for (const auto& t : addrTaken) { from[t] = ""; queue.push_back(t); } }
                    else { from[callee] = ""; queue.push_back(callee); }
                    for (size_t q = 0; q < queue.size(); q++) {
                        const std::string cur = queue[q];
                        int o = ovlOf(cur);
                        if (o && o != home) {
                            std::string chain = cur;
                            for (std::string pr = from[cur]; !pr.empty(); pr = from[pr]) chain = pr + " -> " + chain;
                            *warnStream_ << "ln45: warning: " << input.filename << ", line " << exp.offset << ": '" << caller
                                         << "' (code overlay " << ovlNames_[home - 1] << ") passes the address of "
                                         << "__noescape data to " << (callee == "icall" ? std::string("a call through a pointer")
                                                                                         : "'" + callee + "'")
                                         << ", which can call into code overlay " << ovlNames_[o - 1] << " (" << chain
                                         << "): the data is not in the region while that runs (__escape keeps a literal resident)"
                                         << std::endl;
                            break;
                        }
                        auto g = graph.find(cur);
                        if (g == graph.end()) continue;
                        for (const auto& next : g->second)
                            if (!from.count(next)) { from[next] = cur; queue.push_back(next); }
                    }
                }
    }
    auto isCall = [](const std::vector<uint8_t>& body, uint32_t off, uint8_t type) {
        return type == R_WORD && off > 0 && off - 1 < body.size() &&
               (body[off - 1] == 0x20 || body[off - 1] == 0x4C);   // JSR, JMP
    };
    // the export of an overlay object at an offset of its text
    auto exportAt = [](const InputObject& in, uint32_t off) -> std::string {
        for (const auto& exp : in.obj.exports)
            if (exp.segmentId() == SEG_TEXT && exp.offset == off && exp.name.find("__lbl_") == std::string::npos)
                return exp.name;
        return "";
    };
    // __noescape data kept in an overlay's code (cc45 cc45.noescape.<sym>):
    // no stub; a reference from outside its overlay is an error
    std::set<std::string> noescapeData;
    for (const auto& input : objects_)
        for (const auto& exp : input.obj.exports)
            if (exp.name.rfind("cc45.noescape.", 0) == 0) noescapeData.insert(exp.name.substr(14));
    auto outsideRef = [&](const std::string& n, int ovl, const InputObject& from) {
        errorMsg = "'" + n + "' is __noescape data kept in code overlay " + ovlNames_[ovl - 1] + ", but " +
                   from.filename + " refers to it from outside that overlay (its address must not leave it)";
        return false;
    };
    std::set<std::string> need;
    for (const auto& input : objects_) {
        for (int pass = 0; pass < 2; pass++) {
            bool inText = pass == 0;
            const auto& body = inText ? input.obj.textBody : input.obj.dataBody;
            for (const auto& r : O45RelocDecoder::decode(inText ? input.obj.textRelocs : input.obj.dataRelocs)) {
                if (r.segment == SEG_EXTERNAL) {
                    if (r.symbolIndex >= input.obj.imports.size()) continue;
                    const std::string& n = input.obj.imports[r.symbolIndex].name;
                    auto o = symOvl_.find(n);
                    if (o == symOvl_.end() || o->second == 0 || isDataOvl(o->second)) continue;   // (__bank data: no stub)
                    if (noescapeData.count(n)) {
                        if (!inText || input.ovlAt(r.offset) != o->second) return outsideRef(n, o->second, input);
                        continue;
                    }
                    if (!inText || input.ovlAt(r.offset) != o->second || !isCall(body, r.offset, r.type)) need.insert(n);
                } else if (r.segment == SEG_TEXT) {
                    uint32_t off = storedValue(r, body) - segOrigBase(input.obj, SEG_TEXT);
                    int tOvl = input.ovlAt(off);
                    if (!tOvl || isDataOvl(tOvl)) continue;
                    if (inText && isCall(body, r.offset, r.type) && input.ovlAt(r.offset) == tOvl) continue;
                    std::string n = exportAt(input, off);
                    if (!n.empty() && noescapeData.count(n)) {
                        if (!inText || input.ovlAt(r.offset) != tOvl) return outsideRef(n, tOvl, input);
                        continue;
                    }
                    if (!n.empty()) need.insert(n);
                }
            }
        }
    }
    auto sym = [&](const char* n) -> uint32_t {
        auto it = globalSymbols_.find(n);
        return it == globalSymbols_.end() ? 0 : it->second;
    };
    uint32_t sa = sym("__ovl_sa"), want = sym("__ovl_want"), tgt = sym("__ovl_tgt"), call = sym("__ovl_call"),
             calli = sym("__ovl_calli");
    if (!call || !sa || (!ovlFastStubs_ && !calli)) {
        errorMsg = "code overlays: the overlay runtime (__ovl_call, lib/stdlib_asm/ovl.s45) is not linked";
        return false;
    }
    auto& t = mergedText_;
    auto abs = [&](uint8_t op, uint32_t a) { t.push_back(op); t.push_back(a & 0xFF); t.push_back((a >> 8) & 0xFF); };
    for (const auto& n : need) {
        auto ra = realAddr_.find(n);
        if (ra == realAddr_.end()) continue;
        ovlStubs_[n] = textBase_ + (uint32_t)t.size();
        globalSymbols_[n] = ovlStubs_[n];
        if (!ovlFastStubs_) {
            // 6 bytes: the id and the function after a JSR (#332)
            abs(0x20, calli);                                 // JSR __ovl_calli
            t.push_back((uint8_t)symOvl_[n]);                 // .byte id
            t.push_back(ra->second & 0xFF);                   // .word f
            t.push_back((ra->second >> 8) & 0xFF);
            continue;
        }
        abs(0x8D, sa);                                        // STA __ovl_sa
        t.push_back(0xA9); t.push_back((uint8_t)symOvl_[n]);  // LDA #id
        abs(0x8D, want);                                      // STA __ovl_want
        t.push_back(0xA9); t.push_back(ra->second & 0xFF);    // LDA #<f
        abs(0x8D, tgt);                                       // STA __ovl_tgt
        t.push_back(0xA9); t.push_back((ra->second >> 8) & 0xFF);
        abs(0x8D, tgt + 1);
        abs(0x4C, call);                                      // JMP __ovl_call
    }
    // __ovl_table0..5: six tables of a byte per overlay (id 1..n at index
    // id - 1, so __ovl_load reads them with X up to 254): its far address
    // (bits 0-7, 8-15, 16-23, 20-27) and length (0-7, 8-15), or (mapped)
    // the MAP registers that map the window to it (0, 1; the others 0);
    // __ovl_file: the first file's bank, the number of files, the name
    // (where each is kept: placeOverlayStore)
    std::vector<std::vector<uint8_t>> stripe(6);
    const auto& parts = storeParts_;
    const auto& cur = storeCur_;
    const auto& partOf = ovlPartOf_;
    uint8_t loMask = 0, hiMask = 0;   // the window's blocks
    for (uint32_t b = ovlBase_ >> 13; ovlMap_ && b < ((ovlBase_ + ovlSize_ + 0x1FFF) >> 13); b++)
        (b < 4 ? loMask : hiMask) |= (uint8_t)(1 << (b & 3));
    for (size_t i = 0; i < ovlText_.size(); i++) {
        const auto& img = ovlText_[i];
        uint32_t at = ovlAt_[i];
        uint8_t e[6];
        if (ovlMap_ && !ovlData_[i]) {
            uint32_t off = at - ovlBase_;   // CPU address + offset = where it is kept
            // (the lower half of MAP; the upper half stays the ROM's)
            e[0] = (off >> 8) & 0xFF; e[1] = ((off >> 16) & 0x0F) | (loMask << 4);
            e[2] = e[3] = e[4] = e[5] = 0;
        } else {
            e[0] = at & 0xFF; e[1] = (at >> 8) & 0xFF; e[2] = (at >> 16) & 0xFF; e[3] = (at >> 20) & 0xFF;
            e[4] = img.size() & 0xFF; e[5] = (img.size() >> 8) & 0xFF;
        }
        for (int k = 0; k < 6; k++) stripe[k].push_back(e[k]);
    }
    for (int k = 0; k < 6; k++) {
        globalSymbols_["__ovl_table" + std::to_string(k)] = textBase_ + (uint32_t)t.size();
        t.insert(t.end(), stripe[k].begin(), stripe[k].end());
    }
    // (the description is a file of its own, never loaded: only the code
    // counts)
    // a file per part that holds overlays, numbered in the parts' order
    // (one at least: the first part's, maybe empty)
    std::vector<int> fileOf(parts.size(), -1);
    ovlFileRange_.clear();
    ovlFileEnd_.clear();
    for (size_t r = 0; r < parts.size(); r++)
        if (cur[r] > parts[r].first) {
            fileOf[r] = (int)ovlFileRange_.size();
            ovlFileRange_.push_back(parts[r]);
            ovlFileEnd_.push_back(cur[r]);
        }
    if (ovlFileRange_.empty()) {
        fileOf[0] = 0;
        ovlFileRange_.push_back(parts[0]);
        ovlFileEnd_.push_back(cur[0]);
    }
    ovlFileOf_.clear();
    for (size_t r : partOf) ovlFileOf_.push_back(fileOf[r]);
    size_t nfiles = ovlFileRange_.size();
    std::string name = ovlFileNameOf(0);
    if (nfiles > 1 && (name.back() < '0' || name.back() + (int)nfiles - 1 > '9')) {
        errorMsg = "code overlays: " + std::to_string(nfiles) + " overlay files: the name ('" + name +
                   "', --overlay-name) must end in a digit the others count up from (" + name.substr(0, name.size() - 1) + "1)";
        return false;
    }
    // __ovl_file: the number of files, the name's length, the name, then a
    // record of 8 bytes per file in the order __ovl_init loads them (attic
    // RAM's first: they go through the staging bank, which chip RAM's may
    // use): the name's last character, the bank it is loaded into, attic
    // RAM's megabyte ($80-$87; 0: chip RAM, no copy) and bank it is copied
    // to, its address in the bank (bits 0-15, both) and the length
    globalSymbols_["__ovl_file"] = ovlNoLoad_ ? 0 : textBase_ + (uint32_t)t.size();
    if (!ovlNoLoad_) {   // (--overlay-no-load: no loader reads it, #689)
    t.push_back((uint8_t)nfiles);
    t.push_back((uint8_t)name.size());
    for (char c : name) t.push_back((uint8_t)c);
    ovlFileRecOff_.assign(nfiles, 0);
    for (int pass = 0; pass < 2; pass++)
        for (size_t f = 0; f < nfiles; f++) {
            uint32_t first = ovlFileRange_[f].first, len = ovlFileEnd_[f] - first;
            bool up = first >= 0x8000000;
            if (up != (pass == 0)) continue;
            ovlFileRecOff_[f] = t.size();   // (a packed file's: patched by buildOverlayFile)
            t.push_back((uint8_t)ovlFileNameOf(f).back());
            t.push_back(up ? (uint8_t)ovlStaging_ : (uint8_t)(first >> 16));
            t.push_back(up ? (uint8_t)(first >> 20) : 0);
            t.push_back((first >> 16) & 0x0F);
            t.push_back(first & 0xFF); t.push_back((first >> 8) & 0xFF);
            t.push_back(len & 0xFF); t.push_back((len >> 8) & 0xFF);
        }
    }
    for (int k = 0; k < 6; k++) ovlTableAddr_[k] = globalSymbols_["__ovl_table" + std::to_string(k)];
    // the overlay return stack (#689: its depth --overlay-depth): four
    // arrays of a byte per level, __ovl_rlo, __ovl_rhi (the caller's return
    // address), __ovl_rid (the overlay to bring back), __ovl_rwt (the one
    // the call entered)
    ovlRstkAddr_ = textBase_ + (uint32_t)t.size();
    t.insert(t.end(), 4 * (size_t)ovlDepth_, 0);
    for (int k = 0; k < 4; k++) {
        globalSymbols_[ovlRstkName(k)] = ovlRstkAddr_ + k * (uint32_t)ovlDepth_;
        symbolSource_[ovlRstkName(k)] = "<linker>"; symbolWeak_[ovlRstkName(k)] = false;
    }
    for (const auto* s2 : {"__ovl_table0", "__ovl_table1", "__ovl_table2", "__ovl_table3", "__ovl_table4",
                           "__ovl_table5", "__ovl_file"}) { symbolSource_[s2] = "<linker>"; symbolWeak_[s2] = false; }
    ovlFileAddr_ = globalSymbols_["__ovl_file"];
    return true;
}

void O45Linker::buildOverlayFile() {
    ovlFiles_.clear();
    ovlDesc_.clear();
    if (ovlNames_.empty()) return;
    // a file per range up to the last one used: its start's low 16 bits,
    // then its overlays (in address order: first fit appends)
    size_t nfiles = ovlFileRange_.size();
    ovlFiles_.resize(nfiles);
    for (size_t r = 0; r < nfiles; r++) {
        ovlFiles_[r].push_back(ovlFileRange_[r].first & 0xFF);
        ovlFiles_[r].push_back((ovlFileRange_[r].first >> 8) & 0xFF);
    }
    for (size_t i = 0; i < ovlText_.size(); i++) {
        auto& f = ovlFiles_[ovlFileOf_[i]];
        uint32_t start = ovlFileRange_[ovlFileOf_[i]].first;
        // (mapped overlays start on a page: zeros between them)
        while (start + f.size() - 2 < ovlAt_[i]) f.push_back(0);
        f.insert(f.end(), ovlText_[i].begin(), ovlText_[i].end());
    }
    // --pack-overlays (#345): each file packed to unpack where its image is
    // kept; loaded in place in chip RAM (inside its store range, as far in as
    // the stream needs), into the staging bank for attic RAM, and its record
    // in __ovl_file marked ($FF) with where it is loaded. One that does not
    // fit in its range in place stays as it is
    bool anyPacked = false;
    packNotes_.clear();
    for (size_t r = 0; packOverlays_ && r < nfiles; r++) {
        uint32_t first = ovlFileRange_[r].first;
        std::vector<uint8_t> img(ovlFiles_[r].begin() + 2, ovlFiles_[r].end());
        pack45::Packed p = pack45::pack(img, first);
        bool attic = first >= 0x8000000;
        uint32_t load = attic ? first : first + p.inPlace;   // (attic: the staging bank's same address)
        uint32_t loadEnd = load + (uint32_t)p.stream.size() - 1;
        if (p.stream.size() >= img.size()) {
            packNotes_.push_back(ovlFileNameOf(r) + ": not smaller packed");
            continue;
        }
        if (!attic && (loadEnd > ovlFileRange_[r].second || (loadEnd >> 16) != (first >> 16))) {
            packNotes_.push_back(ovlFileNameOf(r) + ": no room to load it in place in its range");
            continue;
        }
        size_t rec = ovlFileRecOff_[r];
        mergedText_[rec + 2] = 0xFF;                       // packed
        mergedText_[rec + 4] = load & 0xFF;
        mergedText_[rec + 5] = (load >> 8) & 0xFF;
        mergedText_[rec + 6] = p.stream.size() & 0xFF;
        mergedText_[rec + 7] = (p.stream.size() >> 8) & 0xFF;
        ovlFiles_[r] = {(uint8_t)load, (uint8_t)(load >> 8)};
        ovlFiles_[r].insert(ovlFiles_[r].end(), p.stream.begin(), p.stream.end());
        anyPacked = true;
    }
    // the description, for nm45 and objdump45: the overlays and their
    // symbols at the addresses they run at
    O45OverlayFile d;
    d.region = ovlBase_;
    d.mapped = ovlMap_;
    d.packed = anyPacked;
    for (size_t i = 0; i < ovlText_.size(); i++)
        d.overlays.push_back({ovlNames_[i], ovlAt_[i], (uint32_t)ovlText_[i].size(), ovlFileOf_[i] + 1,
                              2 + (ovlAt_[i] - ovlFileRange_[ovlFileOf_[i]].first)});
    for (const auto& [name, k] : symOvl_) {
        if (!k || name.rfind("cc45.", 0) == 0) continue;
        auto a = realAddr_.find(name);
        if (a != realAddr_.end()) d.symbols.push_back({k, a->second, name});
    }
    std::sort(d.symbols.begin(), d.symbols.end(), [](const auto& a, const auto& b) {
        return a.overlay != b.overlay ? a.overlay < b.overlay : a.address != b.address ? a.address < b.address : a.name < b.name;
    });
    ovlDesc_ = d.describe();
}

// SAC overlay. A static-allocation (SAC) function keeps its parameters and
// locals in a BSS block (cc45: <f>__ar, size cc45.sacsize.<f>). Two SAC
// functions can share storage when neither can be active while the other
// is: neither reaches the other through calls. The blocks of such
// functions are placed first-fit in one overlay area at the end of BSS.
//
// Calls are JSR and JMP references to a function. Any other reference
// (an address loaded or stored in data) makes the function callable
// through a pointer: from every function that calls through pointers
// (buildCallGraph adds those edges). In objects not made by cc45 (assembly), exported labels are
// not function boundaries: a label's code can fall through to or branch to
// another, so all labels of such an object are treated as one function.
void O45Linker::computeSacOverlay() {
    sacMoves_.clear();
    sacOverlayLen_ = 0;
    sacOverlaySaved_ = 0;
    sacInfo_.clear();
    // every static-allocation block of the definitions in use (the map's
    // Static Allocation section), each with what kept it from sharing
    for (const auto& input : objects_) {
        std::map<std::string, uint32_t> sizes;
        for (const auto& exp : input.obj.exports)
            if (exp.name.rfind("cc45.sacsize.", 0) == 0) sizes[exp.name.substr(13)] = exp.offset;
        for (const auto& [fn, len] : sizes) {
            auto fa = funcAttrs_.find(fn);
            if (len == 0 || fa == funcAttrs_.end() || !(fa->second.flags & FUNC_FLAG_STATIC_ALLOC) ||
                symbolSource_[fn] != input.filename)
                continue;
            sacInfo_[fn].len = len;
            sacInfo_[fn].why = sacOverlayOn_ ? "no other block to share with" : "--no-sac-overlay";
        }
    }
    if (!sacOverlayOn_) return;

    bool anySac = false;
    for (const auto& [name, attr] : funcAttrs_)
        if (attr.flags & FUNC_FLAG_STATIC_ALLOC) anySac = true;
    if (!anySac) return;

    std::map<std::string, std::set<std::string>> graph;
    std::set<std::string> addrTaken;
    buildCallGraph(graph, addrTaken);

    auto reachFrom = [&](const std::string& start) {
        std::set<std::string> seen;
        std::vector<std::string> todo{start};
        while (!todo.empty()) {
            std::string n = todo.back();
            todo.pop_back();
            auto it = graph.find(n);
            if (it == graph.end()) continue;
            for (const auto& c : it->second)
                if (seen.insert(c).second) todo.push_back(c);
        }
        return seen;
    };

    // (calls through pointers are edges of the graph: buildCallGraph)
    std::set<std::string> unsafe;

    // the blocks that can move: the definition the link uses, in an object
    // without aligned BSS
    struct Block { std::string func; int obj; uint32_t off, len; };
    std::vector<Block> blocks;
    for (int idx = 0; idx < (int)objects_.size(); idx++) {
        const auto& input = objects_[idx];
        auto keepAll = [&](const char* why) {
            for (auto& [fn, info] : sacInfo_) if (symbolSource_[fn] == input.filename) info.why = why;
        };
        if (objAlign(input.obj, "cc45.align.bss") > 1) { keepAll("its object has aligned static storage, which stays in place"); continue; }
        // a plain R_LOW into BSS has only the low byte of its target: the
        // linker cannot tell which variable it is (older objects; ca45
        // writes R_LOWX), so nothing of this object's BSS moves
        bool lowOnly = false;
        for (const auto* tbl : {&input.obj.textRelocs, &input.obj.dataRelocs})
            for (const auto& r : O45RelocDecoder::decode(*tbl))
                if (r.type == R_LOW && r.segment == SEG_BSS) lowOnly = true;
        if (lowOnly) { keepAll("its object names static storage by a low byte alone (an older object): it stays in place"); continue; }
        std::map<std::string, uint32_t> sizes;
        for (const auto& exp : input.obj.exports)
            if (exp.name.rfind("cc45.sacsize.", 0) == 0) sizes[exp.name.substr(13)] = exp.offset;
        for (const auto& exp : input.obj.exports) {
            if (exp.segmentId() != SEG_BSS) continue;
            if (exp.name.size() <= 4 || exp.name.compare(exp.name.size() - 4, 4, "__ar") != 0) continue;
            std::string fn = exp.name.substr(0, exp.name.size() - 4);
            auto sz = sizes.find(fn);
            if (sz == sizes.end() || sz->second == 0) continue;
            auto fa = funcAttrs_.find(fn);
            if (fa == funcAttrs_.end() || !(fa->second.flags & FUNC_FLAG_STATIC_ALLOC)) continue;
            if (unsafe.count(fn)) continue;
            if (symbolSource_[fn] != input.filename) continue;
            // this object's definition is the one in use: resident, at its
            // place in the merged text; or in a code overlay (its address is
            // in the overlay region, later its stub), from this object (as
            // symbolSource_ says). Its block is resident BSS either way, and
            // calls through the stubs are calls in the graph (Issue #302)
            bool defined = false;
            for (const auto& e2 : input.obj.exports)
                if (e2.name == fn && e2.segmentId() == SEG_TEXT &&
                    (globalSymbols_[fn] == textAddrOf(input, e2.offset) || input.ovlAt(e2.offset)))
                    defined = true;
            if (!defined) continue;
            if (exp.offset + sz->second > input.obj.blen) continue;
            blocks.push_back({fn, idx, exp.offset, sz->second});
        }
    }
    for (const auto& f : addrTaken) Logger::stream(LogLevel::DEBUG) << "SAC overlay: address taken " << f << "\n";
    for (const auto& f : unsafe) Logger::stream(LogLevel::DEBUG) << "SAC overlay: unsafe " << f << "\n";
    for (const auto& b : blocks) Logger::stream(LogLevel::DEBUG) << "SAC overlay: block " << b.func << " " << b.len << "\n";
    if (blocks.size() < 2) return;

    std::map<std::string, std::set<std::string>> reach;
    for (const auto& b : blocks) reach[b.func] = reachFrom(b.func);
    auto conflict = [&](const std::string& a, const std::string& b) {
        return reach[a].count(b) || reach[b].count(a);
    };

    // first fit, largest blocks first
    std::sort(blocks.begin(), blocks.end(), [](const Block& a, const Block& b) {
        return a.len != b.len ? a.len > b.len : a.func < b.func;
    });
    struct Placed { const Block* b; uint32_t at; };
    std::vector<Placed> placed;
    uint32_t total = 0;
    for (const auto& b : blocks) {
        std::vector<std::pair<uint32_t, uint32_t>> busy;
        for (const auto& p : placed)
            if (conflict(b.func, p.b->func)) busy.push_back({p.at, p.at + p.b->len});
        std::sort(busy.begin(), busy.end());
        uint32_t at = 0;
        for (const auto& [lo, hi] : busy) {
            if (at + b.len <= lo) break;
            at = std::max(at, hi);
        }
        placed.push_back({&b, at});
        sacOverlayLen_ = std::max(sacOverlayLen_, at + b.len);
        total += b.len;
    }
    auto activeWith = [&](const std::string& f) {
        std::string w;
        int k = 0;
        for (const auto& p : placed)
            if (p.b->func != f && conflict(f, p.b->func)) {
                if (k++ < 4) w += (w.empty() ? "" : ", ") + p.b->func;
            }
        if (k > 4) w += ", and " + std::to_string(k - 4) + " more";
        return w.empty() ? std::string("no block it could share bytes with") : "active at the same time as " + w;
    };
    for (const auto& p : placed) {
        auto& info = sacInfo_[p.b->func];
        info.len = p.b->len;
        for (const auto& q : placed)
            if (q.b != p.b && q.at < p.at + p.b->len && p.at < q.at + q.b->len) info.shares.push_back(q.b->func);
        info.why = info.shares.empty() ? activeWith(p.b->func) : "";
    }
    if (sacOverlayLen_ >= total) {   // nothing shared
        sacOverlayLen_ = 0;
        for (auto& [f, info] : sacInfo_) info.shares.clear();
        return;
    }

    sacOverlaySaved_ = total - sacOverlayLen_;
    for (const auto& p : placed) {
        sacMoves_[p.b->obj].push_back({p.b->off, p.b->len, p.at, p.b->func});
        Logger::stream(LogLevel::DEBUG) << "SAC overlay: place " << p.b->func << " at " << p.at << " len " << p.b->len << "\n";
    }
    ln45info() << "SAC overlay: " << placed.size() << " functions, " << total
               << " bytes of storage in " << sacOverlayLen_ << " (" << sacOverlaySaved_
               << " saved)\n";
}

// 3.5 — Generate convention bridge thunks.
// Appended to mergedText_, symbol addresses updated for relocation patching.
void O45Linker::generateThunks() {
    if (thunkMode_ == THUNK_ERROR) return;

    // Collect unique (caller_conv, callee) pairs that need thunks
    struct ThunkNeed {
        std::string callee;
        bool callerIsZp;   // true = ZP caller → stack callee (z2s), false = stack caller → ZP callee (s2z)
    };
    std::map<std::string, ThunkNeed> needed; // key: thunk symbol name

    for (const auto& [caller, callees] : callGraph_) {
        for (const auto& callee : callees) {
            bool callerIsZp = false;
            if (!callNeedsThunk(caller, callee, callerIsZp)) continue;

            std::string prefix = callerIsZp ? "__thunk_z2s_" : "__thunk_s2z_";
            std::string thunkName = prefix + callee;
            if (!needed.count(thunkName)) {
                needed[thunkName] = {callee, callerIsZp};
            }
        }
    }

    // __thunk_s2z_<f> imported (#1335): a ZP function's address taken in
    // stack-convention code; a function in the stack convention is its own
    for (const auto& name : addrThunks_) {
        if (needed.count(name)) continue;
        std::string callee = name.substr(12);
        auto fa = funcAttrs_.find(callee);
        bool zp = fa != funcAttrs_.end() && (fa->second.flags & FUNC_FLAG_ZP_CONV) != 0;   // (as callNeedsThunk)
        if (zp) needed[name] = {callee, false};
    }

    if (needed.empty()) return;

    // ZP convention parameter block ($10-$2F, IRCodeGen: zeroPageStart $08 + 8)
    const uint8_t zpParamBase = 0x10;

    for (auto& [thunkName, need] : needed) {
        auto calleeIt = funcAttrs_.find(need.callee);
        uint8_t paramSize = (calleeIt != funcAttrs_.end()) ? calleeIt->second.paramSize : 0;
        auto calleeAddrIt = globalSymbols_.find(need.callee);
        if (calleeAddrIt == globalSymbols_.end()) continue;
        uint16_t calleeAddr = (uint16_t)calleeAddrIt->second;
        int calleeOvl = symOvl_.count(need.callee) && !ovlStubs_.count(need.callee) ? symOvl_[need.callee] : 0;
        auto wrapIt = zarWrapAt_.find(zarKey(calleeOvl, calleeAddr));   // (its base-page wrapper)
        if (wrapIt != zarWrapAt_.end()) calleeAddr = (uint16_t)wrapIt->second;

        uint32_t thunkAddr = textBase_ + (uint32_t)mergedText_.size();
        thunkAddresses_[thunkName] = thunkAddr;
        globalSymbols_[thunkName] = thunkAddr;

        if (!need.callerIsZp) {
            // Stack→ZP thunk (s2z): copy the stack arguments into the ZP parameter
            // block, then JMP to the callee (its RTS returns to the original caller).
            // The stack is reached through a pointer (TSX/TSY), not page-1 abs,X,
            // so it works with a 16-bit stack. Stack slots and ZP slots have the
            // same layout (at least 2 bytes per argument).
            int copy = paramSize;
            if (calleeIt != funcAttrs_.end()) {
                // Hand-written ZP routines declare their parameters with .zp_uses
                // (the addresses themselves, #360): copy up to the highest
                // parameter byte used
                const ZpMask& uses = calleeIt->second.zpUses;
                for (int addr = zpParamBase + 31; addr >= zpParamBase; addr--)
                    if (uses.test((unsigned)addr)) {
                        copy = std::max(copy, addr - zpParamBase + 1);
                        break;
                    }
            }
            mergedText_.push_back(0xBA);                           // TSX
            if (cpu6502_) { mergedText_.push_back(0xA0); mergedText_.push_back(0x01); }   // LDY #1 (the 6502's stack page)
            else mergedText_.push_back(0x0B);                      // TSY
            mergedText_.push_back(0x86); mergedText_.push_back(0x08);  // STX $08
            mergedText_.push_back(0x84); mergedText_.push_back(0x09);  // STY $09
            for (int i = 0; i < copy; i++) {
                mergedText_.push_back(0xA0);                       // LDY #(3+i): past the return address
                mergedText_.push_back((uint8_t)(3 + i));
                mergedText_.push_back(0xB1); mergedText_.push_back(0x08);  // LDA ($08),Y
                mergedText_.push_back(0x85);                       // STA zp
                mergedText_.push_back((uint8_t)(zpParamBase + i));
            }
            mergedText_.push_back(0x4C);                           // JMP callee
            mergedText_.push_back((uint8_t)(calleeAddr & 0xFF));
            mergedText_.push_back((uint8_t)(calleeAddr >> 8));
        } else {
            // ZP→Stack thunk (z2s): push the ZP parameters (highest first), JSR the
            // callee, drop them with PLA (correct for a 16-bit stack; X/Y/Z of the
            // result are untouched, A is saved), RTS.
            for (int i = paramSize - 1; i >= 0; i--) {
                mergedText_.push_back(0xA5);                       // LDA zp
                mergedText_.push_back((uint8_t)(zpParamBase + i));
                mergedText_.push_back(0x48);                       // PHA
            }
            mergedText_.push_back(0x20);                           // JSR callee
            mergedText_.push_back((uint8_t)(calleeAddr & 0xFF));
            mergedText_.push_back((uint8_t)(calleeAddr >> 8));
            if (paramSize > 0) {
                mergedText_.push_back(0x85); mergedText_.push_back(0x0E);  // STA $0E
                for (int i = 0; i < paramSize; i++) mergedText_.push_back(0x68);  // PLA
                mergedText_.push_back(0xA5); mergedText_.push_back(0x0E);  // LDA $0E
            }
            mergedText_.push_back(0x60);                           // RTS
        }
    }

    // Now build call-site overrides: for each object's JSR relocation that targets
    // a mismatched callee, record the thunk address to use instead.
    for (int objIdx = 0; objIdx < (int)objects_.size(); objIdx++) {
        const auto& input = objects_[objIdx];
        auto textRelocs = O45RelocDecoder::decode(input.obj.textRelocs);

        // Build function ranges for this object (same logic as buildCallGraph)
        struct FuncRange { std::string name; uint32_t startOff, endOff; };
        std::vector<FuncRange> funcs;
        for (const auto& exp : input.obj.exports) {
            if (exp.segmentId() == SEG_TEXT)
                funcs.push_back({exp.name, input.textOffset + exp.offset, 0});
        }
        std::sort(funcs.begin(), funcs.end(),
                  [](const FuncRange& a, const FuncRange& b) { return a.startOff < b.startOff; });
        uint32_t objTextEnd = input.textOffset + input.obj.tlen;
        for (size_t i = 0; i < funcs.size(); i++)
            funcs[i].endOff = (i + 1 < funcs.size()) ? funcs[i + 1].startOff : objTextEnd;

        for (int rIdx = 0; rIdx < (int)textRelocs.size(); rIdx++) {
            const auto& r = textRelocs[rIdx];
            if (r.type != R_WORD) continue;
            if (r.offset == 0 || r.offset - 1 >= input.obj.textBody.size()) continue;
            // (a tail call's JMP too, #615: the bridge is entered by the
            // jump and returns to the jumping function's caller; in an
            // object cc45 made: a hand-written JMP is a continuation)
            bool asmJmp = false;   // a hand-written object's JMP
            if (input.obj.textBody[r.offset - 1] == 0x4C) {
                bool isCc45 = false;
                for (const auto& exp : input.obj.exports)
                    if (exp.name == "cc45.mode_zp" || exp.name == "cc45.mode_stack") isCc45 = true;
                asmJmp = !isCc45;
            } else if (input.obj.textBody[r.offset - 1] != 0x20) continue;

            // Get callee name
            std::string callee;
            if (r.segment == SEG_EXTERNAL) {
                if (r.symbolIndex >= input.obj.imports.size()) continue;
                callee = input.obj.imports[r.symbolIndex].name;
            } else if (r.segment == SEG_TEXT) {
                if (r.symbolIndex >= input.obj.exports.size()) continue;
                callee = input.obj.exports[r.symbolIndex].name;
            } else continue;
            // (a hand-written JMP is a continuation, except into a function
            // cc45 compiled: a call, #753)
            if (asmJmp && funcMode(callee) < 0) continue;

            // Find caller
            uint32_t siteInMerged = input.textOffset + r.offset;
            std::string caller;
            for (const auto& fn : funcs) {
                if (siteInMerged >= fn.startOff && siteInMerged < fn.endOff) {
                    caller = fn.name;
                    break;
                }
            }
            if (caller.empty()) continue;

            bool callerIsZp = false;
            if (!callNeedsThunk(caller, callee, callerIsZp)) continue;

            std::string prefix = callerIsZp ? "__thunk_z2s_" : "__thunk_s2z_";
            std::string thunkName = prefix + callee;
            auto thunkIt = thunkAddresses_.find(thunkName);
            if (thunkIt != thunkAddresses_.end()) {
                callSiteOverrides_[{objIdx, rIdx}] = thunkIt->second;
            }
        }
    }
}

// =============================================================================
// Debug line map
// =============================================================================

void O45Linker::mergeLineMaps() {
    mergedLineMap_.clear();
    for (const auto& input : objects_) {
        if (input.obj.lineInfos.empty()) continue;
        for (const auto& li : input.obj.lineInfos) {
            std::string file;
            if (li.fileIndex < input.obj.lineFiles.size())
                file = input.obj.lineFiles[li.fileIndex];
            uint32_t addr = textAddrOf(input, li.textOffset);
            mergedLineMap_.push_back({addr, file, (int)li.line, input.ovlAt(li.textOffset)});
        }
    }
    // Sort by address (lines starting at one address keep their order)
    std::stable_sort(mergedLineMap_.begin(), mergedLineMap_.end(),
              [](const MergedLineEntry& a, const MergedLineEntry& b) { return a.address < b.address; });
}

// The program's debug information (#202), ln45 -g: <program>.dbg, JSON.
// Source files, the line table, functions, struct / union layouts and the
// variables at their final addresses (from the objects' OPT_LINEINFO,
// OPT_DEBUG_TYPES and OPT_DEBUG_VARS; doc/bin/ln45.md, "Debug file")
void O45Linker::writeDebugFile(std::ostream& out, const std::string& program) const {
    auto esc = [](const std::string& s) {
        std::string r = "\"";
        for (char c : s) {
            if (c == '"' || c == '\\') { r += '\\'; r += c; }
            else if ((unsigned char)c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", (unsigned char)c); r += b; }
            else r += c;
        }
        return r + "\"";
    };
    auto sym = [&](const char* n) -> std::string {
        auto it = globalSymbols_.find(n);
        return it == globalSymbols_.end() ? "null" : std::to_string(it->second);
    };
    auto ovlName = [&](int ovl) -> std::string {
        return ovl > 0 && ovl <= (int)ovlNames_.size() ? esc(ovlNames_[ovl - 1]) : "null";
    };
    // an object's segment offset at its place in the program, or -1 when
    // its section was dropped (a BSS / text offset no piece holds)
    auto segAddr = [&](const InputObject& in, const std::string& seg, uint32_t off, int& ovl) -> int64_t {
        ovl = 0;
        if (seg == "text") {
            if (!in.textRemaps.empty()) {
                bool held = false;
                for (const auto& r : in.textRemaps) held |= off >= r.srcOffset && off < r.srcOffset + r.srcLen;
                if (!held) return -1;
            }
            ovl = in.ovlAt(off);
            return textAddrOf(in, off);
        }
        if (seg == "data") return dataBase_ + in.dataOffset + off;
        if (seg == "bss") return bssBase_ + in.remapBssOffset(off);
        if (seg == "zp") return zpBase_ + in.zpOffset + off;
        return -1;
    };

    out << "{\n  \"format\": \"cc45-debug\",\n  \"version\": 1,\n  \"program\": " << esc(program) << ",\n";
    out << "  \"zp_page\": " << sym("__zp_page") << ",\n  \"zp_page_isr\": " << sym("__zp_page_isr") << ",\n";
    out << "  \"overlays\": [";
    for (size_t i = 0; i < ovlNames_.size(); i++)
        out << (i ? ", " : "") << "{\"name\": " << esc(ovlNames_[i]) << ", \"runs_at\": " << ovlBase_ << "}";
    out << "],\n";

    // objects and source files
    out << "  \"objects\": [";
    for (size_t i = 0; i < objects_.size(); i++) out << (i ? ", " : "") << esc(objects_[i].filename);
    out << "],\n";
    std::vector<std::string> files;
    std::map<std::string, size_t> fileIdx;
    for (const auto& e : mergedLineMap_)
        if (fileIdx.emplace(e.file, files.size()).second) files.push_back(e.file);
    out << "  \"files\": [";
    for (size_t i = 0; i < files.size(); i++) out << (i ? ",\n    " : "\n    ") << esc(files[i]);
    out << "\n  ],\n";

    // lines: [address, file, line, overlay], one where the line starts
    out << "  \"lines\": [";
    bool first = true;
    std::string prevFile;
    int prevLine = -1, prevOvl = -1;
    for (const auto& e : mergedLineMap_) {
        if (e.file == prevFile && e.line == prevLine && e.ovl == prevOvl) continue;
        out << (first ? "\n    " : ",\n    ") << "[" << e.address << ", " << fileIdx[e.file] << ", " << e.line;
        if (e.ovl) out << ", " << ovlName(e.ovl);
        out << "]";
        prevFile = e.file; prevLine = e.line; prevOvl = e.ovl;
        first = false;
    }
    out << "\n  ],\n";

    // types: one layout a name; a different layout of a name another object
    // already gave is NAME@object, and that object's types say so
    std::map<std::string, std::string> layouts;              // kind:NAME -> its entry (less the kind and name)
    std::vector<std::map<std::string, std::string>> renames(objects_.size());
    std::vector<std::pair<std::string, std::string>> typeOut; // key, entry
    for (size_t i = 0; i < objects_.size(); i++)
        for (const auto& t : objects_[i].obj.debugTypes) {
            std::istringstream ws(t);
            std::string kind, name;
            ws >> kind >> name;
            std::string key = kind + ":" + name, rest;
            std::getline(ws, rest);
            auto it = layouts.find(key);
            if (it == layouts.end()) { layouts[key] = rest; typeOut.push_back({key, rest}); continue; }
            if (it->second == rest) continue;
            std::string alt = key + "@" + std::to_string(i);
            renames[i][key] = alt;
            layouts[alt] = rest;
            typeOut.push_back({alt, rest});
        }
    auto retype = [&](size_t obj, const std::string& type) {
        std::string t = type;
        for (const auto& [from, to] : renames[obj]) {
            size_t p = t.find(from);
            if (p != std::string::npos && p + from.size() == t.size()) t = t.substr(0, p) + to;
        }
        return t;
    };
    std::map<std::string, size_t> typeObj;   // a renamed layout's object (its member types)
    for (size_t i = 0; i < renames.size(); i++)
        for (const auto& [from, to] : renames[i]) typeObj[to] = i;
    out << "  \"types\": {";
    first = true;
    for (const auto& [key, rest] : typeOut) {
        std::istringstream ws(rest);
        std::string size, m;
        ws >> size;
        out << (first ? "\n    " : ",\n    ") << esc(key) << ": {\"size\": " << size << ", \"members\": [";
        bool mfirst = true;
        while (ws >> m) {
            size_t at = m.find('@'), colon = m.find(':', at);
            if (at == std::string::npos || colon == std::string::npos) continue;
            std::string place = m.substr(at + 1, colon - at - 1), type = m.substr(colon + 1);
            auto ob = typeObj.find(key);
            if (ob != typeObj.end()) type = retype(ob->second, type);
            out << (mfirst ? "" : ", ") << "{\"name\": " << esc(m.substr(0, at));
            size_t dot = place.find('.');
            out << ", \"offset\": " << place.substr(0, dot);
            if (dot != std::string::npos) {
                size_t dot2 = place.find('.', dot + 1);
                out << ", \"bit\": " << place.substr(dot + 1, dot2 - dot - 1) << ", \"width\": " << place.substr(dot2 + 1);
            }
            out << ", \"type\": " << esc(type) << "}";
            mfirst = false;
        }
        out << "]}";
        first = false;
    }
    out << "\n  },\n";

    // functions and variables (a function's own, only when the function is
    // in the program: not one ln45 dropped)
    std::ostringstream funcs, vars;
    bool ffirst = true, vfirst = true;
    for (size_t i = 0; i < objects_.size(); i++) {
        const auto& in = objects_[i];
        std::set<std::string> present;
        for (const auto& v : in.obj.debugVars) {
            std::istringstream ws(v);
            std::string kind, name;
            ws >> kind >> name;
            if (kind == "func") present.insert(name);
        }
        std::vector<std::pair<int64_t, int64_t>> spans;   // its functions' code
        for (const auto& v : in.obj.debugVars) {
            std::istringstream ws(v);
            std::string kind;
            ws >> kind;
            if (kind == "srcfunc") continue;   // (below)
            if (kind == "func") {
                std::string name, loc;
                uint32_t len = 0;
                ws >> name >> loc >> len;
                size_t plus = loc.find('+');
                if (loc.rfind("seg:", 0) != 0 || plus == std::string::npos) continue;
                int ovl;
                int64_t a = segAddr(in, loc.substr(4, plus - 4), (uint32_t)std::stoul(loc.substr(plus + 1)), ovl);
                if (a < 0) continue;
                funcs << (ffirst ? "\n    " : ",\n    ") << "{\"name\": " << esc(name) << ", \"start\": " << a
                      << ", \"end\": " << a + len << ", \"overlay\": " << ovlName(ovl) << ", \"object\": " << i << "}";
                ffirst = false;
                spans.push_back({a, a + len});
                continue;
            }
            std::string scope, name, type, loc;
            ws >> scope >> name >> type >> loc;
            if (scope != "-" && !present.count(scope)) continue;
            std::string where = "null";
            size_t plus = loc.find('+');
            if (loc.rfind("seg:", 0) == 0 && plus != std::string::npos) {
                int ovl;
                int64_t a = segAddr(in, loc.substr(4, plus - 4), (uint32_t)std::stoul(loc.substr(plus + 1)), ovl);
                if (a >= 0) where = "{\"addr\": " + std::to_string(a) + "}";
            } else if (loc.rfind("imp:", 0) == 0) {
                std::string n = loc.substr(4);
                long add = 0;
                if (plus != std::string::npos) { add = std::stol(loc.substr(plus + 1)); n = loc.substr(4, plus - 4); }
                auto it = globalSymbols_.find(n);
                if (it != globalSymbols_.end()) where = "{\"addr\": " + std::to_string(it->second + add) + "}";
            } else if (loc.rfind("abs:$", 0) == 0) {
                where = "{\"addr\": " + std::to_string(std::stoul(loc.substr(5), nullptr, 16)) + "}";
            } else if (loc.rfind("zp:$", 0) == 0) {
                where = "{\"zp\": " + std::to_string(std::stoul(loc.substr(4), nullptr, 16)) + "}";
            } else if (loc.rfind("frame:", 0) == 0) {
                where = "{\"frame\": " + loc.substr(6) + "}";
            } else if (loc.rfind("reg:", 0) == 0) {
                where = "{\"reg\": " + esc(loc.substr(4)) + "}";
            }
            vars << (vfirst ? "\n    " : ",\n    ") << "{\"kind\": " << esc(kind) << ", \"scope\": "
                 << (scope == "-" ? "null" : esc(scope)) << ", \"name\": " << esc(name) << ", \"type\": "
                 << esc(retype(i, type)) << ", \"location\": " << where << ", \"object\": " << i << "}";
            vfirst = false;
        }
        // A function given by its source lines (basic45 -g's procs, #1201):
        // "srcfunc NAME FIRST LAST FILE", the code of lines FIRST..LAST of FILE
        // in this object: a function for each run of them (by address, to the
        // next line of other code, or the end of the function they are in),
        // entered by a jump (a GOSUB), not a JSR: "entry": "gosub"
        std::vector<MergedLineEntry> own;
        for (const auto& v : in.obj.debugVars) {
            if (v.rfind("srcfunc ", 0) != 0) continue;
            std::istringstream ws(v.substr(8));
            std::string name, file;
            int first = 0, last = 0;
            if (!(ws >> name >> first >> last)) continue;
            std::getline(ws, file);
            if (!file.empty() && file[0] == ' ') file.erase(0, 1);
            if (own.empty()) {
                for (const auto& li : in.obj.lineInfos)
                    own.push_back({textAddrOf(in, li.textOffset),
                                   li.fileIndex < in.obj.lineFiles.size() ? in.obj.lineFiles[li.fileIndex] : "",
                                   (int)li.line, in.ovlAt(li.textOffset)});
                std::stable_sort(own.begin(), own.end(),
                                 [](const MergedLineEntry& a, const MergedLineEntry& b) { return a.address < b.address; });
            }
            auto mine = [&](const MergedLineEntry& e) { return e.file == file && e.line >= first && e.line <= last; };
            for (size_t k = 0; k < own.size();) {
                if (!mine(own[k])) { k++; continue; }
                size_t j = k;
                while (j < own.size() && mine(own[j]) && own[j].ovl == own[k].ovl) j++;
                int64_t start = own[k].address, end = -1;
                if (j < own.size()) end = own[j].address;
                else
                    for (const auto& [a, b] : spans) if (start >= a && start < b) end = b;
                if (end > start)
                    funcs << (ffirst ? "\n    " : ",\n    ") << "{\"name\": " << esc(name) << ", \"start\": " << start
                          << ", \"end\": " << end << ", \"overlay\": " << ovlName(own[k].ovl) << ", \"object\": " << i
                          << ", \"entry\": \"gosub\"}";
                ffirst = ffirst && !(end > start);
                k = j;
            }
        }
    }
    out << "  \"functions\": [" << funcs.str() << "\n  ],\n";
    // the program's global symbols (the linker's own and the objects'
    // exports; not the cc45.* markers): __exit, __stack_top, plain labels
    out << "  \"symbols\": {";
    first = true;
    for (const auto& [name, addr] : globalSymbols_) {
        if (name.rfind("cc45.", 0) == 0) continue;
        out << (first ? "\n    " : ",\n    ") << esc(name) << ": " << addr;
        first = false;
    }
    out << "\n  },\n";
    // (#1235) the call graph: each routine's calls and its worst-case stack and base-page use
    out << "  \"callgraph\": [";
    first = true;
    auto list = [&](const std::vector<std::string>& v) {
        std::string r = "[";
        for (size_t k = 0; k < v.size(); k++) r += (k ? ", " : "") + esc(v[k]);
        return r + "]";
    };
    for (const auto& r : routineUses()) {
        out << (first ? "\n    " : ",\n    ") << "{\"name\": " << esc(r.name) << ", \"addr\": "
            << (r.addr >= 0 ? std::to_string(r.addr) : "null") << ", \"calls\": " << list(r.calls)
            << ", \"tail_calls\": " << list(r.tailCalls);
        if (r.anyPointer) out << ", \"calls_any_pointer\": true";
        if (!r.pointerSigs.empty()) out << ", \"calls_pointers\": " << list(r.pointerSigs);
        if (r.addressTaken) out << ", \"address_taken\": true";
        if (r.measured) {
            out << ", \"stack\": " << (r.use.stackKnown ? std::to_string(r.use.stack) : "null");
            if (!r.use.stackKnown) out << ", \"stack_why\": " << esc(r.use.stackWhy);
            out << ", \"zp\": " << (r.use.zpKnown ? std::to_string(r.use.zp) : "null");
            if (!r.use.zpWhy.empty()) out << ", \"zp_why\": " << esc(r.use.zpWhy);
            if (!r.use.partial.empty())
                out << ", \"partial\": " << list(std::vector<std::string>(r.use.partial.begin(), r.use.partial.end()));
        }
        out << "}";
        first = false;
    }
    out << "\n  ],\n";
    out << "  \"variables\": [" << vars.str() << "\n  ]\n}\n";
}

// =============================================================================
// Map file output
// =============================================================================

void O45Linker::writeMap(std::ostream& out) const {
    // --- Memory layout ---
    out << "Linker Map\n";
    out << "==========\n\n";

    out << "Memory Layout\n";
    out << "-------------\n";
    auto printSeg = [&](const char* name, uint32_t base, uint32_t len) {
        if (len == 0) return;
        out << strprintf("  %-6s $%04X - $%04X  (%u bytes)\n",
                 name, base, base + len - 1, len);
    };
    printSeg("TEXT", textBase_, (uint32_t)mergedText_.size());
    printSeg("DATA", dataBase_, (uint32_t)mergedData_.size());
    printSeg("BSS", bssBase_, mergedBssLen_);
    if (sacOverlayLen_ > 0) {
        std::string buf;
        buf = strprintf("  (SAC overlay $%04X - $%04X, %u bytes; %u saved by sharing)\n",
                 bssBase_ + sacOverlayOffset_, bssBase_ + sacOverlayOffset_ + sacOverlayLen_ - 1,
                 sacOverlayLen_, sacOverlaySaved_);
        out << buf;
    }
    if (zarTotal_ > 0) {
        std::string buf;
        buf = strprintf("  (base-page blocks $%02X - $%02X, %u bytes; %u asked for by %zu functions)\n",
                 zarLo_, zarLo_ + zarUsed_ - 1, zarUsed_, zarTotal_, zarOffset_.size());
        out << buf;
    }
    uint32_t zpSegLen = zpSegAt_ >= 0 ? mergedZpLen_ : 0, zpVarLen = zpVarTotal_ - zpSegLen;
    if (zpVarLen > 0) {
        out << strprintf("  (__zp variables $%02X - $%02X, %u bytes, %zu variables)\n",
                 zarHi_ - zpVarLen, zarHi_ - 1, zpVarLen, zpVarAddr_.size());
    }
    for (const auto& [n, sec] : sections_) {
        std::string buf;
        size_t nv = 0;
        for (const auto& [sym, v] : sectVars_) nv += v.section == n;
        if (sec.size && sec.code)
            buf = strprintf("  %-6s $%04X - $%04X  (section %s, %u bytes: %u of code, %zu variables)\n", "SECT",
                     sec.addr, sec.addr + sec.size - 1, n.c_str(), sec.size, sec.code, nv);
        else if (sec.size)
            buf = strprintf("  %-6s $%04X - $%04X  (section %s, %u bytes, %zu variables)\n", "SECT", sec.addr,
                     sec.addr + sec.size - 1, n.c_str(), sec.size, nv);
        else
            buf = strprintf("  %-6s $%04X          (section %s, empty)\n", "SECT", sec.addr, n.c_str());
        out << buf;
    }
    printSeg("ZP", zpBase_, mergedZpLen_);
    if (zpSegLen > 0) {
        out << strprintf("  (in the program's base page: $%02X - $%02X)\n",
                 (unsigned)zpSegAt_, (unsigned)(zpSegAt_ + zpSegLen - 1));
    }
    // code overlays: where they run, and where each is kept in far memory
    // (bank, then the address in the bank)
    auto far = [](uint32_t a) {
        char b[24];
        snprintf(b, sizeof(b), "bank %X $%04X", a >> 16, a & 0xFFFF);
        return std::string(b);
    };
    if (!ovlNames_.empty()) {
        std::string buf;
        if (ovlSize_)
            buf = strprintf("  %-6s $%04X - $%04X  (%zu %s, %s)\n", "OVL", ovlBase_, ovlBase_ + ovlSize_ - 1,
                     ovlNames_.size(), ovlNames_.size() == 1 ? "overlay" : "overlays",
                     ovlMap_ ? "mapped: MAP points this window at each" : "copied here by DMA when called");
        else   // (__bank variables only: nothing runs there)
            buf = strprintf("  %-6s (%zu kept in far memory, no code: no region)\n", "OVL", ovlNames_.size());
        out << buf;
        if (underHi_) {   // (#944)
            buf = strprintf("  %-6s $%04X - $%04X  (resident code under the window: %u bytes, %u padding; "
                            "none of it runs while an overlay is mapped)\n", "UNDER", (unsigned)underLo_,
                            (unsigned)underHi_ - 1, (unsigned)std::min(underCode_, underHi_ - underLo_), (unsigned)underPad_);
            out << buf;
        }
        for (size_t i = 0; i < ovlNames_.size(); i++) {
            uint32_t len = (uint32_t)ovlText_[i].size();
            buf = strprintf("    %-14s kept in %s - $%04X  (%u bytes%s)\n", ovlNames_[i].c_str(),
                     far(ovlAt_[i]).c_str(), (ovlAt_[i] + (len ? len - 1 : 0)) & 0xFFFF, len,
                     ovlData_[i] ? "; __bank variables, never run" : "");
            out << buf;
        }
        for (size_t r = 0; r < ovlFiles_.size(); r++) {
            uint32_t first = ovlFileRange_[r].first;
            if (first >= 0x8000000)
                buf = strprintf("    (file %s, %zu bytes, loaded into %s at start, copied to attic RAM $%07X)\n",
                         ovlFileNameOf(r).c_str(), ovlFiles_[r].size(),
                         far(((uint32_t)ovlStaging_ << 16) | (first & 0xFFFF)).c_str(), first);
            else
                buf = strprintf("    (file %s, %zu bytes, loaded into %s at start)\n",
                         ovlFileNameOf(r).c_str(), ovlFiles_[r].size(), far(first).c_str());
            out << buf;
        }
    }
    out << "\n";

    if (!discardedObjects_.empty()) {
        out << "Discarded Library Members (nothing live references them)\n";
        out << "--------------------------\n";
        for (const auto& n : discardedObjects_) out << "  " << n << "\n";
        out << "\n";
    }
    if (!discardedSectionNames_.empty()) {
        uint32_t total = 0;
        for (const auto& d : discardedSections_) total += d.bytes;
        out << "Discarded Sections (" << discardedSectionNames_.size() << ", " << total << " bytes of text and data)\n";
        out << "------------------\n";
        for (const auto& n : discardedSectionNames_) out << "  " << n << "\n";
        out << "\n";
    }

    // --- Per-object contributions ---
    out << "Object Files\n";
    out << "------------\n";
    for (const auto& input : objects_) {
        out << "  " << input.filename;
        if (input.ovl) out << "  [overlay " << ovlNames_[input.ovl - 1] << "]";
        if (ltoInputs_.count(input.filename)) out << "  (lto)";   // (its code generated at link time)
        out << "\n";
        std::string buf;
        // an object whose text went to several places (__far code): a line per chunk
        bool split = false;
        for (const auto& r : input.textRemaps) if (r.ovl != input.ovl) split = true;
        if (input.obj.tlen > 0 && split) {
            for (const auto& r : input.textRemaps) {
                if (!r.srcLen) continue;
                if (isDataOvl(r.ovl)) {
                    // __bank(n) variables: where they are kept
                    uint32_t kept = ovlAt_[r.ovl - 1] + r.destOffset;
                    buf = strprintf("    BANK  %s - $%04X  (%u bytes of __bank variables)\n",
                             far(kept).c_str(), (kept + r.srcLen - 1) & 0xFFFF, r.srcLen);
                } else if (r.ovl) {
                    uint32_t start = ovlBase_ + r.destOffset, kept = ovlAt_[r.ovl - 1] + r.destOffset;
                    buf = strprintf("    TEXT  $%04X - $%04X  (%u bytes; overlay %s, kept in %s - $%04X)\n",
                             start, start + r.srcLen - 1, r.srcLen, ovlNames_[r.ovl - 1].c_str(), far(kept).c_str(),
                             (kept + r.srcLen - 1) & 0xFFFF);
                } else {
                    uint32_t start = textBase_ + r.destOffset;
                    buf = strprintf("    TEXT  $%04X - $%04X  (%u bytes)\n", start, start + r.srcLen - 1, r.srcLen);
                }
                out << buf;
            }
        } else if (input.obj.tlen > 0 && input.ovl) {
            uint32_t start = ovlBase_ + input.textOffset, kept = ovlAt_[input.ovl - 1] + input.textOffset;
            buf = strprintf("    TEXT  $%04X - $%04X  (%u bytes; kept in %s - $%04X)\n",
                     start, start + input.obj.tlen - 1, input.obj.tlen, far(kept).c_str(),
                     (kept + input.obj.tlen - 1) & 0xFFFF);
            out << buf;
        } else if (input.obj.tlen > 0) {
            uint32_t start = textBase_ + input.textOffset;
            buf = strprintf("    TEXT  $%04X - $%04X  (%u bytes)\n",
                     start, start + input.obj.tlen - 1, input.obj.tlen);
            out << buf;
        }
        if (input.obj.dlen > 0) {
            uint32_t start = dataBase_ + input.dataOffset;
            buf = strprintf("    DATA  $%04X - $%04X  (%u bytes)\n",
                     start, start + input.obj.dlen - 1, input.obj.dlen);
            out << buf;
        }
        if (input.bssKeptLen > 0) {
            uint32_t start = bssBase_ + input.bssOffset;
            buf = strprintf("    BSS   $%04X - $%04X  (%u bytes)\n",
                     start, start + input.bssKeptLen - 1, input.bssKeptLen);
            out << buf;
        }
        if (input.obj.zlen > 0) {
            uint32_t start = zpBase_ + input.zpOffset;
            buf = strprintf("    ZP    $%04X - $%04X  (%u bytes)\n",
                     start, start + input.obj.zlen - 1, input.obj.zlen);
            out << buf;
        }
    }
    out << "\n";

    // --- Symbols sorted by address ---
    out << "Symbols (by address)\n";
    out << "--------------------\n";

    // Build address-sorted list
    std::vector<std::pair<uint32_t, std::string>> sorted;
    sorted.reserve(globalSymbols_.size());
    for (const auto& [name, addr] : globalSymbols_) {
        auto o = symOvl_.find(name);
        if (o != symOvl_.end() && o->second && !ovlStubs_.count(name)) continue;   // (Overlay Symbols)
        sorted.push_back({addr, name});
    }
    std::sort(sorted.begin(), sorted.end());

    for (const auto& [addr, name] : sorted) {
        std::string buf;
        auto srcIt = symbolSource_.find(name);
        auto weakIt = symbolWeak_.find(name);
        const char* weakTag = (weakIt != symbolWeak_.end() && weakIt->second) ? " [weak]" : "";
        buf = strprintf("  $%04X  %-30s %s%s",
                 addr, name.c_str(),
                 srcIt != symbolSource_.end() ? srcIt->second.c_str() : "",
                 weakTag);
        out << buf;

        // Append function attributes if present
        auto attrIt = funcAttrs_.find(name);
        if (attrIt != funcAttrs_.end()) {
            const auto& fa = attrIt->second;
            out << "  [";
            // ZP mask formatter
            out << "uses:" << fa.zpUses.str();       // (the addresses, #360)
            out << " clob:" << fa.zpClobbers.str();
            out << " rel:" << fa.zpRelease.str();
            std::string regs;
            if (fa.regClobbers & 0x01) regs += 'A';
            if (fa.regClobbers & 0x02) regs += 'X';
            if (fa.regClobbers & 0x04) regs += 'Y';
            if (fa.regClobbers & 0x08) regs += 'Z';
            out << " regs:" << (regs.empty() ? "-" : regs);
            out << "]";
        }
        // the stub of a function in a code overlay
        if (ovlStubs_.count(name)) {
            auto o = symOvl_.find(name);
            auto ra = realAddr_.find(name);
            if (o != symOvl_.end() && o->second && ra != realAddr_.end())
            {
                out << strprintf("  [stub: overlay %s, $%04X]", ovlNames_[o->second - 1].c_str(), ra->second);
            }
        }

        // Append transitive clobbers if different from direct
        auto transIt = transitiveClobbers_.find(name);
        if (transIt != transitiveClobbers_.end() && attrIt != funcAttrs_.end()) {
            const auto& tc = transIt->second;
            const auto& fa = attrIt->second;
            if (tc.zpClobbers != fa.zpClobbers || tc.regClobbers != fa.regClobbers) {
                out << " (trans: clob:" << tc.zpClobbers.str();
                std::string regs;
                if (tc.regClobbers & 0x01) regs += 'A';
                if (tc.regClobbers & 0x02) regs += 'X';
                if (tc.regClobbers & 0x04) regs += 'Y';
                if (tc.regClobbers & 0x08) regs += 'Z';
                out << " regs:" << (regs.empty() ? "-" : regs) << ")";
            }
        }

        out << "\n";
    }

    // The code overlays' symbols: where they run (the same addresses for every
    // overlay) and where they are kept
    if (!ovlNames_.empty()) {
        out << "\nOverlay Symbols\n";
        out << "---------------\n";
        for (size_t i = 0; i < ovlNames_.size(); i++) {
            std::vector<std::pair<uint32_t, std::string>> os;
            for (const auto& [n, k] : symOvl_)
                if (k == (int)i + 1 && n.rfind("cc45.", 0) != 0 && realAddr_.count(n))
                    os.push_back({realAddr_.at(n), n});
            std::sort(os.begin(), os.end());
            out << "  overlay " << ovlNames_[i] << " (" << far(ovlAt_[i]) << ")\n";
            for (const auto& [a, n] : os) {
                std::string buf, stub;
                auto srcIt = symbolSource_.find(n);
                auto st = ovlStubs_.find(n);
                if (st != ovlStubs_.end()) stub = strprintf("  (stub $%04X)", st->second);
                // (a __bank variable's address is where it is kept, #349)
                buf = strprintf("    $%04X  %-30s %-14s %s%s\n", a, n.c_str(),
                         far(isDataOvl((int)i + 1) ? a : ovlAt_[i] + (a - ovlBase_)).c_str(),
                         srcIt != symbolSource_.end() ? srcIt->second.c_str() : "", stub.c_str());
                out << buf;
            }
        }
    }

    // Call graph section
    if (!callGraph_.empty()) {
        out << "\nCall Graph\n";
        out << "----------\n";
        for (const auto& [caller, callees] : callGraph_) {
            out << "  " << caller << " ->";
            for (const auto& callee : callees) {
                out << " " << callee;
            }
            out << "\n";
        }
    }

    // (#1235) each routine's worst-case stack and base-page use, its callees'
    // included ("+": at least: a call outside the program or through a pointer
    // not followed, a base-page access indexed by X or Y)
    if (!routineUses().empty()) {
        out << "\nStack and Base Page\n";
        out << "-------------------\n";
        size_t w = 0;
        for (const auto& r : routineUses()) w = std::max(w, r.name.size());
        for (const auto& r : routineUses()) {
            if (!r.measured) continue;
            std::string plus = r.use.partial.empty() ? "" : "+";
            out << "  " << r.name << std::string(w + 2 - r.name.size(), ' ') << "stack "
                << (r.use.stackKnown ? std::to_string(r.use.stack) + plus : "?") << "  zp "
                << (r.use.zpKnown ? std::to_string(r.use.zp) + plus : "?");
            if (!r.use.stackKnown) out << "  (stack: " << r.use.stackWhy << ")";
            else if (!r.use.zpKnown) out << "  (zp: " << r.use.zpWhy << ")";
            out << "\n";
        }
    }

    // What the -vv log says of calls through pointers and of the base page
    // (#595): the same lines, for a build that links against this program
    if (!mapPointerCalls_.empty()) {
        out << "\nCalls Through Pointers\n";
        out << "----------------------\n";
        for (const auto& l : mapPointerCalls_) out << "  " << l << "\n";
    }
    if (!mapBasePage_.empty()) {
        out << "\nBase Page\n";
        out << "---------\n";
        for (const auto& l : mapBasePage_) {
            out << "  " << l << "\n";
            // (#248) the blocks a function's shares its bytes with: functions
            // never active at the same time, or saved and restored around calls
            const std::string tag = "base-page block: ";
            if (l.rfind(tag, 0) != 0) continue;
            std::string f = l.substr(tag.size(), l.find(' ', tag.size()) - tag.size());
            auto fo = zarOffset_.find(f);
            if (fo == zarOffset_.end()) continue;
            std::string with;
            for (const auto& [g, gat] : zarOffset_)
                if (g != f && zarSize_.count(f) && zarSize_.count(g) && gat < fo->second + zarSize_.at(f) &&
                    fo->second < gat + zarSize_.at(g))
                    with += (with.empty() ? "" : ", ") + g;
            if (!with.empty()) out << "    shares its bytes with " << with << "\n";
            if (zarWrapped_.count(f)) out << "    its calls save and restore the bytes it shares with functions active with it\n";
        }
    }
    // (#248) each static-allocation function's block: where it is, the
    // functions whose blocks share its bytes (never active at the same time),
    // or why it has bytes of its own
    if (!sacInfo_.empty()) {
        out << "\nStatic Allocation\n";
        out << "-----------------\n";
        for (const auto& [f, info] : sacInfo_) {
            auto a = globalSymbols_.find(f + "__ar");
            out << "  " << f;
            if (a != globalSymbols_.end()) out << strprintf(" at $%04X", a->second);
            out << " len " << info.len;
            if (!info.shares.empty()) {
                out << ", shares its bytes with ";
                for (size_t i = 0; i < info.shares.size(); i++) out << (i ? ", " : "") << info.shares[i];
            } else {
                out << ", bytes of its own: " << info.why;
            }
            out << "\n";
        }
    }

    // Source line map section — one entry per unique file:line (first address only)
    if (!mergedLineMap_.empty()) {
        out << "\nSource Lines\n";
        out << "------------\n";
        std::set<std::pair<std::string, int>> seen;
        for (const auto& entry : mergedLineMap_) {
            if (entry.ovl) continue;   // (Overlay Lines)
            auto key = std::make_pair(entry.file, entry.line);
            if (seen.insert(key).second) {
                out << strprintf("  $%04X  %s:%d\n",
                         entry.address, entry.file.c_str(), entry.line);
            }
        }
        // (the overlays' lines run at the same addresses: one list per overlay)
        bool header = false;
        seen.clear();
        for (size_t i = 0; i < ovlNames_.size(); i++) {
            bool first = true;
            for (const auto& entry : mergedLineMap_) {
                if (entry.ovl != (int)i + 1) continue;
                if (!seen.insert(std::make_pair(entry.file, entry.line)).second) continue;
                if (!header) { out << "\nOverlay Lines\n-------------\n"; header = true; }
                if (first) { out << "  overlay " << ovlNames_[i] << " (" << far(ovlAt_[i]) << ")\n"; first = false; }
                out << strprintf("    $%04X  %s:%d\n", entry.address, entry.file.c_str(), entry.line);
            }
        }
    }
}

// The linked code as the __budget walker follows it (BudgetCheck.hpp): the
// resident text, each section's code, each code overlay's; the routines'
// names, the C lines and loops' bounds the objects record (per: their
// OPT_BUDGET records decoded), and their budgets' markers
void O45Linker::budgetInput(const std::vector<budget::ObjectBudgets>& per, budget::Input& in) const {
    in.linked = true;
    in.segments.push_back({"text", textBase_, &mergedText_, nullptr});
    for (size_t k = 0; k < sectCode_.size(); k++) {
        auto it = sections_.find(sectCodeNames_[k]);
        in.segments.push_back({"sect." + sectCodeNames_[k], it != sections_.end() ? it->second.addr : 0, &sectCode_[k], nullptr});
    }
    for (size_t k = 0; k < ovlText_.size(); k++)
        in.segments.push_back({"ovl." + std::to_string(k + 1), isDataOvl((int)k + 1) ? 0xFFFFFFFFu : ovlBase_, &ovlText_[k], nullptr});
    in.lines.resize(in.segments.size());

    // an offset of an object's text: its place and the offset there (false:
    // not linked, a section dropped)
    auto place = [&](const InputObject& ob, uint32_t off, int& seg, uint32_t& at) {
        if (!ob.textRemaps.empty()) {
            bool kept = false;
            for (const auto& r : ob.textRemaps)
                if (off >= r.srcOffset && off < r.srcOffset + r.srcLen) kept = true;
            if (!kept) return false;
        } else if (off >= ob.obj.textBody.size()) {
            return false;
        }
        int sect = ob.sectAt(off), ovl = ob.ovlAt(off);
        if (isDataOvl(ovl)) return false;
        seg = sect >= 0 ? 1 + sect : ovl > 0 ? 1 + (int)sectCode_.size() + ovl - 1 : 0;
        uint32_t addr = textAddrOf(ob, off);
        const auto& g = in.segments[seg];
        if (addr < g.base || addr - g.base >= g.body->size()) return false;
        at = addr - g.base;
        return true;
    };

    for (size_t i = 0; i < objects_.size(); i++) {
        const InputObject& ob = objects_[i];
        // (the code of another object: no C line of the budget's)
        auto mark = [&](uint32_t off) {
            int seg;
            uint32_t at;
            if (place(ob, off, seg, at)) in.lines[seg].emplace(at, -1);
        };
        if (ob.textRemaps.empty()) mark(0);
        for (const auto& r : ob.textRemaps) mark(r.srcOffset);
    }
    for (size_t i = 0; i < objects_.size(); i++)
        for (const auto& exp : objects_[i].obj.exports) {
            int seg;
            uint32_t at;
            if (exp.segmentId() == SEG_TEXT && exp.name.find('.') == std::string::npos &&
                place(objects_[i], exp.offset, seg, at)) {
                // (of the names at one place the shortest: _f, not _f__sac)
                auto& n = in.names[{seg, at}];
                if (n.empty() || exp.name.size() < n.size()) n = exp.name;
            }
        }
    for (size_t i = 0; i < objects_.size(); i++) {
        const InputObject& ob = objects_[i];
        const auto& b = per[i];
        for (uint32_t off : b.selfModified) {
            int seg;
            uint32_t at;
            if (place(ob, off, seg, at)) in.selfModified.insert({seg, at});
        }
        for (const auto& [off, n] : b.bounds) {
            int seg;
            uint32_t at;
            if (place(ob, off, seg, at)) in.bounds[{seg, at}] = n;
        }
        for (const auto& [off, n] : b.fill) {
            int seg;
            uint32_t at;
            if (place(ob, off, seg, at)) in.fill[{seg, at}] = n;
        }
        if (b.markers.empty()) continue;
        for (const auto& [off, line] : b.lines) {
            int seg;
            uint32_t at;
            if (place(ob, off, seg, at)) in.lines[seg][at] = line;
        }
        for (auto m : b.markers) {
            int seg;
            uint32_t at;
            if (!place(ob, m.off, seg, at)) continue;   // (its code not linked)
            m.seg = seg;
            m.off = at;
            std::vector<uint32_t> ends;
            for (uint32_t e : m.ends) {
                int es;
                uint32_t ea;
                if (place(ob, e, es, ea) && es == seg) ends.push_back(ea);
                else if (e > 0 && place(ob, e - 1, es, ea) && es == seg) ends.push_back(ea + 1);   // (the end of its chunk)
            }
            m.ends = ends;
            in.markers.push_back(m);
        }
    }
}

const std::vector<O45Linker::RoutineUse>& O45Linker::routineUses() const {
    if (routineUsesDone_) return routineUses_;
    routineUsesDone_ = true;
    std::set<std::string> names;
    for (const auto& [f, attr] : funcAttrs_)   // (a function's _f__sac body is _f's)
        if (f.size() <= 5 || f.compare(f.size() - 5, 5, "__sac") != 0 || !funcAttrs_.count(f.substr(0, f.size() - 5)))
            names.insert(f);
    for (const auto& [from, tos] : callGraph_) {
        names.insert(from);
        names.insert(tos.begin(), tos.end());
    }
    // calls through pointers, as the -vv log and the map say them
    std::map<std::string, std::vector<std::string>> sigs;
    std::set<std::string> any, taken;
    for (const auto& l : mapPointerCalls_) {
        const std::string head = "call graph: ";
        if (l.rfind(head, 0) != 0) continue;
        std::string rest = l.substr(head.size());
        size_t p;
        if (rest.rfind("address of ", 0) == 0) {
            std::string t = rest.substr(11);
            taken.insert(t.substr(0, t.find(' ')));
        } else if ((p = rest.find(" calls through any pointer")) != std::string::npos) {
            any.insert(rest.substr(0, p));
        } else if ((p = rest.find(" calls through pointers ")) != std::string::npos) {
            sigs[rest.substr(0, p)].push_back(rest.substr(p + 24));
        }
    }
    // the walker's input (the objects' loops' bounds and C lines), and where each routine starts
    std::vector<budget::ObjectBudgets> per(objects_.size());
    for (size_t i = 0; i < objects_.size(); i++) {
        std::vector<std::vector<uint8_t>> recs;
        for (const auto& o : objects_[i].obj.options)
            if (o.type == OPT_BUDGET) recs.push_back(o.data);
        if (!recs.empty() && !budget::decode(recs, per[i])) per[i] = budget::ObjectBudgets{};
    }
    budget::Input in;
    budgetInput(per, in);
    in.markers.clear();   // (the budgets are checkBudgets')
    std::map<std::string, std::pair<int, uint32_t>> at;
    for (const auto& [place, n] : in.names) at.emplace(n, place);
    std::vector<std::pair<std::string, std::pair<int, uint32_t>>> routines;
    for (const auto& n : names) {
        RoutineUse r;
        r.name = n;
        auto g = globalSymbols_.find(n);
        if (g != globalSymbols_.end()) r.addr = g->second;
        auto cg = callGraph_.find(n);
        if (cg != callGraph_.end())
            for (const auto& to : cg->second) (tailOnlyEdges_.count({n, to}) ? r.tailCalls : r.calls).push_back(to);
        r.anyPointer = any.count(n) > 0;
        r.addressTaken = taken.count(n) > 0;
        if (sigs.count(n)) r.pointerSigs = sigs[n];
        auto a = at.find(n);
        if (a != at.end()) {
            r.measured = true;
            routines.push_back({n, a->second});
        }
        routineUses_.push_back(r);
    }
    const auto uses = budget::usage(in, routines);
    size_t u = 0;
    for (auto& r : routineUses_)
        if (r.measured && u < uses.size()) r.use = uses[u++];
    return routineUses_;
}

// =============================================================================
// __budget (#773): the budgets whose paths leave their object (OPT_BUDGET),
// followed through the linked code (BudgetCheck.hpp). The results are kept
// (budgetErrors(), budgetNoteList()): ln45 reports them after the link
// =============================================================================
void O45Linker::checkBudgets() {
    budgetErrors_.clear();
    budgetNoteList_.clear();
    std::vector<budget::ObjectBudgets> per(objects_.size());
    bool any = false;
    for (size_t i = 0; i < objects_.size(); i++) {
        std::vector<std::vector<uint8_t>> recs;
        for (const auto& o : objects_[i].obj.options)
            if (o.type == OPT_BUDGET) recs.push_back(o.data);
        if (recs.empty()) continue;
        if (!budget::decode(recs, per[i])) {
            budgetErrors_.push_back("ln45: error: " + objects_[i].filename + ": malformed __budget record (OPT_BUDGET)");
            continue;
        }
        any = any || !per[i].markers.empty();
    }
    if (!any) return;   // (only loops' bounds: no budget)

    budget::Input in;
    budgetInput(per, in);
    budget::Result r = budget::run(in, budgetNotes_);
    budgetErrors_.insert(budgetErrors_.end(), r.errors.begin(), r.errors.end());
    budgetNoteList_ = r.notes;
}
