# Release Steps — MEGA65 C Compiler Suite

Checklist for preparing and publishing a release. The release itself is a tag `vX.Y.Z` on `main`: pushing
it starts `.github/workflows/release.yml`, which builds the prebuilt archives with
`src/release/package.sh` and attaches them to the tag's GitHub release, and pushes the Docker images to the
GitHub Container Registry (steps 8 and 9). The examples, a repository of their own used as the submodule
`examples/` (#934), take the same tag on the commit the release pins (step 9).

---

## 0. Update Version Number

| File | What to change |
|------|----------------|
| `include/Version.hpp` | `SUITE_VERSION`: the release's version without the `.dev` suffix that development builds carry (e.g. `"1.1.0.dev"` → `"1.2.0"`) — used by every tool's `--version` |
| `CLAUDE.md` | The `**Version:**` line at the top |
| `README.md` | The version in the title line |
| `doc/ref/README.md` | The Status line (`SUITE_VERSION`) |
| `doc/bin/cc45.md`, `cp45.md`, `basic45.md`, `disk45.md` | The version in their examples (`checked against cc45 vX.Y.Z`, `__CC45_VERSION__`, `--version` lines): `grep -rn '<previous version>' doc/bin` |
| `CHANGELOG.md` | Change `[Unreleased]` to `[vX.Y.Z] - YYYY-MM-DD` |

`ROADMAP.md` is deprecated (2026-11-24) and no longer maintained: the plan is the GitHub issues and their
milestones, so it is not updated for a release.

The archives are named after the tag (the workflow passes it to `package.sh` as `VERSION`, without the `v`),
the tools' `--version` after `SUITE_VERSION`: the two must agree.

Verify:
```bash
make clean && make bin/cc45
./bin/cc45 --version    # cc45 vX.Y.Z (<git hash>)
```

---

## 1. Clean Build

```bash
make clean && make
make check-deps        # what the build found (zlib bundled, SQLite, FUSE 3)
```

`make` (`all`) builds the tools in `bin/` — `cc45`, `ca45`, `ln45`, `ar45`, `nm45`, `objdump45`, `disk45`,
`asmCvt45`, `basic45`, `pack45`, `font45`, `tune45`, `deploy45`, `dbg45`, and the links `cp45` and `cl45`
(to `cc45`) and `al45` and `af45` (to `ca45`) — and runs `make -C lib`, which builds `lib/build/c45.lib` (ZP
convention), `c45_zp.lib` (a copy of it) and `c45_stack.lib` (stack convention). `third_party/zlib` (a git
submodule) must be checked out: `package.sh` refuses to build a release without it.

---

## 2. Test Suites

```bash
make test                           # about 6 minutes
make test-xemu                      # the runtime tests in xemu (src/test/test_xemu.sh)
bash src/test/run_gte_all.sh        # GCC torture tests, both calling conventions
bash src/test/test_cc_interop.sh    # calling-convention interop
make lint-lib                       # cl45 and al45 over the library (kept clean)
```

`make test` runs the steps of `src/test/test_steps.txt` in parallel (the documentation check
`src/test/check_docs.py`, the tutorials `src/test/test_guides.py`, the compiler, assembler, linker and tool test scripts, `bin/test_validation`, the
installed-toolchain test `test_install.sh`, …) and, at the same time, the examples (`test_examples.sh`). Its steps that run
programs (`test_stdlib_new.sh`, `test_examples.sh`, the tutorials' screens) are skipped without `xemu-xmega65` on the `PATH`, so run
the release's tests on a machine that has it.

**Gate: all tests pass**: `make test`; `make test-xemu` (1367 tests; its last line `Xemu Test Results: N
passed, 0 failed`); the GCC torture tests (551 with each convention, none failing:
`src/test/known_failures/gte.txt` is empty); the interop script (13 checks).

`make test-distros` (needs Docker) builds the tree in a fresh container of each supported distribution with
the packages of `src/deps/deps_table.sh` (which README.md repeats); the CI
(`.github/workflows/compile-check.yml`) runs part of it on each push.

`make bench` (the 6502 C compiler benchmarks in xemu, [benchmarks.md](../architecture/benchmarks.md)) and
`make bench-optimizer` (code size at `-O2` and `-O0`, both programs' results checked in xemu) and `make
bench-stdlib` (the library's critical-path functions timed in xemu) are not part of the release gate.

**Optional: the runtime tests on a real MEGA65** (#782). `src/test/hw/run_xemu_hw.sh [NAME_REGEX]` runs
`make test-xemu`'s tests on a MEGA65 on the local network, one at a time (`etherload -5 -r`, each test's results
sent back to the PC as a UDP datagram, port 4590), and checks them as `test_xemu.sh` does; tests that give xemu a
disk or typed keys, or whose program `test_xemu.sh` builds its own way, are skipped. It needs mega65-tools' `etherload` and a MEGA65 reachable over Ethernet
(`PC_IP`, `PC_MAC` if the route out's are not right); results in `build/hw/xemu_hw/results.txt`, exit status 1
when one failed. See [src/test/hw/README.md](../../src/test/hw/README.md), which also lists
the hardware-only programs (`<net.h>` and others) worth running before a release that changes them.

---

## 3. Code Coverage (optional)

```bash
make coverage
```

Rebuilds with `--coverage` (after a `make clean`), runs `make test` and writes `build/coverage/index.html`
and `build/coverage/summary.txt` (needs `gcovr`; otherwise it falls back to raw `gcov`). See
[COVERAGE_ANALYSIS.md](../architecture/COVERAGE_ANALYSIS.md). Rebuild without coverage afterwards
(`make clean && make`). There is no `cppcheck` target (the name is only listed in `.PHONY`).

---

## 4. GitHub Issue Audit

```bash
gh issue list --state open --json number,title --jq '.[] | "\(.number) \(.title)"'
gh issue list --state open --label bug
```

All issues in this release's milestone should be closed (`gh issue list --milestone <milestone> --state open`;
the milestones: `gh api repos/CTalkobt/M65Compiler/milestones --jq '.[].title'`).

---

## 5. Documentation

```bash
make man     # needs pandoc; a man page per tool from doc/bin/*.md, in man/
```

Review:
- [ ] `CHANGELOG.md` — all changes since the last release
- [ ] `CLAUDE.md` — current feature set, version
- [ ] `README.md` — installation instructions, tool list, the Download section
- [ ] `doc/bin/*.md`, `doc/architecture/stdlib.md` — tool and library docs current
- [ ] `python3 src/test/check_docs.py` passes (also run by `make test`)

---

## 6. Install Smoke Test

`make test` already installs into `build/tmp` and builds a program with the installed tools
(`src/test/test_install.sh`). By hand:

```bash
make install_local          # PREFIX=~/.local
for t in cc45 cp45 ca45 al45 af45 cl45 ln45 ar45 nm45 objdump45 asmCvt45 disk45 basic45 pack45 font45 tune45 deploy45 dbg45; do ~/.local/bin/$t --version; done
ls ~/.local/lib/cc45        # c45.lib c45_zp.lib c45_stack.lib crt0*.o45 tuneplay.o45 symbols/
ls ~/.local/include/cc45    # headers
(cd /tmp && ~/.local/bin/cc45 -O2 hello.c -o hello.prg)   # with a hello.c there: no -I, no CC45_INCLUDE
```

Verify the version strings match the release. The installed tools find the headers (`bin/../include/cc45`)
and libraries (`bin/../lib/cc45`) relative to their own location.

---

## 7. Example Programs

The examples are the git submodule `examples/` ([m65compiler-examples](https://github.com/CTalkobt/m65compiler-examples)).
Without it `make test` skips them (and says so), so check that it is checked out, at the commit the tree pins,
and that the commit is on the examples repository's `main` (the commit step 9 tags):

```bash
git submodule update --init examples
git submodule status examples                  # a leading space: checked out at the pin ('-' not checked out, '+' moved)
git -C examples fetch origin && git -C examples merge-base --is-ancestor HEAD origin/main && echo "on main"
```

`make test` already builds the examples and, with xemu, runs them (`test_examples.sh`). To build them
without the emulator:

```bash
make -C examples
make -C examples/mega65/disk       # the two examples disks
```

**Gate: the submodule is at the pin, the pin is on the examples' `main`, and all examples build without errors
(`make test`'s last example line: `Example tests: N passed, 0 failed, 0 skipped`).**

---

## 8. Docker Build

See [DOCKER.md](../architecture/DOCKER.md). With the root `Dockerfile` (from a checkout that has the zlib
submodule):

```bash
docker build -t cc45:vX.Y.Z .
docker run --rm cc45:vX.Y.Z cc45 --version
docker run --rm cc45:vX.Y.Z ca45 --version
docker run --rm cc45:vX.Y.Z ln45 --version
docker run --rm -v $(pwd):/work --user $(id -u):$(id -g) cc45:vX.Y.Z cc45 -O2 /work/examples/c/hello_world/hello.c -o /work/build/hello.prg
make docker             # the Alpine image, toolchain only
make docker-runtime     # the Alpine image with xemu
```

The root image and the runtime image contain `xemu-xmega65` but not the MEGA65 ROM: `make test-xemu` inside
a container needs yours mounted at `/rom/MEGA65.ROM`.

The published images are made by the Release workflow (step 9): for the tag, `src/Docker/Dockerfile` and
`src/Docker/Dockerfile.runtime` are built for linux/amd64 and linux/arm64, tried (`cc45` builds a program,
`disk45` a disk; the runtime image's xemu has its libraries) and pushed to
`ghcr.io/ctalkobt/m65compiler:X.Y.Z` and `:latest`, and `:X.Y.Z-runtime` and `:runtime`.

**Gate: the images build and the tools run.**

---

## 9. Tag, Archives and GitHub Release

Try the archive build before tagging, either locally or in the CI:

```bash
bash src/release/package.sh native build/release          # this machine's compiler and libraries
bash src/release/package.sh linux-static build/release    # static (musl), in an Alpine container: needs Docker
gh workflow run release.yml                               # the three archives as the run's artifacts, the images built and tried; nothing is released or pushed
```

`package.sh` builds the files git tracks (with the bundled zlib), packs the `make install` tree as
`m65compiler-<version>-<os>-<arch>.tar.gz` and checks the archive: unpacked in a directory of its own, its
`cc45` builds a program, its `disk45` writes disk images, and its language server
(`share/cc45/lsp-server/server.js` with `data/`, #1210) is there and answers an LSP `initialize` with Node.js 18
or later (without node: a warning locally, an error under CI; the release workflow sets up Node.js 20).

Then, with the release's changes merged into `main`:

```bash
git checkout main && git pull
git tag -a vX.Y.Z -m "Release vX.Y.Z — <one-line summary>"
git push origin vX.Y.Z
```

Tag the examples too, on the commit this release's `examples/` points at (the submodule's `HEAD` after the
`git pull`, with `git submodule update`). The workflow does not: its token cannot push to another repository.
The submodule's URL is https, which pushes only with credentials, so push over SSH:

```bash
git submodule update examples
git -C examples tag -a vX.Y.Z -m "m65compiler vX.Y.Z's examples"
git -C examples push git@github.com:CTalkobt/m65compiler-examples.git vX.Y.Z
git ls-remote --tags https://github.com/CTalkobt/m65compiler-examples vX.Y.Z    # the tag is there
```

The examples have no version of their own: a release's examples are this tag (their README tells a reader with
an installed release to build it), and their `main` follows the compiler's `main`. A maintenance branch
(`vX.Y.x`, fixes for a release while `main` moves on) gets a branch of the same name in the examples repository
only when an example needs a fix for it; its pins then point at that branch's commits.

The compiler's tag starts the Release workflow, which:

1. builds `m65compiler-X.Y.Z-linux-x86_64.tar.gz` and `m65compiler-X.Y.Z-linux-arm64.tar.gz` (statically
   linked, `package.sh linux-static`) and `m65compiler-X.Y.Z-macos-arm64.tar.gz` (`package.sh native`);
2. writes `SHA256SUMS` for the three;
3. builds, tries and pushes the Docker images (step 8);
4. creates the tag's GitHub release as a **draft** when there is none yet (title: the tag; a placeholder
   note), and uploads the archives and `SHA256SUMS` to it (replacing files of the same name).

When no macOS runner takes the macOS job (GitHub's "not acquired by Runner"), `macos-rerun.yml` runs the
workflow's failed jobs again, publishing included, up to two more times (#1292); after that, `gh run rerun <run>
--failed` by hand.

Finish by hand: write the release notes from `CHANGELOG.md` into the draft and publish it.

```bash
gh run watch                                   # the Release workflow
gh release view vX.Y.Z                         # the three archives and SHA256SUMS are attached
docker run --rm ghcr.io/ctalkobt/m65compiler:X.Y.Z --version   # the pushed image (entrypoint cc45)
gh release edit vX.Y.Z --notes-file <notes.md> --draft=false
```

**Gate: the workflow is green, the release has the three archives and `SHA256SUMS`, the images are on ghcr.io,
the examples repository has the tag `vX.Y.Z`, and the release is published.**

---

## 10. After the Release

- `include/Version.hpp`: `SUITE_VERSION` back to a `.dev` version, and the `CLAUDE.md` version line with it.
- `CHANGELOG.md`: a new `[Unreleased]` heading.
- The release's GitHub milestone: closed (`ROADMAP.md` is deprecated and not updated).

---

## Quick Reference

```bash
make clean && make && make test && make test-xemu && bash src/test/run_gte_all.sh && bash src/test/test_cc_interop.sh
git tag -a vX.Y.Z -m "Release vX.Y.Z" && git push origin vX.Y.Z      # then publish the draft release
git -C examples tag -a vX.Y.Z -m "m65compiler vX.Y.Z's examples" && git -C examples push git@github.com:CTalkobt/m65compiler-examples.git vX.Y.Z
```

**All steps must exit 0. Any test failure blocks the release.**
