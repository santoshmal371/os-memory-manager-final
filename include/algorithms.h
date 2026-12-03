#ifndef ALGORITHMS_H
#define ALGORITHMS_H

#include "memmgr.h"

/* ---- Contract functions ---- */
int algo_select_victim(FrameTable *ft, AlgorithmType type,
                       PageRequest req, const long *future_refs, int future_len);
PageResponse algo_handle_request(FrameTable *ft, AlgorithmType type, PageRequest req);

/* ---- Extra helpers (additive; do not change any contract signature) ---- */
/* "FIFO", "LRU", "OPTIMAL", "CLOCK", "LRU_K" */
const char *algo_type_name(AlgorithmType type);

/* Optimal needs the future. Give it the FULL trace once (single-process runs
 * only); algo_handle_request then slices out "references after the current one"
 * automatically. Pass (NULL, 0) to clear. */
void algo_set_future(const long *full_trace, int len);

#endif
