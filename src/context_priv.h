#pragma once

#include <smolrtsp/writer.h>

#include <stdint.h>

/*
 * Responds with 500 Internal Server Error without allocating on the heap.
 */
void smolrtsp_respond_out_of_memory(SmolRTSP_Writer w, uint32_t cseq);
