#ifndef METRICS_H
#define METRICS_H

#include "memmgr.h"

int  metrics_open(const char *csv_path);
void metrics_record(AlgorithmType type, int num_frames, int num_clients,
                    int total_requests, int total_faults);
void metrics_close(void);

#endif
