// Fuzz target (#1099): pack45's decoder on the PC (ln45 --pack-overlays'
// overlay files, objdump45 / nm45 reading them)
#include "fuzz_common.hpp"
#include "Pack45.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::vector<uint8_t> bytes(data, data + size), out;
    uint32_t dest = 0;
    std::string err;
    pack45::unpack(bytes, out, &dest, &err);
    return 0;
}
