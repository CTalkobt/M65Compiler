// Fuzz target (#1099): the IR deserializer (IRSerializer.cpp) on its own,
// the record as o45DecodeIr gives it
#include "fuzz_common.hpp"
#include "IRSerializer.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::vector<uint8_t> bytes(data, data + size);
    irser::Record r;
    std::string err;
    irser::read(bytes, r, err);
    return 0;
}
