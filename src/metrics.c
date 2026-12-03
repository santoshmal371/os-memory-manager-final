/* metrics.c - CSV result writer (Member 1) */
#include <stdio.h>
#include "metrics.h"
#include "algorithms.h"

static FILE           *s_csv_file = NULL;
static pthread_mutex_t s_metrics_lock = PTHREAD_MUTEX_INITIALIZER;

int metrics_open(const char *csv_path)
{
    int rc = -1;

    if (csv_path == NULL) return -1;

    pthread_mutex_lock(&s_metrics_lock);
    if (s_csv_file != NULL) {
        fprintf(stderr, "metrics_open: already open\n");
        goto cleanup;
    }
    s_csv_file = fopen(csv_path, "w");
    if (s_csv_file == NULL) {
        perror("metrics_open: fopen (does the results/ folder exist?)");
        goto cleanup;
    }
    fprintf(s_csv_file, "algorithm,num_frames,num_clients,total_requests,total_faults,hit_ratio\n");
    fflush(s_csv_file);
    rc = 0;

cleanup:
    pthread_mutex_unlock(&s_metrics_lock);
    return rc;
}

void metrics_record(AlgorithmType type, int num_frames, int num_clients,
                    int total_requests, int total_faults)
{
    double hit_ratio = 0.0;

    pthread_mutex_lock(&s_metrics_lock);
    if (s_csv_file == NULL) {
        fprintf(stderr, "metrics_record: CSV not open\n");
        goto cleanup;
    }
    if (total_requests > 0)
        hit_ratio = (double)(total_requests - total_faults) / (double)total_requests;

    fprintf(s_csv_file, "%s,%d,%d,%d,%d,%.3f\n",
            algo_type_name(type), num_frames, num_clients,
            total_requests, total_faults, hit_ratio);
    fflush(s_csv_file);

cleanup:
    pthread_mutex_unlock(&s_metrics_lock);
}

void metrics_close(void)
{
    pthread_mutex_lock(&s_metrics_lock);
    if (s_csv_file != NULL) {
        fclose(s_csv_file);
        s_csv_file = NULL;
    }
    pthread_mutex_unlock(&s_metrics_lock);
}
