#pragma once
#include "Stage.hpp"
#include <string>
#include <vector>

// Linking stage - combines object files into executable
class LinkingStage : public Stage {
public:
    LinkingStage(const std::string& objectFile,
                const std::string& outputFile,
                int verboseLevel = 0,
                const std::string& prgBase = "",
                const std::vector<std::string>& libraryPaths = {},
                const std::string& toolDir = "",
                bool zpCallMode = true)
        : objectFile_(objectFile),
          outputFile_(outputFile),
          verboseLevel_(verboseLevel),
          prgBase_(prgBase),
          libraryPaths_(libraryPaths),
          toolDir_(toolDir),
          zpCallMode_(zpCallMode) {}

    Result execute() override;
    std::string getName() const override { return "Linking (ln45)"; }

    // Get path to generated executable
    std::string getExecutable() const { return outputFile_; }

    // -ffunction-sections: ln45 also drops the program's own unused sections
    void setGcInputs(bool on) { gcInputs_ = on; }
    // -g: ln45 writes the program's debug information, <program>.dbg
    void setDebugFile(bool on) { debugFile_ = on; }
    // -fno-lto: ln45 --no-lto (#1052; the two-step build's behaviour)
    void setNoLto(bool on) { noLto_ = on; }
    // -Rbudget: ln45 -Rbudget, a note for each __budget the link checks (#773)
    void setBudgetNotes(bool on) { budgetNotes_ = on; }
    // -Wl,... / -Xlinker: options of ln45's own (--section NAME=ADDR, -m, ...)
    void setLinkerArgs(const std::vector<std::string>& a) { linkerArgs_ = a; }
    // the target (cc45 --target): the C64's library, c64/c64.lib
    void setTarget(const std::string& t) { target_ = t; }
private:
    std::vector<std::string> linkerArgs_;
    bool gcInputs_ = false;
    bool debugFile_ = false;
    bool noLto_ = false;
    bool budgetNotes_ = false;
    std::string objectFile_;
    std::string outputFile_;
    int verboseLevel_;
    std::string prgBase_;           // hex load address of a plain PRG; "" = BASIC-startable PRG
    std::vector<std::string> libraryPaths_;
    std::string toolDir_;
    bool zpCallMode_;
    std::string target_ = "mega65";

    std::string standardLibrary() const;

    // Helper methods
    int invokeLinker();
};
