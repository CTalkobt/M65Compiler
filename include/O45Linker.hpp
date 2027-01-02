#pragma once
#include "ProgramFacts.hpp"
#include <vector>
#include <string>
#include <set>
#include <map>
#include "BudgetCheck.hpp"
#include <cstdint>
#include <iostream>
#include "O45Types.hpp"
#include "O45Reader.hpp"
#include "O45Writer.hpp"
#include "O45Archive.hpp"

// Decodes a raw relocation byte stream (as stored in O45File::textRelocs/dataRelocs)
// back into a list of high-level O45Reloc entries.
class O45RelocDecoder {
public:
    static std::vector<O45Reloc> decode(const std::vector<uint8_t>& raw);
};

// Linker for .o45 relocatable object files.
//
// Usage:
//   O45Linker linker;
//   linker.addObject("main.o45", mainObj);
//   linker.addObject("math.o45", mathObj);
//   linker.setTextBase(0x2000);
//   std::string err;
//   auto binary = linker.link(err);
//
class O45Linker {
public:
    // Parameter specialization: tracks parameters that are ALWAYS constant
    struct SpecializedParam {
        bool isConstant = false;
        int64_t value = 0;
    };

    // Specialization pattern: vector of constant parameter values
    using SpecializationPattern = std::vector<int64_t>;

    // Add an object file to the link. Order matters for segment layout.
    void addObject(const std::string& filename, const O45File& obj);

    // Add a library archive. Members are selectively pulled in to resolve
    // undefined symbols. May be called multiple times; resolution iterates
    // until no new symbols are satisfied.
    void addLibrary(const std::string& filename, const Ar45Archive& lib);

    // Set the base addresses for merged segments.
    // If not set, text starts at 0x0000.
    void setTextBase(uint32_t addr) { textBase_ = addr; }
    void setDataBase(uint32_t addr) { dataBase_ = addr; dataBaseSet_ = true; }
    // Address of the image's first byte: the text base, or the data base
    // when -d puts the data below the text
    uint32_t imageBase() const { return imageBase_; }
    void setBssBase(uint32_t addr)  { bssBase_ = addr; bssBaseSet_ = true; }
    void setZpBase(uint32_t addr)   { zpBase_ = addr; zpBaseSet_ = true; }

    // Link all objects and return the final binary.
    // Returns empty vector on error (with errorMsg set).
    // If isPrg is true, prepends a 2-byte load address header.
    std::vector<uint8_t> link(std::string& errorMsg, bool isPrg = false);

    // After a successful link, retrieve the global symbol map (name -> final address).
    const std::map<std::string, uint32_t>& getSymbolMap() const { return globalSymbols_; }

    // After a successful link, retrieve function attributes (name -> O45FuncAttr).
    const std::map<std::string, O45FuncAttr>& getFuncAttrs() const { return funcAttrs_; }

    // After a successful link, retrieve the call graph (caller -> set of callees).
    const std::map<std::string, std::set<std::string>>& getCallGraph() const { return callGraph_; }
    // after a link: each function's convention (true: ZP; its .func_flags),
    // and the calls bridged with a thunk (caller, callee) (LTO B6, #1055)
    std::set<std::string> recursiveSacFunctions() const;   // B5 (#1054): SAC functions on a call cycle
    std::map<std::string, bool> funcConventions() const;
    std::set<std::pair<std::string, std::string>> thunkedCalls() const;

    // After a successful link, retrieve transitive clobber sets (name -> merged O45FuncAttr).
    const std::map<std::string, O45FuncAttr>& getTransitiveClobbers() const { return transitiveClobbers_; }

    // After a successful link, retrieve parameter specialization info.
    // Maps function name → parameter index → (isConstant, value)
    const std::map<std::string, std::map<int, SpecializedParam>>& getSpecializedParams() const {
        return specializedParams_;
    }

    // Phase 52: After a successful link, retrieve function specialization analysis
    const std::map<std::string, SpecializationAnalysis>& getSpecializationAnalysis() const {
        return specializationAnalysis_;
    }

    // Phase 53: Get specializations recommended for generation
    // Returns map of function name → patterns to specialize
    std::map<std::string, std::vector<SpecializationPattern>> getRecommendedSpecializations() const;

    // Phase 53: Write specialization report for compiler/debugging
    void writeSpecializationReport(std::ostream& out) const;

    // Phase 54: Get call routing analysis for all functions
    const std::map<std::string, CallRoutingAnalysis>& getCallRoutingAnalysis() const {
        return callRoutingAnalysis_;
    }

    // Phase 54: Write call routing report for debugging
    void writeCallRoutingReport(std::ostream& out) const;

    // Phase 55: Get inlining candidates for a function
    std::vector<InliningCandidate> getInliningCandidates(const std::string& funcName) const;

    // Phase 55: Write inlining report for debugging
    void writeInliningReport(std::ostream& out) const;

    // Phase 56: Generate dispatcher stubs for multi-specialization cases
    void generateDispatchers();

    // Phase 56: Get dispatcher analysis for a function
    const std::map<std::string, DispatcherAnalysis>& getDispatcherAnalysis() const {
        return dispatcherAnalysis_;
    }

    // Phase 56: Write dispatcher report for debugging
    void writeDispatcherReport(std::ostream& out) const;

    // Phase 57: Emit dispatcher assembly code
    std::string emitDispatcherAssembly() const;

    // Phase 57: Generate assembly for a specific dispatcher stub
    std::string emitDispatcherStub(const DispatcherStub& stub) const;

    // Phase 58: Integrate dispatcher assembly into link output
    void integrateDispatcherAssembly();

    // Phase 58: Get dispatcher assembly output for emission
    const std::string& getDispatcherAssemblyOutput() const {
        return dispatcherAssemblyOutput_;
    }

    // Phase 59: Get count of dispatcher stubs emitted
    int getDispatcherStubsEmitted() const {
        return dispatcherStubsEmitted_;
    }

    // Phase 59: Emit dispatcher assembly to output
    void emitDispatcherAssemblyOutput();

    // Phase 60: Write dispatcher assembly to file
    bool writeDispatcherAssemblyFile(const std::string& filepath, std::string& errorMsg);

    // Phase 60: Get dispatcher assembly file path
    const std::string& getDispatcherAssemblyFilePath() const {
        return dispatcherAssemblyFilePath_;
    }

    // Phase 61: Assemble dispatcher assembly file with ca45
    bool assembleDispatcherFile(const std::string& ca45Path, std::string& errorMsg);

    // Phase 61: Get dispatcher object file path
    const std::string& getDispatcherObjectFilePath() const {
        return dispatcherObjectFilePath_;
    }

    // Phase 61: Get count of dispatchers assembled
    int getDispatchersAssembled() const {
        return dispatchersAssembled_;
    }

    // Phase 62: Re-link with dispatcher object
    bool relinkWithDispatcher(std::string& errorMsg, bool isPrg = false);

    // Phase 62: Get dispatcher linking status
    bool isDispatcherLinked() const {
        return dispatcherLinked_;
    }

    // Phase 62: Get dispatcher binary output
    const std::vector<uint8_t>& getDispatcherBinary() const {
        return dispatcherBinary_;
    }

    // Phase 63: Verify dispatcher symbol resolution
    bool verifyDispatcherSymbols(std::string& report);

    // Phase 63: Get dispatcher symbol verification count
    int getDispatcherSymbolsVerified() const {
        return dispatcherSymbolsVerified_;
    }

    // Phase 63: Check if all dispatcher symbols resolved
    bool areAllDispatcherSymbolsResolved() const {
        return allDispatcherSymbolsResolved_;
    }

    // Phase 65: Generate dispatcher execution report
    std::string generateDispatcherReport();

    // Phase 66: Calculate dispatcher optimization metrics
    struct OptimizationMetrics {
        int estimatedCodeSavings = 0;        // Bytes saved by specialization
        float compressionRatio = 0.0f;       // (original - optimized) / original
        int dispatcherOverhead = 0;          // Dispatcher stub code size
        float netSavings = 0.0f;             // Total - overhead
        int callOptimizationCount = 0;       // Calls that benefit from routing
        float optimizedCallsPercent = 0.0f;  // Percentage of calls optimized
    };
    OptimizationMetrics calculateOptimizationMetrics();

    // Phase 67: Dispatcher performance benchmarking
    struct BenchmarkResult {
        std::string programName;             // Program being benchmarked
        int baselineSize = 0;                // Size without optimizations
        int optimizedSize = 0;               // Size with dispatcher + specializations
        int codeSizeReduction = 0;           // Bytes saved
        float compressionPercent = 0.0f;     // Percentage reduction
        int dispatcherCodeSize = 0;          // Bytes for dispatcher stubs
        int specializedVersionsCount = 0;    // Count of specialized versions
        int routableCallsCount = 0;          // Calls that use specialization
        float overheadRatio = 0.0f;          // Dispatcher overhead / savings ratio
        bool worthOptimizing = false;        // Recommendation (overhead < 50% of savings)
    };
    BenchmarkResult generateBenchmarkResult(const std::string& programName);

    // Phase 68: Generate benchmark report with recommendations
    std::string generateBenchmarkReport(const BenchmarkResult& result);

    // Phase 69: Multi-program benchmark comparison
    struct BenchmarkComparison {
        std::vector<BenchmarkResult> results;     // All benchmark results
        float avgCompressionPercent = 0.0f;       // Average compression across programs
        float avgOverheadRatio = 0.0f;            // Average overhead ratio
        int totalBaselineSize = 0;                // Total baseline bytes
        int totalOptimizedSize = 0;               // Total optimized bytes
        int totalSavings = 0;                     // Total bytes saved
        int bestProgram = -1;                     // Index of best compression
        int worstProgram = -1;                    // Index of worst compression
        int recommendedCount = 0;                 // Programs recommended for optimization
        float recommendationRatio = 0.0f;         // Percentage recommended
    };
    BenchmarkComparison compareBenchmarks(const std::vector<BenchmarkResult>& results);
    std::string generateComparisonReport(const BenchmarkComparison& comparison);

    // Phase 70: Export benchmark results to files
    bool exportBenchmarkResult(const BenchmarkResult& result, const std::string& filepath);
    bool exportComparisonReport(const BenchmarkComparison& comparison, const std::string& filepath);
    std::string exportBenchmarkJSON(const BenchmarkResult& result);
    std::string exportComparisonJSON(const BenchmarkComparison& comparison);

    // Phase 71: Dispatcher pipeline final status report
    std::string generateDispatcherPipelineSummary();

    // Phase 72: Performance regression detection
    struct RegressionAnalysis {
        std::string programName;             // Program name
        float baselineCompression = 0.0f;    // Previous compression %
        float currentCompression = 0.0f;     // Current compression %
        float compressionDelta = 0.0f;       // Change (positive = improvement)
        int baselineCodeSize = 0;            // Previous code size
        int currentCodeSize = 0;             // Current code size
        int codeSizeDelta = 0;               // Change in bytes
        bool isRegression = false;           // Compression got worse
        float regressionPercent = 0.0f;      // Magnitude of regression
        std::string status;                  // "IMPROVED", "REGRESSED", "STABLE"
    };
    RegressionAnalysis detectRegression(const BenchmarkResult& baseline,
                                        const BenchmarkResult& current);
    std::string generateRegressionReport(const RegressionAnalysis& analysis);

    // Phase 73: Automated optimization tuning
    struct TuningRecommendation {
        std::string parameterName;           // Parameter to tune
        std::string currentValue;            // Current setting
        std::string recommendedValue;        // Suggested setting
        float expectedImprovement = 0.0f;    // Expected % improvement
        std::string rationale;               // Why this tuning helps
        int priority = 0;                    // 1=high, 2=medium, 3=low
    };
    struct TuningAnalysis {
        std::vector<TuningRecommendation> recommendations;  // All recommendations
        float totalExpectedImprovement = 0.0f;              // Sum of improvements
        int highPriorityCount = 0;                          // Tunings marked high priority
        bool shouldTune = false;                            // Recommend tuning
    };
    TuningAnalysis analyzeTuningOpportunities(const BenchmarkResult& result,
                                              const OptimizationMetrics& metrics);
    std::string generateTuningReport(const TuningAnalysis& analysis);

    // Phase 74: Cross-program optimization orchestration
    struct OptimizationPattern {
        std::string patternName;             // Pattern identifier
        int occurrenceCount = 0;             // How many programs have it
        float averageImprovement = 0.0f;     // Average benefit across programs
        std::vector<std::string> programs;   // Programs exhibiting pattern
        std::string recommendation;          // What to do about this pattern
    };
    struct CrossProgramAnalysis {
        std::vector<OptimizationPattern> commonPatterns;    // Shared patterns
        float averageCompressionPercent = 0.0f;             // Average across all
        int programsAnalyzed = 0;                           // Total programs
        float aggregatedSavingsPotential = 0.0f;            // Total bytes saveable
        std::string deploymentStrategy;                     // Unified strategy
        int patternsFound = 0;                              // Number of patterns
    };
    CrossProgramAnalysis orchestrateOptimizations(const std::vector<BenchmarkResult>& results,
                                                  const std::vector<OptimizationMetrics>& metrics);
    std::string generateOrchestrationReport(const CrossProgramAnalysis& analysis);

    // Phase 75: Runtime profiling integration
    struct RuntimeProfile {
        std::string programName;             // Program being profiled
        float actualCompressionPercent = 0.0f;  // Measured compression
        float estimatedCompressionPercent = 0.0f;  // Predicted compression
        float compressionAccuracy = 0.0f;    // Accuracy % (actual/estimated)
        int actualCodeSize = 0;              // Measured code size
        int executionTimeMs = 0;             // Execution time in milliseconds
        float performanceGainPercent = 0.0f; // Measured performance gain
        bool validatesEstimate = false;      // Estimate was accurate
        std::string feedbackAction;          // Improvement recommendation
    };
    RuntimeProfile integrateRuntimeProfile(const BenchmarkResult& estimate,
                                          int actualCodeSize, int executionTimeMs);
    std::string generateProfileReport(const RuntimeProfile& profile);

    // Query if a specific parameter is specialized (constant)
    bool isParameterSpecialized(const std::string& funcName, int paramIdx, int64_t& outValue) const {
        auto it = specializedParams_.find(funcName);
        if (it == specializedParams_.end()) return false;
        auto pit = it->second.find(paramIdx);
        if (pit == it->second.end()) return false;
        if (!pit->second.isConstant) return false;
        outValue = pit->second.value;
        return true;
    }

    // Set warning output stream (default: stderr). Set to nullptr to suppress.
    void setWarningStream(std::ostream* os) { warnStream_ = os; }

    // Calling convention thunk mode
    enum ThunkMode { THUNK_AUTO, THUNK_WARN, THUNK_ERROR };
    void setThunkMode(ThunkMode m) { thunkMode_ = m; }
    // warn when a library object's reference binds to the program's own
    // definition of a library function (#346; -Wno-override)
    void setWarnOverride(bool on) { warnOverride_ = on; }
    void setSacOverlay(bool on) { sacOverlayOn_ = on; }
    // Drop pulled library members nothing live references (default on)
    void setGcObjects(bool on) { gcObjectsOn_ = on; }
    // __budget (#773): the budgets the objects leave to the link (OPT_BUDGET),
    // checked on the linked code; -Rbudget: a note for each one met
    void setBudgetNotes(bool on) { budgetNotes_ = on; }
    const std::vector<std::string>& budgetErrors() const { return budgetErrors_; }
    const std::vector<std::string>& budgetNoteList() const { return budgetNoteList_; }
    // --gc-inputs: the input objects are trimmed too (roots: the startup
    // code, .keep sections, -u symbols)
    void setGcInputs(bool on) { gcInputs_ = on; }
    void addKeepSymbol(const std::string& s) { keepSymbols_.push_back(s); }
    // a symbol the link needs, as if an object named it: its library member
    // is pulled in (and kept). ln45 -g --target=c64: dbg45's monitor (#1308)
    void addRequired(const std::string& s) { required_.insert(s); keepSymbols_.push_back(s); }
    const std::vector<std::string>& discardedObjects() const { return discardedObjects_; }
    const std::vector<std::string>& discardedSectionNames() const { return discardedSectionNames_; }
    // Byte crt0 fills BSS with (__bss_fill, unless an object defines it)
    void setBssFill(uint8_t v) { bssFill_ = v; }
    // The CPU stack's share below __stack_top: the heap ends there
    // (__stack_size, unless an object defines it)
    void setStackSize(uint16_t v) { stackSize_ = v; stackSizeSet_ = true; }
    // --stack-page: the CPU stack in a page of its own (page $02-$FF:
    // __stack_top = page * 256 + $FF, __stack_size 256), or BASIC's
    // (STACK_PAGE_BASIC: __stack_top = 0, the caller's 8-bit page-1 stack);
    // STACK_PAGE_NONE (the default): __stack_top as the objects or the
    // library define it. ramTop: where the heap ends when the page is
    // below the program
    static constexpr int STACK_PAGE_NONE = -1, STACK_PAGE_BASIC = -2;
    void setStackPage(int page, uint32_t ramTop) { stackPage_ = page; ramTop_ = ramTop; }
    // a linked object defines ___ram_c000 (crt0: the ROM at $C000 mapped out,
    // RAM at $C000-$CFFF, #1020, #1090)
    bool ramC000() const;
    int stackPage() const { return stackPage_; }
    // the stack's share chosen (--stack-size, or an object's __stack_size:
    // cc45 -fstack-size / #pragma cc45 stack_size), not the default (#467)
    bool stackSizeChosen() const {
        if (stackSizeSet_) return true;
        auto it = symbolSource_.find("__stack_size");
        return it != symbolSource_.end() && it->second != "<linker>";
    }
    // --section NAME=ADDR: the address of a __section variables' section
    void setSectionAddr(const std::string& name, uint32_t addr) { sectionAddrOpt_[name] = addr; }

    // Code overlays (cc45 #pragma cc45 overlay(name)): where their images
    // are kept in far memory: ranges (first, last byte), each in one bank,
    // the banks consecutive (default $50000-$5FFFF), one file per range
    // used; the first file's name the program loads them from (PETSCII; the
    // others count its last character up), and the files' bytes after
    // link() (a 2-byte load address, then the images; none without overlays)
    void setOverlayStore(uint32_t a) { ovlStores_ = {{a, a | 0xFFFF}}; }
    void setOverlayStores(const std::vector<std::pair<uint32_t, uint32_t>>& r) { ovlStores_ = r; }
    void setOverlayStaging(int bank) { ovlStaging_ = bank; }
    // Mapped overlays: run in a window of 8 KB blocks mapped to them (MAP),
    // not copied into a region
    void setOverlayMap(bool on) { ovlMap_ = on; }
    // --overlay-region (#685): copied overlays run at addr (to end,
    // inclusive), not below the stack; probe: a first link that only finds
    // where a symbol given as the region is (no checks of the region)
    void setOverlayRegion(uint32_t addr, uint32_t end, bool probe = false) {
        ovlRegionSet_ = true; ovlRegionAddr_ = addr; ovlRegionEnd_ = end; ovlRegionProbe_ = probe;
    }
    // write the program-wide choice of base-page block variables (#304)
    void setZpPlanOut(const std::string& path) { zpPlanOut_ = path; }
    // link-time code generation (#1051, #1052): the inputs whose code ln45
    // generates again from their IR (the map marks them "(lto)"; their
    // blocks are the link's choice)
    void setLtoInputs(const std::set<std::string>& inputs) { ltoInputs_ = inputs; }
    // the choice (B3): the greedy pass run in memory, its candidates only the
    // LTO inputs' (every other block keeps its size); after link(), zpPlan().
    // areaFloor: the area starts at least there (the register pool of the
    // code generated with the choice, a round)
    // #1052: the base-page candidates of the objects link-time code
    // generation makes (object -> cc45cg::zpCandidates' over its IR): the
    // choice takes them instead of those objects' cc45.zc.* records
    void setZpCandidates(std::map<std::string, std::vector<ZpCandidate>> c) { zpCandidates_ = std::move(c); }
    void setZpChoice(uint32_t areaFloor) { zpChoiceOn_ = true; zarLoFloor_ = areaFloor; }
    const std::map<std::string, std::set<std::string>>& zpPlan() const { return zpPlan_; }
    // (for the report: each candidate's value, the area the choice had)
    const std::map<std::string, uint32_t>& zpPlanValues() const { return zpPlanValue_; }
    uint32_t zpPlanArea() const { return zpPlanArea_; }
    // after link(): each function's base-page block, address and bytes
    std::map<std::string, std::pair<uint32_t, uint32_t>> zpBlocksPlaced() const {
        std::map<std::string, std::pair<uint32_t, uint32_t>> r;
        for (const auto& [f, at] : zarOffset_) r[f] = {at, zarSize_.count(f) ? zarSize_.at(f) : 0};
        return r;
    }
    // the area's start (after link(): the end of the register pool the objects use)
    uint32_t zpAreaStart() const { return zarLo_; }
    // overlay call stubs of 21 bytes, a few cycles faster than the 6-byte ones (#332)
    void setOverlayFastStubs(bool on) { ovlFastStubs_ = on; }
    // --far-object=NAME: an object's code into the automatic mapped overlays,
    // as cc45's __far functions (a member / file name, or a text symbol it defines)
    void addFarObject(const std::string& name) { farObjectNames_.push_back(name); }
    void setPackOverlays(bool on) { packOverlays_ = on; }
    // --overlay-no-load: the program loads the overlay files itself (no
    // loader, ovl_load.s45, #689); --overlay-depth: the return stack's
    void setOverlayNoLoad(bool on) { ovlNoLoad_ = on; }
    void setOverlayDepth(int n) { ovlDepth_ = n; }
    void setOverlayFileName(const std::string& n) { ovlFileName_ = n; }
    const std::vector<std::vector<uint8_t>>& overlayFiles() const { return ovlFiles_; }
    const std::vector<uint8_t>& overlayDescription() const { return ovlDesc_; }   // the .ovd file
    bool hasOverlays() const { return !ovlNames_.empty(); }

    // Write a detailed linker map to a stream. Call after link().
    void writeMap(std::ostream& out) const;

    // Write a JSON debug line map to a stream. Call after link().
    // The program's debug information (#202), JSON: ln45 -g, <program>.dbg
    void writeDebugFile(std::ostream& out, const std::string& program) const;
    bool hasLineMap() const { return !mergedLineMap_.empty(); }

    struct MergedLineEntry {
        uint32_t address;
        std::string file;
        int line;
        int ovl = 0;          // the code overlay it is in (its address is where it runs)
    };

private:
    // pack45 streams unpacked with no decoder of their format linked (#666)
    void checkUnpackFormats();
    bool unpackChecked_ = false;
    struct InputObject {
        std::string filename;
        O45File obj;
        // Per-object offsets within the merged segments
        uint32_t textOffset = 0;    // (in its overlay's text when ovl > 0)
        uint32_t dataOffset = 0;
        uint32_t bssOffset = 0;
        uint32_t zpOffset = 0;

        // Sub-segment remapping for text body reordering.
        // Maps [srcOffset, srcLen] in original text body → destOffset in merged text.
        struct TextRemap {
            uint32_t srcOffset;   // offset within this object's original textBody
            uint32_t srcLen;      // length of this sub-segment
            uint32_t destOffset;  // offset within the merged text body (or its overlay's text)
            std::string name;     // sub-segment name ("init", "code", etc.)
            int ovl = 0;          // the code overlay it went to (1..n), 0: resident
            int sect = -1;        // a __section function's chunk: the section's code (sectCode_), -1: none
        };
        std::vector<TextRemap> textRemaps;
        int ovl = 0;                // its code overlay (1..n), 0: resident

        // The code overlay holding an offset of this object's text: its
        // chunk's (__far code: an automatic overlay), else the object's
        int ovlAt(uint32_t origOff) const {
            for (const auto& r : textRemaps)
                if (origOff >= r.srcOffset && origOff < r.srcOffset + r.srcLen) return r.ovl;
            return ovl;
        }

        // The section code holding an offset of this object's text (-1: none)
        int sectAt(uint32_t origOff) const {
            for (const auto& r : textRemaps)
                if (origOff >= r.srcOffset && origOff < r.srcOffset + r.srcLen) return r.sect;
            return -1;
        }

        // Translate an offset within this object's original text body
        // to an offset within the merged text body.
        uint32_t remapTextOffset(uint32_t origOff) const {
            for (const auto& r : textRemaps) {
                if (origOff >= r.srcOffset && origOff < r.srcOffset + r.srcLen) {
                    return r.destOffset + (origOff - r.srcOffset);
                }
            }
            // No remap — use simple textOffset (single-segment object)
            return textOffset + origOff;
        }

        // BSS placement: [srcOffset, srcOffset+srcLen) of this object's BSS
        // → destOffset in the merged BSS. Empty: the BSS is one piece at
        // bssOffset. SAC blocks moved into the overlay area are pieces of
        // their own; bssKeptLen is what stays at bssOffset.
        struct BssPiece { uint32_t srcOffset, srcLen, destOffset; bool sac; };
        std::vector<BssPiece> bssRemaps;
        uint32_t bssKeptLen = 0;

        uint32_t remapBssOffset(uint32_t origOff) const {
            for (const auto& r : bssRemaps)
                if (origOff >= r.srcOffset && origOff < r.srcOffset + r.srcLen)
                    return r.destOffset + (origOff - r.srcOffset);
            // the end of a piece (a pointer just past a variable)
            for (const auto& r : bssRemaps)
                if (!r.sac && origOff == r.srcOffset + r.srcLen)
                    return r.destOffset + r.srcLen;
            return bssOffset + origOff;
        }
    };

    std::vector<InputObject> objects_;

    struct LibraryEntry {
        std::string filename;
        Ar45Archive lib;
    };
    std::vector<LibraryEntry> libraries_;

    uint32_t textBase_ = 0x0000;
    uint32_t dataBase_ = 0;  bool dataBaseSet_ = false;
    uint32_t imageBase_ = 0;
    uint32_t bssBase_ = 0;   bool bssBaseSet_ = false;
    uint32_t dataAlign_ = 1, bssAlign_ = 1;  // largest cc45.align.data/.bss of any object
    uint32_t zpBase_ = 0;    bool zpBaseSet_ = false;

    // Merged segment bodies
    std::vector<uint8_t> mergedText_;
    std::vector<uint8_t> mergedData_;
    uint32_t mergedBssLen_ = 0;
    uint32_t mergedZpLen_ = 0;

    // Global symbol table: name -> final absolute address
    std::map<std::string, uint32_t> globalSymbols_;
    // Track which file defined each symbol (for error messages)
    std::map<std::string, std::string> symbolSource_;
    // Track weak flag per symbol
    std::map<std::string, bool> symbolWeak_;
    // Track segment ID per symbol (for cross-segment overlap detection)
    std::map<std::string, uint8_t> symbolSegment_;

    // Function attribute map: function name -> O45FuncAttr
    std::map<std::string, O45FuncAttr> funcAttrs_;

    // Call graph: function name -> set of callee names
    std::map<std::string, std::set<std::string>> callGraph_;
    // the edges of callGraph_ made only by tail calls (a JMP, no JSR): the
    // callee runs when the caller has finished (#615)
    std::set<std::pair<std::string, std::string>> tailOnlyEdges_;
    // those of them in hand-written (not cc45's) objects: continuations,
    // never bridged between calling conventions
    std::set<std::pair<std::string, std::string>> asmTailEdges_;

    // Transitive clobber sets: function name -> merged clobbers through call chain
    std::map<std::string, O45FuncAttr> transitiveClobbers_;

    // Calling convention mismatch errors
    std::vector<std::string> convErrors_;

    // Merged debug line map
    std::vector<MergedLineEntry> mergedLineMap_;

    // Warning stream (nullptr to suppress)
    std::ostream* warnStream_ = &std::cerr;
    // Code under the mapped overlays' window (#944): link() lays the program
    // out as it is first (UNDER_NEVER); only when that fails and the window
    // estimate wanted it (underWanted_) is it linked again, from a copy taken
    // before, with code under the window (UNDER_ALLOWED)
    enum UnderMode { UNDER_AUTO, UNDER_NEVER, UNDER_ALLOWED };
    UnderMode underMode_ = UNDER_AUTO;
    bool underWanted_ = false;
    std::vector<uint8_t> linkOnce(std::string& errorMsg, bool isPrg);
    std::set<std::string> zarUnsizedWarned_;
    std::set<std::string> unusedWarned_;       // 'unused global symbol' reported once each (#732)   // <f>__zar without cc45.zarsize.<f> warned about (#716)
    std::set<std::string> isrC000Warned_;   // (an interrupt handler in $C000-$CFFF warned about, #1090)
    bool warnOverride_ = true;

    // Thunk mode and generated thunks
    ThunkMode thunkMode_ = THUNK_AUTO;
    uint8_t bssFill_ = 0;
    bool gcObjectsOn_ = true;
    std::set<std::string> droppedLinkIfs_;   // .linkif sections dropped, by name (#1264)
    bool budgetNotes_ = false;
    std::vector<std::string> budgetErrors_, budgetNoteList_;
    void checkBudgets();
    void budgetInput(const std::vector<budget::ObjectBudgets>& per, budget::Input& in) const;
    // (#1235) each routine of the call graph: its calls, calls through
    // pointers, and its worst-case stack and base-page use (budget::usage);
    // for -g's debug file ("callgraph") and the map, made once
    struct RoutineUse {
        std::string name;
        int64_t addr = -1;
        std::vector<std::string> calls, tailCalls;   // JSR, and JMP alone (tail calls)
        bool anyPointer = false, addressTaken = false;
        std::vector<std::string> pointerSigs;        // the signatures it calls through
        budget::Usage use;
        bool measured = false;                       // (its code found)
    };
    const std::vector<RoutineUse>& routineUses() const;
    mutable std::vector<RoutineUse> routineUses_;
    mutable bool routineUsesDone_ = false;
    bool gcInputs_ = false;
    std::vector<std::string> keepSymbols_;
    std::vector<std::string> discardedObjects_;  // library members dropped by gcSections
    struct DiscardedSections { std::string object; size_t count; uint32_t bytes; };
    std::vector<DiscardedSections> discardedSections_;   // per trimmed object
    std::vector<std::string> discardedSectionNames_;     // "object: section (n bytes)"
    std::vector<std::string> gcErrors_;
    void gcSections(size_t numRoots);
    bool compactObject(const O45File& o, const std::vector<bool>& keepSec,
                       const std::vector<O45Reloc>& textRel, const std::vector<O45Reloc>& dataRel,
                       const std::map<std::pair<uint8_t, uint32_t>, int>& refUnit,
                       const std::vector<std::pair<int, uint32_t>>& importRefs,
                       O45File& out, std::string& err);
    uint16_t stackSize_ = 0x1000;
    bool stackSizeSet_ = false;
    int stackPage_ = STACK_PAGE_NONE;   // --stack-page
    uint32_t ramTop_ = 0xC000;

    // Code overlays
    std::vector<std::string> ovlNames_;            // overlay i + 1
    std::vector<std::vector<uint8_t>> ovlText_;    // their code
    uint32_t ovlBase_ = 0, ovlSize_ = 0;           // the region they run in
    bool ovlMap_ = false;
    // resident code under the mapped overlays' window (#944): its range
    // ($xx00-$7FFF, 0 0 when none), the bytes of code placed there and the
    // padding the layout needed
    uint32_t underLo_ = 0, underHi_ = 0, underCode_ = 0, underPad_ = 0;
    bool ovlRegionSet_ = false, ovlRegionProbe_ = false;   // --overlay-region
    uint32_t ovlRegionAddr_ = 0, ovlRegionEnd_ = 0;
    std::vector<uint32_t> ovlAt_;                  // each overlay's far address
    // where their images are kept in far memory (default bank 5): ranges
    // (chip or attic RAM); the files: the part of a range in one bank each
    // that holds overlays, and how much of it they take; each overlay's
    // file (its number - 1); the chip RAM bank attic RAM's files are
    // loaded into before they are copied up
    std::vector<std::pair<uint32_t, uint32_t>> ovlStores_{{0x50000, 0x5FFFF}};
    std::vector<std::pair<uint32_t, uint32_t>> ovlFileRange_;
    std::vector<uint32_t> ovlFileEnd_;
    std::vector<int> ovlFileOf_;
    int ovlStaging_ = 5;
    std::string ovlFileName_;
    std::vector<std::vector<uint8_t>> ovlFiles_;
    // the files' names on disk: the first, its last character counted up
    std::string ovlFileNameOf(size_t i) const {
        std::string n = ovlFileName_.empty() ? std::string("OVERLAYS") : ovlFileName_;
        if (i && !n.empty()) n.back() = (char)(n.back() + i);
        return n;
    }
    std::vector<uint8_t> ovlDesc_;   // the overlays' description (nm45, objdump45)
    std::map<std::string, int> symOvl_;            // a text symbol's overlay
    std::map<std::string, uint32_t> realAddr_;     // its address in the region
    std::map<std::string, uint32_t> ovlStubs_;     // its stub (resident)
    uint32_t ovlTableAddr_[6] = {}, ovlFileAddr_ = 0;   // __ovl_table0..5 (a byte per overlay each)
    std::set<std::string> forcedUndefined_;
    std::set<std::string> required_;
    uint32_t textBaseOf(const struct InputObject& in) const;
    // the address of an offset of an object's text (resident, or where its overlay runs)
    uint32_t textAddrOf(const struct InputObject& in, uint32_t origOff) const;
    size_t ovlUserCount_ = 0;     // overlays named by the objects (.overlay); the rest: __far code
    bool hasFar_ = false;         // some object has __far code (a "far" text sub-segment)
    // __bank(n) (#69): the 64 KB bank an overlay must be kept in (-1: any;
    // __bank(n) functions' "far.n" code), and data overlays (the "bank.n"
    // variables: never run, their symbols at their far addresses)
    std::vector<int> ovlBank_;
    std::vector<bool> ovlData_;
    bool hasBanked_ = false;      // some object has "bank.n" / "far.n" text
    bool isDataOvl(int ovl) const { return ovl > 0 && (size_t)ovl <= ovlData_.size() && ovlData_[ovl - 1]; }
    // where the overlays are kept: the store ranges cut at banks, how far
    // each is filled, each overlay's part (placeOverlayStore)
    std::vector<std::pair<uint32_t, uint32_t>> storeParts_;
    std::vector<uint32_t> storeCur_;
    std::vector<size_t> ovlPartOf_;
    bool placeOverlayStore(std::string& errorMsg);
    void assignOverlays();
    bool placeOverlayRegion(std::string& errorMsg);
    bool generateOverlayStubs(std::string& errorMsg);
    void buildOverlayFile();
    // the key of zarWrapAt_: an address and the overlay it is in (0: resident)
    static uint32_t zarKey(int ovl, uint32_t addr) { return ((uint32_t)ovl << 16) | (addr & 0xFFFF); }
    // Maps callee name → thunk address (for mismatched call sites)
    std::map<std::string, uint32_t> thunkAddresses_;
    // The C64's interrupt handlers (#1419): __isr_zpsave / __isr_zprestore,
    // made for the base-page bytes the handlers and what they call use
    void generateIsrZpSave();
    std::vector<uint8_t> isrZpBytes_;   // (the bytes saved: the map file, tests)
    // Per-call-site override: (objectIdx, relocIdx) → thunk target address
    // __thunk_s2z_<f> names imported: ZP functions' addresses taken in
    // stack-convention code (#1335), made by generateThunks
    std::set<std::string> addrThunks_;
    std::map<std::pair<int,int>, uint32_t> callSiteOverrides_;

    // SAC overlay: per object, the SAC blocks moved into the overlay area
    // (object BSS offset, size, offset in the overlay area)
    struct SacMove { uint32_t srcOffset, len, overlayOffset; std::string func; };
    std::map<int, std::vector<SacMove>> sacMoves_;
    uint32_t sacOverlayLen_ = 0;      // size of the overlay area
    // for the -M map (#248): each static-allocation function's block, the
    // functions it shares its bytes with, or why it has bytes of its own
    struct SacInfo { uint32_t len = 0; std::vector<std::string> shares; std::string why; };
    std::map<std::string, SacInfo> sacInfo_;
    std::map<std::string, uint32_t> zarOffset_;   // function → its base-page block (.zar)
    // for the -M map (#595), as the -vv log has them: "base-page block: F at
    // $XX len N", "__zp variable: V at $XX len N", "call graph: F calls
    // through any pointer"
    std::vector<std::string> mapBasePage_, mapPointerCalls_;
    std::map<std::string, uint32_t> zarSize_;     // function → block size
    std::set<std::string> zarWrapped_;            // functions reached through a save/restore wrapper
    std::map<uint32_t, uint32_t> zarWrapAt_;      // entry address → its wrapper
    uint32_t zarUsed_ = 0, zarTotal_ = 0;         // bytes of the area used / asked for
    // The area of the base-page blocks and __zp variables: from the end of
    // the register pool ($30-$7F) the program's objects use (their largest
    // cc45.bptop; an object without one uses all of it) to $F1 ($F2-$FC:
    // cc45's 32-bit temp and the library's temps)
    static constexpr uint32_t ZAR_HI = 0xF2;
    uint32_t zarHi_ = ZAR_HI;
    uint32_t zarHiMax_ = ZAR_HI;   // the target's (the C64: $84, its KERNAL's base page above $8F)
    uint32_t poolEndMax_ = 0x80;   // the target's register pool end (the C64: $70)
public:
    void setBasePageLayout(uint32_t poolEnd, uint32_t zarHi) { poolEndMax_ = poolEnd; zarHiMax_ = zarHi; }
    // --target=c64: the code ln45 writes itself is the 6502's (no TSY, no DMA)
    void setCpu6502(bool on) { cpu6502_ = on; }
    bool cpu6502_ = false;
private:   // the area's end: below the lowest .bpreserve range in it (#1075)
    std::string bpReserveError_;   // (a .bpreserve range over the compiler's own bytes)
    uint32_t zarLo_ = 0x80;
    void computeZarLo();
    // __zp variables (cc45 cc45.zpvar.<sym> = size): placed at the top of
    // the area, below them the base-page blocks; <sym> = __zp_page + address.
    // One with cc45.zpinit.<sym> (its initial value, in data) is copied
    // there by the generated __zp_init that crt0 calls after the BSS fill
    std::map<std::string, uint32_t> zpVarAddr_, zpVarSize_;
    uint32_t zpVarTotal_ = 0;          // (with the zp segment below the variables)
    int64_t zpSegAt_ = -1;             // the zp segment's base-page address (placeZpVars), -1: at zpBase_
    // __section variables (cc45, Issue #70): each object's part of a section
    // (cc45.sectsize.NAME bytes) follows the previous one's from the
    // section's address (cc45.section.NAME, or --section NAME=ADDR); a
    // variable is at its part + cc45.sectvar.NAME.<sym>. One with
    // cc45.sectinit.<sym> (its initial value, in data) is copied there by
    // DMA in the generated __zp_init
    // A __section function's code (text sub-segment "sect.NAME") is linked
    // to run at the start of its section (sectCode_, its objects' chunks in
    // link order, then the variables); a copy of it in the program's text
    // (sectCodeImage_: its offset) is copied there at startup
    struct Section { uint32_t addr = 0, size = 0, code = 0; std::string from; };
    std::vector<std::string> sectCodeNames_;
    std::vector<std::vector<uint8_t>> sectCode_;
    std::vector<uint32_t> sectCodeImage_;
    void copySectionCode();
    std::map<std::string, Section> sections_;
    std::map<std::string, uint32_t> sectionAddrOpt_;   // --section NAME=ADDR
    struct SectVar { uint32_t addr = 0, size = 0; std::string section, object; };
    std::map<std::string, SectVar> sectVars_;
    bool placeSections(std::string& errorMsg);
    bool checkSections(std::string& errorMsg);    // against the program, the stack, overlays
    uint32_t zpInitAt_ = 0;                           // the generated __zp_init (0: none)
    std::vector<std::pair<uint32_t, std::string>> zpInitPatches_;   // text offset, symbol (an address word)
    uint32_t sacOverlayOffset_ = 0;   // its offset in the merged BSS
    uint32_t sacOverlaySaved_ = 0;    // bytes saved by sharing
    bool sacOverlayOn_ = true;        // --no-sac-overlay clears it

    // Phase 4: Parameter specialization
    // Maps function name → parameter index → (is_constant, constant_value)
    // Tracks which parameters are TRULY constant across all call sites
    std::map<std::string, std::map<int, SpecializedParam>> specializedParams_;

    // Phase 52: Specialization analysis results
    // Maps function name → specialization analysis (patterns, frequencies, profitability)
    std::map<std::string, SpecializationAnalysis> specializationAnalysis_;

    // Phase 54: Call routing analysis
    // Maps function name → call routing information for specialization dispatch
    std::map<std::string, CallRoutingAnalysis> callRoutingAnalysis_;

    // Phase 55: Inlining analysis
    // Maps calling site → inlining candidates for cross-module optimization
    std::map<std::string, InliningAnalysis> inliningAnalysis_;

    // Phase 56: Dispatcher generation analysis
    // Maps function name → dispatcher stub information for multi-specialization routing
    std::map<std::string, DispatcherAnalysis> dispatcherAnalysis_;

    // Phase 58: Dispatcher assembly output
    // Generated assembly code for dispatcher stubs ready to emit
    std::string dispatcherAssemblyOutput_;

    // Phase 59: Dispatcher output tracking
    // Count of dispatcher stubs emitted to output
    int dispatcherStubsEmitted_ = 0;

    // Phase 60: Dispatcher file output
    // Path to dispatcher assembly file written
    std::string dispatcherAssemblyFilePath_;

    // Phase 61: Dispatcher object file
    // Path to dispatcher object file (.o45) after assembly
    std::string dispatcherObjectFilePath_;
    // Count of dispatchers assembled
    int dispatchersAssembled_ = 0;

    // Phase 62: Dispatcher re-linking
    // Whether dispatcher has been linked into final binary
    bool dispatcherLinked_ = false;
    // Binary output after dispatcher linking
    std::vector<uint8_t> dispatcherBinary_;

    // Phase 63: Symbol verification
    // Number of dispatcher symbols verified
    int dispatcherSymbolsVerified_ = 0;
    // Whether all dispatcher symbols resolved
    bool allDispatcherSymbolsResolved_ = false;

    bool resolveLibraries(std::string& errorMsg);
    bool layoutSegments(std::string& errorMsg);
    bool resolveSymbols(std::string& errorMsg);
    void checkAddressCollisions();
    bool applyRelocations(std::string& errorMsg);
    void buildFuncAttrs();
    void buildCallGraph();
    void computeTransitiveClobbers();
    void analyzeConstantParameters();  // Cross-file parameter analysis from .param_const metadata
    void analyzeInlining();             // Phase 55: Analyze cross-module inlining opportunities
    BenchmarkResult calculateBenchmarkMetrics(const std::string& programName);  // Phase 67: Calculate benchmark metrics
    std::string formatBenchmarkReport(const BenchmarkResult& result);  // Phase 68: Format report
    BenchmarkComparison aggregateBenchmarks(const std::vector<BenchmarkResult>& results);  // Phase 69: Aggregate metrics
    std::string formatComparisonReport(const BenchmarkComparison& comparison);  // Phase 69: Format comparison
    bool writeBenchmarkFile(const BenchmarkResult& result, const std::string& filepath);  // Phase 70: Write benchmark file
    bool writeComparisonFile(const BenchmarkComparison& comparison, const std::string& filepath);  // Phase 70: Write comparison file
    std::string createPipelineSummary();  // Phase 71: Create pipeline summary
    RegressionAnalysis analyzeRegressions(const BenchmarkResult& baseline, const BenchmarkResult& current);  // Phase 72: Analyze regressions
    std::string formatRegressionReport(const RegressionAnalysis& analysis);  // Phase 72: Format regression report
    TuningAnalysis optimizeTuningParameters(const BenchmarkResult& result, const OptimizationMetrics& metrics);  // Phase 73: Optimize tuning
    std::string formatTuningReport(const TuningAnalysis& analysis);  // Phase 73: Format tuning report
    CrossProgramAnalysis analyzePatterns(const std::vector<BenchmarkResult>& results, const std::vector<OptimizationMetrics>& metrics);  // Phase 74: Analyze patterns
    std::string formatOrchestrationReport(const CrossProgramAnalysis& analysis);  // Phase 74: Format orchestration report
    RuntimeProfile collectProfileData(const BenchmarkResult& estimate, int actualSize, int execMs);  // Phase 75: Collect profile
    std::string formatProfileReport(const RuntimeProfile& profile);  // Phase 75: Format profile report
    int64_t bssLenBeforeZpPage_ = -1;  // BSS length before the __zp_page block was added
    std::map<std::string, int> funcObjMode_;  // function -> its object's cc45 mode (1 zp, 0 stack)
    std::map<std::string, std::set<std::string>> funcZpCalls_;  // function -> callees its object calls with the ZP convention (cc45.zpcall.<callee>)
    std::map<std::string, std::set<std::string>> funcRegsCalls_;   // ... the __regs callees it reads A, X, Y, Z of (cc45.regscall.<callee>, #770)
    std::map<std::string, std::set<std::string>> funcCarryCalls_;  // function -> the __carry callees its object reads the carry of (cc45.carrycall.<callee>, #770)
    std::map<std::string, std::set<std::string>> funcStackCalls_;  // function -> callees its ZP-mode object calls with the stack convention (cc45.stackcall.<callee>, #1060)
    int funcMode(const std::string& fn) const;
    bool callNeedsThunk(const std::string& caller, const std::string& callee, bool& callerIsZp) const;
    void emitDiagnostics();
    void verifyStaticAllocSafety();  // Verify SAC (static allocation convention) constraints
    void validateSACParameters();     // Phase 3: Validate SAC parameter metadata
    void validateImmediateRelocations(); // Phase 78.4: Validate immediate relocation symbols
    void computeSacOverlay();          // place SAC blocks so inactive functions share storage
    // the calls between functions (JSR/JMP) and the functions whose address is used otherwise
    // (pointerCalls false: direct calls only, no edges for calls through pointers)
    void buildCallGraph(std::map<std::string, std::set<std::string>>& graph, std::set<std::string>& addrTaken,
                        bool pointerCalls = true);
    // place the functions' private base-page blocks (cc45 .zar) in $80-$F1 of
    // the program's base page, sharing between functions never active together
    bool computeZarOverlay(std::string& errorMsg);
    // the order computeZarOverlay places blocks in: callers before callees,
    // largest first among unrelated ones and inside cycles
    static std::vector<std::pair<std::string, uint32_t>> zarOrder(
        const std::map<std::string, uint32_t>& sizes, std::map<std::string, std::set<std::string>>& reach);
    void buildZpPlan(std::map<std::string, std::set<std::string>>& reach, uint32_t area);
    std::string zpPlanOut_;
    std::map<std::string, std::vector<ZpCandidate>> zpCandidates_;
    std::set<std::string> recursiveSac_;   // (verifyStaticAllocSafety: on a call cycle)
    bool zpChoiceOn_ = false;
    std::set<std::string> ltoInputs_;
    uint32_t zarLoFloor_ = 0x30;
    std::map<std::string, std::set<std::string>> zpPlan_;   // (buildZpPlan's choice)
    std::map<std::string, uint32_t> zpPlanValue_;
    uint32_t zpPlanArea_ = 0;
    bool ovlFastStubs_ = false;
    std::vector<std::string> farObjectNames_;   // --far-object
    std::vector<bool> farObject_;               // per object: its code is far (--far-object)
    std::string farObjectError_;
    // --pack-overlays (#345): the overlay files packed (Pack45.hpp), each
    // file's record in __ovl_file at ovlFileRecOff_ (an offset in mergedText_)
    bool packOverlays_ = false;
    bool ovlNoLoad_ = false;   // --overlay-no-load (#689)
    int ovlDepth_ = 32;        // --overlay-depth (#689)
    bool ovlJmpLinked_ = false;
    uint32_t ovlRstkAddr_ = 0;   // the overlay return stack (generateOverlayStubs)
    static std::string ovlRstkName(int k) {
        static const char* n[4] = {"__ovl_rlo", "__ovl_rhi", "__ovl_rid", "__ovl_rwt"};
        return n[k];
    }   // ovl_jmp.s45 linked (the program has setjmp)
    std::vector<size_t> ovlFileRecOff_;
    std::vector<std::string> packNotes_;   // what was not packed, and why (verbose)
    // a function whose block shares bytes with a function active together
    // with it is reached through a wrapper that saves and restores them
    void generateZarWrappers();
    bool placeZpVars(std::string& errorMsg);
    void checkZpVarsInIsr();      // base-page uses from code an interrupt handler reaches
    void generateZpInit();
    void generateSectInit6502(const std::vector<std::string>& sectInits);   // --target=c64 (#1421)
    void patchZpInit();
    void layoutBss();                  // BSS layout (objects, then the SAC overlay area)
    void generateThunks();
    void mergeLineMaps();

    // Get the final base address for a segment ID
    uint32_t segmentBase(O45Segment seg) const;

    // Apply relocations from one object's reloc table to a merged segment body
    bool applyRelocs(const std::vector<O45Reloc>& relocs,
                     std::vector<uint8_t>& body,
                     uint32_t bodyBase,
                     uint32_t objOffset,
                     const InputObject& input,
                     std::string& errorMsg,
                     int objIdx = -1);
};
