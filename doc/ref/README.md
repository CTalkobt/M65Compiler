# Reference Documentation

Planning and release documents for the MEGA65 C Compiler Suite.

## Planning

### v1.1 Optimization Roadmap
**File:** [`V1_1_OPTIMIZATION_ROADMAP.md`](V1_1_OPTIMIZATION_ROADMAP.md)

Frame-pointer, frame-layout, bitfield and calling-convention code-size work proposed for v1.1, with the status of each item checked against the current compiler (several are already done or turned out not to apply).

## Release Management
**File:** [`RELEASE-STEPS.md`](RELEASE-STEPS.md)

Checklist for preparing and publishing a release: version bump, clean build, the test suites, documentation, install smoke test, examples, Docker images, the tag, and the GitHub release with the prebuilt archives the Release workflow attaches (`src/release/package.sh`, `.github/workflows/release.yml`), which also pushes the Docker images to ghcr.io; optionally the runtime tests on a real MEGA65 (`src/test/hw/run_xemu_hw.sh`).

## Historical Work

`doc/archive/` holds phase completion reports, session summaries and investigation notes. They are kept for context and are not maintained.

## Status

The suite version is `SUITE_VERSION` in `include/Version.hpp` (currently `1.8.6`; `cc45 --version` prints it with the git hash). The release before it is v1.8.5, then v1.8.4, v1.8.3, v1.8.2, v1.8.1, v1.8.0, v1.7.0 (and before that v1.5.0; 1.5.1 was an internal version, never released: its changes are in v1.7.0's).
