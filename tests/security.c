// Regression tests for issue #58: unbounded `alloca` on attacker-controlled
// RTSP field values caused a stack-overflow DoS. Parsing hostile input must now
// return a clean `Failure` (never crash or hang). AddressSanitizer is always on
// for the test binary, so a reintroduced overflow would also be caught here.

#include <smolrtsp/types/request.h>
#include <smolrtsp/types/response.h>
#include <smolrtsp/util.h>

#include <greatest.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <slice99.h>

// Builds "OPTIONS * RTSP/1.0\r\n<name>: <value_len '9's>\r\nCSeq: 1\r\n\r\n"
// into a freshly malloc'd buffer of length `*out_total`. Caller frees.
static char *
make_request(const char *name, size_t value_len, size_t *out_total) {
    static const char line0[] = "OPTIONS * RTSP/1.0\r\n";
    static const char tail[] = "CSeq: 1\r\n\r\n";
    const size_t name_len = strlen(name);
    const size_t total = (sizeof line0 - 1) + name_len + 2 /* ": " */ +
                         value_len + 2 /* "\r\n" */ + (sizeof tail - 1);

    char *buf = malloc(total + 1);
    if (buf == NULL) {
        return NULL;
    }

    char *p = buf;
    memcpy(p, line0, sizeof line0 - 1), p += sizeof line0 - 1;
    memcpy(p, name, name_len), p += name_len;
    *p++ = ':', *p++ = ' ';
    memset(p, '9', value_len), p += value_len;
    *p++ = '\r', *p++ = '\n';
    memcpy(p, tail, sizeof tail - 1), p += sizeof tail - 1;
    *p = '\0';

    *out_total = total;
    return buf;
}

static bool request_fails(const char *s) {
    SmolRTSP_Request req = SmolRTSP_Request_uninit();
    return SmolRTSP_ParseResult_is_failure(
        SmolRTSP_Request_parse(&req, CharSlice99_from_str((char *)s)));
}

// A multi-megabyte header value must be rejected, not `alloca`'d onto the
// stack. Covers the mandatory `CSeq`/`Content-Length` path plus an arbitrary
// header.
TEST huge_header_value_does_not_crash(void) {
    static const size_t HUGE = 2 * 1024 * 1024; // 2 MiB
    const char *const names[] = {"CSeq", "Content-Length", "X-Padding"};

    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        size_t total = 0;
        char *buf = make_request(names[i], HUGE, &total);
        ASSERT(buf != NULL);

        SmolRTSP_Request req = SmolRTSP_Request_uninit();
        const SmolRTSP_ParseResult ret =
            SmolRTSP_Request_parse(&req, CharSlice99_new(buf, total));
        ASSERT(SmolRTSP_ParseResult_is_failure(ret));

        free(buf);
    }

    PASS();
}

// Integer fields within the length cap must still be range-checked instead of
// silently overflowing (previously via `sscanf`).
TEST integer_fields_are_bounded(void) {
    // `CSeq` overflows uint32_t.
    ASSERT(request_fails("OPTIONS * RTSP/1.0\r\nCSeq: 4294967296\r\n\r\n"));
    // Negative `Content-Length` must be rejected, not wrapped to SIZE_MAX
    // (which previously left the parser waiting for that many body bytes).
    ASSERT(request_fails(
        "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\nContent-Length: -1\r\n\r\n"));
    // RTSP version major overflows uint8_t.
    ASSERT(request_fails("OPTIONS * RTSP/999.0\r\nCSeq: 1\r\n\r\n"));

    PASS();
}

// The response status code must likewise be bounded (uint16_t).
TEST status_code_is_bounded(void) {
    SmolRTSP_Response resp = SmolRTSP_Response_uninit();
    const SmolRTSP_ParseResult ret = SmolRTSP_Response_parse(
        &resp, CharSlice99_from_str("RTSP/1.0 99999 OK\r\nCSeq: 1\r\n\r\n"));
    ASSERT(SmolRTSP_ParseResult_is_failure(ret));

    PASS();
}

// Well-formed input is unaffected by the new bounds.
TEST valid_request_still_parses(void) {
    SmolRTSP_Request req = SmolRTSP_Request_uninit();
    const SmolRTSP_ParseResult ret = SmolRTSP_Request_parse(
        &req, CharSlice99_from_str("OPTIONS * RTSP/1.0\r\nCSeq: 42\r\n\r\n"));
    ASSERT(SmolRTSP_ParseResult_is_complete(ret));
    ASSERT_EQ_FMT((uint32_t)42, req.cseq, "%u");

    PASS();
}

// A request that ends exactly where a number, an identifier or a header name
// starts must be Partial: the matchers looked at their first byte before
// checking there was one. ASan catches a reintroduced read past the buffer,
// which is sized exactly so there is no slack to hide it.
TEST request_ending_at_a_token_is_partial(void) {
    static const char *const inputs[] = {
        "OPTIONS * RTSP/",
        "OPTIONS * RTSP/1.0\r\n",
        "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n",
    };
    for (size_t i = 0; i < sizeof inputs / sizeof inputs[0]; i++) {
        const size_t len = strlen(inputs[i]);
        char *buf = malloc(len);
        ASSERT(buf != NULL);
        memcpy(buf, inputs[i], len);
        SmolRTSP_Request req = SmolRTSP_Request_uninit();
        const SmolRTSP_ParseResult ret =
            SmolRTSP_Request_parse(&req, CharSlice99_new(buf, len));
        free(buf);
        ASSERT(SmolRTSP_ParseResult_is_partial(ret));
    }

    PASS();
}

// A header value that never ends is refused once it is past the limit, rather
// than kept Partial (and buffered) for as long as the peer keeps sending.
TEST unterminated_header_value_is_refused(void) {
    const size_t value_len = SMOLRTSP_MAX_HEADER_VALUE + 64;
    static const char head[] = "OPTIONS * RTSP/1.0\r\nX-Long: ";
    char *buf = malloc(sizeof head - 1 + value_len);
    ASSERT(buf != NULL);
    memcpy(buf, head, sizeof head - 1);
    memset(buf + sizeof head - 1, 'A', value_len);
    SmolRTSP_Request req = SmolRTSP_Request_uninit();
    const SmolRTSP_ParseResult ret = SmolRTSP_Request_parse(
        &req, CharSlice99_new(buf, sizeof head - 1 + value_len));
    free(buf);
    ASSERT(SmolRTSP_ParseResult_is_failure(ret));

    PASS();
}

// A Content-Length past SMOLRTSP_MAX_CONTENT_LENGTH is an error, not a body to
// wait for; SIZE_MAX used to be accepted and waited on.
TEST content_length_is_bounded(void) {
    ASSERT(request_fails(
        "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n"
        "Content-Length: 18446744073709551615\r\n\r\n"));
    ASSERT(request_fails(
        "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n"
        "Content-Length: 65537\r\n\r\n"));

    PASS();
}

// One value in `interleaved=` or `client_port=` names RTP; RTCP is the next one
// (RFC 2326, 12.39). It was left uninitialized and handed back.
TEST transport_single_value_pairs(void) {
    SmolRTSP_TransportConfig config;

    ASSERT_EQ(
        0, smolrtsp_parse_transport(
               &config, CharSlice99_from_str("RTP/AVP/TCP;interleaved=5")));
    match(config.interleaved) {
        of(SmolRTSP_ChannelPair_Some, pair) {
            ASSERT_EQ(5, pair->rtp_channel);
            ASSERT_EQ(6, pair->rtcp_channel);
        }
        otherwise FAIL();
    }

    ASSERT_EQ(
        0, smolrtsp_parse_transport(
               &config,
               CharSlice99_from_str("RTP/AVP/UDP;unicast;client_port=5000")));
    match(config.client_port) {
        of(SmolRTSP_PortPair_Some, pair) {
            ASSERT_EQ(5000, pair->rtp_port);
            ASSERT_EQ(5001, pair->rtcp_port);
        }
        otherwise FAIL();
    }

    // No next channel or port to give RTCP.
    ASSERT_EQ(
        -1, smolrtsp_parse_transport(
                &config, CharSlice99_from_str("RTP/AVP/TCP;interleaved=255")));
    ASSERT_EQ(
        -1,
        smolrtsp_parse_transport(
            &config, CharSlice99_from_str("RTP/AVP/UDP;client_port=65535")));

    PASS();
}

// The body of a request must not be left over, to be taken for the next
// request, because the client spelled `Content-Length` in another case (issue
// #80).
TEST body_is_consumed_whatever_the_header_case(void) {
    const CharSlice99 input = CharSlice99_from_str(
        "DESCRIBE * RTSP/1.0\r\ncseq: 7\r\ncontent-length: 31\r\n\r\n"
        "OPTIONS * RTSP/1.0\r\nCSeq: 8\r\n\r\n");

    SmolRTSP_Request req = SmolRTSP_Request_uninit();
    const SmolRTSP_ParseResult ret = SmolRTSP_Request_parse(&req, input);
    ASSERT(SmolRTSP_ParseResult_is_complete(ret));
    ASSERT_EQ_FMT((uint32_t)7, req.cseq, "%u");
    ASSERT_EQ_FMT((size_t)31, req.body.len, "%zu");

    PASS();
}

// Two different lengths let peers disagree on where the message ends.
TEST conflicting_content_lengths_are_refused(void) {
    ASSERT(request_fails(
        "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n"
        "content-length: 0\r\nContent-Length: 3\r\n\r\nabc"));
    ASSERT(request_fails(
        "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n"
        "Content-Length: 3\r\nContent-Length: 2\r\n\r\nabc"));
    ASSERT(request_fails(
        "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n"
        "Content-Length: 3\r\ncontent-length: x\r\n\r\nabc"));

    SmolRTSP_Response resp = SmolRTSP_Response_uninit();
    ASSERT(SmolRTSP_ParseResult_is_failure(SmolRTSP_Response_parse(
        &resp, CharSlice99_from_str(
                   "RTSP/1.0 200 OK\r\nCSeq: 1\r\n"
                   "content-length: 0\r\nContent-Length: 3\r\n\r\nabc"))));

    // Repeating the same length is harmless.
    SmolRTSP_Request req = SmolRTSP_Request_uninit();
    ASSERT(SmolRTSP_ParseResult_is_complete(SmolRTSP_Request_parse(
        &req, CharSlice99_from_str(
                  "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n"
                  "Content-Length: 3\r\ncontent-length: 3\r\n\r\nabc"))));
    ASSERT_EQ_FMT((size_t)3, req.body.len, "%zu");

    PASS();
}

SUITE(security) {
    RUN_TEST(huge_header_value_does_not_crash);
    RUN_TEST(integer_fields_are_bounded);
    RUN_TEST(status_code_is_bounded);
    RUN_TEST(valid_request_still_parses);
    RUN_TEST(request_ending_at_a_token_is_partial);
    RUN_TEST(unterminated_header_value_is_refused);
    RUN_TEST(content_length_is_bounded);
    RUN_TEST(body_is_consumed_whatever_the_header_case);
    RUN_TEST(conflicting_content_lengths_are_refused);
    RUN_TEST(transport_single_value_pairs);
}
