#pragma once
// ln45's link-time code generation (#1051, #1052; doc/architecture/link-time-codegen.md):
// an object with an IR record (cc45's, OPT_IR) of this toolchain build has
// its code generated again from the IR, with what ln45 knows of the whole
// program (ProgramFacts), and assembled as ca45 -c assembles it.
#include "Ca45Object.hpp"
#include "IRSerializer.hpp"
#include "ProgramFacts.hpp"
#include <cstdint>
#include <memory>
#include <ostream>
#include <string>
#include <vector>

namespace lto {

struct Stats {
    int regenerated = 0;                // objects whose code was generated again
    std::vector<std::string> otherBuild;   // objects whose record another build wrote (linked as compiled)
};

// #1104: the code generation a link did, for ln45 --lto-report (counted from
// the start of the process)
struct Work {
    int generations = 0;      // objects' code generated and assembled (each round counts again)
    int sizeTrials = 0;       // -Os objects generated and assembled to measure an inlining (#1086)
    double seconds = 0;       // spent generating and assembling, both kinds (waiting for the workers, #1110)
};
Work& work();

enum class Outcome { NO_RECORD, REGENERATED, OTHER_BUILD, FAILED };

// An object's record, read once, its code generated from it as often as the
// link needs (the base-page rounds)
struct Unit {
    std::string name;                   // the object (a library member: lib(member))
    irser::Record record;
    ca45obj::Settings settings;         // ca45's, as cc45 ran it for the object
};

// data: an object's bytes. REGENERATED: unit holds its record (generate makes
// the code); NO_RECORD / OTHER_BUILD: nothing to generate; FAILED: why, in diag
Outcome load(const std::string& name, const std::vector<uint8_t>& data, Unit& unit, std::ostream& diag);
// load's second half: the record's stream (o45DecodeIr's). anyBuild: a
// record of another toolchain build used too (fuzz_lto: its code generated)
Outcome loadRecord(const std::string& name, const std::vector<uint8_t>& stream, Unit& unit, std::ostream& diag,
                   bool anyBuild = false);

// B7 (#1056): inlines, in each unit whose record allows it (linkInlineSize),
// the calls of small functions another unit defines (ir::crossInlinable, at
// most that unit's linkInlineSize IR instructions; a name two units define,
// a weak one or a struct method is left). Code stays in its overlay: only
// between objects of the same overlay (or both resident), and none from an
// object in farObjects (ln45 --far-object: names or symbols, as ln45 matches
// them). The units' modules are changed; facts gets what was inlined.
// Returns the number of calls inlined
int inlineAcross(std::vector<Unit*>& units, ProgramFacts& facts, const std::vector<std::string>& farObjects = {});

// The base-page candidates of the unit's functions (cc45cg::zpCandidates:
// what its cc45.zc.* records say, from the IR). false: why, in diag
bool candidates(const Unit& unit, std::vector<ZpCandidate>& out, std::ostream& diag);

// The object of the code generated from the unit's IR with the facts
// (nullptr: as cc45 made it). false: why, in diag
bool generate(const Unit& unit, const ProgramFacts* facts, std::vector<uint8_t>& out, std::ostream& diag);

// Every unit's object (made[u]: generate's), in worker processes at once
// (#1110: CC45_LTO_JOBS=N, else one per core); the same bytes as one after
// another. false: why, in diag (each unit that failed, in order)
bool generateAll(const std::vector<const Unit*>& units, const ProgramFacts* facts,
                 std::vector<std::vector<uint8_t>>& made, std::ostream& diag);

}  // namespace lto
