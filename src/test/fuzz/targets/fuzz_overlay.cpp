// Fuzz target (#1099): ln45's overlay description (.ovd) as objdump45 and
// nm45 open it, and each overlay's code from it (no code file: the
// description's directory does not exist)
#include "fuzz_common.hpp"
#include "O45OverlayFile.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::vector<uint8_t> bytes(data, data + size);
    O45OverlayFile f;
    std::string err;
    if (!O45OverlayFile::open("/nonexistent-fuzz45/p.ovd", bytes, f, err)) return 0;
    for (size_t i = 0; i < f.overlays.size(); i++) f.code(i);
    return 0;
}
