#pragma once
#include "cc45cg.hpp"
#include "Stage.hpp"
#include "UnpackFormats.hpp"
#include <memory>
#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <functional>

class TranslationUnit;
class FunctionAnalyzer;
class IRBuilder;
class IROptimizer;
namespace ir { struct Module; }

// IR code generation stage
// Generates intermediate representation from AST with optimization
namespace clint { struct Context; }

class CodegenStage : public Stage {
public:
    CodegenStage(std::shared_ptr<TranslationUnit> ast,
                 std::shared_ptr<FunctionAnalyzer> analyzer,
                 int optimizationLevel = 2,
                 int verboseLevel = 0,
                 bool inlineFunctions = false,
                 bool staticAlloc = false,
                 bool zpCallMode = false,
                 bool saveTemps = false,
                 bool allowImplicitFuncDecl = false,
                 bool objectOnly = false,
                 uint32_t prgBase = 0x2000)
        : ast_(ast),
          analyzer_(analyzer),
          optimizationLevel_(optimizationLevel),
          verboseLevel_(verboseLevel),
          inlineFunctions_(inlineFunctions),
          staticAlloc_(staticAlloc),
          zpCallMode_(zpCallMode),
          saveTemps_(saveTemps),
          allowImplicitFuncDecl_(allowImplicitFuncDecl),
          objectOnly_(objectOnly),
          prgBase_(prgBase) {}

    Result execute() override;
    std::string getName() const override { return "CodeGen (IR)"; }

    // Get generated IR module
    std::shared_ptr<ir::Module> getIRModule() const { return irModule_; }

    // Get IR output (assembly-ready)
    std::string getIROutput() const { return irOutput_; }

    // A module built elsewhere (basic45 --compile, #369): execute() then
    // runs the IR passes and the code generator on it (no AST)
    void setIRModule(std::shared_ptr<ir::Module> m) { irModule_ = std::move(m); }

    // Phase 102: Set typedef information from parser
    // Map: typedef_name → struct/union base type name
    void setMaxInlineIRSize(int n) { maxInlineIRSize_ = n; }
    void setMaxUnrollBytes(int n) { maxUnrollBytes_ = n; }

    void setSourceFile(const std::string& f) { sourceFile_ = f; }
    void setStackTop(int top) { stackTop_ = top; }
    // the pack45 streams the file unpacks (#666): put in the IR module
    void setUnpackSites(std::vector<unpackfmt::Site> s) { unpackSites_ = std::move(s); }
    void setFunctionSections(bool on) { functionSections_ = on; }
    void setDiv1Fix(bool on) { div1Fix_ = on; }
    void setFarSpan(bool on) { farSpan_ = on; }
    void setFloatCopyCallAlways(bool on) { floatCopyCallAlways_ = on; }   // -ffloat-copy-call=always (#1008)
    void setOsNoRotate(bool v) { osNoRotate_ = v; }
    void setTarget(const std::string& t) { target_ = t; }
    void setOsNoInlineVars(bool v) { osNoInlineVars_ = v; }
    void setAssumeCheck(bool v) { assumeCheck_ = v; }   // -fassume-check (#768)
    bool errorsPrinted() const { return errorsPrinted_; }
    void setBssFill(int v) { bssFill_ = v; }
    void setFastFloat(bool on) { fastFloat_ = on; }   // -ffast-float: Module::fastFloat
    void setStackSize(int v) { stackSize_ = v; }
    void setOverlay(const std::string& v) { overlay_ = v; }
    // -f<opt>/-fno-<opt> (catalog name -> on/off), --future, -Roptir
    void setOptOverrides(const std::map<std::string, bool>& o) { optOverrides_ = o; }
    void setFutureWarnings(bool f) { futureWarnings_ = f; }
    void setTraceIROpt(bool t) { traceIROpt_ = t; }
    void setLint(clint::Context* c) { lint_ = c; }   // cl45: its rules on the IR and the frames
    // -flto (#1026): the IR record (IRSerializer) of the module as the code
    // generator receives it, with ca45's arguments for the object
    void setLto(bool on, const std::string& assemblerArgs) { lto_ = on; ltoAsmArgs_ = assemblerArgs; }
    const std::vector<uint8_t>& irRecord() const { return irRecord_; }
    void setEmitReasons(bool r) { emitReasons_ = r; }   // -Rcodegen
    void setAllocReport(bool r) { allocReport_ = r; }   // -Ralloc (#248)
    static std::string finishAllocReport(const std::string& text, std::ostream& err);
    // Assemble trial texts (ca45, at once): for each, where its exported code
    // symbols start and its code's size (loop rotation keeps what is not
    // larger; the pipeline reuses the object of the text it keeps)
    using TrialResult = cc45cg::TrialResult;
    using SizeTrial = cc45cg::SizeTrial;
    void setSizeTrial(SizeTrial t) { sizeTrial_ = std::move(t); }
    void setTypedefMappings(const std::map<std::string, std::string>& typedefMappings) {
        typedefMappings_ = typedefMappings;
    }

private:
    std::shared_ptr<TranslationUnit> ast_;
    std::shared_ptr<FunctionAnalyzer> analyzer_;
    int optimizationLevel_;
    int verboseLevel_;
    bool inlineFunctions_;
    int maxInlineIRSize_ = 11;
    int maxUnrollBytes_ = 128;
    int stackTop_ = -1;
    std::vector<unpackfmt::Site> unpackSites_;
    bool functionSections_ = false;
    bool div1Fix_ = false;
    bool farSpan_ = false;
    bool floatCopyCallAlways_ = false;
    bool osNoRotate_ = false;
    std::string target_ = "mega65";   // --target (Target.hpp)
    bool osNoInlineVars_ = false;
    bool assumeCheck_ = false;
    bool errorsPrinted_ = false;
    int bssFill_ = -1;
    bool fastFloat_ = false;
    int stackSize_ = -1;
    std::string overlay_;
    bool staticAlloc_;
    bool zpCallMode_;
    bool saveTemps_;
    bool allowImplicitFuncDecl_;
    bool objectOnly_;
    uint32_t prgBase_;
    std::shared_ptr<ir::Module> irModule_;
    std::string irOutput_;

    // Phase 102: Typedef mappings from parser (typedef_name → baseType)
    std::map<std::string, std::string> typedefMappings_;
    std::string sourceFile_;  // input file (module name for static symbols)
    std::map<std::string, bool> optOverrides_;
    bool futureWarnings_ = false;
    bool traceIROpt_ = false;
    clint::Context* lint_ = nullptr;
    bool lto_ = false;
    std::string ltoAsmArgs_;
    std::vector<uint8_t> irRecord_;
    std::map<std::string, int> frames_;   // (cl45) function -> bytes of its stack frame
    std::set<std::string> selfRec_;       // (cl45) functions that call themselves kept in static allocation
    bool emitReasons_ = false;
    bool allocReport_ = false;
    SizeTrial sizeTrial_;

    // Is the catalog optimization `name` on: its -f/-fno- override, else the -O level's default
    bool optOn(const std::string& name) const;

    // Helper methods for codegen phases
    void configureIRBuilder();
    void generateIR();
    void applyIPOSpecialization();
    void optimizeIR();
    void applyInlining();
    void eliminateDeadCode();
    void generateAssembly();
};
