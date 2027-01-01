#include <smolrtsp/context.h>
#include <smolrtsp/controller.h>

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <greatest.h>

#define INTERNAL_ERROR                                                         \
    "RTSP/1.0 500 Internal error\r\n"                                          \
    "CSeq: 123\r\n\r\n"

// The linker redirects every `malloc` here; see CMakeLists.txt.
void *__real_malloc(size_t size);
void *__wrap_malloc(size_t size);

static bool fail_malloc = false;

void *__wrap_malloc(size_t size) {
    return fail_malloc ? NULL : __real_malloc(size);
}

typedef struct {
    int invoked_n;
} Client;

static void Client_drop(VSelf) {
    VSELF(Client);
    (void)self;
}

impl(SmolRTSP_Droppable, Client);

#define DEF_METHOD(name)                                                       \
    static void Client_##name(                                                 \
        VSelf, SmolRTSP_Context *ctx, const SmolRTSP_Request *req) {           \
        VSELF(Client);                                                         \
        (void)ctx;                                                             \
        (void)req;                                                             \
        self->invoked_n++;                                                     \
    }

DEF_METHOD(options)
DEF_METHOD(describe)
DEF_METHOD(setup)
DEF_METHOD(play)
DEF_METHOD(teardown)
DEF_METHOD(unknown)

static SmolRTSP_ControlFlow
Client_before(VSelf, SmolRTSP_Context *ctx, const SmolRTSP_Request *req) {
    VSELF(Client);
    (void)ctx;
    (void)req;
    self->invoked_n++;
    return SmolRTSP_ControlFlow_Continue;
}

static void Client_after(
    VSelf, ssize_t ret, SmolRTSP_Context *ctx, const SmolRTSP_Request *req) {
    VSELF(Client);
    (void)ret;
    (void)ctx;
    (void)req;
    self->invoked_n++;
}

impl(SmolRTSP_Controller, Client);

TEST dispatch_without_context(void) {
    char buffer[512] = {0};
    Client client = {0};
    SmolRTSP_Request req = SmolRTSP_Request_uninit();
    req.start_line.method = SMOLRTSP_METHOD_OPTIONS;
    req.cseq = 123;

    fail_malloc = true;
    smolrtsp_dispatch(
        smolrtsp_string_writer(buffer),
        DYN(Client, SmolRTSP_Controller, &client), &req);
    fail_malloc = false;

    ASSERT_STR_EQ(INTERNAL_ERROR, buffer);
    ASSERT_EQ(0, client.invoked_n);
    PASS();
}

TEST respond_without_header(void) {
    char buffer[512] = {0};
    SmolRTSP_Context *ctx =
        SmolRTSP_Context_new(smolrtsp_string_writer(buffer), 123);
    ASSERT(ctx);

    smolrtsp_header(ctx, SMOLRTSP_HEADER_SERVER, "first");
    fail_malloc = true;
    smolrtsp_header(ctx, SMOLRTSP_HEADER_SESSION, "%d", 42);

    errno = 0;
    const ssize_t ret = smolrtsp_respond_ok(ctx);
    const int err = errno;
    fail_malloc = false;

    const ssize_t ctx_ret = SmolRTSP_Context_get_ret(ctx);
    VTABLE(SmolRTSP_Context, SmolRTSP_Droppable).drop(ctx);

    ASSERT_EQ(-1, ret);
    ASSERT_EQ(-1, ctx_ret);
    ASSERT_EQ(ENOMEM, err);
    ASSERT_STR_EQ(INTERNAL_ERROR, buffer);
    PASS();
}

SUITE(out_of_memory) {
    RUN_TEST(dispatch_without_context);
    RUN_TEST(respond_without_header);
}
