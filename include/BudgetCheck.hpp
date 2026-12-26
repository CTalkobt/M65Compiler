#pragma once
// __budget(cycles = n, bytes = n, exact) (#773): the check of the limits on
// the code emitted.
//
// cc45 marks a budgeted function with .budget 0, cycles, bytes, exact, line,
// column, "file" after its .proc, and a budgeted block with .budget N, ...
// before its code and .endbudget N after it. Once a segment's bytes and relocations are
// final (O45Emitter, so ln45's link-time code generation is checked too),
// every path from a marker is followed through the machine code: to an
// .endbudget of its number, or to a return. Its cycles are the longest
// path's (CpuCycles.hpp, 40 MHz; an unknown page crossing counted), its bytes
// the instructions the paths reach (the code of what it calls not counted).
// A call adds the callee's longest path.
//
// stack = n: the most bytes a path puts below the stack pointer it starts
// with (pushes; a call's return address and its callee's most; cc45's frame,
// tsx txa sec sbc #n ... tax txs, and its epilogue, tay txs tys), loops as for
// the cycles (one that pushes more than it pulls each time round needs its
// bound). zp = n: the base-page bytes the instructions read or write, their
// callees' too. total_bytes = n: the bytes of the instructions the paths reach
// and of every routine they call, shared or not, each once (a call outside the
// program, the ROM's, adds none). All three always maximums; a call to a library helper that
// returns after a list following its jsr (__sac_args, __zp_args, __f32cpy,
// __f32cpz's forms) goes on after the list, in every walk; the list's bytes
// count in the call's.
//
// ca45 follows the calls into code of its own object. A budget whose paths
// call or jump into another object (another file, the library) is left to
// ln45: the object carries it (OPT_BUDGET, O45Types.hpp), and ln45 follows
// its paths through the linked program (O45Linker::checkBudgets).
// A loop needs a bound: .loopbound N before its first instruction (cc45
// puts one on each loop it counts: for, while, do; N: the most times that instruction
// runs each time the loop is entered). A loop takes at most (N - 1) times
// its longest way round, plus its longest way out. Loops are found as the
// machine code's natural loops (a jump back to an instruction that every
// path to it passes). A loop with no bound, and a jump or call through a
// pointer or to an address outside the program, are errors that say so.
//
// exact: ca45 pads the code (pad(), below) after its optimizer, then lays it
// out again. With cycles, every path is made as long as the longest: the
// shorter way from each conditional branch gets NOPs (a taken way: the branch
// turned round, over the NOPs and a bra to where it went), then the start the
// rest. 19 cycles or more: a delay loop (php phx ldx #n, dex bne *-1, plx plp:
// 14 + 5n cycles in 9 bytes, nothing changed), the rest NOPs before it. With bytes, the gap after the code's last instruction is filled (a
// function that cannot run on into it), else NOPs at the start, or a bra
// over the filler. A loop needs its exact number of times (.loopbound N,
// exact: its test its only way out): its ways round are evened, and its ways
// out, so that it takes (N - 1) times the one plus the other. The check then
// wants every path, and the bytes, exactly at the limit.
//
// A call into another object (another file, the library) in an exact cycles
// budget (#1185): ca45 records in each object the time of each routine it
// exports whose paths it can follow (OPT_CALLTIME: the shortest and longest,
// from its first instruction to its return; else why not), and reads those of
// the objects and libraries named by --call-times=FILE (cc45 names the
// standard library). A call to one whose time is fixed takes that time when
// the padding is planned; ln45's check after the link has the last word.
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

class AssemblerParser;
struct O45Reloc;

namespace budget {

// a loop's bound that is its exact number of times (.loopbound N, exact): its top bit
constexpr uint32_t kExactBound = 0x80000000u;

struct Segment {
    std::string name;                        // the assembler's segment (ln45: the code's place)
    uint32_t base = 0;                       // its address
    const std::vector<uint8_t>* body = nullptr;
    const std::vector<O45Reloc>* relocs = nullptr;   // offsets within body
};

// A budget: where its code starts, and (a block) where it ends
struct Marker {
    int seg = 0;
    uint32_t off = 0;
    std::vector<uint32_t> ends;              // offsets in seg of its .endbudget (a block)
    long cycles = 0, bytes = 0;
    long stack = 0, zp = 0;                  // the most stack bytes, base-page bytes (0: no limit)
    long total = 0;                          // total_bytes: the most bytes of its code and its callees' (0: no limit)
    bool exact = false;
    long line = 0, column = 1;
    std::string file;
    uint32_t ownEnd = 0xFFFFFFFF;            // (ca45, exact's padding) the end of its function's code in seg
    long id = 0;                             // (ca45) its .budget's id (0: none)
};

// A routine's time (OPT_CALLTIME): its paths' cycles, from its first
// instruction to its return (not the jsr's); not known: why
struct CallTime {
    std::string name;
    bool known = false;
    long lo = 0, hi = 0;
    std::string why;
};

struct Input {
    std::vector<Segment> segments;
    std::vector<std::string> imports;        // (ca45: the names of external relocations)
    std::vector<Marker> markers;
    std::vector<std::map<uint32_t, int>> lines;   // per segment: an offset -> its C line (0: a function's entry, -1: none)
    std::set<std::pair<int, uint32_t>> selfModified;   // instructions a store writes into (sta lbl+1)
    std::map<std::pair<int, uint32_t>, uint32_t> bounds;   // a loop's first instruction -> .loopbound N (| kExactBound)
    std::map<std::pair<int, uint32_t>, uint32_t> fill;     // filler bytes (exact's): where, how many
    std::set<std::pair<int, uint32_t>> padLabels;          // (ca45) the labels pad() made: reached only by its branch
    std::map<std::pair<int, uint32_t>, std::string> names;   // the routines' names, where they start (ca45: its procs')
    bool linked = false;                     // ln45: the program linked, an operand where it goes (no relocations)
    std::map<std::string, CallTime> callTimes;   // (ca45, exact's padding) routines of other objects, by name
};

// A routine's worst-case use (ln45 -g's call graph, #1235): the most stack
// bytes its paths put below the stack pointer, its callees' included, and the
// base-page bytes they read or write. Followed leniently: a call outside the
// program (the ROM's) or through a pointer counts its return address only, a
// jump there ends the path, a base-page access indexed by X or Y counts its
// operand's byte; each such shortcut is in partial (the values are then at
// least these). Not known: why (recursion, a loop pushing more than it pulls
// with no bound, the stack pointer set...)
struct Usage {
    std::string name;
    bool stackKnown = false, zpKnown = false;
    long stack = 0, zp = 0;
    std::string stackWhy, zpWhy;
    std::set<std::string> partial;
};

struct Result {
    std::vector<std::string> errors;         // "file:line:col: error: ..."
    std::vector<std::string> notes;          // (with notes: each budget met)
    std::vector<size_t> deferred;            // (ca45) the markers whose paths leave the object: for ln45
};

Result run(const Input& in, bool notes);

// ca45: the markers of the parser's statements checked. Errors are thrown as
// AsmDiagnostics; with parser.reportBudget each budget's values are added to
// the parser's warnings as notes. A budget whose paths leave the object is
// returned, with the line map, for the object (O45Emitter: OPT_BUDGET); so
// are the loops' bounds and the self-modified instructions of every object,
// for budgets elsewhere that call into it
struct Deferred {
    std::vector<Marker> markers;             // seg: an index into the segments given
    std::vector<std::map<uint32_t, int>> lines;
    std::set<std::pair<int, uint32_t>> selfModified;
    std::map<std::pair<int, uint32_t>, uint32_t> bounds;
    std::map<std::pair<int, uint32_t>, uint32_t> fill;
};
Deferred check(AssemblerParser& parser, const std::vector<Segment>& segments, const std::vector<std::string>& imports);

// OPT_BUDGET records: an object's deferred budgets, their offsets in its text
std::vector<std::vector<uint8_t>> encode(const std::vector<Marker>& markers, const std::map<uint32_t, int>& lines,
                                         const std::set<uint32_t>& selfModified, const std::map<uint32_t, uint32_t>& bounds,
                                         const std::map<uint32_t, uint32_t>& fill);
struct ObjectBudgets {
    std::vector<Marker> markers;             // seg unused: the object's text
    std::map<uint32_t, int> lines;
    std::set<uint32_t> selfModified;
    std::map<uint32_t, uint32_t> bounds;
    std::map<uint32_t, uint32_t> fill;
};
bool decode(const std::vector<std::vector<uint8_t>>& records, ObjectBudgets& out);

// exact (ca45): what pad() puts in, the code as it is now. Before: cycles of
// NOPs before the instruction at off, on the way that runs on into it (after
// a conditional branch). Taken: the branch at off turned round over cycles of
// NOPs and a bra to where it went. Entry: bytes (fill: their filler, from that
// index on) before the instruction at off, after its label: on every path to it.
struct Pad {
    enum Kind { Before, Taken, Entry, Fill } kind = Before;
    int seg = 0;
    uint32_t off = 0;
    long cycles = 0;
    std::vector<uint8_t> bytes;              // (Entry, Fill; Before, Taken: their NOPs)
    int fillFrom = -1;                       // (Entry) the bytes from here on: filler
    std::vector<std::pair<uint32_t, uint32_t>> loops;   // delay loops in bytes: a dex's offset, its exact times
    bool start = false;                      // (Entry) a budget's start padding, marker its .budget's
    long marker = 0;                         // id: before the first .budget after that one when one
                                             // comes before the instruction (a block in it, #1159)
};
std::vector<Pad> plan(const Input& in, std::vector<std::string>& errors);

// The times of the routines starting at the places given (name, segment, offset)
std::vector<CallTime> times(const Input& in, const std::vector<std::pair<std::string, std::pair<int, uint32_t>>>& routines);
// each routine's Usage (a routine: its name, its segment and offset)
std::vector<Usage> usage(const Input& in, const std::vector<std::pair<std::string, std::pair<int, uint32_t>>>& routines);

// OPT_CALLTIME records, and back (false: malformed)
std::vector<std::vector<uint8_t>> encodeTimes(const std::vector<CallTime>& times);
bool decodeTimes(const std::vector<uint8_t>& record, std::vector<CallTime>& out);

// ca45: the times of the routines the object exports (its text's), for OPT_CALLTIME
std::vector<CallTime> routineTimes(AssemblerParser& parser, const std::vector<Segment>& segments,
                                   const std::vector<std::string>& imports, const std::vector<std::string>& exports);

// ca45, after pass 2: the exact budgets' code padded (a round: the parser's
// statements changed, laid out again by the caller while it returns true)
bool pad(AssemblerParser& parser, const std::vector<Segment>& segments, const std::vector<std::string>& imports);

}  // namespace budget
