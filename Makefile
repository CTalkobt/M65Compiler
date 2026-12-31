# `make` with no target builds every tool (the library rules come before `all:`)
.DEFAULT_GOAL := all

CXX ?= g++
# The C compiler, for the bundled zlib alone (third_party/zlib; everything else
# is C++). Not set by the user (make CC=..., or CC in the environment), it is
# the C compiler of $(CXX): gcc for g++, clang for clang++, cc for c++.
ifeq ($(origin CC),default)
  CC := $(subst c++,cc,$(subst g++,gcc,$(subst clang++,clang,$(CXX))))
  ifeq ($(CC),$(CXX))
    CC := cc
  endif
endif
EXTRA_CFLAGS ?=
GIT_HASH := $(shell git rev-parse --short HEAD 2>/dev/null || echo "unknown")
EXTRA_CXXFLAGS ?=
NM ?= nm
OBJCOPY ?= objcopy
# libca45.a (the assembler as an installed C++ library) renames its symbols
# with GNU objcopy on an ELF object: without one (macOS, #502) it is not
# built or installed, and test_validation links libca45-int.a instead
HAVE_LIBCA45 ?= $(shell [ "$$(uname -s)" != Darwin ] && $(OBJCOPY) --version 2>/dev/null | grep -q GNU && echo 1)
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -Iinclude -MMD -MP -DGIT_HASH='"$(GIT_HASH)"' $(EXTRA_CXXFLAGS)

# ----------------------------------------------------------------------------
# What the machine has (#619). Required: the C++17 compiler. Optional, the
# feature left out without it: SQLite (disk45 catalog) and FUSE 3 (disk45
# mount). Detected by src/deps/check_deps.sh --probe (the headers through the
# compiler, FUSE 3 through pkg-config), once: a sub-make is given the result.
# `make HAVE_SQLITE=` / `make HAVE_FUSE3=` build without one that is there;
# `make check-deps` reports everything, with the command that installs what
# is missing on this distribution.
#
# zlib (disk45's .gz and .zip images) is bundled (#620): the git submodule
# third_party/zlib, compiled into the build, so that no system zlib is needed.
#   - third_party/zlib has zlib's source: that one (unless SYSTEM_ZLIB=1);
#   - it is empty (a clone without --recurse-submodules, or a source archive,
#     which has no submodule) and the system has zlib: the system's;
#   - neither, in a git checkout: the submodule is fetched (said first; not
#     under -n), the one case in which make uses the network;
#   - none of these: an error that names both remedies.
# `make SYSTEM_ZLIB=1` links the system's zlib (-lz) whatever is bundled.
# ----------------------------------------------------------------------------
DEPS_SH = src/deps/check_deps.sh
deps_sh = CXX='$(CXX)' CC='$(CC)' EXTRA_CXXFLAGS='$(EXTRA_CXXFLAGS)' SYSTEM_ZLIB='$(SYSTEM_ZLIB)' sh $(DEPS_SH)
ZLIB_DIR = third_party/zlib
ZLIB_FETCH_CMD = git submodule update --init $(ZLIB_DIR)
ifneq ($(SYSTEM_ZLIB),1)
  override SYSTEM_ZLIB :=
endif

# Goals that compile nothing: no detection, no summary, no error for them
NOBUILD_GOALS := clean lib45-clean coverage-clean coverage-report uninstall uninstall_local man \
                 check-deps docker docker-runtime test-distros show-lib-deps lib45-sizes cppcheck
BUILDING := $(if $(MAKECMDGOALS),$(if $(filter-out $(NOBUILD_GOALS),$(MAKECMDGOALS)),1),1)

ifeq ($(BUILDING),1)
  ifeq ($(origin M65_DEPS),undefined)
    M65_DEPS := $(shell $(deps_sh) --probe)
    M65_DEPS_FIRST := 1
    # no zlib at all, in a git checkout: the submodule is fetched
    ifeq ($(SYSTEM_ZLIB)$(filter zlib zlib-bundled,$(M65_DEPS))$(findstring n,$(firstword -$(MAKEFLAGS))),)
      ifneq ($(filter zlib-git,$(M65_DEPS)),)
        $(info $(ZLIB_DIR) is empty and the system has no zlib: fetching the bundled one ($(ZLIB_FETCH_CMD)))
        ZLIB_FETCH_TRIED := $(shell $(ZLIB_FETCH_CMD) >&2; echo yes)
        M65_DEPS := $(shell $(deps_sh) --probe)
      endif
    endif
  endif
  export M65_DEPS
  ifeq ($(SYSTEM_ZLIB),)
    ZLIB_MODE := $(if $(filter zlib-bundled,$(M65_DEPS)),bundled,$(if $(filter zlib,$(M65_DEPS)),system))
  else
    ZLIB_MODE := $(if $(filter zlib,$(M65_DEPS)),system)
  endif
  ifeq ($(origin HAVE_SQLITE),undefined)
    HAVE_SQLITE := $(if $(filter sqlite,$(M65_DEPS)),1)
  endif
  ifeq ($(origin HAVE_FUSE3),undefined)
    HAVE_FUSE3 := $(if $(filter fuse3,$(M65_DEPS)),1)
  endif
endif
# (only 1 is "yes": HAVE_SQLITE=0 and HAVE_SQLITE= both build without it)
ifneq ($(HAVE_SQLITE),1)
  override HAVE_SQLITE :=
endif
ifneq ($(HAVE_FUSE3),1)
  override HAVE_FUSE3 :=
endif

ifeq ($(HAVE_SQLITE),1)
  SQLITE_CFLAGS := -DHAVE_SQLITE
  SQLITE_LIBS := -lsqlite3
endif
ifeq ($(HAVE_FUSE3),1)
  FUSE3_CFLAGS := $(shell pkg-config --cflags fuse3) -DHAVE_FUSE3
  FUSE3_LIBS := $(shell pkg-config --libs fuse3)
  # macFUSE turns on its Darwin API extensions by default (other statfs and
  # readdir signatures): disk45 uses the standard libfuse 3 API (#1074)
  ifeq ($(shell uname -s),Darwin)
    FUSE3_CFLAGS += -DFUSE_DARWIN_ENABLE_EXTENSIONS=0
  endif
endif
ifeq ($(ZLIB_MODE),bundled)
  ZLIB_CFLAGS := -I$(ZLIB_DIR)
  ZLIB_LIBS = $(LIB_DIR)/lib45-zlib.a
  ZLIB_DEP = $(LIB_DIR)/lib45-zlib.a
else
  ZLIB_LIBS := -lz
endif

# The top-level make of a build, once: a clear error for a missing required
# dependency, then (for the goals that build the tools; not under -s) what is
# in and what is left out
ifeq ($(M65_DEPS_FIRST),1)
  ifeq ($(filter cxx,$(M65_DEPS)),)
    $(error No C++17 compiler: '$(CXX)' is missing or too old (GCC 11 or newer, or clang; another one: make CXX=clang++). Install: $(shell $(deps_sh) --hint base))
  endif
  ifeq ($(ZLIB_MODE),)
    ifeq ($(SYSTEM_ZLIB),1)
      $(error SYSTEM_ZLIB=1, but the system's zlib headers (zlib.h) were not found. Install: $(shell $(deps_sh) --hint zlib) (or build without SYSTEM_ZLIB=1, with the bundled zlib))
    endif
    $(error No zlib for disk45: $(ZLIB_DIR) (the bundled zlib, a git submodule) is empty$(if $(ZLIB_FETCH_TRIED), and could not be fetched), and the system has no zlib headers. Either $(if $(filter zlib-git,$(M65_DEPS)),fetch it: $(ZLIB_FETCH_CMD),unpack zlib's source (https://github.com/madler/zlib) there (in a git clone: $(ZLIB_FETCH_CMD))) - or install the system's: $(shell $(deps_sh) --hint zlib))
  endif
  ifeq ($(ZLIB_MODE),bundled)
    ifeq ($(filter cc,$(M65_DEPS)),)
      $(error No C compiler for the bundled zlib ($(ZLIB_DIR)): '$(CC)' does not work. Another one: make CC=clang; or the system's zlib: make SYSTEM_ZLIB=1)
    endif
  endif
  ifneq ($(if $(MAKECMDGOALS),$(filter all lib stdlib install install_local parallel-build lib45-libraries bin/%,$(MAKECMDGOALS)),1),)
    ifeq ($(findstring s,$(firstword -$(MAKEFLAGS))),)
      $(info Configuration ($(CXX); `make check-deps` for all of it):)
      $(info $(empty)  zlib (.gz, .zip images): $(if $(filter bundled,$(ZLIB_MODE)),bundled ($(ZLIB_DIR), built with $(CC)),system$(if $(SYSTEM_ZLIB), (SYSTEM_ZLIB=1), - $(ZLIB_DIR) is empty$(if $(filter zlib-git,$(M65_DEPS)),; the bundled one: $(ZLIB_FETCH_CMD)))))
      $(info $(empty)  disk45 catalog (SQLite): $(if $(HAVE_SQLITE),yes,no - $(if $(filter sqlite,$(M65_DEPS)),HAVE_SQLITE is off,$(shell $(deps_sh) --add sqlite))))
      $(info $(empty)  disk45 mount   (FUSE 3): $(if $(HAVE_FUSE3),yes,no - $(if $(filter fuse3,$(M65_DEPS)),HAVE_FUSE3 is off,$(shell $(deps_sh) --add fuse))))
    endif
  endif
endif
SRC_DIR = src/main
OBJ_DIR = obj
BIN_DIR = bin
LIB_DIR = lib45

# ----------------------------------------------------------------------------
# Sanitizer build (#1098): `make SANITIZE=1` compiles the tools with
# AddressSanitizer and UndefinedBehaviorSanitizer, their objects and archives
# in directories of their own (obj-san/, lib45-san/), so switching back and
# forth recompiles nothing. The tools are still bin/'s (every test runs them
# from there): $(BIN_DIR)/.flavor names the build they are from, and a tool is
# linked again when it changes. `make sanitize-test` builds them and runs
# make test and test_lto.sh, the reports in build/sanitize/.
# ----------------------------------------------------------------------------
ifeq ($(SANITIZE),1)
  SANITIZE_FLAGS = -fsanitize=address,undefined -fno-omit-frame-pointer -g
  EXTRA_CXXFLAGS += $(SANITIZE_FLAGS)
  # (a test that links a program with the installed libca45.a needs them too)
  export SANITIZE_FLAGS
  OBJ_DIR = obj-san
  LIB_DIR = lib45-san
  FLAVOR = sanitize
else
  override SANITIZE :=
  FLAVOR = plain
endif
FLAVOR_STAMP = $(BIN_DIR)/.flavor
$(FLAVOR_STAMP): FORCE
	@mkdir -p $(BIN_DIR)
	@[ -f $@ ] && [ "`cat $@`" = '$(FLAVOR)' ] || echo '$(FLAVOR)' > $@

CC_TARGET = $(BIN_DIR)/cc45
CA_TARGET = $(BIN_DIR)/ca45
CP_TARGET = $(BIN_DIR)/cp45
AL_TARGET = $(BIN_DIR)/al45
AF_TARGET = $(BIN_DIR)/af45
CL_TARGET = $(BIN_DIR)/cl45
NM_TARGET = $(BIN_DIR)/nm45
PACK_TARGET = $(BIN_DIR)/pack45
FONT_TARGET = $(BIN_DIR)/font45
DEPLOY_TARGET = $(BIN_DIR)/deploy45
LN_TARGET = $(BIN_DIR)/ln45
AR_TARGET = $(BIN_DIR)/ar45
TUNE_TARGET = $(BIN_DIR)/tune45
DBG45_TARGET = $(BIN_DIR)/dbg45
OD_TARGET = $(BIN_DIR)/objdump45
DISK_TARGET = $(BIN_DIR)/disk45
ASMCVT45_TARGET = $(BIN_DIR)/asmCvt45
BASIC_TARGET = $(BIN_DIR)/basic45

MAN_DIR = man

PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
LIBDIR ?= $(PREFIX)/lib/cc45
INCDIR ?= $(PREFIX)/include/cc45
# libca45 (the assembler as a C++ library) and its header include/ca45/ca45.hpp
CXXLIBDIR ?= $(PREFIX)/lib
CXXINCDIR ?= $(PREFIX)/include
MANDIR ?= $(PREFIX)/share/man/man1
# the language server (tools/ide/lsp-server's bundle, run with node): editors find it beside cc45
LSPDIR ?= $(PREFIX)/share/cc45/lsp-server
# the licence and the runtime library exception (COPYING.RUNTIME, #1213): what programs built with the suite may do
DOCDIR ?= $(PREFIX)/share/doc/m65compiler

# ============================================================================
# lib45 LIBRARY DEFINITIONS
# ============================================================================

# (Each archive is made anew: ar rcs adds and replaces members but never
# drops one, so an object taken out of a list would stay in an existing archive.)

# lib45-common: Object format, symbols, config, utilities, diagnostics, debug info, source tracking
$(LIB_DIR)/lib45-common.a: $(addprefix $(OBJ_DIR)/, \
    O45Reader.o O45Writer.o O45DebugSections.o O45Emitter.o O45Archive.o \
    O45Linker.o Logger.o AssemblerOpcodeDatabase.o ConfigLoader.o Pack45.o CpuCycles.o BudgetCheck.o BudgetCheckAsm.o Lint.o LintRules.o)
	@mkdir -p $(LIB_DIR)
	@rm -f $@
	$(AR) rcs $@ $^

# lib45-c-compile: C compiler frontend (Lexer, Parser, AST, Validator)
$(LIB_DIR)/lib45-c-compile.a: $(addprefix $(OBJ_DIR)/, \
    Lexer.o Parser.o AST.o TypeSystem.o TypeInfo.o ConstEval.o)
	@mkdir -p $(LIB_DIR)
	@rm -f $@
	$(AR) rcs $@ $^

# lib45-ir: Intermediate representation (basic IR structures, no codegen)
$(LIB_DIR)/lib45-ir.a: $(addprefix $(OBJ_DIR)/, \
    IRBuilder.o IRBuilderLoopIdiom.o IRBuilderFixed.o IRBuilderFar.o IRBuilderStriped.o IRPrinter.o IROptimizer.o WidthNarrowing.o KnownBits.o IRInline.o VRegAllocator.o CLint.o UnpackFormats.o)
	@mkdir -p $(LIB_DIR)
	@rm -f $@
	$(AR) rcs $@ $^

# libcc45cg: the back end as a library (#1026: include/cc45cg.hpp; the IR to
# ca45 assembly, for cc45 and for ln45's link-time code generation)
$(LIB_DIR)/libcc45cg.a: $(addprefix $(OBJ_DIR)/, cc45cg.o cc45cgReport.o IRCodeGen.o SacSlotShare.o IRSerializer.o BuildId.o)
	@mkdir -p $(LIB_DIR)
	@rm -f $@
	$(AR) rcs $@ $^

# lib45-opt: Optimization passes
$(LIB_DIR)/lib45-opt.a: $(addprefix $(OBJ_DIR)/, \
    ConstantFolder.o LoopInterchange.o FunctionAnalyzer.o \
    OptimizationCatalog.o AddressTemplateDetector.o)
	@mkdir -p $(LIB_DIR)
	@rm -f $@
	$(AR) rcs $@ $^

# lib45-codegen: Code generation & assembly (includes preprocessor & emitter)
$(LIB_DIR)/lib45-codegen.a: $(addprefix $(OBJ_DIR)/, \
    Preprocessor.o M65Emitter.o \
    AsmMacro.o AssemblerLexer.o AssemblerParser.o AssemblerExpression.o SymbolSuggester.o \
    AssemblerOptimizer.o AssemblerSimulatedOps.o Assembler6502Lower.o AssemblerGenerator.o OpEffect.o Ca45Object.o)
	@mkdir -p $(LIB_DIR)
	@rm -f $@
	$(AR) rcs $@ $^

# libca45: ca45's assembler as a library (#117; include/ca45/ca45.hpp, an
# installed library: `make install` puts it in $(CXXLIBDIR)). Self-contained:
# a program links only this archive. ca45 itself links it.
LIBCA45 = $(LIB_DIR)/libca45.a
LIBCA45_OBJS = $(addprefix $(OBJ_DIR)/, \
    Ca45Lib.o AsmMacro.o AssemblerLexer.o AssemblerParser.o AssemblerExpression.o \
    AssemblerOptimizer.o AssemblerSimulatedOps.o Assembler6502Lower.o AssemblerGenerator.o AssemblerOpcodeDatabase.o \
    OpEffect.o SymbolSuggester.o M65Emitter.o Logger.o O45Reader.o)
# Position-independent, so a shared object (mmsim's 45GS02 plugin) can link it
$(LIBCA45_OBJS): CXXFLAGS += -fPIC
# The archive is one object whose only global names are the ca45:: API: every
# other symbol it defines (AssemblerParser, MachineState, Logger, the std
# templates it instantiates...) is renamed __ca45_<name>, so a program with a
# class of the same name links (and a plugin host's symbols cannot replace
# ca45's own). Its section groups (COMDAT) are removed too: a group keeps its
# original name, so the linker would drop ca45's copy of an inline function
# for the program's, and the renamed symbols with it (a call to address 0).
# ca45 and the tests use the internals: libca45-int.a, the plain objects.
LIBCA45_INT = $(LIB_DIR)/libca45-int.a
$(LIBCA45): $(LIBCA45_OBJS)
	@mkdir -p $(LIB_DIR)
	@rm -f $@
	$(LD) -r -o $(OBJ_DIR)/libca45.o $^
	$(NM) -g --defined-only $(OBJ_DIR)/libca45.o | awk '$$3 !~ /^_ZNK?4ca45/ { print $$3, "__ca45_" $$3 }' > $(OBJ_DIR)/libca45.syms
	$(OBJCOPY) --redefine-syms=$(OBJ_DIR)/libca45.syms --remove-section=.group $(OBJ_DIR)/libca45.o
	$(AR) rcs $@ $(OBJ_DIR)/libca45.o
$(LIBCA45_INT): $(LIBCA45_OBJS)
	@mkdir -p $(LIB_DIR)
	@rm -f $@
	$(AR) rcs $@ $^

libca45: $(LIBCA45)

# lib45-phases: code of earlier development phases that no tool links (IPO,
# bank assignment, link-time optimization coordination, benchmarking, learning
# and tuning hooks, DWARF output, AST-level optimizers, field striping;
# O45Linker's analysis passes, see
# doc/architecture/cross-module-optimization.md). Built so it keeps compiling;
# a static library adds nothing to a program that does not use it.
$(LIB_DIR)/lib45-phases.a: $(addprefix $(OBJ_DIR)/, \
    AdaptiveLearnerIntegration.o AdaptiveThresholdAdjuster.o \
    AlgebraicSimplification.o \
    BenchmarkComparativeAnalyzer.o BenchmarkCompilerIntegration.o \
    BenchmarkExecutor.o BenchmarkMetricsCollector.o \
    BenchmarkReportGenerator.o BenchmarkingSuite.o BranchOptimization.o \
    CallGraphAnalyzer.o CallPatternAnalyzer.o CoOptimizationApplier.o \
    CoOptimizationSelector.o \
    CommonSubexpressionElimination.o ComparativePerformanceAnalyzer.o \
    CompilationProfiler.o CompilationSignalCollector.o \
    CompilerDecisionLogic.o CompilerHookIntegrator.o CopyPropagation.o \
    CrossModuleEnhancer.o DIEBuilder.o \
    DeadStoreElimination.o DebugInfoBuilder.o DependencyTracker.o \
    DevirtualizationDetector.o DevirtualizationHints.o EnhancedDiagnostic.o \
    EscapeAnalysis.o FarAddressCodeGenerator.o FarAddressMemorySupport.o \
    FeedbackCoordinator.o FieldCachingAnalyzer.o \
    FieldCachingLinkerIntegration.o \
    GlobalPointerFieldDatabase.o \
    GlobalValueNumbering.o HookIntegration.o HotSpotProfiler.o \
    InlineSelector.o \
    InterTUPatternDetector.o IterationManager.o \
    LearnerBasedOptimizationSelector.o LearnerFeedbackRecorder.o \
    LineNumberProgram.o \
    LoopIdiomRegistry.o LoopInvariantCodeMotion.o LoopOptimizer.o \
    MathLibraryOptimization.o O45DwarfSerialization.o \
    OnlineLearner.o \
    OptimizationController.o \
    OptimizationEffectivenessCollector.o OptimizationHintCollector.o \
    OptimizationLearner.o OptimizationPatternAnalyzer.o \
    OptimizationProfileDatabase.o OptimizationSelector.o \
    PatternBasedOptimizationSelector.o PatternRecognitionEngine.o \
    PeepholeOptimization.o RedundantLoadElimination.o \
    RegisterResidentLoops.o ScopeManager.o SourceLocationTracker.o \
    StrengthReduction.o StructFieldStriper.o TableDrivenDispatch.o \
    TemplateOptimizationPass.o TemplateOptimizationSystem.o \
    TemplateRegistry.o TuningHooks.o \
    O45LinkerPhases.o \
    OptimizeStagePhases.o CodegenStagePhases.o)
	@mkdir -p $(LIB_DIR)
	@rm -f $@
	$(AR) rcs $@ $^

# lib45-basic: BASIC language features
$(LIB_DIR)/lib45-basic.a: $(addprefix $(OBJ_DIR)/, \
    BasicTokenizer.o PETSCIIEncoder.o BasicEmitter.o BasicPreprocessor.o \
    BasicDocGenerator.o BasicValidator.o LabelBasedSourceParser.o \
    SymbolExpressionEvaluator.o BasicMinifier.o BasicTooling.o \
    BasicCharacterMap.o BasicDocumentationGenerator.o BasicStructures.o \
    BasicArchiveSupport.o BasicStandardLibrary.o BasicVarRenamer.o BasicStructured.o \
    BasicDecompiler.o BasicConvert.o BasicFormatter.o BasicLister.o BasicDataLoader.o BasicCompiler.o)
	@mkdir -p $(LIB_DIR)
	@rm -f $@
	$(AR) rcs $@ $^

# lib45-audio: Audio and procedural music generation (includes Phase 12-18)
$(LIB_DIR)/lib45-audio.a: $(addprefix $(OBJ_DIR)/, \
    Song.o Track.o Pattern.o Sequencer.o PlaybackEngine.o \
    Scale.o Chord.o ChordProgression.o \
    MelodicGenerator.o HarmonicGenerator.o RhythmicGenerator.o \
    ProceduralComposer.o \
    JazzComposer.o AmbientComposer.o TechnoComposer.o \
    FolkComposer.o ClassicalComposer.o ChiptureComposer.o RagtimeComposer.o \
    SIDChip.o AudioDriver.o DIGIAudio.o \
    KeyboardController.o SynthesizerUI.o \
    Effect.o EffectsChain.o)
	@mkdir -p $(LIB_DIR)
	@rm -f $@
	$(AR) rcs $@ $^

# lib45-tools: Disk utilities, format converters (includes optional FUSE3 support).
# Not disk45's catalog (disk45_catalog.o, the one user of SQLite): asmCvt45
# and basic45 link this archive too, and need no SQLite (#619)
LIB45_TOOLS_OBJS = $(addprefix $(OBJ_DIR)/, \
    disk45_sd.o SdCardImage.o DiskImage.o DiskImageFactory.o BAMOperations.o \
    D64Image.o D71Image.o D81Image.o D65Image.o ArkImage.o ArcImage.o \
    LnxImage.o TapImage.o T64Image.o G64Image.o D80Image.o GeosCvtImage.o \
    P00Image.o X64Image.o ZipcodeImage.o D90Image.o CmdImage.o NibImage.o \
    Gcr.o GcrTracks.o Lz77.o ZipArchive.o \
    GzipHelper.o AsmParser.o AsmWriter.o Ca45Parser.o Ca45Writer.o \
    Ca65Parser.o Ca65Writer.o AcmeParser.o AcmeWriter.o OscarParser.o \
    OscarWriter.o Merlin64Parser.o Merlin64Writer.o X65Parser.o X65Writer.o BsaParser.o BsaWriter.o \
    FormatDetection.o KickAssemblerParser.o KickAssemblerWriter.o DialectReader.o)

ifeq ($(HAVE_FUSE3),1)
  LIB45_TOOLS_OBJS += $(OBJ_DIR)/disk45_fuse.o
endif

$(LIB_DIR)/lib45-tools.a: $(LIB45_TOOLS_OBJS) $(OBJ_DIR)/disk45.config
	@mkdir -p $(LIB_DIR)
	@rm -f $@
	$(AR) rcs $@ $(filter %.o,$^)

# lib45-zlib: the bundled zlib (third_party/zlib, a git submodule; #620), what
# disk45 uses of it (inflate, deflate, crc32; not its gz* file functions),
# built as it is: no ./configure, nothing written in its directory, its own
# warnings off. Only without SYSTEM_ZLIB=1 and when the submodule is there.
ZLIB_SRCS = adler32.c compress.c crc32.c deflate.c inffast.c inflate.c inftrees.c trees.c zutil.c
ZLIB_OBJS = $(patsubst %.c,$(OBJ_DIR)/zlib/%.o,$(ZLIB_SRCS))
$(OBJ_DIR)/zlib/%.o: $(ZLIB_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) -O2 -w $(EXTRA_CFLAGS) -I$(ZLIB_DIR) -MMD -MP -c $< -o $@
$(LIB_DIR)/lib45-zlib.a: $(ZLIB_OBJS) | $(LIB_DIR)
	@rm -f $@
	$(AR) rcs $@ $^
# the sources that include <zlib.h>: the bundled header with the bundled
# library, compiled again when the zlib used changes (disk45.config)
ZLIB_USERS = $(OBJ_DIR)/GzipHelper.o $(OBJ_DIR)/ZipArchive.o $(OBJ_DIR)/disk45_main.o
$(ZLIB_USERS): CXXFLAGS += $(ZLIB_CFLAGS)
$(OBJ_DIR)/GzipHelper.o $(OBJ_DIR)/ZipArchive.o: $(OBJ_DIR)/disk45.config

# ============================================================================
# BINARY BUILD RULES
# ============================================================================

# (a tool or test program linked by one flavor is linked again by the other)
$(CC_TARGET) $(CA_TARGET) $(NM_TARGET) $(PACK_TARGET) $(FONT_TARGET) $(LN_TARGET) $(AR_TARGET) $(OD_TARGET) \
  $(DISK_TARGET) $(ASMCVT45_TARGET) $(BASIC_TARGET) $(TUNE_TARGET) $(DBG45_TARGET) $(DEPLOY_TARGET) \
  $(BIN_DIR)/test_validation $(BIN_DIR)/test_o45 $(BIN_DIR)/test_ast_walker $(BIN_DIR)/test_const_eval: $(FLAVOR_STAMP)

all: $(CC_TARGET) $(CA_TARGET) $(CP_TARGET) $(AL_TARGET) $(AF_TARGET) $(CL_TARGET) $(NM_TARGET) $(PACK_TARGET) $(FONT_TARGET) $(LN_TARGET) \
     $(AR_TARGET) $(OD_TARGET) $(DISK_TARGET) $(ASMCVT45_TARGET) $(BASIC_TARGET) $(TUNE_TARGET) $(DBG45_TARGET) $(DEPLOY_TARGET) stdlib | $(LIB_DIR)/lib45-audio.a $(LIB_DIR)/lib45-phases.a

# The library's make: in parallel, a job per core, unless this make has -j
# (then it shares this one's jobs); ~400 objects one at a time took minutes
LIB_MAKE = $(MAKE) -C lib $(if $(filter -j% --jobserver%,$(MAKEFLAGS)),,-j$(shell nproc 2>/dev/null || echo 2))

# Rebuild stdlib whenever cc45 or ca45 changes
stdlib: $(CC_TARGET) $(CA_TARGET) $(AR_TARGET)
	$(LIB_MAKE)

man: $(MAN_DIR)/cc45.1 $(MAN_DIR)/ca45.1 $(MAN_DIR)/cp45.1 $(MAN_DIR)/ln45.1 $(MAN_DIR)/nm45.1 $(MAN_DIR)/ar45.1 $(MAN_DIR)/objdump45.1 \
     $(MAN_DIR)/disk45.1 $(MAN_DIR)/basic45.1 $(MAN_DIR)/asmCvt45.1 $(MAN_DIR)/tune45.1 $(MAN_DIR)/dbg45.1 $(MAN_DIR)/pack45.1 \
     $(MAN_DIR)/deploy45.1 $(MAN_DIR)/font45.1 $(MAN_DIR)/al45.1 $(MAN_DIR)/af45.1 $(MAN_DIR)/cl45.1

$(MAN_DIR)/%.1: doc/bin/%.md
	@mkdir -p $(MAN_DIR)
	pandoc -s -t man $< -o $@ -M title="$(basename $(notdir $@))" -M section="1" -M date="$(shell date +%F)" -M footer="$(basename $(notdir $@)) manual" -M header="User Commands"

# Define pipeline object files (compiler-only)
PIPELINE_OBJECTS = $(addprefix $(OBJ_DIR)/, \
    CompilationPipeline.o PreprocessStage.o ParseStage.o OptimizeStage.o \
    CodegenStage.o AssemblyStage.o LinkingStage.o CcTemp.o)

# C Compiler (cc45) - uses all libraries plus pipeline objects
# Note: Link order matters - list libraries twice to resolve circular dependencies
# cc45 pipeline invokes ca45 externally, so ca45 must be built first
$(CC_TARGET): $(CA_TARGET)
$(CC_TARGET): $(OBJ_DIR)/cc45_main.o $(PIPELINE_OBJECTS) | $(LIB_DIR)
$(CC_TARGET): $(LIB_DIR)/libcc45cg.a $(LIB_DIR)/lib45-opt.a $(LIB_DIR)/lib45-codegen.a \
              $(LIB_DIR)/lib45-ir.a $(LIB_DIR)/lib45-c-compile.a $(LIB_DIR)/lib45-common.a
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ_DIR)/cc45_main.o $(PIPELINE_OBJECTS) \
	  $(LIB_DIR)/libcc45cg.a $(LIB_DIR)/lib45-opt.a $(LIB_DIR)/lib45-codegen.a $(LIB_DIR)/lib45-ir.a \
	  $(LIB_DIR)/lib45-c-compile.a $(LIB_DIR)/lib45-common.a \
	  $(LIB_DIR)/libcc45cg.a $(LIB_DIR)/lib45-opt.a $(LIB_DIR)/lib45-ir.a

# Preprocessor (cp45) - symlink to cc45
$(CP_TARGET): $(CC_TARGET)
	@mkdir -p $(BIN_DIR)
	ln -sf cc45 $(CP_TARGET)

# Assembler (ca45) - the assembler from libca45, its preprocessor and .o45
# output from codegen + common
$(CA_TARGET): $(OBJ_DIR)/ca45_main.o $(OBJ_DIR)/AsmLint.o $(OBJ_DIR)/AsmLintFlow.o $(OBJ_DIR)/AsmStyle.o | $(LIB_DIR)
$(CA_TARGET): $(LIBCA45_INT) $(LIB_DIR)/lib45-codegen.a $(LIB_DIR)/lib45-common.a
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ_DIR)/ca45_main.o $(OBJ_DIR)/AsmLint.o $(OBJ_DIR)/AsmLintFlow.o $(OBJ_DIR)/AsmStyle.o $(LIBCA45_INT) $(LIB_DIR)/lib45-codegen.a $(LIB_DIR)/lib45-common.a

# The standard library through cl45 (its C) and al45 (its assembly): prints
# the findings; none when it is clean (#199, doc/architecture/lint.md)
lint-lib: $(CL_TARGET) $(AL_TARGET)
	@$(MAKE) -s --no-print-directory -C lib lint | sed 's|^\([a-z_0-9]*/\)|lib/\1|'

# The C linter (cl45) - symlink to cc45 (#199)
$(CL_TARGET): $(CC_TARGET)
	@mkdir -p $(BIN_DIR)
	ln -sf cc45 $(CL_TARGET)

# The assembly linter (al45) - symlink to ca45 (#64, #199)
$(AL_TARGET): $(CA_TARGET)
	@mkdir -p $(BIN_DIR)
	ln -sf ca45 $(AL_TARGET)

# The assembly formatter (af45) - symlink to ca45 (#611)
$(AF_TARGET): $(CA_TARGET)
	@mkdir -p $(BIN_DIR)
	ln -sf ca45 $(AF_TARGET)

# Symbol Inspector (nm45) - uses common
$(NM_TARGET): $(OBJ_DIR)/nm45_main.o | $(LIB_DIR)
$(NM_TARGET): $(LIB_DIR)/libcc45cg.a $(LIB_DIR)/lib45-ir.a $(LIB_DIR)/lib45-common.a
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ_DIR)/nm45_main.o $(LIB_DIR)/libcc45cg.a $(LIB_DIR)/lib45-ir.a $(LIB_DIR)/lib45-common.a

# deploy45: a program or disk image to a MEGA65 or an Ultimate 64 (#145)
$(DEPLOY_TARGET): $(OBJ_DIR)/deploy45_main.o $(OBJ_DIR)/U64Http.o $(OBJ_DIR)/Logger.o
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ_DIR)/deploy45_main.o $(OBJ_DIR)/U64Http.o $(OBJ_DIR)/Logger.o

# Packer (pack45, #345) - uses common; --image reads images with font45's
# stb_image (Font45Stb.o, #666)
$(PACK_TARGET): $(OBJ_DIR)/pack45_main.o $(OBJ_DIR)/PackAudio.o $(OBJ_DIR)/Font45Stb.o $(OBJ_DIR)/Font45.o | $(LIB_DIR)
$(PACK_TARGET): $(LIB_DIR)/lib45-common.a
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ_DIR)/pack45_main.o $(OBJ_DIR)/PackAudio.o $(OBJ_DIR)/Font45Stb.o $(OBJ_DIR)/Font45.o $(LIB_DIR)/lib45-common.a

# Fonts (font45, #466) - uses common
$(FONT_TARGET): $(OBJ_DIR)/font45_main.o $(OBJ_DIR)/Font45.o $(OBJ_DIR)/Font45Stb.o $(OBJ_DIR)/Font45Cells.o $(OBJ_DIR)/Font45Vector.o $(LIB_DIR)/lib45-common.a | $(LIB_DIR)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ_DIR)/font45_main.o $(OBJ_DIR)/Font45.o $(OBJ_DIR)/Font45Stb.o $(OBJ_DIR)/Font45Cells.o $(OBJ_DIR)/Font45Vector.o $(LIB_DIR)/lib45-common.a

# Linker (ln45) - uses linker + opt + common
# (with the back end and the assembler: link-time code generation, #1051)
$(LN_TARGET): $(OBJ_DIR)/ln45_main.o $(OBJ_DIR)/LtoRegen.o | $(LIB_DIR)
$(LN_TARGET): $(LIB_DIR)/libcc45cg.a $(LIB_DIR)/lib45-opt.a $(LIB_DIR)/lib45-ir.a $(LIB_DIR)/lib45-codegen.a \
              $(LIBCA45_INT) $(LIB_DIR)/lib45-common.a
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ_DIR)/ln45_main.o $(OBJ_DIR)/LtoRegen.o \
	  $(LIB_DIR)/libcc45cg.a $(LIB_DIR)/lib45-opt.a $(LIB_DIR)/lib45-ir.a $(LIB_DIR)/lib45-codegen.a \
	  $(LIBCA45_INT) $(LIB_DIR)/lib45-common.a \
	  $(LIB_DIR)/libcc45cg.a $(LIB_DIR)/lib45-opt.a $(LIB_DIR)/lib45-ir.a $(LIB_DIR)/lib45-common.a

# Archiver (ar45) - uses common
# tune45, with reSIDfp (third_party/libresidfp, built as it is: its own
# warnings off) for tune45 play
RESIDFP_DIR = third_party/libresidfp/src
RESIDFP_SRCS = $(wildcard $(RESIDFP_DIR)/*.cpp) $(RESIDFP_DIR)/version.cc \
               $(RESIDFP_DIR)/resample/SincResampler.cpp $(RESIDFP_DIR)/residfp/residfp.cpp
RESIDFP_OBJS = $(patsubst $(RESIDFP_DIR)/%,$(OBJ_DIR)/residfp/%.o,$(RESIDFP_SRCS))
$(OBJ_DIR)/residfp/%.o: $(RESIDFP_DIR)/%
	@mkdir -p $(dir $@)
	$(CXX) -std=c++17 -O2 -pthread -w -I$(RESIDFP_DIR) -MMD -MP -c $< -o $@
$(LIB_DIR)/lib45-residfp.a: $(RESIDFP_OBJS) | $(LIB_DIR)
	$(AR) rcs $@ $^
$(OBJ_DIR)/TuneAudio.o: CXXFLAGS += -I$(RESIDFP_DIR)
TUNE_OBJS = $(OBJ_DIR)/tune45_main.o $(OBJ_DIR)/TuneCompiler.o $(OBJ_DIR)/TunePlayer.o $(OBJ_DIR)/TunePack.o $(OBJ_DIR)/TuneAudio.o \
            $(OBJ_DIR)/TuneCreate.o $(OBJ_DIR)/TuneMidi.o $(OBJ_DIR)/TuneMod.o $(OBJ_DIR)/TuneTracker.o $(OBJ_DIR)/TuneSid.o $(OBJ_DIR)/SidFile.o $(OBJ_DIR)/CpuCycles.o \
            $(OBJ_DIR)/BasicTooling.o $(OBJ_DIR)/Logger.o $(OBJ_DIR)/Pack45.o $(OBJ_DIR)/PackAudio.o
$(TUNE_TARGET): $(TUNE_OBJS) $(LIB_DIR)/lib45-residfp.a
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -pthread -o $@ $(TUNE_OBJS) $(LIB_DIR)/lib45-residfp.a

# dbg45, the source-level debugger on xemu's monitor (#202)
DBG45_OBJS = $(OBJ_DIR)/dbg45_main.o $(OBJ_DIR)/Dbg45.o $(OBJ_DIR)/Dbg45Dap.o $(OBJ_DIR)/DbgFile.o $(OBJ_DIR)/XemuMonitor.o \
             $(OBJ_DIR)/U64Target.o $(OBJ_DIR)/U64Http.o $(OBJ_DIR)/Logger.o
$(DBG45_TARGET): $(DBG45_OBJS)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(DBG45_OBJS)

$(AR_TARGET): $(OBJ_DIR)/ar45_main.o | $(LIB_DIR)
$(AR_TARGET): $(LIB_DIR)/lib45-common.a
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ_DIR)/ar45_main.o $(LIB_DIR)/lib45-common.a

# Object Disassembler (objdump45) - uses codegen, basic, common
$(OD_TARGET): $(OBJ_DIR)/objdump45_main.o $(OBJ_DIR)/objdump45_html.o $(OBJ_DIR)/objdump45_tree.o $(OBJ_DIR)/objdump45_analysis.o | $(LIB_DIR)
$(OD_TARGET): $(LIB_DIR)/libcc45cg.a $(LIB_DIR)/lib45-ir.a $(LIB_DIR)/lib45-codegen.a $(LIB_DIR)/lib45-basic.a $(LIB_DIR)/lib45-common.a
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ_DIR)/objdump45_main.o $(OBJ_DIR)/objdump45_html.o $(OBJ_DIR)/objdump45_tree.o $(OBJ_DIR)/objdump45_analysis.o $(LIB_DIR)/libcc45cg.a $(LIB_DIR)/lib45-ir.a $(LIB_DIR)/lib45-codegen.a $(LIB_DIR)/lib45-basic.a $(LIB_DIR)/lib45-common.a

# Disk Utility (disk45) - uses tools + common; its catalog (SQLite) only when
# SQLite is there (HAVE_SQLITE)
ifeq ($(HAVE_SQLITE),1)
  DISK45_CATALOG_OBJ = $(OBJ_DIR)/disk45_catalog.o
endif
$(DISK_TARGET): $(OBJ_DIR)/disk45_main.o $(DISK45_CATALOG_OBJ) | $(LIB_DIR)
$(DISK_TARGET): $(LIB_DIR)/lib45-tools.a $(LIB_DIR)/lib45-basic.a $(LIB_DIR)/lib45-common.a $(ZLIB_DEP)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ_DIR)/disk45_main.o $(DISK45_CATALOG_OBJ) $(LIB_DIR)/lib45-tools.a $(LIB_DIR)/lib45-basic.a $(LIB_DIR)/lib45-common.a $(ZLIB_LIBS) $(SQLITE_LIBS) $(FUSE3_LIBS)

# What disk45 is built with, in a file that changes only when that does:
# disk45_main.o (its #ifdef HAVE_SQLITE / HAVE_FUSE3), the sources that
# include <zlib.h> and the archive are made again when a library appears or
# is turned off, or the zlib used changes
DISK45_CONFIG = sqlite=$(HAVE_SQLITE) fuse3=$(HAVE_FUSE3) zlib=$(ZLIB_MODE)
$(OBJ_DIR)/disk45.config: FORCE | $(OBJ_DIR)
	@[ -f $@ ] && [ "`cat $@`" = '$(DISK45_CONFIG)' ] || echo '$(DISK45_CONFIG)' > $@
FORCE:

# Assembly Format Converter (asmCvt45) - uses tools, codegen, opt + common
$(ASMCVT45_TARGET): $(OBJ_DIR)/asmCvt45_main.o | $(LIB_DIR)
$(ASMCVT45_TARGET): $(LIB_DIR)/lib45-tools.a $(LIB_DIR)/lib45-codegen.a \
                   $(LIB_DIR)/lib45-common.a
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ_DIR)/asmCvt45_main.o $(LIB_DIR)/lib45-tools.a $(LIB_DIR)/lib45-codegen.a $(LIB_DIR)/lib45-common.a

# BASIC Compiler (basic45) - uses basic + tools + common; --compile (#369)
# cc45's IR passes and code generator too
$(BASIC_TARGET): $(OBJ_DIR)/basic45_main.o $(OBJ_DIR)/CodegenStage.o $(OBJ_DIR)/TuneCompiler.o $(OBJ_DIR)/TunePack.o $(OBJ_DIR)/PackAudio.o $(OBJ_DIR)/Pack45.o | $(LIB_DIR)
$(BASIC_TARGET): $(LIB_DIR)/lib45-basic.a $(LIB_DIR)/lib45-tools.a $(LIB_DIR)/lib45-common.a \
                 $(LIB_DIR)/libcc45cg.a $(LIB_DIR)/lib45-opt.a $(LIB_DIR)/lib45-ir.a $(LIB_DIR)/lib45-c-compile.a $(LIB_DIR)/lib45-codegen.a
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ_DIR)/basic45_main.o $(OBJ_DIR)/CodegenStage.o $(LIB_DIR)/lib45-basic.a \
	  $(OBJ_DIR)/TuneCompiler.o $(OBJ_DIR)/TunePack.o $(OBJ_DIR)/PackAudio.o $(OBJ_DIR)/Pack45.o \
	  $(LIB_DIR)/libcc45cg.a $(LIB_DIR)/lib45-opt.a $(LIB_DIR)/lib45-ir.a $(LIB_DIR)/lib45-c-compile.a $(LIB_DIR)/lib45-codegen.a \
	  $(LIB_DIR)/libcc45cg.a $(LIB_DIR)/lib45-opt.a $(LIB_DIR)/lib45-ir.a \
	  $(LIB_DIR)/lib45-tools.a $(LIB_DIR)/lib45-common.a

# ============================================================================
# COMPILATION RULES
# ============================================================================

# disk45 FUSE module needs FUSE3 headers
$(OBJ_DIR)/disk45_fuse.o: $(SRC_DIR)/disk45_fuse.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) $(FUSE3_CFLAGS) -c -o $@ $<

# disk45_main needs the HAVE_FUSE3 and HAVE_SQLITE defines
$(OBJ_DIR)/disk45_main.o: $(SRC_DIR)/disk45_main.cpp $(OBJ_DIR)/disk45.config | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) $(FUSE3_CFLAGS) $(SQLITE_CFLAGS) -c -o $@ $<

# Pipeline objects (compiler-only)
$(OBJ_DIR)/CompilationPipeline.o: $(SRC_DIR)/CompilationPipeline.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/PreprocessStage.o: $(SRC_DIR)/PreprocessStage.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/ParseStage.o: $(SRC_DIR)/ParseStage.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/OptimizeStage.o: $(SRC_DIR)/OptimizeStage.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/CodegenStage.o: $(SRC_DIR)/CodegenStage.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/AssemblyStage.o: $(SRC_DIR)/AssemblyStage.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/CcTemp.o: $(SRC_DIR)/CcTemp.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/LinkingStage.o: $(SRC_DIR)/LinkingStage.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

# Audio/procedural compilation rules
AUDIO_PROCEDURAL_SRCS = $(wildcard src/audio/procedural/*.cpp) $(wildcard src/audio/*.cpp)
AUDIO_PROCEDURAL_OBJS = $(patsubst src/audio/%.cpp,$(OBJ_DIR)/%.o,$(AUDIO_PROCEDURAL_SRCS)) \
                        $(patsubst src/audio/procedural/%.cpp,$(OBJ_DIR)/%.o,$(AUDIO_PROCEDURAL_SRCS))

$(OBJ_DIR)/Song.o: src/audio/Song.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/Track.o: src/audio/Track.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/Pattern.o: src/audio/Pattern.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/Sequencer.o: src/audio/Sequencer.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/PlaybackEngine.o: src/audio/PlaybackEngine.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/Scale.o: src/audio/procedural/Scale.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/Chord.o: src/audio/procedural/Chord.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/ChordProgression.o: src/audio/procedural/ChordProgression.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/MelodicGenerator.o: src/audio/procedural/MelodicGenerator.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/HarmonicGenerator.o: src/audio/procedural/HarmonicGenerator.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/RhythmicGenerator.o: src/audio/procedural/RhythmicGenerator.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/ProceduralComposer.o: src/audio/procedural/ProceduralComposer.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/JazzComposer.o: src/audio/procedural/JazzComposer.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/AmbientComposer.o: src/audio/procedural/AmbientComposer.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/TechnoComposer.o: src/audio/procedural/TechnoComposer.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/FolkComposer.o: src/audio/procedural/FolkComposer.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/ClassicalComposer.o: src/audio/procedural/ClassicalComposer.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/ChiptureComposer.o: src/audio/procedural/ChiptureComposer.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/RagtimeComposer.o: src/audio/procedural/RagtimeComposer.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

# Phase 16: MEGA65 Hardware Integration
$(OBJ_DIR)/SIDChip.o: src/audio/SIDChip.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/AudioDriver.o: src/audio/AudioDriver.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/DIGIAudio.o: src/audio/DIGIAudio.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

# Phase 17: Real-Time Synthesizer Control
$(OBJ_DIR)/KeyboardController.o: src/audio/KeyboardController.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/SynthesizerUI.o: src/audio/SynthesizerUI.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

# Phase 18: Audio Effects Processing
$(OBJ_DIR)/Effect.o: src/audio/Effect.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR)/EffectsChain.o: src/audio/EffectsChain.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

# The toolchain build's id (#1026): a hash of the sources, in obj/buildid.h,
# rewritten only when it changes (an IR record is used only by the build that
# wrote it: src/main/BuildId.cpp)
$(OBJ_DIR)/buildid.h: FORCE | $(OBJ_DIR)
	@id=$$(cat $(SRC_DIR)/*.cpp include/*.hpp include/ca45/*.hpp 2>/dev/null | cksum | tr ' ' '-'); \
	  line="#define TOOLCHAIN_BUILD_ID \"$$id\""; \
	  [ "$$(cat $@ 2>/dev/null)" = "$$line" ] || echo "$$line" > $@
$(OBJ_DIR)/BuildId.o: $(SRC_DIR)/BuildId.cpp $(OBJ_DIR)/buildid.h | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -I$(OBJ_DIR) -c -o $@ $<

# Default compilation rule for all object files
$(OBJ_DIR)/%.o: $(SRC_DIR)/%.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJ_DIR):
	@mkdir -p $(OBJ_DIR)

$(LIB_DIR):
	@mkdir -p $(LIB_DIR)

-include $(OBJ_DIR)/*.d
-include $(OBJ_DIR)/zlib/*.d

# ============================================================================
# CONVENIENCE TARGETS
# ============================================================================

.PHONY: libca45 lib45-libraries lib45-sizes lib45-clean show-lib-deps parallel-build
.PHONY: all clean test man test-regression stdlib bench bench-optimizer bench-stdlib
.PHONY: lib install install_local uninstall
.PHONY: lint-lib check-deps FORCE fuzz fuzz-run
.PHONY: uninstall_local cppcheck coverage coverage-build coverage-clean
.PHONY: coverage-report docker docker-runtime test-assembler test-const
.PHONY: test-restrict test-register test-cast-fold test-o45 test-move-fill
.PHONY: test-validation-parser test-validation-struct test-validation-const
.PHONY: test-validation-semantic test-validation-preprocessor test-opcodes
.PHONY: test-validation-linker test-segment-emission test-validation-assembler
.PHONY: test-validation-simops test-validation-directives test-validation-symbols
.PHONY: test-validation-segments test-validation-proc test-validation-addressing
.PHONY: test-validation-simops-extended test-objdump45 test-examples test-xemu test-validation test-distros
.PHONY: test-phase12 test-phase13 test-phase14 test-phase15 test-phase16 test-phase17 test-phase18

# Build all lib45 libraries
lib45-libraries: $(LIB_DIR)/lib45-common.a $(LIB_DIR)/lib45-c-compile.a \
                $(LIB_DIR)/lib45-ir.a $(LIB_DIR)/lib45-opt.a $(LIB_DIR)/libcc45cg.a \
                $(LIB_DIR)/lib45-codegen.a $(LIB_DIR)/lib45-phases.a \
                $(LIB_DIR)/lib45-basic.a $(LIB_DIR)/lib45-tools.a \
                $(LIB_DIR)/lib45-audio.a

# Show library dependency information
show-lib-deps:
	@echo "=== lib45 Library Dependencies ==="
	@echo "lib45-common.a        : O45 format, configuration, utilities (no deps)"
	@echo "lib45-c-compile.a     : C compiler frontend → lib45-common"
	@echo "lib45-ir.a            : Intermediate representation → lib45-common"
	@echo "lib45-opt.a           : Optimization passes → lib45-ir lib45-common"
	@echo "libcc45cg.a           : the back end (IR → assembly; cc45, ln45's LTO) → lib45-ir lib45-codegen"
	@echo "lib45-codegen.a       : Code generation, assembly → lib45-common"
	@echo "lib45-phases.a        : earlier phases' code no tool links (IPO, banks, LTO, DWARF, ...)"
	@echo "lib45-basic.a         : BASIC language features → lib45-tools lib45-common"
	@echo "lib45-tools.a         : Disk utilities, converters → lib45-common"
	@echo ""
	@echo "=== Binary Dependencies ==="
	@echo "cc45      : lib45-opt lib45-codegen lib45-ir lib45-c-compile lib45-common"
	@echo "ca45      : lib45-codegen lib45-common"
	@echo "cp45      : symlink to cc45"
	@echo "al45      : symlink to ca45 (assembly linter)"
	@echo "af45      : symlink to ca45 (assembly formatter)"
	@echo "cl45      : symlink to cc45 (C linter)"
	@echo "ln45      : lib45-common"
	@echo "nm45      : lib45-common"
	@echo "ar45      : lib45-common"
	@echo "objdump45 : lib45-codegen lib45-common"
	@echo "disk45    : lib45-tools lib45-common, lib45-zlib (third_party/zlib) or -lz with SYSTEM_ZLIB=1"
	@echo "asmCvt45   : lib45-tools lib45-codegen lib45-opt lib45-common"
	@echo "basic45   : lib45-basic lib45-tools lib45-common"

# Display library file sizes
lib45-sizes: lib45-libraries
	@echo "=== lib45 Library Sizes ==="
	@ls -lh $(LIB_DIR)/lib45-*.a 2>/dev/null | awk '{printf "%-25s %8s\n", $$9, $$5}' || echo "No libraries built"
	@echo "=== Total Size ==="
	@du -sh $(LIB_DIR) 2>/dev/null || echo "Library directory empty"

# Clean lib45 libraries only
lib45-clean:
	@rm -f $(LIB_DIR)/lib45-*.a $(LIBCA45) $(LIBCA45_INT)
	@rmdir $(LIB_DIR) 2>/dev/null || true

# Parallel build (useful for multi-core systems)
parallel-build:
	$(MAKE) -j8 lib45-libraries
	$(MAKE) -j8 all

lib: all
	@$(LIB_MAKE)

clean: lib45-clean
	rm -rf obj obj-san lib45-san $(BIN_DIR) build
	@$(MAKE) -C bug clean
	@$(MAKE) -C lib clean

# the steps and the examples at the same time (each parallel itself: the
# examples use the cores the steps' last, longest ones leave idle); the
# examples' output after the steps'
test: all lib $(BIN_DIR)/test_o45 $(BIN_DIR)/test_ast_walker $(BIN_DIR)/test_const_eval $(BIN_DIR)/test_validation
	@mkdir -p build/test
	@bash src/test/test_examples.sh > build/test/examples.log 2>&1 & ex=$$!; \
	 bash src/test/run_parallel.sh src/test/test_steps.txt; steps=$$?; \
	 wait $$ex; examples=$$?; \
	 echo "Running example tests..."; cat build/test/examples.log; \
	 [ $$steps -eq 0 ] && [ $$examples -eq 0 ]

# the runtime tests in xemu (parallel runs: XEMU_JOBS)
test-xemu: all lib
	@bash src/test/test_xemu.sh

# The tools under AddressSanitizer and UBSan (#1098): built with SANITIZE=1
# (obj-san/), then make test and test_lto.sh. Each report is written to a file
# (log_path), so one from a tool whose stderr a test discards is still seen;
# fails when there is any. Leaks are not reported (detect_leaks=0: the tools
# exit without freeing). make test runs as from the command line (no -j
# jobserver, no make -w: a test's own `make lint-lib` prints only findings).
# The plain tools again: `make` (relinks them).
SANITIZE_DIR = build/sanitize
SANITIZE_ENV = ASAN_OPTIONS=detect_leaks=0:abort_on_error=0:log_path=$(CURDIR)/$(SANITIZE_DIR)/asan \
               UBSAN_OPTIONS=print_stacktrace=1:log_path=$(CURDIR)/$(SANITIZE_DIR)/ubsan
sanitize-test:
	@$(MAKE) SANITIZE=1 all
	@$(MAKE) SANITIZE=1 lib $(BIN_DIR)/test_o45 $(BIN_DIR)/test_ast_walker $(BIN_DIR)/test_const_eval $(BIN_DIR)/test_validation
	@rm -rf $(SANITIZE_DIR); mkdir -p $(SANITIZE_DIR)
	-@$(SANITIZE_ENV) env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL $(MAKE) SANITIZE=1 test; echo $$? > $(SANITIZE_DIR)/test.status
	-@$(SANITIZE_ENV) bash src/test/test_lto.sh; echo $$? > $(SANITIZE_DIR)/lto.status
	@bash src/test/sanitize_report.sh $(SANITIZE_DIR)

# Fuzzing the readers of object, archive, IR, overlay and PRG files (#1099):
# src/test/fuzz/fuzz.sh. `make fuzz` builds the targets (libFuzzer with clang,
# else src/test/fuzz/fuzz_main.cpp's mutator; ASan and UBSan); `make fuzz-run`
# runs each for FUZZ_TIME seconds (60), crashes in build/fuzz/crashes/. make
# test replays src/test-resources/fuzz/ (fuzz.sh replay).
FUZZ_TIME ?= 60
fuzz:
	@bash src/test/fuzz/fuzz.sh build
fuzz-run:
	@bash src/test/fuzz/fuzz.sh run -t $(FUZZ_TIME)

# What the build needs and what this machine has, with the command that
# installs what is missing on this distribution (#619); fails only when a
# required one is missing
check-deps:
	@GNU_MAKE_VERSION='$(MAKE_VERSION)' $(deps_sh)

# a clean build (make all, make lib) in a container of each common Linux
# distribution, with the packages README.md lists (needs Docker; DISTROS=...)
test-distros:
	@bash src/test/test_distro_builds.sh $(DISTROS)

# The validation tests (#96): one program, bin/test_validation, a category
# per source (its main() compiled as tv_<category>_main); test-validation and
# the targets below run all of them or one category
TV_TARGET = $(BIN_DIR)/test_validation
TV_SOURCES = src/test/test_validation_parser.cpp src/test/test_validation_struct.cpp src/test/test_validation_const.cpp src/test/test_validation_semantic.cpp src/test/test_validation_preprocessor.cpp src/test/test_validation_linker.cpp src/test/test_segment_emission.cpp src/test/test_validation_assembler.cpp src/test/test_validation_simops.cpp src/test/test_validation_directives.cpp src/test/test_validation_symbols.cpp src/test/test_validation_segments.cpp src/test/test_validation_proc.cpp src/test/test_validation_addressing.cpp src/test/test_validation_simops_extended.cpp src/test/test_move_fill.cpp src/test/test_validation_ca45lib.cpp src/test/test_validation_lint.cpp src/test/test_validation_alloc.cpp
TV_OBJECTS = $(patsubst src/test/%.cpp,$(OBJ_DIR)/tv_%.o,$(TV_SOURCES)) $(OBJ_DIR)/test_validation_main.o

# (the linker category calls O45Linker itself)
TV_LIB_OBJECTS = $(OBJ_DIR)/O45Reader.o $(OBJ_DIR)/O45Writer.o $(OBJ_DIR)/O45DebugSections.o \
                 $(OBJ_DIR)/O45Linker.o $(OBJ_DIR)/Logger.o $(OBJ_DIR)/O45Archive.o $(OBJ_DIR)/AssemblerOpcodeDatabase.o $(OBJ_DIR)/Pack45.o \
                 $(OBJ_DIR)/Lint.o $(OBJ_DIR)/LintRules.o $(OBJ_DIR)/SacSlotShare.o $(OBJ_DIR)/VRegAllocator.o \
                 $(OBJ_DIR)/BudgetCheck.o $(OBJ_DIR)/CpuCycles.o

# (the ca45lib category calls libca45; its plain objects without objcopy)
TV_CA45LIB = $(if $(HAVE_LIBCA45),$(LIBCA45),$(LIBCA45_INT))
$(TV_TARGET): $(TV_OBJECTS) $(TV_LIB_OBJECTS) $(TV_CA45LIB)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(TV_OBJECTS) $(TV_LIB_OBJECTS) $(TV_CA45LIB)

# (the category's name: test_validation_parser -> parser, test_move_fill -> move_fill)
$(OBJ_DIR)/tv_%.o: src/test/%.cpp src/test/test_harness.hpp
	@mkdir -p $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -Isrc/test -Dmain=tv_$(patsubst test_%,%,$(patsubst test_validation_%,%,$*))_main -c -o $@ $<

$(OBJ_DIR)/test_validation_main.o: src/test/test_validation_main.cpp
	@mkdir -p $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

# (the preprocessor tests write to src/test/build)
test-validation: $(TV_TARGET) all
	@mkdir -p src/test/build
	@$(TV_TARGET)
test-validation-parser: $(TV_TARGET) all
	@$(TV_TARGET) parser
test-validation-struct: $(TV_TARGET) all
	@$(TV_TARGET) struct
test-validation-const: $(TV_TARGET) all
	@$(TV_TARGET) const
test-validation-semantic: $(TV_TARGET) all
	@$(TV_TARGET) semantic
test-validation-preprocessor: $(TV_TARGET) all
	@mkdir -p src/test/build
	@$(TV_TARGET) preprocessor
test-validation-linker: $(TV_TARGET) all
	@$(TV_TARGET) linker
test-segment-emission: $(TV_TARGET) all
	@$(TV_TARGET) segment_emission
test-validation-assembler: $(TV_TARGET) all
	@$(TV_TARGET) assembler
test-validation-simops: $(TV_TARGET) all
	@$(TV_TARGET) simops
test-validation-directives: $(TV_TARGET) all
	@$(TV_TARGET) directives
test-validation-symbols: $(TV_TARGET) all
	@$(TV_TARGET) symbols
test-validation-segments: $(TV_TARGET) all
	@$(TV_TARGET) segments
test-validation-proc: $(TV_TARGET) all
	@$(TV_TARGET) proc
test-validation-addressing: $(TV_TARGET) all
	@$(TV_TARGET) addressing
test-validation-simops-extended: $(TV_TARGET) all
	@$(TV_TARGET) simops_extended
test-move-fill: $(TV_TARGET) all
	@$(TV_TARGET) move_fill
test-validation-ca45lib: $(TV_TARGET) all
	@$(TV_TARGET) ca45lib

test-examples: all
	@bash src/test/test_examples.sh

test-assembler: all
	@bash src/test/test_assembler.sh

test-const: all
	@bash src/test/test_const_compiler.sh
	@bash src/test/test_const_assembler.sh

test-restrict: all
	@bash src/test/test_restrict.sh

test-register: all
	@bash src/test/test_register.sh

test-cast-fold: all
	@bash src/test/test_cast_fold.sh

test-inline: all
	@bash src/test/test_inline_control.sh

# Temporary: known failing tests being worked down (see src/test/test_failures.sh)
test-failures: all lib
	@bash src/test/test_failures.sh

test-regression: all lib
	@bash src/test/test_regression.sh

# the optimizer's effect on code size, the results checked in xemu (#982)
bench-optimizer: all lib
	@bash src/test/bench_optimizer.sh

# the library's critical-path functions timed in xemu with clock_us() (#982)
bench-stdlib: all lib
	@bash src/test/bench_stdlib.sh

# The 6502 C compiler benchmarks (c-bench-64, downloaded into build/bench/)
# in xemu, beside the other compilers' published results (#129);
# BENCH_ARGS: run_bench.py's options (--speed 40, --cflags=-O3, crc8 pi ...)
bench: all lib
	@python3 src/bench/run_bench.py $(BENCH_ARGS)

test-objdump45: all
	@bash src/test/test_objdump45.sh

test-opcodes: all
	@echo "Validating opcodes and addressing modes..."
	@bash src/test/test_opcodes.sh

# O45 format unit test
TEST_O45_TARGET = $(BIN_DIR)/test_o45
TEST_O45_OBJECTS = $(OBJ_DIR)/test_o45.o $(OBJ_DIR)/O45Writer.o $(OBJ_DIR)/O45DebugSections.o $(OBJ_DIR)/O45Reader.o $(OBJ_DIR)/O45Linker.o $(OBJ_DIR)/Logger.o $(OBJ_DIR)/O45Archive.o $(OBJ_DIR)/Pack45.o \
                   $(OBJ_DIR)/BudgetCheck.o $(OBJ_DIR)/CpuCycles.o $(OBJ_DIR)/AssemblerOpcodeDatabase.o

$(TEST_O45_TARGET): $(TEST_O45_OBJECTS)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(TEST_O45_OBJECTS)

$(OBJ_DIR)/test_o45.o: src/test/test_o45.cpp
	@mkdir -p $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

test-o45: $(TEST_O45_TARGET)
	@$(TEST_O45_TARGET)

# ASTWalker unit test: it reaches a call in every place one can be (#94)
TEST_AST_WALKER_TARGET = $(BIN_DIR)/test_ast_walker
$(TEST_AST_WALKER_TARGET): $(OBJ_DIR)/test_ast_walker.o $(LIB_DIR)/lib45-c-compile.a $(LIB_DIR)/lib45-common.a
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ_DIR)/test_ast_walker.o $(LIB_DIR)/lib45-c-compile.a $(LIB_DIR)/lib45-common.a

$(OBJ_DIR)/test_ast_walker.o: src/test/test_ast_walker.cpp
	@mkdir -p $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

# ConstEval unit test: constant expressions and their values (#93)
TEST_CONST_EVAL_TARGET = $(BIN_DIR)/test_const_eval
$(TEST_CONST_EVAL_TARGET): $(OBJ_DIR)/test_const_eval.o $(LIB_DIR)/lib45-c-compile.a $(LIB_DIR)/lib45-common.a
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ_DIR)/test_const_eval.o $(LIB_DIR)/lib45-c-compile.a $(LIB_DIR)/lib45-common.a

$(OBJ_DIR)/test_const_eval.o: src/test/test_const_eval.cpp
	@mkdir -p $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

# --- Code coverage ---
# Usage: make coverage
# Requires: gcov (always available with g++), gcovr (pip install gcovr) for reports
# Output: build/coverage/ (HTML report), console summary
COV_DIR = build/coverage

coverage-clean:
	@rm -rf $(COV_DIR) $(OBJ_DIR)/*.gcda $(OBJ_DIR)/*.gcno

coverage-build: coverage-clean
	@echo "Building with coverage instrumentation..."
	@$(MAKE) clean
	@EXTRA_CXXFLAGS=--coverage $(MAKE) all lib

coverage-report:
	@mkdir -p $(COV_DIR)
	@if command -v gcovr >/dev/null 2>&1; then \
		echo "Generating coverage report..."; \
		gcovr --root . --filter 'src/main/' \
			--exclude '.*_main\.cpp' \
			--print-summary \
			--html-details $(COV_DIR)/index.html \
			--txt $(COV_DIR)/summary.txt \
			$(OBJ_DIR)/; \
		echo ""; \
		echo "HTML report: $(COV_DIR)/index.html"; \
		echo "Text summary: $(COV_DIR)/summary.txt"; \
	else \
		echo "gcovr not found — install with: pip install gcovr"; \
		echo "Falling back to raw gcov..."; \
		cd $(OBJ_DIR) && gcov *.gcda 2>/dev/null | grep -A1 "^File.*src/main" | head -40; \
	fi

coverage: coverage-build
	@echo ""
	@echo "Running test suite for coverage..."
	-@EXTRA_CXXFLAGS=--coverage $(MAKE) test
	@echo ""
	@$(MAKE) coverage-report

install: all lib $(if $(HAVE_LIBCA45),$(LIBCA45))
	install -d $(DESTDIR)$(BINDIR)
	install -m 755 $(CC_TARGET) $(CA_TARGET) $(NM_TARGET) $(PACK_TARGET) $(FONT_TARGET) $(LN_TARGET) $(AR_TARGET) $(OD_TARGET) $(DISK_TARGET) $(ASMCVT45_TARGET) $(BASIC_TARGET) $(TUNE_TARGET) $(DBG45_TARGET) $(DEPLOY_TARGET) $(DESTDIR)$(BINDIR)
	ln -sf cc45 $(DESTDIR)$(BINDIR)/cp45
	ln -sf ca45 $(DESTDIR)$(BINDIR)/al45
	ln -sf ca45 $(DESTDIR)$(BINDIR)/af45
	ln -sf cc45 $(DESTDIR)$(BINDIR)/cl45
	install -d $(DESTDIR)$(LIBDIR)
	install -m 644 lib/build/c45.lib lib/build/c45_zp.lib lib/build/c45_stack.lib $(DESTDIR)$(LIBDIR)
	install -m 644 lib/build/crt0*.o45 lib/build/tuneplay.o45 $(DESTDIR)$(LIBDIR)
	install -d $(DESTDIR)$(LIBDIR)/c64
	install -m 644 lib/build/c64/c64.lib lib/build/c64/c64_stack.lib lib/build/c64/psid_c64.o45 $(DESTDIR)$(LIBDIR)/c64
	install -d $(DESTDIR)$(LIBDIR)/fonts
	install -m 644 lib/build/fonts/*.vfn lib/build/fonts/COPYING $(DESTDIR)$(LIBDIR)/fonts
	install -d $(DESTDIR)$(LIBDIR)/symbols
	install -m 644 lib/symbols/*.sym $(DESTDIR)$(LIBDIR)/symbols
	install -d $(DESTDIR)$(INCDIR) $(DESTDIR)$(INCDIR)/sys $(DESTDIR)$(INCDIR)/tgi
	install -m 644 lib/include/*.h $(DESTDIR)$(INCDIR)
	install -m 644 lib/include/sys/*.h $(DESTDIR)$(INCDIR)/sys
	install -m 644 lib/include/tgi/*.h $(DESTDIR)$(INCDIR)/tgi
ifeq ($(HAVE_LIBCA45),1)
	install -d $(DESTDIR)$(CXXLIBDIR) $(DESTDIR)$(CXXINCDIR)/ca45
	install -m 644 $(LIBCA45) $(DESTDIR)$(CXXLIBDIR)
	install -m 644 include/ca45/ca45.hpp $(DESTDIR)$(CXXINCDIR)/ca45
else
	@echo "(libca45.a not installed: it needs GNU objcopy on ELF objects, #502)"
endif
	install -d $(DESTDIR)$(LSPDIR)/data
	install -m 644 tools/ide/lsp-server/dist/server.js $(DESTDIR)$(LSPDIR)
	install -m 644 tools/ide/lsp-server/dist/data/*.json $(DESTDIR)$(LSPDIR)/data
	install -d $(DESTDIR)$(DOCDIR)
	install -m 644 LICENSE COPYING.RUNTIME $(DESTDIR)$(DOCDIR)
	install -d $(DESTDIR)$(MANDIR)
	if [ -d $(MAN_DIR) ] && ls $(MAN_DIR)/*.1 >/dev/null 2>&1; then \
		install -m 644 $(MAN_DIR)/*.1 $(DESTDIR)$(MANDIR); \
	fi

install_local:
	@$(MAKE) install PREFIX=$(HOME)/.local

uninstall_local:
	@$(MAKE) uninstall PREFIX=$(HOME)/.local

# Audio Phase Tests (Phases 12-16)
TEST_PHASE12_TARGET = $(BIN_DIR)/test_phase12_sequencer
TEST_PHASE12_OBJECTS = $(OBJ_DIR)/test_phase12_sequencer.o $(OBJ_DIR)/Song.o $(OBJ_DIR)/Track.o $(OBJ_DIR)/Pattern.o $(OBJ_DIR)/Sequencer.o $(OBJ_DIR)/PlaybackEngine.o

$(TEST_PHASE12_TARGET): $(TEST_PHASE12_OBJECTS)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(OBJ_DIR)/test_phase12_sequencer.o: src/test-resources/test_phase12_sequencer.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

test-phase12: $(TEST_PHASE12_TARGET) lib
	@$(TEST_PHASE12_TARGET)

TEST_PHASE13_TARGET = $(BIN_DIR)/test_phase13_procedural
TEST_PHASE13_OBJECTS = $(OBJ_DIR)/test_phase13_procedural.o $(OBJ_DIR)/Scale.o $(OBJ_DIR)/Chord.o $(OBJ_DIR)/ChordProgression.o $(OBJ_DIR)/MelodicGenerator.o $(OBJ_DIR)/HarmonicGenerator.o $(OBJ_DIR)/RhythmicGenerator.o

$(TEST_PHASE13_TARGET): $(TEST_PHASE13_OBJECTS)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(OBJ_DIR)/test_phase13_procedural.o: src/test-resources/test_phase13_procedural.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

test-phase13: $(TEST_PHASE13_TARGET) lib
	@$(TEST_PHASE13_TARGET)

TEST_PHASE14_TARGET = $(BIN_DIR)/test_phase14_genres
TEST_PHASE14_OBJECTS = $(OBJ_DIR)/test_phase14_genres.o $(OBJ_DIR)/ProceduralComposer.o $(OBJ_DIR)/JazzComposer.o $(OBJ_DIR)/AmbientComposer.o $(OBJ_DIR)/TechnoComposer.o $(OBJ_DIR)/FolkComposer.o $(OBJ_DIR)/ClassicalComposer.o $(OBJ_DIR)/ChiptureComposer.o $(OBJ_DIR)/RagtimeComposer.o $(OBJ_DIR)/Song.o $(OBJ_DIR)/Track.o $(OBJ_DIR)/Pattern.o $(OBJ_DIR)/Scale.o $(OBJ_DIR)/Chord.o $(OBJ_DIR)/ChordProgression.o $(OBJ_DIR)/MelodicGenerator.o $(OBJ_DIR)/HarmonicGenerator.o $(OBJ_DIR)/RhythmicGenerator.o

$(TEST_PHASE14_TARGET): $(TEST_PHASE14_OBJECTS)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(OBJ_DIR)/test_phase14_genres.o: src/test-resources/test_phase14_genres.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

test-phase14: $(TEST_PHASE14_TARGET) lib
	@$(TEST_PHASE14_TARGET)

TEST_PHASE15_TARGET = $(BIN_DIR)/test_phase15_playback
TEST_PHASE15_OBJECTS = $(OBJ_DIR)/test_phase15_playback.o $(OBJ_DIR)/PlaybackEngine.o $(OBJ_DIR)/Song.o $(OBJ_DIR)/Track.o $(OBJ_DIR)/Pattern.o $(OBJ_DIR)/Sequencer.o

$(TEST_PHASE15_TARGET): $(TEST_PHASE15_OBJECTS)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(OBJ_DIR)/test_phase15_playback.o: src/test-resources/test_phase15_playback.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

test-phase15: $(TEST_PHASE15_TARGET) lib
	@$(TEST_PHASE15_TARGET)

TEST_PHASE16_TARGET = $(BIN_DIR)/test_phase16_hardware
TEST_PHASE16_OBJECTS = $(OBJ_DIR)/test_phase16_hardware.o $(OBJ_DIR)/SIDChip.o $(OBJ_DIR)/AudioDriver.o $(OBJ_DIR)/DIGIAudio.o $(OBJ_DIR)/PlaybackEngine.o $(OBJ_DIR)/Song.o $(OBJ_DIR)/Track.o $(OBJ_DIR)/Pattern.o $(OBJ_DIR)/Sequencer.o

$(TEST_PHASE16_TARGET): $(TEST_PHASE16_OBJECTS)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(OBJ_DIR)/test_phase16_hardware.o: src/test-resources/test_phase16_hardware.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

test-phase16: $(TEST_PHASE16_TARGET) lib
	@$(TEST_PHASE16_TARGET)

TEST_PHASE17_TARGET = $(BIN_DIR)/test_phase17_realtime_control
TEST_PHASE17_OBJECTS = $(OBJ_DIR)/test_phase17_realtime_control.o $(OBJ_DIR)/KeyboardController.o $(OBJ_DIR)/SynthesizerUI.o $(OBJ_DIR)/AudioDriver.o $(OBJ_DIR)/SIDChip.o $(OBJ_DIR)/DIGIAudio.o

$(TEST_PHASE17_TARGET): $(TEST_PHASE17_OBJECTS)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(OBJ_DIR)/test_phase17_realtime_control.o: src/test-resources/test_phase17_realtime_control.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

test-phase17: $(TEST_PHASE17_TARGET) lib
	@$(TEST_PHASE17_TARGET)

TEST_PHASE18_TARGET = $(BIN_DIR)/test_phase18_effects
TEST_PHASE18_OBJECTS = $(OBJ_DIR)/test_phase18_effects.o $(OBJ_DIR)/Effect.o $(OBJ_DIR)/EffectsChain.o

$(TEST_PHASE18_TARGET): $(TEST_PHASE18_OBJECTS)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(OBJ_DIR)/test_phase18_effects.o: src/test-resources/test_phase18_effects.cpp | $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

test-phase18: $(TEST_PHASE18_TARGET) lib
	@$(TEST_PHASE18_TARGET)

docker:
	@echo "Building Docker image..."
	@docker build --build-arg GIT_HASH=$(GIT_HASH) -f src/Docker/Dockerfile -t mega65-cc45:latest .
	@mkdir -p $(BIN_DIR)
	@echo "Exporting Docker image to $(BIN_DIR)..."
	@docker save mega65-cc45:latest -o $(BIN_DIR)/mega65-cc45.tar
	@echo "✓ Docker image exported to $(BIN_DIR)/mega65-cc45.tar"
	@ls -lh $(BIN_DIR)/mega65-cc45.tar

# the Alpine image with the xemu emulator (#99): the MEGA65 ROM is mounted at run time
docker-runtime:
	@docker build --build-arg GIT_HASH=$(GIT_HASH) -f src/Docker/Dockerfile.runtime -t mega65-cc45:runtime .

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/cc45 $(DESTDIR)$(BINDIR)/ca45 $(DESTDIR)$(BINDIR)/cp45 $(DESTDIR)$(BINDIR)/al45 $(DESTDIR)$(BINDIR)/af45 $(DESTDIR)$(BINDIR)/cl45
	rm -f $(DESTDIR)$(BINDIR)/nm45 $(DESTDIR)$(BINDIR)/pack45 $(DESTDIR)$(BINDIR)/font45 $(DESTDIR)$(BINDIR)/ln45 $(DESTDIR)$(BINDIR)/ar45
	rm -f $(DESTDIR)$(BINDIR)/objdump45 $(DESTDIR)$(BINDIR)/disk45 $(DESTDIR)$(BINDIR)/asmCvt45 $(DESTDIR)$(BINDIR)/cvt_asm
	rm -f $(DESTDIR)$(BINDIR)/basic45 $(DESTDIR)$(BINDIR)/tune45 $(DESTDIR)$(BINDIR)/dbg45 $(DESTDIR)$(BINDIR)/deploy45
	rm -rf $(DESTDIR)$(LIBDIR)
	rm -rf $(DESTDIR)$(INCDIR)
	rm -f $(DESTDIR)$(CXXLIBDIR)/libca45.a
	rm -rf $(DESTDIR)$(CXXINCDIR)/ca45
	rm -rf $(DESTDIR)$(LSPDIR)
	rm -f $(DESTDIR)$(DOCDIR)/LICENSE $(DESTDIR)$(DOCDIR)/COPYING.RUNTIME
	-rmdir $(DESTDIR)$(DOCDIR) 2>/dev/null
	rm -f $(DESTDIR)$(MANDIR)/cc45.1 $(DESTDIR)$(MANDIR)/ca45.1 $(DESTDIR)$(MANDIR)/cp45.1
	rm -f $(DESTDIR)$(MANDIR)/ln45.1 $(DESTDIR)$(MANDIR)/nm45.1 $(DESTDIR)$(MANDIR)/ar45.1
	rm -f $(DESTDIR)$(MANDIR)/objdump45.1 $(DESTDIR)$(MANDIR)/disk45.1
	rm -f $(DESTDIR)$(MANDIR)/basic45.1 $(DESTDIR)$(MANDIR)/asmCvt45.1 $(DESTDIR)$(MANDIR)/cvt_asm.1 $(DESTDIR)$(MANDIR)/tune45.1 $(DESTDIR)$(MANDIR)/dbg45.1 $(DESTDIR)$(MANDIR)/deploy45.1 $(DESTDIR)$(MANDIR)/pack45.1 $(DESTDIR)$(MANDIR)/font45.1 $(DESTDIR)$(MANDIR)/al45.1 $(DESTDIR)$(MANDIR)/af45.1 $(DESTDIR)$(MANDIR)/cl45.1
