#pragma once

#include <smolrtsp/writer.h>

/*
 * Writes the whole of `data`, calling `write` again for what a short write left
 * over.
 *
 * Returns `data.len`, or a negative value if `write` fails or stops accepting
 * bytes (`errno` is then `EIO`). Part of `data` may have been written by then.
 */
ssize_t smolrtsp_write_all(SmolRTSP_Writer w, CharSlice99 data);
