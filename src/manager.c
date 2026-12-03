/* manager.c - main(): forks clients, serves their page requests (Member 2)
 *
 * ============================ FORK / PIPE / LOCK FLOW ============================
 *
 *   manager process                                   client process i (fork()ed)
 *   ---------------                                   ---------------------------
 *   frame_table_init (mutex + semaphore)
 *   for each client i:
 *       ipc_create_pipes -> req[i], resp[i]
 *       fork() ------------------------------------>  close manager-side ends
 *       close client-side ends                         for each page:
 *   (ALL forks happen BEFORE any thread exists,          send PageRequest  --- req[i] --->
 *    because fork() in a multithreaded process is        wait PageResponse <-- resp[i] ---
 *    unsafe)                                           close both ends; _exit()
 *   start one handler thread per client:
 *       loop: ipc_recv_request(req[i])      (blocks; returns 1 at EOF = client done)
 *             sync_acquire_slot             (semaphore: at most N requests in flight)
 *             sync_lock                     (mutex: one thread touches the frame table)
 *             algo_handle_request
 *             sync_unlock, sync_release_slot
 *             ipc_send_response(resp[i])
 *   join threads, waitpid() every child (no zombies), sum results -> CSV
 *
 *  Rules that prevent hangs:
 *   - every unused pipe end is closed in BOTH processes (a leftover write end
 *     means the reader never sees EOF);
 *   - children leave with _exit(), not exit(): exit() would flush a copy of the
 *     parent's buffered output (e.g. the open CSV file) a second time;
 *   - SIGPIPE is ignored so a dead client gives write()==-1 instead of killing us.
 *
 * Usage:  memmgr [num_clients] [num_frames] [algorithm|all] [trace_file]
 *   num_clients 1..MAX_CLIENTS (default 2)   num_frames 1..MAX_FRAMES (default 8)
 *   algorithm   fifo | lru | optimal | clock | lru_k | all (default all)
 *   trace_file  one page number per line; each client replays it from a different
 *               starting point. Without it each client gets its own synthetic
 *               locality trace (length 2000, or env MEMMGR_SYNTH_LEN).
 *   OPTIMAL needs the future, so it only runs with 1 client.
 * Exit codes: 0 ok, 1 runtime failure, 2 bad usage.
 * ================================================================================= */
#if defined(_WIN32) && !defined(__CYGWIN__)
#error "manager.c needs fork() and pipes: build inside WSL2 (see SETUP_WINDOWS_VSCODE.md)"
#endif
#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "memmgr.h"
#include "frame_table.h"
#include "algorithms.h"
#include "ipc.h"
#include "sync.h"
#include "trace.h"
#include "metrics.h"
#include "client.h"

#define DEFAULT_CLIENTS    2
#define DEFAULT_FRAMES     8
#define DEFAULT_SYNTH_LEN  2000
#define SYNTH_PHASE_LEN    500
#define SYNTH_WORKING_SET  12
#define SYNTH_PAGE_RANGE   40

typedef struct {
    int           num_clients;
    int           num_frames;
    int           run_all;
    AlgorithmType type;
    const char   *trace_file;
    int           synth_len;
} Config;

typedef struct {
    FrameTable   *ft;
    AlgorithmType type;
    int           req_fd;
    int           resp_fd;
    long          requests;
    long          faults;
    int           error;
} HandlerArgs;

/* ------------------------------------------------------------ CLI helpers */

static void usage(const char *prog)
{
    fprintf(stderr,
            "usage: %s [num_clients 1-%d] [num_frames 1-%d] [fifo|lru|optimal|clock|lru_k|all] [trace_file]\n"
            "  defaults: %d clients, %d frames, all algorithms, synthetic traces\n"
            "  env MEMMGR_SYNTH_LEN sets the synthetic trace length (default %d)\n",
            prog, MAX_CLIENTS, MAX_FRAMES, DEFAULT_CLIENTS, DEFAULT_FRAMES, DEFAULT_SYNTH_LEN);
}

static int parse_int(const char *s, int lo, int hi, int *out)
{
    char *end = NULL;
    long v;
    errno = 0;
    v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || errno != 0 || v < lo || v > hi) return -1;
    *out = (int)v;
    return 0;
}

static int parse_algorithm(const char *s, Config *cfg)
{
    char low[16];
    size_t i;
    if (strlen(s) >= sizeof(low)) return -1;
    for (i = 0; s[i] != '\0'; i++) low[i] = (char)tolower((unsigned char)s[i]);
    low[i] = '\0';
    cfg->run_all = 0;
    if      (strcmp(low, "all") == 0)     cfg->run_all = 1;
    else if (strcmp(low, "fifo") == 0)    cfg->type = ALGO_FIFO;
    else if (strcmp(low, "lru") == 0)     cfg->type = ALGO_LRU;
    else if (strcmp(low, "optimal") == 0) cfg->type = ALGO_OPTIMAL;
    else if (strcmp(low, "clock") == 0)   cfg->type = ALGO_CLOCK;
    else if (strcmp(low, "lru_k") == 0 || strcmp(low, "lru-k") == 0) cfg->type = ALGO_LRU_K;
    else return -1;
    return 0;
}

static int parse_args(int argc, char **argv, Config *cfg)
{
    const char *env;
    cfg->num_clients = DEFAULT_CLIENTS;
    cfg->num_frames  = DEFAULT_FRAMES;
    cfg->run_all     = 1;
    cfg->type        = ALGO_FIFO;
    cfg->trace_file  = NULL;
    cfg->synth_len   = DEFAULT_SYNTH_LEN;

    if (argc > 5) return -1;
    if (argc > 1 && parse_int(argv[1], 1, MAX_CLIENTS, &cfg->num_clients) != 0) return -1;
    if (argc > 2 && parse_int(argv[2], 1, MAX_FRAMES,  &cfg->num_frames)  != 0) return -1;
    if (argc > 3 && parse_algorithm(argv[3], cfg) != 0) return -1;
    if (argc > 4) cfg->trace_file = argv[4];

    env = getenv("MEMMGR_SYNTH_LEN");
    if (env != NULL && parse_int(env, 10, MAX_TRACE_LEN, &cfg->synth_len) != 0) {
        fprintf(stderr, "MEMMGR_SYNTH_LEN must be 10..%d\n", MAX_TRACE_LEN);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------ trace setup */

/* Deterministic locality workload: a working set that drifts every
 * SYNTH_PHASE_LEN references, plus 20% random noise. */
static void make_synthetic(long *out, int len, unsigned seed)
{
    unsigned state = seed * 2654435761u + 12345u;
    int i;
    for (i = 0; i < len; i++) {
        unsigned r;
        state = state * 1103515245u + 12345u;
        r = (state >> 16) & 0x7fffu;
        if (r % 10 < 8) {
            int base = ((i / SYNTH_PHASE_LEN) * 7) % 20;
            out[i] = base + (long)(r % SYNTH_WORKING_SET);
        } else {
            out[i] = (long)(r % SYNTH_PAGE_RANGE);
        }
    }
}

static void free_traces(long **traces, int n)
{
    int i;
    if (traces == NULL) return;
    for (i = 0; i < n; i++) free(traces[i]);
    free(traces);
}

static long **build_traces(const Config *cfg, int *out_len)
{
    long **traces = (long **)calloc((size_t)cfg->num_clients, sizeof(long *));
    long *file_pages = NULL;
    int len = cfg->synth_len, i;

    if (traces == NULL) return NULL;
    if (cfg->trace_file != NULL) {
        if (trace_load_from_file(cfg->trace_file, &file_pages, &len) != 0) {
            free(traces);
            return NULL;
        }
    }
    for (i = 0; i < cfg->num_clients; i++) {
        traces[i] = (long *)malloc((size_t)len * sizeof(long));
        if (traces[i] == NULL) {
            free_traces(traces, cfg->num_clients);
            free(file_pages);
            return NULL;
        }
        if (file_pages != NULL) {
            int offset = (int)(((long)i * len) / cfg->num_clients), k;
            for (k = 0; k < len; k++) traces[i][k] = file_pages[(offset + k) % len];
        } else {
            make_synthetic(traces[i], len, (unsigned)(i + 1));
        }
    }
    free(file_pages);
    *out_len = len;
    return traces;
}

/* ---------------------------------------------------------- handler thread */

static void *handler_main(void *arg)
{
    HandlerArgs *h = (HandlerArgs *)arg;
    PageRequest req;
    PageResponse resp;

    for (;;) {
        int rc = ipc_recv_request(h->req_fd, &req);
        if (rc == 1) break;                          /* client finished and closed its end */
        if (rc < 0)  { h->error = 1; break; }

        if (sync_acquire_slot(h->ft) != 0) { h->error = 1; break; }
        sync_lock(h->ft);
        resp = algo_handle_request(h->ft, h->type, req);
        sync_unlock(h->ft);
        sync_release_slot(h->ft);

        if (resp.fault < 0) { h->error = 1; break; } /* internal error inside the algorithm */
        h->requests++;
        if (resp.fault) h->faults++;
        if (ipc_send_response(h->resp_fd, &resp) != 0) { h->error = 1; break; }
    }
    close(h->req_fd);                                /* the client then sees EOF instead of hanging */
    close(h->resp_fd);
    return NULL;
}

/* ------------------------------------------------------------- one round */

/* One algorithm, all clients. Returns 0 on success, -1 on any failure. */
static int run_round(const Config *cfg, AlgorithmType type, long *const *traces, int len,
                     long *out_requests, long *out_faults)
{
    FrameTable ft;
    int req_pipes[MAX_CLIENTS][2];
    int resp_pipes[MAX_CLIENTS][2];
    pid_t children[MAX_CLIENTS];
    pthread_t threads[MAX_CLIENTS];
    HandlerArgs args[MAX_CLIENTS];
    int started[MAX_CLIENTS] = {0};
    int forked = 0, rc = 0, i, j;

    *out_requests = 0;
    *out_faults = 0;

    frame_table_init(&ft, cfg->num_frames);
    if (type == ALGO_OPTIMAL) algo_set_future(traces[0], len);   /* single client only */
    else                      algo_set_future(NULL, 0);

    fflush(stdout);
    fflush(stderr);                                  /* nothing buffered may be duplicated by fork() */

    /* ---- phase 1: fork every client (parent is still single-threaded) ---- */
    for (i = 0; i < cfg->num_clients; i++) {
        pid_t pid;
        if (ipc_create_pipes(req_pipes[i], resp_pipes[i]) != 0) { rc = -1; break; }
        pid = fork();
        if (pid < 0) {
            perror("fork");
            close(req_pipes[i][0]); close(req_pipes[i][1]);
            close(resp_pipes[i][0]); close(resp_pipes[i][1]);
            rc = -1;
            break;
        }
        if (pid == 0) {                              /* ---- child ---- */
            for (j = 0; j < i; j++) {                /* manager-side ends of earlier clients */
                close(req_pipes[j][0]);
                close(resp_pipes[j][1]);
            }
            close(req_pipes[i][0]);                  /* child writes requests, reads responses */
            close(resp_pipes[i][1]);
            _exit(client_run(i + 1, req_pipes[i][1], resp_pipes[i][0], traces[i], len) == 0 ? 0 : 1);
        }
        close(req_pipes[i][1]);                      /* parent reads requests, writes responses */
        close(resp_pipes[i][0]);
        children[i] = pid;
        forked++;
    }

    /* ---- phase 2: one handler thread per forked client ---- */
    for (i = 0; i < forked; i++) {
        args[i].ft = &ft;
        args[i].type = type;
        args[i].req_fd = req_pipes[i][0];
        args[i].resp_fd = resp_pipes[i][1];
        args[i].requests = 0;
        args[i].faults = 0;
        args[i].error = 0;
        if (pthread_create(&threads[i], NULL, handler_main, &args[i]) != 0) {
            fprintf(stderr, "pthread_create failed for client %d\n", i + 1);
            close(args[i].req_fd);                   /* client gets EOF and exits */
            close(args[i].resp_fd);
            rc = -1;
        } else {
            started[i] = 1;
        }
    }

    /* ---- phase 3: join threads, reap every child ---- */
    for (i = 0; i < forked; i++) {
        int status = 0;
        if (started[i]) {
            pthread_join(threads[i], NULL);
            *out_requests += args[i].requests;
            *out_faults   += args[i].faults;
            if (args[i].error) rc = -1;
        }
        while (waitpid(children[i], &status, 0) < 0) {
            if (errno != EINTR) { perror("waitpid"); rc = -1; break; }
        }
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            fprintf(stderr, "client %d did not finish cleanly\n", i + 1);
            rc = -1;
        }
    }

    if (rc == 0 && *out_requests != (long)cfg->num_clients * len) {
        fprintf(stderr, "expected %ld requests, served %ld\n", (long)cfg->num_clients * len, *out_requests);
        rc = -1;
    }

    algo_set_future(NULL, 0);
    frame_table_destroy(&ft);
    return rc;
}

/* ------------------------------------------------------------------ main */

int main(int argc, char **argv)
{
    static const AlgorithmType all_types[] = { ALGO_FIFO, ALGO_LRU, ALGO_OPTIMAL, ALGO_CLOCK, ALGO_LRU_K };
    Config cfg;
    long **traces;
    int len = 0, i, exit_code = 0;
    char csv_path[128];
    size_t n_types;

    signal(SIGPIPE, SIG_IGN);

    if (parse_args(argc, argv, &cfg) != 0) {
        usage(argv[0]);
        return 2;
    }
    if (!cfg.run_all && cfg.type == ALGO_OPTIMAL && cfg.num_clients != 1) {
        fprintf(stderr, "OPTIMAL needs the full future, so it only runs with 1 client\n");
        return 2;
    }

    traces = build_traces(&cfg, &len);
    if (traces == NULL) {
        fprintf(stderr, "could not prepare traces\n");
        return 1;
    }

    snprintf(csv_path, sizeof(csv_path), "results/results_c%d_f%d.csv", cfg.num_clients, cfg.num_frames);
    if (metrics_open(csv_path) != 0) {
        free_traces(traces, cfg.num_clients);
        return 1;
    }

    printf("clients=%d frames=%d requests/client=%d -> %s\n", cfg.num_clients, cfg.num_frames, len, csv_path);

    n_types = cfg.run_all ? sizeof(all_types) / sizeof(all_types[0]) : 1;
    for (i = 0; i < (int)n_types; i++) {
        AlgorithmType type = cfg.run_all ? all_types[i] : cfg.type;
        long requests = 0, faults = 0;

        if (type == ALGO_OPTIMAL && cfg.num_clients != 1) {
            printf("%-8s skipped (needs a single client)\n", algo_type_name(type));
            continue;
        }
        if (run_round(&cfg, type, traces, len, &requests, &faults) != 0) {
            fprintf(stderr, "%s: run failed\n", algo_type_name(type));
            exit_code = 1;
            break;
        }
        metrics_record(type, cfg.num_frames, cfg.num_clients, (int)requests, (int)faults);
        printf("%-8s requests=%ld faults=%ld hit_ratio=%.3f\n", algo_type_name(type), requests, faults,
               requests ? (double)(requests - faults) / (double)requests : 0.0);
    }

    metrics_close();
    free_traces(traces, cfg.num_clients);
    return exit_code;
}

/* ====================================================================
 * MOCK (testing only): build with  make clean && make EXTRA_CFLAGS=-DMOCK_ALGO
 * The Makefile then leaves out algorithms.c. Deterministic fake: a request
 * faults when page_num % 3 != 0. Never use the mock for reported results.
 * ==================================================================== */
#ifdef MOCK_ALGO
PageResponse algo_handle_request(FrameTable *ft, AlgorithmType type, PageRequest req)
{
    PageResponse resp;
    (void)ft; (void)type;
    resp.pid = req.pid;
    resp.page_num = req.page_num;
    resp.fault = (req.page_num % 3 != 0);
    resp.evicted_frame_id = NO_OWNER;
    return resp;
}

int algo_select_victim(FrameTable *ft, AlgorithmType type, PageRequest req,
                       const long *future_refs, int future_len)
{
    (void)ft; (void)type; (void)req; (void)future_refs; (void)future_len;
    return 0;
}

const char *algo_type_name(AlgorithmType type)
{
    static const char *names[] = { "FIFO", "LRU", "OPTIMAL", "CLOCK", "LRU_K" };
    return ((int)type >= 0 && (int)type < 5) ? names[type] : "UNKNOWN";
}

void algo_set_future(const long *full_trace, int len) { (void)full_trace; (void)len; }
#endif
