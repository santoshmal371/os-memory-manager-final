/* frame_table.c - frame table lifecycle (Member 1) */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include "frame_table.h"
#include "sync.h"

/* Initial value of the counting semaphore = max concurrent in-flight requests.
 * Not in the contract's constant list, so kept local. Member 2 may change it. */
#define DEFAULT_SLOTS 4

void frame_table_init(FrameTable *ft, int num_frames)
{
    pthread_mutexattr_t attr;
    int i;

    if (ft == NULL) {
        fprintf(stderr, "frame_table_init: NULL table\n");
        return;
    }
    if (num_frames < 1 || num_frames > MAX_FRAMES) {
        fprintf(stderr, "frame_table_init: num_frames %d out of range, clamping\n", num_frames);
        num_frames = (num_frames < 1) ? 1 : MAX_FRAMES;
    }

    memset(ft, 0, sizeof(*ft));
    ft->num_frames = num_frames;
    ft->clock_hand = 0;
    ft->tick       = 0;

    for (i = 0; i < MAX_FRAMES; i++) {
        ft->frames[i].frame_id  = i;
        ft->frames[i].page_id   = INVALID_PAGE;
        ft->frames[i].pid_owner = NO_OWNER;
        /* first_loaded, last_used, ref_bit, access_history already 0 (0 = "never") */
    }

    /* RECURSIVE mutex: algo_handle_request locks, and so may the caller
     * (Member 2's manager). A recursive lock makes both styles safe. */
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
#ifdef __linux__
    /* Harmless for threads; also makes lock+semaphore valid if Member 2 ever
     * places the FrameTable in shared memory (mmap MAP_SHARED) across fork().
     * (MinGW/winpthreads has no process-shared support, so Linux/WSL only.) */
    pthread_mutexattr_setpshared(&attr, PTHREAD_PROCESS_SHARED);
#endif
    pthread_mutex_init(&ft->lock, &attr);
    pthread_mutexattr_destroy(&attr);

#ifdef __linux__
    sem_init(&ft->slots, 1, DEFAULT_SLOTS);
#else
    sem_init(&ft->slots, 0, DEFAULT_SLOTS);
#endif
}

void frame_table_destroy(FrameTable *ft)
{
    if (ft == NULL) return;
    sem_destroy(&ft->slots);
    pthread_mutex_destroy(&ft->lock);
}

/* Returns index of first free frame, or -1 if the table is full. */
int frame_table_find_free(FrameTable *ft)
{
    int result = -1;
    int i;

    if (ft == NULL) return -1;

    sync_lock(ft);
    for (i = 0; i < ft->num_frames; i++) {
        if (ft->frames[i].page_id == INVALID_PAGE) {
            result = i;
            break;
        }
    }
    sync_unlock(ft);
    return result;
}
