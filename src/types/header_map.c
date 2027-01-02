#include <smolrtsp/types/header_map.h>

#include "../macros.h"
#include "../writer_priv.h"
#include "header_map_priv.h"
#include "parsing.h"
#include <smolrtsp/util.h>

#include <assert.h>
#include <string.h>

#include <alloca.h>

SmolRTSP_HeaderMap SmolRTSP_HeaderMap_empty(void) {
    SmolRTSP_HeaderMap self;
    memset(self.headers, '\0', sizeof self.headers);
    self.len = 0;
    return self;
}

static char ascii_lower(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

// Header names are case-insensitive (RFC 2326, 4.2 refers to HTTP/1.1). Not
// `strncasecmp`, which depends on the locale and stops at a null character.
static bool header_name_eq(CharSlice99 lhs, CharSlice99 rhs) {
    if (lhs.len != rhs.len) {
        return false;
    }

    for (size_t i = 0; i < lhs.len; i++) {
        if (ascii_lower(lhs.ptr[i]) != ascii_lower(rhs.ptr[i])) {
            return false;
        }
    }

    return true;
}

bool SmolRTSP_HeaderMap_find(
    const SmolRTSP_HeaderMap *restrict self, CharSlice99 key,
    CharSlice99 *restrict value) {
    assert(self);

    for (size_t i = 0; i < self->len; i++) {
        if (header_name_eq(self->headers[i].key, key)) {
            if (value != NULL) {
                *value = self->headers[i].value;
            }
            return true;
        }
    }

    return false;
}

bool smolrtsp_header_map_content_length(
    const SmolRTSP_HeaderMap *restrict self, size_t *restrict result,
    CharSlice99 *restrict invalid) {
    assert(self);
    assert(result);
    assert(invalid);

    bool found = false;
    *result = 0;

    for (size_t i = 0; i < self->len; i++) {
        const SmolRTSP_Header h = self->headers[i];
        if (!header_name_eq(h.key, SMOLRTSP_HEADER_CONTENT_LENGTH)) {
            continue;
        }

        uintmax_t value;
        if (!smolrtsp_parse_uint(
                h.value, smolrtsp_max_content_length(), &value) ||
            (found && value != *result)) {
            *invalid = h.value;
            return false;
        }

        *result = (size_t)value;
        found = true;
    }

    return true;
}

bool SmolRTSP_HeaderMap_contains_key(
    const SmolRTSP_HeaderMap *restrict self, CharSlice99 key) {
    assert(self);
    return SmolRTSP_HeaderMap_find(self, key, NULL);
}

void SmolRTSP_HeaderMap_append(
    SmolRTSP_HeaderMap *restrict self, SmolRTSP_Header h) {
    assert(self);
    assert(!SmolRTSP_HeaderMap_is_full(self));

    self->headers[self->len] = h;
    self->len++;
}

ssize_t SmolRTSP_HeaderMap_serialize(
    const SmolRTSP_HeaderMap *restrict self, SmolRTSP_Writer w) {
    assert(self);
    assert(w.self && w.vptr);

    ssize_t result = 0;

    for (size_t i = 0; i < self->len; i++) {
        CHK_WRITE_ERR(result, SmolRTSP_Header_serialize(&self->headers[i], w));
    }

    CHK_WRITE_ERR(result, smolrtsp_write_all(w, SMOLRTSP_CRLF));

    return result;
}

SmolRTSP_ParseResult
SmolRTSP_HeaderMap_parse(SmolRTSP_HeaderMap *restrict self, CharSlice99 input) {
    assert(self);

    const CharSlice99 backup = input;

    self->len = 0;

    while (true) {
        // Only the first half of the final CRLF has arrived. What follows the
        // headers does not matter here: it can end with "\r", too.
        if (CharSlice99_primitive_eq(input, CharSlice99_from_str("\r"))) {
            return SmolRTSP_ParseResult_partial();
        }
        if (CharSlice99_primitive_starts_with(input, SMOLRTSP_CRLF)) {
            return SmolRTSP_ParseResult_complete(
                (input.ptr - backup.ptr) + SMOLRTSP_CRLF.len);
        }
        if (SmolRTSP_HeaderMap_is_full(self)) {
            return SmolRTSP_ParseResult_Failure(
                SmolRTSP_ParseError_HeaderMapOverflow());
        }

        SmolRTSP_Header header = {0};
        MATCH(SmolRTSP_Header_parse(&header, input));
        SmolRTSP_HeaderMap_append(self, header);
    }
}

bool SmolRTSP_HeaderMap_eq(
    const SmolRTSP_HeaderMap *restrict lhs,
    const SmolRTSP_HeaderMap *restrict rhs) {
    assert(lhs);
    assert(rhs);

    if (lhs->len != rhs->len) {
        return false;
    }

    const size_t len = lhs->len;

    for (size_t i = 0; i < len; i++) {
        if (!SmolRTSP_Header_eq(&lhs->headers[i], &rhs->headers[i])) {
            return false;
        }
    }

    return true;
}

bool SmolRTSP_HeaderMap_is_full(const SmolRTSP_HeaderMap *restrict self) {
    assert(self);
    return SMOLRTSP_HEADER_MAP_CAPACITY == self->len;
}

int smolrtsp_scanf_header(
    const SmolRTSP_HeaderMap *restrict headers, CharSlice99 key,
    const char *restrict fmt, ...) {
    assert(headers);
    assert(fmt);

    CharSlice99 val;
    const bool val_found = SmolRTSP_HeaderMap_find(headers, key, &val);
    if (!val_found) {
        return -1;
    }

    va_list ap;
    va_start(ap, fmt);
    const int ret = vsscanf(CharSlice99_alloca_c_str(val), fmt, ap);
    va_end(ap);

    return ret;
}
