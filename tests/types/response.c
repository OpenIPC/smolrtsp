#include <smolrtsp/types/response.h>

#define TEST_PARSE_INIT_TYPE(result) result = SmolRTSP_Response_uninit()

#include "test_util.h"
#include <greatest.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

DEF_TEST_PARSE(SmolRTSP_Response)

TEST parse_response(void) {
    const SmolRTSP_Response expected = {
        .start_line =
            {
                .version = {.major = 1, .minor = 1},
                .code = SMOLRTSP_STATUS_OK,
                .reason = CharSlice99_from_str("OK"),
            },
        .header_map = SmolRTSP_HeaderMap_from_array({
            {SMOLRTSP_HEADER_C_SEQ, CharSlice99_from_str("123")},
            {SMOLRTSP_HEADER_CONTENT_LENGTH, CharSlice99_from_str("10")},
            {SMOLRTSP_HEADER_ACCEPT_LANGUAGE, CharSlice99_from_str("English")},
            {SMOLRTSP_HEADER_CONTENT_TYPE,
             CharSlice99_from_str("application/octet-stream")},
        }),
        .body = CharSlice99_from_str("0123456789"),
        .cseq = 123,
    };

    TEST_PARSE(
        "RTSP/1.1 200 OK\r\n"
        "CSeq: 123\r\n"
        "Content-Length: 10\r\n"
        "Accept-Language: English\r\n"
        "Content-Type: application/octet-stream\r\n"
        "\r\n0123456789",
        expected);

    PASS();
}

TEST serialize_response(void) {
    char buffer[500] = {0};

    const SmolRTSP_Response response = {
        .start_line =
            {
                .version = {1, 0},
                .code = SMOLRTSP_STATUS_OK,
                .reason = CharSlice99_from_str("OK"),
            },
        .header_map = SmolRTSP_HeaderMap_from_array({
            {SMOLRTSP_HEADER_DATE,
             CharSlice99_from_str("Thu, 05 Jun 1997 18:57:19 GMT")},
            {SMOLRTSP_HEADER_CONTENT_TYPE,
             CharSlice99_from_str("application/octet-stream")},
        }),
        .body = CharSlice99_from_str("1234567890"),
        .cseq = 456,
    };

    const ssize_t ret =
        SmolRTSP_Response_serialize(&response, smolrtsp_string_writer(buffer));

    const char *expected =
        "RTSP/1.0 200 OK\r\n"
        "CSeq: 456\r\n"
        "Content-Length: 10\r\n"
        "Date: Thu, 05 Jun 1997 18:57:19 GMT\r\n"
        "Content-Type: application/octet-stream\r\n"
        "\r\n1234567890";

    ASSERT_EQ((ssize_t)strlen(expected), ret);
    ASSERT_STR_EQ(expected, buffer);

    PASS();
}

/* A writer that remembers whether every piece came while it was locked. */
typedef struct {
    char buffer[500];
    int depth;
    int unlocked_writes;
    int locks;
} LockCheckWriter;

static ssize_t LockCheckWriter_write(VSelf, CharSlice99 data) {
    VSELF(LockCheckWriter);
    if (self->depth == 0)
        self->unlocked_writes++;
    strncat(self->buffer, data.ptr, data.len);
    return data.len;
}

static void LockCheckWriter_lock(VSelf) {
    VSELF(LockCheckWriter);
    self->depth++;
    self->locks++;
}

static void LockCheckWriter_unlock(VSelf) {
    VSELF(LockCheckWriter);
    self->depth--;
}

static size_t LockCheckWriter_filled(VSelf) {
    VSELF(LockCheckWriter);
    (void)self;
    return 0;
}

static int
LockCheckWriter_vwritef(VSelf, const char *restrict fmt, va_list ap) {
    VSELF(LockCheckWriter);
    if (self->depth == 0)
        self->unlocked_writes++;
    const size_t len = strlen(self->buffer);
    return vsnprintf(self->buffer + len, sizeof self->buffer - len, fmt, ap);
}

static int LockCheckWriter_writef(VSelf, const char *restrict fmt, ...) {
    VSELF(LockCheckWriter);
    va_list ap;
    va_start(ap, fmt);
    const int ret = LockCheckWriter_vwritef(self, fmt, ap);
    va_end(ap);
    return ret;
}

impl(SmolRTSP_Writer, LockCheckWriter);

/* An RTP packet sent between two pieces of a reply corrupts it, so the whole
 * reply is written under the writer's lock, which the TCP transport takes
 * for each packet. */
TEST serialize_response_under_lock(void) {
    LockCheckWriter lw = {0};

    const SmolRTSP_Response response = {
        .start_line =
            {
                .version = {1, 0},
                .code = SMOLRTSP_STATUS_OK,
                .reason = CharSlice99_from_str("OK"),
            },
        .header_map = SmolRTSP_HeaderMap_from_array({
            {SMOLRTSP_HEADER_RANGE, CharSlice99_from_str("npt=now-")},
        }),
        .body = CharSlice99_from_str("x"),
        .cseq = 3,
    };

    const ssize_t ret = SmolRTSP_Response_serialize(
        &response, DYN(LockCheckWriter, SmolRTSP_Writer, &lw));

    ASSERT(ret > 0);
    ASSERT_EQ(1, lw.locks);
    ASSERT_EQ(0, lw.depth);
    ASSERT_EQ(0, lw.unlocked_writes);
    ASSERT_STR_EQ(
        "RTSP/1.0 200 OK\r\n"
        "CSeq: 3\r\n"
        "Content-Length: 1\r\n"
        "Range: npt=now-\r\n"
        "\r\nx",
        lw.buffer);

    PASS();
}

// A header supplied in another case must not be added a second time.
TEST serialize_does_not_duplicate_headers(void) {
    char buffer[500] = {0};

    const SmolRTSP_Response response = {
        .start_line =
            {
                .version = {1, 0},
                .code = SMOLRTSP_STATUS_OK,
                .reason = CharSlice99_from_str("OK"),
            },
        .header_map = SmolRTSP_HeaderMap_from_array({
            {CharSlice99_from_str("cseq"), CharSlice99_from_str("456")},
            {CharSlice99_from_str("content-length"), CharSlice99_from_str("3")},
        }),
        .body = CharSlice99_from_str("abc"),
        .cseq = 456,
    };

    const char *expected =
        "RTSP/1.0 200 OK\r\n"
        "cseq: 456\r\n"
        "content-length: 3\r\n"
        "\r\nabc";

    const ssize_t ret =
        SmolRTSP_Response_serialize(&response, smolrtsp_string_writer(buffer));
    ASSERT_EQ((ssize_t)strlen(expected), ret);
    ASSERT_STR_EQ(expected, buffer);

    PASS();
}

SUITE(types_response) {
    RUN_TEST(parse_response);
    RUN_TEST(serialize_response);
    RUN_TEST(serialize_does_not_duplicate_headers);
    RUN_TEST(serialize_response_under_lock);
}
