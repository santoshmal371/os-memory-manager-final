#ifndef FRAME_TABLE_H
#define FRAME_TABLE_H

#include "memmgr.h"

void frame_table_init(FrameTable *ft, int num_frames);
void frame_table_destroy(FrameTable *ft);
int  frame_table_find_free(FrameTable *ft);

#endif
