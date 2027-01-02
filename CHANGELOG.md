# Changelog
All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## Unreleased

## 0.3.3 - 2027-01-02

### Added

 - `SmolRTSP_RtpTransport_sender_stats` returns the SSRC, packet and octet counts, and last RTP timestamp in one call. Its `has_sent` flag distinguishes a timestamp of zero from a transport that has yet to send a packet successfully.

### Fixed

 - Header names are matched case-insensitively, as RFC 2326 requires ([#80](https://github.com/OpenIPC/smolrtsp/issues/80)). A request with `cseq` or `transport` in lower case used to be refused, and the body of one with `content-length` in lower case was taken for the next request. `SmolRTSP_HeaderMap_find`, `SmolRTSP_HeaderMap_contains_key` and `smolrtsp_scanf_header` are all affected, and a response that already has such a header no longer gets a second `Content-Length` or `CSeq`.
 - A request or response with several `Content-Length` headers that differ is refused. The first one used to win, while a proxy in front could go by another and disagree on where the message ends.
 - A complete request or response is no longer reported as Partial because the input after its headers ends with `\r`, as when a pipelined request has arrived in part. A body ending with `\r` was never accepted until more data arrived, and smolrtsp-libevent closed the connection if this happened with 128 KiB buffered.
 - A failed write is reported as a negative value, as documented, by `smolrtsp_respond`, `smolrtsp_write_slices`, `smolrtsp_sdp_printf` and the `_serialize` functions ([#78](https://github.com/OpenIPC/smolrtsp/issues/78)). They used to return the number of bytes written before the failure, so the `ret < 0` check in an `after` hook never fired. Code that asserts a non-negative result should be checked, as it can now see the error. This includes smolrtsp-libevent before [`550faa4`](https://github.com/OpenIPC/smolrtsp-libevent/commit/550faa4fe91eba0664bd446476933369261dea56), which aborts in assertion-enabled builds if it cannot log a parse error: update it together with this release.
 - A short write by a `SmolRTSP_Writer` while serializing is continued rather than leaving a gap in an RTSP message. If the writer stops accepting data, the call fails; part of the message may have been sent by then, so the connection should be closed.
 - The string writer no longer counts what follows a null character as written; it cannot store it.
 - The example server sends everything it has buffered before it closes a connection whose media has ended ([#74](https://github.com/OpenIPC/smolrtsp/issues/74)). Over TCP, the last frame was always lost, together with any response waiting to be sent. A client that accepts no data for 10 seconds is disconnected.
 - The example server refuses a malformed `Session` header, such as `42abc`, `-1` or a number that does not fit 64 bits, with 400 Bad Request ([#79](https://github.com/OpenIPC/smolrtsp/issues/79)). It used to take the leading digits, or a wrapped number, for the session ID. Parameters, as in `42;timeout=60`, are still ignored.
 - The example server answers all requests that arrive together, rather than only the first one until more data arrives, and no longer aborts if it cannot log a parse error ([OpenIPC/smolrtsp-libevent#6](https://github.com/OpenIPC/smolrtsp-libevent/pull/6)).

## 0.3.2 - 2027-01-01

### Fixed

 - The TCP transport rejects a packet of more than 65535 bytes, RTP header included, with `EMSGSIZE` (GHSA-5fjf-842q-8246, reported by [11eggflower](https://github.com/11eggflower) and [A6y55](https://github.com/A6y55)). It used to send such a packet with its length truncated to 16 bits, and the receiver took the rest of the data for new interleaved frames. The default packet sizes of the payloaders are far below the limit.
 - Running out of memory for a request context or a response header no longer aborts the process (GHSA-gqwx-g35j-35mf, reported by [11eggflower](https://github.com/11eggflower) and [A6y55](https://github.com/A6y55)). The client gets 500 Internal Server Error, `SmolRTSP_Context_new` can return `NULL`, and `smolrtsp_respond` returns -1 with `errno` set to `ENOMEM`.
 - The example server no longer exits, dropping every session, when it cannot allocate memory for a new connection; it closes that connection instead (GHSA-6ph5-wmhf-xfmg, reported by [11eggflower](https://github.com/11eggflower) and [A6y55](https://github.com/A6y55)). When `accept` fails, such as when the process is out of file descriptors, it now waits a second before trying again rather than spinning and flooding its log.

## 0.3.1 - 2027-01-01

### Security

 - Fix out-of-bounds memory accesses when serializing an RTP header extension (GHSA-m3j2-jrfc-hxp6, reported by [11eggflower](https://github.com/11eggflower) and [A6y55](https://github.com/A6y55)). `SmolRTSP_RtpHeader_serialize` never stopped writing if `extension_payload_len` was 16384 or more, and both it and `SmolRTSP_RtpHeader_size` read that field in host byte order although it is documented to be in network byte order, so on a little-endian machine an extension of 1 word was taken for 256 and one of 64 words for 16384. Callers that set `extension_payload_len` in host byte order must now use `htons`. The library itself never sends header extensions; only applications that call these functions directly with `extension = true` are affected. Versions up to and including 0.3.0 are affected.
 - The example server no longer logs request URIs, which can carry credentials (`rtsp://user:password@host/`, `?token=...`). It now prints only the method and `CSeq` (GHSA-x2cg-4ghp-rcg7, reported by [11eggflower](https://github.com/11eggflower) and [A6y55](https://github.com/A6y55)). The library is not affected.

## 0.3.0 - 2026-12-29

### Added

 - RTP JPEG / Motion JPEG payload format per [RFC 2435](https://datatracker.ietf.org/doc/html/rfc2435). New headers `smolrtsp/jpeg.h` (8-byte main JPEG header struct + 4-byte Quantization Table header struct + their serializers, RFC 2435 §3.1 / §3.1.8) and `smolrtsp/jpeg_transport.h` (`SmolRTSP_JpegTransport`, a thin packetizer over `SmolRTSP_RtpTransport`). `SmolRTSP_JpegTransport_send_frame` takes a pre-parsed `SmolRTSP_JpegFrame` -- type, Q, width/height in 8-pixel blocks, two optional quantization-table slices, scan-data slice -- splits the scan data into MTU-sized RTP packets, stamps the 24-bit Fragment Offset per packet, emits the QT block on the first packet only when Q >= 128, and sets the RTP marker bit on the final packet. The new `SMOLRTSP_WITH_JPEG` CMake option (default `ON`) gates the sources and propagates as a `PUBLIC` compile definition alongside the other five codec gates.
 - RFC 2435 §3.1.7 Restart Marker header, for Motion JPEG sources whose scan carries restart markers (a `DRI` marker plus inline `RSTn` markers -- e.g. the Logitech C920 and many UVC webcams). `smolrtsp/jpeg.h` gains `SmolRTSP_JpegRestartHeader` (16-bit Restart Interval, F/L bits, 14-bit Restart Count) with `SmolRTSP_JpegRestartHeader_serialize`, plus the `SMOLRTSP_JPEG_RESTART_HEADER_SIZE` and `SMOLRTSP_JPEG_TYPE_RESTART` (= 64) constants. `SmolRTSP_JpegFrame` gains a `restart_interval` field: set it non-zero and move `hdr.type` into `[64, 127]` (base type + `SMOLRTSP_JPEG_TYPE_RESTART`), and `SmolRTSP_JpegTransport_send_frame` emits the 4-byte Restart Marker header immediately after the main header on every packet, with F=L=1 and Restart Count `0x3FFF` -- the whole-frame-reassembly escape, since the packetizer splits scan data on arbitrary byte offsets rather than restart boundaries. Frames without restart markers (`restart_interval == 0`, `type < 64`) are unchanged. Without it the receiver reconstructs a JPEG lacking a `DRI` marker while the scan still contains `RSTn` markers, so its DC predictor desyncs at the first restart interval.
 - Per-codec compile-time gates: `SMOLRTSP_WITH_H264`, `SMOLRTSP_WITH_H265`, `SMOLRTSP_WITH_H266`, `SMOLRTSP_WITH_AV1`, `SMOLRTSP_WITH_JPEGXS`. Every option defaults to `ON` (no behaviour change for existing consumers). Switching one off removes the matching `.c` source from the build, the matching header from the umbrella `<smolrtsp.h>`, and -- for the H.26x family -- the matching `SmolRTSP_NalHeader` variant plus the per-codec arms in `SmolRTSP_NalTransportConfig`, `SmolRTSP_NalHeader_*`, and `SmolRTSP_NalTransport_send_packet`. At least one of `SMOLRTSP_WITH_H264 / _H265 / _H266` must remain `ON` (enforced by `FATAL_ERROR` at configure time). Each enabled option becomes a `PUBLIC` compile definition so callers see the same gates as the library. Lets downstream firmwares strip codecs no shipped sensor can produce -- OpenIPC's `hi3516ev200` lite build drops 4 KB of stripped binary with H.266 + AV1 + JPEG XS disabled.
 - `SmolRTSP_RtpTransport_new_with_ssrc_ts_base`, a constructor that takes an explicit media clock origin, for a sender that has to relate two of its own streams ([#64](https://github.com/OpenIPC/smolrtsp/pull/64)).
 - `smolrtsp_rtp_ts_from_sys_clock_us` and `SmolRTSP_RtpTransport_ts_from_sys_clock_us`, which export the system clock to RTP timestamp mapping, e.g. for an RTCP Sender Report ([#64](https://github.com/OpenIPC/smolrtsp/pull/64)).

### Changed

 - The UDP transport now owns its socket and closes it when dropped; it used to leak one socket per stream. Callers that close the descriptor themselves must stop doing so, and callers that share one descriptor between transports must `dup` it for each ([#51](https://github.com/OpenIPC/smolrtsp/pull/51)).
 - RTP timestamps computed from the system clock start at a random origin, as [RFC 3550 §5.1](https://datatracker.ietf.org/doc/html/rfc3550#section-5.1) asks, instead of revealing the sender's uptime. Raw timestamps are not shifted ([#64](https://github.com/OpenIPC/smolrtsp/pull/64)).
 - `SmolRTSP_Response_serialize` holds the writer's lock for the whole response, so an interleaved RTP packet sent from another thread can no longer land in the middle of one. A custom `SmolRTSP_Writer` whose write methods take the same lock needs that lock to be recursive ([#67](https://github.com/OpenIPC/smolrtsp/pull/67)).
 - The TCP transport sends each interleaved frame with a single `write` call to the writer ([#55](https://github.com/OpenIPC/smolrtsp/pull/55)).

### Fixed

 - RTP timestamps no longer drift for clock rates that are not a multiple of 1000 Hz: 44100 Hz advanced as if it were 44000, and rates below 1000 Hz stayed at zero ([#63](https://github.com/OpenIPC/smolrtsp/pull/63)).
 - `interleaved=N` and `client_port=N` with a single value no longer leave the RTCP channel or port uninitialized: RTCP is `N + 1` per [RFC 2326 §12.39](https://datatracker.ietf.org/doc/html/rfc2326#section-12.39), and `255` / `65535`, which have no next value, are rejected. Reported by @goosvorbook (GHSA-9v6m-jp78-62jm).
 - The numeric, identifier and header-name matchers return Partial on empty input instead of reading one byte past it. A request that TCP split right after `RTSP/` could also be rejected with a spurious parse error when that stray byte was not a digit. Reported by @goosvorbook (GHSA-9v6m-jp78-62jm).
 - The `<ctype.h>` classifiers in the matchers get an `unsigned char` value, so a byte >= 0x80 is no longer undefined behaviour.
 - A header value longer than `SMOLRTSP_MAX_HEADER_VALUE` is refused while it is still arriving, not only once its CRLF is found, so a value that never ends no longer keeps a request Partial indefinitely.
 - `Content-Length` is capped by the new `SMOLRTSP_MAX_CONTENT_LENGTH` (default 64 KiB, overridable) in requests and responses; `SIZE_MAX` used to be accepted and waited for.
 - The example server no longer crashes or leaks on out-of-order sessions: `TEARDOWN` before `PLAY` (NULL dereference), `Session: 0` matching a stream that was never SETUP, a repeated `PLAY` or `SETUP` (use-after-free after the client disconnects), and a `SETUP` that is not followed by `PLAY` or carries a malformed `Session` (leaked transport and UDP socket). A `TEARDOWN` now ends the session, so a later `PLAY` or `TEARDOWN` of it gets 454; `PLAY` of a stream that has reached its end gets 455 until it is SETUP again. The library itself is unaffected; code derived from the example should be updated. Reported by Dickson Wu (GHSA-mp34-pfv9-mm6f).
 - The example server picks up the smolrtsp-libevent fix for an assertion failure (`Slice99_new: Assertion 'ptr' failed`) when an interleaved frame (`$<channel><length><payload>`) ended exactly at the end of the receive buffer. Four bytes, `$\0\0\0`, from any unauthenticated peer aborted an assertion-enabled server. `scripts/test-server-sessions.py` now covers complete and incomplete frames. Reported by @zyzymicmic (GHSA-w29m-gr5p-fpgm).

### Security

 - Fix a remotely-triggerable stack-overflow denial of service in RTSP parsing (reported by [LL-V](https://github.com/LL-V), [#58](https://github.com/OpenIPC/smolrtsp/issues/58)). Attacker-controlled header values and numeric fields were copied onto the stack via unbounded `alloca` (`CharSlice99_alloca_c_str`), so a multi-megabyte `CSeq`/`Content-Length` could crash the process. Integer fields (`CSeq`, `Content-Length`, RTSP version, status code) are now parsed with a bounded, overflow-checked parser that also rejects a negative `Content-Length` (previously wrapped to `SIZE_MAX`), and header values longer than the new `SMOLRTSP_MAX_HEADER_VALUE` (default 1024, override-able) are rejected with the new `SmolRTSP_ParseError_HeaderValueTooLong` parse error. Versions up to and including 0.2.0 are affected.

## 0.2.0 - 2026-05-24

### Added

 - H.266 / VVC RTP payload format per [RFC 9328](https://datatracker.ietf.org/doc/html/rfc9328). New header `smolrtsp/nal/h266.h` (2-byte NAL header struct, FU header, all VVC NAL unit type constants from H.266 §7.4.2.2) and a third variant in `SmolRTSP_NalHeader` -- VVC NALs flow through the existing `SmolRTSP_NalTransport` like H.264 / H.265, sharing the FU fragmentation logic. `SmolRTSP_NalTransportConfig` gains a `max_h266_nalu_size` field (defaults to 1200). The example server gains an opt-in `/vvc` stream behind the `ENABLE_VVC` CMake option.
 - AV1 RTP payload format per the [AOMedia AV1 RTP Specification](https://aomediacodec.github.io/av1-rtp-spec/). New headers `smolrtsp/av1.h` (1-byte §4.4 aggregation header, LEB128 helpers, OBU constants) and `smolrtsp/av1_transport.h` (`SmolRTSP_Av1Transport`, a thin packetizer over `SmolRTSP_RtpTransport`). `send_temporal_unit` parses a raw OBU stream, drops Temporal Delimiter and Tile List OBUs, clears `obu_has_size_field`, and emits one OBU per RTP packet (W=1) with Z/Y continuation flags on cross-packet fragments. The example server gains an opt-in `/av1` stream behind the `ENABLE_AV1` CMake option.
 - JPEG XS RTP payload format per [RFC 9134](https://datatracker.ietf.org/doc/html/rfc9134). New headers `smolrtsp/jpegxs.h` (4-byte RFC 9134 §4.3 payload header struct + serializer) and `smolrtsp/jpegxs_transport.h` (`SmolRTSP_JpegXsTransport`, a thin packetizer over `SmolRTSP_RtpTransport`). Both codestream (`K=0`) and slice (`K=1`) packetization modes are supported, with progressive and interlaced framing, and a configurable MTU. The example server gains an opt-in `/jpegxs` stream behind the `ENABLE_JPEGXS` CMake option.
 - RTCP Sender Report (SR) serialization per [RFC 3550 §6.4.1](https://datatracker.ietf.org/doc/html/rfc3550#section-6.4.1). New header `smolrtsp/types/rtcp.h` exposing `SmolRTSP_RtcpSr`, `SmolRTSP_RtcpSr_size`, and `SmolRTSP_RtcpSr_serialize`. Currently emits the fixed 28-byte SR header (RC = 0).
 - RTCP Receiver Report (RR), SDES with single CNAME item, and BYE serialization. New types `SmolRTSP_RtcpRr`, `SmolRTSP_RtcpSdesCname`, `SmolRTSP_RtcpBye` with matching `_size` / `_serialize` functions in `smolrtsp/types/rtcp.h`. SDES and BYE handle the variable-length item-list padding to 32-bit boundaries automatically.
 - `SmolRTSP_RtpTransport_ssrc`, `SmolRTSP_RtpTransport_pkt_count`, and `SmolRTSP_RtpTransport_octet_count` accessors so callers can populate the corresponding fields of an RTCP Sender Report. `pkt_count` and `octet_count` are now tracked inside `SmolRTSP_RtpTransport` and advance with each successful `_send_packet` call.
 - `SmolRTSP_RtpTransport_new_with_ssrc` — a constructor that accepts an explicit SSRC instead of generating one via `rand()`. The plain `_new` is now a thin wrapper that supplies `rand()` as the SSRC.

### Fixed

 - Update the minimum required CMake version to 3.10.0 due to deprecation (see [metalang99/issues/33](https://github.com/hirrolot/metalang99/issues/33)).
 - Fix the `SmolRTSP_NalTransportConfig_default` value for H.265 ([PR #17](https://github.com/OpenIPC/smolrtsp/pull/17)).

## 0.1.3 - 2023-03-12

### Fixed

 - Fix the `DOWNLOAD_EXTRACT_TIMESTAMP` CMake warning (see [datatype99/issues/15](https://github.com/hirrolot/datatype99/issues/15)).

## 0.1.2 - 2022-07-27

### Fixed

 - Suppress a compilation warning for an unused variable in `smolrtsp_vheader`.
 - Overflow while computing an RTP timestamp.

## 0.1.1 - 2022-03-31

### Fixed

 - Mark the following functions with `__attribute__((warn_unused_result))` (when available):
   - `SmolRTSP_ParseError_print`.
   - `SmolRTSP_MessageBody_empty`.
   - `SmolRTSP_Request_uninit`.
   - `SmolRTSP_Response_uninit`.
   - `SmolRTSP_NalTransportConfig_default`.
   - `smolrtsp_determine_start_code`.
   - `smolrtsp_dgram_socket`.

## 0.1.0 - 2022-03-30

### Added

 - This awesome library.
