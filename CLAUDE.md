# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

SmolRTSP is a small C99 RTSP 1.0 server **library** for embedded devices (IP cameras; used by OpenIPC's Majestic). It parses RTSP, builds responses/SDP, and packetizes media into RTP over TCP (interleaved) or UDP. It is network-backend agnostic: it never owns sockets or an event loop. The libevent glue lives in a separate repo, `OpenIPC/smolrtsp-libevent`, which `examples/` pins by commit.

## Commands

All builds are CMake (≥3.16). Dependencies (slice99, metalang99, datatype99, interface99, and greatest for tests) are fetched via `FetchContent`, so the first configure needs network access.

```sh
bash scripts/build.sh          # library only -> build/
bash scripts/test.sh           # build + run unit tests in tests/build (ASan always on)
bash scripts/fmt.sh            # clang-format -i over include/ src/ tests/
bash scripts/check-fmt.sh      # CI format check (needs: git submodule update --init run-clang-format)
sudo bash scripts/test-server.sh  # builds examples/server, runs session tests + ffmpeg TCP/UDP round-trip
bash scripts/docs.sh           # Doxygen -> docs/
```

Running a subset of tests: the test binary uses [greatest](https://github.com/silentbicycle/greatest), so after `scripts/test.sh` has configured `tests/build`:

```sh
cd tests/build && cmake --build . && ./tests -s nal_h264      # one suite
./tests -t some_test_name                                      # tests matching name
./tests -l                                                     # list suites/tests
./tests -v                                                     # verbose
```

CI (`.github/workflows/c-cpp.yml`) runs the tests with both gcc and clang, the example-server test, the clang-format check, and Doxygen. Run `scripts/fmt.sh` before committing.

Build options: `SMOLRTSP_SHARED`, `SMOLRTSP_FULL_MACRO_EXPANSION`, per-codec gates `SMOLRTSP_WITH_{H264,H265,H266,AV1,JPEG,JPEGXS}` (all default ON, at least one H.26x must stay ON; propagated as PUBLIC defines so headers branch on them too), and parser limits `SMOLRTSP_MAX_CONTENT_LENGTH` / `SMOLRTSP_MAX_HEADER_VALUE` (also PUBLIC, so library and consumer agree). Example server extras: `-DENABLE_JPEGXS=ON`, `-DENABLE_AV1=ON`, `-DENABLE_VVC=ON`; it needs `libevent-dev` and `xxd` (media files are embedded via `xxd -i` at configure time).

## Architecture

**Metaprogramming foundation.** The code leans heavily on hirrolot's macro libraries: `datatype99` for sum types (`match`/`of` pattern matching, e.g. `SmolRTSP_ParseResult`, `SmolRTSP_NalHeader`, `SmolRTSP_RtpTimestamp`), `interface99` for vtable-style interfaces (`interface99(...)`, `vfunc99`, `implExtern`, `declImplExtern99`), and `slice99` (`CharSlice99`, `U8Slice99`) for non-owning byte views. Compiler errors inside these macros are cryptic; `SMOLRTSP_FULL_MACRO_EXPANSION=ON` shows full backtraces. Headers using these are precompiled (see `SMOLRTSP_PCH` in `CMakeLists.txt`).

**Core interfaces** (in `include/smolrtsp/`):
- `SmolRTSP_Writer` (`writer.h`, impls in `src/writer/{fd,file,string}.c`) — output sink with lock/unlock; responses are written under the writer's lock.
- `SmolRTSP_Controller` (`controller.h`) — the application implements `options/describe/setup/play/teardown/unknown` plus `before`/`after` hooks. `smolrtsp_dispatch(writer, controller, req)` creates a `SmolRTSP_Context` (`context.h`) the handler uses to set headers/body and `smolrtsp_respond*`.
- `SmolRTSP_Transport` (`transport.h`) — sends iovecs; impls `src/transport/tcp.c` (interleaved `$` framing over the RTSP writer) and `udp.c`.
- `SmolRTSP_Droppable` — destructor superinterface; transports/payloaders drop what they wrap.

**Parsing (`src/types/`).** Zero-copy, incremental parsers: each `T_parse(&out, CharSlice99 input)` returns `SmolRTSP_ParseResult` = Success(Complete(offset) | Partial) or Failure(error). Callers feed accumulated bytes and retry on Partial. Combinators and the `MATCH(...)` macro are in `src/types/parsing.{c,h}`. Each type also has `_serialize` and `_eq`. Tests use `DEF_TEST_PARSE` in `tests/types/test_util.h`, which asserts every strict prefix of the input yields Partial — new parsers must satisfy that. Inputs are attacker-controlled: respect the `SMOLRTSP_MAX_*` limits, never read past `input.len`, and don't `alloca` sizes derived from input (there was a DoS fix for exactly this; `tests/security.c` covers such cases).

**RTP layering.** `SmolRTSP_RtpTransport` (`src/rtp_transport.c`) is codec-agnostic: it owns SSRC/seq/timestamp mapping (random clock origin) and writes `[RTP header, payload header, payload]` as one iovec send through a `SmolRTSP_Transport`. Codec payloaders sit on top of it:
- `SmolRTSP_NalTransport` (`nal_transport.c`) — H.264/H.265/H.266 share FU fragmentation via the `SmolRTSP_NalHeader` sum type (`nal.c`, `nal/h26x.c`).
- `SmolRTSP_Av1Transport`, `SmolRTSP_JpegTransport` (RFC 2435), `SmolRTSP_JpegXsTransport` (RFC 9134).
- RTCP SR/RR/SDES/BYE serialization in `types/rtcp.c`.

**Adding a codec/payload format** follows the payloader pattern: struct wrapping `SmolRTSP_RtpTransport *` + config; `_new` / `_new_with_config`; `send_*` returning 0/-1 with errno; implement `SmolRTSP_Droppable`. Then: add sources under a new `SMOLRTSP_WITH_*` gate in `CMakeLists.txt` (and the PUBLIC-define loop), include the header in umbrella `include/smolrtsp.h` (under the gate), add a test file with a `SUITE(name)` listed in `tests/CMakeLists.txt` and registered via `SMOLRTSP_SUITE(name)` in `tests/main.c`, and optionally an opt-in stream in `examples/server.c` (SDP in describe, RTP transport in setup, `play_*` timer loop).

**Example server** (`examples/server.c`) is a libevent-based reference app, not part of the library. It tracks per-session stream lifecycle (SETUP→PLAY→TEARDOWN with 454/455 responses); code derived from it inherits its session handling, so keep it robust to out-of-order requests (`scripts/test-server-sessions.py` exercises this).

## Conventions

- C99, `.clang-format` is LLVM-based, 4-space indent, 80 columns; macro-heavy statement macros are listed in `StatementMacros`.
- Public symbols are prefixed `SmolRTSP_` (types) / `smolrtsp_` (functions) / `SMOLRTSP_` (macros); `priv` headers and `SMOLRTSP_PRIV_*` are internal.
- Public headers are Doxygen-documented; keep `@param`/`@pre` docs in sync.
- Record user-visible changes in `CHANGELOG.md` under `## Unreleased` (Keep a Changelog format). Release: bump `PROJECT_NUMBER` in `Doxyfile`, update `CHANGELOG.md`, publish a GitHub Release.
