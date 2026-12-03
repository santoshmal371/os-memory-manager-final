/* algorithms.c - FIFO, LRU, Optimal, Clock, LRU-K (Member 1)
 *
 * A page is identified by (pid, page_num): page 5 of process 1 is NOT page 5
 * of process 2. Every request increments the single global ft->tick.
 * Tick starts at 0 and is incremented BEFORE use, so real ticks are >= 1 and
 * 0 can safely mean "never".
 */
#include <stdio.h>
#include "algorithms.h"
#include "frame_table.h"
#include "sync.h"

/* ---- Optimal's view of the future (single-process runs only) ---- */
static const long *s_future_trace = NULL;
static int         s_future_len   = 0;
static int         s_future_pos   = 0;

void algo_set_future(const long *full_trace, int len)
{
    s_future_trace = full_trace;
    s_future_len   = (full_trace != NULL && len > 0) ? len : 0;
    s_future_pos   = 0;
}

const char *algo_type_name(AlgorithmType type)
{
    switch (type) {
        case ALGO_FIFO:    return "FIFO";
        case ALGO_LRU:     return "LRU";
        case ALGO_OPTIMAL: return "OPTIMAL";
        case ALGO_CLOCK:   return "CLOCK";
        case ALGO_LRU_K:   return "LRU_K";
    }
    return "UNKNOWN";
}

/* ---- Internal helpers (caller holds the lock) ---- */

static int find_page(const FrameTable *ft, int pid, int page)
{
    int i;
    for (i = 0; i < ft->num_frames; i++)
        if (ft->frames[i].page_id == page && ft->frames[i].pid_owner == pid)
            return i;
    return -1;
}

static int find_free_unlocked(const FrameTable *ft)
{
    int i;
    for (i = 0; i < ft->num_frames; i++)
        if (ft->frames[i].page_id == INVALID_PAGE)
            return i;
    return -1;
}

/* Record an access: runs on EVERY access (hit or fault). */
static void touch_frame(Frame *f, long tick)
{
    int k;
    f->last_used = tick;                       /* LRU   */
    f->ref_bit   = 1;                          /* Clock */
    for (k = 0; k < LRU_K_VALUE - 1; k++)      /* LRU-K: shift left, newest goes last */
        f->access_history[k] = f->access_history[k + 1];
    f->access_history[LRU_K_VALUE - 1] = tick;
}

static void load_frame(Frame *f, int pid, int page, long tick)
{
    int k;
    f->page_id      = page;
    f->pid_owner    = pid;
    f->first_loaded = tick;                    /* FIFO: set once, at load time */
    for (k = 0; k < LRU_K_VALUE; k++)
        f->access_history[k] = 0;
    touch_frame(f, tick);                      /* first access of the new page */
}

/* ---- The five victim selectors (table is full when these run) ---- */

/* FIFO: evict the page that has been resident longest (smallest first_loaded). */
static int victim_fifo(const FrameTable *ft)
{
    int i, best = 0;
    for (i = 1; i < ft->num_frames; i++)
        if (ft->frames[i].first_loaded < ft->frames[best].first_loaded)
            best = i;
    return best;
}

/* LRU: evict the page whose last access is oldest (smallest last_used). */
static int victim_lru(const FrameTable *ft)
{
    int i, best = 0;
    for (i = 1; i < ft->num_frames; i++)
        if (ft->frames[i].last_used < ft->frames[best].last_used)
            best = i;
    return best;
}

/* Optimal (Belady): evict the page whose next use is farthest in the future;
 * a page never used again is the perfect victim. future_refs holds the page
 * numbers requested AFTER the current request. Without a future we cannot do
 * Optimal, so fall back to FIFO. */
static int victim_optimal(const FrameTable *ft, const long *future_refs, int future_len)
{
    int i, j, best = 0;
    int best_dist = -1;

    if (future_refs == NULL || future_len < 0)
        return victim_fifo(ft);

    for (i = 0; i < ft->num_frames; i++) {
        int dist = future_len;                 /* "never used again" = farthest */
        for (j = 0; j < future_len; j++) {
            if (future_refs[j] == (long)ft->frames[i].page_id) {
                dist = j;
                break;
            }
        }
        if (dist == future_len)
            return i;                          /* never used again: can't beat it */
        if (dist > best_dist) {
            best_dist = dist;
            best = i;
        }
    }
    return best;
}

/* Clock (second chance): sweep from clock_hand. ref_bit==1 -> clear it, give a
 * second chance, advance. ref_bit==0 -> victim; hand moves just past it.
 * clock_hand lives in FrameTable so it persists across calls. Terminates within
 * 2*num_frames steps (one full sweep clears every bit). */
static int victim_clock(FrameTable *ft)
{
    int steps;
    for (steps = 0; steps <= 2 * ft->num_frames; steps++) {
        int h = ft->clock_hand;
        if (ft->frames[h].ref_bit == 0) {
            ft->clock_hand = (h + 1) % ft->num_frames;
            return h;
        }
        ft->frames[h].ref_bit = 0;
        ft->clock_hand = (h + 1) % ft->num_frames;
    }
    return -1; /* unreachable */
}

/* LRU-K (K = LRU_K_VALUE): evict the page with the largest backward K-distance,
 * i.e. the oldest K-th most recent access. access_history[0] IS that K-th most
 * recent access (most recent is last). 0 means "fewer than K accesses" =
 * infinite distance, so those pages go first; ties broken by plain LRU. */
static int victim_lru_k(const FrameTable *ft)
{
    int i, best = 0;
    for (i = 1; i < ft->num_frames; i++) {
        long kb = ft->frames[best].access_history[0];
        long ki = ft->frames[i].access_history[0];
        int better;
        if (ki == 0 && kb != 0)       better = 1;
        else if (ki != 0 && kb == 0)  better = 0;
        else if (ki == 0 && kb == 0)  better = ft->frames[i].last_used < ft->frames[best].last_used;
        else                          better = ki < kb;
        if (better) best = i;
    }
    return best;
}

/* ---- Public API ---- */

int algo_select_victim(FrameTable *ft, AlgorithmType type,
                       PageRequest req, const long *future_refs, int future_len)
{
    int victim = -1;
    (void)req;   /* victim choice doesn't depend on the incoming request */

    if (ft == NULL || ft->num_frames < 1) return -1;

    sync_lock(ft);

    victim = find_free_unlocked(ft);           /* a free frame beats evicting anything */
    if (victim >= 0) goto cleanup;

    switch (type) {
        case ALGO_FIFO:    victim = victim_fifo(ft);                             break;
        case ALGO_LRU:     victim = victim_lru(ft);                              break;
        case ALGO_OPTIMAL: victim = victim_optimal(ft, future_refs, future_len); break;
        case ALGO_CLOCK:   victim = victim_clock(ft);                            break;
        case ALGO_LRU_K:   victim = victim_lru_k(ft);                            break;
        default:
            fprintf(stderr, "algo_select_victim: unknown algorithm %d\n", (int)type);
            victim = -1;
            break;
    }

cleanup:
    sync_unlock(ft);
    return victim;
}

/* On internal error the response has fault == -1. */
PageResponse algo_handle_request(FrameTable *ft, AlgorithmType type, PageRequest req)
{
    PageResponse resp;
    const long *fut = NULL;
    int fut_len = 0;
    int idx, victim;

    resp.pid              = req.pid;
    resp.page_num         = req.page_num;
    resp.fault            = -1;
    resp.evicted_frame_id = NO_OWNER;

    if (ft == NULL) return resp;

    sync_lock(ft);
    ft->tick++;                                /* once per request, globally */

    idx = find_page(ft, req.pid, req.page_num);
    if (idx >= 0) {                            /* HIT */
        touch_frame(&ft->frames[idx], ft->tick);
        resp.fault = 0;
        goto cleanup;
    }

    resp.fault = 1;                            /* FAULT */
    idx = find_free_unlocked(ft);
    if (idx < 0) {
        if (s_future_trace != NULL && s_future_pos < s_future_len) {
            fut     = s_future_trace + s_future_pos + 1;
            fut_len = s_future_len - s_future_pos - 1;
        }
        victim = algo_select_victim(ft, type, req, fut, fut_len);
        if (victim < 0) {
            resp.fault = -1;
            goto cleanup;
        }
        resp.evicted_frame_id = ft->frames[victim].frame_id;
        idx = victim;
    }
    load_frame(&ft->frames[idx], req.pid, req.page_num, ft->tick);

cleanup:
    if (s_future_trace != NULL) s_future_pos++;
    sync_unlock(ft);
    return resp;
}
