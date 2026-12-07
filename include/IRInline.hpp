#pragma once
// Inlining on the IR (#1056, link-time code generation's stage B7): ln45 has
// only the modules' IR, not their syntax trees (cc45 inlines by lowering the
// callee's tree again, IRBuilder), so a small function from another file is
// spliced into its caller's IR here. doc/architecture/link-time-codegen.md
#include "IR.hpp"
#include <map>
#include <string>

namespace ir {

// Whether callee, a function of module m, can be inlined into another
// module's code: small (at most maxSize instructions, NOPs not counted),
// nothing that ties it to its own frame or file (inline asm, a computed goto,
// a nested function, va_start, a trampoline, a file-static symbol or a string
// literal of m, a call of itself), not an interrupt handler, naked, variadic,
// far, banked, in a section or compiled as written. why: the reason, when not
bool crossInlinable(const Module& m, const Function& callee, int maxSize, std::string* why = nullptr);

// The symbol a global operand names: "_s" of "_s+2" or "_s-1" (a member of
// a struct or an element at a constant offset, foldGlobalOffsetAccess), #1084
std::string operandSymbol(const std::string& name);

// Inlines, in caller, every direct call (call / call_void of a global) of a
// function in callees: its blocks copied in with vregs and labels of the
// caller's own, its parameters stored from the arguments, its returns copied
// to the call's result and branched to the code after the call. The copied
// instructions keep their own source lines; their callLoc is the call's (the
// outermost one when it was inlined itself). Calls in the inlined code are
// not inlined in turn. Returns the number of calls inlined
int inlineCalls(Function& caller, const std::map<std::string, const Function*>& callees);

}  // namespace ir
