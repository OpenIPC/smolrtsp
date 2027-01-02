#include <smolrtsp/writer.h>

#include "macros.h"
#include "writer_priv.h"

#include <assert.h>
#include <errno.h>

ssize_t smolrtsp_write_all(SmolRTSP_Writer w, CharSlice99 data) {
    assert(w.self && w.vptr);

    size_t written = 0;

    while (written < data.len) {
        const ssize_t ret = VCALL(w, write, CharSlice99_advance(data, written));
        if (ret < 0) {
            return ret;
        }
        if (0 == ret) {
            errno = EIO;
            return -1;
        }
        written += (size_t)ret;
    }

    return (ssize_t)data.len;
}

ssize_t smolrtsp_write_slices(
    SmolRTSP_Writer w, size_t len,
    const CharSlice99 data[restrict static len]) {
    assert(w.self && w.vptr);

    ssize_t result = 0;

    for (size_t i = 0; i < len; i++) {
        CHK_WRITE_ERR(result, smolrtsp_write_all(w, data[i]));
    }

    return result;
}
