/* sync.c - mutex + counting-semaphore wrappers (Member 2)
 *
 * Why both?
 *  - the mutex serializes access to the frame table (mutual exclusion);
 *  - the semaphore limits how many requests may be in flight at once
 *    (resource counting), e.g. 16 clients but only 4 "slots".
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "sync.h"

void sync_lock(FrameTable *ft)
{
    int err;
    if (ft == NULL) return;
    err = pthread_mutex_lock(&ft->lock);
    if (err != 0)
        fprintf(stderr, "sync_lock: %s\n", strerror(err));
}

void sync_unlock(FrameTable *ft)
{
    int err;
    if (ft == NULL) return;
    err = pthread_mutex_unlock(&ft->lock);
    if (err != 0)
        fprintf(stderr, "sync_unlock: %s\n", strerror(err));
}

int sync_acquire_slot(FrameTable *ft)
{
    if (ft == NULL) return -1;
    while (sem_wait(&ft->slots) != 0) {
        if (errno != EINTR) {          /* a signal interrupting the wait is not an error */
            perror("sync_acquire_slot: sem_wait");
            return -1;
        }
    }
    return 0;
}

void sync_release_slot(FrameTable *ft)
{
    if (ft == NULL) return;
    if (sem_post(&ft->slots) != 0)
        perror("sync_release_slot: sem_post");
}
