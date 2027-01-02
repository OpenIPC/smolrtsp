#include <smolrtsp/types/sdp.h>

#include "../macros.h"
#include "../writer_priv.h"
#include "parsing.h"
#include <smolrtsp/util.h>

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

ssize_t SmolRTSP_SdpLine_serialize(
    const SmolRTSP_SdpLine *restrict self, SmolRTSP_Writer w) {
    assert(self);
    assert(w.self && w.vptr);

    return SMOLRTSP_WRITE_SLICES(
        w, {
               CharSlice99_new((char *)&self->ty, 1),
               CharSlice99_from_str("="),
               self->value,
               SMOLRTSP_CRLF,
           });
}

ssize_t smolrtsp_sdp_printf(
    SmolRTSP_Writer w, SmolRTSP_SdpType ty, const char *fmt, ...) {
    assert(w.self && w.vptr);
    assert(fmt);

    ssize_t result = 0;

    CHK_WRITE_ERR(result, VCALL(w, writef, "%c=", ty));

    va_list ap;
    va_start(ap, fmt);
    const int value_ret = VCALL(w, vwritef, fmt, ap);
    va_end(ap);

    CHK_WRITE_ERR(result, value_ret);
    CHK_WRITE_ERR(result, smolrtsp_write_all(w, SMOLRTSP_CRLF));

    return result;
}
