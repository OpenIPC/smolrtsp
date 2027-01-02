#include <smolrtsp/writer.h>

#include <smolrtsp/context.h>
#include <smolrtsp/types/header.h>
#include <smolrtsp/types/sdp.h>

#include <greatest.h>

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <sys/socket.h>
#include <sys/types.h>

#include <slice99.h>

// Accepts at most `chunk` bytes per `write` and `capacity` bytes in total. Once
// it is full, `write` returns `full_ret`.
typedef struct {
    char data[512];
    size_t len, capacity, chunk;
    ssize_t full_ret;
} LimitedWriter;

static ssize_t LimitedWriter_write(VSelf, CharSlice99 data) {
    VSELF(LimitedWriter);

    const size_t left = self->capacity - self->len;
    size_t n = data.len < self->chunk ? data.len : self->chunk;
    n = n < left ? n : left;
    if (0 == n && data.len > 0) {
        return self->full_ret;
    }

    memcpy(self->data + self->len, data.ptr, n);
    self->len += n;
    return (ssize_t)n;
}

static void LimitedWriter_lock(VSelf) {
    VSELF(LimitedWriter);
    (void)self;
}

static void LimitedWriter_unlock(VSelf) {
    VSELF(LimitedWriter);
    (void)self;
}

static size_t LimitedWriter_filled(VSelf) {
    VSELF(LimitedWriter);
    return self->len;
}

static int LimitedWriter_vwritef(VSelf, const char *restrict fmt, va_list ap) {
    VSELF(LimitedWriter);

    char buffer[128];
    const int n = vsnprintf(buffer, sizeof buffer, fmt, ap);
    if (n < 0 || (size_t)n >= sizeof buffer ||
        (size_t)n > self->capacity - self->len) {
        return -1;
    }

    memcpy(self->data + self->len, buffer, n);
    self->len += n;
    return n;
}

static int LimitedWriter_writef(VSelf, const char *restrict fmt, ...) {
    VSELF(LimitedWriter);

    va_list ap;
    va_start(ap, fmt);
    const int ret = LimitedWriter_vwritef(self, fmt, ap);
    va_end(ap);

    return ret;
}

impl(SmolRTSP_Writer, LimitedWriter);

static ssize_t respond_with_body(LimitedWriter *writer) {
    SmolRTSP_Context *ctx =
        SmolRTSP_Context_new(DYN(LimitedWriter, SmolRTSP_Writer, writer), 456);
    smolrtsp_header(ctx, SMOLRTSP_HEADER_CONTENT_TYPE, "text/plain");
    smolrtsp_body(ctx, CharSlice99_from_str("1234567890"));
    const ssize_t ret = smolrtsp_respond_ok(ctx);
    const ssize_t ctx_ret = SmolRTSP_Context_get_ret(ctx);
    VTABLE(SmolRTSP_Context, SmolRTSP_Droppable).drop(ctx);

    return ret == ctx_ret ? ret : -100;
}

static const char response_with_body[] =
    "RTSP/1.0 200 OK\r\n"
    "CSeq: 456\r\n"
    "Content-Length: 10\r\n"
    "Content-Type: text/plain\r\n"
    "\r\n1234567890";

// Wherever a response is cut off, the caller must see an error, not the number
// of bytes that made it (issue #78).
TEST respond_reports_write_failure(void) {
    const size_t full_len = strlen(response_with_body);

    for (size_t capacity = 0; capacity < full_len; capacity++) {
        LimitedWriter failing = {
            .capacity = capacity, .chunk = SIZE_MAX, .full_ret = -1};
        ASSERT_EQ_FMT((ssize_t)-1, respond_with_body(&failing), "%zd");

        LimitedWriter stuck = {
            .capacity = capacity, .chunk = SIZE_MAX, .full_ret = 0};
        ASSERT_EQ_FMT((ssize_t)-1, respond_with_body(&stuck), "%zd");
    }

    LimitedWriter enough = {
        .capacity = full_len, .chunk = SIZE_MAX, .full_ret = -1};
    ASSERT_EQ_FMT((ssize_t)full_len, respond_with_body(&enough), "%zd");

    PASS();
}

TEST respond_continues_short_writes(void) {
    for (size_t chunk = 1; chunk < 12; chunk++) {
        LimitedWriter writer = {
            .capacity = sizeof writer.data - 1, .chunk = chunk, .full_ret = -1};
        ASSERT_EQ_FMT(
            (ssize_t)strlen(response_with_body), respond_with_body(&writer),
            "%zd");
        ASSERT_STR_EQ(response_with_body, writer.data);
    }

    PASS();
}

TEST write_slices_sets_errno_if_stuck(void) {
    LimitedWriter writer = {.capacity = 2, .chunk = SIZE_MAX, .full_ret = 0};
    SmolRTSP_Writer w = DYN(LimitedWriter, SmolRTSP_Writer, &writer);

    errno = 0;
    const ssize_t ret = SMOLRTSP_WRITE_SLICES(w, {CharSlice99_from_str("abc")});
    ASSERT_EQ(-1, ret);
    ASSERT_EQ(EIO, errno);

    // An empty slice has nothing to write, so it is not an error.
    ASSERT_EQ(0, SMOLRTSP_WRITE_SLICES(w, {CharSlice99_empty()}));

    PASS();
}

TEST sdp_printf_reports_write_failure(void) {
    const size_t full_len = strlen("a=abc\r\n");

    for (size_t capacity = 0; capacity <= full_len; capacity++) {
        LimitedWriter writer = {
            .capacity = capacity, .chunk = SIZE_MAX, .full_ret = -1};
        const ssize_t ret = smolrtsp_sdp_printf(
            DYN(LimitedWriter, SmolRTSP_Writer, &writer), SMOLRTSP_SDP_ATTR,
            "%s", "abc");
        ASSERT_EQ_FMT(
            capacity == full_len ? (ssize_t)full_len : (ssize_t)-1, ret, "%zd");
    }

    PASS();
}

TEST fd_writer(void) {
    int fds[2];
    const bool socketpair_ok = socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0;
    ASSERT(socketpair_ok);

    SmolRTSP_Writer w = smolrtsp_fd_writer(&fds[0]);

    char buffer[32] = {0};

    {
        ssize_t ret = VCALL(w, write, CharSlice99_from_str("abc"));
        ASSERT_EQ(3, ret);
        read(fds[1], buffer, ret);
        ASSERT_STRN_EQ("abc", buffer, ret);
    }

    {
        ssize_t ret = VCALL(w, writef, "%d abc %s", 123, "!@#");
        ASSERT_EQ(11, ret);
        read(fds[1], buffer, ret);
        ASSERT_STRN_EQ("123 abc !@#", buffer, ret);
    }

    close(fds[0]);
    close(fds[1]);

    PASS();
}

TEST file_writer(void) {
    FILE *tmp = tmpfile();
    assert(tmp);

    SmolRTSP_Writer w = smolrtsp_file_writer(tmp);

    char buffer[32] = {0};

    {
        ssize_t ret = VCALL(w, write, CharSlice99_from_str("abc"));
        ASSERT_EQ(3, ret);
        fseek(tmp, 0, SEEK_SET);
        fread(buffer, sizeof(char), ret, tmp);
        ASSERT_STRN_EQ("abc", buffer, ret);
    }

    {
        ssize_t ret = VCALL(w, writef, "%d abc %s", 123, "!@#");
        ASSERT_EQ(11, ret);
        fseek(tmp, 0, SEEK_SET);
        fread(buffer, sizeof(char), ret, tmp);
        ASSERT_STRN_EQ("abc123 abc !@#", buffer, ret);
    }

    fclose(tmp);

    PASS();
}

TEST string_writer(void) {
    char buffer[32] = {0};

    SmolRTSP_Writer w = smolrtsp_string_writer(buffer);

    {
        ssize_t ret = VCALL(w, write, CharSlice99_from_str("abc"));
        ASSERT_EQ(3, ret);
        ASSERT_STRN_EQ("abc", buffer, ret);
    }

    {
        ssize_t ret = VCALL(w, writef, "%d abc %s", 123, "!@#");
        ASSERT_EQ(11, ret);
        ASSERT_STR_EQ("abc123 abc !@#", buffer);
    }

    PASS();
}

// What follows a null character is lost, so it must not count as written.
TEST string_writer_stops_at_null(void) {
    char buffer[32] = {0};
    SmolRTSP_Writer w = smolrtsp_string_writer(buffer);

    ASSERT_EQ(1, VCALL(w, write, CharSlice99_new("a\0b", 3)));
    ASSERT_STR_EQ("a", buffer);

    errno = 0;
    const ssize_t ret = SMOLRTSP_WRITE_SLICES(w, {CharSlice99_new("c\0d", 3)});
    ASSERT_EQ(-1, ret);
    ASSERT_EQ(EIO, errno);

    PASS();
}

TEST write_slices(void) {
    char buffer[128] = {0};
    SmolRTSP_Writer w = smolrtsp_string_writer(buffer);

    const CharSlice99 slices[] = {
        CharSlice99_from_str("abc"),
        CharSlice99_from_str("~"),
        CharSlice99_from_str("&* 123"),
    };

    const ssize_t bytes_written =
        smolrtsp_write_slices(w, SLICE99_ARRAY_LEN(slices), slices);
    ASSERT_EQ(10, bytes_written);
    ASSERT_STR_EQ("abc~&* 123", buffer);

    PASS();
}

TEST write_slices_macro(void) {
    char buffer[128] = {0};
    SmolRTSP_Writer w = smolrtsp_string_writer(buffer);

    const ssize_t bytes_written = SMOLRTSP_WRITE_SLICES(
        w, {
               CharSlice99_from_str("abc"),
               CharSlice99_from_str("~"),
               CharSlice99_from_str("&* 123"),
           });
    ASSERT_EQ(10, bytes_written);
    ASSERT_STR_EQ("abc~&* 123", buffer);

    PASS();
}

SUITE(writer) {
    RUN_TEST(fd_writer);
    RUN_TEST(file_writer);
    RUN_TEST(string_writer);
    RUN_TEST(string_writer_stops_at_null);

    RUN_TEST(write_slices);
    RUN_TEST(write_slices_macro);
    RUN_TEST(write_slices_sets_errno_if_stuck);

    RUN_TEST(respond_reports_write_failure);
    RUN_TEST(respond_continues_short_writes);
    RUN_TEST(sdp_printf_reports_write_failure);
}
