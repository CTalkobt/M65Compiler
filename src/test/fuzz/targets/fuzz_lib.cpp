// Fuzz target (#1099): the .lib archive reader (ar45, ln45, objdump45) and
// each member as an object
#include "fuzz_common.hpp"
#include "O45Archive.hpp"
#include "O45Reader.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::vector<uint8_t> bytes(data, data + size);
    Ar45Archive ar;
    std::string err;
    if (!Ar45Reader::read(bytes, ar, err)) return 0;
    for (const auto& m : ar.members) {
        O45File obj;
        O45Reader::read(m.data, obj, err);
    }
    return 0;
}
