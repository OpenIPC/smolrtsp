#pragma once

#include <smolrtsp/writer.h>

#include <stdint.h>

/*
 * Tries to respond with 500 Internal Server Error, using no heap memory of its
 * own. The writer may still need some, so the response can be lost.
 */
void smolrtsp_respond_out_of_memory(SmolRTSP_Writer w, uint32_t cseq);
