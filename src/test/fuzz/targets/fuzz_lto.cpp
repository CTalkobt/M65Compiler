// Fuzz target (#1114): ln45's link-time code generation on an IR record, the
// record as o45DecodeIr gives it. Its toolchain build is not checked
// (loadRecord's anyBuild), so a record that reads is validated, its base-page
// candidates found and its code generated and assembled, as ln45 does for
// one of its own build
#include "fuzz_common.hpp"
#include "LtoRegen.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::vector<uint8_t> stream(data, data + size);
    std::ostringstream diag;
    fuzz45::Quiet q;
    lto::Unit unit;
    if (lto::loadRecord("fuzz.o45", stream, unit, diag, true) != lto::Outcome::REGENERATED) return 0;
    std::vector<ZpCandidate> cands;
    if (!lto::candidates(unit, cands, diag)) return 0;
    std::vector<uint8_t> out;
    lto::generate(unit, nullptr, out, diag);
    return 0;
}
