#include <smolrtsp/writer.h>

#include <assert.h>
#include <string.h>

typedef char StringWriter;

static ssize_t StringWriter_write(VSelf, CharSlice99 data) {
    VSELF(StringWriter);
    assert(self);

    // A C string cannot hold a null character. Report only what comes before
    // it, so that the caller does not take the rest for written.
    const char *const nul = memchr(data.ptr, '\0', data.len);
    const size_t len = nul ? (size_t)(nul - data.ptr) : data.len;

    strncat(self, data.ptr, len);
    return (ssize_t)len;
}

static void StringWriter_lock(VSelf) {
    VSELF(StringWriter);
    (void)self;
}

static void StringWriter_unlock(VSelf) {
    VSELF(StringWriter);
    (void)self;
}

static size_t StringWriter_filled(VSelf) {
    VSELF(StringWriter);
    (void)self;
    return 0;
}

static int StringWriter_vwritef(VSelf, const char *restrict fmt, va_list ap) {
    VSELF(StringWriter);

    assert(self);
    assert(fmt);

    return vsprintf(self + strlen(self), fmt, ap);
}

static int StringWriter_writef(VSelf, const char *restrict fmt, ...) {
    VSELF(StringWriter);

    assert(self);
    assert(fmt);

    va_list ap;
    va_start(ap, fmt);

    const int ret = StringWriter_vwritef(self, fmt, ap);
    va_end(ap);

    return ret;
}

impl(SmolRTSP_Writer, StringWriter);

SmolRTSP_Writer smolrtsp_string_writer(char *buffer) {
    assert(buffer);
    return DYN(StringWriter, SmolRTSP_Writer, buffer);
}
