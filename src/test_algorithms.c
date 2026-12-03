/* test_algorithms.c - standalone single-threaded harness (Member 1)
 *
 * Classic textbook trace, 3 frames:
 *   7 0 1 2 0 3 0 4 2 3 0 3 2 1 2 0 1 7 0 1
 * Known answers: FIFO = 15, LRU = 12, OPTIMAL = 9.
 * CLOCK = 14 (hand-traced, hand starts at frame 0, new pages get ref_bit=1).
 * LRU_K has no textbook value, so it's printed only.
 *
 * This file provides its own sync_* stubs so it builds WITHOUT Member 2's
 * sync.c (the Makefile's `test` target never links sync.c).
 */
#include <stdio.h>
#include "memmgr.h"
#include "frame_table.h"
#include "algorithms.h"
#include "metrics.h"
#include "sync.h"

/* --- local stand-ins for Member 2's sync.c --- */
void sync_lock(FrameTable *ft)          { pthread_mutex_lock(&ft->lock); }
void sync_unlock(FrameTable *ft)        { pthread_mutex_unlock(&ft->lock); }
int  sync_acquire_slot(FrameTable *ft)  { return sem_wait(&ft->slots) == 0 ? 0 : -1; }
void sync_release_slot(FrameTable *ft)  { sem_post(&ft->slots); }

static const long TRACE[] = {7,0,1,2,0,3,0,4,2,3,0,3,2,1,2,0,1,7,0,1};
#define TRACE_N ((int)(sizeof(TRACE) / sizeof(TRACE[0])))
#define NUM_FRAMES 3

static void print_frames(const FrameTable *ft)
{
    int i;
    printf("[");
    for (i = 0; i < ft->num_frames; i++) {
        if (ft->frames[i].page_id == INVALID_PAGE) printf(" -");
        else printf(" %d", ft->frames[i].page_id);
    }
    printf(" ]");
}

static int run_algo(AlgorithmType type, int verbose)
{
    FrameTable ft;
    int faults = 0, i;

    frame_table_init(&ft, NUM_FRAMES);
    if (type == ALGO_OPTIMAL) algo_set_future(TRACE, TRACE_N);
    else                      algo_set_future(NULL, 0);

    if (verbose) printf("\n--- %s step by step ---\n", algo_type_name(type));

    for (i = 0; i < TRACE_N; i++) {
        PageRequest req;
        PageResponse resp;
        req.pid = 1; req.page_num = (int)TRACE[i]; req.timestamp = i;
        resp = algo_handle_request(&ft, type, req);
        if (resp.fault == 1) faults++;
        if (verbose) {
            printf("req %2d page %d : %-5s", i + 1, req.page_num, resp.fault ? "FAULT" : "hit");
            if (resp.evicted_frame_id != NO_OWNER) printf(" (evicted frame %d)", resp.evicted_frame_id);
            printf("  ");
            print_frames(&ft);
            printf("\n");
        }
    }
    algo_set_future(NULL, 0);
    frame_table_destroy(&ft);
    return faults;
}

/* (pid, page) identity: same page number from two processes = two pages. */
static int test_multi_pid(void)
{
    FrameTable ft;
    PageRequest a = {1, 5, 0}, b = {2, 5, 0};
    int ok = 1;

    frame_table_init(&ft, 2);
    ok &= (algo_handle_request(&ft, ALGO_LRU, a).fault == 1);
    ok &= (algo_handle_request(&ft, ALGO_LRU, b).fault == 1);
    ok &= (algo_handle_request(&ft, ALGO_LRU, a).fault == 0);
    ok &= (ft.tick == 3);
    frame_table_destroy(&ft);
    return ok;
}

int main(void)
{
    const AlgorithmType types[] = {ALGO_FIFO, ALGO_LRU, ALGO_OPTIMAL, ALGO_CLOCK, ALGO_LRU_K};
    const int expected[]        = {15, 12, 9, 14, -1};   /* -1 = no expected value */
    int all_ok = 1, i;

    printf("Trace (%d refs), %d frames: ", TRACE_N, NUM_FRAMES);
    for (i = 0; i < TRACE_N; i++) printf("%ld ", TRACE[i]);
    printf("\n");

    for (i = 0; i < 5; i++) run_algo(types[i], 1);   /* step-by-step for hand-checking */

    printf("\n=== Summary ===\n%-8s %6s %9s  %s\n", "ALGO", "FAULTS", "EXPECTED", "RESULT");

    if (metrics_open("results/test_algorithms.csv") != 0)
        fprintf(stderr, "(CSV skipped: create the results/ folder)\n");

    for (i = 0; i < 5; i++) {
        int f = run_algo(types[i], 0);
        if (expected[i] >= 0) {
            int ok = (f == expected[i]);
            all_ok &= ok;
            printf("%-8s %6d %9d  %s\n", algo_type_name(types[i]), f, expected[i], ok ? "PASS" : "FAIL");
        } else {
            printf("%-8s %6d %9s  (print only)\n", algo_type_name(types[i]), f, "n/a");
        }
        metrics_record(types[i], NUM_FRAMES, 1, TRACE_N, f);
    }
    metrics_close();

    {
        int ok = test_multi_pid();
        all_ok &= ok;
        printf("%-8s %6s %9s  %s\n", "MULTIPID", "-", "-", ok ? "PASS" : "FAIL");
    }

    printf("\n%s\n", all_ok ? "ALL CHECKS PASSED" : "SOME CHECKS FAILED");
    return all_ok ? 0 : 1;
}
