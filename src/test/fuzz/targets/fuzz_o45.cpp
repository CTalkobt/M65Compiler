// Fuzz target (#1099): the .o45 reader, and the IR record in an object
// (OPT_IR payloads, as ln45, nm45 --ir and objdump45 --ir read them)
#include "fuzz_common.hpp"
#include "IRSerializer.hpp"
#include "O45Reader.hpp"
#include "O45Types.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::vector<uint8_t> bytes(data, data + size);
    O45File obj;
    std::string err;
    if (!O45Reader::read(bytes, obj, err)) return 0;
    std::vector<std::vector<uint8_t>> ir;
    for (const auto& o : obj.options)
        if (o.type == OPT_IR) ir.push_back(o.data);
    std::vector<uint8_t> rec = o45DecodeIr(ir);
    if (!rec.empty()) {
        irser::Record r;
        irser::read(rec, r, err);
    }
    return 0;
}
