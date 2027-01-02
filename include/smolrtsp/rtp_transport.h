/**
 * @file
 * @brief An RTP data transport.
 */

#pragma once

#include <smolrtsp/droppable.h>
#include <smolrtsp/transport.h>

#include <stdbool.h>
#include <stdint.h>

#include <datatype99.h>
#include <slice99.h>

#include <smolrtsp/priv/compiler_attrs.h>

/**
 * An RTP data transport.
 */
typedef struct SmolRTSP_RtpTransport SmolRTSP_RtpTransport;

/**
 * An RTP timestamp.
 *
 * ## Variants
 *
 *  - `Raw` -- The value to be assigned to #SmolRTSP_RtpHeader.timestamp without
 * further conversion.
 *  - `SysClockUs` -- The timestamp value in microseconds derived from a system
 * clock (e.g., `clock_gettime`). It should be used when a raw timestamp cannot
 * be computed, as typically occurs with real-time video.
 *
 * See [Datatype99](https://github.com/hirrolot/datatype99) for the macro usage.
 */

// clang-format off
datatype99(
    SmolRTSP_RtpTimestamp,
    (SmolRTSP_RtpTimestamp_Raw, uint32_t),
    (SmolRTSP_RtpTimestamp_SysClockUs, uint64_t)
);
// clang-format on

/**
 * Creates a new RTP transport from the underlying level-4 protocol @p t.
 *
 * @param[in] t The level-4 protocol (such as TCP or UDP).
 * @param[in] payload_ty The RTP payload type. The list of payload types is
 * available here: <https://en.wikipedia.org/wiki/RTP_payload_formats>.
 * @param[in] clock_rate The RTP clock rate of @p payload_ty (HZ).
 *
 * @pre `t.self && t.vptr`
 * @pre The `rand` PRNG must be set up via `srand`.
 */
SmolRTSP_RtpTransport *SmolRTSP_RtpTransport_new(
    SmolRTSP_Transport t, uint8_t payload_ty,
    uint32_t clock_rate) SMOLRTSP_PRIV_MUST_USE;

/**
 * Like #SmolRTSP_RtpTransport_new but uses an explicit SSRC instead of
 * a randomly generated one.
 *
 * Useful when the caller needs the RTP stream's SSRC to match an
 * externally-chosen identifier — e.g. an RTCP Sender Report constructed
 * elsewhere, or a multi-stream pipeline that pins SSRCs by configuration.
 *
 * The plain #SmolRTSP_RtpTransport_new is equivalent to calling this
 * with `(uint32_t)rand()` as the SSRC.
 *
 * @param[in] t The level-4 protocol (such as TCP or UDP).
 * @param[in] payload_ty The RTP payload type.
 * @param[in] clock_rate The RTP clock rate of @p payload_ty (Hz).
 * @param[in] ssrc The SSRC identifier to use for every RTP packet.
 *
 * @pre `t.self && t.vptr`
 */
SmolRTSP_RtpTransport *SmolRTSP_RtpTransport_new_with_ssrc(
    SmolRTSP_Transport t, uint8_t payload_ty, uint32_t clock_rate,
    uint32_t ssrc) SMOLRTSP_PRIV_MUST_USE;

/**
 * As #SmolRTSP_RtpTransport_new_with_ssrc, with the media clock's origin
 * given rather than drawn at random.
 *
 * Every timestamp derived from a system clock is shifted by @p ts_base_us
 * before it is scaled. A sender that has to relate two of its own streams —
 * an anchor that names an instant in both, a report built from a paired
 * measurement — passes the same base to all of them, and then one wall-clock
 * instant maps through one origin. #SmolRTSP_RtpTransport_new and
 * #SmolRTSP_RtpTransport_new_with_ssrc draw an independent base each, which
 * is what RFC 3550 §5.1 asks for and what a lone stream wants.
 *
 * A shared base is not a synchronisation mechanism for the receiver: the two
 * streams still wrap their 32 bits at their own rates, and RFC 3550 gives
 * receivers RTCP sender reports for that job.
 *
 * Passing a base is also how a caller gets an origin that is unpredictable
 * to somebody watching the stream. The random one the other constructors
 * draw comes from rand(), the same sequence the SSRC does, so it is worth
 * exactly as much as the caller's seeding of it — which for anything the
 * base is meant to conceal is unlikely to be enough.
 *
 * A #SmolRTSP_RtpTimestamp_Raw timestamp is never shifted: it is by
 * definition the value to put on the wire.
 */
SmolRTSP_RtpTransport *SmolRTSP_RtpTransport_new_with_ssrc_ts_base(
    SmolRTSP_Transport t, uint8_t payload_ty, uint32_t clock_rate,
    uint32_t ssrc, uint64_t ts_base_us);

/**
 * Sends an RTP packet.
 *
 * @param[out] self The RTP transport for sending this packet.
 * @param[in] ts The RTP timestamp for this packet.
 * @param[in] marker The RTP marker flag.
 * @param[in] payload_header The payload header. Can be `U8Slice99_empty()`.
 * @param[in] payload The payload data.
 *
 * @pre `self != NULL`
 *
 * @return -1 if an I/O error occurred and sets `errno` appropriately, 0 on
 * success.
 */
int SmolRTSP_RtpTransport_send_packet(
    SmolRTSP_RtpTransport *self, SmolRTSP_RtpTimestamp ts, bool marker,
    U8Slice99 payload_header, U8Slice99 payload) SMOLRTSP_PRIV_MUST_USE;

/**
 * Implements #SmolRTSP_Droppable_IFACE for #SmolRTSP_RtpTransport.
 *
 * See [Interface99](https://github.com/hirrolot/interface99) for the macro
 * usage.
 */
declImplExtern99(SmolRTSP_Droppable, SmolRTSP_RtpTransport);

bool SmolRTSP_RtpTransport_is_full(SmolRTSP_RtpTransport *self);

/**
 * Maps a system-clock instant to the RTP timestamp a transport of
 * @p clock_rate would put on a packet stamped with it, offset by
 * @p ts_base_us.
 *
 * This is the conversion #SmolRTSP_RtpTransport_send_packet applies to
 * #SmolRTSP_RtpTimestamp_SysClockUs, exported because a sender has other
 * things to say about the same instant — an RTCP Sender Report's RTP
 * timestamp above all — and they have to land on the identical value. A
 * second copy of the arithmetic drifts from this one the moment either is
 * touched, and a report that disagrees with its own stream by even a few
 * milliseconds is worse than none.
 *
 * @p ts_base_us shifts the whole media clock. RFC 3550 §5.1 wants the
 * initial timestamp to be random rather than to expose the sender's clock.
 * The shift is applied in the microsecond domain, before the rate is
 * applied, so that streams given the same base still map wall time through
 * one origin — which is what a sender needs to say anything coherent about
 * two of its own streams at once.
 */
uint32_t smolrtsp_rtp_ts_from_sys_clock_us(
    uint64_t time_us, uint32_t clock_rate,
    uint64_t ts_base_us) SMOLRTSP_PRIV_MUST_USE;

/**
 * As #smolrtsp_rtp_ts_from_sys_clock_us, with @p self's own clock rate and
 * timestamp base.
 *
 * @pre `self != NULL`
 */
uint32_t SmolRTSP_RtpTransport_ts_from_sys_clock_us(
    const SmolRTSP_RtpTransport *self, uint64_t time_us) SMOLRTSP_PRIV_MUST_USE;

/**
 * RTP sender statistics in host byte order. Both counters wrap at 2^32.
 */
typedef struct {
    uint32_t ssrc;        /**< The sender's SSRC. */
    uint32_t pkt_count;   /**< Successfully sent RTP packets. */
    uint32_t octet_count; /**< Payload octets, including codec headers. */
    uint32_t last_rtp_ts; /**< Timestamp of the last successful send, if any. */
    bool has_sent;        /**< True after the first successful send. */
} SmolRTSP_RtpSenderStats;

/**
 * Returns the sender statistics of @p self. Failed sends leave them unchanged.
 *
 * Check `has_sent` before using `last_rtp_ts`. The timestamp starts at zero,
 * which is also a valid RTP timestamp, and the packet count can wrap to zero.
 * For an RTCP Sender Report, map the report instant to the RTP clock with
 * #SmolRTSP_RtpTransport_ts_from_sys_clock_us when using system-clock input.
 *
 * Callers must synchronize this read with sends on the same transport.
 *
 * @pre `self != NULL`
 */
SmolRTSP_RtpSenderStats SmolRTSP_RtpTransport_sender_stats(
    const SmolRTSP_RtpTransport *self) SMOLRTSP_PRIV_MUST_USE;

/**
 * Returns the Synchronization Source (SSRC) identifier used by @p self
 * on every RTP packet it sends.
 *
 * Useful when constructing an RTCP Sender Report (see
 * #SmolRTSP_RtcpSr in `<smolrtsp/types/rtcp.h>`) that needs to carry
 * the matching SSRC so receivers can pair the SR with the RTP stream
 * per RFC 3550 §6.4.1.
 *
 * @pre `self != NULL`
 */
uint32_t
SmolRTSP_RtpTransport_ssrc(SmolRTSP_RtpTransport *self) SMOLRTSP_PRIV_MUST_USE;

/**
 * Returns the total number of RTP data packets successfully transmitted
 * by @p self since it was created.
 *
 * Maps to the "sender's packet count" field of an RTCP Sender Report
 * (RFC 3550 §6.4.1).
 *
 * @pre `self != NULL`
 */
uint32_t SmolRTSP_RtpTransport_pkt_count(SmolRTSP_RtpTransport *self)
    SMOLRTSP_PRIV_MUST_USE;

/**
 * Returns the total number of payload octets (i.e., not including the
 * RTP header or padding) successfully transmitted by @p self since it
 * was created.
 *
 * Maps to the "sender's octet count" field of an RTCP Sender Report
 * (RFC 3550 §6.4.1).
 *
 * @pre `self != NULL`
 */
uint32_t SmolRTSP_RtpTransport_octet_count(SmolRTSP_RtpTransport *self)
    SMOLRTSP_PRIV_MUST_USE;

/**
 * Returns the RTP timestamp (already in the wire/clock-rate domain) that
 * was placed in the most recently transmitted RTP packet's header.
 * Zero if no packet has been transmitted yet. Use
 * #SmolRTSP_RtpTransport_sender_stats to distinguish a sent timestamp of zero.
 *
 * Maps to the "RTP timestamp" field of an RTCP Sender Report
 * (RFC 3550 §6.4.1) — the SR must carry an RTP timestamp in the same
 * domain as the data packets so a receiver can correlate the SR's
 * NTP/RTP pair against frames. Using a separately-computed `rtp_ts`
 * (e.g. "ticks since SETUP") yields wall-clock estimates that drift
 * by the gap between the two clock origins.
 *
 * @pre `self != NULL`
 */
uint32_t SmolRTSP_RtpTransport_last_rtp_ts(SmolRTSP_RtpTransport *self)
    SMOLRTSP_PRIV_MUST_USE;
