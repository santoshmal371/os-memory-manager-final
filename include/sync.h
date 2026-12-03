#ifndef SYNC_H
#define SYNC_H

#include "memmgr.h"

/* Thin wrappers over the FrameTable's mutex (ft->lock) and counting
 * semaphore (ft->slots). Both are created by frame_table_init().
 * Always use lock/unlock in matching pairs. */

void sync_lock(FrameTable *ft);
void sync_unlock(FrameTable *ft);
int  sync_acquire_slot(FrameTable *ft);   /* sem_wait wrapper (retries on EINTR) */
void sync_release_slot(FrameTable *ft);   /* sem_post wrapper */

#endif
