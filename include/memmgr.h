#ifndef MEMMGR_H
#define MEMMGR_H

#include <pthread.h>
#include <semaphore.h>

/* ---------- Constants (defined once, here) ---------- */
#define MAX_FRAMES        64
#define MAX_CLIENTS       16
#define MAX_TRACE_LEN     100000
#define LRU_K_VALUE       2
#define PIPE_BUF_SIZE     256
#define NO_OWNER          -1
#define INVALID_PAGE      -1

/* ---------- Core data structures ---------- */
typedef enum {
    ALGO_FIFO,
    ALGO_LRU,
    ALGO_OPTIMAL,
    ALGO_CLOCK,
    ALGO_LRU_K
} AlgorithmType;

typedef struct {
    int  frame_id;
    int  page_id;                       /* INVALID_PAGE if free */
    int  pid_owner;                     /* NO_OWNER if free */
    long first_loaded;                  /* used by FIFO */
    long last_used;                     /* used by LRU */
    int  ref_bit;                       /* used by Clock */
    long access_history[LRU_K_VALUE];   /* used by LRU-K (most recent last) */
} Frame;

typedef struct {
    Frame            frames[MAX_FRAMES];
    int              num_frames;
    int              clock_hand;
    long             tick;              /* global logical clock, incremented per request */
    pthread_mutex_t  lock;
    sem_t            slots;             /* counting semaphore, limits concurrent in-flight requests */
} FrameTable;

typedef struct {
    int  pid;
    int  page_num;
    long timestamp;
} PageRequest;

typedef struct {
    int  pid;
    int  page_num;
    int  fault;              /* 1 = fault, 0 = hit */
    int  evicted_frame_id;   /* NO_OWNER if none */
} PageResponse;

#endif /* MEMMGR_H */
