#include <smolrtsp/types/request.h>

#define TEST_PARSE_INIT_TYPE(result) result = SmolRTSP_Request_uninit()

#include "test_util.h"
#include <greatest.h>

DEF_TEST_PARSE(SmolRTSP_Request)

TEST parse_request(void) {
    const SmolRTSP_Request expected = {
        .start_line =
            {
                .method = SMOLRTSP_METHOD_DESCRIBE,
                .uri = CharSlice99_from_str("http://example.com"),
                .version = {.major = 1, .minor = 1},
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
        "DESCRIBE http://example.com RTSP/1.1\r\n"
        "CSeq: 123\r\n"
        "Content-Length: 10\r\n"
        "Accept-Language: English\r\n"
        "Content-Type: application/octet-stream\r\n"
        "\r\n0123456789",
        expected);

    PASS();
}

TEST serialize_request(void) {
    char buffer[500] = {0};

    const SmolRTSP_Request request = {
        .start_line =
            {
                .method = SMOLRTSP_METHOD_DESCRIBE,
                .uri = CharSlice99_from_str("http://example.com"),
                .version = {1, 0},
            },
        .header_map = SmolRTSP_HeaderMap_from_array({
            {SMOLRTSP_HEADER_CONTENT_TYPE,
             CharSlice99_from_str("application/octet-stream")},
        }),
        .body = CharSlice99_from_str("1234567890"),
        .cseq = 456,
    };

    const ssize_t ret =
        SmolRTSP_Request_serialize(&request, smolrtsp_string_writer(buffer));

    const char *expected =
        "DESCRIBE http://example.com RTSP/1.0\r\n"
        "CSeq: 456\r\n"
        "Content-Length: 10\r\n"
        "Content-Type: application/octet-stream\r\n"
        "\r\n1234567890";

    ASSERT_EQ((ssize_t)strlen(expected), ret);
    ASSERT_STR_EQ(expected, buffer);

    PASS();
}

// A request is complete whatever follows it: the input may end in the middle of
// a CRLF of the next one, or the body itself may end with "\r".
TEST parse_request_followed_by_cr(void) {
    SmolRTSP_Request request = SmolRTSP_Request_uninit();
    const char *const first = "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n\r\n";

    SmolRTSP_ParseResult ret = SmolRTSP_Request_parse(
        &request, CharSlice99_from_str(
                      "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n\r\n"
                      "OPTIONS * RTSP/1.0\r"));
    ASSERT(SmolRTSP_ParseResult_is_complete(ret));
    match(ret) {
        of(SmolRTSP_ParseResult_Success, status) match(*status) {
            of(SmolRTSP_ParseStatus_Complete, offset)
                ASSERT_EQ(strlen(first), *offset);
            otherwise FAIL();
        }
        otherwise FAIL();
    }

    ret = SmolRTSP_Request_parse(
        &request, CharSlice99_from_str(
                      "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n"
                      "Content-Length: 2\r\n\r\na\r"));
    ASSERT(SmolRTSP_ParseResult_is_complete(ret));

    PASS();
}

SUITE(types_request) {
    RUN_TEST(parse_request);
    RUN_TEST(serialize_request);
    RUN_TEST(parse_request_followed_by_cr);
}
