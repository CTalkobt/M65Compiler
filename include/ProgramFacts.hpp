#pragma once
// What ln45 knows of the whole program when it generates an object's code
// from its IR (link-time code generation, #1026; doc/architecture/
// link-time-codegen.md B.6). Plain data, so any tool can include it to show
// it; computing and printing it are the back end's (cc45cg::).
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

// A function's variable that can be kept in its base-page block (#1052):
// what cc45cg::zpCandidates finds in the IR, and a cc45.zc.* record says
struct ZpCandidate {
    std::string fn, sym;      // the function, the variable's storage symbol
    uint32_t size = 0;        // bytes
    bool ptr = false;         // a pointer
    uint32_t uses = 0;        // its mentions in the IR
    uint32_t derefs = 0;      // the loads and stores through it
};

struct ProgramFacts {
    // B3 (#1052): each function's base-page block, chosen for exactly this
    // link (ln45's greedy pass over the candidates, the area the only
    // limit): its variables' storage symbols (<f>__local_N, <f>__param_x).
    // A function listed takes exactly these (none: no block); one not listed
    // keeps cc45's own rule
    std::map<std::string, std::set<std::string>> zpBlocks;

    // B6 (#1055): each function's calling convention (true: the ZP
    // convention), from its object's attributes (every input, with IR or
    // not). A direct call to one of them is made in its convention: no thunk
    std::map<std::string, bool> zpConv;

    // for the report only (ln45 --lto-report; the code does not read them):
    // each candidate's estimated saving in bytes of code (chosen or not),
    // the area the choice had ($80-$F1 less the register pool and the __zp
    // variables) and, after the link, where each block went and its size
    std::map<std::string, uint32_t> zpValue;
    uint32_t zpAreaStart = 0, zpAreaBytes = 0;
    std::map<std::string, std::pair<uint32_t, uint32_t>> zpPlaced;   // function -> address, bytes
    // the calls the machine code bridged with a thunk (caller, callee), made
    // in the callee's convention by the code generated from IR
    std::set<std::pair<std::string, std::string>> convCalls;
    // B7 (#1056): the calls inlined at link time (caller, callee from another
    // object), each pair once however many calls it had; how many calls
    std::set<std::pair<std::string, std::string>> inlinedCalls;
    // B5 (#1054): the functions with IR on a call cycle across objects that
    // would use static allocation: generated with a stack frame, as cc45
    // gives one to a function on a cycle within a file
    std::set<std::string> frameFns;
    int inlinedCount = 0;
    // #1086: an -Os object's calls not inlined because its code would grow:
    // (object, callee, bytes more with it inlined)
    std::vector<std::tuple<std::string, std::string, int>> inlineDeclined;
    // #1104: the work the link did: the objects with IR, how often their code
    // was generated (the base-page rounds and B5's frames generate it again)
    // and measured (-Os inlining, #1086), the rounds, the seconds spent
    // generating and in link-time code generation altogether
    int ltoObjects = 0, generations = 0, sizeTrials = 0, rounds = 0;
    double generateSeconds = 0, ltoSeconds = 0;
};
