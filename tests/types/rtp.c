#include <smolrtsp/types/rtp.h>

#include <arpa/inet.h>
#include <stdlib.h>
#include <string.h>

#include <greatest.h>

#define BASE_SIZE      12
#define EXTENSION_SIZE 4

TEST serialize_without_extension(void) {
    const SmolRTSP_RtpHeader header = {
        .version = 2,
        .marker = true,
        .payload_ty = 96,
        .sequence_number = htons(0x1234),
        .timestamp = htonl(0x56789abc),
        .ssrc = htonl(0xdeadbeef),
    };

    const uint8_t expected[BASE_SIZE] = {
        0x80, 0xe0, 0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xad, 0xbe, 0xef,
    };

    ASSERT_EQ(sizeof expected, SmolRTSP_RtpHeader_size(header));

    uint8_t buffer[sizeof expected] = {0};
    ASSERT_EQ(buffer, SmolRTSP_RtpHeader_serialize(header, buffer));
    ASSERT_MEM_EQ(expected, buffer, sizeof expected);

    PASS();
}

static enum greatest_test_res check_extension(
    size_t words, const uint8_t *payload, uint8_t *buffer, size_t buffer_size) {
    const SmolRTSP_RtpHeader header = {
        .version = 2,
        .extension = true,
        .extension_profile = htons(0xbede),
        .extension_payload_len = htons((uint16_t)words),
        .extension_payload = (uint8_t *)payload,
    };

    ASSERT_EQ_FMT(buffer_size, SmolRTSP_RtpHeader_size(header), "%zu");
    ASSERT_EQ(buffer, SmolRTSP_RtpHeader_serialize(header, buffer));

    ASSERT_EQ_FMT(0x90, buffer[0], "0x%02x");
    ASSERT_EQ_FMT(0xbe, buffer[BASE_SIZE], "0x%02x");
    ASSERT_EQ_FMT(0xde, buffer[BASE_SIZE + 1], "0x%02x");
    ASSERT_EQ_FMT((int)(words >> 8), buffer[BASE_SIZE + 2], "0x%02x");
    ASSERT_EQ_FMT((int)(words & 0xff), buffer[BASE_SIZE + 3], "0x%02x");
    if (words > 0) {
        ASSERT_MEM_EQ(
            payload, buffer + BASE_SIZE + EXTENSION_SIZE,
            words * sizeof(uint32_t));
    }

    PASS();
}

/*
 * Both buffers are allocated at their exact sizes, so that ASan catches any
 * access past the end of either.
 */
TEST serialize_extension(size_t words) {
    const size_t payload_size = words * sizeof(uint32_t);
    const size_t buffer_size = BASE_SIZE + EXTENSION_SIZE + payload_size;

    uint8_t *payload = payload_size > 0 ? malloc(payload_size) : NULL;
    uint8_t *buffer = malloc(buffer_size);
    if (!buffer || (payload_size > 0 && !payload)) {
        free(payload);
        free(buffer);
        FAILm("malloc");
    }

    // Mix in all the bits of the offset, so that no two 64 KiB blocks match.
    for (size_t i = 0; i < payload_size; i++) {
        payload[i] = (uint8_t)(i * 7 + (i >> 8) + (i >> 16));
    }

    const enum greatest_test_res res =
        check_extension(words, payload, buffer, buffer_size);

    free(payload);
    free(buffer);
    return res;
}

SUITE(types_rtp) {
    RUN_TEST(serialize_without_extension);

    // 64 is 0x4000 if its bytes are swapped; 0x4000 words are 65536 bytes,
    // which do not fit in 16 bits.
    static const size_t words[] = {0, 1, 64, 256, 0x3fff, 0x4000, 0xffff};
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        RUN_TESTp(serialize_extension, words[i]);
    }
}
