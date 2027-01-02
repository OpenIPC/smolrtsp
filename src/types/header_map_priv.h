#pragma once

#include <stdbool.h>
#include <stddef.h>

#include <smolrtsp/types/header_map.h>

/*
 * Assigns the value of `Content-Length`, or 0 if there is none, to `*result`.
 *
 * Returns `false` if the value is not a number within
 * #SMOLRTSP_MAX_CONTENT_LENGTH, or if the header is repeated with a different
 * value. Peers could then disagree on where the message ends. The offending
 * value is assigned to `*invalid`.
 */
bool smolrtsp_header_map_content_length(
    const SmolRTSP_HeaderMap *restrict self, size_t *restrict result,
    CharSlice99 *restrict invalid);
