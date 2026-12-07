// The toolchain build (#1026): a hash of the tree's sources, made by the
// Makefile (obj/buildid.h). cc45 writes it in an object's IR record and ln45
// regenerates code only from a record of its own build: two builds are never
// assumed to make the same code from the same IR.
#include "BuildId.hpp"
#include "buildid.h"

const char* toolchainBuildId() { return TOOLCHAIN_BUILD_ID; }
